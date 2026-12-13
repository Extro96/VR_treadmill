/* SPDX-License-Identifier: MIT */

/**
 * \file            calibration_main.c
 * \brief           Serial-only RAM calibration capture for classic ESP32.
 */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include "calibration_main.h"
#include <inttypes.h>
#include <stddef.h>
#include <stdio.h>

#include "calibration_core.h"
#include "driver/i2c_master.h"
#include "driver/uart.h"
#include "esp_idf_version.h"
#include "esp_heap_caps.h"
#include "esp_rom_sys.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "provenance.h"
#include "sdkconfig.h"

/******************************************************************************/
/*                              PRIVATE DEFINES                               */
/******************************************************************************/

/* ---------------------------- TRANSPORT DEFINES --------------------------- */
#define CAL_UART UART_NUM_0             /* UART shared with native SDK console. */
#define CAL_BAUD INT32_C(115200)        /* Serial control baud rate. */
#define CAL_UART_RX_BYTES INT32_C(1024) /* SDK-owned bounded RX ring size. */
#define CAL_UART_TX_BYTES INT32_C(0)    /* Synchronous TX; no SDK TX ring. */
#define CAL_NO_QUEUE INT32_C(0)         /* No application UART event queue. */
#define CAL_IRQ_FLAGS INT32_C(0)        /* Default SDK interrupt allocation. */
#define CAL_WAIT_TICKS UINT32_C(100)    /* One-second control/flush bound. */
#define CAL_JSON_BYTES UINT32_C(2048)   /* Fixed maximum output line bytes. */
#define CAL_LF UINT8_C(10)              /* Complete command terminator. */
#define CAL_WRITE_ERROR INT32_C(-1)     /* UART or formatting failure. */
#define CAL_SCHEMA_FIELD "\"schema\":2" /* Schema field shared by every protocol response. */

/* ------------------------------ SENSOR DEFINES --------------------------- */
#define CAL_SDA GPIO_NUM_21               /* Fixed classic ESP32 SDA pin. */
#define CAL_SCL GPIO_NUM_22               /* Fixed classic ESP32 SCL pin. */
#define CAL_I2C_PORT I2C_NUM_0            /* Exclusive calibration bus. */
#define CAL_BUS_HZ UINT32_C(100000)       /* Reference bus frequency. */
#define CAL_FILTER UINT8_C(7)             /* Reference glitch filter cycles. */
#define CAL_ADDRESS UINT16_C(0x36)        /* AS5600 seven-bit address. */
#define CAL_STATUS_REGISTER UINT8_C(0x0B) /* STATUS followed by RAW high/low. */
#define CAL_TRANSFER_BYTES UINT32_C(3)    /* Combined read byte count. */
#define CAL_TIMEOUT_MS INT32_C(100)       /* Native SDK transaction timeout. */
#define CAL_STATUS_INDEX UINT32_C(0)      /* STATUS register byte position. */
#define CAL_HIGH_INDEX UINT32_C(1)        /* RAW high register byte position. */
#define CAL_LOW_INDEX UINT32_C(2)         /* RAW low register byte position. */
#define CAL_HIGH_MASK UINT8_C(0x0F)       /* AS5600 angle high nibble mask. */
#define CAL_BYTE_SHIFT UINT32_C(8)        /* Register byte significance. */

/* ---------------------------- PLATFORM DEFINES --------------------------- */
#define CAL_CPU_MHZ UINT32_C(160)                             /* Required CPU frequency. */
#define CAL_TICK_HZ UINT32_C(100)                             /* Required scheduler frequency. */
#define CAL_TICK_US UINT32_C(10000)                           /* Microseconds per scheduler tick. */
#define CAL_MAIN_CORE INT32_C(0)                              /* Required SDK main task core. */
#define CAL_MAIN_PRIORITY UINT32_C(1)                         /* Required SDK main task priority. */
#define CAL_MAIN_STACK UINT32_C(3584)                         /* SDK-owned main stack bytes. */
#define CAL_APP_LIMIT UINT32_C(69632)                         /* Protocol-two own writable ceiling: 68 KiB. */
#define CAL_RECORD_BYTES UINT32_C(32)                         /* Fixed naturally aligned observation size. */
#define CAL_HEAP_CAPS (MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) /* Common resource-observation capability mask. */
#define CAL_IDF_MAJOR UINT32_C(6)                             /* Required SDK major. */
#define CAL_IDF_MINOR UINT32_C(1)                             /* Required SDK minor. */
#define CAL_IDF_PATCH UINT32_C(1)                             /* Required SDK patch. */

