#include "magnet_test.h"
#include <stdio.h>
#include <string.h>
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
    if (!f) puts("hub magnet_test: OK");
    return f != 0;
}
