/* Pont avec hub_core (feature/hub-base) : hub_state_t -> si_state_t. */
#ifndef STATUS_INDICATOR_HUB_H
#define STATUS_INDICATOR_HUB_H
#include "hub_state.h"
#include "status_indicator.h"
/* Applique les drapeaux hub_state à la LED (plusieurs états peuvent être
 * actifs ; la table si_ choisit le plus prioritaire, défauts en tête). */
void si_apply_hub_flags(si_led_t *led, uint32_t flags, uint32_t now_ms);
si_state_t si_from_hub_state(hub_state_t s);
#endif
