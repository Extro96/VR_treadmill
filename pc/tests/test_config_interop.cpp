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
    hub_treadmill_profile_t t{};
    t.direction = HUB_DIRECTION_NORMAL;
    t.roller_diameter_um = 50'000; // 50 mm
    t.full_scale_mm_s = 2'000;
    t.max_injection_permille = 900;
    t.sprint_threshold_mm_s = 1'500;
    std::array<std::uint8_t, CONFIG_TCP_BUFFER_BYTES> buf{};
    CHECK_EQ(config_tcp_encode_prof(kSession, 3, &t, buf.data(), buf.size()), kProfBytes);
    std::uint64_t session = 0;
    GameProfile g;
    CHECK(decode_prof(buf.data(), kProfBytes, session, g) == DecodeStatus::Ok);
    CHECK_EQ(session, kSession);
    CHECK_EQ(g.generation, 3);
    CHECK_EQ(g.max_injection_permille, 900);
    // 2000 mm/s on a 50 mm roller: 360 * 2000 / (pi * 50) = 4583.66 deg/s
    CHECK(g.stick_full_scale_mdeg_per_s > 4'583'000u && g.stick_full_scale_mdeg_per_s < 4'584'500u);
    CHECK(g.sprint_enabled);
    CHECK(g.sprint_threshold_mdeg_per_s < g.stick_full_scale_mdeg_per_s);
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
