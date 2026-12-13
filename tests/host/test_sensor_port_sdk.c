/**
 * \file            test_sensor_port_sdk.c
 * \brief           Exercise the real ESP-IDF adapter against pinned API fault fixtures.
 */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "sensor_port_espidf.h"
#include "driver/i2c_master.h"
#include "esp_timer.h"

/******************************************************************************/
/*                              PRIVATE DEFINES                               */
/******************************************************************************/

/* --------------------- HARNESS DEFINES --------------------- */

#define ZERO (0)         /* Empty or successful result. */
#define ONE (1)          /* First count or one unit step. */
#define TWO (2)          /* Second count or two-byte register length. */
#define THREE (3)        /* Third count. */
#define FOUR (4)         /* Four-byte port capacity. */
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
#define REG_STATUS (0x0BU)       /* AS5600 STATUS location. */

/* --------------------- SDK FIXTURE DEFINES --------------------- */

#define HP_CONTROLLER (0)      /* Selected original ESP32 HP controller. */
#define AS5600_ADDRESS (0x36U) /* AS5600 seven-bit device address. */
#define REPLY (0x20U)          /* Distinctive fake receive value. */
#define SENTINEL (0xA5U)       /* Unchanged caller byte on failure. */
#define START_US (10000)       /* Initial signed SDK time. */
#define READ_US (160)          /* Nominal SDK transfer duration. */
#define CLOCK_FAILURE (-1)     /* Injected negative signed SDK reading. */
#define WAIT_MS (1)            /* Exact SDK wait parameter in milliseconds. */

/******************************************************************************/
/*                               PRIVATE TYPES                                */
/******************************************************************************/

/** \brief Static identity for the opaque fake SDK bus. */
struct i2c_master_bus
{
    uint8_t identity; /*!< Distinct dummy address. */
};

/** \brief Static identity for the opaque fake SDK device. */
struct i2c_master_dev
{
    uint8_t identity; /*!< Distinct dummy address. */
};

/** \brief Observable number of calls crossing each lifecycle boundary. */
typedef struct sdk_calls
{
    uint32_t new_bus;       /*!< Bus constructor calls. */
    uint32_t add_device;    /*!< Device constructor calls. */
    uint32_t remove_device; /*!< Device release calls. */
    uint32_t delete_bus;    /*!< Bus release calls. */
    uint32_t transfer;      /*!< Combined register reads. */
    uint32_t timer;         /*!< Signed time reads. */
} sdk_calls_t;

/** \brief Independently injected status of each SDK operation. */
typedef struct sdk_errors
{
    esp_err_t new_bus;       /*!< Status returned without an acquired handle. */
    esp_err_t add_device;    /*!< Status returned without an attached handle. */
    esp_err_t remove_device; /*!< Refusal before freeing a live device. */
    esp_err_t delete_bus;    /*!< Refusal before freeing a live bus. */
    esp_err_t transfer;      /*!< Status reported by the synchronous API. */
} sdk_errors_t;

/** \brief Native-to-project boundary case with a measured duration. */
typedef struct sdk_transfer_case
{
    esp_err_t native;          /*!< Native SDK result. */
    int32_t result;            /*!< Expected port return. */
    sensor_port_cause_t cause; /*!< Expected evidence classification. */
    uint32_t elapsed;          /*!< Fake observable duration in microseconds. */
} sdk_transfer_case_t;

/******************************************************************************/
/*                             PRIVATE VARIABLES                              */
/******************************************************************************/

/** \brief Number of checked rubric conditions. */
static uint32_t checks = ZERO;

/** \brief Number of failed rubric conditions. */
static uint32_t failures = ZERO;

/** \brief Real portable port context. */
static sensor_port_t port = {
    .ready = FALSE,
};

/** \brief Real ESP-IDF backend context. */
static sensor_port_espidf_t adapter = {
    .bus = NULL,
};

/** \brief Opaque bus storage supplied by the stub. */
static struct i2c_master_bus fake_bus = {
    .identity = ONE,
};

/** \brief Opaque device storage supplied by the stub. */
static struct i2c_master_dev fake_device = {
    .identity = TWO,
};

/** \brief Count each real call to a fake API. */
static sdk_calls_t calls = {
    .new_bus = ZERO,
};

