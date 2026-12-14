/**
 * \file hub_http_form.c
 * \brief Bounded urlencoded parsing and validation for the configuration hub.
 */
#include "hub_http_form.h"

#include <stdio.h>
#include <string.h>

#define FIELD_MAX 65U

static int32_t prv_hex(char c)
{
    int32_t v = -1;
    if ((c >= '0') && (c <= '9')) { v = c - '0'; }
    else if ((c >= 'a') && (c <= 'f')) { v = c - 'a' + 10; }
    else if ((c >= 'A') && (c <= 'F')) { v = c - 'A' + 10; }
    return v;
}

/* Decodes [p, end) into out (capacity cap incl. NUL). Returns length or -1. */
static int32_t prv_decode(const char* p, const char* end, char* out, size_t cap)
{
    size_t n = 0U;
    int32_t ret = 0;
    while ((p < end) && (ret == 0))
    {
        char c = *p;
        if (c == '+') { c = ' '; p++; }
        else if (c == '%')
        {
            if (((end - p) < 3) || (prv_hex(p[1]) < 0) || (prv_hex(p[2]) < 0)) { ret = -1; }
            else { c = (char)((prv_hex(p[1]) << 4) | prv_hex(p[2])); p += 3; }
        }
        else { p++; }
        if (ret == 0)
        {
            if ((n + 1U >= cap) || (c == '\0')) { ret = -1; }
            else { out[n++] = c; }
        }
    }
    if (ret == 0) { out[n] = '\0'; ret = (int32_t)n; }
    return ret;
}

static int32_t prv_int(const char* s, int32_t lo, int32_t hi, int32_t* out)
{
    int32_t v = 0, sign = 1, ok = 1;
    if (*s == '-') { sign = -1; s++; }
    if (*s == '\0') { ok = 0; }
    while ((*s != '\0') && (ok == 1))
    {
        if ((*s < '0') || (*s > '9') || (v > 100000)) { ok = 0; }
        else { v = (v * 10) + (*s - '0'); s++; }
    }
    v *= sign;
    if ((ok == 1) && (v >= lo) && (v <= hi)) { *out = v; } else { ok = 0; }
    return ok;
}

typedef hub_form_status_t (*prv_field_cb)(const char* key, const char* value, void* ctx, const char** bad);

static hub_form_status_t prv_walk(const char* body, size_t length, prv_field_cb cb, void* ctx, const char** bad)
{
    hub_form_status_t st = HUB_FORM_OK;
    const char* p = body;
    const char* end = body + length;
    char key[FIELD_MAX];
    char value[FIELD_MAX];
    *bad = NULL;
    if (length > HUB_FORM_MAX_BODY) { st = HUB_FORM_TOO_LARGE; }
    while ((st == HUB_FORM_OK) && (p < end))
    {
        const char* amp = memchr(p, '&', (size_t)(end - p));
        const char* stop = (amp != NULL) ? amp : end;
        const char* eq = memchr(p, '=', (size_t)(stop - p));
        if ((eq == NULL) || (prv_decode(p, eq, key, sizeof(key)) <= 0) ||
            (prv_decode(eq + 1, stop, value, sizeof(value)) < 0))
        {
            st = HUB_FORM_MALFORMED;
        }
        else { st = cb(key, value, ctx, bad); }
        p = (amp != NULL) ? amp + 1 : end;
    }
    return st;
}

typedef struct
{
    const char* name;
    int32_t lo;
    int32_t hi;
} prv_bound_t;

/* Order matches the switch in prv_profile_field. Bounds from hub_profile.h; the cross-field
 * rule (hysteresis below the start) is checked on the whole profile afterwards. */
static const prv_bound_t prv_bounds[] = {
    {"direction", 0, 1},
    {"roller_diameter_um", (int32_t)HUB_DIAMETER_MIN_UM, (int32_t)HUB_DIAMETER_MAX_UM},
    {"walk_speed_dps", (int32_t)HUB_WALK_MIN_DPS, (int32_t)HUB_WALK_MAX_DPS},
    {"full_scale_pct", (int32_t)HUB_FULL_SCALE_MIN_PCT, (int32_t)HUB_FULL_SCALE_MAX_PCT},
    {"max_injection_permille", 0, 1000},
    {"sprint_enabled", 0, 1},
    {"sprint_mode", 0, 1},
    {"sprint_start_pct", (int32_t)HUB_SPRINT_START_MIN_PCT, (int32_t)HUB_SPRINT_START_MAX_PCT},
    {"sprint_hyst_pct", (int32_t)HUB_SPRINT_HYST_MIN_PCT, (int32_t)HUB_SPRINT_HYST_MAX_PCT},
    {"sprint_pulse_ms", (int32_t)HUB_SPRINT_PULSE_MIN_MS, (int32_t)HUB_SPRINT_PULSE_MAX_MS},
};

