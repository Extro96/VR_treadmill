#include "hub_event.h"

#include <stddef.h>

typedef struct {
    hub_event_id_t id;
    hub_event_handler_t handler;
    void *ctx;
} subscriber_t;

static subscriber_t s_subs[HUB_EVENT_MAX_SUBSCRIBERS];
static size_t s_count;
static void (*s_lock)(void);
static void (*s_unlock)(void);

static void lock(void) { if (s_lock != NULL) { s_lock(); } }
static void unlock(void) { if (s_unlock != NULL) { s_unlock(); } }

void hub_event_set_lock(void (*lock_fn)(void), void (*unlock_fn)(void))
{
    s_lock = lock_fn;
    s_unlock = unlock_fn;
}

void hub_event_reset(void)
{
    lock();
    s_count = 0u;
    unlock();
}

bool hub_event_subscribe(hub_event_id_t id, hub_event_handler_t handler, void *ctx)
{
    bool ok = false;
    if ((unsigned)id >= (unsigned)HUB_EVT_COUNT || handler == NULL) {
        return false;
    }
    lock();
    if (s_count < HUB_EVENT_MAX_SUBSCRIBERS) {
        s_subs[s_count].id = id;
        s_subs[s_count].handler = handler;
        s_subs[s_count].ctx = ctx;
        s_count++;
        ok = true;
    }
    unlock();
    return ok;
}

bool hub_event_unsubscribe(hub_event_id_t id, hub_event_handler_t handler, void *ctx)
{
    size_t i;
    bool found = false;
    lock();
    for (i = 0u; i < s_count; i++) {
        if (s_subs[i].id == id && s_subs[i].handler == handler && s_subs[i].ctx == ctx) {
            s_subs[i] = s_subs[s_count - 1u];
            s_count--;
            found = true;
            break;
        }
    }
    unlock();
    return found;
}

void hub_event_publish(hub_event_id_t id, int32_t arg, int32_t aux)
{
    subscriber_t snapshot[HUB_EVENT_MAX_SUBSCRIBERS];
    size_t n = 0u;
    size_t i;
    hub_event_t ev;
    if ((unsigned)id >= (unsigned)HUB_EVT_COUNT) {
        return;
    }
    /* Copy matching subscribers so handlers run unlocked and may publish. */
    lock();
    for (i = 0u; i < s_count; i++) {
        if (s_subs[i].id == id) {
            snapshot[n++] = s_subs[i];
        }
    }
    unlock();
    ev.id = id;
    ev.arg = arg;
    ev.aux = aux;
    for (i = 0u; i < n; i++) {
        snapshot[i].handler(&ev, snapshot[i].ctx);
    }
}
