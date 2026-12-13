/**
 * \file            sensor_port_simulated.c
 * \brief           Deterministic and static AS5600 register backend.
 */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include "sensor_port_simulated.h"

#include <stddef.h>
#include <string.h>

/******************************************************************************/
/*                              PRIVATE DEFINES                               */
/******************************************************************************/

/* --------------------------- SIMULATION DEFINES --------------------------- */

#define SIM_US_PER_TURN UINT32_C(1000000)  /* Demonstration ramp period. */
#define SIM_COUNTS_PER_TURN UINT32_C(4096) /* Number of distinct AS5600 raw positions. */
#define SIM_SHIFT_BYTE UINT32_C(8)         /* High register shift, independent of host byte order. */
#define SIM_LOW_OFFSET UINT32_C(1)         /* Low register follows its high byte. */
#define SIM_ZERO UINT32_C(0)               /* Empty count or initial time. */
#define SIM_TIMEOUT_MS UINT32_C(1)         /* Wait request used by the approved transport profile. */

/******************************************************************************/
/*                        PRIVATE FUNCTION PROTOTYPES                         */
/******************************************************************************/

static int32_t prv_open(void* context, const bench_config_t* config, sensor_port_lifecycle_t* lifecycle);
static int32_t prv_close(void* context, sensor_port_lifecycle_t* lifecycle);
static int32_t prv_transfer(void* context, const uint8_t* tx, uint8_t* rx, uint32_t length, uint32_t timeout_ms,
                            sensor_port_transfer_t* transfer);
static int64_t prv_now(const void* context);

/******************************************************************************/
/*                             PRIVATE VARIABLES                              */
/******************************************************************************/

/** \brief Immutable synchronous operations for the register backend. */
static const sensor_port_ops_t simulated_ops = {
    .open = prv_open,
    .close = prv_close,
    .transfer = prv_transfer,
    .now_us = prv_now,
};

/******************************************************************************/
/*                        PRIVATE FUNCTION DEFINITIONS                        */
/******************************************************************************/

/**
 * \brief           Start one backend session without opening a physical peripheral.
 * \param[in,out]   context: Caller-owned register backend.
 * \param[in]       config: Checked bench profile.
 * \param[out]      lifecycle: Reserved lifecycle report.
 * \return          Zero on success, otherwise a state or clock error.
 */
static int32_t prv_open(void* context, const bench_config_t* config, sensor_port_lifecycle_t* lifecycle)
{
    sensor_port_simulated_t* backend = (sensor_port_simulated_t*)context;
    int64_t now_us = SIM_ZERO;
    int32_t ret = 0;

    /* Require a prepared backend and lifecycle storage. */
    if ((backend == NULL) || (config == NULL) || (lifecycle == NULL))
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* Guard against duplicate ownership. */
    if ((ret == 0) && (backend->opened == TRUE))
    {
        ret = BENCH_ERROR_STATE;
    }

    /* Set the ramp origin without altering registers supplied by a scripted caller. */
    if (ret == 0)
    {
        now_us = backend->clock(backend->clock_context);
        if (now_us < SIM_ZERO)
        {
            ret = BENCH_ERROR_TIMING;
        }
    }

    /* Admit transport once the model has a usable clock. */
    if (ret == 0)
    {
        backend->origin_us = (uint64_t)now_us;
        backend->attempts = SIM_ZERO;
        backend->opened = TRUE;
    }

    return ret;
}

/**
 * \brief           Close the simulated register session.
 * \param[in,out]   context: Caller-owned register backend.
 * \param[out]      lifecycle: Reserved lifecycle report.
 * \return          Zero on success, otherwise an argument error.
 */
static int32_t prv_close(void* context, sensor_port_lifecycle_t* lifecycle)
{
    sensor_port_simulated_t* backend = (sensor_port_simulated_t*)context;
    int32_t ret = 0;

    /* Validate storage before updating the simulated session. */
    if ((backend == NULL) || (lifecycle == NULL))
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* No resources are retained after close. */
    if (ret == 0)
    {
        backend->opened = FALSE;
        *lifecycle = (sensor_port_lifecycle_t){.cleanup_required = FALSE};
    }

    return ret;
}

/**
 * \brief           Read the standalone clock supplied at binding.
 * \param[in]       context: Backend containing the immutable clock binding.
 * \return          Signed clock sample, including a negative error indication.
 */
static int64_t prv_now(const void* context)
{
    const sensor_port_simulated_t* backend = (const sensor_port_simulated_t*)context;
    int64_t now_us = backend->clock(backend->clock_context);

    return now_us;
}

