/**
 * \file            bench_runtime.c
 * \brief           ESP32 static tasks and bounded one-shot owner coordination.
 */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include "bench_app.h"

#include <stddef.h>
#include <unistd.h>

#include "bench_console.h"
#include "esp_heap_caps.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#if defined(CONFIG_BENCH_NETWORK) /* Network lifecycle belongs to the existing service task. */
#include "bench_network_sdk.h"
#endif /* defined(CONFIG_BENCH_NETWORK) */

#if defined(CONFIG_BENCH_HUB) /* Hub lifecycle also belongs to the existing service task. */
#include "hub_app.h"
#endif /* defined(CONFIG_BENCH_HUB) */

#if defined(CONFIG_BENCH_SIMULATED) /* Build only the selected sensor backend. */
#include "sensor_port_simulated.h"
#else /* Real bench profile. */
#include "sensor_port_espidf.h"
#endif /* defined(CONFIG_BENCH_SIMULATED) */

/******************************************************************************/
/*                              PRIVATE DEFINES                               */
/******************************************************************************/

/* ------------------------------ TASK DEFINES ------------------------------ */

#define RUNTIME_STACK_BYTES UINT32_C(4096)        /* Statically reserved ESP-IDF bytes per application task. */
#define RUNTIME_STACK_ITEM_BYTES UINT32_C(1)      /* StackType_t size on the selected ESP32 SDK. */
#define RUNTIME_TCB_LIMIT UINT32_C(512)           /* Maximum static FreeRTOS control block size. */
#define RUNTIME_ACQUISITION_CORE INT32_C(1)       /* Pin I2C ownership and acquisition to ESP32 core one. */
#define RUNTIME_SERVICE_CORE INT32_C(0)           /* Pin console service to ESP32 core zero. */
#define RUNTIME_ACQUISITION_PRIORITY UINT32_C(10) /* Acquisition task priority. */
#define RUNTIME_SERVICE_PRIORITY UINT32_C(5)      /* Service task priority. */
#define RUNTIME_TICK_HZ UINT32_C(1000)            /* Tick frequency of the approved profiles. */
#define RUNTIME_US_PER_TICK UINT32_C(1000)        /* Microseconds per tick at the approved frequency. */
#define RUNTIME_WAIT_TICKS UINT32_C(10)           /* Polling bound in owner and service loops. */
#define RUNTIME_ACK_TICKS UINT32_C(250)           /* Bounded control wait per owner command. */
#define RUNTIME_EMPTY UINT32_C(0)                 /* No command, lifecycle phase or acknowledgement yet. */
#define RUNTIME_STEP UINT32_C(1)                  /* Tick rounding and acknowledgement poll delay. */

#if defined(CONFIG_BENCH_REAL)            /* Real sensor preparation at the scheduler tick. */
#define RUNTIME_PREPARE_TICKS UINT32_C(1) /* Ticks to wait before admitting a due sensor read. */
#endif                                    /* defined(CONFIG_BENCH_REAL) */

/* --------------------------- COORDINATION DEFINES ------------------------- */

#define RUNTIME_OPEN UINT32_C(1)     /* Ask the acquisition owner to open its sensor. */
#define RUNTIME_START UINT32_C(2)    /* Arm acquisition or release the service. */
#define RUNTIME_STOP UINT32_C(4)     /* Stop admission and park the recipient after cleanup. */
#define RUNTIME_READY UINT32_C(1)    /* Controller completed initialization. */
#define RUNTIME_ACTIVE UINT32_C(2)   /* Controller released both owners. */
#define RUNTIME_RESERVED UINT32_C(3) /* Once reserved, storage cannot be given to another session. */

/* ----------------------------- PROFILE DEFINES ---------------------------- */

#define RUNTIME_WINDOW UINT32_C(8)                 /* Number of deltas required for a qualified velocity. */
#define RUNTIME_ACCEL_INTERVAL_US UINT32_C(100000) /* Minimum velocity center separation. */
#define RUNTIME_SPEED_LIMIT UINT32_C(3600000)      /* Initial software-domain speed limit in mdeg/s. */
#define RUNTIME_STOP_THRESHOLD UINT32_C(3000)      /* Stop threshold in mdeg/s. */
#define RUNTIME_RESUME_THRESHOLD UINT32_C(6000)    /* Resume threshold in mdeg/s. */
#define RUNTIME_PHASE_ENTER UINT32_C(60000)        /* Phase entry threshold in mdeg/s squared. */
#define RUNTIME_PHASE_EXIT UINT32_C(30000)         /* Phase exit threshold in mdeg/s squared. */
#define RUNTIME_STOP_HOLD_US UINT32_C(200000)      /* Stop qualification duration. */
#define RUNTIME_PHASE_HOLD_US UINT32_C(100000)     /* Motion phase qualification duration. */
#define RUNTIME_SPEED_SIGN INT32_C(1)              /* Positive mounting polarity in the approved profile. */
#define RUNTIME_DELTA_SLACK UINT16_C(0)            /* Initial D-12 quantized bound slack. */
#define RUNTIME_SESSION_SHIFT UINT32_C(32)         /* Width of one entropy word in the session token. */
#define RUNTIME_CONSOLE_FD INT32_C(1)              /* Standard output bound to the UART0 VFS by startup. */
#define RUNTIME_CONSOLE_BAUD UINT32_C(115200)      /* Baud rate of the configured SDF1 transport. */

