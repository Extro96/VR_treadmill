/**
 * \file            bench_console.c
 * \brief           Fixed-memory console encoding and one SDF1 frame per service call.
 */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include "bench_console.h"

#include <stddef.h>
#include <string.h>

/******************************************************************************/
/*                              PRIVATE DEFINES                               */
/******************************************************************************/

/* ----------------------------- TIMING DEFINES ----------------------------- */

#define CONSOLE_REPORT_US UINT32_C(1000000)       /* Minimum spacing of report attempts. */
#define CONSOLE_CLOCK_LIMIT ((uint64_t)INT64_MAX) /* Largest readable monotonic clock. */

/* ---------------------------- ENCODING DEFINES ---------------------------- */

#define CONSOLE_ZERO UINT32_C(0)           /* Empty length or unsupplied numeric value. */
#define CONSOLE_BYTE UINT32_C(1)           /* One emitted byte or text terminator. */
#define CONSOLE_RADIX UINT32_C(10)         /* Decimal value encoding. */
#define CONSOLE_SPEED_VALID UINT32_C(2)    /* Motion mask bit for velocity. */
#define CONSOLE_ACCEL_VALID UINT32_C(4)    /* Motion mask bit for acceleration. */
#define CONSOLE_RAW_CAUSE_MAX UINT32_C(11) /* Highest defined cause in the bounded decimal field. */
#define CONSOLE_UNSIGNED(ctx, key, value)  /* Append a labeled unsigned value. */                                      \
    do                                                                                                                 \
    {                                                                                                                  \
        prv_append((ctx), (key), (uint32_t)sizeof(key) - CONSOLE_BYTE);                                                \
        prv_unsigned((ctx), (uint64_t)(value));                                                                        \
    } while (0)
#define CONSOLE_SIGNED(ctx, key, value) /* Append a labeled signed value. */                                           \
    do                                                                                                                 \
    {                                                                                                                  \
        prv_append((ctx), (key), (uint32_t)sizeof(key) - CONSOLE_BYTE);                                                \
        prv_signed((ctx), (value));                                                                                    \
    } while (0)

_Static_assert(SENSOR_PORT_CAUSE_NONE == CONSOLE_ZERO && SENSOR_PORT_CAUSE_CLOCK == CONSOLE_RAW_CAUSE_MAX,
               "RAW cause values must match the approved console field");

/******************************************************************************/
/*                        PRIVATE FUNCTION DEFINITIONS                        */
/******************************************************************************/

/**
 * \brief           Append bytes to the private record with an exact capacity check.
 * \param[in,out]   console: Service-owned record storage.
 * \param[in]       bytes: Source bytes.
 * \param[in]       length: Number of bytes, excluding any NUL terminator.
 */
static void prv_append(bench_console_t* console, const void* bytes, uint32_t length)
{
    /* Reject oversized records rather than emitting a truncated frame sequence. */
    if (length > (BENCH_SENSOR_RECORD_BYTES - console->record_length))
    {
        console->truncated = TRUE;
    }
    else if (console->truncated == FALSE)
    {
        (void)memcpy(&console->record[console->record_length], bytes, length);
        console->record_length += length;
    }
}

/**
 * \brief           Append one decimal integer without allocation.
 * \param[in,out]   console: Service-owned record storage.
 * \param[in]       value: Unsigned integer to emit.
 */
static void prv_unsigned(bench_console_t* console, uint64_t value)
{
    uint32_t count = CONSOLE_ZERO;

    /* Build the least significant digits first, with at least one digit for zero. */
    for (count = BENCH_CONSOLE_DECIMAL_DIGITS;
         (count > CONSOLE_ZERO) && ((count == BENCH_CONSOLE_DECIMAL_DIGITS) || (value > CONSOLE_ZERO));)
    {
        --count;
        console->digits[count] = (uint8_t)((uint8_t)'0' + (uint8_t)(value % CONSOLE_RADIX));
        value /= CONSOLE_RADIX;
    }

    /* Append the suffix containing only significant digits. */
    prv_append(console, &console->digits[count], BENCH_CONSOLE_DECIMAL_DIGITS - count);
}

