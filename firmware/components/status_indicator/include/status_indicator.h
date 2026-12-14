/* Logique pure (testable sur hôte) de la LED d'état et du bouton — hub §8.
 * Couleurs, rythmes et priorités : propositions à valider sur montage réel. */
#ifndef STATUS_INDICATOR_H
#define STATUS_INDICATOR_H
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    SI_STATE_FATAL = 0,          /* P1 rouge fixe */
    SI_STATE_BUTTON_COUNTDOWN,   /* P2 violet, 1 -> 5 Hz */
    SI_STATE_BUTTON_ERASING,     /* P2 violet fixe */
    SI_STATE_SENSOR_FAULT,       /* P3 rouge 2 éclats / 2 s */
    SI_STATE_MAGNET_FAULT,       /* P4 orange 2 éclats / 2 s */
    SI_STATE_BOOT,               /* P5 blanc fixe */
    SI_STATE_SETUP_IDLE,         /* P6 bleu respiration 3 s */
    SI_STATE_SETUP_CLIENT,       /* P6 bleu respiration 1 s */
    SI_STATE_WPS_WINDOW,         /* P6 cyan 2 Hz */
    SI_STATE_CRED_TRYING,        /* P6 jaune 2 Hz */
    SI_STATE_CRED_OK,            /* P6 vert 3 éclats */
    SI_STATE_CRED_FAILED,        /* P6 rouge 3 éclats */
    SI_STATE_STA_CONNECTING,     /* P7 jaune 1 Hz */
    SI_STATE_STA_NO_DRIVER,      /* P7 vert faible */
    SI_STATE_DRIVER_OK,          /* P7 vert fixe */
    SI_STATE_DRIVER_PROFILE_PENDING, /* P7 vert + éclat orange / 2 s */
    SI_STATE_ROLLER_MOVING,      /* P7 vert respiration selon vitesse */
    SI_STATE_MAGNET_TEST,        /* P8 couleur du verdict, fixe */
    SI_STATE_COUNT
} si_state_t;

typedef struct { uint8_t r, g, b; } si_rgb_t;

typedef enum {
    SI_RHYTHM_SOLID, SI_RHYTHM_BLINK, SI_RHYTHM_BREATHE, SI_RHYTHM_BURSTS,
    SI_RHYTHM_ACCEL_BLINK, SI_RHYTHM_SOLID_WITH_FLASH
} si_rhythm_t;

typedef struct {
    uint8_t priority;      /* 1 = la plus haute */
    si_rgb_t color;
    si_rhythm_t rhythm;
    uint16_t period_ms;    /* période du clignotement / respiration / cycle d'éclats */
    uint8_t bursts;        /* nombre d'éclats (SI_RHYTHM_BURSTS) */
    bool one_shot;         /* éclats joués une fois puis état retiré */
    uint8_t level_pct;     /* intensité relative (vert faible) */
    const char *name;
} si_pattern_t;

const si_pattern_t *si_pattern(si_state_t s);

/* Ensemble des états actifs ; l'état affiché est le plus prioritaire. */
typedef struct {
    uint32_t active;           /* bit par si_state_t */
    uint32_t since_ms[SI_STATE_COUNT];
    uint32_t countdown_elapsed_ms; /* pour SI_STATE_BUTTON_COUNTDOWN */
    uint16_t roller_period_ms;     /* pour SI_STATE_ROLLER_MOVING */
    si_rgb_t magnet_verdict;       /* pour SI_STATE_MAGNET_TEST */
    uint8_t brightness_pct;        /* plafond, 25 % par défaut */
} si_led_t;

void si_led_init(si_led_t *led);
void si_led_set(si_led_t *led, si_state_t s, bool on, uint32_t now_ms);
si_state_t si_led_current(const si_led_t *led); /* SI_STATE_COUNT si aucun */
/* Couleur à envoyer au RMT ; retire les états one-shot terminés. Un défaut
 * (priorité <= 4) reste visible même luminosité à 0. */
si_rgb_t si_led_render(si_led_t *led, uint32_t now_ms);

/* ---- Bouton : échantillonné toutes les 10 ms, anti-rebond 50 ms ---- */
typedef enum {
    SI_BTN_NONE, SI_BTN_SHORT_PRESS /* 1-3 s : WPS */, SI_BTN_COUNTDOWN_START,
    SI_BTN_COUNTDOWN_CANCEL, SI_BTN_LONG_HOLD /* 10 s : effacer Wi-Fi + AP */
} si_btn_event_t;

typedef struct {
    bool stable, raw_last;
    uint32_t raw_since_ms, press_start_ms;
    bool countdown, fired_long;
} si_button_t;

#define SI_BTN_DEBOUNCE_MS 50u
#define SI_BTN_SHORT_MIN_MS 1000u
#define SI_BTN_SHORT_MAX_MS 3000u
#define SI_BTN_LONG_MS 10000u

void si_button_init(si_button_t *b);
si_btn_event_t si_button_sample(si_button_t *b, bool pressed, uint32_t now_ms);
uint32_t si_button_held_ms(const si_button_t *b, uint32_t now_ms);
#endif
