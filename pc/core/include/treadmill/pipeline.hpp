// Receive-side pipeline: datagram -> decoder -> session/sequence -> row quality ->
// rotation_core speed -> freshness estimate -> D-21 output state machine.
// All storage is owned by the object (no allocation after construction).
//
// Threading contract (the SteamVR driver calls ingest() on a receiver thread and output() on
// the frame thread):
//   * set_stop() / stop_requested() are lock-free and callable from any thread; output() reads
//     the stop flag first, so an explicit stop forces speed 0 without taking any lock.
//   * ingest(), output(), init(), age_summary() and the stats accessors share mutable state and
//     must be called by a single owner thread or under one mutex provided by the caller (the
//     work under that mutex is bounded and allocation-free).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "treadmill/datagram.hpp"
#include "treadmill/freshness.hpp"
#include "treadmill/output_state.hpp"
#include "treadmill/sequence_tracker.hpp"
#include "treadmill/speed_estimator.hpp"

namespace treadmill {

struct PipelineConfig {
    bench_config_t rotation = default_pc_rotation_profile();
    OutputConfig output{};
    // Roller diameter in millimetres for the linear speed. 0 means "non calibre": no value is
    // claimed as real and the linear speed is reported as unavailable.
    double roller_diameter_mm = 0.0;
};

enum class IngestResult : std::uint8_t {
    Measurement,     // fresh valid speed handed to the state machine
    Warmup,          // valid row, estimation window not yet full
    DecodeError,
    Duplicate,
    Older,
    SessionCandidate, // unconfirmed new session or restart: not used for output
    InvalidRow,      // counted as absent
    EstimatorError,  // rotation_core rejected the row: counted as absent
    Stale,           // relative age > 100 ms: counted as absent
    IgnoredStopped,
};

struct PipelineStats {
    std::uint64_t datagrams = 0;
    std::array<std::uint64_t, kDecodeStatusCount> decode{};   // index = DecodeStatus
    std::array<std::uint64_t, kRowQualityCount> quality{};    // index = RowQuality (accepted rows)
    std::uint64_t estimator_errors = 0;
    std::uint64_t warmup = 0;
    std::uint64_t measurements = 0;
    std::uint64_t stale = 0;
    std::uint64_t ignored_stopped = 0;
    std::uint64_t session_resets = 0; // session changes after the first session
};

struct PipelineOutput {
    DriverState state = DriverState::LinkLost;
    std::int32_t angular_mdeg_per_s = 0;
    bool linear_calibrated = false;
    double linear_m_per_s = 0.0;        // meaningful only when linear_calibrated
    bool has_fresh = false;
    std::uint64_t since_fresh_us = 0;
};

class Pipeline {
public:
    Pipeline() noexcept = default;
    Pipeline(const Pipeline&) = delete;
    Pipeline& operator=(const Pipeline&) = delete;

    // Returns false if the rotation profile is rejected by rotation_core.
    bool init(const PipelineConfig& config) noexcept;

    IngestResult ingest(const std::uint8_t* data, std::size_t size, std::uint64_t arrival_us) noexcept;
    // Any thread, lock-free.
    void set_stop(std::uint64_t now_us, bool stop) noexcept { state_.set_stop(now_us, stop); }
    bool stop_requested() const noexcept { return state_.stop_requested(); }

    PipelineOutput output(std::uint64_t now_us) const noexcept;

    const PipelineStats& stats() const noexcept { return stats_; }
    const SequenceStats& sequence_stats() const noexcept { return tracker_.stats(); }
    bool has_session() const noexcept { return tracker_.has_session(); }
    std::uint64_t session() const noexcept { return tracker_.session(); }
    const ClockOffsetEstimator& clock() const noexcept { return clock_; }
    AgeSummary age_summary() noexcept { return ages_.summarize(); }
    const PipelineConfig& config() const noexcept { return config_; }

private:
    PipelineConfig config_{};
    SequenceTracker tracker_{};
    SpeedEstimator estimator_{};
    ClockOffsetEstimator clock_{};
    AgeHistory ages_{};
    OutputStateMachine state_{};
    PipelineStats stats_{};
};

// Linear surface speed for a roller of the given diameter (m/s). Pure helper.
double linear_speed_m_per_s(std::int32_t angular_mdeg_per_s, double diameter_mm) noexcept;

} // namespace treadmill
