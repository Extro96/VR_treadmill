/**
 * \file            bench_app.h
 * \brief           Portable acquisition ownership and target application lifecycle.
 */

#ifndef BENCH_APP_H
#define BENCH_APP_H /* Bench application header guard. */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include "bench_snapshot.h"

/******************************************************************************/
/*                               PUBLIC DEFINES                               */
/******************************************************************************/

/* ---------------------------- PROFILE DEFINES ----------------------------- */

#define BENCH_SAMPLE_PERIOD_US UINT32_C(10000)       /* Absolute acquisition grid period. */
#define BENCH_SAMPLE_MAX_INTERVAL_US UINT32_C(20000) /* Inclusive sample interval and freshness bound. */
#define BENCH_DIAGNOSTIC_PERIOD_US UINT32_C(100000)  /* Earliest spacing between STATUS transactions. */
#define BENCH_DIAGNOSTIC_MAX_AGE_US UINT32_C(250000) /* Inclusive magnetic STATUS freshness bound. */

/******************************************************************************/
/*                         PUBLIC FUNCTION PROTOTYPES                         */
/******************************************************************************/

#if defined(__cplusplus) /* Establish C linkage for C++ consumers. */
extern "C"
{
#endif /* defined(__cplusplus) */

int32_t bench_validate_config(const bench_config_t* config);
int32_t bench_app_prepare(bench_app_t* app, const bench_config_t* config, uint64_t boot_id, sensor_port_clock_fn clock,
                          const void* clock_context);
int32_t bench_app_open(bench_app_t* app);
int32_t bench_app_arm(bench_app_t* app, uint64_t now_us);
int32_t bench_acquisition_step(bench_app_t* app, uint64_t now_us);
int32_t bench_supervise(bench_app_t* app, uint64_t now_us);
int32_t bench_app_close(bench_app_t* app);
void bench_app_service_heartbeat(bench_app_t* app, uint64_t now_us);

int32_t bench_init(bench_app_t* app, const bench_config_t* config);
int32_t bench_start(bench_app_t* app);
int32_t bench_stop(bench_app_t* app);
int32_t bench_runtime_run(void);

#if defined(__cplusplus) /* Close C linkage for C++ consumers. */
}
#endif /* defined(__cplusplus) */

#endif /* BENCH_APP_H */

