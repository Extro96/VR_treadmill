/**
 * \file hub_http.c
 * \brief Configuration hub HTTP server (hub-configuration.md §5, SWR038-053).
 *
 * Three sessions, bounded bodies (512 bytes, static buffer, 413 beyond),
 * validated writes that change nothing on error, Wi-Fi password never
 * returned. The page is served gzip-precompressed from flash (hub.html.gz,
 * hub.js.gz embedded by CMake) to stay small in the 1 MiB app partition.
 * HTTP never touches acquisition: it only reads hub_state and the profile.
 */
#include "hub_http.h"

#include <stdio.h>
#include <string.h>

#include "esp_http_server.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "hub_event.h"
#include "hub_http_form.h"
#include "hub_profile.h"
#include "hub_state.h"
#include "magnet_test.h"

#define HUB_HTTP_SESSIONS   3
#define HUB_HTTP_CORE       0 /* Off the acquisition core. */
#define HUB_HTTP_PRIORITY   4 /* Below service (5) and acquisition (10). */
#define HUB_HTTP_JSON_MAX   512U
#define HUB_HTTP_REBOOT_MS  500U

extern const uint8_t hub_html_gz_start[] asm("_binary_hub_html_gz_start");
extern const uint8_t hub_html_gz_end[] asm("_binary_hub_html_gz_end");
extern const uint8_t hub_js_gz_start[] asm("_binary_hub_js_gz_start");
extern const uint8_t hub_js_gz_end[] asm("_binary_hub_js_gz_end");

static httpd_handle_t s_server;
static SemaphoreHandle_t s_lock;   /*!< Guards s_body, s_json and s_settings. */
static char s_body[HUB_FORM_MAX_BODY + 1U];
static char s_json[HUB_HTTP_JSON_MAX];
static hub_settings_t s_settings;
static uint32_t s_profile_revision; /*!< Guarded by s_lock; +1 per saved profile. */

static void prv_headers(httpd_req_t* req)
{
    (void)httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    (void)httpd_resp_set_hdr(req, "Connection", "close");
}

static esp_err_t prv_static(httpd_req_t* req, const uint8_t* start, const uint8_t* end, const char* type)
{
    prv_headers(req);
    (void)httpd_resp_set_type(req, type);
    (void)httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
    return httpd_resp_send(req, (const char*)start, (ssize_t)(end - start));
}

static esp_err_t prv_page(httpd_req_t* req)
{
    return prv_static(req, hub_html_gz_start, hub_html_gz_end, "text/html; charset=utf-8");
}

static esp_err_t prv_script(httpd_req_t* req)
{
    return prv_static(req, hub_js_gz_start, hub_js_gz_end, "application/javascript");
}

static esp_err_t prv_json(httpd_req_t* req, const char* status, const char* body)
{
    prv_headers(req);
    (void)httpd_resp_set_status(req, status);
    (void)httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, body);
}

/* Rejects cross-origin POSTs, then reads the whole body into s_body (lock held). */
static esp_err_t prv_read_body(httpd_req_t* req, size_t* length)
{
    char origin[64];
    char host[64];
    esp_err_t ret = ESP_OK;
    int got = 0;
    size_t total = 0U;
    origin[0] = '\0';
    host[0] = '\0';
    (void)httpd_req_get_hdr_value_str(req, "Origin", origin, sizeof(origin));
    (void)httpd_req_get_hdr_value_str(req, "Host", host, sizeof(host));
    if (hub_form_origin_allowed(origin, host) == 0)
    {
        (void)prv_json(req, "403 Forbidden", "{\"error\":\"origin\"}");
        ret = ESP_FAIL;
    }
    else if (req->content_len > HUB_FORM_MAX_BODY)
    {
        (void)prv_json(req, "413 Payload Too Large", "{\"error\":\"too_large\"}");
        ret = ESP_FAIL;
    }
    else
    {
        while ((total < req->content_len) && (ret == ESP_OK))
        {
            got = httpd_req_recv(req, &s_body[total], req->content_len - total);
            if (got <= 0) { ret = ESP_FAIL; } else { total += (size_t)got; }
        }
        s_body[total] = '\0';
        *length = total;
    }
    return ret;
}

static esp_err_t prv_form_error(httpd_req_t* req, hub_form_status_t st, const char* field)
{
    (void)snprintf(s_json, sizeof(s_json), "{\"error\":\"%s\",\"field\":\"%s\"}",
                   (st == HUB_FORM_TOO_LARGE) ? "too_large" : (st == HUB_FORM_MALFORMED) ? "malformed" : "invalid",
                   (field != NULL) ? field : "");
    return prv_json(req, (st == HUB_FORM_TOO_LARGE) ? "413 Payload Too Large" : "400 Bad Request", s_json);
}

