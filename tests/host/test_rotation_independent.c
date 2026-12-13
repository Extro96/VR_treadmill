/**
 * \file            test_rotation_independent.c
 * \brief           Independent reference traces and boundary tests for the rotation core.
 */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include <inttypes.h>
#include <stdio.h>

#include "rotation_core.h"

/******************************************************************************/
/*                              PRIVATE DEFINES                               */
/******************************************************************************/

/* --------------------------- TEST HARNESS DEFINES ------------------------- */

#define ZERO (0)                  /* Empty value or origin. */
#define ONE (1)                   /* Unit or one past a limit. */
#define TWO (2)                   /* Number of directions or acceleration steps. */
#define THREE (3)                 /* Displacement used to test checked addition. */
#define TEST_FAILURE ((int32_t)1) /* At least one test assertion failed. */
#define COUNT_OF(values) ((uint32_t)(sizeof(values) / sizeof((values)[ZERO])))  /* Fixed fixture length. */
#define CHECK(condition) prv_check((condition), #condition, (uint32_t)__LINE__) /* Always active assertion. */
#define CONTEXT_BUDGET ((uint32_t)768)                                          /* Reserved context bytes in D-12. */

/* --------------------------- INITIAL PROFILE DEFINES ---------------------- */

#define SAMPLE_PERIOD_US ((uint32_t)10000)                  /* Nominal acquisition period. */
#define SAMPLE_MAX_US ((uint32_t)20000)                     /* Maximum accepted sample interval. */
#define READ_MAX_US ((uint32_t)2000)                        /* Inclusive transaction duration bound. */
#define BUS_TIMEOUT_US ((uint32_t)1000)                     /* Timeout passed to the bus port. */
#define BUS_CLOCK_HZ ((uint32_t)400000)                     /* Initial bus frequency. */
#define SDA_PIN ((uint32_t)21)                              /* Candidate data pin. */
#define SCL_PIN ((uint32_t)22)                              /* Candidate clock pin. */
#define DIAGNOSTIC_PERIOD_US ((uint32_t)100000)             /* Diagnostic cycle. */
#define DIAGNOSTIC_MAX_US ((uint32_t)250000)                /* Magnetic status freshness bound. */
#define INITIAL_WINDOW ((uint32_t)8)                        /* Number of deltas in the full velocity window. */
#define INITIAL_ACCELERATION_INTERVAL_US ((uint32_t)100000) /* Initial derivative interval. */
#define INITIAL_ACCELERATION_MAX_US ((uint32_t)250000)      /* Initial derivative freshness bound. */
#define INITIAL_SPEED_MAX ((uint32_t)3600000)               /* Synthetic domain of ten turns per second. */
#define INITIAL_STOP_SPEED ((uint32_t)3000)                 /* Initial stop threshold. */
#define INITIAL_RESUME_SPEED ((uint32_t)6000)               /* Initial restart and direction threshold. */
#define INITIAL_PHASE_ENTER ((uint32_t)60000)               /* Initial phase entry magnitude rate. */
#define INITIAL_PHASE_EXIT ((uint32_t)30000)                /* Initial phase exit magnitude rate. */
#define INITIAL_STOP_HOLD_US ((uint32_t)200000)             /* Initial stop confirmation delay. */
#define INITIAL_PHASE_HOLD_US ((uint32_t)100000)            /* Initial phase confirmation delay. */
#define MOUNT_POSITIVE ((int32_t)1)                         /* Positive mounting orientation. */
#define MOUNT_NEGATIVE ((int32_t) - 1)                      /* Negative mounting orientation. */

/* -------------------------- NUMERIC FIXTURE DEFINES ----------------------- */

#define RAW_TURN ((int32_t)4096)                           /* Number of raw positions per turn. */
#define RAW_LAST ((uint16_t)4095)                          /* Largest raw angle. */
#define RAW_HALF_TURN ((uint16_t)2048)                     /* Unresolvable half-turn magnitude. */
#define RAW_ANGLE_TIE ((uint16_t)32)                       /* Raw angle mapping to 2812.5 mdeg. */
#define ANGLE_TIE_ROUNDED ((uint32_t)2813)                 /* Angle rounded away from zero at a tie. */
#define RING_DELTA ((int32_t)7)                            /* Nominal displacement per ring interval. */
#define FIRST_RING_SPEED ((int32_t)59875)                  /* 218 counts in 320000 us. */
#define FULL_RING_SPEED ((int32_t)61523)                   /* 224 counts in 320000 us. */
#define WRAPPED_RING_SPEED ((int32_t)61798)                /* 225 counts in 320000 us. */
#define LIMIT_DELTA ((uint16_t)820)                        /* Ceil of 819.2 counts at the initial maximum interval. */
#define LIMIT_PROFILE_INTERVAL_US ((uint32_t)49975)        /* Last interval with a ceil of at most 2047. */
#define ROUND_SPEED_INTERVAL_US ((uint32_t)250000)         /* Interval giving speed 2812.5 for eight counts. */
#define ROUND_SPEED_DELTA ((uint16_t)8)                    /* Displacement reaching a signed half-millidegree tie. */
#define ROUND_SPEED_VALUE ((int32_t)2813)                  /* Speed magnitude after the signed tie. */
#define ROUND_ACCELERATION_INTERVAL_US ((uint32_t)2000000) /* Interval yielding half-unit acceleration steps. */
#define ROUND_ACCELERATION_DELTA ((uint16_t)64)            /* Displacement giving a speed of 2812.5 before rounding. */
#define ROUND_ACCELERATION_VALUE ((int32_t)1407)           /* Round of 2813 / 2. */
#define ROUND_PROFILE_SPEED_MAX ((uint32_t)80000)          /* Unambiguous domain over two seconds. */
#define RAPID_INTERVAL_US ((uint32_t)1000)                 /* Interval used to provoke derivative overflow. */
#define RAPID_DELTA ((uint16_t)40)                         /* Admitted displacement below the initial speed limit. */
#define TIMESTAMP_HEADROOM_US ((uint64_t)100000)           /* Space for uneven points near UINT64_MAX. */
#define SEED_TIME_US ((uint64_t)500000)                    /* Nonzero time with room for stale status. */

/* ---------------------------- MOTION TRACE DEFINES ------------------------ */

#define MOTION_PERIOD_US ((uint32_t)15625)                          /* Exactly 5625 mdeg/s per raw count. */
#define MOTION_SPEED_UNIT ((int32_t)5625)                           /* Speed for one count over one motion interval. */
#define MOTION_STOP_SPEED ((uint32_t)(TWO * MOTION_SPEED_UNIT))     /* Exclusive lower threshold. */
#define MOTION_RESUME_SPEED ((uint32_t)(THREE * MOTION_SPEED_UNIT)) /* Inclusive upper threshold. */
#define MOTION_ACCELERATION_INTERVAL_US ((uint32_t)(TWO * MOTION_PERIOD_US)) /* Two speed centers. */
#define MOTION_ACCELERATION_MAX_US ((uint32_t)80000)      /* Keeps regular proofs fresh through intervening reads. */
#define MOTION_ONE_STEP_RATE ((int32_t)180000)            /* Change of one speed unit across two intervals. */
#define MOTION_EXIT_RATE ((uint32_t)MOTION_ONE_STEP_RATE) /* Inclusive stable band. */
#define MOTION_ENTER_RATE ((uint32_t)(THREE * MOTION_ONE_STEP_RATE))   /* Inclusive entry magnitude. */
#define MOTION_STOP_DURATION_US ((uint32_t)(THREE * MOTION_PERIOD_US)) /* Three intervals to confirm stop. */
#define MOTION_PHASE_DURATION_US MOTION_PERIOD_US /* One sample interval, shorter than two proof centers. */
#define MOTION_LIMIT_AGE_US ((uint32_t)54688)     /* Age of the first proof at the second proof acquisition. */
#define SPEED_CENTER_OFFSET_US ((uint64_t)7813)   /* Sample age of a speed center at the regular cadence. */
#define MOTION_STARTING_DELTA ((int32_t)10)       /* Starting displacement in the ramp fixture. */

/* --------------------------- IRREGULAR TRACE DEFINES ---------------------- */

