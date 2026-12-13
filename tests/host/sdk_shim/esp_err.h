/**
 * \file            esp_err.h
 * \brief           Status subset of ESP-IDF v6.1.1 used by the host adapter tests.
 */

#ifndef SENSOR_TEST_ESP_ERR_H
#define SENSOR_TEST_ESP_ERR_H /* Standalone shim header guard. */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include <stdint.h>

/******************************************************************************/
/*                               PUBLIC DEFINES                               */
/******************************************************************************/

/* ---------------------------- SDK STATUS CODES ---------------------------- */

#define ESP_OK (0)                       /* API success. */
#define ESP_FAIL (-1)                    /* Generic SDK failure. */
#define ESP_ERR_NO_MEM (0x101)           /* SDK allocation failed. */
#define ESP_ERR_INVALID_ARG (0x102)      /* SDK argument rejected. */
#define ESP_ERR_INVALID_STATE (0x103)    /* SDK object is in the wrong state. */
#define ESP_ERR_NOT_FOUND (0x105)        /* Requested SDK resource is missing. */
#define ESP_ERR_NOT_SUPPORTED (0x106)    /* Operation is unsupported. */
#define ESP_ERR_TIMEOUT (0x107)          /* API returned an explicit timeout. */
#define ESP_ERR_INVALID_RESPONSE (0x108) /* Ambiguous synchronous I2C response failure. */

/******************************************************************************/
/*                                PUBLIC TYPES                                */
/******************************************************************************/

/** \brief SDK error status ABI on the pinned ESP32 target. */
typedef int32_t esp_err_t;

#endif /* SENSOR_TEST_ESP_ERR_H */

