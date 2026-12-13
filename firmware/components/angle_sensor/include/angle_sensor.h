/**
 * \file            angle_sensor.h
 * \brief           AS5600 raw angle and magnetic diagnostics.
 */

#ifndef ANGLE_SENSOR_H
#define ANGLE_SENSOR_H /* AS5600 raw angle and magnetic diagnostics. */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include "sensor_port.h"

/******************************************************************************/
/*                               PUBLIC DEFINES                               */
/******************************************************************************/

/* -------------------------- AS5600 STATUS DEFINES -------------------------- */

#define ANGLE_SENSOR_MD_MASK ((uint8_t)0x20) /* Magnet detected. */
#define ANGLE_SENSOR_ML_MASK ((uint8_t)0x10) /* Field too weak. */
#define ANGLE_SENSOR_MH_MASK ((uint8_t)0x08) /* Field too strong. */

/******************************************************************************/
/*                                PUBLIC TYPES                                */
/******************************************************************************/

/**
 * \brief           Prepare one pending sensor read in the owner task.
 * \param[in]       context: Optional standalone preparation context.
 * \return          `TRUE` to continue admission, or `FALSE` to defer without a transfer.
 *
 * The callback must be bounded and must leave the sensor and port state untouched.
 */
typedef bool (*angle_sensor_prepare_fn)(const void* context);

/**
 * \brief           Caller-owned AS5600 context for one serialized acquisition task.
 *
 * Zero initialize before first use. The port and configuration are borrowed.
 * Only the owner task may inspect or update this state.
 */
typedef struct angle_sensor
{
    sensor_diagnostic_t diagnostic;        /*!< Last accepted diagnostic values. */
    sensor_port_t* port;                   /*!< Borrowed transport port. */
    const bench_config_t* config;          /*!< Immutable port configuration. */
    uint64_t next_cycle_us;                /*!< Earliest start time of next STATUS cycle. */
    uint64_t last_time_us;                 /*!< Last accepted clock observation by this owner. */
    uint8_t bytes[SENSOR_PORT_MAX_LENGTH]; /*!< Caller-owned register decoding scratch. */
    uint8_t step;                          /*!< Optional transaction pending in the cycle. */
    uint8_t pending_gain;                  /*!< Same-cycle gain awaiting matching magnitude. */
    bool time_present;                     /*!< A prior clock observation is available. */
    bool initialized;                      /*!< Port and configuration were associated. */
} angle_sensor_t;

/******************************************************************************/
/*                         PUBLIC FUNCTION PROTOTYPES                         */
/******************************************************************************/

#if defined(__cplusplus) /* Establish C linkage for C++ consumers. */
extern "C"
{
#endif /* defined(__cplusplus) */

int32_t angle_sensor_init(angle_sensor_t* sensor, sensor_port_t* port, const bench_config_t* config);
int32_t angle_sensor_read_sample(angle_sensor_t* sensor, sensor_sample_t* sample);
int32_t angle_sensor_read_diagnostics(angle_sensor_t* sensor, uint64_t next_sample_us, sensor_diagnostic_t* diagnostic);

int32_t angle_sensor_read_diagnostics_with_prepare(angle_sensor_t* sensor, uint64_t next_sample_us,
                                                   sensor_diagnostic_t* diagnostic, angle_sensor_prepare_fn prepare,
                                                   const void* prepare_context);

#if defined(__cplusplus) /* Close C linkage for C++ consumers. */
}
#endif /* defined(__cplusplus) */

#endif /* ANGLE_SENSOR_H */

