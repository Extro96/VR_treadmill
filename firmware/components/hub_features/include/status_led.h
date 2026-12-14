/* Addressable RGB status LED: one pattern per hub_state_t. */
#ifndef STATUS_LED_H
#define STATUS_LED_H
#include <stdint.h>
#include "hub_state.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef enum { LED_SOLID = 0, LED_BLINK_SLOW, LED_BLINK_FAST, LED_PULSE } led_mode_t;
typedef struct {
    uint8_t r, g, b;
    led_mode_t mode;
} led_pattern_t;
/* Pure mapping, host-testable. */
led_pattern_t status_led_pattern_for(hub_state_t state);
/* Subscribes to HUB_EVT_STATE_CHANGED and drives the LED. */
int status_led_start(int gpio);
#ifdef __cplusplus
}
#endif
#endif