_Static_assert(CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ == CAL_CPU_MHZ, "CPU profile mismatch");
_Static_assert(configTICK_RATE_HZ == CAL_TICK_HZ, "Tick profile mismatch");
_Static_assert(CONFIG_ESP_MAIN_TASK_AFFINITY == CAL_MAIN_CORE, "Main core mismatch");
_Static_assert(CONFIG_ESP_MAIN_TASK_STACK_SIZE == CAL_MAIN_STACK, "Main stack mismatch");
_Static_assert(ESP_IDF_VERSION_MAJOR == CAL_IDF_MAJOR, "SDK major mismatch");
_Static_assert(ESP_IDF_VERSION_MINOR == CAL_IDF_MINOR, "SDK minor mismatch");
_Static_assert(ESP_IDF_VERSION_PATCH == CAL_IDF_PATCH, "SDK patch mismatch");
#if defined(CONFIG_ESP_WIFI_ENABLED) /* This bench must not enable Wi-Fi. */
#error "Wi-Fi must be disabled for calibration"
#endif /* defined(CONFIG_ESP_WIFI_ENABLED) */

/******************************************************************************/
/*                                PRIVATE TYPES                               */
/******************************************************************************/

/** \brief One naturally aligned in-memory SDK transaction observation. */
typedef struct
{
    uint64_t scheduled_us; /*!< Selected absolute-grid slot. */
    uint64_t start_us;     /*!< Timestamp immediately before the SDK call. */
    uint64_t end_us;       /*!< Timestamp immediately after the SDK call. */
    int32_t native_error;  /*!< Unmodified native SDK error code. */
    uint16_t raw;          /*!< Valid only for ESP_OK. */
    uint8_t status;        /*!< Valid only for ESP_OK. */
} cal_record_t;

_Static_assert(sizeof(cal_record_t) == CAL_RECORD_BYTES, "Observation record size changed");

/** \brief All application-owned writable runtime storage. */
typedef struct
{
    cal_command_t command;              /*!< Retained immutable run metadata. */
    cal_command_t pending;              /*!< Validated pending command. */
    i2c_master_bus_handle_t bus;        /*!< SDK-owned I2C bus handle. */
    i2c_master_dev_handle_t sensor;     /*!< SDK-owned I2C device handle. */
    cal_record_t records[CAL_CAPACITY]; /*!< Fixed retained run. */
    uint32_t skipped;                   /*!< Skipped grid slots. */
    uint32_t line_length;               /*!< Current bounded command length. */
    uint8_t line[CAL_LINE_BYTES];       /*!< Input command storage. */
    uint8_t output[CAL_JSON_BYTES];     /*!< Reused JSON export storage. */
    bool retained;                      /*!< A completed run exists. */
    bool discard;                       /*!< Overlong line being drained. */
} cal_context_t;

_Static_assert(sizeof(cal_context_t) <= CAL_APP_LIMIT, "Application static memory exceeds 68 KiB");

/******************************************************************************/
/*                              PRIVATE VARIABLES                             */
/******************************************************************************/

/** \brief Single owner: SDK main task; no ISR accesses application state. */
static cal_context_t context = {
    .command = {.run_id = CAL_EMPTY, .period_ms = CAL_EMPTY, .count = CAL_EMPTY, .at_rest = FALSE, .export_run = FALSE},
    .pending = {.run_id = CAL_EMPTY, .period_ms = CAL_EMPTY, .count = CAL_EMPTY, .at_rest = FALSE, .export_run = FALSE},
    .bus = NULL,
    .sensor = NULL,
    .records = {{.scheduled_us = CAL_EMPTY,
                 .start_us = CAL_EMPTY,
                 .end_us = CAL_EMPTY,
                 .native_error = ESP_OK,
                 .raw = CAL_EMPTY,
                 .status = CAL_EMPTY}},
    .skipped = CAL_EMPTY,
    .line_length = CAL_EMPTY,
    .line = {CAL_EMPTY},
    .output = {CAL_EMPTY},
    .retained = FALSE,
    .discard = FALSE,
};

