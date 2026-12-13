/**
 * \file            test_sensor_independent.c
 * \brief           Independent AS5600 transport, deadline and diagnostic scenarios.
 */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

#include "angle_sensor.h"

/******************************************************************************/
/*                              PRIVATE DEFINES                               */
/******************************************************************************/

/* --------------------- HARNESS DEFINES --------------------- */

#define ZERO (0)         /* Empty or successful result. */
#define ONE (1)          /* First count or one unit step. */
#define TWO (2)          /* Second count or two-byte register length. */
#define THREE (3)        /* Third count. */
#define FOUR (4)         /* Four-byte port capacity. */
#define SIX (6)          /* Count through the first new cycle. */
#define FIVE (5)         /* One byte above port capacity. */
#define TEST_FAILURE (1) /* Exit status when a check fails. */

#define CHECK(condition)                                                                                               \
    prv_check((condition), #condition, (uint32_t)__LINE__) /* Keep checks enabled in every build. */

/* --------------------- PROFILE DEFINES --------------------- */

#define SDA_PIN (21)             /* Wired SDA pin. */
#define SCL_PIN (22)             /* Wired SCL pin. */
#define BUS_CLOCK_HZ (400000U)   /* Initial SCL frequency. */
#define TIMEOUT_US (1000U)       /* Requested I2C wait. */
#define PERIOD_US (10000U)       /* Nominal sample period. */
#define DIAG_PERIOD_US (100000U) /* Diagnostic period. */
#define MAX_AGE_US (250000U)     /* Inclusive STATUS freshness window. */
#define MAX_READ_US (2000U)      /* Inclusive measured transaction limit. */
#define DIAG_RESERVE_US (3000U)  /* Read limit plus policy margin. */
#define REG_STATUS (0x0BU)       /* AS5600 STATUS location. */
#define REG_RAW (0x0CU)          /* First RAW_ANGLE byte. */
#define REG_AGC (0x1AU)          /* AS5600 AGC location. */
#define REG_MAG (0x1BU)          /* First MAGNITUDE byte. */

/* --------------------- SIMULATED FIXTURE DEFINES --------------------- */

#define START_US (10000)         /* First nonzero clock reading. */
#define READ_US (100)            /* Nominal fake transaction duration. */
#define BACKWARD_US (8000)       /* End time before the first clock reading. */
#define CLOCK_FAILURE (-1)       /* Negative signed clock reading. */
#define SENTINEL (0x77U)         /* Caller byte and time preserved on rejection. */
#define TEST_PAYLOAD (0xABU)     /* Fake register value copied on success. */
#define HIGH_MASK (0x0FU)        /* AS5600 twelve-bit register high mask. */
#define LOW_MASK (0xFFU)         /* AS5600 register low mask. */
#define HIGH_RESERVED (0xF0U)    /* Reserved high nibble supplied by the fake. */
#define MD_MASK (0x20U)          /* Magnet detected. */
#define STATUS_RESERVED (0xC7U)  /* All reserved STATUS bits. */
#define TEST_MAGNITUDE (0xABCU)  /* Magnitude pattern. */
#define TEST_GAIN (0x5AU)        /* AGC pattern. */
#define RAW_LAST (0x0FFFU)       /* Last raw position in a turn. */
#define RAW_BYTE_LAST (0x00FFU)  /* Last raw position before the high byte changes. */
#define RAW_BYTE_FIRST (0x0100U) /* First raw position after the high byte changes. */
#define STATUS_COMBINATIONS (8U) /* Every combination of MD, ML and MH. */
#define MH_SHIFT (3U)            /* Shift encoding the three adjacent qualification bits. */
#define INJECTED_NATIVE (0xC8)   /* Native error marker from the fake. */

/******************************************************************************/
/*                               PRIVATE TYPES                                */
/******************************************************************************/

/**
 * \brief Scripted physical observations independent of the sensor implementation.
 */
typedef struct fake_transport
{
    int64_t now;               /*!< Independent current clock reading. */
    int64_t elapsed;           /*!< Advance applied by one transfer. */
    sensor_port_cause_t cause; /*!< Backend evidence classification. */
    int32_t error;             /*!< Backend result. */
    uint32_t received;         /*!< Observable receive count. */
    uint32_t calls;            /*!< Number of combined transfers. */
    uint8_t status;            /*!< Scripted magnetic register. */
    uint8_t last_register;     /*!< Register pointer sent by the port. */
    uint16_t raw;              /*!< Scripted raw angle. */
    bool short_count;          /*!< Override the normal requested length. */
    bool opened;               /*!< Lifecycle accounting. */
} fake_transport_t;

/**
 * \brief Caller-owned independent transport and angle contexts.
 */
typedef struct fixture
{
    sensor_port_t port;       /*!< Port under test. */
    angle_sensor_t sensor;    /*!< Angle and diagnostic state. */
    fake_transport_t backend; /*!< Scripted I2C device. */
} fixture_t;

/******************************************************************************/
/*                        PRIVATE FUNCTION PROTOTYPES                         */
/******************************************************************************/

static int32_t prv_open(void* backend, const bench_config_t* config, sensor_port_lifecycle_t* lifecycle);
static int32_t prv_close(void* backend, sensor_port_lifecycle_t* lifecycle);
static int32_t prv_transfer(void* backend, const uint8_t* tx, uint8_t* rx, uint32_t length, uint32_t timeout_ms,
                            sensor_port_transfer_t* transfer);
static int64_t prv_now(const void* backend);

/******************************************************************************/
/*                             PRIVATE VARIABLES                              */
/******************************************************************************/

/** \brief Count clock observations during the one test with synthetic preemption. */
static uint32_t clock_reads = ZERO;

/** \brief Delay imposed on clock observations after admission of a diagnostic transaction. */
static int64_t delay_after_admission = ZERO;

/** \brief Number of checked rubric conditions. */
static uint32_t checks = ZERO;

/** \brief Number of failed rubric conditions. */
static uint32_t failures = ZERO;

/** \brief Normal stage-4 profile used by both independent instances. */
static const bench_config_t profile = {
    .bus_clock_hz = BUS_CLOCK_HZ,
    .sda_pin = SDA_PIN,
    .scl_pin = SCL_PIN,
    .bus_timeout_us = TIMEOUT_US,
    .sample_period_us = PERIOD_US,
    .diagnostic_period_us = DIAG_PERIOD_US,
    .diagnostic_max_age_us = MAX_AGE_US,
};

/** \brief Immutable fake backend interface. */
static const sensor_port_ops_t ops = {
    .open = prv_open,
    .close = prv_close,
    .transfer = prv_transfer,
    .now_us = prv_now,
};

/** \brief Primary caller-owned test fixture. */
static fixture_t first = {
    .backend =
        {
            .now = START_US,
        },
};

/** \brief Independently bound context used interleaved with the first. */
static fixture_t second = {
    .backend =
        {
            .now = START_US,
        },
};

/******************************************************************************/
/*                        PRIVATE FUNCTION DEFINITIONS                        */
/******************************************************************************/

/**
 * \brief           Record an assertion without losing subsequent fault evidence.
 * \param[in]           condition: Assertion result.
 * \param[in]           expression: Failed source expression.
 * \param[in]           line: Source line of the check.
 */
static void prv_check(bool condition, const char* expression, uint32_t line)
{
    /* Preserve the check count and describe any failed assertion. */
    ++checks;
    if (condition == FALSE)
    {
        ++failures;
        (void)fprintf(stderr, "line %" PRIu32 ": %s\n", line, expression);
    }
}

/**
 * \brief           Account for a configuration accepted by the fake.
 * \param[in,out]           backend: Caller-owned fake state.
 * \param[in]           config: Immutable profile.
 * \param[out]           lifecycle: Lifecycle result.
 * \return          Zero on successful acquisition.
 */
static int32_t prv_open(void* backend, const bench_config_t* config, sensor_port_lifecycle_t* lifecycle)
{
    fake_transport_t* fake = (fake_transport_t*)backend;
    int32_t ret = 0;

    /* Enforce acquisition on a previously closed fixture. */
    CHECK(config == &profile);
    CHECK(fake->opened == FALSE);
    fake->opened = TRUE;
    lifecycle->native_error = ZERO;

    return ret;
}

/**
 * \brief           Account for a fake device release.
 * \param[in,out]           backend: Caller-owned fake state.
 * \param[out]           lifecycle: Lifecycle result.
 * \return          Zero on successful release.
 */
static int32_t prv_close(void* backend, sensor_port_lifecycle_t* lifecycle)
{
    fake_transport_t* fake = (fake_transport_t*)backend;
    int32_t ret = 0;

    /* Report release of the simulated device. */
    CHECK(fake->opened == TRUE);
    fake->opened = FALSE;
    lifecycle->cleanup_required = FALSE;

    return ret;
}

/**
 * \brief           Perform one scripted register-pointer read.
 * \param[in,out]           backend: Caller-owned fake state.
 * \param[in]           tx: Address of the only transmitted byte.
 * \param[out]           rx: Port buffer for combined-read bytes.
 * \param[in]           length: Requested byte count.
 * \param[in]           timeout_ms: Exact integral timeout request.
 * \param[out]           transfer: Observable backend response.
 * \return          Injected project status.
 */
static int32_t prv_transfer(void* backend, const uint8_t* tx, uint8_t* rx, uint32_t length, uint32_t timeout_ms,
                            sensor_port_transfer_t* transfer)
{
    fake_transport_t* fake = (fake_transport_t*)backend;
    uint32_t index = ZERO;
    int32_t ret = 0;

    /* Count transactions and require the profile timeout at the backend boundary. */
    ++fake->calls;
    fake->last_register = *tx;
    CHECK(fake->opened == TRUE);
    CHECK(timeout_ms == ONE);
    CHECK((length >= ONE) && (length <= FOUR));

    /* Fill port storage even on failure to challenge copy-on-success. */
    if (ret == 0)
    {
        for (index = ZERO; index < length; ++index)
        {
            rx[index] = TEST_PAYLOAD;
        }
        switch (*tx)
        {
        case REG_STATUS:
            /* Use a distinct register byte to expose selection errors. */
            rx[ZERO] = fake->status;
            break;

        case REG_RAW:
            /* Deliver the angle with nonzero reserved bits. */
            CHECK(length == TWO);
            rx[ZERO] = (uint8_t)(HIGH_RESERVED | ((fake->raw >> CHAR_BIT) & HIGH_MASK));
            rx[ONE] = (uint8_t)(fake->raw & LOW_MASK);
            break;

        case REG_AGC:
            /* AGC occupies the entire eight-bit register. */
            CHECK(length == ONE);
            rx[ZERO] = TEST_GAIN;
            break;

        case REG_MAG:
            /* A successful magnitude closes the quality pair. */
            CHECK(length == TWO);
            rx[ZERO] = (uint8_t)(HIGH_RESERVED | (TEST_MAGNITUDE >> CHAR_BIT));
            rx[ONE] = (uint8_t)(TEST_MAGNITUDE & LOW_MASK);
            break;

        default:
            /* Other legal reads retain the generic payload. */
            break;
        }
        fake->now += fake->elapsed;
        transfer->cause = fake->cause;
        transfer->native_present = TRUE;
        transfer->native_error = (fake->error == ZERO) ? ZERO : INJECTED_NATIVE;
        transfer->received = (fake->short_count == TRUE) ? fake->received : length;
        ret = fake->error;
    }

    return ret;
}

/**
 * \brief           Read the fixture clock in the signed backend domain.
 * \param[in]           backend: Fake transport storage.
 * \return          Injected microsecond clock reading.
 */
static int64_t prv_now(const void* backend)
{
    const fake_transport_t* fake = (const fake_transport_t*)backend;
    int64_t now = fake->now;

    /* Model preemption between two observations of the primary transport clock. */
    if ((fake == &first.backend) && (delay_after_admission > ZERO))
    {
        ++clock_reads;
        if (clock_reads > ONE)
        {
            now += delay_after_admission;
        }
    }

    return now;
}

/**
 * \brief           Reset storage and prepare a ready transport.
 * \param[in,out]           fixture: Fixture rebuilt between scenarios.
 */
static void prv_fixture_open(fixture_t* fixture)
{
    /* Prepare a new fixture with the nominal clock and an unhealthy STATUS. */
    (void)memset(fixture, ZERO, sizeof(*fixture));
    fixture->backend.now = START_US;
    fixture->backend.elapsed = READ_US;
    fixture->backend.status = STATUS_RESERVED;
    CHECK(sensor_port_bind(&fixture->port, &ops, &fixture->backend) == ZERO);
    CHECK(sensor_port_init(&fixture->port, &profile) == ZERO);
}

/**
 * \brief           Assert transfer faults preserve the caller byte and native observation.
 * \param[in]           cause: Injected backend evidence.
 * \param[in]           error: Expected project status.
 */
static void prv_check_transport_fault(sensor_port_cause_t cause, int32_t error)
{
    uint8_t byte = SENTINEL;

    /* Simulate partial RX writes and demand an intact caller byte. */
    first.backend.cause = cause;
    first.backend.error = error;
    CHECK(sensor_port_read_registers(&first.port, REG_STATUS, &byte, ONE, TIMEOUT_US) == error);
    CHECK(first.port.last.cause == cause);
    CHECK(first.port.last.transfer.native_present == TRUE);
    CHECK(first.port.last.transfer.native_error == INJECTED_NATIVE);
    CHECK(first.port.last.end_present == TRUE);
    CHECK(first.port.last.duration_present == TRUE);
    CHECK(first.port.last.duration_us == READ_US);
    CHECK(byte == SENTINEL);
}

/**
 * \brief           Exercise valid reads, malformed requests and observable transport faults.
 */
static void prv_test_port(void)
{
    const uint32_t lengths[] = {ONE, TWO, FOUR};
    uint32_t index = ZERO;
    uint8_t bytes[FIVE] = {ZERO};

    /* Admit every representative read size without crossing the caller buffer boundary. */
    prv_fixture_open(&first);
    for (index = ZERO; index < THREE; ++index)
    {
        (void)memset(bytes, SENTINEL, sizeof(bytes));
        CHECK(sensor_port_read_registers(&first.port, REG_STATUS, bytes, lengths[index], TIMEOUT_US) == ZERO);
        CHECK(first.port.last.transfer.received == lengths[index]);
        CHECK(bytes[ZERO] == STATUS_RESERVED);
        CHECK(bytes[lengths[index]] == SENTINEL);
    }

    /* Reject invalid sizes, pointers and timeout representations before backend dispatch. */
    CHECK(sensor_port_read_registers(NULL, REG_STATUS, bytes, ONE, TIMEOUT_US) == BENCH_ERROR_ARGUMENT);
    CHECK(sensor_port_read_registers(&first.port, REG_STATUS, NULL, ONE, TIMEOUT_US) == BENCH_ERROR_ARGUMENT);
    CHECK(sensor_port_read_registers(&first.port, REG_STATUS, bytes, ZERO, TIMEOUT_US) == BENCH_ERROR_ARGUMENT);
    CHECK(sensor_port_read_registers(&first.port, REG_STATUS, bytes, FIVE, TIMEOUT_US) == BENCH_ERROR_ARGUMENT);
    CHECK(sensor_port_read_registers(&first.port, REG_STATUS, bytes, ONE, ZERO) == BENCH_ERROR_ARGUMENT);
    CHECK(sensor_port_read_registers(&first.port, REG_STATUS, bytes, ONE, TIMEOUT_US - ONE) == BENCH_ERROR_ARGUMENT);
    CHECK(sensor_port_read_registers(&first.port, REG_STATUS, bytes, ONE, TIMEOUT_US + ONE) == BENCH_ERROR_ARGUMENT);
    CHECK(first.backend.calls == THREE);

    /* Keep distinct evidence from a backend that actually exposes each cause. */
    prv_check_transport_fault(SENSOR_PORT_CAUSE_NACK, BENCH_ERROR_IO);
    prv_check_transport_fault(SENSOR_PORT_CAUSE_BUS_STUCK, BENCH_ERROR_IO);
    prv_check_transport_fault(SENSOR_PORT_CAUSE_BACKEND_TIMEOUT, BENCH_ERROR_TIMEOUT);

    /* Reject both incomplete and inconsistent receive counts after nominal backend success. */
    first.backend.cause = SENSOR_PORT_CAUSE_NONE;
    first.backend.error = ZERO;
    first.backend.short_count = TRUE;
    (void)memset(bytes, SENTINEL, sizeof(bytes));
    for (index = ZERO; index <= TWO; index += TWO)
    {
        first.backend.received = index;
        CHECK(sensor_port_read_registers(&first.port, REG_STATUS, bytes, ONE, TIMEOUT_US) == BENCH_ERROR_IO);
        CHECK(first.port.last.cause == SENSOR_PORT_CAUSE_COUNT);
        CHECK(first.port.last.transfer.received == index);
        CHECK(bytes[ZERO] == SENTINEL);
    }
    CHECK(sensor_port_close(&first.port) == ZERO);
    CHECK(sensor_port_read_registers(&first.port, REG_STATUS, bytes, ONE, TIMEOUT_US) == BENCH_ERROR_STATE);
}

/**
 * \brief           Exercise the inclusive duration bound and invalid clock observations.
 */
static void prv_test_timing(void)
{
    uint64_t now = SENTINEL;
    uint32_t duration = ZERO;
    uint8_t byte = SENTINEL;

    /* Bracket the measured rejection threshold without claiming a wall-time SDK timeout. */
    prv_fixture_open(&first);
    for (duration = MAX_READ_US - ONE; duration <= MAX_READ_US + ONE; ++duration)
    {
        first.backend.elapsed = duration;
        byte = SENTINEL;
        if (duration <= MAX_READ_US)
        {
            CHECK(sensor_port_read_registers(&first.port, REG_STATUS, &byte, ONE, TIMEOUT_US) == ZERO);
            CHECK(byte == STATUS_RESERVED);
        }
        else
        {
            CHECK(sensor_port_read_registers(&first.port, REG_STATUS, &byte, ONE, TIMEOUT_US) == BENCH_ERROR_TIMEOUT);
            CHECK(first.port.last.cause == SENSOR_PORT_CAUSE_MEASURED_TIMEOUT);
            CHECK(byte == SENTINEL);
        }
        CHECK(first.port.last.duration_present == TRUE);
        CHECK(first.port.last.duration_us == duration);
    }

    /* Detect backward clocks independently of backend success and preserve the caller byte. */
    first.backend.now = START_US;
    first.backend.elapsed = BACKWARD_US - START_US;
    CHECK(sensor_port_read_registers(&first.port, REG_STATUS, &byte, ONE, TIMEOUT_US) == BENCH_ERROR_TIMING);
    CHECK(first.port.last.end_present == TRUE);
    CHECK(first.port.last.duration_present == FALSE);
    CHECK(byte == SENTINEL);

    /* Keep transport evidence when the second clock observation is negative. */
    first.backend.now = START_US;
    first.backend.elapsed = CLOCK_FAILURE - START_US;
    first.backend.cause = SENSOR_PORT_CAUSE_NACK;
    first.backend.error = BENCH_ERROR_IO;
    CHECK(sensor_port_read_registers(&first.port, REG_STATUS, &byte, ONE, TIMEOUT_US) == BENCH_ERROR_IO);
    CHECK(first.port.last.timing_error == BENCH_ERROR_TIMING);
    CHECK(first.port.last.transfer.cause == SENSOR_PORT_CAUSE_NACK);
    CHECK(first.port.last.end_present == FALSE);
    CHECK(first.port.last.duration_present == FALSE);
    CHECK(byte == SENTINEL);

    /* Reject a negative initial clock without starting a transfer or changing output time. */
    CHECK(sensor_port_now_us(&first.port, &now) == BENCH_ERROR_TIMING);
    CHECK(now == SENTINEL);
    CHECK(sensor_port_now_us(&first.port, NULL) == BENCH_ERROR_ARGUMENT);
    CHECK(sensor_port_read_registers(&first.port, REG_STATUS, &byte, ONE, TIMEOUT_US) == BENCH_ERROR_TIMING);
    CHECK(first.backend.calls == FIVE);

    /* Accept equal clock readings and reject a duration beyond the report width. */
    first.backend.now = START_US;
    first.backend.elapsed = ZERO;
    first.backend.cause = SENSOR_PORT_CAUSE_NONE;
    first.backend.error = ZERO;
    CHECK(sensor_port_read_registers(&first.port, REG_STATUS, &byte, ONE, TIMEOUT_US) == ZERO);
    CHECK(first.port.last.duration_us == ZERO);
    first.backend.elapsed = (int64_t)UINT32_MAX + ONE;
    byte = SENTINEL;
    CHECK(sensor_port_read_registers(&first.port, REG_STATUS, &byte, ONE, TIMEOUT_US) == BENCH_ERROR_OVERFLOW);
    CHECK(first.port.last.duration_present == FALSE);
    CHECK(byte == SENTINEL);

    /* The upper signed timer endpoint is valid, but cycle addition must stay in-domain. */
    first.backend.now = INT64_MAX;
    CHECK(sensor_port_now_us(&first.port, &now) == ZERO);
    CHECK(now == (uint64_t)INT64_MAX);
    duration = first.backend.calls;
    CHECK(angle_sensor_init(&first.sensor, &first.port, &profile) == BENCH_ERROR_OVERFLOW);
    CHECK(first.backend.calls == duration);
    CHECK(sensor_port_close(&first.port) == ZERO);
}

/**
 * \brief           Exercise every magnetic condition and simulated byte and turn boundaries.
 */
static void prv_test_decode(void)
{
    const uint16_t raw_values[] = {RAW_LAST, ZERO, RAW_LAST, RAW_BYTE_LAST, RAW_BYTE_FIRST, RAW_BYTE_LAST};
    sensor_diagnostic_t diagnostic = {
        .status_present = FALSE,
    };
    sensor_sample_t sample = {
        .valid = FALSE,
    };
    uint32_t combination = ZERO;
    uint32_t index = ZERO;
    uint8_t flags = ZERO;

    /* Preserve reserved bits in reported STATUS and ignore them for qualification. */
    for (combination = ZERO; combination < STATUS_COMBINATIONS; ++combination)
    {
        prv_fixture_open(&first);
        flags = (uint8_t)(combination << MH_SHIFT);
        first.backend.status = (uint8_t)(STATUS_RESERVED | flags);
        CHECK(angle_sensor_init(&first.sensor, &first.port, &profile) == ZERO);
        CHECK(angle_sensor_read_diagnostics(&first.sensor, (uint64_t)first.backend.now, &diagnostic) == ZERO);
        CHECK(first.backend.calls == ONE);
        CHECK(diagnostic.status_present == TRUE);
        CHECK(diagnostic.status == first.backend.status);
        CHECK(diagnostic.magnet_ok == (flags == MD_MASK));
        CHECK(sensor_port_close(&first.port) == ZERO);
    }

    /* Simulate both directions of wrap and low-byte changes with an unhealthy magnetic status. */
    prv_fixture_open(&first);
    CHECK(angle_sensor_init(&first.sensor, &first.port, &profile) == ZERO);
    for (index = ZERO; index < (uint32_t)(sizeof(raw_values) / sizeof(raw_values[ZERO])); ++index)
    {
        first.backend.raw = raw_values[index];
        CHECK(angle_sensor_read_sample(&first.sensor, &sample) == ZERO);
        CHECK(first.backend.last_register == REG_RAW);
        CHECK(sample.valid == TRUE);
        CHECK(sample.raw_angle == raw_values[index]);
        CHECK(sample.sample_us == (uint64_t)first.backend.now);
        CHECK(sample.bus_duration_us == READ_US);
    }

    /* A failed sample replaces previous validity and a null output performs no read. */
    first.backend.cause = SENSOR_PORT_CAUSE_NACK;
    first.backend.error = BENCH_ERROR_IO;
    CHECK(angle_sensor_read_sample(&first.sensor, &sample) == BENCH_ERROR_IO);
    CHECK(sample.valid == FALSE);
    index = first.backend.calls;
    CHECK(angle_sensor_read_sample(&first.sensor, NULL) == BENCH_ERROR_ARGUMENT);
    CHECK(angle_sensor_read_diagnostics(&first.sensor, (uint64_t)INT64_MAX, NULL) == BENCH_ERROR_ARGUMENT);
    CHECK(first.backend.calls == index);
    CHECK(sensor_port_close(&first.port) == ZERO);
}

/**
 * \brief           Check admission, stale projections and cycle atomicity across injected faults.
 */
static void prv_test_cycles(void)
{
    sensor_diagnostic_t diagnostic = {
        .status_present = FALSE,
    };
    sensor_sample_t sample = {
        .valid = FALSE,
    };
    uint64_t status_time = ZERO;
    uint64_t deadline = ZERO;
    uint32_t before = ZERO;

    /* An I2C refusal at initialization leaves scheduled recovery and usable RAW acquisition. */
    prv_fixture_open(&first);
    first.backend.cause = SENSOR_PORT_CAUSE_NACK;
    first.backend.error = BENCH_ERROR_IO;
    CHECK(angle_sensor_init(&first.sensor, &first.port, &profile) == BENCH_ERROR_IO);
    CHECK(first.sensor.initialized == TRUE);
    first.backend.error = ZERO;
    first.backend.cause = SENSOR_PORT_CAUSE_NONE;
    CHECK(angle_sensor_read_diagnostics(&first.sensor, (uint64_t)INT64_MAX, &diagnostic) == ZERO);
    CHECK(diagnostic.status_present == FALSE);
    CHECK(first.backend.calls == ONE);
    CHECK(angle_sensor_read_sample(&first.sensor, &sample) == ZERO);
    CHECK(sample.valid == TRUE);
    CHECK(first.backend.last_register == REG_RAW);

    /* Once due, an insufficient slot defers the STATUS without retry or timestamp mutation. */
    first.backend.now = START_US + DIAG_PERIOD_US + READ_US;
    first.backend.status = MD_MASK;
    deadline = (uint64_t)first.backend.now + DIAG_RESERVE_US;
    CHECK(angle_sensor_read_diagnostics(&first.sensor, deadline - ONE, &diagnostic) == ZERO);
    CHECK(diagnostic.status_present == FALSE);
    CHECK(first.backend.calls == TWO);
    CHECK(angle_sensor_read_diagnostics(&first.sensor, deadline, &diagnostic) == ZERO);
    CHECK(first.backend.calls == THREE);
    CHECK(first.backend.last_register == REG_STATUS);
    CHECK(diagnostic.magnet_ok == TRUE);
    CHECK(diagnostic.quality_present == FALSE);
    status_time = (uint64_t)first.backend.now;
    CHECK(diagnostic.status_time_us == status_time);

    /* AGC alone cannot make a quality pair present. */
    deadline = (uint64_t)first.backend.now + DIAG_RESERVE_US;
    CHECK(angle_sensor_read_diagnostics(&first.sensor, deadline, &diagnostic) == ZERO);
    CHECK(first.backend.calls == FOUR);
    CHECK(first.backend.last_register == REG_AGC);
    CHECK(diagnostic.quality_present == FALSE);
    CHECK(diagnostic.automatic_gain == ZERO);

    /* Magnitude completes the same-cycle pair with its completion timestamp. */
    deadline = (uint64_t)first.backend.now + DIAG_RESERVE_US;
    CHECK(angle_sensor_read_diagnostics(&first.sensor, deadline, &diagnostic) == ZERO);
    CHECK(first.backend.calls == FIVE);
    CHECK(first.backend.last_register == REG_MAG);
    CHECK(diagnostic.quality_present == TRUE);
    CHECK(diagnostic.automatic_gain == TEST_GAIN);
    CHECK(diagnostic.magnitude == TEST_MAGNITUDE);
    CHECK(diagnostic.quality_time_us == (uint64_t)first.backend.now);
    CHECK(diagnostic.status_time_us == status_time);

    /* Report inclusive freshness at the age boundary and reject one microsecond later. */
    first.backend.now = (int64_t)(status_time + MAX_AGE_US);
    CHECK(angle_sensor_read_diagnostics(&first.sensor, (uint64_t)first.backend.now, &diagnostic) == ZERO);
    CHECK(diagnostic.magnet_ok == TRUE);
    ++first.backend.now;
    CHECK(angle_sensor_read_diagnostics(&first.sensor, (uint64_t)first.backend.now, &diagnostic) == ZERO);
    CHECK(diagnostic.magnet_ok == FALSE);
    CHECK(first.backend.calls == FIVE);

    /* A new cycle suspends old quality, and failure of an optional read preserves fresh STATUS. */
    deadline = (uint64_t)first.backend.now + DIAG_RESERVE_US;
    CHECK(angle_sensor_read_diagnostics(&first.sensor, deadline, &diagnostic) == ZERO);
    CHECK(first.backend.calls == SIX);
    CHECK(first.backend.last_register == REG_STATUS);
    CHECK(diagnostic.quality_present == FALSE);
    CHECK(diagnostic.magnet_ok == TRUE);
    first.backend.cause = SENSOR_PORT_CAUSE_NACK;
    first.backend.error = BENCH_ERROR_IO;
    deadline = (uint64_t)first.backend.now + DIAG_RESERVE_US;
    CHECK(angle_sensor_read_diagnostics(&first.sensor, deadline, &diagnostic) == BENCH_ERROR_IO);
    CHECK(first.backend.last_register == REG_AGC);
    CHECK(diagnostic.quality_present == FALSE);
    CHECK(diagnostic.magnet_ok == TRUE);

    /* A failed refresh after the next period removes the incumbent STATUS immediately. */
    first.backend.now += DIAG_PERIOD_US;
    deadline = (uint64_t)first.backend.now + DIAG_RESERVE_US;
    CHECK(angle_sensor_read_diagnostics(&first.sensor, deadline, &diagnostic) == BENCH_ERROR_IO);
    CHECK(first.backend.last_register == REG_STATUS);
    CHECK(diagnostic.status_present == FALSE);
    CHECK(diagnostic.magnet_ok == FALSE);

    /* Reject an acquisition deadline outside the signed timer domain. */
    before = first.backend.calls;
    CHECK(angle_sensor_read_diagnostics(&first.sensor, UINT64_MAX, &diagnostic) == BENCH_ERROR_ARGUMENT);
    CHECK(first.backend.calls == before);

    /* A backward clock invalidates projection and cannot dispatch a diagnostic transaction. */
    before = first.backend.calls;
    first.backend.now -= DIAG_PERIOD_US;
    CHECK(angle_sensor_read_diagnostics(&first.sensor, (uint64_t)INT64_MAX, &diagnostic) == BENCH_ERROR_TIMING);
    CHECK(diagnostic.magnet_ok == FALSE);
    CHECK(first.backend.calls == before);
    CHECK(sensor_port_close(&first.port) == ZERO);
}

/**
 * \brief           Reject a late optional transfer and project freshness using its observed finish time.
 */
static void prv_test_late_diagnostic(void)
{
    sensor_diagnostic_t diagnostic = {
        .status_present = FALSE,
    };
    uint64_t status_time = ZERO;
    uint64_t deadline = ZERO;

    /* Model preemption between admission and the successful, short magnitude transfer. */
    prv_fixture_open(&first);
    first.backend.status = MD_MASK;
    CHECK(angle_sensor_init(&first.sensor, &first.port, &profile) == ZERO);
    deadline = (uint64_t)first.backend.now + DIAG_RESERVE_US;
    CHECK(angle_sensor_read_diagnostics(&first.sensor, deadline, &diagnostic) == ZERO);
    CHECK(first.backend.last_register == REG_AGC);
    deadline = (uint64_t)first.backend.now + DIAG_RESERVE_US;
    clock_reads = ZERO;
    delay_after_admission = DIAG_RESERVE_US - READ_US;
    CHECK(angle_sensor_read_diagnostics(&first.sensor, deadline, &diagnostic) == BENCH_ERROR_TIMING);
    delay_after_admission = ZERO;
    CHECK(first.backend.calls == THREE);
    CHECK(first.backend.last_register == REG_MAG);
    CHECK(first.port.last.error == ZERO);
    CHECK(first.port.last.duration_us == READ_US);
    CHECK(first.port.last.end_us == deadline);
    CHECK(diagnostic.quality_present == FALSE);
    CHECK(diagnostic.magnet_ok == TRUE);
    CHECK(sensor_port_close(&first.port) == ZERO);

    /* A reported transfer end may make formerly fresh STATUS expire during the call. */
    prv_fixture_open(&first);
    first.backend.status = MD_MASK;
    CHECK(angle_sensor_init(&first.sensor, &first.port, &profile) == ZERO);
    status_time = (uint64_t)first.backend.now;
    deadline = status_time + DIAG_RESERVE_US;
    first.backend.elapsed = MAX_AGE_US + ONE;
    CHECK(angle_sensor_read_diagnostics(&first.sensor, deadline, &diagnostic) == BENCH_ERROR_TIMING);
    CHECK(first.backend.calls == TWO);
    CHECK(first.backend.last_register == REG_AGC);
    CHECK(first.port.last.end_us == status_time + MAX_AGE_US + ONE);
    CHECK(diagnostic.status_present == TRUE);
    CHECK(diagnostic.quality_present == FALSE);
    CHECK(diagnostic.magnet_ok == FALSE);
    CHECK(sensor_port_close(&first.port) == ZERO);
}

/**
 * \brief           Exercise interruption of an optional pair and independence of two owner contexts.
 */
static void prv_test_two_owners(void)
{
    bench_config_t invalid = profile;
    sensor_diagnostic_t diagnostic = {
        .status_present = FALSE,
    };
    sensor_sample_t sample = {
        .valid = TRUE,
    };
    uint64_t deadline = ZERO;

    /* Invalid configuration and a null port do not consume the first STATUS. */
    prv_fixture_open(&first);
    prv_fixture_open(&second);
    invalid.diagnostic_period_us = ZERO;
    CHECK(angle_sensor_init(&second.sensor, &second.port, &invalid) == BENCH_ERROR_ARGUMENT);
    CHECK(angle_sensor_init(&second.sensor, NULL, &profile) == BENCH_ERROR_ARGUMENT);
    CHECK(second.sensor.initialized == FALSE);
    CHECK(second.backend.calls == ZERO);
    CHECK(angle_sensor_read_sample(&second.sensor, &sample) == BENCH_ERROR_STATE);
    CHECK(sample.valid == FALSE);

    /* Alternate calls to separately owned contexts with distinct clocks and magnetic statuses. */
    first.backend.status = MD_MASK;
    second.backend.now += DIAG_PERIOD_US;
    CHECK(angle_sensor_init(&first.sensor, &first.port, &profile) == ZERO);
    CHECK(angle_sensor_init(&second.sensor, &second.port, &profile) == ZERO);
    deadline = (uint64_t)first.backend.now + DIAG_RESERVE_US;
    CHECK(angle_sensor_read_diagnostics(&first.sensor, deadline, &diagnostic) == ZERO);
    CHECK(first.backend.last_register == REG_AGC);
    CHECK(diagnostic.quality_present == FALSE);
    CHECK(diagnostic.magnet_ok == TRUE);
    CHECK(angle_sensor_read_sample(&second.sensor, &sample) == ZERO);
    CHECK(sample.sample_us == (uint64_t)second.backend.now);
    CHECK(first.backend.calls == TWO);
    CHECK(second.backend.calls == TWO);

    /* A new period abandons pending magnitude and restarts at STATUS. */
    first.backend.now += DIAG_PERIOD_US;
    deadline = (uint64_t)first.backend.now + DIAG_RESERVE_US;
    CHECK(angle_sensor_read_diagnostics(&first.sensor, deadline, &diagnostic) == ZERO);
    CHECK(first.backend.last_register == REG_STATUS);
    CHECK(diagnostic.quality_present == FALSE);
    CHECK(diagnostic.automatic_gain == ZERO);
    CHECK(sensor_port_close(&first.port) == ZERO);
    CHECK(angle_sensor_read_sample(&second.sensor, &sample) == ZERO);
    CHECK(sensor_port_close(&second.port) == ZERO);
}

/******************************************************************************/
/*                        PUBLIC FUNCTION DEFINITIONS                         */
/******************************************************************************/

/**
 * \brief           Run the independent sensor scenarios.
 * \return          Zero when every assertion succeeds.
 */
int32_t main(void)
{
    int32_t ret = 0;

    /* Exercise portable behavior from the transport boundary through the diagnostic controller. */
    prv_test_port();
    prv_test_timing();
    prv_test_decode();
    prv_test_cycles();
    prv_test_two_owners();
    prv_test_late_diagnostic();

    /* Report the independent sensor-independent outcomes. */
    (void)printf("sensor-independent: %" PRIu32 " checks, %" PRIu32 " failures\n", checks, failures);
    ret = (failures == ZERO) ? ZERO : TEST_FAILURE;

    return ret;
}

