/**
 * \file            bench_main.c
 * \brief           ESP-IDF application entry point with opt-in diagnostics and acquisition.
 */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include "bench_main.h"

#include "sdkconfig.h"

#if defined(CONFIG_BENCH_SENSOR_DIAGNOSTIC) /* Pull in the optional diagnostic entry point. */
#include "bench_sensor_diag.h"
#elif defined(CONFIG_BENCH_REAL) || defined(CONFIG_BENCH_SIMULATED) /* Start an explicit bench profile. */
#include "bench_app.h"
#endif /* Selected application profile. */

/******************************************************************************/
/*                        PUBLIC FUNCTION DEFINITIONS                         */
/******************************************************************************/

/**
 * \brief           Start the selected bench function after ESP-IDF startup.
 */
void app_main(void)
{
#if defined(CONFIG_BENCH_SENSOR_DIAGNOSTIC) /* Start the static owner only in the dedicated profile. */
    /* Delegate ownership of the bus and the acquisition schedule to the diagnostic task. */
    (void)bench_sensor_diag_start();
#elif defined(CONFIG_BENCH_REAL) || defined(CONFIG_BENCH_SIMULATED) /* Start an explicit bench profile. */
    /* Delegate lifecycle and periodic work to the two reserved owners. */
    (void)bench_runtime_run();
#endif                                                              /* Selected application profile. */
}

