/* Treadmill profile model and persisted settings (REQ024-029, D-24/D-25).
 * Pure C model: validation and (de)serialisation are host-testable;
 * persistence goes through hub_profile_store_* (NVS on target). */
#ifndef HUB_PROFILE_H
#define HUB_PROFILE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HUB_PROFILE_SCHEMA_VERSION 2u   /* NVS blob; version 1 is migrated on load */
#define HUB_WIFI_SSID_MAX 32u   /* 802.11 SSID, without terminator */
#define HUB_WIFI_PASS_MAX 64u   /* WPA2 passphrase, without terminator */

typedef enum {
    HUB_DIRECTION_NORMAL = 0,
    HUB_DIRECTION_REVERSED = 1,
} hub_direction_t;

typedef enum {
    HUB_SPRINT_PULSE = 0, /* one click per activation (games that toggle sprint) */
    HUB_SPRINT_HOLD = 1,  /* click held while sprinting */
} hub_sprint_mode_t;

/* Treadmill and game profile (hub-configuration.md §6 and §12, D-27).
 * Speeds are roller angular speeds, the unit of the driver: the walking speed is the
 * reference, and the stick full scale and the sprint thresholds are percentages of it,
 * so a new calibration moves them together. */
typedef struct {
    hub_direction_t direction;
    uint32_t roller_diameter_um;     /* roller diameter, micrometres (km/h display only) */
    uint16_t walk_speed_dps;         /* reference walking speed, deg/s at the roller */
    uint16_t full_scale_pct;         /* full stick at walk_speed * pct / 100 */
    uint16_t max_injection_permille; /* max stick injection, 0..1000 */
    bool sprint_enabled;
    hub_sprint_mode_t sprint_mode;
    uint16_t sprint_start_pct;       /* sprint from walk_speed * pct / 100 */
    uint16_t sprint_hyst_pct;        /* released below (start - hyst) % of the walking speed */
    uint16_t sprint_pulse_ms;        /* click length in pulse mode */
} hub_treadmill_profile_t;

/* Bounds, shared by the model, the hub form and the page. walk max x 200 % = 2000 deg/s, the
 * driver's TC01 bound (kStickFullScaleMax): every accepted profile is accepted by the driver. */
#define HUB_DIAMETER_MIN_UM 10000u
#define HUB_DIAMETER_MAX_UM 200000u
#define HUB_WALK_MIN_DPS 10u
#define HUB_WALK_MAX_DPS 1000u
#define HUB_FULL_SCALE_MIN_PCT 100u
#define HUB_FULL_SCALE_MAX_PCT 200u
#define HUB_SPRINT_START_MIN_PCT 50u
#define HUB_SPRINT_START_MAX_PCT 200u
#define HUB_SPRINT_HYST_MIN_PCT 1u
#define HUB_SPRINT_HYST_MAX_PCT 50u
#define HUB_SPRINT_PULSE_MIN_MS 20u
#define HUB_SPRINT_PULSE_MAX_MS 1000u

/* Station credentials for the user's Wi-Fi network. */
typedef struct {
    char ssid[HUB_WIFI_SSID_MAX + 1u];
    char password[HUB_WIFI_PASS_MAX + 1u];
} hub_wifi_credentials_t;

typedef struct {
    hub_treadmill_profile_t treadmill;
    hub_wifi_credentials_t wifi;
} hub_settings_t;

typedef enum {
    HUB_PROFILE_OK = 0,
    HUB_PROFILE_ERR_ARG,
    HUB_PROFILE_ERR_RANGE,
    HUB_PROFILE_ERR_NOT_FOUND,
    HUB_PROFILE_ERR_IO,
    HUB_PROFILE_ERR_SCHEMA,
} hub_profile_status_t;

/* Fills defaults (no Wi-Fi credentials, conservative treadmill profile). */
void hub_settings_defaults(hub_settings_t *settings);

/* Range checks; returns HUB_PROFILE_OK or HUB_PROFILE_ERR_RANGE/ARG. */
hub_profile_status_t hub_treadmill_profile_validate(const hub_treadmill_profile_t *profile);
/* Same checks; on HUB_PROFILE_ERR_RANGE, *field names the first rejected field (static
 * string, the hub form key), including the cross-field rule hysteresis < start. */
hub_profile_status_t hub_treadmill_profile_check(const hub_treadmill_profile_t *profile, const char **field);

/* Derived speeds in mdeg/s at the roller (what TC01 carries to the driver). */
uint32_t hub_profile_full_scale_mdeg_s(const hub_treadmill_profile_t *profile);
uint32_t hub_profile_sprint_start_mdeg_s(const hub_treadmill_profile_t *profile);
uint32_t hub_profile_sprint_hyst_mdeg_s(const hub_treadmill_profile_t *profile);
hub_profile_status_t hub_wifi_credentials_validate(const hub_wifi_credentials_t *creds);
bool hub_wifi_credentials_present(const hub_wifi_credentials_t *creds);

/* Fixed little-endian blob layout used for NVS, versioned. Version 1 (20 bytes, full
 * scale and sprint threshold in mm/s) still decodes, converted with the roller diameter. */
#define HUB_TREADMILL_BLOB_SIZE 24u
#define HUB_TREADMILL_BLOB_V1_SIZE 20u
hub_profile_status_t hub_treadmill_profile_encode(const hub_treadmill_profile_t *profile,
                                                  uint8_t out[HUB_TREADMILL_BLOB_SIZE]);
hub_profile_status_t hub_treadmill_profile_decode(const uint8_t *blob, size_t len,
                                                  hub_treadmill_profile_t *profile);

/* Persistence (hub_profile_store_nvs.c on target; tests may provide fakes).
 * load: missing keys fall back to defaults and return HUB_PROFILE_ERR_NOT_FOUND. */
hub_profile_status_t hub_profile_store_init(void);
hub_profile_status_t hub_profile_store_load(hub_settings_t *settings);
hub_profile_status_t hub_profile_store_save_treadmill(const hub_treadmill_profile_t *profile);
hub_profile_status_t hub_profile_store_save_wifi(const hub_wifi_credentials_t *creds);
/* 10 s button (§8): erases the Wi-Fi credentials only, profiles are kept. */
hub_profile_status_t hub_profile_store_erase_wifi(void);
/* Full reset from the hub (Système tab): erases every hub key. */
hub_profile_status_t hub_profile_store_erase(void);

#ifdef __cplusplus
}
#endif

#endif