/**
 * \brief           Append a signed derivative without overflowing its magnitude.
 * \param[in,out]   console: Service-owned record storage.
 * \param[in]       value: Signed 32-bit integer.
 */
static void prv_signed(bench_console_t* console, int32_t value)
{
    uint64_t magnitude = CONSOLE_ZERO;

    /* Widen before negating the most negative representable derivative. */
    if (value < (int32_t)CONSOLE_ZERO)
    {
        prv_append(console, "-", CONSOLE_BYTE);
        magnitude = (uint64_t) - (int64_t)value;
    }
    else
    {
        magnitude = (uint64_t)value;
    }

    /* Use the same bounded decimal encoder for either sign. */
    prv_unsigned(console, magnitude);
}

/**
 * \brief           Project one coherent snapshot into the approved printable record.
 * \param[in,out]   console: Service context holding a private copy.
 * \return          Zero for a complete record, otherwise an invalid cause or capacity error.
 */
static int32_t prv_format(bench_console_t* console)
{
    const bench_snapshot_t* view = &console->snapshot;
    uint32_t raw_cause = (uint32_t)view->raw_attempt.cause;
    uint32_t motion_valid = (uint32_t)view->rotation.angle_valid;
    int32_t ret = 0;

    /* Reject out-of-domain enum values before encoding or emitting any portion of the record. */
    if (raw_cause > CONSOLE_RAW_CAUSE_MAX)
    {
        ret = BENCH_ERROR_RANGE;
    }

    /* Keep the SDF1 parser's SENSOR prefix stable for both source profiles. */
    if (ret == 0)
    {
        if (console->simulated == TRUE)
        {
            prv_append(console, "SENSOR bus=virtual source=simulated",
                       (uint32_t)sizeof("SENSOR bus=virtual source=simulated") - CONSOLE_BYTE);
        }
        else
        {
            prv_append(console, "SENSOR bus=i2c0 source=real",
                       (uint32_t)sizeof("SENSOR bus=i2c0 source=real") - CONSOLE_BYTE);
        }
    }

    /* Encode sample and STATUS dates, values, freshness and optional quality. */
    if (ret == 0)
    {
        CONSOLE_UNSIGNED(console, " boot=", view->boot_id);
        CONSOLE_UNSIGNED(console, " seq=", view->sequence);
        CONSOLE_UNSIGNED(console, " pub_us=", view->published_us);
        CONSOLE_UNSIGNED(console, " raw=", view->sample.raw_angle);
        CONSOLE_UNSIGNED(console, " raw_valid=", view->sample.valid);
        CONSOLE_UNSIGNED(console, " raw_us=", view->sample.sample_us);
        CONSOLE_UNSIGNED(console, " read_us=",
                         (view->raw_attempt.duration_present == TRUE) ? view->raw_attempt.duration_us : CONSOLE_ZERO);
        CONSOLE_UNSIGNED(console, " rt=", view->raw_attempt.duration_present);
        CONSOLE_UNSIGNED(console, " rc=", raw_cause);
        CONSOLE_SIGNED(console, " e=", view->raw_error);
        CONSOLE_UNSIGNED(console, " dt_us=", view->sample_interval_us);
        CONSOLE_UNSIGNED(console, " age_ok=", view->sample_age_present);
        CONSOLE_UNSIGNED(console, " age_us=", view->sample_age_us);
        CONSOLE_UNSIGNED(console, " status=", view->diagnostic.status);
        CONSOLE_UNSIGNED(console, " status_valid=", view->diagnostic.status_present);
        CONSOLE_UNSIGNED(console, " status_us=", view->diagnostic.status_time_us);
        CONSOLE_UNSIGNED(console, " diag_age_ok=", view->diagnostic_age_present);
        CONSOLE_UNSIGNED(console, " diag_age_us=", view->diagnostic_age_us);
        CONSOLE_UNSIGNED(console, " magnet_ok=", view->diagnostic.magnet_ok);
        CONSOLE_UNSIGNED(console, " quality_valid=", view->diagnostic.quality_present);
        CONSOLE_UNSIGNED(console, " agc=", view->diagnostic.automatic_gain);
        CONSOLE_UNSIGNED(console, " mag=", view->diagnostic.magnitude);
    }

    /* Encode motion, entry counts and locally observed resource measurements. */
    if (ret == 0)
    {
        /* Motion mask bits correspond to angle, speed and acceleration in increasing order. */
        motion_valid |= (view->rotation.speed_valid == TRUE) ? CONSOLE_SPEED_VALID : CONSOLE_ZERO;
        motion_valid |= (view->rotation.acceleration_valid == TRUE) ? CONSOLE_ACCEL_VALID : CONSOLE_ZERO;
        CONSOLE_UNSIGNED(console, " angle=", view->rotation.angle_mdeg);
        CONSOLE_SIGNED(console, " speed=", view->rotation.speed_mdeg_per_second);
        CONSOLE_SIGNED(console, " accel=", view->rotation.acceleration_mdeg_per_second_squared);
        CONSOLE_UNSIGNED(console, " motion_valid=", motion_valid);
        CONSOLE_UNSIGNED(console, " phase=", view->rotation.phase);
        CONSOLE_UNSIGNED(console, " phase_us=", view->phase_counts.last_phase_us);
        /* Phase counts follow BENCH_PHASE order, starting at STOPPED. */
        CONSOLE_UNSIGNED(console, " phases=", view->phase_counts.stopped);
        CONSOLE_UNSIGNED(console, ",", view->phase_counts.steady);
        CONSOLE_UNSIGNED(console, ",", view->phase_counts.accelerating);
        CONSOLE_UNSIGNED(console, ",", view->phase_counts.decelerating);
        CONSOLE_UNSIGNED(console, ",", view->phase_counts.reversing);
        CONSOLE_UNSIGNED(console, ",", view->phase_counts.invalid);
        CONSOLE_UNSIGNED(console, " bus_err=", view->counters.bus_error);
        CONSOLE_UNSIGNED(console, " diag_err=", view->counters.diagnostic_error);
        CONSOLE_UNSIGNED(console, " missed=", view->counters.missed_deadline);
        CONSOLE_UNSIGNED(console, " pub_drop=", view->counters.publish_drop);
        CONSOLE_UNSIGNED(console, " emit_drop=", console->emission.dropped);
        CONSOLE_UNSIGNED(console, " copy_us=", console->copy_us);
        CONSOLE_UNSIGNED(console, " console_us=", console->console_us);
        /* Stack reports acquisition then service; heap reports free, minimum and largest. */
        CONSOLE_UNSIGNED(console, " stack_free=", console->metrics.acquisition_stack_free);
        CONSOLE_UNSIGNED(console, ",", console->metrics.service_stack_free);
        CONSOLE_UNSIGNED(console, " heap=", console->metrics.heap_free);
        CONSOLE_UNSIGNED(console, ",", console->metrics.heap_min);
        CONSOLE_UNSIGNED(console, ",", console->metrics.heap_largest);

        /* Discard an incomplete record without emitting any frame. */
        if (console->truncated == TRUE)
        {
            ret = BENCH_ERROR_OVERFLOW;
        }
    }

    return ret;
}

