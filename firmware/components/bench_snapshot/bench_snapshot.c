/**
 * \file            bench_snapshot.c
 * \brief           Single-attempt coherent publication and freshness checks.
 */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include "bench_snapshot.h"

#include <limits.h>
#include <stddef.h>

/******************************************************************************/
/*                              PRIVATE DEFINES                               */
/******************************************************************************/

/* --------------------------- STORAGE DEFINES ------------------------------ */

#define SNAPSHOT_ATOMIC_BYTES UINT32_C(4)    /* Required size and alignment of the copy word. */
#define SNAPSHOT_LOCK_FREE 2                 /* C11 macro value for an always lock-free atomic type. */
#define SNAPSHOT_STORAGE_BYTES UINT32_C(320) /* Maximum reserved bytes per complete view. */
#define SNAPSHOT_ZERO UINT32_C(0)            /* Initial timestamp, age, sequence or counter. */
#define SNAPSHOT_INCREMENT UINT32_C(1)       /* Increment per publication or dropped attempt. */

/* The supported host and ESP32 compilers expose the width-specific query. */
__extension__ _Static_assert(__atomic_always_lock_free(SNAPSHOT_ATOMIC_BYTES, NULL),
                             "Four-byte atomics must be always lock-free");
_Static_assert(sizeof(bench_atomic_word_t) == SNAPSHOT_ATOMIC_BYTES, "The copy word must be 32 bits");
_Static_assert(_Alignof(bench_atomic_word_t) >= SNAPSHOT_ATOMIC_BYTES, "The copy word must be naturally aligned");
_Static_assert((offsetof(bench_app_t, publication_lock_state) % SNAPSHOT_ATOMIC_BYTES) == SNAPSHOT_ZERO,
               "The copy word offset must be naturally aligned");
_Static_assert(ATOMIC_INT_LOCK_FREE == SNAPSHOT_LOCK_FREE, "The target requires lock-free integer atomics");
_Static_assert(sizeof(bench_snapshot_t) <= SNAPSHOT_STORAGE_BYTES, "Snapshot exceeds the per-view budget");

/******************************************************************************/
/*                        PRIVATE FUNCTION DEFINITIONS                        */
/******************************************************************************/

/**
 * \brief           Try once to acquire ownership of the shared view.
 * \param[in,out]   word: Address of the naturally aligned lock word.
 * \return          `TRUE` when the caller has exclusive access, otherwise `FALSE`.
 */
static bool prv_try_claim(bench_atomic_word_t* word)
{
    uint32_t expected = BENCH_PUBLICATION_FREE;
    bool claimed = FALSE;

    /* A strong 32-bit compare-exchange is one hardware attempt on ESP32. */
    claimed = atomic_compare_exchange_strong_explicit(word, &expected, BENCH_PUBLICATION_BUSY, memory_order_acquire,
                                                      memory_order_relaxed);

    return claimed;
}

/**
 * \brief           Invalidate the locally copied motion estimates.
 * \param[in,out]   rotation: Copied estimate to invalidate.
 */
static void prv_invalidate_motion(rotation_result_t* rotation)
{
    /* Keep the numerical payload and invalidate each derivative and phase. */
    rotation->speed_valid = FALSE;
    rotation->acceleration_valid = FALSE;
    rotation->acceleration_updated = FALSE;
    rotation->phase = BENCH_PHASE_INVALID;
}

/**
 * \brief           Calculate copied sample age and invalidate stale sample and motion fields.
 * \param[in,out]   snapshot: Reader-owned view.
 * \param[in]       config: Immutable freshness bounds.
 * \param[in]       now_us: Time observed after the shared word was released.
 * \param[in]       clock_valid: The copied publication is contemporaneous with this clock.
 */
