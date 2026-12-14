#include "hub_state.h"

#include <stddef.h>

#include "hub_event.h"

static uint32_t s_flags;
static hub_state_t s_state = HUB_STATE_BOOT;

hub_state_t hub_state_compute(uint32_t f)
{
    static const struct {
        uint32_t flag;
        hub_state_t state;
    } faults[] = {
        { HUB_FLAG_FATAL, HUB_STATE_FATAL },
        { HUB_FLAG_RESET_ERASING, HUB_STATE_RESET_ERASING },
        { HUB_FLAG_RESET_COUNTDOWN, HUB_STATE_RESET_COUNTDOWN },
        { HUB_FLAG_SENSOR_FAULT, HUB_STATE_SENSOR_FAULT },
        { HUB_FLAG_MAGNET_FAULT, HUB_STATE_MAGNET_FAULT },
    };
    static const struct {
        uint32_t flag;
        hub_state_t state;
    } setup[] = {
        { HUB_FLAG_MAGNET_TEST, HUB_STATE_MAGNET_TEST },
        { HUB_FLAG_TRIAL_FAILED, HUB_STATE_TRIAL_FAILED },
        { HUB_FLAG_TRIAL_OK, HUB_STATE_TRIAL_OK },
        { HUB_FLAG_CREDENTIAL_TRIAL, HUB_STATE_CREDENTIAL_TRIAL },
        { HUB_FLAG_WPS_ACTIVE, HUB_STATE_WPS_ACTIVE },
    };
    size_t i;

    for (i = 0u; i < sizeof(faults) / sizeof(faults[0]); i++) {
        if ((f & faults[i].flag) != 0u) {
            return faults[i].state;
        }
    }
    if ((f & HUB_FLAG_BOOTED) == 0u) {
        return HUB_STATE_BOOT;
    }
    for (i = 0u; i < sizeof(setup) / sizeof(setup[0]); i++) {
        if ((f & setup[i].flag) != 0u) {
            return setup[i].state;
        }
    }
    if ((f & HUB_FLAG_AP_ACTIVE) != 0u) {
        return ((f & HUB_FLAG_PORTAL_CLIENT) != 0u) ? HUB_STATE_AP_CLIENT : HUB_STATE_AP_IDLE;
    }
    if ((f & HUB_FLAG_STA_CONNECTED) != 0u) {
        if ((f & HUB_FLAG_DRIVER) == 0u) {
            return HUB_STATE_STA_CONNECTED;
        }
        if ((f & HUB_FLAG_PROFILE_PENDING) != 0u) {
            return HUB_STATE_PROFILE_PENDING;
        }
        return ((f & HUB_FLAG_MOVING) != 0u) ? HUB_STATE_MOVING : HUB_STATE_DRIVER_READY;
    }
    if ((f & HUB_FLAG_HAS_CREDENTIALS) != 0u) {
        return HUB_STATE_STA_CONNECTING;
    }
    return HUB_STATE_AP_IDLE;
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
        "fatal", "reset_countdown", "reset_erasing", "sensor_fault",
        "magnet_fault", "boot", "magnet_test", "trial_failed", "trial_ok",
        "credential_trial", "wps_active", "ap_client", "ap_idle",
        "sta_connecting", "profile_pending", "moving", "driver_ready",
        "sta_connected",
    };
    if ((unsigned)state >= (unsigned)HUB_STATE_COUNT) {
        return "unknown";
    }
    return names[state];
}
