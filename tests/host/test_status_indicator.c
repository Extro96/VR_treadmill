/* Tests hôte de la logique LED d'état et bouton (hub §8). */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "status_indicator.h"
int test_hub_mapping(void);

static int eq(si_rgb_t a, si_rgb_t b) { return a.r == b.r && a.g == b.g && a.b == b.b; }
static int dark(si_rgb_t c) { return c.r == 0 && c.g == 0 && c.b == 0; }

static void test_table_complete(void)
{
    for (unsigned s = 0; s < SI_STATE_COUNT; ++s) {
        const si_pattern_t *p = si_pattern((si_state_t)s);
        assert(p && p->name && p->priority >= 1 && p->priority <= 8);
    }
    assert(SI_STATE_COUNT == 18);
    assert(si_pattern(SI_STATE_COUNT) == NULL);
}

static void test_priority_fault_masks_motion(void)
{
    si_led_t led; si_led_init(&led);
    assert(si_led_current(&led) == SI_STATE_COUNT);
    si_led_set(&led, SI_STATE_ROLLER_MOVING, true, 0);
    si_led_set(&led, SI_STATE_SENSOR_FAULT, true, 10);
    assert(si_led_current(&led) == SI_STATE_SENSOR_FAULT);
    si_led_set(&led, SI_STATE_FATAL, true, 20);
    assert(si_led_current(&led) == SI_STATE_FATAL);
    si_led_set(&led, SI_STATE_FATAL, false, 30);
    si_led_set(&led, SI_STATE_SENSOR_FAULT, false, 30);
    assert(si_led_current(&led) == SI_STATE_ROLLER_MOVING);
}

static void test_fault_visible_at_zero_brightness(void)
{
    si_led_t led; si_led_init(&led);
    led.brightness_pct = 0;
    si_led_set(&led, SI_STATE_DRIVER_OK, true, 0);
    assert(dark(si_led_render(&led, 5)));
    si_led_set(&led, SI_STATE_FATAL, true, 0);
    si_rgb_t c = si_led_render(&led, 5);
    assert(c.r > 0 && c.g == 0 && c.b == 0);
}

static void test_blink_and_bursts(void)
{
    si_led_t led; si_led_init(&led); led.brightness_pct = 100;
    si_led_set(&led, SI_STATE_WPS_WINDOW, true, 1000);
    assert(!dark(si_led_render(&led, 1100)));
    assert(dark(si_led_render(&led, 1300)));
    assert(!dark(si_led_render(&led, 1550)));
    si_led_set(&led, SI_STATE_WPS_WINDOW, false, 0);
    si_led_set(&led, SI_STATE_SENSOR_FAULT, true, 0);
    assert(!dark(si_led_render(&led, 50)));   /* éclat 1 */
    assert(dark(si_led_render(&led, 200)));
    assert(!dark(si_led_render(&led, 350)));  /* éclat 2 */
    assert(dark(si_led_render(&led, 500)));
    assert(dark(si_led_render(&led, 1900)));
    assert(!dark(si_led_render(&led, 2050)));
}

static void test_one_shot_returns_to_previous(void)
{
    si_led_t led; si_led_init(&led); led.brightness_pct = 100;
    si_led_set(&led, SI_STATE_SETUP_IDLE, true, 0);
    si_led_set(&led, SI_STATE_CRED_FAILED, true, 100);
    assert(si_led_current(&led) == SI_STATE_CRED_FAILED);
    si_rgb_t c = si_led_render(&led, 150);
    assert(c.r == 255 && c.g == 0);
    (void)si_led_render(&led, 100 + 900);
    assert(si_led_current(&led) == SI_STATE_SETUP_IDLE);
}

static void test_profile_pending_flash(void)
{
    si_led_t led; si_led_init(&led); led.brightness_pct = 100;
    si_led_set(&led, SI_STATE_DRIVER_PROFILE_PENDING, true, 0);
    assert(eq(si_led_render(&led, 50), (si_rgb_t){255, 80, 0}));
    assert(eq(si_led_render(&led, 500), (si_rgb_t){0, 255, 0}));
}

