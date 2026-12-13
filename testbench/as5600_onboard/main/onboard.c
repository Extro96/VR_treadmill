/* SPDX-License-Identifier: MIT */
/**
 * \file            onboard.c
 * \brief           Portable admission, estimator integration, atomic copy and serial service.
 */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include "onboard.h"
#include <inttypes.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

/******************************************************************************/
/*                              PRIVATE DEFINES                               */
/******************************************************************************/

/* ---------------------------- PROFILE DEFINES ----------------------------- */
#define PROFILE_BUS UINT32_C(100000)            /* Proven bus clock. */
#define PROFILE_SDA UINT32_C(21)                /* Fixed SDA pin. */
#define PROFILE_SCL UINT32_C(22)                /* Fixed SCL pin. */
#define PROFILE_TIMEOUT UINT32_C(100000)        /* SDK requested wait expressed in microseconds. */
#define PROFILE_WINDOW UINT32_C(8)              /* Existing speed delta window. */
#define PROFILE_ACCEL_INTERVAL UINT32_C(100000) /* Existing acceleration center separation. */
#define PROFILE_SPEED_LIMIT UINT32_C(3600000)   /* Existing maximum speed in mdeg/s. */
#define PROFILE_STOP UINT32_C(3000)             /* Existing stop threshold in mdeg/s. */
#define PROFILE_RESUME UINT32_C(6000)           /* Existing resume threshold in mdeg/s. */
#define PROFILE_ENTER UINT32_C(60000)           /* Existing phase entry in mdeg/s squared. */
#define PROFILE_EXIT UINT32_C(30000)            /* Existing phase exit in mdeg/s squared. */
#define PROFILE_STOP_HOLD UINT32_C(200000)      /* Existing stop confirmation. */
#define PROFILE_PHASE_HOLD UINT32_C(100000)     /* Existing phase confirmation. */
#define PROFILE_SIGN INT32_C(1)                 /* Positive mounting sign. */
#define PROFILE_MAGNET_MASK UINT8_C(0x38)       /* Relevant AS5600 MD/ML/MH bits. */
#define PROFILE_MAGNET_OK UINT8_C(0x20)         /* MD set with ML and MH clear. */
#define STORE_FREE UINT32_C(0)                  /* Copy word available. */
#define STORE_BUSY UINT32_C(1)                  /* Exclusive copy owner. */
#define STORE_LOCK_FREE UINT32_C(2)             /* Always-lock-free C11 atomic query value. */

_Static_assert(sizeof(_Atomic(uint32_t)) == ONBOARD_ATOMIC_BYTES, "Atomic width changed");
_Static_assert(_Alignof(onboard_store_t) >= ONBOARD_ATOMIC_BYTES, "Atomic alignment changed");
_Static_assert((offsetof(onboard_store_t, word) % ONBOARD_ATOMIC_BYTES) == ONBOARD_ZERO, "Unaligned copy word");
_Static_assert(ATOMIC_INT_LOCK_FREE == STORE_LOCK_FREE, "Integer atomics must be always lock-free");
__extension__ _Static_assert(__atomic_always_lock_free(ONBOARD_ATOMIC_BYTES, NULL), "Copy word must be lock-free");

/******************************************************************************/
/*                              PRIVATE VARIABLES                             */
/******************************************************************************/

/** \brief Immutable parameters shared only by initialized acquisition owners. */
static const bench_config_t profile = {
    .bus_clock_hz = PROFILE_BUS,
    .sda_pin = PROFILE_SDA,
    .scl_pin = PROFILE_SCL,
    .sample_period_us = ONBOARD_PERIOD_US,
    .sample_max_interval_us = ONBOARD_AGE_US,
    .bus_timeout_us = PROFILE_TIMEOUT,
    .diagnostic_period_us = ONBOARD_PERIOD_US,
    .diagnostic_max_age_us = ONBOARD_AGE_US,
    .speed_window_length = PROFILE_WINDOW,
    .acceleration_interval_us = PROFILE_ACCEL_INTERVAL,
    .acceleration_max_age_us = ONBOARD_ACCEL_AGE_US,
    .max_speed_mdeg_per_second = PROFILE_SPEED_LIMIT,
    .stop_threshold_mdeg_per_second = PROFILE_STOP,
    .resume_threshold_mdeg_per_second = PROFILE_RESUME,
    .phase_enter_threshold = PROFILE_ENTER,
    .phase_exit_threshold = PROFILE_EXIT,
    .stop_hold_us = PROFILE_STOP_HOLD,
    .phase_hold_us = PROFILE_PHASE_HOLD,
    .speed_sign = PROFILE_SIGN,
    .delta_slack_counts = ONBOARD_ZERO,
};

