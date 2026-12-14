#include "treadmill/sequence_tracker.hpp"

namespace treadmill {

SequenceDisposition SequenceTracker::observe(std::uint64_t session, std::uint32_t sequence) noexcept {
    if (has_session_ && session != session_ && session == previous_session_) {
        ++stats_.previous_session;
        return SequenceDisposition::PreviousSession;
    }
    if (!has_session_ || session != session_) {
        previous_session_ = has_session_ ? session_ : 0u;
        session_ = session;
        last_sequence_ = sequence;
        has_session_ = true;
        ++stats_.sessions;
        ++stats_.accepted;
        return SequenceDisposition::NewSession;
    }
    if (sequence == last_sequence_) {
        ++stats_.duplicates;
        return SequenceDisposition::Duplicate;
    }
    if (sequence < last_sequence_) {
        // The 32-bit sequence wraps after ~497 days at 100 Hz; a wrap is treated as older.
        ++stats_.older;
        return SequenceDisposition::Older;
    }
    stats_.sequence_gaps += static_cast<std::uint64_t>(sequence - last_sequence_ - 1u);
    last_sequence_ = sequence;
    ++stats_.accepted;
    return SequenceDisposition::Accepted;
}

void SequenceTracker::reset() noexcept {
    *this = SequenceTracker{};
}

} // namespace treadmill