static esp_err_t prv_profile_get(httpd_req_t* req)
{
    esp_err_t ret;
    (void)xSemaphoreTake(s_lock, portMAX_DELAY);
    ret = (hub_form_profile_json(&s_settings.treadmill, s_json, sizeof(s_json)) > 0)
              ? prv_json(req, "200 OK", s_json)
              : prv_json(req, "500 Internal Server Error", "{\"error\":\"internal\"}");
    xSemaphoreGive(s_lock);
    return ret;
}

static esp_err_t prv_profile_post(httpd_req_t* req)
{
    size_t length = 0U;
    const char* bad = NULL;
    hub_treadmill_profile_t next;
    hub_form_status_t st;
    esp_err_t ret = ESP_OK;
    (void)xSemaphoreTake(s_lock, portMAX_DELAY);
    if (prv_read_body(req, &length) == ESP_OK)
    {
        st = hub_form_parse_profile(s_body, length, &s_settings.treadmill, &next, &bad);
        if (st != HUB_FORM_OK) { ret = prv_form_error(req, st, bad); }
        else if (hub_profile_store_save_treadmill(&next) != HUB_PROFILE_OK)
        {
            ret = prv_json(req, "500 Internal Server Error", "{\"error\":\"storage\"}");
        }
        else
        {
            s_settings.treadmill = next;
            s_profile_revision++;
            (void)hub_form_profile_json(&s_settings.treadmill, s_json, sizeof(s_json));
            ret = prv_json(req, "200 OK", s_json);
            hub_event_publish(HUB_EVT_PROFILE_CHANGED, 0, 0);
        }
    }
    xSemaphoreGive(s_lock);
    return ret;
}

/* JSON-escapes an SSID (<= 32 bytes) into a static buffer; control bytes become '?'. */
static const char* prv_escape(const char* in)
{
    static char out[(HUB_WIFI_SSID_MAX * 2U) + 1U];
    size_t n = 0U;
    for (; (*in != '\0') && (n + 2U < sizeof(out)); in++)
    {
        if ((*in == '"') || (*in == '\\')) { out[n++] = '\\'; out[n++] = *in; }
        else { out[n++] = ((unsigned char)*in < 0x20U) ? '?' : *in; }
    }
    out[n] = '\0';
    return out;
}

/* SSID and mode only: the password is never part of any reply. */
static esp_err_t prv_wifi_get(httpd_req_t* req)
{
    wifi_ap_record_t ap;
    int rssi = 0;
    uint32_t flags = hub_state_flags();
    esp_err_t ret;
    if (((flags & HUB_FLAG_STA_CONNECTED) != 0U) && (esp_wifi_sta_get_ap_info(&ap) == ESP_OK)) { rssi = ap.rssi; }
    (void)xSemaphoreTake(s_lock, portMAX_DELAY);
    (void)snprintf(s_json, sizeof(s_json),
                   "{\"schema\":\"wifi/1\",\"ap\":%s,\"sta\":%s,\"configured\":%s,\"ssid\":\"%s\",\"rssi\":%d}",
                   ((flags & HUB_FLAG_AP_ACTIVE) != 0U) ? "true" : "false",
                   ((flags & HUB_FLAG_STA_CONNECTED) != 0U) ? "true" : "false",
                   hub_wifi_credentials_present(&s_settings.wifi) ? "true" : "false",
                   prv_escape(s_settings.wifi.ssid), rssi);
    ret = prv_json(req, "200 OK", s_json);
    xSemaphoreGive(s_lock);
    return ret;
}

static esp_err_t prv_wifi_connect(httpd_req_t* req)
{
    size_t length = 0U;
    const char* bad = NULL;
    hub_wifi_credentials_t creds;
    hub_form_status_t st;
    esp_err_t ret = ESP_OK;
    (void)xSemaphoreTake(s_lock, portMAX_DELAY);
    if (prv_read_body(req, &length) == ESP_OK)
    {
        st = hub_form_parse_wifi(s_body, length, &creds, &bad);
        memset(s_body, 0, sizeof(s_body)); /* the body held the password */
        if (st != HUB_FORM_OK) { ret = prv_form_error(req, st, bad); }
        else if (hub_profile_store_save_wifi(&creds) != HUB_PROFILE_OK)
        {
            ret = prv_json(req, "500 Internal Server Error", "{\"error\":\"storage\"}");
        }
        else
        {
            s_settings.wifi = creds;
            ret = prv_json(req, "202 Accepted", "{\"result\":\"trying\"}");
            hub_event_publish(HUB_EVT_WIFI_CREDENTIALS_SET, 1, 0); /* arg 1: saved by the hub, try them */
        }
        memset(&creds, 0, sizeof(creds));
    }
    xSemaphoreGive(s_lock);
    return ret;
}