/**
 * \brief           Measure elapsed wall time with saturation for optional diagnostics.
 * \param[in]       start_us: Checked start time.
 * \param[in]       end_us: Clock obtained after the operation.
 * \return          Elapsed microseconds or zero when time could not be measured.
 */
static uint32_t prv_elapsed(uint64_t start_us, int64_t end_us)
{
    uint64_t elapsed = CONSOLE_ZERO;

    /* This metric includes scheduler and SDK wait time. */
    if ((end_us >= CONSOLE_ZERO) && ((uint64_t)end_us >= start_us))
    {
        elapsed = (uint64_t)end_us - start_us;
    }

    return (elapsed <= UINT32_MAX) ? (uint32_t)elapsed : UINT32_MAX;
}

/**
 * \brief           Freeze a single snapshot for one report period.
 * \param[in,out]   app: Application with a service-owned console context.
 * \param[in]       now_us: Service invocation timestamp.
 * \return          Zero on success, otherwise the dropped record's error.
 */
static int32_t prv_capture(bench_app_t* app, uint64_t now_us)
{
    bench_console_t* console = app->console;
    int64_t copy_started_us = app->clock(app->clock_context);
    uint32_t copy_us = CONSOLE_ZERO;
    int32_t ret = 0;

    /* Advance report admission once and abandon any record that outlived it. */
    bench_sensor_frame_abandon(&console->emission);
    console->next_report_us = now_us + CONSOLE_REPORT_US;
    console->record_started_us = now_us;
    ++console->emission.sequence;
    console->record_length = CONSOLE_ZERO;
    console->truncated = FALSE;

    /* Take one copy attempt and release it before observing any other runtime metric. */
    ret = bench_snapshot_copy(app, &console->snapshot);

    /* Format from private storage only, with a bounded encoder. */
    if (ret == 0)
    {
        if (copy_started_us >= CONSOLE_ZERO)
        {
            copy_us = prv_elapsed((uint64_t)copy_started_us, app->clock(app->clock_context));
            if (copy_us > console->copy_us)
            {
                console->copy_us = copy_us;
            }
        }
        if (console->collect_metrics != NULL)
        {
            console->collect_metrics(&console->metrics);
        }
        ret = prv_format(console);
    }

    /* Commit an immutable record only after every field fits. */
    if (ret == 0)
    {
        console->emission.length = console->record_length;
    }
    else if (console->emission.dropped < UINT32_MAX)
    {
        /* There is no active frame state for a failed copy or formatter refusal. */
        ++console->emission.dropped;
    }

    return ret;
}

