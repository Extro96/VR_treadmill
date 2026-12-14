/**
 * \file            sensor_port.h
 * \brief           Synchronous sensor transport interface.
 */

#ifndef SENSOR_PORT_H
#define SENSOR_PORT_H /* Synchronous sensor transport interface. */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include "bench_types.h"

/******************************************************************************/
/*                               PUBLIC DEFINES                               */
/******************************************************************************/

/* --------------------------- TRANSPORT DEFINES ---------------------------- */

#define SENSOR_PORT_MAX_LENGTH ((uint32_t)4)    /* Maximum combined read length in bytes. */
#define SENSOR_PORT_SDA_PIN ((uint32_t)21)      /* HP bus SDA GPIO. */
#define SENSOR_PORT_SCL_PIN ((uint32_t)22)      /* HP bus SCL GPIO. */

#if defined(ESP_PLATFORM) /* Host tests build without an SDK configuration. */
#include "sdkconfig.h"
#endif /* defined(ESP_PLATFORM) */

#if defined(CONFIG_BENCH_HUB) /* Wi-Fi always on: use the proven as5600_onboard bus profile. */
/* With Wi-Fi running, a 1 ms SDK wait (one tick at 1 kHz, so 0..1 ms in
 * practice) expired every 1.5-3 s and each expiry recreated the bus. The
 * onboard bench, 0 % loss with Wi-Fi, uses 100 kHz, a 100 ms wait and the
 * internal pull-ups. The hub keeps one 10 ms acquisition period as the wait. */
#define SENSOR_PORT_CLOCK_HZ ((uint32_t)100000)       /* Proven onboard bus clock. */
#define SENSOR_PORT_TIMEOUT_US ((uint32_t)10000)      /* One acquisition period. */
#define SENSOR_PORT_MAX_DURATION_US ((uint32_t)5000)  /* 100 kHz read (~0.6 ms) plus Wi-Fi ISR latency. */
#define SENSOR_PORT_INTERNAL_PULLUP (true)            /* As the onboard bench; external 4.7 kOhm still advised. */
#else /* Wi-Fi-off bench profiles keep their qualified values. */
#define SENSOR_PORT_CLOCK_HZ ((uint32_t)400000) /* I2C fast mode profile frequency. */
#define SENSOR_PORT_TIMEOUT_US ((uint32_t)1000)      /* Maximum SDK wait parameter in microseconds. */
#define SENSOR_PORT_MAX_DURATION_US ((uint32_t)2000) /* Inclusive measured transfer limit. */
#define SENSOR_PORT_INTERNAL_PULLUP (false)          /* External pull-ups only. */
#endif /* defined(CONFIG_BENCH_HUB) */

/* ----------------------------- TIMING DEFINES ------------------------------ */


/******************************************************************************/
/*                                PUBLIC TYPES                                */
/******************************************************************************/

/**
 * \brief           Observable combined-read outcome.
 */
typedef enum sensor_port_cause
{
    SENSOR_PORT_CAUSE_NONE,             /*!< No detected transfer fault. */
    SENSOR_PORT_CAUSE_ARGUMENT,         /*!< Invalid transfer arguments. */
    SENSOR_PORT_CAUSE_STATE,            /*!< Port unavailable or backend state invalid. */
    SENSOR_PORT_CAUSE_IO,               /*!< Transport failed without a specific cause. */
    SENSOR_PORT_CAUSE_NACK,             /*!< Backend positively identified a NACK. */
    SENSOR_PORT_CAUSE_BUS_STUCK,        /*!< Backend positively identified a stuck bus. */
    SENSOR_PORT_CAUSE_AMBIGUOUS,        /*!< SDK response could indicate NACK or transaction expiration. */
    SENSOR_PORT_CAUSE_BACKEND_TIMEOUT,  /*!< Backend explicitly returned an expiration. */
    SENSOR_PORT_CAUSE_MEASURED_TIMEOUT, /*!< Successful transport exceeded the measured limit. */
    SENSOR_PORT_CAUSE_COUNT,            /*!< Backend reported a nonmatching receive count. */
    SENSOR_PORT_CAUSE_NO_MEMORY,        /*!< Backend reported exhausted internal storage. */
    SENSOR_PORT_CAUSE_CLOCK             /*!< Transport timing could not be established. */
} sensor_port_cause_t;

/**
 * \brief           Backend transport observation.
 */
typedef struct sensor_port_transfer
{
    sensor_port_cause_t cause; /*!< Reason reported by the backend. */
    int32_t native_error;      /*!< Native return code when available. */
    uint32_t received;         /*!< Observable receive count or SDK successful request length. */
    bool native_present;       /*!< Native return code is available. */
} sensor_port_transfer_t;

