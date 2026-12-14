#include "treadmill/output_state.hpp"

namespace treadmill {
namespace {

// Scales speed by num/den (0 <= num <= den), truncating toward zero so the magnitude never
// exceeds the measured one.
std::int32_t scale_speed(std::int32_t speed, std::uint64_t num, std::uint64_t den) noexcept {
    if (den == 0u || num >= den) {
        return speed;
    }
    const std::int64_t scaled = static_cast<std::int64_t>(speed) * static_cast<std::int64_t>(num) /
                                static_cast<std::int64_t>(den);
    return static_cast<std::int32_t>(scaled);
}

OutputConfig sanitize(OutputConfig config) noexcept {
    if (config.hold_us > config.lost_us) {
        config.hold_us = config.lost_us;
    }
    if (config.resume_count == 0u) {
        config.resume_count = 1u;
    }
    return config;
}

} // namespace

const char* to_string(DriverState state) noexcept {
    switch (state) {
    case DriverState::LinkLost:
        return "LINK_LOST";
    case DriverState::Resuming:
        return "RESUMING";
    case DriverState::Active:
        return "ACTIVE";
    case DriverState::Hold:
        return "HOLD";
    case DriverState::Decay:
        return "DECAY";
    case DriverState::Stopped:
        return "STOPPED";
    }
    return "UNKNOWN";
}

OutputStateMachine::OutputStateMachine(const OutputConfig& config) noexcept : config_(sanitize(config)) {}

void OutputStateMachine::reset(const OutputConfig& config) noexcept {
    config_ = sanitize(config);
    seen_generation_ = stop_generation_.load(std::memory_order_acquire);
    last_fresh_us_ = 0;
    last_streak_us_ = 0;
    ramp_start_us_ = 0;
    last_speed_ = 0;
    has_fresh_ = false;
    latch_requalification();
}

void OutputStateMachine::latch_requalification() noexcept {
    requalify_ = true;
    streak_ = 0;
    ramp_active_ = false;
}

// Owner thread: apply stop requests issued (possibly by another thread) since the last event.
void OutputStateMachine::sync_stop() noexcept {
    const std::uint32_t generation = stop_generation_.load(std::memory_order_acquire);
    if (generation != seen_generation_) {
        seen_generation_ = generation;
        latch_requalification();
    }
}

bool OutputStateMachine::stop_pending() const noexcept {
    return stop_generation_.load(std::memory_order_acquire) != seen_generation_;
}

MeasurementResult OutputStateMachine::on_measurement(std::uint64_t now_us, std::int32_t speed_mdeg_per_s,
                                                     std::int64_t relative_age_us) noexcept {
    sync_stop();
    if (relative_age_us > static_cast<std::int64_t>(config_.stale_age_us)) {
        on_absent(now_us);
        return MeasurementResult::Stale;
    }
    // Never let time run backwards inside the machine.
    if (has_fresh_ && now_us < last_fresh_us_) {
        now_us = last_fresh_us_;
    }
    if (stop_requested()) {
        // The link is alive but nothing moves; requalification is already latched by the stop.
        latch_requalification();
        last_fresh_us_ = now_us;
        last_speed_ = speed_mdeg_per_s;
        has_fresh_ = true;
        return MeasurementResult::IgnoredStopped;
    }
    // Detect a link loss even if evaluate() was not called during the outage.
    if (!has_fresh_ || now_us - last_fresh_us_ > config_.lost_us) {
        latch_requalification();
    }
    if (requalify_) {
        if (streak_ > 0u && now_us - last_streak_us_ > config_.streak_gap_us) {
            streak_ = 0;
        }
        ++streak_;
        last_streak_us_ = now_us;
        if (streak_ >= config_.resume_count) {
            requalify_ = false;
            streak_ = 0;
            ramp_active_ = true;
            ramp_start_us_ = now_us;
        }
    } else if (ramp_active_ && now_us - ramp_start_us_ >= config_.ramp_us) {
        ramp_active_ = false;
    }
    last_fresh_us_ = now_us;
    last_speed_ = speed_mdeg_per_s;
    has_fresh_ = true;
    return MeasurementResult::Accepted;
}

void OutputStateMachine::on_absent(std::uint64_t /*now_us*/) noexcept {
    sync_stop();
    streak_ = 0;
}

void OutputStateMachine::on_session_reset(std::uint64_t /*now_us*/) noexcept {
    sync_stop();
    has_fresh_ = false;
    last_speed_ = 0;
    latch_requalification();
}

void OutputStateMachine::set_stop(std::uint64_t /*now_us*/, bool stop) noexcept {
    if (stop) {
        // Generation first, then the flag: an owner that sees the flag cleared later still
        // sees the new generation and requalifies.
        stop_generation_.fetch_add(1u, std::memory_order_acq_rel);
        stop_.store(true, std::memory_order_release);
    } else {
        stop_.store(false, std::memory_order_release);
    }
}

DriverOutput OutputStateMachine::evaluate(std::uint64_t now_us) const noexcept {
    DriverOutput out;
    // Stop is read first and wins without any lock (speed stays 0).
    const bool stopped = stop_requested();
    out.has_fresh = has_fresh_;
    const std::uint64_t dt = (has_fresh_ && now_us > last_fresh_us_) ? now_us - last_fresh_us_ : 0u;
    out.since_fresh_us = dt;
    if (stopped) {
        out.state = DriverState::Stopped;
        return out;
    }

    if (!has_fresh_ || dt > config_.lost_us) {
        out.state = DriverState::LinkLost;
        return out;
    }
    // A released stop not yet applied by the owner is a pending requalification.
    if (requalify_ || stop_pending()) {
        out.state = DriverState::Resuming;
        return out;
    }

    // Ramp factor frozen at the arrival of the last fresh measurement: no rise without data.
    std::int32_t base = last_speed_;
    bool ramping = false;
    if (ramp_active_) {
        const std::uint64_t ramp_elapsed = last_fresh_us_ - ramp_start_us_; // ramp starts at a fresh arrival
        if (ramp_elapsed < config_.ramp_us) {
            base = scale_speed(base, ramp_elapsed, config_.ramp_us);
            ramping = true;
        }
    }

    std::int32_t speed = base;
    if (dt <= config_.hold_us) {
        out.state = ramping ? DriverState::Resuming
                            : ((dt <= config_.active_us) ? DriverState::Active : DriverState::Hold);
    } else {
        out.state = DriverState::Decay;
        speed = scale_speed(base, config_.lost_us - dt, config_.lost_us - config_.hold_us);
    }
    out.speed_mdeg_per_s = speed;
    return out;
}

void LinkLossCounter::observe(DriverState state) noexcept {
    // Any state other than LINK_LOST means datagrams were flowing again, so the next
    // LINK_LOST is a new interruption, even if the ramp never reached ACTIVE.
    if (state != DriverState::LinkLost) {
        armed_ = true;
    } else if (state == DriverState::LinkLost && armed_) {
        ++count_;
        armed_ = false;
    }
}

} // namespace treadmill
