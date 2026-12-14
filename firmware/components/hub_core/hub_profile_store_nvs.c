/* NVS backend for hub settings (namespace "hub"). Target only. */
#include "hub_profile.h"

#include <string.h>

#include "nvs.h"
#include "nvs_flash.h"

#define HUB_NVS_NAMESPACE "hub"
#define KEY_TREADMILL "treadmill"
#define KEY_SSID "wifi_ssid"
#define KEY_PASS "wifi_pass"

static hub_profile_status_t map_err(esp_err_t err)
{
    if (err == ESP_OK) {
        return HUB_PROFILE_OK;
    }
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        return HUB_PROFILE_ERR_NOT_FOUND;
    }
    return HUB_PROFILE_ERR_IO;
}

hub_profile_status_t hub_profile_store_init(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        if (nvs_flash_erase() != ESP_OK) {
            return HUB_PROFILE_ERR_IO;
        }
        err = nvs_flash_init();
    }
    return map_err(err);
}

hub_profile_status_t hub_profile_store_load(hub_settings_t *settings)
{
    nvs_handle_t h;
    uint8_t blob[HUB_TREADMILL_BLOB_SIZE];
    size_t len = sizeof(blob);
    hub_profile_status_t result = HUB_PROFILE_OK;
    hub_treadmill_profile_t tp;
    esp_err_t err;

    if (settings == NULL) {
        return HUB_PROFILE_ERR_ARG;
    }
    hub_settings_defaults(settings);
    err = nvs_open(HUB_NVS_NAMESPACE, NVS_READONLY, &h);
    if (err != ESP_OK) {
        return map_err(err);
    }
    err = nvs_get_blob(h, KEY_TREADMILL, blob, &len);
    if (err == ESP_OK && hub_treadmill_profile_decode(blob, len, &tp) == HUB_PROFILE_OK) {
        settings->treadmill = tp;
    } else {
        result = HUB_PROFILE_ERR_NOT_FOUND;
    }
    len = sizeof(settings->wifi.ssid);
    if (nvs_get_str(h, KEY_SSID, settings->wifi.ssid, &len) != ESP_OK) {
        settings->wifi.ssid[0] = '\0';
        result = HUB_PROFILE_ERR_NOT_FOUND;
    }
    len = sizeof(settings->wifi.password);
    if (nvs_get_str(h, KEY_PASS, settings->wifi.password, &len) != ESP_OK) {
        settings->wifi.password[0] = '\0';
    }
    nvs_close(h);
    return result;
}

hub_profile_status_t hub_profile_store_save_treadmill(const hub_treadmill_profile_t *profile)
{
    nvs_handle_t h;
    uint8_t blob[HUB_TREADMILL_BLOB_SIZE];
    esp_err_t err;
    hub_profile_status_t st = hub_treadmill_profile_encode(profile, blob);
    if (st != HUB_PROFILE_OK) {
        return st;
    }
    err = nvs_open(HUB_NVS_NAMESPACE, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return map_err(err);
    }
    err = nvs_set_blob(h, KEY_TREADMILL, blob, sizeof(blob));
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return map_err(err);
}

hub_profile_status_t hub_profile_store_save_wifi(const hub_wifi_credentials_t *creds)
{
    nvs_handle_t h;
    esp_err_t err;
    hub_profile_status_t st = hub_wifi_credentials_validate(creds);
    if (st != HUB_PROFILE_OK) {
        return st;
    }
    err = nvs_open(HUB_NVS_NAMESPACE, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return map_err(err);
    }
    err = nvs_set_str(h, KEY_SSID, creds->ssid);
    if (err == ESP_OK) {
        err = nvs_set_str(h, KEY_PASS, creds->password);
    }
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return map_err(err);
}

hub_profile_status_t hub_profile_store_erase(void)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(HUB_NVS_NAMESPACE, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return map_err(err);
    }
    err = nvs_erase_all(h);
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return map_err(err);
}

hub_profile_status_t hub_profile_store_erase_wifi(void)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(HUB_NVS_NAMESPACE, NVS_READWRITE, &h);
    esp_err_t e2;
    if (err != ESP_OK) {
        return map_err(err);
    }
    err = nvs_erase_key(h, KEY_SSID);
    e2 = nvs_erase_key(h, KEY_PASS);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        err = ESP_OK;
    }
    if (e2 != ESP_OK && e2 != ESP_ERR_NVS_NOT_FOUND && err == ESP_OK) {
        err = e2;
    }
    if (err == ESP_OK) {
        err = nvs_commit(h); /* single commit: both keys go together */
    }
    nvs_close(h);
    return map_err(err);
}
