/**
 * \file            sensor_port_espidf.c
 * \brief           Pinned ESP-IDF synchronous HP I2C and monotonic clock.
 */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include "sensor_port_espidf.h"

#include <stddef.h>

#include "driver/i2c_master.h"
#include "esp_err.h"
#include "esp_timer.h"

/******************************************************************************/
/*                              PRIVATE DEFINES                               */
/******************************************************************************/

/* --------------------------- HARDWARE DEFINES ----------------------------- */

#define SENSOR_PORT_HP_CONTROLLER ((int32_t)0)      /* Dedicated ESP32 HP I2C controller. */
#define SENSOR_PORT_DEVICE_ADDRESS ((uint16_t)0x36) /* AS5600 seven-bit address. */
#define SENSOR_PORT_GLITCH_CYCLES ((uint8_t)7)      /* SDK-recommended I2C input filter threshold. */
#define SENSOR_PORT_SDK_DEFAULT ((uint32_t)0)       /* Use SDK default priority or SCL hold configuration. */
#define SENSOR_PORT_SYNC_QUEUE_DEPTH ((uint32_t)0)  /* Disable asynchronous transaction queues. */
#define SENSOR_PORT_REGISTER_LENGTH ((uint32_t)1)   /* Send only the register pointer. */

/******************************************************************************/
/*                        PRIVATE FUNCTION PROTOTYPES                         */
/******************************************************************************/

static int32_t prv_open(void* backend, const bench_config_t* config, sensor_port_lifecycle_t* lifecycle);
static int32_t prv_close(void* backend, sensor_port_lifecycle_t* lifecycle);
static int32_t prv_transfer(void* backend, const uint8_t* tx, uint8_t* rx, uint32_t length, uint32_t timeout_ms,
                            sensor_port_transfer_t* transfer);
static int64_t prv_now_us(const void* backend);

/******************************************************************************/
/*                             PRIVATE VARIABLES                              */
/******************************************************************************/

/** \brief Immutable adapter operations for the synchronous HP backend. */
static const sensor_port_ops_t espidf_ops = {
    .open = prv_open,
    .close = prv_close,
    .transfer = prv_transfer,
    .now_us = prv_now_us,
};

/******************************************************************************/
/*                        PRIVATE FUNCTION DEFINITIONS                        */
/******************************************************************************/

/**
 * \brief           Translate a native SDK outcome to its stable project code.
 * \param[in]       native_error: Return code as provided by the pinned SDK.
 * \return          `0` on success, otherwise a project error code.
 */
static int32_t prv_translate_error(esp_err_t native_error)
{
    int32_t ret = 0;

    /* Translate only the error distinctions that the SDK exposes. */
    switch (native_error)
    {
    case ESP_OK:
        /* Preserve a successful outcome. */
        break;
    case ESP_ERR_NO_MEM:
        /* Report SDK allocation failure to the owner. */
        ret = BENCH_ERROR_NO_MEMORY;
        break;
    case ESP_ERR_INVALID_ARG:
        /* Report an argument rejected by the SDK. */
        ret = BENCH_ERROR_ARGUMENT;
        break;
    case ESP_ERR_INVALID_STATE:
        /* Report an SDK lifecycle or operation state conflict. */
        ret = BENCH_ERROR_STATE;
        break;
    case ESP_ERR_TIMEOUT:
        /* Identify only an expiration that the SDK reports explicitly. */
        ret = BENCH_ERROR_TIMEOUT;
        break;
    default:
        /* Preserve the native code separately for other transport failures. */
        ret = BENCH_ERROR_IO;
        break;
    }

    return ret;
}

/**
 * \brief           Identify the observable cause of a combined transfer failure.
 * \param[in]       native_error: SDK return code.
 * \return          Cause corresponding to available SDK evidence.
 */
