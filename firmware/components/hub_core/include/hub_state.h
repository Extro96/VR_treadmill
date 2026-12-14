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

/* The 18 LED/hub states of conception hub-configuration.md section 8,
 * ordered by display priority (first = highest). Exception: the magnet test
 * is placed just under the faults and boot, not last as in the table,
 * because a network state (priority 6/7) is always present while the hub
 * runs the test and would otherwise hide it. */
typedef enum {
    HUB_STATE_FATAL = 0,            /* 1: NVS unreadable, unrecoverable SDK error */
    HUB_STATE_RESET_COUNTDOWN,      /* 2: button held 3..10 s */
    HUB_STATE_RESET_ERASING,        /* 2: button held 10 s, erasing */
    HUB_STATE_SENSOR_FAULT,         /* 3: sensor absent / repeated I2C error */
    HUB_STATE_MAGNET_FAULT,         /* 4: magnet absent, too weak or too strong */
    HUB_STATE_BOOT,                 /* 5: until first network state */
    HUB_STATE_MAGNET_TEST,          /* 8 in the table, see above */
    HUB_STATE_TRIAL_FAILED,         /* 6: credential trial or WPS failed (transient) */
    HUB_STATE_TRIAL_OK,             /* 6: credential trial succeeded (transient) */
    HUB_STATE_CREDENTIAL_TRIAL,     /* 6: trying credentials */
    HUB_STATE_WPS_ACTIVE,           /* 6: WPS window open */
    HUB_STATE_AP_CLIENT,            /* 6: setup AP, client on the portal */
    HUB_STATE_AP_IDLE,              /* 6: setup AP, no client */
    HUB_STATE_STA_CONNECTING,       /* 7: connecting to the router */
    HUB_STATE_PROFILE_PENDING,      /* 7: driver attached, profile pending/refused */
    HUB_STATE_MOVING,               /* 7: roller moving (driver, profile applied) */
    HUB_STATE_DRIVER_READY,         /* 7: driver attached, profile applied */
    HUB_STATE_STA_CONNECTED,        /* 7: on user Wi-Fi, no driver */
    HUB_STATE_COUNT
} hub_state_t;

/* Facts reported by modules. Transient flags (TRIAL_OK, TRIAL_FAILED) are
 * cleared by their owner once the LED sequence has played. */
typedef enum {
    HUB_FLAG_FATAL           = 1u << 0,
    HUB_FLAG_RESET_COUNTDOWN = 1u << 1,
    HUB_FLAG_RESET_ERASING   = 1u << 2,
    HUB_FLAG_SENSOR_FAULT    = 1u << 3,
    HUB_FLAG_MAGNET_FAULT    = 1u << 4,
    HUB_FLAG_BOOTED          = 1u << 5,
    HUB_FLAG_MAGNET_TEST     = 1u << 6,
    HUB_FLAG_TRIAL_FAILED    = 1u << 7,
    HUB_FLAG_TRIAL_OK        = 1u << 8,
    HUB_FLAG_CREDENTIAL_TRIAL= 1u << 9,
    HUB_FLAG_WPS_ACTIVE      = 1u << 10,
    HUB_FLAG_AP_ACTIVE       = 1u << 11,
    HUB_FLAG_PORTAL_CLIENT   = 1u << 12,
    HUB_FLAG_HAS_CREDENTIALS = 1u << 13,
    HUB_FLAG_STA_CONNECTED   = 1u << 14,
    HUB_FLAG_DRIVER          = 1u << 15,
    HUB_FLAG_PROFILE_PENDING = 1u << 16,
    HUB_FLAG_MOVING          = 1u << 17,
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
