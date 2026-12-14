/**
 * \file            bench_app.c
 * \brief           Single-owner acquisition schedule and supervision.
 */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include "bench_app.h"

#include <stddef.h>

#if defined(ESP_PLATFORM) /* Host tests build this file without an SDK configuration. */
#include "sdkconfig.h"
#endif /* defined(ESP_PLATFORM) */
#if defined(CONFIG_BENCH_HUB) /* Magnet test feed for the hub profile only. */
#include "hub_app.h"
#endif /* defined(CONFIG_BENCH_HUB) */

/******************************************************************************/
/*                              PRIVATE DEFINES                               */
/******************************************************************************/

/* ---------------------------- TIMING DEFINES ------------------------------ */

#define APP_CLOCK_LIMIT ((uint64_t)INT64_MAX)   /* Nonnegative range of the common signed clock. */
#define APP_ZERO UINT32_C(0)                    /* Empty duration or initial atomic value. */
#define APP_ONE UINT32_C(1)                     /* One cycle or counter increment. */
#define APP_US_PER_MS UINT32_C(1000)            /* Microseconds per heartbeat word unit. */
#define APP_HEARTBEAT_LIMIT_US UINT32_C(250000) /* Maximum observed service silence. */

/******************************************************************************/
/*                        PRIVATE FUNCTION DEFINITIONS                        */
/******************************************************************************/

/**
 * \brief           Add elapsed occurrences without wrapping telemetry.
 * \param[in,out]   counter: Acquisition-owned counter.
 * \param[in]       amount: Number of occurrences.
 */
static void prv_add_count(uint32_t* counter, uint64_t amount)
{
    /* Cap the sum before narrowing the elapsed count. */
    *counter = (amount > (UINT32_MAX - *counter)) ? UINT32_MAX : (*counter + (uint32_t)amount);
}

/**
 * \brief           Record an effective phase change, including unpublished events.
 * \param[in,out]   app: Acquisition owner.
 * \param[in]       phase: New effective phase.
 * \param[in]       now_us: Detection time on the common clock.
 */
static void prv_set_phase(bench_app_t* app, uint32_t phase, uint64_t now_us)
{
    uint32_t* count = NULL;

    /* Preserve a persistent phase without recounting each subsequent cycle. */
    if (phase != app->phase)
    {
        app->phase = phase;
        app->phase_counts.last_phase_us = now_us;

        /* Warmup changes the date but has no counter in the published contract. */
        switch (phase)
        {
            case BENCH_PHASE_STOPPED:
                count = &app->phase_counts.stopped;
                break;
            case BENCH_PHASE_STEADY:
                count = &app->phase_counts.steady;
                break;
            case BENCH_PHASE_ACCELERATING:
                count = &app->phase_counts.accelerating;
                break;
            case BENCH_PHASE_DECELERATING:
                count = &app->phase_counts.decelerating;
                break;
            case BENCH_PHASE_REVERSING:
                count = &app->phase_counts.reversing;
                break;
            case BENCH_PHASE_INVALID:
                count = &app->phase_counts.invalid;
                break;
            default:
                break;
        }

        /* Count even when this cycle's publication is dropped. */
        if (count != NULL)
        {
            prv_add_count(count, APP_ONE);
        }
    }
}

/**
 * \brief           Preserve the first active fault and discard estimator history.
 * \param[in,out]   app: Acquisition owner and working view.
 * \param[in]       cause: Error associated with the active fault.
 * \param[in]       now_us: Time of detection.
 */
static void prv_fault(bench_app_t* app, int32_t cause, uint64_t now_us)
{
    /* Count one continuous fault irrespective of subsequent causes. */
    if (app->fault_cause == (int32_t)APP_ZERO)
    {
        app->fault_cause = cause;
        prv_add_count(&app->fault_count, APP_ONE);
    }

    /* Preserve any admissible raw angle while breaking motion continuity. */
    app->publication_work.rotation.speed_valid = FALSE;
    app->publication_work.rotation.acceleration_valid = FALSE;
    app->publication_work.rotation.acceleration_updated = FALSE;
    app->publication_work.rotation.phase = BENCH_PHASE_INVALID;
    rotation_reset(&app->rotation);
    prv_set_phase(app, BENCH_PHASE_INVALID, now_us);
}

