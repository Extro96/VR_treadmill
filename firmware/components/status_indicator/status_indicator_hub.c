#include "status_indicator_hub.h"

si_state_t si_from_hub_state(hub_state_t s)
{
    switch (s) {
    case HUB_STATE_FATAL: return SI_STATE_FATAL;
    case HUB_STATE_RESET_COUNTDOWN: return SI_STATE_BUTTON_COUNTDOWN;
    case HUB_STATE_RESET_ERASING: return SI_STATE_BUTTON_ERASING;
    case HUB_STATE_SENSOR_FAULT: return SI_STATE_SENSOR_FAULT;
    case HUB_STATE_MAGNET_FAULT: return SI_STATE_MAGNET_FAULT;
    case HUB_STATE_BOOT: return SI_STATE_BOOT;
    case HUB_STATE_MAGNET_TEST: return SI_STATE_MAGNET_TEST;
    case HUB_STATE_TRIAL_FAILED: return SI_STATE_CRED_FAILED;
    case HUB_STATE_TRIAL_OK: return SI_STATE_CRED_OK;
    case HUB_STATE_CREDENTIAL_TRIAL: return SI_STATE_CRED_TRYING;
    case HUB_STATE_WPS_ACTIVE: return SI_STATE_WPS_WINDOW;
    case HUB_STATE_AP_CLIENT: return SI_STATE_SETUP_CLIENT;
    case HUB_STATE_AP_IDLE: return SI_STATE_SETUP_IDLE;
    case HUB_STATE_STA_CONNECTING: return SI_STATE_STA_CONNECTING;
    case HUB_STATE_PROFILE_PENDING: return SI_STATE_DRIVER_PROFILE_PENDING;
    case HUB_STATE_MOVING: return SI_STATE_ROLLER_MOVING;
    case HUB_STATE_DRIVER_READY: return SI_STATE_DRIVER_OK;
    case HUB_STATE_STA_CONNECTED: return SI_STATE_STA_NO_DRIVER;
    default: return SI_STATE_COUNT;
    }
}

/* Chaque drapeau hub_state active l'état LED correspondant ; la table si_
 * choisit le plus prioritaire (défauts 1 à 4 toujours devant). Les états
 * one-shot (TRIAL_OK/FAILED) sont rejoués à chaque front montant. */
void si_apply_hub_flags(si_led_t *led, uint32_t f, uint32_t now)
{
    bool sta = f & HUB_FLAG_STA_CONNECTED, drv = sta && (f & HUB_FLAG_DRIVER);
    bool pending = drv && (f & HUB_FLAG_PROFILE_PENDING);
    bool moving = drv && !pending && (f & HUB_FLAG_MOVING);
    si_led_set(led, SI_STATE_FATAL, f & HUB_FLAG_FATAL, now);
    si_led_set(led, SI_STATE_BUTTON_COUNTDOWN, f & HUB_FLAG_RESET_COUNTDOWN, now);
    si_led_set(led, SI_STATE_BUTTON_ERASING, f & HUB_FLAG_RESET_ERASING, now);
    si_led_set(led, SI_STATE_SENSOR_FAULT, f & HUB_FLAG_SENSOR_FAULT, now);
    si_led_set(led, SI_STATE_MAGNET_FAULT, f & HUB_FLAG_MAGNET_FAULT, now);
    si_led_set(led, SI_STATE_BOOT, !(f & HUB_FLAG_BOOTED), now);
    /* Magnet test progress is shown live in the hub page, not on the LED. */
    if (!(f & HUB_FLAG_TRIAL_FAILED)) si_led_set(led, SI_STATE_CRED_FAILED, false, now);
    else if (!(led->active & (1u << SI_STATE_CRED_FAILED)) && led->since_ms[SI_STATE_CRED_FAILED] == 0)
        si_led_set(led, SI_STATE_CRED_FAILED, true, now ? now : 1);
    if (!(f & HUB_FLAG_TRIAL_OK)) si_led_set(led, SI_STATE_CRED_OK, false, now);
    else if (!(led->active & (1u << SI_STATE_CRED_OK)) && led->since_ms[SI_STATE_CRED_OK] == 0)
        si_led_set(led, SI_STATE_CRED_OK, true, now ? now : 1);
    if (!(f & HUB_FLAG_TRIAL_FAILED)) led->since_ms[SI_STATE_CRED_FAILED] = 0;
    if (!(f & HUB_FLAG_TRIAL_OK)) led->since_ms[SI_STATE_CRED_OK] = 0;
    si_led_set(led, SI_STATE_CRED_TRYING, f & HUB_FLAG_CREDENTIAL_TRIAL, now);
    si_led_set(led, SI_STATE_WPS_WINDOW, f & HUB_FLAG_WPS_ACTIVE, now);
    si_led_set(led, SI_STATE_SETUP_CLIENT, (f & HUB_FLAG_AP_ACTIVE) && (f & HUB_FLAG_PORTAL_CLIENT), now);
    si_led_set(led, SI_STATE_SETUP_IDLE, (f & HUB_FLAG_AP_ACTIVE) && !(f & HUB_FLAG_PORTAL_CLIENT), now);
    si_led_set(led, SI_STATE_STA_CONNECTING, (f & HUB_FLAG_HAS_CREDENTIALS) && !sta && !(f & HUB_FLAG_AP_ACTIVE), now);
    si_led_set(led, SI_STATE_STA_NO_DRIVER, sta && !drv, now);
    si_led_set(led, SI_STATE_DRIVER_PROFILE_PENDING, pending, now);
    si_led_set(led, SI_STATE_ROLLER_MOVING, moving, now);
    si_led_set(led, SI_STATE_DRIVER_OK, drv && !pending && !moving, now);
}
