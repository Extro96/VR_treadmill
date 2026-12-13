/**
 * \file            angle_sensor.c
 * \brief           Read-only AS5600 acquisition and phased diagnostics.
 */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include "angle_sensor.h"

#include <stddef.h>

/******************************************************************************/
/*                              PRIVATE DEFINES                               */
/******************************************************************************/

/* -------------------------- AS5600 REGISTER DEFINES ------------------------ */

#define ANGLE_SENSOR_STATUS_REG ((uint8_t)0x0B)    /* Magnetic status byte. */
#define ANGLE_SENSOR_RAW_REG ((uint8_t)0x0C)       /* High byte of raw angle. */
#define ANGLE_SENSOR_GAIN_REG ((uint8_t)0x1A)      /* Automatic gain byte. */
#define ANGLE_SENSOR_MAGNITUDE_REG ((uint8_t)0x1B) /* High byte of magnitude. */
#define ANGLE_SENSOR_HIGH_MASK ((uint8_t)0x0F)     /* Significant bits of high register byte. */
#define ANGLE_SENSOR_HIGH_SHIFT ((uint8_t)8)       /* Position of the high register byte. */
#define ANGLE_SENSOR_FIRST_BYTE ((uint32_t)0)      /* First byte of any register read. */
#define ANGLE_SENSOR_SECOND_BYTE ((uint32_t)1)     /* Second byte in a two-byte register read. */
#define ANGLE_SENSOR_BYTE_LENGTH ((uint32_t)1)     /* Read length of a single-byte register. */
#define ANGLE_SENSOR_WORD_LENGTH ((uint32_t)2)     /* Read length of a paired register. */

/* -------------------------- DIAGNOSTIC PHASE DEFINES ------------------------ */

#define ANGLE_SENSOR_STEP_IDLE ((uint8_t)0)        /* Wait for the next STATUS cycle. */
#define ANGLE_SENSOR_STEP_STATUS ((uint8_t)1)      /* Attempt magnetic status. */
#define ANGLE_SENSOR_STEP_GAIN ((uint8_t)2)        /* Attempt gain for this cycle. */
#define ANGLE_SENSOR_STEP_MAGNITUDE ((uint8_t)3)   /* Attempt magnitude for this cycle. */
#define ANGLE_SENSOR_EMPTY_REGISTER ((uint8_t)0)   /* Cleared register value for absent data. */
#define ANGLE_SENSOR_EMPTY_MAGNITUDE ((uint16_t)0) /* Cleared magnitude for absent data. */

/* ------------------------------ TIMING DEFINES ----------------------------- */

#define ANGLE_SENSOR_CLOCK_ORIGIN ((uint64_t)0)         /* Earliest valid elapsed time. */
#define ANGLE_SENSOR_NO_DEADLINE UINT64_MAX             /* Startup STATUS occurs outside an acquisition slot. */
#define ANGLE_SENSOR_CLOCK_LIMIT ((uint64_t)INT64_MAX)  /* Timestamp limit of the signed backend clock. */
#define ANGLE_SENSOR_COMPUTE_MARGIN_US ((uint32_t)1000) /* Reserve for calculation and admission overhead. */
#define ANGLE_SENSOR_SLOT_US (SENSOR_PORT_MAX_DURATION_US + ANGLE_SENSOR_COMPUTE_MARGIN_US) /* Required free time. */

/* ------------------------------ RESULT DEFINES ----------------------------- */

#define ANGLE_SENSOR_SUCCESS ((int32_t)0) /* Operation completed successfully. */

/******************************************************************************/
/*                        PRIVATE FUNCTION DEFINITIONS                        */
/******************************************************************************/

/**
 * \brief           Decode the AS5600 magnetic field health bits.
 * \param[in]       status: Raw STATUS register.
 * \param[out]      magnet_ok: Whether field strength qualifies motion.
 * \return          `0` on success, otherwise a project error.
 */
