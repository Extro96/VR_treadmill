/**
 * \file            bench_sensor_diag.c
 * \brief           Single-owner AS5600 diagnostic with bounded serial emission.
 */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include "bench_sensor_diag.h"

#include <stddef.h>
#include <unistd.h>

#include "angle_sensor.h"
#include "bench_sensor_diag_frame.h"
#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sensor_port_espidf.h"

/******************************************************************************/
/*                              PRIVATE DEFINES                               */
/******************************************************************************/

/* ------------------------------- TASK DEFINES ------------------------------ */

#define DIAG_STACK_BYTES ((uint32_t)4096)   /* Owner task stack size in ESP-IDF bytes. */
#define DIAG_TASK_PRIORITY ((uint32_t)10)   /* Priority proposed for acquisition on this profile. */
#define DIAG_OWNER_CORE ((int32_t)1)        /* Keep I2C lifecycle and transactions on the same ESP32 core. */
#define DIAG_STACK_ITEM_BYTES ((uint32_t)1) /* Size of ESP-IDF ESP32 StackType_t. */

/* ------------------------------ TIMING DEFINES ----------------------------- */

#define DIAG_TICK_HZ ((uint32_t)1000)         /* Required tick frequency of the diagnostic profile. */
#define DIAG_US_PER_TICK ((uint32_t)1000)     /* Microseconds per configured tick. */
#define DIAG_ACQUIRE_US ((uint32_t)10000)     /* Target raw acquisition period. */
#define DIAG_CYCLE_US ((uint32_t)100000)      /* Earliest start of each diagnostic cycle. */
#define DIAG_MAX_AGE_US ((uint32_t)250000)    /* Inclusive freshness limit for magnetic health. */
#define DIAG_REPORT_US ((uint32_t)1000000)    /* Minimum spacing between serial snapshots. */
#define DIAG_REPORT_PHASE_SLOTS ((uint32_t)3) /* Allow STATUS, gain and magnitude to complete. */
#define DIAG_REPORT_PHASE_US (DIAG_CYCLE_US + (DIAG_REPORT_PHASE_SLOTS * DIAG_ACQUIRE_US)) /* Initial report phase. */
#define DIAG_US_PER_SECOND ((uint32_t)1000000)                     /* Microseconds in one second. */
#define DIAG_UART_BAUD ((uint32_t)115200)                          /* Configured UART0 bit rate. */
#define DIAG_UART_BITS_PER_BYTE ((uint32_t)10)                     /* Start, eight data bits and stop. */
#define DIAG_CONSOLE_MARGIN_US ((uint32_t)1000)                    /* Initial encode and write overhead margin. */
#define DIAG_UART_WIRE_BYTES (BENCH_SENSOR_FRAME_BYTES + DIAG_ONE) /* Allow VFS LF to CRLF expansion. */
#define DIAG_CONSOLE_WIRE_US                                                                                           \
    (((DIAG_UART_WIRE_BYTES * DIAG_UART_BITS_PER_BYTE * DIAG_US_PER_SECOND) + DIAG_UART_BAUD - DIAG_ONE) /             \
     DIAG_UART_BAUD)                                                         /* Round transmit time up. */
#define DIAG_CONSOLE_SLOT_US (DIAG_CONSOLE_WIRE_US + DIAG_CONSOLE_MARGIN_US) /* Minimum slot slack. */
#define DIAG_CLOCK_LIMIT ((uint64_t)INT64_MAX) /* Last time representable by the SDK clock. */

/* ------------------------------ ENCODING DEFINES --------------------------- */

#define DIAG_LINE_BYTES (BENCH_SENSOR_RECORD_BYTES + DIAG_ONE) /* Snapshot and builder terminator. */
#define DIAG_CONSOLE_FD ((int32_t)1)                           /* SDK startup standard output descriptor. */
#define DIAG_STATUS_REG ((uint8_t)0x0B)    /* AS5600 STATUS register pointer observed by the owner. */
#define DIAG_DECIMAL_RADIX ((uint32_t)10)  /* Decimal unsigned conversion radix. */
#define DIAG_DECIMAL_DIGITS ((uint32_t)20) /* Maximum decimal width of a uint64_t. */
#define DIAG_ZERO ((uint32_t)0)            /* Empty index, count, timestamp or unsigned value. */
#define DIAG_ONE ((uint32_t)1)             /* Single element, tick rounding adjustment or counter increment. */
#define DIAG_SUCCESS ((int32_t)0)          /* Successful project operation. */

