/* Machine d'état réseau : STA nominal, repli en AP ouvert TreadmillVR-XXXX,
 * essai des identifiants en AP+STA, WPS (PBC) sur appui court. */
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/timers.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_wps.h"
#include "hub_event.h"
#include "hub_state.h"
#include "wifi_ap_portal.h"

static const char *TAG = "wifi_ap_portal";

static const wifi_portal_store_t *s_store;
static esp_netif_t *s_ap_netif;
static volatile wifi_portal_state_t s_state;
static volatile wifi_portal_try_result_t s_try;
static char s_ip[16];
static char s_try_ssid[33];
static char s_try_pass[65];
static uint8_t s_ap_clients;
static bool s_wps_pending;

static TimerHandle_t s_fallback;   /* 60 s boot / 5 min perte de lien */
static TimerHandle_t s_retry;      /* réessai STA en AP sans client */
static TimerHandle_t s_try_timer;  /* 20 s par essai */
static TimerHandle_t s_close;      /* fermeture AP 30 s après succès */
static StaticTimer_t s_tb[4];

static void set_state(wifi_portal_state_t st)
{
    s_state = st;
    ESP_LOGI(TAG, "état %d", (int)st);
}

static esp_err_t start_ap(void)
{
    uint8_t mac[6];
    ESP_ERROR_CHECK(esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP));
    wifi_config_t ap = {0};
    int n = snprintf((char *)ap.ap.ssid, sizeof(ap.ap.ssid), "TreadmillVR-%02X%02X", mac[4], mac[5]);
    ap.ap.ssid_len = (uint8_t)n;
    ap.ap.channel = WIFI_AP_PORTAL_CHANNEL;
    ap.ap.max_connection = WIFI_AP_PORTAL_MAX_CLIENTS;
    ap.ap.authmode = WIFI_AUTH_OPEN; /* décision U10 */

    /* Option DHCP 114 (RFC 8910) : URI du portail. */
    static char uri[] = "http://192.168.4.1/";
    (void)esp_netif_dhcps_stop(s_ap_netif);
    (void)esp_netif_dhcps_option(s_ap_netif, ESP_NETIF_OP_SET, ESP_NETIF_CAPTIVEPORTAL_URI, uri, strlen(uri));
    (void)esp_netif_dhcps_start(s_ap_netif);

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap));
    portal_http_set_captive(true);
    (void)captive_dns_start();
    set_state(WIFI_PORTAL_AP_SETUP);
    hub_state_set_flag(HUB_FLAG_AP_ACTIVE, true);
    xTimerStart(s_retry, 0);
    return ESP_OK;
}

static void stop_ap(void)
{
    hub_state_set_flag(HUB_FLAG_AP_ACTIVE, false);
    captive_dns_stop();
    portal_http_set_captive(false);
    xTimerStop(s_retry, 0);
    (void)esp_wifi_set_mode(WIFI_MODE_STA);
}

static void connect_sta(const char *ssid, const char *pass)
{
    wifi_config_t sta = {0};
    strncpy((char *)sta.sta.ssid, ssid, sizeof(sta.sta.ssid));
    strncpy((char *)sta.sta.password, pass, sizeof(sta.sta.password));
    (void)esp_wifi_set_config(WIFI_IF_STA, &sta);
    (void)esp_wifi_connect();
}

static void on_fallback(TimerHandle_t t)
{
    (void)t;
    if (s_state == WIFI_PORTAL_STA_CONNECTING || s_state == WIFI_PORTAL_STA_RECONNECT) {
        ESP_LOGW(TAG, "pas d'IP : repli en AP");
        (void)start_ap();
    }
}

static void on_retry(TimerHandle_t t)
{
    (void)t;
    char ssid[33];
    char pass[65];
    if (s_state == WIFI_PORTAL_AP_SETUP && s_ap_clients == 0U && s_store != NULL && s_store->load(ssid, pass)) {
        connect_sta(ssid, pass);
        memset(pass, 0, sizeof(pass));
    }
}