static si_btn_event_t run(si_button_t *b, bool pressed, uint32_t *t, uint32_t dur, si_btn_event_t want)
{
    si_btn_event_t seen = SI_BTN_NONE;
    for (uint32_t end = *t + dur; *t < end; *t += 10) {
        si_btn_event_t e = si_button_sample(b, pressed, *t);
        if (e != SI_BTN_NONE) { assert(seen == SI_BTN_NONE || e == want); seen = e; }
    }
    return seen;
}

static void test_button(void)
{
    si_button_t b; uint32_t t = 0;
    si_button_init(&b);
    /* rebond < 50 ms ignoré */
    run(&b, true, &t, 30, SI_BTN_NONE); run(&b, false, &t, 100, SI_BTN_NONE);
    assert(!b.stable);
    /* appui court 2 s -> WPS */
    run(&b, true, &t, 2000, SI_BTN_NONE);
    assert(run(&b, false, &t, 100, SI_BTN_SHORT_PRESS) == SI_BTN_SHORT_PRESS);
    /* appui < 1 s ignoré */
    run(&b, true, &t, 500, SI_BTN_NONE);
    assert(run(&b, false, &t, 100, SI_BTN_NONE) == SI_BTN_NONE);
    /* 5 s puis relâche -> compte à rebours annulé, pas de WPS */
    assert(run(&b, true, &t, 5000, SI_BTN_COUNTDOWN_START) == SI_BTN_COUNTDOWN_START);
    assert(run(&b, false, &t, 100, SI_BTN_COUNTDOWN_CANCEL) == SI_BTN_COUNTDOWN_CANCEL);
    /* 10 s -> effacement, une seule fois */
    run(&b, true, &t, 9000, SI_BTN_COUNTDOWN_START);
    assert(run(&b, true, &t, 2000, SI_BTN_LONG_HOLD) == SI_BTN_LONG_HOLD);
    assert(run(&b, true, &t, 3000, SI_BTN_NONE) == SI_BTN_NONE);
    assert(run(&b, false, &t, 100, SI_BTN_NONE) == SI_BTN_NONE);
}

int main(void)
{
    test_table_complete();
    test_priority_fault_masks_motion();
    test_fault_visible_at_zero_brightness();
    test_blink_and_bursts();
    test_one_shot_returns_to_previous();
    test_profile_pending_flash();
    test_button();
    test_hub_mapping();
    puts("status_indicator: OK");
    return 0;
}

/* Correspondance hub_state -> LED : un état LED par état hub, et défaut prioritaire. */
#include "status_indicator_hub.h"
int test_hub_mapping(void);
int test_hub_mapping(void)
{
    uint32_t seen = 0;
    for (unsigned s = 0; s < HUB_STATE_COUNT; ++s) {
        si_state_t m = si_from_hub_state((hub_state_t)s);
        assert(m < SI_STATE_COUNT && !(seen & (1u << m)));
        seen |= 1u << m;
    }
    si_led_t led; si_led_init(&led);
    si_apply_hub_flags(&led, HUB_FLAG_BOOTED | HUB_FLAG_STA_CONNECTED | HUB_FLAG_DRIVER | HUB_FLAG_MOVING, 10);
    assert(si_led_current(&led) == SI_STATE_ROLLER_MOVING);
    si_apply_hub_flags(&led, HUB_FLAG_BOOTED | HUB_FLAG_STA_CONNECTED | HUB_FLAG_DRIVER | HUB_FLAG_MOVING | HUB_FLAG_MAGNET_FAULT, 20);
    assert(si_led_current(&led) == SI_STATE_MAGNET_FAULT);
    si_apply_hub_flags(&led, HUB_FLAG_BOOTED | HUB_FLAG_AP_ACTIVE | HUB_FLAG_PORTAL_CLIENT, 30);
    assert(si_led_current(&led) == SI_STATE_SETUP_CLIENT);
    return 0;
}
