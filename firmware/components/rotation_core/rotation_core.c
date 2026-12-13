/**
 * \file            rotation_core.c
 * \brief           Portable fixed-point rotation estimate and motion qualification.
 */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include "rotation_core.h"

#include <stddef.h>
#include <string.h>

/******************************************************************************/
/*                              PRIVATE DEFINES                               */
/******************************************************************************/

/* ---------------------------- SENSOR DEFINES ------------------------------ */

#define SENSOR_COUNTS_PER_TURN INT64_C(4096)    /* Counts per full turn. */
#define SENSOR_HALF_TURN_COUNTS INT32_C(2048)   /* Counts per ambiguous half turn. */
#define MAX_ANGLE_TRANSACTION_US UINT32_C(2000) /* Inclusive measured read-duration limit. */

/* ----------------------------- SCALE DEFINES ------------------------------ */

#define MILLIDEGREES_PER_TURN INT64_C(360000)    /* Millidegrees per full turn. */
#define MICROSECONDS_PER_SECOND INT64_C(1000000) /* Conversion from seconds to microseconds. */
#define VELOCITY_NUMERATOR_SCALE (MILLIDEGREES_PER_TURN * MICROSECONDS_PER_SECOND) /* Count-to-velocity scale. */
#define CENTER_DIVISOR UINT64_C(2) /* Divisor for a window or derivative midpoint. */
#define ROUNDING_STEP INT64_C(1)   /* One integer step when rounding away from zero. */

/* -------------------------- ESTIMATOR STATE DEFINES ------------------------ */

#define EMPTY_COUNT UINT32_C(0)       /* Initial count of samples or window entries. */
#define FIRST_WINDOW_SLOT UINT32_C(0) /* First ring entry. */
#define WINDOW_ADVANCE UINT32_C(1)    /* Ring entries advanced per admitted delta. */
#define RIGHT_ENDPOINT_SLOT                                                                                            \
    (BENCH_ROTATION_MAX_SAMPLE_TIMES - WINDOW_ADVANCE) /* Sample time at the ring's right edge. */
#define EMPTY_TIME UINT64_C(0)                         /* Initial timestamp before an observation. */
#define ZERO_VALUE INT64_C(0)                          /* Zero signed value or quotient remainder. */
#define EMPTY_ANGLE UINT16_C(0)                        /* Initial sensor angle before a sample. */
#define RESET_BYTE ((uint8_t)0)                        /* Zero byte for the fixed-width integer arrays. */
#define DIRECTION_POSITIVE INT32_C(1)                  /* Positive mounting polarity or qualified direction. */
#define DIRECTION_NEGATIVE (-DIRECTION_POSITIVE)       /* Negative mounting polarity or qualified direction. */
#define DIRECTION_UNKNOWN INT32_C(0)                   /* No direction has qualified since reset or stop. */
#define ROTATION_CONTEXT_BUDGET_BYTES UINT32_C(768)    /* Maximum caller-owned context storage. */

/******************************************************************************/
/*                          PRIVATE STATIC ASSERTIONS                         */
/******************************************************************************/

_Static_assert(sizeof(rotation_context_t) <= ROTATION_CONTEXT_BUDGET_BYTES, "Rotation context exceeds its budget");
_Static_assert(RIGHT_ENDPOINT_SLOT == BENCH_ROTATION_MAX_DELTAS, "Velocity ring needs one right endpoint slot");
_Static_assert(UINT16_MAX <= INT64_MAX / MILLIDEGREES_PER_TURN, "Raw angle scale must fit in int64_t");
_Static_assert(INT32_MAX <= INT64_MAX / SENSOR_COUNTS_PER_TURN, "Velocity bound scale must fit in int64_t");
_Static_assert(INT32_MAX <= INT64_MAX / BENCH_ROTATION_MAX_DELTAS, "Window delta sum must fit in int64_t");
_Static_assert(INT32_MIN >= INT64_MIN / BENCH_ROTATION_MAX_DELTAS, "Negative window delta sum must fit in int64_t");
_Static_assert((int64_t)UINT32_MAX <= INT64_MAX / MICROSECONDS_PER_SECOND, "Scaled velocity differences must fit");

/******************************************************************************/
/*                        PRIVATE FUNCTION DEFINITIONS                        */
/******************************************************************************/

/**
 * \brief           Round a signed ratio with a positive denominator.
 * \param[in]       numerator: Signed numerator.
 * \param[in]       denominator: Strictly positive divisor.
 * \return          Nearest integer, with ties away from zero.
 */
static int64_t prv_round_ratio(int64_t numerator, int64_t denominator)
{
    int64_t quotient = numerator / denominator;
    int64_t remainder = numerator % denominator;
    const int64_t magnitude = (remainder < ZERO_VALUE) ? -remainder : remainder;

    /* Compare with half the divisor without doubling the remainder. */
    if (magnitude >= (denominator - magnitude))
    {
        /* A nonzero remainder guarantees that the quotient can move one step. */
        quotient += (remainder < ZERO_VALUE) ? -ROUNDING_STEP : ROUNDING_STEP;
    }

    return quotient;
}

