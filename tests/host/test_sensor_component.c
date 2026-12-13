/**
 * \file            test_sensor_component.c
 * \brief           Component checks for the injectable sensor interfaces.
 */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include <stddef.h>
#include <stdio.h>

#include "angle_sensor.h"

/******************************************************************************/
/*                              PRIVATE DEFINES                               */
/******************************************************************************/

/* ------------------------------- TEST DEFINES ------------------------------ */

#define TEST_OK ((int32_t)0)                 /* Successful component result. */
#define TEST_FAILED ((int32_t)1)             /* Nonzero test executable exit code. */
#define TEST_ZERO ((uint32_t)0)              /* First buffer index and baseline. */
#define TEST_ONE ((uint32_t)1)               /* One received byte and profile timeout in milliseconds. */
#define TEST_TWO ((uint32_t)2)               /* Second buffer index offset and paired register length. */
#define TEST_SHORT_LEN ((uint32_t)1)         /* Short simulated count for a paired read. */
#define TEST_STATUS_REG ((uint8_t)0x0B)      /* AS5600 STATUS pointer. */
#define TEST_RAW_REG ((uint8_t)0x0C)         /* AS5600 RAW_ANGLE pointer. */
#define TEST_GAIN_REG ((uint8_t)0x1A)        /* AS5600 gain pointer. */
#define TEST_MAG_REG ((uint8_t)0x1B)         /* AS5600 magnitude pointer. */
#define TEST_STATUS_RAW ((uint8_t)0xA0)      /* MD with one ignored reserved bit. */
#define TEST_HIGH ((uint8_t)0xF1)            /* Reserve upper nibble, low nibble contributes to result. */
#define TEST_LOW ((uint8_t)0xAB)             /* Low data byte of sample and magnitude. */
#define TEST_DECODED ((uint16_t)0x1AB)       /* Masked value from the injected two bytes. */
#define TEST_FILLED ((uint8_t)0x5A)          /* Sentinel for unchanged caller storage. */
#define TEST_NATIVE ((int32_t)31)            /* Untranslated fault code for evidence. */
#define TEST_SAMPLE_PERIOD ((uint32_t)10000) /* Angle sample period under test. */
#define TEST_DIAG_PERIOD ((uint32_t)100000)  /* Diagnostic cycle period under test. */
#define TEST_MAX_AGE ((uint32_t)250000)      /* Inclusive magnetic freshness limit. */
#define TEST_SHORT_SLOT ((uint32_t)2999)     /* Just below minimum diagnostic slot. */
#define TEST_EXACT_SLOT ((uint32_t)3000)     /* Exact admission boundary. */
#define TEST_BACKWARD_US INT64_C(-1)         /* Regress the scheduling clock by one microsecond. */
#define TEST_LONG_DURATION ((uint32_t)2001)  /* One microsecond over the transport limit. */

#define CHECK(condition) /* Record the failed condition, then continue other component checks. */                      \
    do                                                                                                                 \
    {                                                                                                                  \
        if ((condition) == FALSE)                                                                                      \
        {                                                                                                              \
            (void)fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition);                                      \
            test_result = TEST_FAILED;                                                                                 \
        }                                                                                                              \
    } while (0)

/******************************************************************************/
/*                               PRIVATE TYPES                                */
/******************************************************************************/

/**
 * \brief           Scriptable fixed-size transfer and clock source.
 */
typedef struct test_bus
{
    int64_t now_us;            /*!< Current mock clock reading. */
    uint32_t duration_us;      /*!< Time the next call will consume. */
    uint32_t received;         /*!< Count for the next transfer. */
    uint32_t calls;            /*!< Number of transport calls. */
    uint32_t clock_reads;      /*!< Number of clock observations. */
    int32_t error;             /*!< Project result of the next transfer. */
    sensor_port_cause_t cause; /*!< Detailed mock fault. */
    uint8_t register_address;  /*!< Latest transmitted register pointer. */
    uint8_t primary;           /*!< First byte to receive. */
} test_bus_t;