static int32_t prv_decode_diagnostics(uint8_t status, bool* magnet_ok)
{
    int32_t ret = 0;

    /* Require a destination for the decoded magnetic health. */
    if (magnet_ok == NULL)
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* Ignore reserved bits and require a detected magnet with neither field limit asserted. */
    if (ret == 0)
    {
        *magnet_ok =
            ((status & (ANGLE_SENSOR_MD_MASK | ANGLE_SENSOR_ML_MASK | ANGLE_SENSOR_MH_MASK)) == ANGLE_SENSOR_MD_MASK);
    }

    return ret;
}

/**
 * \brief           Decode an AS5600 high-then-low, twelve-bit register pair.
 * \param[in]       bytes: Two consecutive bytes in register order.
 * \return          Raw twelve-bit value.
 */
static uint16_t prv_decode_pair(const uint8_t* bytes)
{
    uint16_t high = (uint16_t)(bytes[ANGLE_SENSOR_FIRST_BYTE] & ANGLE_SENSOR_HIGH_MASK);
    uint16_t value = (uint16_t)((high << ANGLE_SENSOR_HIGH_SHIFT) | bytes[ANGLE_SENSOR_SECOND_BYTE]);

    return value;
}

/**
 * \brief           Invalidate both optional fields together.
 * \param[in,out]   diagnostic: Cached diagnostic values.
 */
static void prv_clear_quality(sensor_diagnostic_t* diagnostic)
{
    /* Ensure no old register data accompanies a group being replaced. */
    diagnostic->quality_present = FALSE;
    diagnostic->automatic_gain = ANGLE_SENSOR_EMPTY_REGISTER;
    diagnostic->magnitude = ANGLE_SENSOR_EMPTY_MAGNITUDE;
    diagnostic->quality_time_us = ANGLE_SENSOR_CLOCK_ORIGIN;
}

/**
 * \brief           Record a new clock observation in the owner's local sequence.
 * \param[in,out]   sensor: Sensor context.
 * \param[in]       now_us: New clock reading.
 * \return          `0` if the observation is monotonic, otherwise a timing error.
 */
static int32_t prv_record_time(angle_sensor_t* sensor, uint64_t now_us)
{
    int32_t ret = 0;

    /* Equal readings are allowed at microsecond resolution. */
    if ((sensor->time_present == TRUE) && (now_us < sensor->last_time_us))
    {
        ret = BENCH_ERROR_TIMING;
    }

    /* A failed clock comparison must leave the previously known time intact. */
    if (ret == 0)
    {
        sensor->last_time_us = now_us;
        sensor->time_present = TRUE;
    }

    return ret;
}

/**
 * \brief           Admit an observed transfer interval in the sensor clock sequence.
 * \param[in,out]   sensor: Sensor context.
 * \param[in]       next_sample_us: Exclusive slot boundary or the startup sentinel.
 * \param[in,out]   now_us: Diagnostic projection time advanced when measurable.
 * \return          `0` on success, otherwise a timing, overflow or clock error.
 */
static int32_t prv_check_finish(angle_sensor_t* sensor, uint64_t next_sample_us, uint64_t* now_us)
{
    const sensor_port_attempt_t* attempt = &sensor->port->last;
    int32_t ret = 0;

    /* A representable interval must begin at or after the owner's prior observation. */
    if ((attempt->duration_present == TRUE) && (sensor->time_present == TRUE) &&
        ((attempt->end_us - attempt->duration_us) < sensor->last_time_us))
    {
        ret = BENCH_ERROR_TIMING;
    }

    /* An independently valid end time can age diagnostics even if the interval is too long. */
    if ((ret == 0) && ((attempt->duration_present == TRUE) || (attempt->timing_error == BENCH_ERROR_OVERFLOW)))
    {
        ret = prv_record_time(sensor, attempt->end_us);

        /* Propagate the end before applying the deadline to this transfer. */
        if (ret == 0)
        {
            *now_us = attempt->end_us;
        }
    }

    /* Reject a transfer ending at or beyond the next acquisition deadline. */
    if ((ret == 0) && (attempt->end_present == TRUE) && (attempt->end_us >= next_sample_us))
    {
        ret = BENCH_ERROR_TIMING;
    }

    /* A transaction needs a full interval to supply an angle or diagnostic result. */
    if ((ret == 0) && (attempt->duration_present == FALSE))
    {
        ret = (attempt->timing_error == ANGLE_SENSOR_SUCCESS) ? BENCH_ERROR_TIMING : attempt->timing_error;
    }

    return ret;
}