#if defined(CONFIG_BENCH_SIMULATED)          /* Demonstration values in the simulated AS5600 register set. */
#define RUNTIME_GAIN ((uint8_t)128)          /* Nominal simulated automatic gain. */
#define RUNTIME_MAGNITUDE_HIGH ((uint8_t)3)  /* High byte of the simulated magnitude. */
#define RUNTIME_MAGNITUDE_LOW ((uint8_t)114) /* Low byte of the simulated magnitude. */
#endif                                       /* defined(CONFIG_BENCH_SIMULATED) */

_Static_assert(sizeof(StackType_t) == RUNTIME_STACK_ITEM_BYTES, "The profile requires byte-sized stack elements");
_Static_assert(sizeof(StaticTask_t) <= RUNTIME_TCB_LIMIT, "The ESP32 TCB exceeds the accepted reserve");
_Static_assert(configTICK_RATE_HZ == RUNTIME_TICK_HZ, "The profile requires a 1 kHz FreeRTOS tick");
_Static_assert(configNUMBER_OF_CORES > RUNTIME_ACQUISITION_CORE, "The profile requires dual-core ESP32");
_Static_assert(CONFIG_ESP_CONSOLE_UART_BAUDRATE == RUNTIME_CONSOLE_BAUD,
               "The console profile requires UART0 at 115200");

/******************************************************************************/
/*                               PRIVATE TYPES                                */
/******************************************************************************/

/**
 * \brief           Session coordination, with separate single-writer acknowledgements.
 */
typedef struct bench_runtime
{
    bench_app_t* app;                    /*!< Bound by the serialized controller before creating the tasks. */
    TaskHandle_t acquisition_task;       /*!< Static acquisition task, never deleted or reused. */
    TaskHandle_t service_task;           /*!< Static service task, never deleted or reused. */
    uint32_t controller_state;           /*!< One-shot state accessed only by control callers. */
    int32_t open_error;                  /*!< Owner result published by its open acknowledgement. */
    int32_t start_error;                 /*!< Owner result published by its start acknowledgement. */
    int32_t close_error;                 /*!< Owner result published by its shutdown acknowledgement. */
    bench_atomic_word_t acquisition_ack; /*!< Completion bits written by the acquisition task. */
    bench_atomic_word_t service_ack;     /*!< Completion bits written by the service task. */
    bench_atomic_word_t stop_requested;  /*!< Shared one-way shutdown admission flag. */
} bench_runtime_t;

/******************************************************************************/
/*                             PRIVATE VARIABLES                              */
/******************************************************************************/

/** \brief Irreversibly reserved application context for this boot. */
static bench_app_t target_app = {.state = BENCH_STATE_INITIAL};
/** \brief Service-owned buffers and private snapshot. */
static bench_console_t target_console = {.next_report_us = RUNTIME_EMPTY};
/** \brief Shared task-lifecycle bookkeeping. */
static bench_runtime_t runtime = {.controller_state = RUNTIME_EMPTY};
/** \brief Static task object reserved for acquisition. */
static StaticTask_t acquisition_control = {.pxDummy1 = NULL};
/** \brief Static task object reserved for console service. */
static StaticTask_t service_control = {.pxDummy1 = NULL};
/** \brief Static acquisition stack with required ESP32 alignment. */
_Alignas(portBYTE_ALIGNMENT) static StackType_t acquisition_stack[RUNTIME_STACK_BYTES] = {RUNTIME_EMPTY};
/** \brief Static service stack with required ESP32 alignment. */
_Alignas(portBYTE_ALIGNMENT) static StackType_t service_stack[RUNTIME_STACK_BYTES] = {RUNTIME_EMPTY};

