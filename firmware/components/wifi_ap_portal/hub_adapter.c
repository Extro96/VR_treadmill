/* Implémentation des interfaces hub-base (wifi_prov.h, captive_portal.h)
 * au-dessus de wifi_ap_portal, et publication des événements hub. */
#include <string.h>
#include "captive_portal.h"
#include "hub_event.h"
#include "hub_profile.h"
#include "hub_state.h"
#include "wifi_ap_portal.h"
#include "wifi_prov.h"

static hub_wifi_credentials_t s_creds;

static bool store_load(char ssid[33], char pass[65])
{
    if (!hub_wifi_credentials_present(&s_creds)) {
        return false;
    }
    memcpy(ssid, s_creds.ssid, 33U);
    memcpy(pass, s_creds.password, 65U);
    return true;
}

static esp_err_t store_save(const char *ssid, const char *pass)
{
    hub_wifi_credentials_t c = {0};
    strncpy(c.ssid, ssid, HUB_WIFI_SSID_MAX);
    strncpy(c.password, pass, HUB_WIFI_PASS_MAX);
    if (hub_wifi_credentials_validate(&c) != HUB_PROFILE_OK || hub_profile_store_save_wifi(&c) != HUB_PROFILE_OK) {
        memset(&c, 0, sizeof(c));
        return ESP_FAIL;
    }
    s_creds = c;
    memset(&c, 0, sizeof(c));
    hub_state_set_flag(HUB_FLAG_HAS_CREDENTIALS, true);
    hub_event_publish(HUB_EVT_WIFI_CREDENTIALS_SET, 0, 0);
    return ESP_OK;
}

static const wifi_portal_store_t k_store = {.load = store_load, .save = store_save};

wifi_prov_status_t wifi_prov_start(const hub_wifi_credentials_t *creds)
{
    if (creds != NULL) {
        s_creds = *creds;
    }
    hub_state_set_flag(HUB_FLAG_HAS_CREDENTIALS, hub_wifi_credentials_present(&s_creds));
    return wifi_ap_portal_start(&k_store) == ESP_OK ? WIFI_PROV_OK : WIFI_PROV_ERR;
}

wifi_prov_status_t wifi_prov_apply_credentials(const hub_wifi_credentials_t *creds)
{
    if (creds == NULL) {
        return WIFI_PROV_ERR;
    }
    return wifi_ap_portal_try_credentials(creds->ssid, creds->password) == ESP_OK ? WIFI_PROV_OK : WIFI_PROV_ERR;
}

wifi_prov_status_t wifi_prov_start_wps(void)
{
    if (wifi_ap_portal_start_wps() != ESP_OK) {
        return WIFI_PROV_ERR;
    }
    hub_state_set_flag(HUB_FLAG_WPS_ACTIVE, true);
    hub_event_publish(HUB_EVT_WIFI_WPS_STARTED, 0, 0);
    return WIFI_PROV_OK;
}

wifi_prov_status_t wifi_prov_start_ap(void)
{
    if (wifi_ap_portal_enter_ap() != ESP_OK) {
        return WIFI_PROV_ERR;
    }
    hub_state_set_flag(HUB_FLAG_AP_ACTIVE, true);
    hub_event_publish(HUB_EVT_WIFI_AP_STARTED, 0, 0);
    return WIFI_PROV_OK;
}

void wifi_prov_stop(void)
{
    captive_portal_stop();
}

int captive_portal_start(uint32_t ap_ipv4)
{
    (void)ap_ipv4; /* 192.168.4.1 fixé par SWR (§2) */
    portal_http_set_captive(true);
    return captive_dns_start() == ESP_OK ? 0 : -1;
}

void captive_portal_stop(void)
{
    captive_dns_stop();
    portal_http_set_captive(false);
}

bool captive_portal_is_probe_path(const char *uri)
{
    return portal_http_is_probe(uri);
}

/* Appui court : WPS (D-24). Branché par l'intégration sur HUB_EVT_BUTTON_SHORT. */
static void on_button_short(const hub_event_t *e, void *ctx)
{
    (void)e;
    (void)ctx;
    (void)wifi_prov_start_wps();
}

void wifi_ap_portal_hub_bind(void)
{
    (void)hub_event_subscribe(HUB_EVT_BUTTON_SHORT, on_button_short, NULL);
}
