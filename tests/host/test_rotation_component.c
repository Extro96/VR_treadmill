/**
 * \file            test_rotation_component.c
 * \brief           Deterministic developer tests for the portable rotation estimator.
 */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#if defined(NDEBUG) /* Keep the test assertions active in release host builds. */
#undef NDEBUG
#endif /* defined(NDEBUG) */

#include <assert.h>
#include <inttypes.h>
#include <stddef.h>
#include <stdio.h>

#include "rotation_core.h"

/******************************************************************************/
/*                              PRIVATE DEFINES                               */
/******************************************************************************/

/* ---------------------------- HOST TEST DEFINES --------------------------- */

#define SUCCESS INT32_C(0)                 /* Successful component operation. */
#define ORIGIN_US UINT64_C(0)              /* Valid first sample time. */
#define ORIGIN_ANGLE UINT16_C(0)           /* Sensor angle at the start of a turn. */
#define ORIGIN_POSITION INT64_C(0)         /* Position after a reset. */
#define FIRST_INDEX UINT32_C(0)            /* First fixture array index. */
#define SINGLE_DELTA_WINDOW UINT32_C(1)    /* Smallest permitted velocity window. */
#define POSITIVE_SIGN INT32_C(1)           /* Native mounting polarity. */
#define NEGATIVE_SIGN (-POSITIVE_SIGN)     /* Reversed mounting polarity. */
#define TURN_COUNTS INT32_C(4096)          /* Counts in one sensor turn. */
#define INITIAL_ANGLE UINT16_C(1000)       /* Raw angle away from the zero crossing. */
#define INITIAL_ANGLE_MDEG UINT32_C(87891) /* Rounded millidegrees for the initial angle. */
#define STEP_COUNT INT32_C(1)              /* One sensor count. */
#define STEP_TIME_US UINT64_C(1)           /* Smallest clock advance. */

/* ---------------------------- D-10 PROFILE DEFINES ------------------------ */

#define SAMPLE_PERIOD_US UINT32_C(10000)          /* Nominal 100 Hz sample period. */
#define SAMPLE_MAX_INTERVAL_US UINT32_C(20000)    /* Inclusive admitted intersample interval. */
#define DIAGNOSTIC_MAX_AGE_US UINT32_C(250000)    /* Inclusive STATUS freshness limit. */
#define TRANSACTION_LIMIT_US UINT32_C(2000)       /* Inclusive measured duration limit. */
#define WINDOW_LENGTH UINT32_C(8)                 /* Nominal velocity window length. */
#define ACCELERATION_INTERVAL_US UINT32_C(100000) /* Minimum spacing of nominal velocity centers. */
#define ACCELERATION_MAX_AGE_US UINT32_C(250000)  /* Maximum acceleration age from the center. */
#define MAX_SPEED INT32_C(3600000)                /* Maximum angular speed magnitude. */
#define STOP_THRESHOLD UINT32_C(3000)             /* Exclusive stop threshold. */
#define RESUME_THRESHOLD UINT32_C(6000)           /* Inclusive resume threshold. */
#define PHASE_ENTER UINT32_C(60000)               /* Threshold for a candidate change of speed. */
#define PHASE_EXIT UINT32_C(30000)                /* Threshold for the stable band. */
#define STOP_HOLD_US UINT32_C(200000)             /* Nominal stop confirmation time. */
#define PHASE_HOLD_US UINT32_C(100000)            /* Nominal motion confirmation time. */
#define INITIAL_SLACK UINT16_C(0)                 /* No slack beyond sensor quantization. */

/* ------------------------- NUMERICAL FIXTURE DEFINES ---------------------- */

