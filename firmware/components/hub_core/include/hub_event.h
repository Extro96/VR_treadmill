/* Minimal synchronous publish/subscribe bus shared by hub modules.
 * Handlers run in the publisher's context and must not block.
 * Thread safety: hub_event_publish may be called from any task once the
 * target lock hooks are set (hub_event_set_lock); never from an ISR. */
#ifndef HUB_EVENT_H
#define HUB_EVENT_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    HUB_EVT_STATE_CHANGED = 0,   /* arg: new hub_state_t, aux: previous */
    HUB_EVT_WIFI_STA_CONNECTED,
    HUB_EVT_WIFI_STA_LOST,
    HUB_EVT_WIFI_AP_STARTED,
    HUB_EVT_WIFI_WPS_STARTED,
    HUB_EVT_WIFI_WPS_DONE,       /* arg: 1 success, 0 failure */
    HUB_EVT_WIFI_CREDENTIALS_SET, /* arg: 1 saved from the hub page (to try), 0 after a successful trial */
    HUB_EVT_PROFILE_CHANGED,
    HUB_EVT_DRIVER_CONNECTED,    /* config TCP 8083 client attached */
    HUB_EVT_DRIVER_DISCONNECTED,
    HUB_EVT_MAGNET_TEST_RESULT,  /* arg: hub_magnet_verdict_t */
    HUB_EVT_BUTTON_SHORT,
    HUB_EVT_BUTTON_LONG,         /* >= 10 s hold: factory reset request */
    HUB_EVT_SENSOR_FAULT,
    HUB_EVT_SENSOR_OK,
    HUB_EVT_COUNT
} hub_event_id_t;

typedef struct {
    hub_event_id_t id;
    int32_t arg;
    int32_t aux;
} hub_event_t;

typedef void (*hub_event_handler_t)(const hub_event_t *event, void *ctx);

#define HUB_EVENT_MAX_SUBSCRIBERS 16u

void hub_event_reset(void);
/* Returns false when the table is full or arguments are invalid. */
bool hub_event_subscribe(hub_event_id_t id, hub_event_handler_t handler, void *ctx);
bool hub_event_unsubscribe(hub_event_id_t id, hub_event_handler_t handler, void *ctx);
void hub_event_publish(hub_event_id_t id, int32_t arg, int32_t aux);

/* Optional lock hooks (FreeRTOS mutex on target, NULL on host). */
void hub_event_set_lock(void (*lock)(void), void (*unlock)(void));

#ifdef __cplusplus
}
#endif

#endif
