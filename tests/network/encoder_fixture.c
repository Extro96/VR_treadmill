/**
 * \file            encoder_fixture.c
 * \brief           Emit actual fixed HTTP encoder records for independent page validation.
 */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include <stdio.h>
#include <string.h>

#include "bench_http.h"

/******************************************************************************/
/*                              PRIVATE DEFINES                               */
/******************************************************************************/

/* ----------------------------- VALUE DEFINES ------------------------------ */

#define FIXTURE_ZERO UINT32_C(0)               /* Empty scalar value. */
#define FIXTURE_ONE UINT32_C(1)                /* One nonzero test value. */
#define FIXTURE_ZERO_US UINT64_C(0)            /* Empty microsecond timestamp. */
#define FIXTURE_BUFFER_ZERO UINT8_C(0)         /* Initial byte value for fixture buffers. */
#define FIXTURE_SAMPLE_US UINT64_C(1000000)    /* Nominal sample timestamp. */
#define FIXTURE_PUBLISHED_US UINT64_C(1000100) /* Nominal publication timestamp. */
#define FIXTURE_RAW UINT16_C(1234)             /* Valid AS5600 raw angle. */
#define FIXTURE_RAW_MAX UINT16_C(4095)         /* Maximum twelve-bit AS5600 raw angle. */
#define FIXTURE_STATUS UINT8_C(32)             /* Magnetic field detected status bit. */
#define FIXTURE_AGC UINT8_C(128)               /* Representative automatic gain. */
#define FIXTURE_MAGNITUDE UINT16_C(882)        /* Representative magnetic magnitude. */
#define FIXTURE_ANGLE UINT32_C(108457)         /* Representative modular millidegree angle. */
#define FIXTURE_SPEED INT32_C(-120000)         /* Representative signed angular speed. */
#define FIXTURE_ACCELERATION INT32_C(240000)   /* Representative signed acceleration. */
#define FIXTURE_FAILURE ((int32_t)1)           /* Fixture process failure. */

/******************************************************************************/
/*                       PUBLIC FUNCTION DEFINITIONS                          */
/******************************************************************************/

/**
 * \brief           Provide an unused link stub for the HTTP preparation API.
 * \param[in,out]   app: Unused acquisition application.
 * \param[out]      destination: Unused snapshot destination.
 * \return          `BENCH_ERROR_STATE` because this fixture calls only the encoder.
 */
int32_t bench_snapshot_copy(bench_app_t* app, bench_snapshot_t* destination)
{
    int32_t ret = 0;

    /* Keep the fixture link complete without exercising application ownership. */
    (void)app;
    (void)destination;
    ret = BENCH_ERROR_STATE;

    return ret;
}

/**
 * \brief           Emit fixed JSON records produced by the C encoder.
 * \return          `0` on success, an error code otherwise.
 */
