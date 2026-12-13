/**
 * \file            test_bench_acquisition_component.c
 * \brief           Component checks for acquisition, port timing and bounded serial emission.
 */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "bench_app.h"
#include "bench_console.h"
#include "sensor_port_simulated.h"

/******************************************************************************/
/*                              PRIVATE DEFINES                               */
/******************************************************************************/

/* ------------------------------ TEST DEFINES ------------------------------ */

#define TEST_ZERO UINT32_C(0)              /* Empty count or success status. */
#define TEST_ONE UINT32_C(1)               /* Single event or stage. */
#define TEST_TWO UINT32_C(2)               /* Two skipped slots. */
#define TEST_WINDOW UINT32_C(8)            /* Number of deltas in a qualified estimate. */
#define TEST_ORIGIN INT64_C(1099511627776) /* Deterministic 64-bit clock origin. */
#define TEST_REPORT_US INT64_C(1000000)    /* Exact spacing between report attempts. */
#define TEST_FRAME_HEADER UINT32_C(23)     /* SDF1 payload start. */
#define TEST_ERROR INT32_C(1)              /* Process status for a failed check. */
#define TEST_REPORT_CYCLES ((uint32_t)(TEST_REPORT_US / BENCH_SAMPLE_PERIOD_US)) /* Bounded cycles per report. */
#define TEST_MAX_FRAMES ((BENCH_SENSOR_RECORD_BYTES / BENCH_SENSOR_FRAME_PAYLOAD) + TEST_ONE) /* Loop bound. */
#define CHECK(condition) prv_check((condition), (uint32_t)__LINE__) /* Assertion active with every build mode. */

/* -------------------------- TRANSFER TEST DEFINES ------------------------- */

#define TEST_SYNC_WAIT_US INT64_C(1000) /* Modeled wait of up to one millisecond at the tick boundary. */
#define TEST_SYNC_WIRE_US ((int64_t)SENSOR_PORT_MAX_DURATION_US) /* Direct measured transfer boundary. */
#define TEST_CLOCK_REWIND_US INT64_C(-1)                         /* Regress the clock during preparation. */
#define TEST_UNWRITTEN ((uint8_t)0xA5)                           /* Destination sentinel before a rejected read. */

/* ---------------------------- PROFILE DEFINES ----------------------------- */

#define TEST_ACCEL_INTERVAL_US UINT32_C(100000) /* Minimum velocity center separation. */
#define TEST_MAX_SPEED UINT32_C(3600000)        /* Initial fixture speed domain. */
#define TEST_STOP_THRESHOLD UINT32_C(3000)      /* Stop threshold in mdeg/s. */
#define TEST_RESUME_THRESHOLD UINT32_C(6000)    /* Resume threshold in mdeg/s. */
#define TEST_PHASE_ENTER UINT32_C(60000)        /* Phase entry threshold. */
#define TEST_PHASE_EXIT UINT32_C(30000)         /* Phase exit threshold. */
#define TEST_STOP_HOLD_US UINT32_C(200000)      /* Stop confirmation time. */
#define TEST_PHASE_HOLD_US UINT32_C(100000)     /* Phase confirmation time. */
#define TEST_SIGN INT32_C(1)                    /* Positive fixture direction. */
#define TEST_SLACK UINT16_C(0)                  /* No extra quantized delta allowance. */

/******************************************************************************/
/*                             PRIVATE VARIABLES                              */
/******************************************************************************/

/** \brief D-10 profile used throughout the component checks. */
static const bench_config_t profile = {
    .bus_clock_hz = SENSOR_PORT_CLOCK_HZ,
    .sda_pin = SENSOR_PORT_SDA_PIN,
    .scl_pin = SENSOR_PORT_SCL_PIN,
    .sample_period_us = BENCH_SAMPLE_PERIOD_US,
    .sample_max_interval_us = BENCH_SAMPLE_MAX_INTERVAL_US,
    .bus_timeout_us = SENSOR_PORT_TIMEOUT_US,
    .diagnostic_period_us = BENCH_DIAGNOSTIC_PERIOD_US,
    .diagnostic_max_age_us = BENCH_DIAGNOSTIC_MAX_AGE_US,
    .speed_window_length = TEST_WINDOW,
    .acceleration_interval_us = TEST_ACCEL_INTERVAL_US,
    .acceleration_max_age_us = BENCH_DIAGNOSTIC_MAX_AGE_US,
    .max_speed_mdeg_per_second = TEST_MAX_SPEED,
    .stop_threshold_mdeg_per_second = TEST_STOP_THRESHOLD,
    .resume_threshold_mdeg_per_second = TEST_RESUME_THRESHOLD,
    .phase_enter_threshold = TEST_PHASE_ENTER,
    .phase_exit_threshold = TEST_PHASE_EXIT,
    .stop_hold_us = TEST_STOP_HOLD_US,
    .phase_hold_us = TEST_PHASE_HOLD_US,
    .speed_sign = TEST_SIGN,
    .delta_slack_counts = TEST_SLACK,
};