static void prv_restart_later(void* arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(HUB_HTTP_REBOOT_MS));
    esp_restart();
}

static esp_err_t prv_reply_then_restart(httpd_req_t* req)
{
    esp_err_t ret = prv_json(req, "202 Accepted", "{\"result\":\"restarting\"}");
    (void)xTaskCreate(prv_restart_later, "hub_restart", 2048, NULL, 1, NULL);
    return ret;
}

static hub_http_calib_ops_t s_calib;

void hub_http_set_calib_ops(const hub_http_calib_ops_t* ops)
{
    if (ops != NULL) { s_calib = *ops; }
}

static hub_http_driver_fn s_driver_info;

void hub_http_set_driver_provider(hub_http_driver_fn fn)
{
    s_driver_info = fn;
}

bool hub_http_profile_snapshot(hub_treadmill_profile_t* out, uint32_t* revision)
{
    bool ok = false;
    if ((out != NULL) && (revision != NULL) && (s_lock != NULL) && (xSemaphoreTake(s_lock, 0) == pdTRUE))
    {
        *out = s_settings.treadmill;
        *revision = s_profile_revision;
        xSemaphoreGive(s_lock);
        ok = true;
    }
    return ok;
}

static esp_err_t prv_action(httpd_req_t* req)
{
    size_t length = 0U;
    esp_err_t ret = ESP_OK;
    const char* uri = req->uri;
    (void)xSemaphoreTake(s_lock, portMAX_DELAY);
    ret = prv_read_body(req, &length);
    xSemaphoreGive(s_lock);
    if (ret == ESP_OK)
    {
        if (strcmp(uri, "/api/system/reboot") == 0) { ret = prv_reply_then_restart(req); }
        else if (strcmp(uri, "/api/system/reset") == 0)
        {
            ret = (hub_profile_store_erase() == HUB_PROFILE_OK)
                      ? prv_reply_then_restart(req)
                      : prv_json(req, "500 Internal Server Error", "{\"error\":\"storage\"}");
        }
        else if (strcmp(uri, "/api/wifi/forget") == 0)
        {
            hub_wifi_credentials_t empty;
            memset(&empty, 0, sizeof(empty));
            ret = (hub_profile_store_save_wifi(&empty) == HUB_PROFILE_OK)
                      ? prv_reply_then_restart(req)
                      : prv_json(req, "500 Internal Server Error", "{\"error\":\"storage\"}");
        }
        else if (strcmp(uri, "/api/calib/start") == 0)
        {
            ret = ((s_calib.start != NULL) && (s_calib.start() == 0))
                      ? prv_json(req, "202 Accepted", "{\"result\":\"started\"}")
                      : prv_json(req, "503 Service Unavailable", "{\"error\":\"busy\"}");
        }
        else if (strcmp(uri, "/api/calib/cancel") == 0)
        {
            ret = ((s_calib.cancel != NULL) && (s_calib.cancel() == 0))
                      ? prv_json(req, "200 OK", "{\"result\":\"cancelled\"}")
                      : prv_json(req, "503 Service Unavailable", "{\"error\":\"busy\"}");
        }
        else /* /api/magnet/start: the magnet test thread owns the measurement. */
        {
            ret = (magnet_test_run() == 0) ? prv_json(req, "202 Accepted", "{\"result\":\"started\"}")
                                           : prv_json(req, "503 Service Unavailable", "{\"error\":\"busy\"}");
        }
    }
    return ret;
}

static esp_err_t prv_system_get(httpd_req_t* req)
{
    char body[160];
    (void)snprintf(body, sizeof(body),
                   "{\"schema\":\"system/1\",\"state\":%d,\"flags\":%lu,\"uptime_ms\":%llu,\"heap\":%lu}",
                   (int)hub_state_get(), (unsigned long)hub_state_flags(),
                   (unsigned long long)(esp_timer_get_time() / 1000), (unsigned long)esp_get_free_heap_size());
    return prv_json(req, "200 OK", body);
}

static hub_http_live_fn s_live;

void hub_http_set_live_provider(hub_http_live_fn fn)
{
    s_live = fn;
}

static esp_err_t prv_live_get(httpd_req_t* req)
{
    char buf[512];
    if ((s_live == NULL) || (s_live(buf, sizeof(buf)) < 0))
    {
        return prv_json(req, "503 Service Unavailable", "{\"error\":\"no_live_data\"}");
    }
    return prv_json(req, "200 OK", buf);
}

