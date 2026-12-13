/**
 * \file            bench_network_sdk.h
 * \brief           Service-owned ESP-IDF station and bounded HTTP integration.
 */

#ifndef BENCH_NETWORK_SDK_H
#define BENCH_NETWORK_SDK_H /* Network SDK integration header guard. */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include "bench_app.h"

/******************************************************************************/
/*                         PUBLIC FUNCTION PROTOTYPES                         */
/******************************************************************************/

#if defined(__cplusplus) /* Establish C linkage for C++ consumers. */
extern "C"
{
#endif /* defined(__cplusplus) */

int32_t bench_network_sdk_start(bench_app_t* app, uint64_t now_us, bool simulated);
void bench_network_sdk_step(uint64_t now_us);
void bench_network_sdk_stop(void);

#if defined(__cplusplus) /* Close C linkage for C++ consumers. */
}
#endif /* defined(__cplusplus) */

#endif /* BENCH_NETWORK_SDK_H */

