/* Magnet placement test from AS5600 AGC and MAGNITUDE registers. */
#ifndef MAGNET_TEST_H
#define MAGNET_TEST_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "magnet_check.h"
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
/* Starts a 3-turn test (non-blocking). Samples come from the existing 100 Hz
 * acquisition loop through magnet_test_on_sample(): no extra I2C traffic.
 * On completion publishes HUB_EVT_MAGNET_TEST_RESULT with
 * arg = hub_magnet_verdict_t and aux = detailed magnet_verdict_t.
 * Returns 0, or -1 if a test is already running. */
int magnet_test_run(void);
int magnet_test_run_with(const magnet_check_config_t *cfg);
void magnet_test_on_sample(const magnet_check_sample_t *sample);
bool magnet_test_running(void);
/* Latest (or in-progress) result; JSON via magnet_check_to_json(). */
void magnet_test_last_result(magnet_check_result_t *out);
hub_magnet_verdict_t magnet_test_to_hub_verdict(magnet_verdict_t v);
/* Live view for GET /api/magnet, polled by the hub page: last AGC/MAGNITUDE
 * sample (updated even outside a test), test progress and verdict.
 * Returns the length written, or -1 if buf is too small (512 B is enough). */
int magnet_test_live_json(char *buf, size_t len);
#ifdef __cplusplus
}
#endif
#endif