static esp_err_t prv_magnet_get(httpd_req_t* req)
{
    char buf[512];
    if (magnet_test_live_json(buf, sizeof(buf)) < 0)
    {
        return prv_json(req, "500 Internal Server Error", "{\"error\":\"magnet\"}");
    }
    return prv_json(req, "200 OK", buf);
}

static esp_err_t prv_calib_get(httpd_req_t* req)
{
    char buf[384];
    if ((s_calib.json == NULL) || (s_calib.json(buf, sizeof(buf)) < 0))
    {
        return prv_json(req, "503 Service Unavailable", "{\"error\":\"calib\"}");
    }
    return prv_json(req, "200 OK", buf);
}

static esp_err_t prv_driver_get(httpd_req_t* req)
{
    char body[192];
    hub_http_driver_info_t info = {0};
    if (s_driver_info != NULL) { s_driver_info(&info); }
    (void)snprintf(body, sizeof(body),
                   "{\"schema\":\"driver/2\",\"connected\":%s,\"generation\":%lu,\"ack_generation\":%lu,"
                   "\"ack_verdict\":%d}",
                   ((hub_state_flags() & HUB_FLAG_DRIVER) != 0U) ? "true" : "false",
                   (unsigned long)info.generation, (unsigned long)info.ack_generation, info.ack_verdict);
    return prv_json(req, "200 OK", body);
}

int hub_http_start(void)
{
    static const httpd_uri_t routes[] = {
        {.uri = "/", .method = HTTP_GET, .handler = prv_page},
        {.uri = "/hub.js", .method = HTTP_GET, .handler = prv_script},
        {.uri = "/api/profile", .method = HTTP_GET, .handler = prv_profile_get},
        {.uri = "/api/profile", .method = HTTP_POST, .handler = prv_profile_post},
        {.uri = "/api/wifi", .method = HTTP_GET, .handler = prv_wifi_get},
        {.uri = "/api/wifi/connect", .method = HTTP_POST, .handler = prv_wifi_connect},
        {.uri = "/api/wifi/forget", .method = HTTP_POST, .handler = prv_action},
        {.uri = "/api/live", .method = HTTP_GET, .handler = prv_live_get},
        {.uri = "/api/magnet", .method = HTTP_GET, .handler = prv_magnet_get},
        {.uri = "/api/magnet/start", .method = HTTP_POST, .handler = prv_action},
        {.uri = "/api/system", .method = HTTP_GET, .handler = prv_system_get},
        {.uri = "/api/system/reboot", .method = HTTP_POST, .handler = prv_action},
        {.uri = "/api/system/reset", .method = HTTP_POST, .handler = prv_action},
        {.uri = "/api/driver", .method = HTTP_GET, .handler = prv_driver_get},
        {.uri = "/api/calib", .method = HTTP_GET, .handler = prv_calib_get},
        {.uri = "/api/calib/start", .method = HTTP_POST, .handler = prv_action},
        {.uri = "/api/calib/cancel", .method = HTTP_POST, .handler = prv_action},
    };
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    int ret = 0;
    size_t i;
    config.server_port = HUB_HTTP_PORT;
    /* Same rule as the bench HTTP server: network work never runs on the I2C
     * acquisition core (core 1), and stays below the service priority. */
    config.core_id = HUB_HTTP_CORE;
    config.task_priority = HUB_HTTP_PRIORITY;
    config.max_open_sockets = HUB_HTTP_SESSIONS;
    config.max_uri_handlers = (sizeof(routes) / sizeof(routes[0])) + HUB_HTTP_EXTRA_HANDLERS;
    config.lru_purge_enable = true;
    if (s_lock == NULL) { s_lock = xSemaphoreCreateMutex(); }
    if (s_lock == NULL) { ret = -1; }
    if (ret == 0)
    {
        (void)hub_profile_store_load(&s_settings); /* NOT_FOUND still yields defaults */
        s_profile_revision = 1U;                   /* the stored (or default) profile */
        if (httpd_start(&s_server, &config) != ESP_OK) { ret = -1; }
    }
    for (i = 0U; (ret == 0) && (i < (sizeof(routes) / sizeof(routes[0]))); i++)
    {
        if (httpd_register_uri_handler(s_server, &routes[i]) != ESP_OK) { ret = -1; }
    }
    if ((ret != 0) && (s_server != NULL)) { hub_http_stop(); }
    return ret;
}

void* hub_http_server(void)
{
    return s_server;
}

void hub_http_stop(void)
{
    if (s_server != NULL)
    {
        (void)httpd_stop(s_server);
        s_server = NULL;
    }
}