/**
 * \brief           Model one synchronous register read and optional injected fault.
 * \param[in,out]   context: Static register backend.
 * \param[in]       tx: AS5600 register pointer.
 * \param[out]      rx: Destination for the register bytes.
 * \param[in]       length: Number of successive bytes requested.
 * \param[in]       timeout_ms: Approved transport wait parameter.
 * \param[out]      transfer: Transfer outcome for the port.
 * \return          Zero on success, otherwise a project error.
 */
static int32_t prv_transfer(void* context, const uint8_t* tx, uint8_t* rx, uint32_t length, uint32_t timeout_ms,
                            sensor_port_transfer_t* transfer)
{
    sensor_port_simulated_t* backend = (sensor_port_simulated_t*)context;
    uint64_t ramp_time_us = SIM_ZERO;
    int64_t now_us = SIM_ZERO;
    uint32_t angle = SIM_ZERO;
    int32_t ret = 0;

    /* Validate transport storage and the range of registers before any read. */
    if ((backend == NULL) || (tx == NULL) || (rx == NULL) || (transfer == NULL) || (length == SIM_ZERO) ||
        (*tx >= SENSOR_SIM_REGISTER_COUNT) || (length > (SENSOR_SIM_REGISTER_COUNT - *tx)) ||
        (timeout_ms != SIM_TIMEOUT_MS))
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* Reject requests after close. */
    if ((ret == 0) && (backend->opened == FALSE))
    {
        transfer->cause = SENSOR_PORT_CAUSE_STATE;
        ret = BENCH_ERROR_STATE;
    }

    /* Include failed attempts in the deterministic transaction count. */
    if (ret == 0)
    {
        if (backend->attempts < UINT32_MAX)
        {
            ++backend->attempts;
        }

        /* A scripted fault affects exactly its selected register pointer. */
        if ((*tx == backend->fault_register) && (backend->fault_cause != SENSOR_PORT_CAUSE_NONE))
        {
            transfer->cause = backend->fault_cause;
            switch (backend->fault_cause)
            {
                case SENSOR_PORT_CAUSE_BACKEND_TIMEOUT:
                    ret = BENCH_ERROR_TIMEOUT;
                    break;
                case SENSOR_PORT_CAUSE_NO_MEMORY:
                    ret = BENCH_ERROR_NO_MEMORY;
                    break;
                default:
                    ret = BENCH_ERROR_IO;
                    break;
            }
        }
    }

    /* For the demonstration, derive the register pair from one turn of bounded clock phase. */
    if ((ret == 0) && (*tx == SENSOR_SIM_REG_RAW) && (backend->automatic_angle == TRUE))
    {
        now_us = prv_now(backend);
        if ((now_us < SIM_ZERO) || ((uint64_t)now_us < backend->origin_us))
        {
            transfer->cause = SENSOR_PORT_CAUSE_CLOCK;
            ret = BENCH_ERROR_TIMING;
        }
        else
        {
            ramp_time_us = ((uint64_t)now_us - backend->origin_us) % SIM_US_PER_TURN;
            angle = (uint32_t)((ramp_time_us * SIM_COUNTS_PER_TURN) / SIM_US_PER_TURN);
            backend->registers[SENSOR_SIM_REG_RAW] = (uint8_t)(angle >> SIM_SHIFT_BYTE);
            backend->registers[SENSOR_SIM_REG_RAW + SIM_LOW_OFFSET] = (uint8_t)angle;
        }
    }

    /* Use AS5600 register byte order independently of platform alignment and endianness. */
    if (ret == 0)
    {
        (void)memcpy(rx, &backend->registers[*tx], length);
        transfer->received = length;
    }

    return ret;
}

/******************************************************************************/
/*                        PUBLIC FUNCTION DEFINITIONS                         */
/******************************************************************************/

/**
 * \brief           Bind the static backend before any read or task launch.
 * \param[in,out]   port: Unbound synchronous port storage.
 * \param[in,out]   backend: Register model reserved for this port.
 * \param[in]       clock: Clock in the same domain as acquisition and readers.
 * \param[in]       clock_context: Optional independently owned clock context.
 * \return          Zero on success, otherwise a binding error.
 */
int32_t sensor_port_simulated_bind(sensor_port_t* port, sensor_port_simulated_t* backend, sensor_port_clock_fn clock,
                                   const void* clock_context)
{
    int32_t ret = 0;

    /* Require storage and a clock before establishing operation callbacks. */
    if ((port == NULL) || (backend == NULL) || (clock == NULL))
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* A live backend cannot be rebound to another port or clock. */
    if ((ret == 0) && (backend->clock != NULL))
    {
        ret = BENCH_ERROR_STATE;
    }

    /* Let the common transport check its own storage lifecycle. */
    if (ret == 0)
    {
        ret = sensor_port_bind(port, &simulated_ops, backend);
    }

    /* Commit the callback data only after successful binding. */
    if (ret == 0)
    {
        backend->clock = clock;
        backend->clock_context = clock_context;
    }

    return ret;
}

