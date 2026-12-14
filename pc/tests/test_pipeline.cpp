// End-to-end: encoded UD01 datagrams -> decoder -> sequence -> rotation_core -> D-21 output.
#include <array>
#include <cstdint>

#include "test_harness.hpp"
#include "treadmill/pipeline.hpp"

using namespace treadmill;

namespace {

constexpr std::uint64_t kMs = 1000;
constexpr std::uint64_t kPeriod = 10000;
constexpr std::uint32_t kCountsPerRow = 40; // 4000 counts/s = 351562.5 mdeg/s
constexpr std::int32_t kExpectedSpeed = 351563;

// Synthetic ESP32: one row every 10 ms, arrival = PC epoch + ESP time + latency.
struct FakeEsp {
    std::uint64_t session = 0xABCDEF01u;
    std::uint32_t sequence = 0;
    std::uint64_t esp_us = 1000000;
    std::uint64_t pc_offset = 40000000;
    std::uint32_t angle = 100;
    std::uint64_t latency = 3000;

    std::array<std::uint8_t, kDatagramBytes> next(std::uint8_t status = 0x20, std::int32_t native = 0) {
        ++sequence;
        esp_us += kPeriod;
        angle = (angle + kCountsPerRow) % kCountsPerTurn;
        Datagram d;
        d.session = session;
        d.row.sequence = sequence;
        d.row.scheduled_us = esp_us;
        d.row.start_delay_us = 50;
        d.row.duration_us = 600;
        d.row.raw_status = angle | (static_cast<std::uint32_t>(status) << 16);
        d.row.native_error = native;
        std::array<std::uint8_t, kDatagramBytes> bytes{};
        (void)encode_datagram(d, bytes.data(), bytes.size());
        return bytes;
    }
    std::uint64_t arrival() const { return pc_offset + esp_us + 650 + latency; }
};

IngestResult feed(Pipeline& p, FakeEsp& esp) {
    const auto bytes = esp.next();
    return p.ingest(bytes.data(), bytes.size(), esp.arrival());
}

void init(Pipeline& p, double diameter = 0.0) {
    PipelineConfig cfg;
    cfg.roller_diameter_mm = diameter;
    CHECK(p.init(cfg));
}

void test_warmup_speed_and_resume() {
    Pipeline p;
    init(p);
    FakeEsp esp;
    // 9 rows fill the 8-delta window; speeds 1..3 requalify; then 100 ms ramp.
    int first_measurement = -1;
    for (int i = 0; i < 40; ++i) {
        const IngestResult r = feed(p, esp);
        if (r == IngestResult::Measurement && first_measurement < 0) {
            first_measurement = i;
        }
    }
    CHECK_EQ(first_measurement, 10); // 2 session-confirmation rows + 9-row window
    const PipelineOutput o = p.output(esp.arrival());
    CHECK(o.state == DriverState::Active);
    CHECK(o.angular_mdeg_per_s >= kExpectedSpeed - 1 && o.angular_mdeg_per_s <= kExpectedSpeed + 1);
    CHECK(!o.linear_calibrated);
}

void test_resume_under_500ms_after_outage() {
    Pipeline p;
    init(p);
    FakeEsp esp;
    for (int i = 0; i < 40; ++i) {
        feed(p, esp);
    }
    // 400 ms outage: rows generated but lost.
    for (int i = 0; i < 40; ++i) {
        (void)esp.next();
    }
    CHECK(p.output(esp.arrival()).state == DriverState::LinkLost);
    const auto first = esp.next();
    const std::uint64_t link_back = esp.arrival();
    p.ingest(first.data(), first.size(), link_back);
    std::uint64_t moving_at = 0;
    std::uint64_t full_at = 0;
    for (int i = 0; i < 60; ++i) {
        feed(p, esp);
        const PipelineOutput o = p.output(esp.arrival());
        if (moving_at == 0 && o.angular_mdeg_per_s != 0) {
            moving_at = esp.arrival();
        }
        if (full_at == 0 && o.state == DriverState::Active) {
            full_at = esp.arrival();
        }
    }
    CHECK(moving_at != 0);
    CHECK(moving_at - link_back < 500 * kMs);
    CHECK(full_at - link_back < 500 * kMs);
    // Warmup 80 ms + 2 more estimates + ~100 ms ramp.
    CHECK(full_at - link_back >= 180 * kMs);
}

void test_duplicates_older_and_single_loss() {
    Pipeline p;
    init(p);
    FakeEsp esp;
    std::array<std::uint8_t, kDatagramBytes> previous{};
    for (int i = 0; i < 30; ++i) {
        previous = esp.next();
        p.ingest(previous.data(), previous.size(), esp.arrival());
    }
    CHECK(p.ingest(previous.data(), previous.size(), esp.arrival()) == IngestResult::Duplicate);
    const auto late = esp.next();
    const auto newer = esp.next();
    CHECK(p.ingest(newer.data(), newer.size(), esp.arrival()) == IngestResult::Measurement);
    CHECK(p.ingest(late.data(), late.size(), esp.arrival()) == IngestResult::Older);
    // One lost row: the estimator window survives (40 ms continuity), no warm-up.
    (void)esp.next();
    CHECK(feed(p, esp) == IngestResult::Measurement);
    CHECK_EQ(p.sequence_stats().duplicates, 1);
    CHECK_EQ(p.sequence_stats().older, 1);
    CHECK_EQ(p.sequence_stats().sequence_gaps, 2);
    CHECK(p.output(esp.arrival()).state == DriverState::Active);
}

void test_invalid_rows_are_absent() {
    Pipeline p;
    init(p);
    FakeEsp esp;
    for (int i = 0; i < 30; ++i) {
        feed(p, esp);
    }
    const std::uint64_t last_good = esp.arrival();
    for (int i = 0; i < 6; ++i) { // 60 ms of bad magnet / I2C errors
        const auto bad = (i % 2 == 0) ? esp.next(0x30) : esp.next(0x20, -1);
        CHECK(p.ingest(bad.data(), bad.size(), esp.arrival()) == IngestResult::InvalidRow);
    }
    const PipelineOutput o = p.output(esp.arrival());
    CHECK(o.state == DriverState::Decay);
    CHECK(o.since_fresh_us == esp.arrival() - last_good);
    // Gap > 40 ms restarts the estimation window: next valid rows are warm-up.
    CHECK(feed(p, esp) == IngestResult::Warmup);
    CHECK_EQ(p.stats().quality[static_cast<std::size_t>(RowQuality::MagnetBad)], 3);
    CHECK_EQ(p.stats().quality[static_cast<std::size_t>(RowQuality::NativeError)], 3);
}

void test_session_change_resets() {
    Pipeline p;
    init(p);
    FakeEsp esp;
    for (int i = 0; i < 30; ++i) {
        feed(p, esp);
    }
    CHECK(p.output(esp.arrival()).state == DriverState::Active);
    FakeEsp rebooted;
    rebooted.session = 0x5555u;
    rebooted.esp_us = 200000; // ESP32 clock restarted
    rebooted.pc_offset = esp.pc_offset + esp.esp_us - rebooted.esp_us;
    CHECK(feed(p, rebooted) == IngestResult::SessionCandidate);
    CHECK(feed(p, rebooted) == IngestResult::SessionCandidate);
    CHECK(p.output(rebooted.arrival()).state != DriverState::LinkLost); // old state still holds/decays
    CHECK(feed(p, rebooted) == IngestResult::Warmup); // confirmed: reset, first reference row
    PipelineOutput o = p.output(rebooted.arrival());
    CHECK(o.state == DriverState::LinkLost);
    CHECK_EQ(o.angular_mdeg_per_s, 0);
    CHECK_EQ(p.stats().session_resets, 1);
    // A straggler from the old session is only a candidate and is not used.
    const auto old = esp.next();
    CHECK(p.ingest(old.data(), old.size(), rebooted.arrival()) == IngestResult::SessionCandidate);
    for (int i = 0; i < 40; ++i) {
        feed(p, rebooted);
    }
    CHECK(p.output(rebooted.arrival()).state == DriverState::Active);
    CHECK(p.session() == 0x5555u);
}

// D2: reboot recovery still resumes motion < 500 ms after the link returns.
void test_reboot_resume_under_500ms() {
    Pipeline p;
    init(p);
    FakeEsp esp;
    for (int i = 0; i < 40; ++i) {
        feed(p, esp);
    }
    FakeEsp rebooted;
    rebooted.session = 0x7777u;
    rebooted.esp_us = 150000;
    rebooted.pc_offset = esp.pc_offset + esp.esp_us + 300000 - rebooted.esp_us; // 300 ms silent
    const auto first = rebooted.next();
    const std::uint64_t link_back = rebooted.arrival();
    p.ingest(first.data(), first.size(), link_back);
    std::uint64_t moving_at = 0;
    std::uint64_t full_at = 0;
    for (int i = 0; i < 60; ++i) {
        feed(p, rebooted);
        const PipelineOutput o = p.output(rebooted.arrival());
        if (moving_at == 0 && o.angular_mdeg_per_s != 0) {
            moving_at = rebooted.arrival();
        }
        if (full_at == 0 && o.state == DriverState::Active) {
            full_at = rebooted.arrival();
        }
    }
    CHECK(moving_at != 0);
    CHECK(moving_at - link_back < 500 * kMs);
    CHECK(full_at - link_back < 500 * kMs);
}

// D2: one stray datagram with an unknown session does not disturb the live stream.
void test_stray_datagram_ignored() {
    Pipeline p;
    init(p);
    FakeEsp esp;
    for (int i = 0; i < 30; ++i) {
        feed(p, esp);
    }
    FakeEsp stray;
    stray.session = 0xBADu;
    CHECK(feed(p, stray) == IngestResult::SessionCandidate);
    for (int i = 0; i < 100; ++i) {
        CHECK(feed(p, esp) == IngestResult::Measurement);
    }
    CHECK(p.output(esp.arrival()).state == DriverState::Active);
    CHECK_EQ(p.stats().session_resets, 0);
}

// D3: ESP32 restart reusing the same session id, sequences restarting at 1.
void test_same_id_restart_resets() {
    Pipeline p;
    init(p);
    FakeEsp esp;
    esp.sequence = 20000;
    for (int i = 0; i < 30; ++i) {
        feed(p, esp);
    }
    FakeEsp restarted;
    restarted.session = esp.session;
    restarted.esp_us = 100000;
    restarted.pc_offset = esp.pc_offset + esp.esp_us + 300000 - restarted.esp_us;
    CHECK(feed(p, restarted) == IngestResult::SessionCandidate);
    CHECK(feed(p, restarted) == IngestResult::SessionCandidate);
    CHECK(feed(p, restarted) == IngestResult::Warmup);
    CHECK_EQ(p.sequence_stats().restarts, 1);
    CHECK_EQ(p.stats().session_resets, 1);
    for (int i = 0; i < 40; ++i) {
        feed(p, restarted);
    }
    CHECK(p.output(restarted.arrival()).state == DriverState::Active);
}

void test_stale_by_estimated_age() {
    Pipeline p;
    init(p);
    FakeEsp esp;
    for (int i = 0; i < 30; ++i) {
        feed(p, esp);
    }
    esp.latency = 3000 + 101000; // 101 ms above the observed minimum
    CHECK(feed(p, esp) == IngestResult::Stale);
    CHECK_EQ(p.stats().stale, 1);
}

void test_stop_through_pipeline() {
    Pipeline p;
    init(p);
    FakeEsp esp;
    for (int i = 0; i < 30; ++i) {
        feed(p, esp);
    }
    p.set_stop(esp.arrival(), true);
    PipelineOutput o = p.output(esp.arrival());
    CHECK(o.state == DriverState::Stopped);
    CHECK_EQ(o.angular_mdeg_per_s, 0);
    CHECK(feed(p, esp) == IngestResult::IgnoredStopped);
    CHECK_EQ(p.output(esp.arrival()).angular_mdeg_per_s, 0);
}

void test_linear_speed() {
    CHECK(linear_speed_m_per_s(360000, 50.0) > 0.15707 && linear_speed_m_per_s(360000, 50.0) < 0.15708);
    CHECK(linear_speed_m_per_s(-360000, 50.0) < -0.15707);
    Pipeline p;
    init(p, 50.0);
    FakeEsp esp;
    for (int i = 0; i < 40; ++i) {
        feed(p, esp);
    }
    const PipelineOutput o = p.output(esp.arrival());
    CHECK(o.linear_calibrated);
    CHECK(o.linear_m_per_s > 0.15339 && o.linear_m_per_s < 0.15341); // 0.97656 turn/s * pi * 0.05 m = 0.153398
}

void test_decode_errors_counted() {
    Pipeline p;
    init(p);
    const std::uint8_t junk[3] = {1, 2, 3};
    CHECK(p.ingest(junk, sizeof(junk), 10) == IngestResult::DecodeError);
    CHECK_EQ(p.stats().decode[static_cast<std::size_t>(DecodeStatus::BadSize)], 1);
}

} // namespace

int main() {
    RUN(test_warmup_speed_and_resume);
    RUN(test_resume_under_500ms_after_outage);
    RUN(test_duplicates_older_and_single_loss);
    RUN(test_invalid_rows_are_absent);
    RUN(test_session_change_resets);
    RUN(test_reboot_resume_under_500ms);
    RUN(test_stray_datagram_ignored);
    RUN(test_same_id_restart_resets);
    RUN(test_stale_by_estimated_age);
    RUN(test_stop_through_pipeline);
    RUN(test_linear_speed);
    RUN(test_decode_errors_counted);
    return test::finish("test_pipeline");
}
