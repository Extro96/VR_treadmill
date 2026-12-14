#include "hub_state.h"

#include "hub_event.h"

static uint32_t s_flags;
static hub_state_t s_state = HUB_STATE_BOOT;

hub_state_t hub_state_compute(uint32_t f)
{
    if ((f & HUB_FLAG_ERROR) != 0u) {
        return HUB_STATE_ERROR;
    }
    if ((f & HUB_FLAG_SENSOR_FAULT) != 0u) {
        return HUB_STATE_SENSOR_FAULT;
    }
    if ((f & HUB_FLAG_RESET_ARMED) != 0u) {
        return HUB_STATE_FACTORY_RESET_ARMED;
    }
    if ((f & HUB_FLAG_MAGNET_TEST) != 0u) {
        return HUB_STATE_MAGNET_TEST;
    }
    if ((f & HUB_FLAG_BOOTED) == 0u) {
        return HUB_STATE_BOOT;
    }
    if ((f & HUB_FLAG_WPS_ACTIVE) != 0u) {
        return HUB_STATE_WPS_ACTIVE;
    }
    if ((f & HUB_FLAG_STA_CONNECTED) != 0u) {
        if ((f & HUB_FLAG_DRIVER) != 0u) {
            return ((f & HUB_FLAG_MOVING) != 0u) ? HUB_STATE_STREAMING : HUB_STATE_DRIVER_CONNECTED;
        }
        return HUB_STATE_STA_CONNECTED;
    }
    if ((f & HUB_FLAG_HAS_CREDENTIALS) != 0u && (f & HUB_FLAG_AP_ACTIVE) == 0u) {
        return HUB_STATE_STA_CONNECTING;
    }
    return HUB_STATE_SETUP_AP;
}

void hub_state_reset(void)
{
    s_flags = 0u;
    s_state = HUB_STATE_BOOT;
}

void hub_state_set_flag(uint32_t flag, bool on)
{
    hub_state_t prev = s_state;
    hub_state_t next;
    s_flags = on ? (s_flags | flag) : (s_flags & ~flag);
    next = hub_state_compute(s_flags);
    s_state = next;
    if (next != prev) {
        hub_event_publish(HUB_EVT_STATE_CHANGED, (int32_t)next, (int32_t)prev);
    }
}

uint32_t hub_state_flags(void) { return s_flags; }
hub_state_t hub_state_get(void) { return s_state; }

const char *hub_state_name(hub_state_t state)
{
    static const char *const names[HUB_STATE_COUNT] = {
        "boot", "setup_ap", "wps_active", "sta_connecting", "sta_connected",
        "driver_connected", "streaming", "magnet_test", "factory_reset_armed",
        "sensor_fault", "error",
    };
    if ((unsigned)state >= (unsigned)HUB_STATE_COUNT) {
        return "unknown";
    }
    return names[state];
}