/** \brief Serialized owner and service fixture. */
static bench_app_t app = {.state = BENCH_STATE_INITIAL};
/** \brief Simulated register model with a one-turn-per-second ramp. */
static sensor_port_simulated_t backend = {
    .registers = {[SENSOR_SIM_REG_STATUS] = ANGLE_SENSOR_MD_MASK},
    .automatic_angle = TRUE,
};
/** \brief Independent copied measurement. */
static bench_snapshot_t view = {.sequence = TEST_ZERO};
/** \brief Service fixture and framed serial capture. */
static bench_console_t console = {.next_report_us = TEST_ZERO};
/** \brief Concatenated payload of the current record. */
static uint8_t record[BENCH_SENSOR_RECORD_BYTES + TEST_ONE] = {TEST_ZERO};
/** \brief Deterministic fixture time. */
static int64_t clock_us = TEST_ORIGIN;
/** \brief Payload bytes written to the fake serial device. */
static uint32_t record_length = TEST_ZERO;
/** \brief Number of accepted fragments. */
static uint32_t frame_count = TEST_ZERO;
/** \brief Number of failed checks. */
static uint32_t failures = TEST_ZERO;
/** \brief Simulate a partial VFS write for the next record. */
static bool short_write = FALSE;
/** \brief Original simulated delegate for the delayed-port scenario. */
static sensor_port_transfer_fn timed_transfer = NULL;
/** \brief Independent clock for the delayed-port scenario. */
static int64_t timed_clock_us = TEST_ORIGIN;
/** \brief Simulated duration of the direct transfer callback. */
static int64_t timed_wire_us = TEST_SYNC_WIRE_US;

/** \brief Isolated static lifecycle and scheduling fixtures. */
static bench_app_t prepared_app = {.state = BENCH_STATE_INITIAL};
static sensor_port_simulated_t prepared_backend = {.registers = {[SENSOR_SIM_REG_STATUS] = ANGLE_SENSOR_MD_MASK}};
static int64_t prepared_clock_us = TEST_ORIGIN;
static int64_t prepared_wait_us = TEST_SYNC_WAIT_US;
static uint32_t prepared_calls = TEST_ZERO;
static bool prepared_admitted = TRUE;

/** \brief Isolated console fixtures for controller arming before service ownership. */
static bench_console_t armed_console = {.next_report_us = TEST_ZERO};
static bench_console_t armed_reference = {.next_report_us = TEST_ZERO};
static uint32_t armed_frames = TEST_ZERO;

/******************************************************************************/
/*                        PRIVATE FUNCTION DEFINITIONS                        */
/******************************************************************************/

/**
 * \brief           Print the test location of a failed check.
 * \param[in]       passed: Assertion result.
 * \param[in]       line: Assertion line number.
 */
static void prv_check(bool passed, uint32_t line)
{
    /* Report each failed check and keep exercising the remaining checks. */
    if (passed == FALSE)
    {
        ++failures;
        (void)fprintf(stderr, "bench acquisition component check failed at line %" PRIu32 "\n", line);
    }
}

/**
 * \brief           Read the fixture clock without consulting the simulated registers.
 * \param[in]       context: Address of fixture time.
 * \return          Current simulated microseconds.
 */
static int64_t prv_now(const void* context)
{
    const int64_t* time = (const int64_t*)context;

    return *time;
}

/**
 * \brief           Advance to the owner's next deadline and verify one completed cycle.
 */
static void prv_cycle(void)
{
    /* Both simulated transfer timing and acquisition use the same clock. */
    clock_us = (int64_t)app.next_sample_us;
    CHECK(bench_acquisition_step(&app, (uint64_t)clock_us) == (int32_t)TEST_ZERO);
    CHECK(bench_snapshot_copy(&app, &view) == (int32_t)TEST_ZERO);
}

/**
 * \brief           Check lifecycle, grid scheduling and warmup after I2C failures.
 */
