/**
 * \file            test_bench_acquisition_independent.c
 * \brief           Independent timing, recovery and publication scenarios for D-14 through D-17.
 */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include <inttypes.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32) /* Run independent readers with the native host thread API. */
#include <windows.h>
#undef TRUE  /* Use the project boolean constants below. */
#undef FALSE /* Use the project boolean constants below. */
#endif       /* defined(_WIN32) */

#include "bench_app.h"
#include "bench_console.h"
#include "bench_snapshot.h"
#include "sensor_port_simulated.h"

/******************************************************************************/
/*                              PRIVATE DEFINES                               */
/******************************************************************************/

/* ----------------------------- HARNESS DEFINES ---------------------------- */

#define ZERO ((uint32_t)0)          /* Origin, empty count or successful result. */
#define ONE ((uint32_t)1)           /* Unit or single step. */
#define TWO ((uint32_t)2)           /* Two distinct operations or readers. */
#define THREE ((uint32_t)3)         /* Number of skipped deadlines in the late wake. */
#define FOUR ((uint32_t)4)          /* Deadline offset after the late wake. */
#define TEST_READERS UINT32_C(2)    /* Independent reader threads. */
#define TEST_WRITES UINT32_C(8000)  /* Bounded concurrent publication attempts. */
#define TEST_READS UINT32_C(12000)  /* Bounded attempts per concurrent reader. */
#define TEST_JOIN_MS UINT32_C(5000) /* Upper bound for a host thread or event wait. */
#define HOST_FAILED ((int32_t)1)    /* Test executable failed. */
#define CHECK(condition) (prv_check((condition), #condition, (uint32_t)__LINE__)) /* Always-active test assertion. */

/* ----------------------------- PROFILE DEFINES ---------------------------- */

#define SDA_PIN ((uint32_t)21)            /* Wiring of SDA. */
#define SCL_PIN ((uint32_t)22)            /* Wiring of SCL. */
#define BUS_HZ ((uint32_t)400000)         /* Fixed I2C clock rate. */
#define TIMEOUT_US ((uint32_t)1000)       /* Requested SDK wait. */
#define MAX_TRANSFER_US ((uint32_t)2000)  /* Inclusive measured backend duration. */
#define WAIT_MS ((uint32_t)1)             /* Backend timeout in exactly one millisecond. */
#define PERIOD_US ((uint32_t)10000)       /* Sample schedule period. */
#define MAX_INTERVAL_US ((uint32_t)20000) /* Inclusive sample freshness bound. */
#define DIAGNOSTIC_US ((uint32_t)100000)  /* STATUS diagnostic cycle. */
#define MAX_AGE_US ((uint32_t)250000)     /* Inclusive magnetic freshness bound. */
#define RESERVE_US ((uint32_t)3000)       /* Minimum remaining diagnostic slot. */
#define WINDOW ((uint32_t)8)              /* Number of qualified deltas for velocity. */
#define ACCEL_US ((uint32_t)100000)       /* Minimum acceleration center separation. */
#define SPEED_LIMIT ((uint32_t)3600000)   /* Test maximum angular speed. */
#define STOP_THRESHOLD ((uint32_t)3000)   /* Stop threshold. */
#define RESUME_THRESHOLD ((uint32_t)6000) /* Resume threshold. */
#define PHASE_ENTER ((uint32_t)60000)     /* Phase entry acceleration threshold. */
#define PHASE_EXIT ((uint32_t)30000)      /* Phase exit acceleration threshold. */
#define STOP_HOLD_US ((uint32_t)200000)   /* Stop confirmation duration. */
#define PHASE_HOLD_US ((uint32_t)100000)  /* Phase confirmation duration. */
#define SPEED_SIGN ((int32_t)1)           /* Mounting sign. */
#define SLACK ((uint16_t)2)               /* Small allowance for quantization. */

/* ------------------------------- TEST DATA -------------------------------- */

#define ORIGIN_US UINT64_C(1099511627776)    /* Monotonic baseline above 32 bits. */
#define BOOT_ID UINT64_C(0xFEDCBA9876543210) /* Full-width session marker. */
#define READ_US ((uint32_t)100)              /* Nominal register transaction duration. */
#define STEP_COUNTS ((uint16_t)4)            /* Constant-motion test stimulus. */
#define REG_STATUS ((uint8_t)0x0B)           /* STATUS pointer. */
#define REG_RAW ((uint8_t)0x0C)              /* RAW_ANGLE pointer. */
#define REG_AGC ((uint8_t)0x1A)              /* Gain pointer. */
#define REG_MAG ((uint8_t)0x1B)              /* Magnitude pointer. */
#define REG_NO_FAULT ((uint8_t)0)            /* No injected failure. */
#define MD ((uint8_t)0x20)                   /* Healthy magnet report. */
#define MAG_HIGH ((uint8_t)0x03)             /* Magnitude high byte. */
#define MAG_LOW ((uint8_t)0x72)              /* Magnitude low byte. */
#define AGC ((uint8_t)0x80)                  /* Gain register value. */
#define SHIFT_BYTE ((uint32_t)8)             /* High byte shift width. */
#define MASK_BYTE ((uint16_t)0xFF)           /* Low byte mask. */
#define ANGLE_MASK UINT32_C(0x0FFF)          /* Twelve-bit raw angle field. */
#define SIMULATED_RAW UINT16_C(0x0372)       /* Scripted position in the actual simulated backend. */
#define PORT_CLOCK_FAILURE ((int64_t) - 1)   /* Missing SDK clock observation. */
#define NATIVE_REFUSAL ((int32_t)0x108)      /* Representative native I/O failure. */
#define NATIVE_NO_MEMORY ((int32_t)0x101)    /* Native allocation refusal. */

/* ------------------------------ SDF1 DEFINES ------------------------------- */

#define REPORT_US UINT32_C(1000000) /* Minimum interval between new records. */
#define FRAME_LIMIT UINT32_C(64)    /* Wire limit including the line terminator. */
#define RECORD_LIMIT UINT32_C(767)  /* Maximum decoded record size. */
#define FRAME_OVERHEAD UINT32_C(24) /* SDF1 header and line terminator bytes. */
#define FRAME_COUNT UINT32_C(20)    /* At most this many frames fit in a full record. */
#define SDF_PREFIX "SDF1 "          /* Literal prefix recognized by the established wire parser. */

/******************************************************************************/
/*                               PRIVATE TYPES                                */
/******************************************************************************/

/**
 * \brief           Scripted synchronous sensor backend.
 */
typedef struct test_port
{
    int64_t now;                 /*!< Shared owner time in signed backend units. */
    int64_t prepare_us;          /*!< Signed clock change during scheduler preparation. */
    int64_t clock_failure_at_us; /*!< Port timestamp that will be unavailable. */
    uint32_t raw_reads;          /*!< Dispatched RAW transfers. */
    uint32_t diag_reads;         /*!< Dispatched STATUS, AGC and magnitude transfers. */
    uint32_t status_reads;       /*!< Dispatched magnetic STATUS transfers. */
    uint32_t opens;              /*!< SDK creation attempts. */
    uint32_t closes;             /*!< SDK release attempts. */
    uint32_t prepare_calls;      /*!< Explicit scheduler preparation calls. */
    uint32_t prepare_opens;      /*!< Completed opens observed by the callback. */
    uint32_t prepare_diag_reads; /*!< Transfers observed before the callback returned. */
    uint32_t launch_wait_us;     /*!< Delay before forwarding the selected transfer. */
    uint32_t raw_us;             /*!< Measured RAW duration selected by the scenario. */
    uint16_t angle;              /*!< Scripted raw position. */
    uint8_t fail_reg;            /*!< Pointer whose transport fails, or zero. */
    uint8_t status;              /*!< Scripted magnetic STATUS field. */
    bool cancel_prepare;         /*!< Simulate stop during preparation. */
    bool fail_open;              /*!< Inject an opaque SDK constructor failure. */
    bool fail_close;             /*!< Inject a refused close retaining an object. */
} test_port_t;

/**
 * \brief           Observable output of the service writer used for SDF1 tests.
 */
typedef struct test_sink
{
    uint32_t calls;       /*!< Number of frame write attempts. */
    uint32_t bytes;       /*!< Sum of frame payloads in this record. */
    bool short_write;     /*!< Simulate a writer that only accepts part of a frame. */
    bool run_acquisition; /*!< Execute one producer cycle during a writer call. */
    bool suppress_output; /*!< Keep independent console scheduling fixtures out of the parser stream. */
} test_sink_t;

#if defined(_WIN32) /* Native suspension and concurrent reader fixtures. */
/**
 * \brief           Events for a reader parked while it owns the publication word.
 */
typedef struct suspended_reader
{
    HANDLE ready;   /*!< Signaled after claiming the word. */
    HANDLE release; /*!< Signaled when the refused attempts have been checked. */
} suspended_reader_t;

/**
 * \brief           State written by one native reader and collected after its join.
 */
typedef struct concurrent_reader
{
    HANDLE start;       /*!< Common start signal for both readers. */
    uint32_t copies;    /*!< Successful and coherent reader copies. */
    uint32_t bad_reads; /*!< Unexpected errors or torn observations. */
} concurrent_reader_t;
#endif /* defined(_WIN32) */

/******************************************************************************/
/*                        PRIVATE FUNCTION PROTOTYPES                         */
/******************************************************************************/

static int32_t prv_open(void* context, const bench_config_t* config, sensor_port_lifecycle_t* lifecycle);
static int32_t prv_close(void* context, sensor_port_lifecycle_t* lifecycle);
static int32_t prv_transfer(void* context, const uint8_t* tx, uint8_t* rx, uint32_t length, uint32_t timeout_ms,
                            sensor_port_transfer_t* transfer);
static int64_t prv_now(const void* context);
static int64_t prv_port_now(const void* context);
static void prv_run_to_status(void);

/******************************************************************************/
/*                             PRIVATE VARIABLES                              */
/******************************************************************************/

