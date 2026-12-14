#include "treadmill_driver/sprint.hpp"

#include <cmath>

namespace treadmill_driver {

const char* to_string(SprintMode mode) noexcept {
    return mode == SprintMode::Hold ? "maintien" : "impulsion";
}

void SprintController::configure(const SprintConfig& config) noexcept {
    config_ = config;
    deactivate();
    activations_ = 0;
}

void SprintController::deactivate() noexcept {
    active_ = false;
    pulse_running_ = false;
    pulse_end_us_ = 0;
}

bool SprintController::update(std::uint64_t now_us, bool stop_requested, double forward_deg_per_s) noexcept {
    const double threshold = config_.threshold_deg_per_s;
    if (stop_requested || !config_.enabled || !(threshold > 0.0) || !std::isfinite(threshold) ||
        !std::isfinite(forward_deg_per_s) || forward_deg_per_s <= 0.0) {
        deactivate();
        return false;
    }
    double hysteresis = config_.hysteresis_deg_per_s;
    if (!(hysteresis > 0.0) || !std::isfinite(hysteresis)) {
        hysteresis = 0.1 * threshold;
    }
    if (hysteresis > threshold) {
        hysteresis = threshold;
    }
    if (!active_) {
        if (forward_deg_per_s >= threshold) {
            active_ = true;
            ++activations_;
            if (config_.mode == SprintMode::Pulse) {
                pulse_running_ = true;
                pulse_end_us_ = now_us + config_.pulse_us;
            }
        }
    } else if (forward_deg_per_s < threshold - hysteresis) {
        deactivate();
        return false;
    }
    if (!active_) {
        return false;
    }
    if (config_.mode == SprintMode::Hold) {
        return true;
    }
    if (pulse_running_ && now_us >= pulse_end_us_) {
        pulse_running_ = false;
    }
    return pulse_running_;
}

} // namespace treadmill_driver