/**
 * \brief           Validate one owner clock observation before arithmetic.
 * \param[in,out]   app: Acquisition owner.
 * \param[in]       now_us: Current clock reading.
 * \return          Zero on success, otherwise a clock error.
 */
static int32_t prv_accept_time(bench_app_t* app, uint64_t now_us)
{
    int32_t ret = 0;

    /* Match the signed SDK domain and reject regression before subtraction. */
    if ((now_us > APP_CLOCK_LIMIT) || (now_us < app->last_clock_us))
    {
        ret = BENCH_ERROR_TIMING;
    }

    /* Keep the last accepted reading on error. */
    if (ret == 0)
    {
        app->last_clock_us = now_us;
    }

    return ret;
}

/**
 * \brief           Advance the deadline by a checked count of grid positions.
 * \param[in,out]   app: Acquisition owner.
 * \param[in]       slots: Grid positions to advance.
 * \param[in]       missed: Positions with no raw acquisition.
 * \return          Zero on success, otherwise deadline overflow.
 */
static int32_t prv_advance(bench_app_t* app, uint64_t slots, uint64_t missed)
{
    int32_t ret = 0;

    /* The approved period is positive and the current deadline is representable. */
    if (slots > ((APP_CLOCK_LIMIT - app->next_sample_us) / app->config->sample_period_us))
    {
        ret = BENCH_ERROR_OVERFLOW;
    }

    /* Advance once and count once, independent of the gap length. */
    if (ret == 0)
    {
        app->next_sample_us += slots * app->config->sample_period_us;
        prv_add_count(&app->sensor_counters.missed_deadline, missed);
    }

    return ret;
}

/**
 * \brief           Acquire one raw reading and process it with the preceding STATUS cache.
 * \param[in,out]   app: Acquisition owner.
 * \param[in]       wake_us: Checked scheduler time before this cycle.
 */
static void prv_read_sample(bench_app_t* app, uint64_t wake_us)
{
    sensor_sample_t* sample = &app->publication_work.sample;
    uint64_t interval_us = APP_ZERO;
    int32_t sample_error = (int32_t)APP_ZERO;
    int32_t estimate_error = (int32_t)APP_ZERO;

    /* Exclude the preceding diagnostic even if F13 rejects the request before using the port. */
    app->publication_work.rotation = (rotation_result_t){.phase = BENCH_PHASE_INVALID};
    app->port.last = (sensor_port_attempt_t){.cause = SENSOR_PORT_CAUSE_NONE};
    sample_error = angle_sensor_read_sample(&app->sensor, sample);

    /* Retain RAW evidence before F14 can reset or replace the port observation. */
    app->publication_work.raw_attempt = app->port.last;
    app->publication_work.raw_error = sample_error;

    /* Classify the RAW fault using the observation from this slot alone. */
    if (sample_error != (int32_t)APP_ZERO)
    {
        if (app->publication_work.raw_attempt.error != (int32_t)APP_ZERO)
        {
            prv_add_count(&app->sensor_counters.bus_error, APP_ONE);
        }
        prv_fault(app, sample_error, wake_us);
    }

    /* Keep RAW independent of the magnet, but reject time preceding this wake. */
    if ((sample->valid == TRUE) && (sample->sample_us < wake_us))
    {
        sample->valid = FALSE;
        prv_fault(app, BENCH_ERROR_TIMING, wake_us);
    }

    /* Rebase a late admissible RAW instead of bridging a bad interval. */
    app->sample_interval_us = APP_ZERO;
    if (sample->valid == TRUE)
    {
        if (app->sample_present == TRUE)
        {
            if (sample->sample_us > app->last_sample_us)
            {
                interval_us = sample->sample_us - app->last_sample_us;
                app->sample_interval_us = (interval_us <= UINT32_MAX) ? (uint32_t)interval_us : UINT32_MAX;
            }

            /* Keep the observable interval separate from velocity admission. */
            if ((interval_us == APP_ZERO) || (interval_us > app->config->sample_max_interval_us))
            {
                prv_fault(app, BENCH_ERROR_TIMING, sample->sample_us);
            }
        }

        /* Use only the STATUS in the cache before the diagnostic operation. */
        app->last_sample_us = sample->sample_us;
        app->sample_present = TRUE;
        estimate_error =
            rotation_process(&app->rotation, sample, &app->sensor.diagnostic, &app->publication_work.rotation);
        if (estimate_error != (int32_t)APP_ZERO)
        {
            prv_fault(app, estimate_error, sample->sample_us);
        }
    }
    else
    {
        /* An unreadable sample breaks the interval history as well. */
        app->sample_present = FALSE;
    }
}