#define UNEVEN_ORIGIN_RAW (4094)       /* Raw acquisition angle in the irregular trace. */
#define UNEVEN_ORIGIN_ANGLE (359824)   /* Rationally rounded angular reference. */
#define UNEVEN_WRAP_TIME_US (10001)    /* Acquisition offset in the irregular trace. */
#define UNEVEN_WRAP_TRAVEL (3)         /* Cumulative displacement across the wrap. */
#define UNEVEN_WRAP_ANGLE (88)         /* Rationally rounded angular reference. */
#define UNEVEN_SECOND_TIME_US (19999)  /* Acquisition offset in the irregular trace. */
#define UNEVEN_SECOND_RAW (6)          /* Raw acquisition angle in the irregular trace. */
#define UNEVEN_SECOND_TRAVEL (8)       /* Cumulative displacement across the wrap. */
#define UNEVEN_SECOND_ANGLE (527)      /* Rationally rounded angular reference. */
#define UNEVEN_THIRD_TIME_US (30001)   /* Acquisition offset in the irregular trace. */
#define UNEVEN_THIRD_RAW (8)           /* Raw acquisition angle in the irregular trace. */
#define UNEVEN_THIRD_TRAVEL (10)       /* Cumulative displacement across the wrap. */
#define UNEVEN_THIRD_ANGLE (703)       /* Rationally rounded angular reference. */
#define UNEVEN_FOURTH_TIME_US (40333)  /* Acquisition offset in the irregular trace. */
#define UNEVEN_FOURTH_RAW (16)         /* Raw acquisition angle in the irregular trace. */
#define UNEVEN_FOURTH_TRAVEL (18)      /* Cumulative displacement across the wrap. */
#define UNEVEN_FOURTH_ANGLE (1406)     /* Rationally rounded angular reference. */
#define UNEVEN_FIFTH_TIME_US (49622)   /* Acquisition offset in the irregular trace. */
#define UNEVEN_FIFTH_RAW (19)          /* Raw acquisition angle in the irregular trace. */
#define UNEVEN_FIFTH_TRAVEL (21)       /* Cumulative displacement across the wrap. */
#define UNEVEN_FIFTH_ANGLE (1670)      /* Rationally rounded angular reference. */
#define UNEVEN_SIXTH_TIME_US (61555)   /* Acquisition offset in the irregular trace. */
#define UNEVEN_SIXTH_RAW (28)          /* Raw acquisition angle in the irregular trace. */
#define UNEVEN_SIXTH_TRAVEL (30)       /* Cumulative displacement across the wrap. */
#define UNEVEN_SIXTH_ANGLE (2461)      /* Rationally rounded angular reference. */
#define UNEVEN_SEVENTH_TIME_US (69998) /* Acquisition offset in the irregular trace. */
#define UNEVEN_SEVENTH_TRAVEL (34)     /* Cumulative displacement across the wrap. */
#define UNEVEN_FULL_TIME_US (80555)    /* Acquisition offset in the irregular trace. */
#define UNEVEN_FULL_RAW (38)           /* Raw acquisition angle in the irregular trace. */
#define UNEVEN_FULL_TRAVEL (40)        /* Cumulative displacement across the wrap. */
#define UNEVEN_FULL_ANGLE (3340)       /* Rationally rounded angular reference. */
#define UNEVEN_FULL_SPEED (43643)      /* Rounded speed for 40 counts over 80555 us. */
#define UNEVEN_FULL_CENTER_US (40277)  /* Velocity window midpoint, floored. */
#define UNEVEN_ROLL_TIME_US (90006)    /* Acquisition offset in the irregular trace. */
#define UNEVEN_ROLL_RAW (59)           /* Raw acquisition angle in the irregular trace. */
#define UNEVEN_ROLL_TRAVEL (61)        /* Cumulative displacement across the wrap. */
#define UNEVEN_ROLL_ANGLE (5186)       /* Rationally rounded angular reference. */
#define UNEVEN_ROLL_SPEED (63717)      /* Rounded speed for 58 counts over 80005 us. */
#define UNEVEN_ROLL_CENTER_US (50003)  /* Velocity window midpoint, floored. */

/* ----------------------- RAMP DISPLACEMENT DEFINES ------------------------ */

#define RAMP_INCREMENT_FOUR (4)  /* Extra displacement for this ramp speed level. */
#define RAMP_INCREMENT_SIX (6)   /* Extra displacement for this ramp speed level. */
#define RAMP_INCREMENT_SEVEN (7) /* Extra displacement for this ramp speed level. */
#define RAMP_INCREMENT_EIGHT (8) /* Extra displacement for this ramp speed level. */
#define RAMP_INCREMENT_NINE (9)  /* Extra displacement for this ramp speed level. */
#define RAMP_INCREMENT_TEN (10)  /* Extra displacement for this ramp speed level. */

/* --------------------------- DERIVATIVE ORACLE DEFINES -------------------- */

#define IRREGULAR_DERIVATIVE_INTERVAL_US ((uint32_t)15000)       /* Minimum center separation for this fixture. */
#define IRREGULAR_REPLAY_INDEX ((uint32_t)4)                     /* Read still within the reference hold interval. */
#define IRREGULAR_LAST_DERIVATIVE_INDEX ((uint32_t)5)            /* Last new proof in the uneven fixture. */
#define IRREGULAR_FIRST_ACCELERATION_CENTER_US ((uint64_t)15000) /* Midpoint of 5000 and 25000 us. */
#define IRREGULAR_FIRST_ACCELERATION ((int32_t) - 439500)        /* (17575 - 26365) mdeg/s over 20000 us. */
#define IRREGULAR_LAST_ACCELERATION_CENTER_US ((uint64_t)34988)  /* Floored midpoint of 25000 and 44977 us. */
#define IRREGULAR_LAST_ACCELERATION ((int32_t)541122)            /* (28385 - 17575) mdeg/s over 19977 us. */
#define RAMP_PROOF_READS ((uint32_t)5) /* Acquisitions required for the first confirmed ramp. */

/* ----------------------- IRREGULAR PHASE HOLD DEFINES --------------------- */

#define CENTER_HOLD_US ((uint32_t)36000)              /* Between the second acquisition and proof center separations. */
#define CENTER_HOLD_LONG_SAMPLE_US ((uint32_t)22000)  /* Irregular interval before the second proof. */
#define CENTER_HOLD_LONG_DELTA ((uint16_t)25)         /* Displacement reaching the second proof's slope. */
#define CENTER_HOLD_THIRD_DELTA ((uint16_t)22)        /* Displacement reaching the third proof's slope. */
#define CENTER_HOLD_FIRST_PROOF_US ((uint64_t)23437)  /* Center of first proof. */
#define CENTER_HOLD_SECOND_PROOF_US ((uint64_t)56281) /* Center of second proof. */
#define CENTER_HOLD_THIRD_PROOF_US ((uint64_t)90718)  /* Center of third proof. */

/* -------------------------- TABLE INITIALIZER DEFINES --------------------- */

#define NUMERIC_POINT(at, raw, position, angle, speed, center) /* Rational endpoint oracle. */                         \
    {                                                                                                                  \
        .offset_us = (at),                                                                                             \
        .raw_angle = (raw),                                                                                            \
        .cumulative = (position),                                                                                      \
        .angle_mdeg = (angle),                                                                                         \
        .speed_mdeg_per_second = (speed),                                                                              \
        .center_offset_us = (center),                                                                                  \
    }

#define MOTION_POINT(increment, change, phase_value, is_fresh, is_valid) /* Expected phase and derivative. */          \
    {                                                                                                                  \
        .delta_from_start = (increment),                                                                               \
        .rate_units = (change),                                                                                        \
        .phase = (phase_value),                                                                                        \
        .updated = (is_fresh),                                                                                         \
        .valid = (is_valid),                                                                                           \
    }

/******************************************************************************/
/*                               PRIVATE TYPES                                */
/******************************************************************************/

/**
 * \brief           Raw acquisition with independent physical expectations.
 */
typedef struct numeric_point
{
    uint64_t offset_us;            /*!< Acquisition time from fixture origin. */
    uint64_t center_offset_us;     /*!< Expected velocity center from fixture origin. */
    uint32_t angle_mdeg;           /*!< Expected angle independent of mounting. */
    int32_t speed_mdeg_per_second; /*!< Expected velocity for positive mounting. */
    int32_t cumulative;            /*!< Expected displacement in sensor counts. */
    uint16_t raw_angle;            /*!< Raw angle at acquisition. */
} numeric_point_t;

/**
 * \brief           Exact cadence motion point and expected proof behavior.
 */
typedef struct motion_point
{
    uint32_t phase;           /*!< Expected classification. */
    int32_t delta_from_start; /*!< Displacement increment from the initial ramp displacement. */
    int32_t rate_units;       /*!< Expected derivative in units of MOTION_ONE_STEP_RATE. */
    bool updated;             /*!< A new derivative is expected. */
    bool valid;               /*!< The derivative is valid, fresh or held. */
} motion_point_t;

/******************************************************************************/
/*                              PRIVATE VARIABLES                             */
/******************************************************************************/

/** \brief First independently owned estimator. */
static rotation_context_t context = {.config = NULL};

/** \brief Independently reset estimator with opposite mounting. */
static rotation_context_t other_context = {.config = NULL};

/** \brief Number of evaluated assertions. */
static uint32_t checks = ZERO;

/** \brief Number of failed assertions. */
static uint32_t failures = ZERO;

/** \brief Active trace row for reproducible failure reports. */
static uint32_t fixture_row = ZERO;