static void prv_acquisition(void)
{
    bench_config_t invalid = profile;
    uint64_t scheduled = TEST_ZERO;
    uint32_t attempts = TEST_ZERO;
    uint32_t tick = TEST_ZERO;

    /* Refuse a mismatched bus profile before binding or opening the backend. */
    invalid.sda_pin = profile.scl_pin;
    CHECK(bench_validate_config(&invalid) == BENCH_ERROR_ARGUMENT);
    CHECK(bench_app_prepare(&app, &profile, UINT64_MAX, prv_now, &clock_us) == (int32_t)TEST_ZERO);
    CHECK(sensor_port_simulated_bind(&app.port, &backend, prv_now, &clock_us) == (int32_t)TEST_ZERO);
    CHECK(bench_snapshot_copy(&app, &view) == (int32_t)TEST_ZERO);
    CHECK((view.sequence == TEST_ZERO) && (view.sample.valid == FALSE));
    CHECK(bench_app_open(&app) == (int32_t)TEST_ZERO);
    CHECK((app.state == BENCH_STATE_SENSOR_READY) && (backend.attempts == TEST_ONE));
    CHECK(bench_app_open(&app) == BENCH_ERROR_STATE);
    CHECK(bench_app_arm(&app, (uint64_t)clock_us) == (int32_t)TEST_ZERO);

    /* Read enough angles from the moving model to fill the velocity window. */
    for (tick = TEST_ZERO; tick <= TEST_WINDOW; ++tick)
    {
        prv_cycle();
    }
    CHECK((view.rotation.speed_valid == TRUE) && (view.rotation.speed_mdeg_per_second > (int32_t)TEST_ZERO));
    CHECK(view.diagnostic.quality_present == TRUE);

    /* Waking before the next absolute deadline performs no transaction. */
    attempts = backend.attempts;
    CHECK(bench_acquisition_step(&app, (uint64_t)clock_us) == (int32_t)TEST_ZERO);
    CHECK(backend.attempts == attempts);

    /* A late wake skips the two older slots and only samples the newest one. */
    scheduled = app.next_sample_us + (TEST_TWO * BENCH_SAMPLE_PERIOD_US);
    clock_us = (int64_t)scheduled;
    CHECK(bench_acquisition_step(&app, scheduled) == (int32_t)TEST_ZERO);
    CHECK(bench_snapshot_copy(&app, &view) == (int32_t)TEST_ZERO);
    CHECK((view.counters.missed_deadline == TEST_TWO) && (app.next_sample_us == (scheduled + BENCH_SAMPLE_PERIOD_US)));
    CHECK((view.sample.valid == TRUE) && (view.rotation.speed_valid == FALSE));

    /* A transport fault cuts the continuity, and recurring failures count one fault entry. */
    backend.fault_register = SENSOR_SIM_REG_RAW;
    backend.fault_cause = SENSOR_PORT_CAUSE_NACK;
    prv_cycle();
    CHECK((view.sample.valid == FALSE) && (app.fault_cause == BENCH_ERROR_IO));
    attempts = app.fault_count;
    prv_cycle();
    CHECK((view.counters.bus_error == TEST_TWO) && (app.fault_count == attempts));

    /* The next healthy sample establishes a reference instead of bridging the fault. */
    backend.fault_cause = SENSOR_PORT_CAUSE_NONE;
    prv_cycle();
    CHECK((view.sample.valid == TRUE) && (view.rotation.speed_valid == FALSE));
    CHECK((app.rotation.window_count == TEST_ZERO) && (app.fault_cause == (int32_t)TEST_ZERO));
}

/**
 * \brief           Verify that only the current cycle's RAW evidence reaches a shared view.
 */
static void prv_raw_attempts(void)
{
    uint32_t attempts = backend.attempts;

    /* Complete a STATUS transaction after a failed RAW and preserve the earlier observation. */
    app.sensor.next_cycle_us = app.next_sample_us;
    backend.fault_register = SENSOR_SIM_REG_RAW;
    backend.fault_cause = SENSOR_PORT_CAUSE_BACKEND_TIMEOUT;
    prv_cycle();
    CHECK((backend.attempts == (attempts + TEST_TWO)) && (app.port.last.transfer.received == TEST_ONE));
    CHECK((view.sample.valid == FALSE) && (view.raw_error == BENCH_ERROR_TIMEOUT));
    CHECK((view.raw_attempt.cause == SENSOR_PORT_CAUSE_BACKEND_TIMEOUT) &&
          (view.raw_attempt.duration_present == TRUE) && (view.raw_attempt.duration_us == TEST_ZERO));

    /* A rejected F13 call cannot inherit the previous diagnostic or failed RAW. */
    attempts = backend.attempts;
    app.sensor.initialized = FALSE;
    prv_cycle();
    CHECK((backend.attempts == attempts) && (view.raw_error == BENCH_ERROR_STATE));
    CHECK((view.raw_attempt.cause == SENSOR_PORT_CAUSE_NONE) && (view.raw_attempt.duration_present == FALSE));
    app.sensor.initialized = TRUE;

    /* A scheduling fault before F13 publishes an empty observation rather than its previous error. */
    CHECK(bench_acquisition_step(&app, UINT64_MAX) == BENCH_ERROR_TIMING);
    CHECK(bench_snapshot_copy(&app, &view) == (int32_t)TEST_ZERO);
    CHECK((backend.attempts == attempts) && (view.raw_error == (int32_t)TEST_ZERO));
    CHECK((view.raw_attempt.cause == SENSOR_PORT_CAUSE_NONE) && (view.raw_attempt.duration_present == FALSE));
    backend.fault_cause = SENSOR_PORT_CAUSE_NONE;
}

/**
 * \brief           Model the direct callback duration of one synchronous transfer.
 * \param[in,out]   backend: Acquired simulated backend.
 * \param[in]       tx: Register pointer to transmit.
 * \param[out]      rx: Port receive scratch.
 * \param[in]       length: Requested receive byte count.
 * \param[in]       timeout_ms: Unmodified SDK wait parameter.
 * \param[out]      transfer: Simulated transport outcome.
 * \return          Original delegate return code.
 */
static int32_t prv_timed_transfer(void* backend, const uint8_t* tx, uint8_t* rx, uint32_t length, uint32_t timeout_ms,
                                  sensor_port_transfer_t* transfer)
{
    int32_t ret = 0;

    /* Model only the direct transfer duration inside the timed callback. */
    ret = timed_transfer(backend, tx, rx, length, timeout_ms, transfer);
    timed_clock_us += timed_wire_us;

    return ret;
}

/**
 * \brief           Exercise measured admission around the direct transfer duration.
 */