/** \brief Native SDK statuses are injected independently for all API calls. */
static sdk_errors_t errors = {
    .new_bus = ESP_OK,
};

/** \brief Whether the fake SDK currently owns the bus. */
static bool bus_live = FALSE;

/** \brief Whether the fake SDK currently owns the device. */
static bool device_live = FALSE;

/** \brief Signed timer observation produced by the SDK stub. */
static int64_t now_us = START_US;

/** \brief Advance the fixture timer when the SDK call runs. */
static uint32_t elapsed_us = READ_US;

/** \brief The test may verify native calls see the intended read length. */
static uint32_t expected_length = ONE;

/** \brief The destination may only be changed after port validation. */
static uint8_t destination[FOUR] = {SENTINEL};

/** \brief Initial transport contract values derived from D-10 and D-13. */
static const bench_config_t profile = {
    .bus_clock_hz = BUS_CLOCK_HZ,
    .sda_pin = SDA_PIN,
    .scl_pin = SCL_PIN,
    .sample_period_us = PERIOD_US,
    .bus_timeout_us = TIMEOUT_US,
    .diagnostic_period_us = DIAG_PERIOD_US,
    .diagnostic_max_age_us = MAX_AGE_US,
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
 * \brief           Prepare new caller contexts and an empty fake SDK.
 */
static void prv_sdk_reset(void)
{
    /* Demand that the preceding scenario disposed of every observable handle. */
    CHECK(bus_live == FALSE);
    CHECK(device_live == FALSE);
    (void)memset(&port, ZERO, sizeof(port));
    (void)memset(&adapter, ZERO, sizeof(adapter));
    (void)memset(&calls, ZERO, sizeof(calls));
    (void)memset(&errors, ZERO, sizeof(errors));
    now_us = START_US;
    elapsed_us = READ_US;
    expected_length = ONE;
    CHECK(sensor_port_espidf_bind(&port, &adapter) == ZERO);
}

/**
 * \brief           A rejected open or close makes the port unreadable until explicit cleanup.
 */
static void prv_check_unavailable(void)
{
    uint32_t constructors = calls.new_bus;
    uint32_t transactions = calls.transfer;

    /* Check entry points before any SDK call. */
    CHECK(port.ready == FALSE);
    CHECK(sensor_port_read_registers(&port, REG_STATUS, destination, ONE, TIMEOUT_US) == BENCH_ERROR_STATE);
    CHECK(calls.transfer == transactions);
    CHECK(sensor_port_init(&port, &profile) == BENCH_ERROR_STATE);
    CHECK(calls.new_bus == constructors);
}

/**
 * \brief           Check argument refusal and opaque bus constructor failure.
 */
static void prv_test_bus_creation(void)
{
    bench_config_t invalid = profile;
    uint64_t observed = SENTINEL;

    /* Validate immutable hardware inputs before creating any SDK objects. */
    prv_sdk_reset();
    invalid.scl_pin = SDA_PIN;
    CHECK(sensor_port_init(&port, &invalid) == BENCH_ERROR_ARGUMENT);
    CHECK(sensor_port_init(&port, NULL) == BENCH_ERROR_ARGUMENT);
    CHECK(calls.new_bus == ZERO);
    CHECK(calls.add_device == ZERO);
    CHECK(sensor_port_now_us(&port, &observed) == ZERO);
    CHECK(observed == START_US);

    /* The caller cannot recover an opaque failed constructor or claim its internals were freed. */
    errors.new_bus = ESP_ERR_NO_MEM;
    CHECK(sensor_port_init(&port, &profile) == BENCH_ERROR_NO_MEMORY);
    CHECK(calls.new_bus == ONE);
    CHECK(calls.add_device == ZERO);
    CHECK(calls.delete_bus == ZERO);
    CHECK(port.lifecycle.native_error == ESP_ERR_NO_MEM);
    CHECK(port.lifecycle.quarantined == TRUE);
    CHECK(port.lifecycle.cleanup_required == FALSE);
    CHECK(adapter.bus == NULL);
    CHECK(adapter.device == NULL);
    CHECK(sensor_port_close(&port) == BENCH_ERROR_STATE);
    prv_check_unavailable();
    CHECK(calls.delete_bus == ZERO);
    CHECK(sensor_port_now_us(&port, &observed) == ZERO);
}

/**
 * \brief           Test recovery from device creation failure and handle retention if cleanup fails.
 */
static void prv_test_partial_creation(void)
{
    /* Bus deletion after device allocation refusal restores an unready reusable port. */
    prv_sdk_reset();
    errors.add_device = ESP_ERR_NO_MEM;
    CHECK(sensor_port_init(&port, &profile) == BENCH_ERROR_NO_MEMORY);
    CHECK(calls.new_bus == ONE);
    CHECK(calls.add_device == ONE);
    CHECK(calls.remove_device == ZERO);
    CHECK(calls.delete_bus == ONE);
    CHECK(port.lifecycle.native_error == ESP_ERR_NO_MEM);
    CHECK(port.lifecycle.cleanup_native_error == ESP_OK);
    CHECK(port.lifecycle.cleanup_required == FALSE);
    CHECK(port.ready == FALSE);
    CHECK(adapter.bus == NULL);
    CHECK(adapter.device == NULL);
    CHECK(sensor_port_read_registers(&port, REG_STATUS, destination, ONE, TIMEOUT_US) == BENCH_ERROR_STATE);
    CHECK(calls.transfer == ZERO);
    errors.add_device = ESP_OK;
    CHECK(sensor_port_init(&port, &profile) == ZERO);
    CHECK(calls.new_bus == TWO);
    CHECK(sensor_port_close(&port) == ZERO);

    /* Keep the constructor and cleanup statuses separately when the bus remains live. */
    prv_sdk_reset();
    errors.add_device = ESP_ERR_NO_MEM;
    errors.delete_bus = ESP_ERR_INVALID_STATE;
    CHECK(sensor_port_init(&port, &profile) == BENCH_ERROR_NO_MEMORY);
    CHECK(port.lifecycle.native_error == ESP_ERR_NO_MEM);
    CHECK(port.lifecycle.cleanup_native_error == ESP_ERR_INVALID_STATE);
    CHECK(port.lifecycle.cleanup_required == TRUE);
    CHECK(adapter.bus == &fake_bus);
    CHECK(adapter.device == NULL);
    CHECK(bus_live == TRUE);
    CHECK(calls.delete_bus == ONE);
    prv_check_unavailable();

    /* A failed explicit close preserves the bus until a subsequent close succeeds. */
    CHECK(sensor_port_close(&port) == BENCH_ERROR_STATE);
    CHECK(port.lifecycle.cleanup_required == TRUE);
    CHECK(port.lifecycle.native_error == ESP_ERR_INVALID_STATE);
    CHECK(adapter.bus == &fake_bus);
    CHECK(calls.delete_bus == TWO);
    errors.delete_bus = ESP_OK;
    CHECK(sensor_port_close(&port) == ZERO);
    CHECK(calls.delete_bus == THREE);
    CHECK(calls.remove_device == ZERO);
    CHECK(bus_live == FALSE);
    CHECK(adapter.bus == NULL);
    CHECK(port.lifecycle.cleanup_required == FALSE);
}

/**
 * \brief           Exercise failure at both explicit close steps and reverse-order recovery.
 */
static void prv_test_explicit_close(void)
{
    /* A failed device removal leaves both handles and prevents a bus deletion. */
    prv_sdk_reset();
    CHECK(sensor_port_init(&port, &profile) == ZERO);
    errors.remove_device = ESP_ERR_INVALID_STATE;
    CHECK(sensor_port_close(&port) == BENCH_ERROR_STATE);
    CHECK(calls.remove_device == ONE);
    CHECK(calls.delete_bus == ZERO);
    CHECK(port.lifecycle.cleanup_required == TRUE);
    CHECK(adapter.device == &fake_device);
    CHECK(adapter.bus == &fake_bus);
    CHECK(device_live == TRUE);
    CHECK(bus_live == TRUE);
    prv_check_unavailable();

    /* After successful device release a failed bus deletion retains only the bus. */
    errors.remove_device = ESP_OK;
    errors.delete_bus = ESP_FAIL;
    CHECK(sensor_port_close(&port) == BENCH_ERROR_IO);
    CHECK(calls.remove_device == TWO);
    CHECK(calls.delete_bus == ONE);
    CHECK(port.lifecycle.cleanup_required == TRUE);
    CHECK(port.lifecycle.native_error == ESP_FAIL);
    CHECK(adapter.device == NULL);
    CHECK(adapter.bus == &fake_bus);
    CHECK(device_live == FALSE);
    CHECK(bus_live == TRUE);
    prv_check_unavailable();

    /* Cleanup resumes at the outstanding bus and never releases a device twice. */
    errors.delete_bus = ESP_OK;
    CHECK(sensor_port_close(&port) == ZERO);
    CHECK(port.lifecycle.cleanup_required == FALSE);
    CHECK(calls.remove_device == TWO);
    CHECK(calls.delete_bus == TWO);
    CHECK(adapter.device == NULL);
    CHECK(adapter.bus == NULL);
    CHECK(device_live == FALSE);
    CHECK(bus_live == FALSE);
    CHECK(sensor_port_init(&port, &profile) == ZERO);
    CHECK(sensor_port_close(&port) == ZERO);
}

/**
 * \brief           Check real SDK adapter evidence mapping and the exact synchronous API contract.
 */
static void prv_test_transactions(void)
{
    static const sdk_transfer_case_t cases[] = {
        {
            .native = ESP_OK,
            .result = ZERO,
            .cause = SENSOR_PORT_CAUSE_NONE,
            .elapsed = READ_US,
        },
        {
            .native = ESP_ERR_INVALID_RESPONSE,
            .result = BENCH_ERROR_IO,
            .cause = SENSOR_PORT_CAUSE_AMBIGUOUS,
            .elapsed = READ_US,
        },
        {
            .native = ESP_ERR_INVALID_RESPONSE,
            .result = BENCH_ERROR_IO,
            .cause = SENSOR_PORT_CAUSE_AMBIGUOUS,
            .elapsed = MAX_READ_US + ONE,
        },
        {
            .native = ESP_ERR_TIMEOUT,
            .result = BENCH_ERROR_TIMEOUT,
            .cause = SENSOR_PORT_CAUSE_BACKEND_TIMEOUT,
            .elapsed = READ_US,
        },
        {
            .native = ESP_ERR_NO_MEM,
            .result = BENCH_ERROR_NO_MEMORY,
            .cause = SENSOR_PORT_CAUSE_NO_MEMORY,
            .elapsed = READ_US,
        },
        {
            .native = ESP_ERR_INVALID_STATE,
            .result = BENCH_ERROR_STATE,
            .cause = SENSOR_PORT_CAUSE_STATE,
            .elapsed = READ_US,
        },
        {
            .native = ESP_ERR_INVALID_ARG,
            .result = BENCH_ERROR_ARGUMENT,
            .cause = SENSOR_PORT_CAUSE_ARGUMENT,
            .elapsed = READ_US,
        },
        {
            .native = ESP_FAIL,
            .result = BENCH_ERROR_IO,
            .cause = SENSOR_PORT_CAUSE_IO,
            .elapsed = READ_US,
        },
        {
            .native = ESP_OK,
            .result = BENCH_ERROR_TIMEOUT,
            .cause = SENSOR_PORT_CAUSE_MEASURED_TIMEOUT,
            .elapsed = MAX_READ_US + ONE,
        },
    };
    const sdk_transfer_case_t* test_case = NULL;
    uint64_t observed = SENTINEL;
    uint32_t index = ZERO;

    /* SDK success attests the operation requested, without a physical byte-count return. */
    prv_sdk_reset();
    CHECK(sensor_port_init(&port, &profile) == ZERO);
    expected_length = FOUR;
    for (index = ZERO; index < (uint32_t)(sizeof(cases) / sizeof(cases[ZERO])); ++index)
    {
        test_case = &cases[index];
        errors.transfer = test_case->native;
        elapsed_us = test_case->elapsed;
        (void)memset(destination, SENTINEL, sizeof(destination));

        /* Require one SDK call, two clock observations and conservative native evidence. */
        CHECK(sensor_port_read_registers(&port, REG_STATUS, destination, FOUR, TIMEOUT_US) == test_case->result);
        CHECK(calls.transfer == index + ONE);
        CHECK(calls.timer == TWO * (index + ONE));
        CHECK(port.last.transfer.native_present == TRUE);
        CHECK(port.last.transfer.native_error == test_case->native);
        CHECK(port.last.cause == test_case->cause);
        CHECK(port.last.end_us == (uint64_t)now_us);
        CHECK(port.last.duration_us == elapsed_us);
        CHECK(port.last.duration_present == TRUE);
        CHECK(port.last.transfer.received == ((test_case->native == ESP_OK) ? FOUR : ZERO));
        CHECK(port.last.timing_error == ((elapsed_us <= MAX_READ_US) ? ZERO : BENCH_ERROR_TIMEOUT));
        CHECK(destination[ZERO] == ((test_case->result == ZERO) ? REPLY : SENTINEL));
        CHECK(destination[THREE] == destination[ZERO]);
    }

    /* A negative real SDK reading is refused before unsigned conversion and transfer. */
    now_us = CLOCK_FAILURE;
    CHECK(sensor_port_now_us(&port, &observed) == BENCH_ERROR_TIMING);
    CHECK(observed == SENTINEL);
    CHECK(sensor_port_read_registers(&port, REG_STATUS, destination, FOUR, TIMEOUT_US) == BENCH_ERROR_TIMING);
    CHECK(calls.transfer == index);
    CHECK(sensor_port_close(&port) == ZERO);
}

/******************************************************************************/
/*                        PUBLIC FUNCTION DEFINITIONS                         */
/******************************************************************************/

/**
 * \brief           Acquire a fake bus and check the pinned HP configuration.
 * \param[in]           config: SDK bus configuration.
 * \param[out]           bus: Handle set only on success.
 * \return          Native SDK status for the scripted operation.
 */
esp_err_t i2c_new_master_bus(const i2c_master_bus_config_t* config, i2c_master_bus_handle_t* bus)
{
    esp_err_t ret = 0;

    /* Validate HP, synchronous operation and user-confirmed GPIO assignments. */
    ++calls.new_bus;
    if ((config == NULL) || (bus == NULL) || (bus_live == TRUE))
    {
        CHECK(FALSE);
        ret = ESP_ERR_INVALID_STATE;
    }

    /* Inject the constructor status without manufacturing a handle on error. */
    if (ret == 0)
    {
        CHECK(config->i2c_port == HP_CONTROLLER);
        CHECK(config->sda_io_num == SDA_PIN);
        CHECK(config->scl_io_num == SCL_PIN);
        CHECK(config->clk_source == I2C_CLK_SRC_DEFAULT);
        CHECK(config->trans_queue_depth == ZERO);
        CHECK(config->flags.enable_internal_pullup == ZERO);
        ret = errors.new_bus;
        if (ret == 0)
        {
            *bus = &fake_bus;
            bus_live = TRUE;
        }
    }

    return ret;
}

/**
 * \brief           Attach a fake device to its live bus.
 * \param[in]           bus: Bus acquired by the adapter.
 * \param[in]           config: SDK device configuration.
 * \param[out]           device: Handle set only on success.
 * \return          Native SDK status for the scripted operation.
 */
esp_err_t i2c_master_bus_add_device(i2c_master_bus_handle_t bus, const i2c_device_config_t* config,
                                    i2c_master_dev_handle_t* device)
{
    esp_err_t ret = 0;

    /* Detect misordered calls or attempts to replace a live handle. */
    ++calls.add_device;
    if ((bus != &fake_bus) || (config == NULL) || (device == NULL) || (bus_live == FALSE) || (device_live == TRUE))
    {
        CHECK(FALSE);
        ret = ESP_ERR_INVALID_STATE;
    }

    /* Require seven-bit AS5600 addressing with ACK checks enabled. */
    if (ret == 0)
    {
        CHECK(config->dev_addr_length == I2C_ADDR_BIT_LEN_7);
        CHECK(config->device_address == AS5600_ADDRESS);
        CHECK(config->scl_speed_hz == BUS_CLOCK_HZ);
        CHECK(config->flags.disable_ack_check == ZERO);
        ret = errors.add_device;
        if (ret == 0)
        {
            *device = &fake_device;
            device_live = TRUE;
        }
    }

    return ret;
}

/**
 * \brief           Remove a device or return a pinned-HP pre-release error.
 * \param[in]           device: Handle that must remain live on failure.
 * \return          Native SDK status for the scripted operation.
 */
esp_err_t i2c_master_bus_rm_device(i2c_master_dev_handle_t device)
{
    esp_err_t ret = 0;

    /* Refuse unknown handles and repeated releases. */
    ++calls.remove_device;
    if ((device != &fake_device) || (device_live == FALSE) || (bus_live == FALSE))
    {
        CHECK(FALSE);
        ret = ESP_ERR_INVALID_STATE;
    }

    /* Model the documented retained-object fate of this HP error. */
    if (ret == 0)
    {
        ret = errors.remove_device;
        if (ret == 0)
        {
            device_live = FALSE;
        }
    }

    return ret;
}

/**
 * \brief           Delete a device-free bus or return a retained-handle error.
 * \param[in]           bus: Live bus handle under SDK ownership.
 * \return          Native SDK status for the scripted operation.
 */
esp_err_t i2c_del_master_bus(i2c_master_bus_handle_t bus)
{
    esp_err_t ret = 0;

    /* A live device must be removed first. */
    ++calls.delete_bus;
    if ((bus != &fake_bus) || (bus_live == FALSE) || (device_live == TRUE))
    {
        CHECK(FALSE);
        ret = ESP_ERR_INVALID_STATE;
    }

    /* Retain the handle on an injected pre-release error. */
    if (ret == 0)
    {
        ret = errors.delete_bus;
        if (ret == 0)
        {
            bus_live = FALSE;
        }
    }

    return ret;
}

/**
 * \brief           Perform one synchronous SDK combined transaction.
 * \param[in]           device: Live device acquired from the fixture.
 * \param[in]           tx: Transmit buffer containing one register pointer.
 * \param[in]           tx_size: SDK ABI transmit count.
 * \param[out]           rx: Port-owned receive buffer.
 * \param[in]           rx_size: SDK ABI requested receive count.
 * \param[in]           timeout_ms: Exact SDK ABI timeout argument.
 * \return          Scripted SDK result.
 */
esp_err_t i2c_master_transmit_receive(i2c_master_dev_handle_t device, const uint8_t* tx, size_t tx_size, uint8_t* rx,
                                      size_t rx_size, int timeout_ms)
{
    esp_err_t ret = 0;

    /* Reject invalid handles or parameters before touching storage. */
    ++calls.transfer;
    if ((device != &fake_device) || (device_live == FALSE) || (bus_live == FALSE) || (tx == NULL) || (rx == NULL) ||
        (tx_size != ONE) || (rx_size != expected_length))
    {
        CHECK(FALSE);
        ret = ESP_ERR_INVALID_ARG;
    }

    /* Check the write is only a pointer byte, and contaminate scratch on all results. */
    if (ret == 0)
    {
        CHECK(*tx == REG_STATUS);
        CHECK(timeout_ms == WAIT_MS);
        CHECK(rx != destination);
        (void)memset(rx, REPLY, rx_size);
        now_us += elapsed_us;
        ret = errors.transfer;
    }

    return ret;
}

/**
 * \brief           Read the signed SDK clock.
 * \return          Current simulated SDK microsecond time.
 */
int64_t esp_timer_get_time(void)
{
    /* Count real SDK clock reads without sharing sample state with the port. */
    ++calls.timer;

    return now_us;
}

/**
 * \brief           Run fault scenarios with the real port and SDK adapter.
 * \return          Zero when every assertion succeeds.
 */
int32_t main(void)
{
    int32_t ret = 0;

    /* Test observable SDK boundary failures, cleanup fates and transfer evidence. */
    prv_test_bus_creation();
    prv_test_partial_creation();
    prv_test_explicit_close();
    prv_test_transactions();

    /* Report the independent sensor-port-sdk outcomes. */
    (void)printf("sensor-port-sdk: %" PRIu32 " checks, %" PRIu32 " failures\n", checks, failures);
    ret = (failures == ZERO) ? ZERO : TEST_FAILURE;

    return ret;
}

