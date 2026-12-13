/* SPDX-License-Identifier: MIT */
/**
 * \file            onboard_tcp_trace.h
 * \brief           Service interface for the station TCP handshake trace.
 */

#ifndef ONBOARD_TCP_TRACE_H
#define ONBOARD_TCP_TRACE_H /* TCP trace header guard. */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include <stdint.h>

/******************************************************************************/
/*                               PUBLIC DEFINES                               */
/******************************************************************************/

/* ---------------------------- RESOURCE DEFINES ---------------------------- */
#define ONBOARD_TCP_TRACE_STATIC_LIMIT UINT32_C(720) /* Diagnostic queues and control storage ceiling. */

/******************************************************************************/
/*                         PUBLIC FUNCTION PROTOTYPES                         */
/******************************************************************************/

#if defined(__cplusplus) /* Public C linkage. */
extern "C"
{
#endif /* defined(__cplusplus) */

void onboard_tcp_trace_drain(void);
void onboard_tcp_trace_health(void);

#if defined(__cplusplus) /* Close public C linkage. */
}
#endif /* defined(__cplusplus) */

#endif /* ONBOARD_TCP_TRACE_H */