static void prv_transfer_timing(void)
{
    sensor_port_t port = {.ready = FALSE};
    sensor_port_ops_t ops = {.transfer = NULL};
    sensor_port_simulated_t model = {.registers = {[SENSOR_SIM_REG_STATUS] = ANGLE_SENSOR_MD_MASK}};
    uint8_t value = TEST_UNWRITTEN;

    /* Substitute one timed callback while leaving lifecycle, clock and context intact. */
    CHECK(sensor_port_simulated_bind(&port, &model, prv_now, &timed_clock_us) == (int32_t)TEST_ZERO);
    if (port.ops != NULL)
    {
        ops = *port.ops;
        timed_transfer = ops.transfer;
        ops.transfer = prv_timed_transfer;
        port.ops = &ops;
        CHECK(sensor_port_init(&port, &profile) == (int32_t)TEST_ZERO);

        /* A direct transfer duration of exactly 2,000 microseconds admits one successful transfer. */
        CHECK(sensor_port_read_registers(&port, SENSOR_SIM_REG_STATUS, &value, TEST_ONE, SENSOR_PORT_TIMEOUT_US) ==
              (int32_t)TEST_ZERO);
        CHECK((model.attempts == TEST_ONE) && (value == ANGLE_SENSOR_MD_MASK));
        CHECK((port.last.duration_present == TRUE) && (port.last.duration_us == SENSOR_PORT_MAX_DURATION_US));

        /* One extra microsecond rejects a successful backend result without copying the scratch byte. */
        ++timed_wire_us;
        value = TEST_UNWRITTEN;
        CHECK(sensor_port_read_registers(&port, SENSOR_SIM_REG_STATUS, &value, TEST_ONE, SENSOR_PORT_TIMEOUT_US) ==
              BENCH_ERROR_TIMEOUT);
        CHECK((model.attempts == TEST_TWO) && (value == TEST_UNWRITTEN));
        CHECK((port.last.duration_present == TRUE) &&
              (port.last.duration_us == (SENSOR_PORT_MAX_DURATION_US + TEST_ONE)));
        CHECK((port.last.cause == SENSOR_PORT_CAUSE_MEASURED_TIMEOUT) && (port.last.transfer.received == TEST_ONE));
        CHECK(sensor_port_close(&port) == (int32_t)TEST_ZERO);
    }
}

/**
 * \brief           Advance the scheduling clock after the isolated port has opened.
 * \param[in]       context: Immutable scheduling wait.
 * \return          Scripted admission decision.
 */
static bool prv_prepare_read(const void* context)
{
    const int64_t* wait_us = (const int64_t*)context;
    bool admitted = prepared_admitted;

    /* The owner may prepare only after SDK-style port creation, independently of transfers. */
    CHECK((prepared_backend.opened == TRUE) && (prepared_app.port.ready == TRUE));
    ++prepared_calls;
    prepared_clock_us += *wait_us;

    return admitted;
}

/**
 * \brief           Verify startup preparation, cancellation cleanup and cycle deadline accounting.
 */