/**
 * \brief           Widen a velocity or rate before taking its magnitude.
 * \param[in]       value: Signed velocity or rate.
 * \return          Nonnegative magnitude, even for the smallest int32_t.
 */
static int64_t prv_magnitude(int32_t value)
{
    const int64_t widened = (int64_t)value;
    const int64_t magnitude = (widened < ZERO_VALUE) ? -widened : widened;

    return magnitude;
}

/**
 * \brief           Check the inclusive quantized delta limit for an elapsed time.
 * \param[in]       config: Profile with a positive representable velocity limit.
 * \param[in]       elapsed_us: Positive interval between two readings.
 * \param[out]      bound: Largest admitted delta magnitude in counts.
 * \return          `0` on success, an error code otherwise.
 */
static int32_t prv_delta_bound(const bench_config_t* config, uint64_t elapsed_us, int32_t* bound)
{
    const int64_t scale = (int64_t)config->max_speed_mdeg_per_second * SENSOR_COUNTS_PER_TURN;
    int64_t product = ZERO_VALUE;
    int64_t counts = ZERO_VALUE;
    int32_t ret = 0;

    /* Check interval and product before converting the time and scaling it. */
    if (elapsed_us == EMPTY_TIME)
    {
        ret = BENCH_ERROR_TIMING;
    }

    /* A valid profile has a positive scale. */
    if ((ret == 0) && (elapsed_us > (uint64_t)(INT64_MAX / scale)))
    {
        ret = BENCH_ERROR_OVERFLOW;
    }

    /* Round the mechanical limit up to cover integer sensor quantization. */
    if (ret == 0)
    {
        product = scale * (int64_t)elapsed_us;
        counts = (product / VELOCITY_NUMERATOR_SCALE) +
                 (((product % VELOCITY_NUMERATOR_SCALE) != ZERO_VALUE) ? ROUNDING_STEP : ZERO_VALUE);

        /* The limit and slack must still leave a unique signed direction. */
        if (counts >= ((int64_t)SENSOR_HALF_TURN_COUNTS - (int64_t)config->delta_slack_counts))
        {
            ret = BENCH_ERROR_RANGE;
        }
        else
        {
            *bound = (int32_t)(counts + (int64_t)config->delta_slack_counts);
        }
    }

    return ret;
}

/**
 * \brief           Check the profile fields used by the rotation estimator.
 * \param[in]       config: Candidate immutable profile.
 * \return          `0` on success, an error code otherwise.
 */
static int32_t prv_validate_config(const bench_config_t* config)
{
    int32_t bound = (int32_t)ZERO_VALUE;
    int32_t ret = 0;

    /* Check nominal timing, window capacity and mounting polarity. */
    if ((config->sample_period_us == EMPTY_COUNT) || (config->sample_period_us > config->sample_max_interval_us) ||
        (config->diagnostic_max_age_us == EMPTY_COUNT) || (config->acceleration_interval_us == EMPTY_COUNT) ||
        (config->acceleration_max_age_us < config->acceleration_interval_us) ||
        (config->speed_window_length == EMPTY_COUNT) || (config->speed_window_length > BENCH_ROTATION_MAX_DELTAS) ||
        ((config->speed_sign != DIRECTION_POSITIVE) && (config->speed_sign != DIRECTION_NEGATIVE)))
    {
        ret = BENCH_ERROR_RANGE;
    }

    /* Check velocity and motion hysteresis and their hold times. */
    if ((ret == 0) && ((config->max_speed_mdeg_per_second > (uint32_t)INT32_MAX) ||
                       (config->stop_threshold_mdeg_per_second == EMPTY_COUNT) ||
                       (config->stop_threshold_mdeg_per_second >= config->resume_threshold_mdeg_per_second) ||
                       (config->resume_threshold_mdeg_per_second > config->max_speed_mdeg_per_second) ||
                       (config->phase_exit_threshold == EMPTY_COUNT) ||
                       (config->phase_exit_threshold >= config->phase_enter_threshold) ||
                       (config->phase_enter_threshold > (uint32_t)INT32_MAX) || (config->stop_hold_us == EMPTY_COUNT) ||
                       (config->phase_hold_us == EMPTY_COUNT)))
    {
        ret = BENCH_ERROR_RANGE;
    }

    /* Bound the maximum accepted intersample angle displacement. */
    if (ret == 0)
    {
        ret = prv_delta_bound(config, (uint64_t)config->sample_max_interval_us, &bound);
    }

    return ret;
}

/**
 * \brief           Verify the current reading, timestamps and magnetic status.
 * \param[in]       context: Initialized estimator.
 * \param[in]       sample: Current raw angle reading.
 * \param[in]       diagnostic: Last magnetic status and optional quality fields.
 * \return          `0` on success, an error code otherwise.
 */