#define WRAP_REFERENCE_ANGLE UINT16_C(4092)  /* Reference four counts before the sensor wraps. */
#define WRAP_REFERENCE_MDEG UINT32_C(359648) /* Rounded angle at the wrap reference. */
#define WRAP_DELTA INT32_C(12)               /* Step that crosses the turn on the first interval. */
#define IRREGULAR_CENTER_US UINT64_C(40000)  /* Floor of half the first full window's 80,001 us. */
#define IRREGULAR_SPEED INT32_C(105467)      /* Rounded speed over 96 counts and 80,001 us. */
#define RING_TRAVERSAL_LENGTH (BENCH_ROTATION_MAX_DELTAS + BENCH_ROTATION_MAX_DELTAS) /* Traverse the ring twice. */
#define REGULAR_SPEED INT32_C(105469)                /* Rounded speed over 96 counts and 80,000 us. */
#define REGULAR_HALF_WINDOW_US UINT64_C(40000)       /* Half the nominal full velocity window span. */
#define EMPTY_WINDOW_LENGTH UINT32_C(0)              /* Invalid velocity window size. */
#define MAX_SLACK UINT16_C(2047)                     /* Count slack that leaves no room for the quantized delta. */
#define MAX_ACCEPTED_DELTA INT32_C(410)              /* Ceiling of the nominal 409.6-count mechanical limit. */
#define AMBIGUOUS_DELTA INT32_C(2048)                /* Exactly half the sensor turn. */
#define TIE_INTERVAL_US UINT64_C(250)                /* One count over this interval gives 351562.5 mdeg/s. */
#define TIE_ROUNDED_SPEED INT32_C(351563)            /* Positive half-speed rounded away from zero. */
#define REFERENCE_SPEED_DELTA INT32_C(10)            /* Nominal delta giving 87891 mdeg/s. */
#define HIGHER_SPEED_DELTA INT32_C(20)               /* Nominal delta giving 175781 mdeg/s. */
#define HIGH_SPEED_DELTA INT32_C(30)                 /* Nominal delta giving 263672 mdeg/s. */
#define FASTER_SPEED_DELTA INT32_C(40)               /* Nominal delta giving 351563 mdeg/s. */
#define FIRST_ACCELERATION_US UINT64_C(110000)       /* Sample time of the first eligible nominal derivative. */
#define FIRST_ACCELERATION_CENTER_US UINT64_C(55000) /* Midpoint of 5,000 us and 105,000 us. */
#define FIRST_ACCELERATION INT32_C(878900)           /* Change of 87890 mdeg/s over 100,000 us. */
#define SHORT_HOLD_US UINT32_C(20000)                /* Hold length for the directed phase fixture. */
#define NO_STEP INT32_C(0)                           /* Stationary reading. */
#define SMALL_NONZERO_STEP INT32_C(2)                /* Qualified low-speed sample in the motion fixture. */
#define STALE_CHECK_STEP_US UINT64_C(5000)           /* Move from the last nominal tick to the expiry boundary. */
#define MIDPOINT_DIVISOR UINT64_C(2)                 /* Divisor converting a duration into its half span. */
#define REVERSAL_TIMING_CASES UINT32_C(2) /* Inclusive reversal reference limit and one microsecond beyond. */

/******************************************************************************/
/*                               PRIVATE TYPES                                */
/******************************************************************************/

/**
 * \brief           One row of the phase and acceleration visibility fixture.
 */
typedef struct phase_case
{
    int32_t delta;           /*!< Change of raw angle in counts. */
    uint32_t expected_phase; /*!< Expected output phase at the new acquisition. */
    bool acceleration_valid; /*!< Whether the acceleration is observable after this step. */
} phase_case_t;

/******************************************************************************/
/*                             PRIVATE VARIABLES                              */
/******************************************************************************/

/**
 * \brief           Nominal D-10 synthetic configuration of the estimator.
 */
static const bench_config_t initial_config = {
    .sample_period_us = SAMPLE_PERIOD_US,
    .sample_max_interval_us = SAMPLE_MAX_INTERVAL_US,
    .diagnostic_max_age_us = DIAGNOSTIC_MAX_AGE_US,
    .speed_window_length = WINDOW_LENGTH,
    .acceleration_interval_us = ACCELERATION_INTERVAL_US,
    .acceleration_max_age_us = ACCELERATION_MAX_AGE_US,
    .max_speed_mdeg_per_second = (uint32_t)MAX_SPEED,
    .stop_threshold_mdeg_per_second = STOP_THRESHOLD,
    .resume_threshold_mdeg_per_second = RESUME_THRESHOLD,
    .phase_enter_threshold = PHASE_ENTER,
    .phase_exit_threshold = PHASE_EXIT,
    .stop_hold_us = STOP_HOLD_US,
    .phase_hold_us = PHASE_HOLD_US,
    .speed_sign = POSITIVE_SIGN,
    .delta_slack_counts = INITIAL_SLACK,
};