/**
 * \brief           Start one STATUS-led cycle using its actual admission time.
 * \param[in,out]   sensor: Sensor context.
 * \param[in]       now_us: Observed cycle admission time.
 * \return          `0` on success, otherwise an overflow error.
 */
static int32_t prv_start_cycle(angle_sensor_t* sensor, uint64_t now_us)
{
    int32_t ret = 0;

    /* Require the next due time to fit the domain of the bound clock. */
    if (sensor->config->diagnostic_period_us > (ANGLE_SENSOR_CLOCK_LIMIT - now_us))
    {
        ret = BENCH_ERROR_OVERFLOW;
    }

    /* Discard incomplete optional data and make STATUS the first transaction. */
    if (ret == 0)
    {
        sensor->next_cycle_us = now_us + sensor->config->diagnostic_period_us;
        sensor->step = ANGLE_SENSOR_STEP_STATUS;
        sensor->pending_gain = ANGLE_SENSOR_EMPTY_REGISTER;
        prv_clear_quality(&sensor->diagnostic);
    }

    return ret;
}

/**
 * \brief           Commit one phase from an admissible diagnostic transfer.
 * \param[in,out]   sensor: Sensor context whose bytes contain the accepted data.
 * \param[in]       step: Phase that completed.
 * \param[in]       end_us: Accepted completion time.
 * \return          `0` on success, otherwise a project error.
 */
static int32_t prv_accept_diagnostic(angle_sensor_t* sensor, uint8_t step, uint64_t end_us)
{
    int32_t ret = 0;

    /* Update only the diagnostic fields owned by the completed phase. */
    switch (step)
    {
        case ANGLE_SENSOR_STEP_STATUS:
            /* Publish the newly observed STATUS immediately and schedule gain. */
            sensor->diagnostic.status = sensor->bytes[ANGLE_SENSOR_FIRST_BYTE];
            sensor->diagnostic.status_time_us = end_us;
            sensor->diagnostic.status_present = TRUE;
            sensor->step = ANGLE_SENSOR_STEP_GAIN;
            ret = prv_decode_diagnostics(sensor->diagnostic.status, &sensor->diagnostic.magnet_ok);
            break;

        case ANGLE_SENSOR_STEP_GAIN:
            /* Retain gain privately until magnitude from the same cycle succeeds. */
            sensor->pending_gain = sensor->bytes[ANGLE_SENSOR_FIRST_BYTE];
            sensor->step = ANGLE_SENSOR_STEP_MAGNITUDE;
            break;

        case ANGLE_SENSOR_STEP_MAGNITUDE:
            /* Publish the matched gain and magnitude with the latter's completion time. */
            sensor->diagnostic.automatic_gain = sensor->pending_gain;
            sensor->diagnostic.magnitude = prv_decode_pair(sensor->bytes);
            sensor->diagnostic.quality_time_us = end_us;
            sensor->diagnostic.quality_present = TRUE;
            break;

        default:
            /* An idle or invalid phase cannot commit a diagnostic result. */
            ret = BENCH_ERROR_STATE;
            break;
    }

    return ret;
}

/**
 * \brief           Check whether one diagnostic transfer fits before the next RAW deadline.
 * \param[in]       next_sample_us: Exclusive RAW deadline.
 * \param[in]       now_us: Validated current time.
 * \return          `TRUE` if the existing diagnostic reserve is available.
 */
static bool prv_has_diagnostic_budget(uint64_t next_sample_us, uint64_t now_us)
{
    bool available = (next_sample_us > now_us) && ((next_sample_us - now_us) >= ANGLE_SENSOR_SLOT_US);

    return available;
}

