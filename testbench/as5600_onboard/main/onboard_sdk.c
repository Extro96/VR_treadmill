/* SPDX-License-Identifier: MIT */
/**
 * \file            onboard_sdk.c
 * \brief           Classic ESP32 SDK-main acquisition and independent static service task.
 */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include "onboard_sdk.h"
#include <stddef.h>
#include "onboard.h"
#include "onboard_capture.h"
#include "onboard_network.h"
#include "onboard_tcp_trace.h"
#include "driver/i2c_master.h"
#include "esp_random.h"
#include "driver/uart.h"
#include "esp_heap_caps.h"
#include "esp_idf_version.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "provenance.h"
#include "sdkconfig.h"

/******************************************************************************/
/*                              PRIVATE DEFINES                               */
/******************************************************************************/

/* ------------------------------- PORT DEFINES ----------------------------- */
#define SDK_UART UART_NUM_0          /* Shared native-console UART. */
#define SDK_BAUD INT32_C(115200)     /* Diagnostic baud rate. */
#define SDK_RX_BYTES INT32_C(1024)   /* SDK UART RX ring, unused by application. */
#define SDK_NO_BUFFER INT32_C(0)     /* No TX ring or UART queue. */
#define SDK_IRQ_FLAGS INT32_C(0)     /* Default SDK interrupt allocation. */
#define SDK_SDA GPIO_NUM_21          /* Proven SDA pin. */
#define SDK_SCL GPIO_NUM_22          /* Proven SCL pin. */
#define SDK_I2C I2C_NUM_0            /* Exclusive application-owned bus handle. */
#define SDK_BUS_HZ UINT32_C(100000)  /* Proven bus clock. */
#define SDK_FILTER UINT8_C(7)        /* Proven glitch filter. */
#define SDK_ADDRESS UINT16_C(0x36)   /* Fixed AS5600 address. */
#define SDK_STATUS_REG UINT8_C(0x0B) /* STATUS and next two RAW bytes. */
#define SDK_READ_BYTES UINT32_C(3)   /* One combined transaction width. */
#define SDK_TIMEOUT_MS INT32_C(100)  /* Native SDK requested wait, not a wall-time guarantee. */
#define SDK_STATUS_INDEX UINT32_C(0) /* STATUS position. */
#define SDK_HIGH_INDEX UINT32_C(1)   /* RAW high position. */
#define SDK_LOW_INDEX UINT32_C(2)    /* RAW low position. */
#define SDK_HIGH_MASK UINT8_C(0x0F)  /* Raw high nibble. */
#define SDK_BYTE_SHIFT UINT32_C(8)   /* Raw byte significance. */

/* ------------------------------ RESOURCE DEFINES -------------------------- */
#define SDK_CPU_MHZ UINT32_C(160)                             /* Accepted CPU clock. */
#define SDK_TICK_HZ UINT32_C(100)                             /* Accepted scheduler tick. */
#define SDK_TICK_US UINT32_C(10000)                           /* Microseconds per accepted tick. */
#define SDK_MAIN_CORE INT32_C(0)                              /* SDK main acquisition core. */
#define SDK_MAIN_PRIORITY UINT32_C(1)                         /* SDK main acquisition priority. */
#define SDK_MAIN_STACK UINT32_C(3584)                         /* SDK-owned main stack. */
#define SDK_SERVICE_CORE INT32_C(1)                           /* Independent service core. */
#define SDK_SERVICE_PRIORITY UINT32_C(1)                      /* Service priority. */
#define SDK_SERVICE_STACK UINT32_C(4096)                      /* Static service stack bytes. */
#define SDK_SOCKET_COUNT UINT32_C(8)                          /* Network profile SDK socket ceiling. */
#define SDK_STACK_ITEM_BYTES UINT32_C(1)                      /* ESP-IDF stack element is one byte. */
#define SDK_APP_LIMIT UINT32_C(20480)                         /* Own complete writable static ceiling. */
#define SDK_SESSION_WORD_BITS UINT32_C(32)                    /* Shift separating the two session identifier words. */
#define SDK_HASH_TEXT_BYTES UINT32_C(65)                      /* SHA256 text including NUL. */
#define SDK_IDF_MAJOR UINT32_C(6)                             /* Fixed SDK major version. */
#define SDK_IDF_MINOR UINT32_C(1)                             /* Fixed SDK minor version. */
#define SDK_IDF_PATCH UINT32_C(1)                             /* Fixed SDK patch version. */
#define SDK_HEAP_CAPS (MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) /* Common resource capability mask. */

