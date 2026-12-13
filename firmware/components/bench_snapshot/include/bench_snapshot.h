/**
 * \file            bench_snapshot.h
 * \brief           Caller-owned bench storage and coherent snapshot interface.
 */

#ifndef BENCH_SNAPSHOT_H
#define BENCH_SNAPSHOT_H /* Bench snapshot header guard. */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include <stdint.h>

#if defined(__cplusplus) /* Use the C++ declaration of the same target atomic word. */
#include <atomic>
#else /* C11 consumer. */
#include <stdatomic.h>
#endif /* defined(__cplusplus) */

#include "angle_sensor.h"
#include "rotation_core.h"
#include "sensor_port.h"

/******************************************************************************/
/*                               PUBLIC DEFINES                               */
/******************************************************************************/

/* --------------------------- PUBLICATION DEFINES -------------------------- */

#define BENCH_PUBLICATION_FREE UINT32_C(0) /* A publisher or reader may take the word. */
#define BENCH_PUBLICATION_BUSY UINT32_C(1) /* One owner is copying the shared value. */

/* ---------------------------- LIFECYCLE DEFINES --------------------------- */

#define BENCH_STATE_INITIAL UINT32_C(0)      /* Virgin or prepared storage. */
#define BENCH_STATE_BOOT UINT32_C(1)         /* The owner is opening the port. */
#define BENCH_STATE_SENSOR_READY UINT32_C(2) /* The initial STATUS is healthy. */
#define BENCH_STATE_SENSOR_FAULT UINT32_C(3) /* The port can run with an initial sensor fault. */
#define BENCH_STATE_RUNNING UINT32_C(4)      /* Acquisition is admitted. */
#define BENCH_STATE_STOPPED UINT32_C(5)      /* The owner is parked and storage remains reserved. */

/******************************************************************************/
/*                                PUBLIC TYPES                                */
/******************************************************************************/

#if defined(__cplusplus) /* Expose concrete storage to C++ with C function linkage below. */
typedef std::atomic<uint32_t> bench_atomic_word_t;
#else  /* C11 consumer. */
typedef _Atomic(uint32_t) bench_atomic_word_t;
#endif /* defined(__cplusplus) */

/**
 * \brief           Saturating counts of effective acquisition phase entries.
 */
typedef struct bench_phase_counts
{
    uint64_t last_phase_us; /*!< Time of the last effective phase change. */
    uint32_t stopped;       /*!< Entries into the stopped phase. */
    uint32_t steady;        /*!< Entries into the steady phase. */
    uint32_t accelerating;  /*!< Entries into the accelerating phase. */
    uint32_t decelerating;  /*!< Entries into the decelerating phase. */
    uint32_t reversing;     /*!< Entries into the reversing phase. */
    uint32_t invalid;       /*!< Entries into the invalid phase. */
} bench_phase_counts_t;

/**
 * \brief           Saturating acquisition-owned counts.
 */
typedef struct bench_sensor_counters
{
    uint32_t bus_error;        /*!< Failed angle and diagnostic transfers. */
    uint32_t diagnostic_error; /*!< Failed diagnostic operations. */
    uint32_t missed_deadline;  /*!< Scheduled slots skipped without an acquisition. */
    uint32_t publish_drop;     /*!< Publication attempts abandoned under contention. */
} bench_sensor_counters_t;

/**
 * \brief           Complete value copied between acquisition and service.
 */
typedef struct bench_snapshot
{
    sensor_sample_t sample;            /*!< Admitted raw sample and its duration. */
    sensor_port_attempt_t raw_attempt; /*!< Port observation for this publication, even on RAW failure. */
    sensor_diagnostic_t diagnostic;    /*!< Cached magnetic status and optional quality. */
    rotation_result_t rotation;        /*!< Rotation values and validity. */
    bench_phase_counts_t phase_counts; /*!< Effective phase entries. */
    bench_sensor_counters_t counters;  /*!< Acquisition-owned counts. */
    uint64_t boot_id;                  /*!< Best-effort session token. */
    uint64_t published_us;             /*!< Publication timestamp on the common clock. */
    uint32_t sequence;                 /*!< Wrapping successful-publication count. */
    uint32_t sample_interval_us;       /*!< Last observed sample interval when representable. */
    uint32_t sample_age_us;            /*!< Sample age computed by the consumer. */
    uint32_t diagnostic_age_us;        /*!< STATUS age computed by the consumer. */
    int32_t raw_error;                 /*!< F13 return code, zero when no RAW read was requested. */
    bool sample_age_present;           /*!< A nonfuture sample timestamp was available. */
    bool diagnostic_age_present;       /*!< A nonfuture STATUS timestamp was available. */
} bench_snapshot_t;

