#include "treadmill/pipeline.hpp"

namespace treadmill {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kMdegPerTurn = 360000.0;
constexpr double kMmPerM = 1000.0;

} // namespace

double linear_speed_m_per_s(std::int32_t angular_mdeg_per_s, double diameter_mm) noexcept {
    return (static_cast<double>(angular_mdeg_per_s) / kMdegPerTurn) * kPi * diameter_mm / kMmPerM;
}

bool Pipeline::init(const PipelineConfig& config) noexcept {
    config_ = config;
    tracker_.reset();
    clock_.reset();
    ages_.reset();
    state_ = OutputStateMachine(config_.output);
    stats_ = PipelineStats{};
    return estimator_.init(config_.rotation) == 0;
}

IngestResult Pipeline::ingest(const std::uint8_t* data, std::size_t size, std::uint64_t arrival_us) noexcept {
    ++stats_.datagrams;
    Datagram datagram;
    const DecodeStatus decoded = decode_datagram(data, size, datagram);
    ++stats_.decode[static_cast<std::size_t>(decoded)];
    if (decoded != DecodeStatus::Ok) {
        return IngestResult::DecodeError;
    }

    switch (tracker_.observe(datagram.session, datagram.row.sequence)) {
    case SequenceDisposition::Duplicate:
        return IngestResult::Duplicate;
    case SequenceDisposition::Older:
        return IngestResult::Older;
    case SequenceDisposition::PreviousSession:
        return IngestResult::PreviousSession;
    case SequenceDisposition::NewSession:
        if (tracker_.stats().sessions > 1u) {
            ++stats_.session_resets;
        }
        estimator_.reset();
        clock_.reset();
        ages_.reset();
        state_.on_session_reset(arrival_us);
        break;
    case SequenceDisposition::Accepted:
        break;
    }

    const RowView row = classify_row(datagram.row);
    ++stats_.quality[static_cast<std::size_t>(row.quality)];

    // The ESP32 timestamp is meaningful for every accepted row, even an invalid reading.
    std::int64_t age = 0;
    if (row.quality != RowQuality::TimingOverflow) {
        age = clock_.observe(arrival_us, row.sample_end_us);
        ages_.add(age);
    }

    if (row.quality != RowQuality::Valid) {
        state_.on_absent(arrival_us);
        return IngestResult::InvalidRow;
    }

    const SpeedSample speed = estimator_.process(row, datagram.row.duration_us);
    if (speed.error != 0) {
        ++stats_.estimator_errors;
        state_.on_absent(arrival_us);
        return IngestResult::EstimatorError;
    }
    if (!speed.speed_valid) {
        ++stats_.warmup;
        return IngestResult::Warmup;
    }

    switch (state_.on_measurement(arrival_us, speed.speed_mdeg_per_s, age)) {
    case MeasurementResult::Accepted:
        ++stats_.measurements;
        return IngestResult::Measurement;
    case MeasurementResult::Stale:
        ++stats_.stale;
        return IngestResult::Stale;
    case MeasurementResult::IgnoredStopped:
        ++stats_.ignored_stopped;
        return IngestResult::IgnoredStopped;
    }
    return IngestResult::Measurement;
}

PipelineOutput Pipeline::output(std::uint64_t now_us) const noexcept {
    const DriverOutput d = state_.evaluate(now_us);
    PipelineOutput out;
    out.state = d.state;
    out.angular_mdeg_per_s = d.speed_mdeg_per_s;
    out.has_fresh = d.has_fresh;
    out.since_fresh_us = d.since_fresh_us;
    out.linear_calibrated = config_.roller_diameter_mm > 0.0;
    if (out.linear_calibrated) {
        out.linear_m_per_s = linear_speed_m_per_s(d.speed_mdeg_per_s, config_.roller_diameter_mm);
    }
    return out;
}

} // namespace treadmill
