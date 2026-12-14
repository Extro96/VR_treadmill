// Session and sequence admission (D-21 "reprise"): only the most recent row counts.
// Duplicates and rows older than the last accepted one are dropped, without catch-up.
//
// Session changes are CONFIRMED before they reset the driver: a different session id, or a
// large backward jump of the sequence within the current session (ESP32 restart reusing its
// id), becomes the new current session only after confirm_count (3) consecutive datagrams of
// that candidate with strictly increasing sequences. Until then the current session keeps
// being accepted normally and candidate rows are not used for output. A datagram of the
// current session breaks the candidate run. There is no permanent lockout of any session id:
// a single stray or corrupted datagram can never take over or block the live stream.
#pragma once

#include <cstdint>

namespace treadmill {

enum class SequenceDisposition : std::uint8_t {
    Accepted,         // newer row of the current session
    NewSession,       // confirming row of a new (or restarted) session: reset downstream state
    Duplicate,        // same sequence as the last accepted row
    Older,            // sequence lower than the last accepted row (late/reordered)
    SessionCandidate, // row of an unconfirmed session or restart: not used for output
};

struct SequenceStats {
    std::uint64_t accepted = 0;          // includes NewSession rows
    std::uint64_t duplicates = 0;
    std::uint64_t older = 0;
    std::uint64_t candidates = 0;        // rows held as session/restart candidates
    std::uint64_t sequence_gaps = 0;     // rows never seen between accepted rows (loss or ESP32 coalescing)
    std::uint64_t sessions = 0;          // sessions adopted (first one included)
    std::uint64_t restarts = 0;          // of which same-id restarts detected by a backward jump
};

struct SequenceConfig {
    std::uint32_t confirm_count = 3;     // consecutive in-order rows to adopt a session
    std::uint32_t restart_jump = 1000;   // backward jump (> 10 s at 100 Hz) meaning a restart
};

class SequenceTracker {
public:
    explicit SequenceTracker(const SequenceConfig& config = SequenceConfig{}) noexcept;

    SequenceDisposition observe(std::uint64_t session, std::uint32_t sequence) noexcept;
    void reset() noexcept;

    bool has_session() const noexcept { return has_session_; }
    std::uint64_t session() const noexcept { return session_; }
    std::uint32_t last_sequence() const noexcept { return last_sequence_; }
    const SequenceStats& stats() const noexcept { return stats_; }

private:
    SequenceDisposition observe_candidate(std::uint64_t session, std::uint32_t sequence, bool restart) noexcept;

    SequenceConfig config_;
    SequenceStats stats_{};
    std::uint64_t session_ = 0;
    std::uint64_t candidate_session_ = 0;
    std::uint32_t last_sequence_ = 0;
    std::uint32_t candidate_last_ = 0;
    std::uint32_t candidate_count_ = 0;
    bool has_session_ = false;
};

} // namespace treadmill