/**
 * \brief           Project cached diagnostics after at most one budgeted transfer.
 * \param[in,out]   app: Acquisition owner with the next deadline selected.
 */
static void prv_read_diagnostic(bench_app_t* app)
{
    int32_t diagnostic_error = (int32_t)APP_ZERO;

    /* Remove the previous RAW attempt marker so a deferral cannot count it again. */
    app->port.last = (sensor_port_attempt_t){.error = (int32_t)APP_ZERO};
    diagnostic_error =
        angle_sensor_read_diagnostics_with_prepare(&app->sensor, app->next_sample_us, &app->publication_work.diagnostic,
                                                   app->prepare_sensor_read, app->prepare_sensor_context);

    /* A diagnostic transfer failure and a bad magnetic STATUS are distinct. */
    if (diagnostic_error != (int32_t)APP_ZERO)
    {
        prv_add_count(&app->sensor_counters.diagnostic_error, APP_ONE);
        if (app->port.last.error != (int32_t)APP_ZERO)
        {
            prv_add_count(&app->sensor_counters.bus_error, APP_ONE);
        }
    }
}

/**
 * \brief           Run one due slot and skip deadlines crossed during its work.
 * \param[in,out]   app: Acquisition owner.
 * \param[in]       now_us: Checked wake time.
 * \return          Zero for a completed cycle, otherwise a clock or schedule error.
 */
static int32_t prv_run_slot(bench_app_t* app, uint64_t now_us)
{
    bench_snapshot_t* work = &app->publication_work;
    uint64_t skipped = (now_us - app->next_sample_us) / app->config->sample_period_us;
    uint64_t completed_us = now_us;
    int32_t ret = 0;

    /* Consume only the most recent due slot and supply F14 its exclusive deadline. */
    ret = prv_advance(app, skipped + APP_ONE, skipped);

    /* A grid hole breaks history even when adjacent RAW dates happen to be close. */
    if ((ret == 0) && (skipped > APP_ZERO))
    {
        prv_fault(app, BENCH_ERROR_TIMING, now_us);
        app->sample_present = FALSE;
    }

    /* Run the estimator before allowing a newly measured STATUS to qualify future angles. */
    if (ret == 0)
    {
        prv_read_sample(app, now_us);
        prv_read_diagnostic(app);
#if defined(CONFIG_BENCH_HUB) /* UD01 row and magnet test reuse this cycle's reads: no extra I2C. */
        hub_app_on_slot(&work->sample, &work->raw_attempt, work->raw_error, app->sensor.diagnostic.status,
                        app->next_sample_us - app->config->sample_period_us,
                        (skipped <= UINT32_MAX) ? (uint32_t)skipped : UINT32_MAX);
        hub_app_on_diagnostic(&work->sample, &work->diagnostic);
#endif /* defined(CONFIG_BENCH_HUB) */
        ret = sensor_port_now_us(&app->port, &completed_us);
    }

    /* Confirm the final clock is at or after the accepted raw reading. */
    if ((ret == 0) && (work->sample.valid == TRUE) && (completed_us < work->sample.sample_us))
    {
        ret = BENCH_ERROR_TIMING;
    }

    /* Revalidate the clock before computing time spent in this slot. */
    if (ret == 0)
    {
        ret = prv_accept_time(app, completed_us);
    }

    /* Advance to the first strictly future slot without leaving counted slots due. */
    if ((ret == 0) && (completed_us >= app->next_sample_us))
    {
        skipped = ((completed_us - app->next_sample_us) / app->config->sample_period_us) + APP_ONE;
        ret = prv_advance(app, skipped, skipped);
        prv_fault(app, BENCH_ERROR_TIMING, completed_us);
    }

    /* A newly failed or stale STATUS vetoes motion before a view becomes visible. */
    if (ret == 0)
    {
        ret = bench_supervise(app, completed_us);
    }

    /* A healthy reference or estimate ends the previous continuous fault. */
    if ((ret == 0) && (work->rotation.phase != BENCH_PHASE_INVALID))
    {
        app->fault_cause = (int32_t)APP_ZERO;
        prv_set_phase(app, work->rotation.phase, completed_us);
    }

    /* F24 accounts for contention itself without delaying or retrying. */
    if (ret == 0)
    {
        (void)bench_snapshot_publish(app, &work->sample, &work->diagnostic, &work->rotation, completed_us);
    }

    return ret;
}

