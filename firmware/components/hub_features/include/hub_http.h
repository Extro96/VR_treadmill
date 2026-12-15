/* Configuration hub HTTP server (tabbed UI): status, Wi-Fi, profile,
 * magnet test. Reads/writes settings through hub_profile_store_*. */
#ifndef HUB_HTTP_H
#define HUB_HTTP_H
#include <stdbool.h>
#include <stdint.h>

#include "hub_profile.h"
#ifdef __cplusplus
extern "C" {
#endif
#define HUB_HTTP_PORT 80
/* URI handler slots left for portal_http_register() (captive probes, WPS). */
#define HUB_HTTP_EXTRA_HANDLERS 16
int hub_http_start(void);
void hub_http_stop(void);
/* Live rotation for GET /api/live: writes one JSON object into buf and returns
 * its length, or -1. Set by the application (main/hub_app.c) before start. */
typedef int (*hub_http_live_fn)(char *buf, unsigned len);
void hub_http_set_live_provider(hub_http_live_fn fn);

/* Walking speed calibration (SWR058), owned by the application's service task:
 * json writes GET /api/calib, start / cancel return 0 on success. Set before start. */
typedef struct {
    int (*json)(char *buf, unsigned len);
    int (*start)(void);
    int (*cancel)(void);
} hub_http_calib_ops_t;
void hub_http_set_calib_ops(const hub_http_calib_ops_t *ops);

/* TC01 state for GET /api/driver (SWR051), owned by the service task. */
typedef struct {
    uint32_t generation;     /* profile generation offered to the driver, 0 = none yet */
    uint32_t ack_generation; /* last PACK, 0 = none */
    int ack_verdict;         /* config_tcp_verdict_t of the last PACK */
} hub_http_driver_info_t;
typedef void (*hub_http_driver_fn)(hub_http_driver_info_t *out);
void hub_http_set_driver_provider(hub_http_driver_fn fn);

/* Copy of the stored treadmill/game profile and its revision (1 at start, +1 per saved
 * write), for the TC01 push. Never blocks: returns false when the hub holds its lock. */
bool hub_http_profile_snapshot(hub_treadmill_profile_t *out, uint32_t *revision);

/* Running server (httpd_handle_t), or NULL; shared with the captive portal. */
void *hub_http_server(void);
#ifdef __cplusplus
}
#endif
#endif