static int32_t prv_validate_sample(const rotation_context_t* context, const sensor_sample_t* sample,
                                   const sensor_diagnostic_t* diagnostic)
{
    const bench_config_t* config = context->config;
    int32_t ret = 0;

    /* Distinguish failed transactions from bad values returned by the sensor. */
    if (sample->valid == FALSE)
    {
        ret = BENCH_ERROR_IO;
    }

    /* Reject out-of-range raw angles before admitting them to the estimator. */
    if ((ret == 0) && (sample->raw_angle >= SENSOR_COUNTS_PER_TURN))
    {
        ret = BENCH_ERROR_RANGE;
    }

    /* Enforce the measured duration independently of the bus API timeout. */
    if ((ret == 0) && (sample->bus_duration_us > MAX_ANGLE_TRANSACTION_US))
    {
        ret = BENCH_ERROR_TIMEOUT;
    }

    /* Once anchored, accept only increasing times within the sample interval. */
    if ((ret == 0) && (context->reference_present == TRUE) &&
        ((sample->sample_us <= context->last_sample_us) ||
         ((sample->sample_us - context->last_sample_us) > (uint64_t)config->sample_max_interval_us)))
    {
        ret = BENCH_ERROR_TIMING;
    }

    /* Qualify motion with fresh, healthy STATUS; quality fields are optional. */
    if ((ret == 0) && ((diagnostic->status_present == FALSE) || (diagnostic->magnet_ok == FALSE) ||
                       (diagnostic->status_time_us > sample->sample_us) ||
                       ((sample->sample_us - diagnostic->status_time_us) > (uint64_t)config->diagnostic_max_age_us)))
    {
        ret = BENCH_ERROR_DIAGNOSTIC;
    }

    return ret;
}

/**
 * \brief           Unwrap the raw difference between two valid angular readings.
 * \param[in]       previous_angle: Prior raw angle.
 * \param[in]       current_angle: Current raw angle.
 * \param[out]      delta: Unique signed delta in counts.
 * \return          `0` on success, an error code otherwise.
 */
static int32_t prv_unwrap_delta(uint16_t previous_angle, uint16_t current_angle, int32_t* delta)
{
    int32_t difference = (int32_t)current_angle - (int32_t)previous_angle;
    int32_t ret = 0;

    /* Reject invalid raw readings and the ambiguous signed half turn. */
    if ((previous_angle >= SENSOR_COUNTS_PER_TURN) || (current_angle >= SENSOR_COUNTS_PER_TURN) ||
        (difference == SENSOR_HALF_TURN_COUNTS) || (difference == -SENSOR_HALF_TURN_COUNTS))
    {
        ret = BENCH_ERROR_RANGE;
    }

    /* Fold the unique shortest displacement into the signed half turn. */
    if (ret == 0)
    {
        if (difference > SENSOR_HALF_TURN_COUNTS)
        {
            difference -= (int32_t)SENSOR_COUNTS_PER_TURN;
        }
        else if (difference < -SENSOR_HALF_TURN_COUNTS)
        {
            difference += (int32_t)SENSOR_COUNTS_PER_TURN;
        }

        *delta = difference;
    }

    return ret;
}

/**
 * \brief           Check a delta against the mechanical domain and position accumulator.
 * \param[in,out]   context: Context whose relative position advances on success.
 * \param[in]       delta: Signed unwrapped sensor counts.
 * \param[in]       elapsed_us: Positive interval between admitted sample dates.
 * \return          `0` on success, an error code otherwise.
 */
static int32_t prv_update_position(rotation_context_t* context, int32_t delta, uint64_t elapsed_us)
{
    int32_t bound = (int32_t)ZERO_VALUE;
    int32_t ret = 0;

    /* Evaluate the quantized count bound for this actual interval. */
    ret = prv_delta_bound(context->config, elapsed_us, &bound);

    /* Reject motion outside the configured domain before accumulating it. */
    if ((ret == 0) && (prv_magnitude(delta) > (int64_t)bound))
    {
        ret = BENCH_ERROR_RANGE;
    }

    /* Check the sign-specific remainder of the signed position domain. */
    if ((ret == 0) && (((delta > ZERO_VALUE) && (context->observed_position_counts > (INT64_MAX - (int64_t)delta))) ||
                       ((delta < ZERO_VALUE) && (context->observed_position_counts < (INT64_MIN - (int64_t)delta)))))
    {
        ret = BENCH_ERROR_OVERFLOW;
    }

    /* Advance relative sensor position without applying mounting polarity. */
    if (ret == 0)
    {
        context->observed_position_counts += (int64_t)delta;
    }

    return ret;
}

