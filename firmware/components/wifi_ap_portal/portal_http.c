/* Routes du portail : redirections des URL de détection et saisie des identifiants. */
#include <string.h>
#include <stdio.h>
#include "esp_log.h"
#include "wifi_ap_portal.h"

static volatile bool s_captive;
static const char *const k_probe_uris[] = {
    "/generate_204", "/gen_204",                 /* Android */
    "/hotspot-detect.html", "/library/test/success.html", /* Apple */
    "/connecttest.txt", "/ncsi.txt", "/redirect", /* Windows */
    "/canonical.html", "/success.txt",           /* Firefox */
};

void portal_http_set_captive(bool active) { s_captive = active; }

static esp_err_t redirect(httpd_req_t *req)
{
    if (!s_captive) {
        return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, NULL);
    }
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", "http://192.168.4.1/");
    return httpd_resp_sendstr(req, "<a href=\"http://192.168.4.1/\">Configuration</a>"); /* corps requis par iOS */
}

static esp_err_t not_found(httpd_req_t *req, httpd_err_code_t err)
{
    (void)err;
    return redirect(req);
}

static esp_err_t wifi_post(httpd_req_t *req)
{
    char body[160];
    if (req->content_len >= sizeof(body)) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "trop long");
    }
    int n = httpd_req_recv(req, body, req->content_len);
    if (n <= 0) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, NULL);
    }
    body[n] = '\0';
    char ssid[33] = {0};
    char pass[65] = {0};
    if (httpd_query_key_value(body, "ssid", ssid, sizeof(ssid)) != ESP_OK || ssid[0] == '\0') {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "ssid");
    }
    (void)httpd_query_key_value(body, "pass", pass, sizeof(pass));
    /* TODO : décoder %XX (url-encoded) avant l'essai. */
    esp_err_t e = wifi_ap_portal_try_credentials(ssid, pass);
    memset(pass, 0, sizeof(pass));
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, e == ESP_OK ? "{\"state\":\"running\"}" : "{\"state\":\"busy\"}");
}

static esp_err_t wifi_status(httpd_req_t *req)
{
    static const char *const names[] = {"none", "running", "ok", "auth_failed", "not_found", "no_dhcp"};
    char ip[16] = {0};
    wifi_portal_try_result_t r = wifi_ap_portal_try_result(ip);
    char out[96];
    (void)snprintf(out, sizeof(out), "{\"result\":\"%s\",\"ip\":\"%s\"}", names[r], ip);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, out); /* le mot de passe n'est jamais renvoyé */
}

static esp_err_t wps_post(httpd_req_t *req)
{
    esp_err_t e = wifi_ap_portal_start_wps();
    return httpd_resp_sendstr(req, e == ESP_OK ? "{\"wps\":true}" : "{\"wps\":false}");
}

esp_err_t portal_http_register(httpd_handle_t server)
{
    static httpd_uri_t probes[sizeof(k_probe_uris) / sizeof(k_probe_uris[0])];
    for (size_t i = 0; i < sizeof(probes) / sizeof(probes[0]); ++i) {
        probes[i] = (httpd_uri_t){.uri = k_probe_uris[i], .method = HTTP_GET, .handler = redirect};
        ESP_ERROR_CHECK(httpd_register_uri_handler(server, &probes[i]));
    }
    static const httpd_uri_t post = {.uri = "/api/wifi", .method = HTTP_POST, .handler = wifi_post};
    static const httpd_uri_t stat = {.uri = "/api/wifi", .method = HTTP_GET, .handler = wifi_status};
    static const httpd_uri_t wps = {.uri = "/api/wifi/wps", .method = HTTP_POST, .handler = wps_post};
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &post));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &stat));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &wps));
    return httpd_register_err_handler(server, HTTPD_404_NOT_FOUND, not_found);
}
