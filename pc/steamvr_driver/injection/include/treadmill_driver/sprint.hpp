// Automatic sprint: simulated press of the stick click above a roller speed threshold.
//
// Pure logic with injected time. The driver evaluates it at its own cadence (republish
// thread) and ORs the result into the target stick's click boolean (StickInjector).
//
//   * active when the FORWARD roller speed reaches threshold_deg_per_s, inactive again below
//     threshold - hysteresis (no flicker around the threshold);
//   * Hold mode: the click is pressed while active;
//   * Pulse mode: one press of pulse_us at each activation, released afterwards, so that a
//     game that toggles sprint on a click gets exactly one click per activation;
//   * a stop, a zero D-21 output (link lost, decay finished, requalification) or a disabled /
//     unconfigured sprint releases at once and deactivates: the next activation needs the
//     speed to rise above the threshold again.
// Nothing is invented: a threshold of 0 or less disables the sprint.
#pragma once

#include <cstdint>

namespace treadmill_driver {

enum class SprintMode : std::uint8_t {
    Pulse = 0,
    Hold = 1,
};

struct SprintConfig {
    bool enabled = false;
    double threshold_deg_per_s = 0.0;  // 0 or less: sprint disabled
    double hysteresis_deg_per_s = 0.0; // 0: 10 % of the threshold
    SprintMode mode = SprintMode::Pulse;
    std::uint64_t pulse_us = 100000;
};

class SprintController {
public:
    void configure(const SprintConfig& config) noexcept;
    const SprintConfig& config() const noexcept { return config_; }

    // forward_deg_per_s: D-21 output speed with the configured direction applied (positive
    // forwards). Returns the press to OR into the click.
    bool update(std::uint64_t now_us, bool stop_requested, double forward_deg_per_s) noexcept;

    bool active() const noexcept { return active_; }
    std::uint64_t activations() const noexcept { return activations_; }

private:
    void deactivate() noexcept;

    SprintConfig config_{};
    bool active_ = false;
    bool pulse_running_ = false;
    std::uint64_t pulse_end_us_ = 0;
    std::uint64_t activations_ = 0;
};

const char* to_string(SprintMode mode) noexcept;

} // namespace treadmill_driver