/******************************************************************************/
/*                        PUBLIC FUNCTION DEFINITIONS                         */
/******************************************************************************/

/**
 * \brief           Validate the fixed transport profile and portable estimator limits.
 * \param[in]       config: Candidate immutable configuration.
 * \return          Zero on success, otherwise a configuration error.
 */
int32_t bench_validate_config(const bench_config_t* config)
{
    rotation_context_t check = {.config = NULL};
    int32_t ret = 0;

    /* Reject incompatible bus or timing profiles without hardware or SDK access. */
    if ((config == NULL) || (config->sda_pin != SENSOR_PORT_SDA_PIN) || (config->scl_pin != SENSOR_PORT_SCL_PIN) ||
        (config->bus_clock_hz != SENSOR_PORT_CLOCK_HZ) || (config->bus_timeout_us != SENSOR_PORT_TIMEOUT_US) ||
        (config->sample_period_us != BENCH_SAMPLE_PERIOD_US) ||
        (config->sample_max_interval_us != BENCH_SAMPLE_MAX_INTERVAL_US) ||
        (config->diagnostic_period_us != BENCH_DIAGNOSTIC_PERIOD_US) ||
        (config->diagnostic_max_age_us != BENCH_DIAGNOSTIC_MAX_AGE_US))
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* Reuse the portable estimator's arithmetic, window and threshold checks. */
    if (ret == 0)
    {
        ret = rotation_init(&check, config);
    }

    return ret;
}

/**
 * \brief           Prepare virgin application storage before owner tasks exist.
 * \param[in,out]   app: Zero-initialized application reserved for one session.
 * \param[in]       config: Profile borrowed for the session.
 * \param[in]       boot_id: Best-effort session token.
 * \param[in]       clock: Independent clock callback used by readers.
 * \param[in]       clock_context: Optional standalone clock context.
 * \return          Zero on success, otherwise a configuration or lifecycle error.
 */
