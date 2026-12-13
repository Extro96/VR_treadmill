/**
 * \file            esp_timer.h
 * \brief           Timer entry point from ESP-IDF v6.1.1 used by the host adapter tests.
 */

#ifndef SENSOR_TEST_ESP_TIMER_H
#define SENSOR_TEST_ESP_TIMER_H /* Standalone shim header guard. */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include <stdint.h>

/******************************************************************************/
/*                         PUBLIC FUNCTION PROTOTYPES                         */
/******************************************************************************/

#if defined(__cplusplus) /* SDK C linkage. */
extern "C"
{
#endif /* defined(__cplusplus) */

int64_t esp_timer_get_time(void);

#if defined(__cplusplus) /* Close SDK C linkage. */
}
#endif /* defined(__cplusplus) */

#endif /* SENSOR_TEST_ESP_TIMER_H */