/** \brief D-10 initial synthetic profile. */
static const bench_config_t initial = {
    .bus_clock_hz = BUS_CLOCK_HZ,
    .sda_pin = SDA_PIN,
    .scl_pin = SCL_PIN,
    .sample_period_us = SAMPLE_PERIOD_US,
    .sample_max_interval_us = SAMPLE_MAX_US,
    .bus_timeout_us = BUS_TIMEOUT_US,
    .diagnostic_period_us = DIAGNOSTIC_PERIOD_US,
    .diagnostic_max_age_us = DIAGNOSTIC_MAX_US,
    .speed_window_length = INITIAL_WINDOW,
    .acceleration_interval_us = INITIAL_ACCELERATION_INTERVAL_US,
    .acceleration_max_age_us = INITIAL_ACCELERATION_MAX_US,
    .max_speed_mdeg_per_second = INITIAL_SPEED_MAX,
    .stop_threshold_mdeg_per_second = INITIAL_STOP_SPEED,
    .resume_threshold_mdeg_per_second = INITIAL_RESUME_SPEED,
    .phase_enter_threshold = INITIAL_PHASE_ENTER,
    .phase_exit_threshold = INITIAL_PHASE_EXIT,
    .stop_hold_us = INITIAL_STOP_HOLD_US,
    .phase_hold_us = INITIAL_PHASE_HOLD_US,
    .speed_sign = MOUNT_POSITIVE,
    .delta_slack_counts = ZERO,
};

/** \brief Rational endpoint results for ten unevenly spaced acquisitions. */
static const numeric_point_t irregular[] = {
    NUMERIC_POINT(ZERO, UNEVEN_ORIGIN_RAW, ZERO, UNEVEN_ORIGIN_ANGLE, ZERO, ZERO),
    NUMERIC_POINT(UNEVEN_WRAP_TIME_US, ONE, UNEVEN_WRAP_TRAVEL, UNEVEN_WRAP_ANGLE, ZERO, ZERO),
    NUMERIC_POINT(UNEVEN_SECOND_TIME_US, UNEVEN_SECOND_RAW, UNEVEN_SECOND_TRAVEL, UNEVEN_SECOND_ANGLE, ZERO, ZERO),
    NUMERIC_POINT(UNEVEN_THIRD_TIME_US, UNEVEN_THIRD_RAW, UNEVEN_THIRD_TRAVEL, UNEVEN_THIRD_ANGLE, ZERO, ZERO),
    NUMERIC_POINT(UNEVEN_FOURTH_TIME_US, UNEVEN_FOURTH_RAW, UNEVEN_FOURTH_TRAVEL, UNEVEN_FOURTH_ANGLE, ZERO, ZERO),
    NUMERIC_POINT(UNEVEN_FIFTH_TIME_US, UNEVEN_FIFTH_RAW, UNEVEN_FIFTH_TRAVEL, UNEVEN_FIFTH_ANGLE, ZERO, ZERO),
    NUMERIC_POINT(UNEVEN_SIXTH_TIME_US, UNEVEN_SIXTH_RAW, UNEVEN_SIXTH_TRAVEL, UNEVEN_SIXTH_ANGLE, ZERO, ZERO),
    NUMERIC_POINT(UNEVEN_SEVENTH_TIME_US, RAW_ANGLE_TIE, UNEVEN_SEVENTH_TRAVEL, ANGLE_TIE_ROUNDED, ZERO, ZERO),
    NUMERIC_POINT(UNEVEN_FULL_TIME_US, UNEVEN_FULL_RAW, UNEVEN_FULL_TRAVEL, UNEVEN_FULL_ANGLE, UNEVEN_FULL_SPEED,
                  UNEVEN_FULL_CENTER_US),
    NUMERIC_POINT(UNEVEN_ROLL_TIME_US, UNEVEN_ROLL_RAW, UNEVEN_ROLL_TRAVEL, UNEVEN_ROLL_ANGLE, UNEVEN_ROLL_SPEED,
                  UNEVEN_ROLL_CENTER_US),
};

/** \brief Ramp and hysteresis sequence, also traced with displacements of opposite sign. */
static const motion_point_t ramp[] = {
    MOTION_POINT(ZERO, ZERO, BENCH_PHASE_WARMUP, FALSE, FALSE),
    MOTION_POINT(ONE, ZERO, BENCH_PHASE_WARMUP, FALSE, FALSE),
    MOTION_POINT(THREE, THREE, BENCH_PHASE_WARMUP, TRUE, TRUE),
    MOTION_POINT(RAMP_INCREMENT_FOUR, THREE, BENCH_PHASE_WARMUP, FALSE, TRUE),
    MOTION_POINT(RAMP_INCREMENT_SIX, THREE, BENCH_PHASE_ACCELERATING, TRUE, TRUE),
    MOTION_POINT(RAMP_INCREMENT_SEVEN, THREE, BENCH_PHASE_ACCELERATING, FALSE, TRUE),
    MOTION_POINT(RAMP_INCREMENT_EIGHT, TWO, BENCH_PHASE_ACCELERATING, TRUE, TRUE),
    MOTION_POINT(RAMP_INCREMENT_EIGHT, TWO, BENCH_PHASE_ACCELERATING, FALSE, TRUE),
    MOTION_POINT(RAMP_INCREMENT_NINE, ONE, BENCH_PHASE_STEADY, TRUE, TRUE),
    MOTION_POINT(RAMP_INCREMENT_NINE, ONE, BENCH_PHASE_STEADY, FALSE, TRUE),
    MOTION_POINT(RAMP_INCREMENT_TEN, ONE, BENCH_PHASE_STEADY, TRUE, TRUE),
    MOTION_POINT(RAMP_INCREMENT_NINE, ONE, BENCH_PHASE_STEADY, FALSE, TRUE),
    MOTION_POINT(RAMP_INCREMENT_SEVEN, -THREE, BENCH_PHASE_STEADY, TRUE, TRUE),
    MOTION_POINT(RAMP_INCREMENT_SIX, -THREE, BENCH_PHASE_STEADY, FALSE, TRUE),
    MOTION_POINT(RAMP_INCREMENT_FOUR, -THREE, BENCH_PHASE_DECELERATING, TRUE, TRUE),
    MOTION_POINT(THREE, -THREE, BENCH_PHASE_DECELERATING, FALSE, TRUE),
    MOTION_POINT(TWO, -TWO, BENCH_PHASE_DECELERATING, TRUE, TRUE),
    MOTION_POINT(TWO, -TWO, BENCH_PHASE_DECELERATING, FALSE, TRUE),
    MOTION_POINT(ONE, -ONE, BENCH_PHASE_STEADY, TRUE, TRUE),
    MOTION_POINT(ONE, -ONE, BENCH_PHASE_STEADY, FALSE, TRUE),
    MOTION_POINT(ZERO, -ONE, BENCH_PHASE_STEADY, TRUE, TRUE),
};

/******************************************************************************/
/*                        PRIVATE FUNCTION DEFINITIONS                        */
/******************************************************************************/

/**
 * \brief           Evaluate an assertion independently of NDEBUG.
 * \param[in]       condition: Whether the expected property holds.
 * \param[in]       expression: Failed expression for the diagnostic.
 * \param[in]       line: Source line of the assertion.
 */
static void prv_check(bool condition, const void* expression, uint32_t line)
{
    /* Count each assertion and report the row and expression of any failure. */
    ++checks;
    if (condition == FALSE)
    {
        ++failures;
        (void)fprintf(stderr, "line %" PRIu32 ", row %" PRIu32 ": %s\n", line, fixture_row, (const char*)expression);
    }
}

/**
 * \brief           Select a convenient exact fixed-point cadence for the phase tests.
 * \return          Synthetic one-delta motion profile.
 */
static bench_config_t prv_motion_config(void)
{
    bench_config_t config = initial;

    /* Use one interval to isolate the phase estimator from the velocity filter. */
    config.speed_window_length = ONE;
    config.sample_period_us = MOTION_PERIOD_US;
    config.acceleration_interval_us = MOTION_ACCELERATION_INTERVAL_US;
    config.acceleration_max_age_us = MOTION_ACCELERATION_MAX_US;
    config.stop_threshold_mdeg_per_second = MOTION_STOP_SPEED;
    config.resume_threshold_mdeg_per_second = MOTION_RESUME_SPEED;
    config.phase_enter_threshold = MOTION_ENTER_RATE;
    config.phase_exit_threshold = MOTION_EXIT_RATE;
    config.stop_hold_us = MOTION_STOP_DURATION_US;
    config.phase_hold_us = MOTION_PHASE_DURATION_US;

    return config;
}

/**
 * \brief           Send an acquisition at the inclusive transaction duration limit.
 * \param[in,out]   estimator: Context owned by this scenario.
 * \param[out]      result: Rotation result.
 * \param[in]       at_us: Acquisition time.
 * \param[in]       raw: Raw angle modulo a turn.
 * \param[in]       expected: Required return code.
 */
