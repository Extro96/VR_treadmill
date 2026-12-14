#include <cstdint>

#include "test_harness.hpp"
#include "treadmill/sequence_tracker.hpp"

using namespace treadmill;

namespace {

// Adopts `session` starting at `first` (3 confirming rows); returns the last sequence used.
std::uint32_t adopt(SequenceTracker& t, std::uint64_t session, std::uint32_t first) {
    CHECK(t.observe(session, first) == SequenceDisposition::SessionCandidate);
    CHECK(t.observe(session, first + 1) == SequenceDisposition::SessionCandidate);
    CHECK(t.observe(session, first + 2) == SequenceDisposition::NewSession);
    return first + 2;
}

void test_first_session_needs_confirmation() {
    SequenceTracker t;
    CHECK(t.observe(1, 10) == SequenceDisposition::SessionCandidate);
    CHECK(!t.has_session());
    CHECK(t.observe(1, 10) == SequenceDisposition::SessionCandidate); // not increasing: run restarts
    CHECK(t.observe(1, 11) == SequenceDisposition::SessionCandidate);
    CHECK(t.observe(1, 12) == SequenceDisposition::NewSession);
    CHECK(t.has_session());
    CHECK_EQ(t.last_sequence(), 12);
}

void test_duplicates_and_reordering() {
    SequenceTracker t;
    adopt(t, 1, 8); // last 10
    CHECK(t.observe(1, 11) == SequenceDisposition::Accepted);
    CHECK(t.observe(1, 11) == SequenceDisposition::Duplicate);
    CHECK(t.observe(1, 14) == SequenceDisposition::Accepted); // 12, 13 missing
    CHECK(t.observe(1, 12) == SequenceDisposition::Older);    // late: no catch-up
    CHECK(t.observe(1, 13) == SequenceDisposition::Older);
    CHECK(t.observe(1, 14) == SequenceDisposition::Duplicate);
    CHECK(t.observe(1, 15) == SequenceDisposition::Accepted);
    CHECK_EQ(t.last_sequence(), 15);
    CHECK_EQ(t.stats().duplicates, 2);
    CHECK_EQ(t.stats().older, 2);
    CHECK_EQ(t.stats().sequence_gaps, 2);
}

void test_session_change_confirmed() {
    SequenceTracker t;
    adopt(t, 100, 500);
    CHECK(t.observe(100, 503) == SequenceDisposition::Accepted);
    // Reboot: the new session is held as candidate for two rows, adopted on the third.
    CHECK(t.observe(200, 1) == SequenceDisposition::SessionCandidate);
    CHECK(t.observe(200, 2) == SequenceDisposition::SessionCandidate);
    CHECK(t.session() == 100u);
    CHECK(t.observe(200, 3) == SequenceDisposition::NewSession);
    CHECK(t.session() == 200u);
    CHECK_EQ(t.last_sequence(), 3);
    // A straggler of the replaced session is only a candidate, never adopted alone.
    CHECK(t.observe(100, 504) == SequenceDisposition::SessionCandidate);
    CHECK(t.observe(200, 4) == SequenceDisposition::Accepted);
    CHECK(t.session() == 200u);
    CHECK_EQ(t.stats().sessions, 2);
}

// D2 regression: one stray datagram with an unknown session must not lock out the live one.
void test_stray_session_cannot_take_over() {
    SequenceTracker t;
    std::uint32_t s = adopt(t, 0xA, 1);
    for (++s; s <= 10; ++s) {
        CHECK(t.observe(0xA, s) == SequenceDisposition::Accepted);
    }
    CHECK(t.observe(0x2, 77) == SequenceDisposition::SessionCandidate); // stray "Z"
    std::uint64_t accepted = 0;
    for (std::uint32_t k = 11; k <= 1000; ++k) {
        accepted += t.observe(0xA, k) == SequenceDisposition::Accepted ? 1u : 0u;
    }
    CHECK_EQ(accepted, 990);
    CHECK(t.session() == 0xAu);

    // Interleaved strays (two rows, broken by live traffic) never confirm.
    CHECK(t.observe(0x2, 78) == SequenceDisposition::SessionCandidate);
    CHECK(t.observe(0x2, 79) == SequenceDisposition::SessionCandidate);
    CHECK(t.observe(0xA, 1001) == SequenceDisposition::Accepted);
    CHECK(t.observe(0x2, 80) == SequenceDisposition::SessionCandidate);
    CHECK(t.session() == 0xAu);
}

// D2 regression: A -> B -> A is possible (no permanent lockout of a former session).
void test_session_a_b_a() {
    SequenceTracker t;
    adopt(t, 0xA, 1);
    adopt(t, 0xB, 1);
    CHECK(t.session() == 0xBu);
    adopt(t, 0xA, 50);
    CHECK(t.session() == 0xAu);
    CHECK(t.observe(0xA, 53) == SequenceDisposition::Accepted);
    CHECK_EQ(t.stats().sessions, 3);
}

// D3 regression: restart reusing the same session id, sequences restart low.
void test_same_id_restart() {
    SequenceTracker t;
    adopt(t, 0xA, 5000); // last 5002
    // Small reorders remain Older.
    CHECK(t.observe(0xA, 4990) == SequenceDisposition::Older);
    CHECK(t.observe(0xA, 4002) == SequenceDisposition::Older); // exactly 1000 behind: not a restart
    // One far-behind row alone is not enough.
    CHECK(t.observe(0xA, 1) == SequenceDisposition::SessionCandidate);
    CHECK(t.observe(0xA, 5003) == SequenceDisposition::Accepted); // live stream breaks the run
    CHECK(t.observe(0xA, 2) == SequenceDisposition::SessionCandidate);
    CHECK(t.observe(0xA, 3) == SequenceDisposition::SessionCandidate);
    CHECK(t.observe(0xA, 4) == SequenceDisposition::NewSession);
    CHECK_EQ(t.last_sequence(), 4);
    CHECK(t.observe(0xA, 5) == SequenceDisposition::Accepted);
    CHECK_EQ(t.stats().restarts, 1);
    t.reset();
    CHECK(!t.has_session());
}

} // namespace

int main() {
    RUN(test_first_session_needs_confirmation);
    RUN(test_duplicates_and_reordering);
    RUN(test_session_change_confirmed);
    RUN(test_stray_session_cannot_take_over);
    RUN(test_session_a_b_a);
    RUN(test_same_id_restart);
    return test::finish("test_sequence");
}
