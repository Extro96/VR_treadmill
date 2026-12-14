/* Configuration hub HTTP server (tabbed UI): status, Wi-Fi, profile,
 * magnet test. Reads/writes settings through hub_profile_store_*. */
#ifndef HUB_HTTP_H
#define HUB_HTTP_H
#ifdef __cplusplus
extern "C" {
#endif
#define HUB_HTTP_PORT 80
/* URI handler slots left for portal_http_register() (captive probes, WPS). */
#define HUB_HTTP_EXTRA_HANDLERS 16
int hub_http_start(void);
void hub_http_stop(void);
/* Running server (httpd_handle_t), or NULL; shared with the captive portal. */
void *hub_http_server(void);
#ifdef __cplusplus
}
#endif
#endif