static void prv_emit(rotation_context_t* estimator, rotation_result_t* result, uint64_t at_us, uint16_t raw,
                     int32_t expected)
{
    sensor_sample_t sample = {
        .sample_us = at_us,
        .raw_angle = raw,
        .bus_duration_us = READ_MAX_US,
        .valid = TRUE,
    };
    sensor_diagnostic_t diagnostic = {
        .status_time_us = at_us,
        .status_present = TRUE,
        .magnet_ok = TRUE,
        .quality_present = FALSE,
    };
    int32_t actual = rotation_process(estimator, &sample, &diagnostic, result);

    /* Identify the sample and observed error when admission differs. */
    if (actual != expected)
    {
        (void)fprintf(stderr, "sample %" PRIu64 ", raw %" PRIu16 ", expected %" PRId32 ", got %" PRId32 "\n", at_us,
                      raw, expected, actual);
    }
    CHECK(actual == expected);
}

/**
 * \brief           Verify independent flags and the absence of stale visible values.
 * \param[in]       result: Measurement after a rejected call.
 * \param[in]       has_angle: Whether the current raw angle remains publishable.
 * \param[in]       angle_mdeg: Expected current angle or zero when absent.
 */
static void prv_expect_invalid(const rotation_result_t* result, bool has_angle, uint32_t angle_mdeg)
{
    /* Derivatives disappear independently of the current raw angle. */
    CHECK(result->phase == BENCH_PHASE_INVALID);
    CHECK(result->angle_valid == has_angle);
    CHECK(result->angle_mdeg == angle_mdeg);
    CHECK(result->speed_valid == FALSE);
    CHECK(result->acceleration_valid == FALSE);
    CHECK(result->acceleration_updated == FALSE);
    CHECK(result->speed_center_us == ZERO);
    CHECK(result->acceleration_center_us == ZERO);
    CHECK(result->speed_mdeg_per_second == ZERO);
    CHECK(result->acceleration_mdeg_per_second_squared == ZERO);
}

/**
 * \brief           Compare two interleaved estimators to exact irregular endpoint values.
 */
static void prv_check_irregular(void)
{
    bench_config_t opposite = initial;
    rotation_result_t forward = {.phase = BENCH_PHASE_INVALID};
    rotation_result_t mirrored = {.phase = BENCH_PHASE_INVALID};
    const numeric_point_t* point = NULL;
    uint64_t base = UINT64_MAX - TIMESTAMP_HEADROOM_US;
    uint32_t index = ZERO;

    /* Use zero and a large timestamp as legitimate independent time origins. */
    opposite.speed_sign = MOUNT_NEGATIVE;
    CHECK(rotation_init(&context, &initial) == ZERO);
    CHECK(rotation_init(&other_context, &opposite) == ZERO);

    /* Mounting sign affects velocity while angle and displacement stay in sensor coordinates. */
    for (index = ZERO; index < COUNT_OF(irregular); ++index)
    {
        fixture_row = index;
        point = &irregular[index];
        prv_emit(&context, &forward, point->offset_us, point->raw_angle, ZERO);
        prv_emit(&other_context, &mirrored, base + point->offset_us, point->raw_angle, ZERO);
        CHECK(forward.angle_valid == TRUE);
        CHECK(mirrored.angle_valid == TRUE);
        CHECK(forward.angle_mdeg == point->angle_mdeg);
        CHECK(mirrored.angle_mdeg == point->angle_mdeg);
        CHECK(context.observed_position_counts == point->cumulative);
        CHECK(other_context.observed_position_counts == point->cumulative);
        CHECK(forward.phase == BENCH_PHASE_WARMUP);
        CHECK(mirrored.phase == BENCH_PHASE_WARMUP);
        CHECK(forward.speed_valid == (index >= INITIAL_WINDOW));
        CHECK(mirrored.speed_valid == forward.speed_valid);
        CHECK(forward.acceleration_valid == FALSE);
        CHECK(mirrored.acceleration_valid == FALSE);

        /* Check that the full window gives the rational result and floor-rounded center. */
        if (index >= INITIAL_WINDOW)
        {
            CHECK(forward.speed_mdeg_per_second == point->speed_mdeg_per_second);
            CHECK(mirrored.speed_mdeg_per_second == -point->speed_mdeg_per_second);
            CHECK(forward.speed_center_us == point->center_offset_us);
            CHECK(mirrored.speed_center_us == base + point->center_offset_us);
        }
    }

    /* Resetting one acquisition owner must leave the other instance intact. */
    rotation_reset(&context);
    CHECK(context.reference_present == FALSE);
    CHECK(context.config == &initial);
    CHECK(other_context.observed_position_counts == irregular[COUNT_OF(irregular) - ONE].cumulative);
    fixture_row = ZERO;
}

/**
 * \brief           Fill the 32-delta velocity window and wrap its storage.
 */
static void prv_check_full_ring(void)
{
    bench_config_t config = initial;
    rotation_result_t result = {.phase = BENCH_PHASE_INVALID};
    uint32_t index = ZERO;
    uint16_t raw = ZERO;

    /* The first distinguishable delta exposes an incorrect endpoint or stale ring slot. */
    config.speed_window_length = BENCH_ROTATION_MAX_DELTAS;
    CHECK(rotation_init(&context, &config) == ZERO);
    prv_emit(&context, &result, ZERO, raw, ZERO);
    raw = ONE;
    prv_emit(&context, &result, SAMPLE_PERIOD_US, raw, ZERO);

    /* A maximum-capacity window must publish no partial velocity. */
    for (index = TWO; index <= BENCH_ROTATION_MAX_DELTAS; ++index)
    {
        fixture_row = index;
        raw = (uint16_t)(raw + RING_DELTA);
        prv_emit(&context, &result, (uint64_t)index * SAMPLE_PERIOD_US, raw, ZERO);
        CHECK(result.speed_valid == (index == BENCH_ROTATION_MAX_DELTAS));
    }

    /* Replace the outlier, then replace a regular slot after storage wraps. */
    CHECK(result.speed_mdeg_per_second == FIRST_RING_SPEED);
    CHECK(result.speed_center_us == (BENCH_ROTATION_MAX_DELTAS / TWO) * SAMPLE_PERIOD_US);
    raw = (uint16_t)(raw + RING_DELTA);
    prv_emit(&context, &result, (uint64_t)index * SAMPLE_PERIOD_US, raw, ZERO);
    CHECK(result.speed_mdeg_per_second == FULL_RING_SPEED);
    CHECK(result.speed_center_us == ((BENCH_ROTATION_MAX_DELTAS / TWO) + ONE) * SAMPLE_PERIOD_US);
    ++index;
    raw = (uint16_t)(raw + RING_DELTA + ONE);
    prv_emit(&context, &result, (uint64_t)index * SAMPLE_PERIOD_US, raw, ZERO);
    CHECK(result.speed_mdeg_per_second == WRAPPED_RING_SPEED);
    CHECK(result.speed_center_us == ((BENCH_ROTATION_MAX_DELTAS / TWO) + TWO) * SAMPLE_PERIOD_US);
    fixture_row = ZERO;
}

/**
 * \brief           Exercise configuration bounds and invalid API calls.
 */
