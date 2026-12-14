// TST038: the ESP32 C encoder/decoder and the driver C++ codec agree on the TC01 layout.
#include <array>
#include <cstdint>

#include "test_harness.hpp"
#include "treadmill/config_channel.hpp"

extern "C" {
#include "config_tcp_proto.h"
}

using namespace treadmill::config;

namespace {

constexpr std::uint64_t kSession = 0xA1B2C3D4E5F60718ull;

void test_firmware_prof_decodes_on_pc() {
    hub_settings_t defaults;
    hub_settings_defaults(&defaults);
    hub_treadmill_profile_t t = defaults.treadmill;
    // Extro's bench values (14 December 2026): walk about 100 deg/s, full stick at 120 deg/s,
    // sprint from 110 deg/s, released under 99 deg/s.
    t.walk_speed_dps = 100;
    t.full_scale_pct = 120;
    t.max_injection_permille = 900;
    t.sprint_enabled = true;
    t.sprint_mode = HUB_SPRINT_PULSE;
    t.sprint_start_pct = 110;
    t.sprint_hyst_pct = 11;
    t.sprint_pulse_ms = 100;
    std::array<std::uint8_t, CONFIG_TCP_BUFFER_BYTES> buf{};
    CHECK_EQ(config_tcp_encode_prof(kSession, 3, &t, buf.data(), buf.size()), kProfBytes);
    std::uint64_t session = 0;
    GameProfile g;
    CHECK(decode_prof(buf.data(), kProfBytes, session, g) == DecodeStatus::Ok);
    CHECK_EQ(session, kSession);
    CHECK_EQ(g.generation, 3);
    CHECK_EQ(g.max_injection_permille, 900);
    CHECK_EQ(g.stick_full_scale_mdeg_per_s, 120'000);
    CHECK(g.sprint_enabled);
    CHECK_EQ(g.sprint_mode, 0); // pulse, as treadmill_driver::SprintMode::Pulse
    CHECK_EQ(g.sprint_threshold_mdeg_per_s, 110'000);
    CHECK_EQ(g.sprint_hysteresis_mdeg_per_s, 11'000);
    CHECK_EQ(g.sprint_pulse_ms, 100);
    CHECK(within_bounds(g));

    t.sprint_mode = HUB_SPRINT_HOLD;
    t.sprint_enabled = false;
    t.sprint_start_pct = 150; // above the stick full scale: still within the driver bounds
    CHECK_EQ(config_tcp_encode_prof(kSession, 4, &t, buf.data(), buf.size()), kProfBytes);
    CHECK(decode_prof(buf.data(), kProfBytes, session, g) == DecodeStatus::Ok);
    CHECK(!g.sprint_enabled);
    CHECK_EQ(g.sprint_mode, 1);
    CHECK_EQ(g.sprint_threshold_mdeg_per_s, 150'000);
    CHECK(within_bounds(g));

    // Every profile the hub accepts is within the driver's bounds (extremes of each range).
    t.walk_speed_dps = HUB_WALK_MAX_DPS;
    t.full_scale_pct = HUB_FULL_SCALE_MAX_PCT;
    t.sprint_start_pct = HUB_SPRINT_START_MAX_PCT;
    t.sprint_hyst_pct = HUB_SPRINT_HYST_MAX_PCT;
    t.sprint_pulse_ms = HUB_SPRINT_PULSE_MAX_MS;
    t.max_injection_permille = 1000;
    CHECK_EQ(config_tcp_encode_prof(kSession, 5, &t, buf.data(), buf.size()), kProfBytes);
    CHECK(decode_prof(buf.data(), kProfBytes, session, g) == DecodeStatus::Ok);
    CHECK(within_bounds(g));
    t.walk_speed_dps = HUB_WALK_MIN_DPS;
    t.full_scale_pct = HUB_FULL_SCALE_MIN_PCT;
    t.sprint_start_pct = HUB_SPRINT_START_MIN_PCT;
    t.sprint_hyst_pct = HUB_SPRINT_HYST_MIN_PCT;
    t.sprint_pulse_ms = HUB_SPRINT_PULSE_MIN_MS;
    t.max_injection_permille = 0;
    CHECK_EQ(config_tcp_encode_prof(kSession, 6, &t, buf.data(), buf.size()), kProfBytes);
    CHECK(decode_prof(buf.data(), kProfBytes, session, g) == DecodeStatus::Ok);
    CHECK(within_bounds(g));

    // Invalid model or arguments: nothing is encoded.
    t.sprint_hyst_pct = t.sprint_start_pct;
    CHECK_EQ(config_tcp_encode_prof(kSession, 7, &t, buf.data(), buf.size()), 0);
    t = defaults.treadmill;
    CHECK_EQ(config_tcp_encode_prof(kSession, 0, &t, buf.data(), buf.size()), 0);
    CHECK_EQ(config_tcp_encode_prof(0, 1, &t, buf.data(), buf.size()), 0);
}

void test_pc_pack_decodes_on_firmware() {
    std::array<std::uint8_t, kPackBytes> b{};
    encode_pack(kSession, Ack{5, Verdict::RejectedBounds}, b.data(), b.size());
    std::uint32_t gen = 0;
    config_tcp_verdict_t v = CONFIG_TCP_VERDICT_APPLIED;
    CHECK(config_tcp_decode_pack(b.data(), b.size(), kSession, &gen, &v) == CONFIG_TCP_DECODE_OK);
    CHECK_EQ(gen, 5);
    CHECK(v == CONFIG_TCP_VERDICT_REJECTED_BOUNDS);
    CHECK(config_tcp_decode_pack(b.data(), b.size() - 1, kSession, &gen, &v) == CONFIG_TCP_DECODE_INCOMPLETE);
    CHECK(config_tcp_decode_pack(b.data(), b.size(), kSession + 1, &gen, &v) == CONFIG_TCP_DECODE_BAD);
}

void test_crc_matches() {
    const std::uint8_t text[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
    CHECK_EQ(config_tcp_crc32(text, sizeof text), crc32(text, sizeof text));
}

} // namespace

int main() {
    RUN(test_firmware_prof_decodes_on_pc);
    RUN(test_pc_pack_decodes_on_firmware);
    RUN(test_crc_matches);
    return test::finish("test_config_interop");
}
