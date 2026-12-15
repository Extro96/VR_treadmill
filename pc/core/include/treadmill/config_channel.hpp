// TC01 configuration channel (SWR049, SWR050, D-24/D-25): codec, bounds and apply policy.
//
// TCP port 8083, opened by the driver towards the ESP32 (station only, one client).
// Wire format (little-endian, fixed size, decoded field by field, never by struct copy):
//   header (16 bytes): magic "TC01" | type u16 | payload length u16 | session u64 (UDP session, nonzero)
//   PROF payload (32 bytes, ESP32 -> PC):
//     schema u16 | reserved u16 (0) | generation u32 (nonzero)
//     | stick_full_scale_mdeg_per_s u32 | max_injection_permille u16
//     | sprint_enabled u8 (0/1) | sprint_mode u8 (0 pulse, 1 hold) | sprint_threshold_mdeg_per_s u32
//     | sprint_hysteresis_mdeg_per_s u32 | sprint_pulse_ms u16 | reserved u16 (0)
//     | crc32 u32 (IEEE, over the 28 preceding payload bytes)
//   PACK payload (8 bytes, PC -> ESP32): generation u32 | verdict u8 | reserved u8[3] (0)
// No periodic message: the ESP32 closes the socket when the US01 subscription expires.
#pragma once

#include <cstddef>
#include <cstdint>

namespace treadmill::config {

constexpr std::uint16_t kConfigTcpPort = 8083;
constexpr std::uint8_t kMagic[4] = {'T', 'C', '0', '1'};
constexpr std::size_t kHeaderBytes = 16;
constexpr std::size_t kProfPayloadBytes = 32;
constexpr std::size_t kPackPayloadBytes = 8;
constexpr std::size_t kProfBytes = kHeaderBytes + kProfPayloadBytes;
constexpr std::size_t kPackBytes = kHeaderBytes + kPackPayloadBytes;
constexpr std::size_t kMaxMessageBytes = 128; // static buffers on both sides

constexpr std::uint16_t kTypeProf = 1;
constexpr std::uint16_t kTypePack = 2;
constexpr std::uint16_t kSchemaVersion = 1;

// Proposed bounds (D-24 detail to validate). The driver enforces its own limits.
constexpr std::uint32_t kStickFullScaleMin = 10'000;    // 10 deg/s
constexpr std::uint32_t kStickFullScaleMax = 2'000'000; // 2000 deg/s
constexpr std::uint16_t kMaxInjectionMax = 1000;        // 1.0
constexpr std::uint8_t kSprintModeMax = 1;              // 0 pulse (one click), 1 hold
constexpr std::uint16_t kSprintPulseMaxMs = 2000;

enum class Verdict : std::uint8_t {
    Applied = 1,          // APPLIQUE
    DeferredInMotion = 2, // DIFFERE_EN_MOUVEMENT
    RejectedBounds = 3,   // REFUSE_BORNES
    UnknownSchema = 4,    // SCHEMA_INCONNU
};

enum class DecodeStatus : std::uint8_t {
    Ok = 0,
    Incomplete, // fewer bytes than the header announces: wait for more
    BadMagic,
    BadType,
    BadLength,
    ZeroSession,
    BadReserved,
    ZeroGeneration,
    BadCrc,
    BadVerdict,
};

struct Header {
    std::uint16_t type = 0;
    std::uint16_t length = 0;
    std::uint64_t session = 0;
};

struct GameProfile {
    std::uint16_t schema = kSchemaVersion;
    std::uint32_t generation = 0;
    std::uint32_t stick_full_scale_mdeg_per_s = 0;
    std::uint16_t max_injection_permille = 0;
    bool sprint_enabled = false;
    std::uint8_t sprint_mode = 0;
    std::uint32_t sprint_threshold_mdeg_per_s = 0;
    std::uint32_t sprint_hysteresis_mdeg_per_s = 0;
    std::uint16_t sprint_pulse_ms = 0;
};

struct Ack {
    std::uint32_t generation = 0;
    Verdict verdict = Verdict::Applied;
};

std::uint32_t crc32(const std::uint8_t* data, std::size_t size) noexcept;

// Decodes the header of a buffered stream. Incomplete when size < kHeaderBytes.
DecodeStatus decode_header(const std::uint8_t* data, std::size_t size, Header& out) noexcept;

// Decodes one PROF message (header + payload). `out` is written only on Ok.
// An unknown schema decodes Ok so the driver can answer SCHEMA_INCONNU.
DecodeStatus decode_prof(const std::uint8_t* data, std::size_t size, std::uint64_t& session,
                         GameProfile& out) noexcept;
DecodeStatus decode_pack(const std::uint8_t* data, std::size_t size, std::uint64_t& session,
                         Ack& out) noexcept;

// Encoders return bytes written or 0 when capacity is too small. No validation.
std::size_t encode_prof(std::uint64_t session, const GameProfile& p, std::uint8_t* out,
                        std::size_t capacity) noexcept;
std::size_t encode_pack(std::uint64_t session, const Ack& a, std::uint8_t* out,
                        std::size_t capacity) noexcept;

// True when every value lies in the driver's bounds. The sprint threshold may exceed the stick
// full scale (sprint is decided on the measured speed, not on the saturated stick, D-27).
bool within_bounds(const GameProfile& p) noexcept;

// Apply policy (SWR050): a valid profile is applied only while stopped, otherwise deferred
// to the next stop. Out-of-bounds or unknown-schema profiles are refused and the last valid
// profile is kept. Until a valid profile arrives for the current session, the caller keeps
// steamvr.vrsettings values. This class never enables injection: it only carries values.
class ProfileApplier {
public:
    // Starts a new UDP session: forgets the received profile and any pending one.
    void reset(std::uint64_t session) noexcept;

    // Handles a received PROF. Returns the PACK to send.
    Ack on_profile(std::uint64_t session, const GameProfile& p, bool in_motion) noexcept;

    // Called on every pipeline step. Returns true and fills `ack` when a deferred profile
    // has just been applied (second PACK).
    bool on_motion_state(bool in_motion, Ack& ack) noexcept;

    bool has_active() const noexcept { return has_active_; }
    const GameProfile& active() const noexcept { return active_; }
    bool has_pending() const noexcept { return has_pending_; }

private:
    std::uint64_t session_ = 0;
    bool has_active_ = false;
    bool has_pending_ = false;
    GameProfile active_{};
    GameProfile pending_{};
};

} // namespace treadmill::config