_Static_assert(sizeof(StackType_t) == DIAG_STACK_ITEM_BYTES, "This profile requires a byte-sized stack element.");
_Static_assert(configTICK_RATE_HZ == DIAG_TICK_HZ, "This profile requires one tick per SDK timeout unit.");
_Static_assert(pdMS_TO_TICKS(DIAG_ONE) == (TickType_t)DIAG_ONE, "The SDK must preserve the one millisecond wait.");
_Static_assert(configNUMBER_OF_CORES > DIAG_OWNER_CORE, "The diagnostic owner requires ESP32 core one.");
_Static_assert(CONFIG_ESP_CONSOLE_UART_BAUDRATE == DIAG_UART_BAUD, "Framing requires the 115200 baud UART console.");
_Static_assert(DIAG_CONSOLE_SLOT_US < DIAG_ACQUIRE_US, "A frame must fit within the nominal acquisition period.");

/******************************************************************************/
/*                               PRIVATE TYPES                                */
/******************************************************************************/

/**
 * \brief           Data exclusively owned by the diagnostic task.
 */
typedef struct diagnostic_task
{
    sensor_port_t port;                      /*!< Portable port and bounded transfer scratch. */
    sensor_port_espidf_t adapter;            /*!< ESP-IDF backend context. */
    angle_sensor_t sensor;                   /*!< Cached AS5600 diagnostic state. */
    sensor_sample_t sample;                  /*!< Current raw sample. */
    sensor_diagnostic_t diagnostic;          /*!< Diagnostics projected in the current slot. */
    sensor_port_attempt_t raw_attempt;       /*!< Raw transport evidence from the current slot. */
    sensor_port_attempt_t status_attempt;    /*!< Latest actual STATUS read attempt, independent of RAW. */
    bench_sensor_frame_state_t emission;     /*!< State of the frozen record under emission. */
    uint64_t next_report_us;                 /*!< Earliest time to capture the next serial line. */
    uint64_t scheduler_time_us;              /*!< Most recent valid clock reading by the scheduler. */
    uint64_t last_console_us;                /*!< Total duration of the last observed console slice. */
    uint32_t line_length;                    /*!< Text bytes in the immutable in-flight snapshot. */
    uint32_t status_attempts;                /*!< Saturating count of attempted STATUS reads. */
    uint32_t missed;                         /*!< Saturating count of skipped sample deadlines. */
    uint32_t sample_failures;                /*!< Saturating count of failed angle calls. */
    uint32_t diagnostic_failures;            /*!< Saturating count of failed diagnostic calls. */
    int32_t init_error;                      /*!< First startup operation error. */
    int32_t sample_error;                    /*!< Project result of the current raw sample. */
    int32_t diagnostic_error;                /*!< Project result of the current diagnostic call. */
    int32_t status_attempt_error;            /*!< Project result of the latest attempted STATUS. */
    uint8_t line[DIAG_LINE_BYTES];           /*!< Frozen serial snapshot, including a terminator. */
    uint8_t frame[BENCH_SENSOR_FRAME_BYTES]; /*!< One complete bounded fragment ready for VFS. */
    uint8_t digits[DIAG_DECIMAL_DIGITS];     /*!< Decimal conversion scratch. */
    bool line_truncated;                     /*!< A bounded record builder exhausted its buffer. */
} diagnostic_task_t;

/******************************************************************************/
/*                             PRIVATE VARIABLES                              */
/******************************************************************************/

/** \brief Immutable accepted AS5600 diagnostic profile. */
static const bench_config_t diag_config = {
    .bus_clock_hz = SENSOR_PORT_CLOCK_HZ,
    .sda_pin = SENSOR_PORT_SDA_PIN,
    .scl_pin = SENSOR_PORT_SCL_PIN,
    .sample_period_us = DIAG_ACQUIRE_US,
    .bus_timeout_us = SENSOR_PORT_TIMEOUT_US,
    .diagnostic_period_us = DIAG_CYCLE_US,
    .diagnostic_max_age_us = DIAG_MAX_AGE_US,
};