/******************************************************************************/
/*                        PRIVATE FUNCTION DEFINITIONS                        */
/******************************************************************************/

/**
 * \brief Attempt exclusive complete-value copy ownership exactly once.
 * \param[in,out] store: Naturally aligned initialized store.
 * \return `TRUE` when the one strong compare-exchange succeeds.
 */
static bool prv_claim(onboard_store_t* store)
{
    uint32_t expected = STORE_FREE;
    bool claimed = FALSE;

    /* No spin, retry or dependency on estimator ownership is permitted. */
    claimed = atomic_compare_exchange_strong_explicit(&store->word, &expected, STORE_BUSY, memory_order_acquire,
                                                      memory_order_relaxed);
    return claimed;
}

/**
 * \brief Clear all projected measurement validities while retaining numerical proof.
 * \param[in,out] value: Reader- or acquisition-owned copy.
 */
static void prv_invalidate(onboard_value_t* value)
{
    /* No value rejected by integration remains a qualified measurement. */
    value->sample.valid = FALSE;
    value->rotation.angle_valid = FALSE;
    value->rotation.speed_valid = FALSE;
    value->rotation.acceleration_valid = FALSE;
    value->rotation.acceleration_updated = FALSE;
    value->rotation.phase = BENCH_PHASE_INVALID;
}

/******************************************************************************/
/*                        PUBLIC FUNCTION DEFINITIONS                         */
/******************************************************************************/

/**
 * \brief Saturating event accumulation without unsigned wrap.
 * \param[in] count: Existing event count.
 * \param[in] increment: Events to add.
 * \return Count bounded by `UINT32_MAX`.
 */
uint32_t onboard_count_add(uint32_t count, uint32_t increment)
{
    uint32_t result = UINT32_MAX;

    /* Preserve monotonic observations at representational exhaustion. */
    if (count <= (UINT32_MAX - increment))
    {
        result = count + increment;
    }
    return result;
}

/**
 * \brief Initialize an acquisition owner before concurrent publication begins.
 * \param[out] owner: Static application-owned estimator context.
 * \return `0` on success, explicit argument or configuration error otherwise.
 */
int32_t onboard_init(onboard_owner_t* owner)
{
    int32_t ret = 0;

    /* Reject absent storage before clearing the bounded owner context. */
    if (owner == NULL)
    {
        ret = BENCH_ERROR_ARGUMENT;
    }
    /* Initialize the unchanged existing estimator with the accepted parameters. */
    if (ret == 0)
    {
        (void)memset(owner, (int32_t)ONBOARD_ZERO, sizeof(*owner));
        ret = rotation_init(&owner->rotation, &profile);
    }
    return ret;
}

/**
 * \brief Consume one transaction and create a complete publishable value.
 * \param[in,out] owner: Acquisition-only initialized estimator and counters.
 * \param[in] input: One completed SDK call with native error and timing proof.
 * \param[out] value: Complete independent value; admission errors are fields.
 * \return `0` when the iteration was represented, argument/state error otherwise.
 */
