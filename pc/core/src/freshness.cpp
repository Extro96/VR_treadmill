#include "treadmill/freshness.hpp"

#include <algorithm>
#include <limits>

namespace treadmill {
namespace {

std::int64_t clamp_to_i64(std::uint64_t v) noexcept {
    constexpr std::uint64_t kMax = static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
    return static_cast<std::int64_t>(v > kMax ? kMax : v);
}

} // namespace

ClockOffsetEstimator::ClockOffsetEstimator(std::uint64_t bucket_us) noexcept
    : bucket_us_(bucket_us == 0u ? 1u : bucket_us) {}

std::int64_t ClockOffsetEstimator::observe(std::uint64_t pc_arrival_us, std::uint64_t esp_sample_end_us) noexcept {
    // Both clocks start near zero (PC steady clock, ESP32 boot time): the difference fits.
    const std::int64_t offset = clamp_to_i64(pc_arrival_us) - clamp_to_i64(esp_sample_end_us);
    const std::uint64_t id = pc_arrival_us / bucket_us_;
    Bucket& slot = buckets_[static_cast<std::size_t>(id % kBuckets)];
    if (!slot.used || slot.id != id) {
        slot.id = id;
        slot.min_offset = offset;
        slot.used = true;
    } else if (offset < slot.min_offset) {
        slot.min_offset = offset;
    }

    bool any = false;
    std::int64_t minimum = offset;
    for (const Bucket& b : buckets_) {
        // Only buckets inside the sliding window; future ids (PC clock jump) are ignored.
        if (b.used && b.id <= id && id - b.id < kBuckets) {
            minimum = any ? std::min(minimum, b.min_offset) : b.min_offset;
            any = true;
        }
    }
    current_min_ = minimum;
    ++samples_;
    const std::int64_t age = offset - minimum;
    return age < 0 ? 0 : age;
}

void ClockOffsetEstimator::reset() noexcept {
    buckets_ = {};
    samples_ = 0;
    current_min_ = 0;
}

void AgeHistory::add(std::int64_t age_us) noexcept {
    ring_[head_] = age_us;
    head_ = (head_ + 1u) % kCapacity;
    if (count_ < kCapacity) {
        ++count_;
    }
}

void AgeHistory::reset() noexcept {
    head_ = 0;
    count_ = 0;
}

AgeSummary AgeHistory::summarize() noexcept {
    AgeSummary s;
    s.count = count_;
    if (count_ == 0u) {
        return s;
    }
    std::copy(ring_.begin(), ring_.begin() + static_cast<std::ptrdiff_t>(count_), scratch_.begin());
    std::sort(scratch_.begin(), scratch_.begin() + static_cast<std::ptrdiff_t>(count_));
    // Nearest-rank percentiles.
    const std::size_t median_rank = (count_ + 1u) / 2u;
    const std::size_t p99_rank = (count_ * 99u + 99u) / 100u;
    s.median_us = scratch_[median_rank - 1u];
    s.p99_us = scratch_[std::min(p99_rank, count_) - 1u];
    s.max_us = scratch_[count_ - 1u];
    return s;
}

} // namespace treadmill