/** \brief Static contexts, counters and console storage belonging to the owner. */
static diagnostic_task_t diag = {.next_report_us = DIAG_ZERO};
/** \brief Static FreeRTOS task control block. */
static StaticTask_t diag_task_control = {.pxDummy1 = NULL};
/** \brief Static ESP-IDF task stack in bytes. */
_Alignas(portBYTE_ALIGNMENT) static StackType_t diag_stack[DIAG_STACK_BYTES] = {DIAG_ZERO};
/** \brief Task handle used to prevent duplicate startup. */
static TaskHandle_t diag_task_handle = NULL;
/** \brief Startup failure message outside periodic record emission. */
static const uint8_t diag_task_failure[] = "SENSOR_STOP task creation failed\n";

/******************************************************************************/
/*                        PRIVATE FUNCTION DEFINITIONS                        */
/******************************************************************************/

/**
 * \brief           Append one character while preserving the line terminator.
 * \param[in]       byte: Character byte to append.
 */
static void prv_append_byte(uint8_t byte)
{
    /* Reserve the final byte for the terminator even if a caller exceeds the line budget. */
    if (diag.line_length < (DIAG_LINE_BYTES - DIAG_ONE))
    {
        diag.line[diag.line_length] = byte;
        ++diag.line_length;
        diag.line[diag.line_length] = DIAG_ZERO;
    }
    else
    {
        /* Reject the entire record if any field would be truncated. */
        diag.line_truncated = TRUE;
    }
}

/**
 * \brief           Append a NUL-terminated label within the remaining line capacity.
 * \param[in]       label: Literal byte string.
 */
static void prv_append_label(const void* label)
{
    const uint8_t* bytes = (const uint8_t*)label;
    uint32_t index = DIAG_ZERO;

    /* Scan only literal labels and leave space for the terminator. */
    for (index = DIAG_ZERO; (index < DIAG_LINE_BYTES) && (bytes[index] != DIAG_ZERO); ++index)
    {
        prv_append_byte(bytes[index]);
    }
}

/**
 * \brief           Append the decimal representation of an unsigned sensor value.
 * \param[in]       value: Value in its full fixed-width domain.
 */
static void prv_append_digits(uint64_t value)
{
    uint32_t count = DIAG_ZERO;

    /* Store at most twenty reversed digits, including one for zero. */
    for (count = DIAG_ZERO; (count < DIAG_DECIMAL_DIGITS) && ((value > DIAG_ZERO) || (count == DIAG_ZERO)); ++count)
    {
        diag.digits[count] = (uint8_t)((uint64_t)'0' + (value % DIAG_DECIMAL_RADIX));
        value /= DIAG_DECIMAL_RADIX;
    }

    /* Copy the digits in display order into the bounded line. */
    for (; count > DIAG_ZERO; --count)
    {
        prv_append_byte(diag.digits[count - DIAG_ONE]);
    }
}

/**
 * \brief           Encode a labeled unsigned value.
 * \param[in]       label: Literal field name and separator.
 * \param[in]       value: Field value.
 */
static void prv_unsigned(const void* label, uint64_t value)
{
    /* Append the field name and full unsigned decimal representation. */
    prv_append_label(label);
    prv_append_digits(value);
}

/**
 * \brief           Encode a labeled signed SDK or project code.
 * \param[in]       label: Literal field name and separator.
 * \param[in]       value: Fixed-width signed field value.
 */
static void prv_code(const void* label, int32_t value)
{
    uint64_t magnitude = (uint64_t)value;

    /* Widen before negating so the lowest int32_t value is representable. */
    prv_append_label(label);

    /* Add the sign marker and convert only the nonnegative magnitude. */
    if (value < DIAG_SUCCESS)
    {
        prv_append_byte((uint8_t)'-');
        magnitude = (uint64_t)(-(int64_t)value);
    }

    /* Share the same integer-only encoder with the other fields. */
    prv_append_digits(magnitude);
}

/**
 * \brief           Capture the completed acquisition slot as a single serial snapshot.
 */