static void prv_prepared_acquisition(void)
{
    uint64_t next_sample_us = TEST_ZERO;
    uint32_t attempts = TEST_ZERO;

    /* Bind immutable preparation before opening, then perform exactly one initial STATUS. */
    CHECK(bench_app_prepare(&prepared_app, &profile, TEST_ONE, prv_now, &prepared_clock_us) == (int32_t)TEST_ZERO);
    CHECK(sensor_port_simulated_bind(&prepared_app.port, &prepared_backend, prv_now, &prepared_clock_us) ==
          (int32_t)TEST_ZERO);
    prepared_app.prepare_sensor_read = prv_prepare_read;
    prepared_app.prepare_sensor_context = &prepared_wait_us;
    CHECK(bench_app_open(&prepared_app) == (int32_t)TEST_ZERO);
    CHECK((prepared_calls == TEST_ONE) && (prepared_backend.attempts == TEST_ONE));
    CHECK(prepared_app.sensor.diagnostic.status_time_us == (uint64_t)(TEST_ORIGIN + TEST_SYNC_WAIT_US));
    CHECK(bench_app_arm(&prepared_app, (uint64_t)prepared_clock_us) == (int32_t)TEST_ZERO);

    /* A diagnostic wait ending on the RAW boundary defers its phase and counts the skipped slot once. */
    prepared_clock_us = (int64_t)prepared_app.next_sample_us;
    next_sample_us = prepared_app.next_sample_us + BENCH_SAMPLE_PERIOD_US;
    prepared_app.sensor.next_cycle_us = (uint64_t)prepared_clock_us;
    prepared_wait_us = BENCH_SAMPLE_PERIOD_US;
    attempts = prepared_backend.attempts;
    CHECK(bench_acquisition_step(&prepared_app, (uint64_t)prepared_clock_us) == (int32_t)TEST_ZERO);
    CHECK((prepared_backend.attempts == attempts + TEST_ONE) && (prepared_calls == TEST_TWO));
    CHECK((prepared_app.sensor_counters.missed_deadline == TEST_ONE) &&
          (prepared_app.next_sample_us == next_sample_us + BENCH_SAMPLE_PERIOD_US));
    CHECK((prepared_app.sensor_counters.bus_error == TEST_ZERO) &&
          (prepared_app.sensor_counters.diagnostic_error == TEST_ZERO));
    CHECK((prepared_app.published.raw_attempt.duration_present == TRUE) &&
          (prepared_app.published.raw_attempt.transfer.received == TEST_TWO) &&
          (prepared_app.published.raw_error == (int32_t)TEST_ZERO));
    CHECK(bench_acquisition_step(&prepared_app, (uint64_t)prepared_clock_us) == (int32_t)TEST_ZERO);
    CHECK((prepared_backend.attempts == attempts + TEST_ONE) &&
          (prepared_app.sensor_counters.missed_deadline == TEST_ONE));
    CHECK(bench_app_close(&prepared_app) == (int32_t)TEST_ZERO);

    /* Cancellation keeps the created port for owner cleanup, with no STATUS attempt or implicit reuse. */
    prepared_app = (bench_app_t){.state = BENCH_STATE_INITIAL};
    prepared_backend = (sensor_port_simulated_t){.registers = {[SENSOR_SIM_REG_STATUS] = ANGLE_SENSOR_MD_MASK}};
    prepared_wait_us = TEST_SYNC_WAIT_US;
    prepared_calls = TEST_ZERO;
    prepared_admitted = FALSE;
    CHECK(bench_app_prepare(&prepared_app, &profile, TEST_ONE, prv_now, &prepared_clock_us) == (int32_t)TEST_ZERO);
    CHECK(sensor_port_simulated_bind(&prepared_app.port, &prepared_backend, prv_now, &prepared_clock_us) ==
          (int32_t)TEST_ZERO);
    prepared_app.prepare_sensor_read = prv_prepare_read;
    prepared_app.prepare_sensor_context = &prepared_wait_us;
    CHECK(bench_app_open(&prepared_app) == BENCH_ERROR_STATE);
    CHECK((prepared_calls == TEST_ONE) && (prepared_backend.attempts == TEST_ZERO) &&
          (prepared_backend.opened == TRUE) && (prepared_app.sensor.initialized == FALSE));
    CHECK(bench_app_open(&prepared_app) == BENCH_ERROR_STATE);
    CHECK(bench_app_arm(&prepared_app, (uint64_t)prepared_clock_us) == BENCH_ERROR_STATE);
    CHECK(bench_app_close(&prepared_app) == (int32_t)TEST_ZERO);
    CHECK((prepared_backend.opened == FALSE) && (prepared_app.state == BENCH_STATE_STOPPED));

    /* Clock regression takes precedence over simultaneous cancellation before any STATUS. */
    prepared_app = (bench_app_t){.state = BENCH_STATE_INITIAL};
    prepared_backend = (sensor_port_simulated_t){.registers = {[SENSOR_SIM_REG_STATUS] = ANGLE_SENSOR_MD_MASK}};
    prepared_wait_us = TEST_CLOCK_REWIND_US;
    prepared_admitted = FALSE;
    CHECK(bench_app_prepare(&prepared_app, &profile, TEST_ONE, prv_now, &prepared_clock_us) == (int32_t)TEST_ZERO);
    CHECK(sensor_port_simulated_bind(&prepared_app.port, &prepared_backend, prv_now, &prepared_clock_us) ==
          (int32_t)TEST_ZERO);
    prepared_app.prepare_sensor_read = prv_prepare_read;
    prepared_app.prepare_sensor_context = &prepared_wait_us;
    CHECK(bench_app_open(&prepared_app) == BENCH_ERROR_TIMING);
    CHECK((prepared_backend.attempts == TEST_ZERO) && (prepared_backend.opened == TRUE));
    CHECK(bench_app_close(&prepared_app) == (int32_t)TEST_ZERO);
}

/**
 * \brief           Consume one fragment and reassemble its payload for inspection.
 * \param[in]       bytes: One SDF1 fragment.
 * \param[in]       length: Encoded fragment length.
 * \return          Accepted length, or a short write when requested.
 */
static int32_t prv_writer(const void* bytes, uint32_t length)
{
    const uint8_t* frame = (const uint8_t*)bytes;
    uint32_t payload = TEST_ZERO;
    int32_t written = (int32_t)length;

    /* Check the actual SDF1 frame size, marker and line boundary. */
    CHECK((length <= BENCH_SENSOR_FRAME_BYTES) && (length > (TEST_FRAME_HEADER + TEST_ONE)));
    if ((length <= BENCH_SENSOR_FRAME_BYTES) && (length > (TEST_FRAME_HEADER + TEST_ONE)))
    {
        CHECK(memcmp(frame, "SDF1 ", sizeof("SDF1 ") - TEST_ONE) == (int32_t)TEST_ZERO);
        CHECK(frame[length - TEST_ONE] == (uint8_t)'\n');
        payload = length - TEST_FRAME_HEADER - TEST_ONE;

        /* Add only complete payloads, with a bound independent of the requested failure. */
        if (short_write == TRUE)
        {
            --written;
        }
        else
        {
            CHECK(payload <= (BENCH_SENSOR_RECORD_BYTES - record_length));
            if (payload <= (BENCH_SENSOR_RECORD_BYTES - record_length))
            {
                (void)memcpy(&record[record_length], &frame[TEST_FRAME_HEADER], payload);
                record_length += payload;
                record[record_length] = TEST_ZERO;
                ++frame_count;
            }
        }
    }

    return written;
}

