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

#if defined(__cplusplus) /* Close public C linkage. */
}
#endif /* defined(__cplusplus) */

#endif /* ONBOARD_CAPTURE_H */
