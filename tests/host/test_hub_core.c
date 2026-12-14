/* Host tests for the hub base: profile model, state derivation, event bus. */
#include <stdio.h>
#include <string.h>

#include "hub_event.h"
#include "hub_profile.h"
#include "hub_state.h"

static int failures;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

static int s_calls;
static hub_event_t s_last;
static void on_event(const hub_event_t *ev, void *ctx)
{
    (void)ctx;
    s_calls++;
    s_last = *ev;
}

static void test_profile(void)
{
    hub_settings_t s;
    uint8_t blob[HUB_TREADMILL_BLOB_SIZE];
    hub_treadmill_profile_t out;
    hub_settings_defaults(&s);
    CHECK(hub_treadmill_profile_validate(&s.treadmill) == HUB_PROFILE_OK);
    CHECK(!hub_wifi_credentials_present(&s.wifi));
    s.treadmill.direction = HUB_DIRECTION_REVERSED;
    s.treadmill.sprint_threshold_mm_s = 2500u;
    CHECK(hub_treadmill_profile_encode(&s.treadmill, blob) == HUB_PROFILE_OK);
    CHECK(hub_treadmill_profile_decode(blob, sizeof(blob), &out) == HUB_PROFILE_OK);
    CHECK(memcmp(&out, &s.treadmill, sizeof(out)) == 0 || (out.direction == s.treadmill.direction
          && out.roller_diameter_um == s.treadmill.roller_diameter_um
          && out.full_scale_mm_s == s.treadmill.full_scale_mm_s
          && out.max_injection_permille == s.treadmill.max_injection_permille
          && out.sprint_threshold_mm_s == s.treadmill.sprint_threshold_mm_s));
    blob[0] = 99u;
    CHECK(hub_treadmill_profile_decode(blob, sizeof(blob), &out) == HUB_PROFILE_ERR_SCHEMA);
    s.treadmill.max_injection_permille = 1001u;
    CHECK(hub_treadmill_profile_validate(&s.treadmill) == HUB_PROFILE_ERR_RANGE);

    strcpy(s.wifi.ssid, "home");
    strcpy(s.wifi.password, "short");
    CHECK(hub_wifi_credentials_validate(&s.wifi) == HUB_PROFILE_ERR_RANGE);
    strcpy(s.wifi.password, "longenough");
    CHECK(hub_wifi_credentials_validate(&s.wifi) == HUB_PROFILE_OK);
    s.wifi.password[0] = '\0';
    CHECK(hub_wifi_credentials_validate(&s.wifi) == HUB_PROFILE_OK);
}

static void test_state_and_events(void)
{
    hub_event_reset();
    hub_state_reset();
    CHECK(hub_event_subscribe(HUB_EVT_STATE_CHANGED, on_event, NULL));
    CHECK(hub_state_get() == HUB_STATE_BOOT);
    hub_state_set_flag(HUB_FLAG_BOOTED, true);
    CHECK(hub_state_get() == HUB_STATE_SETUP_AP);
    CHECK(s_calls == 1 && s_last.arg == HUB_STATE_SETUP_AP && s_last.aux == HUB_STATE_BOOT);
    hub_state_set_flag(HUB_FLAG_AP_ACTIVE, true); /* no state change */
    CHECK(s_calls == 1);
    hub_state_set_flag(HUB_FLAG_STA_CONNECTED, true);
    CHECK(hub_state_get() == HUB_STATE_STA_CONNECTED);
    hub_state_set_flag(HUB_FLAG_DRIVER, true);
    hub_state_set_flag(HUB_FLAG_MOVING, true);
    CHECK(hub_state_get() == HUB_STATE_STREAMING);
    hub_state_set_flag(HUB_FLAG_SENSOR_FAULT, true);
    CHECK(hub_state_get() == HUB_STATE_SENSOR_FAULT);
    CHECK(strcmp(hub_state_name(HUB_STATE_SENSOR_FAULT), "sensor_fault") == 0);
    CHECK(hub_state_compute(HUB_FLAG_BOOTED | HUB_FLAG_HAS_CREDENTIALS) == HUB_STATE_STA_CONNECTING);
    CHECK(hub_event_unsubscribe(HUB_EVT_STATE_CHANGED, on_event, NULL));
    hub_state_set_flag(HUB_FLAG_ERROR, true);
    CHECK(s_calls == 5);
    CHECK(!hub_event_subscribe(HUB_EVT_COUNT, on_event, NULL));
}

int main(void)
{
    test_profile();
    test_state_and_events();
    if (failures != 0) {
        printf("%d failure(s)\n", failures);
        return 1;
    }
    printf("hub_core: all tests passed\n");
    return 0;
}