/******************************************************************************/
/*                        PRIVATE FUNCTION DEFINITIONS                        */
/******************************************************************************/

/**
 * \brief           Update a fixture angle modulo a full sensor turn.
 * \param[in]       angle: Prior fixture angle.
 * \param[in]       delta: Fixture displacement less than one full turn in magnitude.
 * \return          Raw angle after stepping through the sensor counts.
 */
static uint16_t prv_step_angle(uint16_t angle, int32_t delta)
{
    const uint16_t next_angle = (uint16_t)(((int32_t)angle + delta + TURN_COUNTS) % TURN_COUNTS);

    return next_angle;
}

/**
 * \brief           Call the core with fresh magnetic status and an allowed transaction duration.
 * \param[in,out]   context: Context of the fixture.
 * \param[in]       sample_us: Acquisition time of the fixture sample.
 * \param[in]       angle: Fixture angle.
 * \param[out]      result: Rotation estimate.
 * \return          `0` on success, an error code returned by the estimator otherwise.
 */
static int32_t prv_feed(rotation_context_t* context, uint64_t sample_us, uint16_t angle, rotation_result_t* result)
{
    const sensor_sample_t sample = {
        .sample_us = sample_us,
        .bus_duration_us = TRANSACTION_LIMIT_US,
        .raw_angle = angle,
        .valid = TRUE,
    };
    const sensor_diagnostic_t diagnostic = {
        .status_time_us = sample_us,
        .status_present = TRUE,
        .magnet_ok = TRUE,
    };
    int32_t ret = 0;

    /* Exercise the normal API on a fully admitted reading. */
    ret = rotation_process(context, &sample, &diagnostic, result);

    return ret;
}

/**
 * \brief           Check error handling before initialization and invalid profile rollback.
 */
static void prv_test_config_and_reset(void)
{
    rotation_context_t context = {.config = NULL};
    bench_config_t config = initial_config;
    rotation_result_t result = {.phase = BENCH_PHASE_STEADY};

    /* Require initialization, then accept time zero and report no derivative. */
    assert(prv_feed(&context, ORIGIN_US, INITIAL_ANGLE, &result) == BENCH_ERROR_STATE);
    assert(result.phase == BENCH_PHASE_INVALID);
    assert(result.angle_valid == FALSE);
    assert(rotation_init(&context, &initial_config) == SUCCESS);
    assert(prv_feed(&context, ORIGIN_US, INITIAL_ANGLE, &result) == SUCCESS);
    assert(result.phase == BENCH_PHASE_WARMUP);
    assert(result.angle_valid == TRUE);
    assert(result.angle_mdeg == INITIAL_ANGLE_MDEG);
    assert(result.speed_valid == FALSE);

    /* Reject invalid capacity, time limits and a bound that reaches the half turn. */
    config.speed_window_length = EMPTY_WINDOW_LENGTH;
    assert(rotation_init(&context, &config) == BENCH_ERROR_RANGE);
    config.speed_window_length = BENCH_ROTATION_MAX_DELTAS + SINGLE_DELTA_WINDOW;
    assert(rotation_init(&context, &config) == BENCH_ERROR_RANGE);
    config.speed_window_length = BENCH_ROTATION_MAX_DELTAS;
    config.acceleration_max_age_us = ACCELERATION_INTERVAL_US - (uint32_t)STEP_TIME_US;
    assert(rotation_init(&context, &config) == BENCH_ERROR_RANGE);
    config.acceleration_max_age_us = ACCELERATION_MAX_AGE_US;
    config.delta_slack_counts = MAX_SLACK;
    assert(rotation_init(&context, &config) == BENCH_ERROR_RANGE);

    /* Failed initialization retains configuration and the reference. */
    assert(context.config == &initial_config);
    assert(context.reference_present == TRUE);
    assert(context.last_angle == INITIAL_ANGLE);

    /* Reset retains the configuration, erases the observed position and accepts null. */
    rotation_reset(&context);
    rotation_reset(NULL);
    assert(context.config == &initial_config);
    assert(context.reference_present == FALSE);
    assert(context.observed_position_counts == ORIGIN_POSITION);
    assert(context.phase == BENCH_PHASE_WARMUP);
}

