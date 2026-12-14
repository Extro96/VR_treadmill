// Angular speed from raw AS5600 angles, delegated unchanged to the firmware rotation_core (C11).
#pragma once

#include <cstdint>

#include "rotation_core.h"
#include "treadmill/datagram.hpp"

namespace treadmill {

struct SpeedSample {
    bool speed_valid = false;
    std::int32_t speed_mdeg_per_s = 0;  // signed angular speed, millidegrees per second
    std::uint64_t sample_end_us = 0;    // ESP32 clock: completion of the newest read in the window
    std::uint64_t speed_center_us = 0;  // ESP32 clock: midpoint of the estimation window
    std::int32_t error = 0;             // rotation_core error code, 0 on success
};

// PC-side estimator profile. It mirrors the on-board profile (window 8 deltas, thresholds)
// except sample_max_interval_us / diagnostic_max_age_us widened from 20 ms to 40 ms, so that
// up to three missing or invalid rows do not restart the 8-delta window. 40 ms is below the
// half-turn ambiguity limit (50 ms) at the 3600 deg/s maximum speed.
bench_config_t default_pc_rotation_profile() noexcept;

class SpeedEstimator {
public:
    SpeedEstimator() noexcept;
    SpeedEstimator(const SpeedEstimator&) = delete;            // context borrows config_
    SpeedEstimator& operator=(const SpeedEstimator&) = delete;

    // Returns the rotation_core error code (0 on success). On error the estimator is unusable.
    std::int32_t init(const bench_config_t& config) noexcept;
    void reset() noexcept;

    // Feeds one row classified Valid. Invalid rows must NOT be fed: they count as absent and
    // the time-gap check below restarts the window if too many are missing.
    SpeedSample process(const RowView& row, std::uint32_t duration_us) noexcept;

private:
    bench_config_t config_{};
    rotation_context_t context_{};
    std::uint64_t last_sample_us_ = 0;
    bool has_last_ = false;
    bool ready_ = false;
};

} // namespace treadmill