#if defined(CONFIG_BENCH_SIMULATED) /* Prepare demonstration registers without creating a physical bus. */
/** \brief Simulated sensor registers used by this profile. */
static sensor_port_simulated_t sensor_backend = {
    .registers =
        {
            [SENSOR_SIM_REG_STATUS] = ANGLE_SENSOR_MD_MASK,
            [SENSOR_SIM_REG_GAIN] = RUNTIME_GAIN,
            [SENSOR_SIM_REG_MAGNITUDE] = RUNTIME_MAGNITUDE_HIGH,
            [SENSOR_SIM_REG_MAGNITUDE + RUNTIME_STEP] = RUNTIME_MAGNITUDE_LOW,
        },
    .automatic_angle = TRUE,
};
#else  /* Real profile retains the ESP32 HP bus and AS5600 device handles. */
/** \brief ESP32 GPIO21/GPIO22 adapter owned by acquisition for this session. */
static sensor_port_espidf_t sensor_backend = {.bus = NULL};
#endif /* defined(CONFIG_BENCH_SIMULATED) */

/** \brief D-10 initial bench profile, with D-12 estimator conventions. */
static const bench_config_t target_profile = {
    .bus_clock_hz = SENSOR_PORT_CLOCK_HZ,
    .sda_pin = SENSOR_PORT_SDA_PIN,
    .scl_pin = SENSOR_PORT_SCL_PIN,
    .sample_period_us = BENCH_SAMPLE_PERIOD_US,
    .sample_max_interval_us = BENCH_SAMPLE_MAX_INTERVAL_US,
    .bus_timeout_us = SENSOR_PORT_TIMEOUT_US,
    .diagnostic_period_us = BENCH_DIAGNOSTIC_PERIOD_US,
    .diagnostic_max_age_us = BENCH_DIAGNOSTIC_MAX_AGE_US,
    .speed_window_length = RUNTIME_WINDOW,
    .acceleration_interval_us = RUNTIME_ACCEL_INTERVAL_US,
    .acceleration_max_age_us = BENCH_DIAGNOSTIC_MAX_AGE_US,
    .max_speed_mdeg_per_second = RUNTIME_SPEED_LIMIT,
    .stop_threshold_mdeg_per_second = RUNTIME_STOP_THRESHOLD,
    .resume_threshold_mdeg_per_second = RUNTIME_RESUME_THRESHOLD,
    .phase_enter_threshold = RUNTIME_PHASE_ENTER,
    .phase_exit_threshold = RUNTIME_PHASE_EXIT,
    .stop_hold_us = RUNTIME_STOP_HOLD_US,
    .phase_hold_us = RUNTIME_PHASE_HOLD_US,
    .speed_sign = RUNTIME_SPEED_SIGN,
    .delta_slack_counts = RUNTIME_DELTA_SLACK,
};

/******************************************************************************/
/*                        PRIVATE FUNCTION DEFINITIONS                        */
/******************************************************************************/

#if defined(CONFIG_BENCH_REAL) /* Real reads share one owner-task preparation operation. */
/**
 * \brief           Yield to the next tick before admitting a real sensor read.
 * \param[in]       context: Address of the static stop admission word.
 * \return          `TRUE` while the owner may proceed, otherwise `FALSE`.
 */
static bool prv_prepare_sensor_read(const void* context)
{
    const bench_atomic_word_t* stop_requested = (const bench_atomic_word_t*)context;
    bool admitted = FALSE;

    /* Keep the wait outside the timed I2C operation and honor stop across the yield. */
    if (atomic_load_explicit(stop_requested, memory_order_acquire) == RUNTIME_EMPTY)
    {
        vTaskDelay((TickType_t)RUNTIME_PREPARE_TICKS);
        admitted = (atomic_load_explicit(stop_requested, memory_order_acquire) == RUNTIME_EMPTY);
    }

    return admitted;
}
#endif /* defined(CONFIG_BENCH_REAL) */

/**
 * \brief           Read the ESP32 monotonic clock independently of sensor port state.
 * \param[in]       context: Unused callback context.
 * \return          Signed microseconds since boot.
 */
static int64_t prv_clock(const void* context)
{
    int64_t now_us = esp_timer_get_time();

    /* This shared reader never consults the acquisition adapter. */
    (void)context;

    return now_us;
}

/**
 * \brief           Send one complete fragment through the SDK standard output device.
 * \param[in]       bytes: Complete SDF1 fragment.
 * \param[in]       length: At most BENCH_SENSOR_FRAME_BYTES bytes.
 * \return          Bytes accepted or a negative device error.
 */
static int32_t prv_write_console(const void* bytes, uint32_t length)
{
    int32_t written = (int32_t)write(RUNTIME_CONSOLE_FD, bytes, length);

    return written;
}

/**
 * \brief           Read service diagnostics from the pinned FreeRTOS and heap APIs.
 * \param[out]      metrics: Caller-owned service metrics.
 */
