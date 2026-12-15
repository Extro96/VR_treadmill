/**
 * \file hub_http_form.h
 * \brief Bounded, validated parsing of hub POST bodies (SWR038-053, hub-configuration.md §5).
 *
 * Pure C, no SDK dependency, so it can be unit-tested on the host.
 * Field bounds come from hub_profile.h (D-24, D-27, provisional);
 * they are checked here per field so the reply can name the rejected one.
 */
#ifndef HUB_HTTP_FORM_H
#define HUB_HTTP_FORM_H

#include <stdint.h>
#include <stddef.h>

#include "hub_profile.h"

#define HUB_FORM_MAX_BODY      512U  /*!< Larger bodies are answered with 413. */

typedef enum
{
    HUB_FORM_OK = 0,
    HUB_FORM_TOO_LARGE,      /*!< Body over HUB_FORM_MAX_BODY: 413. */
    HUB_FORM_MALFORMED,      /*!< Bad encoding: 400. */
    HUB_FORM_UNKNOWN_FIELD,  /*!< Field not in the schema: 400, field named. */
    HUB_FORM_OUT_OF_RANGE,   /*!< Value outside bounds: 400, field named. */
} hub_form_status_t;


/**
 * \brief Applies a urlencoded body onto a copy of \p current; \p out is only
 *        written when every field is valid (no partial update).
 * \param bad_field  Set to the rejected field name (static string) or NULL.
 */
hub_form_status_t hub_form_parse_profile(const char* body, size_t length, const hub_treadmill_profile_t* current,
                                         hub_treadmill_profile_t* out, const char** bad_field);

hub_form_status_t hub_form_parse_wifi(const char* body, size_t length, hub_wifi_credentials_t* out,
                                      const char** bad_field);

/** \brief Writes the profile as JSON (schema "profile/2", derived speeds in mdeg/s); returns length or -1. */
int32_t hub_form_profile_json(const hub_treadmill_profile_t* profile, char* out, size_t capacity);

/** \brief POST guard: an Origin header, when present, must match the served host. */
int32_t hub_form_origin_allowed(const char* origin, const char* host);

#endif
