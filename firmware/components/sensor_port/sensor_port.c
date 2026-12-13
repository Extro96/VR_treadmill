/**
 * \file            sensor_port.c
 * \brief           Bounded synchronous reads and transport lifecycle.
 */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include "sensor_port.h"

#include <stddef.h>
#include <string.h>

/******************************************************************************/
/*                              PRIVATE DEFINES                               */
/******************************************************************************/

/* ----------------------------- TIMING DEFINES ------------------------------ */

#define SENSOR_PORT_US_PER_MS ((uint32_t)1000) /* Exact microseconds in one SDK timeout unit. */
#define SENSOR_PORT_CLOCK_ORIGIN ((int64_t)0)  /* Smallest permitted backend clock reading. */

/* ----------------------------- RESULT DEFINES ------------------------------ */

#define SENSOR_PORT_SUCCESS ((int32_t)0) /* Successful completed operation. */

/* --------------------------- TRANSPORT DEFINES ---------------------------- */

#define SENSOR_PORT_EMPTY_LENGTH ((uint32_t)0) /* No receive bytes requested. */

/******************************************************************************/
/*                        PRIVATE FUNCTION DEFINITIONS                        */
/******************************************************************************/

/**
 * \brief           Validate parameters of the accepted bus profile.
 * \param[in]       config: Immutable profile to evaluate.
 * \return          `TRUE` for a compatible profile, otherwise `FALSE`.
 */
static bool prv_has_bus_profile(const bench_config_t* config)
{
    bool valid = FALSE;

    /* Check exact pins, bus frequency and wait parameter before touching the backend. */
    if ((config != NULL) && (config->sda_pin == SENSOR_PORT_SDA_PIN) && (config->scl_pin == SENSOR_PORT_SCL_PIN) &&
        (config->bus_clock_hz == SENSOR_PORT_CLOCK_HZ) && (config->bus_timeout_us == SENSOR_PORT_TIMEOUT_US))
    {
        valid = TRUE;
    }

    return valid;
}

/**
 * \brief           Observe one transfer and independently record its elapsed time.
 * \param[in,out]   port: Bound port with its register byte set.
 * \param[in]       length: Requested receive size.
 * \param[in]       timeout_ms: Exact SDK wait parameter in milliseconds.
 * \param[in]       start_us: Clock reading taken immediately before the transfer.
 * \param[out]      attempt: Cleared observation to fill.
 */
static void prv_observe_transfer(sensor_port_t* port, uint32_t length, uint32_t timeout_ms, uint64_t start_us,
                                 sensor_port_attempt_t* attempt)
{
    uint64_t elapsed_us = SENSOR_PORT_CLOCK_ORIGIN;

    /* Take the second clock reading even when the backend reports a transfer failure. */
    attempt->error = port->ops->transfer(port->backend, &port->tx, port->rx, length, timeout_ms, &attempt->transfer);
    attempt->timing_error = sensor_port_now_us(port, &attempt->end_us);
    attempt->cause = attempt->transfer.cause;

    /* Validate the interval before subtraction and keep the timestamp independently. */
    if (attempt->timing_error == SENSOR_PORT_SUCCESS)
    {
        attempt->end_present = TRUE;

        /* Distinguish a backwards clock from a duration that cannot be represented. */
        if (attempt->end_us < start_us)
        {
            attempt->timing_error = BENCH_ERROR_TIMING;
        }
        else
        {
            elapsed_us = attempt->end_us - start_us;

            /* Publish only durations that fit the observation type. */
            if (elapsed_us > UINT32_MAX)
            {
                attempt->timing_error = BENCH_ERROR_OVERFLOW;
            }
            else
            {
                attempt->duration_us = (uint32_t)elapsed_us;
                attempt->duration_present = TRUE;

                /* Measure the SDK call independently of its requested wait. */
                if (attempt->duration_us > SENSOR_PORT_MAX_DURATION_US)
                {
                    attempt->timing_error = BENCH_ERROR_TIMEOUT;
                }
            }
        }
    }
}

/**
 * \brief           Select the final result while preserving transport and clock evidence.
 * \param[in]       length: Requested receive size.
 * \param[in,out]   attempt: Transfer and clock observation to finalize.
 * \return          `0` on success, otherwise a project error.
 */