static void prv_metrics(bench_console_metrics_t* metrics)
{
    uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;

    /* ESP-IDF reports the untouched stack in bytes. The task handles stay reserved. */
    metrics->acquisition_stack_free = (uint32_t)uxTaskGetStackHighWaterMark(runtime.acquisition_task);
    metrics->service_stack_free = (uint32_t)uxTaskGetStackHighWaterMark(runtime.service_task);

    /* These calls inspect SDK heap state without allocating application data. */
    metrics->heap_free = (uint32_t)heap_caps_get_free_size(caps);
    metrics->heap_min = (uint32_t)heap_caps_get_minimum_free_size(caps);
    metrics->heap_largest = (uint32_t)heap_caps_get_largest_free_block(caps);
}

/**
 * \brief           Get one task command within a fixed wait.
 * \param[in]       ticks: Maximum number of SDK ticks to wait.
 * \return          Current command or zero when the wait expires.
 */
static uint32_t prv_wait_command(TickType_t ticks)
{
    uint32_t command = RUNTIME_EMPTY;

    /* Accept a single overwritten command, with shutdown taking precedence in the controller. */
    if (xTaskNotifyWait(RUNTIME_EMPTY, UINT32_MAX, &command, ticks) != pdTRUE)
    {
        command = RUNTIME_EMPTY;
    }

    return command;
}

/**
 * \brief           Acknowledge completed owner work with a release store.
 * \param[in,out]   word: Single-writer acknowledgement bits.
 * \param[in]       command: Completed command bit.
 */
static void prv_acknowledge(bench_atomic_word_t* word, uint32_t command)
{
    uint32_t previous = atomic_load_explicit(word, memory_order_relaxed);

    /* Preserve earlier acknowledgements while publishing the completed result. */
    atomic_store_explicit(word, previous | command, memory_order_release);
}

/**
 * \brief           Wait for an owner acknowledgement without ever releasing its storage.
 * \param[in]       word: Owner acknowledgement bits.
 * \param[in]       command: Required completion bit.
 * \return          Zero on acknowledgement, otherwise a coordination timeout.
 */
static int32_t prv_wait_ack(const bench_atomic_word_t* word, uint32_t command)
{
    TickType_t started = xTaskGetTickCount();
    uint32_t elapsed = RUNTIME_EMPTY;
    int32_t ret = 0;

    /* Subtract in the FreeRTOS tick width to handle tick counter wrap. */
    for (elapsed = RUNTIME_EMPTY; ((atomic_load_explicit(word, memory_order_acquire) & command) == RUNTIME_EMPTY) &&
                                  (elapsed < RUNTIME_ACK_TICKS);
         elapsed = (uint32_t)(xTaskGetTickCount() - started))
    {
        vTaskDelay((TickType_t)RUNTIME_STEP);
    }

    /* An incomplete command never authorizes remote close or a repeated constructor. */
    if ((atomic_load_explicit(word, memory_order_acquire) & command) == RUNTIME_EMPTY)
    {
        ret = BENCH_ERROR_TIMEOUT;
    }

    return ret;
}

/**
 * \brief           Notify one task and await the matching completion bit.
 * \param[in]       task: Static task handle.
 * \param[in]       word: Recipient acknowledgement bits.
 * \param[in]       command: One phase of the startup or shutdown protocol.
 * \return          Zero on acknowledgement, otherwise a coordination error.
 */
static int32_t prv_exchange(TaskHandle_t task, const bench_atomic_word_t* word, uint32_t command)
{
    int32_t ret = 0;

    /* Only successfully created static owners may receive commands. */
    if ((task == NULL) || (xTaskNotify(task, command, eSetValueWithOverwrite) != pdPASS))
    {
        ret = BENCH_ERROR_STATE;
    }

    /* Wait outside both owner loops, with no shared-view or port lock held. */
    if (ret == 0)
    {
        ret = prv_wait_ack(word, command);
    }

    return ret;
}

/**
 * \brief           Run a period or wait for its absolute due time.
 * \param[in,out]   app: Application owned by the running acquisition task.
 * \param[in,out]   delay: Maximum interruptible wait before the next decision.
 * \return          Zero for scheduled work or an early wake, otherwise a clock error.
 */
