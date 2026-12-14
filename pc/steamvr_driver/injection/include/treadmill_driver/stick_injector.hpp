// Additive injection of the treadmill speed into the left stick of the real controller (D-22).
//
// Portable logic, no OpenVR dependency: the SteamVR glue (src/) feeds it the scalar components
// created by every driver, the physical values those drivers publish and the treadmill output,
// and publishes what it returns through the ORIGINAL IVRDriverInput::UpdateScalarComponent.
//
// Model:
//   * A component is a TARGET when its name is one of the configured stick axis paths
//     (e.g. "/input/joystick/y") and its property container reports the configured role
//     (left hand by default). Roles are resolved by the glue, outside every lock.
//   * published = clamp(physical + injection, -1, 1); for the stick's touch boolean (when
//     force_touch), published = physical OR (injection != 0). The physical value is always kept, so
//     removing the injection gives the player's own stick back unchanged.
//   * injection = injection_from_output(): 0 whenever a stop is requested (read first,
//     lock-free), whenever the gain is not configured, and whenever the D-21 output is 0.
//   * tick() is the injector's own cadence (republish thread): it republishes every target
//     while the injection is non-zero, then the bare physical value at every tick of a settle
//     window (kSettleTicks), so that a sum written late by another thread never stays.
//
// Threading: StickInjector itself is NOT synchronized. The glue owns one mutex around every
// call, and never holds it while calling back into SteamVR (see src/driver_runtime.cpp).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace treadmill_driver {

// Mirrors vr::ETrackedControllerRole values without including OpenVR.
enum class HandRole : std::int32_t {
    Invalid = 0,
    LeftHand = 1,
    RightHand = 2,
    OptOut = 3,
    Treadmill = 4,
};

constexpr std::size_t kMaxAxisPaths = 4;
constexpr std::size_t kAxisPathBytes = 64;
constexpr std::size_t kMaxComponents = 64;  // candidate components tracked (stick axes, touches)
constexpr std::size_t kMaxTargets = 16;      // stick axes and touch booleans written at once
// After the last injected write, the bare value is rewritten at every tick during this many
// ticks (0.5 s at 250 Hz). It closes the race where another thread writes an injected sum late,
// after a stop: such a write is corrected within one period, as long as it lands inside the
// window. Writes cost nothing to the player: the value is their own stick.
constexpr std::uint32_t kSettleTicks = 125;

struct InjectorConfig {
    bool enabled = false;
    // Angular roller speed (deg/s) that maps to a full stick deflection (1.0). 0 or less means
    // "not configured": no injection at all. No default value is claimed as real.
    double full_scale_deg_per_s = 0.0;
    // Upper bound of |injection| in stick units, in (0, 1].
    double max_injection = 1.0;
    // +1: roller speed sign as is; -1: inverted (mounting direction).
    int direction = 1;
    HandRole target_role = HandRole::LeftHand;
    // Stick Y axis paths that may carry the treadmill: every listed path present on a device
    // of the target role is injected.
    std::array<std::array<char, kAxisPathBytes>, kMaxAxisPaths> axis_paths{};
    std::size_t axis_path_count = 0;
    // Force the stick's touch boolean ("<stick>/touch", derived from each axis path) to true
    // while the injection is non-zero, ORed with the physical value. Some games ignore the
    // stick, or change the hand pose, without touch.
    // Off by default: on the Steam Frame the injected axis works in game without touch
    // (14 December 2026); the controller test UI only displays it with touch.
    bool force_touch = false;
    // Track the stick's click boolean ("<stick>/click") of the target hand, so that the sprint
    // press (SprintController) can be ORed into it. Set when sprint is enabled.
    bool track_click = false;
};

// "/input/thumbstick/y" + "click" -> "/input/thumbstick/click".
bool sibling_path_for(const char* axis_path, const char* leaf, char* out, std::size_t size) noexcept;

// "/input/thumbstick/y" -> "/input/thumbstick/touch". False if the path has no parent segment
// or the result does not fit.
bool touch_path_for(const char* axis_path, char* out, std::size_t size) noexcept;

// Adds a path to config.axis_paths. Returns false if full or too long.
bool add_axis_path(InjectorConfig& config, const char* path) noexcept;

// Injection in stick units from the D-21 angular output (millidegrees per second).
// stop_requested is checked first: a stop always yields exactly 0.
double injection_from_output(const InjectorConfig& config, bool stop_requested,
                             std::int32_t angular_mdeg_per_s) noexcept;

// clamp(physical + injection, -1, 1); NaN inputs fall back to the clamped physical, then to 0.
float combine(float physical, double injection) noexcept;

// Touch published for a target: physical OR (injection non-zero).
bool combine_touch(bool physical, double injection) noexcept;

