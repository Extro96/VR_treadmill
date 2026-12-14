/* Central module state, consumed by status_led, wifi_prov and hub_http.
 * The state is derived from independent flags so that each module only
 * reports facts (Wi-Fi connected, driver attached, ...) and never decides
 * the global state itself. Every change publishes HUB_EVT_STATE_CHANGED. */
#ifndef HUB_STATE_H
#define HUB_STATE_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Ordered by display priority (highest last wins in hub_state_compute). */
typedef enum {
    HUB_STATE_BOOT = 0,
    HUB_STATE_SETUP_AP,          /* open AP + captive portal, no credentials */
    HUB_STATE_WPS_ACTIVE,
    HUB_STATE_STA_CONNECTING,
    HUB_STATE_STA_CONNECTED,     /* on user Wi-Fi, no driver */
    HUB_STATE_DRIVER_CONNECTED,  /* config TCP channel open */
    HUB_STATE_STREAMING,         /* driver connected and treadmill moving */
    HUB_STATE_MAGNET_TEST,
    HUB_STATE_FACTORY_RESET_ARMED,
    HUB_STATE_SENSOR_FAULT,
    HUB_STATE_ERROR,
    HUB_STATE_COUNT
} hub_state_t;

typedef enum {
    HUB_FLAG_BOOTED          = 1u << 0,
    HUB_FLAG_HAS_CREDENTIALS = 1u << 1,
    HUB_FLAG_AP_ACTIVE       = 1u << 2,
    HUB_FLAG_WPS_ACTIVE      = 1u << 3,
    HUB_FLAG_STA_CONNECTED   = 1u << 4,
    HUB_FLAG_DRIVER          = 1u << 5,
    HUB_FLAG_MOVING          = 1u << 6,
    HUB_FLAG_MAGNET_TEST     = 1u << 7,
    HUB_FLAG_RESET_ARMED     = 1u << 8,
    HUB_FLAG_SENSOR_FAULT    = 1u << 9,
    HUB_FLAG_ERROR           = 1u << 10,
} hub_state_flag_t;

/* Pure function: flags -> state. */
hub_state_t hub_state_compute(uint32_t flags);

void hub_state_reset(void);
void hub_state_set_flag(uint32_t flag, bool on);
uint32_t hub_state_flags(void);
hub_state_t hub_state_get(void);
const char *hub_state_name(hub_state_t state);

#ifdef __cplusplus
}
#endif

#endif