static int32_t prv_acquisition_iteration(bench_app_t* app, TickType_t* delay)
{
    int64_t now_us = prv_clock(NULL);
    uint64_t step_us = (now_us >= RUNTIME_EMPTY) ? (uint64_t)now_us : UINT64_MAX;
    uint64_t remaining_us = RUNTIME_EMPTY;
    int32_t ret = 0;
    bool admitted = TRUE;

#if defined(CONFIG_BENCH_REAL) /* Prepare only due RAW reads on the physical profile. */
    /* Include the yield in grid admission before choosing the most recent due slot. */
    if ((step_us != UINT64_MAX) && (step_us >= app->last_clock_us) && (step_us >= app->next_sample_us))
    {
        admitted = prv_prepare_sensor_read(&runtime.stop_requested);
        now_us = prv_clock(NULL);
        step_us = ((now_us >= RUNTIME_EMPTY) && ((uint64_t)now_us >= step_us)) ? (uint64_t)now_us : UINT64_MAX;
    }
#endif /* defined(CONFIG_BENCH_REAL) */

    /* Let F04 reject an unusable clock or select the slot using the post-wait time. */
    if ((admitted == TRUE) && (atomic_load_explicit(&runtime.stop_requested, memory_order_acquire) == RUNTIME_EMPTY))
    {
        ret = bench_acquisition_step(app, step_us);
    }

    /* Sleep at most one nominal period, with a new clock read after every wake. */
    if (ret == 0)
    {
        now_us = prv_clock(NULL);
        remaining_us = (now_us >= RUNTIME_EMPTY) && ((uint64_t)now_us < app->next_sample_us)
                           ? (app->next_sample_us - (uint64_t)now_us)
                           : RUNTIME_EMPTY;
        if (remaining_us > BENCH_SAMPLE_PERIOD_US)
        {
            remaining_us = BENCH_SAMPLE_PERIOD_US;
        }
        *delay = (TickType_t)((remaining_us + RUNTIME_US_PER_TICK - RUNTIME_STEP) / RUNTIME_US_PER_TICK);
    }

    return ret;
}

/**
 * \brief           Own the port constructor, cycle and destructor on ESP32 core one.
 * \param[in]       context: Statically reserved application storage.
 */
static void prv_acquisition_task(void* context)
{
    bench_app_t* app = (bench_app_t*)context;
    TickType_t delay = RUNTIME_WAIT_TICKS;
    int64_t now_us = RUNTIME_EMPTY;
    uint32_t command = RUNTIME_EMPTY;
    int32_t fatal_error = (int32_t)RUNTIME_EMPTY;
    bool active = FALSE;

    /* Remain command-responsive between bounded work iterations. */
    for (command = prv_wait_command(delay); (command != RUNTIME_STOP) && (app != NULL);
         command = prv_wait_command(delay))
    {
        /* Open on this task, even when SDK creation has a partial-failure path. */
        if ((command == RUNTIME_OPEN) &&
            (atomic_load_explicit(&runtime.stop_requested, memory_order_acquire) == RUNTIME_EMPTY))
        {
#if defined(CONFIG_BENCH_SIMULATED) /* Bind only the selected backend to the shared port contract. */
            runtime.open_error = sensor_port_simulated_bind(&app->port, &sensor_backend, prv_clock, NULL);
#else  /* Bind the physical GPIO21/GPIO22 ESP32 adapter. */
            runtime.open_error = sensor_port_espidf_bind(&app->port, &sensor_backend);
#endif /* defined(CONFIG_BENCH_SIMULATED) */
            if (runtime.open_error == (int32_t)RUNTIME_EMPTY)
            {
#if defined(CONFIG_BENCH_REAL) /* Bind owner preparation independently of the direct SDK operations. */
                app->prepare_sensor_read = prv_prepare_sensor_read;
                app->prepare_sensor_context = &runtime.stop_requested;
#endif /* defined(CONFIG_BENCH_REAL) */
                /* Open and run the initial diagnostic on this owner. */
                runtime.open_error = bench_app_open(app);
            }
            prv_acknowledge(&runtime.acquisition_ack, RUNTIME_OPEN);
        }

        /* Arm only on request and acknowledge before activating the first periodic slot. */
        if ((command == RUNTIME_START) &&
            (atomic_load_explicit(&runtime.stop_requested, memory_order_acquire) == RUNTIME_EMPTY))
        {
            now_us = prv_clock(NULL);
            runtime.start_error = (now_us >= RUNTIME_EMPTY) ? bench_app_arm(app, (uint64_t)now_us) : BENCH_ERROR_TIMING;
            active = (runtime.start_error == (int32_t)RUNTIME_EMPTY);
            prv_acknowledge(&runtime.acquisition_ack, RUNTIME_START);
        }

        /* Shutdown admission closes before stop may have reached both owners. */
        delay = RUNTIME_WAIT_TICKS;
        if ((active == TRUE) && (atomic_load_explicit(&runtime.stop_requested, memory_order_acquire) == RUNTIME_EMPTY))
        {
            fatal_error = prv_acquisition_iteration(app, &delay);
            if (fatal_error != (int32_t)RUNTIME_EMPTY)
            {
                atomic_store_explicit(&app->copy_admission, RUNTIME_EMPTY, memory_order_release);
                atomic_store_explicit(&runtime.stop_requested, RUNTIME_STOP, memory_order_release);
                break;
            }
        }
    }

    /* Only this task can close the port, after its last synchronous transfer returns. */
    if (app != NULL)
    {
        runtime.close_error = bench_app_close(app);
        if ((runtime.close_error == (int32_t)RUNTIME_EMPTY) && (fatal_error != (int32_t)RUNTIME_EMPTY))
        {
            runtime.close_error = fatal_error;
        }
    }
    prv_acknowledge(&runtime.acquisition_ack, RUNTIME_STOP);

    /* Park permanently, preserving the TCB and acquired-handle evidence until reboot. */
    for (;;)
    {
        vTaskSuspend(NULL);
    }
}