int32_t onboard_step(onboard_owner_t* owner, const onboard_input_t* input, onboard_value_t* value)
{
    uint64_t duration = ONBOARD_ZERO;
    int32_t ret = 0;
    int32_t admission = (int32_t)ONBOARD_ZERO;
    bool timing_bad = FALSE;
    bool magnet_bad = FALSE;

    /* Validate independent caller-owned storage before accessing input. */
    if ((owner == NULL) || (input == NULL) || (value == NULL))
    {
        ret = BENCH_ERROR_ARGUMENT;
    }
    /* Require the owner initialization contract before producing a value. */
    if ((ret == 0) && (owner->rotation.config == NULL))
    {
        ret = BENCH_ERROR_STATE;
    }
    /* Preserve native values and account every observed fault separately. */
    if (ret == 0)
    {
        (void)memset(value, (int32_t)ONBOARD_ZERO, sizeof(*value));
        value->rotation.phase = BENCH_PHASE_INVALID;
        duration = (input->end_us >= input->start_us) ? (input->end_us - input->start_us) : UINT64_MAX;
        timing_bad = ((input->end_us < input->start_us) || (input->start_us < input->scheduled_us) ||
                      (input->skipped > ONBOARD_ZERO))
                         ? TRUE
                         : FALSE;
        if ((owner->previous_present == TRUE) &&
            ((input->end_us <= owner->previous_end_us) || (input->start_us < owner->previous_end_us) ||
             (input->scheduled_us <= owner->previous_scheduled_us) ||
             ((input->scheduled_us - owner->previous_scheduled_us) != ONBOARD_PERIOD_US) ||
             ((input->end_us - owner->previous_end_us) > ONBOARD_AGE_US)))
        {
            timing_bad = TRUE;
        }
        magnet_bad = ((input->status & PROFILE_MAGNET_MASK) != PROFILE_MAGNET_OK) ? TRUE : FALSE;
        owner->counts.cycles = onboard_count_add(owner->counts.cycles, ONBOARD_ONE);
        owner->counts.skipped = onboard_count_add(owner->counts.skipped, input->skipped);
        owner->counts.native_errors = onboard_count_add(
            owner->counts.native_errors, (input->native_error != (int32_t)ONBOARD_ZERO) ? ONBOARD_ONE : ONBOARD_ZERO);
        owner->counts.slow_reads =
            onboard_count_add(owner->counts.slow_reads, (duration > ONBOARD_READ_US) ? ONBOARD_ONE : ONBOARD_ZERO);
        owner->counts.magnet_errors = onboard_count_add(
            owner->counts.magnet_errors,
            ((input->native_error == (int32_t)ONBOARD_ZERO) && (magnet_bad == TRUE)) ? ONBOARD_ONE : ONBOARD_ZERO);
        owner->counts.timing_errors =
            onboard_count_add(owner->counts.timing_errors, (timing_bad == TRUE) ? ONBOARD_ONE : ONBOARD_ZERO);
        value->scheduled_us = input->scheduled_us;
        value->start_us = input->start_us;
        value->sample.sample_us = input->end_us;
        value->sample.bus_duration_us = (duration <= UINT32_MAX) ? (uint32_t)duration : UINT32_MAX;
        value->sample.raw_angle = input->raw;
        value->sample.valid = (input->native_error == (int32_t)ONBOARD_ZERO) ? TRUE : FALSE;
        value->diagnostic.status_time_us = input->end_us;
        value->diagnostic.status = input->status;
        value->diagnostic.status_present = value->sample.valid;
        value->diagnostic.magnet_ok = (magnet_bad == FALSE) ? value->sample.valid : FALSE;
        value->diagnostic.quality_present = FALSE;
        value->native_error = input->native_error;
        if (timing_bad == TRUE)
        {
            admission = BENCH_ERROR_TIMING;
        }
        else if (input->native_error != (int32_t)ONBOARD_ZERO)
        {
            admission = BENCH_ERROR_IO;
        }
        else if (duration > ONBOARD_READ_US)
        {
            admission = BENCH_ERROR_TIMEOUT;
        }
        else if (magnet_bad == TRUE)
        {
            admission = BENCH_ERROR_DIAGNOSTIC;
        }
    }
    /* Only admitted transactions reach the unchanged estimator. */
    if ((ret == 0) && (admission == (int32_t)ONBOARD_ZERO))
    {
        admission = rotation_process(&owner->rotation, &value->sample, &value->diagnostic, &value->rotation);
        owner->counts.core_errors = onboard_count_add(
            owner->counts.core_errors, (admission != (int32_t)ONBOARD_ZERO) ? ONBOARD_ONE : ONBOARD_ZERO);
    }
    /* Every rejected transaction cuts history; the next healthy read rebases. */
    if ((ret == 0) && (admission != (int32_t)ONBOARD_ZERO))
    {
        rotation_reset(&owner->rotation);
        prv_invalidate(value);
    }
    /* Commit chronological proof and coherent counters even for sensor faults. */
    if (ret == 0)
    {
        /* Count the first represented phase and subsequent transitions before publication. */
        if ((owner->phase_present == FALSE) || (value->rotation.phase != owner->previous_phase))
        {
            owner->counts.phase_entries[value->rotation.phase] =
                onboard_count_add(owner->counts.phase_entries[value->rotation.phase], ONBOARD_ONE);
            owner->previous_phase = value->rotation.phase;
            owner->phase_present = TRUE;
        }
        value->admission_error = admission;
        value->counts = owner->counts;
        owner->previous_end_us = input->end_us;
        owner->previous_scheduled_us = input->scheduled_us;
        owner->previous_present = TRUE;
    }
    return ret;
}

