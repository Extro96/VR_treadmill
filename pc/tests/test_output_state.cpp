// D-21 timing boundaries with an injected fake clock (times are explicit microseconds).
#include <cstdint>

#include "test_harness.hpp"
#include "treadmill/output_state.hpp"

using namespace treadmill;

namespace {

constexpr std::uint64_t kMs = 1000;
constexpr std::int32_t kSpeed = 100000; // 100 deg/s

// Fake monotonic clock driving one machine.
struct FakeClock {
    std::uint64_t now = 1000000;
    void advance_ms(std::uint64_t ms) { now += ms * kMs; }
};

// Brings a machine to ACTIVE at kSpeed with its ramp completed. Returns the time of the last
// fresh measurement.
std::uint64_t make_active(OutputStateMachine& m, FakeClock& c, std::int32_t speed = kSpeed) {
    for (int i = 0; i < 3; ++i) {
        m.on_measurement(c.now, speed, 0);
        c.advance_ms(10);
    }
    for (int i = 0; i < 11; ++i) { // ramp of 100 ms elapses
        m.on_measurement(c.now, speed, 0);
        c.advance_ms(10);
    }
    m.on_measurement(c.now, speed, 0);
    return c.now;
}

void test_initial_state_is_link_lost() {
    OutputStateMachine m;
    const DriverOutput o = m.evaluate(0);
    CHECK(o.state == DriverState::LinkLost);
    CHECK_EQ(o.speed_mdeg_per_s, 0);
}

void test_hold_boundaries_49_50_51() {
    OutputStateMachine m;
    FakeClock c;
    const std::uint64_t t0 = make_active(m, c);
    CHECK(m.evaluate(t0).state == DriverState::Active);
    CHECK_EQ(m.evaluate(t0).speed_mdeg_per_s, kSpeed);
    CHECK(m.evaluate(t0 + 20 * kMs).state == DriverState::Active);
    CHECK(m.evaluate(t0 + 21 * kMs).state == DriverState::Hold);

    DriverOutput o = m.evaluate(t0 + 49 * kMs);
    CHECK(o.state == DriverState::Hold);
    CHECK_EQ(o.speed_mdeg_per_s, kSpeed);
    o = m.evaluate(t0 + 50 * kMs);
    CHECK(o.state == DriverState::Hold);
    CHECK_EQ(o.speed_mdeg_per_s, kSpeed);
    o = m.evaluate(t0 + 51 * kMs);
    CHECK(o.state == DriverState::Decay);
    CHECK_EQ(o.speed_mdeg_per_s, kSpeed * 199 / 200); // 1 ms into a 200 ms linear decay
}

void test_decay_and_250ms_boundary() {
    OutputStateMachine m;
    FakeClock c;
    const std::uint64_t t0 = make_active(m, c);
    CHECK_EQ(m.evaluate(t0 + 150 * kMs).speed_mdeg_per_s, kSpeed / 2);
    CHECK_EQ(m.evaluate(t0 + 200 * kMs).speed_mdeg_per_s, kSpeed / 4);
    DriverOutput o = m.evaluate(t0 + 250 * kMs);
    CHECK(o.state == DriverState::Decay);
    CHECK_EQ(o.speed_mdeg_per_s, 0);
    o = m.evaluate(t0 + 250 * kMs + 1);
    CHECK(o.state == DriverState::LinkLost);
    CHECK_EQ(o.speed_mdeg_per_s, 0);
    o = m.evaluate(t0 + 10000 * kMs);
    CHECK(o.state == DriverState::LinkLost);
    CHECK_EQ(o.speed_mdeg_per_s, 0);
}

void test_decay_negative_and_monotonic() {
    OutputStateMachine m;
    FakeClock c;
    const std::uint64_t t0 = make_active(m, c, -kSpeed);
    std::int32_t previous = -kSpeed;
    for (std::uint64_t ms = 0; ms <= 250; ++ms) {
        const std::int32_t s = m.evaluate(t0 + ms * kMs).speed_mdeg_per_s;
        CHECK(s <= 0);
        CHECK(s >= previous); // magnitude never grows
        previous = s;
    }
    CHECK_EQ(m.evaluate(t0 + 150 * kMs).speed_mdeg_per_s, -kSpeed / 2);
}

void test_no_acceleration_extrapolation() {
    OutputStateMachine m;
    FakeClock c;
    make_active(m, c, 100000);
    c.advance_ms(10);
    m.on_measurement(c.now, 120000, 0); // accelerating
    const std::uint64_t t0 = c.now;
    for (std::uint64_t ms = 0; ms <= 260; ms += 5) {
        const std::int32_t s = m.evaluate(t0 + ms * kMs).speed_mdeg_per_s;
        CHECK(s <= 120000);
    }
    CHECK_EQ(m.evaluate(t0 + 40 * kMs).speed_mdeg_per_s, 120000);
}

void test_short_outage_no_requalification() {
    OutputStateMachine m;
    FakeClock c;
    const std::uint64_t t0 = make_active(m, c);
    m.on_measurement(t0 + 240 * kMs, 80000, 0); // outage of 240 ms <= 250 ms
    const DriverOutput o = m.evaluate(t0 + 240 * kMs);
    CHECK(o.state == DriverState::Active);
    CHECK_EQ(o.speed_mdeg_per_s, 80000);
}

void test_resume_after_outage_three_measurements_and_ramp() {
    OutputStateMachine m;
    FakeClock c;
    const std::uint64_t t0 = make_active(m, c);
    // Outage > 250 ms, detected on the next measurement even without any evaluate() call.
    std::uint64_t t = t0 + 300 * kMs;
    const std::uint64_t link_back = t;
    m.on_measurement(t, kSpeed, 0);
    DriverOutput o = m.evaluate(t);
    CHECK(o.state == DriverState::Resuming);
    CHECK_EQ(o.speed_mdeg_per_s, 0);
    t += 10 * kMs;
    m.on_measurement(t, kSpeed, 0);
    CHECK(m.evaluate(t).state == DriverState::Resuming);
    CHECK_EQ(m.evaluate(t).speed_mdeg_per_s, 0);
    t += 10 * kMs;
    m.on_measurement(t, kSpeed, 0); // third consecutive: ramp starts at 0
    const std::uint64_t ramp_start = t;
    CHECK_EQ(m.evaluate(t).speed_mdeg_per_s, 0);
    CHECK(!m.requalifying());
    for (int i = 1; i <= 12; ++i) {
        t += 10 * kMs;
        m.on_measurement(t, kSpeed, 0);
        o = m.evaluate(t);
        const std::uint64_t elapsed = t - ramp_start;
        if (elapsed < 100 * kMs) {
            CHECK(o.state == DriverState::Resuming);
            CHECK_EQ(o.speed_mdeg_per_s, static_cast<std::int64_t>(kSpeed) * static_cast<std::int64_t>(elapsed) /
                                             static_cast<std::int64_t>(100 * kMs));
        } else {
            CHECK(o.state == DriverState::Active);
            CHECK_EQ(o.speed_mdeg_per_s, kSpeed);
        }
    }
    // Motion restarts (ramp begins) well under 500 ms after the link came back.
    CHECK(ramp_start - link_back < 500 * kMs);
    CHECK(ramp_start + 100 * kMs - link_back < 500 * kMs);
}

void test_streak_broken_by_absent_and_gap() {
    OutputStateMachine m;
    std::uint64_t t = 1000 * kMs;
    m.on_measurement(t, kSpeed, 0);
    t += 10 * kMs;
    m.on_measurement(t, kSpeed, 0);
    t += 10 * kMs;
    m.on_absent(t); // invalid row breaks the streak
    t += 10 * kMs;
    m.on_measurement(t, kSpeed, 0);
    CHECK(m.requalifying());
    CHECK_EQ(m.streak(), 1);
    t += 60 * kMs; // gap > 50 ms breaks "consecutive"
    m.on_measurement(t, kSpeed, 0);
    CHECK_EQ(m.streak(), 1);
    t += 10 * kMs;
    m.on_measurement(t, kSpeed, 0);
    t += 10 * kMs;
    m.on_measurement(t, kSpeed, 0);
    CHECK(!m.requalifying());
}

void test_stop_is_prioritary() {
    OutputStateMachine m;
    FakeClock c;
    const std::uint64_t t0 = make_active(m, c);
    m.set_stop(t0, true);
    DriverOutput o = m.evaluate(t0);
    CHECK(o.state == DriverState::Stopped);
    CHECK_EQ(o.speed_mdeg_per_s, 0);
    // Fresh measurements during stop never move the player.
    CHECK(m.on_measurement(t0 + 10 * kMs, kSpeed, 0) == MeasurementResult::IgnoredStopped);
    o = m.evaluate(t0 + 10 * kMs);
    CHECK(o.state == DriverState::Stopped);
    CHECK_EQ(o.speed_mdeg_per_s, 0);
    // Release requires requalification and the ramp again.
    m.set_stop(t0 + 20 * kMs, false);
    m.on_measurement(t0 + 20 * kMs, kSpeed, 0);
    o = m.evaluate(t0 + 20 * kMs);
    CHECK(o.state == DriverState::Resuming);
    CHECK_EQ(o.speed_mdeg_per_s, 0);
    m.on_measurement(t0 + 30 * kMs, kSpeed, 0);
    m.on_measurement(t0 + 40 * kMs, kSpeed, 0);
    CHECK_EQ(m.evaluate(t0 + 40 * kMs).speed_mdeg_per_s, 0);
    CHECK_EQ(m.evaluate(t0 + 90 * kMs).speed_mdeg_per_s, kSpeed / 2);
    // Stop during ramp: immediate zero.
    m.set_stop(t0 + 90 * kMs, true);
    CHECK_EQ(m.evaluate(t0 + 90 * kMs).speed_mdeg_per_s, 0);
}

void test_stale_measurement_never_moves() {
    OutputStateMachine m;
    std::uint64_t t = 1000 * kMs;
    // From link lost, stale measurements never start the motion.
    for (int i = 0; i < 10; ++i) {
        CHECK(m.on_measurement(t, kSpeed, 100 * static_cast<std::int64_t>(kMs) + 1) == MeasurementResult::Stale);
        CHECK_EQ(m.evaluate(t).speed_mdeg_per_s, 0);
        t += 10 * kMs;
    }
    CHECK(m.evaluate(t).state == DriverState::LinkLost);
    // Exactly 100 ms is not "older than 100 ms".
    CHECK(m.on_measurement(t, kSpeed, 100 * static_cast<std::int64_t>(kMs)) == MeasurementResult::Accepted);

    // While active, a stale row does not refresh the hold timer.
    OutputStateMachine a;
    FakeClock c;
    const std::uint64_t t0 = make_active(a, c);
    CHECK(a.on_measurement(t0 + 40 * kMs, 2 * kSpeed, 150 * static_cast<std::int64_t>(kMs)) ==
          MeasurementResult::Stale);
    DriverOutput o = a.evaluate(t0 + 60 * kMs);
    CHECK(o.state == DriverState::Decay);
    CHECK(o.speed_mdeg_per_s < kSpeed);
    CHECK(a.evaluate(t0 + 251 * kMs).state == DriverState::LinkLost);
}

void test_session_reset() {
    OutputStateMachine m;
    FakeClock c;
    const std::uint64_t t0 = make_active(m, c);
    m.on_session_reset(t0 + 5 * kMs);
    DriverOutput o = m.evaluate(t0 + 5 * kMs);
    CHECK(o.state == DriverState::LinkLost);
    CHECK_EQ(o.speed_mdeg_per_s, 0);
    m.on_measurement(t0 + 10 * kMs, kSpeed, 0);
    CHECK(m.evaluate(t0 + 10 * kMs).state == DriverState::Resuming);
    CHECK_EQ(m.evaluate(t0 + 10 * kMs).speed_mdeg_per_s, 0);
}

} // namespace

int main() {
    RUN(test_initial_state_is_link_lost);
    RUN(test_hold_boundaries_49_50_51);
    RUN(test_decay_and_250ms_boundary);
    RUN(test_decay_negative_and_monotonic);
    RUN(test_no_acceleration_extrapolation);
    RUN(test_short_outage_no_requalification);
    RUN(test_resume_after_outage_three_measurements_and_ramp);
    RUN(test_streak_broken_by_absent_and_gap);
    RUN(test_stop_is_prioritary);
    RUN(test_stale_measurement_never_moves);
    RUN(test_session_reset);
    return test::finish("test_output_state");
}