static hub_form_status_t prv_profile_field(const char* key, const char* value, void* ctx, const char** bad)
{
    hub_treadmill_profile_t* pr = (hub_treadmill_profile_t*)ctx;
    hub_form_status_t st = HUB_FORM_UNKNOWN_FIELD;
    size_t i;
    int32_t v = 0;
    *bad = "field";
    for (i = 0U; (i < (sizeof(prv_bounds) / sizeof(prv_bounds[0]))) && (st == HUB_FORM_UNKNOWN_FIELD); i++)
    {
        if (strcmp(key, prv_bounds[i].name) == 0)
        {
            *bad = prv_bounds[i].name;
            st = HUB_FORM_OUT_OF_RANGE;
            if (prv_int(value, prv_bounds[i].lo, prv_bounds[i].hi, &v) == 1)
            {
                st = HUB_FORM_OK;
                *bad = NULL;
                switch (i)
                {
                    case 0U: pr->direction = (v == 1) ? HUB_DIRECTION_REVERSED : HUB_DIRECTION_NORMAL; break;
                    case 1U: pr->roller_diameter_um = (uint32_t)v; break;
                    case 2U: pr->walk_speed_dps = (uint16_t)v; break;
                    case 3U: pr->full_scale_pct = (uint16_t)v; break;
                    case 4U: pr->max_injection_permille = (uint16_t)v; break;
                    case 5U: pr->sprint_enabled = (v == 1); break;
                    case 6U: pr->sprint_mode = (v == 1) ? HUB_SPRINT_HOLD : HUB_SPRINT_PULSE; break;
                    case 7U: pr->sprint_start_pct = (uint16_t)v; break;
                    case 8U: pr->sprint_hyst_pct = (uint16_t)v; break;
                    default: pr->sprint_pulse_ms = (uint16_t)v; break;
                }
            }
        }
    }
    return st;
}

hub_form_status_t hub_form_parse_profile(const char* body, size_t length, const hub_treadmill_profile_t* current,
                                         hub_treadmill_profile_t* out, const char** bad_field)
{
    hub_treadmill_profile_t work = *current;
    hub_form_status_t st = prv_walk(body, length, prv_profile_field, &work, bad_field);
    if ((st == HUB_FORM_OK) && (hub_treadmill_profile_check(&work, bad_field) != HUB_PROFILE_OK))
    {
        st = HUB_FORM_OUT_OF_RANGE;
    }
    if (st == HUB_FORM_OK) { *out = work; }
    return st;
}

static hub_form_status_t prv_wifi_field(const char* key, const char* value, void* ctx, const char** bad)
{
    hub_wifi_credentials_t* c = (hub_wifi_credentials_t*)ctx;
    hub_form_status_t st = HUB_FORM_OK;
    size_t n = strlen(value);
    if (strcmp(key, "ssid") == 0)
    {
        if ((n == 0U) || (n > HUB_WIFI_SSID_MAX)) { st = HUB_FORM_OUT_OF_RANGE; *bad = "ssid"; }
        else { memcpy(c->ssid, value, n + 1U); }
    }
    else if (strcmp(key, "password") == 0)
    {
        /* WPA2: empty (open network) or 8..63 printable, or 64 hex. */
        if ((n != 0U) && ((n < 8U) || (n > HUB_WIFI_PASS_MAX))) { st = HUB_FORM_OUT_OF_RANGE; *bad = "password"; }
        else { memcpy(c->password, value, n + 1U); }
    }
    else { st = HUB_FORM_UNKNOWN_FIELD; *bad = "field"; }
    return st;
}

hub_form_status_t hub_form_parse_wifi(const char* body, size_t length, hub_wifi_credentials_t* out,
                                      const char** bad_field)
{
    hub_wifi_credentials_t work;
    hub_form_status_t st;
    memset(&work, 0, sizeof(work));
    st = prv_walk(body, length, prv_wifi_field, &work, bad_field);
    if ((st == HUB_FORM_OK) && (work.ssid[0] == '\0')) { st = HUB_FORM_OUT_OF_RANGE; *bad_field = "ssid"; }
    if (st == HUB_FORM_OK) { *out = work; }
    memset(&work, 0, sizeof(work)); /* do not leave the password on the stack */
    return st;
}

int32_t hub_form_profile_json(const hub_treadmill_profile_t* p, char* out, size_t capacity)
{
    int n = snprintf(out, capacity,
                     "{\"schema\":\"profile/2\",\"direction\":%d,\"roller_diameter_um\":%lu,"
                     "\"walk_speed_dps\":%u,\"full_scale_pct\":%u,\"max_injection_permille\":%u,"
                     "\"sprint_enabled\":%d,\"sprint_mode\":%d,\"sprint_start_pct\":%u,\"sprint_hyst_pct\":%u,"
                     "\"sprint_pulse_ms\":%u,\"full_scale_mdeg_s\":%lu,\"sprint_start_mdeg_s\":%lu,"
                     "\"sprint_release_mdeg_s\":%lu}",
                     (int)p->direction, (unsigned long)p->roller_diameter_um, (unsigned)p->walk_speed_dps,
                     (unsigned)p->full_scale_pct, (unsigned)p->max_injection_permille, p->sprint_enabled ? 1 : 0,
                     (int)p->sprint_mode, (unsigned)p->sprint_start_pct, (unsigned)p->sprint_hyst_pct,
                     (unsigned)p->sprint_pulse_ms, (unsigned long)hub_profile_full_scale_mdeg_s(p),
                     (unsigned long)hub_profile_sprint_start_mdeg_s(p),
                     (unsigned long)(hub_profile_sprint_start_mdeg_s(p) - hub_profile_sprint_hyst_mdeg_s(p)));
    return ((n < 0) || ((size_t)n >= capacity)) ? -1 : (int32_t)n;
}

int32_t hub_form_origin_allowed(const char* origin, const char* host)
{
    int32_t ok = 1;
    if ((origin != NULL) && (origin[0] != '\0'))
    {
        const char* o = origin;
        if (strncmp(o, "http://", 7) == 0) { o += 7; } else { ok = 0; }
        if ((ok == 1) && ((host == NULL) || (strcmp(o, host) != 0))) { ok = 0; }
    }
    return ok;
}
