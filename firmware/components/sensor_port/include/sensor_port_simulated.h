/**
 * \file            sensor_port_simulated.h
 * \brief           Static AS5600 register model for the synchronous sensor port.
 */

#ifndef SENSOR_PORT_SIMULATED_H
#define SENSOR_PORT_SIMULATED_H /* Simulated port header guard. */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include "sensor_port.h"

/******************************************************************************/
/*                               PUBLIC DEFINES                               */
/******************************************************************************/

/* ---------------------------- REGISTER DEFINES ---------------------------- */

#define SENSOR_SIM_REG_STATUS ((uint8_t)0x0b)    /* Magnetic STATUS. */
#define SENSOR_SIM_REG_RAW ((uint8_t)0x0c)       /* Raw angle, followed by low byte. */
#define SENSOR_SIM_REG_GAIN ((uint8_t)0x1a)      /* Automatic gain. */
#define SENSOR_SIM_REG_MAGNITUDE ((uint8_t)0x1b) /* Magnitude, followed by low byte. */
#define SENSOR_SIM_REGISTER_COUNT UINT32_C(0x1d) /* Space through the last readable register. */

/******************************************************************************/
/*                                PUBLIC TYPES                                */
/******************************************************************************/

/**
 * \brief           Caller-owned register model with an optional deterministic angle ramp.
 *
 * Zero initialize before binding. Tests may set registers and inject a fault at
 * one register between calls by the same serialized owner.
 */
typedef struct sensor_port_simulated
{
    sensor_port_clock_fn clock;                   /*!< External monotonic clock. */
    const void* clock_context;                    /*!< External clock callback context. */
    uint64_t origin_us;                           /*!< Time origin for the angle ramp. */
    uint32_t attempts;                            /*!< Total transaction attempts, saturating. */
    sensor_port_cause_t fault_cause;              /*!< Injected cause or SENSOR_PORT_CAUSE_NONE. */
    uint8_t registers[SENSOR_SIM_REGISTER_COUNT]; /*!< Simulated register values. */
    uint8_t fault_register;                       /*!< Register pointer that selects the injected fault. */
    bool automatic_angle;                         /*!< Derive angle from time for the target demonstration. */
    bool opened;                                  /*!< Port initialized for reads. */
} sensor_port_simulated_t;

/******************************************************************************/
/*                         PUBLIC FUNCTION PROTOTYPES                         */
/******************************************************************************/

#if defined(__cplusplus) /* Establish C linkage for C++ consumers. */
extern "C"
{
#endif /* defined(__cplusplus) */

int32_t sensor_port_simulated_bind(sensor_port_t* port, sensor_port_simulated_t* backend, sensor_port_clock_fn clock,
                                   const void* clock_context);

#if defined(__cplusplus) /* Close C linkage for C++ consumers. */
}
#endif /* defined(__cplusplus) */

#endif /* SENSOR_PORT_SIMULATED_H */

