/* SPDX-License-Identifier: MIT */
/**
 * \file            onboard_stream.h
 * \brief           Service-owned live capture stream.
 */

#ifndef ONBOARD_STREAM_H
#define ONBOARD_STREAM_H /* Stream header guard. */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include <stdbool.h>
#include <stdint.h>

/******************************************************************************/
/*                               PUBLIC DEFINES                               */
/******************************************************************************/

/* ---------------------------- RESOURCE DEFINES ---------------------------- */
#define ONBOARD_STREAM_STATIC_LIMIT UINT32_C(1280) /* Stream state included in the existing network budget. */
#define ONBOARD_STREAM_SOCKETS UINT32_C(2)         /* Socket reservation covers the reference TCP profile. */

/******************************************************************************/
/*                         PUBLIC FUNCTION PROTOTYPES                         */
/******************************************************************************/

#if defined(__cplusplus) /* Public C linkage. */
extern "C"
{
#endif /* defined(__cplusplus) */

void onboard_stream_tick(bool enabled);

#if defined(__cplusplus) /* Close public C linkage. */
}
#endif /* defined(__cplusplus) */

#endif /* ONBOARD_STREAM_H */

