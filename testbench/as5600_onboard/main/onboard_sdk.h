/* SPDX-License-Identifier: MIT */
/**
 * \file            onboard_sdk.h
 * \brief           Standalone ESP-IDF application entry point.
 */
#ifndef ONBOARD_SDK_H
#define ONBOARD_SDK_H /* SDK entry header guard. */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include "onboard.h"

/******************************************************************************/
/*                         PUBLIC FUNCTION PROTOTYPES                         */
/******************************************************************************/

#if defined(__cplusplus) /* SDK C linkage. */
extern "C"
{
#endif /* defined(__cplusplus) */
int32_t onboard_sdk_snapshot(onboard_value_t* value);
void app_main(void);
#if defined(__cplusplus) /* Close SDK C linkage. */
}
#endif /* defined(__cplusplus) */

#endif /* ONBOARD_SDK_H */

