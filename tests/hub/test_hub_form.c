/* Host test for the hub form parser (registered in tests/host/CMakeLists.txt as hub_http_form). */
#include "hub_http_form.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    hub_treadmill_profile_t cur = {HUB_DIRECTION_NORMAL, 50000U, 1500U, 1000U, 0U}, out = cur;
    const char* bad = NULL;
    char big[600];
    char json[256];
    hub_wifi_credentials_t w;
    const char* b1 = "direction=1&full_scale_mm_s=2000";
    assert(hub_form_parse_profile(b1, strlen(b1), &cur, &out, &bad) == HUB_FORM_OK);
    assert(out.direction == HUB_DIRECTION_REVERSED && out.full_scale_mm_s == 2000U && out.roller_diameter_um == 50000U);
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
    assert(hub_form_profile_json(&cur, json, sizeof(json)) > 0 && strstr(json, "password") == NULL);
    assert(hub_form_origin_allowed(NULL, "192.168.4.1") == 1);
    assert(hub_form_origin_allowed("http://192.168.4.1", "192.168.4.1") == 1);
    assert(hub_form_origin_allowed("http://evil.example", "192.168.4.1") == 0);
    puts("hub form: OK");
    return 0;
}