static void prv_check_api(void)
{
    bench_config_t bad = initial;
    rotation_result_t result = {.phase = BENCH_PHASE_STEADY, .speed_valid = TRUE};
    sensor_sample_t sample = {.sample_us = ZERO, .raw_angle = RAW_ANGLE_TIE, .valid = TRUE};
    sensor_diagnostic_t diagnostic = {.status_present = TRUE, .magnet_ok = TRUE};

    /* Structure-level failures must clear provided results before doing any work. */
    rotation_reset(NULL);
    CHECK(rotation_process(&context, &sample, &diagnostic, &result) == BENCH_ERROR_STATE);
    prv_expect_invalid(&result, FALSE, ZERO);
    CHECK(rotation_init(NULL, &initial) == BENCH_ERROR_ARGUMENT);
    CHECK(rotation_init(&context, NULL) == BENCH_ERROR_ARGUMENT);
    CHECK(rotation_init(&context, &initial) == ZERO);
    prv_emit(&context, &result, ZERO, RAW_ANGLE_TIE, ZERO);
    CHECK(rotation_process(NULL, &sample, &diagnostic, &result) == BENCH_ERROR_ARGUMENT);
    prv_expect_invalid(&result, FALSE, ZERO);
    CHECK(rotation_process(&context, NULL, &diagnostic, &result) == BENCH_ERROR_ARGUMENT);
    prv_expect_invalid(&result, FALSE, ZERO);
    CHECK(rotation_process(&context, &sample, NULL, &result) == BENCH_ERROR_ARGUMENT);
    prv_expect_invalid(&result, FALSE, ZERO);
    CHECK(rotation_process(&context, &sample, &diagnostic, NULL) == BENCH_ERROR_ARGUMENT);

    /* Invalid initializations must preserve the borrowed config and position reference. */
    bad.speed_window_length = ZERO;
    CHECK(rotation_init(&context, &bad) != ZERO);
    bad.speed_window_length = BENCH_ROTATION_MAX_DELTAS + ONE;
    CHECK(rotation_init(&context, &bad) != ZERO);
    bad = initial;
    bad.speed_sign = ZERO;
    CHECK(rotation_init(&context, &bad) != ZERO);
    bad.speed_sign = TWO;
    CHECK(rotation_init(&context, &bad) != ZERO);
    bad = initial;
    bad.sample_period_us = ZERO;
    CHECK(rotation_init(&context, &bad) != ZERO);
    bad.sample_period_us = SAMPLE_MAX_US + ONE;
    CHECK(rotation_init(&context, &bad) != ZERO);
    bad = initial;
    bad.diagnostic_max_age_us = ZERO;
    CHECK(rotation_init(&context, &bad) != ZERO);
    bad = initial;
    bad.acceleration_interval_us = ZERO;
    CHECK(rotation_init(&context, &bad) != ZERO);
    bad = initial;
    bad.acceleration_max_age_us = INITIAL_ACCELERATION_INTERVAL_US - ONE;
    CHECK(rotation_init(&context, &bad) != ZERO);
    bad = initial;
    bad.stop_threshold_mdeg_per_second = ZERO;
    CHECK(rotation_init(&context, &bad) != ZERO);
    bad.stop_threshold_mdeg_per_second = INITIAL_RESUME_SPEED;
    CHECK(rotation_init(&context, &bad) != ZERO);
    bad = initial;
    bad.resume_threshold_mdeg_per_second = INITIAL_SPEED_MAX + ONE;
    CHECK(rotation_init(&context, &bad) != ZERO);
    bad = initial;
    bad.phase_exit_threshold = INITIAL_PHASE_ENTER;
    CHECK(rotation_init(&context, &bad) != ZERO);
    bad.phase_exit_threshold = ZERO;
    CHECK(rotation_init(&context, &bad) != ZERO);
    bad = initial;
    bad.phase_enter_threshold = (uint32_t)INT32_MAX + ONE;
    CHECK(rotation_init(&context, &bad) != ZERO);
    bad = initial;
    bad.stop_hold_us = ZERO;
    CHECK(rotation_init(&context, &bad) != ZERO);
    bad = initial;
    bad.phase_hold_us = ZERO;
    CHECK(rotation_init(&context, &bad) != ZERO);
    bad = initial;
    bad.max_speed_mdeg_per_second = (uint32_t)INT32_MAX + ONE;
    CHECK(rotation_init(&context, &bad) != ZERO);
    bad.max_speed_mdeg_per_second = (uint32_t)INT32_MAX;
    bad.sample_max_interval_us = UINT32_MAX;
    CHECK(rotation_init(&context, &bad) == BENCH_ERROR_OVERFLOW);
    CHECK(context.config == &initial);
    prv_emit(&context, &result, SAMPLE_PERIOD_US, RAW_ANGLE_TIE + ONE, ZERO);
    CHECK(context.observed_position_counts == ONE);

    /* The last profile with an unambiguous count limit is inclusive. */
    bad = initial;
    bad.sample_max_interval_us = LIMIT_PROFILE_INTERVAL_US + ONE;
    CHECK(rotation_init(&context, &bad) != ZERO);
    bad.sample_max_interval_us = LIMIT_PROFILE_INTERVAL_US;
    CHECK(rotation_init(&context, &bad) == ZERO);
    prv_emit(&context, &result, ZERO, ZERO, ZERO);
    prv_emit(&context, &result, LIMIT_PROFILE_INTERVAL_US, RAW_HALF_TURN - ONE, ZERO);
    CHECK(context.observed_position_counts == RAW_HALF_TURN - ONE);
    rotation_reset(&context);
}

/**
 * \brief           Prime valid speed and acceleration before simulating an admission fault.
 * \param[in]       config: Immutable one-delta profile.
 * \param[out]      result: Successfully measured value to be overwritten by the fault.
 */
static void prv_prime_fault(const bench_config_t* config, rotation_result_t* result)
{
    /* Get both derivatives valid at the same raw angle and a nonzero time origin. */
    CHECK(rotation_init(&context, config) == ZERO);
    prv_emit(&context, result, SEED_TIME_US, RAW_ANGLE_TIE - TWO, ZERO);
    prv_emit(&context, result, SEED_TIME_US + SAMPLE_PERIOD_US, RAW_ANGLE_TIE - ONE, ZERO);
    prv_emit(&context, result, SEED_TIME_US + TWO * SAMPLE_PERIOD_US, RAW_ANGLE_TIE, ZERO);
    CHECK(result->speed_valid == TRUE);
    CHECK(result->acceleration_valid == TRUE);
    CHECK(result->acceleration_updated == TRUE);
}

/**
 * \brief           Verify that a fault wipes continuity and the next sample rebases.
 * \param[out]      result: Receives the first result after the fault.
 */
static void prv_expect_rebase(rotation_result_t* result)
{
    /* Recover at a distant clock and a noncontiguous angle without accepting a bridge delta. */
    CHECK(context.observed_position_counts == ZERO);
    CHECK(context.reference_present == FALSE);
    prv_emit(&context, result, UINT64_MAX, RAW_LAST, ZERO);
    CHECK(result->angle_valid == TRUE);
    CHECK(result->phase == BENCH_PHASE_WARMUP);
    CHECK(result->speed_valid == FALSE);
    CHECK(result->acceleration_valid == FALSE);
    CHECK(context.observed_position_counts == ZERO);
}

/**
 * \brief           Test malformed input and diagnostic rejection with independently valid angle.
 */
static void prv_check_admission(void)
{
    bench_config_t config = initial;
    rotation_result_t result = {.phase = BENCH_PHASE_INVALID};
    sensor_sample_t sample = {
        .sample_us = SEED_TIME_US + THREE * SAMPLE_PERIOD_US,
        .raw_angle = RAW_ANGLE_TIE,
        .bus_duration_us = READ_MAX_US,
        .valid = TRUE,
    };
    sensor_diagnostic_t diagnostic = {
        .status_time_us = sample.sample_us - DIAGNOSTIC_MAX_US,
        .quality_time_us = UINT64_MAX,
        .status_present = TRUE,
        .quality_present = TRUE,
        .magnet_ok = TRUE,
    };

    /* The exact age is accepted even when optional quality is independently future-dated. */
    config.speed_window_length = ONE;
    config.acceleration_interval_us = SAMPLE_PERIOD_US;
    prv_prime_fault(&config, &result);
    CHECK(rotation_process(&context, &sample, &diagnostic, &result) == ZERO);
    CHECK(result.speed_valid == TRUE);

    /* Check age just above its bound, a future STATUS, a missing STATUS and a bad magnet. */
    prv_prime_fault(&config, &result);
    --diagnostic.status_time_us;
    CHECK(rotation_process(&context, &sample, &diagnostic, &result) == BENCH_ERROR_DIAGNOSTIC);
    prv_expect_invalid(&result, TRUE, ANGLE_TIE_ROUNDED);
    prv_expect_rebase(&result);
    prv_prime_fault(&config, &result);
    diagnostic.status_time_us = sample.sample_us + ONE;
    CHECK(rotation_process(&context, &sample, &diagnostic, &result) == BENCH_ERROR_DIAGNOSTIC);
    prv_expect_invalid(&result, TRUE, ANGLE_TIE_ROUNDED);
    prv_expect_rebase(&result);
    prv_prime_fault(&config, &result);
    diagnostic.status_time_us = sample.sample_us;
    diagnostic.status_present = FALSE;
    CHECK(rotation_process(&context, &sample, &diagnostic, &result) == BENCH_ERROR_DIAGNOSTIC);
    prv_expect_invalid(&result, TRUE, ANGLE_TIE_ROUNDED);
    prv_expect_rebase(&result);
    prv_prime_fault(&config, &result);
    diagnostic.status_present = TRUE;
    diagnostic.magnet_ok = FALSE;
    CHECK(rotation_process(&context, &sample, &diagnostic, &result) == BENCH_ERROR_DIAGNOSTIC);
    prv_expect_invalid(&result, TRUE, ANGLE_TIE_ROUNDED);
    prv_expect_rebase(&result);

    /* Invalid reads and out-of-domain angles are unavailable. A late valid read retains raw angle. */
    prv_prime_fault(&config, &result);
    diagnostic.magnet_ok = TRUE;
    sample.valid = FALSE;
    CHECK(rotation_process(&context, &sample, &diagnostic, &result) == BENCH_ERROR_IO);
    prv_expect_invalid(&result, FALSE, ZERO);
    prv_expect_rebase(&result);
    prv_prime_fault(&config, &result);
    sample.valid = TRUE;
    sample.raw_angle = (uint16_t)RAW_TURN;
    CHECK(rotation_process(&context, &sample, &diagnostic, &result) == BENCH_ERROR_RANGE);
    prv_expect_invalid(&result, FALSE, ZERO);
    prv_expect_rebase(&result);
    prv_prime_fault(&config, &result);
    sample.raw_angle = RAW_ANGLE_TIE;
    ++sample.bus_duration_us;
    CHECK(rotation_process(&context, &sample, &diagnostic, &result) == BENCH_ERROR_TIMEOUT);
    prv_expect_invalid(&result, TRUE, ANGLE_TIE_ROUNDED);
    prv_expect_rebase(&result);

    /* Exercise duplicate, backward and just-too-late timestamps after a valid derivative. */
    prv_prime_fault(&config, &result);
    prv_emit(&context, &result, SEED_TIME_US + TWO * SAMPLE_PERIOD_US, RAW_ANGLE_TIE, BENCH_ERROR_TIMING);
    prv_expect_invalid(&result, TRUE, ANGLE_TIE_ROUNDED);
    prv_expect_rebase(&result);
    prv_prime_fault(&config, &result);
    prv_emit(&context, &result, SEED_TIME_US + TWO * SAMPLE_PERIOD_US - ONE, RAW_ANGLE_TIE, BENCH_ERROR_TIMING);
    prv_expect_invalid(&result, TRUE, ANGLE_TIE_ROUNDED);
    prv_expect_rebase(&result);
    prv_prime_fault(&config, &result);
    prv_emit(&context, &result, SEED_TIME_US + TWO * SAMPLE_PERIOD_US + SAMPLE_MAX_US + ONE, RAW_ANGLE_TIE,
             BENCH_ERROR_TIMING);
    prv_expect_invalid(&result, TRUE, ANGLE_TIE_ROUNDED);
    prv_expect_rebase(&result);
}