/******************************************************************************/
/*                        PUBLIC FUNCTION DEFINITIONS                         */
/******************************************************************************/

/**
 * \brief           Bind a statically reserved console before activating its owner.
 * \param[in,out]   console: Virgin console storage.
 * \param[in]       simulated: Whether the selected sensor source is virtual.
 * \param[in]       writer: One complete frame write operation.
 * \param[in]       collect_metrics: Optional service-only read-only metrics callback.
 * \return          Zero on success, otherwise an argument or state error.
 */
int32_t bench_console_init(bench_console_t* console, bool simulated, bench_sensor_frame_write_fn writer,
                           bench_console_metrics_fn collect_metrics)
{
    int32_t ret = 0;

    /* Require storage and a writer callback. */
    if ((console == NULL) || (writer == NULL))
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* Do not replace live service bindings. */
    if ((ret == 0) && (console->writer != NULL))
    {
        ret = BENCH_ERROR_STATE;
    }

    /* Reserve the source label and callback binding for this session. */
    if (ret == 0)
    {
        console->simulated = simulated;
        console->writer = writer;
        console->collect_metrics = collect_metrics;
    }

    return ret;
}

/**
 * \brief           Schedule the first report one existing period after controller startup.
 * \param[in,out]   app: Bound application before its service owner is released.
 * \param[in]       now_us: Current monotonic clock in the shared signed 64-bit domain.
 * \return          `0` on success, otherwise an argument, state, timing or overflow error.
 *
 * The controller calls this once before service activation. Afterwards only the
 * service owns the console. Rejection leaves every console field unchanged.
 * Without this call the first report remains immediately eligible.
 */