_Static_assert(CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ == SDK_CPU_MHZ, "CPU profile mismatch");
_Static_assert(configTICK_RATE_HZ == SDK_TICK_HZ, "Tick profile mismatch");
_Static_assert(CONFIG_ESP_MAIN_TASK_AFFINITY == SDK_MAIN_CORE, "Main core mismatch");
_Static_assert(CONFIG_ESP_MAIN_TASK_STACK_SIZE == SDK_MAIN_STACK, "SDK main stack mismatch");
_Static_assert(sizeof(StackType_t) == SDK_STACK_ITEM_BYTES, "SDK stack unit mismatch");
_Static_assert(sizeof(SOURCE_SHA256) == SDK_HASH_TEXT_BYTES, "Source identity unavailable");
_Static_assert(sizeof(SDKCONFIG_SHA256) == SDK_HASH_TEXT_BYTES, "Config identity unavailable");
_Static_assert(ESP_IDF_VERSION_MAJOR == SDK_IDF_MAJOR, "SDK major mismatch");
_Static_assert(ESP_IDF_VERSION_MINOR == SDK_IDF_MINOR, "SDK minor mismatch");
_Static_assert(ESP_IDF_VERSION_PATCH == SDK_IDF_PATCH, "SDK patch mismatch");
#if !defined(CONFIG_ESP_WIFI_ENABLED) /* Network profile requires the standard SDK station. */
#error "Wi-Fi profile must be enabled"
#endif /* !defined(CONFIG_ESP_WIFI_ENABLED) */
_Static_assert(CONFIG_LWIP_MAX_SOCKETS == SDK_SOCKET_COUNT, "Network socket profile mismatch");

/******************************************************************************/
/*                                PRIVATE TYPES                               */
/******************************************************************************/

/** \brief All application-owned writable state, including service stack and TCB. */
typedef struct
{
    onboard_owner_t owner;                        /*!< Acquisition-only mutable estimator. */
    onboard_input_t input;                        /*!< Acquisition-only completed SDK-call proof. */
    onboard_value_t publication;                  /*!< Acquisition-only complete value. */
    onboard_store_t store;                        /*!< Only shared mutable value, guarded by its CAS word. */
    onboard_service_t service;                    /*!< Service-only immutable body and frame progress. */
    onboard_value_t cached;                       /*!< Service-only unprojected last coherent copy. */
    onboard_metrics_t metrics;                    /*!< Service-only measured SDK resources and costs. */
    StaticTask_t service_tcb;                     /*!< Static SDK service task control object. */
    StackType_t service_stack[SDK_SERVICE_STACK]; /*!< Entire application-owned task stack. */
    i2c_master_bus_handle_t bus;                  /*!< SDK-owned bus resources. */
    i2c_master_dev_handle_t sensor;               /*!< SDK-owned fixed device resources. */
    TaskHandle_t main_task;                       /*!< Immutable handle for service-side SDK stack observation. */
    bool uart_owned;                              /*!< UART installation succeeded in this project. */
    bool bus_owned;                               /*!< Bus creation succeeded in this project. */
    bool sensor_owned;                            /*!< Device creation succeeded in this project. */
} sdk_context_t;

_Static_assert(sizeof(sdk_context_t) + ONBOARD_CAPTURE_STATIC_BYTES + ONBOARD_NET_OWN_LIMIT +
                       ONBOARD_TCP_TRACE_STATIC_LIMIT <=
                   SDK_APP_LIMIT,
               "Complete own static memory exceeds 20 KiB");

/******************************************************************************/
/*                              PRIVATE VARIABLES                             */
/******************************************************************************/

/** \brief Statically retained single-owner subcontexts and synchronized complete-value store. */
static sdk_context_t context = {
    .owner =
        {
            .rotation =
                {
                    .config = NULL,
                },
        },
    .input =
        {
            .scheduled_us = ONBOARD_ZERO,
        },
    .publication =
        {
            .rotation =
                {
                    .phase = BENCH_PHASE_INVALID,
                },
        },
    .store =
        {
            .word = ONBOARD_ZERO,
            .value =
                {
                    .rotation =
                        {
                            .phase = BENCH_PHASE_INVALID,
                        },
                },
        },
    .service =
        {
            .frame =
                {
                    .sequence = ONBOARD_ZERO,
                },
        },
    .cached =
        {
            .rotation =
                {
                    .phase = BENCH_PHASE_INVALID,
                },
        },
    .metrics =
        {
            .free_bytes = ONBOARD_ZERO,
        },
    .service_tcb = {ONBOARD_ZERO},
    .service_stack = {ONBOARD_ZERO},
    .bus = NULL,
    .sensor = NULL,
    .main_task = NULL,
    .uart_owned = FALSE,
    .bus_owned = FALSE,
    .sensor_owned = FALSE,
};

