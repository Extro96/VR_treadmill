/* TC01 configuration channel, ESP32 side (SWR049): pure C codec, host-testable.
 * Same wire layout as pc/core/include/treadmill/config_channel.hpp (the reference).
 * Little-endian, fixed size, decoded field by field. Static 128-byte buffers. */
#ifndef CONFIG_TCP_PROTO_H
#define CONFIG_TCP_PROTO_H

#include <stddef.h>
#include <stdint.h>

#include "hub_profile.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CONFIG_TCP_HEADER_BYTES 16u
#define CONFIG_TCP_PROF_BYTES 48u
#define CONFIG_TCP_PACK_BYTES 24u
#define CONFIG_TCP_BUFFER_BYTES 128u
#define CONFIG_TCP_TYPE_PROF 1u
#define CONFIG_TCP_TYPE_PACK 2u
#define CONFIG_TCP_SCHEMA 1u

typedef enum {
    CONFIG_TCP_VERDICT_APPLIED = 1,
    CONFIG_TCP_VERDICT_DEFERRED = 2,
    CONFIG_TCP_VERDICT_REJECTED_BOUNDS = 3,
    CONFIG_TCP_VERDICT_UNKNOWN_SCHEMA = 4,
} config_tcp_verdict_t;

typedef enum {
    CONFIG_TCP_DECODE_OK = 0,
    CONFIG_TCP_DECODE_INCOMPLETE,
    CONFIG_TCP_DECODE_BAD,
} config_tcp_decode_t;

uint32_t config_tcp_crc32(const uint8_t *data, size_t size);

/* Encodes a PROF from the stored profile (schema 2 model, D-27). Speeds are sent in mdeg/s at
 * the roller, derived from the walking speed: full scale = walk * full_scale_pct / 100,
 * sprint threshold = walk * sprint_start_pct / 100, hysteresis = walk * sprint_hyst_pct / 100.
 * sprint_mode: 0 pulse (click), 1 hold, as treadmill_driver::SprintMode.
 * Returns CONFIG_TCP_PROF_BYTES, or 0 on bad arguments or an invalid profile. */
size_t config_tcp_encode_prof(uint64_t session, uint32_t generation,
                              const hub_treadmill_profile_t *profile, uint8_t *out, size_t capacity);

/* Decodes one PACK from the start of a receive buffer. */
config_tcp_decode_t config_tcp_decode_pack(const uint8_t *data, size_t size, uint64_t expected_session,
                                           uint32_t *generation, config_tcp_verdict_t *verdict);

#ifdef __cplusplus
}
#endif

#endif