/**
 * \brief           Estimate signed velocity from the complete circular window.
 * \param[in]       context: Estimator with a complete window and valid ring indices.
 * \param[out]      result: Destination for the velocity and its center.
 * \return          `0` on success, an error code otherwise.
 */
static int32_t prv_compute_speed(const rotation_context_t* context, rotation_result_t* result)
{
    const bench_config_t* config = context->config;
    const uint64_t right_us = context->sample_times_us[RIGHT_ENDPOINT_SLOT];
    uint64_t left_us = EMPTY_TIME;
    uint64_t elapsed_us = EMPTY_TIME;
    int64_t counts = ZERO_VALUE;
    int64_t speed = ZERO_VALUE;
    const uint32_t length = config->speed_window_length;
    const uint32_t oldest = (context->window_head + BENCH_ROTATION_MAX_DELTAS - length) % BENCH_ROTATION_MAX_DELTAS;
    uint32_t slot = oldest;
    uint32_t index = EMPTY_COUNT;
    int32_t ret = 0;

    /* Read the oldest endpoint and check ordering before subtracting times. */
    left_us = context->sample_times_us[oldest];
    if (right_us <= left_us)
    {
        ret = BENCH_ERROR_TIMING;
    }

    /* Guard the denominator against overflow before converting the elapsed time. */
    if (ret == 0)
    {
        elapsed_us = right_us - left_us;
        if (elapsed_us > (uint64_t)(INT64_MAX / SENSOR_COUNTS_PER_TURN))
        {
            ret = BENCH_ERROR_OVERFLOW;
        }
    }

    /* Sum each qualified interval in the full window, with a fixed maximum count. */
    if (ret == 0)
    {
        for (index = EMPTY_COUNT; (index < length) && (index < BENCH_ROTATION_MAX_DELTAS); ++index)
        {
            counts += (int64_t)context->deltas[slot];
            slot = (slot + WINDOW_ADVANCE) % BENCH_ROTATION_MAX_DELTAS;
        }

        /* The window sum fits in int64_t; check its scale product separately. */
        if ((counts < (INT64_MIN / VELOCITY_NUMERATOR_SCALE)) || (counts > (INT64_MAX / VELOCITY_NUMERATOR_SCALE)))
        {
            ret = BENCH_ERROR_OVERFLOW;
        }
    }

    /* Convert counts using elapsed time, then apply the mounting sign once. */
    if (ret == 0)
    {
        speed = prv_round_ratio(counts * VELOCITY_NUMERATOR_SCALE, (int64_t)elapsed_us * SENSOR_COUNTS_PER_TURN);
        if (config->speed_sign == DIRECTION_NEGATIVE)
        {
            /* The divisor is at least one full turn in counts, so negation is safe. */
            speed = -speed;
        }

        /* Check destination width before the separately configured domain. */
        if ((speed < INT32_MIN) || (speed > INT32_MAX))
        {
            ret = BENCH_ERROR_OVERFLOW;
        }
    }

    /* A quantized delta may be admitted but cannot exceed the velocity domain. */
    if ((ret == 0) && (prv_magnitude((int32_t)speed) > (int64_t)config->max_speed_mdeg_per_second))
    {
        ret = BENCH_ERROR_RANGE;
    }

    /* Publish the measured speed at the midpoint of its real time window. */
    if (ret == 0)
    {
        result->speed_mdeg_per_second = (int32_t)speed;
        result->speed_center_us = left_us + (elapsed_us / CENTER_DIVISOR);
        result->speed_valid = TRUE;
    }

    return ret;
}

/**
 * \brief           Append one admitted delta and update velocity when the window fills.
 * \param[in,out]   context: Estimator with the previous admitted sample.
 * \param[in]       delta: Delta in counts since the previous sample.
 * \param[in]       sample_us: Current sample completion time.
 * \param[out]      result: Destination for a complete velocity estimate.
 * \return          `0` on success, an error code otherwise.
 */
static int32_t prv_update_speed(rotation_context_t* context, int32_t delta, uint64_t sample_us,
                                rotation_result_t* result)
{
    const uint32_t length = context->config->speed_window_length;
    const uint32_t slot = context->window_head;
    int32_t ret = 0;

    /* Check the ring indices before writing an interval. */
    if ((slot >= BENCH_ROTATION_MAX_DELTAS) || (context->window_count > length))
    {
        ret = BENCH_ERROR_STATE;
    }

    /* Store each delta with its left endpoint; one separate slot holds the right endpoint. */
    if (ret == 0)
    {
        context->sample_times_us[slot] = context->last_sample_us;
        context->deltas[slot] = delta;
        context->sample_times_us[RIGHT_ENDPOINT_SLOT] = sample_us;
        context->window_head = (slot + WINDOW_ADVANCE) % BENCH_ROTATION_MAX_DELTAS;
        if (context->window_count < length)
        {
            ++context->window_count;
        }
    }

    /* Publish only after accumulating the full configured number of deltas. */
    if ((ret == 0) && (context->window_count == length))
    {
        ret = prv_compute_speed(context, result);
    }

    return ret;
}