/**
 * \brief           Own the private console copy and issue service heartbeats on core zero.
 * \param[in]       context: Statically reserved application storage.
 */
static void prv_service_task(void* context)
{
    bench_app_t* app = (bench_app_t*)context;
    int64_t now_us = RUNTIME_EMPTY;
    uint32_t command = RUNTIME_EMPTY;
    bool active = FALSE;

    /* Wait for explicit release, then make bounded progress between waits. */
    for (command = prv_wait_command(RUNTIME_WAIT_TICKS);
         (command != RUNTIME_STOP) && (app != NULL) &&
         (atomic_load_explicit(&runtime.stop_requested, memory_order_acquire) == RUNTIME_EMPTY);
         command = prv_wait_command(RUNTIME_WAIT_TICKS))
    {
        /* Acquisition has acknowledged start before the controller releases the service. */
        if (command == RUNTIME_START)
        {
            active = TRUE;
            prv_acknowledge(&runtime.service_ack, RUNTIME_START);
#if defined(CONFIG_BENCH_NETWORK) /* Network startup failure leaves acquisition running. */
            now_us = prv_clock(NULL);
            if (now_us >= RUNTIME_EMPTY)
            {
#if defined(CONFIG_BENCH_SIMULATED) /* The published source is explicit in the simulated profile. */
                (void)bench_network_sdk_start(app, (uint64_t)now_us, TRUE);
#else  /* The physical sensor backend is selected independently from network availability. */
                (void)bench_network_sdk_start(app, (uint64_t)now_us, FALSE);
#endif /* defined(CONFIG_BENCH_SIMULATED) */
            }
#endif /* defined(CONFIG_BENCH_NETWORK) */
#if defined(CONFIG_BENCH_HUB) /* Hub startup failure leaves acquisition running. */
            (void)hub_app_start();
#endif /* defined(CONFIG_BENCH_HUB) */
        }

        /* A console failure drops its record without failing acquisition. */
        if (active == TRUE)
        {
            now_us = prv_clock(NULL);
            if (now_us >= RUNTIME_EMPTY)
            {
                bench_app_service_heartbeat(app, (uint64_t)now_us);
#if defined(CONFIG_BENCH_HUB) /* UD01, TC01, LED and button before the console, which can block on the UART. */
                hub_app_step(app, (uint64_t)now_us);
#endif /* defined(CONFIG_BENCH_HUB) */
#if !defined(CONFIG_BENCH_HUB) || defined(CONFIG_BENCH_HUB_CONSOLE_REPORT) /* Hub: silent unless debugging. */
                (void)bench_console_report(app, (uint64_t)now_us);
#endif /* !defined(CONFIG_BENCH_HUB) || defined(CONFIG_BENCH_HUB_CONSOLE_REPORT) */
#if defined(CONFIG_BENCH_NETWORK) /* Consume bounded network work without touching acquisition-owned state. */
                bench_network_sdk_step((uint64_t)now_us);
#endif /* defined(CONFIG_BENCH_NETWORK) */
            }
        }
    }

#if defined(CONFIG_BENCH_NETWORK) /* Only this task can stop the SDK server and station resources. */
    bench_network_sdk_stop();
#endif /* defined(CONFIG_BENCH_NETWORK) */

    /* Acknowledge after returning from any VFS call and dropping the private pending record. */
    if (app != NULL)
    {
        bench_sensor_frame_abandon(&app->console->emission);
    }
    prv_acknowledge(&runtime.service_ack, RUNTIME_STOP);

    /* Storage remains reserved, including on a coordination timeout. */
    for (;;)
    {
        vTaskSuspend(NULL);
    }
}