/**
 * \brief           Supply worst-case formatting widths for resource diagnostics.
 * \param[out]      metrics: Service-owned metrics storage.
 */
static void prv_metrics(bench_console_metrics_t* metrics)
{
    /* Fill each metric with its widest representable decimal value. */
    *metrics = (bench_console_metrics_t){
        .acquisition_stack_free = UINT32_MAX,
        .service_stack_free = UINT32_MAX,
        .heap_free = UINT32_MAX,
        .heap_min = UINT32_MAX,
        .heap_largest = UINT32_MAX,
    };
}

/**
 * \brief           Count each bounded frame emitted by the armed console.
 * \param[in]       bytes: Complete SDF1 frame.
 * \param[in]       length: Encoded frame size including LF.
 * \return          Accepted byte count.
 */
static int32_t prv_armed_writer(const void* bytes, uint32_t length)
{
    const uint8_t* frame = (const uint8_t*)bytes;
    int32_t written = (int32_t)length;

    /* Exercise the unchanged frame envelope while observing first-report admission. */
    CHECK((length > TEST_ZERO) && (length <= BENCH_SENSOR_FRAME_BYTES));
    if ((length > TEST_ZERO) && (length <= BENCH_SENSOR_FRAME_BYTES))
    {
        CHECK(frame[length - TEST_ONE] == (uint8_t)'\n');
        ++armed_frames;
    }

    return written;
}

/**
 * \brief           Verify one rejected arm operation preserves every console field.
 * \param[in]       now_us: Candidate controller timestamp.
 * \param[in]       expected: Expected project error.
 */
static void prv_reject_console_arm(uint64_t now_us, int32_t expected)
{
    /* Compare the complete initialized context, including its record and counters. */
    armed_reference = armed_console;
    CHECK(bench_console_arm_first_report(&app, now_us) == expected);
    CHECK(memcmp(&armed_console, &armed_reference, sizeof(armed_console)) == (int32_t)TEST_ZERO);
}

/**
 * \brief           Check first-report arming boundaries without delaying acquisition or resetting counters.
 */