int32_t bench_app_prepare(bench_app_t* app, const bench_config_t* config, uint64_t boot_id, sensor_port_clock_fn clock,
                          const void* clock_context)
{
    int32_t ret = 0;

    /* Refuse absent storage and clock. */
    if ((app == NULL) || (clock == NULL))
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* Initialized, parked and quarantined storage belongs to its original session. */
    if ((ret == 0) && ((app->state != BENCH_STATE_INITIAL) || (app->config != NULL) || (app->port.ops != NULL)))
    {
        ret = BENCH_ERROR_STATE;
    }

    /* Check the profile before initializing any live context. */
    if (ret == 0)
    {
        ret = bench_validate_config(config);
    }

    /* Initialize the actual estimator without taking hardware resources. */
    if (ret == 0)
    {
        ret = rotation_init(&app->rotation, config);
    }

    /* Reserve the first invalid publication with the session marker. */
    if (ret == 0)
    {
        ret = bench_snapshot_init(&app->published, boot_id);
    }

    /* Bind immutable reader data before admitting copies. */
    if (ret == 0)
    {
        app->publication_work = app->published;
        app->phase = BENCH_PHASE_WARMUP;
        app->config = config;
        app->clock_context = clock_context;
        app->clock = clock;
        atomic_init(&app->publication_lock_state, BENCH_PUBLICATION_FREE);
        atomic_init(&app->service_heartbeat_ms, APP_ZERO);
        atomic_init(&app->copy_admission, APP_ONE);
    }

    return ret;
}

/**
 * \brief           Open and diagnose a previously bound port, once, on the owner.
 * \param[in,out]   app: Prepared application with bound port and optional sensor preparation.
 * \return          Zero for usable structure, including an operational STATUS fault, or an opening error.
 */
int32_t bench_app_open(bench_app_t* app)
{
    uint64_t post_wait_us = APP_ZERO;
    int32_t status_error = (int32_t)APP_ZERO;
    int32_t ret = 0;
    bool admitted = TRUE;

    /* Validate storage before touching transport. */
    if (app == NULL)
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* Opening is one-shot even after a structural failure. */
    if ((ret == 0) && ((app->config == NULL) || (app->state != BENCH_STATE_INITIAL) || (app->port.ops == NULL)))
    {
        ret = BENCH_ERROR_STATE;
    }

    /* Let the owner create the SDK objects and verify the clock before the first transfer. */
    if (ret == 0)
    {
        app->state = BENCH_STATE_BOOT;
        ret = sensor_port_init(&app->port, app->config);
    }

    /* Require a usable initial time. */
    if (ret == 0)
    {
        ret = sensor_port_now_us(&app->port, &app->last_clock_us);
    }

    /* Prepare the first STATUS only after the port and clock are usable. */
    if ((ret == 0) && (app->prepare_sensor_read != NULL))
    {
        admitted = app->prepare_sensor_read(app->prepare_sensor_context);
        ret = sensor_port_now_us(&app->port, &post_wait_us);
    }

    /* Check clock progression even when preparation also cancelled admission. */
    if ((ret == 0) && (app->prepare_sensor_read != NULL))
    {
        ret = prv_accept_time(app, post_wait_us);
    }

    /* Cancellation leaves the port available for owner teardown without a STATUS attempt. */
    if ((ret == 0) && (admitted == FALSE))
    {
        ret = BENCH_ERROR_STATE;
    }

    /* An operational STATUS failure is recoverable with the original port. */
    if (ret == 0)
    {
        status_error = angle_sensor_init(&app->sensor, &app->port, app->config);
        if (app->sensor.initialized == FALSE)
        {
            ret = status_error;
        }
    }

    /* Retain the initial fault for readers without admitting periodic acquisition yet. */
    if (ret == 0)
    {
        app->state = BENCH_STATE_SENSOR_READY;
        if (status_error != (int32_t)APP_ZERO)
        {
            app->state = BENCH_STATE_SENSOR_FAULT;
            prv_add_count(&app->sensor_counters.diagnostic_error, APP_ONE);
            if (app->port.last.error != (int32_t)APP_ZERO)
            {
                prv_add_count(&app->sensor_counters.bus_error, APP_ONE);
            }
            prv_fault(app, status_error, app->last_clock_us);
            (void)bench_snapshot_publish(app, &app->publication_work.sample, &app->sensor.diagnostic,
                                         &app->publication_work.rotation, app->last_clock_us);
        }
    }

    return ret;
}

/**
 * \brief           Arm the absolute grid while retaining the initial magnetic outcome.
 * \param[in,out]   app: Open application, used only by its acquisition owner.
 * \param[in]       now_us: Current clock time.
 * \return          Zero on success, otherwise a state or clock error.
 */