/**
 * \brief           Close admission and request task-owned cleanup after any startup outcome.
 * \param[in,out]   app: Bound application, accessed by the serialized controller.
 * \return          Zero on orderly stop or the earliest shutdown failure.
 */
static int32_t prv_shutdown(bench_app_t* app)
{
    int32_t close_result = (int32_t)RUNTIME_EMPTY;
    int32_t ret = 0;

    /* Stop admitting new copies and cycles before waiting for either owner. */
    atomic_store_explicit(&app->copy_admission, RUNTIME_EMPTY, memory_order_release);
    atomic_store_explicit(&runtime.stop_requested, RUNTIME_STOP, memory_order_release);
    runtime.controller_state = RUNTIME_RESERVED;

    /* Give the service a first chance to drain or abandon its private record. */
    if (runtime.service_task != NULL)
    {
        ret = prv_exchange(runtime.service_task, &runtime.service_ack, RUNTIME_STOP);
    }

    /* Even a wedged SDK console cannot own the bus or authorize remote destruction. */
    if (runtime.acquisition_task != NULL)
    {
        close_result = prv_exchange(runtime.acquisition_task, &runtime.acquisition_ack, RUNTIME_STOP);
        if (close_result == (int32_t)RUNTIME_EMPTY)
        {
            close_result = runtime.close_error;
        }

        /* Preserve the first lifecycle error while still asking the bus owner to clean up. */
        if (ret == 0)
        {
            ret = close_result;
        }
    }

    return ret;
}

/******************************************************************************/
/*                        PUBLIC FUNCTION DEFINITIONS                         */
/******************************************************************************/

/**
 * \brief           Prepare static storage and ask the acquisition owner to open the sensor.
 * \param[in,out]   app: Virgin application storage reserved for this boot.
 * \param[in]       config: Immutable validated bench profile.
 * \return          Zero for usable structure, otherwise startup or coordination error.
 */
int32_t bench_init(bench_app_t* app, const bench_config_t* config)
{
    uint64_t boot_id = RUNTIME_EMPTY;
    uint32_t session_high = RUNTIME_EMPTY;
    uint32_t session_low = RUNTIME_EMPTY;
    int32_t ret = 0;

    /* Validate the requested lifetime and arguments before creating any resources. */
    if ((app == NULL) || (config == NULL))
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* The target has one reserved set of static tasks per boot. */
    if ((ret == 0) && (runtime.app != NULL))
    {
        ret = BENCH_ERROR_STATE;
    }

    /* Make the initial configuration check pure. */
    if (ret == 0)
    {
        ret = bench_validate_config(config);
    }

    /* Draw the best-effort token before starting either task. No radio entropy is assumed. */
    if (ret == 0)
    {
        session_high = esp_random();
        session_low = esp_random();
        boot_id = ((uint64_t)session_high << RUNTIME_SESSION_SHIFT) | (uint64_t)session_low;
        ret = bench_app_prepare(app, config, boot_id, prv_clock, NULL);
    }

    /* Reserve the session and check the actual target copy word before creating owners. */
    if (ret == 0)
    {
        runtime.app = app;
        runtime.controller_state = RUNTIME_RESERVED;
        atomic_init(&runtime.stop_requested, RUNTIME_EMPTY);
        atomic_init(&runtime.acquisition_ack, RUNTIME_EMPTY);
        atomic_init(&runtime.service_ack, RUNTIME_EMPTY);
        if (atomic_is_lock_free(&app->publication_lock_state) == FALSE)
        {
            ret = BENCH_ERROR_STATE;
        }
    }

    /* Bind and reserve the console before releasing its owner task. */
    if (ret == 0)
    {
#if defined(CONFIG_BENCH_SIMULATED) /* Explicit simulated label. */
        ret = bench_console_init(&target_console, TRUE, prv_write_console, prv_metrics);
#else  /* Explicit real label. */
        ret = bench_console_init(&target_console, FALSE, prv_write_console, prv_metrics);
#endif /* defined(CONFIG_BENCH_SIMULATED) */
        app->console = &target_console;
    }

    /* ESP-IDF expects stack size in bytes and receives application storage for both objects. */
    if (ret == 0)
    {
        runtime.acquisition_task = xTaskCreateStaticPinnedToCore(prv_acquisition_task, "bench_acq", RUNTIME_STACK_BYTES,
                                                                 app, RUNTIME_ACQUISITION_PRIORITY, acquisition_stack,
                                                                 &acquisition_control, RUNTIME_ACQUISITION_CORE);
        if (runtime.acquisition_task == NULL)
        {
            ret = BENCH_ERROR_STATE;
        }
    }

    /* Create the service suspended on its command wait, before opening the sensor. */
    if (ret == 0)
    {
        runtime.service_task = xTaskCreateStaticPinnedToCore(prv_service_task, "bench_service", RUNTIME_STACK_BYTES,
                                                             app, RUNTIME_SERVICE_PRIORITY, service_stack,
                                                             &service_control, RUNTIME_SERVICE_CORE);
        if (runtime.service_task == NULL)
        {
            ret = BENCH_ERROR_STATE;
        }
    }

    /* Ask the acquisition owner to perform the one startup transfer. */
    if (ret == 0)
    {
        ret = prv_exchange(runtime.acquisition_task, &runtime.acquisition_ack, RUNTIME_OPEN);
        if (ret == 0)
        {
            ret = runtime.open_error;
        }
    }

    /* Close partially initialized resources on their owner when startup cannot proceed. */
    if (ret == 0)
    {
        runtime.controller_state = RUNTIME_READY;
    }
    else if ((app != NULL) && (app == runtime.app) && (runtime.controller_state == RUNTIME_RESERVED) &&
             (atomic_load_explicit(&runtime.stop_requested, memory_order_relaxed) == RUNTIME_EMPTY))
    {
        (void)prv_shutdown(app);
    }

    return ret;
}

