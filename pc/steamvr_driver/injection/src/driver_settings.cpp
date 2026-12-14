#include "treadmill_driver/driver_settings.hpp"

#include <cmath>
#include <cstring>

#include "treadmill/udp_receiver.hpp"

namespace treadmill_driver {

void SettingsDiagnostics::add(const char* message) noexcept {
    if (count < messages.size()) {
        messages[count++] = message;
    }
}

const char* to_string(HandRole role) noexcept {
    switch (role) {
    case HandRole::LeftHand:
        return "gauche";
    case HandRole::RightHand:
        return "droite";
    case HandRole::OptOut:
        return "opt-out";
    case HandRole::Treadmill:
        return "tapis";
    case HandRole::Invalid:
        break;
    }
    return "inconnu";
}

bool parse_axis_paths(const char* list, InjectorConfig& config) noexcept {
    config.axis_path_count = 0;
    if (list == nullptr) {
        return true;
    }
    bool ok = true;
    const char* cursor = list;
    while (*cursor != '\0') {
        const char* end = cursor;
        while (*end != '\0' && *end != ',') {
            ++end;
        }
        const char* first = cursor;
        const char* last = end;
        while (first < last && (*first == ' ' || *first == '\t')) {
            ++first;
        }
        while (last > first && (last[-1] == ' ' || last[-1] == '\t')) {
            --last;
        }
        const std::size_t length = static_cast<std::size_t>(last - first);
        if (length > 0) {
            char entry[kAxisPathBytes] = {};
            if (length >= kAxisPathBytes) {
                ok = false;
            } else {
                std::memcpy(entry, first, length);
                if (!add_axis_path(config, entry)) {
                    ok = false;
                }
            }
        }
        cursor = (*end == ',') ? end + 1 : end;
    }
    return ok;
}

DriverSettings load_settings(SettingsSource& source, SettingsDiagnostics& diagnostics) noexcept {
    DriverSettings s{};

    // Receiver.
    char host[kHostBytes] = {};
    if (source.get_string(keys::kEsp32Host, host, sizeof(host))) {
        host[sizeof(host) - 1] = '\0';
        std::memcpy(s.esp32_host.data(), host, sizeof(host));
    }
    if (s.esp32_host[0] == '\0') {
        diagnostics.add("esp32_host vide : recepteur UDP ferme, vitesse nulle");
    } else if (treadmill::parse_ipv4(s.esp32_host.data(), s.host_ipv4)) {
        s.receiver_enabled = true;
    } else {
        diagnostics.add("esp32_host n'est pas une adresse IPv4 litterale : recepteur UDP ferme");
    }

    std::int32_t port = 0;
    if (source.get_int(keys::kLocalPort, port)) {
        if (port >= 0 && port <= 65535) {
            s.local_port = static_cast<std::uint16_t>(port);
        } else {
            diagnostics.add("local_udp_port hors [0, 65535] : port ephemere");
        }
    }

    double diameter = 0.0;
    if (source.get_double(keys::kRollerDiameterMm, diameter)) {
        if (std::isfinite(diameter) && diameter > 0.0) {
            s.roller_diameter_mm = diameter;
        } else if (diameter != 0.0) {
            diagnostics.add("roller_diameter_mm invalide : vitesse lineaire non calibree");
        }
    }

    // Injection.
    InjectorConfig& inj = s.injector;
    bool enabled = false;
    (void)source.get_bool(keys::kInjectionEnabled, enabled);
    inj.enabled = enabled;

    double full_scale = 0.0;
    (void)source.get_double(keys::kFullScaleDegPerS, full_scale);
    if (std::isfinite(full_scale) && full_scale > 0.0) {
        inj.full_scale_deg_per_s = full_scale;
    } else {
        inj.full_scale_deg_per_s = 0.0;
        if (inj.enabled) {
            diagnostics.add("stick_full_scale_deg_per_s non configure : injection nulle");
        }
    }

    double cap = 1.0;
    if (source.get_double(keys::kMaxInjection, cap)) {
        if (std::isfinite(cap) && cap > 0.0 && cap <= 1.0) {
            inj.max_injection = cap;
        } else {
            inj.max_injection = 0.0;
            diagnostics.add("max_injection hors ]0, 1] : injection nulle");
        }
    }

    std::int32_t direction = 1;
    if (source.get_int(keys::kDirection, direction)) {
        if (direction == 1 || direction == -1) {
            inj.direction = direction;
        } else {
            inj.max_injection = 0.0;
            diagnostics.add("direction doit valoir 1 ou -1 : injection nulle");
        }
    }

    char hand[16] = {};
    inj.target_role = HandRole::LeftHand;
    if (source.get_string(keys::kTargetHand, hand, sizeof(hand))) {
        hand[sizeof(hand) - 1] = '\0';
        if (std::strcmp(hand, "right") == 0) {
            inj.target_role = HandRole::RightHand;
        } else if (std::strcmp(hand, "left") != 0) {
            inj.target_role = HandRole::Invalid; // never matches a device: no injection
            diagnostics.add("target_hand doit valoir left ou right : injection nulle");
        }
    }

    char paths[kMaxAxisPaths * kAxisPathBytes] = {};
    const bool have_paths = source.get_string(keys::kAxisPaths, paths, sizeof(paths));
    paths[sizeof(paths) - 1] = '\0';
    if (!parse_axis_paths(have_paths && paths[0] != '\0' ? paths : kDefaultAxisPaths, inj)) {
        diagnostics.add("stick_axis_paths : entree trop longue ou trop nombreuse ignoree");
    }
    if (inj.axis_path_count == 0) {
        diagnostics.add("stick_axis_paths vide : aucun axe cible");
    }

    bool force_touch = false;
    (void)source.get_bool(keys::kForceTouch, force_touch);
    inj.force_touch = force_touch;

    // Sprint (simulated click of the target stick).
    SprintConfig& sprint = s.sprint;
    (void)source.get_bool(keys::kSprintEnabled, sprint.enabled);
    double threshold = 0.0;
    (void)source.get_double(keys::kSprintThreshold, threshold);
    if (std::isfinite(threshold) && threshold > 0.0) {
        sprint.threshold_deg_per_s = threshold;
    } else if (sprint.enabled) {
        diagnostics.add("sprint_threshold_deg_per_s non configure : sprint desactive");
    }
    double hysteresis = 0.0;
    if (source.get_double(keys::kSprintHysteresis, hysteresis)) {
        if (std::isfinite(hysteresis) && hysteresis >= 0.0) {
            sprint.hysteresis_deg_per_s = hysteresis;
        } else {
            diagnostics.add("sprint_hysteresis_deg_per_s invalide : 10 % du seuil");
        }
    }
    char mode[16] = {};
    if (source.get_string(keys::kSprintMode, mode, sizeof(mode))) {
        mode[sizeof(mode) - 1] = '\0';
        if (std::strcmp(mode, "hold") == 0) {
            sprint.mode = SprintMode::Hold;
        } else if (std::strcmp(mode, "pulse") != 0) {
            diagnostics.add("sprint_mode doit valoir pulse ou hold : impulsion");
        }
    }
    std::int32_t pulse_ms = 100;
    if (source.get_int(keys::kSprintPulseMs, pulse_ms)) {
        if (pulse_ms >= 20 && pulse_ms <= 1000) {
            sprint.pulse_us = static_cast<std::uint64_t>(pulse_ms) * 1000u;
        } else {
            diagnostics.add("sprint_pulse_ms hors [20, 1000] : 100 ms");
        }
    }
    inj.track_click = sprint.enabled && sprint.threshold_deg_per_s > 0.0;

    // Cadence and debug.
    std::int32_t hz = static_cast<std::int32_t>(kDefaultRepublishHz);
    if (source.get_int(keys::kRepublishHz, hz)) {
        if (hz >= static_cast<std::int32_t>(kMinRepublishHz) && hz <= static_cast<std::int32_t>(kMaxRepublishHz)) {
            s.republish_hz = static_cast<std::uint32_t>(hz);
        } else {
            diagnostics.add("republish_hz hors [50, 1000] : 250 Hz");
        }
    }
    (void)source.get_bool(keys::kDebugDevice, s.debug_device);
    (void)source.get_bool(keys::kLogComponents, s.log_components);
    return s;
}

} // namespace treadmill_driver
