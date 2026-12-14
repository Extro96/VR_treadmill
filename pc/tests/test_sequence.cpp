#include "test_harness.hpp"
#include "treadmill/sequence_tracker.hpp"

using namespace treadmill;

namespace {

void test_duplicates_and_reordering() {
    SequenceTracker t;
    CHECK(t.observe(1, 10) == SequenceDisposition::NewSession);
    CHECK(t.observe(1, 11) == SequenceDisposition::Accepted);
    CHECK(t.observe(1, 11) == SequenceDisposition::Duplicate);
    CHECK(t.observe(1, 14) == SequenceDisposition::Accepted); // 12, 13 missing
    CHECK(t.observe(1, 12) == SequenceDisposition::Older);    // late: no catch-up
    CHECK(t.observe(1, 13) == SequenceDisposition::Older);
    CHECK(t.observe(1, 14) == SequenceDisposition::Duplicate);
    CHECK(t.observe(1, 15) == SequenceDisposition::Accepted);
    CHECK_EQ(t.last_sequence(), 15);
    CHECK_EQ(t.stats().accepted, 4);
    CHECK_EQ(t.stats().duplicates, 2);
    CHECK_EQ(t.stats().older, 2);
    CHECK_EQ(t.stats().sequence_gaps, 2);
}

void test_session_change() {
    SequenceTracker t;
    CHECK(t.observe(100, 500) == SequenceDisposition::NewSession);
    CHECK(t.observe(100, 501) == SequenceDisposition::Accepted);
    // Reboot: lower sequence accepted because the session changed.
    CHECK(t.observe(200, 1) == SequenceDisposition::NewSession);
    CHECK(t.session() == 200u);
    CHECK_EQ(t.last_sequence(), 1);
    CHECK(t.observe(200, 2) == SequenceDisposition::Accepted);
    // Straggler of the replaced session is dropped, not taken as another reboot.
    CHECK(t.observe(100, 502) == SequenceDisposition::PreviousSession);
    CHECK(t.session() == 200u);
    CHECK(t.observe(200, 3) == SequenceDisposition::Accepted);
    CHECK_EQ(t.stats().sessions, 2);
    CHECK_EQ(t.stats().previous_session, 1);
    CHECK_EQ(t.stats().sequence_gaps, 0);
    t.reset();
    CHECK(!t.has_session());
}

} // namespace

int main() {
    RUN(test_duplicates_and_reordering);
    RUN(test_session_change);
    return test::finish("test_sequence");
}