int32_t bench_app_arm(bench_app_t* app, uint64_t now_us)
{
    int32_t ret = 0;

    /* Require caller-owned application storage. */
    if (app == NULL)
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* Either initial magnetic outcome permits starting periodic acquisition. */
    if ((ret == 0) && (app->state != BENCH_STATE_SENSOR_READY) && (app->state != BENCH_STATE_SENSOR_FAULT))
    {
        ret = BENCH_ERROR_STATE;
    }

    /* Reject a regressing or unrepresentable start time. */
    if (ret == 0)
    {
        ret = prv_accept_time(app, now_us);
    }

    /* Make the first slot due now and establish heartbeat grace time. */
    if (ret == 0)
    {
        app->next_sample_us = now_us;
        app->service_started_us = now_us;
        app->state = BENCH_STATE_RUNNING;
    }

    return ret;
}

/**
 * \brief           Execute at most one due acquisition cycle.
 * \param[in,out]   app: Application used by its acquisition owner.
 * \param[in]       now_us: Wake time on the shared monotonic clock.
 * \return          Zero for an early wake or completed cycle, otherwise a structural error.
 */
int32_t bench_acquisition_step(bench_app_t* app, uint64_t now_us)
{
    int32_t cycle_error = (int32_t)APP_ZERO;
    int32_t ret = 0;

    /* Validate storage before inspecting lifecycle. */
    if (app == NULL)
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* Reject setup and shutdown calls before accessing the port. */
    if ((ret == 0) && (app->state != BENCH_STATE_RUNNING))
    {
        ret = BENCH_ERROR_STATE;
    }

    /* Start with no RAW observation in case time or schedule admission fails before F13. */
    if (ret == 0)
    {
        app->publication_work.raw_attempt = (sensor_port_attempt_t){.cause = SENSOR_PORT_CAUSE_NONE};
        app->publication_work.raw_error = (int32_t)APP_ZERO;

        /* Check even an early wake, and run only the latest due slot. */
        cycle_error = prv_accept_time(app, now_us);
        if ((cycle_error == (int32_t)APP_ZERO) && (now_us >= app->next_sample_us))
        {
            cycle_error = prv_run_slot(app, now_us);
        }

        /* A bad clock or deadline invalidates the shared view at the last known time. */
        if (cycle_error != (int32_t)APP_ZERO)
        {
            app->publication_work.sample.valid = FALSE;
            app->publication_work.rotation.angle_valid = FALSE;
            app->publication_work.diagnostic = (sensor_diagnostic_t){.status_present = FALSE};
            app->sample_present = FALSE;
            prv_fault(app, cycle_error, app->last_clock_us);
            (void)bench_snapshot_publish(app, &app->publication_work.sample, &app->publication_work.diagnostic,
                                         &app->publication_work.rotation, app->last_clock_us);
            ret = cycle_error;
        }
    }

    return ret;
}

/**
 * \brief           Supervise measurement freshness and service progress without I2C.
 * \param[in,out]   app: Application used by the acquisition owner.
 * \param[in]       now_us: Current clock reading in the common domain.
 * \return          Zero for completed supervision, otherwise a state or time error.
 */
