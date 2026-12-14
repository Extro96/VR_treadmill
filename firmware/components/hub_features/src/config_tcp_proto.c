#include "config_tcp_proto.h"

static void wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void wr32(uint8_t *p, uint32_t v)
{
    for (int i = 0; i < 4; ++i) {
        p[i] = (uint8_t)(v >> (8 * i));
    }
}
static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void write_header(uint8_t *out, uint16_t type, uint16_t length, uint64_t session)
{
    out[0] = 'T'; out[1] = 'C'; out[2] = '0'; out[3] = '1';
    wr16(out + 4, type);
    wr16(out + 6, length);
    wr32(out + 8, (uint32_t)session);
    wr32(out + 12, (uint32_t)(session >> 32));
}

uint32_t config_tcp_crc32(const uint8_t *data, size_t size)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return ~crc;
}

/* mm/s at the belt -> mdeg/s at the roller, integer only (no float on the hot path). */
static uint32_t full_scale_mdeg_per_s(uint32_t mm_s, uint32_t diameter_um)
{
    /* deg/s = mm/s * 360 / (pi * d_mm); mdeg/s = mm_s * 360e3 * 1e3 / (pi * d_um) */
    const uint64_t num = (uint64_t)mm_s * 360000000ull * 1000ull;
    const uint64_t den = ((uint64_t)diameter_um * 3141593ull) / 1000ull; /* pi * d_um * 1000 */
    if (den == 0u) {
        return 0u;
    }
    const uint64_t v = num / den;
    return v > 0xFFFFFFFFull ? 0xFFFFFFFFu : (uint32_t)v;
}

size_t config_tcp_encode_prof(uint64_t session, uint32_t generation,
                              const hub_treadmill_profile_t *profile, uint8_t *out, size_t capacity)
{
    if (profile == NULL || out == NULL || capacity < CONFIG_TCP_PROF_BYTES || session == 0u || generation == 0u) {
        return 0u;
    }
    write_header(out, CONFIG_TCP_TYPE_PROF, CONFIG_TCP_PROF_BYTES - CONFIG_TCP_HEADER_BYTES, session);
    uint8_t *p = out + CONFIG_TCP_HEADER_BYTES;
    const uint32_t full_scale = full_scale_mdeg_per_s(profile->full_scale_mm_s, profile->roller_diameter_um);
    const uint32_t threshold = full_scale_mdeg_per_s(profile->sprint_threshold_mm_s, profile->roller_diameter_um);
    wr16(p, CONFIG_TCP_SCHEMA);
    wr16(p + 2, 0u);
    wr32(p + 4, generation);
    wr32(p + 8, full_scale);
    wr16(p + 12, profile->max_injection_permille);
    p[14] = profile->sprint_threshold_mm_s != 0u ? 1u : 0u;
    p[15] = 0u;
    wr32(p + 16, threshold);
    wr32(p + 20, 0u);
    wr16(p + 24, 0u);
    wr16(p + 26, 0u);
    wr32(p + 28, config_tcp_crc32(p, 28u));
    return CONFIG_TCP_PROF_BYTES;
}

config_tcp_decode_t config_tcp_decode_pack(const uint8_t *data, size_t size, uint64_t expected_session,
                                           uint32_t *generation, config_tcp_verdict_t *verdict)
{
    if (data == NULL || generation == NULL || verdict == NULL) {
        return CONFIG_TCP_DECODE_BAD;
    }
    if (size < CONFIG_TCP_PACK_BYTES) {
        return CONFIG_TCP_DECODE_INCOMPLETE;
    }
    if (data[0] != 'T' || data[1] != 'C' || data[2] != '0' || data[3] != '1') {
        return CONFIG_TCP_DECODE_BAD;
    }
    const uint16_t type = (uint16_t)(data[4] | (data[5] << 8));
    const uint16_t length = (uint16_t)(data[6] | (data[7] << 8));
    const uint64_t session = (uint64_t)rd32(data + 8) | ((uint64_t)rd32(data + 12) << 32);
    if (type != CONFIG_TCP_TYPE_PACK || length != CONFIG_TCP_PACK_BYTES - CONFIG_TCP_HEADER_BYTES ||
        session != expected_session) {
        return CONFIG_TCP_DECODE_BAD;
    }
    const uint8_t *p = data + CONFIG_TCP_HEADER_BYTES;
    const uint32_t gen = rd32(p);
    if (gen == 0u || p[4] < 1u || p[4] > 4u || p[5] != 0u || p[6] != 0u || p[7] != 0u) {
        return CONFIG_TCP_DECODE_BAD;
    }
    *generation = gen;
    *verdict = (config_tcp_verdict_t)p[4];
    return CONFIG_TCP_DECODE_OK;
}