static void on_try_timeout(TimerHandle_t t)
{
    (void)t;
    if (s_try == WIFI_PORTAL_TRY_RUNNING) {
        s_try = WIFI_PORTAL_TRY_NO_DHCP;
        (void)esp_wifi_disconnect();
        set_state(WIFI_PORTAL_AP_SETUP);
    }
}

static void on_close(TimerHandle_t t)
{
    (void)t;
    stop_ap();
    set_state(WIFI_PORTAL_STA_READY);
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT) {
        switch (id) {
        case WIFI_EVENT_AP_STACONNECTED: s_ap_clients++; break;
        case WIFI_EVENT_AP_STADISCONNECTED: if (s_ap_clients > 0U) { s_ap_clients--; } break;
        case WIFI_EVENT_STA_DISCONNECTED: {
            const wifi_event_sta_disconnected_t *d = data;
            if (s_try == WIFI_PORTAL_TRY_RUNNING) {
                xTimerStop(s_try_timer, 0);
                s_try = (d->reason == WIFI_REASON_NO_AP_FOUND) ? WIFI_PORTAL_TRY_NOT_FOUND : WIFI_PORTAL_TRY_AUTH_FAILED;
                set_state(WIFI_PORTAL_AP_SETUP);
            } else if (s_state == WIFI_PORTAL_STA_READY) {
                hub_state_set_flag(HUB_FLAG_STA_CONNECTED, false);
                hub_event_publish(HUB_EVT_WIFI_STA_LOST, (int32_t)d->reason, 0);
                set_state(WIFI_PORTAL_STA_RECONNECT);
                xTimerChangePeriod(s_fallback, pdMS_TO_TICKS(WIFI_AP_PORTAL_LINK_LOSS_MS), 0);
                (void)esp_wifi_connect();
            } else if (s_state == WIFI_PORTAL_STA_CONNECTING || s_state == WIFI_PORTAL_STA_RECONNECT) {
                (void)esp_wifi_connect(); /* SWR032 reste prioritaire jusqu'au repli */
            }
            break;
        }
        case WIFI_EVENT_STA_WPS_ER_SUCCESS:
            (void)esp_wifi_wps_disable();
            s_wps_pending = true;
            hub_state_set_flag(HUB_FLAG_WPS_ACTIVE, false);
            hub_event_publish(HUB_EVT_WIFI_WPS_DONE, 1, 0);
            set_state(WIFI_PORTAL_STA_CONNECTING);
            xTimerChangePeriod(s_fallback, pdMS_TO_TICKS(WIFI_AP_PORTAL_BOOT_TIMEOUT_MS), 0);
            (void)esp_wifi_connect();
            break;
        case WIFI_EVENT_STA_WPS_ER_FAILED:
        case WIFI_EVENT_STA_WPS_ER_TIMEOUT:
            (void)esp_wifi_wps_disable();
            hub_state_set_flag(HUB_FLAG_WPS_ACTIVE, false);
            hub_event_publish(HUB_EVT_WIFI_WPS_DONE, 0, 0);
            (void)start_ap();
            break;
        default: break;
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *e = data;
        (void)snprintf(s_ip, sizeof(s_ip), IPSTR, IP2STR(&e->ip_info.ip));
        xTimerStop(s_fallback, 0);
        if (s_wps_pending && s_store != NULL) {
            wifi_config_t c;
            if (esp_wifi_get_config(WIFI_IF_STA, &c) == ESP_OK) {
                (void)s_store->save((const char *)c.sta.ssid, (const char *)c.sta.password);
            }
            s_wps_pending = false;
        }
        if (s_try == WIFI_PORTAL_TRY_RUNNING) {
            xTimerStop(s_try_timer, 0);
            if (s_store != NULL) {
                (void)s_store->save(s_try_ssid, s_try_pass); /* enregistré seulement après succès */
            }
            memset(s_try_pass, 0, sizeof(s_try_pass));
            s_try = WIFI_PORTAL_TRY_OK;
            xTimerStart(s_close, 0);
        } else if (s_state == WIFI_PORTAL_AP_SETUP) {
            stop_ap();
            set_state(WIFI_PORTAL_STA_READY);
        } else {
            set_state(WIFI_PORTAL_STA_READY);
        }
        hub_state_set_flag(HUB_FLAG_STA_CONNECTED, true);
        hub_state_set_flag(HUB_FLAG_WPS_ACTIVE, false);
        hub_event_publish(HUB_EVT_WIFI_STA_CONNECTED, (int32_t)e->ip_info.ip.addr, 0);
        ESP_LOGI(TAG, "IP %s", s_ip);
    }
}