static void prv_snapshot(void)
{
    uint32_t stack_free = (uint32_t)uxTaskGetStackHighWaterMark(NULL);

    /* Build one consistent line from this slot before any byte is emitted. */
    diag.line_length = DIAG_ZERO;
    diag.line_truncated = FALSE;
    prv_unsigned("SENSOR bus=", (uint64_t)diag.port.ready);
    prv_code(" init=", diag.init_error);
    prv_unsigned(" raw_valid=", (uint64_t)diag.sample.valid);
    prv_unsigned(" raw=", diag.sample.raw_angle);
    prv_unsigned(" end_valid=", (uint64_t)diag.raw_attempt.end_present);
    prv_unsigned(" end_us=", diag.raw_attempt.end_us);
    prv_unsigned(" dur_valid=", (uint64_t)diag.raw_attempt.duration_present);
    prv_unsigned(" dur_us=", diag.raw_attempt.duration_us);
    prv_code(" raw_err=", diag.sample_error);
    prv_unsigned(" raw_cause=", (uint64_t)diag.raw_attempt.cause);
    prv_unsigned(" native_valid=", (uint64_t)diag.raw_attempt.transfer.native_present);
    prv_code(" native=", diag.raw_attempt.transfer.native_error);
    prv_code(" timing_err=", diag.raw_attempt.timing_error);
    prv_unsigned(" status_valid=", (uint64_t)diag.diagnostic.status_present);
    prv_unsigned(" status=", diag.diagnostic.status);
    prv_unsigned(" status_us=", diag.diagnostic.status_time_us);
    prv_unsigned(" status_tries=", diag.status_attempts);
    prv_code(" status_try_err=", diag.status_attempt_error);
    prv_unsigned(" status_try_cause=", (uint64_t)diag.status_attempt.cause);
    prv_unsigned(" status_try_native_valid=", (uint64_t)diag.status_attempt.transfer.native_present);
    prv_code(" status_try_native=", diag.status_attempt.transfer.native_error);
    prv_code(" status_try_timing_err=", diag.status_attempt.timing_error);
    prv_unsigned(" status_try_dur_valid=", (uint64_t)diag.status_attempt.duration_present);
    prv_unsigned(" status_try_dur_us=", diag.status_attempt.duration_us);
    prv_unsigned(" status_try_end_valid=", (uint64_t)diag.status_attempt.end_present);
    prv_unsigned(" status_try_end_us=", diag.status_attempt.end_us);
    prv_unsigned(" md=", (uint64_t)((diag.diagnostic.status & ANGLE_SENSOR_MD_MASK) != DIAG_ZERO));
    prv_unsigned(" ml=", (uint64_t)((diag.diagnostic.status & ANGLE_SENSOR_ML_MASK) != DIAG_ZERO));
    prv_unsigned(" mh=", (uint64_t)((diag.diagnostic.status & ANGLE_SENSOR_MH_MASK) != DIAG_ZERO));
    prv_unsigned(" magnet_ok=", (uint64_t)diag.diagnostic.magnet_ok);
    prv_unsigned(" quality_valid=", (uint64_t)diag.diagnostic.quality_present);
    prv_unsigned(" agc=", diag.diagnostic.automatic_gain);
    prv_unsigned(" mag=", diag.diagnostic.magnitude);
    prv_unsigned(" quality_us=", diag.diagnostic.quality_time_us);
    prv_code(" diag_err=", diag.diagnostic_error);
    prv_unsigned(" last_reg=", diag.port.tx);
    prv_unsigned(" last_cause=", (uint64_t)diag.port.last.cause);
    prv_unsigned(" last_native_valid=", (uint64_t)diag.port.last.transfer.native_present);
    prv_code(" last_native=", diag.port.last.transfer.native_error);
    prv_unsigned(" raw_fail=", diag.sample_failures);
    prv_unsigned(" diag_fail=", diag.diagnostic_failures);
    prv_unsigned(" missed=", diag.missed);
    prv_unsigned(" emit_drops=", diag.emission.dropped);
    prv_unsigned(" console_us=", diag.last_console_us);
    prv_unsigned(" stack_free=", stack_free);

    /* Freeze this record until every fragment is written or the record is abandoned. */
    ++diag.emission.sequence;
    diag.emission.length = diag.line_length;

    /* Never emit a syntactically complete frame sequence for an incomplete record. */
    if (diag.line_truncated == TRUE)
    {
        bench_sensor_frame_abandon(&diag.emission);
    }
}

/**
 * \brief           Send one complete fragment through the SDK's standard output device.
 * \param[in]       bytes: Bounded frame, or fatal startup text outside acquisition.
 * \param[in]       length: Exact bytes to write.
 * \return          Byte count or negative device error, within the bounded int32_t domain.
 */
