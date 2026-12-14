// D-21 output state machine (docs/decisions.md, "Criteres de fraicheur et de reprise").
//
// Pure logic: every input carries the PC monotonic time (microseconds) at which it happened,
// and evaluate(now) is a const function of the recorded events and `now`. No clock is read
// here, so every timing boundary is testable with a fake clock.
//
// Timing is based on PC ARRIVAL time of fresh measurements only. The relative-age estimate is
// used solely to discard a measurement as stale (it can only make the output more conservative).
//
// Rules (defaults in OutputConfig):
//   * dt = now - arrival of the last fresh valid measurement.
//   * dt <= hold_us (50 ms): last output is held (ACTIVE while dt <= active_us, HOLD after).
//   * hold_us < dt <= lost_us (250 ms): linear decay of the last output to zero (DECAY);
//     no acceleration extrapolation.
//   * dt > lost_us: speed 0, LINK_LOST; motion requalification is latched.
//   * requalification (initial start, link lost, session change, stop release): speed 0 and
//     RESUMING until resume_count (3) consecutive valid measurements arrived, then the speed
//     ramps linearly from 0 over ramp_us (100 ms) and the state becomes ACTIVE.
//     The ramp factor is FROZEN at the arrival time of the last fresh measurement: without a
//     new measurement the speed magnitude never increases, even in the middle of the ramp.
//   * a measurement whose age at reception exceeds stale_age_us (100 ms) is treated as absent
//     (interpretation validated by the user, docs/decisions.md).
//   * stop/disarm is always prioritary: speed 0 immediately, STOPPED; releasing it requalifies
//     (validated by the user).
//
// Threading contract:
//   * set_stop() and stop_requested() are lock-free and may be called from ANY thread at any
//     time; evaluate() reads the stop flag first, so a stop wins without taking a lock.
//   * every other member (on_measurement, on_absent, on_session_reset, evaluate, reset) must
//     be called by a single owner thread, or under one mutex provided by the caller. A stop or
//     release issued from another thread is applied (requalification latched) by the owner on
//     its next event; until then evaluate() already reports speed 0.
#pragma once

#include <atomic>
#include <cstdint>

namespace treadmill {

enum class DriverState : std::uint8_t {
    LinkLost = 0,
    Resuming,
    Active,
    Hold,
    Decay,
    Stopped,
};

const char* to_string(DriverState state) noexcept;

struct OutputConfig {
    std::uint64_t active_us = 20000;     // label only: ACTIVE vs HOLD (same speed)
    std::uint64_t hold_us = 50000;       // D-21: hold last speed up to 50 ms
    std::uint64_t lost_us = 250000;      // D-21: zero speed and link lost beyond 250 ms
    std::uint64_t stale_age_us = 100000; // D-21: a measurement older than 100 ms never moves
    std::uint32_t resume_count = 3;      // D-21: three consecutive valid measurements
    std::uint64_t ramp_us = 100000;      // D-21: ramp from zero in about 100 ms
    std::uint64_t streak_gap_us = 50000; // gap that breaks "consecutive" during requalification
};

enum class MeasurementResult : std::uint8_t {
    Accepted,
    Stale,          // relative age above stale_age_us: treated as absent
    IgnoredStopped, // stop/disarm active
};

struct DriverOutput {
    DriverState state = DriverState::LinkLost;
    std::int32_t speed_mdeg_per_s = 0;
    bool has_fresh = false;
    std::uint64_t since_fresh_us = 0; // valid only when has_fresh
};

class OutputStateMachine {
public:
    explicit OutputStateMachine(const OutputConfig& config = OutputConfig{}) noexcept;
    OutputStateMachine(const OutputStateMachine&) = delete;
    OutputStateMachine& operator=(const OutputStateMachine&) = delete;

    // Owner thread: back to the initial state with a new configuration. A pending stop is kept.
    void reset(const OutputConfig& config) noexcept;

    // A valid speed measurement arrived at PC time now_us. relative_age_us is the freshness
    // estimate (pass 0 when unknown).
    MeasurementResult on_measurement(std::uint64_t now_us, std::int32_t speed_mdeg_per_s,
                                     std::int64_t relative_age_us) noexcept;
    // An invalid row (I2C error, admission error, magnetic diagnostic) or an estimator fault:
    // counts as absent and breaks the requalification streak.
    void on_absent(std::uint64_t now_us) noexcept;
    // ESP32 reboot (session id changed or restarted): full reset and requalification.
    void on_session_reset(std::uint64_t now_us) noexcept;
    // Any thread, lock-free: explicit stop/disarm (true) or release (false).
    void set_stop(std::uint64_t now_us, bool stop) noexcept;
    bool stop_requested() const noexcept { return stop_.load(std::memory_order_acquire); }

    DriverOutput evaluate(std::uint64_t now_us) const noexcept;

    const OutputConfig& config() const noexcept { return config_; }
    bool requalifying() const noexcept { return requalify_; }
    std::uint32_t streak() const noexcept { return streak_; }

private:
    void latch_requalification() noexcept;
    void sync_stop() noexcept;
    bool stop_pending() const noexcept;

    OutputConfig config_;
    std::atomic<bool> stop_{false};
    std::atomic<std::uint32_t> stop_generation_{0}; // incremented by each stop request
    std::uint32_t seen_generation_ = 0;             // owner thread only
    std::uint64_t last_fresh_us_ = 0;
    std::uint64_t last_streak_us_ = 0;
    std::uint64_t ramp_start_us_ = 0;
    std::int32_t last_speed_ = 0;
    std::uint32_t streak_ = 0;
    bool has_fresh_ = false;
    bool requalify_ = true; // nothing moves before the first qualification
    bool ramp_active_ = false;
};

// Counts link interruptions longer than lost_us (D-21 link quality: at most one per 10 min):
// transitions into LINK_LOST after the output had been ACTIVE. Feed it every evaluated state.
class LinkLossCounter {
public:
    void observe(DriverState state) noexcept;
    std::uint64_t count() const noexcept { return count_; }

private:
    std::uint64_t count_ = 0;
    bool armed_ = false;
};

} // namespace treadmill