esp_err_t wifi_ap_portal_start(const wifi_portal_store_t *store)
{
    s_store = store;
    (void)esp_netif_create_default_wifi_sta();
    s_ap_netif = esp_netif_create_default_wifi_ap();
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM)); /* persistance gérée par le store */
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL));

    s_fallback = xTimerCreateStatic("ap_fb", pdMS_TO_TICKS(WIFI_AP_PORTAL_BOOT_TIMEOUT_MS), pdFALSE, NULL, on_fallback, &s_tb[0]);
    s_retry = xTimerCreateStatic("ap_rt", pdMS_TO_TICKS(WIFI_AP_PORTAL_RETRY_MS), pdTRUE, NULL, on_retry, &s_tb[1]);
    s_try_timer = xTimerCreateStatic("ap_try", pdMS_TO_TICKS(WIFI_AP_PORTAL_TRY_TIMEOUT_MS), pdFALSE, NULL, on_try_timeout, &s_tb[2]);
    s_close = xTimerCreateStatic("ap_cl", pdMS_TO_TICKS(WIFI_AP_PORTAL_CLOSE_DELAY_MS), pdFALSE, NULL, on_close, &s_tb[3]);

    char ssid[33];
    char pass[65];
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_start());
    if (s_store == NULL || !s_store->load(ssid, pass)) {
        return start_ap(); /* pas d'identifiants */
    }
    set_state(WIFI_PORTAL_STA_CONNECTING);
    connect_sta(ssid, pass);
    memset(pass, 0, sizeof(pass));
    xTimerStart(s_fallback, 0);
    return ESP_OK;
}

wifi_portal_state_t wifi_ap_portal_state(void) { return s_state; }

esp_err_t wifi_ap_portal_enter_ap(void)
{
    xTimerStop(s_fallback, 0);
    return start_ap();
}

esp_err_t wifi_ap_portal_start_wps(void)
{
    if (s_state == WIFI_PORTAL_WPS || s_state == WIFI_PORTAL_AP_TRY) {
        return ESP_ERR_INVALID_STATE;
    }
    esp_wps_config_t cfg = WPS_CONFIG_INIT_DEFAULT(WPS_TYPE_PBC);
    stop_ap();
    (void)esp_wifi_disconnect();
    esp_err_t e = esp_wifi_wps_enable(&cfg);
    if (e == ESP_OK) {
        e = esp_wifi_wps_start(0);
    }
    if (e == ESP_OK) {
        set_state(WIFI_PORTAL_WPS);
    }
    return e;
}

esp_err_t wifi_ap_portal_try_credentials(const char *ssid, const char *pass)
{
    if (s_try == WIFI_PORTAL_TRY_RUNNING || (s_state != WIFI_PORTAL_AP_SETUP)) {
        return ESP_ERR_INVALID_STATE;
    }
    strncpy(s_try_ssid, ssid, sizeof(s_try_ssid) - 1U);
    strncpy(s_try_pass, pass, sizeof(s_try_pass) - 1U);
    s_try = WIFI_PORTAL_TRY_RUNNING;
    set_state(WIFI_PORTAL_AP_TRY);
    xTimerStop(s_retry, 0);
    connect_sta(s_try_ssid, s_try_pass);
    xTimerStart(s_try_timer, 0);
    return ESP_OK;
}

wifi_portal_try_result_t wifi_ap_portal_try_result(char ip[16])
{
    if (s_try == WIFI_PORTAL_TRY_OK) {
        memcpy(ip, s_ip, sizeof(s_ip));
    }
    return s_try;
}
