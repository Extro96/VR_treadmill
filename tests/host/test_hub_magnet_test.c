#include "magnet_test.h"
#include <stdio.h>
#include <string.h>
#include "hub_event.h"
static int got = -1, got_aux = -1;
static void on_res(const hub_event_t *e, void *ctx) { (void)ctx; got = (int)e->arg; got_aux = (int)e->aux; }
static int f;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%d: %s\n", __LINE__, #c); f++; } } while (0)
int main(void)
{
    magnet_sample_t s = { .agc = 64, .magnitude = 2000, .status = 0x20 };
    CHECK(magnet_test_classify(&s) == HUB_MAGNET_OK);
    s.agc = 125; CHECK(magnet_test_classify(&s) == HUB_MAGNET_TOO_WEAK);
    s.agc = 3; CHECK(magnet_test_classify(&s) == HUB_MAGNET_TOO_STRONG);
    s.status = 0; CHECK(magnet_test_classify(&s) == HUB_MAGNET_ABSENT);
    CHECK(magnet_test_classify(NULL) == HUB_MAGNET_UNKNOWN);
    CHECK(strcmp(magnet_test_verdict_name(HUB_MAGNET_OK), "ok") == 0);
    hub_event_reset();
    CHECK(hub_event_subscribe(HUB_EVT_MAGNET_TEST_RESULT, on_res, NULL));
    CHECK(magnet_test_run() == 0);
    CHECK(magnet_test_run() == -1);
    for (int i = 0; i < 400 && magnet_test_running(); ++i) {
        magnet_check_sample_t m = { .raw_angle = (uint16_t)((i * 40) & 0x0FFF), .agc = 120, .magnitude = 700, .magnet_detected = true };
        magnet_test_on_sample(&m);
    }
    CHECK(!magnet_test_running());
    CHECK(got == HUB_MAGNET_TOO_WEAK);
    CHECK(got_aux == MAGNET_VERDICT_TOO_WEAK);
    magnet_check_result_t r;
    magnet_test_last_result(&r);
    CHECK(r.advice == MAGNET_ADVICE_MOVE_CLOSER);
    {
        char buf[512];
        int n = magnet_test_live_json(buf, sizeof(buf));
        CHECK(n > 0 && (size_t)n == strlen(buf));
        CHECK(strstr(buf, "\"running\":false") != NULL);
        CHECK(strstr(buf, "\"live\":{\"agc\":120,") != NULL);
        CHECK(strstr(buf, "\"magnitude\":700") != NULL);
        CHECK(strstr(buf, "\"verdict\":") != NULL);
        CHECK(buf[n - 1] == '}');
        CHECK(magnet_test_live_json(buf, 40) == -1);
    }
    if (!f) puts("hub magnet_test: OK");
    return f != 0;
}