/**
 * \brief           Attempt one due diagnostic phase within the given slot.
 * \param[in,out]   sensor: Sensor context.
 * \param[in]       next_sample_us: Exclusive acquisition deadline or the startup sentinel.
 * \param[in,out]   now_us: Current clock reading, advanced after a timed transfer.
 * \return          `0` on success or when no phase is due, otherwise a project error.
 */
static int32_t prv_update_diagnostic(angle_sensor_t* sensor, uint64_t next_sample_us, uint64_t* now_us)
{
    uint32_t length = ANGLE_SENSOR_BYTE_LENGTH;
    int32_t finish_error = ANGLE_SENSOR_SUCCESS;
    int32_t ret = 0;
    uint8_t step = ANGLE_SENSOR_STEP_IDLE;
    uint8_t address = ANGLE_SENSOR_STATUS_REG;

    /* Each new cycle displaces any optional work remaining from its predecessor. */
    if (*now_us >= sensor->next_cycle_us)
    {
        ret = prv_start_cycle(sensor, *now_us);
    }

    /* Once selected, consume the phase even if the read fails. */
    if ((ret == 0) && (sensor->step != ANGLE_SENSOR_STEP_IDLE))
    {
        step = sensor->step;
        sensor->step = ANGLE_SENSOR_STEP_IDLE;

        /* Prioritize STATUS and invalidate its previous publication before trying a replacement. */
        if (step == ANGLE_SENSOR_STEP_STATUS)
        {
            sensor->diagnostic.status = ANGLE_SENSOR_EMPTY_REGISTER;
            sensor->diagnostic.status_time_us = ANGLE_SENSOR_CLOCK_ORIGIN;
            sensor->diagnostic.status_present = FALSE;
            sensor->diagnostic.magnet_ok = FALSE;
        }
        else if (step == ANGLE_SENSOR_STEP_GAIN)
        {
            /* Gain is the first half of the optional group. */
            address = ANGLE_SENSOR_GAIN_REG;
        }
        else
        {
            /* Magnitude is read as a high and low byte in a single transaction. */
            address = ANGLE_SENSOR_MAGNITUDE_REG;
            length = ANGLE_SENSOR_WORD_LENGTH;
        }

        /* Measure one transfer and apply its independent end-of-slot check. */
        ret = sensor_port_read_registers(sensor->port, address, sensor->bytes, length, sensor->config->bus_timeout_us);
        finish_error = prv_check_finish(sensor, next_sample_us, now_us);

        /* Prefer the deadline fault when the timer proves the slot ended during the call. */
        if ((sensor->port->last.end_present == TRUE) && (sensor->port->last.end_us >= next_sample_us))
        {
            ret = BENCH_ERROR_TIMING;
        }
        else if (ret == 0)
        {
            /* A successful transfer still requires an admissible clock interval. */
            ret = finish_error;
        }
    }

    /* Publish the phase only when both transport and scheduling checks succeeded. */
    if ((ret == 0) && (step != ANGLE_SENSOR_STEP_IDLE))
    {
        ret = prv_accept_diagnostic(sensor, step, *now_us);
    }

    return ret;
}

/**
 * \brief           Project read-only diagnostic evidence with current magnetic freshness.
 * \param[in]       sensor: Sensor context with cached diagnostics.
 * \param[in]       now_us: Latest usable clock reading in this call.
 * \param[out]      diagnostic: Projection for this call.
 */
static void prv_project_diagnostic(const angle_sensor_t* sensor, uint64_t now_us, sensor_diagnostic_t* diagnostic)
{
    /* Keep the raw STATUS observation for inspection while qualifying only fresh data. */
    *diagnostic = sensor->diagnostic;

    /* Check ordering before subtraction and retain an inclusive maximum age. */
    if ((diagnostic->status_present == FALSE) || (now_us < diagnostic->status_time_us) ||
        ((now_us - diagnostic->status_time_us) > sensor->config->diagnostic_max_age_us))
    {
        diagnostic->magnet_ok = FALSE;
    }
}

/******************************************************************************/
/*                        PUBLIC FUNCTION DEFINITIONS                         */
/******************************************************************************/

