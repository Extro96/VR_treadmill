/* User button: short press and 10 s hold (factory reset). */
#ifndef BUTTON_H
#define BUTTON_H
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define BUTTON_LONG_PRESS_MS 10000u
#define BUTTON_SAMPLE_MS 10u
#define BUTTON_DEBOUNCE_MS 50u
#define BUTTON_COUNTDOWN_MS 3000u /* hold 3..10 s: visible countdown */
typedef enum { BUTTON_NONE = 0, BUTTON_SHORT, BUTTON_LONG, BUTTON_LONG_ARMED } button_action_t;
typedef struct {
    bool pressed;
    bool armed;
    uint32_t since_ms;
    uint32_t last_change_ms;
} button_fsm_t;
/* Pure debounced FSM, host-testable: feed raw level + time. */
void button_fsm_init(button_fsm_t *fsm);
button_action_t button_fsm_update(button_fsm_t *fsm, bool level_pressed, uint32_t now_ms);
/* Target: GPIO polling task publishing HUB_EVT_BUTTON_*. */
int button_start(int gpio);
#ifdef __cplusplus
}
#endif
#endif
