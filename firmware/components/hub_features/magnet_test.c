/* Adaptateur hub -> magnet_check : classification d'un échantillon isolé
 * avec les mêmes seuils que le test sur 3 tours (magnet_check). */
#include "magnet_test.h"

#include "magnet_check.h"

#define AS5600_STATUS_MD 0x20u

hub_magnet_verdict_t magnet_test_classify(const magnet_sample_t *sample)
{
    if (sample == NULL) {
        return HUB_MAGNET_UNKNOWN;
    }
    magnet_check_config_t cfg;
    magnet_check_default_config(&cfg);
    if ((sample->status & AS5600_STATUS_MD) == 0u || sample->magnitude < cfg.magnitude_absent) {
        return HUB_MAGNET_ABSENT;
    }
    if (sample->agc > cfg.agc_ok_max) {
        return HUB_MAGNET_TOO_WEAK;
    }
    if (sample->agc < cfg.agc_ok_min) {
        return HUB_MAGNET_TOO_STRONG;
    }
    return HUB_MAGNET_OK;
}

const char *magnet_test_verdict_name(hub_magnet_verdict_t verdict)
{
    switch (verdict) {
    case HUB_MAGNET_OK: return "ok";
    case HUB_MAGNET_TOO_WEAK: return "too_weak";
    case HUB_MAGNET_TOO_STRONG: return "too_strong";
    case HUB_MAGNET_ABSENT: return "absent";
    case HUB_MAGNET_UNKNOWN: break;
    }
    return "unknown";
}

#include <stdio.h>

#include "hub_event.h"

static magnet_check_t s_check;
static magnet_check_sample_t s_live;
static bool s_has_live;
static bool s_running;
static bool s_has_result;

hub_magnet_verdict_t magnet_test_to_hub_verdict(magnet_verdict_t v)
{
    switch (v) {
    case MAGNET_VERDICT_COMPATIBLE:
    case MAGNET_VERDICT_LIMIT:
    case MAGNET_VERDICT_OFF_CENTER: return HUB_MAGNET_OK; /* detail in aux */
    case MAGNET_VERDICT_TOO_WEAK: return HUB_MAGNET_TOO_WEAK;
    case MAGNET_VERDICT_TOO_STRONG: return HUB_MAGNET_TOO_STRONG;
    case MAGNET_VERDICT_ABSENT: return HUB_MAGNET_ABSENT;
    case MAGNET_VERDICT_IN_PROGRESS: break;
    }
    return HUB_MAGNET_UNKNOWN;
}

int magnet_test_run_with(const magnet_check_config_t *cfg)
{
    if (s_running) {
        return -1;
    }
    magnet_check_start(&s_check, cfg);
    s_running = true;
    s_has_result = true;
    return 0;
}

int magnet_test_run(void)
{
    return magnet_test_run_with(NULL);
}

bool magnet_test_running(void)
{
    return s_running;
}

void magnet_test_on_sample(const magnet_check_sample_t *sample)
{
    if (sample == NULL) {
        return;
    }
    /* Live values for the hub page, refreshed even outside a test. */
    s_live = *sample;
    s_has_live = true;
    if (!s_running) {
        return;
    }
    if (magnet_check_feed(&s_check, sample)) {
        magnet_check_result_t r;
        magnet_check_result(&s_check, &r);
        s_running = false;
        hub_event_publish(HUB_EVT_MAGNET_TEST_RESULT,
                          (int32_t)magnet_test_to_hub_verdict(r.verdict), (int32_t)r.verdict);
    }
}

void magnet_test_last_result(magnet_check_result_t *out)
{
    if (!s_has_result) {
        magnet_check_start(&s_check, NULL);
        s_has_result = true;
    }
    magnet_check_result(&s_check, out);
}

int magnet_test_live_json(char *buf, size_t len)
{
    magnet_check_result_t r;
    magnet_check_sample_t live = s_live; /* display only: a torn read is harmless */
    int head;
    int body;
    if (buf == NULL || len == 0u) {
        return -1;
    }
    magnet_test_last_result(&r);
    if (s_has_live) {
        head = snprintf(buf, len,
                        "{\"schema\":\"magnet/1\",\"running\":%s,\"target_revolutions\":%u,"
                        "\"live\":{\"agc\":%u,\"agc_max\":%u,\"magnitude\":%u,\"magnet_detected\":%s},"
                        "\"result\":",
                        s_running ? "true" : "false", (unsigned)s_check.cfg.revolutions,
                        (unsigned)live.agc, (unsigned)s_check.cfg.agc_max, (unsigned)live.magnitude,
                        live.magnet_detected ? "true" : "false");
    } else {
        head = snprintf(buf, len,
                        "{\"schema\":\"magnet/1\",\"running\":%s,\"target_revolutions\":%u,"
                        "\"live\":null,\"result\":",
                        s_running ? "true" : "false", (unsigned)s_check.cfg.revolutions);
    }
    if (head < 0 || (size_t)head >= len) {
        return -1;
    }
    body = magnet_check_to_json(&r, buf + head, len - (size_t)head);
    if (body < 0 || (size_t)(head + body + 2) > len) {
        return -1;
    }
    buf[head + body] = '}';
    buf[head + body + 1] = '\0';
    return head + body + 1;
}
