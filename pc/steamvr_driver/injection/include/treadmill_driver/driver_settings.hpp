// Driver settings: read from the SteamVR settings section "driver_00treadmill" by the glue,
// through the SettingsSource interface so that parsing and validation are testable offline.
//
// Nothing is invented: without an ESP32 address the receiver stays closed, and without a
// full-scale speed the injection stays at zero. Each such case yields a diagnostic for the log.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "treadmill_driver/sprint.hpp"
#include "treadmill_driver/stick_injector.hpp"

namespace treadmill_driver {

constexpr const char* kSettingsSection = "driver_00treadmill";
constexpr std::size_t kHostBytes = 64;
constexpr std::size_t kMaxDiagnostics = 12;

// Setting keys (also documented in package/00treadmill/resources/settings/default.vrsettings).
namespace keys {
constexpr const char* kEsp32Host = "esp32_host";                 // IPv4 literal, "" = disabled
constexpr const char* kLocalPort = "local_udp_port";             // 0 = ephemeral
constexpr const char* kRollerDiameterMm = "roller_diameter_mm";  // 0 = not calibrated (logs only)
constexpr const char* kInjectionEnabled = "injection_enabled";
constexpr const char* kFullScaleDegPerS = "stick_full_scale_deg_per_s"; // 0 = not configured
constexpr const char* kMaxInjection = "max_injection";
constexpr const char* kDirection = "direction";                  // 1 or -1
constexpr const char* kTargetHand = "target_hand";               // "left" or "right"
constexpr const char* kAxisPaths = "stick_axis_paths";           // comma separated
constexpr const char* kRepublishHz = "republish_hz";
constexpr const char* kForceTouch = "force_thumbstick_touch";    // touch = true while injecting
constexpr const char* kSprintEnabled = "sprint_enabled";
constexpr const char* kSprintThreshold = "sprint_threshold_deg_per_s";   // 0 = disabled
constexpr const char* kSprintHysteresis = "sprint_hysteresis_deg_per_s"; // 0 = 10 % of threshold
constexpr const char* kSprintMode = "sprint_mode";                       // "pulse" or "hold"
constexpr const char* kSprintPulseMs = "sprint_pulse_ms";
constexpr const char* kDebugDevice = "debug_treadmill_device";
constexpr const char* kLogComponents = "log_scalar_components";
} // namespace keys

constexpr const char* kDefaultAxisPaths = "/input/joystick/y,/input/thumbstick/y";
constexpr std::uint32_t kDefaultRepublishHz = 250;
constexpr std::uint32_t kMinRepublishHz = 50;
constexpr std::uint32_t kMaxRepublishHz = 1000;

class SettingsSource {
public:
    // Each getter returns false when the key is absent or of another type; out is then untouched.
    virtual bool get_string(const char* key, char* out, std::size_t size) = 0;
    virtual bool get_double(const char* key, double& out) = 0;
    virtual bool get_int(const char* key, std::int32_t& out) = 0;
    virtual bool get_bool(const char* key, bool& out) = 0;

protected:
    ~SettingsSource() = default;
};

struct DriverSettings {
    std::array<char, kHostBytes> esp32_host{};
    std::uint32_t host_ipv4 = 0; // network byte order; valid when receiver_enabled
    bool receiver_enabled = false;
    std::uint16_t local_port = 0;
    double roller_diameter_mm = 0.0;
    InjectorConfig injector{};
    SprintConfig sprint{};
    std::uint32_t republish_hz = kDefaultRepublishHz;
    bool debug_device = false;
    bool log_components = true;
};

struct SettingsDiagnostics {
    std::array<const char*, kMaxDiagnostics> messages{}; // static strings, French
    std::size_t count = 0;
    void add(const char* message) noexcept;
};

// Parses and validates. Never fails: an invalid value is replaced by the safe choice
// (disabled receiver, zero injection, default cadence) and reported.
DriverSettings load_settings(SettingsSource& source, SettingsDiagnostics& diagnostics) noexcept;

// Splits "a,b,c" into config.axis_paths (spaces around entries ignored). Returns false if an
// entry was rejected (too long, too many); the valid entries are kept.
bool parse_axis_paths(const char* list, InjectorConfig& config) noexcept;

const char* to_string(HandRole role) noexcept;

} // namespace treadmill_driver