/**
 * \brief           Check turn wrapping, mounting sign, window fill and irregular motion dates.
 */
static void prv_test_speed_window(void)
{
    static const uint64_t intervals[] = {
        SAMPLE_PERIOD_US,
        SAMPLE_PERIOD_US + STEP_TIME_US,
        SAMPLE_PERIOD_US - STEP_TIME_US,
        SAMPLE_PERIOD_US,
        SAMPLE_PERIOD_US,
        SAMPLE_PERIOD_US + STEP_TIME_US,
        SAMPLE_PERIOD_US - STEP_TIME_US,
        SAMPLE_PERIOD_US + STEP_TIME_US,
    };
    rotation_context_t forward = {.config = NULL};
    rotation_context_t inverted = {.config = NULL};
    bench_config_t inverted_config = initial_config;
    rotation_result_t result = {.phase = BENCH_PHASE_INVALID};
    rotation_result_t inverted_result = {.phase = BENCH_PHASE_INVALID};
    uint64_t now_us = ORIGIN_US;
    uint32_t index = FIRST_INDEX;
    uint16_t angle = WRAP_REFERENCE_ANGLE;

    /* Two simultaneous instances see the same raw angle with opposite mounting signs. */
    inverted_config.speed_sign = NEGATIVE_SIGN;
    assert(rotation_init(&forward, &initial_config) == SUCCESS);
    assert(rotation_init(&inverted, &inverted_config) == SUCCESS);
    assert(prv_feed(&forward, now_us, angle, &result) == SUCCESS);
    assert(result.angle_mdeg == WRAP_REFERENCE_MDEG);
    assert(prv_feed(&inverted, now_us, angle, &inverted_result) == SUCCESS);

    /* Check no partial-window estimate, then compare the first eight deltas to a numerical reference. */
    for (index = FIRST_INDEX; index < (sizeof(intervals) / sizeof(*intervals)); ++index)
    {
        now_us += intervals[index];
        angle = prv_step_angle(angle, WRAP_DELTA);
        assert(prv_feed(&forward, now_us, angle, &result) == SUCCESS);
        assert(prv_feed(&inverted, now_us, angle, &inverted_result) == SUCCESS);
        assert(result.speed_valid == ((index + SINGLE_DELTA_WINDOW) == WINDOW_LENGTH));
        assert(inverted_result.speed_valid == result.speed_valid);
    }

    assert(result.speed_mdeg_per_second == IRREGULAR_SPEED);
    assert(result.speed_center_us == IRREGULAR_CENTER_US);
    assert(inverted_result.speed_mdeg_per_second == -IRREGULAR_SPEED);

    /* Drive enough samples that both velocity ring indices wrap more than once. */
    for (index = FIRST_INDEX; index < RING_TRAVERSAL_LENGTH; ++index)
    {
        now_us += SAMPLE_PERIOD_US;
        angle = prv_step_angle(angle, WRAP_DELTA);
        assert(prv_feed(&forward, now_us, angle, &result) == SUCCESS);
    }

    assert(result.speed_valid == TRUE);
    assert(result.speed_mdeg_per_second == REGULAR_SPEED);
    assert(result.speed_center_us == (now_us - REGULAR_HALF_WINDOW_US));
}

/**
 * \brief           Check count-bound rounding and confirm that a timing or domain fault rebases.
 */
