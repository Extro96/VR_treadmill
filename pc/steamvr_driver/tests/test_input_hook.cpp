// Hook layer end to end, without SteamVR: a fake IVRDriverInput stands for vrserver, the test
// plays the controller driver through ordinary virtual calls, and the injection comes from a
// real D-21 OutputStateMachine driven by a fake clock, so that stop priority is checked on the
// whole path (stop flag -> injection source -> hook -> value received by "SteamVR").
#include <atomic>
#include <cstdint>

#include "input_hook.hpp"
#include "test_harness.hpp"
#include "treadmill/output_state.hpp"
#include "treadmill_driver/stick_injector.hpp"

using namespace treadmill_driver;

namespace {

// Records what the runtime would receive.
class FakeDriverInput : public vr::IVRDriverInput {
public:
    vr::VRInputComponentHandle_t next_handle = 100;
    vr::VRInputComponentHandle_t last_component = 0;
    float last_value = -9.0f;
    int updates = 0;
    void* last_self = nullptr;

    vr::EVRInputError CreateBooleanComponent(vr::PropertyContainerHandle_t, const char*,
                                             vr::VRInputComponentHandle_t* h) override {
        *h = next_handle++;
        return vr::VRInputError_None;
    }
    vr::EVRInputError UpdateBooleanComponent(vr::VRInputComponentHandle_t c, bool v, double) override {
        last_bool_component = c;
        last_bool = v ? 1 : 0;
        ++bool_updates;
        return vr::VRInputError_None;
    }
    vr::VRInputComponentHandle_t last_bool_component = 0;
    int last_bool = -1;
    int bool_updates = 0;
    vr::EVRInputError CreateScalarComponent(vr::PropertyContainerHandle_t, const char*, vr::VRInputComponentHandle_t* h,
                                            vr::EVRScalarType, vr::EVRScalarUnits) override {
        *h = next_handle++;
        return vr::VRInputError_None;
    }
    vr::EVRInputError UpdateScalarComponent(vr::VRInputComponentHandle_t c, float v, double) override {
        last_component = c;
        last_value = v;
        last_self = this;
        ++updates;
        return vr::VRInputError_None;
    }
    vr::EVRInputError CreateHapticComponent(vr::PropertyContainerHandle_t, const char*,
                                            vr::VRInputComponentHandle_t* h) override {
        *h = next_handle++;
        return vr::VRInputError_None;
    }
    vr::EVRInputError CreateSkeletonComponent(vr::PropertyContainerHandle_t, const char*, const char*, const char*,
                                              vr::EVRSkeletalTrackingLevel, const vr::VRBoneTransform_t*, uint32_t,
                                              vr::VRInputComponentHandle_t* h) override {
        *h = next_handle++;
        return vr::VRInputError_None;
    }
    vr::EVRInputError UpdateSkeletonComponent(vr::VRInputComponentHandle_t, vr::EVRSkeletalMotionRange,
                                              const vr::VRBoneTransform_t*, uint32_t) override {
        return vr::VRInputError_None;
    }
    vr::EVRInputError CreatePoseComponent(vr::PropertyContainerHandle_t, const char*,
                                          vr::VRInputComponentHandle_t* h) override {
        *h = next_handle++;
        return vr::VRInputError_None;
    }
    vr::EVRInputError UpdatePoseComponent(vr::VRInputComponentHandle_t, const vr::HmdMatrix34_t*, double) override {
        return vr::VRInputError_None;
    }
    vr::EVRInputError CreateEyeTrackingComponent(vr::PropertyContainerHandle_t, const char*,
                                                 vr::VRInputComponentHandle_t* h) override {
        *h = next_handle++;
        return vr::VRInputError_None;
    }
    vr::EVRInputError UpdateEyeTrackingComponent(vr::VRInputComponentHandle_t, const vr::VREyeTrackingData_t*,
                                                 double) override {
        return vr::VRInputError_None;
    }
};

// A second runtime class (another interface version): distinct vtable.
class FakeDriverInputV2 final : public FakeDriverInput {
public:
    vr::EVRInputError UpdateScalarComponent(vr::VRInputComponentHandle_t c, float v, double t) override {
        ++v2_updates;
        return FakeDriverInput::UpdateScalarComponent(c, v, t);
    }
    int v2_updates = 0;
};

// An older-version adapter that forwards to the 005 object through its (patched) vtable.
class ForwardingAdapter final : public FakeDriverInput {
public:
    vr::IVRDriverInput* target = nullptr;
    vr::EVRInputError CreateScalarComponent(vr::PropertyContainerHandle_t c, const char* n,
                                            vr::VRInputComponentHandle_t* h, vr::EVRScalarType t,
                                            vr::EVRScalarUnits u) override {
        return target->CreateScalarComponent(c, n, h, t, u);
    }
    vr::EVRInputError UpdateScalarComponent(vr::VRInputComponentHandle_t c, float v, double t) override {
        return target->UpdateScalarComponent(c, v, t);
    }
};

constexpr vr::PropertyContainerHandle_t kLeft = 7;
constexpr vr::PropertyContainerHandle_t kRight = 8;
constexpr std::uint64_t kMs = 1000;

// D-21 state machine + fake clock as the injection source.
treadmill::OutputStateMachine g_machine;
std::uint64_t g_now = 1000000;
InjectorConfig g_config{};

double injection_source(void*) noexcept {
    if (g_machine.stop_requested()) {
        return 0.0;
    }
    const treadmill::DriverOutput o = g_machine.evaluate(g_now);
    return injection_from_output(g_config, g_machine.stop_requested(), o.speed_mdeg_per_s);
}

bool stop_flag(void*) noexcept {
    return g_machine.stop_requested();
}

// Simulates a thread preempted after computing a non-zero injection: ignores the stop flag.
double stale_injection_source(void*) noexcept {
    return 0.5;
}

HandRole role_of(void*, vr::PropertyContainerHandle_t container) noexcept {
    if (container == kLeft) {
        return HandRole::LeftHand;
    }
    if (container == kRight) {
        return HandRole::RightHand;
    }
    return HandRole::Invalid;
}

int g_log_lines = 0;
void count_log(void*, const char*) noexcept {
    ++g_log_lines;
}

// Fresh measurements at 100 deg/s every 10 ms until the D-21 ramp has completed.
void drive_active() {
    for (int i = 0; i < 16; ++i) {
        (void)g_machine.on_measurement(g_now, 100000, 0);
        g_now += 10 * kMs;
    }
    (void)g_machine.on_measurement(g_now, 100000, 0);
}

FakeDriverInput g_runtime;      // "IVRDriverInput_005"
FakeDriverInputV2 g_runtime_v2; // "IVRDriverInput_003"

void test_end_to_end() {
    g_config = InjectorConfig{};
    g_config.enabled = true;
    g_config.full_scale_deg_per_s = 200.0; // test value only
    (void)add_axis_path(g_config, "/input/joystick/y");
    InputHookCallbacks callbacks{};
    callbacks.injection = &injection_source;
    callbacks.stop = &stop_flag;
    callbacks.role = &role_of;
    callbacks.log = &count_log;
    CHECK(input_hook_configure(g_config, callbacks));

    vr::IVRDriverInput* interfaces[3] = {&g_runtime, nullptr, &g_runtime_v2};
    CHECK_EQ(input_hook_install(interfaces, 3), 2);
    CHECK_EQ(input_hook_install(interfaces, 3), 0); // already patched
    CHECK(!input_hook_configure(g_config, callbacks)); // never while hooks are installed

    // The controller driver (version 005) creates its components through a virtual call.
    vr::IVRDriverInput* controller = &g_runtime;
    vr::VRInputComponentHandle_t left_x = 0, left_y = 0, right_y = 0;
    CHECK(controller->CreateScalarComponent(kLeft, "/input/joystick/x", &left_x, vr::VRScalarType_Absolute,
                                            vr::VRScalarUnits_NormalizedTwoSided) == vr::VRInputError_None);
    CHECK(controller->CreateScalarComponent(kLeft, "/input/joystick/y", &left_y, vr::VRScalarType_Absolute,
                                            vr::VRScalarUnits_NormalizedTwoSided) == vr::VRInputError_None);
    // Another driver on the other interface version.
    vr::IVRDriverInput* other = &g_runtime_v2;
    CHECK(other->CreateScalarComponent(kRight, "/input/joystick/y", &right_y, vr::VRScalarType_Absolute,
                                       vr::VRScalarUnits_NormalizedTwoSided) == vr::VRInputError_None);
    CHECK(g_log_lines >= 3);

    // Roles not resolved yet: nothing is injected even when moving.
    drive_active();
    controller->UpdateScalarComponent(left_y, 0.1f, 0.0);
    CHECK(g_runtime.last_value == 0.1f);

    input_hook_tick(); // resolves roles, then republishes at our cadence
    CHECK_EQ(input_hook_stats().injector.targets_bound, 1);
    CHECK(g_runtime.last_component == left_y);
    CHECK(g_runtime.last_value == 0.6f); // 0.1 physical + 100/200

    // Physical updates now carry the sum; x and the right hand are untouched.
    controller->UpdateScalarComponent(left_y, -0.2f, 0.0);
    CHECK(g_runtime.last_value == 0.3f);
    controller->UpdateScalarComponent(left_x, 0.4f, 0.0);
    CHECK(g_runtime.last_value == 0.4f);
    other->UpdateScalarComponent(right_y, 0.4f, 0.0);
    CHECK(g_runtime_v2.last_value == 0.4f);
    CHECK_EQ(g_runtime_v2.v2_updates, 1);

    // Saturation.
    controller->UpdateScalarComponent(left_y, 0.9f, 0.0);
    CHECK(g_runtime.last_value == 1.0f);

    // STOP from "another thread", no owner event: the very next physical update is bare,
    // and the next tick restores the bare value without any new physical update.
    controller->UpdateScalarComponent(left_y, 0.2f, 0.0);
    CHECK(g_runtime.last_value == 0.7f);
    g_machine.set_stop(g_now, true);
    controller->UpdateScalarComponent(left_y, 0.2f, 0.0);
    CHECK(g_runtime.last_value == 0.2f);
    g_runtime.last_value = -9.0f;
    input_hook_tick();
    CHECK(g_runtime.last_value == 0.2f); // settle window: bare value rewritten
    // Stop again while injecting, this time with only ticks.
    g_machine.set_stop(g_now, false);
    (void)g_machine.on_measurement(g_now, 100000, 0); // owner event: requalification latched
    CHECK(injection_source(nullptr) == 0.0);           // released stop requires 3 + ramp
    drive_active();
    input_hook_tick();
    CHECK(g_runtime.last_value == 0.7f);
    g_machine.set_stop(g_now, true);
    input_hook_tick();
    CHECK(g_runtime.last_value == 0.2f);
    g_machine.set_stop(g_now, false);

    // Link lost (no measurement for > 250 ms): injection 0, bare value restored by the tick.
    drive_active();
    input_hook_tick();
    CHECK(g_runtime.last_value == 0.7f);
    g_now += 251 * kMs;
    input_hook_tick();
    CHECK(g_runtime.last_value == 0.2f);

    // Shutdown while injecting: bare value republished, vtables restored.
    drive_active();
    input_hook_tick();
    CHECK(g_runtime.last_value == 0.7f);
    CHECK(input_hook_uninstall(100000u));
    CHECK(g_runtime.last_value == 0.2f);
    controller->UpdateScalarComponent(left_y, 0.3f, 0.0); // no hook any more
    CHECK(g_runtime.last_value == 0.3f);
    CHECK_EQ(input_hook_stats().republish_errors, 0);
}

// Touch boolean of the target stick: forced while injecting, physical as soon as a stop is
// requested, at our cadence and on the controller's own updates.
void test_touch_forced_and_stop() {
    g_machine.set_stop(g_now, false);
    InputHookCallbacks callbacks{};
    callbacks.injection = &injection_source;
    callbacks.stop = &stop_flag;
    callbacks.role = &role_of;
    InjectorConfig config = g_config;
    CHECK(!config.force_touch); // off by default
    config.force_touch = true;
    CHECK(input_hook_configure(config, callbacks));
    FakeDriverInput runtime;
    vr::IVRDriverInput* interfaces[1] = {&runtime};
    CHECK_EQ(input_hook_install(interfaces, 1), 1);

    vr::IVRDriverInput* controller = &runtime;
    vr::VRInputComponentHandle_t y = 0, touch = 0, click = 0, right_touch = 0;
    CHECK(controller->CreateScalarComponent(kLeft, "/input/joystick/y", &y, vr::VRScalarType_Absolute,
                                            vr::VRScalarUnits_NormalizedTwoSided) == vr::VRInputError_None);
    CHECK(controller->CreateBooleanComponent(kLeft, "/input/joystick/touch", &touch) == vr::VRInputError_None);
    CHECK(controller->CreateBooleanComponent(kLeft, "/input/joystick/click", &click) == vr::VRInputError_None);
    CHECK(controller->CreateBooleanComponent(kRight, "/input/joystick/touch", &right_touch) ==
          vr::VRInputError_None);
    controller->UpdateBooleanComponent(touch, false, 0.0);
    CHECK_EQ(runtime.last_bool, 0);
    drive_active();
    input_hook_tick(); // roles, then republish y and touch
    CHECK(runtime.last_bool_component == touch);
    CHECK_EQ(runtime.last_bool, 1);
    // The controller reports "thumb off": still forced while injecting.
    controller->UpdateBooleanComponent(touch, false, 0.0);
    CHECK_EQ(runtime.last_bool, 1);
    // Other booleans and the right hand are untouched.
    controller->UpdateBooleanComponent(click, false, 0.0);
    CHECK_EQ(runtime.last_bool, 0);
    controller->UpdateBooleanComponent(right_touch, false, 0.0);
    CHECK_EQ(runtime.last_bool, 0);

    // Stop: the very next controller update carries the physical touch, and so does the tick.
    g_machine.set_stop(g_now, true);
    controller->UpdateBooleanComponent(touch, false, 0.0);
    CHECK_EQ(runtime.last_bool, 0);
    runtime.last_bool = -1;
    input_hook_tick();
    CHECK_EQ(runtime.last_bool, 0);
    // Physical touch true during the stop is passed as is.
    controller->UpdateBooleanComponent(touch, true, 0.0);
    CHECK_EQ(runtime.last_bool, 1);
    controller->UpdateBooleanComponent(touch, false, 0.0);
    g_machine.set_stop(g_now, false);

    // Link lost: touch returns to physical at the next tick.
    drive_active();
    input_hook_tick();
    CHECK_EQ(runtime.last_bool, 1);
    g_now += 251 * kMs;
    input_hook_tick();
    CHECK_EQ(runtime.last_bool, 0);

    // Unload while injecting: physical touch restored.
    drive_active();
    input_hook_tick();
    CHECK_EQ(runtime.last_bool, 1);
    CHECK(input_hook_uninstall(100000u));
    CHECK_EQ(runtime.last_bool, 0);
    CHECK_EQ(input_hook_stats().republish_errors, 0);
}

// Sprint click of the target stick: ORed with the press, physical as soon as a stop is set.
std::atomic<bool> g_press{false};
bool press_source(void*) noexcept {
    return !g_machine.stop_requested() && g_press.load();
}

void test_sprint_click_and_stop() {
    g_machine.set_stop(g_now, false);
    InputHookCallbacks callbacks{};
    callbacks.injection = &injection_source;
    callbacks.stop = &stop_flag;
    callbacks.click = &press_source;
    callbacks.role = &role_of;
    InjectorConfig config = g_config;
    config.track_click = true;
    CHECK(input_hook_configure(config, callbacks));
    FakeDriverInput runtime;
    vr::IVRDriverInput* interfaces[1] = {&runtime};
    CHECK_EQ(input_hook_install(interfaces, 1), 1);
    vr::IVRDriverInput* controller = &runtime;
    vr::VRInputComponentHandle_t y = 0, click = 0, touch = 0;
    CHECK(controller->CreateScalarComponent(kLeft, "/input/joystick/y", &y, vr::VRScalarType_Absolute,
                                            vr::VRScalarUnits_NormalizedTwoSided) == vr::VRInputError_None);
    CHECK(controller->CreateBooleanComponent(kLeft, "/input/joystick/click", &click) == vr::VRInputError_None);
    CHECK(controller->CreateBooleanComponent(kLeft, "/input/joystick/touch", &touch) == vr::VRInputError_None);
    drive_active();
    g_press = true;
    input_hook_tick();
    CHECK(runtime.last_bool_component == click);
    CHECK_EQ(runtime.last_bool, 1);
    controller->UpdateBooleanComponent(touch, false, 0.0); // touch not forced (default)
    CHECK_EQ(runtime.last_bool, 0);
    controller->UpdateBooleanComponent(click, false, 0.0);
    CHECK_EQ(runtime.last_bool, 1);
    // Stop: the next controller update and the next tick carry the physical click.
    g_machine.set_stop(g_now, true);
    controller->UpdateBooleanComponent(click, false, 0.0);
    CHECK_EQ(runtime.last_bool, 0);
    runtime.last_bool = -1;
    input_hook_tick();
    CHECK_EQ(runtime.last_bool, 0);
    controller->UpdateBooleanComponent(click, true, 0.0); // the player's own click passes
    CHECK_EQ(runtime.last_bool, 1);
    controller->UpdateBooleanComponent(click, false, 0.0);
    g_machine.set_stop(g_now, false);
    // Press released (pulse over): physical at the next tick.
    drive_active();
    input_hook_tick();
    CHECK_EQ(runtime.last_bool, 1);
    g_press = false;
    input_hook_tick();
    CHECK_EQ(runtime.last_bool, 0);
    // Unload while pressed: physical click restored.
    g_press = true;
    input_hook_tick();
    CHECK_EQ(runtime.last_bool, 1);
    CHECK(input_hook_uninstall(100000u));
    CHECK_EQ(runtime.last_bool, 0);
    g_press = false;
}

// Reinstall after uninstall (driver re-initialised), nested adapter calls, and the stop re-read
// just before forwarding when the injection was computed before the stop.
void test_reinstall_nested_and_late_stop() {
    g_machine.set_stop(g_now, false);
    ForwardingAdapter adapter;
    adapter.target = &g_runtime;
    InputHookCallbacks callbacks{};
    callbacks.injection = &stale_injection_source;
    callbacks.stop = &stop_flag;
    callbacks.role = &role_of;
    CHECK(input_hook_configure(g_config, callbacks));
    vr::IVRDriverInput* interfaces[2] = {&g_runtime, &adapter};
    CHECK_EQ(input_hook_install(interfaces, 2), 2); // the earlier uninstall left a clean table

    vr::IVRDriverInput* old_driver = &adapter; // a driver built against an older version
    vr::VRInputComponentHandle_t y = 0;
    CHECK(old_driver->CreateScalarComponent(kLeft, "/input/joystick/y", &y, vr::VRScalarType_Absolute,
                                            vr::VRScalarUnits_NormalizedTwoSided) == vr::VRInputError_None);
    input_hook_tick(); // resolves the role
    CHECK(input_hook_stats().injector.targets_bound == 1);
    CHECK_EQ(input_hook_stats().injector.components_seen, 1); // nested create recorded once

    // Nested call: injection added once, not twice.
    old_driver->UpdateScalarComponent(y, 0.1f, 0.0);
    CHECK(g_runtime.last_value == 0.6f);

    // Stop raised after the source computed 0.5: the hook re-reads the flag and sends bare.
    g_machine.set_stop(g_now, true);
    old_driver->UpdateScalarComponent(y, 0.1f, 0.0);
    CHECK(g_runtime.last_value == 0.1f);
    // Same for the republish path.
    input_hook_tick();
    CHECK(g_runtime.last_value == 0.1f);

    g_machine.set_stop(g_now, false);
    input_hook_tick();
    CHECK(g_runtime.last_value == 0.6f);
    CHECK(input_hook_uninstall(100000u));
    CHECK(g_runtime.last_value == 0.1f);
}

} // namespace

int main() {
    RUN(test_end_to_end);
    RUN(test_reinstall_nested_and_late_stop);
    RUN(test_touch_forced_and_stop);
    RUN(test_sprint_click_and_stop);
    return test::finish("test_input_hook");
}
