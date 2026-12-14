/* Adaptateur hub -> magnet_check : classification d'un échantillon isolé
 * avec les mêmes seuils que le test sur 3 tours (magnet_check). */
#include "magnet_test.h"

#include "magnet_check.h"

#define AS5600_STATUS_MD 0x20u

hub_magnet_verdict_t magnet_test_classify(const magnet_sample_t *sample)
{
    if (sample == NULL) {
        return HUB_MAGNET_UNKNOWN;
    }
    magnet_check_config_t cfg;
    magnet_check_default_config(&cfg);
    if ((sample->status & AS5600_STATUS_MD) == 0u || sample->magnitude < cfg.magnitude_absent) {
        return HUB_MAGNET_ABSENT;
    }
    if (sample->agc > cfg.agc_ok_max) {
        return HUB_MAGNET_TOO_WEAK;
    }
    if (sample->agc < cfg.agc_ok_min) {
        return HUB_MAGNET_TOO_STRONG;
    }
    return HUB_MAGNET_OK;
}

const char *magnet_test_verdict_name(hub_magnet_verdict_t verdict)
{
    switch (verdict) {
    case HUB_MAGNET_OK: return "ok";
    case HUB_MAGNET_TOO_WEAK: return "too_weak";
    case HUB_MAGNET_TOO_STRONG: return "too_strong";
    case HUB_MAGNET_ABSENT: return "absent";
    case HUB_MAGNET_UNKNOWN: break;
    }
    return "unknown";
}
