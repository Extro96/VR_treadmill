/* SPDX-License-Identifier: MIT */
/**
 * \file            onboard.h
 * \brief           Standalone estimator integration, value store and bounded service.
 */
#ifndef ONBOARD_H
#define ONBOARD_H /* Standalone integration header guard. */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include <stdint.h>
#if defined(__cplusplus) /* Match the C11 atomic object on C++ consumers. */
#include <atomic>
#else /* C11 implementation. */
#include <stdatomic.h>
#endif /* defined(__cplusplus) */
#include "rotation_core.h"
#include "bench_sensor_diag_frame.h"

/******************************************************************************/
/*                               PUBLIC DEFINES                               */
/******************************************************************************/

/* ------------------------------ TIMING DEFINES ---------------------------- */
#define ONBOARD_ZERO UINT32_C(0)              /* Empty value or counter. */
#define ONBOARD_ONE UINT32_C(1)               /* Single event or grid step. */
#define ONBOARD_PERIOD_US UINT32_C(10000)     /* Absolute acquisition grid period. */
#define ONBOARD_AGE_US UINT32_C(20000)        /* Inclusive sample freshness bound. */
#define ONBOARD_READ_US UINT32_C(2000)        /* Inclusive measured SDK-call limit. */
#define ONBOARD_REPORT_US UINT32_C(1000000)   /* Minimum report spacing. */
#define ONBOARD_ACCEL_AGE_US UINT32_C(250000) /* Existing acceleration freshness. */
#define ONBOARD_ATOMIC_BYTES UINT32_C(4)      /* Aligned lock word width. */

/* ------------------------------ VALIDITY DEFINES -------------------------- */
#define ONBOARD_ANGLE_VALID UINT32_C(1)  /* Current raw angle admitted. */
#define ONBOARD_SPEED_VALID UINT32_C(2)  /* Current velocity qualified. */
#define ONBOARD_ACCEL_VALID UINT32_C(4)  /* Current acceleration qualified. */
#define ONBOARD_STATUS_VALID UINT32_C(8) /* Current combined STATUS present. */
#define ONBOARD_PHASE_COUNT UINT32_C(7)  /* Existing phase codes from warmup through invalid. */

/******************************************************************************/
/*                                PUBLIC TYPES                                */
/******************************************************************************/

#if defined(__cplusplus) /* C++ declaration of the same four-byte atomic word. */
typedef std::atomic<uint32_t> onboard_atomic_t;
#else  /* C11 atomic storage. */
typedef _Atomic(uint32_t) onboard_atomic_t;
#endif /* defined(__cplusplus) */

/** \brief Acquisition-owned saturating observations. */
typedef struct
{
    uint32_t cycles;                             /*!< SDK read attempts. */
    uint32_t native_errors;                      /*!< Native SDK failures. */
    uint32_t slow_reads;                         /*!< Measured calls above the admission limit. */
    uint32_t magnet_errors;                      /*!< Unhealthy or missing magnetic status. */
    uint32_t timing_errors;                      /*!< Grid, interval or clock discontinuities. */
    uint32_t core_errors;                        /*!< Other estimator errors. */
    uint32_t publish_drops;                      /*!< Busy publications. */
    uint32_t skipped;                            /*!< Omitted grid slots. */
    uint32_t phase_entries[ONBOARD_PHASE_COUNT]; /*!< Saturating phase entries indexed by BENCH_PHASE code. */
} onboard_counts_t;

/** \brief One real or explicitly simulated transaction supplied by the port. */
typedef struct
{
    uint64_t scheduled_us; /*!< Selected grid slot. */
    uint64_t start_us;     /*!< Immediately before native SDK call. */
    uint64_t end_us;       /*!< Immediately after native SDK call. */
    int32_t native_error;  /*!< Native SDK error, zero on success. */
    uint32_t skipped;      /*!< Slots omitted since the previous read. */
    uint16_t raw;          /*!< Raw twelve-bit angle when SDK succeeds. */
    uint8_t status;        /*!< STATUS byte from the same call. */
} onboard_input_t;