/******************************************************************************/
/*                        PRIVATE FUNCTION PROTOTYPES                         */
/******************************************************************************/

static int32_t prv_open(void* backend, const bench_config_t* config, sensor_port_lifecycle_t* lifecycle);
static int32_t prv_close(void* backend, sensor_port_lifecycle_t* lifecycle);
static int32_t prv_transfer(void* backend, const uint8_t* tx, uint8_t* rx, uint32_t length, uint32_t timeout_ms,
                            sensor_port_transfer_t* transfer);
static int64_t prv_clock(const void* backend);

/******************************************************************************/
/*                             PRIVATE VARIABLES                              */
/******************************************************************************/

/** \brief Static mock bus and application-owned transport storage. */
static test_bus_t bus = {.now_us = TEST_ZERO};
static sensor_port_t port = {.ready = FALSE};
static angle_sensor_t sensor = {.initialized = FALSE};
static uint8_t bytes[TEST_TWO] = {TEST_FILLED, TEST_FILLED};
static sensor_sample_t sample = {.valid = FALSE};
static sensor_diagnostic_t diagnostic = {.status_present = FALSE};
static int32_t test_result = TEST_OK;
/** \brief Scripted scheduling delay, separate from transfer timing. */
static int64_t preparation_us = TEST_ZERO;
/** \brief Count of preparation callbacks. */
static uint32_t preparations = TEST_ZERO;
/** \brief Scripted cancellation of a due operation. */
static bool preparation_admitted = TRUE;

/** \brief Callbacks used to inject deterministic fault and timing outcomes. */
static const sensor_port_ops_t ops = {
    .open = prv_open,
    .close = prv_close,
    .transfer = prv_transfer,
    .now_us = prv_clock,
};

/** \brief Profile with fixed hardware characteristics and D-10 timing. */
static const bench_config_t config = {
    .bus_clock_hz = SENSOR_PORT_CLOCK_HZ,
    .sda_pin = SENSOR_PORT_SDA_PIN,
    .scl_pin = SENSOR_PORT_SCL_PIN,
    .bus_timeout_us = SENSOR_PORT_TIMEOUT_US,
    .sample_period_us = TEST_SAMPLE_PERIOD,
    .diagnostic_period_us = TEST_DIAG_PERIOD,
    .diagnostic_max_age_us = TEST_MAX_AGE,
};

/******************************************************************************/
/*                        PRIVATE FUNCTION DEFINITIONS                        */
/******************************************************************************/

/**
 * \brief           Prepare the mock transport for use.
 * \param[in,out]   backend: Mock bus storage.
 * \param[in]       profile: Expected immutable profile.
 * \param[out]      lifecycle: Lifecycle data initialized by the port.
 * \return          `0`, with argument checks recorded independently.
 */
static int32_t prv_open(void* backend, const bench_config_t* profile, sensor_port_lifecycle_t* lifecycle)
{
    int32_t ret = 0;

    /* Check that the opened transport borrows the intended profile and storage. */
    CHECK(backend == &bus);
    CHECK(profile == &config);
    CHECK(lifecycle != NULL);

    return ret;
}

/**
 * \brief           Close the mock transport.
 * \param[in,out]   backend: Mock bus storage.
 * \param[out]      lifecycle: Lifecycle data initialized by the port.
 * \return          `0`, with argument checks recorded independently.
 */
static int32_t prv_close(void* backend, sensor_port_lifecycle_t* lifecycle)
{
    int32_t ret = 0;

    /* Verify the same storage is used during explicit teardown. */
    CHECK(backend == &bus);
    CHECK(lifecycle != NULL);

    return ret;
}

