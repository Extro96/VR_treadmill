#include "hub_profile.h"

#include <string.h>

void hub_settings_defaults(hub_settings_t *settings)
{
    if (settings == NULL) {
        return;
    }
    memset(settings, 0, sizeof(*settings));
    settings->treadmill.direction = HUB_DIRECTION_NORMAL;
    settings->treadmill.roller_diameter_um = 50000u;
    /* Measured by hand on the bench on 14 December 2026: about 100 deg/s at a steady walk,
     * full scale 120 deg/s, sprint from 110 deg/s. A calibration replaces the walk speed. */
    settings->treadmill.walk_speed_dps = 100u;
    settings->treadmill.full_scale_pct = 120u;
    settings->treadmill.max_injection_permille = 1000u;
    settings->treadmill.sprint_enabled = false;
    settings->treadmill.sprint_mode = HUB_SPRINT_PULSE;
    settings->treadmill.sprint_start_pct = 110u;
    settings->treadmill.sprint_hyst_pct = 10u;
    settings->treadmill.sprint_pulse_ms = 100u;
}

static bool in_range(uint32_t v, uint32_t lo, uint32_t hi)
{
    return v >= lo && v <= hi;
}

hub_profile_status_t hub_treadmill_profile_check(const hub_treadmill_profile_t *p, const char **field)
{
    const char *bad = NULL;
    if (field != NULL) {
        *field = NULL;
    }
    if (p == NULL) {
        return HUB_PROFILE_ERR_ARG;
    }
    if (p->direction != HUB_DIRECTION_NORMAL && p->direction != HUB_DIRECTION_REVERSED) {
        bad = "direction";
    } else if (!in_range(p->roller_diameter_um, HUB_DIAMETER_MIN_UM, HUB_DIAMETER_MAX_UM)) {
        bad = "roller_diameter_um";
    } else if (!in_range(p->walk_speed_dps, HUB_WALK_MIN_DPS, HUB_WALK_MAX_DPS)) {
        bad = "walk_speed_dps";
    } else if (!in_range(p->full_scale_pct, HUB_FULL_SCALE_MIN_PCT, HUB_FULL_SCALE_MAX_PCT)) {
        bad = "full_scale_pct";
    } else if (p->max_injection_permille > 1000u) {
        bad = "max_injection_permille";
    } else if (p->sprint_mode != HUB_SPRINT_PULSE && p->sprint_mode != HUB_SPRINT_HOLD) {
        bad = "sprint_mode";
    } else if (!in_range(p->sprint_start_pct, HUB_SPRINT_START_MIN_PCT, HUB_SPRINT_START_MAX_PCT)) {
        bad = "sprint_start_pct";
    } else if (!in_range(p->sprint_hyst_pct, HUB_SPRINT_HYST_MIN_PCT, HUB_SPRINT_HYST_MAX_PCT) ||
               p->sprint_hyst_pct >= p->sprint_start_pct) {
        bad = "sprint_hyst_pct";
    } else if (!in_range(p->sprint_pulse_ms, HUB_SPRINT_PULSE_MIN_MS, HUB_SPRINT_PULSE_MAX_MS)) {
        bad = "sprint_pulse_ms";
    }
    if (field != NULL) {
        *field = bad;
    }
    return bad == NULL ? HUB_PROFILE_OK : HUB_PROFILE_ERR_RANGE;
}

hub_profile_status_t hub_treadmill_profile_validate(const hub_treadmill_profile_t *p)
{
    return hub_treadmill_profile_check(p, NULL);
}

/* walk (<= 1000 deg/s) * 1000 * pct (<= 200) / 100 <= 2 000 000 mdeg/s: no overflow. */
static uint32_t pct_of_walk_mdeg(const hub_treadmill_profile_t *p, uint16_t pct)
{
    return (p == NULL) ? 0u : ((uint32_t)p->walk_speed_dps * 1000u * (uint32_t)pct) / 100u;
}

uint32_t hub_profile_full_scale_mdeg_s(const hub_treadmill_profile_t *p)
{
    return pct_of_walk_mdeg(p, p == NULL ? 0u : p->full_scale_pct);
}

uint32_t hub_profile_sprint_start_mdeg_s(const hub_treadmill_profile_t *p)
{
    return pct_of_walk_mdeg(p, p == NULL ? 0u : p->sprint_start_pct);
}

uint32_t hub_profile_sprint_hyst_mdeg_s(const hub_treadmill_profile_t *p)
{
    return pct_of_walk_mdeg(p, p == NULL ? 0u : p->sprint_hyst_pct);
}

static size_t bounded_len(const char *s, size_t max)
{
    const char *end = memchr(s, '\0', max);
    return (end == NULL) ? max : (size_t)(end - s);
}

bool hub_wifi_credentials_present(const hub_wifi_credentials_t *c)
{
    return c != NULL && c->ssid[0] != '\0';
}

hub_profile_status_t hub_wifi_credentials_validate(const hub_wifi_credentials_t *c)
{
    size_t ssid_len;
    size_t pass_len;
    if (c == NULL) {
        return HUB_PROFILE_ERR_ARG;
    }
    ssid_len = bounded_len(c->ssid, sizeof(c->ssid));
    pass_len = bounded_len(c->password, sizeof(c->password));
    if (ssid_len == 0u || ssid_len > HUB_WIFI_SSID_MAX) {
        return HUB_PROFILE_ERR_RANGE;
    }
    /* Open network (empty) or WPA2 passphrase 8..64. */
    if (pass_len > HUB_WIFI_PASS_MAX || (pass_len != 0u && pass_len < 8u)) {
        return HUB_PROFILE_ERR_RANGE;
    }
    return HUB_PROFILE_OK;
}

