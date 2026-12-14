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

#define HUB_PROFILE_SCHEMA_VERSION 1u
#define HUB_WIFI_SSID_MAX 32u   /* 802.11 SSID, without terminator */
#define HUB_WIFI_PASS_MAX 64u   /* WPA2 passphrase, without terminator */

typedef enum {
    HUB_DIRECTION_NORMAL = 0,
    HUB_DIRECTION_REVERSED = 1,
} hub_direction_t;

/* Treadmill mechanical/calibration profile. */
typedef struct {
    hub_direction_t direction;
    uint32_t roller_diameter_um;     /* roller diameter, micrometres */
    uint32_t full_scale_mm_s;        /* speed mapped to full stick, mm/s */
    uint16_t max_injection_permille; /* max stick injection, 0..1000 */
    uint32_t sprint_threshold_mm_s;  /* sprint trigger speed, mm/s, 0 = off */
} hub_treadmill_profile_t;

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
hub_profile_status_t hub_wifi_credentials_validate(const hub_wifi_credentials_t *creds);
bool hub_wifi_credentials_present(const hub_wifi_credentials_t *creds);

/* Fixed little-endian blob layout used for NVS, versioned. */
#define HUB_TREADMILL_BLOB_SIZE 20u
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