/**
 * \brief           Supply an injected response and advance the mock clock.
 * \param[in,out]   backend: Mock bus storage.
 * \param[in]       tx: Port-owned register pointer.
 * \param[out]      rx: Port-owned scratch.
 * \param[in]       length: Requested bytes.
 * \param[in]       timeout_ms: Exact timeout, expressed in milliseconds.
 * \param[out]      transfer: Mock native details and count.
 * \return          Scripted project result.
 */
static int32_t prv_transfer(void* backend, const uint8_t* tx, uint8_t* rx, uint32_t length, uint32_t timeout_ms,
                            sensor_port_transfer_t* transfer)
{
    test_bus_t* mock = (test_bus_t*)backend;
    int32_t ret = 0;

    /* Deliver data even in injected failures to check destination isolation. */
    CHECK(timeout_ms == TEST_ONE);
    mock->register_address = *tx;
    ++mock->calls;
    mock->now_us += mock->duration_us;
    rx[TEST_ZERO] = mock->primary;
    rx[TEST_ONE] = TEST_LOW;
    transfer->cause = mock->cause;
    transfer->native_present = TRUE;
    transfer->native_error = (mock->error == TEST_OK) ? TEST_OK : TEST_NATIVE;
    transfer->received = (mock->received == TEST_ZERO) ? length : mock->received;
    ret = mock->error;

    return ret;
}

/**
 * \brief           Read the mock monotonic time.
 * \param[in]       backend: Mock bus storage.
 * \return          Signed mock clock reading.
 */
static int64_t prv_clock(const void* backend)
{
    int64_t now_us = bus.now_us;

    /* Count observations without consulting any sensor state. */
    CHECK(backend == &bus);
    ++bus.clock_reads;

    return now_us;
}

/**
 * \brief           Exercise successful and failed transfer admission.
 */
static void prv_test_transport(void)
{
    /* Reject requests incompatible with the transport before any transfer. */
    CHECK(sensor_port_read_registers(&port, TEST_RAW_REG, bytes, TEST_ZERO, SENSOR_PORT_TIMEOUT_US) ==
          BENCH_ERROR_ARGUMENT);
    CHECK(sensor_port_read_registers(&port, TEST_RAW_REG, bytes, TEST_TWO, SENSOR_PORT_TIMEOUT_US - TEST_ONE) ==
          BENCH_ERROR_ARGUMENT);
    CHECK(bus.calls == TEST_ZERO);

    /* A short result must leave the destination exactly as it was. */
    bus.received = TEST_SHORT_LEN;
    CHECK(sensor_port_read_registers(&port, TEST_RAW_REG, bytes, TEST_TWO, SENSOR_PORT_TIMEOUT_US) == BENCH_ERROR_IO);
    CHECK(port.last.cause == SENSOR_PORT_CAUSE_COUNT);
    CHECK(bytes[TEST_ZERO] == TEST_FILLED);
    CHECK(bytes[TEST_ONE] == TEST_FILLED);

    /* An otherwise successful transfer over the wall-time limit also leaves no data. */
    bus.received = TEST_ZERO;
    bus.duration_us = TEST_LONG_DURATION;
    CHECK(sensor_port_read_registers(&port, TEST_RAW_REG, bytes, TEST_TWO, SENSOR_PORT_TIMEOUT_US) ==
          BENCH_ERROR_TIMEOUT);
    CHECK(port.last.cause == SENSOR_PORT_CAUSE_MEASURED_TIMEOUT);
    CHECK(port.last.duration_us == TEST_LONG_DURATION);
    CHECK(bytes[TEST_ZERO] == TEST_FILLED);

    /* Accept the exact duration limit and copy only the requested bytes. */
    bus.duration_us = SENSOR_PORT_MAX_DURATION_US;
    bus.primary = TEST_HIGH;
    CHECK(sensor_port_read_registers(&port, TEST_RAW_REG, bytes, TEST_TWO, SENSOR_PORT_TIMEOUT_US) == TEST_OK);
    CHECK(bus.register_address == TEST_RAW_REG);
    CHECK(bytes[TEST_ZERO] == TEST_HIGH);
    CHECK(bytes[TEST_ONE] == TEST_LOW);
}