static void put_u16(uint8_t *b, uint16_t v)
{
    b[0] = (uint8_t)v;
    b[1] = (uint8_t)(v >> 8);
}

static uint16_t get_u16(const uint8_t *b)
{
    return (uint16_t)(b[0] | ((uint16_t)b[1] << 8));
}

static void put_u32(uint8_t *b, uint32_t v)
{
    b[0] = (uint8_t)v;
    b[1] = (uint8_t)(v >> 8);
    b[2] = (uint8_t)(v >> 16);
    b[3] = (uint8_t)(v >> 24);
}

static uint32_t get_u32(const uint8_t *b)
{
    return (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
}

/* Layout v2: [0]=schema [1]=direction [2..3]=max_injection [4..7]=diameter
 * [8..9]=walk_speed_dps [10..11]=full_scale_pct [12]=sprint_enabled [13]=sprint_mode
 * [14..15]=sprint_start_pct [16..17]=sprint_hyst_pct [18..19]=sprint_pulse_ms
 * [20..23]=reserved (0). */
hub_profile_status_t hub_treadmill_profile_encode(const hub_treadmill_profile_t *p,
                                                  uint8_t out[HUB_TREADMILL_BLOB_SIZE])
{
    hub_profile_status_t st;
    if (p == NULL || out == NULL) {
        return HUB_PROFILE_ERR_ARG;
    }
    st = hub_treadmill_profile_validate(p);
    if (st != HUB_PROFILE_OK) {
        return st;
    }
    memset(out, 0, HUB_TREADMILL_BLOB_SIZE);
    out[0] = (uint8_t)HUB_PROFILE_SCHEMA_VERSION;
    out[1] = (uint8_t)p->direction;
    put_u16(&out[2], p->max_injection_permille);
    put_u32(&out[4], p->roller_diameter_um);
    put_u16(&out[8], p->walk_speed_dps);
    put_u16(&out[10], p->full_scale_pct);
    out[12] = p->sprint_enabled ? 1u : 0u;
    out[13] = (uint8_t)p->sprint_mode;
    put_u16(&out[14], p->sprint_start_pct);
    put_u16(&out[16], p->sprint_hyst_pct);
    put_u16(&out[18], p->sprint_pulse_ms);
    return HUB_PROFILE_OK;
}

/* Version 1 stored the full scale and the sprint threshold in mm/s; no driver ever applied
 * them (TC01 was not wired before schema 2), and their default (3000 mm/s, about 6900 deg/s
 * on a 50 mm roller) is not a walking speed. Only the treadmill fields are kept: the game
 * fields restart from the defaults. */
static hub_profile_status_t decode_v1(const uint8_t *blob, hub_treadmill_profile_t *out)
{
    hub_settings_t defaults;
    hub_treadmill_profile_t tmp;
    if (blob[1] > 1u) {
        return HUB_PROFILE_ERR_RANGE;
    }
    hub_settings_defaults(&defaults);
    tmp = defaults.treadmill;
    tmp.direction = (blob[1] == 0u) ? HUB_DIRECTION_NORMAL : HUB_DIRECTION_REVERSED;
    tmp.max_injection_permille = get_u16(&blob[2]);
    tmp.roller_diameter_um = get_u32(&blob[4]);
    if (hub_treadmill_profile_validate(&tmp) != HUB_PROFILE_OK) {
        return HUB_PROFILE_ERR_RANGE;
    }
    *out = tmp;
    return HUB_PROFILE_OK;
}

hub_profile_status_t hub_treadmill_profile_decode(const uint8_t *blob, size_t len,
                                                  hub_treadmill_profile_t *p)
{
    hub_treadmill_profile_t tmp;
    hub_profile_status_t st;
    size_t i;
    if (blob == NULL || p == NULL) {
        return HUB_PROFILE_ERR_ARG;
    }
    if (len == HUB_TREADMILL_BLOB_V1_SIZE && blob[0] == 1u) {
        return decode_v1(blob, p);
    }
    if (len != HUB_TREADMILL_BLOB_SIZE || blob[0] != (uint8_t)HUB_PROFILE_SCHEMA_VERSION) {
        return HUB_PROFILE_ERR_SCHEMA;
    }
    if (blob[1] > 1u || blob[12] > 1u || blob[13] > 1u) {
        return HUB_PROFILE_ERR_RANGE;
    }
    for (i = 20u; i < HUB_TREADMILL_BLOB_SIZE; i++) {
        if (blob[i] != 0u) {
            return HUB_PROFILE_ERR_SCHEMA;
        }
    }
    tmp.direction = (blob[1] == 0u) ? HUB_DIRECTION_NORMAL : HUB_DIRECTION_REVERSED;
    tmp.max_injection_permille = get_u16(&blob[2]);
    tmp.roller_diameter_um = get_u32(&blob[4]);
    tmp.walk_speed_dps = get_u16(&blob[8]);
    tmp.full_scale_pct = get_u16(&blob[10]);
    tmp.sprint_enabled = blob[12] != 0u;
    tmp.sprint_mode = (blob[13] == 0u) ? HUB_SPRINT_PULSE : HUB_SPRINT_HOLD;
    tmp.sprint_start_pct = get_u16(&blob[14]);
    tmp.sprint_hyst_pct = get_u16(&blob[16]);
    tmp.sprint_pulse_ms = get_u16(&blob[18]);
    st = hub_treadmill_profile_validate(&tmp);
    if (st != HUB_PROFILE_OK) {
        return st;
    }
    *p = tmp;
    return HUB_PROFILE_OK;
}
