#include "status_indicator.h"
#include <stddef.h>

#define RED {255, 0, 0}
#define VIOLET {160, 0, 255}
#define ORANGE {255, 80, 0}
#define WHITE {255, 255, 255}
#define BLUE {0, 0, 255}
#define CYAN {0, 200, 255}
#define YELLOW {255, 180, 0}
#define GREEN {0, 255, 0}

static const si_pattern_t k_patterns[SI_STATE_COUNT] = {
    [SI_STATE_FATAL] = {1, RED, SI_RHYTHM_SOLID, 0, 0, false, 100, "fatal"},
    [SI_STATE_BUTTON_COUNTDOWN] = {2, VIOLET, SI_RHYTHM_ACCEL_BLINK, 1000, 0, false, 100, "button_countdown"},
    [SI_STATE_BUTTON_ERASING] = {2, VIOLET, SI_RHYTHM_SOLID, 0, 0, false, 100, "button_erasing"},
    [SI_STATE_SENSOR_FAULT] = {3, RED, SI_RHYTHM_BURSTS, 2000, 2, false, 100, "sensor_fault"},
    [SI_STATE_MAGNET_FAULT] = {4, ORANGE, SI_RHYTHM_BURSTS, 2000, 2, false, 100, "magnet_fault"},
    [SI_STATE_BOOT] = {5, WHITE, SI_RHYTHM_SOLID, 0, 0, false, 100, "boot"},
    [SI_STATE_SETUP_IDLE] = {6, BLUE, SI_RHYTHM_BREATHE, 3000, 0, false, 100, "setup_idle"},
    [SI_STATE_SETUP_CLIENT] = {6, BLUE, SI_RHYTHM_BREATHE, 1000, 0, false, 100, "setup_client"},
    [SI_STATE_WPS_WINDOW] = {6, CYAN, SI_RHYTHM_BLINK, 500, 0, false, 100, "wps_window"},
    [SI_STATE_CRED_TRYING] = {6, YELLOW, SI_RHYTHM_BLINK, 500, 0, false, 100, "cred_trying"},
    [SI_STATE_CRED_OK] = {6, GREEN, SI_RHYTHM_BURSTS, 900, 3, true, 100, "cred_ok"},
    [SI_STATE_CRED_FAILED] = {6, RED, SI_RHYTHM_BURSTS, 900, 3, true, 100, "cred_failed"},
    [SI_STATE_STA_CONNECTING] = {7, YELLOW, SI_RHYTHM_BLINK, 1000, 0, false, 100, "sta_connecting"},
    [SI_STATE_STA_NO_DRIVER] = {7, GREEN, SI_RHYTHM_SOLID, 0, 0, false, 30, "sta_no_driver"},
    [SI_STATE_DRIVER_OK] = {7, GREEN, SI_RHYTHM_SOLID, 0, 0, false, 100, "driver_ok"},
    [SI_STATE_DRIVER_PROFILE_PENDING] = {7, GREEN, SI_RHYTHM_SOLID_WITH_FLASH, 2000, 0, false, 100, "driver_profile_pending"},
    [SI_STATE_ROLLER_MOVING] = {7, GREEN, SI_RHYTHM_BREATHE, 1500, 0, false, 100, "roller_moving"},
    [SI_STATE_MAGNET_TEST] = {8, GREEN, SI_RHYTHM_SOLID, 0, 0, false, 100, "magnet_test"},
};

const si_pattern_t *si_pattern(si_state_t s)
{
    return (unsigned)s < SI_STATE_COUNT ? &k_patterns[s] : NULL;
}

void si_led_init(si_led_t *led)
{
    *led = (si_led_t){0};
    led->brightness_pct = 25;
    led->roller_period_ms = 1500;
}

void si_led_set(si_led_t *led, si_state_t s, bool on, uint32_t now_ms)
{
    if ((unsigned)s >= SI_STATE_COUNT) return;
    uint32_t bit = 1u << s;
    if (on && !(led->active & bit)) led->since_ms[s] = now_ms;
    led->active = on ? (led->active | bit) : (led->active & ~bit);
}

si_state_t si_led_current(const si_led_t *led)
{
    si_state_t best = SI_STATE_COUNT;
    for (unsigned s = 0; s < SI_STATE_COUNT; ++s) {
        if ((led->active & (1u << s)) &&
            (best == SI_STATE_COUNT || k_patterns[s].priority < k_patterns[best].priority ||
             (k_patterns[s].priority == k_patterns[best].priority && led->since_ms[s] > led->since_ms[best])))
            best = (si_state_t)s;
    }
    return best;
}