/******************************************************************************/
/*                        PRIVATE FUNCTION DEFINITIONS                        */
/******************************************************************************/

/**
 * \brief Saturate a measured SDK elapsed interval to the diagnostic integer width.
 * \param[in] start_us: Monotonic interval start.
 * \param[in] end_us: Monotonic interval end.
 * \return Duration or `UINT32_MAX` on reversal or representational exhaustion.
 */
static uint32_t prv_elapsed(uint64_t start_us, uint64_t end_us)
{
    uint64_t elapsed = (end_us >= start_us) ? (end_us - start_us) : UINT64_MAX;
    uint32_t duration = (elapsed <= UINT32_MAX) ? (uint32_t)elapsed : UINT32_MAX;

    return duration;
}

/**
 * \brief Submit one SDF1 frame once, without waiting or attempting FIFO refill.
 * \param[in] bytes: Immutable frame bytes.
 * \param[in] length: At most the existing sixty-four-byte frame bound.
 * \return Native accepted byte count, including partial/error results.
 */
static int32_t prv_write(const void* bytes, uint32_t length)
{
    uint64_t start_us = (uint64_t)esp_timer_get_time();
    int32_t written = (int32_t)ONBOARD_ZERO;

    /* The SDK call is observed, never assumed to have a proven execution bound. */
    written = uart_tx_chars(SDK_UART, (const char*)bytes, length);
    context.metrics.tx_previous_us = prv_elapsed(start_us, (uint64_t)esp_timer_get_time());
    return written;
}

/**
 * \brief Run independent reader projection and the only application UART writer.
 * \param[in] parameter: Unused SDK task argument.
 */
static void prv_service(void* parameter)
{
    uint64_t before_us = ONBOARD_ZERO;
    uint64_t now_us = ONBOARD_ZERO;
    uint32_t elapsed_us = ONBOARD_ZERO;
    int32_t copied = (int32_t)ONBOARD_ZERO;
    bool report_due = FALSE;

    /* Network lifecycle belongs exclusively to this service task. */
    (void)parameter;
    (void)onboard_network_start();
    for (;;)
    {
        /* Attempt a coherent copy once; BUSY preserves the original cached timestamp. */
        before_us = (uint64_t)esp_timer_get_time();
        copied = onboard_copy(&context.store, &context.cached);
        now_us = (uint64_t)esp_timer_get_time();
        context.metrics.copy_cost_us = prv_elapsed(before_us, now_us);
        if (copied == BENCH_ERROR_BUSY)
        {
            context.metrics.busy = onboard_count_add(context.metrics.busy, ONBOARD_ONE);
        }
        report_due = (now_us >= context.service.next_report_us) ? TRUE : FALSE;
        if (report_due == TRUE)
        {
            /* SDK-only sequential observations stay entirely outside acquisition. */
            onboard_network_metrics(&context.metrics);
            context.metrics.free_bytes = (uint32_t)heap_caps_get_free_size(SDK_HEAP_CAPS);
            context.metrics.minimum_bytes = (uint32_t)heap_caps_get_minimum_free_size(SDK_HEAP_CAPS);
            context.metrics.largest_bytes = (uint32_t)heap_caps_get_largest_free_block(SDK_HEAP_CAPS);
            context.metrics.main_stack_bytes = (uint32_t)uxTaskGetStackHighWaterMark(context.main_task);
            context.metrics.service_stack_bytes = (uint32_t)uxTaskGetStackHighWaterMark(NULL);
        }
        /* Independent current time expires cached values even while I2C is blocked. */
        before_us = (uint64_t)esp_timer_get_time();
        (void)onboard_service_tick(&context.service, before_us, &context.cached, &context.metrics, prv_write);
        if (report_due == TRUE)
        {
            elapsed_us = prv_elapsed(before_us, (uint64_t)esp_timer_get_time());
            context.metrics.encode_previous_us = (elapsed_us >= context.metrics.tx_previous_us)
                                                     ? (elapsed_us - context.metrics.tx_previous_us)
                                                     : ONBOARD_ZERO;
        }
        /* Process only bounded network lifecycle and HTTP expiry work on core one. */
        onboard_network_tick();
        /* A single activation emits at most one frame; no catch-up FIFO work exists. */
        vTaskDelay(ONBOARD_ONE);
    }
}

/**
 * \brief Wait on an absolute grid while yielding complete scheduler ticks.
 * \param[in] scheduled_us: Next unconsumed slot.
 */