/**
 * \brief           Exercise modulo displacement, ceiling, and separate reported speed bounds.
 */
static void prv_check_delta_domain(void)
{
    bench_config_t narrow = initial;
    rotation_result_t result = {.phase = BENCH_PHASE_INVALID};

    /* Reject the exact half turn from either endpoint and restart without a delta. */
    CHECK(rotation_init(&context, &initial) == ZERO);
    prv_emit(&context, &result, ZERO, ZERO, ZERO);
    prv_emit(&context, &result, SAMPLE_PERIOD_US, RAW_HALF_TURN, BENCH_ERROR_RANGE);
    prv_expect_rebase(&result);
    rotation_reset(&context);
    prv_emit(&context, &result, ZERO, RAW_HALF_TURN, ZERO);
    prv_emit(&context, &result, SAMPLE_PERIOD_US, ZERO, BENCH_ERROR_RANGE);
    prv_expect_rebase(&result);

    /* A one-count step past zero in reverse is distinct from a near-full-turn jump. */
    rotation_reset(&context);
    prv_emit(&context, &result, ZERO, ZERO, ZERO);
    prv_emit(&context, &result, SAMPLE_PERIOD_US, RAW_LAST, ZERO);
    CHECK(context.observed_position_counts == -ONE);

    /* Admit the count ceiling before the window is full and reject one count beyond it. */
    rotation_reset(&context);
    prv_emit(&context, &result, ZERO, ZERO, ZERO);
    prv_emit(&context, &result, SAMPLE_MAX_US, LIMIT_DELTA, ZERO);
    CHECK(context.observed_position_counts == LIMIT_DELTA);
    prv_emit(&context, &result, TWO * SAMPLE_MAX_US, TWO * LIMIT_DELTA + ONE, BENCH_ERROR_RANGE);
    prv_expect_rebase(&result);

    /* The same ceiling count cannot make an out-of-domain speed publishable. */
    narrow.speed_window_length = ONE;
    CHECK(rotation_init(&context, &narrow) == ZERO);
    prv_emit(&context, &result, ZERO, ZERO, ZERO);
    prv_emit(&context, &result, SAMPLE_MAX_US, LIMIT_DELTA, BENCH_ERROR_RANGE);
    CHECK(result.angle_valid == TRUE);
    CHECK(result.speed_valid == FALSE);
    CHECK(result.acceleration_valid == FALSE);
    prv_expect_rebase(&result);
}

/**
 * \brief           Check signed speed and acceleration ties against rational references.
 */
static void prv_check_rounding(void)
{
    bench_config_t config = initial;
    rotation_result_t result = {.phase = BENCH_PHASE_INVALID};
    uint32_t index = ZERO;
    uint16_t raw = ZERO;
    int32_t sign = MOUNT_POSITIVE;

    /* A single interval with eight counts gives 2812.5 mdeg/s before rounding. */
    config.speed_window_length = ONE;
    config.max_speed_mdeg_per_second = ROUND_PROFILE_SPEED_MAX;
    config.sample_max_interval_us = ROUND_SPEED_INTERVAL_US;
    for (index = ZERO; index < TWO; ++index)
    {
        config.speed_sign = sign;
        CHECK(rotation_init(&context, &config) == ZERO);
        prv_emit(&context, &result, ZERO, ZERO, ZERO);
        prv_emit(&context, &result, ROUND_SPEED_INTERVAL_US, ROUND_SPEED_DELTA, ZERO);
        CHECK(result.speed_valid == TRUE);
        CHECK(result.speed_mdeg_per_second == sign * ROUND_SPEED_VALUE);
        CHECK(result.speed_center_us == ROUND_SPEED_INTERVAL_US / TWO);
        CHECK(result.acceleration_valid == FALSE);
        rotation_reset(&context);
        sign = -sign;
    }

    /* Signed speed goes from zero to +/-2813 in two seconds, yielding +/-1406.5. */
    config.speed_sign = MOUNT_POSITIVE;
    config.sample_max_interval_us = ROUND_ACCELERATION_INTERVAL_US;
    config.acceleration_interval_us = ROUND_ACCELERATION_INTERVAL_US;
    config.acceleration_max_age_us = ROUND_ACCELERATION_INTERVAL_US;
    for (index = ZERO; index < TWO; ++index)
    {
        CHECK(rotation_init(&context, &config) == ZERO);
        prv_emit(&context, &result, ZERO, ZERO, ZERO);
        prv_emit(&context, &result, ROUND_ACCELERATION_INTERVAL_US, ZERO, ZERO);
        raw = (index == ZERO) ? ROUND_ACCELERATION_DELTA : (uint16_t)(RAW_TURN - ROUND_ACCELERATION_DELTA);
        prv_emit(&context, &result, TWO * ROUND_ACCELERATION_INTERVAL_US, raw, ZERO);
        CHECK(result.speed_mdeg_per_second == sign * ROUND_SPEED_VALUE);
        CHECK(result.acceleration_valid == TRUE);
        CHECK(result.acceleration_updated == TRUE);
        CHECK(result.acceleration_mdeg_per_second_squared == sign * ROUND_ACCELERATION_VALUE);
        CHECK(result.acceleration_center_us == ROUND_ACCELERATION_INTERVAL_US);
        sign = -sign;
    }
}

/**
 * \brief           Force realistic derivative overflow and synthetic extreme position limits.
 */
static void prv_check_overflows(void)
{
    bench_config_t config = initial;
    rotation_result_t result = {.phase = BENCH_PHASE_INVALID};

    /* Reach each signed limit exactly, then reject the next outward addition. */
    CHECK(rotation_init(&context, &initial) == ZERO);
    prv_emit(&context, &result, ZERO, ZERO, ZERO);
    context.observed_position_counts = INT64_MAX - THREE;
    prv_emit(&context, &result, SAMPLE_PERIOD_US, THREE, ZERO);
    CHECK(context.observed_position_counts == INT64_MAX);
    prv_emit(&context, &result, TWO * SAMPLE_PERIOD_US, THREE + ONE, BENCH_ERROR_OVERFLOW);
    prv_expect_rebase(&result);
    rotation_reset(&context);
    prv_emit(&context, &result, ZERO, ZERO, ZERO);
    context.observed_position_counts = INT64_MIN + THREE;
    prv_emit(&context, &result, SAMPLE_PERIOD_US, (uint16_t)(RAW_TURN - THREE), ZERO);
    CHECK(context.observed_position_counts == INT64_MIN);
    prv_emit(&context, &result, TWO * SAMPLE_PERIOD_US, (uint16_t)(RAW_TURN - THREE - ONE), BENCH_ERROR_OVERFLOW);
    prv_expect_rebase(&result);

    /* Both positive velocities are in domain while their 1 ms derivative exceeds INT32_MAX. */
    config.speed_window_length = ONE;
    config.sample_period_us = RAPID_INTERVAL_US;
    config.acceleration_interval_us = RAPID_INTERVAL_US;
    CHECK(rotation_init(&context, &config) == ZERO);
    prv_emit(&context, &result, ZERO, ZERO, ZERO);
    prv_emit(&context, &result, RAPID_INTERVAL_US, ONE, ZERO);
    CHECK(result.speed_valid == TRUE);
    prv_emit(&context, &result, TWO * RAPID_INTERVAL_US, RAPID_DELTA + ONE, BENCH_ERROR_OVERFLOW);
    CHECK(result.angle_valid == TRUE);
    CHECK(result.speed_valid == FALSE);
    CHECK(result.acceleration_valid == FALSE);
    CHECK(result.acceleration_updated == FALSE);
    prv_expect_rebase(&result);
}