/******************************************************************************/
/*                        PRIVATE FUNCTION DEFINITIONS                        */
/******************************************************************************/

/**
 * \brief Send one already formatted line and flush UART before proceeding.
 * \param[in] length: Native snprintf result, checked before conversion.
 * \return `0` on success, explicit error otherwise.
 */
static int32_t prv_send(int32_t length)
{
    int32_t ret = 0;
    int32_t written = CAL_WRITE_ERROR;

    /* Reject formatting failures and truncation without emitting partial JSON. */
    if ((length <= (int32_t)CAL_EMPTY) || ((uint32_t)length >= CAL_JSON_BYTES))
    {
        ret = CAL_WRITE_ERROR;
    }
    /* Write synchronously using the installed SDK UART driver. */
    if (ret == 0)
    {
        written = uart_write_bytes(CAL_UART, context.output, (uint32_t)length);
        if (written != length)
        {
            ret = CAL_WRITE_ERROR;
        }
    }
    /* Bound physical UART completion before any next action. */
    if (ret == 0)
    {
        ret = uart_wait_tx_done(CAL_UART, CAL_WAIT_TICKS);
    }
    return ret;
}

/**
 * \brief Observe internal eight-bit heap and caller stack outside timed acquisition.
 * \param[in] phase: Fixed `before` or `after` phase string for the current RUN.
 * \return `0` on success, explicit transport error otherwise.
 */
static int32_t prv_memory(const void* phase)
{
    uint32_t free_bytes = CAL_EMPTY;
    uint32_t minimum_bytes = CAL_EMPTY;
    uint32_t largest_bytes = CAL_EMPTY;
    uint32_t stack_bytes = CAL_EMPTY;
    int32_t ret = 0;

    /* Read sequential SDK metrics with the same heap mask and byte-based stack ABI. */
    free_bytes = (uint32_t)heap_caps_get_free_size(CAL_HEAP_CAPS);
    minimum_bytes = (uint32_t)heap_caps_get_minimum_free_size(CAL_HEAP_CAPS);
    largest_bytes = (uint32_t)heap_caps_get_largest_free_block(CAL_HEAP_CAPS);
    stack_bytes = (uint32_t)uxTaskGetStackHighWaterMark(NULL);

    /* Reuse the fixed output buffer for bounded nonprotocol diagnostic JSON. */
    if (ret == 0)
    {
        ret = prv_send(snprintf(
            (char*)context.output, sizeof(context.output),
            "CALMEM {\"run_id\":%" PRIu32 ",\"phase\":\"%s\",\"free_bytes\":%" PRIu32 ",\"minimum_bytes\":%" PRIu32
            ",\"largest_bytes\":%" PRIu32 ",\"main_stack_high_water_bytes\":%" PRIu32 ",\"units\":\"bytes\","
            "\"heap_caps\":\"MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT\"}\n",
            context.command.run_id, (const char*)phase, free_bytes, minimum_bytes, largest_bytes, stack_bytes));
    }
    return ret;
}

/**
 * \brief Emit the retained run metadata, also used before first acquisition.
 * \return `0` on success, explicit transport error otherwise.
 */
static int32_t prv_begin(void)
{
    int32_t ret = 0;

    /* Format only fixed metadata and validated bounded integer fields. */
    ret = prv_send(snprintf((char*)context.output, sizeof(context.output),
                            "CAL {" CAL_SCHEMA_FIELD ",\"type\":\"begin\",\"run_id\":%" PRIu32 ",\"period_ms\":%" PRIu32
                            ",\"count\":%" PRIu32 ",\"at_rest\":%s,\"capacity\":%" PRIu32 ","
                            "\"schedule\":\"absolute_grid_no_catchup\",\"wifi\":false,\"sdk_"
                            "version\":\"%s\","
                            "\"cpu_mhz\":160,\"tick_hz\":100,\"core\":0,\"priority\":1,\"bus_hz\":"
                            "100000,"
                            "\"timeout_ms\":100,\"internal_pullup\":true,\"source_sha256\":\"%s\","
                            "\"sdkconfig_sha256\":\"%s\"}\n",
                            context.command.run_id, context.command.period_ms, context.command.count,
                            (context.command.at_rest == TRUE) ? "true" : "false", CAL_CAPACITY, esp_get_idf_version(),
                            SOURCE_SHA256, SDKCONFIG_SHA256));
    return ret;
}