/** \brief Pointer-free immutable published value. */
typedef struct
{
    sensor_sample_t sample;         /*!< Admitted sample; numeric value survives invalidation. */
    sensor_diagnostic_t diagnostic; /*!< Combined STATUS; quality always absent. */
    rotation_result_t rotation;     /*!< Existing estimator output. */
    onboard_counts_t counts;        /*!< Coherent acquisition-owned observations. */
    uint64_t scheduled_us;          /*!< Selected grid timestamp. */
    uint64_t start_us;              /*!< SDK entry timestamp. */
    uint64_t copy_us;               /*!< Reader projection timestamp. */
    uint32_t age_us;                /*!< Saturating age from read completion. */
    uint32_t core_us;               /*!< Estimator wrapper elapsed time, excluding publication. */
    uint32_t cycle_us;              /*!< SDK call and estimator elapsed time. */
    int32_t native_error;           /*!< Independent native SDK error code. */
    int32_t admission_error;        /*!< Integration or estimator admission code. */
} onboard_value_t;

/** \brief Acquisition-only mutable estimator state. */
typedef struct
{
    rotation_context_t rotation;    /*!< Existing core state, never read by service. */
    onboard_counts_t counts;        /*!< Owner counters. */
    uint64_t previous_end_us;       /*!< Previous SDK end, including failures. */
    uint64_t previous_scheduled_us; /*!< Previous selected slot. */
    uint32_t previous_phase;        /*!< Last acquisition phase represented in entry counters. */
    bool previous_present;          /*!< Previous read timestamps exist. */
    bool phase_present;             /*!< First represented acquisition phase has been counted. */
} onboard_owner_t;

/** \brief Single-attempt synchronized complete-value store. */
typedef struct
{
    onboard_atomic_t word; /*!< Naturally aligned zero-free, one-owned atomic word. */
    onboard_value_t value; /*!< Protected pointer-free value. */
} onboard_store_t;

/** \brief Service-only SDK observations, never measured by acquisition. */
typedef struct
{
    uint32_t free_bytes;          /*!< INTERNAL and 8BIT free heap. */
    uint32_t minimum_bytes;       /*!< Same-mask minimum since boot. */
    uint32_t largest_bytes;       /*!< Same-mask largest free block. */
    uint32_t main_stack_bytes;    /*!< SDK main minimum unused stack bytes. */
    uint32_t service_stack_bytes; /*!< Service minimum unused stack bytes. */
    uint32_t copy_cost_us;        /*!< Current single-attempt copy duration. */
    uint32_t encode_previous_us;  /*!< Previous record-format duration. */
    uint32_t tx_previous_us;      /*!< Previous FIFO submission duration. */
    uint32_t busy;                /*!< Service-owned saturating copy collisions. */
    uint32_t close_last_us;       /*!< Last successful HTTP admission-to-close-return age. */
    uint32_t close_maximum_us;    /*!< Maximum successful HTTP close-return age. */
    uint32_t close_errors;        /*!< Saturating HTTP close failures. */
} onboard_metrics_t;

/** \brief Service-owned bounded immutable record and emission progress. */
typedef struct
{
    bench_sensor_frame_state_t frame;                        /*!< Existing SDF1 one-frame state. */
    uint64_t next_report_us;                                 /*!< Earliest next report creation. */
    uint64_t last_activation_us;                             /*!< Detect service clock reversal. */
    uint8_t record[BENCH_SENSOR_RECORD_BYTES + ONBOARD_ONE]; /*!< Frozen printable body plus NUL. */
    uint8_t scratch[BENCH_SENSOR_FRAME_BYTES];               /*!< One encoded FIFO submission. */
} onboard_service_t;

/******************************************************************************/
/*                         PUBLIC FUNCTION PROTOTYPES                         */
/******************************************************************************/

#if defined(__cplusplus) /* Public C linkage for independent consumers. */
extern "C"
{
#endif /* defined(__cplusplus) */
int32_t onboard_init(onboard_owner_t* owner);
int32_t onboard_step(onboard_owner_t* owner, const onboard_input_t* input, onboard_value_t* value);
int32_t onboard_publish(onboard_store_t* store, const onboard_value_t* value);
int32_t onboard_copy(onboard_store_t* store, onboard_value_t* value);
void onboard_project(onboard_value_t* value, uint64_t now_us);
uint32_t onboard_count_add(uint32_t count, uint32_t increment);
uint64_t onboard_due(uint64_t next_us, uint64_t now_us, uint32_t* skipped);
uint32_t onboard_flags(const onboard_value_t* value);
int32_t onboard_service_tick(onboard_service_t* service, uint64_t now_us, const onboard_value_t* value,
                             const onboard_metrics_t* metrics, bench_sensor_frame_write_fn writer);
#if defined(__cplusplus) /* Close public C linkage. */
}
#endif /* defined(__cplusplus) */

#endif /* ONBOARD_H */

