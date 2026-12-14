// Settings parsing and validation with a fake SteamVR settings source.
#include <cstdint>
#include <cstring>

#include "test_harness.hpp"
#include "treadmill_driver/driver_settings.hpp"

using namespace treadmill_driver;

namespace {

struct Entry {
    const char* key;
    enum Kind { String, Double, Int, Bool } kind;
    const char* s;
    double d;
    std::int32_t i;
    bool b;
};

class FakeSource final : public SettingsSource {
public:
    Entry entries[16] = {};
    std::size_t count = 0;

    void str(const char* k, const char* v) { entries[count++] = Entry{k, Entry::String, v, 0.0, 0, false}; }
    void dbl(const char* k, double v) { entries[count++] = Entry{k, Entry::Double, nullptr, v, 0, false}; }
    void integer(const char* k, std::int32_t v) { entries[count++] = Entry{k, Entry::Int, nullptr, 0.0, v, false}; }
    void boolean(const char* k, bool v) { entries[count++] = Entry{k, Entry::Bool, nullptr, 0.0, 0, v}; }

    const Entry* find(const char* key, Entry::Kind kind) const {
        for (std::size_t n = 0; n < count; ++n) {
            if (std::strcmp(entries[n].key, key) == 0 && entries[n].kind == kind) {
                return &entries[n];
            }
        }
        return nullptr;
    }
    bool get_string(const char* key, char* out, std::size_t size) override {
        const Entry* e = find(key, Entry::String);
        if (e == nullptr) {
            return false;
        }
        // Bounded copy without strncpy (deprecated under MSVC /W4 /WX).
        std::size_t n = 0;
        for (; n + 1 < size && e->s[n] != '\0'; ++n) {
            out[n] = e->s[n];
        }
        out[n] = '\0';
        return true;
    }
    bool get_double(const char* key, double& out) override {
        const Entry* e = find(key, Entry::Double);
        if (e == nullptr) {
            return false;
        }
        out = e->d;
        return true;
    }
    bool get_int(const char* key, std::int32_t& out) override {
        const Entry* e = find(key, Entry::Int);
        if (e == nullptr) {
            return false;
        }
        out = e->i;
        return true;
    }
    bool get_bool(const char* key, bool& out) override {
        const Entry* e = find(key, Entry::Bool);
        if (e == nullptr) {
            return false;
        }
        out = e->b;
        return true;
    }
};

bool has(const SettingsDiagnostics& d, const char* fragment) {
    for (std::size_t i = 0; i < d.count; ++i) {
        if (std::strstr(d.messages[i], fragment) != nullptr) {
            return true;
        }
    }
    return false;
}

void test_empty_settings_are_inert() {
    FakeSource src;
    SettingsDiagnostics diag;
    const DriverSettings s = load_settings(src, diag);
    CHECK(!s.receiver_enabled);
    CHECK(!s.injector.enabled);
    CHECK(s.injector.full_scale_deg_per_s == 0.0);
    CHECK(s.injector.target_role == HandRole::LeftHand);
    CHECK_EQ(s.injector.axis_path_count, 2); // default paths
    CHECK(std::strcmp(s.injector.axis_paths[0].data(), "/input/joystick/y") == 0);
    CHECK(std::strcmp(s.injector.axis_paths[1].data(), "/input/thumbstick/y") == 0);
    CHECK_EQ(s.republish_hz, kDefaultRepublishHz);
    CHECK(!s.injector.force_touch); // default: touch not forced
    CHECK(!s.sprint.enabled);
    CHECK(s.sprint.threshold_deg_per_s == 0.0);
    CHECK(!s.injector.track_click);
    CHECK(s.sprint.mode == SprintMode::Pulse);
    CHECK(s.roller_diameter_mm == 0.0);
    CHECK(has(diag, "esp32_host vide"));
    CHECK(injection_from_output(s.injector, false, 500000) == 0.0);
}

void test_full_configuration() {
    FakeSource src;
    src.str(keys::kEsp32Host, "192.168.1.50");
    src.integer(keys::kLocalPort, 40000);
    src.dbl(keys::kRollerDiameterMm, 50.0);
    src.boolean(keys::kInjectionEnabled, true);
    src.dbl(keys::kFullScaleDegPerS, 300.0);
    src.dbl(keys::kMaxInjection, 0.8);
    src.integer(keys::kDirection, -1);
    src.str(keys::kTargetHand, "right");
    src.str(keys::kAxisPaths, " /input/thumbstick/y , /input/trackpad/y ");
    src.integer(keys::kRepublishHz, 500);
    src.boolean(keys::kDebugDevice, true);
    src.boolean(keys::kLogComponents, false);
    src.boolean(keys::kForceTouch, true);
    SettingsDiagnostics diag;
    const DriverSettings s = load_settings(src, diag);
    CHECK_EQ(diag.count, 0);
    CHECK(s.receiver_enabled);
    CHECK_EQ(s.local_port, 40000);
    CHECK(s.roller_diameter_mm == 50.0);
    CHECK(s.injector.enabled);
    CHECK(s.injector.full_scale_deg_per_s == 300.0);
    CHECK(s.injector.max_injection == 0.8);
    CHECK_EQ(s.injector.direction, -1);
    CHECK(s.injector.target_role == HandRole::RightHand);
    CHECK_EQ(s.injector.axis_path_count, 2);
    CHECK(std::strcmp(s.injector.axis_paths[0].data(), "/input/thumbstick/y") == 0);
    CHECK(std::strcmp(s.injector.axis_paths[1].data(), "/input/trackpad/y") == 0);
    CHECK_EQ(s.republish_hz, 500);
    CHECK(s.debug_device);
    CHECK(!s.log_components);
    CHECK(s.injector.force_touch);
}

void test_enabled_without_gain_reports_and_stays_zero() {
    FakeSource src;
    src.boolean(keys::kInjectionEnabled, true);
    SettingsDiagnostics diag;
    const DriverSettings s = load_settings(src, diag);
    CHECK(has(diag, "stick_full_scale_deg_per_s non configure"));
    CHECK(injection_from_output(s.injector, false, 500000) == 0.0);
}

void test_invalid_values_fall_back_to_safe() {
    FakeSource src;
    src.str(keys::kEsp32Host, "esp32.local"); // no DNS: rejected
    src.integer(keys::kLocalPort, 70000);
    src.boolean(keys::kInjectionEnabled, true);
    src.dbl(keys::kFullScaleDegPerS, 300.0);
    src.dbl(keys::kMaxInjection, 1.5);
    src.str(keys::kTargetHand, "both");
    src.integer(keys::kRepublishHz, 5);
    SettingsDiagnostics diag;
    const DriverSettings s = load_settings(src, diag);
    CHECK(!s.receiver_enabled);
    CHECK_EQ(s.local_port, 0);
    CHECK(s.injector.max_injection == 0.0); // invalid cap: zero, not a guess
    CHECK(injection_from_output(s.injector, false, 500000) == 0.0);
    CHECK(s.injector.target_role == HandRole::Invalid); // unknown hand: no device ever matches
    CHECK_EQ(s.republish_hz, kDefaultRepublishHz);
    CHECK(has(diag, "IPv4"));
    CHECK(has(diag, "max_injection"));
    CHECK(has(diag, "target_hand"));
    CHECK(has(diag, "republish_hz"));
}

void test_bad_direction_disables_injection() {
    FakeSource src;
    src.boolean(keys::kInjectionEnabled, true);
    src.dbl(keys::kFullScaleDegPerS, 300.0);
    src.integer(keys::kDirection, 0);
    SettingsDiagnostics diag;
    const DriverSettings s = load_settings(src, diag);
    CHECK(injection_from_output(s.injector, false, 500000) == 0.0);
    CHECK(has(diag, "direction"));
}

void test_sprint_settings() {
    FakeSource src;
    src.boolean(keys::kSprintEnabled, true);
    src.dbl(keys::kSprintThreshold, 200.0);
    src.dbl(keys::kSprintHysteresis, 30.0);
    src.str(keys::kSprintMode, "hold");
    src.integer(keys::kSprintPulseMs, 150);
    SettingsDiagnostics diag;
    DriverSettings s = load_settings(src, diag);
    CHECK_EQ(diag.count, 1); // only "esp32_host vide"
    CHECK(s.sprint.enabled);
    CHECK(s.sprint.threshold_deg_per_s == 200.0);
    CHECK(s.sprint.hysteresis_deg_per_s == 30.0);
    CHECK(s.sprint.mode == SprintMode::Hold);
    CHECK_EQ(s.sprint.pulse_us, 150000);
    CHECK(s.injector.track_click);

    FakeSource bad;
    bad.boolean(keys::kSprintEnabled, true); // no threshold
    bad.str(keys::kSprintMode, "toggle");
    bad.integer(keys::kSprintPulseMs, 5);
    bad.dbl(keys::kSprintHysteresis, -1.0);
    SettingsDiagnostics d2;
    s = load_settings(bad, d2);
    CHECK(!s.injector.track_click);
    CHECK(s.sprint.mode == SprintMode::Pulse);
    CHECK_EQ(s.sprint.pulse_us, 100000);
    CHECK(has(d2, "sprint_threshold_deg_per_s non configure"));
    CHECK(has(d2, "sprint_mode"));
    CHECK(has(d2, "sprint_pulse_ms"));
    CHECK(has(d2, "sprint_hysteresis"));
}

void test_axis_path_list_parsing() {
    InjectorConfig c{};
    CHECK(parse_axis_paths("/a/y,,/b/y,", c));
    CHECK_EQ(c.axis_path_count, 2);
    CHECK(!parse_axis_paths("/1,/2,/3,/4,/5", c));
    CHECK_EQ(c.axis_path_count, 4);
    CHECK(parse_axis_paths("", c));
    CHECK_EQ(c.axis_path_count, 0);
}

} // namespace

int main() {
    RUN(test_empty_settings_are_inert);
    RUN(test_full_configuration);
    RUN(test_enabled_without_gain_reports_and_stays_zero);
    RUN(test_invalid_values_fall_back_to_safe);
    RUN(test_bad_direction_disables_injection);
    RUN(test_sprint_settings);
    RUN(test_axis_path_list_parsing);
    return test::finish("test_driver_settings");
}
