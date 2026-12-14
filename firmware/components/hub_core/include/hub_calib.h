/* Walking speed calibration by stabilisation detection (hub-configuration.md §12, SWR058).
 *
 * Pure C, no SDK: fed with the roller speed at the hub's live cadence (10 Hz), it waits for
 * the user to walk, then for the speed to settle: the coefficient of variation (standard
 * deviation / mean) of a sliding window must stay under a threshold during a hold time. The
 * result is the mean of the last window, every sample of which lies inside steady windows,
 * so the end of an acceleration never biases it. Bounded by a maximal duration:
 * if the speed never settles, the most regular window seen is offered as "unstable".
 * Static storage only (D-09): the window is a fixed array inside the context. */
#ifndef HUB_CALIB_H
#define HUB_CALIB_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HUB_CALIB_WINDOW_MAX 64u

typedef enum {
    HUB_CALIB_IDLE = 0,    /* never started */
    HUB_CALIB_WAITING,     /* started, the user is not walking yet */
    HUB_CALIB_SETTLING,    /* walking, waiting for a steady speed */
    HUB_CALIB_DONE,        /* steady speed found: result valid */
    HUB_CALIB_UNSTABLE,    /* maximal duration reached while walking: best window offered */
    HUB_CALIB_NO_MOTION,   /* maximal duration reached without walking */
    HUB_CALIB_CANCELLED,
} hub_calib_state_t;

typedef struct {
    uint32_t window_samples;     /* sliding window, samples (30 = 3 s at 10 Hz) */
    uint32_t hold_samples;       /* consecutive steady samples required after the window */
    uint32_t cv_max_permille;    /* steady when std / mean <= this */
    uint32_t min_speed_mdeg_s;   /* a window whose mean is lower is "not walking" */
    uint64_t max_duration_us;    /* from start */
} hub_calib_config_t;

typedef struct {
    hub_calib_state_t state;
    uint32_t elapsed_ms;
    uint32_t samples;            /* valid samples in the current window */
    uint32_t window_samples;
    uint32_t mean_mdeg_s;        /* current window, 0 when not full */
    uint32_t cv_permille;        /* current window, 0 when not full */
    uint32_t cv_max_permille;
    uint32_t hold_permille;      /* steady progress, 0..1000 */
    uint32_t result_mdeg_s;      /* DONE or UNSTABLE, else 0 */
    uint32_t result_cv_permille;
} hub_calib_status_t;

typedef struct {
    hub_calib_config_t cfg;
    hub_calib_state_t state;
    uint64_t start_us;
    uint64_t now_us;
    uint32_t window[HUB_CALIB_WINDOW_MAX];
    uint32_t head;
    uint32_t count;
    uint32_t mean;
    uint32_t cv;
    uint32_t hold;
    uint32_t best_mean;
    uint32_t best_cv;
    bool has_best;
    uint32_t result;
    uint32_t result_cv;
} hub_calib_t;

/* Proposed values, to calibrate on the treadmill: 3 s window, 3 s hold, CV <= 12 %,
 * walking from 20 deg/s, 30 s maximum. */
void hub_calib_default_config(hub_calib_config_t *cfg);

/* Zeroed context = IDLE. start() (re)starts a measurement; cfg NULL = defaults. */
void hub_calib_init(hub_calib_t *c);
void hub_calib_start(hub_calib_t *c, const hub_calib_config_t *cfg, uint64_t now_us);
void hub_calib_cancel(hub_calib_t *c);
bool hub_calib_running(const hub_calib_t *c);

/* One sample. speed_valid false (no fresh speed) empties the window: a gap never counts as
 * steady. The sign is ignored (mounting direction). Also advances the timeout. */
void hub_calib_feed(hub_calib_t *c, uint64_t now_us, bool speed_valid, int32_t speed_mdeg_s);

void hub_calib_status(const hub_calib_t *c, hub_calib_status_t *out);
const char *hub_calib_state_name(hub_calib_state_t state);

/* GET /api/calib body, schema "calib/1". Returns the length, or -1 if it does not fit. */
int hub_calib_to_json(const hub_calib_status_t *s, char *buf, size_t len);

#ifdef __cplusplus
}
#endif

#endif
