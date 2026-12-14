#include "treadmill/sequence_tracker.hpp"

namespace treadmill {

SequenceTracker::SequenceTracker(const SequenceConfig& config) noexcept : config_(config) {
    if (config_.confirm_count == 0u) {
        config_.confirm_count = 1u;
    }
}

SequenceDisposition SequenceTracker::observe_candidate(std::uint64_t session, std::uint32_t sequence,
                                                       bool restart) noexcept {
    if (candidate_count_ > 0u && session == candidate_session_ && sequence > candidate_last_) {
        ++candidate_count_;
    } else {
        candidate_session_ = session;
        candidate_count_ = 1u;
    }
    candidate_last_ = sequence;

    if (candidate_count_ < config_.confirm_count) {
        ++stats_.candidates;
        return SequenceDisposition::SessionCandidate;
    }
    session_ = session;
    last_sequence_ = sequence;
    has_session_ = true;
    candidate_count_ = 0;
    ++stats_.sessions;
    if (restart) {
        ++stats_.restarts;
    }
    ++stats_.accepted;
    return SequenceDisposition::NewSession;
}

SequenceDisposition SequenceTracker::observe(std::uint64_t session, std::uint32_t sequence) noexcept {
    if (!has_session_ || session != session_) {
        return observe_candidate(session, sequence, false);
    }
    if (sequence == last_sequence_) {
        candidate_count_ = 0;
        ++stats_.duplicates;
        return SequenceDisposition::Duplicate;
    }
    if (sequence < last_sequence_) {
        if (last_sequence_ - sequence > config_.restart_jump) {
            // Far behind the live stream: an ESP32 restart reusing its session id (or a
            // 32-bit wrap after ~497 days), confirmed like a new session.
            return observe_candidate(session, sequence, true);
        }
        candidate_count_ = 0;
        ++stats_.older;
        return SequenceDisposition::Older;
    }
    candidate_count_ = 0; // the live session is still talking: the candidate run is broken
    stats_.sequence_gaps += static_cast<std::uint64_t>(sequence - last_sequence_ - 1u);
    last_sequence_ = sequence;
    ++stats_.accepted;
    return SequenceDisposition::Accepted;
}

void SequenceTracker::reset() noexcept {
    const SequenceConfig config = config_;
    *this = SequenceTracker{config};
}

} // namespace treadmill