/**
 * \brief           Last combined-read observation, independent of sample validity.
 */
typedef struct sensor_port_attempt
{
    sensor_port_transfer_t transfer; /*!< Backend report, including the native error. */
    sensor_port_cause_t cause;       /*!< Final reason, including port-level checks. */
    uint64_t end_us;                 /*!< End timestamp when available. */
    uint32_t duration_us;            /*!< Duration when available and representable. */
    int32_t error;                   /*!< Project result of the last read attempt. */
    int32_t timing_error;            /*!< Project timing result independent of the transport. */
    bool end_present;                /*!< End timestamp read successfully. */
    bool duration_present;           /*!< Duration is observed and representable. */
} sensor_port_attempt_t;

/**
 * \brief           Native lifecycle report and state of acquired SDK objects.
 */
typedef struct sensor_port_lifecycle
{
    int32_t native_error;         /*!< Native error for the primary operation. */
    int32_t cleanup_native_error; /*!< Separate native error for attempted failure cleanup. */
    bool cleanup_required;        /*!< A handle is retained for explicit cleanup. */
    bool quarantined;             /*!< Backend ownership cannot be proven safe for reuse. */
} sensor_port_lifecycle_t;

/** \brief Open the backend with its borrowed profile and report lifecycle details. */
typedef int32_t (*sensor_port_open_fn)(void* backend, const bench_config_t* config, sensor_port_lifecycle_t* lifecycle);
/** \brief Close acquired objects in reverse order and report retained state. */
typedef int32_t (*sensor_port_close_fn)(void* backend, sensor_port_lifecycle_t* lifecycle);
/** \brief Perform one combined transaction using one TX byte and a timeout in milliseconds. */
typedef int32_t (*sensor_port_transfer_fn)(void* backend, const uint8_t* tx, uint8_t* rx, uint32_t length,
                                           uint32_t timeout_ms, sensor_port_transfer_t* transfer);
/** \brief Read the signed monotonic clock, with negative values indicating failure. */
typedef int64_t (*sensor_port_clock_fn)(const void* backend);

/**
 * \brief           Immutable synchronous backend operations.
 */
typedef struct sensor_port_ops
{
    sensor_port_open_fn open;         /*!< Acquire backend objects. */
    sensor_port_close_fn close;       /*!< Release backend objects. */
    sensor_port_transfer_fn transfer; /*!< Perform one combined transaction. */
    sensor_port_clock_fn now_us;      /*!< Read the signed monotonic clock. */
} sensor_port_ops_t;

/**
 * \brief           Caller-owned storage for one serialized transport owner.
 *
 * Zero initialize before binding. The backend, operations and active profile
 * must outlive their use. Lifecycle and transfers are task-only.
 */
typedef struct sensor_port
{
    const sensor_port_ops_t* ops;       /*!< Immutable backend operations. */
    const bench_config_t* config;       /*!< Borrowed profile while ready. */
    void* backend;                      /*!< Caller-owned typed backend storage. */
    sensor_port_attempt_t last;         /*!< Last read outcome. */
    sensor_port_lifecycle_t lifecycle;  /*!< Latest native lifecycle outcome. */
    uint8_t rx[SENSOR_PORT_MAX_LENGTH]; /*!< Reserved receive bytes. */
    uint8_t tx;                         /*!< Reserved register-pointer byte. */
    bool ready;                         /*!< Transfers are admitted. */
} sensor_port_t;

/******************************************************************************/
/*                         PUBLIC FUNCTION PROTOTYPES                         */
/******************************************************************************/

#if defined(__cplusplus) /* Establish C linkage for C++ consumers. */
extern "C"
{
#endif /* defined(__cplusplus) */

int32_t sensor_port_bind(sensor_port_t* port, const sensor_port_ops_t* ops, void* backend);
int32_t sensor_port_init(sensor_port_t* port, const bench_config_t* config);
int32_t sensor_port_close(sensor_port_t* port);
int32_t sensor_port_read_registers(sensor_port_t* port, uint8_t register_address, void* destination, uint32_t length,
                                   uint32_t timeout_us);
int32_t sensor_port_now_us(const sensor_port_t* port, uint64_t* now_us);
int32_t sensor_port_check_config(const sensor_port_t* port, const bench_config_t* config);

#if defined(__cplusplus) /* Close C linkage for C++ consumers. */
}
#endif /* defined(__cplusplus) */

#endif /* SENSOR_PORT_H */