static void prv_test_admission_and_rebase(void)
{
    rotation_context_t context = {.config = NULL};
    rotation_result_t result = {.phase = BENCH_PHASE_INVALID};
    sensor_sample_t sample = {
        .sample_us = DIAGNOSTIC_MAX_AGE_US,
        .bus_duration_us = TRANSACTION_LIMIT_US,
        .raw_angle = INITIAL_ANGLE,
        .valid = TRUE,
    };
    sensor_diagnostic_t diagnostic = {
        .status_time_us = ORIGIN_US,
        .status_present = TRUE,
        .magnet_ok = TRUE,
    };

    /* STATUS and duration at both inclusive limits qualify the first raw angle. */
    assert(rotation_init(&context, &initial_config) == SUCCESS);
    assert(rotation_process(&context, &sample, &diagnostic, &result) == SUCCESS);

    /* Status one microsecond too old rejects motion but preserves the raw angle. */
    sample.sample_us += STEP_TIME_US;
    assert(rotation_process(&context, &sample, &diagnostic, &result) == BENCH_ERROR_DIAGNOSTIC);
    assert(result.angle_valid == TRUE);
    assert(result.speed_valid == FALSE);
    assert(result.acceleration_valid == FALSE);
    assert(result.acceleration_updated == FALSE);
    assert(result.phase == BENCH_PHASE_INVALID);
    assert(context.reference_present == FALSE);

    /* A displaced angle after a fault establishes a new origin without testing the broken interval. */
    sample.raw_angle = prv_step_angle(sample.raw_angle, AMBIGUOUS_DELTA);
    assert(prv_feed(&context, sample.sample_us, sample.raw_angle, &result) == SUCCESS);
    assert(result.phase == BENCH_PHASE_WARMUP);
    assert(context.observed_position_counts == ORIGIN_POSITION);

    /* A ceiling of 409.6 counts admits 410 while the full velocity window is still empty. */
    sample.sample_us += SAMPLE_PERIOD_US;
    sample.raw_angle = prv_step_angle(sample.raw_angle, MAX_ACCEPTED_DELTA);
    assert(prv_feed(&context, sample.sample_us, sample.raw_angle, &result) == SUCCESS);
    assert(context.observed_position_counts == MAX_ACCEPTED_DELTA);
    assert(result.speed_valid == FALSE);

    /* A count above that limit invalidates the estimator. */
    sample.sample_us += SAMPLE_PERIOD_US;
    sample.raw_angle = prv_step_angle(sample.raw_angle, MAX_ACCEPTED_DELTA + STEP_COUNT);
    assert(prv_feed(&context, sample.sample_us, sample.raw_angle, &result) == BENCH_ERROR_RANGE);
    assert(result.angle_valid == TRUE);
    assert(result.phase == BENCH_PHASE_INVALID);

    /* A true half turn and a repeated timestamp are distinct faults after re-anchoring. */
    assert(prv_feed(&context, sample.sample_us, sample.raw_angle, &result) == SUCCESS);
    sample.sample_us += SAMPLE_PERIOD_US;
    sample.raw_angle = prv_step_angle(sample.raw_angle, -AMBIGUOUS_DELTA);
    assert(prv_feed(&context, sample.sample_us, sample.raw_angle, &result) == BENCH_ERROR_RANGE);
    assert(prv_feed(&context, sample.sample_us, sample.raw_angle, &result) == SUCCESS);
    assert(prv_feed(&context, sample.sample_us, sample.raw_angle, &result) == BENCH_ERROR_TIMING);
}

/**
 * \brief           Check tie rounding in both directions and midpoint near the largest timestamp.
 */