static int32_t prv_write_console(const void* bytes, uint32_t length)
{
    int32_t written = (int32_t)write(DIAG_CONSOLE_FD, bytes, length);

    return written;
}

/**
 * \brief           Retain transport evidence from the most recent STATUS attempt.
 * \param[in]       error: Project result of the STATUS operation.
 */
static void prv_record_status_attempt(int32_t error)
{
    /* Raw reads and optional diagnostic phases must leave this observation intact. */
    diag.status_attempt = diag.port.last;
    diag.status_attempt_error = error;

    /* Saturate the setup and periodic STATUS attempt count. */
    if (diag.status_attempts < UINT32_MAX)
    {
        ++diag.status_attempts;
    }
}

/**
 * \brief           Read and check the scheduler's own monotonic sequence.
 * \param[out]      now_us: Current scheduler time on success.
 * \return          `0` on success, otherwise a clock error.
 */
static int32_t prv_scheduler_now(uint64_t* now_us)
{
    uint64_t observed_us = DIAG_ZERO;
    int32_t ret = 0;

    /* Use the same time domain as the port and AS5600 diagnostic deadline. */
    ret = sensor_port_now_us(&diag.port, &observed_us);

    /* Validate progression across independent samples and console slices. */
    if ((ret == 0) && (observed_us < diag.scheduler_time_us))
    {
        ret = BENCH_ERROR_TIMING;
    }

    /* Store only the checked reading. */
    if (ret == 0)
    {
        diag.scheduler_time_us = observed_us;
        *now_us = observed_us;
    }

    return ret;
}

/**
 * \brief           Capture and emit console work only in spare time after acquisition.
 * \param[in]       deadline_us: Absolute time of the next raw acquisition.
 * \return          `0` on success or deferral, otherwise a clock error.
 */
static int32_t prv_service_console(uint64_t deadline_us)
{
    uint64_t started_us = DIAG_ZERO;
    uint64_t now_us = DIAG_ZERO;
    int32_t ret = 0;

    /* Observe the actual remainder of the acquisition slot before doing console work. */
    ret = prv_scheduler_now(&started_us);

    /* Drop any incomplete snapshot at the next report boundary, even without spare time. */
    if ((ret == 0) && (started_us >= diag.next_report_us))
    {
        bench_sensor_frame_abandon(&diag.emission);
    }

    /* Capture at most one snapshot per report interval and keep pending text immutable. */
    if ((ret == 0) && (deadline_us > started_us) && ((deadline_us - started_us) >= DIAG_CONSOLE_SLOT_US))
    {
        /* Build a new line only after the previous line has fully drained. */
        if ((diag.emission.length == DIAG_ZERO) && (started_us >= diag.next_report_us))
        {
            prv_snapshot();
            diag.next_report_us =
                (started_us > (DIAG_CLOCK_LIMIT - DIAG_REPORT_US)) ? DIAG_CLOCK_LIMIT : (started_us + DIAG_REPORT_US);
        }

        /* Recheck slack after formatting and emit at most one slice in this slot. */
        ret = prv_scheduler_now(&now_us);

        /* Defer the unchanged remainder whenever the latest slot assessment is tight. */
        if ((ret == 0) && (diag.emission.length > DIAG_ZERO) && (deadline_us > now_us) &&
            ((deadline_us - now_us) >= DIAG_CONSOLE_SLOT_US))
        {
            (void)bench_sensor_frame_emit(&diag.emission, diag.line, diag.frame, prv_write_console);
            ret = prv_scheduler_now(&now_us);

            /* Record the wall time, including any console or scheduler delay during the slice. */
            if (ret == 0)
            {
                diag.last_console_us = now_us - started_us;
            }
        }
    }

    return ret;
}

/**
 * \brief           Acquire one raw sample followed by at most one diagnostic transaction.
 * \param[in]       deadline_us: Exclusive end of this slot.
 */