/**
 * \brief           Discard acceleration history and pending motion proof.
 * \param[in,out]   context: Estimator starting a new derivative segment.
 */
static void prv_clear_acceleration(rotation_context_t* context)
{
    /* Remove any reference or proof from the old segment. */
    context->acceleration_reference_center_us = EMPTY_TIME;
    context->last_acceleration_center_us = EMPTY_TIME;
    context->acceleration_reference_speed = (int32_t)ZERO_VALUE;
    context->last_acceleration = (int32_t)ZERO_VALUE;
    context->magnitude_change_rate = (int32_t)ZERO_VALUE;
    context->acceleration_reference_present = FALSE;
    context->last_acceleration_valid = FALSE;
    context->phase_evidence_new = FALSE;
    context->phase_candidate_present = FALSE;
}

/**
 * \brief           Reset acceleration freshness and movement qualification on expiry.
 * \param[in,out]   context: Estimator holding the previous acceleration.
 * \param[in]       now_us: Most recent admitted acquisition time.
 */
static void prv_expire_acceleration(rotation_context_t* context, uint64_t now_us)
{
    /* An estimate ages from its center, independently of when it was published. */
    if ((context->last_acceleration_valid == TRUE) &&
        ((now_us - context->last_acceleration_center_us) > (uint64_t)context->config->acceleration_max_age_us))
    {
        context->last_acceleration_valid = FALSE;
        context->phase_evidence_new = FALSE;
        context->phase_candidate_present = FALSE;

        /* Stop and inversion have their own state independent of a retained proof. */
        if ((context->phase != BENCH_PHASE_STOPPED) && (context->phase != BENCH_PHASE_REVERSING))
        {
            context->phase = BENCH_PHASE_WARMUP;
        }
    }
}

/**
 * \brief           Save the current velocity as the reference for a later derivative.
 * \param[in,out]   context: Estimator receiving the new reference.
 * \param[in]       result: Current valid velocity estimate.
 */
static void prv_anchor_acceleration(rotation_context_t* context, const rotation_result_t* result)
{
    /* Save both the value and its original center for the next derivative. */
    context->acceleration_reference_speed = result->speed_mdeg_per_second;
    context->acceleration_reference_center_us = result->speed_center_us;
    context->acceleration_reference_present = TRUE;
}

/**
 * \brief           Compute signed acceleration and rate of change of velocity magnitude.
 * \param[in,out]   context: Estimator holding the prior reference.
 * \param[in]       elapsed_us: Positive time between velocity centers within the profile limit.
 * \param[in]       result: Current valid velocity estimate.
 * \return          `0` on success, an error code otherwise.
 */
static int32_t prv_compute_acceleration(rotation_context_t* context, uint64_t elapsed_us,
                                        const rotation_result_t* result)
{
    const int64_t difference = (int64_t)result->speed_mdeg_per_second - (int64_t)context->acceleration_reference_speed;
    const int64_t magnitude_difference =
        prv_magnitude(result->speed_mdeg_per_second) - prv_magnitude(context->acceleration_reference_speed);
    const int64_t acceleration = prv_round_ratio(difference * MICROSECONDS_PER_SECOND, (int64_t)elapsed_us);
    const int64_t rate = prv_round_ratio(magnitude_difference * MICROSECONDS_PER_SECOND, (int64_t)elapsed_us);
    int32_t ret = 0;

    /* Both scaled differences fit by construction; check the signed result widths before narrowing. */
    if ((acceleration < INT32_MIN) || (acceleration > INT32_MAX) || (rate < INT32_MIN) || (rate > INT32_MAX))
    {
        ret = BENCH_ERROR_OVERFLOW;
    }

    /* Store both rates and their common center before replacing the velocity reference. */
    if (ret == 0)
    {
        context->last_acceleration = (int32_t)acceleration;
        context->last_acceleration_center_us =
            context->acceleration_reference_center_us + (elapsed_us / CENTER_DIVISOR);
        context->magnitude_change_rate = (int32_t)rate;
        context->last_acceleration_valid = TRUE;
        context->phase_evidence_new = TRUE;
        prv_anchor_acceleration(context, result);
    }

    return ret;
}

/**
 * \brief           Accumulate a suitably spaced pair of velocity estimates.
 * \param[in,out]   context: Estimator receiving a reference or a new acceleration.
 * \param[in]       result: Current valid velocity estimate.
 * \return          `0` on success, an error code otherwise.
 */
