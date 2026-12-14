/* Repli en point d'accès ouvert TreadmillVR-XXXX et portail captif.
 * Exigences : REQ024-029, SWR038-053, D-24/D-25. */
#pragma once
#include <stdbool.h>
#include "esp_err.h"
#include "esp_http_server.h"

#define WIFI_AP_PORTAL_BOOT_TIMEOUT_MS   (60U * 1000U)        /* pas d'IP au boot */
#define WIFI_AP_PORTAL_LINK_LOSS_MS      (5U * 60U * 1000U)   /* perte de lien */
#define WIFI_AP_PORTAL_RETRY_MS          (5U * 60U * 1000U)   /* réessai STA sans client AP */
#define WIFI_AP_PORTAL_TRY_TIMEOUT_MS    (20U * 1000U)        /* essai identifiants */
#define WIFI_AP_PORTAL_CLOSE_DELAY_MS    (30U * 1000U)        /* AP gardé après succès */
#define WIFI_AP_PORTAL_MAX_CLIENTS       2U
#define WIFI_AP_PORTAL_CHANNEL           1U

typedef enum {
    WIFI_PORTAL_STA_CONNECTING = 0,
    WIFI_PORTAL_STA_READY,
    WIFI_PORTAL_STA_RECONNECT,
    WIFI_PORTAL_AP_SETUP,
    WIFI_PORTAL_AP_TRY,
    WIFI_PORTAL_WPS,
} wifi_portal_state_t;

typedef enum {
    WIFI_PORTAL_TRY_NONE = 0,
    WIFI_PORTAL_TRY_RUNNING,
    WIFI_PORTAL_TRY_OK,
    WIFI_PORTAL_TRY_AUTH_FAILED,
    WIFI_PORTAL_TRY_NOT_FOUND,
    WIFI_PORTAL_TRY_NO_DHCP,
} wifi_portal_try_result_t;

/* Stockage des identifiants : fourni par hub-base (wifi_prov) quand il existe. */
typedef struct {
    bool (*load)(char ssid[33], char pass[65]);
    esp_err_t (*save)(const char *ssid, const char *pass);
} wifi_portal_store_t;

esp_err_t wifi_ap_portal_start(const wifi_portal_store_t *store);
wifi_portal_state_t wifi_ap_portal_state(void);
esp_err_t wifi_ap_portal_enter_ap(void);            /* action hub ou bouton 10 s */
esp_err_t wifi_ap_portal_start_wps(void);           /* appui court */
esp_err_t wifi_ap_portal_try_credentials(const char *ssid, const char *pass);
wifi_portal_try_result_t wifi_ap_portal_try_result(char ip[16]);

/* Portail : DNS catch-all et routes HTTP de détection. */
esp_err_t captive_dns_start(void);
void captive_dns_stop(void);
esp_err_t portal_http_register(httpd_handle_t server);
void portal_http_set_captive(bool active);
bool portal_http_is_probe(const char *uri);
/* Abonne le WPS à l'appui court du bouton (bus d'événements hub). */
void wifi_ap_portal_hub_bind(void);
