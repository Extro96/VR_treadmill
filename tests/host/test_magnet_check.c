#include "magnet_check.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int failures;
#define CHECK(cond) do { if (!(cond)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

/* Simule un rouleau tournant à 40 LSB/échantillon ; magnitude modulée
 * sinusoïdalement d'une amplitude relative 'wobble' (excentration). */
static magnet_verdict_t run(uint8_t agc, uint16_t mag, float wobble, bool md,
                            magnet_check_result_t *r)
{
    magnet_check_t mc;
    magnet_check_start(&mc, NULL);
    uint32_t angle = 0;
    for (int i = 0; i < 10000 && !magnet_check_done(&mc); ++i) {
        float phase = (float)angle / 4096.0f * 6.2831853f;
        magnet_check_sample_t s = {
            .raw_angle = (uint16_t)(angle & 0x0FFF),
            .agc = agc,
            .magnitude = (uint16_t)((float)mag * (1.0f + wobble * sinf(phase))),
            .magnet_detected = md,
        };
        magnet_check_feed(&mc, &s);
        angle += 40;
    }
    magnet_check_result(&mc, r);
    return r->verdict;
}

int main(void)
{
    magnet_check_result_t r;

    CHECK(run(64, 2000, 0.0f, true, &r) == MAGNET_VERDICT_COMPATIBLE);
    CHECK(r.advice == MAGNET_ADVICE_NONE);
    CHECK(r.revolutions_done >= 3.0f && r.revolutions_done < 3.1f);

    CHECK(run(120, 600, 0.0f, true, &r) == MAGNET_VERDICT_TOO_WEAK);
    CHECK(r.advice == MAGNET_ADVICE_MOVE_CLOSER);

    CHECK(run(5, 3500, 0.0f, true, &r) == MAGNET_VERDICT_TOO_STRONG);
    CHECK(r.advice == MAGNET_ADVICE_MOVE_AWAY);

    CHECK(run(105, 900, 0.0f, true, &r) == MAGNET_VERDICT_LIMIT);
    CHECK(r.advice == MAGNET_ADVICE_MOVE_CLOSER);

    CHECK(run(20, 3000, 0.0f, true, &r) == MAGNET_VERDICT_LIMIT);
    CHECK(r.advice == MAGNET_ADVICE_MOVE_AWAY);

    CHECK(run(64, 2000, 0.2f, true, &r) == MAGNET_VERDICT_OFF_CENTER);
    CHECK(r.advice == MAGNET_ADVICE_RECENTER);

    CHECK(run(64, 2000, 0.07f, true, &r) == MAGNET_VERDICT_LIMIT);
    CHECK(r.advice == MAGNET_ADVICE_RECENTER);

    CHECK(run(128, 20, 0.0f, false, &r) == MAGNET_VERDICT_ABSENT);
    CHECK(r.advice == MAGNET_ADVICE_CHECK_MAGNET);

    /* Rouleau immobile : en cours puis garde-fou. */
    magnet_check_t mc;
    magnet_check_start(&mc, NULL);
    magnet_check_sample_t still = { .raw_angle = 100, .agc = 64, .magnitude = 2000, .magnet_detected = true };
    for (int i = 0; i < 10; ++i) magnet_check_feed(&mc, &still);
    magnet_check_result(&mc, &r);
    CHECK(r.verdict == MAGNET_VERDICT_IN_PROGRESS);
    for (int i = 0; i < 5000; ++i) magnet_check_feed(&mc, &still);
    CHECK(mc.samples == mc.cfg.max_samples);

    /* Sens inverse et passage 0/4095. */
    magnet_check_start(&mc, NULL);
    int32_t a = 100;
    while (!magnet_check_done(&mc)) {
        magnet_check_sample_t s = { .raw_angle = (uint16_t)(a & 0x0FFF), .agc = 64, .magnitude = 2000, .magnet_detected = true };
        magnet_check_feed(&mc, &s);
        a -= 50;
    }
    magnet_check_result(&mc, &r);
    CHECK(r.verdict == MAGNET_VERDICT_COMPATIBLE);
    CHECK(r.samples < 300);

    char buf[512];
    run(64, 2000, 0.0f, true, &r);
    int n = magnet_check_to_json(&r, buf, sizeof buf);
    CHECK(n > 0);
    CHECK(strstr(buf, "\"verdict\":\"compatible\"") != NULL);
    CHECK(magnet_check_to_json(&r, buf, 16) == -1);

    if (failures) {
        fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    puts("magnet_check: OK");
    return 0;
}
