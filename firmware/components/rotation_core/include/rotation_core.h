/**
 * \file            rotation_core.h
 * \brief           Portable fixed-point rotation estimator interface.
 */

#ifndef ROTATION_CORE_H
#define ROTATION_CORE_H /* Rotation estimator header guard. */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include "bench_types.h"

/******************************************************************************/
/*                               PUBLIC DEFINES                               */
/******************************************************************************/

/* -------------------------- WINDOW CAPACITY DEFINES ----------------------- */

#define BENCH_ROTATION_MAX_DELTAS ((uint32_t)32)       /* Maximum number of velocity deltas. */
#define BENCH_ROTATION_MAX_SAMPLE_TIMES ((uint32_t)33) /* Maximum number of velocity sample times. */

/******************************************************************************/
/*                                PUBLIC TYPES                                */
/******************************************************************************/

/**
 * \brief           Caller-owned storage for one rotation estimator.
 *
 * Zero-initialize before first use or initialize successfully through rotation_init.
 * Only the acquisition owner may mutate this storage through the rotation API.
 */
typedef struct rotation_context
{
    const bench_config_t* config;                              /*!< Borrowed immutable session configuration. */
    uint64_t sample_times_us[BENCH_ROTATION_MAX_SAMPLE_TIMES]; /*!< Window endpoint times in microseconds. */
    uint64_t last_sample_us;                                   /*!< Time of the latest admitted sample. */
    uint64_t acceleration_reference_center_us;                 /*!< Center of the velocity reference. */
    uint64_t last_acceleration_center_us;                      /*!< Center of the last acceleration. */
    uint64_t stop_candidate_since_us;                          /*!< First acquisition time of the stop candidate. */
    uint64_t phase_candidate_since_us;                         /*!< Center of the first proof of the phase candidate. */
    int64_t observed_position_counts;                          /*!< Accumulated position since the reference. */
    int32_t deltas[BENCH_ROTATION_MAX_DELTAS];                 /*!< Unwrapped interval displacements in counts. */
    int32_t acceleration_reference_speed;                      /*!< Velocity reference in millidegrees per second. */
    int32_t last_acceleration;                                 /*!< Last signed angular acceleration. */
    int32_t magnitude_change_rate;                             /*!< Rate of change of velocity magnitude. */
    int32_t last_direction;                                    /*!< Last direction qualified by the resume threshold. */
    uint32_t window_head;                                      /*!< Next insertion slot of the velocity ring. */
    uint32_t window_count;                                     /*!< Number of available velocity deltas. */
    uint32_t phase;                                            /*!< Current BENCH_PHASE code. */
    uint32_t phase_candidate;                                  /*!< Candidate motion phase code. */
    uint16_t last_angle;                                       /*!< Angle of the latest admitted sample. */
    bool reference_present;                                    /*!< At least one sample was admitted since reset. */
    bool acceleration_reference_present;                       /*!< A velocity reference is available. */
    bool last_acceleration_valid; /*!< Last acceleration was available at the latest call. */
    bool phase_evidence_new;      /*!< This call computed a fresh acceleration. */
    bool stop_candidate_present;  /*!< A stop confirmation is in progress. */
    bool phase_candidate_present; /*!< A motion phase confirmation is in progress. */
    bool reversal_pending;        /*!< Two velocities in the qualified direction are needed. */
} rotation_context_t;

/******************************************************************************/
/*                         PUBLIC FUNCTION PROTOTYPES                         */
/******************************************************************************/

#if defined(__cplusplus) /* C linkage for C++ consumers. */
extern "C"
{
#endif /* defined(__cplusplus) */

int32_t rotation_init(rotation_context_t* context, const bench_config_t* config);
void rotation_reset(rotation_context_t* context);
int32_t rotation_process(rotation_context_t* context, const sensor_sample_t* sample,
                         const sensor_diagnostic_t* diagnostic, rotation_result_t* result);

#if defined(__cplusplus) /* Close C linkage for C++ consumers. */
}
#endif /* defined(__cplusplus) */

#endif /* ROTATION_CORE_H */