static void prv_test_signed_ties(void)
{
    rotation_context_t context = {.config = NULL};
    bench_config_t config = initial_config;
    rotation_result_t result = {.phase = BENCH_PHASE_INVALID};
    const uint64_t left_us = UINT64_MAX - TIE_INTERVAL_US;
    const uint16_t last_count = prv_step_angle(ORIGIN_ANGLE, -STEP_COUNT);

    /* Check negative one-count wrap and a signed half-unit near the integer time limit. */
    config.speed_window_length = SINGLE_DELTA_WINDOW;
    assert(rotation_init(&context, &config) == SUCCESS);
    assert(prv_feed(&context, left_us, ORIGIN_ANGLE, &result) == SUCCESS);
    assert(prv_feed(&context, UINT64_MAX, last_count, &result) == SUCCESS);
    assert(result.speed_valid == TRUE);
    assert(result.speed_mdeg_per_second == -TIE_ROUNDED_SPEED);
    assert(result.speed_center_us == (UINT64_MAX - (TIE_INTERVAL_US / MIDPOINT_DIVISOR)));

    /* The same half-unit in the opposite turn crossing rounds in the positive direction. */
    rotation_reset(&context);
    assert(prv_feed(&context, left_us, last_count, &result) == SUCCESS);
    assert(prv_feed(&context, UINT64_MAX, ORIGIN_ANGLE, &result) == SUCCESS);
    assert(result.speed_mdeg_per_second == TIE_ROUNDED_SPEED);
}

/**
 * \brief           Check acceleration reference dates, retention and precise freshness expiry.
 */
static void prv_test_acceleration_age(void)
{
    rotation_context_t context = {.config = NULL};
    bench_config_t config = initial_config;
    rotation_result_t result = {.phase = BENCH_PHASE_INVALID};
    uint64_t now_us = ORIGIN_US;
    uint16_t angle = ORIGIN_ANGLE;

    /* Shorten the velocity window so the derivative centers have simple exact references. */
    config.speed_window_length = SINGLE_DELTA_WINDOW;
    config.acceleration_max_age_us = ACCELERATION_INTERVAL_US;
    assert(rotation_init(&context, &config) == SUCCESS);
    assert(prv_feed(&context, now_us, angle, &result) == SUCCESS);

    /* Samples before the minimum center separation can only establish a reference. */
    for (now_us = SAMPLE_PERIOD_US; now_us < FIRST_ACCELERATION_US; now_us += SAMPLE_PERIOD_US)
    {
        angle = prv_step_angle(angle, REFERENCE_SPEED_DELTA);
        assert(prv_feed(&context, now_us, angle, &result) == SUCCESS);
        assert(result.acceleration_valid == FALSE);
    }

    /* The first fresh derivative is centered midway between the velocity centers. */
    angle = prv_step_angle(angle, HIGHER_SPEED_DELTA);
    assert(prv_feed(&context, now_us, angle, &result) == SUCCESS);
    assert(result.acceleration_valid == TRUE);
    assert(result.acceleration_updated == TRUE);
    assert(result.acceleration_center_us == FIRST_ACCELERATION_CENTER_US);
    assert(result.acceleration_mdeg_per_second_squared == FIRST_ACCELERATION);
    assert(result.phase == BENCH_PHASE_WARMUP);

    /* Once computed, the value and center are retained without advancing phase confirmation. */
    for (now_us += SAMPLE_PERIOD_US; now_us < (FIRST_ACCELERATION_CENTER_US + ACCELERATION_INTERVAL_US);
         now_us += SAMPLE_PERIOD_US)
    {
        angle = prv_step_angle(angle, HIGHER_SPEED_DELTA);
        assert(prv_feed(&context, now_us, angle, &result) == SUCCESS);
        assert(result.acceleration_valid == TRUE);
        assert(result.acceleration_updated == FALSE);
        assert(result.acceleration_center_us == FIRST_ACCELERATION_CENTER_US);
        assert(result.acceleration_mdeg_per_second_squared == FIRST_ACCELERATION);
        assert(result.phase == BENCH_PHASE_WARMUP);
    }

    /* The original center admits the inclusive maximum age and rejects one microsecond more. */
    now_us -= STALE_CHECK_STEP_US;
    assert(now_us == (FIRST_ACCELERATION_CENTER_US + ACCELERATION_INTERVAL_US));
    assert(prv_feed(&context, now_us, angle, &result) == SUCCESS);
    assert(result.acceleration_valid == TRUE);
    assert(result.acceleration_updated == FALSE);
    assert(prv_feed(&context, now_us + STEP_TIME_US, angle, &result) == SUCCESS);
    assert(result.acceleration_valid == FALSE);
    assert(result.acceleration_updated == FALSE);
    assert(result.phase == BENCH_PHASE_WARMUP);
}