static void prv_console_arming(void)
{
    bench_sensor_counters_t counters = app.sensor_counters;
    uint64_t arm_us = (uint64_t)clock_us;
    uint64_t first_report_us = arm_us + (uint64_t)TEST_REPORT_US;
    uint32_t sequence = app.published.sequence;
    uint32_t attempts = backend.attempts;
    uint32_t tick = TEST_ZERO;
    uint32_t frame = TEST_ZERO;
    uint32_t previous_frames = TEST_ZERO;

    /* Absent storage or callback bindings cannot change the supplied console. */
    app.console = &armed_console;
    armed_reference = armed_console;
    CHECK(bench_console_arm_first_report(NULL, arm_us) == BENCH_ERROR_ARGUMENT);
    CHECK(memcmp(&armed_console, &armed_reference, sizeof(armed_console)) == (int32_t)TEST_ZERO);
    prv_reject_console_arm(arm_us, BENCH_ERROR_ARGUMENT);
    CHECK(bench_console_init(&armed_console, TRUE, prv_armed_writer, NULL) == (int32_t)TEST_ZERO);
    app.console = NULL;
    prv_reject_console_arm(arm_us, BENCH_ERROR_ARGUMENT);
    app.console = &armed_console;
    app.clock = NULL;
    prv_reject_console_arm(arm_us, BENCH_ERROR_ARGUMENT);
    app.clock = prv_now;

    /* Stop, invalid clocks and a deadline beyond the shared clock domain are nonmutating. */
    atomic_store_explicit(&app.copy_admission, TEST_ZERO, memory_order_release);
    prv_reject_console_arm(arm_us, BENCH_ERROR_STATE);
    atomic_store_explicit(&app.copy_admission, TEST_ONE, memory_order_release);
    prv_reject_console_arm(UINT64_MAX, BENCH_ERROR_TIMING);
    prv_reject_console_arm((uint64_t)INT64_MAX, BENCH_ERROR_OVERFLOW);
    prv_reject_console_arm((uint64_t)INT64_MAX - (uint64_t)TEST_REPORT_US + TEST_ONE, BENCH_ERROR_OVERFLOW);
    armed_console.last_call_us = arm_us + TEST_ONE;
    prv_reject_console_arm(arm_us, BENCH_ERROR_TIMING);
    prv_reject_console_arm(arm_us + TEST_ONE, BENCH_ERROR_STATE);
    armed_console.last_call_us = TEST_ZERO;

    /* Neither an in-flight frame nor a previously formatted record can be rescheduled. */
    armed_console.emission.length = TEST_ONE;
    prv_reject_console_arm(arm_us, BENCH_ERROR_STATE);
    armed_console.emission.length = TEST_ZERO;
    armed_console.record_length = TEST_ONE;
    prv_reject_console_arm(arm_us, BENCH_ERROR_STATE);
    armed_console.record_length = TEST_ZERO;

    /* Admit the exact addition boundary, then restore the unused fixture for the cadence scenario. */
    armed_reference = armed_console;
    CHECK(bench_console_arm_first_report(&app, (uint64_t)INT64_MAX - (uint64_t)TEST_REPORT_US) == (int32_t)TEST_ZERO);
    CHECK(armed_console.next_report_us == (uint64_t)INT64_MAX);
    armed_console = armed_reference;

    /* Only the first deadline and observed clock change when the controller arms the service. */
    CHECK(bench_console_arm_first_report(&app, arm_us) == (int32_t)TEST_ZERO);
    CHECK((armed_console.next_report_us == first_report_us) && (armed_console.last_call_us == arm_us));
    CHECK((armed_console.emission.sequence == TEST_ZERO) && (armed_console.emission.dropped == TEST_ZERO));
    CHECK(memcmp(&app.sensor_counters, &counters, sizeof(counters)) == (int32_t)TEST_ZERO);
    CHECK((app.published.sequence == sequence) && (backend.attempts == attempts));
    prv_reject_console_arm(arm_us, BENCH_ERROR_STATE);

    /* Continue the RAW grid and cumulative accounting while every early console call stays silent. */
    for (tick = TEST_ZERO; (tick < TEST_REPORT_CYCLES) && (app.next_sample_us < first_report_us); ++tick)
    {
        prv_cycle();
        CHECK(bench_console_report(&app, (uint64_t)clock_us) == (int32_t)TEST_ZERO);
        CHECK((armed_frames == TEST_ZERO) && (armed_console.emission.sequence == TEST_ZERO));
    }
    CHECK((backend.attempts > attempts) && (app.published.sequence > sequence));
    CHECK((app.sensor_counters.bus_error == counters.bus_error) &&
          (app.sensor_counters.diagnostic_error == counters.diagnostic_error));

    /* The last microsecond before the first deadline still performs no copy, formatting or emission. */
    clock_us = (int64_t)(first_report_us - TEST_ONE);
    CHECK(bench_console_report(&app, (uint64_t)clock_us) == (int32_t)TEST_ZERO);
    CHECK((armed_frames == TEST_ZERO) && (armed_console.record_length == TEST_ZERO) &&
          (armed_console.next_report_us == first_report_us));

    /* At the exact deadline capture the current accumulated counters and emit one frame. */
    clock_us = (int64_t)first_report_us;
    CHECK(bench_console_report(&app, (uint64_t)clock_us) == (int32_t)TEST_ZERO);
    CHECK((armed_frames == TEST_ONE) && (armed_console.emission.sequence == TEST_ONE));
    CHECK(armed_console.next_report_us == first_report_us + (uint64_t)TEST_REPORT_US);
    CHECK(memcmp(&armed_console.snapshot.counters, &app.published.counters, sizeof(counters)) == (int32_t)TEST_ZERO);
    CHECK(armed_console.snapshot.raw_error == app.published.raw_error);
    CHECK(armed_console.snapshot.raw_attempt.duration_present == app.published.raw_attempt.duration_present);
    prv_reject_console_arm((uint64_t)clock_us, BENCH_ERROR_STATE);
    for (frame = TEST_ZERO; frame < TEST_MAX_FRAMES; ++frame)
    {
        CHECK(bench_console_report(&app, (uint64_t)clock_us) == (int32_t)TEST_ZERO);
    }
    CHECK((armed_console.emission.length == TEST_ZERO) && (armed_console.emission.sequence == TEST_ONE));

    /* Subsequent reports retain the same inclusive one-second admission boundary. */
    previous_frames = armed_frames;
    clock_us += TEST_REPORT_US - TEST_ONE;
    CHECK(bench_console_report(&app, (uint64_t)clock_us) == (int32_t)TEST_ZERO);
    CHECK((armed_frames == previous_frames) && (armed_console.emission.sequence == TEST_ONE));
    ++clock_us;
    CHECK(bench_console_report(&app, (uint64_t)clock_us) == (int32_t)TEST_ZERO);
    CHECK((armed_frames == previous_frames + TEST_ONE) && (armed_console.emission.sequence == TEST_TWO));

    /* Closing admission rejects arming and abandons pending output without altering sensor counters. */
    counters = app.sensor_counters;
    atomic_store_explicit(&app.copy_admission, TEST_ZERO, memory_order_release);
    prv_reject_console_arm((uint64_t)clock_us, BENCH_ERROR_STATE);
    CHECK(bench_console_report(&app, (uint64_t)clock_us) == BENCH_ERROR_STATE);
    CHECK((armed_frames == previous_frames + TEST_ONE) && (armed_console.emission.length == TEST_ZERO));
    CHECK(memcmp(&app.sensor_counters, &counters, sizeof(counters)) == (int32_t)TEST_ZERO);
    atomic_store_explicit(&app.copy_admission, TEST_ONE, memory_order_release);
    app.console = NULL;
}

/**
 * \brief           Verify full-width record framing, report cadence and short-write drop.
 */
