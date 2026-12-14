#include "magnet_check.h"

#include <stdio.h>
#include <string.h>

#define AS5600_COUNTS 4096

void magnet_check_default_config(magnet_check_config_t *cfg)
{
    /* Valeurs provisoires (3,3 V), à calibrer sur le banc. */
    cfg->agc_max = 128;
    cfg->agc_ok_min = 16;
    cfg->agc_ok_max = 112;
    cfg->agc_limit_margin = 12;
    cfg->magnitude_absent = 100;
    cfg->magnitude_spread_limit_pct = 10;
    cfg->magnitude_spread_max_pct = 25;
    cfg->agc_spread_max = 24;
    cfg->revolutions = 3;
    cfg->max_samples = 3000; /* 30 s à 100 Hz */
}

void magnet_check_start(magnet_check_t *mc, const magnet_check_config_t *cfg)
{
    memset(mc, 0, sizeof(*mc));
    if (cfg) {
        mc->cfg = *cfg;
    } else {
        magnet_check_default_config(&mc->cfg);
    }
    if (mc->cfg.revolutions == 0) {
        mc->cfg.revolutions = 1;
    }
    mc->agc_min = UINT8_MAX;
    mc->mag_min = UINT16_MAX;
}

static int32_t abs32(int32_t v) { return v < 0 ? -v : v; }

bool magnet_check_done(const magnet_check_t *mc)
{
    if (mc->samples >= mc->cfg.max_samples) {
        return true;
    }
    return abs32(mc->travelled) >= (int32_t)mc->cfg.revolutions * AS5600_COUNTS;
}

bool magnet_check_feed(magnet_check_t *mc, const magnet_check_sample_t *s)
{
    if (magnet_check_done(mc)) {
        return true;
    }
    mc->samples++;
    if (!s->magnet_detected) {
        mc->md_missing++;
    }
    uint16_t angle = s->raw_angle & 0x0FFFu;
    if (mc->has_last) {
        int32_t d = (int32_t)angle - (int32_t)mc->last_angle;
        if (d > AS5600_COUNTS / 2) {
            d -= AS5600_COUNTS;
        } else if (d < -AS5600_COUNTS / 2) {
            d += AS5600_COUNTS;
        }
        mc->travelled += d;
    }
    mc->last_angle = angle;
    mc->has_last = true;

    if (s->agc < mc->agc_min) mc->agc_min = s->agc;
    if (s->agc > mc->agc_max) mc->agc_max = s->agc;
    mc->agc_sum += s->agc;
    uint16_t mag = s->magnitude & 0x0FFFu;
    if (mag < mc->mag_min) mc->mag_min = mag;
    if (mag > mc->mag_max) mc->mag_max = mag;
    mc->mag_sum += mag;
    return magnet_check_done(mc);
}

void magnet_check_result(const magnet_check_t *mc, magnet_check_result_t *r)
{
    const magnet_check_config_t *c = &mc->cfg;
    memset(r, 0, sizeof(*r));
    r->samples = mc->samples;
    r->md_missing = mc->md_missing;
    r->revolutions_done = (float)abs32(mc->travelled) / (float)AS5600_COUNTS;

    if (!magnet_check_done(mc)) {
        r->verdict = MAGNET_VERDICT_IN_PROGRESS;
        r->advice = MAGNET_ADVICE_NONE;
    }
    if (mc->samples == 0) {
        return;
    }
    r->agc_min = mc->agc_min;
    r->agc_max = mc->agc_max;
    r->agc_mean = (float)mc->agc_sum / (float)mc->samples;
    r->magnitude_min = mc->mag_min;
    r->magnitude_max = mc->mag_max;
    r->magnitude_mean = (float)mc->mag_sum / (float)mc->samples;
    r->magnitude_spread_pct = r->magnitude_mean > 0.0f
        ? 100.0f * (float)(mc->mag_max - mc->mag_min) / r->magnitude_mean
        : 0.0f;
    if (!magnet_check_done(mc)) {
        return;
    }

    /* Ordre de priorité : Absent > Trop faible/fort > Décentré > Limite > Compatible. */
    if (r->magnitude_mean < (float)c->magnitude_absent || mc->md_missing * 2u > mc->samples) {
        r->verdict = MAGNET_VERDICT_ABSENT;
        r->advice = MAGNET_ADVICE_CHECK_MAGNET;
    } else if (r->agc_mean > (float)c->agc_ok_max) {
        r->verdict = MAGNET_VERDICT_TOO_WEAK;
        r->advice = MAGNET_ADVICE_MOVE_CLOSER;
    } else if (r->agc_mean < (float)c->agc_ok_min) {
        r->verdict = MAGNET_VERDICT_TOO_STRONG;
        r->advice = MAGNET_ADVICE_MOVE_AWAY;
    } else if (r->magnitude_spread_pct > (float)c->magnitude_spread_max_pct
               || (uint8_t)(mc->agc_max - mc->agc_min) > c->agc_spread_max) {
        r->verdict = MAGNET_VERDICT_OFF_CENTER;
        r->advice = MAGNET_ADVICE_RECENTER;
    } else if (r->agc_mean > (float)(c->agc_ok_max - c->agc_limit_margin)) {
        r->verdict = MAGNET_VERDICT_LIMIT;
        r->advice = MAGNET_ADVICE_MOVE_CLOSER;
    } else if (r->agc_mean < (float)(c->agc_ok_min + c->agc_limit_margin)) {
        r->verdict = MAGNET_VERDICT_LIMIT;
        r->advice = MAGNET_ADVICE_MOVE_AWAY;
    } else if (r->magnitude_spread_pct > (float)c->magnitude_spread_limit_pct
               || mc->md_missing > 0) {
        r->verdict = MAGNET_VERDICT_LIMIT;
        r->advice = MAGNET_ADVICE_RECENTER;
    } else {
        r->verdict = MAGNET_VERDICT_COMPATIBLE;
        r->advice = MAGNET_ADVICE_NONE;
    }
}