/**
 * \brief           Associate a sensor with its port and attempt the first STATUS read.
 * \param[out]      sensor: Caller-owned sensor context to reset and initialize.
 * \param[in,out]   port: Open transport owned by the caller.
 * \param[in]       config: Immutable profile, identical to the configuration used by the port.
 * \return          `0` on success, otherwise a configuration or operational error.
 */
int32_t angle_sensor_init(angle_sensor_t* sensor, sensor_port_t* port, const bench_config_t* config)
{
    uint64_t now_us = ANGLE_SENSOR_CLOCK_ORIGIN;
    int32_t ret = 0;

    /* Validate the sensor context and the relationship of the scheduler periods. */
    if ((sensor == NULL) || (config == NULL) || (config->sample_period_us < ANGLE_SENSOR_SLOT_US) ||
        (config->diagnostic_period_us < config->sample_period_us) ||
        (config->diagnostic_max_age_us < config->diagnostic_period_us))
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* Reset all prior cached state even if explicit reinitialization will fail. */
    if (sensor != NULL)
    {
        *sensor = (angle_sensor_t){.initialized = FALSE};
    }

    /* Require an open port using this exact immutable profile before any STATUS read. */
    if (ret == 0)
    {
        ret = sensor_port_check_config(port, config);
    }

    /* Operational read failures leave the structurally valid association in place. */
    if (ret == 0)
    {
        sensor->port = port;
        sensor->config = config;
        sensor->initialized = TRUE;
        ret = sensor_port_now_us(port, &now_us);
    }

    /* Establish the owner's initial time before asking for the first STATUS. */
    if (ret == 0)
    {
        ret = prv_record_time(sensor, now_us);
    }

    /* Startup is outside periodic acquisition, so STATUS has no angle deadline yet. */
    if (ret == 0)
    {
        ret = prv_update_diagnostic(sensor, ANGLE_SENSOR_NO_DEADLINE, &now_us);
    }

    return ret;
}

/**
 * \brief           Read one raw angle sample independent of magnetic status.
 * \param[in,out]   sensor: Initialized sensor context.
 * \param[out]      sample: Cleared on failure, filled with a timed raw value on success.
 * \return          `0` on success, otherwise a project error.
 */
int32_t angle_sensor_read_sample(angle_sensor_t* sensor, sensor_sample_t* sample)
{
    uint64_t end_us = ANGLE_SENSOR_CLOCK_ORIGIN;
    int32_t ret = 0;

    /* Clear the caller's previous output before evaluating the state of the sensor. */
    if (sample != NULL)
    {
        *sample = (sensor_sample_t){.valid = FALSE};
    }

    /* Separate missing arguments from an unavailable sensor. */
    if ((ret == 0) && ((sensor == NULL) || (sample == NULL)))
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* Require successful structural initialization for the current port session. */
    if ((ret == 0) && (sensor->initialized == FALSE))
    {
        ret = BENCH_ERROR_STATE;
    }

    /* Read only RAW_ANGLE and its adjacent low byte with a repeated START. */
    if (ret == 0)
    {
        ret = sensor_port_read_registers(sensor->port, ANGLE_SENSOR_RAW_REG, sensor->bytes, ANGLE_SENSOR_WORD_LENGTH,
                                         sensor->config->bus_timeout_us);
    }

    /* Check the new interval against earlier observations on this acquisition owner. */
    if (ret == 0)
    {
        ret = prv_check_finish(sensor, ANGLE_SENSOR_NO_DEADLINE, &end_us);
    }

    /* Publish only the admitted raw count, including zero, and its measured timing. */
    if (ret == 0)
    {
        sample->sample_us = end_us;
        sample->bus_duration_us = sensor->port->last.duration_us;
        sample->raw_angle = prv_decode_pair(sensor->bytes);
        sample->valid = TRUE;
    }

    return ret;
}

/**
 * \brief           Refresh at most one scheduled diagnostic register and project the available data.
 * \param[in,out]   sensor: Initialized sensor context.
 * \param[in]       next_sample_us: Absolute next angle deadline in the transport clock domain.
 * \param[out]      diagnostic: Presentation of cached fields with current magnetic qualification.
 * \return          `0` on success or budget deferral, otherwise a project error.
 */
