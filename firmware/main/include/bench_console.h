/**
 * \file            bench_console.h
 * \brief           Service-owned bounded snapshot formatting and serial framing.
 */

#ifndef BENCH_CONSOLE_H
#define BENCH_CONSOLE_H /* Bench console header guard. */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include "bench_sensor_diag_frame.h"
#include "bench_snapshot.h"

/******************************************************************************/
/*                               PUBLIC DEFINES                               */
/******************************************************************************/

/* ----------------------------- ENCODING DEFINES --------------------------- */

#define BENCH_CONSOLE_DECIMAL_DIGITS UINT32_C(20) /* Maximum decimal width of a uint64_t. */

/******************************************************************************/
/*                                PUBLIC TYPES                                */
/******************************************************************************/

/**
 * \brief           Read-only runtime metrics, sampled by the service.
 */
typedef struct bench_console_metrics
{
    uint32_t acquisition_stack_free; /*!< Lowest untouched acquisition stack bytes observed. */
    uint32_t service_stack_free;     /*!< Lowest untouched service stack bytes observed. */
    uint32_t heap_free;              /*!< Current free internal byte-addressable heap. */
    uint32_t heap_min;               /*!< Minimum free internal byte-addressable heap. */
    uint32_t heap_largest;           /*!< Largest free block of that heap. */
} bench_console_metrics_t;

/**
 * \brief           Optional service callback for read-only runtime metrics.
 * \param[out]      metrics: Service-owned output storage.
 */
typedef void (*bench_console_metrics_fn)(bench_console_metrics_t* metrics);

/**
 * \brief           Static console state, initialized and optionally armed before service ownership.
 */
typedef struct bench_console
{
    bench_snapshot_t snapshot;                    /*!< Private measurement copy used for formatting. */
    bench_console_metrics_t metrics;              /*!< Optional diagnostic metrics. */
    bench_sensor_frame_state_t emission;          /*!< Progress across an immutable record. */
    bench_sensor_frame_write_fn writer;           /*!< One UART VFS frame write, or host substitute. */
    bench_console_metrics_fn collect_metrics;     /*!< Optional runtime diagnostics callback. */
    uint64_t next_report_us;                      /*!< Earliest start of a new record. */
    uint64_t last_call_us;                        /*!< Last checked service clock. */
    uint64_t record_started_us;                   /*!< Start of current record encoding and emission. */
    uint32_t copy_us;                             /*!< Maximum observed F25 elapsed time. */
    uint32_t console_us;                          /*!< Previous completed record wall time. */
    uint32_t record_length;                       /*!< Bytes committed by the formatter. */
    uint8_t record[BENCH_SENSOR_RECORD_BYTES];    /*!< Immutable during emission. */
    uint8_t frame[BENCH_SENSOR_FRAME_BYTES];      /*!< One complete SDF1 fragment. */
    uint8_t digits[BENCH_CONSOLE_DECIMAL_DIGITS]; /*!< Decimal conversion scratch. */
    bool simulated;                               /*!< The selected source is the register model. */
    bool truncated;                               /*!< The record exceeded its fixed envelope. */
} bench_console_t;

/******************************************************************************/
/*                         PUBLIC FUNCTION PROTOTYPES                         */
/******************************************************************************/

#if defined(__cplusplus) /* Establish C linkage for C++ consumers. */
extern "C"
{
#endif /* defined(__cplusplus) */

int32_t bench_console_init(bench_console_t* console, bool simulated, bench_sensor_frame_write_fn writer,
                           bench_console_metrics_fn collect_metrics);
int32_t bench_console_arm_first_report(bench_app_t* app, uint64_t now_us);
int32_t bench_console_report(bench_app_t* app, uint64_t now_us);

#if defined(__cplusplus) /* Close C linkage for C++ consumers. */
}
#endif /* defined(__cplusplus) */

#endif /* BENCH_CONSOLE_H */

