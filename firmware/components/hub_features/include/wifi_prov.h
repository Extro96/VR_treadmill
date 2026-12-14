/* Wi-Fi provisioning: open setup AP, station mode, WPS (REQ024, SWR038+).
 * Reports facts through hub_state flags and HUB_EVT_WIFI_* events. */
#ifndef WIFI_PROV_H
#define WIFI_PROV_H
#include <stdbool.h>
#include "hub_profile.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef enum { WIFI_PROV_OK = 0, WIFI_PROV_ERR = -1 } wifi_prov_status_t;
/* Starts AP when no credentials are stored, otherwise station. */
wifi_prov_status_t wifi_prov_start(const hub_wifi_credentials_t *creds);
wifi_prov_status_t wifi_prov_apply_credentials(const hub_wifi_credentials_t *creds);
wifi_prov_status_t wifi_prov_start_wps(void);
wifi_prov_status_t wifi_prov_start_ap(void);
void wifi_prov_stop(void);
#ifdef __cplusplus
}
#endif
#endif
