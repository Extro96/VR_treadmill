/* Magnet placement test from AS5600 AGC and MAGNITUDE registers. */
#ifndef MAGNET_TEST_H
#define MAGNET_TEST_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef enum {
    HUB_MAGNET_UNKNOWN = 0,
    HUB_MAGNET_OK,
    HUB_MAGNET_TOO_WEAK,   /* too far / AGC saturated high */
    HUB_MAGNET_TOO_STRONG, /* too close / AGC saturated low */
    HUB_MAGNET_ABSENT,
} hub_magnet_verdict_t;
typedef struct {
    uint8_t agc;
    uint16_t magnitude;
    uint8_t status; /* AS5600 STATUS register (MD/ML/MH) */
} magnet_sample_t;
/* Pure classification, host-testable. */
hub_magnet_verdict_t magnet_test_classify(const magnet_sample_t *sample);
const char *magnet_test_verdict_name(hub_magnet_verdict_t verdict);
/* Runs a sampling window and publishes HUB_EVT_MAGNET_TEST_RESULT. */
int magnet_test_run(void);
#ifdef __cplusplus
}
#endif
#endif
