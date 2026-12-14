// UD01 live-capture datagram: strict decoder, test encoder and row classification.
//
// Wire format (little-endian, decoded field by field, never by struct copy):
//   header (16 bytes): magic "UD01" | reserved u32 (must be 0) | session u64 (nonzero)
//   CAP1 row (36 bytes): sequence u32 (nonzero) | scheduled_us u64 (ESP32 clock)
//                        | start_delay_us u32 | duration_us u32
//                        | raw_status u32 (angle bits 0-15, AS5600 STATUS bits 16-23, bits 24-31 zero)
//                        | native_error i32 (0 = valid read) | admission_error i32 | skipped u32
#pragma once

#include <cstddef>
#include <cstdint>

namespace treadmill {

constexpr std::size_t kHeaderBytes = 16;
constexpr std::size_t kRowBytes = 36;
constexpr std::size_t kDatagramBytes = kHeaderBytes + kRowBytes;

constexpr std::uint16_t kDeviceUdpPort = 8082;
constexpr std::size_t kSubscriptionBytes = 4;
constexpr std::uint8_t kSubscription[kSubscriptionBytes] = {'U', 'S', '0', '1'};
constexpr std::uint8_t kMagic[4] = {'U', 'D', '0', '1'};

constexpr std::uint16_t kCountsPerTurn = 4096;
constexpr std::uint8_t kMagnetMask = 0x38; // AS5600 MD | ML | MH
constexpr std::uint8_t kMagnetOk = 0x20;   // MD set, ML and MH clear

enum class DecodeStatus : std::uint8_t {
    Ok = 0,
    BadSize,
    BadMagic,
    BadReserved,
    ZeroSession,
    ZeroSequence,
    BadRawStatus,
};
constexpr std::size_t kDecodeStatusCount = 7;

struct CaptureRow {
    std::uint32_t sequence = 0;
    std::uint64_t scheduled_us = 0;
    std::uint32_t start_delay_us = 0;
    std::uint32_t duration_us = 0;
    std::uint32_t raw_status = 0;
    std::int32_t native_error = 0;
    std::int32_t admission_error = 0;
    std::uint32_t skipped = 0;
};

struct Datagram {
    std::uint64_t session = 0;
    CaptureRow row;
};

// Decodes exactly kDatagramBytes bytes. `out` is written only when Ok is returned.
DecodeStatus decode_datagram(const std::uint8_t* data, std::size_t size, Datagram& out) noexcept;

// Serializes a datagram (used by tests and the simulator). Returns bytes written, or 0
// when the capacity is too small. No validation: tests use it to build bad frames too.
std::size_t encode_datagram(const Datagram& in, std::uint8_t* out, std::size_t capacity) noexcept;

const char* to_string(DecodeStatus status) noexcept;

enum class RowQuality : std::uint8_t {
    Valid = 0,
    NativeError,    // I2C read failed on the ESP32: angle and status are meaningless
    AdmissionError, // ESP32 estimator admission rejected the reading
    MagnetBad,      // AS5600 MD/ML/MH diagnostic not healthy
    AngleRange,     // raw angle outside the 12-bit sensor range
    TimingOverflow, // scheduled + delay + duration does not fit in 64 bits
};
constexpr std::size_t kRowQualityCount = 6;

struct RowView {
    RowQuality quality = RowQuality::NativeError;
    std::uint16_t raw_angle = 0;
    std::uint8_t status = 0;
    std::uint64_t sample_end_us = 0; // ESP32 clock: read completion = scheduled + delay + duration
};

// Classifies a decoded row. Any quality other than Valid means "measurement absent" (D-21).
RowView classify_row(const CaptureRow& row) noexcept;

const char* to_string(RowQuality quality) noexcept;

} // namespace treadmill