/**
 * \brief           Exercise real elapsed times between velocity centers on uneven reads.
 */
static void prv_check_irregular_acceleration(void)
{
    bench_config_t config = initial;
    rotation_result_t result = {.phase = BENCH_PHASE_INVALID};
    const numeric_point_t* point = NULL;
    uint32_t index = ZERO;

    /* The second center is the minimum interval before a derivative can be taken. */
    config.speed_window_length = ONE;
    config.acceleration_interval_us = IRREGULAR_DERIVATIVE_INTERVAL_US;
    CHECK(rotation_init(&context, &config) == ZERO);
    for (index = ZERO; index <= IRREGULAR_LAST_DERIVATIVE_INDEX; ++index)
    {
        fixture_row = index;
        point = &irregular[index];
        prv_emit(&context, &result, point->offset_us, point->raw_angle, ZERO);

        /* The first proof uses centers 5000 and 25000 us. Retain it for one read. */
        if ((index == THREE) || (index == IRREGULAR_REPLAY_INDEX))
        {
            CHECK(result.acceleration_valid == TRUE);
            CHECK(result.acceleration_updated == (index == THREE));
            CHECK(result.acceleration_center_us == IRREGULAR_FIRST_ACCELERATION_CENTER_US);
            CHECK(result.acceleration_mdeg_per_second_squared == IRREGULAR_FIRST_ACCELERATION);
        }

        /* The final difference uses 19977 real microseconds despite the nominal 10 ms cadence. */
        if (index == IRREGULAR_LAST_DERIVATIVE_INDEX)
        {
            CHECK(result.acceleration_valid == TRUE);
            CHECK(result.acceleration_updated == TRUE);
            CHECK(result.acceleration_center_us == IRREGULAR_LAST_ACCELERATION_CENTER_US);
            CHECK(result.acceleration_mdeg_per_second_squared == IRREGULAR_LAST_ACCELERATION);
        }
    }
    fixture_row = ZERO;
}

/**
 * \brief           Advance a regular one-delta motion trace by a signed raw displacement.
 * \param[in,out]   result: Rotation result.
 * \param[in,out]   at_us: Current acquisition clock, advanced by one interval.
 * \param[in,out]   raw: Current raw angle, advanced modulo one turn.
 * \param[in]       displacement: Signed raw displacement.
 */
static void prv_motion_step(rotation_result_t* result, uint64_t* at_us, uint16_t* raw, int32_t displacement)
{
    /* Add one full turn before reducing so negative deltas wrap correctly. */
    *raw = (uint16_t)((RAW_TURN + *raw + displacement) % RAW_TURN);
    *at_us += MOTION_PERIOD_US;
    prv_emit(&context, result, *at_us, *raw, ZERO);
}

/**
 * \brief           Replay fully specified phase transitions with positive and negative motion.
 */
static void prv_check_motion_ramps(void)
{
    bench_config_t config = prv_motion_config();
    rotation_result_t result = {.phase = BENCH_PHASE_INVALID};
    const motion_point_t* point = NULL;
    uint64_t at_us = ZERO;
    uint64_t proof_at_us = ZERO;
    uint32_t direction = ZERO;
    uint32_t index = ZERO;
    int32_t sign = MOUNT_POSITIVE;
    int32_t displacement = ZERO;
    uint16_t raw = ZERO;

    /* The mirror trace changes the acceleration sign while preserving every phase decision. */
    for (direction = ZERO; direction < TWO; ++direction)
    {
        CHECK(rotation_init(&context, &config) == ZERO);
        at_us = ZERO;
        proof_at_us = ZERO;
        raw = ZERO;
        prv_emit(&context, &result, at_us, raw, ZERO);

        /* Compare every sample, including replay long enough to satisfy an incorrect wall-clock hold. */
        for (index = ZERO; index < COUNT_OF(ramp); ++index)
        {
            fixture_row = index;
            point = &ramp[index];
            displacement = sign * (MOTION_STARTING_DELTA + point->delta_from_start);
            prv_motion_step(&result, &at_us, &raw, displacement);
            CHECK(result.speed_valid == TRUE);
            CHECK(result.speed_mdeg_per_second == displacement * MOTION_SPEED_UNIT);
            CHECK(result.speed_center_us == at_us - SPEED_CENTER_OFFSET_US);
            CHECK(result.acceleration_valid == point->valid);
            CHECK(result.acceleration_updated == point->updated);
            CHECK(result.phase == point->phase);

            /* Derive the proof center from the closed-form cadence and reuse it between proofs. */
            if (point->updated == TRUE)
            {
                proof_at_us = at_us - SPEED_CENTER_OFFSET_US - MOTION_PERIOD_US;
            }
            if (point->valid == TRUE)
            {
                CHECK(result.acceleration_mdeg_per_second_squared == sign * point->rate_units * MOTION_ONE_STEP_RATE);
                CHECK(result.acceleration_center_us == proof_at_us);
            }
        }
        sign = -sign;
    }
    fixture_row = ZERO;
}

/**
 * \brief           Confirm a candidate by proof center times rather than by acquisition times.
 */
static void prv_check_center_hold(void)
{
    bench_config_t config = prv_motion_config();
    rotation_result_t result = {.phase = BENCH_PHASE_INVALID};
    uint64_t at_us = ZERO;
    uint16_t raw = ZERO;

    /* Center separation at the second proof is 32844 us; acquisitions are 37625 us apart. */
    config.phase_hold_us = CENTER_HOLD_US;
    config.sample_max_interval_us = CENTER_HOLD_LONG_SAMPLE_US;
    CHECK(rotation_init(&context, &config) == ZERO);
    prv_emit(&context, &result, at_us, raw, ZERO);
    prv_motion_step(&result, &at_us, &raw, MOTION_STARTING_DELTA);
    prv_motion_step(&result, &at_us, &raw, MOTION_STARTING_DELTA + ONE);
    prv_motion_step(&result, &at_us, &raw, MOTION_STARTING_DELTA + THREE);
    CHECK(result.acceleration_center_us == CENTER_HOLD_FIRST_PROOF_US);
    CHECK(result.acceleration_updated == TRUE);
    CHECK(result.phase == BENCH_PHASE_WARMUP);
    prv_motion_step(&result, &at_us, &raw, MOTION_STARTING_DELTA + RAMP_INCREMENT_FOUR);
    at_us += CENTER_HOLD_LONG_SAMPLE_US;
    raw = (uint16_t)(raw + CENTER_HOLD_LONG_DELTA);
    prv_emit(&context, &result, at_us, raw, ZERO);
    CHECK(result.acceleration_center_us == CENTER_HOLD_SECOND_PROOF_US);
    CHECK(result.acceleration_updated == TRUE);
    CHECK(result.acceleration_mdeg_per_second_squared >= (int32_t)MOTION_ENTER_RATE);
    CHECK(result.phase == BENCH_PHASE_WARMUP);

    /* Another retained sample cannot complete the hold, while the third center can. */
    prv_motion_step(&result, &at_us, &raw, CENTER_HOLD_THIRD_DELTA - TWO);
    CHECK(result.acceleration_updated == FALSE);
    CHECK(result.phase == BENCH_PHASE_WARMUP);
    prv_motion_step(&result, &at_us, &raw, CENTER_HOLD_THIRD_DELTA);
    CHECK(result.acceleration_center_us == CENTER_HOLD_THIRD_PROOF_US);
    CHECK(result.acceleration_updated == TRUE);
    CHECK(result.phase == BENCH_PHASE_ACCELERATING);
}

/**
 * \brief           Verify inclusive derivative freshness and expiry of a qualified phase.
 */
