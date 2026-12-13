/**
 * \file            i2c_master.h
 * \brief           Synchronous HP I2C API subset of ESP-IDF v6.1.1 for host tests.
 */

#ifndef SENSOR_TEST_I2C_MASTER_H
#define SENSOR_TEST_I2C_MASTER_H /* Standalone shim header guard. */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

/******************************************************************************/
/*                               PUBLIC DEFINES                               */
/******************************************************************************/

/* ------------------------- SDK HARDWARE SELECTION ------------------------- */

#define I2C_ADDR_BIT_LEN_7 (0)  /* Standard seven-bit slave addressing. */
#define I2C_CLK_SRC_DEFAULT (4) /* ESP32 APB clock selection on the pinned SDK. */

/******************************************************************************/
/*                                PUBLIC TYPES                                */
/******************************************************************************/

/** \brief Opaque SDK master bus object. */
typedef struct i2c_master_bus* i2c_master_bus_handle_t;

/** \brief Opaque SDK slave configuration object. */
typedef struct i2c_master_dev* i2c_master_dev_handle_t;

/** \brief SDK GPIO selector on ESP32. */
typedef int32_t gpio_num_t;

/** \brief SDK synchronous HP bus configuration fields. */
typedef struct i2c_master_bus_config
{
    int32_t i2c_port;          /*!< Hardware controller selector. */
    gpio_num_t sda_io_num;     /*!< SDA GPIO. */
    gpio_num_t scl_io_num;     /*!< SCL GPIO. */
    int32_t clk_source;        /*!< SDK clock selector. */
    uint8_t glitch_ignore_cnt; /*!< Input filter setting. */
    int32_t intr_priority;     /*!< SDK interrupt priority. */
    size_t trans_queue_depth;  /*!< SDK queue depth field. */
    struct
    {
        uint32_t enable_internal_pullup; /*!< Internal pull-up request. */
        uint32_t allow_pd;               /*!< Peripheral retention request. */
    } flags;                             /*!< SDK bus option fields. */
} i2c_master_bus_config_t;

/** \brief SDK I2C device configuration fields. */
typedef struct i2c_device_config
{
    int32_t dev_addr_length; /*!< SDK slave address mode. */
    uint16_t device_address; /*!< Slave address without read/write bit. */
    uint32_t scl_speed_hz;   /*!< Configured SCL frequency. */
    uint32_t scl_wait_us;    /*!< Controller SCL wait field. */
    struct
    {
        uint32_t disable_ack_check; /*!< SDK ACK check disable field. */
    } flags;                        /*!< SDK device option fields. */
} i2c_device_config_t;

/******************************************************************************/
/*                         PUBLIC FUNCTION PROTOTYPES                         */
/******************************************************************************/

#if defined(__cplusplus) /* SDK C linkage. */
extern "C"
{
#endif /* defined(__cplusplus) */

esp_err_t i2c_new_master_bus(const i2c_master_bus_config_t* config, i2c_master_bus_handle_t* bus);
esp_err_t i2c_master_bus_add_device(i2c_master_bus_handle_t bus, const i2c_device_config_t* config,
                                    i2c_master_dev_handle_t* device);
esp_err_t i2c_master_bus_rm_device(i2c_master_dev_handle_t device);
esp_err_t i2c_del_master_bus(i2c_master_bus_handle_t bus);
esp_err_t i2c_master_transmit_receive(i2c_master_dev_handle_t device, const uint8_t* tx, size_t tx_size, uint8_t* rx,
                                      size_t rx_size, int timeout_ms);

#if defined(__cplusplus) /* Close SDK C linkage. */
}
#endif /* defined(__cplusplus) */

#endif /* SENSOR_TEST_I2C_MASTER_H */

