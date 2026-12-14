#include "hub_calib.h"

#include <stdio.h>
#include <string.h>

void hub_calib_default_config(hub_calib_config_t *cfg)
{
    if (cfg == NULL) {
        return;
    }
    cfg->window_samples = 30u;
    cfg->hold_samples = 30u;
    cfg->cv_max_permille = 120u;
    cfg->min_speed_mdeg_s = 20000u;
    cfg->max_duration_us = UINT64_C(30000000);
}

void hub_calib_init(hub_calib_t *c)
{
    if (c != NULL) {
        memset(c, 0, sizeof(*c));
        hub_calib_default_config(&c->cfg);
    }
}

static void reset_window(hub_calib_t *c)
{
    c->head = 0u;
    c->count = 0u;
    c->mean = 0u;
    c->cv = 0u;
    c->hold = 0u;
}

void hub_calib_start(hub_calib_t *c, const hub_calib_config_t *cfg, uint64_t now_us)
{
    if (c == NULL) {
        return;
    }
    hub_calib_init(c);
    if (cfg != NULL) {
        c->cfg = *cfg;
    }
    if (c->cfg.window_samples < 2u) {
        c->cfg.window_samples = 2u;
    }
    if (c->cfg.window_samples > HUB_CALIB_WINDOW_MAX) {
        c->cfg.window_samples = HUB_CALIB_WINDOW_MAX;
    }
    c->state = HUB_CALIB_WAITING;
    c->start_us = now_us;
    c->now_us = now_us;
}

bool hub_calib_running(const hub_calib_t *c)
{
    return c != NULL && (c->state == HUB_CALIB_WAITING || c->state == HUB_CALIB_SETTLING);
}

void hub_calib_cancel(hub_calib_t *c)
{
    if (hub_calib_running(c)) {
        c->state = HUB_CALIB_CANCELLED;
    }
}

static uint32_t isqrt64(uint64_t v)
{
    uint64_t r = 0u;
    uint64_t bit = UINT64_C(1) << 62;
    while (bit > v) {
        bit >>= 2;
    }
    while (bit != 0u) {
        if (v >= r + bit) {
            v -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
        bit >>= 2;
    }
    return (uint32_t)r;
}

/* Mean and CV of the full window. Speeds <= 3.6e6 mdeg/s: squares fit in 64 bits over 64
 * samples (8.3e14). */
static void window_stats(hub_calib_t *c)
{
    uint64_t sum = 0u;
    uint64_t sq = 0u;
    uint32_t i;
    uint64_t mean;
    uint64_t var;
    for (i = 0u; i < c->count; i++) {
        sum += c->window[i];
        sq += (uint64_t)c->window[i] * c->window[i];
    }
    mean = sum / c->count;
    var = sq / c->count;
    var = (var > mean * mean) ? var - mean * mean : 0u;
    c->mean = (uint32_t)mean;
    c->cv = (mean == 0u) ? 1000u : (uint32_t)(((uint64_t)isqrt64(var) * 1000u) / mean);
}

static void timeout(hub_calib_t *c)
{
    if (c->has_best) {
        c->state = HUB_CALIB_UNSTABLE;
        c->result = c->best_mean;
        c->result_cv = c->best_cv;
    } else {
        c->state = HUB_CALIB_NO_MOTION;
    }
}

void hub_calib_feed(hub_calib_t *c, uint64_t now_us, bool speed_valid, int32_t speed_mdeg_s)
{
    uint32_t v;
    if (!hub_calib_running(c) || now_us < c->start_us) {
        return; /* a sample published before the start is not part of the measurement */
    }
    c->now_us = now_us;
    if (!speed_valid) {
        reset_window(c);
    } else {
        v = (speed_mdeg_s < 0) ? (uint32_t)(-(int64_t)speed_mdeg_s) : (uint32_t)speed_mdeg_s;
        c->window[c->head] = v;
        c->head = (c->head + 1u) % c->cfg.window_samples;
        if (c->count < c->cfg.window_samples) {
            c->count++;
        }
        if (c->count == c->cfg.window_samples) {
            window_stats(c);
            if (c->mean < c->cfg.min_speed_mdeg_s) {
                c->state = HUB_CALIB_WAITING;
                c->hold = 0u;
            } else {
                c->state = HUB_CALIB_SETTLING;
                if (!c->has_best || c->cv < c->best_cv) {
                    c->has_best = true;
                    c->best_cv = c->cv;
                    c->best_mean = c->mean;
                }
                c->hold = (c->cv <= c->cfg.cv_max_permille) ? c->hold + 1u : 0u;
                if (c->hold > c->cfg.hold_samples) {
                    /* Every window of the hold was steady: the last one holds no ramp. */
                    c->state = HUB_CALIB_DONE;
                    c->result = c->mean;
                    c->result_cv = c->cv;
                    return;
                }
            }
        }
    }
    if (now_us - c->start_us >= c->cfg.max_duration_us) {
        timeout(c);
    }
}

void hub_calib_status(const hub_calib_t *c, hub_calib_status_t *out)
{
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));
    if (c == NULL) {
        return;
    }
    out->state = c->state;
    out->elapsed_ms = (c->state == HUB_CALIB_IDLE) ? 0u : (uint32_t)((c->now_us - c->start_us) / 1000u);
    out->samples = c->count;
    out->window_samples = c->cfg.window_samples;
    out->cv_max_permille = c->cfg.cv_max_permille;
    if (c->count == c->cfg.window_samples && c->count != 0u) {
        out->mean_mdeg_s = c->mean;
        out->cv_permille = c->cv;
    }
    out->hold_permille = (c->state == HUB_CALIB_DONE) ? 1000u
                         : (c->cfg.hold_samples == 0u) ? 0u
                         : (c->hold * 1000u) / (c->cfg.hold_samples + 1u);
    if (c->state == HUB_CALIB_DONE || c->state == HUB_CALIB_UNSTABLE) {
        out->result_mdeg_s = c->result;
        out->result_cv_permille = c->result_cv;
    }
}

const char *hub_calib_state_name(hub_calib_state_t state)
{
    switch (state) {
    case HUB_CALIB_IDLE: return "idle";
    case HUB_CALIB_WAITING: return "waiting";
    case HUB_CALIB_SETTLING: return "settling";
    case HUB_CALIB_DONE: return "done";
    case HUB_CALIB_UNSTABLE: return "unstable";
    case HUB_CALIB_NO_MOTION: return "no_motion";
    case HUB_CALIB_CANCELLED: return "cancelled";
    }
    return "unknown";
}

int hub_calib_to_json(const hub_calib_status_t *s, char *buf, size_t len)
{
    int n;
    if (s == NULL || buf == NULL || len == 0u) {
        return -1;
    }
    n = snprintf(buf, len,
                 "{\"schema\":\"calib/1\",\"state\":\"%s\",\"elapsed_ms\":%lu,\"samples\":%lu,"
                 "\"window\":%lu,\"mean_mdeg_s\":%lu,\"cv_permille\":%lu,\"cv_max_permille\":%lu,"
                 "\"hold_permille\":%lu,\"result_mdeg_s\":%lu,\"result_cv_permille\":%lu}",
                 hub_calib_state_name(s->state), (unsigned long)s->elapsed_ms, (unsigned long)s->samples,
                 (unsigned long)s->window_samples, (unsigned long)s->mean_mdeg_s, (unsigned long)s->cv_permille,
                 (unsigned long)s->cv_max_permille, (unsigned long)s->hold_permille,
                 (unsigned long)s->result_mdeg_s, (unsigned long)s->result_cv_permille);
    return (n < 0 || (size_t)n >= len) ? -1 : n;
}