int32_t bench_console_arm_first_report(bench_app_t* app, uint64_t now_us)
{
    bench_console_t* console = NULL;
    int32_t ret = 0;

    /* Require the complete immutable application and console binding. */
    if ((app == NULL) || (app->console == NULL) || (app->clock == NULL) || (app->console->writer == NULL))
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* Shutdown closes startup admission as well as ordinary report admission. */
    if ((ret == 0) && (atomic_load_explicit(&app->copy_admission, memory_order_acquire) == CONSOLE_ZERO))
    {
        ret = BENCH_ERROR_STATE;
    }

    /* Reject a clock outside the shared domain or before an already checked call. */
    if ((ret == 0) && ((now_us > CONSOLE_CLOCK_LIMIT) || (now_us < app->console->last_call_us)))
    {
        ret = BENCH_ERROR_TIMING;
    }

    /* Validate addition in the signed clock domain before constructing the first deadline. */
    if ((ret == 0) && (CONSOLE_REPORT_US > (CONSOLE_CLOCK_LIMIT - now_us)))
    {
        ret = BENCH_ERROR_OVERFLOW;
    }

    /* An armed, previously called or in-flight console cannot be silently rescheduled. */
    if ((ret == 0) &&
        ((app->console->next_report_us != CONSOLE_ZERO) || (app->console->last_call_us != CONSOLE_ZERO) ||
         (app->console->emission.length != CONSOLE_ZERO) || (app->console->record_length != CONSOLE_ZERO)))
    {
        ret = BENCH_ERROR_STATE;
    }

    /* Transfer the first future deadline to the service without touching captured data or counters. */
    if (ret == 0)
    {
        console = app->console;
        console->last_call_us = now_us;
        console->next_report_us = now_us + CONSOLE_REPORT_US;
    }

    return ret;
}

/**
 * \brief           Admit at most one record per second and attempt one frame.
 * \param[in,out]   app: Prepared application used by its service owner.
 * \param[in]       now_us: Current monotonic service clock.
 * \return          Zero for progress or idle, otherwise the current drop or time error.
 */
int32_t bench_console_report(bench_app_t* app, uint64_t now_us)
{
    bench_console_t* console = NULL;
    int32_t ret = 0;

    /* Validate required bindings before touching a record or clock. */
    if ((app == NULL) || (app->console == NULL) || (app->clock == NULL) || (app->console->writer == NULL))
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* Stop admission applies even when a previously copied record still has frames. */
    if ((ret == 0) && (atomic_load_explicit(&app->copy_admission, memory_order_acquire) == CONSOLE_ZERO))
    {
        bench_sensor_frame_abandon(&app->console->emission);
        ret = BENCH_ERROR_STATE;
    }

    /* Refuse regressing time and deadlines outside the signed clock domain. */
    if ((ret == 0) && ((now_us < app->console->last_call_us) || (now_us > (CONSOLE_CLOCK_LIMIT - CONSOLE_REPORT_US))))
    {
        ret = BENCH_ERROR_TIMING;
    }

    /* Freeze a new periodic report only after its admission boundary. */
    if (ret == 0)
    {
        console = app->console;
        console->last_call_us = now_us;
        if (now_us >= console->next_report_us)
        {
            ret = prv_capture(app, now_us);
        }
    }

    /* Service one bounded frame; the UART VFS may wait inside the SDK for its lock or TX. */
    if ((ret == 0) && (console->emission.length > CONSOLE_ZERO))
    {
        ret = bench_sensor_frame_emit(&console->emission, console->record, console->frame, console->writer);

        /* Retain total wall time when the final fragment completes. */
        if ((ret == 0) && (console->emission.length == CONSOLE_ZERO))
        {
            console->console_us = prv_elapsed(console->record_started_us, app->clock(app->clock_context));
        }
    }

    return ret;
}

