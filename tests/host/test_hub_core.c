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
    const char *field = NULL;
    hub_settings_defaults(&s);
    CHECK(hub_treadmill_profile_validate(&s.treadmill) == HUB_PROFILE_OK);
    CHECK(!hub_wifi_credentials_present(&s.wifi));
    /* Defaults: 100 deg/s walk = full stick, sprint off, pulse, 110 % with 10 % hysteresis. */
    CHECK(hub_profile_full_scale_mdeg_s(&s.treadmill) == 100000u);
    CHECK(hub_profile_sprint_start_mdeg_s(&s.treadmill) == 110000u);
    CHECK(hub_profile_sprint_hyst_mdeg_s(&s.treadmill) == 10000u);
    CHECK(!s.treadmill.sprint_enabled && s.treadmill.sprint_mode == HUB_SPRINT_PULSE);

    s.treadmill.direction = HUB_DIRECTION_REVERSED;
    s.treadmill.walk_speed_dps = 97u;
    s.treadmill.sprint_enabled = true;
    s.treadmill.sprint_mode = HUB_SPRINT_HOLD;
    s.treadmill.sprint_start_pct = 115u;
    s.treadmill.sprint_hyst_pct = 12u;
    s.treadmill.sprint_pulse_ms = 150u;
    CHECK(hub_treadmill_profile_encode(&s.treadmill, blob) == HUB_PROFILE_OK);
    CHECK(blob[0] == HUB_PROFILE_SCHEMA_VERSION);
    CHECK(hub_treadmill_profile_decode(blob, sizeof(blob), &out) == HUB_PROFILE_OK);
    CHECK(out.direction == s.treadmill.direction && out.roller_diameter_um == s.treadmill.roller_diameter_um &&
          out.walk_speed_dps == 97u &&
          out.max_injection_permille == s.treadmill.max_injection_permille && out.sprint_enabled &&
          out.sprint_mode == HUB_SPRINT_HOLD && out.sprint_start_pct == 115u && out.sprint_hyst_pct == 12u &&
          out.sprint_pulse_ms == 150u);
    CHECK(hub_profile_full_scale_mdeg_s(&out) == 97000u); /* the walk is the full stick */
    blob[22] = 1u;                                         /* reserved */
    CHECK(hub_treadmill_profile_decode(blob, sizeof(blob), &out) == HUB_PROFILE_ERR_SCHEMA);
    blob[22] = 0u;
    blob[10] = 120u;                                       /* reserved (no full scale field) */
    CHECK(hub_treadmill_profile_decode(blob, sizeof(blob), &out) == HUB_PROFILE_ERR_SCHEMA);
    blob[10] = 0u;
    blob[0] = 99u;
    CHECK(hub_treadmill_profile_decode(blob, sizeof(blob), &out) == HUB_PROFILE_ERR_SCHEMA);
    CHECK(hub_treadmill_profile_decode(blob, 21u, &out) == HUB_PROFILE_ERR_SCHEMA);

    /* Bounds and the cross-field rule, each naming its field. */
    out = s.treadmill;
    out.max_injection_permille = 1001u;
    CHECK(hub_treadmill_profile_check(&out, &field) == HUB_PROFILE_ERR_RANGE && strcmp(field, "max_injection_permille") == 0);
    out = s.treadmill;
    out.walk_speed_dps = 5u;
    CHECK(hub_treadmill_profile_check(&out, &field) == HUB_PROFILE_ERR_RANGE && strcmp(field, "walk_speed_dps") == 0);
    /* The sprint starts above the walk (the full stick): 100 % is refused, 101 % accepted. */
    out = s.treadmill;
    out.sprint_start_pct = 100u;
    CHECK(hub_treadmill_profile_check(&out, &field) == HUB_PROFILE_ERR_RANGE && strcmp(field, "sprint_start_pct") == 0);
    out.sprint_start_pct = 101u;
    CHECK(hub_treadmill_profile_check(&out, &field) == HUB_PROFILE_OK);
    out.sprint_hyst_pct = 50u;
    CHECK(hub_treadmill_profile_check(&out, &field) == HUB_PROFILE_OK);
    out.sprint_hyst_pct = 51u;
    CHECK(hub_treadmill_profile_check(&out, &field) == HUB_PROFILE_ERR_RANGE && strcmp(field, "sprint_hyst_pct") == 0);
    out = s.treadmill;
    out.sprint_pulse_ms = 10u;
    CHECK(hub_treadmill_profile_check(&out, &field) == HUB_PROFILE_ERR_RANGE && strcmp(field, "sprint_pulse_ms") == 0);
    CHECK(hub_treadmill_profile_check(&s.treadmill, &field) == HUB_PROFILE_OK && field == NULL);

    strcpy(s.wifi.ssid, "home");
    strcpy(s.wifi.password, "short");
    CHECK(hub_wifi_credentials_validate(&s.wifi) == HUB_PROFILE_ERR_RANGE);
    strcpy(s.wifi.password, "longenough");
    CHECK(hub_wifi_credentials_validate(&s.wifi) == HUB_PROFILE_OK);
    s.wifi.password[0] = '\0';
    CHECK(hub_wifi_credentials_validate(&s.wifi) == HUB_PROFILE_OK);
}

