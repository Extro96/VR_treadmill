/* Captive portal for the setup AP: DNS catch-all + OS probe redirects. */
#ifndef CAPTIVE_PORTAL_H
#define CAPTIVE_PORTAL_H
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* ap_ipv4: AP address in network byte order, answered to every DNS query. */
int captive_portal_start(uint32_t ap_ipv4);
void captive_portal_stop(void);
/* True for OS connectivity-check paths that must redirect to the hub. */
bool captive_portal_is_probe_path(const char *uri);
#ifdef __cplusplus
}
#endif
#endif
