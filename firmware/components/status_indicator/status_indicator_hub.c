#include "status_indicator_hub.h"

si_state_t si_from_hub_state(hub_state_t s)
{
    switch (s) {
    case HUB_STATE_BOOT: return SI_STATE_BOOT;
    case HUB_STATE_SETUP_AP: return SI_STATE_SETUP_IDLE;
    case HUB_STATE_WPS_ACTIVE: return SI_STATE_WPS_WINDOW;
    case HUB_STATE_STA_CONNECTING: return SI_STATE_STA_CONNECTING;
    case HUB_STATE_STA_CONNECTED: return SI_STATE_STA_NO_DRIVER;
    case HUB_STATE_DRIVER_CONNECTED: return SI_STATE_DRIVER_OK;
    case HUB_STATE_STREAMING: return SI_STATE_ROLLER_MOVING;
    case HUB_STATE_MAGNET_TEST: return SI_STATE_MAGNET_TEST;
    case HUB_STATE_FACTORY_RESET_ARMED: return SI_STATE_BUTTON_COUNTDOWN;
    case HUB_STATE_SENSOR_FAULT: return SI_STATE_SENSOR_FAULT;
    case HUB_STATE_ERROR: return SI_STATE_FATAL;
    default: return SI_STATE_COUNT;
    }
}

void si_apply_hub_flags(si_led_t *led, uint32_t f, uint32_t now)
{
    bool sta = f & HUB_FLAG_STA_CONNECTED, drv = f & HUB_FLAG_DRIVER;
    si_led_set(led, SI_STATE_FATAL, f & HUB_FLAG_ERROR, now);
    si_led_set(led, SI_STATE_BUTTON_COUNTDOWN, f & HUB_FLAG_RESET_ARMED, now);
    si_led_set(led, SI_STATE_SENSOR_FAULT, f & HUB_FLAG_SENSOR_FAULT, now);
    si_led_set(led, SI_STATE_BOOT, !(f & HUB_FLAG_BOOTED), now);
    si_led_set(led, SI_STATE_SETUP_IDLE, (f & HUB_FLAG_AP_ACTIVE) && !sta, now);
    si_led_set(led, SI_STATE_WPS_WINDOW, f & HUB_FLAG_WPS_ACTIVE, now);
    si_led_set(led, SI_STATE_STA_CONNECTING, (f & HUB_FLAG_HAS_CREDENTIALS) && !sta && !(f & HUB_FLAG_AP_ACTIVE), now);
    si_led_set(led, SI_STATE_STA_NO_DRIVER, sta && !drv, now);
    si_led_set(led, SI_STATE_DRIVER_OK, sta && drv && !(f & HUB_FLAG_MOVING), now);
    si_led_set(led, SI_STATE_ROLLER_MOVING, sta && drv && (f & HUB_FLAG_MOVING), now);
    si_led_set(led, SI_STATE_MAGNET_TEST, f & HUB_FLAG_MAGNET_TEST, now);
}