static int32_t prv_finalize_transfer(uint32_t length, sensor_port_attempt_t* attempt)
{
    int32_t ret = 0;

    /* Preserve the backend's error even if the second clock observation also failed. */
    if (attempt->error != SENSOR_PORT_SUCCESS)
    {
        ret = attempt->error;

        /* Supply a generic reason when the backend cannot identify the failure. */
        if (attempt->cause == SENSOR_PORT_CAUSE_NONE)
        {
            attempt->cause = SENSOR_PORT_CAUSE_IO;
        }
    }

    /* Reject a short or excessive receive count before exposing the scratch bytes. */
    if ((ret == 0) && (attempt->transfer.received != length))
    {
        attempt->cause = SENSOR_PORT_CAUSE_COUNT;
        ret = BENCH_ERROR_IO;
    }

    /* Reject successful transport with a missing or inadmissible time measurement. */
    if ((ret == 0) && (attempt->timing_error != SENSOR_PORT_SUCCESS))
    {
        ret = attempt->timing_error;
        attempt->cause = (ret == BENCH_ERROR_TIMEOUT) ? SENSOR_PORT_CAUSE_MEASURED_TIMEOUT : SENSOR_PORT_CAUSE_CLOCK;
    }

    return ret;
}

/******************************************************************************/
/*                        PUBLIC FUNCTION DEFINITIONS                         */
/******************************************************************************/

/**
 * \brief           Bind a caller-owned transport to a backend and its static storage.
 * \param[in,out]   port: Zero-initialized port context.
 * \param[in]       ops: Immutable operations for the lifetime of the port.
 * \param[in,out]   backend: Caller-owned initialized storage of the backend type.
 * \return          `0` on success, otherwise a project error.
 */
int32_t sensor_port_bind(sensor_port_t* port, const sensor_port_ops_t* ops, void* backend)
{
    int32_t ret = 0;

    /* Require all callbacks and context before associating the backend. */
    if ((port == NULL) || (ops == NULL) || (backend == NULL) || (ops->open == NULL) || (ops->close == NULL) ||
        (ops->transfer == NULL) || (ops->now_us == NULL))
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* Disallow replacing a backend that might still own SDK resources. */
    if ((ret == 0) && (port->ops != NULL))
    {
        ret = BENCH_ERROR_STATE;
    }

    /* Publish the immutable binding only after validation. */
    if (ret == 0)
    {
        port->backend = backend;
        port->ops = ops;
    }

    return ret;
}

/**
 * \brief           Open a bound port for the accepted bus profile.
 * \param[in,out]   port: Bound port without live or quarantined resources.
 * \param[in]       config: Immutable profile borrowed until close.
 * \return          `0` on success, otherwise a project error with lifecycle details.
 */
int32_t sensor_port_init(sensor_port_t* port, const bench_config_t* config)
{
    sensor_port_lifecycle_t lifecycle = {.native_error = SENSOR_PORT_SUCCESS};
    int32_t ret = 0;

    /* Reject incompatible profiles without calling the backend. */
    if ((port == NULL) || (prv_has_bus_profile(config) == FALSE))
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* Require a bound, closed context without surviving or uncertain ownership. */
    if ((ret == 0) && ((port->ops == NULL) || (port->ready == TRUE) || (port->lifecycle.cleanup_required == TRUE) ||
                       (port->lifecycle.quarantined == TRUE)))
    {
        ret = BENCH_ERROR_STATE;
    }

    /* Keep failed open and cleanup evidence together from this explicit attempt. */
    if (ret == 0)
    {
        ret = port->ops->open(port->backend, config, &lifecycle);
        port->lifecycle = lifecycle;
    }

    /* Admit transactions only once the backend has successfully opened. */
    if (ret == 0)
    {
        port->config = config;
        port->ready = TRUE;
    }

    return ret;
}

/**
 * \brief           Close a port from its owner outside the acquisition cycle.
 * \param[in,out]   port: Bound port or port with known live handles to clean.
 * \return          `0` on success, otherwise a project error with retained lifecycle state.
 */
int32_t sensor_port_close(sensor_port_t* port)
{
    sensor_port_lifecycle_t lifecycle = {.native_error = SENSOR_PORT_SUCCESS};
    int32_t ret = 0;

    /* Validate the caller-owned context. */
    if (port == NULL)
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* An opaque constructor failure has no safe cleanup or reuse path in this session. */
    if ((ret == 0) && ((port->ops == NULL) || (port->lifecycle.quarantined == TRUE)))
    {
        ret = BENCH_ERROR_STATE;
    }

    /* Stop reads before touching live resources, and allow explicit cleanup retries. */
    if ((ret == 0) && ((port->ready == TRUE) || (port->lifecycle.cleanup_required == TRUE)))
    {
        port->ready = FALSE;
        port->config = NULL;
        ret = port->ops->close(port->backend, &lifecycle);
        port->lifecycle = lifecycle;
    }

    return ret;
}

