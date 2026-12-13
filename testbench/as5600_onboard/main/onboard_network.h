/* SPDX-License-Identifier: MIT */
/**
 * \file            onboard_network.h
 * \brief           Service-owned station lifecycle and HTTP binding.
 */

#ifndef ONBOARD_NETWORK_H
#define ONBOARD_NETWORK_H /* Network header guard. */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include "onboard.h"

/******************************************************************************/
/*                               PUBLIC DEFINES                               */
/******************************************************************************/

/* ---------------------------- RESOURCE DEFINES ---------------------------- */
#define ONBOARD_NET_OWN_LIMIT UINT32_C(4096) /* Application-owned network static memory ceiling. */

/******************************************************************************/
/*                         PUBLIC FUNCTION PROTOTYPES                         */
/******************************************************************************/

#if defined(__cplusplus) /* Public C linkage. */
extern "C"
{
#endif /* defined(__cplusplus) */
int32_t onboard_network_start(void);
void onboard_network_tick(void);
void onboard_network_metrics(onboard_metrics_t* metrics);
#if defined(__cplusplus) /* Close public C linkage. */
}
#endif /* defined(__cplusplus) */
#endif /* ONBOARD_NETWORK_H */