static void prv_acquire(uint64_t deadline_us)
{
    /* Preserve raw transfer evidence before a subsequent diagnostic can replace it. */
    diag.sample_error = angle_sensor_read_sample(&diag.sensor, &diag.sample);
    diag.raw_attempt = diag.port.last;
    /* RAW writes its register pointer in this session before F14 can write STATUS. */
    diag.diagnostic_error = angle_sensor_read_diagnostics(&diag.sensor, deadline_us, &diag.diagnostic);

    /* Keep STATUS evidence even when later RAW reads or reports replace the port observation. */
    if ((diag.raw_attempt.cause != SENSOR_PORT_CAUSE_ARGUMENT) && (diag.raw_attempt.cause != SENSOR_PORT_CAUSE_STATE) &&
        (diag.port.tx == DIAG_STATUS_REG))
    {
        prv_record_status_attempt(diag.diagnostic_error);
    }

    /* Count reported call failures, leaving budget deferrals uncounted. */
    if ((diag.sample_error != DIAG_SUCCESS) && (diag.sample_failures != UINT32_MAX))
    {
        ++diag.sample_failures;
    }

    /* Count diagnostic errors independently of the raw angle result. */
    if ((diag.diagnostic_error != DIAG_SUCCESS) && (diag.diagnostic_failures != UINT32_MAX))
    {
        ++diag.diagnostic_failures;
    }
}

/**
 * \brief           Skip all deadlines at or before the supplied time without replay.
 * \param[in]       now_us: Current scheduler time.
 * \param[in,out]   deadline_us: Next raw deadline to preserve or advance.
 * \return          `0` on success, otherwise a time domain overflow error.
 */
static int32_t prv_skip_due(uint64_t now_us, uint64_t* deadline_us)
{
    uint64_t missed = DIAG_ZERO;
    int32_t ret = 0;

    /* Count a potentially long gap by division instead of iterating missed slots. */
    if (now_us >= *deadline_us)
    {
        missed = ((now_us - *deadline_us) / DIAG_ACQUIRE_US) + DIAG_ONE;

        /* Check the product and addition against the maximum observable time. */
        if (missed > ((DIAG_CLOCK_LIMIT - *deadline_us) / DIAG_ACQUIRE_US))
        {
            ret = BENCH_ERROR_OVERFLOW;
        }
    }

    /* Preserve the absolute phase and saturate the observable missed count. */
    if (ret == 0)
    {
        *deadline_us += missed * DIAG_ACQUIRE_US;

        /* Do not wrap the fixed-width telemetry counter over a long session. */
        if (missed > (UINT32_MAX - diag.missed))
        {
            diag.missed = UINT32_MAX;
        }
        else
        {
            diag.missed += (uint32_t)missed;
        }
    }

    return ret;
}

/**
 * \brief           Service one scheduler iteration, sleeping or performing bounded slot work.
 * \param[in,out]   deadline_us: Next raw sample time in the port clock domain.
 * \return          `0` on success, otherwise a fatal clock or scheduling error.
 */
static int32_t prv_service(uint64_t* deadline_us)
{
    uint64_t now_us = DIAG_ZERO;
    uint64_t delay_ticks = DIAG_ZERO;
    int32_t ret = 0;

    /* Consult the monotonic clock before deciding whether an acquisition is due. */
    ret = prv_scheduler_now(&now_us);

    /* Delay at most one sample period and recheck the absolute deadline after waking. */
    if ((ret == 0) && (now_us < *deadline_us))
    {
        delay_ticks = ((*deadline_us - now_us) + DIAG_US_PER_TICK - DIAG_ONE) / DIAG_US_PER_TICK;
        vTaskDelay((TickType_t)delay_ticks);
    }
    else if ((ret == 0) && ((now_us - *deadline_us) >= DIAG_ACQUIRE_US))
    {
        /* A wake delayed by a full period must skip the elapsed schedule. */
        ret = prv_skip_due(now_us, deadline_us);
    }
    else if ((ret == 0) && (*deadline_us > (DIAG_CLOCK_LIMIT - DIAG_ACQUIRE_US)))
    {
        /* Reject adding a period that would leave the scheduler's clock domain. */
        ret = BENCH_ERROR_OVERFLOW;
    }
    else if (ret == 0)
    {
        /* Pass the actual next sample deadline, preserving phase across raw and diagnostic reads. */
        *deadline_us += DIAG_ACQUIRE_US;
        prv_acquire(*deadline_us);
        ret = prv_service_console(*deadline_us);

        /* Account for boundaries crossed by in-flight I2C, console output or preemption. */
        if (ret == 0)
        {
            ret = prv_scheduler_now(&now_us);
        }

        /* Resume at a strictly future slot after work overruns the next deadline. */
        if (ret == 0)
        {
            ret = prv_skip_due(now_us, deadline_us);
        }
    }

    return ret;
}