/**
 * \brief Wait for a future absolute timestamp without accumulating tick
 * rounding.
 * \param[in] scheduled_us: Next unconsumed slot on the absolute grid.
 */
static void prv_wait(uint64_t scheduled_us)
{
    uint64_t now_us = (uint64_t)esp_timer_get_time();
    uint64_t remaining = CAL_EMPTY;

    /* Sleep whole ticks then busy-wait at most one tick with interrupts enabled.
     */
    while (now_us < scheduled_us)
    {
        remaining = scheduled_us - now_us;
        if (remaining >= CAL_TICK_US)
        {
            vTaskDelay((uint32_t)(remaining / CAL_TICK_US));
        }
        else
        {
            esp_rom_delay_us((uint32_t)remaining);
        }
        now_us = (uint64_t)esp_timer_get_time();
    }
}

/**
 * \brief Capture a validated finite run without application UART output.
 * \return `0` on completion, explicit error if skipped-slot storage overflows.
 */
static int32_t prv_capture(void)
{
    cal_record_t* record = NULL;
    uint64_t next_us = (uint64_t)esp_timer_get_time();
    uint32_t period_us = context.command.period_ms * CAL_US_PER_MS;
    uint32_t index = CAL_EMPTY;
    uint32_t skipped = CAL_EMPTY;
    int32_t ret = 0;
    uint8_t bytes[CAL_TRANSFER_BYTES] = {CAL_EMPTY};
    uint8_t reg = CAL_STATUS_REGISTER;

    /* Start the grid only after the begin record was physically flushed. */
    next_us += period_us;
    context.skipped = CAL_EMPTY;
    context.retained = FALSE;
    for (index = CAL_EMPTY; (ret == 0) && (index < context.command.count); ++index)
    {
        /* Select only the latest due slot after waking, never issue catch-up reads.
         */
        prv_wait(next_us);
        record = &context.records[index];
        record->scheduled_us = cal_due_slot(next_us, (uint64_t)esp_timer_get_time(), period_us, &skipped);
        if (index > CAL_EMPTY)
        {
            if ((skipped == UINT32_MAX) || (context.skipped > (UINT32_MAX - skipped)))
            {
                ret = CAL_WRITE_ERROR;
            }
            else
            {
                context.skipped += skipped;
            }
        }

        /* Timestamp the complete combined SDK call including native SDK logging. */
        if (ret == 0)
        {
            record->start_us = (uint64_t)esp_timer_get_time();
            record->native_error =
                i2c_master_transmit_receive(context.sensor, &reg, sizeof(reg), bytes, sizeof(bytes), CAL_TIMEOUT_MS);
            record->end_us = (uint64_t)esp_timer_get_time();
            record->raw = CAL_EMPTY;
            record->status = CAL_EMPTY;
            if (record->native_error == ESP_OK)
            {
                record->status = bytes[CAL_STATUS_INDEX];
                record->raw = (uint16_t)(((uint16_t)(bytes[CAL_HIGH_INDEX] & CAL_HIGH_MASK) << CAL_BYTE_SHIFT) |
                                         bytes[CAL_LOW_INDEX]);
            }
            next_us = record->scheduled_us + period_us;
        }
    }
    /* Publish retained data only after every requested observation completes. */
    if (ret == 0)
    {
        context.retained = TRUE;
    }
    return ret;
}

/**
 * \brief Export retained samples and the end marker with no I2C transaction.
 * \return `0` on success, explicit error otherwise.
 */