static int32_t prv_update_acceleration(rotation_context_t* context, const rotation_result_t* result)
{
    uint64_t elapsed_us = EMPTY_TIME;
    int32_t ret = 0;

    /* Anchor the first eligible velocity with its center date. */
    if (context->acceleration_reference_present == FALSE)
    {
        prv_anchor_acceleration(context, result);
    }
    /* Check center ordering before subtraction, then apply the maximum age. */
    else if (ret == 0)
    {
        if (result->speed_center_us <= context->acceleration_reference_center_us)
        {
            ret = BENCH_ERROR_TIMING;
        }
        else
        {
            elapsed_us = result->speed_center_us - context->acceleration_reference_center_us;
            if (elapsed_us > (uint64_t)context->config->acceleration_max_age_us)
            {
                ret = BENCH_ERROR_TIMING;
            }
        }
    }

    /* Consecutive centers below the configured separation retain the current reference. */
    if ((ret == 0) && (elapsed_us >= (uint64_t)context->config->acceleration_interval_us))
    {
        ret = prv_compute_acceleration(context, elapsed_us, result);
    }

    return ret;
}

/**
 * \brief           Qualify a stop and enforce the separate resume threshold.
 * \param[in,out]   context: Estimator containing the current stop history.
 * \param[in]       now_us: Current acquisition time.
 * \param[in]       magnitude: Current velocity magnitude.
 */
static void prv_qualify_stop(rotation_context_t* context, uint64_t now_us, int64_t magnitude)
{
    const bench_config_t* config = context->config;

    /* Keep a confirmed stop until the measured velocity reaches the resume threshold. */
    if (context->phase == BENCH_PHASE_STOPPED)
    {
        if (magnitude >= (int64_t)config->resume_threshold_mdeg_per_second)
        {
            prv_clear_acceleration(context);
            context->phase = BENCH_PHASE_WARMUP;
        }
    }
    /* Break the stop candidate unless consecutive valid velocities are strictly below the low threshold. */
    else if (magnitude >= (int64_t)config->stop_threshold_mdeg_per_second)
    {
        context->stop_candidate_present = FALSE;
    }
    else if (context->stop_candidate_present == FALSE)
    {
        context->stop_candidate_since_us = now_us;
        context->stop_candidate_present = TRUE;
    }
    else if ((now_us - context->stop_candidate_since_us) >= (uint64_t)config->stop_hold_us)
    {
        /* Stopping during reversal restarts the derivative without traversing the reversal. */
        if (context->reversal_pending == TRUE)
        {
            prv_clear_acceleration(context);
        }

        /* Stop takes priority over motion proofs and establishes a new direction segment. */
        context->phase = BENCH_PHASE_STOPPED;
        context->last_direction = DIRECTION_UNKNOWN;
        context->stop_candidate_present = FALSE;
        context->phase_candidate_present = FALSE;
        context->reversal_pending = FALSE;
    }
}

/**
 * \brief           Detect a reversal between two qualified directions.
 * \param[in,out]   context: Estimator holding the prior qualified direction.
 * \param[in]       speed: Current signed velocity.
 * \param[in]       magnitude: Current velocity magnitude.
 */
static void prv_qualify_direction(rotation_context_t* context, int32_t speed, int64_t magnitude)
{
    const int32_t direction = (speed < ZERO_VALUE) ? DIRECTION_NEGATIVE : DIRECTION_POSITIVE;

    /* Only velocities at the resume threshold or above can qualify a direction. */
    if ((context->phase != BENCH_PHASE_STOPPED) &&
        (magnitude >= (int64_t)context->config->resume_threshold_mdeg_per_second))
    {
        /* A contrary qualified direction starts a reference segment in the new direction. */
        if ((context->last_direction != DIRECTION_UNKNOWN) && (context->last_direction != direction))
        {
            prv_clear_acceleration(context);
            context->phase = BENCH_PHASE_REVERSING;
            context->reversal_pending = TRUE;
        }

        context->last_direction = direction;
    }
}

/**
 * \brief           Qualify a movement phase using one new magnitude-rate proof.
 * \param[in,out]   context: Estimator holding the last proof and candidate history.
 */
