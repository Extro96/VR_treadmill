/* Host test for the hub form parser (registered in tests/host/CMakeLists.txt as hub_http_form). */
#include "hub_http_form.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    hub_settings_t defaults;
    hub_treadmill_profile_t cur, out;
    const char* bad = NULL;
    char big[600];
    char json[512];
    hub_wifi_credentials_t w;
    const char* b1 = "direction=1&walk_speed_dps=97";
    hub_settings_defaults(&defaults);
    cur = defaults.treadmill;
    out = cur;
    assert(hub_form_parse_profile(b1, strlen(b1), &cur, &out, &bad) == HUB_FORM_OK);
    assert(out.direction == HUB_DIRECTION_REVERSED && out.walk_speed_dps == 97U &&
           out.roller_diameter_um == cur.roller_diameter_um);
    /* Sprint fields of the Jeu tab. */
    b1 = "sprint_enabled=1&sprint_mode=1&sprint_start_pct=112&sprint_hyst_pct=11&sprint_pulse_ms=120";
    assert(hub_form_parse_profile(b1, strlen(b1), &cur, &out, &bad) == HUB_FORM_OK);
    assert(out.sprint_enabled && out.sprint_mode == HUB_SPRINT_HOLD && out.sprint_start_pct == 112U &&
           out.sprint_hyst_pct == 11U && out.sprint_pulse_ms == 120U);
    /* The sprint starts above the walk (full stick): 100 % is refused, field named, nothing written. */
    out = cur;
    b1 = "sprint_start_pct=100";
    assert(hub_form_parse_profile(b1, strlen(b1), &cur, &out, &bad) == HUB_FORM_OUT_OF_RANGE);
    assert(strcmp(bad, "sprint_start_pct") == 0 && out.sprint_start_pct == cur.sprint_start_pct);
    b1 = "sprint_start_pct=101&sprint_hyst_pct=50";
    assert(hub_form_parse_profile(b1, strlen(b1), &cur, &out, &bad) == HUB_FORM_OK);
    b1 = "full_scale_pct=120"; /* removed: the walk is the full stick */
    assert(hub_form_parse_profile(b1, strlen(b1), &cur, &out, &bad) == HUB_FORM_UNKNOWN_FIELD);
    b1 = "sprint_mode=2";
    assert(hub_form_parse_profile(b1, strlen(b1), &cur, &out, &bad) == HUB_FORM_OUT_OF_RANGE && strcmp(bad, "sprint_mode") == 0);
    b1 = "full_scale_mm_s=2000"; /* schema 1 field: unknown now */
    assert(hub_form_parse_profile(b1, strlen(b1), &cur, &out, &bad) == HUB_FORM_UNKNOWN_FIELD);
    /* Invalid second field: nothing changes, field named. */
    out = cur;
    b1 = "direction=1&max_injection_permille=2000";
    assert(hub_form_parse_profile(b1, strlen(b1), &cur, &out, &bad) == HUB_FORM_OUT_OF_RANGE);
    assert(strcmp(bad, "max_injection_permille") == 0 && out.direction == HUB_DIRECTION_NORMAL);
    b1 = "direction=2";
    assert(hub_form_parse_profile(b1, strlen(b1), &cur, &out, &bad) == HUB_FORM_OUT_OF_RANGE);
    b1 = "foo=1";
    assert(hub_form_parse_profile(b1, strlen(b1), &cur, &out, &bad) == HUB_FORM_UNKNOWN_FIELD);
    b1 = "direction=%zz";
    assert(hub_form_parse_profile(b1, strlen(b1), &cur, &out, &bad) == HUB_FORM_MALFORMED);
    memset(big, 'a', sizeof(big));
    assert(hub_form_parse_profile(big, sizeof(big), &cur, &out, &bad) == HUB_FORM_TOO_LARGE);
    b1 = "ssid=Mon+r%C3%A9seau&password=secret123";
    assert(hub_form_parse_wifi(b1, strlen(b1), &w, &bad) == HUB_FORM_OK);
    assert(strcmp(w.ssid, "Mon r\xc3\xa9seau") == 0 && strcmp(w.password, "secret123") == 0);
    b1 = "ssid=x&password=short";
    assert(hub_form_parse_wifi(b1, strlen(b1), &w, &bad) == HUB_FORM_OUT_OF_RANGE && strcmp(bad, "password") == 0);
    /* Worst-case widths still fit the hub's 512-byte JSON buffer. */
    cur.roller_diameter_um = 200000U;
    cur.walk_speed_dps = 1000U;
    cur.sprint_start_pct = 200U;
    cur.sprint_hyst_pct = 50U;
    cur.sprint_pulse_ms = 1000U;
    assert(hub_form_profile_json(&cur, json, sizeof(json)) > 0 && strstr(json, "password") == NULL);
    assert(strstr(json, "\"schema\":\"profile/2\"") != NULL && strstr(json, "\"full_scale_mdeg_s\":1000000") != NULL);
    assert(strstr(json, "\"sprint_release_mdeg_s\":1500000") != NULL);
    assert(hub_form_origin_allowed(NULL, "192.168.4.1") == 1);
    assert(hub_form_origin_allowed("http://192.168.4.1", "192.168.4.1") == 1);
    assert(hub_form_origin_allowed("http://evil.example", "192.168.4.1") == 0);
    puts("hub form: OK");
    return 0;
}
