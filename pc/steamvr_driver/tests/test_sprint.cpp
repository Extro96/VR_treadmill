// SprintController: threshold, hysteresis, pulse and hold modes, stop priority.
#include <cstdint>
#include <limits>

#include "test_harness.hpp"
#include "treadmill_driver/sprint.hpp"

using namespace treadmill_driver;

namespace {

constexpr std::uint64_t kMs = 1000;

SprintConfig config(SprintMode mode) {
    SprintConfig c{};
    c.enabled = true;
    c.threshold_deg_per_s = 100.0; // test value only
    c.hysteresis_deg_per_s = 20.0;
    c.mode = mode;
    c.pulse_us = 100 * kMs;
    return c;
}

void test_disabled_or_unconfigured_never_press() {
    SprintController s;
    SprintConfig c = config(SprintMode::Hold);
    c.enabled = false;
    s.configure(c);
    CHECK(!s.update(0, false, 500.0));
    c = config(SprintMode::Hold);
    c.threshold_deg_per_s = 0.0;
    s.configure(c);
    CHECK(!s.update(0, false, 500.0));
    c.threshold_deg_per_s = std::numeric_limits<double>::quiet_NaN();
    s.configure(c);
    CHECK(!s.update(0, false, 500.0));
}

void test_hold_with_hysteresis() {
    SprintController s;
    s.configure(config(SprintMode::Hold));
    std::uint64_t t = 0;
    CHECK(!s.update(t, false, 99.9));
    CHECK(s.update(t += 4 * kMs, false, 100.0)); // threshold reached
    CHECK(s.update(t += 4 * kMs, false, 90.0));  // inside the hysteresis band
    CHECK(s.update(t += 4 * kMs, false, 80.0));  // 100 - 20: still active
    CHECK(!s.update(t += 4 * kMs, false, 79.9)); // below the band
    CHECK(!s.update(t += 4 * kMs, false, 95.0)); // must reach the threshold again
    CHECK(s.update(t += 4 * kMs, false, 101.0));
    CHECK_EQ(s.activations(), 2);
}

void test_default_hysteresis_is_ten_percent() {
    SprintController s;
    SprintConfig c = config(SprintMode::Hold);
    c.hysteresis_deg_per_s = 0.0;
    s.configure(c);
    CHECK(s.update(0, false, 100.0));
    CHECK(s.update(1, false, 90.0));
    CHECK(!s.update(2, false, 89.9));
}

void test_pulse_once_per_activation() {
    SprintController s;
    s.configure(config(SprintMode::Pulse));
    std::uint64_t t = 1000 * kMs;
    CHECK(s.update(t, false, 150.0));
    CHECK(s.update(t + 99 * kMs, false, 150.0));
    CHECK(!s.update(t + 100 * kMs, false, 150.0)); // released after pulse_us
    CHECK(!s.update(t + 500 * kMs, false, 150.0)); // no second click while active
    CHECK(!s.update(t + 504 * kMs, false, 50.0));  // deactivated
    CHECK(s.update(t + 508 * kMs, false, 120.0));  // new activation: new click
    CHECK_EQ(s.activations(), 2);
}

void test_stop_and_zero_release_at_once() {
    for (int m = 0; m < 2; ++m) {
        SprintController s;
        s.configure(config(m == 0 ? SprintMode::Hold : SprintMode::Pulse));
        CHECK(s.update(0, false, 150.0));
        CHECK(!s.update(1, true, 150.0)); // stop wins, same speed
        CHECK(!s.active());
        CHECK(s.update(2, false, 150.0)); // re-activation after the stop needs a new crossing:
        CHECK_EQ(s.activations(), 2);     // it happens at once since the speed is above
        CHECK(!s.update(3, false, 0.0));  // link lost / decay done: D-21 output is 0
        CHECK(!s.active());
        CHECK(!s.update(4, false, -150.0)); // backwards never sprints
        CHECK(!s.update(5, false, std::numeric_limits<double>::quiet_NaN()));
    }
}

} // namespace

int main() {
    RUN(test_disabled_or_unconfigured_never_press);
    RUN(test_hold_with_hysteresis);
    RUN(test_default_hysteresis_is_ten_percent);
    RUN(test_pulse_once_per_activation);
    RUN(test_stop_and_zero_release_at_once);
    return test::finish("test_sprint");
}