/** \brief Main simulation fixture, rebuilt only between quiescent scenarios. */
static bench_app_t app = {.state = ZERO};
/** \brief Small fixture for publication without acquisition or port dependencies. */
static bench_app_t snapshot_app = {.state = ZERO};
/** \brief Application-owned fake transport. */
static test_port_t backend = {.raw_us = READ_US};
/** \brief Frame sink owned by the offline test service. */
static test_sink_t sink = {.calls = ZERO};
/** \brief Report every failed assertion with a stable source location. */
static uint32_t failed = ZERO;
/** \brief Record the number of independent checks. */
static uint32_t checked = ZERO;
/** \brief One consumer-owned snapshot for deterministic tests. */
static bench_snapshot_t view = {.sequence = ZERO};
/** \brief D-10 configuration for every scenario. */
static const bench_config_t profile = {
    .bus_clock_hz = BUS_HZ,
    .sda_pin = SDA_PIN,
    .scl_pin = SCL_PIN,
    .sample_period_us = PERIOD_US,
    .sample_max_interval_us = MAX_INTERVAL_US,
    .bus_timeout_us = TIMEOUT_US,
    .diagnostic_period_us = DIAGNOSTIC_US,
    .diagnostic_max_age_us = MAX_AGE_US,
    .speed_window_length = WINDOW,
    .acceleration_interval_us = ACCEL_US,
    .acceleration_max_age_us = MAX_AGE_US,
    .max_speed_mdeg_per_second = SPEED_LIMIT,
    .stop_threshold_mdeg_per_second = STOP_THRESHOLD,
    .resume_threshold_mdeg_per_second = RESUME_THRESHOLD,
    .phase_enter_threshold = PHASE_ENTER,
    .phase_exit_threshold = PHASE_EXIT,
    .stop_hold_us = STOP_HOLD_US,
    .phase_hold_us = PHASE_HOLD_US,
    .speed_sign = SPEED_SIGN,
    .delta_slack_counts = SLACK,
};
/** \brief Real sensor port calls precisely these four fake operations. */
static const sensor_port_ops_t ops = {
    .open = prv_open,
    .close = prv_close,
    .transfer = prv_transfer,
    .now_us = prv_port_now,
};

/******************************************************************************/
/*                        PRIVATE FUNCTION DEFINITIONS                        */
/******************************************************************************/

/**
 * \brief           Record one invariant and its reproduction location.
 * \param[in]       condition: Observed invariant.
 * \param[in]       text: String form of the checked expression.
 * \param[in]       line: Source line.
 */
static void prv_check(bool condition, const char* text, uint32_t line)
{
    /* Complete independent checks even if one fixture fails. */
    ++checked;
    if (condition == FALSE)
    {
        ++failed;
        (void)fprintf(stderr, "line %" PRIu32 ": %s\n", line, text);
    }
}

/**
 * \brief           Simulate success or opaque failure of bus creation.
 * \param[in,out]   context: Test port counters and fault flags.
 * \param[in]       config: Requested immutable profile.
 * \param[out]      lifecycle: Observable SDK ownership and error status.
 * \return          Zero or the injected creation failure.
 */
static int32_t prv_open(void* context, const bench_config_t* config, sensor_port_lifecycle_t* lifecycle)
{
    test_port_t* port = (test_port_t*)context;
    int32_t ret = 0;

    /* Count admitted hardware creation requests and inject an opaque refusal. */
    CHECK(config == &profile);
    ++port->opens;
    if (port->fail_open == TRUE)
    {
        lifecycle->native_error = NATIVE_NO_MEMORY;
        lifecycle->quarantined = TRUE;
        ret = BENCH_ERROR_NO_MEMORY;
    }

    return ret;
}

/**
 * \brief           Simulate a release or a refusal with a retained handle.
 * \param[in,out]   context: Test port counters and fault flags.
 * \param[out]      lifecycle: Observable SDK ownership and error status.
 * \return          Zero or the injected release failure.
 */
static int32_t prv_close(void* context, sensor_port_lifecycle_t* lifecycle)
{
    test_port_t* port = (test_port_t*)context;
    int32_t ret = 0;

    /* Model retained ownership without pretending a failed close released the bus. */
    ++port->closes;
    if (port->fail_close == TRUE)
    {
        lifecycle->native_error = NATIVE_REFUSAL;
        lifecycle->cleanup_required = TRUE;
        ret = BENCH_ERROR_IO;
    }

    return ret;
}

/**
 * \brief           Read script-selected RAW and diagnostic registers.
 * \param[in,out]   context: Test port and shared clock.
 * \param[in]       tx: Single register-pointer byte.
 * \param[out]      rx: Port-owned receive scratch.
 * \param[in]       length: Requested receive bytes.
 * \param[in]       timeout_ms: Requested whole-millisecond timeout.
 * \param[out]      transfer: Transport status visible to the real port.
 * \return          Zero or the selected register fault.
 */