int32_t angle_sensor_read_diagnostics(angle_sensor_t* sensor, uint64_t next_sample_us, sensor_diagnostic_t* diagnostic)
{
    int32_t ret = 0;

    /* Keep legacy callers on the original clock sequence. */
    if (ret == 0)
    {
        ret = angle_sensor_read_diagnostics_with_prepare(sensor, next_sample_us, diagnostic, NULL, NULL);
    }

    return ret;
}

/**
 * \brief           Prepare and execute at most one diagnostic phase in the existing slot reserve.
 * \param[in,out]   sensor: Initialized sensor context.
 * \param[in]       next_sample_us: Absolute next angle deadline in the transport clock domain.
 * \param[out]      diagnostic: Presentation of cached fields with current magnetic qualification.
 * \param[in]       prepare: Optional bounded owner callback run before transfer admission.
 * \param[in]       prepare_context: Standalone context borrowed by the callback for this call.
 * \return          `0` on success, cancellation, or budget deferral, otherwise a project error.
 */
int32_t angle_sensor_read_diagnostics_with_prepare(angle_sensor_t* sensor, uint64_t next_sample_us,
                                                   sensor_diagnostic_t* diagnostic, angle_sensor_prepare_fn prepare,
                                                   const void* prepare_context)
{
    uint64_t now_us = ANGLE_SENSOR_CLOCK_ORIGIN;
    uint64_t post_wait_us = ANGLE_SENSOR_CLOCK_ORIGIN;
    int32_t ret = 0;
    bool time_available = FALSE;
    bool admitted = TRUE;

    /* Clear the caller's projection before evaluating arguments and time. */
    if (diagnostic != NULL)
    {
        *diagnostic = (sensor_diagnostic_t){.magnet_ok = FALSE};
    }

    /* Check both pointers and reject deadlines outside the signed clock domain. */
    if ((ret == 0) && ((sensor == NULL) || (diagnostic == NULL) || (next_sample_us > ANGLE_SENSOR_CLOCK_LIMIT)))
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* Use only the configuration associated with this sensor and the ready port. */
    if ((ret == 0) && (sensor->initialized == FALSE))
    {
        ret = BENCH_ERROR_STATE;
    }

    /* Observe time after the raw sample so admission reflects actual remaining budget. */
    if (ret == 0)
    {
        ret = sensor_port_check_config(sensor->port, sensor->config);
    }

    /* Obtain time separately from the I2C operation. */
    if (ret == 0)
    {
        ret = sensor_port_now_us(sensor->port, &now_us);
    }

    /* Check progression against this owner's last observation. */
    if (ret == 0)
    {
        ret = prv_record_time(sensor, now_us);
        time_available = (ret == 0);
    }

    /* Prepare only a due phase whose initial slot can accommodate the transfer. */
    if ((ret == 0) && ((now_us >= sensor->next_cycle_us) || (sensor->step != ANGLE_SENSOR_STEP_IDLE)) &&
        (prv_has_diagnostic_budget(next_sample_us, now_us) == TRUE))
    {
        /* Charge preparation to the slot and confirm progression before spending the reserve. */
        if ((ret == 0) && (prepare != NULL))
        {
            admitted = prepare(prepare_context);
            ret = sensor_port_now_us(sensor->port, &post_wait_us);
        }

        /* Project at the new time only if it follows the last admitted observation. */
        if ((ret == 0) && (prepare != NULL))
        {
            ret = prv_record_time(sensor, post_wait_us);
            if (ret == 0)
            {
                now_us = post_wait_us;
            }
        }

        /* Preserve the pending phase and cache until the post-wait slot passes admission. */
        if ((ret == 0) && (admitted == TRUE) && (prv_has_diagnostic_budget(next_sample_us, now_us) == TRUE))
        {
            ret = prv_update_diagnostic(sensor, next_sample_us, &now_us);
        }
    }

    /* Project valid cached evidence even when a diagnostic phase reported an error. */
    if (time_available == TRUE)
    {
        prv_project_diagnostic(sensor, now_us, diagnostic);
    }

    return ret;
}