/**
 * \brief           Own startup, periodic acquisition and shutdown on one ESP32 core.
 * \param[in]       argument: Unused task argument.
 */
static void prv_owner(void* argument)
{
    uint64_t deadline_us = DIAG_ZERO;
    int32_t error = DIAG_SUCCESS;
    int32_t close_error = DIAG_SUCCESS;

    /* Bind the monotonic clock and open the configured physical bus once. */
    (void)argument;
    error = sensor_port_espidf_bind(&diag.port, &diag.adapter);

    /* Retain the observable native error if SDK resources cannot be acquired. */
    if (error == DIAG_SUCCESS)
    {
        error = sensor_port_init(&diag.port, &diag_config);
    }

    /* An initial STATUS failure remains visible without disabling an open sensor. */
    if (error == DIAG_SUCCESS)
    {
        error = angle_sensor_init(&diag.sensor, &diag.port, &diag_config);

        /* Capture F12's STATUS attempt before the first raw angle call. */
        if (diag.port.tx == DIAG_STATUS_REG)
        {
            prv_record_status_attempt(error);
        }
    }

    /* Retain the first initialization result for later field diagnosis. */
    diag.init_error = error;

    /* Start the absolute schedule once configuration is valid, even after a failed STATUS. */
    if (diag.sensor.initialized == TRUE)
    {
        error = prv_scheduler_now(&deadline_us);

        /* Phase the first report after the nominal STATUS, gain and magnitude slots. */
        if (error == DIAG_SUCCESS)
        {
            diag.next_report_us = (deadline_us > (DIAG_CLOCK_LIMIT - DIAG_REPORT_PHASE_US))
                                      ? DIAG_CLOCK_LIMIT
                                      : (deadline_us + DIAG_REPORT_PHASE_US);
        }

        /* Service one bounded slot at a time for the lifetime of the profile. */
        while (error == DIAG_SUCCESS)
        {
            error = prv_service(&deadline_us);
        }
    }

    /* Close live resources outside acquisition, on the same owner and core. */
    if (diag.port.ready == TRUE)
    {
        close_error = sensor_port_close(&diag.port);
    }

    /* Emit fatal startup or scheduler evidence outside the periodic acquisition path. */
    diag.line_length = DIAG_ZERO;
    prv_code("\nSENSOR_STOP error=", error);
    prv_code(" init=", diag.init_error);
    prv_code(" close=", close_error);
    prv_code(" native=", diag.port.lifecycle.native_error);
    prv_code(" cleanup=", diag.port.lifecycle.cleanup_native_error);
    prv_unsigned(" retained=", (uint64_t)diag.port.lifecycle.cleanup_required);
    prv_unsigned(" quarantined=", (uint64_t)diag.port.lifecycle.quarantined);
    prv_append_byte((uint8_t)'\n');
    (void)prv_write_console(diag.line, diag.line_length);
    vTaskDelete(NULL);
}

/******************************************************************************/
/*                        PUBLIC FUNCTION DEFINITIONS                         */
/******************************************************************************/

/**
 * \brief           Start the optional static diagnostic owner task.
 * \return          `0` on success, otherwise a project error.
 */
int32_t bench_sensor_diag_start(void)
{
    int32_t ret = 0;

    /* Startup owns task creation and never creates a second diagnostic owner. */
    if (diag_task_handle != NULL)
    {
        ret = BENCH_ERROR_STATE;
    }

    /* Pass ESP-IDF a byte count, static stack and static control block. */
    if (ret == 0)
    {
        diag_task_handle =
            xTaskCreateStaticPinnedToCore(prv_owner, "bench_sensor", DIAG_STACK_BYTES, NULL, DIAG_TASK_PRIORITY,
                                          diag_stack, &diag_task_control, DIAG_OWNER_CORE);

        /* Report unrecoverable startup refusal without trying a dynamic task allocation. */
        if (diag_task_handle == NULL)
        {
            (void)prv_write_console(diag_task_failure, (uint32_t)sizeof(diag_task_failure) - DIAG_ONE);
            ret = BENCH_ERROR_STATE;
        }
    }

    return ret;
}

