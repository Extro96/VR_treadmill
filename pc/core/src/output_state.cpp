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

OutputStateMachine::OutputStateMachine(const OutputConfig& config) noexcept : config_(config) {
    if (config_.hold_us > config_.lost_us) {
        config_.hold_us = config_.lost_us;
    }
    if (config_.resume_count == 0u) {
        config_.resume_count = 1u;
    }
}

void OutputStateMachine::latch_requalification() noexcept {
    requalify_ = true;
    streak_ = 0;
    ramp_active_ = false;
}

MeasurementResult OutputStateMachine::on_measurement(std::uint64_t now_us, std::int32_t speed_mdeg_per_s,
                                                     std::int64_t relative_age_us) noexcept {
    if (stopped_) {
        return MeasurementResult::IgnoredStopped;
    }
    if (relative_age_us > static_cast<std::int64_t>(config_.stale_age_us)) {
        on_absent(now_us);
        return MeasurementResult::Stale;
    }
    // Never let time run backwards inside the machine.
    if (has_fresh_ && now_us < last_fresh_us_) {
        now_us = last_fresh_us_;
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
    streak_ = 0;
}

void OutputStateMachine::on_session_reset(std::uint64_t /*now_us*/) noexcept {
    has_fresh_ = false;
    last_speed_ = 0;
    latch_requalification();
}

void OutputStateMachine::set_stop(std::uint64_t /*now_us*/, bool stop) noexcept {
    if (stop) {
        stopped_ = true;
        latch_requalification();
    } else if (stopped_) {
        stopped_ = false;
        latch_requalification();
    }
}

DriverOutput OutputStateMachine::evaluate(std::uint64_t now_us) const noexcept {
    DriverOutput out;
    out.has_fresh = has_fresh_;
    const std::uint64_t dt = (has_fresh_ && now_us > last_fresh_us_) ? now_us - last_fresh_us_ : 0u;
    out.since_fresh_us = dt;

    if (stopped_) {
        out.state = DriverState::Stopped;
        return out;
    }
    if (!has_fresh_ || dt > config_.lost_us) {
        out.state = DriverState::LinkLost;
        return out;
    }
    if (requalify_) {
        out.state = DriverState::Resuming;
        return out;
    }

    std::int32_t speed = last_speed_;
    if (dt <= config_.hold_us) {
        out.state = (dt <= config_.active_us) ? DriverState::Active : DriverState::Hold;
    } else {
        out.state = DriverState::Decay;
        speed = scale_speed(last_speed_, config_.lost_us - dt, config_.lost_us - config_.hold_us);
    }

    if (ramp_active_) {
        const std::uint64_t elapsed = now_us > ramp_start_us_ ? now_us - ramp_start_us_ : 0u;
        if (elapsed < config_.ramp_us) {
            speed = scale_speed(speed, elapsed, config_.ramp_us);
            if (out.state != DriverState::Decay) {
                out.state = DriverState::Resuming;
            }
        }
    }
    out.speed_mdeg_per_s = speed;
    return out;
}

} // namespace treadmill
