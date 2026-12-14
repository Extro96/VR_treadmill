/**
 * \file onboard_hub_form.h
 * \brief Bounded, validated parsing of hub POST bodies (SWR038-053, hub-configuration.md §5).
 *
 * Pure C, no SDK dependency, so it can be unit-tested on the host.
 * Bounds are provisional (D-24 still to be validated).
 */
#ifndef ONBOARD_HUB_FORM_H
#define ONBOARD_HUB_FORM_H

#include <stdint.h>
#include <stddef.h>

#define HUB_FORM_MAX_BODY      512U  /*!< Larger bodies are answered with 413. */
#define HUB_SSID_MAX           32U
#define HUB_PASSWORD_MAX       64U

typedef enum
{
    HUB_FORM_OK = 0,
    HUB_FORM_TOO_LARGE,      /*!< Body over HUB_FORM_MAX_BODY: 413. */
    HUB_FORM_MALFORMED,      /*!< Bad encoding: 400. */
    HUB_FORM_UNKNOWN_FIELD,  /*!< Field not in the schema: 400, field named. */
    HUB_FORM_OUT_OF_RANGE,   /*!< Value outside bounds: 400, field named. */
} hub_form_status_t;

/** Treadmill and game settings carried by /api/profile (ESP32 side, §6). */
typedef struct
{
    int8_t   direction;          /*!< Mounting direction, -1 or +1. */
    uint32_t roller_diameter_um; /*!< Roller diameter, 10000..100000 µm. */
    uint16_t stick_gain_milli;   /*!< Stick gain x1000, 100..5000. */
    uint16_t max_injection_milli;/*!< Max stick injection x1000, 100..1000. */
    uint16_t sprint_speed_mm_s;  /*!< Sprint threshold, 0 (off)..5000 mm/s. */
} hub_profile_t;

/** Wi-Fi credentials from /api/wifi/connect. The password is never echoed. */
typedef struct
{
    char ssid[HUB_SSID_MAX + 1U];
    char password[HUB_PASSWORD_MAX + 1U];
} hub_wifi_credentials_t;

/**
 * \brief Applies a urlencoded body onto a copy of \p current; \p out is only
 *        written when every field is valid (no partial update).
 * \param bad_field  Set to the rejected field name (static string) or NULL.
 */
hub_form_status_t hub_form_parse_profile(const char* body, size_t length, const hub_profile_t* current,
                                         hub_profile_t* out, const char** bad_field);

hub_form_status_t hub_form_parse_wifi(const char* body, size_t length, hub_wifi_credentials_t* out,
                                      const char** bad_field);

/** \brief Writes the profile as JSON (schema "profile/1"); returns length or -1. */
int32_t hub_form_profile_json(const hub_profile_t* profile, char* out, size_t capacity);

/** \brief POST guard: an Origin header, when present, must match the served host. */
int32_t hub_form_origin_allowed(const char* origin, const char* host);

#endif