int32_t main(void)
{
    bench_snapshot_t snapshot = {.boot_id = FIXTURE_ZERO_US};
    bench_response_context_t response = {.simulated = FALSE};
    uint8_t bytes[BENCH_HTTP_JSON_BYTES] = {[FIXTURE_ZERO] = FIXTURE_BUFFER_ZERO};
    uint32_t length = FIXTURE_ZERO;
    int32_t ret = 0;

    /* Populate a measured record with every valid optional field. */
    snapshot.boot_id = UINT64_MAX;
    snapshot.sequence = UINT32_MAX;
    snapshot.sample.sample_us = FIXTURE_SAMPLE_US;
    snapshot.sample.bus_duration_us = FIXTURE_ONE;
    snapshot.sample.raw_angle = FIXTURE_RAW;
    snapshot.sample.valid = TRUE;
    snapshot.raw_attempt.duration_us = FIXTURE_ONE;
    snapshot.raw_attempt.duration_present = TRUE;
    snapshot.diagnostic.status = FIXTURE_STATUS;
    snapshot.diagnostic.automatic_gain = FIXTURE_AGC;
    snapshot.diagnostic.magnitude = FIXTURE_MAGNITUDE;
    snapshot.diagnostic.status_present = TRUE;
    snapshot.diagnostic.quality_present = TRUE;
    snapshot.diagnostic.magnet_ok = TRUE;
    snapshot.rotation.speed_center_us = FIXTURE_SAMPLE_US;
    snapshot.rotation.acceleration_center_us = FIXTURE_SAMPLE_US;
    snapshot.rotation.angle_mdeg = FIXTURE_ANGLE;
    snapshot.rotation.speed_mdeg_per_second = FIXTURE_SPEED;
    snapshot.rotation.acceleration_mdeg_per_second_squared = FIXTURE_ACCELERATION;
    snapshot.rotation.angle_valid = TRUE;
    snapshot.rotation.speed_valid = TRUE;
    snapshot.rotation.acceleration_valid = TRUE;
    snapshot.rotation.phase = BENCH_PHASE_ACCELERATING;
    snapshot.phase_counts.accelerating = FIXTURE_ONE;
    snapshot.phase_counts.last_phase_us = FIXTURE_SAMPLE_US;
    snapshot.published_us = FIXTURE_PUBLISHED_US;
    snapshot.sample_interval_us = FIXTURE_ONE;
    snapshot.sample_age_us = FIXTURE_ONE;
    snapshot.diagnostic_age_us = FIXTURE_ONE;
    snapshot.sample_age_present = TRUE;
    snapshot.diagnostic_age_present = TRUE;
    response.network.state = BENCH_NETWORK_READY;
    response.network.ipv4_present = TRUE;
    (void)memcpy(response.network.ipv4, "192.168.1.2", sizeof("192.168.1.2"));

    /* Emit a real-source JSON contract record. */
    ret = bench_encode_snapshot(&snapshot, &response, bytes, BENCH_HTTP_JSON_BYTES, &length);
    if (ret == 0)
    {
        (void)printf("REAL %s\n", (const char*)bytes);
    }

    /* Emit the identical measured record through the simulated profile source. */
    if (ret == 0)
    {
        response.simulated = TRUE;
        ret = bench_encode_snapshot(&snapshot, &response, bytes, BENCH_HTTP_JSON_BYTES, &length);
        if (ret == 0)
        {
            (void)printf("SIMULATED %s\n", (const char*)bytes);
        }
    }

    /* Emit numeric extrema while keeping all timestamp and validity dependencies coherent. */
    if (ret == 0)
    {
        snapshot.sample.sample_us = UINT64_MAX;
        snapshot.published_us = UINT64_MAX;
        snapshot.rotation.speed_center_us = UINT64_MAX;
        snapshot.rotation.acceleration_center_us = UINT64_MAX;
        snapshot.sample.bus_duration_us = UINT32_MAX;
        snapshot.raw_attempt.duration_us = UINT32_MAX;
        snapshot.sample_age_us = UINT32_MAX;
        snapshot.sample_interval_us = UINT32_MAX;
        snapshot.diagnostic_age_us = UINT32_MAX;
        snapshot.sample.raw_angle = FIXTURE_RAW_MAX;
        snapshot.diagnostic.status = UINT8_MAX;
        snapshot.diagnostic.automatic_gain = UINT8_MAX;
        snapshot.diagnostic.magnitude = UINT16_MAX;
        snapshot.rotation.angle_mdeg = UINT32_MAX;
        snapshot.rotation.speed_mdeg_per_second = INT32_MIN;
        snapshot.rotation.acceleration_mdeg_per_second_squared = INT32_MAX;
        snapshot.phase_counts.stopped = UINT32_MAX;
        snapshot.phase_counts.steady = UINT32_MAX;
        snapshot.phase_counts.accelerating = UINT32_MAX;
        snapshot.phase_counts.decelerating = UINT32_MAX;
        snapshot.phase_counts.reversing = UINT32_MAX;
        snapshot.phase_counts.invalid = UINT32_MAX;
        snapshot.phase_counts.last_phase_us = UINT64_MAX;
        snapshot.counters.bus_error = UINT32_MAX;
        snapshot.counters.diagnostic_error = UINT32_MAX;
        snapshot.counters.missed_deadline = UINT32_MAX;
        snapshot.counters.publish_drop = UINT32_MAX;
        response.counters.reject = UINT32_MAX;
        response.counters.json_overflow = UINT32_MAX;
        response.network.reconnect_count = UINT32_MAX;
        ret = bench_encode_snapshot(&snapshot, &response, bytes, BENCH_HTTP_JSON_BYTES, &length);
        if (ret == 0)
        {
            (void)printf("EXTREME %s\n", (const char*)bytes);
        }
    }

    /* Emit the known initial unknown measurement domain with zero timestamps. */
    if (ret == 0)
    {
        (void)memset(&snapshot, FIXTURE_ZERO, sizeof(snapshot));
        (void)memset(&response, FIXTURE_ZERO, sizeof(response));
        snapshot.rotation.phase = BENCH_PHASE_WARMUP;
        ret = bench_encode_snapshot(&snapshot, &response, bytes, BENCH_HTTP_JSON_BYTES, &length);
        if (ret == 0)
        {
            (void)printf("INITIAL %s\n", (const char*)bytes);
        }
    }

    /* Return a nonzero process status if any record could not be encoded. */
    if (ret != 0)
    {
        ret = FIXTURE_FAILURE;
    }

    return ret;
}