int32_t bench_supervise(bench_app_t* app, uint64_t now_us)
{
    bench_snapshot_t* work = NULL;
    uint32_t heartbeat = APP_ZERO;
    int32_t ret = 0;

    /* Require caller-owned storage. */
    if (app == NULL)
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* Supervise only an armed application. */
    if ((ret == 0) && (app->state != BENCH_STATE_RUNNING))
    {
        ret = BENCH_ERROR_STATE;
    }

    /* Preserve clock progression across independent supervision calls. */
    if (ret == 0)
    {
        ret = prv_accept_time(app, now_us);
    }

    /* Expire raw evidence and veto motion when the independent STATUS is invalid. */
    if (ret == 0)
    {
        work = &app->publication_work;
        if ((app->sample_present == FALSE) || (app->last_sample_us > now_us) ||
            ((now_us - app->last_sample_us) > app->config->sample_max_interval_us))
        {
            work->sample.valid = FALSE;
            work->rotation.angle_valid = FALSE;
            app->sample_present = FALSE;
            prv_fault(app, BENCH_ERROR_TIMING, now_us);
        }

        /* Keep admissible RAW even if the field cannot qualify motion. */
        if ((work->diagnostic.status_present == FALSE) || (work->diagnostic.magnet_ok == FALSE) ||
            (work->diagnostic.status_time_us > now_us) ||
            ((now_us - work->diagnostic.status_time_us) > app->config->diagnostic_max_age_us))
        {
            work->diagnostic.magnet_ok = FALSE;
            prv_fault(app, BENCH_ERROR_DIAGNOSTIC, now_us);
        }
    }

    /* Record progress in the full-width owner clock domain using only the atomic token. */
    if (ret == 0)
    {
        heartbeat = atomic_load_explicit(&app->service_heartbeat_ms, memory_order_relaxed);
        if (heartbeat != app->last_service_heartbeat_ms)
        {
            app->last_service_heartbeat_ms = heartbeat;
            app->service_started_us = now_us;
            app->service_fault = FALSE;
        }

        /* Service outage is tracked independently of measurement status. */
        if (((now_us - app->service_started_us) > APP_HEARTBEAT_LIMIT_US) && (app->service_fault == FALSE))
        {
            app->service_fault = TRUE;
            prv_add_count(&app->service_fault_count, APP_ONE);
        }
    }

    return ret;
}

/**
 * \brief           Signal service progress through one atomic word.
 * \param[in,out]   app: Prepared application.
 * \param[in]       now_us: Current time when the service made progress.
 */
void bench_app_service_heartbeat(bench_app_t* app, uint64_t now_us)
{
    /* Publish a modular millisecond token; the owner dates its observation independently. */
    if (app != NULL)
    {
        atomic_store_explicit(&app->service_heartbeat_ms, (uint32_t)(now_us / APP_US_PER_MS), memory_order_relaxed);
    }
}

/**
 * \brief           Close on the owner and leave all application storage reserved.
 * \param[in,out]   app: Prepared application with acquisition and copy admission closing.
 * \return          Zero on success, otherwise a lifecycle or transport error.
 */
int32_t bench_app_close(bench_app_t* app)
{
    int32_t ret = 0;

    /* Require caller-owned storage. */
    if (app == NULL)
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* Never retry a parked or quarantined session. */
    if ((ret == 0) && ((app->config == NULL) || (app->state == BENCH_STATE_STOPPED)))
    {
        ret = BENCH_ERROR_STATE;
    }

    /* Close admission, attempt a final invalid view and then release SDK-owned objects. */
    if (ret == 0)
    {
        atomic_store_explicit(&app->copy_admission, APP_ZERO, memory_order_release);
        app->state = BENCH_STATE_STOPPED;
        app->sample_present = FALSE;
        app->publication_work.sample = (sensor_sample_t){.valid = FALSE};
        app->publication_work.raw_attempt = (sensor_port_attempt_t){.cause = SENSOR_PORT_CAUSE_NONE};
        app->publication_work.raw_error = (int32_t)APP_ZERO;
        app->publication_work.diagnostic = (sensor_diagnostic_t){.status_present = FALSE};
        app->publication_work.rotation = (rotation_result_t){.phase = BENCH_PHASE_INVALID};
        prv_set_phase(app, BENCH_PHASE_INVALID, app->last_clock_us);
        (void)bench_snapshot_publish(app, &app->publication_work.sample, &app->publication_work.diagnostic,
                                     &app->publication_work.rotation, app->last_clock_us);

        /* The port enforces quarantine for opaque constructor failures. */
        if (app->port.ops != NULL)
        {
            ret = sensor_port_close(&app->port);
        }
    }

    return ret;
}