static void prv_qualify_phase(rotation_context_t* context)
{
    const bench_config_t* config = context->config;
    const uint64_t proof_us = context->last_acceleration_center_us;
    const int32_t enter = (int32_t)config->phase_enter_threshold;
    const int32_t exit = (int32_t)config->phase_exit_threshold;
    const int32_t rate = context->magnitude_change_rate;
    uint32_t candidate = BENCH_PHASE_WARMUP;

    /* Determine which regime the new proof supports. Intermediate bands propose none. */
    if (rate >= enter)
    {
        candidate = BENCH_PHASE_ACCELERATING;
    }
    else if (rate <= -enter)
    {
        candidate = BENCH_PHASE_DECELERATING;
    }
    else if (prv_magnitude(rate) <= (int64_t)exit)
    {
        candidate = BENCH_PHASE_STEADY;
    }

    /* A fresh eligible derivative completes reversal; it can begin a motion candidate. */
    if (context->reversal_pending == TRUE)
    {
        context->reversal_pending = FALSE;
        context->phase = BENCH_PHASE_WARMUP;
    }

    /* Exit a qualified trend at its inner threshold, returning directly in the stable band. */
    if (((context->phase == BENCH_PHASE_ACCELERATING) && (rate <= exit)) ||
        ((context->phase == BENCH_PHASE_DECELERATING) && (rate >= -exit)))
    {
        context->phase = (candidate == BENCH_PHASE_STEADY) ? BENCH_PHASE_STEADY : BENCH_PHASE_WARMUP;
    }

    /* Confirm a new phase using only coherent proofs and their original center dates. */
    if ((candidate == BENCH_PHASE_WARMUP) || (candidate == context->phase))
    {
        context->phase_candidate_present = FALSE;
    }
    else if ((context->phase_candidate_present == FALSE) || (context->phase_candidate != candidate))
    {
        context->phase_candidate = candidate;
        context->phase_candidate_since_us = proof_us;
        context->phase_candidate_present = TRUE;
    }
    else if ((proof_us - context->phase_candidate_since_us) >= (uint64_t)config->phase_hold_us)
    {
        context->phase = candidate;
        context->phase_candidate_present = FALSE;
    }
}

/**
 * \brief           Update derivative observability and qualify the current speed regime.
 * \param[in,out]   context: Estimator holding the current valid velocity and phase history.
 * \param[in]       now_us: Current acquisition time.
 * \param[in,out]   result: Current velocity estimate, updated with a fresh or retained acceleration.
 * \return          `0` on success, an error code otherwise.
 */
static int32_t prv_classify_motion(rotation_context_t* context, uint64_t now_us, rotation_result_t* result)
{
    const int64_t magnitude = prv_magnitude(result->speed_mdeg_per_second);
    int32_t ret = 0;

    /* Determine stops, restarts and reversals before calculating acceleration. */
    if (ret == 0)
    {
        prv_qualify_stop(context, now_us, magnitude);
        prv_qualify_direction(context, result->speed_mdeg_per_second, magnitude);
        prv_expire_acceleration(context, now_us);
    }

    /* A pending reversal must use two qualified velocities of the same direction. */
    if ((ret == 0) && ((context->reversal_pending == FALSE) ||
                       (magnitude >= (int64_t)context->config->resume_threshold_mdeg_per_second)))
    {
        ret = prv_update_acceleration(context, result);
    }

    /* Reject an already stale estimate before publishing it or using it as a proof. */
    if (ret == 0)
    {
        prv_expire_acceleration(context, now_us);
        if (context->last_acceleration_valid == TRUE)
        {
            /* Retention preserves both the measurement and its center without adding evidence. */
            result->acceleration_mdeg_per_second_squared = context->last_acceleration;
            result->acceleration_center_us = context->last_acceleration_center_us;
            result->acceleration_updated = context->phase_evidence_new;
            result->acceleration_valid = TRUE;

            /* A confirmed stop still allows an observable acceleration. */
            if ((context->phase_evidence_new == TRUE) && (context->phase != BENCH_PHASE_STOPPED))
            {
                prv_qualify_phase(context);
            }
        }
    }

    return ret;
}

/**
 * \brief           Process an acquisition and advance estimator history on the valid path.
 * \param[in,out]   context: Initialized estimator.
 * \param[in]       sample: Current raw angle reading.
 * \param[in]       diagnostic: Recent magnetic status.
 * \param[in,out]   result: Result with blank derivative fields and the current raw angle.
 * \return          `0` on success, an error code otherwise.
 */
static int32_t prv_process_sample(rotation_context_t* context, const sensor_sample_t* sample,
                                  const sensor_diagnostic_t* diagnostic, rotation_result_t* result)
{
    int32_t delta = (int32_t)ZERO_VALUE;
    int32_t ret = 0;

    /* Admit data only after checking the read, status and sample interval. */
    ret = prv_validate_sample(context, sample, diagnostic);

    /* A continuous pair yields a unique wrapped delta only after the first reference. */
    if ((ret == 0) && (context->reference_present == TRUE))
    {
        ret = prv_unwrap_delta(context->last_angle, sample->raw_angle, &delta);
    }

    /* Verify the elapsed-time displacement bound and cumulative position. */
    if ((ret == 0) && (context->reference_present == TRUE))
    {
        ret = prv_update_position(context, delta, sample->sample_us - context->last_sample_us);
    }

    /* Advance the window and calculate velocity when completely filled. */
    if ((ret == 0) && (context->reference_present == TRUE))
    {
        ret = prv_update_speed(context, delta, sample->sample_us, result);
    }

    /* Commit the admitted reference, including a time of zero. */
    if (ret == 0)
    {
        context->last_angle = sample->raw_angle;
        context->last_sample_us = sample->sample_us;
        context->sample_times_us[RIGHT_ENDPOINT_SLOT] = sample->sample_us;
        context->reference_present = TRUE;
        context->phase_evidence_new = FALSE;

        /* Invalid history begins anew in warmup on the first admitted reference. */
        if (result->speed_valid == FALSE)
        {
            context->phase = BENCH_PHASE_WARMUP;
        }
    }

    /* Update derivative and phase state only with a full velocity estimate. */
    if ((ret == 0) && (result->speed_valid == TRUE))
    {
        ret = prv_classify_motion(context, sample->sample_us, result);
    }

    return ret;
}