/**
 * \brief           Statically reserved application storage, zero initialized before first use.
 *
 * The acquisition task owns all mutable fields except the atomic coordination
 * words, the shared view protected by its word, and the opaque service context.
 * The profile, reader clock and preparation bindings are immutable once open is requested.
 */
typedef struct bench_app
{
    sensor_port_t port;                          /*!< Single-owner synchronous port. */
    angle_sensor_t sensor;                       /*!< Single-owner AS5600 state. */
    rotation_context_t rotation;                 /*!< Single-owner estimator state. */
    bench_snapshot_t published;                  /*!< Complete shared value protected by the CAS word. */
    bench_snapshot_t publication_work;           /*!< Acquisition scratch for the next shared value. */
    bench_phase_counts_t phase_counts;           /*!< Effective phase history. */
    bench_sensor_counters_t sensor_counters;     /*!< Acquisition counters. */
    const bench_config_t* config;                /*!< Borrowed immutable profile. */
    sensor_port_clock_fn clock;                  /*!< Shared pure monotonic clock callback. */
    const void* clock_context;                   /*!< Immutable or synchronized standalone clock context. */
    angle_sensor_prepare_fn prepare_sensor_read; /*!< Owner-only preparation before STATUS and periodic diagnostics. */
    const void* prepare_sensor_context;          /*!< Standalone context borrowed throughout the open session. */
    struct bench_console* console;               /*!< Service-owned console context. */
    uint64_t next_sample_us;                     /*!< First pending absolute grid position. */
    uint64_t last_clock_us;                      /*!< Latest accepted acquisition clock read. */
    uint64_t last_sample_us;                     /*!< Last admissible raw sample timestamp. */
    uint64_t service_started_us;                 /*!< Start of service heartbeat supervision. */
    uint32_t last_service_heartbeat_ms;          /*!< Last observed progress token from the service. */
    uint32_t sample_interval_us;                 /*!< Last observed raw interval, or zero if absent. */
    uint32_t state;                              /*!< Acquisition lifecycle state. */
    uint32_t phase;                              /*!< Most recent effective phase. */
    uint32_t fault_count;                        /*!< Saturating entries into a measurement fault. */
    uint32_t service_fault_count;                /*!< Saturating entries into a service fault. */
    int32_t fault_cause;                         /*!< First cause of the active measurement fault. */
    bench_atomic_word_t publication_lock_state;  /*!< Naturally aligned free or busy copy word. */
    bench_atomic_word_t copy_admission;          /*!< Nonzero while consumers may copy. */
    bench_atomic_word_t service_heartbeat_ms;    /*!< Latest heartbeat modulo the millisecond word. */
    bool sample_present;                         /*!< An admissible raw sample timestamp is known. */
    bool service_fault;                          /*!< The service heartbeat exceeded its bound. */
} bench_app_t;

/******************************************************************************/
/*                         PUBLIC FUNCTION PROTOTYPES                         */
/******************************************************************************/

#if defined(__cplusplus) /* Establish C linkage for C++ consumers. */
extern "C"
{
#endif /* defined(__cplusplus) */

int32_t bench_snapshot_init(bench_snapshot_t* snapshot, uint64_t boot_id);
int32_t bench_snapshot_publish(bench_app_t* app, const sensor_sample_t* sample, const sensor_diagnostic_t* diagnostic,
                               const rotation_result_t* result, uint64_t published_us);
int32_t bench_snapshot_copy(bench_app_t* app, bench_snapshot_t* destination);

#if defined(__cplusplus) /* Close C linkage for C++ consumers. */
}
#endif /* defined(__cplusplus) */

#endif /* BENCH_SNAPSHOT_H */

