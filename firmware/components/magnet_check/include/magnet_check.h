/*
 * Test de compatibilité aimant (AS5600) — logique pure, sans I2C ni ESP-IDF.
 *
 * Le pilote de capteur fournit, pour chaque échantillon déjà lu par la boucle
 * 100 Hz existante, l'angle brut, AGC, MAGNITUDE et le bit MD (magnet detected).
 * Ce module n'effectue aucune lecture : il ne peut donc pas perturber la
 * cadence I2C. Il accumule les statistiques sur N tours de rouleau (3 par
 * défaut) et rend un verdict accompagné d'un conseil.
 *
 * AGC : 0..128 en alimentation 3,3 V (0..255 en 5 V). Un AGC haut signifie
 * champ faible (gain poussé), un AGC bas signifie champ fort.
 * Les seuils par défaut sont provisoires et devront être calibrés.
 */
#ifndef MAGNET_CHECK_H
#define MAGNET_CHECK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    MAGNET_VERDICT_IN_PROGRESS = 0,
    MAGNET_VERDICT_COMPATIBLE,
    MAGNET_VERDICT_LIMIT,
    MAGNET_VERDICT_TOO_WEAK,
    MAGNET_VERDICT_TOO_STRONG,
    MAGNET_VERDICT_OFF_CENTER,
    MAGNET_VERDICT_ABSENT,
} magnet_verdict_t;

typedef enum {
    MAGNET_ADVICE_NONE = 0,
    MAGNET_ADVICE_MOVE_CLOSER,
    MAGNET_ADVICE_MOVE_AWAY,
    MAGNET_ADVICE_RECENTER,
    MAGNET_ADVICE_CHECK_MAGNET,
} magnet_advice_t;

typedef struct {
    uint8_t agc_max;              /* pleine échelle AGC : 128 en 3,3 V, 255 en 5 V */
    uint8_t agc_ok_min;           /* AGC < agc_ok_min : trop fort */
    uint8_t agc_ok_max;           /* AGC > agc_ok_max : trop faible */
    uint8_t agc_limit_margin;     /* marge en bord de plage => Limite */
    uint16_t magnitude_absent;    /* MAGNITUDE moyenne sous ce seuil => Absent */
    uint16_t magnitude_spread_limit_pct; /* variation crête/moyenne (%) => Limite */
    uint16_t magnitude_spread_max_pct;   /* au-delà => Décentré */
    uint8_t agc_spread_max;       /* variation d'AGC sur un tour au-delà => Décentré */
    uint8_t revolutions;          /* tours de rouleau à observer */
    uint32_t max_samples;         /* garde-fou : fin forcée (rouleau immobile) */
} magnet_check_config_t;

typedef struct {
    uint16_t raw_angle;  /* 0..4095 */
    uint8_t agc;
    uint16_t magnitude;  /* 0..4095 */
    bool magnet_detected; /* bit MD du registre STATUS */
} magnet_check_sample_t;

typedef struct {
    magnet_check_config_t cfg;
    uint32_t samples;
    uint32_t md_missing;
    int32_t travelled;       /* déplacement angulaire cumulé signé, en LSB */
    uint16_t last_angle;
    bool has_last;
    uint8_t agc_min, agc_max;
    uint32_t agc_sum;
    uint16_t mag_min, mag_max;
    uint32_t mag_sum;
} magnet_check_t;

typedef struct {
    magnet_verdict_t verdict;
    magnet_advice_t advice;
    uint32_t samples;
    float revolutions_done;
    uint8_t agc_min, agc_max;
    float agc_mean;
    uint16_t magnitude_min, magnitude_max;
    float magnitude_mean;
    float magnitude_spread_pct;
    uint32_t md_missing;
} magnet_check_result_t;

void magnet_check_default_config(magnet_check_config_t *cfg);
void magnet_check_start(magnet_check_t *mc, const magnet_check_config_t *cfg);
/* Renvoie true lorsque le test est terminé (tours atteints ou garde-fou). */
bool magnet_check_feed(magnet_check_t *mc, const magnet_check_sample_t *s);
bool magnet_check_done(const magnet_check_t *mc);
void magnet_check_result(const magnet_check_t *mc, magnet_check_result_t *out);

const char *magnet_verdict_name(magnet_verdict_t v);   /* identifiant JSON */
const char *magnet_verdict_label(magnet_verdict_t v);  /* libellé FR */
const char *magnet_advice_name(magnet_advice_t a);
const char *magnet_advice_label(magnet_advice_t a);

/* Sérialise le résultat en JSON pour l'endpoint du hub.
 * Renvoie la longueur écrite (sans le \0) ou -1 si le tampon est trop petit. */
int magnet_check_to_json(const magnet_check_result_t *r, char *buf, size_t len);

#ifdef __cplusplus
}
#endif

#endif
