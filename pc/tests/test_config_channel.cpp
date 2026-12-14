// TST038/TST039 host tests: TC01 codec, driver bounds and apply-at-stop policy.
#include <array>
#include <cstdint>

#include "test_harness.hpp"
#include "treadmill/config_channel.hpp"

using namespace treadmill::config;

namespace {

constexpr std::uint64_t kSession = 0x1122334455667788ull;

GameProfile sample() {
    GameProfile g;
    g.generation = 7;
    g.stick_full_scale_mdeg_per_s = 360'000;
    g.max_injection_permille = 800;
    g.sprint_enabled = true;
    g.sprint_mode = 1;
    g.sprint_threshold_mdeg_per_s = 300'000;
    g.sprint_hysteresis_mdeg_per_s = 20'000;
    g.sprint_pulse_ms = 150;
    return g;
}

std::array<std::uint8_t, kProfBytes> prof_bytes(const GameProfile& g) {
    std::array<std::uint8_t, kProfBytes> b{};
    encode_prof(kSession, g, b.data(), b.size());
    return b;
}

void test_crc32_reference() {
    const std::uint8_t text[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
    CHECK_EQ(crc32(text, sizeof text), 0xCBF43926u);
}

void test_prof_round_trip() {
    const auto b = prof_bytes(sample());
    std::uint64_t session = 0;
    GameProfile g;
    CHECK(decode_prof(b.data(), b.size(), session, g) == DecodeStatus::Ok);
    CHECK_EQ(session, kSession);
    CHECK_EQ(g.generation, 7);
    CHECK_EQ(g.stick_full_scale_mdeg_per_s, 360'000);
    CHECK_EQ(g.max_injection_permille, 800);
    CHECK(g.sprint_enabled);
    CHECK_EQ(g.sprint_mode, 1);
    CHECK_EQ(g.sprint_threshold_mdeg_per_s, 300'000);
    CHECK_EQ(g.sprint_hysteresis_mdeg_per_s, 20'000);
    CHECK_EQ(g.sprint_pulse_ms, 150);
}

void test_prof_rejections() {
    std::uint64_t session = 0;
    GameProfile g;
    auto b = prof_bytes(sample());
    CHECK(decode_prof(b.data(), b.size() - 1, session, g) == DecodeStatus::Incomplete);
    CHECK(decode_prof(b.data(), 3, session, g) == DecodeStatus::Incomplete);
    b[0] = 'X';
    CHECK(decode_prof(b.data(), b.size(), session, g) == DecodeStatus::BadMagic);
    b = prof_bytes(sample());
    b[kHeaderBytes + 9] ^= 0x01; // payload flip
    CHECK(decode_prof(b.data(), b.size(), session, g) == DecodeStatus::BadCrc);
    b = prof_bytes(sample());
    b[6] = 31; // length
    CHECK(decode_prof(b.data(), b.size(), session, g) == DecodeStatus::BadLength);
    b = prof_bytes(sample());
    b[4] = 2; // PACK type
    CHECK(decode_prof(b.data(), b.size(), session, g) == DecodeStatus::BadType);
    b[4] = 9;
    CHECK(decode_prof(b.data(), b.size(), session, g) == DecodeStatus::BadType);
    std::array<std::uint8_t, kProfBytes> z{};
    encode_prof(0, sample(), z.data(), z.size());
    CHECK(decode_prof(z.data(), z.size(), session, g) == DecodeStatus::ZeroSession);
    GameProfile zero_gen = sample();
    zero_gen.generation = 0;
    b = prof_bytes(zero_gen);
    CHECK(decode_prof(b.data(), b.size(), session, g) == DecodeStatus::ZeroGeneration);
    std::array<std::uint8_t, kProfBytes - 1> small{};
    CHECK_EQ(encode_prof(kSession, sample(), small.data(), small.size()), 0);
}

void test_pack_round_trip() {
    std::array<std::uint8_t, kPackBytes> b{};
    CHECK_EQ(encode_pack(kSession, Ack{9, Verdict::DeferredInMotion}, b.data(), b.size()), kPackBytes);
    std::uint64_t session = 0;
    Ack a;
    CHECK(decode_pack(b.data(), b.size(), session, a) == DecodeStatus::Ok);
    CHECK_EQ(a.generation, 9);
    CHECK(a.verdict == Verdict::DeferredInMotion);
    b[kHeaderBytes + 4] = 5;
    CHECK(decode_pack(b.data(), b.size(), session, a) == DecodeStatus::BadVerdict);
    b[kHeaderBytes + 4] = 1;
    b[kHeaderBytes + 7] = 1;
    CHECK(decode_pack(b.data(), b.size(), session, a) == DecodeStatus::BadReserved);
}

void test_bounds() {
    CHECK(within_bounds(sample()));
    GameProfile g = sample();
    g.max_injection_permille = 1001;
    CHECK(!within_bounds(g));
    g = sample();
    g.stick_full_scale_mdeg_per_s = kStickFullScaleMin - 1;
    CHECK(!within_bounds(g));
    g = sample();
    g.stick_full_scale_mdeg_per_s = kStickFullScaleMax + 1;
    CHECK(!within_bounds(g));
    g = sample();
    g.sprint_hysteresis_mdeg_per_s = g.sprint_threshold_mdeg_per_s + 1;
    CHECK(!within_bounds(g));
    g = sample();
    g.sprint_threshold_mdeg_per_s = g.stick_full_scale_mdeg_per_s + 1; // sprint above full stick: allowed
    CHECK(within_bounds(g));
    g.sprint_threshold_mdeg_per_s = kStickFullScaleMax + 1;
    CHECK(!within_bounds(g));
    g = sample();
    g.sprint_mode = 2;
    CHECK(!within_bounds(g));
    g = sample();
    g.sprint_pulse_ms = kSprintPulseMaxMs + 1;
    CHECK(!within_bounds(g));
}

void test_sprint_enabled_byte_not_coerced() {
    auto b = prof_bytes(sample());
    b[kHeaderBytes + 14] = 2;
    // re-sign the payload so only the field value is wrong
    const std::uint32_t crc = crc32(b.data() + kHeaderBytes, kProfPayloadBytes - 4);
    for (int i = 0; i < 4; ++i) b[kHeaderBytes + 28 + i] = static_cast<std::uint8_t>(crc >> (8 * i));
    std::uint64_t session = 0;
    GameProfile g;
    CHECK(decode_prof(b.data(), b.size(), session, g) == DecodeStatus::Ok);
    CHECK(!within_bounds(g));
}

void test_apply_when_stopped() {
    ProfileApplier ap;
    ap.reset(kSession);
    CHECK(!ap.has_active());
    const Ack a = ap.on_profile(kSession, sample(), false);
    CHECK(a.verdict == Verdict::Applied);
    CHECK_EQ(a.generation, 7);
    CHECK(ap.has_active());
}

void test_deferred_until_stop() {
    ProfileApplier ap;
    ap.reset(kSession);
    const Ack a = ap.on_profile(kSession, sample(), true);
    CHECK(a.verdict == Verdict::DeferredInMotion);
    CHECK(!ap.has_active());
    Ack second;
    CHECK(!ap.on_motion_state(true, second));
    CHECK(ap.on_motion_state(false, second));
    CHECK(second.verdict == Verdict::Applied);
    CHECK_EQ(second.generation, 7);
    CHECK(ap.has_active());
    CHECK(!ap.on_motion_state(false, second)); // only one second PACK
}

void test_newer_pending_replaces_older() {
    ProfileApplier ap;
    ap.reset(kSession);
    ap.on_profile(kSession, sample(), true);
    GameProfile g8 = sample();
    g8.generation = 8;
    ap.on_profile(kSession, g8, true);
    Ack second;
    CHECK(ap.on_motion_state(false, second));
    CHECK_EQ(second.generation, 8);
}

void test_refusal_keeps_last_valid() {
    ProfileApplier ap;
    ap.reset(kSession);
    ap.on_profile(kSession, sample(), false);
    GameProfile bad = sample();
    bad.generation = 8;
    bad.max_injection_permille = 5000;
    CHECK(ap.on_profile(kSession, bad, false).verdict == Verdict::RejectedBounds);
    CHECK_EQ(ap.active().generation, 7);
    GameProfile schema = sample();
    schema.generation = 9;
    schema.schema = 2;
    CHECK(ap.on_profile(kSession, schema, false).verdict == Verdict::UnknownSchema);
    CHECK_EQ(ap.active().generation, 7);
}

void test_new_session_forgets_profile() {
    ProfileApplier ap;
    ap.reset(kSession);
    ap.on_profile(kSession, sample(), false);
    ap.on_profile(kSession, sample(), true);
    ap.reset(kSession + 1); // new boot_id / UDP session: back to steamvr.vrsettings
    CHECK(!ap.has_active());
    CHECK(!ap.has_pending());
    Ack second;
    CHECK(!ap.on_motion_state(false, second));
}

} // namespace

int main() {
    RUN(test_crc32_reference);
    RUN(test_prof_round_trip);
    RUN(test_prof_rejections);
    RUN(test_pack_round_trip);
    RUN(test_bounds);
    RUN(test_sprint_enabled_byte_not_coerced);
    RUN(test_apply_when_stopped);
    RUN(test_deferred_until_stop);
    RUN(test_newer_pending_replaces_older);
    RUN(test_refusal_keeps_last_valid);
    RUN(test_new_session_forgets_profile);
    return test::finish("test_config_channel");
}
