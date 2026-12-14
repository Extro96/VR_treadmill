// Freshness ESTIMATE of measurements (D-21 "Fraicheur").
//
// The firmware has no clock-synchronisation or RTT probe. The ESP32 -> PC clock offset is
// therefore ESTIMATED as a sliding minimum of (pc_arrival_us - esp_sample_end_us). The
// "relative age" of a row is its offset minus that minimum: the extra delay above the fastest
// row observed recently. The true age is relative_age + L, where L (the minimum one-way
// latency, including Wi-Fi and the ESP32 send path) is UNKNOWN and not measured.
// Consequences:
//   * relative ages are a lower bound of the real ages; D-21 percentiles cannot be qualified
//     with this estimate alone;
//   * safety timing (hold / decay / link lost) uses PC arrival time only, never this estimate;
//   * the estimate may only make the driver more conservative (reject a row as stale).
//
// Drift tolerance: the minimum is taken over kBuckets buckets of bucket_us PC time (10 s by
// default), so an offset that grows with clock drift is re-learned when old buckets expire.
// With a +/-100 ppm crystal the bias is at most ~1 ms over the window; a shrinking offset is
// adopted immediately.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace treadmill {

class ClockOffsetEstimator {
public:
    static constexpr std::size_t kBuckets = 10;

    explicit ClockOffsetEstimator(std::uint64_t bucket_us = 1000000u) noexcept;

    // Records one row and returns its relative age in microseconds (>= 0).
    std::int64_t observe(std::uint64_t pc_arrival_us, std::uint64_t esp_sample_end_us) noexcept;
    void reset() noexcept;

    bool has_estimate() const noexcept { return samples_ > 0u; }
    // True once at least one full bucket of history exists (the minimum is meaningful).
    bool established() const noexcept { return samples_ >= kEstablishedSamples; }
    std::int64_t offset_us() const noexcept { return current_min_; }
    std::uint64_t samples() const noexcept { return samples_; }

private:
    static constexpr std::uint64_t kEstablishedSamples = 100u;
    struct Bucket {
        std::uint64_t id = 0;
        std::int64_t min_offset = 0;
        bool used = false;
    };

    std::array<Bucket, kBuckets> buckets_{};
    std::uint64_t bucket_us_;
    std::uint64_t samples_ = 0;
    std::int64_t current_min_ = 0;
};

struct AgeSummary {
    std::size_t count = 0;
    std::int64_t median_us = 0;
    std::int64_t p99_us = 0;
    std::int64_t max_us = 0;
};

// Fixed-capacity history of the last kCapacity relative ages (no allocation).
class AgeHistory {
public:
    static constexpr std::size_t kCapacity = 1024;

    void add(std::int64_t age_us) noexcept;
    void reset() noexcept;
    // Sorts a preallocated scratch copy: O(n log n), call at display rate, not per datagram.
    AgeSummary summarize() noexcept;

private:
    std::array<std::int64_t, kCapacity> ring_{};
    std::array<std::int64_t, kCapacity> scratch_{};
    std::size_t head_ = 0;
    std::size_t count_ = 0;
};

} // namespace treadmill
