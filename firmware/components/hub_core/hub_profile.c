#include "hub_profile.h"

#include <string.h>

#define DIAMETER_MIN_UM 10000u      /* 10 mm */
#define DIAMETER_MAX_UM 200000u     /* 200 mm */
#define FULL_SCALE_MIN_MM_S 500u
#define FULL_SCALE_MAX_MM_S 10000u

void hub_settings_defaults(hub_settings_t *settings)
{
    if (settings == NULL) {
        return;
    }
    memset(settings, 0, sizeof(*settings));
    settings->treadmill.direction = HUB_DIRECTION_NORMAL;
    settings->treadmill.roller_diameter_um = 50000u;
    settings->treadmill.full_scale_mm_s = 3000u;
    settings->treadmill.max_injection_permille = 1000u;
    settings->treadmill.sprint_threshold_mm_s = 0u;
}

hub_profile_status_t hub_treadmill_profile_validate(const hub_treadmill_profile_t *p)
{
    if (p == NULL) {
        return HUB_PROFILE_ERR_ARG;
    }
    if (p->direction != HUB_DIRECTION_NORMAL && p->direction != HUB_DIRECTION_REVERSED) {
        return HUB_PROFILE_ERR_RANGE;
    }
    if (p->roller_diameter_um < DIAMETER_MIN_UM || p->roller_diameter_um > DIAMETER_MAX_UM) {
        return HUB_PROFILE_ERR_RANGE;
    }
    if (p->full_scale_mm_s < FULL_SCALE_MIN_MM_S || p->full_scale_mm_s > FULL_SCALE_MAX_MM_S) {
        return HUB_PROFILE_ERR_RANGE;
    }
    if (p->max_injection_permille > 1000u) {
        return HUB_PROFILE_ERR_RANGE;
    }
    if (p->sprint_threshold_mm_s > FULL_SCALE_MAX_MM_S) {
        return HUB_PROFILE_ERR_RANGE;
    }
    return HUB_PROFILE_OK;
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

/* Layout: [0]=schema [1]=direction [2..3]=max_injection [4..7]=diameter
 * [8..11]=full_scale [12..15]=sprint [16..19]=reserved (0). */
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
    out[2] = (uint8_t)p->max_injection_permille;
    out[3] = (uint8_t)(p->max_injection_permille >> 8);
    put_u32(&out[4], p->roller_diameter_um);
    put_u32(&out[8], p->full_scale_mm_s);
    put_u32(&out[12], p->sprint_threshold_mm_s);
    return HUB_PROFILE_OK;
}

hub_profile_status_t hub_treadmill_profile_decode(const uint8_t *blob, size_t len,
                                                  hub_treadmill_profile_t *p)
{
    hub_treadmill_profile_t tmp;
    hub_profile_status_t st;
    if (blob == NULL || p == NULL) {
        return HUB_PROFILE_ERR_ARG;
    }
    if (len != HUB_TREADMILL_BLOB_SIZE || blob[0] != (uint8_t)HUB_PROFILE_SCHEMA_VERSION) {
        return HUB_PROFILE_ERR_SCHEMA;
    }
    if (blob[1] > 1u) {
        return HUB_PROFILE_ERR_RANGE;
    }
    tmp.direction = (blob[1] == 0u) ? HUB_DIRECTION_NORMAL : HUB_DIRECTION_REVERSED;
    tmp.max_injection_permille = (uint16_t)(blob[2] | ((uint16_t)blob[3] << 8));
    tmp.roller_diameter_um = get_u32(&blob[4]);
    tmp.full_scale_mm_s = get_u32(&blob[8]);
    tmp.sprint_threshold_mm_s = get_u32(&blob[12]);
    st = hub_treadmill_profile_validate(&tmp);
    if (st != HUB_PROFILE_OK) {
        return st;
    }
    *p = tmp;
    return HUB_PROFILE_OK;
}
