#include "treadmill/config_channel.hpp"

namespace treadmill::config {
namespace {

std::uint16_t rd16(const std::uint8_t* p) { return static_cast<std::uint16_t>(p[0] | (p[1] << 8)); }
std::uint32_t rd32(const std::uint8_t* p) {
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}
std::uint64_t rd64(const std::uint8_t* p) {
    return static_cast<std::uint64_t>(rd32(p)) | (static_cast<std::uint64_t>(rd32(p + 4)) << 32);
}
void wr16(std::uint8_t* p, std::uint16_t v) { p[0] = static_cast<std::uint8_t>(v); p[1] = static_cast<std::uint8_t>(v >> 8); }
void wr32(std::uint8_t* p, std::uint32_t v) { for (int i = 0; i < 4; ++i) p[i] = static_cast<std::uint8_t>(v >> (8 * i)); }
void wr64(std::uint8_t* p, std::uint64_t v) { wr32(p, static_cast<std::uint32_t>(v)); wr32(p + 4, static_cast<std::uint32_t>(v >> 32)); }

void write_header(std::uint8_t* out, std::uint16_t type, std::uint16_t length, std::uint64_t session) {
    for (int i = 0; i < 4; ++i) out[i] = kMagic[i];
    wr16(out + 4, type);
    wr16(out + 6, length);
    wr64(out + 8, session);
}

DecodeStatus check_frame(const std::uint8_t* data, std::size_t size, std::uint16_t type,
                         std::size_t payload, std::uint64_t& session) {
    Header h;
    const DecodeStatus s = decode_header(data, size, h);
    if (s != DecodeStatus::Ok) return s;
    if (h.type != type) return DecodeStatus::BadType;
    if (h.length != payload) return DecodeStatus::BadLength;
    if (size < kHeaderBytes + payload) return DecodeStatus::Incomplete;
    if (size > kHeaderBytes + payload) return DecodeStatus::BadLength;
    session = h.session;
    return DecodeStatus::Ok;
}

} // namespace

std::uint32_t crc32(const std::uint8_t* data, std::size_t size) noexcept {
    std::uint32_t crc = 0xFFFFFFFFu;
    for (std::size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

DecodeStatus decode_header(const std::uint8_t* data, std::size_t size, Header& out) noexcept {
    if (size < kHeaderBytes) return DecodeStatus::Incomplete;
    for (int i = 0; i < 4; ++i)
        if (data[i] != kMagic[i]) return DecodeStatus::BadMagic;
    Header h;
    h.type = rd16(data + 4);
    h.length = rd16(data + 6);
    h.session = rd64(data + 8);
    if (h.type != kTypeProf && h.type != kTypePack) return DecodeStatus::BadType;
    if (h.length + kHeaderBytes > kMaxMessageBytes) return DecodeStatus::BadLength;
    if (h.session == 0) return DecodeStatus::ZeroSession;
    out = h;
    return DecodeStatus::Ok;
}

DecodeStatus decode_prof(const std::uint8_t* data, std::size_t size, std::uint64_t& session,
                         GameProfile& out) noexcept {
    std::uint64_t s = 0;
    const DecodeStatus st = check_frame(data, size, kTypeProf, kProfPayloadBytes, s);
    if (st != DecodeStatus::Ok) return st;
    const std::uint8_t* p = data + kHeaderBytes;
    if (crc32(p, kProfPayloadBytes - 4) != rd32(p + 28)) return DecodeStatus::BadCrc;
    if (rd16(p + 2) != 0 || rd16(p + 26) != 0) return DecodeStatus::BadReserved;
    GameProfile g;
    g.schema = rd16(p);
    g.generation = rd32(p + 4);
    if (g.generation == 0) return DecodeStatus::ZeroGeneration;
    g.stick_full_scale_mdeg_per_s = rd32(p + 8);
    g.max_injection_permille = rd16(p + 12);
    const std::uint8_t enabled = p[14];
    g.sprint_enabled = enabled != 0;
    g.sprint_mode = p[15];
    g.sprint_threshold_mdeg_per_s = rd32(p + 16);
    g.sprint_hysteresis_mdeg_per_s = rd32(p + 20);
    g.sprint_pulse_ms = rd16(p + 24);
    if (enabled > 1) g.sprint_mode = 0xFF; // forces a bounds refusal, never a silent coercion
    session = s;
    out = g;
    return DecodeStatus::Ok;
}

DecodeStatus decode_pack(const std::uint8_t* data, std::size_t size, std::uint64_t& session,
                         Ack& out) noexcept {
    std::uint64_t s = 0;
    const DecodeStatus st = check_frame(data, size, kTypePack, kPackPayloadBytes, s);
    if (st != DecodeStatus::Ok) return st;
    const std::uint8_t* p = data + kHeaderBytes;
    if (p[5] != 0 || p[6] != 0 || p[7] != 0) return DecodeStatus::BadReserved;
    const std::uint32_t gen = rd32(p);
    if (gen == 0) return DecodeStatus::ZeroGeneration;
    if (p[4] < 1 || p[4] > 4) return DecodeStatus::BadVerdict;
    session = s;
    out.generation = gen;
    out.verdict = static_cast<Verdict>(p[4]);
    return DecodeStatus::Ok;
}

std::size_t encode_prof(std::uint64_t session, const GameProfile& g, std::uint8_t* out,
                        std::size_t capacity) noexcept {
    if (capacity < kProfBytes) return 0;
    write_header(out, kTypeProf, kProfPayloadBytes, session);
    std::uint8_t* p = out + kHeaderBytes;
    wr16(p, g.schema);
    wr16(p + 2, 0);
    wr32(p + 4, g.generation);
    wr32(p + 8, g.stick_full_scale_mdeg_per_s);
    wr16(p + 12, g.max_injection_permille);
    p[14] = g.sprint_enabled ? 1 : 0;
    p[15] = g.sprint_mode;
    wr32(p + 16, g.sprint_threshold_mdeg_per_s);
    wr32(p + 20, g.sprint_hysteresis_mdeg_per_s);
    wr16(p + 24, g.sprint_pulse_ms);
    wr16(p + 26, 0);
    wr32(p + 28, crc32(p, kProfPayloadBytes - 4));
    return kProfBytes;
}

std::size_t encode_pack(std::uint64_t session, const Ack& a, std::uint8_t* out,
                        std::size_t capacity) noexcept {
    if (capacity < kPackBytes) return 0;
    write_header(out, kTypePack, kPackPayloadBytes, session);
    std::uint8_t* p = out + kHeaderBytes;
    wr32(p, a.generation);
    p[4] = static_cast<std::uint8_t>(a.verdict);
    p[5] = p[6] = p[7] = 0;
    return kPackBytes;
}

bool within_bounds(const GameProfile& g) noexcept {
    if (g.stick_full_scale_mdeg_per_s < kStickFullScaleMin || g.stick_full_scale_mdeg_per_s > kStickFullScaleMax)
        return false;
    if (g.max_injection_permille > kMaxInjectionMax) return false;
    if (g.sprint_mode > kSprintModeMax) return false;
    if (g.sprint_threshold_mdeg_per_s > g.stick_full_scale_mdeg_per_s) return false;
    if (g.sprint_hysteresis_mdeg_per_s > g.sprint_threshold_mdeg_per_s) return false;
    if (g.sprint_pulse_ms > kSprintPulseMaxMs) return false;
    return true;
}

void ProfileApplier::reset(std::uint64_t session) noexcept {
    session_ = session;
    has_active_ = false;
    has_pending_ = false;
}

Ack ProfileApplier::on_profile(std::uint64_t session, const GameProfile& p, bool in_motion) noexcept {
    if (session != session_) reset(session);
    Ack ack{p.generation, Verdict::Applied};
    if (p.schema != kSchemaVersion) {
        ack.verdict = Verdict::UnknownSchema;
        return ack;
    }
    if (!within_bounds(p)) {
        ack.verdict = Verdict::RejectedBounds;
        return ack;
    }
    if (in_motion) {
        pending_ = p; // a newer pending profile replaces an older one
        has_pending_ = true;
        ack.verdict = Verdict::DeferredInMotion;
        return ack;
    }
    active_ = p;
    has_active_ = true;
    has_pending_ = false;
    return ack;
}

bool ProfileApplier::on_motion_state(bool in_motion, Ack& ack) noexcept {
    if (in_motion || !has_pending_) return false;
    active_ = pending_;
    has_active_ = true;
    has_pending_ = false;
    ack = Ack{active_.generation, Verdict::Applied};
    return true;
}

} // namespace treadmill::config
