#include "treadmill/speed_estimator.hpp"

namespace treadmill {

bench_config_t default_pc_rotation_profile() noexcept {
    bench_config_t c{};
    c.bus_clock_hz = 100000u;      // informational on the PC
    c.sda_pin = 21u;               // informational on the PC
    c.scl_pin = 22u;               // informational on the PC
    c.sample_period_us = 10000u;   // 100 Hz acquisition grid
    c.sample_max_interval_us = 40000u;
    c.bus_timeout_us = 100000u;
    c.diagnostic_period_us = 10000u;
    c.diagnostic_max_age_us = 40000u;
    c.speed_window_length = 8u;
    c.acceleration_interval_us = 100000u;
    c.acceleration_max_age_us = 250000u;
    c.max_speed_mdeg_per_second = 3600000u;
    c.stop_threshold_mdeg_per_second = 3000u;
    c.resume_threshold_mdeg_per_second = 6000u;
    c.phase_enter_threshold = 60000u;
    c.phase_exit_threshold = 30000u;
    c.stop_hold_us = 200000u;
    c.phase_hold_us = 100000u;
    c.speed_sign = 1;
    c.delta_slack_counts = 0u;
    return c;
}

SpeedEstimator::SpeedEstimator() noexcept = default;

std::int32_t SpeedEstimator::init(const bench_config_t& config) noexcept {
    config_ = config;
    has_last_ = false;
    const std::int32_t ret = rotation_init(&context_, &config_);
    ready_ = (ret == 0);
    return ret;
}

void SpeedEstimator::reset() noexcept {
    rotation_reset(&context_);
    has_last_ = false;
}

SpeedSample SpeedEstimator::process(const RowView& row, std::uint32_t duration_us) noexcept {
    SpeedSample out;
    out.sample_end_us = row.sample_end_us;
    if (!ready_) {
        out.error = BENCH_ERROR_STATE;
        return out;
    }
    if (row.quality != RowQuality::Valid) {
        out.error = BENCH_ERROR_ARGUMENT;
        return out;
    }

    // Restart the window instead of letting rotation_core reject (and drop) this sample when
    // the continuity interval is exceeded: the current row becomes the new reference.
    if (has_last_ && (row.sample_end_us <= last_sample_us_ ||
                      row.sample_end_us - last_sample_us_ > config_.sample_max_interval_us)) {
        rotation_reset(&context_);
        has_last_ = false;
    }

    sensor_sample_t sample{};
    sample.sample_us = row.sample_end_us;
    sample.bus_duration_us = duration_us;
    sample.raw_angle = row.raw_angle;
    sample.valid = TRUE;

    sensor_diagnostic_t diagnostic{};
    diagnostic.status_time_us = row.sample_end_us; // STATUS is read with each angle on the bench
    diagnostic.status = row.status;
    diagnostic.status_present = TRUE;
    diagnostic.magnet_ok = TRUE; // classify_row already required MD set, ML and MH clear

    rotation_result_t result{};
    out.error = rotation_process(&context_, &sample, &diagnostic, &result);
    if (out.error != 0) {
        has_last_ = false; // rotation_core reset itself
        return out;
    }
    has_last_ = true;
    last_sample_us_ = row.sample_end_us;
    if (result.speed_valid) {
        out.speed_valid = true;
        out.speed_mdeg_per_s = result.speed_mdeg_per_second;
        out.speed_center_us = result.speed_center_us;
    }
    return out;
}

} // namespace treadmill
