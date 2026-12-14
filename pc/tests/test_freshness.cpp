#include <cstdint>

#include "test_harness.hpp"
#include "treadmill/freshness.hpp"

using namespace treadmill;

namespace {

constexpr std::uint64_t kPcEpoch = 50000000;  // PC steady clock at the first row
constexpr std::uint64_t kEspEpoch = 2000000;  // ESP32 clock at the first row

void test_relative_age_constant_offset() {
    ClockOffsetEstimator e;
    // Latency 3 ms for most rows, one delayed row at 3 + 25 ms.
    for (std::uint64_t k = 0; k < 50; ++k) {
        const std::uint64_t esp = kEspEpoch + k * 10000;
        const std::uint64_t latency = (k == 30) ? 28000 : 3000;
        const std::int64_t age = e.observe(kPcEpoch + k * 10000 + latency, esp);
        if (k == 30) {
            CHECK_EQ(age, 25000);
        } else {
            CHECK_EQ(age, 0);
        }
    }
    CHECK_EQ(e.offset_us(), static_cast<std::int64_t>(kPcEpoch + 3000 - kEspEpoch));
    CHECK(!e.established());
}

void test_first_row_slow_then_faster() {
    ClockOffsetEstimator e;
    CHECK_EQ(e.observe(kPcEpoch + 20000, kEspEpoch), 0); // only sample: age 0 by construction
    CHECK_EQ(e.observe(kPcEpoch + 10000 + 2000, kEspEpoch + 10000), 0); // new minimum adopted
    CHECK_EQ(e.observe(kPcEpoch + 20000 + 7000, kEspEpoch + 20000), 5000);
}

void test_drift_tolerance() {
    // PC clock runs 100 ppm faster: the offset grows by 1 us every 10 ms.
    ClockOffsetEstimator e;
    std::int64_t worst = 0;
    for (std::uint64_t k = 0; k < 3000; ++k) { // 30 s
        const std::uint64_t esp = kEspEpoch + k * 10000;
        const std::uint64_t pc = kPcEpoch + k * 10000 + k + 3000;
        const std::int64_t age = e.observe(pc, esp);
        if (age > worst) {
            worst = age;
        }
    }
    // Bias bounded by drift over the 10 s window plus one bucket (~1.1 ms).
    CHECK(worst <= 1100);
    CHECK(e.established());
    e.reset();
    CHECK(!e.has_estimate());
}

void test_age_history() {
    AgeHistory h;
    CHECK_EQ(h.summarize().count, 0);
    for (std::int64_t v = 1; v <= 100; ++v) {
        h.add(v * 100);
    }
    AgeSummary s = h.summarize();
    CHECK_EQ(s.count, 100);
    CHECK_EQ(s.median_us, 5000);
    CHECK_EQ(s.p99_us, 9900);
    CHECK_EQ(s.max_us, 10000);
    for (std::size_t i = 0; i < AgeHistory::kCapacity; ++i) {
        h.add(7);
    }
    s = h.summarize();
    CHECK_EQ(s.count, AgeHistory::kCapacity);
    CHECK_EQ(s.max_us, 7);
}

} // namespace

int main() {
    RUN(test_relative_age_constant_offset);
    RUN(test_first_row_slow_then_faster);
    RUN(test_drift_tolerance);
    RUN(test_age_history);
    return test::finish("test_freshness");
}
