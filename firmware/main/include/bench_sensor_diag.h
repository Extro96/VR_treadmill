/**
 * \file            bench_sensor_diag.h
 * \brief           Opt-in serial sensor observation task.
 */

#ifndef BENCH_SENSOR_DIAG_H
#define BENCH_SENSOR_DIAG_H /* Opt-in serial sensor observation task. */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include <stdint.h>

/******************************************************************************/
/*                         PUBLIC FUNCTION PROTOTYPES                         */
/******************************************************************************/

#if defined(__cplusplus) /* Establish C linkage for C++ consumers. */
extern "C"
{
#endif /* defined(__cplusplus) */

int32_t bench_sensor_diag_start(void);

#if defined(__cplusplus) /* Close C linkage for C++ consumers. */
}
#endif /* defined(__cplusplus) */

#endif /* BENCH_SENSOR_DIAG_H */