/* A version 1 blob (20 bytes, mm/s) keeps the treadmill fields; game fields restart from
 * the defaults (they never reached a driver). */
static void test_profile_v1_migration(void)
{
    uint8_t v1[HUB_TREADMILL_BLOB_V1_SIZE] = {0};
    hub_treadmill_profile_t out;
    v1[0] = 1u;
    v1[1] = 1u;                       /* reversed */
    v1[2] = 0x84u; v1[3] = 0x03u;     /* 900 permille */
    v1[4] = 0x60u; v1[5] = 0xEAu;     /* 60000 um */
    v1[8] = 0xB8u; v1[9] = 0x0Bu;     /* 3000 mm/s */
    v1[12] = 0xDCu; v1[13] = 0x05u;   /* 1500 mm/s */
    CHECK(hub_treadmill_profile_decode(v1, sizeof(v1), &out) == HUB_PROFILE_OK);
    CHECK(out.direction == HUB_DIRECTION_REVERSED && out.max_injection_permille == 900u &&
          out.roller_diameter_um == 60000u);
    CHECK(out.walk_speed_dps == 100u && out.sprint_start_pct == 110u && !out.sprint_enabled);
    v1[4] = 0u; v1[5] = 0u;           /* diameter 0: refused */
    CHECK(hub_treadmill_profile_decode(v1, sizeof(v1), &out) == HUB_PROFILE_ERR_RANGE);
}

static void test_state_and_events(void)
{
    const uint32_t sta = HUB_FLAG_BOOTED | HUB_FLAG_HAS_CREDENTIALS | HUB_FLAG_STA_CONNECTED;
    hub_event_reset();
    hub_state_reset();
    s_calls = 0;
    CHECK(hub_event_subscribe(HUB_EVT_STATE_CHANGED, on_event, NULL));
    CHECK(hub_state_get() == HUB_STATE_BOOT);
    hub_state_set_flag(HUB_FLAG_BOOTED, true);
    CHECK(hub_state_get() == HUB_STATE_AP_IDLE);
    CHECK(s_calls == 1 && s_last.arg == HUB_STATE_AP_IDLE && s_last.aux == HUB_STATE_BOOT);
    hub_state_set_flag(HUB_FLAG_AP_ACTIVE, true); /* no state change */
    CHECK(s_calls == 1);
    hub_state_set_flag(HUB_FLAG_PORTAL_CLIENT, true);
    CHECK(hub_state_get() == HUB_STATE_AP_CLIENT);
    CHECK(hub_event_unsubscribe(HUB_EVT_STATE_CHANGED, on_event, NULL));
    hub_state_set_flag(HUB_FLAG_FATAL, true);
    CHECK(s_calls == 2);
    CHECK(!hub_event_subscribe(HUB_EVT_COUNT, on_event, NULL));

    CHECK(hub_state_compute(HUB_FLAG_BOOTED | HUB_FLAG_HAS_CREDENTIALS) == HUB_STATE_STA_CONNECTING);
    CHECK(hub_state_compute(sta) == HUB_STATE_STA_CONNECTED);
    CHECK(hub_state_compute(sta | HUB_FLAG_DRIVER) == HUB_STATE_DRIVER_READY);
    CHECK(hub_state_compute(sta | HUB_FLAG_DRIVER | HUB_FLAG_MOVING) == HUB_STATE_MOVING);
    CHECK(hub_state_compute(sta | HUB_FLAG_DRIVER | HUB_FLAG_MOVING | HUB_FLAG_PROFILE_PENDING)
          == HUB_STATE_PROFILE_PENDING);
    CHECK(hub_state_compute(sta | HUB_FLAG_MOVING | HUB_FLAG_MAGNET_FAULT) == HUB_STATE_MAGNET_FAULT);
    CHECK(hub_state_compute(sta | HUB_FLAG_MAGNET_TEST) == HUB_STATE_STA_CONNECTED);
    CHECK(hub_state_compute(HUB_FLAG_BOOTED | HUB_FLAG_AP_ACTIVE | HUB_FLAG_CREDENTIAL_TRIAL)
          == HUB_STATE_CREDENTIAL_TRIAL);
    CHECK(hub_state_compute(HUB_FLAG_BOOTED | HUB_FLAG_TRIAL_FAILED | HUB_FLAG_WPS_ACTIVE)
          == HUB_STATE_TRIAL_FAILED);
    CHECK(hub_state_compute(HUB_FLAG_SENSOR_FAULT | HUB_FLAG_RESET_COUNTDOWN) == HUB_STATE_RESET_COUNTDOWN);
    CHECK(hub_state_compute(HUB_FLAG_SENSOR_FAULT) == HUB_STATE_SENSOR_FAULT);
    CHECK(strcmp(hub_state_name(HUB_STATE_STA_CONNECTED), "sta_connected") == 0);
    CHECK(HUB_STATE_COUNT == 18);
}

int main(void)
{
    test_profile();
    test_profile_v1_migration();
    test_state_and_events();
    if (failures != 0) {
        printf("%d failure(s)\n", failures);
        return 1;
    }
    printf("hub_core: all tests passed\n");
    return 0;
}