/**
 * \brief Publish one complete value with one acquire CAS and release store.
 * \param[in,out] store: Naturally aligned initialized store.
 * \param[in] value: Independent immutable source for this publication.
 * \return `0` on success, BUSY or argument error without modifying destination.
 */
int32_t onboard_publish(onboard_store_t* store, const onboard_value_t* value)
{
    int32_t ret = 0;

    /* Validate storage before the single atomic attempt. */
    if ((store == NULL) || (value == NULL))
    {
        ret = BENCH_ERROR_ARGUMENT;
    }
    /* Reject contention immediately without touching the stored value. */
    if ((ret == 0) && (prv_claim(store) == FALSE))
    {
        ret = BENCH_ERROR_BUSY;
    }
    /* Copy the whole bounded pointer-free value before release publication. */
    if (ret == 0)
    {
        store->value = *value;
        atomic_store_explicit(&store->word, STORE_FREE, memory_order_release);
    }
    return ret;
}

/**
 * \brief Copy a coherent value with one attempt and preserve destination on BUSY.
 * \param[in,out] store: Naturally aligned initialized store.
 * \param[out] value: Reader-owned destination distinct from the store value.
 * \return `0` on success, BUSY or argument error otherwise.
 */
int32_t onboard_copy(onboard_store_t* store, onboard_value_t* value)
{
    int32_t ret = 0;

    /* Validate storage before the single atomic attempt. */
    if ((store == NULL) || (value == NULL))
    {
        ret = BENCH_ERROR_ARGUMENT;
    }
    /* Preserve the previous reader copy when publication currently owns the word. */
    if ((ret == 0) && (prv_claim(store) == FALSE))
    {
        ret = BENCH_ERROR_BUSY;
    }
    /* Release the store before independent reader-clock projection. */
    if (ret == 0)
    {
        *value = store->value;
        atomic_store_explicit(&store->word, STORE_FREE, memory_order_release);
    }
    return ret;
}

/**
 * \brief Project an independent copy at the reader clock, including BUSY fallback.
 * \param[in,out] value: Private reader copy; never shared mutable estimator state.
 * \param[in] now_us: Independently observed monotonic service timestamp.
 */
void onboard_project(onboard_value_t* value, uint64_t now_us)
{
    uint64_t age = UINT64_MAX;

    /* Retain numeric proof but expire every validity beyond the inclusive bound. */
    if (value != NULL)
    {
        value->copy_us = now_us;
        if (now_us >= value->sample.sample_us)
        {
            age = now_us - value->sample.sample_us;
        }
        value->age_us = (age <= UINT32_MAX) ? (uint32_t)age : UINT32_MAX;
        if ((age > ONBOARD_AGE_US) || (value->admission_error != (int32_t)ONBOARD_ZERO))
        {
            prv_invalidate(value);
            value->diagnostic.status_present = FALSE;
            value->diagnostic.magnet_ok = FALSE;
        }
        if ((value->rotation.acceleration_center_us > now_us) ||
            ((now_us - value->rotation.acceleration_center_us) > ONBOARD_ACCEL_AGE_US))
        {
            value->rotation.acceleration_valid = FALSE;
            value->rotation.acceleration_updated = FALSE;
        }
        value->diagnostic.quality_present = FALSE;
    }
}