/**
 * \brief           Activate acquisition before making console service eligible.
 * \param[in,out]   app: Initialized application controlled by a serialized caller.
 * \return          Zero on success, otherwise startup or coordination error.
 */
int32_t bench_start(bench_app_t* app)
{
    int64_t now_us = RUNTIME_EMPTY;
    int32_t ret = 0;

    /* Require an initialized session with both parked command recipients. */
    if (app == NULL)
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* Refuse invalid or duplicate start calls without any owner notification. */
    if ((ret == 0) && ((app != runtime.app) || (runtime.controller_state != RUNTIME_READY) ||
                       (runtime.service_task == NULL) || (runtime.acquisition_task == NULL)))
    {
        ret = BENCH_ERROR_STATE;
    }

    /* Confirm acquisition is armed before issuing the service command. */
    if (ret == 0)
    {
        ret = prv_exchange(runtime.acquisition_task, &runtime.acquisition_ack, RUNTIME_START);
        if (ret == 0)
        {
            ret = runtime.start_error;
        }
    }

    /* Observe the shared clock after acquisition acknowledges startup, before service ownership begins. */
    if (ret == 0)
    {
        now_us = prv_clock(NULL);
        if (now_us < RUNTIME_EMPTY)
        {
            ret = BENCH_ERROR_TIMING;
        }
    }

    /* Arm the first console report one nominal period later without delaying acquisition. */
    if (ret == 0)
    {
        ret = bench_console_arm_first_report(app, (uint64_t)now_us);
    }

    /* Service init success is independent of first report or a subsequent UART outage. */
    if (ret == 0)
    {
        ret = prv_exchange(runtime.service_task, &runtime.service_ack, RUNTIME_START);
    }

    /* Fail closed on structural uncertainty without reusing either task. */
    if (ret == 0)
    {
        runtime.controller_state = RUNTIME_ACTIVE;
    }
    else if ((app != NULL) && (app == runtime.app) && (runtime.controller_state == RUNTIME_READY))
    {
        (void)prv_shutdown(app);
    }

    return ret;
}

/**
 * \brief           Stop the bench once, outside interruption context.
 * \param[in,out]   app: Bound application, controlled by a serialized caller.
 * \return          Zero when both owners acknowledge, otherwise a lifecycle or timeout error.
 */
int32_t bench_stop(bench_app_t* app)
{
    int32_t ret = 0;

    /* Require a previously accepted application. */
    if (app == NULL)
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* Refuse a duplicate stop or a caller passing foreign storage. */
    if ((ret == 0) && ((app != runtime.app) ||
                       ((runtime.controller_state != RUNTIME_READY) && (runtime.controller_state != RUNTIME_ACTIVE))))
    {
        ret = BENCH_ERROR_STATE;
    }

    /* Close admission and leave resources reserved even when an owner fails to acknowledge. */
    if (ret == 0)
    {
        ret = prv_shutdown(app);
    }

    return ret;
}

/**
 * \brief           Start the compile-time selected ESP32 bench profile.
 * \return          Zero on success, otherwise startup or coordination error.
 */
int32_t bench_runtime_run(void)
{
    int32_t ret = 0;

    /* Prepare and start the static session once. */
    ret = bench_init(&target_app, &target_profile);

    /* Activate periodic work only after successful setup. */
    if (ret == 0)
    {
        ret = bench_start(&target_app);
    }

    return ret;
}