/******************************************************************************/
/*                        PUBLIC FUNCTION DEFINITIONS                         */
/******************************************************************************/

/**
 * \brief           Initialize a caller-owned estimator for a session.
 * \param[out]      context: Writable context, unchanged on error.
 * \param[in]       config: Immutable profile that must outlive use of the context.
 * \return          `0` on success, an error code otherwise.
 */
int32_t rotation_init(rotation_context_t* context, const bench_config_t* config)
{
    int32_t ret = 0;

    /* Reject absent storage or configuration before dereferencing either. */
    if ((context == NULL) || (config == NULL))
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* Validate the borrowed configuration before mutating caller-owned storage. */
    if (ret == 0)
    {
        ret = prv_validate_config(config);
    }

    /* Prepare an empty estimator after all checks succeed. */
    if (ret == 0)
    {
        context->config = config;
        rotation_reset(context);
    }

    return ret;
}

/**
 * \brief           Clear the rotation history and preserve the configuration link.
 * \param[in,out]   context: Caller-owned context, or `NULL` for no operation.
 */
void rotation_reset(rotation_context_t* context)
{
    /* Reset the fixed-size history without allocating or touching the configuration. */
    if (context != NULL)
    {
        (void)memset(context->sample_times_us, RESET_BYTE, sizeof(context->sample_times_us));
        (void)memset(context->deltas, RESET_BYTE, sizeof(context->deltas));
        context->last_sample_us = EMPTY_TIME;
        context->observed_position_counts = ZERO_VALUE;
        context->last_angle = EMPTY_ANGLE;
        context->window_head = FIRST_WINDOW_SLOT;
        context->window_count = EMPTY_COUNT;
        context->reference_present = FALSE;

        /* Clear derivative, stop, reversal and motion qualification state. */
        prv_clear_acceleration(context);
        context->stop_candidate_since_us = EMPTY_TIME;
        context->phase_candidate_since_us = EMPTY_TIME;
        context->last_direction = DIRECTION_UNKNOWN;
        context->phase = BENCH_PHASE_WARMUP;
        context->phase_candidate = BENCH_PHASE_WARMUP;
        context->stop_candidate_present = FALSE;
        context->reversal_pending = FALSE;
    }
}

/**
 * \brief           Estimate rotation from a raw sample and magnetic diagnostic.
 * \param[in,out]   context: Initialized estimator owned by the acquisition task.
 * \param[in]       sample: Current angle sample, read only during this call.
 * \param[in]       diagnostic: Magnetic status, read only during this call.
 * \param[out]      result: Caller-owned result storage separate from configuration, context and inputs.
 * \return          `0` on success, an error code otherwise.
 */
int32_t rotation_process(rotation_context_t* context, const sensor_sample_t* sample,
                         const sensor_diagnostic_t* diagnostic, rotation_result_t* result)
{
    rotation_result_t estimate = {.phase = BENCH_PHASE_INVALID};
    int32_t ret = 0;

    /* Make any available output invalid before checking the rest of the API. */
    if (result != NULL)
    {
        *result = estimate;
    }

    /* Reject missing pointers without touching the estimator. */
    if ((ret == 0) && ((context == NULL) || (sample == NULL) || (diagnostic == NULL) || (result == NULL)))
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* Require a successfully initialized context with a live borrowed profile. */
    if ((ret == 0) && (context->config == NULL))
    {
        ret = BENCH_ERROR_STATE;
    }

    /* Capture the raw angle separately from all derivative admission and calculation. */
    if (ret == 0)
    {
        if ((sample->valid == TRUE) && (sample->raw_angle < SENSOR_COUNTS_PER_TURN))
        {
            estimate.angle_mdeg =
                (uint32_t)prv_round_ratio((int64_t)sample->raw_angle * MILLIDEGREES_PER_TURN, SENSOR_COUNTS_PER_TURN);
            estimate.angle_valid = TRUE;
        }

        /* Publish a complete estimate only after every derivative check succeeds. */
        ret = prv_process_sample(context, sample, diagnostic, &estimate);
        if (ret == 0)
        {
            estimate.phase = context->phase;
            *result = estimate;
        }
        else
        {
            /* Preserve only the current raw angle and cut continuity on any estimation fault. */
            result->angle_valid = estimate.angle_valid;
            result->angle_mdeg = estimate.angle_mdeg;
            rotation_reset(context);
            context->phase = BENCH_PHASE_INVALID;
        }
    }

    return ret;
}