static sensor_port_cause_t prv_transfer_cause(esp_err_t native_error)
{
    sensor_port_cause_t cause = SENSOR_PORT_CAUSE_NONE;

    /* Classify observable codes without inferring the underlying bus condition. */
    switch (native_error)
    {
    case ESP_OK:
        /* The synchronous API completed the requested operation. */
        break;
    case ESP_ERR_INVALID_RESPONSE:
        /* The same return code covers NACK and a failed bus operation. */
        cause = SENSOR_PORT_CAUSE_AMBIGUOUS;
        break;
    case ESP_ERR_TIMEOUT:
        /* The SDK reported an observable expiration. */
        cause = SENSOR_PORT_CAUSE_BACKEND_TIMEOUT;
        break;
    case ESP_ERR_NO_MEM:
        /* Internal storage allocation failed. */
        cause = SENSOR_PORT_CAUSE_NO_MEMORY;
        break;
    case ESP_ERR_INVALID_ARG:
        /* The SDK rejected an argument. */
        cause = SENSOR_PORT_CAUSE_ARGUMENT;
        break;
    case ESP_ERR_INVALID_STATE:
        /* The SDK rejected the operation in its current state. */
        cause = SENSOR_PORT_CAUSE_STATE;
        break;
    default:
        /* Other SDK errors provide no distinct physical cause here. */
        cause = SENSOR_PORT_CAUSE_IO;
        break;
    }

    return cause;
}

/**
 * \brief           Open an ESP32 HP bus and attach the AS5600 address.
 * \param[in,out]   backend: Caller-owned ESP-IDF adapter storage.
 * \param[in]       config: Validated hardware profile.
 * \param[out]      lifecycle: Cleared native lifecycle observation.
 * \return          `0` on success, otherwise a project error.
 */
static int32_t prv_open(void* backend, const bench_config_t* config, sensor_port_lifecycle_t* lifecycle)
{
    i2c_master_bus_config_t bus_config = {
        .i2c_port = SENSOR_PORT_HP_CONTROLLER,
        .sda_io_num = (gpio_num_t)config->sda_pin,
        .scl_io_num = (gpio_num_t)config->scl_pin,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = SENSOR_PORT_GLITCH_CYCLES,
        .intr_priority = SENSOR_PORT_SDK_DEFAULT,
        .trans_queue_depth = SENSOR_PORT_SYNC_QUEUE_DEPTH,
        .flags =
            {
                .enable_internal_pullup = SENSOR_PORT_INTERNAL_PULLUP,
                .allow_pd = FALSE,
            },
    };
    i2c_device_config_t device_config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = SENSOR_PORT_DEVICE_ADDRESS,
        .scl_speed_hz = config->bus_clock_hz,
        .scl_wait_us = SENSOR_PORT_SDK_DEFAULT,
        .flags =
            {
                .disable_ack_check = FALSE,
            },
    };
    sensor_port_espidf_t* adapter = (sensor_port_espidf_t*)backend;
    i2c_master_bus_handle_t bus = NULL;
    i2c_master_dev_handle_t device = NULL;
    esp_err_t native_error = ESP_OK;
    int32_t ret = 0;

    /* Guard ownership before asking the SDK to create an object. */
    if ((adapter->bus != NULL) || (adapter->device != NULL) || (adapter->quarantined == TRUE))
    {
        lifecycle->cleanup_required = (adapter->bus != NULL) || (adapter->device != NULL);
        lifecycle->quarantined = adapter->quarantined;
        ret = BENCH_ERROR_STATE;
    }

    /* A failed constructor does not expose its internal cleanup outcome or a valid handle. */
    if (ret == 0)
    {
        native_error = i2c_new_master_bus(&bus_config, &bus);
        lifecycle->native_error = native_error;
        adapter->quarantined = (native_error != ESP_OK);
        lifecycle->quarantined = adapter->quarantined;
        ret = prv_translate_error(native_error);
    }

    /* Attach the address and clean up the acquired bus on partial failure. */
    if (ret == 0)
    {
        adapter->bus = bus;
        native_error = i2c_master_bus_add_device(bus, &device_config, &device);
        lifecycle->native_error = native_error;

        /* Retain a bus handle whose deletion failed under the pinned HP contract. */
        if (native_error == ESP_OK)
        {
            adapter->device = device;
        }
        else
        {
            lifecycle->cleanup_native_error = i2c_del_master_bus(bus);
            lifecycle->cleanup_required = (lifecycle->cleanup_native_error != ESP_OK);

            /* Release ownership only after the SDK confirms deletion. */
            if (lifecycle->cleanup_required == FALSE)
            {
                adapter->bus = NULL;
            }
        }

        ret = prv_translate_error(native_error);
    }

    return ret;
}