/**
 * \brief           Check stop priority, resumptions, reversal and magnitude-based motion phases.
 */
static void prv_test_motion_phases(void)
{
    static const phase_case_t cases[] = {
        {.delta = NO_STEP, .expected_phase = BENCH_PHASE_WARMUP, .acceleration_valid = FALSE},
        {.delta = NO_STEP, .expected_phase = BENCH_PHASE_WARMUP, .acceleration_valid = TRUE},
        {.delta = NO_STEP, .expected_phase = BENCH_PHASE_STOPPED, .acceleration_valid = TRUE},
        {.delta = STEP_COUNT, .expected_phase = BENCH_PHASE_WARMUP, .acceleration_valid = FALSE},
        {.delta = REFERENCE_SPEED_DELTA, .expected_phase = BENCH_PHASE_WARMUP, .acceleration_valid = TRUE},
        {.delta = HIGHER_SPEED_DELTA, .expected_phase = BENCH_PHASE_WARMUP, .acceleration_valid = TRUE},
        {.delta = HIGH_SPEED_DELTA, .expected_phase = BENCH_PHASE_ACCELERATING, .acceleration_valid = TRUE},
        {.delta = HIGH_SPEED_DELTA, .expected_phase = BENCH_PHASE_STEADY, .acceleration_valid = TRUE},
        {.delta = HIGHER_SPEED_DELTA, .expected_phase = BENCH_PHASE_STEADY, .acceleration_valid = TRUE},
        {.delta = REFERENCE_SPEED_DELTA, .expected_phase = BENCH_PHASE_STEADY, .acceleration_valid = TRUE},
        {.delta = SMALL_NONZERO_STEP, .expected_phase = BENCH_PHASE_DECELERATING, .acceleration_valid = TRUE},
        {.delta = -REFERENCE_SPEED_DELTA, .expected_phase = BENCH_PHASE_REVERSING, .acceleration_valid = FALSE},
        {.delta = NO_STEP, .expected_phase = BENCH_PHASE_REVERSING, .acceleration_valid = FALSE},
        {.delta = -HIGHER_SPEED_DELTA, .expected_phase = BENCH_PHASE_WARMUP, .acceleration_valid = TRUE},
        {.delta = -HIGH_SPEED_DELTA, .expected_phase = BENCH_PHASE_WARMUP, .acceleration_valid = TRUE},
        {.delta = -FASTER_SPEED_DELTA, .expected_phase = BENCH_PHASE_ACCELERATING, .acceleration_valid = TRUE},
    };
    rotation_context_t context = {.config = NULL};
    bench_config_t config = initial_config;
    rotation_result_t result = {.phase = BENCH_PHASE_INVALID};
    uint64_t now_us = ORIGIN_US;
    uint32_t index = FIRST_INDEX;
    uint16_t angle = INITIAL_ANGLE;

    /* Apply a shorter synthetic hold to exercise the same state machine in few samples. */
    config.speed_window_length = SINGLE_DELTA_WINDOW;
    config.acceleration_interval_us = SAMPLE_PERIOD_US;
    config.stop_hold_us = SHORT_HOLD_US;
    config.phase_hold_us = SHORT_HOLD_US;
    assert(rotation_init(&context, &config) == SUCCESS);
    assert(prv_feed(&context, now_us, angle, &result) == SUCCESS);

    /* Verify every observed phase and derivative, including unqualified speed during reversal. */
    for (index = FIRST_INDEX; index < (sizeof(cases) / sizeof(*cases)); ++index)
    {
        now_us += SAMPLE_PERIOD_US;
        angle = prv_step_angle(angle, cases[index].delta);
        assert(prv_feed(&context, now_us, angle, &result) == SUCCESS);
        assert(result.speed_valid == TRUE);
        assert(result.phase == cases[index].expected_phase);
        assert(result.acceleration_valid == cases[index].acceleration_valid);
    }

    /* Increasing speed in reverse is classified as accelerating despite the negative signed derivative. */
    assert(result.acceleration_mdeg_per_second_squared < SUCCESS);
    assert(context.magnitude_change_rate > (int32_t)PHASE_ENTER);
}