static void prv_age_sample(bench_snapshot_t* snapshot, const bench_config_t* config, uint64_t now_us, bool clock_valid)
{
    uint64_t age_us = SNAPSHOT_ZERO;

    /* Derive age only when the source supplied an admissible timestamp. */
    snapshot->sample_age_present = FALSE;
    snapshot->sample_age_us = SNAPSHOT_ZERO;
    if ((clock_valid == TRUE) && (snapshot->sample.valid == TRUE) && (snapshot->sample.sample_us <= now_us))
    {
        age_us = now_us - snapshot->sample.sample_us;
        snapshot->sample_age_us = (age_us <= UINT32_MAX) ? (uint32_t)age_us : UINT32_MAX;
        snapshot->sample_age_present = TRUE;
    }

    /* Preserve the last raw number even after its validity expires. */
    if ((snapshot->sample_age_present == FALSE) || (age_us > config->sample_max_interval_us))
    {
        snapshot->sample.valid = FALSE;
        snapshot->rotation.angle_valid = FALSE;
        prv_invalidate_motion(&snapshot->rotation);
    }

    /* Acceleration expires from its own center even if the newest angle is fresh. */
    if ((snapshot->rotation.acceleration_valid == TRUE) &&
        ((snapshot->rotation.acceleration_center_us > now_us) ||
         ((now_us - snapshot->rotation.acceleration_center_us) > config->acceleration_max_age_us)))
    {
        snapshot->rotation.acceleration_valid = FALSE;
        snapshot->rotation.acceleration_updated = FALSE;
    }

    /* Reject a derivative timestamp that is inconsistent with the common clock. */
    if ((snapshot->rotation.speed_valid == TRUE) && (snapshot->rotation.speed_center_us > now_us))
    {
        prv_invalidate_motion(&snapshot->rotation);
    }
}

/**
 * \brief           Calculate STATUS age and invalidate absent or stale diagnostic fields.
 * \param[in,out]   snapshot: Reader-owned view.
 * \param[in]       config: Immutable freshness bounds.
 * \param[in]       now_us: Time observed after the shared word was released.
 * \param[in]       clock_valid: The copied publication is contemporaneous with this clock.
 */
static void prv_age_diagnostic(bench_snapshot_t* snapshot, const bench_config_t* config, uint64_t now_us,
                               bool clock_valid)
{
    uint64_t age_us = SNAPSHOT_ZERO;

    /* Keep STATUS age independent of optional quality data. */
    snapshot->diagnostic_age_present = FALSE;
    snapshot->diagnostic_age_us = SNAPSHOT_ZERO;
    if ((clock_valid == TRUE) && (snapshot->diagnostic.status_present == TRUE) &&
        (snapshot->diagnostic.status_time_us <= now_us))
    {
        age_us = now_us - snapshot->diagnostic.status_time_us;
        snapshot->diagnostic_age_us = (age_us <= UINT32_MAX) ? (uint32_t)age_us : UINT32_MAX;
        snapshot->diagnostic_age_present = TRUE;
    }

    /* An absent or expired STATUS cannot support the optional group or any derivative. */
    if ((snapshot->diagnostic_age_present == FALSE) || (age_us > config->diagnostic_max_age_us))
    {
        snapshot->diagnostic.status_present = FALSE;
        snapshot->diagnostic.magnet_ok = FALSE;
        snapshot->diagnostic.quality_present = FALSE;
    }

    /* A magnetic fault invalidates motion without invalidating raw angle. */
    if (snapshot->diagnostic.magnet_ok == FALSE)
    {
        prv_invalidate_motion(&snapshot->rotation);
    }

    /* Optional registers have their own date and can expire independently. */
    if ((snapshot->diagnostic.quality_present == TRUE) &&
        ((snapshot->diagnostic.quality_time_us > now_us) ||
         ((now_us - snapshot->diagnostic.quality_time_us) > config->diagnostic_max_age_us)))
    {
        snapshot->diagnostic.quality_present = FALSE;
    }
}

/******************************************************************************/
/*                        PUBLIC FUNCTION DEFINITIONS                         */
/******************************************************************************/

/**
 * \brief           Initialize an unpublished, invalid view before tasks are active.
 * \param[out]      snapshot: Caller-owned snapshot storage.
 * \param[in]       boot_id: Best-effort 64-bit session token.
 * \return          `0` on success, an error code otherwise.
 */
int32_t bench_snapshot_init(bench_snapshot_t* snapshot, uint64_t boot_id)
{
    int32_t ret = 0;

    /* Validate caller storage. */
    if (snapshot == NULL)
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* No sampled dates, transfer evidence, or derived values exist before the first publication. */
    if (ret == 0)
    {
        *snapshot = (bench_snapshot_t){
            .raw_attempt = {.cause = SENSOR_PORT_CAUSE_NONE},
            .rotation = {.phase = BENCH_PHASE_INVALID},
            .boot_id = boot_id,
        };
    }

    return ret;
}