static si_rgb_t scale(si_rgb_t c, uint32_t pct)
{
    return (si_rgb_t){(uint8_t)(c.r * pct / 100u), (uint8_t)(c.g * pct / 100u), (uint8_t)(c.b * pct / 100u)};
}

/* Intensité 0-100 % du motif à l'instant t (ms depuis l'activation). */
static uint32_t level(const si_pattern_t *p, uint32_t t, uint32_t period, bool *flash)
{
    *flash = false;
    switch (p->rhythm) {
    case SI_RHYTHM_SOLID: return p->level_pct;
    case SI_RHYTHM_BLINK: return (t % period) < period / 2 ? 100 : 0;
    case SI_RHYTHM_BREATHE: {
        uint32_t ph = t % period, half = period / 2;
        return ph < half ? ph * 100 / half : (period - ph) * 100 / half;
    }
    case SI_RHYTHM_BURSTS: {
        uint32_t ph = t % period;
        uint32_t slot = 150; /* 150 ms allumé, 150 ms éteint */
        return (ph < 2 * slot * p->bursts && (ph / slot) % 2 == 0) ? 100 : 0;
    }
    case SI_RHYTHM_SOLID_WITH_FLASH:
        *flash = (t % period) < 150;
        return 100;
    default: return 0;
    }
}

si_rgb_t si_led_render(si_led_t *led, uint32_t now_ms)
{
    for (;;) {
        si_state_t s = si_led_current(led);
        if (s == SI_STATE_COUNT) return (si_rgb_t){0, 0, 0};
        const si_pattern_t *p = &k_patterns[s];
        uint32_t t = now_ms - led->since_ms[s];
        if (p->one_shot && t >= p->period_ms) { /* retour à l'état précédent */
            si_led_set(led, s, false, now_ms);
            continue;
        }
        uint32_t period = p->period_ms;
        si_rgb_t color = p->color;
        if (s == SI_STATE_BUTTON_COUNTDOWN) {
            /* 1 Hz à 3 s de maintien -> 5 Hz à 10 s */
            uint32_t e = led->countdown_elapsed_ms > 7000 ? 7000 : led->countdown_elapsed_ms;
            uint32_t mhz = 1000 + e * 4000 / 7000;
            period = 1000000u / mhz;
        } else if (s == SI_STATE_ROLLER_MOVING) {
            period = led->roller_period_ms ? led->roller_period_ms : 1500;
        } else if (s == SI_STATE_MAGNET_TEST) {
            color = led->magnet_verdict;
        }
        bool flash;
        uint32_t lvl = level(p, t, period ? period : 1, &flash);
        if (flash) color = (si_rgb_t)ORANGE;
        uint32_t bright = led->brightness_pct;
        if (p->priority <= 4 && bright < 10) bright = 10; /* défaut toujours visible */
        if (bright > 100) bright = 100;
        return scale(color, lvl * bright / 100u);
    }
}

void si_button_init(si_button_t *b) { *b = (si_button_t){0}; }

uint32_t si_button_held_ms(const si_button_t *b, uint32_t now_ms)
{
    return b->stable ? now_ms - b->press_start_ms : 0;
}

si_btn_event_t si_button_sample(si_button_t *b, bool pressed, uint32_t now_ms)
{
    if (pressed != b->raw_last) { b->raw_last = pressed; b->raw_since_ms = now_ms; }
    if (pressed != b->stable && now_ms - b->raw_since_ms >= SI_BTN_DEBOUNCE_MS) {
        b->stable = pressed;
        if (pressed) {
            b->press_start_ms = b->raw_since_ms;
            b->countdown = b->fired_long = false;
            return SI_BTN_NONE;
        }
        uint32_t held = b->raw_since_ms - b->press_start_ms;
        bool was_countdown = b->countdown;
        b->countdown = false;
        if (b->fired_long) return SI_BTN_NONE;
        if (was_countdown) return SI_BTN_COUNTDOWN_CANCEL;
        if (held >= SI_BTN_SHORT_MIN_MS && held <= SI_BTN_SHORT_MAX_MS) return SI_BTN_SHORT_PRESS;
        return SI_BTN_NONE;
    }
    if (b->stable && !b->fired_long) {
        uint32_t held = now_ms - b->press_start_ms;
        if (held >= SI_BTN_LONG_MS) { b->fired_long = true; b->countdown = false; return SI_BTN_LONG_HOLD; }
        if (held > SI_BTN_SHORT_MAX_MS && !b->countdown) { b->countdown = true; return SI_BTN_COUNTDOWN_START; }
    }
    return SI_BTN_NONE;
}
