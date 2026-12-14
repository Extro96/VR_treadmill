/* Host tests for the walking speed calibration (SWR058, TST043). */
#include <stdio.h>
#include <string.h>

#include "hub_calib.h"

static int failures;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

#define STEP_US UINT64_C(100000) /* 10 Hz, the hub live cadence */

/* Deterministic gait-like speed: mean m, +/- a in a 10-sample cycle (one stride per second). */
static int32_t gait(uint32_t i, int32_t m, int32_t a)
{
    static const int8_t shape[10] = {0, 6, 10, 6, 0, -6, -10, -6, 0, 0};
    return m + (a * shape[i % 10u]) / 10;
}

static uint64_t feed_n(hub_calib_t *c, uint64_t t, uint32_t n, int32_t m, int32_t a, uint32_t *k)
{
    uint32_t i;
    for (i = 0u; i < n && hub_calib_running(c); i++) {
        t += STEP_US;
        hub_calib_feed(c, t, true, gait((*k)++, m, a));
    }
    return t;
}

static void test_steady_walk(void)
{
    hub_calib_t c;
    hub_calib_status_t st;
    uint64_t t = 1000000u;
    uint32_t k = 0u;
    hub_calib_init(&c);
    hub_calib_status(&c, &st);
    CHECK(st.state == HUB_CALIB_IDLE && !hub_calib_running(&c));
    hub_calib_start(&c, NULL, t);
    CHECK(hub_calib_running(&c));
    /* Standing still for 2 s: waiting. */
    t = feed_n(&c, t, 20u, 0, 0, &k);
    hub_calib_status(&c, &st);
    CHECK(st.state == HUB_CALIB_WAITING && st.result_mdeg_s == 0u);
    /* Accelerating for 3 s (not steady), then a steady walk at 100 deg/s +/- 8 %. */
    for (uint32_t i = 0u; i < 30u; i++) {
        t += STEP_US;
        hub_calib_feed(&c, t, true, (int32_t)(i * 3300u));
    }
    hub_calib_status(&c, &st);
    CHECK(st.state == HUB_CALIB_SETTLING && st.cv_permille > st.cv_max_permille);
    t = feed_n(&c, t, 200u, 100000, 8000, &k);
    hub_calib_status(&c, &st);
    CHECK(st.state == HUB_CALIB_DONE);
    CHECK(st.result_mdeg_s > 99000u && st.result_mdeg_s < 101000u);
    CHECK(st.result_cv_permille <= 120u && st.hold_permille == 1000u);
    /* About 3 s still, 3 s accelerating, 3 s of window, 3 s of hold: well under 30 s. */
    CHECK(st.elapsed_ms < 14000u);
    /* A finished measurement ignores further samples. */
    hub_calib_feed(&c, t + STEP_US, true, 5000);
    hub_calib_status(&c, &st);
    CHECK(st.state == HUB_CALIB_DONE && st.result_mdeg_s > 99000u);
}

/* The sign is the mounting direction, not the gait. */
static void test_reversed_sign(void)
{
    hub_calib_t c;
    hub_calib_status_t st;
    uint64_t t = 0u;
    uint32_t k = 0u;
    hub_calib_init(&c);
    hub_calib_start(&c, NULL, t);
    t = feed_n(&c, t, 100u, -90000, 5000, &k);
    hub_calib_status(&c, &st);
    CHECK(st.state == HUB_CALIB_DONE && st.result_mdeg_s > 89000u && st.result_mdeg_s < 91000u);
}

/* Irregular walk: the maximal duration offers the most regular window as "unstable". */
static void test_unstable_offers_best_window(void)
{
    hub_calib_t c;
    hub_calib_status_t st;
    uint64_t t = 0u;
    uint32_t k = 0u;
    hub_calib_init(&c);
    hub_calib_start(&c, NULL, t);
    t = feed_n(&c, t, 400u, 100000, 40000, &k); /* CV about 22 % */
    hub_calib_status(&c, &st);
    CHECK(st.state == HUB_CALIB_UNSTABLE);
    CHECK(st.result_mdeg_s > 95000u && st.result_mdeg_s < 105000u);
    CHECK(st.result_cv_permille > 120u);
    CHECK(st.elapsed_ms >= 30000u && st.elapsed_ms <= 30100u);
}

static void test_no_motion_and_gaps(void)
{
    hub_calib_t c;
    hub_calib_status_t st;
    uint64_t t = 0u;
    uint32_t k = 0u;
    uint32_t i;
    hub_calib_init(&c);
    hub_calib_start(&c, NULL, t);
    t = feed_n(&c, t, 400u, 5000, 0, &k); /* 5 deg/s: below the walking floor */
    hub_calib_status(&c, &st);
    CHECK(st.state == HUB_CALIB_NO_MOTION && st.result_mdeg_s == 0u);

    /* An invalid speed every 2 s never lets a 3 s window fill: no false "steady". */
    hub_calib_start(&c, NULL, t);
    for (i = 0u; i < 400u && hub_calib_running(&c); i++) {
        t += STEP_US;
        hub_calib_feed(&c, t, (i % 20u) != 19u, 100000);
    }
    hub_calib_status(&c, &st);
    CHECK(st.state == HUB_CALIB_NO_MOTION);

    /* A sample published before the start is ignored. */
    hub_calib_start(&c, NULL, 1000000u);
    hub_calib_feed(&c, 900000u, true, 100000);
    hub_calib_status(&c, &st);
    CHECK(st.state == HUB_CALIB_WAITING && st.elapsed_ms == 0u);
}

static void test_cancel_restart_json(void)
{
    hub_calib_t c;
    hub_calib_status_t st;
    char buf[384];
    char small[16];
    uint64_t t = 0u;
    uint32_t k = 0u;
    hub_calib_init(&c);
    hub_calib_start(&c, NULL, t);
    t = feed_n(&c, t, 40u, 100000, 2000, &k);
    hub_calib_cancel(&c);
    hub_calib_status(&c, &st);
    CHECK(st.state == HUB_CALIB_CANCELLED && !hub_calib_running(&c));
    hub_calib_start(&c, NULL, t);
    hub_calib_status(&c, &st);
    CHECK(st.state == HUB_CALIB_WAITING && st.samples == 0u);
    t = feed_n(&c, t, 100u, 100000, 2000, &k);
    hub_calib_status(&c, &st);
    CHECK(hub_calib_to_json(&st, buf, sizeof(buf)) > 0);
    CHECK(strstr(buf, "\"schema\":\"calib/1\"") != NULL && strstr(buf, "\"state\":\"done\"") != NULL);
    CHECK(hub_calib_to_json(&st, small, sizeof(small)) == -1);
}

int main(void)
{
    test_steady_walk();
    test_reversed_sign();
    test_unstable_offers_best_window();
    test_no_motion_and_gaps();
    test_cancel_restart_json();
    if (failures != 0) {
        printf("hub calib: %d failure(s)\n", failures);
        return 1;
    }
    puts("hub calib: OK");
    return 0;
}
