/**
 * \file            bench_types.h
 * \brief           Shared measurement, configuration and status types for the sensor bench.
 */

#ifndef BENCH_TYPES_H
#define BENCH_TYPES_H /* Sensor bench types header guard. */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include <stdbool.h>
#include <stdint.h>

/******************************************************************************/
/*                               PUBLIC DEFINES                               */
/******************************************************************************/

/* --------------------------- BOOLEAN DEFINES ----------------------------- */

#define TRUE ((bool)true)   /* Logical true. */
#define FALSE ((bool)false) /* Logical false. */

/* ----------------------------- ERROR DEFINES ------------------------------ */

#define BENCH_ERROR_ARGUMENT ((int32_t) - 1)   /* Missing or out-of-domain API argument. */
#define BENCH_ERROR_STATE ((int32_t) - 2)      /* Context is not initialized. */
#define BENCH_ERROR_IO ((int32_t) - 3)         /* Sensor read failed. */
#define BENCH_ERROR_TIMEOUT ((int32_t) - 4)    /* Measured transaction exceeded the limit. */
#define BENCH_ERROR_RANGE ((int32_t) - 5)      /* Value outside the configured domain. */
#define BENCH_ERROR_DIAGNOSTIC ((int32_t) - 6) /* Magnetic status unavailable, unhealthy or stale. */
#define BENCH_ERROR_TIMING ((int32_t) - 7)     /* Sample or estimate times are inconsistent. */
#define BENCH_ERROR_OVERFLOW ((int32_t) - 8)   /* Arithmetic result cannot be represented. */
#define BENCH_ERROR_NO_MEMORY ((int32_t) - 9)  /* An SDK component could not allocate its internal resources. */

#define BENCH_ERROR_BUSY ((int32_t) - 12) /* A single-attempt copy or publication was busy. */

/* ------------------------- ROTATION PHASE DEFINES ------------------------- */

#define BENCH_PHASE_WARMUP ((uint32_t)0)       /* Waiting for a qualified estimate. */
#define BENCH_PHASE_STOPPED ((uint32_t)1)      /* Confirmed stop. */
#define BENCH_PHASE_STEADY ((uint32_t)2)       /* Qualified stable speed. */
#define BENCH_PHASE_ACCELERATING ((uint32_t)3) /* Qualified increase in speed magnitude. */
#define BENCH_PHASE_DECELERATING ((uint32_t)4) /* Qualified decrease in speed magnitude. */
#define BENCH_PHASE_REVERSING ((uint32_t)5)    /* Direction changed and awaits a fresh derivative. */
#define BENCH_PHASE_INVALID ((uint32_t)6)      /* Measurement or estimate rejected. */

/******************************************************************************/
/*                                PUBLIC TYPES                                */
/******************************************************************************/

#if defined(__cplusplus) /* C linkage for C++ consumers. */
extern "C"
{
#endif /* defined(__cplusplus) */

/**
 * \brief           Sensor bench configuration, immutable during a session.
 */
typedef struct bench_config
{
    uint32_t bus_clock_hz;                     /*!< I2C clock frequency in Hz. */
    uint32_t sda_pin;                          /*!< I2C data pin. */
    uint32_t scl_pin;                          /*!< I2C clock pin. */
    uint32_t sample_period_us;                 /*!< Nominal acquisition period in microseconds. */
    uint32_t sample_max_interval_us;           /*!< Maximum interval between admitted samples. */
    uint32_t bus_timeout_us;                   /*!< Timeout requested from the bus port. */
    uint32_t diagnostic_period_us;             /*!< Nominal diagnostic period in microseconds. */
    uint32_t diagnostic_max_age_us;            /*!< Maximum magnetic status age in microseconds. */
    uint32_t speed_window_length;              /*!< Number of deltas in a full velocity window. */
    uint32_t acceleration_interval_us;         /*!< Minimum separation of velocity centers. */
    uint32_t acceleration_max_age_us;          /*!< Maximum age of an acceleration center. */
    uint32_t max_speed_mdeg_per_second;        /*!< Maximum velocity magnitude in millidegrees per second. */
    uint32_t stop_threshold_mdeg_per_second;   /*!< Exclusive upper magnitude for a stop candidate. */
    uint32_t resume_threshold_mdeg_per_second; /*!< Inclusive lower magnitude for resume and direction. */
    uint32_t phase_enter_threshold;            /*!< Magnitude rate required to enter a nonsteady phase. */
    uint32_t phase_exit_threshold;             /*!< Magnitude rate inside the stable band. */
    uint32_t stop_hold_us;                     /*!< Confirmation time for a stop in microseconds. */
    uint32_t phase_hold_us;                    /*!< Confirmation time between motion proofs. */
    int32_t speed_sign;                        /*!< Mounting sign applied to velocity. */
    uint16_t delta_slack_counts;               /*!< Additional counts allowed in the per-sample bound. */
} bench_config_t;

/**
 * \brief           Current raw angle acquisition.
 */
typedef struct sensor_sample
{
    uint64_t sample_us;       /*!< Read completion on the monotonic microsecond clock. */
    uint32_t bus_duration_us; /*!< Measured bus transaction duration in microseconds. */
    uint16_t raw_angle;       /*!< Raw angle in sensor counts. */
    bool valid;               /*!< The bus read returned an angle. */
} sensor_sample_t;

/**
 * \brief           Magnetic status and optional sensor quality diagnostics.
 */
typedef struct sensor_diagnostic
{
    uint64_t status_time_us;  /*!< Acquisition time of magnetic status. */
    uint64_t quality_time_us; /*!< Acquisition time of optional quality fields. */
    uint16_t magnitude;       /*!< Raw magnitude. */
    uint8_t status;           /*!< Raw magnetic status. */
    uint8_t automatic_gain;   /*!< Raw automatic gain. */
    bool status_present;      /*!< Magnetic status is available. */
    bool quality_present;     /*!< Gain and magnitude are available. */
    bool magnet_ok;           /*!< Magnetic status qualifies motion. */
} sensor_diagnostic_t;

/**
 * \brief           Rotation measurement with independently valid angle and derivatives.
 */
typedef struct rotation_result
{
    uint64_t speed_center_us;                     /*!< Center of the velocity window. */
    uint64_t acceleration_center_us;              /*!< Center of the two velocity estimates. */
    uint32_t angle_mdeg;                          /*!< Raw angle in millidegrees. */
    uint32_t phase;                               /*!< Current BENCH_PHASE code. */
    int32_t speed_mdeg_per_second;                /*!< Signed angular velocity. */
    int32_t acceleration_mdeg_per_second_squared; /*!< Signed angular acceleration. */
    bool angle_valid;                             /*!< Raw angle is available. */
    bool speed_valid;                             /*!< Velocity is available. */
    bool acceleration_valid;                      /*!< Acceleration is available and fresh. */
    bool acceleration_updated;                    /*!< A fresh acceleration was computed on this call. */
} rotation_result_t;

#if defined(__cplusplus) /* Close C linkage for C++ consumers. */
}
#endif /* defined(__cplusplus) */

#endif /* BENCH_TYPES_H */