static int32_t prv_export(void)
{
    const cal_record_t* record = NULL;
    uint32_t index = CAL_EMPTY;
    int32_t ret = 0;
    int32_t length = CAL_WRITE_ERROR;

    /* Serialize every immutable record, keeping SDK failures distinct from
     * duration. */
    for (index = CAL_EMPTY; (ret == 0) && (index < context.command.count); ++index)
    {
        record = &context.records[index];
        if (record->native_error == ESP_OK)
        {
            length = snprintf((char*)context.output, sizeof(context.output),
                              "CAL {" CAL_SCHEMA_FIELD ",\"type\":\"sample\",\"run_id\":%" PRIu32 ",\"index\":%" PRIu32
                              ",\"scheduled_us\":\"%" PRIu64 "\",\"start_us\":\"%" PRIu64 "\",\"end_us\":\"%" PRIu64
                              "\",\"native_error\":%" PRId32 ",\"raw\":%" PRIu16 ",\"status\":%" PRIu8 "}\n",
                              context.command.run_id, index, record->scheduled_us, record->start_us, record->end_us,
                              record->native_error, record->raw, record->status);
        }
        else
        {
            length = snprintf((char*)context.output, sizeof(context.output),
                              "CAL {" CAL_SCHEMA_FIELD ",\"type\":\"sample\",\"run_id\":%" PRIu32 ",\"index\":%" PRIu32
                              ",\"scheduled_us\":\"%" PRIu64 "\",\"start_us\":\"%" PRIu64 "\",\"end_us\":\"%" PRIu64
                              "\",\"native_error\":%" PRId32 ",\"raw\":null,\"status\":null}\n",
                              context.command.run_id, index, record->scheduled_us, record->start_us, record->end_us,
                              record->native_error);
        }
        ret = prv_send(length);
    }

    /* Discard commands received while busy before publishing readiness via end.
     */
    if (ret == 0)
    {
        ret = uart_flush_input(CAL_UART);
    }

    /* Report complete storage without hiding skipped schedule slots. */
    if (ret == 0)
    {
        ret =
            prv_send(snprintf((char*)context.output, sizeof(context.output),
                              "CAL {" CAL_SCHEMA_FIELD ",\"type\":\"end\",\"run_id\":%" PRIu32 ",\"requested\":%" PRIu32
                              ",\"retained\":%" PRIu32 ",\"lost\":0,\"truncated\":false,\"complete\":true,\"skipped_"
                              "slots\":%" PRIu32 "}\n",
                              context.command.run_id, context.command.count, context.command.count, context.skipped));
    }
    return ret;
}

/**
 * \brief Handle a complete bounded command, preserving the old run on parse
 * errors.
 * \return `0` on success, explicit transport failure otherwise.
 */
static int32_t prv_command(void)
{
    int32_t ret = 0;

    /* Reject complete malformed lines before modifying retained metadata. */
    if (cal_parse(context.line, context.line_length, &context.pending) != ESP_OK)
    {
        ret = prv_send(snprintf((char*)context.output, sizeof(context.output),
                                "CAL "
                                "{" CAL_SCHEMA_FIELD ",\"type\":\"error\",\"code\":"
                                "\"invalid_command\"}\n"));
    }
    else if (context.pending.export_run == TRUE)
    {
        if (context.retained == FALSE)
        {
            ret = prv_send(snprintf((char*)context.output, sizeof(context.output),
                                    "CAL {" CAL_SCHEMA_FIELD ",\"type\":\"error\",\"code\":\"no_run\"}\n"));
        }
        else
        {
            ret = prv_begin();
            if (ret == 0)
            {
                ret = prv_export();
            }
        }
    }
    else
    {
        context.command = context.pending;
        ret = prv_memory("before");
        /* Flush metadata only after the untimed resource observation succeeds. */
        if (ret == 0)
        {
            ret = prv_begin();
        }
        if (ret == 0)
        {
            ret = prv_capture();
            /* Observe resources after the last stored SDK end timestamp, before export. */
            if (ret == 0)
            {
                ret = prv_memory("after");
            }
            if (ret == 0)
            {
                ret = prv_export();
            }
        }
    }
    return ret;
}

/**
 * \brief Configure exclusive serial and I2C SDK resources once at startup.
 * \return `0` on success, native SDK error otherwise.
 */