/**
 * \brief           Release retained HP handles in reverse creation order.
 * \param[in,out]   backend: Caller-owned ESP-IDF adapter storage.
 * \param[out]      lifecycle: Cleared native observation for this explicit close.
 * \return          `0` on success, otherwise a project error.
 */
static int32_t prv_close(void* backend, sensor_port_lifecycle_t* lifecycle)
{
    sensor_port_espidf_t* adapter = (sensor_port_espidf_t*)backend;
    int32_t ret = 0;

    /* Stop at device deletion failure so the device retains ownership of the bus. */
    if (adapter->device != NULL)
    {
        lifecycle->native_error = i2c_master_bus_rm_device((i2c_master_dev_handle_t)adapter->device);

        /* The pinned HP SDK retains the object when removal returns an error. */
        if (lifecycle->native_error == ESP_OK)
        {
            adapter->device = NULL;
        }

        lifecycle->cleanup_required = (lifecycle->native_error != ESP_OK);
        ret = prv_translate_error(lifecycle->native_error);
    }

    /* Delete the bus only after removing its device. */
    if ((ret == 0) && (adapter->bus != NULL))
    {
        lifecycle->native_error = i2c_del_master_bus((i2c_master_bus_handle_t)adapter->bus);

        /* The pinned HP SDK retains the bus on deletion failure. */
        if (lifecycle->native_error == ESP_OK)
        {
            adapter->bus = NULL;
        }

        lifecycle->cleanup_required = (lifecycle->native_error != ESP_OK);
        ret = prv_translate_error(lifecycle->native_error);
    }

    return ret;
}

/**
 * \brief           Issue one synchronous repeated-START register read.
 * \param[in,out]   backend: Caller-owned ESP-IDF adapter storage.
 * \param[in]       tx: Port-owned register byte.
 * \param[out]      rx: Port-owned receive scratch.
 * \param[in]       length: Validated receive byte count.
 * \param[in]       timeout_ms: Validated SDK wait parameter.
 * \param[out]      transfer: Native status and receive count according to the SDK contract.
 * \return          `0` on success, otherwise a project error.
 */
static int32_t prv_transfer(void* backend, const uint8_t* tx, uint8_t* rx, uint32_t length, uint32_t timeout_ms,
                            sensor_port_transfer_t* transfer)
{
    sensor_port_espidf_t* adapter = (sensor_port_espidf_t*)backend;
    esp_err_t native_error = ESP_OK;
    int32_t ret = 0;

    /* Validate the lifecycle before handing the SDK any device handle. */
    if (adapter->device == NULL)
    {
        transfer->cause = SENSOR_PORT_CAUSE_STATE;
        ret = BENCH_ERROR_STATE;
    }

    /* Record the SDK outcome, which provides no independent received byte counter. */
    if (ret == 0)
    {
        native_error = i2c_master_transmit_receive((i2c_master_dev_handle_t)adapter->device, tx,
                                                   SENSOR_PORT_REGISTER_LENGTH, rx, length, (int32_t)timeout_ms);
        transfer->native_error = native_error;
        transfer->native_present = TRUE;
        transfer->cause = prv_transfer_cause(native_error);

        /* An SDK success attests the complete requested synchronous operation. */
        if (native_error == ESP_OK)
        {
            transfer->received = length;
        }

        ret = prv_translate_error(native_error);
    }

    return ret;
}

/**
 * \brief           Read the SDK monotonic timer independently of bus state.
 * \param[in]       backend: Unused adapter storage.
 * \return          Signed reading in microseconds.
 */
static int64_t prv_now_us(const void* backend)
{
    /* The timer is provided by SDK startup and requires no per-read object. */
    (void)backend;

    return esp_timer_get_time();
}

/******************************************************************************/
/*                        PUBLIC FUNCTION DEFINITIONS                         */
/******************************************************************************/

/**
 * \brief           Bind a transport to the pinned ESP-IDF HP adapter.
 * \param[in,out]   port: Zero-initialized port.
 * \param[in,out]   backend: Zero-initialized storage that outlives the binding.
 * \return          `0` on success, otherwise a project error.
 */
int32_t sensor_port_espidf_bind(sensor_port_t* port, sensor_port_espidf_t* backend)
{
    int32_t ret = 0;

    /* Establish the portable owner-to-adapter binding without touching hardware. */
    ret = sensor_port_bind(port, &espidf_ops, backend);

    return ret;
}