struct RepublishCommand {
    std::uintptr_t owner = 0; // opaque tag given at creation (the creating interface object)
    std::uint64_t handle = 0;
    bool boolean = false;  // true: UpdateBooleanComponent with value != 0
    float value = 0.0f;
    float physical = 0.0f; // bare value, sent instead of value if a stop arrives meanwhile
};

struct RepublishBatch {
    std::array<RepublishCommand, kMaxTargets> commands{};
    std::size_t count = 0;
};

struct InjectorStats {
    std::uint64_t components_seen = 0;      // Create{Scalar,Boolean}Component calls observed
    std::uint64_t components_ignored = 0;   // not a candidate path: not tracked
    std::uint64_t components_dropped = 0;   // candidate lost: table full
    std::uint64_t targets_bound = 0;        // components that became targets
    std::uint64_t physical_updates = 0;     // updates of target components (physical side)
    std::uint64_t republished = 0;          // commands returned by tick()
    std::uint64_t targets_overflow = 0;     // ticks with more targets than kMaxTargets
};

class StickInjector {
public:
    void configure(const InjectorConfig& config) noexcept;
    const InjectorConfig& config() const noexcept { return config_; }

    // CreateScalarComponent (boolean false) or CreateBooleanComponent (boolean true) observed
    // (hook, after the original succeeded). owner identifies the interface object that created
    // it: republishing goes through that same object. Scalars match the axis paths, booleans
    // the derived touch paths (only when force_touch).
    void on_component_created(std::uintptr_t owner, std::uint64_t container, const char* name,
                              std::uint64_t handle, bool boolean = false) noexcept;

    // Containers of candidate axes whose role is still unknown (for the glue to resolve
    // outside the lock). Returns how many were written to out (at most capacity).
    std::size_t pending_role_containers(std::uint64_t* out, std::size_t capacity) const noexcept;
    // Every container holding a candidate axis (periodic re-check of roles: hands can swap).
    std::size_t candidate_containers(std::uint64_t* out, std::size_t capacity) const noexcept;
    // Role resolved by the glue. Invalid keeps the previous state. A component that stops being
    // a target while it may carry an injected sum gets its bare physical value back at the next
    // tick().
    void set_container_role(std::uint64_t container, HandRole role) noexcept;

    // UpdateScalarComponent observed (hook). Returns the value to forward to the original:
    // combine(physical, injection) for a target, the untouched value otherwise.
    float on_physical_update(std::uint64_t handle, float value, double injection) noexcept;
    // UpdateBooleanComponent observed (hook): combine_touch(physical, injection) for a touch
    // target, the untouched value otherwise.
    // click_press: sprint press to OR into a click target (false when no sprint).
    bool on_physical_update_bool(std::uint64_t handle, bool value, double injection,
                                 bool click_press = false) noexcept;

    // Own cadence. Fills batch with the targets to republish through the original function.
    void tick(double injection, RepublishBatch& batch, bool click_press = false) noexcept;

    // Driver shutdown: commands that put the bare physical value back on every target that
    // may still carry an injected sum.
    void neutral(RepublishBatch& batch) noexcept;

    bool is_target(std::uint64_t handle) const noexcept;
    std::size_t target_count() const noexcept;
    const InjectorStats& stats() const noexcept { return stats_; }

private:
    struct Component {
        std::uintptr_t owner = 0;
        std::uint64_t handle = 0;
        std::uint64_t container = 0;
        HandRole role = HandRole::Invalid;
        bool used = false;
        bool boolean = false;     // touch or click component (physical/last_sent hold 0 or 1)
        bool click = false;       // boolean: click (sprint) rather than touch
        bool candidate = false;   // name matches an axis path (or a touch path)
        bool role_known = false;
        bool has_physical = false;
        bool has_sent = false;
        std::uint32_t settle_ticks = 0; // bare-value rewrites left after an injected write
        float physical = 0.0f;
        float last_sent = 0.0f;
    };

    bool target(const Component& c) const noexcept;
    Component* find(std::uint64_t handle) noexcept;
    const Component* find(std::uint64_t handle) const noexcept;
    bool name_matches(const char* name, bool boolean, bool& click) const noexcept;
    float output(const Component& c, double injection, bool click_press) const noexcept;
    float bare(const Component& c) const noexcept;

    InjectorConfig config_{};
    std::array<std::array<char, kAxisPathBytes>, kMaxAxisPaths> touch_paths_{};
    std::size_t touch_path_count = 0;
    std::array<std::array<char, kAxisPathBytes>, kMaxAxisPaths> click_paths_{};
    std::size_t click_path_count = 0;
    std::array<Component, kMaxComponents> components_{};
    InjectorStats stats_{};
};

} // namespace treadmill_driver