/**
 * \brief           Exercise initial NACK, raw validity, slot admission and paired diagnostics.
 */
static void prv_test_sensor(void)
{
    uint64_t spent_us = TEST_ZERO;
    uint32_t calls = TEST_ZERO;

    /* A first failure records its native code without invalidating the association. */
    bus.error = BENCH_ERROR_IO;
    bus.cause = SENSOR_PORT_CAUSE_NACK;
    bus.duration_us = TEST_ZERO;
    CHECK(angle_sensor_init(&sensor, &port, &config) == BENCH_ERROR_IO);
    CHECK(sensor.initialized == TRUE);
    CHECK(sensor.diagnostic.status_present == FALSE);
    CHECK(port.last.transfer.native_error == TEST_NATIVE);

    /* A raw read can succeed while STATUS remains unavailable. */
    bus.error = TEST_OK;
    bus.cause = SENSOR_PORT_CAUSE_NONE;
    bus.primary = TEST_HIGH;
    CHECK(angle_sensor_read_sample(&sensor, &sample) == TEST_OK);
    CHECK(sample.valid == TRUE);
    CHECK(sample.raw_angle == TEST_DECODED);

    /* A spent slot must preserve the due STATUS phase and its absence. */
    bus.now_us += TEST_DIAG_PERIOD;
    spent_us = (uint64_t)bus.now_us;
    calls = bus.calls;
    CHECK(angle_sensor_read_diagnostics(&sensor, spent_us + TEST_SHORT_SLOT, &diagnostic) == TEST_OK);
    CHECK(bus.calls == calls);
    CHECK(diagnostic.status_present == FALSE);

    /* At the inclusive slot boundary the due phase is STATUS even after a failed startup. */
    bus.primary = TEST_STATUS_RAW;
    CHECK(angle_sensor_read_diagnostics(&sensor, spent_us + TEST_EXACT_SLOT, &diagnostic) == TEST_OK);
    CHECK(bus.register_address == TEST_STATUS_REG);
    CHECK(diagnostic.magnet_ok == TRUE);
    CHECK(diagnostic.quality_present == FALSE);

    /* Publish neither quality byte before both stages of this cycle complete. */
    ++bus.now_us;
    bus.primary = TEST_FILLED;
    CHECK(angle_sensor_read_diagnostics(&sensor, spent_us + TEST_SAMPLE_PERIOD, &diagnostic) == TEST_OK);
    CHECK(bus.register_address == TEST_GAIN_REG);
    CHECK(diagnostic.quality_present == FALSE);
    ++bus.now_us;
    bus.primary = TEST_HIGH;
    CHECK(angle_sensor_read_diagnostics(&sensor, spent_us + TEST_SAMPLE_PERIOD, &diagnostic) == TEST_OK);
    CHECK(bus.register_address == TEST_MAG_REG);
    CHECK(diagnostic.automatic_gain == TEST_FILLED);
    CHECK(diagnostic.magnitude == TEST_DECODED);
    CHECK(diagnostic.quality_present == TRUE);

    /* Project health at the freshness boundary and just past it without consuming another slot. */
    bus.now_us = (int64_t)(diagnostic.status_time_us + TEST_MAX_AGE);
    CHECK(angle_sensor_read_diagnostics(&sensor, (uint64_t)bus.now_us, &diagnostic) == TEST_OK);
    CHECK(diagnostic.magnet_ok == TRUE);
    ++bus.now_us;
    CHECK(angle_sensor_read_diagnostics(&sensor, (uint64_t)bus.now_us, &diagnostic) == TEST_OK);
    CHECK(diagnostic.magnet_ok == FALSE);
}

/**
 * \brief           Model bounded scheduling preparation without altering the port or sensor.
 * \param[in]       context: Immutable scripted delay.
 * \return          Scripted admission decision.
 */
