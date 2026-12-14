#include <array>
#include <cstdint>

#include "test_harness.hpp"
#include "treadmill/datagram.hpp"

using namespace treadmill;

namespace {

Datagram sample_datagram() {
    Datagram d;
    d.session = 0x1122334455667788ull;
    d.row.sequence = 42;
    d.row.scheduled_us = 0x0102030405060708ull;
    d.row.start_delay_us = 55;
    d.row.duration_us = 610;
    d.row.raw_status = 0x00200ABCu; // status 0x20 (MD), angle 0x0ABC
    d.row.native_error = 0;
    d.row.admission_error = 0;
    d.row.skipped = 3;
    return d;
}

std::array<std::uint8_t, kDatagramBytes> encoded(const Datagram& d) {
    std::array<std::uint8_t, kDatagramBytes> bytes{};
    (void)encode_datagram(d, bytes.data(), bytes.size());
    return bytes;
}

void test_known_byte_layout() {
    // Hand-built little-endian frame, independent of the encoder.
    const std::uint8_t frame[kDatagramBytes] = {
        'U', 'D', '0', '1',                                     // magic
        0, 0, 0, 0,                                             // reserved
        0x88, 0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11,         // session
        0x2A, 0, 0, 0,                                          // sequence 42
        0x08, 0x07, 0x06, 0x05, 0x04, 0x03, 0x02, 0x01,         // scheduled_us
        0x37, 0, 0, 0,                                          // start_delay 55
        0x62, 0x02, 0, 0,                                       // duration 610
        0xBC, 0x0A, 0x20, 0x00,                                 // raw_status
        0xFF, 0xFF, 0xFF, 0xFF,                                 // native_error -1
        0xFE, 0xFF, 0xFF, 0xFF,                                 // admission_error -2
        0x03, 0, 0, 0,                                          // skipped 3
    };
    Datagram d;
    CHECK(decode_datagram(frame, sizeof(frame), d) == DecodeStatus::Ok);
    CHECK(d.session == 0x1122334455667788ull);
    CHECK_EQ(d.row.sequence, 42);
    CHECK(d.row.scheduled_us == 0x0102030405060708ull);
    CHECK_EQ(d.row.start_delay_us, 55);
    CHECK_EQ(d.row.duration_us, 610);
    CHECK_EQ(d.row.raw_status, 0x00200ABC);
    CHECK_EQ(d.row.native_error, -1);
    CHECK_EQ(d.row.admission_error, -2);
    CHECK_EQ(d.row.skipped, 3);
}

void test_roundtrip() {
    const Datagram in = sample_datagram();
    const auto bytes = encoded(in);
    Datagram out;
    CHECK(decode_datagram(bytes.data(), bytes.size(), out) == DecodeStatus::Ok);
    CHECK(out.session == in.session);
    CHECK(out.row.scheduled_us == in.row.scheduled_us);
    CHECK_EQ(out.row.raw_status, in.row.raw_status);
    std::array<std::uint8_t, kDatagramBytes - 1> small{};
    CHECK_EQ(encode_datagram(in, small.data(), small.size()), 0);
}

void test_rejections() {
    const auto good = encoded(sample_datagram());
    Datagram out;
    out.session = 7;

    CHECK(decode_datagram(good.data(), kDatagramBytes - 1, out) == DecodeStatus::BadSize);
    CHECK(decode_datagram(good.data(), 0, out) == DecodeStatus::BadSize);
    CHECK(decode_datagram(nullptr, kDatagramBytes, out) == DecodeStatus::BadSize);
    std::array<std::uint8_t, kDatagramBytes + 1> longer{};
    for (std::size_t i = 0; i < kDatagramBytes; ++i) {
        longer[i] = good[i];
    }
    CHECK(decode_datagram(longer.data(), longer.size(), out) == DecodeStatus::BadSize);

    auto bad = good;
    bad[3] = '2';
    CHECK(decode_datagram(bad.data(), bad.size(), out) == DecodeStatus::BadMagic);

    bad = good;
    bad[7] = 1;
    CHECK(decode_datagram(bad.data(), bad.size(), out) == DecodeStatus::BadReserved);

    Datagram d = sample_datagram();
    d.session = 0;
    bad = encoded(d);
    CHECK(decode_datagram(bad.data(), bad.size(), out) == DecodeStatus::ZeroSession);

    d = sample_datagram();
    d.row.sequence = 0;
    bad = encoded(d);
    CHECK(decode_datagram(bad.data(), bad.size(), out) == DecodeStatus::ZeroSequence);

    d = sample_datagram();
    d.row.raw_status = 0x01200ABCu; // bit 24 set
    bad = encoded(d);
    CHECK(decode_datagram(bad.data(), bad.size(), out) == DecodeStatus::BadRawStatus);

    // Output untouched on rejection.
    CHECK(out.session == 7u);
}

void test_row_quality() {
    Datagram d = sample_datagram();
    RowView v = classify_row(d.row);
    CHECK(v.quality == RowQuality::Valid);
    CHECK_EQ(v.raw_angle, 0x0ABC);
    CHECK_EQ(v.status, 0x20);
    CHECK(v.sample_end_us == d.row.scheduled_us + 55u + 610u);

    d.row.native_error = -5;
    CHECK(classify_row(d.row).quality == RowQuality::NativeError);

    d = sample_datagram();
    d.row.admission_error = -7;
    CHECK(classify_row(d.row).quality == RowQuality::AdmissionError);

    d = sample_datagram();
    d.row.raw_status = 0x00300100u; // MD + ML: magnet too weak
    CHECK(classify_row(d.row).quality == RowQuality::MagnetBad);
    d.row.raw_status = 0x00280100u; // MD + MH: magnet too strong
    CHECK(classify_row(d.row).quality == RowQuality::MagnetBad);
    d.row.raw_status = 0x00000100u; // MD clear: no magnet
    CHECK(classify_row(d.row).quality == RowQuality::MagnetBad);
    d.row.raw_status = 0x00270100u; // unrelated bits ignored
    CHECK(classify_row(d.row).quality == RowQuality::Valid);

    d = sample_datagram();
    d.row.raw_status = 0x00201000u; // angle 4096
    CHECK(classify_row(d.row).quality == RowQuality::AngleRange);

    d = sample_datagram();
    d.row.scheduled_us = ~0ull - 10u;
    CHECK(classify_row(d.row).quality == RowQuality::TimingOverflow);
}

} // namespace

int main() {
    RUN(test_known_byte_layout);
    RUN(test_roundtrip);
    RUN(test_rejections);
    RUN(test_row_quality);
    return test::finish("test_datagram");
}