/**
 * \brief Select only the latest due ten-millisecond grid slot.
 * \param[in] next_us: Earliest remaining grid timestamp.
 * \param[in] now_us: Current owner clock.
 * \param[out] skipped: Saturating omitted slot count.
 * \return Grid timestamp; a future timestamp still requires waiting.
 */
uint64_t onboard_due(uint64_t next_us, uint64_t now_us, uint32_t* skipped)
{
    uint64_t slots = ONBOARD_ZERO;
    uint64_t selected = next_us;

    /* Preserve the absolute grid without catch-up loops. */
    if (skipped != NULL)
    {
        if (now_us > next_us)
        {
            slots = (now_us - next_us) / ONBOARD_PERIOD_US;
            selected = next_us + (slots * ONBOARD_PERIOD_US);
        }
        *skipped = (slots <= UINT32_MAX) ? (uint32_t)slots : UINT32_MAX;
    }
    return selected;
}

/**
 * \brief Encode independently valid fields as a compact bit mask.
 * \param[in] value: Projected copy or NULL.
 * \return Angle, speed, acceleration and STATUS validity bits.
 */
uint32_t onboard_flags(const onboard_value_t* value)
{
    uint32_t flags = ONBOARD_ZERO;

    /* Numeric values never imply validity. */
    if (value != NULL)
    {
        flags |= (value->rotation.angle_valid == TRUE) ? ONBOARD_ANGLE_VALID : ONBOARD_ZERO;
        flags |= (value->rotation.speed_valid == TRUE) ? ONBOARD_SPEED_VALID : ONBOARD_ZERO;
        flags |= (value->rotation.acceleration_valid == TRUE) ? ONBOARD_ACCEL_VALID : ONBOARD_ZERO;
        flags |= (value->diagnostic.status_present == TRUE) ? ONBOARD_STATUS_VALID : ONBOARD_ZERO;
    }
    return flags;
}

/**
 * \brief Activate one bounded service step with at most one FIFO submission.
 * \param[in,out] service: Service-only immutable record and emission progress.
 * \param[in] now_us: Independent service clock and report copy timestamp.
 * \param[in] value: Last coherent unprojected copy, including BUSY fallback.
 * \param[in] metrics: Service-only resource and prior-cost observations.
 * \param[in] writer: One nonwaiting FIFO submission callback.
 * \return `0` on idle/full progress, explicit encoding/write/timing error otherwise.
 */