static void prv_console(void)
{
    uint32_t frame = TEST_ZERO;
    uint32_t last_frame_count = TEST_ZERO;

    /* Exercise 19-digit dates, saturated counters and signed 32-bit lower bounds. */
    clock_us = INT64_MAX - (TEST_REPORT_US * (TEST_TWO + TEST_ONE));
    app.published.published_us = (uint64_t)clock_us;
    app.published.sequence = UINT32_MAX;
    app.published.sample.sample_us = (uint64_t)clock_us - UINT32_MAX;
    app.published.sample.valid = TRUE;
    app.published.sample.raw_angle = UINT16_MAX;
    app.published.raw_attempt = (sensor_port_attempt_t){
        .cause = SENSOR_PORT_CAUSE_CLOCK,
        .duration_us = UINT32_MAX,
        .duration_present = TRUE,
    };
    app.published.raw_error = INT32_MIN;
    app.published.diagnostic.status_present = TRUE;
    app.published.diagnostic.status_time_us = app.published.sample.sample_us;
    app.published.diagnostic.automatic_gain = UINT8_MAX;
    app.published.diagnostic.magnitude = UINT16_MAX;
    app.published.diagnostic.status = UINT8_MAX;
    app.published.rotation.angle_mdeg = UINT32_MAX;
    app.published.rotation.speed_mdeg_per_second = INT32_MIN;
    app.published.rotation.acceleration_mdeg_per_second_squared = INT32_MIN;
    app.published.sample_interval_us = UINT32_MAX;
    app.published.phase_counts = (bench_phase_counts_t){
        .last_phase_us = (uint64_t)clock_us,
        .stopped = UINT32_MAX,
        .steady = UINT32_MAX,
        .accelerating = UINT32_MAX,
        .decelerating = UINT32_MAX,
        .reversing = UINT32_MAX,
        .invalid = UINT32_MAX,
    };
    app.published.counters = (bench_sensor_counters_t){
        .bus_error = UINT32_MAX,
        .diagnostic_error = UINT32_MAX,
        .missed_deadline = UINT32_MAX,
        .publish_drop = UINT32_MAX,
    };
    /* Drain a complete record using one bounded fragment per service call. */
    CHECK(bench_console_init(&console, TRUE, prv_writer, prv_metrics) == (int32_t)TEST_ZERO);
    app.console = &console;
    console.copy_us = UINT32_MAX;
    console.console_us = UINT32_MAX;
    console.emission.dropped = UINT32_MAX - TEST_TWO;
    for (frame = TEST_ZERO; frame < TEST_MAX_FRAMES; ++frame)
    {
        CHECK(bench_console_report(&app, (uint64_t)clock_us) == (int32_t)TEST_ZERO);
    }
    CHECK((console.emission.length == TEST_ZERO) && (console.emission.sequence == TEST_ONE));
    CHECK((frame_count > TEST_ONE) && (record_length == BENCH_SENSOR_RECORD_BYTES));
    CHECK(strstr((const char*)record, " raw_valid=0 ") != NULL);
    CHECK(strstr((const char*)record, " read_us=4294967295 rt=1 rc=11 e=-2147483648 ") != NULL);
    CHECK(memcmp(record, "SENSOR bus=virtual source=simulated",
                 sizeof("SENSOR bus=virtual source=simulated") - TEST_ONE) == (int32_t)TEST_ZERO);

    /* A short write abandons the record immediately, then enforces the next admission boundary. */
    short_write = TRUE;
    last_frame_count = frame_count;
    clock_us += TEST_REPORT_US;
    CHECK(bench_console_report(&app, (uint64_t)clock_us) == BENCH_ERROR_IO);
    CHECK((console.emission.length == TEST_ZERO) && (console.emission.dropped == (UINT32_MAX - TEST_ONE)));
    CHECK(bench_console_report(&app, (uint64_t)clock_us) == (int32_t)TEST_ZERO);
    CHECK((frame_count == last_frame_count) && (console.emission.sequence == TEST_TWO));

    /* A corrupted cause must fail the entire record without sending a fragment. */
    clock_us += TEST_REPORT_US;
    app.published.raw_attempt.cause = (sensor_port_cause_t)(SENSOR_PORT_CAUSE_CLOCK + TEST_ONE);
    CHECK(bench_console_report(&app, (uint64_t)clock_us) == BENCH_ERROR_RANGE);
    CHECK((frame_count == last_frame_count) && (console.emission.length == TEST_ZERO));
}

/******************************************************************************/
/*                        PUBLIC FUNCTION DEFINITIONS                         */
/******************************************************************************/

/**
 * \brief           Run the portable acquisition and console component scenarios.
 * \return          Zero on success, otherwise a failed test process status.
 */
int32_t main(void)
{
    int32_t ret = 0;

    /* Exercise the component through its public owner and consumer entry points. */
    prv_acquisition();
    prv_raw_attempts();
    prv_transfer_timing();
    prv_prepared_acquisition();
    prv_console_arming();
    prv_console();

    /* Closing the owner rejects new copies, reads and implicit reuse. */
    CHECK(bench_app_close(&app) == (int32_t)TEST_ZERO);
    CHECK((app.published.raw_attempt.cause == SENSOR_PORT_CAUSE_NONE) &&
          (app.published.raw_attempt.duration_present == FALSE) && (app.published.raw_error == (int32_t)TEST_ZERO));
    CHECK(bench_snapshot_copy(&app, &view) == BENCH_ERROR_STATE);
    CHECK(bench_acquisition_step(&app, (uint64_t)clock_us) == BENCH_ERROR_STATE);
    CHECK(bench_app_open(&app) == BENCH_ERROR_STATE);
    CHECK(backend.opened == FALSE);

    /* Convert the assertion result into the host process status. */
    if (failures > TEST_ZERO)
    {
        ret = TEST_ERROR;
    }

    return ret;
}

