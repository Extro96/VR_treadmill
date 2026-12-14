/* Implémente l'interface button.h de hub-base au-dessus de si_button.
 * Écart : l'anti-rebond suit le §8 (50 ms, SI_BTN_DEBOUNCE_MS) et non
 * BUTTON_DEBOUNCE_MS (30 ms) ; à aligner dans hub-base. */
#include "button.h"
#include "status_indicator.h"

static si_button_t s_btn;

void button_fsm_init(button_fsm_t *fsm)
{
    *fsm = (button_fsm_t){0};
    si_button_init(&s_btn);
}

button_action_t button_fsm_update(button_fsm_t *fsm, bool level, uint32_t now)
{
    si_btn_event_t e = si_button_sample(&s_btn, level, now);
    fsm->pressed = s_btn.stable;
    fsm->since_ms = s_btn.press_start_ms;
    fsm->last_change_ms = s_btn.raw_since_ms;
    switch (e) {
    case SI_BTN_SHORT_PRESS: return BUTTON_SHORT;
    case SI_BTN_COUNTDOWN_START: fsm->armed = true; return BUTTON_LONG_ARMED;
    case SI_BTN_COUNTDOWN_CANCEL: fsm->armed = false; return BUTTON_NONE;
    case SI_BTN_LONG_HOLD: fsm->armed = false; return BUTTON_LONG;
    default: return BUTTON_NONE;
    }
}
