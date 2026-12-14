// TST038: TC01 reconnection schedule and stream reassembly.
#include <array>
#include <cstdint>

#include "test_harness.hpp"
#include "treadmill/config_client.hpp"

using namespace treadmill::config;

namespace {

void test_reconnect_schedule() {
    ReconnectSchedule s;
    CHECK(!s.due(0));
    s.arm(100);
    CHECK(s.due(100));
    s.on_failure(100);
    CHECK_EQ(s.next_us(), 1'000'100);
    s.on_failure(1'000'100);
    CHECK_EQ(s.next_us(), 3'000'100);
    s.on_failure(3'000'100);
    CHECK_EQ(s.next_us(), 8'000'100);
    s.on_failure(8'000'100);
    CHECK_EQ(s.next_us(), 13'000'100);
    s.on_connected();
    s.on_failure(0);
    CHECK_EQ(s.next_us(), 1'000'000);
    s.disarm();
    CHECK(!s.due(99'000'000));
}

void test_split_and_back_to_back() {
    GameProfile g;
    g.generation = 4;
    g.stick_full_scale_mdeg_per_s = 100'000;
    std::array<std::uint8_t, 2 * kProfBytes> two{};
    encode_prof(9, g, two.data(), kProfBytes);
    g.generation = 5;
    encode_prof(9, g, two.data() + kProfBytes, kProfBytes);
    StreamAssembler a;
    std::uint64_t session = 0;
    GameProfile out;
    CHECK(a.feed(two.data(), 10));
    CHECK(a.next(session, out) == StreamAssembler::Result::NeedMore);
    CHECK(a.feed(two.data() + 10, 40));
    CHECK(a.next(session, out) == StreamAssembler::Result::Profile);
    CHECK_EQ(out.generation, 4);
    CHECK(a.next(session, out) == StreamAssembler::Result::NeedMore);
    CHECK(a.feed(two.data() + 50, two.size() - 50));
    CHECK(a.next(session, out) == StreamAssembler::Result::Profile);
    CHECK_EQ(out.generation, 5);
    CHECK_EQ(session, 9);
}

void test_garbage_is_fatal() {
    StreamAssembler a;
    const std::uint8_t junk[16] = {'H', 'T', 'T', 'P'};
    CHECK(a.feed(junk, sizeof junk));
    std::uint64_t session = 0;
    GameProfile out;
    CHECK(a.next(session, out) == StreamAssembler::Result::Fatal);
    std::array<std::uint8_t, kMaxMessageBytes + 1> big{};
    a.clear();
    CHECK(!a.feed(big.data(), big.size()));
}

} // namespace

int main() {
    RUN(test_reconnect_schedule);
    RUN(test_split_and_back_to_back);
    RUN(test_garbage_is_fatal);
    return test::finish("test_config_client");
}