static int32_t prv_transfer(void* context, const uint8_t* tx, uint8_t* rx, uint32_t length, uint32_t timeout_ms,
                            sensor_port_transfer_t* transfer)
{
    test_port_t* port = (test_port_t*)context;
    int32_t ret = 0;

    /* Check distinct register widths and use one monotonic time domain for the scheduler. */
    CHECK(timeout_ms == WAIT_MS);
    port->now += port->launch_wait_us;
    transfer->received = length;
    transfer->native_present = TRUE;
    if (*tx == REG_RAW)
    {
        /* Simulated forward rotation with explicit conversion of the register bytes. */
        CHECK(length == TWO);
        ++port->raw_reads;
        port->now += port->raw_us;
        rx[ZERO] = (uint8_t)(port->angle >> SHIFT_BYTE);
        rx[ONE] = (uint8_t)(port->angle & MASK_BYTE);
    }
    else if (*tx == REG_STATUS)
    {
        /* The healthy magnetic status is independent of transport failure injection. */
        CHECK(length == ONE);
        ++port->diag_reads;
        ++port->status_reads;
        port->now += READ_US;
        rx[ZERO] = port->status;
    }
    else if (*tx == REG_AGC)
    {
        /* Pass distinct optional values to make mistaken register selection visible. */
        CHECK(length == ONE);
        ++port->diag_reads;
        port->now += READ_US;
        rx[ZERO] = AGC;
    }
    else if (*tx == REG_MAG)
    {
        /* Group both magnitude bytes into one transaction. */
        CHECK(length == TWO);
        ++port->diag_reads;
        port->now += READ_US;
        rx[ZERO] = MAG_HIGH;
        rx[ONE] = MAG_LOW;
    }
    else
    {
        /* Reject accesses outside the read-only sensor scenario. */
        CHECK(FALSE);
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* Let the real port reject and classify a fault on the selected register. */
    if ((ret == 0) && (*tx == port->fail_reg))
    {
        transfer->cause = SENSOR_PORT_CAUSE_NACK;
        transfer->native_error = NATIVE_REFUSAL;
        transfer->received = ZERO;
        ret = BENCH_ERROR_IO;
    }

    return ret;
}

/**
 * \brief           Read the common scripted monotonic clock.
 * \param[in]       context: Fixture providing signed microseconds.
 * \return          Clock reading in microseconds.
 */
static int64_t prv_now(const void* context)
{
    const test_port_t* port = (const test_port_t*)context;
    int64_t reading = port->now;

    return reading;
}

/**
 * \brief           Report a missing port clock observation without changing the app clock.
 * \param[in]       context: Fixture providing the port clock.
 * \return          Signed timestamp or a negative value when it is unavailable.
 */
static int64_t prv_port_now(const void* context)
{
    const test_port_t* port = (const test_port_t*)context;
    int64_t now_us = port->now;

    /* Allow the backend to succeed without a measurable end timestamp. */
    if (now_us == port->clock_failure_at_us)
    {
        now_us = PORT_CLOCK_FAILURE;
    }

    return now_us;
}

/**
 * \brief           Prepare a fresh quiescent fixture using the real portable app.
 */
static void prv_prepare(void)
{
    /* Replace only test storage to model a new boot. */
    (void)memset(&app, ZERO, sizeof(app));
    backend = (test_port_t){
        .now = (int64_t)ORIGIN_US,
        .raw_us = READ_US,
        .fail_reg = REG_NO_FAULT,
        .status = MD,
    };
    CHECK(bench_app_prepare(&app, &profile, BOOT_ID, prv_now, &backend) == ZERO);
    CHECK(sensor_port_bind(&app.port, &ops, &backend) == ZERO);
}

/**
 * \brief           Open and arm the portable acquisition with a healthy first STATUS.
 */
static void prv_arm(void)
{
    /* The owner completes initial work before the first sampling deadline is armed. */
    prv_prepare();
    CHECK(bench_app_open(&app) == ZERO);
    CHECK(bench_app_arm(&app, (uint64_t)backend.now) == ZERO);
}

/**
 * \brief           Execute one cycle at the exact next deadline.
 */
static void prv_cycle(void)
{
    /* Advance the raw position only once per deliberately selected deadline. */
    backend.now = (int64_t)app.next_sample_us;
    backend.angle += STEP_COUNTS;
    (void)bench_acquisition_step(&app, (uint64_t)backend.now);
}

/**
 * \brief           Supply and probe the independent reader clock after publication.
 * \param[in]       context: Standalone clock time, independent of the sensor backend.
 * \return          Current reader time.
 */
static int64_t prv_probe_clock(const void* context)
{
    uint32_t expected = BENCH_PUBLICATION_FREE;
    int64_t now_us = *(const int64_t*)context;
    bool claimed = FALSE;

    /* A reader clock must be callable after releasing shared ownership. */
    claimed =
        atomic_compare_exchange_strong_explicit(&snapshot_app.publication_lock_state, &expected, BENCH_PUBLICATION_BUSY,
                                                memory_order_acquire, memory_order_relaxed);
    CHECK(claimed == TRUE);
    if (claimed == TRUE)
    {
        atomic_store_explicit(&snapshot_app.publication_lock_state, BENCH_PUBLICATION_FREE, memory_order_release);
    }

    return now_us;
}

/**
 * \brief           Configure the publisher and reader directly through the snapshot interface.
 * \param[in]       clock: Independent reader time callback.
 * \param[in]       now_us: Storage read by the selected clock.
 */
static void prv_prepare_snapshot(sensor_port_clock_fn clock, const int64_t* now_us)
{
    /* Initialize both views with the same full-width session identifier. */
    CHECK(bench_snapshot_init(&snapshot_app.published, BOOT_ID) == ZERO);
    CHECK(bench_snapshot_init(&snapshot_app.publication_work, BOOT_ID) == ZERO);
    snapshot_app.config = &profile;
    snapshot_app.clock = clock;
    snapshot_app.clock_context = now_us;
    snapshot_app.sensor_counters = (bench_sensor_counters_t){.publish_drop = ZERO};
    atomic_store_explicit(&snapshot_app.publication_lock_state, BENCH_PUBLICATION_FREE, memory_order_relaxed);
    atomic_store_explicit(&snapshot_app.copy_admission, ONE, memory_order_relaxed);
}

/**
 * \brief           Offer one complete motif whose measurements encode its sequence.
 * \param[in]       tag: Expected sequence of the offered publication.
 * \param[in]       time_us: Common time prefix for this publication.
 * \return          Zero on success or the F24 refusal.
 */
static int32_t prv_publish_marker(uint32_t tag, uint64_t time_us)
{
    const sensor_sample_t sample = {
        .sample_us = time_us,
        .bus_duration_us = READ_US,
        .raw_angle = (uint16_t)(tag & ANGLE_MASK),
        .valid = TRUE,
    };
    const sensor_diagnostic_t diagnostic = {
        .status_time_us = time_us,
        .quality_time_us = time_us,
        .status = MD,
        .quality_present = TRUE,
        .status_present = TRUE,
        .magnet_ok = TRUE,
    };
    const rotation_result_t rotation = {
        .speed_center_us = time_us,
        .acceleration_center_us = time_us,
        .angle_mdeg = tag,
        .phase = BENCH_PHASE_STEADY,
        .speed_mdeg_per_second = (int32_t)tag,
        .angle_valid = TRUE,
        .speed_valid = TRUE,
        .acceleration_valid = TRUE,
    };
    int32_t ret = 0;

    /* Fields from each owner group must all carry the marker of the same write. */
    snapshot_app.publication_work.raw_attempt = (sensor_port_attempt_t){
        .transfer = {.native_error = (int32_t)tag, .native_present = TRUE},
        .cause = SENSOR_PORT_CAUSE_NACK,
        .end_us = time_us,
        .duration_us = tag,
        .end_present = TRUE,
        .duration_present = TRUE,
    };
    snapshot_app.publication_work.raw_error = -(int32_t)tag;
    snapshot_app.sensor_counters.bus_error = tag;
    snapshot_app.phase_counts.last_phase_us = time_us;
    snapshot_app.phase_counts.steady = tag;
    ret = bench_snapshot_publish(&snapshot_app, &sample, &diagnostic, &rotation, time_us);

    return ret;
}

/**
 * \brief           Exercise private age projection on copies of a single publication.
 */
static void prv_check_snapshot_ages(void)
{
    int64_t now_us = (int64_t)ORIGIN_US;

    /* F23 exposes no dates or valid measurements, and F25 refuses internal aliases. */
    prv_prepare_snapshot(prv_probe_clock, &now_us);
    CHECK(bench_snapshot_init(NULL, BOOT_ID) == BENCH_ERROR_ARGUMENT);
    CHECK(bench_snapshot_copy(&snapshot_app, &snapshot_app.published) == BENCH_ERROR_ARGUMENT);
    CHECK(bench_snapshot_copy(&snapshot_app, &snapshot_app.publication_work) == BENCH_ERROR_ARGUMENT);
    CHECK(bench_snapshot_copy(&snapshot_app, &view) == ZERO);
    CHECK((view.sequence == ZERO) && (view.boot_id == BOOT_ID));
    CHECK((view.sample_age_present == FALSE) && (view.diagnostic_age_present == FALSE));
    CHECK((view.sample.valid == FALSE) && (view.rotation.phase == BENCH_PHASE_INVALID));

    /* The sample-age ceiling is inclusive and reading has no sequence side effect. */
    CHECK(prv_publish_marker(ONE, ORIGIN_US) == ZERO);
    now_us = (int64_t)(ORIGIN_US + MAX_INTERVAL_US);
    CHECK(bench_snapshot_copy(&snapshot_app, &view) == ZERO);
    CHECK((view.sample_age_present == TRUE) && (view.sample_age_us == MAX_INTERVAL_US) && (view.sample.valid == TRUE));
    CHECK((view.rotation.speed_valid == TRUE) && (view.sequence == ONE));
    ++now_us;
    CHECK(bench_snapshot_copy(&snapshot_app, &view) == ZERO);
    CHECK((view.sample_age_us == MAX_INTERVAL_US + ONE) && (view.sample.valid == FALSE));
    CHECK((view.sample.raw_angle == ONE) && (view.rotation.angle_valid == FALSE));
    CHECK((view.rotation.speed_valid == FALSE) && (view.rotation.phase == BENCH_PHASE_INVALID));
    CHECK((view.phase_counts.steady == ONE) && (view.phase_counts.invalid == ZERO));
    CHECK((snapshot_app.published.sample.valid == TRUE) && (snapshot_app.published.rotation.speed_valid == TRUE));

    /* STATUS expiry clears its validity even when age is still measurable. */
    now_us = (int64_t)(ORIGIN_US + MAX_AGE_US);
    CHECK(bench_snapshot_copy(&snapshot_app, &view) == ZERO);
    CHECK((view.diagnostic_age_us == MAX_AGE_US) && (view.diagnostic.status_present == TRUE));
    ++now_us;
    CHECK(bench_snapshot_copy(&snapshot_app, &view) == ZERO);
    CHECK((view.diagnostic_age_us == MAX_AGE_US + ONE) && (view.diagnostic.status_present == FALSE));
    CHECK((view.diagnostic.quality_present == FALSE) && (snapshot_app.published.diagnostic.quality_present == TRUE));

    /* Large elapsed times saturate, and a future publication has no ages. */
    now_us = (int64_t)(ORIGIN_US + UINT32_MAX + ONE);
    CHECK(bench_snapshot_copy(&snapshot_app, &view) == ZERO);
    CHECK((view.sample_age_present == TRUE) && (view.sample_age_us == UINT32_MAX) && (view.sample.valid == FALSE));
    CHECK((view.diagnostic_age_present == TRUE) && (view.diagnostic_age_us == UINT32_MAX));
    CHECK((view.diagnostic.status_present == FALSE) && (snapshot_app.published.sequence == ONE));
    CHECK(prv_publish_marker(TWO, (uint64_t)now_us + ONE) == ZERO);
    CHECK(bench_snapshot_copy(&snapshot_app, &view) == ZERO);
    CHECK((view.sample_age_present == FALSE) && (view.diagnostic_age_present == FALSE));
    CHECK((view.sample.valid == FALSE) && (view.rotation.speed_valid == FALSE));
    CHECK((snapshot_app.published.sample.valid == TRUE) && (snapshot_app.published.sequence == TWO));
}

#if defined(_WIN32) /* Run the two-reader scenarios on the native validation host. */
/**
 * \brief           Park a reader after acquiring shared ownership and before releasing it.
 * \param[in,out]   context: Native synchronization events.
 * \return          Native thread exit status.
 */
static DWORD WINAPI prv_hold_reader(void* context)
{
    const suspended_reader_t* holder = (const suspended_reader_t*)context;
    uint32_t expected = BENCH_PUBLICATION_FREE;
    DWORD status = (DWORD)HOST_FAILED;
    bool claimed = FALSE;

    /* Occupy the real copy word as a reader preempted inside its protected section would. */
    claimed =
        atomic_compare_exchange_strong_explicit(&snapshot_app.publication_lock_state, &expected, BENCH_PUBLICATION_BUSY,
                                                memory_order_acquire, memory_order_relaxed);
    if (claimed == TRUE)
    {
        /* Bound this wait even if the tested publisher incorrectly blocks. */
        if ((SetEvent(holder->ready) != FALSE) && (WaitForSingleObject(holder->release, TEST_JOIN_MS) == WAIT_OBJECT_0))
        {
            status = (DWORD)ZERO;
        }
        atomic_store_explicit(&snapshot_app.publication_lock_state, BENCH_PUBLICATION_FREE, memory_order_release);
    }

    return status;
}

/**
 * \brief           Supply an immutable common clock to both concurrent readers.
 * \param[in]       context: Signed monotonic time fixed for this burst.
 * \return          Current reader time.
 */
static int64_t prv_frozen_clock(const void* context)
{
    int64_t now_us = *(const int64_t*)context;

    return now_us;
}

/**
 * \brief           Join a native scenario before reclaiming its stack-bound test context.
 * \param[in]       thread: Started thread with a bounded execution window.
 */
static void prv_join_reader(HANDLE thread)
{
    DWORD status = (DWORD)HOST_FAILED;
    bool joined = FALSE;

    /* A wedged thread still owns its context, so end the test process on expiry. */
    joined = (WaitForSingleObject(thread, TEST_JOIN_MS) == WAIT_OBJECT_0);
    CHECK(joined == TRUE);
    if (joined == FALSE)
    {
        exit(HOST_FAILED);
    }

    /* A finite native wait can still expose a missed signal in the scenario. */
    CHECK(GetExitCodeThread(thread, &status) != FALSE);
    CHECK(status == ZERO);
    (void)CloseHandle(thread);
}

/**
 * \brief           Force contention and check both refusal paths, recovery, and sequence wrap.
 */
static void prv_check_suspended_reader(void)
{
    suspended_reader_t holder = {
        .ready = CreateEventW(NULL, TRUE, FALSE, NULL),
        .release = CreateEventW(NULL, TRUE, FALSE, NULL),
    };
    uint8_t before[sizeof(bench_snapshot_t)] = {ZERO};
    HANDLE thread = NULL;
    const int64_t now_us = (int64_t)ORIGIN_US;
    bool signaled = FALSE;

    /* Start near wrap with a single ownership claim parked by another native thread. */
    prv_prepare_snapshot(prv_probe_clock, &now_us);
    CHECK(atomic_is_lock_free(&snapshot_app.publication_lock_state) == TRUE);
    snapshot_app.published.sequence = UINT32_MAX - ONE;
    snapshot_app.sensor_counters.publish_drop = UINT32_MAX - ONE;
    CHECK((holder.ready != NULL) && (holder.release != NULL));
    if ((holder.ready != NULL) && (holder.release != NULL))
    {
        thread = CreateThread(NULL, ZERO, prv_hold_reader, &holder, ZERO, NULL);
        CHECK(thread != NULL);
    }

    /* Preserve the entire destination representation on BUSY and saturate repeated drops. */
    if (thread != NULL)
    {
        signaled = (WaitForSingleObject(holder.ready, TEST_JOIN_MS) == WAIT_OBJECT_0);
        CHECK(signaled == TRUE);
        if (signaled == TRUE)
        {
            view = (bench_snapshot_t){.boot_id = BOOT_ID, .sequence = ONE};
            view.raw_attempt.end_us = ORIGIN_US;
            view.raw_attempt.duration_us = READ_US;
            view.raw_error = BENCH_ERROR_IO;
            (void)memcpy(before, &view, sizeof(view));
            CHECK(bench_snapshot_copy(&snapshot_app, &view) == BENCH_ERROR_BUSY);
            CHECK(memcmp(before, &view, sizeof(view)) == ZERO);
            CHECK(prv_publish_marker(ONE, ORIGIN_US) == BENCH_ERROR_BUSY);
            CHECK(prv_publish_marker(TWO, ORIGIN_US) == BENCH_ERROR_BUSY);
            CHECK(snapshot_app.sensor_counters.publish_drop == UINT32_MAX);
            CHECK(snapshot_app.published.sequence == UINT32_MAX - ONE);
            CHECK((snapshot_app.published.raw_attempt.duration_present == FALSE) &&
                  (snapshot_app.published.raw_error == (int32_t)ZERO));
        }

        /* Let the parked reader release its claim and join before inspecting the recovered state. */
        CHECK(SetEvent(holder.release) != FALSE);
        prv_join_reader(thread);
    }

    /* Show that success, and only success, increments and wraps the sequence. */
    if (signaled == TRUE)
    {
        CHECK(prv_publish_marker(THREE, ORIGIN_US) == ZERO);
        CHECK(bench_snapshot_copy(&snapshot_app, &view) == ZERO);
        CHECK((view.sequence == UINT32_MAX) && (view.sample.raw_angle == THREE));
        CHECK(view.counters.publish_drop == UINT32_MAX);
        CHECK(prv_publish_marker(FOUR, ORIGIN_US) == ZERO);
        CHECK(bench_snapshot_copy(&snapshot_app, &view) == ZERO);
        CHECK((view.sequence == ZERO) && (view.sample.raw_angle == FOUR));
        CHECK(bench_snapshot_copy(&snapshot_app, &view) == ZERO);
        CHECK((view.sequence == ZERO) && (view.counters.publish_drop == UINT32_MAX));
    }

    /* Close both synchronization objects even after setup failures. */
    if (holder.ready != NULL)
    {
        (void)CloseHandle(holder.ready);
    }
    if (holder.release != NULL)
    {
        (void)CloseHandle(holder.release);
    }
}

/**
 * \brief           Read bounded copies and detect marker combinations from different publications.
 * \param[in,out]   context: One reader's native start signal and outcome.
 * \return          Native thread exit status.
 */
static DWORD WINAPI prv_read_markers(void* context)
{
    concurrent_reader_t* reader = (concurrent_reader_t*)context;
    bench_snapshot_t copy = {.sequence = ZERO};
    uint64_t marker_time = ZERO;
    uint32_t previous = ZERO;
    uint32_t index = ZERO;
    DWORD status = (DWORD)HOST_FAILED;
    int32_t copy_result = BENCH_ERROR_STATE;

    /* A successful copy must agree across all field groups and keep sequence order. */
    if (WaitForSingleObject(reader->start, TEST_JOIN_MS) == WAIT_OBJECT_0)
    {
        for (index = ZERO; index < TEST_READS; ++index)
        {
            /* Check only the reader-owned view after the production copy returns. */
            copy_result = bench_snapshot_copy(&snapshot_app, &copy);
            if (copy_result == ZERO)
            {
                marker_time = ORIGIN_US + copy.sequence;
                if ((copy.raw_attempt.end_us != marker_time) || (copy.raw_attempt.duration_us != copy.sequence) ||
                    (copy.raw_attempt.transfer.native_error != (int32_t)copy.sequence) ||
                    (copy.raw_attempt.transfer.native_present != TRUE) || (copy.raw_error != -(int32_t)copy.sequence) ||
                    (copy.sequence < previous) || (copy.sequence == ZERO) || (copy.boot_id != BOOT_ID) ||
                    (copy.published_us != marker_time) || (copy.sample.sample_us != marker_time) ||
                    (copy.sample.raw_angle != (uint16_t)(copy.sequence & ANGLE_MASK)) ||
                    (copy.diagnostic.status_time_us != marker_time) || (copy.rotation.speed_center_us != marker_time) ||
                    (copy.rotation.angle_mdeg != copy.sequence) || (copy.rotation.speed_valid != TRUE) ||
                    (copy.counters.bus_error != copy.sequence) || (copy.phase_counts.steady != copy.sequence) ||
                    (copy.phase_counts.last_phase_us != marker_time))
                {
                    ++reader->bad_reads;
                }
                ++reader->copies;
                previous = copy.sequence;
            }
            else if (copy_result != BENCH_ERROR_BUSY)
            {
                ++reader->bad_reads;
            }
        }
        status = (DWORD)ZERO;
    }

    return status;
}

/**
 * \brief           Exercise the real CAS publication with one writer and two Win32 readers.
 */
static void prv_check_concurrent_motifs(void)
{
    concurrent_reader_t readers[TEST_READERS] = {{.start = NULL}};
    HANDLE threads[TEST_READERS] = {NULL};
    HANDLE start = CreateEventW(NULL, TRUE, FALSE, NULL);
    const int64_t now_us = (int64_t)(ORIGIN_US + TEST_WRITES + ONE);
    uint32_t tag = ONE;
    uint32_t index = ZERO;
    int32_t result = BENCH_ERROR_STATE;

    /* Seed the first real publication so every successful copy has a valid marker. */
    prv_prepare_snapshot(prv_frozen_clock, &now_us);
    CHECK(prv_publish_marker(tag, ORIGIN_US + tag) == ZERO);
    CHECK(start != NULL);
    if (start != NULL)
    {
        for (index = ZERO; index < TEST_READERS; ++index)
        {
            /* Both readers run the same contract checks using separate destinations. */
            readers[index].start = start;
            threads[index] = CreateThread(NULL, ZERO, prv_read_markers, &readers[index], ZERO, NULL);
            CHECK(threads[index] != NULL);
        }

        /* The next candidate reuses its sequence after a dropped publication. */
        CHECK(SetEvent(start) != FALSE);
        for (index = ZERO; index < TEST_WRITES; ++index)
        {
            /* Transient BUSY is allowed and the acquisition never waits for readers. */
            result = prv_publish_marker(tag + ONE, ORIGIN_US + tag + ONE);
            if (result == ZERO)
            {
                ++tag;
            }
            else
            {
                CHECK(result == BENCH_ERROR_BUSY);
            }
        }
        CHECK(tag > ONE);

        /* After both joins, evidence includes a successful copy from each reader. */
        for (index = ZERO; index < TEST_READERS; ++index)
        {
            /* Skip an absent thread after preserving the creation failure above. */
            if (threads[index] != NULL)
            {
                prv_join_reader(threads[index]);
                CHECK((readers[index].copies > ZERO) && (readers[index].bad_reads == ZERO));
            }
        }
        (void)CloseHandle(start);
    }
}
#endif /* defined(_WIN32) */

/**
 * \brief           Keep backend failure evidence when the launch wait exhausts the timing budget.
 */
static void prv_check_delayed_transfer(void)
{
    uint8_t destination[TWO] = {MD, AGC};
    uint64_t start_us = ZERO;

    /* Model separate wait and transfer times inside the backend invocation. */
    prv_arm();
    backend.launch_wait_us = TIMEOUT_US;
    backend.raw_us = MAX_TRANSFER_US - backend.launch_wait_us;
    backend.angle = SIMULATED_RAW;
    start_us = (uint64_t)backend.now;
    CHECK(sensor_port_read_registers(&app.port, REG_RAW, destination, TWO, TIMEOUT_US) == ZERO);
    CHECK((backend.raw_reads == ONE) && (app.port.last.duration_us == MAX_TRANSFER_US));
    CHECK((app.port.last.duration_present == TRUE) && (app.port.last.end_us == start_us + MAX_TRANSFER_US));
    CHECK((destination[ZERO] == MAG_HIGH) && (destination[ONE] == MAG_LOW));

    /* Preserve the destination and native success when elapsed time rejects the bytes. */
    destination[ZERO] = MD;
    destination[ONE] = AGC;
    ++backend.raw_us;
    CHECK(sensor_port_read_registers(&app.port, REG_RAW, destination, TWO, TIMEOUT_US) == BENCH_ERROR_TIMEOUT);
    CHECK((backend.raw_reads == TWO) && (app.port.last.duration_us == MAX_TRANSFER_US + ONE));
    CHECK((app.port.last.cause == SENSOR_PORT_CAUSE_MEASURED_TIMEOUT) &&
          (app.port.last.transfer.native_present == TRUE) && (app.port.last.transfer.native_error == (int32_t)ZERO));
    CHECK((destination[ZERO] == MD) && (destination[ONE] == AGC));

    /* Report the original failed transaction and the independent timing failure without retrying. */
    backend.fail_reg = REG_RAW;
    CHECK(sensor_port_read_registers(&app.port, REG_RAW, destination, TWO, TIMEOUT_US) == BENCH_ERROR_IO);
    CHECK((backend.raw_reads == THREE) && (app.port.last.timing_error == BENCH_ERROR_TIMEOUT));
    CHECK((app.port.last.cause == SENSOR_PORT_CAUSE_NACK) && (app.port.last.transfer.native_present == TRUE) &&
          (app.port.last.transfer.native_error == NATIVE_REFUSAL));
    CHECK((destination[ZERO] == MD) && (destination[ONE] == AGC));
}

/**
 * \brief           Verify RAW diagnostics survive a following F14 and never outlive their publication.
 */
static void prv_check_raw_evidence(void)
{
    uint64_t started_us = ZERO;
    uint32_t raw_reads = ZERO;

    /* Startup STATUS is a real observation, but the initial snapshot has no RAW attempt. */
    prv_arm();
    CHECK((app.port.last.duration_present == TRUE) && (backend.status_reads == ONE));
    CHECK(bench_snapshot_copy(&app, &view) == ZERO);
    CHECK((view.raw_error == (int32_t)ZERO) && (view.raw_attempt.duration_present == FALSE) &&
          (view.raw_attempt.transfer.native_present == FALSE));

    /* Admit the duration boundary even when a following gain read overwrites port.last. */
    backend.raw_us = MAX_TRANSFER_US;
    started_us = app.next_sample_us;
    prv_cycle();
    CHECK((backend.diag_reads == TWO) && (app.port.last.duration_us == READ_US));
    CHECK(bench_snapshot_copy(&app, &view) == ZERO);
    CHECK((view.sample.valid == TRUE) && (view.raw_error == (int32_t)ZERO));
    CHECK((view.raw_attempt.duration_present == TRUE) && (view.raw_attempt.duration_us == MAX_TRANSFER_US) &&
          (view.raw_attempt.end_present == TRUE) && (view.raw_attempt.end_us == started_us + MAX_TRANSFER_US));

    /* Reject one extra microsecond and preserve that proof across the following magnitude read. */
    ++backend.raw_us;
    started_us = app.next_sample_us;
    prv_cycle();
    CHECK((backend.diag_reads == THREE) && (app.port.last.duration_us == READ_US));
    CHECK(bench_snapshot_copy(&app, &view) == ZERO);
    CHECK((view.sample.valid == FALSE) && (view.raw_error == BENCH_ERROR_TIMEOUT));
    CHECK((view.raw_attempt.cause == SENSOR_PORT_CAUSE_MEASURED_TIMEOUT) &&
          (view.raw_attempt.timing_error == BENCH_ERROR_TIMEOUT) &&
          (view.raw_attempt.transfer.native_present == TRUE) &&
          (view.raw_attempt.transfer.native_error == (int32_t)ZERO));
    CHECK((view.raw_attempt.duration_present == TRUE) && (view.raw_attempt.duration_us == MAX_TRANSFER_US + ONE) &&
          (view.raw_attempt.end_us == started_us + MAX_TRANSFER_US + ONE));

    /* Preserve native error evidence and distinguish measurable work from a missing end time. */
    backend.raw_us = READ_US;
    backend.fail_reg = REG_RAW;
    prv_cycle();
    CHECK(bench_snapshot_copy(&app, &view) == ZERO);
    CHECK((view.raw_error == BENCH_ERROR_IO) && (view.raw_attempt.cause == SENSOR_PORT_CAUSE_NACK) &&
          (view.raw_attempt.transfer.native_error == NATIVE_REFUSAL));
    CHECK((view.raw_attempt.duration_present == TRUE) && (view.raw_attempt.duration_us == READ_US));
    backend.fail_reg = REG_NO_FAULT;
    backend.clock_failure_at_us = (int64_t)(app.next_sample_us + READ_US);
    prv_cycle();
    CHECK(bench_snapshot_copy(&app, &view) == ZERO);
    CHECK((view.raw_error == BENCH_ERROR_TIMING) && (view.raw_attempt.cause == SENSOR_PORT_CAUSE_CLOCK));
    CHECK((view.raw_attempt.end_present == FALSE) && (view.raw_attempt.duration_present == FALSE) &&
          (view.raw_attempt.transfer.native_present == TRUE));

    /* Publish a clock fault without a slot, and require the previous RAW evidence to be absent. */
    raw_reads = backend.raw_reads;
    CHECK(bench_acquisition_step(&app, ORIGIN_US) == BENCH_ERROR_TIMING);
    CHECK((backend.raw_reads == raw_reads) && (bench_snapshot_copy(&app, &view) == ZERO));
    CHECK((view.raw_error == (int32_t)ZERO) && (view.raw_attempt.cause == SENSOR_PORT_CAUSE_NONE) &&
          (view.raw_attempt.end_present == FALSE) && (view.raw_attempt.duration_present == FALSE) &&
          (view.raw_attempt.transfer.native_present == FALSE));
    CHECK(bench_app_close(&app) == ZERO);
}

/**
 * \brief           Prove the absolute deadline grid skips late slots without replay.
 */
static void prv_check_deadlines(void)
{
    uint64_t first_us = ZERO;
    uint64_t crossing_us = ZERO;
    uint64_t last_raw_us = ZERO;
    uint32_t reads = ZERO;
    uint32_t index = ZERO;

    /* Start three slots late and require a single bus read in the most recent due slot. */
    prv_arm();
    first_us = app.next_sample_us;
    backend.now = (int64_t)(first_us + THREE * PERIOD_US + READ_US);
    reads = backend.raw_reads;
    (void)bench_acquisition_step(&app, (uint64_t)backend.now);
    CHECK(backend.raw_reads == reads + ONE);
    CHECK(app.next_sample_us == first_us + FOUR * PERIOD_US);
    CHECK(app.sensor_counters.missed_deadline == THREE);

    /* A slow raw transfer crosses two more slots and the next slot must be strictly future. */
    crossing_us = app.next_sample_us;
    backend.raw_us = TWO * PERIOD_US;
    prv_cycle();
    CHECK(backend.raw_reads == reads + TWO);
    CHECK(app.next_sample_us == crossing_us + THREE * PERIOD_US);
    CHECK(app.sensor_counters.missed_deadline == THREE + TWO);
    CHECK(bench_snapshot_copy(&app, &view) == ZERO);
    CHECK((view.sample.valid == FALSE) && (view.rotation.speed_valid == FALSE));

    /* Revisiting a consumed slot or a backed-up clock must not dispatch another transfer. */
    (void)bench_acquisition_step(&app, (uint64_t)backend.now);
    CHECK((backend.raw_reads == reads + TWO) && (app.sensor_counters.missed_deadline == THREE + TWO));
    --backend.now;
    CHECK(bench_acquisition_step(&app, (uint64_t)backend.now) == BENCH_ERROR_TIMING);
    CHECK(backend.raw_reads == reads + TWO);

    /* A huge late gap must saturate the skip counter instead of wrapping or replaying cycles. */
    prv_arm();
    app.sensor_counters.missed_deadline = UINT32_MAX - ONE;
    backend.now = (int64_t)(app.next_sample_us + (uint64_t)UINT32_MAX * PERIOD_US);
    (void)bench_acquisition_step(&app, (uint64_t)backend.now);
    CHECK((backend.raw_reads == ONE) && (app.sensor_counters.missed_deadline == UINT32_MAX));
    CHECK(app.next_sample_us > (uint64_t)backend.now);
    CHECK(bench_app_close(&app) == ZERO);

    /* A grid hole breaks a qualified window even with two raw dates less than 20 ms apart. */
    prv_arm();
    for (index = ZERO; index <= WINDOW; ++index)
    {
        prv_cycle();
    }
    backend.now = (int64_t)(app.next_sample_us + PERIOD_US - RESERVE_US);
    (void)bench_acquisition_step(&app, (uint64_t)backend.now);
    CHECK(bench_snapshot_copy(&app, &view) == ZERO);
    CHECK(view.rotation.speed_valid == TRUE);
    last_raw_us = view.sample.sample_us;
    backend.now = (int64_t)(app.next_sample_us + PERIOD_US);
    (void)bench_acquisition_step(&app, (uint64_t)backend.now);
    CHECK(bench_snapshot_copy(&app, &view) == ZERO);
    CHECK((view.sample.sample_us > last_raw_us) && (view.sample.sample_us - last_raw_us <= MAX_INTERVAL_US));
    CHECK((view.sample.valid == TRUE) && (view.rotation.speed_valid == FALSE));
    CHECK(app.sensor_counters.missed_deadline == ONE);
    CHECK(bench_app_close(&app) == ZERO);
}

/**
 * \brief           Check the F14 remaining-slot boundary and independence of optional quality.
 */
static void prv_check_diagnostic_budget(void)
{
    uint64_t deadline_us = ZERO;
    uint32_t diagnostics = ZERO;
    uint32_t errors = ZERO;

    /* Initial STATUS is healthy, with optional measurements still pending. */
    prv_arm();
    diagnostics = backend.diag_reads;
    errors = app.sensor_counters.diagnostic_error;
    CHECK(diagnostics == ONE);

    /* One microsecond below budget defers without counting an error. */
    deadline_us = app.next_sample_us;
    backend.now = (int64_t)(deadline_us + PERIOD_US - RESERVE_US - READ_US + ONE);
    (void)bench_acquisition_step(&app, (uint64_t)backend.now);
    CHECK((backend.diag_reads == diagnostics) && (app.sensor_counters.diagnostic_error == errors));

    /* At exactly the reserve, allow one gain attempt and preserve STATUS if the gain fails. */
    deadline_us = app.next_sample_us;
    backend.fail_reg = REG_AGC;
    backend.now = (int64_t)(deadline_us + PERIOD_US - RESERVE_US - READ_US);
    (void)bench_acquisition_step(&app, (uint64_t)backend.now);
    CHECK((backend.diag_reads == diagnostics + ONE) && (app.sensor_counters.diagnostic_error == errors + ONE));
    CHECK(bench_snapshot_copy(&app, &view) == ZERO);
    CHECK((view.counters.bus_error == ONE) && (view.sample.valid == TRUE));
    CHECK((view.diagnostic.status_present == TRUE) && (view.diagnostic.magnet_ok == TRUE));
    CHECK(view.diagnostic.quality_present == FALSE);
    CHECK(bench_app_close(&app) == ZERO);
}

/**
 * \brief           Advance or rewind the test clock during scheduler preparation.
 * \param[in]       context: Identity of the bound acquisition fixture.
 * \return          `TRUE` when the fixture allows the operation to proceed.
 */
static bool prv_prepare_read(const void* context)
{
    bool proceed = (backend.cancel_prepare == FALSE);

    /* Record effects visible at the scheduling boundary before any transfer. */
    CHECK(context == &backend);
    ++backend.prepare_calls;
    backend.prepare_opens = backend.opens;
    backend.prepare_diag_reads = backend.diag_reads;
    backend.now += backend.prepare_us;

    return proceed;
}

/**
 * \brief           Defer only due diagnostics when a preparation exhausts the slot.
 */
static void prv_check_prepare_budget(void)
{
    sensor_diagnostic_t previous = {.magnet_ok = FALSE};
    sensor_diagnostic_t observed = {.magnet_ok = FALSE};
    uint64_t deadline_us = ZERO;
    uint32_t reads = ZERO;

    /* Populate the cache through legacy calls and preserve it until a new STATUS is admitted. */
    prv_arm();
    prv_cycle();
    prv_cycle();
    CHECK(bench_snapshot_copy(&app, &view) == ZERO);
    previous = view.diagnostic;
    reads = backend.diag_reads;
    CHECK((reads == THREE) && (previous.quality_present == TRUE));
    deadline_us = (uint64_t)backend.now + RESERVE_US;
    CHECK(angle_sensor_read_diagnostics_with_prepare(&app.sensor, deadline_us, &observed, prv_prepare_read, &backend) ==
          ZERO);
    CHECK((backend.prepare_calls == ZERO) && (backend.diag_reads == reads));

    /* A due STATUS with insufficient reserve does not invoke preparation. */
    backend.now = (int64_t)app.sensor.next_cycle_us;
    deadline_us = (uint64_t)backend.now + RESERVE_US;
    CHECK(angle_sensor_read_diagnostics_with_prepare(&app.sensor, deadline_us - ONE, &observed, prv_prepare_read,
                                                     &backend) == ZERO);
    CHECK((backend.prepare_calls == ZERO) && (backend.diag_reads == reads));

    /* Exact reserve admits preparation, then one microsecond of elapsed time forces a deferral. */
    backend.prepare_us = ONE;
    CHECK(angle_sensor_read_diagnostics_with_prepare(&app.sensor, deadline_us, &observed, prv_prepare_read, &backend) ==
          ZERO);
    CHECK((backend.prepare_calls == ONE) && (backend.diag_reads == reads));
    CHECK((observed.status_time_us == previous.status_time_us) && (observed.quality_present == TRUE) &&
          (observed.quality_time_us == previous.quality_time_us) && (observed.magnitude == previous.magnitude));
    CHECK((app.sensor_counters.bus_error == ZERO) && (app.sensor_counters.diagnostic_error == ZERO));

    /* With fresh reserve the same STATUS executes once; the legacy entry advances to gain. */
    backend.prepare_us = ZERO;
    deadline_us = (uint64_t)backend.now + RESERVE_US;
    CHECK(angle_sensor_read_diagnostics_with_prepare(&app.sensor, deadline_us, &observed, prv_prepare_read, &backend) ==
          ZERO);
    CHECK((backend.prepare_calls == TWO) && (backend.diag_reads == reads + ONE) && (backend.status_reads == TWO));
    CHECK((observed.status_time_us > previous.status_time_us) && (observed.quality_present == FALSE));
    deadline_us = (uint64_t)backend.now + RESERVE_US;
    CHECK(angle_sensor_read_diagnostics(&app.sensor, deadline_us, &observed) == ZERO);
    CHECK((backend.prepare_calls == TWO) && (backend.diag_reads == reads + TWO) && (backend.status_reads == TWO));
    CHECK(bench_app_close(&app) == ZERO);
}

/**
 * \brief           Check deferral freshness, cancellation and rejection of a backward clock.
 */
static void prv_check_prepare_clock(void)
{
    sensor_diagnostic_t observed = {.magnet_ok = FALSE};
    uint64_t deadline_us = ZERO;

    /* An overdue renewal may cross the deadline during preparation; project at the later time. */
    prv_arm();
    backend.now = (int64_t)(app.sensor.diagnostic.status_time_us + MAX_AGE_US);
    backend.prepare_us = RESERVE_US;
    deadline_us = (uint64_t)backend.now + RESERVE_US;
    CHECK(angle_sensor_read_diagnostics_with_prepare(&app.sensor, deadline_us, &observed, prv_prepare_read, &backend) ==
          ZERO);
    CHECK((backend.prepare_calls == ONE) && (backend.status_reads == ONE) && (backend.diag_reads == ONE));
    CHECK((observed.status_present == TRUE) && (observed.magnet_ok == FALSE));

    /* Cancellation with reserve still available must not consume the overdue STATUS phase. */
    backend.prepare_us = ZERO;
    backend.cancel_prepare = TRUE;
    deadline_us = (uint64_t)backend.now + RESERVE_US;
    CHECK(angle_sensor_read_diagnostics_with_prepare(&app.sensor, deadline_us, &observed, prv_prepare_read, &backend) ==
          ZERO);
    CHECK((backend.prepare_calls == TWO) && (backend.diag_reads == ONE));

    /* A backward observation after preparation faults without transferring or requalifying the cache. */
    backend.cancel_prepare = FALSE;
    backend.prepare_us = -(int64_t)ONE;
    CHECK(angle_sensor_read_diagnostics_with_prepare(&app.sensor, deadline_us, &observed, prv_prepare_read, &backend) ==
          BENCH_ERROR_TIMING);
    CHECK((backend.prepare_calls == THREE) && (backend.diag_reads == ONE) && (observed.magnet_ok == FALSE));

    /* The original due step is still STATUS when a later valid observation is admitted. */
    backend.now += ONE;
    CHECK(angle_sensor_read_diagnostics(&app.sensor, deadline_us, &observed) == ZERO);
    CHECK((backend.status_reads == TWO) && (backend.diag_reads == TWO) && (observed.magnet_ok == TRUE));
    CHECK(bench_app_close(&app) == ZERO);

    /* A cancelled preparation still expires cached STATUS at its actual completion time. */
    prv_arm();
    backend.now = (int64_t)(app.sensor.diagnostic.status_time_us + MAX_AGE_US);
    backend.prepare_us = ONE;
    backend.cancel_prepare = TRUE;
    deadline_us = (uint64_t)backend.now + RESERVE_US + ONE;
    CHECK(angle_sensor_read_diagnostics_with_prepare(&app.sensor, deadline_us, &observed, prv_prepare_read, &backend) ==
          ZERO);
    CHECK((backend.prepare_calls == ONE) && (backend.diag_reads == ONE) && (observed.status_present == TRUE) &&
          (observed.magnet_ok == FALSE));
    CHECK((app.sensor_counters.bus_error == ZERO) && (app.sensor_counters.diagnostic_error == ZERO));
    backend.cancel_prepare = FALSE;
    backend.prepare_us = ZERO;
    deadline_us = (uint64_t)backend.now + RESERVE_US;
    CHECK(angle_sensor_read_diagnostics_with_prepare(&app.sensor, deadline_us, &observed, prv_prepare_read, &backend) ==
          ZERO);
    CHECK((backend.prepare_calls == TWO) && (backend.status_reads == TWO) && (observed.magnet_ok == TRUE));
    CHECK(bench_app_close(&app) == ZERO);
}

/**
 * \brief           Check initial preparation and the RAW slot selected after a scheduling wait.
 */
static void prv_check_prepare_acquisition(void)
{
    uint64_t first_us = ZERO;
    uint64_t post_wait_us = ZERO;

    /* A cancelled startup still rejects clock reversal and retains the opened port for owner cleanup. */
    prv_prepare();
    app.prepare_sensor_read = prv_prepare_read;
    app.prepare_sensor_context = &backend;
    backend.prepare_us = -(int64_t)ONE;
    backend.cancel_prepare = TRUE;
    CHECK(bench_app_open(&app) == BENCH_ERROR_TIMING);
    CHECK((backend.prepare_calls == ONE) && (backend.opens == ONE) && (backend.closes == ZERO) &&
          (backend.diag_reads == ZERO) && (backend.raw_reads == ZERO));
    CHECK(bench_app_close(&app) == ZERO);
    CHECK(backend.closes == ONE);

    /* Initial STATUS starts only after the port opens and preparation completes. */
    prv_prepare();
    app.prepare_sensor_read = prv_prepare_read;
    app.prepare_sensor_context = &backend;
    backend.prepare_us = TIMEOUT_US;
    backend.status = MD | ANGLE_SENSOR_ML_MASK;
    (void)bench_app_open(&app);
    CHECK((backend.prepare_calls == ONE) && (backend.prepare_opens == ONE) && (backend.prepare_diag_reads == ZERO));
    CHECK((backend.status_reads == ONE) && (app.port.last.duration_us == READ_US));
    CHECK(bench_app_arm(&app, (uint64_t)backend.now) == ZERO);

    /* Supply the post-wait date, as the runtime does, after crossing one sample slot. */
    first_us = app.next_sample_us;
    backend.now = (int64_t)(first_us + PERIOD_US - TIMEOUT_US);
    (void)prv_prepare_read(&backend);
    post_wait_us = (uint64_t)backend.now;
    (void)bench_acquisition_step(&app, post_wait_us);
    CHECK((backend.raw_reads == ONE) && (app.next_sample_us == first_us + TWO * PERIOD_US));
    CHECK(bench_snapshot_copy(&app, &view) == ZERO);
    CHECK((view.counters.missed_deadline == ONE) && (view.sample.valid == TRUE) &&
          (view.rotation.speed_valid == FALSE));
    CHECK((view.raw_attempt.end_us == post_wait_us + READ_US) && (view.raw_attempt.duration_us == READ_US));

    /* Repeating the completion date cannot replay RAW or count the skipped slot twice. */
    (void)bench_acquisition_step(&app, (uint64_t)backend.now);
    CHECK((backend.raw_reads == ONE) && (app.sensor_counters.missed_deadline == ONE) &&
          (app.next_sample_us == first_us + TWO * PERIOD_US));

    /* A later healthy STATUS cannot requalify the angle that preceded it. */
    backend.status = MD;
    prv_run_to_status();
    CHECK(bench_snapshot_copy(&app, &view) == ZERO);
    CHECK((view.diagnostic.magnet_ok == TRUE) && (view.sample.valid == TRUE) && (view.rotation.speed_valid == FALSE));
    CHECK(bench_app_close(&app) == ZERO);
}

/**
 * \brief           Advance complete slots until one new STATUS is attempted.
 */
static void prv_run_to_status(void)
{
    uint32_t initial_reads = backend.status_reads;
    uint32_t index = ZERO;

    /* Keep one bounded read per slot through the next periodic STATUS. */
    for (index = ZERO; (index < DIAGNOSTIC_US / PERIOD_US + TWO) && (backend.status_reads == initial_reads); ++index)
    {
        prv_cycle();
    }
    CHECK(backend.status_reads == initial_reads + ONE);
}

/**
 * \brief           Invalidate on a new bad STATUS and requalify only subsequent measurements.
 */
static void prv_check_status_recovery(void)
{
    uint32_t invalid_before = ZERO;
    uint32_t fault_before = ZERO;
    uint32_t index = ZERO;
    int32_t original_cause = BENCH_ERROR_STATE;

    /* Establish a qualified window through the normal component entry points. */
    prv_arm();
    for (index = ZERO; index <= WINDOW; ++index)
    {
        prv_cycle();
    }
    CHECK(bench_snapshot_copy(&app, &view) == ZERO);
    CHECK(view.rotation.speed_valid == TRUE);
    invalid_before = view.phase_counts.invalid;
    fault_before = app.fault_count;

    /* A fresh failed STATUS invalidates the published derivatives in that same cycle. */
    backend.fail_reg = REG_STATUS;
    prv_run_to_status();
    CHECK((app.published.sample.valid == TRUE) && (app.published.diagnostic.magnet_ok == FALSE));
    CHECK((app.published.rotation.speed_valid == FALSE) && (app.published.rotation.phase == BENCH_PHASE_INVALID));
    CHECK((app.fault_count == fault_before + ONE) && (app.fault_cause != ZERO));
    original_cause = app.fault_cause;

    /* Another transaction failure during the same fault saturates the counter and preserves its first cause. */
    backend.fail_reg = REG_RAW;
    app.sensor_counters.bus_error = UINT32_MAX;
    prv_cycle();
    CHECK((app.sensor_counters.bus_error == UINT32_MAX) && (app.fault_count == fault_before + ONE));
    CHECK(app.fault_cause == original_cause);

    /* Fresh STATUS can qualify only the following angle, which establishes a new reference. */
    backend.fail_reg = REG_NO_FAULT;
    prv_run_to_status();
    CHECK((app.published.diagnostic.magnet_ok == TRUE) && (app.published.rotation.speed_valid == FALSE));
    for (index = ZERO; index < WINDOW; ++index)
    {
        prv_cycle();
        CHECK(app.published.rotation.speed_valid == FALSE);
    }
    prv_cycle();
    CHECK(bench_snapshot_copy(&app, &view) == ZERO);
    CHECK(view.rotation.speed_valid == TRUE);
    CHECK(view.phase_counts.invalid == invalid_before + ONE);

    /* Enter the phase once more with its counter at the upper bound. */
    app.phase_counts.invalid = UINT32_MAX;
    backend.fail_reg = REG_RAW;
    prv_cycle();
    CHECK(bench_snapshot_copy(&app, &view) == ZERO);
    CHECK((view.rotation.phase == BENCH_PHASE_INVALID) && (view.phase_counts.invalid == UINT32_MAX));
    CHECK(bench_app_close(&app) == ZERO);
}

/**
 * \brief           Supervise missing service progress independently of healthy measurements.
 */
static void prv_check_service_heartbeat(void)
{
    uint32_t raw_reads = ZERO;
    uint32_t diagnostic_reads = ZERO;
    uint32_t index = ZERO;

    /* Keep the transport healthy while the service remains silent across several STATUS periods. */
    prv_arm();
    for (index = ZERO; index < FOUR * DIAGNOSTIC_US / PERIOD_US; ++index)
    {
        prv_cycle();
    }
    CHECK(app.fault_count == ZERO);
    CHECK((app.service_fault == TRUE) && (app.service_fault_count == ONE));
    CHECK(bench_snapshot_copy(&app, &view) == ZERO);
    CHECK((view.sample.valid == TRUE) && (view.rotation.speed_valid == TRUE));

    /* A new heartbeat clears the service fault through F05 without another transport access. */
    raw_reads = backend.raw_reads;
    diagnostic_reads = backend.diag_reads;
    bench_app_service_heartbeat(&app, (uint64_t)backend.now);
    CHECK(bench_supervise(&app, (uint64_t)backend.now) == ZERO);
    CHECK((app.service_fault == FALSE) && (app.service_fault_count == ONE));
    CHECK((backend.raw_reads == raw_reads) && (backend.diag_reads == diagnostic_reads));
    CHECK(bench_app_close(&app) == ZERO);
}

/**
 * \brief           Distinguish a structural start failure, degraded start, and retained port on stop.
 */
static void prv_check_lifecycle(void)
{
    bench_config_t invalid = profile;

    /* Reject malformed configuration before any SDK construction attempt. */
    invalid.scl_pin = invalid.sda_pin;
    CHECK(bench_validate_config(NULL) == BENCH_ERROR_ARGUMENT);
    CHECK(bench_validate_config(&invalid) != ZERO);

    /* A quarantined constructor failure prohibits both sampling and implicit retries. */
    prv_prepare();
    backend.fail_open = TRUE;
    CHECK(bench_app_open(&app) == BENCH_ERROR_NO_MEMORY);
    CHECK(bench_app_arm(&app, (uint64_t)backend.now) != ZERO);
    CHECK(bench_app_open(&app) != ZERO);
    CHECK((backend.opens == ONE) && (backend.raw_reads == ZERO) && (backend.closes == ZERO));

    /* A usable port with no initial STATUS can acquire raw data in degraded mode. */
    prv_prepare();
    backend.fail_reg = REG_STATUS;
    (void)bench_app_open(&app);
    CHECK(app.state == BENCH_STATE_SENSOR_FAULT);
    CHECK(bench_app_arm(&app, (uint64_t)backend.now) == ZERO);
    prv_cycle();
    CHECK((backend.opens == ONE) && (backend.raw_reads == ONE));
    CHECK(bench_snapshot_copy(&app, &view) == ZERO);
    CHECK((view.sample.valid == TRUE) && (view.rotation.speed_valid == FALSE));

    /* A refused close must keep copies and new transfers closed and preserve the retained ownership. */
    backend.fail_close = TRUE;
    CHECK(bench_app_close(&app) != ZERO);
    CHECK(bench_snapshot_copy(&app, &view) == BENCH_ERROR_STATE);
    CHECK(bench_acquisition_step(&app, (uint64_t)backend.now) != ZERO);
    CHECK(bench_app_prepare(&app, &profile, BOOT_ID, prv_now, &backend) != ZERO);
    CHECK((backend.opens == ONE) && (backend.closes == ONE) && (backend.raw_reads == ONE));
}

/**
 * \brief           Drive the installed simulated backend through the production port and app.
 */
static void prv_check_simulated_port(void)
{
    bench_app_t simulated_app = {.state = ZERO};
    test_port_t clock = {.now = (int64_t)ORIGIN_US};
    sensor_port_simulated_t simulated_port = {
        .registers =
            {
                [SENSOR_SIM_REG_STATUS] = MD,
                [SENSOR_SIM_REG_RAW] = (uint8_t)(SIMULATED_RAW >> SHIFT_BYTE),
                [SENSOR_SIM_REG_RAW + ONE] = (uint8_t)(SIMULATED_RAW & MASK_BYTE),
            },
    };

    /* Confirm that a source-specific backend supplies the common angle and STATUS contract. */
    CHECK(bench_app_prepare(&simulated_app, &profile, BOOT_ID, prv_now, &clock) == ZERO);
    CHECK(sensor_port_simulated_bind(&simulated_app.port, &simulated_port, prv_now, &clock) == ZERO);
    CHECK(bench_app_open(&simulated_app) == ZERO);
    CHECK(bench_app_arm(&simulated_app, (uint64_t)clock.now) == ZERO);
    clock.now = (int64_t)simulated_app.next_sample_us;
    (void)bench_acquisition_step(&simulated_app, (uint64_t)clock.now);
    CHECK(bench_snapshot_copy(&simulated_app, &view) == ZERO);
    CHECK((view.sample.valid == TRUE) && (view.sample.raw_angle == SIMULATED_RAW) &&
          (view.diagnostic.magnet_ok == TRUE));

    /* Inject a raw-register failure and check the same application-visible invalidation. */
    simulated_port.fault_register = SENSOR_SIM_REG_RAW;
    simulated_port.fault_cause = SENSOR_PORT_CAUSE_NACK;
    clock.now = (int64_t)simulated_app.next_sample_us;
    (void)bench_acquisition_step(&simulated_app, (uint64_t)clock.now);
    CHECK(bench_snapshot_copy(&simulated_app, &view) == ZERO);
    CHECK((view.sample.valid == FALSE) && (view.counters.bus_error == ONE));
    CHECK(bench_app_close(&simulated_app) == ZERO);
    CHECK(simulated_port.opened == FALSE);
}

/**
 * \brief           Record one wire frame or simulate a short write.
 * \param[in]       bytes: Current SDF1 frame from the service.
 * \param[in]       length: Complete frame length including its line terminator.
 * \return          Number of bytes accepted by the offline sink.
 */
static int32_t prv_write_frame(const void* bytes, uint32_t length)
{
    const uint8_t* data = (const uint8_t*)bytes;
    int32_t accepted = BENCH_ERROR_ARGUMENT;
    bool valid = FALSE;

    /* Enforce the wire limits independently of the formatter's constants. */
    ++sink.calls;
    valid = (data != NULL) && (length <= FRAME_LIMIT) && (length > FRAME_OVERHEAD);
    CHECK(valid == TRUE);
    if (valid == TRUE)
    {
        CHECK(memcmp(data, SDF_PREFIX, sizeof(SDF_PREFIX) - ONE) == ZERO);
        CHECK(data[length - ONE] == '\n');
        sink.bytes += length - FRAME_OVERHEAD;
        accepted = (int32_t)length;
    }

    /* A producer running while the service emits can still commit a newer snapshot. */
    if (sink.run_acquisition == TRUE)
    {
        sink.run_acquisition = FALSE;
        prv_cycle();
    }

    /* Successful frames form a stream for the unchanged Python reassembler. */
    if ((valid == TRUE) && (sink.short_write == TRUE))
    {
        --accepted;
    }
    else if ((valid == TRUE) && (sink.suppress_output == FALSE))
    {
        CHECK((uint32_t)fwrite(data, ONE, length, stdout) == length);
    }

    return accepted;
}

/**
 * \brief           Supply the longest printed widths for the SDK measurements.
 * \param[out]      metrics: Caller-owned metric values for the current console record.
 */
static void prv_max_metrics(bench_console_metrics_t* metrics)
{
    /* Exercise the maximum printable widths even outside a realistic memory budget. */
    *metrics = (bench_console_metrics_t){
        .acquisition_stack_free = UINT32_MAX,
        .service_stack_free = UINT32_MAX,
        .heap_free = UINT32_MAX,
        .heap_min = UINT32_MAX,
        .heap_largest = UINT32_MAX,
    };
}

/**
 * \brief           Check a refused arming request leaves the complete console unchanged.
 * \param[in]       now_us: Candidate first-report scheduling time.
 * \param[in]       expected: Required project error for this request.
 */
static void prv_check_arm_rejected(uint64_t now_us, int32_t expected)
{
    bench_console_t before = *app.console;

    /* Inspect every stored byte because rejection must not partly arm or clear the console. */
    CHECK(bench_console_arm_first_report(&app, now_us) == expected);
    CHECK(memcmp(&before, app.console, sizeof(before)) == ZERO);
}

/**
 * \brief           Verify first-report arming contracts without admitting a writer.
 */
static void prv_check_console_arm_boundaries(void)
{
    bench_console_t console = {.next_report_us = ZERO};
    sensor_port_clock_fn clock = NULL;
    uint64_t now_us = ZERO;

    /* Require complete bindings before any clock or scheduling state is modified. */
    prv_arm();
    clock = app.clock;
    now_us = (uint64_t)backend.now;
    app.console = &console;
    CHECK(bench_console_arm_first_report(NULL, now_us) == BENCH_ERROR_ARGUMENT);
    prv_check_arm_rejected(now_us, BENCH_ERROR_ARGUMENT);
    CHECK(bench_console_init(&console, FALSE, prv_write_frame, NULL) == ZERO);
    app.clock = NULL;
    prv_check_arm_rejected(now_us, BENCH_ERROR_ARGUMENT);
    app.clock = clock;

    /* Closed copy admission cannot transfer the console to an already stopped session. */
    atomic_store_explicit(&app.copy_admission, ZERO, memory_order_release);
    prv_check_arm_rejected(now_us, BENCH_ERROR_STATE);
    atomic_store_explicit(&app.copy_admission, ONE, memory_order_release);

    /* Signed-domain and one-past-addition limits reject without changing counters or bindings. */
    prv_check_arm_rejected(UINT64_MAX, BENCH_ERROR_TIMING);
    prv_check_arm_rejected((uint64_t)INT64_MAX - REPORT_US + ONE, BENCH_ERROR_OVERFLOW);
    console.last_call_us = now_us + ONE;
    prv_check_arm_rejected(now_us, BENCH_ERROR_TIMING);
    console.last_call_us = ZERO;

    /* A previously captured record cannot be rearmed even before its first frame is sent. */
    console.emission.length = ONE;
    prv_check_arm_rejected(now_us, BENCH_ERROR_STATE);
    console.emission.length = ZERO;
    console.record_length = ONE;
    prv_check_arm_rejected(now_us, BENCH_ERROR_STATE);
    console.record_length = ZERO;

    /* Exact remaining room is accepted and a second request cannot move that deadline. */
    CHECK(bench_console_arm_first_report(&app, (uint64_t)INT64_MAX - REPORT_US) == ZERO);
    CHECK((console.next_report_us == (uint64_t)INT64_MAX) && (console.last_call_us == (uint64_t)INT64_MAX - REPORT_US));
    prv_check_arm_rejected((uint64_t)INT64_MAX - REPORT_US, BENCH_ERROR_STATE);
    CHECK((backend.raw_reads == ZERO) && (backend.diag_reads == ONE));
    CHECK(bench_app_close(&app) == ZERO);
}

/**
 * \brief           Keep acquisition and cumulative faults visible while first emission is deferred.
 */
static void prv_check_console_first_report(void)
{
    bench_console_t console = {.next_report_us = ZERO};
    uint64_t started_us = ZERO;
    uint64_t first_report_us = ZERO;
    uint32_t reads = ZERO;
    uint32_t calls = ZERO;
    uint32_t index = ZERO;

    /* Arm service only, leaving the already due acquisition grid and boot counters untouched. */
    prv_arm();
    app.console = &console;
    sink = (test_sink_t){.suppress_output = TRUE};
    CHECK(bench_console_init(&console, FALSE, prv_write_frame, NULL) == ZERO);
    started_us = (uint64_t)backend.now;
    first_report_us = started_us + REPORT_US;
    CHECK(bench_console_arm_first_report(&app, started_us) == ZERO);
    CHECK((app.next_sample_us == started_us) && (console.next_report_us == first_report_us));
    prv_check_arm_rejected(started_us, BENCH_ERROR_STATE);
    CHECK(bench_console_report(&app, started_us) == ZERO);
    CHECK((sink.calls == ZERO) && (console.emission.length == ZERO));

    /* A fault before the first UART record is retained while ordinary acquisition recovers. */
    backend.fail_reg = REG_RAW;
    prv_cycle();
    backend.fail_reg = REG_NO_FAULT;
    for (index = ONE; index < REPORT_US / PERIOD_US; ++index)
    {
        prv_cycle();
    }
    reads = backend.raw_reads;
    CHECK((reads == REPORT_US / PERIOD_US) && (app.sensor_counters.bus_error == ONE));
    CHECK((app.sensor_counters.missed_deadline == ZERO) && (sink.calls == ZERO));

    /* One microsecond before the boundary is silent; the exact boundary copies current counters. */
    backend.now = (int64_t)(first_report_us - ONE);
    CHECK(bench_console_report(&app, (uint64_t)backend.now) == ZERO);
    CHECK((sink.calls == ZERO) && (backend.raw_reads == reads));
    ++backend.now;
    sink.run_acquisition = TRUE;
    CHECK(bench_console_report(&app, (uint64_t)backend.now) == ZERO);
    CHECK((sink.calls == ONE) && (backend.raw_reads == reads + ONE));
    CHECK((console.snapshot.counters.bus_error == ONE) && (console.snapshot.sample.valid == TRUE));
    CHECK(app.published.sequence == console.snapshot.sequence + ONE);
    CHECK(console.next_report_us == first_report_us + REPORT_US);

    /* Finish the immutable first record without moving its following one-second admission. */
    for (index = ONE; index < FRAME_COUNT; ++index)
    {
        CHECK(bench_console_report(&app, (uint64_t)backend.now) == ZERO);
    }
    CHECK((console.emission.length == ZERO) && (app.sensor_counters.bus_error == ONE));
    calls = sink.calls;
    backend.now = (int64_t)(first_report_us + REPORT_US - ONE);
    CHECK(bench_console_report(&app, (uint64_t)backend.now) == ZERO);
    CHECK(sink.calls == calls);
    ++backend.now;
    CHECK(bench_console_report(&app, (uint64_t)backend.now) == ZERO);
    CHECK((sink.calls == calls + ONE) && (console.snapshot.counters.bus_error == ONE));

    /* Closing acquisition admission abandons the remaining frames without another writer call. */
    calls = sink.calls;
    CHECK(bench_app_close(&app) == ZERO);
    CHECK(bench_console_report(&app, (uint64_t)backend.now) == BENCH_ERROR_STATE);
    CHECK((sink.calls == calls) && (console.emission.length == ZERO));
}

/**
 * \brief           Exercise the report limit, acquisition independence, and short-write recovery.
 */
static void prv_check_console_progress(void)
{
    bench_console_t console = {.next_report_us = ZERO};
    uint64_t first_report_us = ZERO;
    uint32_t raw_reads = ZERO;
    uint32_t calls = ZERO;
    uint32_t index = ZERO;

    /* Produce a typical real-source record while a writer callback advances acquisition. */
    prv_arm();
    app.console = &console;
    sink = (test_sink_t){.run_acquisition = TRUE};
    CHECK(bench_console_init(&console, FALSE, prv_write_frame, NULL) == ZERO);
    prv_cycle();
    first_report_us = (uint64_t)backend.now;
    raw_reads = backend.raw_reads;
    CHECK(sink.calls == ZERO);
    CHECK(bench_console_report(&app, first_report_us) == ZERO);
    CHECK((sink.calls == ONE) && (backend.raw_reads == raw_reads + ONE));
    CHECK(app.published.sequence == console.snapshot.sequence + ONE);
    for (index = ONE; index < FRAME_COUNT; ++index)
    {
        /* Let each call write at most one fragment of the already captured record. */
        calls = sink.calls;
        CHECK(bench_console_report(&app, (uint64_t)backend.now) == ZERO);
        CHECK(sink.calls <= calls + ONE);
    }
    CHECK((sink.calls > ONE) && (console.emission.length == ZERO) && (sink.bytes <= RECORD_LIMIT));

    /* No report starts before the boundary; the short write at the boundary is abandoned. */
    calls = sink.calls;
    backend.now = (int64_t)(first_report_us + REPORT_US - ONE);
    CHECK(bench_console_report(&app, (uint64_t)backend.now) == ZERO);
    CHECK(sink.calls == calls);
    ++backend.now;
    sink.short_write = TRUE;
    CHECK(bench_console_report(&app, (uint64_t)backend.now) != ZERO);
    CHECK((sink.calls == calls + ONE) && (console.emission.dropped == ONE));
    CHECK(bench_console_report(&app, (uint64_t)backend.now) == ZERO);
    CHECK(sink.calls == calls + ONE);
    CHECK(bench_app_close(&app) == ZERO);
}

/**
 * \brief           Emit a simulated-source record with the widest numeric fields.
 */
static void prv_check_console_limit(void)
{
    const int64_t now_us = INT64_MAX - TWO * REPORT_US;
    const uint64_t old_us = (uint64_t)now_us - UINT32_MAX - ONE;
    const sensor_sample_t sample = {
        .sample_us = old_us,
        .bus_duration_us = UINT32_MAX,
        .raw_angle = UINT16_MAX,
        .valid = TRUE,
    };
    const sensor_diagnostic_t diagnostic = {
        .status_time_us = old_us,
        .quality_time_us = old_us,
        .magnitude = UINT16_MAX,
        .status = UINT8_MAX,
        .automatic_gain = UINT8_MAX,
        .status_present = TRUE,
        .quality_present = TRUE,
        .magnet_ok = TRUE,
    };
    const rotation_result_t rotation = {
        .angle_mdeg = UINT32_MAX,
        .speed_mdeg_per_second = INT32_MIN,
        .acceleration_mdeg_per_second_squared = INT32_MIN,
    };
    bench_console_t console = {
        .copy_us = UINT32_MAX,
        .console_us = UINT32_MAX,
        .emission = {.sequence = ONE, .dropped = UINT32_MAX},
    };
    uint32_t index = ZERO;

    /* Introduce the widest legal field widths through the same publication used at runtime. */
    prv_prepare_snapshot(prv_probe_clock, &now_us);
    snapshot_app.console = &console;
    snapshot_app.published.sequence = UINT32_MAX - ONE;
    snapshot_app.sample_interval_us = UINT32_MAX;
    snapshot_app.sensor_counters = (bench_sensor_counters_t){
        .bus_error = UINT32_MAX,
        .diagnostic_error = UINT32_MAX,
        .missed_deadline = UINT32_MAX,
        .publish_drop = UINT32_MAX,
    };
    snapshot_app.phase_counts = (bench_phase_counts_t){
        .last_phase_us = (uint64_t)now_us,
        .stopped = UINT32_MAX,
        .steady = UINT32_MAX,
        .accelerating = UINT32_MAX,
        .decelerating = UINT32_MAX,
        .reversing = UINT32_MAX,
        .invalid = UINT32_MAX,
    };
    snapshot_app.publication_work.raw_attempt = (sensor_port_attempt_t){
        .cause = SENSOR_PORT_CAUSE_CLOCK,
        .duration_us = UINT32_MAX,
        .duration_present = TRUE,
    };
    snapshot_app.publication_work.raw_error = INT32_MIN;
    sink = (test_sink_t){.calls = ZERO};
    CHECK(bench_snapshot_publish(&snapshot_app, &sample, &diagnostic, &rotation, (uint64_t)now_us) == ZERO);
    CHECK(bench_console_init(&console, TRUE, prv_write_frame, prv_max_metrics) == ZERO);

    /* Capture once and allow at most the D-14 number of frames to complete it. */
    for (index = ZERO; index < FRAME_COUNT; ++index)
    {
        CHECK(bench_console_report(&snapshot_app, (uint64_t)now_us) == ZERO);
    }
    CHECK((sink.calls > ONE) && (console.emission.length == ZERO) && (console.truncated == FALSE));
    CHECK((sink.bytes == console.record_length) && (sink.bytes <= RECORD_LIMIT));
    snapshot_app.console = NULL;
}

/******************************************************************************/
/*                        PUBLIC FUNCTION DEFINITIONS                         */
/******************************************************************************/

/**
 * \brief           Run the independent step-five validation scenarios.
 * \return          Zero on success, otherwise the host test failure status.
 */
int32_t main(void)
{
    int32_t ret = 0;

    /* Establish the data-sharing contract before testing its use by the acquisition owner. */
    prv_check_snapshot_ages();
#if defined(_WIN32) /* Win32 native calls run both contention scenarios on the validation host. */
    prv_check_suspended_reader();
    prv_check_concurrent_motifs();
#else  /* Concurrency evidence for this test is collected on its Win32 host. */
    (void)puts("Win32 contention scenarios unavailable on this host.");
#endif /* defined(_WIN32) */

    /* Exercise the portable application with the scripted synchronous backend. */
    prv_check_delayed_transfer();
    prv_check_raw_evidence();
    prv_check_deadlines();
    prv_check_diagnostic_budget();
    prv_check_prepare_budget();
    prv_check_prepare_clock();
    prv_check_prepare_acquisition();
    prv_check_status_recovery();
    prv_check_service_heartbeat();
    prv_check_lifecycle();
    prv_check_simulated_port();
    prv_check_console_arm_boundaries();
    prv_check_console_first_report();
    prv_check_console_progress();
    prv_check_console_limit();

    /* Return the independently checked result to CTest. */
    (void)printf("Acquisition step 5: %" PRIu32 " checks, %" PRIu32 " failed\n", checked, failed);
    if (failed > ZERO)
    {
        ret = HOST_FAILED;
    }

    return ret;
}

