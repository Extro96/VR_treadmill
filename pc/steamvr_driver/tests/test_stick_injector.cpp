// StickInjector and injection gain, without SteamVR.
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>

#include "test_harness.hpp"
#include "treadmill_driver/stick_injector.hpp"

using namespace treadmill_driver;

namespace {

constexpr std::uintptr_t kOwner = 0x1000;
constexpr std::uint64_t kLeft = 7;
constexpr std::uint64_t kRight = 8;

bool near(double a, double b) {
    return std::fabs(a - b) < 1e-6;
}

InjectorConfig base_config() {
    InjectorConfig c{};
    c.enabled = true;
    c.full_scale_deg_per_s = 200.0; // test value only, not a calibration
    c.max_injection = 1.0;
    (void)add_axis_path(c, "/input/joystick/y");
    (void)add_axis_path(c, "/input/thumbstick/y");
    return c;
}

// Left controller with x/y, right controller with y, all roles resolved.
void populate(StickInjector& inj) {
    inj.on_component_created(kOwner, kLeft, "/input/joystick/x", 1);
    inj.on_component_created(kOwner, kLeft, "/input/joystick/y", 2);
    inj.on_component_created(kOwner, kRight, "/input/joystick/y", 3);
    inj.set_container_role(kLeft, HandRole::LeftHand);
    inj.set_container_role(kRight, HandRole::RightHand);
}

void test_gain_scaling_and_cap() {
    InjectorConfig c = base_config();
    CHECK(near(injection_from_output(c, false, 100000), 0.5));   // 100 deg/s / 200
    CHECK(near(injection_from_output(c, false, -50000), -0.25)); // backwards
    CHECK(near(injection_from_output(c, false, 400000), 1.0));   // capped at 1
    c.max_injection = 0.6;
    CHECK(near(injection_from_output(c, false, 400000), 0.6));
    CHECK(near(injection_from_output(c, false, -400000), -0.6));
    c.direction = -1;
    CHECK(near(injection_from_output(c, false, 100000), -0.5));
}

void test_stop_and_unconfigured_give_exact_zero() {
    InjectorConfig c = base_config();
    CHECK(injection_from_output(c, true, 100000) == 0.0); // stop wins
    c.enabled = false;
    CHECK(injection_from_output(c, false, 100000) == 0.0);
    c = base_config();
    c.full_scale_deg_per_s = 0.0; // not configured: never invent a gain
    CHECK(injection_from_output(c, false, 100000) == 0.0);
    c.full_scale_deg_per_s = -5.0;
    CHECK(injection_from_output(c, false, 100000) == 0.0);
    c.full_scale_deg_per_s = std::numeric_limits<double>::quiet_NaN();
    CHECK(injection_from_output(c, false, 100000) == 0.0);
    c = base_config();
    c.max_injection = 0.0;
    CHECK(injection_from_output(c, false, 100000) == 0.0);
    CHECK(injection_from_output(base_config(), false, 0) == 0.0);
}

void test_combine_saturates() {
    CHECK(combine(0.5f, 0.75) == 1.0f);
    CHECK(combine(-0.9f, -0.5) == -1.0f);
    CHECK(combine(0.25f, 0.5) == 0.75f);
    CHECK(combine(-1.0f, 0.5) == -0.5f); // player pulling back cancels the treadmill
    CHECK(combine(std::numeric_limits<float>::quiet_NaN(), 0.5) == 0.5f);
    CHECK(combine(0.5f, std::numeric_limits<double>::infinity()) == 0.5f);
    CHECK(combine(3.0f, 0.0) == 1.0f);
}

void test_only_left_y_is_target() {
    StickInjector inj;
    inj.configure(base_config());
    populate(inj);
    CHECK(!inj.is_target(1)); // x axis
    CHECK(inj.is_target(2));
    CHECK(!inj.is_target(3)); // right hand
    CHECK_EQ(inj.target_count(), 1);
    CHECK_EQ(inj.stats().targets_bound, 1);
}

void test_role_pending_until_resolved() {
    StickInjector inj;
    inj.configure(base_config());
    inj.on_component_created(kOwner, kLeft, "/input/joystick/y", 2);
    inj.on_component_created(kOwner, kLeft, "/input/thumbstick/y", 4);
    inj.on_component_created(kOwner, 9, "/input/trigger/value", 5); // not a candidate
    std::uint64_t pending[8] = {};
    CHECK_EQ(inj.pending_role_containers(pending, 8), 1); // deduplicated, candidates only
    CHECK_EQ(pending[0], kLeft);
    CHECK(!inj.is_target(2));
    // No injection before the role is known.
    CHECK(inj.on_physical_update(2, 0.1f, 0.5) == 0.1f);
    inj.set_container_role(kLeft, HandRole::Invalid); // still unknown
    CHECK_EQ(inj.pending_role_containers(pending, 8), 1);
    inj.set_container_role(kLeft, HandRole::LeftHand);
    CHECK_EQ(inj.pending_role_containers(pending, 8), 0);
    CHECK(inj.is_target(2));
    CHECK(inj.is_target(4));
    // A component created later on the same container inherits the role.
    inj.on_component_created(kOwner, kLeft, "/input/joystick/y", 6);
    CHECK(inj.is_target(6));
}

void test_right_hand_configuration() {
    InjectorConfig c = base_config();
    c.target_role = HandRole::RightHand;
    StickInjector inj;
    inj.configure(c);
    populate(inj);
    CHECK(!inj.is_target(2));
    CHECK(inj.is_target(3));
}

void test_physical_update_adds_injection_only_on_target() {
    StickInjector inj;
    inj.configure(base_config());
    populate(inj);
    CHECK(inj.on_physical_update(2, 0.25f, 0.5) == 0.75f);
    CHECK(inj.on_physical_update(1, 0.25f, 0.5) == 0.25f); // x untouched
    CHECK(inj.on_physical_update(3, 0.25f, 0.5) == 0.25f); // right untouched
    CHECK(inj.on_physical_update(99, 0.25f, 0.5) == 0.25f);
    CHECK_EQ(inj.stats().physical_updates, 1);
}

void test_tick_republishes_while_injecting_then_restores_physical_once() {
    StickInjector inj;
    inj.configure(base_config());
    populate(inj);
    RepublishBatch b{};

    // Never touched and no injection: the controller driver keeps full ownership.
    inj.tick(0.0, b);
    CHECK_EQ(b.count, 0);

    // Injecting with no physical update yet: physical assumed 0.
    inj.tick(0.5, b);
    CHECK_EQ(b.count, 1);
    CHECK_EQ(b.commands[0].handle, 2);
    CHECK(b.commands[0].owner == kOwner);
    CHECK(b.commands[0].value == 0.5f);
    // Every tick while injecting, even if unchanged (own cadence).
    inj.tick(0.5, b);
    CHECK_EQ(b.count, 1);

    // Physical stick moves: the next tick republishes the new sum.
    CHECK(inj.on_physical_update(2, -0.25f, 0.5) == 0.25f);
    inj.tick(0.5, b);
    CHECK_EQ(b.count, 1);
    CHECK(b.commands[0].value == 0.25f);

    // Injection back to zero: the bare physical value is written at every tick of the settle
    // window (a late injected write by another thread is overwritten), then nothing.
    for (std::uint32_t i = 0; i < kSettleTicks; ++i) {
        inj.tick(0.0, b);
        CHECK_EQ(b.count, 1);
        CHECK(b.commands[0].value == -0.25f);
    }
    inj.tick(0.0, b);
    CHECK_EQ(b.count, 0);
}

void test_stop_mid_motion_returns_physical_within_one_tick() {
    InjectorConfig c = base_config();
    StickInjector inj;
    inj.configure(c);
    populate(inj);
    RepublishBatch b{};
    (void)inj.on_physical_update(2, 0.1f, injection_from_output(c, false, 100000));
    inj.tick(injection_from_output(c, false, 100000), b);
    CHECK(b.commands[0].value == 0.6f);
    // Stop: the injection source yields exactly 0 whatever the speed.
    const double stopped = injection_from_output(c, true, 100000);
    CHECK(stopped == 0.0);
    // A physical update during the stop forwards the bare value immediately.
    CHECK(inj.on_physical_update(2, 0.1f, stopped) == 0.1f);
    inj.tick(stopped, b);
    CHECK_EQ(b.count, 1); // settle window: bare value rewritten
    CHECK(b.commands[0].value == 0.1f);
    // Late injected write from a preempted thread after the stop: the next tick overwrites it.
    CHECK(inj.on_physical_update(2, 0.1f, 0.5) == 0.6f);
    inj.tick(stopped, b);
    CHECK_EQ(b.count, 1);
    CHECK(b.commands[0].value == 0.1f);
    // Even at the very end of the window, a late write re-opens it.
    for (std::uint32_t i = 0; i < kSettleTicks + 5; ++i) {
        inj.tick(stopped, b);
    }
    CHECK_EQ(b.count, 0);
    (void)inj.on_physical_update(2, 0.1f, 0.5);
    inj.tick(stopped, b);
    CHECK_EQ(b.count, 1);
    CHECK(b.commands[0].value == 0.1f);
}

void test_neutral_on_shutdown() {
    StickInjector inj;
    inj.configure(base_config());
    populate(inj);
    RepublishBatch b{};
    inj.neutral(b);
    CHECK_EQ(b.count, 0); // never written: nothing to restore
    (void)inj.on_physical_update(2, -0.5f, 0.5);
    inj.neutral(b);
    CHECK_EQ(b.count, 1);
    CHECK(b.commands[0].value == -0.5f);
}

void test_hand_swap_restores_bare_value() {
    StickInjector inj;
    inj.configure(base_config());
    populate(inj);
    RepublishBatch b{};
    (void)inj.on_physical_update(2, 0.1f, 0.5);
    inj.tick(0.5, b);
    CHECK(b.commands[0].value == 0.6f);
    // SteamVR reassigns the hands: the old left controller becomes the right one.
    inj.set_container_role(kLeft, HandRole::RightHand);
    inj.set_container_role(kRight, HandRole::LeftHand);
    CHECK(!inj.is_target(2));
    CHECK(inj.is_target(3));
    inj.tick(0.5, b);
    bool restored = false;
    bool injected_new = false;
    for (std::size_t i = 0; i < b.count; ++i) {
        restored = restored || (b.commands[i].handle == 2 && b.commands[i].value == 0.1f);
        injected_new = injected_new || (b.commands[i].handle == 3 && b.commands[i].value == 0.5f);
    }
    CHECK(restored);
    CHECK(injected_new);
    // The old target only ever receives its bare value, for the settle window, then nothing.
    for (std::uint32_t t = 0; t < kSettleTicks + 2; ++t) {
        inj.tick(0.5, b);
        for (std::size_t i = 0; i < b.count; ++i) {
            if (b.commands[i].handle == 2) {
                CHECK(b.commands[i].value == 0.1f);
            }
        }
    }
    for (std::size_t i = 0; i < b.count; ++i) {
        CHECK(b.commands[i].handle != 2);
    }
}

void test_commands_carry_bare_physical() {
    StickInjector inj;
    inj.configure(base_config());
    populate(inj);
    RepublishBatch b{};
    (void)inj.on_physical_update(2, -0.3f, 0.5);
    inj.tick(0.5, b);
    CHECK_EQ(b.count, 1);
    CHECK(b.commands[0].physical == -0.3f);
}

void test_touch_paths() {
    char out[kAxisPathBytes] = {};
    CHECK(touch_path_for("/input/thumbstick/y", out, sizeof(out)));
    CHECK(std::strcmp(out, "/input/thumbstick/touch") == 0);
    CHECK(touch_path_for("/input/joystick/x", out, sizeof(out)));
    CHECK(std::strcmp(out, "/input/joystick/touch") == 0);
    CHECK(!touch_path_for("y", out, sizeof(out)));
    CHECK(!touch_path_for("/y", out, sizeof(out)));
    CHECK(!touch_path_for("/input/thumbstick/y", out, 10)); // does not fit
    CHECK(combine_touch(true, 0.0));
    CHECK(!combine_touch(false, 0.0));
    CHECK(combine_touch(false, 0.3));
    CHECK(combine_touch(false, -0.3)); // backwards walking also touches
    CHECK(!combine_touch(false, std::numeric_limits<double>::quiet_NaN()));
}

// Left controller: y axis (handle 2) and its touch (handle 10); right touch (11); left click (12).
void populate_touch(StickInjector& inj) {
    populate(inj);
    inj.on_component_created(kOwner, kLeft, "/input/joystick/touch", 10, true);
    inj.on_component_created(kOwner, kRight, "/input/joystick/touch", 11, true);
    inj.on_component_created(kOwner, kLeft, "/input/joystick/click", 12, true);
    inj.on_component_created(kOwner, kLeft, "/input/thumbstick/touch", 13, false); // a scalar: no
    inj.set_container_role(kLeft, HandRole::LeftHand);
    inj.set_container_role(kRight, HandRole::RightHand);
}

const RepublishCommand* find_command(const RepublishBatch& b, std::uint64_t handle) {
    for (std::size_t i = 0; i < b.count; ++i) {
        if (b.commands[i].handle == handle) {
            return &b.commands[i];
        }
    }
    return nullptr;
}

InjectorConfig touch_config() {
    InjectorConfig c = base_config();
    c.force_touch = true;
    return c;
}

void test_touch_targets() {
    StickInjector inj;
    inj.configure(touch_config());
    populate_touch(inj);
    CHECK(inj.is_target(10));
    CHECK(!inj.is_target(11)); // right hand
    CHECK(!inj.is_target(12)); // click is not touch
    CHECK(!inj.is_target(13)); // touch path but scalar kind
    CHECK_EQ(inj.target_count(), 2);
    // Kinds never mix: a scalar update on a boolean handle passes through.
    CHECK(inj.on_physical_update(10, 0.25f, 0.5) == 0.25f);
    CHECK(inj.on_physical_update_bool(2, false, 0.5) == false);

    InjectorConfig no_touch = base_config();
    CHECK(!no_touch.force_touch); // off by default
    StickInjector off;
    off.configure(no_touch);
    populate_touch(off);
    CHECK(!off.is_target(10));
    CHECK_EQ(off.target_count(), 1);
}

void test_touch_forced_while_injecting_then_physical() {
    StickInjector inj;
    inj.configure(touch_config());
    populate_touch(inj);
    RepublishBatch b{};
    // Thumb off the stick, no injection: untouched.
    CHECK(inj.on_physical_update_bool(10, false, 0.0) == false);
    inj.tick(0.0, b);
    CHECK(find_command(b, 10) == nullptr);
    // Injecting: touch forced true on the physical path and at our cadence.
    CHECK(inj.on_physical_update_bool(10, false, 0.5) == true);
    inj.tick(0.5, b);
    const RepublishCommand* t = find_command(b, 10);
    CHECK(t != nullptr && t->boolean && t->value == 1.0f && t->physical == 0.0f);
    const RepublishCommand* y = find_command(b, 2);
    CHECK(y != nullptr && !y->boolean);
    // Physical touch true stays true whatever the injection.
    CHECK(inj.on_physical_update_bool(10, true, 0.0) == true);
    CHECK(inj.on_physical_update_bool(10, false, 0.0) == false);
    // Injection back to zero: bare touch for the whole settle window, then nothing.
    for (std::uint32_t i = 0; i < kSettleTicks; ++i) {
        inj.tick(0.0, b);
        t = find_command(b, 10);
        CHECK(t != nullptr && t->value == 0.0f);
    }
    inj.tick(0.0, b);
    CHECK(find_command(b, 10) == nullptr);
}

void test_touch_stop_returns_physical() {
    InjectorConfig c = touch_config();
    StickInjector inj;
    inj.configure(c);
    populate_touch(inj);
    RepublishBatch b{};
    inj.tick(injection_from_output(c, false, 100000), b);
    CHECK(find_command(b, 10)->value == 1.0f);
    const double stopped = injection_from_output(c, true, 100000);
    CHECK(inj.on_physical_update_bool(10, false, stopped) == false); // immediately physical
    inj.tick(stopped, b);
    CHECK(find_command(b, 10)->value == 0.0f);
    // Late forced write from a preempted thread: overwritten at the next tick.
    CHECK(inj.on_physical_update_bool(10, false, 0.5) == true);
    inj.tick(stopped, b);
    CHECK(find_command(b, 10)->value == 0.0f);
    // Shutdown restores the physical touch too.
    inj.neutral(b);
    const RepublishCommand* t = find_command(b, 10);
    CHECK(t != nullptr && t->boolean && t->value == 0.0f);
}

void test_click_ors_sprint_press() {
    InjectorConfig c = base_config();
    c.track_click = true;
    StickInjector inj;
    inj.configure(c);
    populate(inj);
    inj.on_component_created(kOwner, kLeft, "/input/joystick/click", 20, true);
    inj.on_component_created(kOwner, kLeft, "/input/joystick/touch", 21, true); // touch not forced
    inj.on_component_created(kOwner, kRight, "/input/joystick/click", 22, true);
    inj.set_container_role(kLeft, HandRole::LeftHand);
    inj.set_container_role(kRight, HandRole::RightHand);
    CHECK(inj.is_target(20));
    CHECK(!inj.is_target(21));
    CHECK(!inj.is_target(22));
    RepublishBatch b{};
    // Press only while injecting.
    CHECK(inj.on_physical_update_bool(20, false, 0.5, true) == true);
    CHECK(inj.on_physical_update_bool(20, false, 0.0, true) == false);
    CHECK(inj.on_physical_update_bool(20, false, 0.5, false) == false);
    CHECK(inj.on_physical_update_bool(20, true, 0.0, false) == true); // the player's own click
    inj.on_physical_update_bool(20, false, 0.0, false);
    inj.tick(0.5, b, true);
    const RepublishCommand* k = find_command(b, 20);
    CHECK(k != nullptr && k->boolean && k->value == 1.0f && k->physical == 0.0f);
    inj.tick(0.5, b, false); // press released (pulse end, hysteresis)
    CHECK(find_command(b, 20)->value == 0.0f);
    // Stop: injection 0, press false -> physical for the settle window.
    inj.tick(0.5, b, true);
    inj.tick(0.0, b, false);
    CHECK(find_command(b, 20)->value == 0.0f);
    // Late forced write after the stop: rewritten at the next tick.
    CHECK(inj.on_physical_update_bool(20, false, 0.5, true) == true);
    inj.tick(0.0, b, false);
    CHECK(find_command(b, 20)->value == 0.0f);
    inj.neutral(b);
    CHECK(find_command(b, 20) != nullptr && find_command(b, 20)->value == 0.0f);

    InjectorConfig off = base_config(); // track_click false by default
    StickInjector none;
    none.configure(off);
    none.on_component_created(kOwner, kLeft, "/input/joystick/click", 20, true);
    none.set_container_role(kLeft, HandRole::LeftHand);
    CHECK(!none.is_target(20));
    CHECK(none.on_physical_update_bool(20, false, 0.5, true) == false);
}

void test_table_full_is_counted() {
    StickInjector inj;
    inj.configure(base_config());
    for (std::uint64_t i = 0; i < kMaxComponents + 3; ++i) {
        inj.on_component_created(kOwner, 1, "/input/joystick/y", 100 + i);
    }
    CHECK_EQ(inj.stats().components_dropped, 3);
    // A reused handle replaces its entry instead of consuming a slot.
    inj.on_component_created(kOwner, 1, "/input/joystick/y", 100);
    CHECK_EQ(inj.stats().components_dropped, 3);
    // Reused by a non-candidate: the entry is freed, and a new candidate fits again.
    inj.on_component_created(kOwner, 1, "/input/a/click", 100, true);
    inj.on_component_created(kOwner, 1, "/input/joystick/y", 500);
    CHECK_EQ(inj.stats().components_dropped, 3);
}

void test_other_components_never_fill_the_table() {
    InjectorConfig c = base_config();
    c.force_touch = true;
    StickInjector inj;
    inj.configure(c);
    // Many buttons, triggers and trackers from every driver, created before the stick.
    for (std::uint64_t i = 0; i < 4 * kMaxComponents; ++i) {
        inj.on_component_created(kOwner, 1, "/input/a/click", 1000 + i, true);
        inj.on_component_created(kOwner, 1, "/input/trigger/value", 5000 + i, false);
    }
    CHECK_EQ(inj.stats().components_dropped, 0);
    CHECK_EQ(inj.stats().components_ignored, 8 * kMaxComponents);
    populate_touch(inj);
    CHECK(inj.is_target(2));
    CHECK(inj.is_target(10));
    CHECK(inj.on_physical_update(2, 0.0f, 0.5) == 0.5f);
}

void test_axis_path_limits() {
    InjectorConfig c{};
    CHECK(add_axis_path(c, "/a"));
    CHECK(add_axis_path(c, "/b"));
    CHECK(add_axis_path(c, "/c"));
    CHECK(add_axis_path(c, "/d"));
    CHECK(!add_axis_path(c, "/e"));
    InjectorConfig d{};
    CHECK(!add_axis_path(d, ""));
    char long_path[kAxisPathBytes + 1];
    for (std::size_t i = 0; i < kAxisPathBytes; ++i) {
        long_path[i] = 'x';
    }
    long_path[kAxisPathBytes] = '\0';
    CHECK(!add_axis_path(d, long_path));
    CHECK_EQ(d.axis_path_count, 0);
}

} // namespace

int main() {
    RUN(test_gain_scaling_and_cap);
    RUN(test_stop_and_unconfigured_give_exact_zero);
    RUN(test_combine_saturates);
    RUN(test_only_left_y_is_target);
    RUN(test_role_pending_until_resolved);
    RUN(test_right_hand_configuration);
    RUN(test_physical_update_adds_injection_only_on_target);
    RUN(test_tick_republishes_while_injecting_then_restores_physical_once);
    RUN(test_stop_mid_motion_returns_physical_within_one_tick);
    RUN(test_neutral_on_shutdown);
    RUN(test_hand_swap_restores_bare_value);
    RUN(test_commands_carry_bare_physical);
    RUN(test_touch_paths);
    RUN(test_touch_targets);
    RUN(test_touch_forced_while_injecting_then_physical);
    RUN(test_touch_stop_returns_physical);
    RUN(test_click_ors_sprint_press);
    RUN(test_table_full_is_counted);
    RUN(test_other_components_never_fill_the_table);
    RUN(test_axis_path_limits);
    return test::finish("test_stick_injector");
}