static void prv_wait(uint64_t scheduled_us)
{
    uint64_t now_us = (uint64_t)esp_timer_get_time();
    uint64_t remaining = ONBOARD_ZERO;

    /* Busy delay is less than one tick and does not mask interrupts. */
    while (now_us < scheduled_us)
    {
        remaining = scheduled_us - now_us;
        if (remaining >= SDK_TICK_US)
        {
            vTaskDelay((uint32_t)(remaining / SDK_TICK_US));
        }
        else
        {
            esp_rom_delay_us((uint32_t)remaining);
        }
        now_us = (uint64_t)esp_timer_get_time();
    }
}

/**
 * \brief Create only the inventoried standard SDK UART/I2C resources.
 * \return `0` on success, native SDK or core initialization error otherwise.
 */
static int32_t prv_init(void)
{
    uart_config_t uart = {
        .baud_rate = SDK_BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .rx_flow_ctrl_thresh = ONBOARD_ZERO,
        .source_clk = UART_SCLK_DEFAULT,
        .flags =
            {
                .allow_pd = FALSE,
            },
    };
    i2c_master_bus_config_t bus = {
        .i2c_port = SDK_I2C,
        .sda_io_num = SDK_SDA,
        .scl_io_num = SDK_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = SDK_FILTER,
        .intr_priority = ONBOARD_ZERO,
        .trans_queue_depth = ONBOARD_ZERO,
        .flags =
            {
                .enable_internal_pullup = TRUE,
                .allow_pd = FALSE,
            },
    };
    i2c_device_config_t device = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = SDK_ADDRESS,
        .scl_speed_hz = SDK_BUS_HZ,
        .scl_wait_us = ONBOARD_ZERO,
        .flags =
            {
                .disable_ack_check = FALSE,
            },
    };
    int32_t ret = 0;

    /* Bind the immutable core profile before starting the service task. */
    ret = onboard_init(&context.owner);
    /* Configure the existing UART0 console pins at the fixed baud rate. */
    if (ret == 0)
    {
        ret = uart_param_config(SDK_UART, &uart);
    }
    /* Install no application TX ring or event queue. */
    if (ret == 0)
    {
        ret = uart_driver_install(SDK_UART, SDK_RX_BYTES, SDK_NO_BUFFER, SDK_NO_BUFFER, NULL, SDK_IRQ_FLAGS);
        context.uart_owned = (ret == 0) ? TRUE : FALSE;
    }
    /* Create the exclusive bus using permitted internal SDK allocation. */
    if (ret == 0)
    {
        ret = i2c_new_master_bus(&bus, &context.bus);
        context.bus_owned = (ret == 0) ? TRUE : FALSE;
    }
    /* Add the fixed device without writing any configuration register. */
    if (ret == 0)
    {
        ret = i2c_master_bus_add_device(context.bus, &device, &context.sensor);
        context.sensor_owned = (ret == 0) ? TRUE : FALSE;
    }
    return ret;
}

/** \brief Release only successfully created startup objects once, before service exists. */
static void prv_cleanup_startup(void)
{
    int32_t status = (int32_t)ONBOARD_ZERO;

    /* A failed child removal quarantines its bus and handle until reset. */
    if (context.sensor_owned == TRUE)
    {
        status = i2c_master_bus_rm_device(context.sensor);
        if (status == (int32_t)ONBOARD_ZERO)
        {
            context.sensor_owned = FALSE;
            context.sensor = NULL;
        }
    }
    /* Remove a successfully owned bus only after its child is certainly absent. */
    if ((context.bus_owned == TRUE) && (context.sensor_owned == FALSE))
    {
        status = i2c_del_master_bus(context.bus);
        if (status == (int32_t)ONBOARD_ZERO)
        {
            context.bus_owned = FALSE;
            context.bus = NULL;
        }
    }
    /* Never delete preexisting SDK UART drivers or retry ambiguous cleanup. */
    if (context.uart_owned == TRUE)
    {
        status = uart_driver_delete(SDK_UART);
        if (status == (int32_t)ONBOARD_ZERO)
        {
            context.uart_owned = FALSE;
        }
    }
}

/******************************************************************************/
/*                        PUBLIC FUNCTION DEFINITIONS                         */
/******************************************************************************/

/**
 * \brief Copy once and project with a clock sampled strictly after the copy.
 * \param[out] value: Caller-owned immutable snapshot; unchanged on BUSY.
 * \return `0` on success, argument or BUSY otherwise.
 */