const char *magnet_verdict_name(magnet_verdict_t v)
{
    switch (v) {
    case MAGNET_VERDICT_IN_PROGRESS: return "in_progress";
    case MAGNET_VERDICT_COMPATIBLE: return "compatible";
    case MAGNET_VERDICT_LIMIT: return "limit";
    case MAGNET_VERDICT_TOO_WEAK: return "too_weak";
    case MAGNET_VERDICT_TOO_STRONG: return "too_strong";
    case MAGNET_VERDICT_OFF_CENTER: return "off_center";
    case MAGNET_VERDICT_ABSENT: return "absent";
    }
    return "unknown";
}

const char *magnet_verdict_label(magnet_verdict_t v)
{
    switch (v) {
    case MAGNET_VERDICT_IN_PROGRESS: return "En cours";
    case MAGNET_VERDICT_COMPATIBLE: return "Compatible";
    case MAGNET_VERDICT_LIMIT: return "Limite";
    case MAGNET_VERDICT_TOO_WEAK: return "Trop faible";
    case MAGNET_VERDICT_TOO_STRONG: return "Trop fort";
    case MAGNET_VERDICT_OFF_CENTER: return "D\xC3\xA9" "centr\xC3\xA9";
    case MAGNET_VERDICT_ABSENT: return "Absent";
    }
    return "?";
}

const char *magnet_advice_name(magnet_advice_t a)
{
    switch (a) {
    case MAGNET_ADVICE_NONE: return "none";
    case MAGNET_ADVICE_MOVE_CLOSER: return "move_closer";
    case MAGNET_ADVICE_MOVE_AWAY: return "move_away";
    case MAGNET_ADVICE_RECENTER: return "recenter";
    case MAGNET_ADVICE_CHECK_MAGNET: return "check_magnet";
    }
    return "unknown";
}

const char *magnet_advice_label(magnet_advice_t a)
{
    switch (a) {
    case MAGNET_ADVICE_NONE: return "";
    case MAGNET_ADVICE_MOVE_CLOSER: return "Rapprocher l'aimant du capteur";
    case MAGNET_ADVICE_MOVE_AWAY: return "\xC3\x89loigner l'aimant du capteur";
    case MAGNET_ADVICE_RECENTER: return "Recentrer l'aimant sur l'axe du capteur";
    case MAGNET_ADVICE_CHECK_MAGNET: return "V\xC3\xA9rifier la pr\xC3\xA9sence de l'aimant";
    }
    return "";
}

int magnet_check_to_json(const magnet_check_result_t *r, char *buf, size_t len)
{
    int n = snprintf(buf, len,
        "{\"verdict\":\"%s\",\"verdict_label\":\"%s\",\"advice\":\"%s\",\"advice_label\":\"%s\","
        "\"samples\":%lu,\"revolutions\":%.2f,"
        "\"agc\":{\"min\":%u,\"max\":%u,\"mean\":%.1f},"
        "\"magnitude\":{\"min\":%u,\"max\":%u,\"mean\":%.1f,\"spread_pct\":%.1f},"
        "\"md_missing\":%lu}",
        magnet_verdict_name(r->verdict), magnet_verdict_label(r->verdict),
        magnet_advice_name(r->advice), magnet_advice_label(r->advice),
        (unsigned long)r->samples, (double)r->revolutions_done,
        (unsigned)r->agc_min, (unsigned)r->agc_max, (double)r->agc_mean,
        (unsigned)r->magnitude_min, (unsigned)r->magnitude_max,
        (double)r->magnitude_mean, (double)r->magnitude_spread_pct,
        (unsigned long)r->md_missing);
    if (n < 0 || (size_t)n >= len) {
        return -1;
    }
    return n;
}