static int32_t prv_init(void)
{
    uart_config_t uart = {
        .baud_rate = CAL_BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .rx_flow_ctrl_thresh = CAL_EMPTY,
        .source_clk = UART_SCLK_DEFAULT,
        .flags =
            {
                .allow_pd = FALSE,
            },
    };
    i2c_master_bus_config_t bus = {
        .i2c_port = CAL_I2C_PORT,
        .sda_io_num = CAL_SDA,
        .scl_io_num = CAL_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = CAL_FILTER,
        .intr_priority = CAL_EMPTY,
        .trans_queue_depth = CAL_EMPTY,
        .flags =
            {
                .enable_internal_pullup = TRUE,
                .allow_pd = FALSE,
            },
    };
    i2c_device_config_t device = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = CAL_ADDRESS,
        .scl_speed_hz = CAL_BUS_HZ,
        .scl_wait_us = CAL_EMPTY,
        .flags =
            {
                .disable_ack_check = FALSE,
            },
    };
    int32_t ret = 0;

    /* Configure the existing UART0 console pins with a bounded SDK RX driver. */
    ret = uart_param_config(CAL_UART, &uart);
    /* Install no application task and no TX buffer or event queue. */
    if (ret == 0)
    {
        ret = uart_driver_install(CAL_UART, CAL_UART_RX_BYTES, CAL_UART_TX_BYTES, CAL_NO_QUEUE, NULL, CAL_IRQ_FLAGS);
    }
    /* Create the exclusive I2C bus through the inventoried SDK allocator. */
    if (ret == 0)
    {
        ret = i2c_new_master_bus(&bus, &context.bus);
    }
    /* Bind the fixed AS5600 address without any configuration writes. */
    if (ret == 0)
    {
        ret = i2c_master_bus_add_device(context.bus, &device, &context.sensor);
    }
    return ret;
}

/******************************************************************************/
/*                        PUBLIC FUNCTION DEFINITIONS                         */
/******************************************************************************/

/** \brief SDK main entry; own all application state in one task for its
 * lifetime. */
void app_main(void)
{
    int32_t ret = 0;
    int32_t received = CAL_WRITE_ERROR;
    uint8_t byte = CAL_EMPTY;

    /* Check actual SDK task properties before claiming a usable bench. */
    ret = prv_init();
    if ((ret == 0) && ((uxTaskPriorityGet(NULL) != CAL_MAIN_PRIORITY) || (xPortGetCoreID() != CAL_MAIN_CORE)))
    {
        ret = CAL_WRITE_ERROR;
    }
    /* Announce readiness only after complete initialization. */
    if (ret == 0)
    {
        ret = prv_send(
            snprintf((char*)context.output, sizeof(context.output), "CAL {" CAL_SCHEMA_FIELD ",\"type\":\"ready\"}\n"));
    }
    /* Serve commands indefinitely with a finite blocking receive each iteration.
     */
    while (ret == 0)
    {
        received = uart_read_bytes(CAL_UART, &byte, sizeof(byte), CAL_WAIT_TICKS);
        if (received < (int32_t)CAL_EMPTY)
        {
            ret = CAL_WRITE_ERROR;
        }
        else if (received == (int32_t)CAL_ONE)
        {
            if (byte == CAL_LF)
            {
                if (context.discard == TRUE)
                {
                    ret = prv_send(snprintf((char*)context.output, sizeof(context.output),
                                            "CAL "
                                            "{" CAL_SCHEMA_FIELD ",\"type\":\"error\",\"code\":"
                                            "\"line_too_long\"}\n"));
                }
                else
                {
                    ret = prv_command();
                }
                context.line_length = CAL_EMPTY;
                context.discard = FALSE;
            }
            else if (context.discard == FALSE)
            {
                if (context.line_length < (CAL_LINE_BYTES - CAL_ONE))
                {
                    context.line[context.line_length] = byte;
                    ++context.line_length;
                }
                else
                {
                    context.discard = TRUE;
                }
            }
        }
    }
    /* A transport/init failure is terminal: no incomplete run claims completion.
     */
    if (uart_is_driver_installed(CAL_UART) == TRUE)
    {
        (void)prv_send(snprintf((char*)context.output, sizeof(context.output),
                                "CAL {" CAL_SCHEMA_FIELD ",\"type\":\"error\",\"code\":\"terminal_sdk\"}\n"));
    }
}

