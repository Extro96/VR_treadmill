// Interposition on vr::IVRDriverInput inside vrserver (D-22) and the injector's own cadence.
//
// install() patches the Create/Update Boolean and Scalar component slots (0 to 3) of every
// distinct IVRDriverInput vtable it is given (one per interface version returned by the
// runtime). From then on:
//   * Create{Boolean,Scalar}Component of ANY driver is forwarded, then recorded;
//   * UpdateScalarComponent of ANY driver is forwarded; for a target stick axis the value is
//     replaced by clamp(physical + injection, -1, 1), injection being computed at that instant;
//   * UpdateBooleanComponent likewise; for a target stick touch the value is replaced by
//     physical OR (injection != 0) when force_touch is set, and for a target stick click by
//     physical OR sprint press when the sprint is enabled.
// tick() is called by the driver's republish thread at its own cadence (republish_hz).
//
// Reentrance: a runtime adapter of an older interface version may forward to another patched
// vtable on the same thread; a thread-local depth counter makes nested calls pass through
// untouched, so the injection is added once.
//
// Locks: one mutex guards the StickInjector. It is never held while calling SteamVR (the
// original functions, the property reader, the logger), so a SteamVR-internal lock can never
// be acquired in the opposite order. Consequence, bounded and documented: a republish racing a
// physical update from the controller's own thread can reorder the two writes; the next tick
// (one period later) writes the up-to-date sum again. A stop is re-read right before every
// forward; a sum that still lands late is overwritten at every tick of the settle window.
// Vtable slot writes are atomic stores, while SteamVR's virtual calls load them non-atomically:
// a formal data race (reported by TSan), benign on x86-64 where aligned pointer loads and
// stores are single instructions; inherent to any vtable interposition.
#pragma once

#include <cstddef>
#include <cstdint>

#include "openvr_driver_include.hpp"
#include "treadmill_driver/stick_injector.hpp"

namespace treadmill_driver {

// Injection (stick units) to apply right now. Must be cheap, non-blocking beyond a bounded
// mutex, callable from any thread, and return 0 whenever a stop is requested.
using InjectionSource = double (*)(void* context) noexcept;
// Sprint press to OR into the target stick's click. Cheap, any thread, false on stop.
using ClickSource = bool (*)(void* context) noexcept;
// Lock-free stop flag (Pipeline::stop_requested), read again right before forwarding.
using StopFlag = bool (*)(void* context) noexcept;
// Role of a property container (Prop_ControllerRoleHint_Int32). Called outside every lock.
using RoleResolver = HandRole (*)(void* context, vr::PropertyContainerHandle_t container) noexcept;
// Diagnostic line (component creation, role binding). Called outside every lock.
using LogSink = void (*)(void* context, const char* line) noexcept;

struct InputHookCallbacks {
    InjectionSource injection = nullptr;
    void* injection_context = nullptr;
    StopFlag stop = nullptr;
    void* stop_context = nullptr;
    ClickSource click = nullptr;
    void* click_context = nullptr;
    RoleResolver role = nullptr;
    void* role_context = nullptr;
    LogSink log = nullptr;
    void* log_context = nullptr;
    bool log_components = true;
};

struct InputHookStats {
    InjectorStats injector{};
    std::uint32_t vtables_patched = 0;
    std::uint64_t republish_errors = 0; // original UpdateScalarComponent returned an error
};

// Slots of IVRDriverInput, identical in versions _001 to _005 of the interface.
constexpr std::size_t kCreateBooleanSlot = 0;
constexpr std::size_t kUpdateBooleanSlot = 1;
constexpr std::size_t kCreateScalarSlot = 2;
constexpr std::size_t kUpdateScalarSlot = 3;
constexpr std::size_t kHookedSlotCount = 4; // slots 0..3 are all patched, or none

// Configures the injector and stores the callbacks. Call before install(). Refused (false)
// while vtables are patched, including after an uninstall that could not drain the hooks.
bool input_hook_configure(const InjectorConfig& config, const InputHookCallbacks& callbacks) noexcept;

// Patches the vtables of the given interface objects (null entries and duplicates skipped).
// Returns the number of vtables patched by this call.
std::uint32_t input_hook_install(vr::IVRDriverInput* const* interfaces, std::size_t count) noexcept;

// Republish cadence: resolves pending roles, then republishes through the original functions.
void input_hook_tick() noexcept;

// Shutdown: vtables restored, then waits (bounded by timeout_us) for hook calls already in
// flight, and only then puts the bare physical value back on every target, so that no hook call
// can overwrite it afterwards. Returns false if a slot could not be restored or calls were still
// in flight. Residual window, not closable without a loader lock: a thread that loaded the
// patched slot but has not yet entered the hook body is not counted.
bool input_hook_uninstall(std::uint32_t timeout_us) noexcept;

InputHookStats input_hook_stats() noexcept;

} // namespace treadmill_driver