int32_t onboard_sdk_snapshot(onboard_value_t* value)
{
    int32_t ret = 0;

    /* The existing store performs one CAS without waiting or exposing context. */
    ret = onboard_copy(&context.store, value);
    /* Freshness uses an independent clock taken after the successful copy. */
    if (ret == 0)
    {
        onboard_project(value, (uint64_t)esp_timer_get_time());
    }
    return ret;
}

/** \brief Own acquisition in SDK main and start exactly one static service task. */
void app_main(void)
{
    TaskHandle_t service_task = NULL;
    uint64_t next_us = ONBOARD_ZERO;
    uint64_t core_start_us = ONBOARD_ZERO;
    uint64_t completed_us = ONBOARD_ZERO;
    uint32_t skipped = ONBOARD_ZERO;
    int32_t ret = 0;
    int32_t published = (int32_t)ONBOARD_ZERO;
    uint8_t reg = SDK_STATUS_REG;
    uint8_t bytes[SDK_READ_BYTES] = {ONBOARD_ZERO};

    /* Establish all ownership and native resources before concurrency starts. */
    ret = prv_init();
    if ((ret == 0) && ((uxTaskPriorityGet(NULL) != SDK_MAIN_PRIORITY) || (xPortGetCoreID() != SDK_MAIN_CORE)))
    {
        ret = BENCH_ERROR_STATE;
    }
    /* Establish the export session before either task can publish or read captures. */
    if (ret == 0)
    {
        onboard_capture_init(((uint64_t)esp_random() << SDK_SESSION_WORD_BITS) | (uint64_t)esp_random() |
                             (uint64_t)ONBOARD_ONE);
    }
    /* Preserve SDK main ownership and use static storage for the only own task. */
    if (ret == 0)
    {
        context.main_task = xTaskGetCurrentTaskHandle();
        service_task =
            xTaskCreateStaticPinnedToCore(prv_service, "onboard_service", SDK_SERVICE_STACK, NULL, SDK_SERVICE_PRIORITY,
                                          context.service_stack, &context.service_tcb, SDK_SERVICE_CORE);
        if (service_task == NULL)
        {
            ret = BENCH_ERROR_STATE;
        }
        next_us = (uint64_t)esp_timer_get_time() + ONBOARD_PERIOD_US;
    }
    /* Every loop performs only one combined read and never catches up in a burst. */
    while (ret == 0)
    {
        prv_wait(next_us);
        context.input.scheduled_us = onboard_due(next_us, (uint64_t)esp_timer_get_time(), &skipped);
        context.input.skipped = skipped;
        context.input.start_us = (uint64_t)esp_timer_get_time();
        context.input.native_error =
            i2c_master_transmit_receive(context.sensor, &reg, sizeof(reg), bytes, sizeof(bytes), SDK_TIMEOUT_MS);
        context.input.end_us = (uint64_t)esp_timer_get_time();
        context.input.raw = ONBOARD_ZERO;
        context.input.status = ONBOARD_ZERO;
        if (context.input.native_error == (int32_t)ONBOARD_ZERO)
        {
            context.input.raw = (uint16_t)(((uint16_t)(bytes[SDK_HIGH_INDEX] & SDK_HIGH_MASK) << SDK_BYTE_SHIFT) |
                                           bytes[SDK_LOW_INDEX]);
            context.input.status = bytes[SDK_STATUS_INDEX];
        }
        /* Calculation and publication preserve complete independent native proof. */
        core_start_us = (uint64_t)esp_timer_get_time();
        ret = onboard_step(&context.owner, &context.input, &context.publication);
        completed_us = (uint64_t)esp_timer_get_time();
        context.publication.core_us = prv_elapsed(core_start_us, completed_us);
        if (ret == 0)
        {
            /* Record each attempted transaction before the optional display publication. */
            onboard_capture_record(&context.input, context.publication.admission_error);
            context.publication.cycle_us = prv_elapsed(context.input.start_us, (uint64_t)esp_timer_get_time());
            published = onboard_publish(&context.store, &context.publication);
            if (published == BENCH_ERROR_BUSY)
            {
                context.owner.counts.publish_drops = onboard_count_add(context.owner.counts.publish_drops, ONBOARD_ONE);
            }
        }
        next_us = context.input.scheduled_us + ONBOARD_PERIOD_US;
    }
    /* A terminal setup/core failure produces no false application measurements. */
    if (service_task == NULL)
    {
        prv_cleanup_startup();
    }
    /* Preserve the SDK-main handle and quarantine runtime resources for the live service. */
    while (service_task != NULL)
    {
        vTaskDelay(SDK_TICK_HZ);
    }
}

