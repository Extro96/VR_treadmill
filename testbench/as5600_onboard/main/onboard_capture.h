/* SPDX-License-Identifier: MIT */
/**
 * \file            onboard_capture.h
 * \brief           Bounded immutable export of acquisition captures.
 */

#ifndef ONBOARD_CAPTURE_H
#define ONBOARD_CAPTURE_H /* Onboard capture header guard. */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include <stdbool.h>
#include <stdint.h>
#include "onboard.h"

/******************************************************************************/
/*                               PUBLIC DEFINES                               */
/******************************************************************************/

/* ---------------------------- CAPTURE DEFINES ---------------------------- */

#define ONBOARD_CAPTURE_CAPACITY UINT32_C(256)      /* Retained acquisition captures. */
#define ONBOARD_CAPTURE_MAX_ROWS UINT32_C(32)       /* Maximum rows in one export. */
#define ONBOARD_CAPTURE_HEADER_BYTES UINT32_C(28)   /* CAP1 binary header width. */
#define ONBOARD_CAPTURE_ROW_BYTES UINT32_C(36)      /* One CAP1 binary row width. */
#define ONBOARD_CAPTURE_EXPORT_BYTES UINT32_C(1180) /* Header plus maximum row payload. */
#define ONBOARD_CAPTURE_STATIC_BYTES UINT32_C(9300) /* Maximum static storage allowance. */

/* ------------------------- UDP CAPTURE DEFINES ---------------------------- */

#define ONBOARD_CAPTURE_UDP_HEADER_BYTES UINT32_C(16) /* UDP signature, reserved field, and session width. */
#define ONBOARD_CAPTURE_UDP_BYTES (ONBOARD_CAPTURE_UDP_HEADER_BYTES + ONBOARD_CAPTURE_ROW_BYTES) /* Datagram width. */

/******************************************************************************/
/*                         PUBLIC FUNCTION PROTOTYPES                         */
/******************************************************************************/

#if defined(__cplusplus) /* Public C linkage for independent consumers. */
extern "C"
{
#endif /* defined(__cplusplus) */

void onboard_capture_init(uint64_t session);
void onboard_capture_record(const onboard_input_t* input, int32_t admission_error);
int32_t onboard_capture_export(uint32_t after, bool initial, void* output, uint32_t capacity, uint32_t* length);
int32_t onboard_capture_latest_udp(uint32_t after, void* output, uint32_t capacity, uint32_t* sequence,
                                   uint64_t* sensor_end_us);

#if defined(__cplusplus) /* Close public C linkage. */
}
#endif /* defined(__cplusplus) */

#endif /* ONBOARD_CAPTURE_H */