int32_t onboard_service_tick(onboard_service_t* service, uint64_t now_us, const onboard_value_t* value,
                             const onboard_metrics_t* metrics, bench_sensor_frame_write_fn writer)
{
    onboard_value_t projected = {
        .rotation =
            {
                .phase = BENCH_PHASE_INVALID,
            },
    };
    int32_t length = (int32_t)ONBOARD_ZERO;
    int32_t ret = 0;

    /* Reject absent storage before any progress or FIFO submission. */
    if ((service == NULL) || (value == NULL) || (metrics == NULL) || (writer == NULL))
    {
        ret = BENCH_ERROR_ARGUMENT;
        /* Preserve activation tracking when only the other caller arguments are invalid. */
        if (service != NULL)
        {
            service->last_activation_us = now_us;
        }
    }
    /* A service clock reversal abandons the active immutable record. */
    if ((ret == 0) && (now_us < service->last_activation_us))
    {
        bench_sensor_frame_abandon(&service->frame);
        service->next_report_us = now_us + ONBOARD_REPORT_US;
        ret = BENCH_ERROR_TIMING;
        service->last_activation_us = now_us;
    }
    /* Create at most one fresh report and abandon unfinished prior records. */
    if ((ret == 0) && (now_us >= service->next_report_us))
    {
        bench_sensor_frame_abandon(&service->frame);
        service->next_report_us = now_us + ONBOARD_REPORT_US;
        ++service->frame.sequence;
        projected = *value;
        onboard_project(&projected, now_us);
        length = snprintf(
            (char*)service->record, sizeof(service->record),
            "SENSOR bus=100000 profile=ONB1 source=REAL copy=%" PRIu64 " scheduled=%" PRIu64 " start=%" PRIu64
            " end=%" PRIu64 " age=%" PRIu32 " raw=%" PRIu16 " status=%" PRIu8 " angle=%" PRIu32 " speed=%" PRId32
            " accel=%" PRId32 " phase=%" PRIu32 " flags=%" PRIu32 " native=%" PRId32 " admit=%" PRId32
            " read_us=%" PRIu32 " core_us=%" PRIu32 " cycle_us=%" PRIu32 " counts=%" PRIu32 ",%" PRIu32 ",%" PRIu32
            ",%" PRIu32 ",%" PRIu32 ",%" PRIu32 ",%" PRIu32 ",%" PRIu32 " entries=%" PRIu32 ",%" PRIu32 ",%" PRIu32
            ",%" PRIu32 ",%" PRIu32 ",%" PRIu32 ",%" PRIu32 " txdrop=%" PRIu32 " busy=%" PRIu32 " heap=%" PRIu32
            ",%" PRIu32 ",%" PRIu32 " stacks=%" PRIu32 ",%" PRIu32 " copy_cost=%" PRIu32 " encode_prev=%" PRIu32
            " tx_prev=%" PRIu32 " close=%" PRIu32 ",%" PRIu32 ",%" PRIu32,
            projected.copy_us, projected.scheduled_us, projected.start_us, projected.sample.sample_us, projected.age_us,
            projected.sample.raw_angle, projected.diagnostic.status, projected.rotation.angle_mdeg,
            projected.rotation.speed_mdeg_per_second, projected.rotation.acceleration_mdeg_per_second_squared,
            projected.rotation.phase, onboard_flags(&projected), projected.native_error, projected.admission_error,
            projected.sample.bus_duration_us, projected.core_us, projected.cycle_us, projected.counts.cycles,
            projected.counts.native_errors, projected.counts.slow_reads, projected.counts.magnet_errors,
            projected.counts.timing_errors, projected.counts.core_errors, projected.counts.publish_drops,
            projected.counts.skipped, projected.counts.phase_entries[BENCH_PHASE_WARMUP],
            projected.counts.phase_entries[BENCH_PHASE_STOPPED], projected.counts.phase_entries[BENCH_PHASE_STEADY],
            projected.counts.phase_entries[BENCH_PHASE_ACCELERATING],
            projected.counts.phase_entries[BENCH_PHASE_DECELERATING],
            projected.counts.phase_entries[BENCH_PHASE_REVERSING], projected.counts.phase_entries[BENCH_PHASE_INVALID],
            service->frame.dropped, metrics->busy, metrics->free_bytes, metrics->minimum_bytes, metrics->largest_bytes,
            metrics->main_stack_bytes, metrics->service_stack_bytes, metrics->copy_cost_us, metrics->encode_previous_us,
            metrics->tx_previous_us, metrics->close_last_us, metrics->close_maximum_us, metrics->close_errors);
        if ((length <= (int32_t)ONBOARD_ZERO) || ((uint32_t)length > BENCH_SENSOR_RECORD_BYTES))
        {
            service->frame.length = ONBOARD_ONE;
            bench_sensor_frame_abandon(&service->frame);
            ret = BENCH_ERROR_RANGE;
            service->last_activation_us = now_us;
        }
        else
        {
            service->frame.length = (uint32_t)length;
            service->frame.index = ONBOARD_ZERO;
        }
    }
    /* The existing encoder makes exactly one bounded writer call per activation. */
    if ((ret == 0) && (service->frame.length > ONBOARD_ZERO))
    {
        ret = bench_sensor_frame_emit(&service->frame, service->record, service->scratch, writer);
        /* Preserve activation tracking after the native writer or frame encoder reports failure. */
        if (ret != (int32_t)ONBOARD_ZERO)
        {
            service->last_activation_us = now_us;
        }
    }
    /* Commit successful activation tracking after all guarded work completes. */
    if (ret == 0)
    {
        service->last_activation_us = now_us;
    }
    return ret;
}

