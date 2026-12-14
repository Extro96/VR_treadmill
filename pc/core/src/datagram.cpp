#include "treadmill/datagram.hpp"

#include <limits>

namespace treadmill {
namespace {

constexpr std::size_t kMagicOffset = 0;
constexpr std::size_t kReservedOffset = 4;
constexpr std::size_t kSessionOffset = 8;

constexpr std::size_t kSequenceOffset = kHeaderBytes + 0;
constexpr std::size_t kScheduledOffset = kHeaderBytes + 4;
constexpr std::size_t kDelayOffset = kHeaderBytes + 12;
constexpr std::size_t kDurationOffset = kHeaderBytes + 16;
constexpr std::size_t kRawStatusOffset = kHeaderBytes + 20;
constexpr std::size_t kNativeOffset = kHeaderBytes + 24;
constexpr std::size_t kAdmissionOffset = kHeaderBytes + 28;
constexpr std::size_t kSkippedOffset = kHeaderBytes + 32;

constexpr std::uint32_t kRawStatusReservedMask = 0xFF000000u;
constexpr std::uint32_t kAngleMask = 0x0000FFFFu;
constexpr unsigned kStatusShift = 16;
constexpr std::uint32_t kStatusMask = 0xFFu;

std::uint32_t read_u32(const std::uint8_t* p) noexcept {
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}

std::uint64_t read_u64(const std::uint8_t* p) noexcept {
    return static_cast<std::uint64_t>(read_u32(p)) | (static_cast<std::uint64_t>(read_u32(p + 4)) << 32);
}

// Two's complement reinterpretation without implementation-defined narrowing.
std::int32_t to_i32(std::uint32_t v) noexcept {
    if (v <= static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max())) {
        return static_cast<std::int32_t>(v);
    }
    return static_cast<std::int32_t>(static_cast<std::int64_t>(v) - (static_cast<std::int64_t>(1) << 32));
}

std::uint32_t from_i32(std::int32_t v) noexcept {
    return static_cast<std::uint32_t>(v); // well-defined modulo 2^32 conversion
}

void write_u32(std::uint8_t* p, std::uint32_t v) noexcept {
    p[0] = static_cast<std::uint8_t>(v & 0xFFu);
    p[1] = static_cast<std::uint8_t>((v >> 8) & 0xFFu);
    p[2] = static_cast<std::uint8_t>((v >> 16) & 0xFFu);
    p[3] = static_cast<std::uint8_t>((v >> 24) & 0xFFu);
}

void write_u64(std::uint8_t* p, std::uint64_t v) noexcept {
    write_u32(p, static_cast<std::uint32_t>(v & 0xFFFFFFFFu));
    write_u32(p + 4, static_cast<std::uint32_t>(v >> 32));
}

} // namespace

DecodeStatus decode_datagram(const std::uint8_t* data, std::size_t size, Datagram& out) noexcept {
    if (data == nullptr || size != kDatagramBytes) {
        return DecodeStatus::BadSize;
    }
    for (std::size_t i = 0; i < sizeof(kMagic); ++i) {
        if (data[kMagicOffset + i] != kMagic[i]) {
            return DecodeStatus::BadMagic;
        }
    }
    if (read_u32(data + kReservedOffset) != 0u) {
        return DecodeStatus::BadReserved;
    }
    const std::uint64_t session = read_u64(data + kSessionOffset);
    if (session == 0u) {
        return DecodeStatus::ZeroSession;
    }
    CaptureRow row;
    row.sequence = read_u32(data + kSequenceOffset);
    row.scheduled_us = read_u64(data + kScheduledOffset);
    row.start_delay_us = read_u32(data + kDelayOffset);
    row.duration_us = read_u32(data + kDurationOffset);
    row.raw_status = read_u32(data + kRawStatusOffset);
    row.native_error = to_i32(read_u32(data + kNativeOffset));
    row.admission_error = to_i32(read_u32(data + kAdmissionOffset));
    row.skipped = read_u32(data + kSkippedOffset);
    if (row.sequence == 0u) {
        return DecodeStatus::ZeroSequence;
    }
    if ((row.raw_status & kRawStatusReservedMask) != 0u) {
        return DecodeStatus::BadRawStatus;
    }
    out.session = session;
    out.row = row;
    return DecodeStatus::Ok;
}

std::size_t encode_datagram(const Datagram& in, std::uint8_t* out, std::size_t capacity) noexcept {
    if (out == nullptr || capacity < kDatagramBytes) {
        return 0;
    }
    for (std::size_t i = 0; i < sizeof(kMagic); ++i) {
        out[kMagicOffset + i] = kMagic[i];
    }
    write_u32(out + kReservedOffset, 0u);
    write_u64(out + kSessionOffset, in.session);
    write_u32(out + kSequenceOffset, in.row.sequence);
    write_u64(out + kScheduledOffset, in.row.scheduled_us);
    write_u32(out + kDelayOffset, in.row.start_delay_us);
    write_u32(out + kDurationOffset, in.row.duration_us);
    write_u32(out + kRawStatusOffset, in.row.raw_status);
    write_u32(out + kNativeOffset, from_i32(in.row.native_error));
    write_u32(out + kAdmissionOffset, from_i32(in.row.admission_error));
    write_u32(out + kSkippedOffset, in.row.skipped);
    return kDatagramBytes;
}

const char* to_string(DecodeStatus status) noexcept {
    switch (status) {
    case DecodeStatus::Ok:
        return "ok";
    case DecodeStatus::BadSize:
        return "bad_size";
    case DecodeStatus::BadMagic:
        return "bad_magic";
    case DecodeStatus::BadReserved:
        return "bad_reserved";
    case DecodeStatus::ZeroSession:
        return "zero_session";
    case DecodeStatus::ZeroSequence:
        return "zero_sequence";
    case DecodeStatus::BadRawStatus:
        return "bad_raw_status";
    }
    return "unknown";
}

RowView classify_row(const CaptureRow& row) noexcept {
    RowView view;
    view.raw_angle = static_cast<std::uint16_t>(row.raw_status & kAngleMask);
    view.status = static_cast<std::uint8_t>((row.raw_status >> kStatusShift) & kStatusMask);

    const std::uint64_t extra = static_cast<std::uint64_t>(row.start_delay_us) + row.duration_us;
    const bool timing_ok = row.scheduled_us <= std::numeric_limits<std::uint64_t>::max() - extra;
    view.sample_end_us = timing_ok ? row.scheduled_us + extra : 0u;

    if (row.native_error != 0) {
        view.quality = RowQuality::NativeError;
    } else if (row.admission_error != 0) {
        view.quality = RowQuality::AdmissionError;
    } else if ((view.status & kMagnetMask) != kMagnetOk) {
        view.quality = RowQuality::MagnetBad;
    } else if (view.raw_angle >= kCountsPerTurn) {
        view.quality = RowQuality::AngleRange;
    } else if (!timing_ok) {
        view.quality = RowQuality::TimingOverflow;
    } else {
        view.quality = RowQuality::Valid;
    }
    return view;
}

const char* to_string(RowQuality quality) noexcept {
    switch (quality) {
    case RowQuality::Valid:
        return "valid";
    case RowQuality::NativeError:
        return "native_error";
    case RowQuality::AdmissionError:
        return "admission_error";
    case RowQuality::MagnetBad:
        return "magnet_bad";
    case RowQuality::AngleRange:
        return "angle_range";
    case RowQuality::TimingOverflow:
        return "timing_overflow";
    }
    return "unknown";
}

} // namespace treadmill
