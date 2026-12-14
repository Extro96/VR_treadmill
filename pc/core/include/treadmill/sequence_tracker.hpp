// Session and sequence admission (D-21 "reprise"): only the most recent row counts.
// Duplicates and rows older than the last accepted one are dropped, without catch-up.
// A new session identifier means the ESP32 rebooted and resets every downstream state.
#pragma once

#include <cstdint>

namespace treadmill {

enum class SequenceDisposition : std::uint8_t {
    Accepted,        // newer row of the current session
    NewSession,      // first row of a new session (first datagram ever included)
    Duplicate,       // same sequence as the last accepted row
    Older,           // sequence lower than the last accepted row (late/reordered)
    PreviousSession, // straggler from the session that was just replaced
};

struct SequenceStats {
    std::uint64_t accepted = 0;         // includes NewSession rows
    std::uint64_t duplicates = 0;
    std::uint64_t older = 0;
    std::uint64_t previous_session = 0;
    std::uint64_t sequence_gaps = 0;    // rows never seen between accepted rows (loss or ESP32 coalescing)
    std::uint64_t sessions = 0;         // distinct sessions started (first one included)
};

class SequenceTracker {
public:
    SequenceDisposition observe(std::uint64_t session, std::uint32_t sequence) noexcept;
    void reset() noexcept;

    bool has_session() const noexcept { return has_session_; }
    std::uint64_t session() const noexcept { return session_; }
    std::uint32_t last_sequence() const noexcept { return last_sequence_; }
    const SequenceStats& stats() const noexcept { return stats_; }

private:
    SequenceStats stats_{};
    std::uint64_t session_ = 0;
    std::uint64_t previous_session_ = 0;
    std::uint32_t last_sequence_ = 0;
    bool has_session_ = false;
};

} // namespace treadmill
