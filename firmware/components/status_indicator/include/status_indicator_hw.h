/* Pilote matériel (ESP-IDF) : LED via RMT + encodeur d'octets, bouton GPIO. */
#ifndef STATUS_INDICATOR_HW_H
#define STATUS_INDICATOR_HW_H
#include <stdbool.h>
#include "esp_err.h"
#include "status_indicator.h"

esp_err_t si_hw_init(void);
/* Envoie une trame statique de 3 octets (GRB), non bloquant. */
esp_err_t si_hw_led_write(si_rgb_t c);
/* Niveau du bouton, true = appuyé (actif bas). */
bool si_hw_button_pressed(void);
#endif
