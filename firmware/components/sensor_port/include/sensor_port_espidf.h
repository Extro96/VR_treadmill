/**
 * \file            sensor_port_espidf.h
 * \brief           ESP-IDF HP sensor transport adapter.
 */

#ifndef SENSOR_PORT_ESPIDF_H
#define SENSOR_PORT_ESPIDF_H /* ESP-IDF HP sensor transport adapter. */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include "sensor_port.h"

/******************************************************************************/
/*                                PUBLIC TYPES                                */
/******************************************************************************/

/**
 * \brief           Caller-owned storage for the pinned synchronous HP backend.
 *
 * Initialize to zero. Handles are opaque and accessed only inside the adapter.
 */
typedef struct sensor_port_espidf
{
    void* bus;        /*!< SDK HP bus handle. */
    void* device;     /*!< SDK device handle. */
    bool quarantined; /*!< Constructor failed with opaque internal cleanup. */
} sensor_port_espidf_t;

/******************************************************************************/
/*                         PUBLIC FUNCTION PROTOTYPES                         */
/******************************************************************************/

#if defined(__cplusplus) /* Establish C linkage for C++ consumers. */
extern "C"
{
#endif /* defined(__cplusplus) */

int32_t sensor_port_espidf_bind(sensor_port_t* port, sensor_port_espidf_t* backend);

#if defined(__cplusplus) /* Close C linkage for C++ consumers. */
}
#endif /* defined(__cplusplus) */

#endif /* SENSOR_PORT_ESPIDF_H */