static void prv_check_freshness(void)
{
    bench_config_t config = prv_motion_config();
    rotation_result_t result = {.phase = BENCH_PHASE_INVALID};
    uint64_t at_us = ZERO;
    uint64_t proof_at_us = ZERO;
    uint32_t index = ZERO;
    uint32_t extra_age = ZERO;
    uint16_t raw = ZERO;

    /* The age budget lets both ramp proofs participate in the phase confirmation. */
    config.acceleration_max_age_us = MOTION_LIMIT_AGE_US;
    config.sample_max_interval_us = MOTION_ACCELERATION_INTERVAL_US + ONE;
    for (extra_age = ZERO; extra_age < TWO; ++extra_age)
    {
        CHECK(rotation_init(&context, &config) == ZERO);
        at_us = ZERO;
        raw = ZERO;
        prv_emit(&context, &result, at_us, raw, ZERO);
        for (index = ZERO; index < RAMP_PROOF_READS; ++index)
        {
            prv_motion_step(&result, &at_us, &raw, MOTION_STARTING_DELTA + ramp[index].delta_from_start);
        }
        CHECK(result.phase == BENCH_PHASE_ACCELERATING);
        proof_at_us = result.acceleration_center_us;

        /* A longer read interval advances wall time while its speed center remains inside the proof hold. */
        at_us += MOTION_ACCELERATION_INTERVAL_US + extra_age;
        CHECK(at_us == proof_at_us + MOTION_LIMIT_AGE_US + extra_age);
        prv_emit(&context, &result, at_us, (uint16_t)(raw + MOTION_STARTING_DELTA), ZERO);
        CHECK(result.speed_valid == TRUE);
        CHECK(result.acceleration_updated == FALSE);
        CHECK(result.acceleration_valid == (extra_age == ZERO));

        /* Exact freshness preserves the original date; one more microsecond removes phase qualification. */
        if (extra_age == ZERO)
        {
            CHECK(result.acceleration_center_us == proof_at_us);
            CHECK(result.phase == BENCH_PHASE_ACCELERATING);
        }
        else
        {
            CHECK(result.acceleration_center_us == ZERO);
            CHECK(result.phase == BENCH_PHASE_WARMUP);
        }
    }
}

/**
 * \brief           Verify rest hysteresis and acceleration independence at confirmed stop.
 */
static void prv_check_stop(void)
{
    bench_config_t config = prv_motion_config();
    rotation_result_t result = {.phase = BENCH_PHASE_INVALID};
    uint64_t at_us = ZERO;
    uint16_t raw = ZERO;

    /* Alternating noise starts a stop candidate. The exact low threshold interrupts it. */
    CHECK(rotation_init(&context, &config) == ZERO);
    prv_emit(&context, &result, at_us, raw, ZERO);
    prv_motion_step(&result, &at_us, &raw, ONE);
    prv_motion_step(&result, &at_us, &raw, -ONE);
    prv_motion_step(&result, &at_us, &raw, TWO);
    CHECK(result.phase != BENCH_PHASE_STOPPED);
    prv_motion_step(&result, &at_us, &raw, ONE);
    CHECK(result.phase != BENCH_PHASE_STOPPED);
    prv_motion_step(&result, &at_us, &raw, -ONE);
    prv_motion_step(&result, &at_us, &raw, ONE);
    CHECK(result.phase != BENCH_PHASE_STOPPED);

    /* The confirmed stop still publishes a measured nonzero speed and a dated derivative. */
    prv_motion_step(&result, &at_us, &raw, -ONE);
    CHECK(result.phase == BENCH_PHASE_STOPPED);
    CHECK(result.speed_valid == TRUE);
    CHECK(result.speed_mdeg_per_second == -MOTION_SPEED_UNIT);
    CHECK(result.acceleration_valid == TRUE);
    CHECK(result.acceleration_updated == TRUE);
    CHECK(result.acceleration_mdeg_per_second_squared == ZERO);
    CHECK(result.acceleration_center_us == at_us - SPEED_CENTER_OFFSET_US - MOTION_PERIOD_US);

    /* At the exact resume threshold the new velocity reference replaces old stop history. */
    prv_motion_step(&result, &at_us, &raw, TWO);
    CHECK(result.phase == BENCH_PHASE_STOPPED);
    CHECK(result.acceleration_valid == TRUE);
    CHECK(result.acceleration_updated == FALSE);
    prv_motion_step(&result, &at_us, &raw, THREE);
    CHECK(result.phase == BENCH_PHASE_WARMUP);
    CHECK(result.speed_mdeg_per_second == (int32_t)MOTION_RESUME_SPEED);
    CHECK(result.acceleration_valid == FALSE);
    prv_motion_step(&result, &at_us, &raw, THREE);
    CHECK(result.acceleration_valid == FALSE);
    prv_motion_step(&result, &at_us, &raw, THREE);
    CHECK(result.acceleration_valid == TRUE);
    CHECK(result.acceleration_updated == TRUE);
    CHECK(result.acceleration_mdeg_per_second_squared == ZERO);
}

/**
 * \brief           Require a fresh derivative with two qualified speeds to clear an inversion.
 */
static void prv_check_reversal(void)
{
    bench_config_t config = prv_motion_config();
    rotation_result_t result = {.phase = BENCH_PHASE_INVALID};
    uint64_t at_us = ZERO;
    uint16_t raw = ZERO;

    /* Cross zero below the resume threshold without declaring a qualified inversion. */
    CHECK(rotation_init(&context, &config) == ZERO);
    prv_emit(&context, &result, at_us, raw, ZERO);
    prv_motion_step(&result, &at_us, &raw, THREE);
    prv_motion_step(&result, &at_us, &raw, -TWO);
    CHECK(result.phase == BENCH_PHASE_WARMUP);
    prv_motion_step(&result, &at_us, &raw, -THREE);
    CHECK(result.phase == BENCH_PHASE_REVERSING);
    CHECK(result.speed_valid == TRUE);
    CHECK(result.speed_mdeg_per_second == -(int32_t)MOTION_RESUME_SPEED);
    CHECK(result.acceleration_valid == FALSE);

    /* An aged inversion without a second qualified speed cannot generate proof. */
    prv_motion_step(&result, &at_us, &raw, -ONE);
    CHECK(result.phase == BENCH_PHASE_REVERSING);
    CHECK(result.acceleration_updated == FALSE);
    prv_motion_step(&result, &at_us, &raw, -ONE);
    CHECK(result.phase == BENCH_PHASE_REVERSING);
    CHECK(result.acceleration_valid == FALSE);
    prv_motion_step(&result, &at_us, &raw, -THREE);
    CHECK(result.phase == BENCH_PHASE_WARMUP);
    CHECK(result.acceleration_valid == TRUE);
    CHECK(result.acceleration_updated == TRUE);
    CHECK(result.acceleration_mdeg_per_second_squared == ZERO);

    /* A second sign flip during inversion restarts the proof interval in the latest direction. */
    prv_motion_step(&result, &at_us, &raw, THREE);
    CHECK(result.phase == BENCH_PHASE_REVERSING);
    prv_motion_step(&result, &at_us, &raw, -THREE);
    CHECK(result.phase == BENCH_PHASE_REVERSING);
    prv_motion_step(&result, &at_us, &raw, -THREE);
    CHECK(result.phase == BENCH_PHASE_REVERSING);
    CHECK(result.acceleration_valid == FALSE);
    prv_motion_step(&result, &at_us, &raw, -THREE);
    CHECK(result.phase == BENCH_PHASE_WARMUP);
    CHECK(result.acceleration_updated == TRUE);
}

/**
 * \brief           Reject a new derivative across too widely spaced centers.
 */
static void prv_check_derivative_timing(void)
{
    bench_config_t config = initial;
    rotation_result_t result = {.phase = BENCH_PHASE_INVALID};

    /* Valid acquisition intervals can still exceed a shorter acceleration age limit. */
    config.speed_window_length = ONE;
    config.acceleration_interval_us = SAMPLE_PERIOD_US;
    config.acceleration_max_age_us = SAMPLE_PERIOD_US;
    CHECK(rotation_init(&context, &config) == ZERO);
    prv_emit(&context, &result, ZERO, RAW_ANGLE_TIE, ZERO);
    prv_emit(&context, &result, SAMPLE_MAX_US, RAW_ANGLE_TIE, ZERO);
    CHECK(result.speed_valid == TRUE);
    prv_emit(&context, &result, TWO * SAMPLE_MAX_US, RAW_ANGLE_TIE, BENCH_ERROR_TIMING);
    prv_expect_invalid(&result, TRUE, ANGLE_TIE_ROUNDED);
    prv_expect_rebase(&result);
}

/******************************************************************************/
/*                        PUBLIC FUNCTION DEFINITIONS                         */
/******************************************************************************/

/**
 * \brief           Run the independent rotation contract tests.
 * \return          Zero if all checks passed, one if any check failed.
 */
int32_t main(void)
{
    int32_t ret = 0;

    /* Check boundary and timing contracts before running complete motion traces. */
    CHECK(sizeof(rotation_context_t) <= CONTEXT_BUDGET);
    prv_check_api();
    prv_check_irregular();
    prv_check_full_ring();
    prv_check_delta_domain();
    prv_check_admission();
    prv_check_rounding();
    prv_check_overflows();
    prv_check_derivative_timing();
    prv_check_irregular_acceleration();
    prv_check_motion_ramps();
    prv_check_center_hold();
    prv_check_freshness();
    prv_check_stop();
    prv_check_reversal();

    /* Report the outcome independently of build type and assertion settings. */
    if (failures != ZERO)
    {
        ret = TEST_FAILURE;
    }

    /* Summarize the exact number of observations on success. */
    if (ret == 0)
    {
        (void)printf("%" PRIu32 " independent checks passed; rotation_context_t=%" PRIu32 " bytes.\n", checks,
                     (uint32_t)sizeof(rotation_context_t));
    }

    return ret;
}