/**
 * \brief           Execute one combined register read without retry.
 * \param[in,out]   port: Open transport context.
 * \param[in]       register_address: Register pointer byte to transmit.
 * \param[out]      destination: Receive storage, unchanged on failure and separate from the port.
 * \param[in]       length: Requested receive length in bytes.
 * \param[in]       timeout_us: Exact requested wait in microseconds.
 * \return          `0` on success or a project error recorded in the port.
 */
int32_t sensor_port_read_registers(sensor_port_t* port, uint8_t register_address, void* destination, uint32_t length,
                                   uint32_t timeout_us)
{
    sensor_port_attempt_t attempt = {.cause = SENSOR_PORT_CAUSE_NONE};
    uint8_t* bytes = (uint8_t*)destination;
    uint64_t start_us = SENSOR_PORT_CLOCK_ORIGIN;
    int32_t ret = 0;

    /* Reject lengths and timeout values that cannot be used exactly by this profile. */
    if ((port == NULL) || (bytes == NULL) || (length == SENSOR_PORT_EMPTY_LENGTH) ||
        (length > SENSOR_PORT_MAX_LENGTH) || (timeout_us != SENSOR_PORT_TIMEOUT_US))
    {
        attempt.cause = SENSOR_PORT_CAUSE_ARGUMENT;
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* Require an open transport before using the bus or its reserved bytes. */
    if ((ret == 0) && (port->ready == FALSE))
    {
        attempt.cause = SENSOR_PORT_CAUSE_STATE;
        ret = BENCH_ERROR_STATE;
    }

    /* Check the first clock observation before starting any I2C transaction. */
    if (ret == 0)
    {
        port->tx = register_address;
        ret = sensor_port_now_us(port, &start_us);
        attempt.timing_error = ret;
        attempt.cause = (ret == 0) ? SENSOR_PORT_CAUSE_NONE : SENSOR_PORT_CAUSE_CLOCK;
    }

    /* Capture evidence and apply port-level admission before exposing received bytes. */
    if (ret == 0)
    {
        prv_observe_transfer(port, length, timeout_us / SENSOR_PORT_US_PER_MS, start_us, &attempt);
        ret = prv_finalize_transfer(length, &attempt);
    }

    /* Commit exactly the requested bytes to the caller after all checks succeed. */
    if (ret == 0)
    {
        (void)memcpy(bytes, port->rx, length);
    }

    /* Always record the attempted call, including argument and state failures. */
    if (port != NULL)
    {
        attempt.error = ret;
        port->last = attempt;
    }

    return ret;
}

/**
 * \brief           Read the bound monotonic clock without shared mutable time state.
 * \param[in]       port: Bound port, which can be closed.
 * \param[out]      now_us: Timestamp left unchanged if the clock cannot be read.
 * \return          `0` on success, otherwise a project error.
 */
int32_t sensor_port_now_us(const sensor_port_t* port, uint64_t* now_us)
{
    int64_t reading = SENSOR_PORT_CLOCK_ORIGIN;
    int32_t ret = 0;

    /* Require a caller destination and a valid transport context. */
    if ((port == NULL) || (now_us == NULL))
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* An established clock binding is independent of whether the bus is available. */
    if ((ret == 0) && (port->ops == NULL))
    {
        ret = BENCH_ERROR_STATE;
    }

    /* Check the signed SDK domain before storing a timestamp. */
    if (ret == 0)
    {
        reading = port->ops->now_us(port->backend);

        /* Negative values cannot represent elapsed time in microseconds. */
        if (reading < SENSOR_PORT_CLOCK_ORIGIN)
        {
            ret = BENCH_ERROR_TIMING;
        }
    }

    /* Expose only a checked nonnegative value to the caller. */
    if (ret == 0)
    {
        *now_us = (uint64_t)reading;
    }

    return ret;
}

/**
 * \brief           Check that an open port is associated with the requested immutable profile.
 * \param[in]       port: Port to check.
 * \param[in]       config: Exact borrowed profile instance to check.
 * \return          `0` if usable, otherwise a project error.
 */
int32_t sensor_port_check_config(const sensor_port_t* port, const bench_config_t* config)
{
    int32_t ret = 0;

    /* Reject missing or incompatible profile and port parameters. */
    if ((port == NULL) || (prv_has_bus_profile(config) == FALSE))
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* Require the same profile instance throughout the open session. */
    if ((ret == 0) && ((port->ready == FALSE) || (port->config != config)))
    {
        ret = BENCH_ERROR_STATE;
    }

    return ret;
}