static bool prv_prepare(const void* context)
{
    const int64_t* elapsed_us = (const int64_t*)context;
    bool admitted = preparation_admitted;

    /* Move only the scheduling clock and record exactly one preparation. */
    ++preparations;
    bus.now_us += *elapsed_us;

    return admitted;
}

/**
 * \brief           Exercise two-stage budget admission and preservation of deferred diagnostics.
 */
static void prv_test_preparation(void)
{
    sensor_diagnostic_t cached = {.magnet_ok = FALSE};
    uint64_t next_cycle_us = TEST_ZERO;
    uint64_t deadline_us = TEST_ZERO;
    uint32_t calls = bus.calls;
    uint32_t clock_reads = TEST_ZERO;
    uint8_t step = TEST_ZERO;
    uint8_t pending_gain = TEST_ZERO;

    /* Fill a complete healthy cache before testing deferrals. */
    bus.primary = TEST_STATUS_RAW;
    CHECK(angle_sensor_read_diagnostics(&sensor, (uint64_t)bus.now_us + TEST_SAMPLE_PERIOD, &diagnostic) == TEST_OK);
    CHECK(angle_sensor_read_diagnostics(&sensor, (uint64_t)bus.now_us + TEST_SAMPLE_PERIOD, &diagnostic) == TEST_OK);
    CHECK(angle_sensor_read_diagnostics(&sensor, (uint64_t)bus.now_us + TEST_SAMPLE_PERIOD, &diagnostic) == TEST_OK);
    CHECK(sensor.diagnostic.quality_present == TRUE);

    /* A cached-only call uses the legacy single clock read without waiting or transferring. */
    calls = bus.calls;
    clock_reads = bus.clock_reads;
    CHECK(angle_sensor_read_diagnostics_with_prepare(&sensor, (uint64_t)bus.now_us + TEST_SAMPLE_PERIOD, &diagnostic,
                                                     prv_prepare, &preparation_us) == TEST_OK);
    CHECK((preparations == TEST_ZERO) && (bus.calls == calls) && (bus.clock_reads == clock_reads + TEST_ONE));

    /* Reject the initial 2,999 microsecond reserve without calling preparation. */
    bus.now_us = (int64_t)sensor.next_cycle_us;
    cached = sensor.diagnostic;
    next_cycle_us = sensor.next_cycle_us;
    step = sensor.step;
    pending_gain = sensor.pending_gain;
    CHECK(angle_sensor_read_diagnostics_with_prepare(&sensor, (uint64_t)bus.now_us + TEST_SHORT_SLOT, &diagnostic,
                                                     prv_prepare, &preparation_us) == TEST_OK);
    CHECK((preparations == TEST_ZERO) && (bus.calls == calls));

    /* Admit preparation at 3,000, then defer at 2,999 without consuming phase or cache. */
    preparation_us = TEST_ONE;
    deadline_us = (uint64_t)bus.now_us + TEST_EXACT_SLOT;
    CHECK(angle_sensor_read_diagnostics_with_prepare(&sensor, deadline_us, &diagnostic, prv_prepare, &preparation_us) ==
          TEST_OK);
    CHECK((preparations == TEST_ONE) && (bus.calls == calls));
    CHECK((sensor.step == step) && (sensor.next_cycle_us == next_cycle_us) && (sensor.pending_gain == pending_gain));
    CHECK((sensor.diagnostic.status_time_us == cached.status_time_us) &&
          (sensor.diagnostic.quality_time_us == cached.quality_time_us) && (diagnostic.quality_present == TRUE));

    /* Charge a wait crossing freshness and the deadline, while retaining the actual cached evidence. */
    bus.now_us = (int64_t)(cached.status_time_us + TEST_MAX_AGE);
    preparation_us = TEST_EXACT_SLOT;
    CHECK(angle_sensor_read_diagnostics_with_prepare(&sensor, (uint64_t)bus.now_us + TEST_EXACT_SLOT, &diagnostic,
                                                     prv_prepare, &preparation_us) == TEST_OK);
    CHECK((bus.calls == calls) && (diagnostic.magnet_ok == FALSE));
    CHECK((sensor.diagnostic.magnet_ok == TRUE) && (sensor.step == step) && (sensor.next_cycle_us == next_cycle_us) &&
          (sensor.diagnostic.quality_present == TRUE));

    /* Cancellation still observes post-wait time, but cannot attempt a transaction. */
    preparation_us = TEST_ZERO;
    preparation_admitted = FALSE;
    clock_reads = bus.clock_reads;
    CHECK(angle_sensor_read_diagnostics_with_prepare(&sensor, (uint64_t)bus.now_us + TEST_SAMPLE_PERIOD, &diagnostic,
                                                     prv_prepare, &preparation_us) == TEST_OK);
    CHECK((bus.calls == calls) && (bus.clock_reads == clock_reads + TEST_TWO) && (sensor.step == step));

    /* A regressing preparation clock is an explicit timing error without I2C. */
    preparation_admitted = TRUE;
    preparation_us = TEST_BACKWARD_US;
    CHECK(angle_sensor_read_diagnostics_with_prepare(&sensor, (uint64_t)bus.now_us + TEST_SAMPLE_PERIOD, &diagnostic,
                                                     prv_prepare, &preparation_us) == BENCH_ERROR_TIMING);
    CHECK((bus.calls == calls) && (sensor.step == step) && (sensor.next_cycle_us == next_cycle_us));
    ++bus.now_us;

    /* A NULL callback preserves the legacy sequence and executes only the due STATUS. */
    clock_reads = bus.clock_reads;
    CHECK(angle_sensor_read_diagnostics_with_prepare(&sensor, (uint64_t)bus.now_us + TEST_EXACT_SLOT, &diagnostic, NULL,
                                                     NULL) == TEST_OK);
    CHECK((bus.calls == calls + TEST_ONE) && (bus.register_address == TEST_STATUS_REG));
    CHECK(bus.clock_reads == clock_reads + TEST_TWO + TEST_ONE);

    /* A pending optional phase remains available after post-wait reserve exhaustion. */
    step = sensor.step;
    pending_gain = sensor.pending_gain;
    calls = bus.calls;
    preparation_us = TEST_ONE;
    CHECK(angle_sensor_read_diagnostics_with_prepare(&sensor, (uint64_t)bus.now_us + TEST_EXACT_SLOT, &diagnostic,
                                                     prv_prepare, &preparation_us) == TEST_OK);
    CHECK((bus.calls == calls) && (sensor.step == step) && (sensor.pending_gain == pending_gain));
    preparation_us = TEST_ZERO;
    CHECK(angle_sensor_read_diagnostics_with_prepare(&sensor, (uint64_t)bus.now_us + TEST_EXACT_SLOT, &diagnostic,
                                                     prv_prepare, &preparation_us) == TEST_OK);
    CHECK((bus.calls == calls + TEST_ONE) && (bus.register_address == TEST_GAIN_REG));
}

/******************************************************************************/
/*                        PUBLIC FUNCTION DEFINITIONS                         */
/******************************************************************************/

/**
 * \brief           Run the deterministic sensor component tests.
 * \return          `0` if all checks pass, otherwise a nonzero exit status.
 */
int32_t main(void)
{
    int32_t ret = 0;

    /* Execute transport and sensor checks against the same statically bound owner. */
    CHECK(sensor_port_bind(&port, &ops, &bus) == TEST_OK);
    CHECK(sensor_port_init(&port, &config) == TEST_OK);
    prv_test_transport();
    prv_test_sensor();
    prv_test_preparation();
    CHECK(sensor_port_close(&port) == TEST_OK);

    ret = test_result;

    return ret;
}