/**
 * \brief           Check the exact upper center interval for a pending reversal.
 */
static void prv_test_reversal_timing(void)
{
    rotation_context_t context = {.config = NULL};
    bench_config_t config = initial_config;
    rotation_result_t result = {.phase = BENCH_PHASE_INVALID};
    uint64_t now_us = ORIGIN_US;
    uint32_t fixture = FIRST_INDEX;
    uint16_t angle = INITIAL_ANGLE;

    /* A qualification after one slow reading can hit or just exceed the last allowed center. */
    config.speed_window_length = SINGLE_DELTA_WINDOW;
    config.acceleration_interval_us = SAMPLE_PERIOD_US;
    config.acceleration_max_age_us = SAMPLE_MAX_INTERVAL_US;

    for (fixture = FIRST_INDEX; fixture < REVERSAL_TIMING_CASES; ++fixture)
    {
        /* Establish a positive direction and then set the reversal reference with a negative velocity. */
        now_us = ORIGIN_US;
        angle = INITIAL_ANGLE;
        assert(rotation_init(&context, &config) == SUCCESS);
        assert(prv_feed(&context, now_us, angle, &result) == SUCCESS);
        now_us += SAMPLE_PERIOD_US;
        angle = prv_step_angle(angle, REFERENCE_SPEED_DELTA);
        assert(prv_feed(&context, now_us, angle, &result) == SUCCESS);
        now_us += SAMPLE_PERIOD_US;
        angle = prv_step_angle(angle, -REFERENCE_SPEED_DELTA);
        assert(prv_feed(&context, now_us, angle, &result) == SUCCESS);
        assert(result.phase == BENCH_PHASE_REVERSING);

        /* The unqualified zero velocity leaves the original reversal reference in place. */
        now_us += SAMPLE_PERIOD_US;
        assert(prv_feed(&context, now_us, angle, &result) == SUCCESS);
        assert(result.phase == BENCH_PHASE_REVERSING);
        assert(result.acceleration_valid == FALSE);

        /* Adding two microseconds to the sample moves its center by one microsecond. */
        now_us += SAMPLE_PERIOD_US + ((uint64_t)fixture * MIDPOINT_DIVISOR);
        angle = prv_step_angle(angle, -HIGHER_SPEED_DELTA);
        if (fixture == FIRST_INDEX)
        {
            assert(prv_feed(&context, now_us, angle, &result) == SUCCESS);
            assert(result.phase == BENCH_PHASE_WARMUP);
            assert(result.acceleration_updated == TRUE);
        }
        else
        {
            assert(prv_feed(&context, now_us, angle, &result) == BENCH_ERROR_TIMING);
            assert(result.phase == BENCH_PHASE_INVALID);
            assert(result.angle_valid == TRUE);
            assert(result.speed_valid == FALSE);
            assert(result.acceleration_valid == FALSE);
        }
    }
}
/******************************************************************************/
/*                        PUBLIC FUNCTION DEFINITIONS                         */
/******************************************************************************/

/**
 * \brief           Run the portable rotation component tests.
 * \return          `0` when every component fixture passes.
 */
int32_t main(void)
{
    int32_t ret = 0;

    /* Run all assertions and report the measured context size for this ABI. */
    if (ret == 0)
    {
        prv_test_config_and_reset();
        prv_test_speed_window();
        prv_test_admission_and_rebase();
        prv_test_signed_ties();
        prv_test_acceleration_age();
        prv_test_motion_phases();
        prv_test_reversal_timing();
        (void)printf("rotation_context_t: %" PRIu32 " bytes\n", (uint32_t)sizeof(rotation_context_t));
    }

    return ret;
}

