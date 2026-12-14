/**
 * \file            hub_app.h
 * \brief           Configuration hub glue for the CONFIG_BENCH_HUB profile.
 *
 * The hub reuses the two existing owners (D-09, SWR049: no new task):
 * - the acquisition task forwards each AS5600 diagnostic to the magnet test;
 * - the service task starts the hub once and steps it every iteration
 *   (TC01 channel, status LED at <= 50 Hz, button sampled every 10 ms).
 */
#ifndef HUB_APP_H
#define HUB_APP_H

#include <stdint.h>

#include "bench_app.h"
#include "bench_types.h"
#include "sensor_port.h"

#if defined(__cplusplus)
extern "C"
{
#endif

/** Start NVS settings, Wi-Fi (AP/portal/station), hub HTTP and TC01. Service task. */
int32_t hub_app_start(void);

/** Bounded, non-blocking hub work; copies the live rotation at 10 Hz. Service task. */
void hub_app_step(bench_app_t* app, uint64_t now_us);

/**
 * Publish one acquisition slot to the UD01 stream. Acquisition task, lock-free.
 * \param[in] scheduled_us: due time of this slot.
 * \param[in] skipped: slots skipped before it.
 * \param[in] status: AS5600 STATUS cached for this slot.
 */
void hub_app_on_slot(const sensor_sample_t* sample, const sensor_port_attempt_t* attempt, int32_t raw_error,
                     uint8_t status, uint64_t scheduled_us, uint32_t skipped);

/** Feed one diagnostic to the magnet test. Acquisition task, no I2C traffic. */
void hub_app_on_diagnostic(const sensor_sample_t* sample, const sensor_diagnostic_t* diagnostic);

#if defined(__cplusplus)
}
#endif

#endif /* HUB_APP_H */
