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

bool portal_http_is_probe(const char *uri)
{
    for (size_t i = 0; i < sizeof(k_probe_uris) / sizeof(k_probe_uris[0]); ++i) {
        if (strcmp(uri, k_probe_uris[i]) == 0) {
            return true;
        }
    }
    return false;
}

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
    /* An unknown API route is a client bug, not a captive probe: answer JSON, never redirect. */
    if (strncmp(req->uri, "/api/", 5) == 0) {
        (void)httpd_resp_set_status(req, "404 Not Found");
        (void)httpd_resp_set_type(req, "application/json");
        (void)httpd_resp_set_hdr(req, "Cache-Control", "no-store");
        return httpd_resp_sendstr(req, "{\"error\":\"not_found\"}");
    }
    return redirect(req);
}

static int hexval(char c)
{
    if (c >= '0' && c <= '9') { return c - '0'; }
    if (c >= 'a' && c <= 'f') { return c - 'a' + 10; }
    if (c >= 'A' && c <= 'F') { return c - 'A' + 10; }
    return -1;
}

/* Décodage application/x-www-form-urlencoded en place. */
static void url_decode(char *s)
{
    char *o = s;
    for (const char *i = s; *i != '\0'; ++i) {
        if (*i == '+') {
            *o++ = ' ';
        } else if (*i == '%' && hexval(i[1]) >= 0 && hexval(i[2]) >= 0) {
            *o++ = (char)((hexval(i[1]) << 4) | hexval(i[2]));
            i += 2;
        } else {
            *o++ = *i;
        }
    }
    *o = '\0';
}

static esp_err_t wifi_post(httpd_req_t *req)
{
    char body[512];
    if (req->content_len >= sizeof(body)) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "trop long");
    }
    int n = httpd_req_recv(req, body, req->content_len);
    if (n <= 0) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, NULL);
    }
    body[n] = '\0';
    /* Champs encodés : jusqu'à 3 octets par caractère avant décodage. */
    char ssid[3 * 32 + 1] = {0};
    char pass[3 * 64 + 1] = {0};
    if (httpd_query_key_value(body, "ssid", ssid, sizeof(ssid)) != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "ssid");
    }
    (void)httpd_query_key_value(body, "pass", pass, sizeof(pass));
    url_decode(ssid);
    url_decode(pass);
    if (ssid[0] == '\0' || strlen(ssid) > 32U || strlen(pass) > 64U) {
        memset(pass, 0, sizeof(pass));
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "longueur");
    }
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

/* The hub page may already serve a route (GET /api/wifi): keep the hub's. */
static esp_err_t register_once(httpd_handle_t server, const httpd_uri_t *uri)
{
    esp_err_t e = httpd_register_uri_handler(server, uri);
    return (e == ESP_ERR_HTTPD_HANDLER_EXISTS) ? ESP_OK : e;
}

esp_err_t portal_http_register(httpd_handle_t server)
{
    static httpd_uri_t probes[sizeof(k_probe_uris) / sizeof(k_probe_uris[0])];
    for (size_t i = 0; i < sizeof(probes) / sizeof(probes[0]); ++i) {
        probes[i] = (httpd_uri_t){.uri = k_probe_uris[i], .method = HTTP_GET, .handler = redirect};
        ESP_ERROR_CHECK(register_once(server, &probes[i]));
    }
    static const httpd_uri_t post = {.uri = "/api/wifi", .method = HTTP_POST, .handler = wifi_post};
    /* GET /api/wifi belongs to the hub page; the trial result has its own route. */
    static const httpd_uri_t stat = {.uri = "/api/wifi/try", .method = HTTP_GET, .handler = wifi_status};
    static const httpd_uri_t wps = {.uri = "/api/wifi/wps", .method = HTTP_POST, .handler = wps_post};
    ESP_ERROR_CHECK(register_once(server, &post));
    ESP_ERROR_CHECK(register_once(server, &stat));
    ESP_ERROR_CHECK(register_once(server, &wps));
    return httpd_register_err_handler(server, HTTPD_404_NOT_FOUND, not_found);
}