/**
 * \brief           Publish one coherent value or record one dropped attempt.
 * \param[in,out]   app: Acquisition storage with RAW evidence prepared in `publication_work`.
 * \param[in]       sample: Owner's measurement for this publication.
 * \param[in]       diagnostic: Owner's diagnostic cache after the cycle.
 * \param[in]       result: Owner's rotation estimate after supervision.
 * \param[in]       published_us: Time of the acquisition publication.
 * \return          `0` on success, `BENCH_ERROR_BUSY` on contention or another error.
 */
int32_t bench_snapshot_publish(bench_app_t* app, const sensor_sample_t* sample, const sensor_diagnostic_t* diagnostic,
                               const rotation_result_t* result, uint64_t published_us)
{
    int32_t ret = 0;

    /* Require owner inputs outside the shared view, which may be copied by a reader. */
    if ((app == NULL) || (sample == NULL) || (diagnostic == NULL) || (result == NULL) ||
        (sample == &app->published.sample) || (diagnostic == &app->published.diagnostic) ||
        (result == &app->published.rotation))
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* Prepare all values outside the shared section. Application configuration is immutable. */
    if (ret == 0)
    {
        app->publication_work.sample = *sample;
        app->publication_work.diagnostic = *diagnostic;
        app->publication_work.rotation = *result;
        app->publication_work.phase_counts = app->phase_counts;
        app->publication_work.counters = app->sensor_counters;
        app->publication_work.published_us = published_us;
        app->publication_work.sample_interval_us = app->sample_interval_us;
    }

    /* Contention drops exactly one publication without changing the shared sequence. */
    if ((ret == 0) && (prv_try_claim(&app->publication_lock_state) == FALSE))
    {
        if (app->sensor_counters.publish_drop < UINT32_MAX)
        {
            ++app->sensor_counters.publish_drop;
        }
        ret = BENCH_ERROR_BUSY;
    }

    /* Copy RAW evidence and measurements together under the single word, with unsigned sequence wrap. */
    if (ret == 0)
    {
        app->publication_work.sequence = app->published.sequence + SNAPSHOT_INCREMENT;
        app->published = app->publication_work;
        atomic_store_explicit(&app->publication_lock_state, BENCH_PUBLICATION_FREE, memory_order_release);
    }

    return ret;
}

/**
 * \brief           Copy one published value and calculate its age outside the shared section.
 * \param[in,out]   app: Prepared application and its shared publication word.
 * \param[out]      destination: Independent reader storage, unchanged when the copy is refused.
 * \return          `0` on success, `BENCH_ERROR_BUSY` on contention or another error.
 */
int32_t bench_snapshot_copy(bench_app_t* app, bench_snapshot_t* destination)
{
    uint64_t now_us = SNAPSHOT_ZERO;
    int64_t clock_us = SNAPSHOT_ZERO;
    int32_t ret = 0;
    bool clock_valid = FALSE;

    /* Ensure reader storage cannot alias either internal view. */
    if ((app == NULL) || (destination == NULL) || (destination == &app->published) ||
        (destination == &app->publication_work))
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* Refuse copies before preparation or after stop admission has closed. */
    if ((ret == 0) &&
        ((app->clock == NULL) || (atomic_load_explicit(&app->copy_admission, memory_order_acquire) == SNAPSHOT_ZERO)))
    {
        ret = BENCH_ERROR_STATE;
    }

    /* Try ownership once and leave the destination intact on failure. */
    if ((ret == 0) && (prv_try_claim(&app->publication_lock_state) == FALSE))
    {
        ret = BENCH_ERROR_BUSY;
    }

    /* The stop request may arrive between the first admission load and the CAS. */
    if (ret == 0)
    {
        if (atomic_load_explicit(&app->copy_admission, memory_order_relaxed) == SNAPSHOT_ZERO)
        {
            ret = BENCH_ERROR_STATE;
        }

        /* The release is required on both paths once ownership was taken. */
        if (ret == 0)
        {
            *destination = app->published;
        }
        atomic_store_explicit(&app->publication_lock_state, BENCH_PUBLICATION_FREE, memory_order_release);
    }

    /* Call only the independently bound clock after releasing shared storage. */
    if (ret == 0)
    {
        clock_us = app->clock(app->clock_context);
        if (clock_us >= SNAPSHOT_ZERO)
        {
            now_us = (uint64_t)clock_us;
            clock_valid = (destination->published_us <= now_us);
        }

        /* Reader-local invalidations change neither phase counts nor shared values. */
        prv_age_sample(destination, app->config, now_us, clock_valid);
        prv_age_diagnostic(destination, app->config, now_us, clock_valid);
    }

    return ret;
}

