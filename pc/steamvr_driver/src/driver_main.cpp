// SteamVR (OpenVR) driver of the treadmill, D-22.
//
// One process-wide instance, static storage only. Threads:
//   * receiver thread: owns the UdpReceiver (US01 subscription renewed every second) and feeds
//     each datagram to the Pipeline under g_pipeline_mutex; it also owns the TC01 link
//     (ConfigLink, TCP 8083) that receives the game profile stored in the ESP32 (D-24, D-27);
//   * republish thread: own cadence (republish_hz), runs input_hook_tick() and the optional
//     debug treadmill device; it is also the D-21 watchdog, since the injection is recomputed
//     from the arrival time of the last fresh measurement at every tick;
//   * any SteamVR thread calling the hooked IVRDriverInput functions.
// Stop: Pipeline::set_stop() is lock-free and read first by the injection source, so a stop
// (driver Cleanup, SteamVR standby) forces the injection to zero without taking any lock.
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>

// The core headers come before <windows.h> (platform_thread.hpp): the firmware's bench_types.h
// defines TRUE/FALSE unconditionally, while minwindef.h only defines them when absent.
#include "treadmill/clock.hpp"
#include "treadmill/config_link.hpp"
#include "treadmill/pipeline.hpp"
#include "treadmill/udp_receiver.hpp"
#include "treadmill_driver/driver_settings.hpp"
#include "treadmill_driver/sprint.hpp"
#include "treadmill_driver/stick_injector.hpp"
#include "input_hook.hpp"
#include "openvr_driver_include.hpp"
#include "platform_thread.hpp"

#if defined(_WIN32)
#define TREADMILL_DRIVER_EXPORT extern "C" __declspec(dllexport)
#else
#define TREADMILL_DRIVER_EXPORT extern "C" __attribute__((visibility("default")))
#endif

namespace treadmill_driver {
namespace {

// --- Logging ---------------------------------------------------------------------------------

void driver_log(const char* line) noexcept {
    vr::IVRDriverLog* log = vr::VRDriverLog();
    if (log != nullptr) {
        char buffer[320];
        std::snprintf(buffer, sizeof(buffer), "[tapis] %s\n", line);
        log->Log(buffer);
    }
}

void hook_log_sink(void*, const char* line) noexcept {
    driver_log(line);
}

// --- Settings --------------------------------------------------------------------------------

class VrSettingsSource final : public SettingsSource {
public:
    bool get_string(const char* key, char* out, std::size_t size) override {
        vr::IVRSettings* settings = vr::VRSettings();
        if (settings == nullptr || size == 0) {
            return false;
        }
        vr::EVRSettingsError error = vr::VRSettingsError_None;
        settings->GetString(kSettingsSection, key, out, static_cast<std::uint32_t>(size), &error);
        return error == vr::VRSettingsError_None;
    }
    bool get_double(const char* key, double& out) override {
        vr::IVRSettings* settings = vr::VRSettings();
        if (settings == nullptr) {
            return false;
        }
        vr::EVRSettingsError error = vr::VRSettingsError_None;
        const float value = settings->GetFloat(kSettingsSection, key, &error);
        if (error != vr::VRSettingsError_None) {
            return false;
        }
        out = static_cast<double>(value);
        return true;
    }
    bool get_int(const char* key, std::int32_t& out) override {
        vr::IVRSettings* settings = vr::VRSettings();
        if (settings == nullptr) {
            return false;
        }
        vr::EVRSettingsError error = vr::VRSettingsError_None;
        const std::int32_t value = settings->GetInt32(kSettingsSection, key, &error);
        if (error != vr::VRSettingsError_None) {
            return false;
        }
        out = value;
        return true;
    }
    bool get_bool(const char* key, bool& out) override {
        vr::IVRSettings* settings = vr::VRSettings();
        if (settings == nullptr) {
            return false;
        }
        vr::EVRSettingsError error = vr::VRSettingsError_None;
        const bool value = settings->GetBool(kSettingsSection, key, &error);
        if (error != vr::VRSettingsError_None) {
            return false;
        }
        out = value;
        return true;
    }
};

// --- Shared state ----------------------------------------------------------------------------

DriverSettings g_settings{};
treadmill::Pipeline g_pipeline;     // large fixed buffers: static storage
std::mutex g_pipeline_mutex;        // ingest()/output()/stats, per the pipeline contract
treadmill::UdpReceiver g_receiver;  // owned by the receiver thread
std::atomic<bool> g_running{false};
PlatformThread g_receiver_thread;
PlatformThread g_republish_thread;

// Game profile received from the ESP32 over TC01 (SWR050). Guarded by g_pipeline_mutex. While
// no profile is active for the current UD01 session, the steamvr.vrsettings values apply. The
// profile only carries values: injection_enabled stays local, so it can never enable injection.
struct GameOverride {
    bool active = false;
    std::uint32_t generation = 0;
    double full_scale_deg_per_s = 0.0;
    double max_injection = 1.0;
    SprintConfig sprint{};
    std::uint64_t version = 0; // +1 per change, read by the republish thread for the sprint
};
GameOverride g_game;
treadmill::config::ConfigLink g_config_link; // receiver thread only
std::uint64_t g_sprint_version = 0;          // republish thread only

// Injection with the profile in force. Caller holds g_pipeline_mutex (for g_game).
double injection_with_game(bool stop, std::int32_t speed) noexcept {
    if (!g_game.active) {
        return injection_from_output(g_settings.injector, stop, speed);
    }
    InjectorConfig config{};
    config.enabled = g_settings.injector.enabled; // local switch, never from the ESP32
    config.direction = g_settings.injector.direction;
    config.full_scale_deg_per_s = g_game.full_scale_deg_per_s;
    config.max_injection = g_game.max_injection;
    return injection_from_output(config, stop, speed);
}

// Sprint: evaluated by the republish thread only; published for the hooks with a timestamp, so
// that a stalled republish thread can never leave the click pressed (50 ms freshness).
SprintController g_sprint;
std::atomic<bool> g_sprint_press{false};
std::atomic<std::uint64_t> g_sprint_stamp_us{0};
constexpr std::uint64_t kSprintFreshUs = 50000;

// Injection right now, for the hooks and the republish thread. Stop is read first, lock-free.
double injection_now(void*) noexcept {
    if (g_pipeline.stop_requested()) {
        return 0.0;
    }
    std::lock_guard<std::mutex> lock(g_pipeline_mutex);
    const std::int32_t speed = g_pipeline.output(treadmill::monotonic_now_us()).angular_mdeg_per_s;
    // Stop read again after the speed: a stop raised meanwhile still wins.
    return injection_with_game(g_pipeline.stop_requested(), speed);
}

bool stop_flag(void*) noexcept {
    return g_pipeline.stop_requested();
}

bool click_now(void*) noexcept {
    if (g_pipeline.stop_requested()) {
        return false;
    }
    const std::uint64_t stamp = g_sprint_stamp_us.load(std::memory_order_acquire);
    const std::uint64_t now = treadmill::monotonic_now_us();
    if (stamp == 0 || now < stamp || now - stamp > kSprintFreshUs) {
        return false;
    }
    return g_sprint_press.load(std::memory_order_acquire) && !g_pipeline.stop_requested();
}

// Republish thread: sprint state from the D-21 output, only while the injection is non-zero.
void update_sprint() noexcept {
    const std::uint64_t now = treadmill::monotonic_now_us();
    const bool stop = g_pipeline.stop_requested();
    std::int32_t speed = 0;
    bool injecting = false;
    {
        std::lock_guard<std::mutex> lock(g_pipeline_mutex);
        speed = g_pipeline.output(now).angular_mdeg_per_s;
        injecting = injection_with_game(stop, speed) != 0.0;
        if (g_game.version != g_sprint_version) {
            g_sprint_version = g_game.version; // a new profile only lands at a stop (SWR050)
            g_sprint.configure(g_game.active ? g_game.sprint : g_settings.sprint);
        }
    }
    const double forward = (g_settings.injector.direction < 0 ? -1.0 : 1.0) * static_cast<double>(speed) / 1000.0;
    const bool press = g_sprint.update(now, stop || !injecting, forward);
    g_sprint_press.store(press, std::memory_order_release);
    g_sprint_stamp_us.store(now, std::memory_order_release);
}

HandRole resolve_role(void*, vr::PropertyContainerHandle_t container) noexcept {
    vr::CVRPropertyHelpers* properties = vr::VRProperties();
    if (properties == nullptr) {
        return HandRole::Invalid;
    }
    vr::ETrackedPropertyError error = vr::TrackedProp_Success;
    const std::int32_t role = properties->GetInt32Property(container, vr::Prop_ControllerRoleHint_Int32, &error);
    if (error != vr::TrackedProp_Success) {
        return HandRole::Invalid;
    }
    switch (role) {
    case vr::TrackedControllerRole_LeftHand:
        return HandRole::LeftHand;
    case vr::TrackedControllerRole_RightHand:
        return HandRole::RightHand;
    case vr::TrackedControllerRole_OptOut:
        return HandRole::OptOut;
    case vr::TrackedControllerRole_Treadmill:
        return HandRole::Treadmill;
    default:
        return HandRole::Invalid;
    }
}

// --- Debug treadmill device (TrackedControllerRole_Treadmill) --------------------------------
// Publishes the injection alone on /input/joystick/y, to check the chain in the SteamVR
// bindings UI or a test application without touching the real controller.

class DebugTreadmillDevice final : public vr::ITrackedDeviceServerDriver {
public:
    vr::EVRInitError Activate(std::uint32_t object_id) override {
        object_id_ = object_id;
        vr::CVRPropertyHelpers* properties = vr::VRProperties();
        const vr::PropertyContainerHandle_t container = properties->TrackedDeviceToPropertyContainer(object_id);
        properties->SetInt32Property(container, vr::Prop_ControllerRoleHint_Int32, vr::TrackedControllerRole_Treadmill);
        properties->SetStringProperty(container, vr::Prop_ModelNumber_String, "treadmill_debug");
        properties->SetStringProperty(container, vr::Prop_ManufacturerName_String, "VR_treadmill");
        properties->SetStringProperty(container, vr::Prop_ControllerType_String, "treadmill_debug");
        properties->SetStringProperty(container, vr::Prop_InputProfilePath_String,
                                      "{00treadmill}/input/treadmill_debug_profile.json");
        vr::IVRDriverInput* input = vr::VRDriverInput();
        (void)input->CreateScalarComponent(container, "/input/joystick/x", &x_, vr::VRScalarType_Absolute,
                                           vr::VRScalarUnits_NormalizedTwoSided);
        (void)input->CreateScalarComponent(container, "/input/joystick/y", &y_, vr::VRScalarType_Absolute,
                                           vr::VRScalarUnits_NormalizedTwoSided);
        active_.store(true, std::memory_order_release);
        vr::VRServerDriverHost()->TrackedDevicePoseUpdated(object_id_, GetPose(), sizeof(vr::DriverPose_t));
        return vr::VRInitError_None;
    }
    void Deactivate() override { active_.store(false, std::memory_order_release); }
    void EnterStandby() override {}
    void* GetComponent(const char*) override { return nullptr; }
    void DebugRequest(const char*, char* response, std::uint32_t size) override {
        if (size > 0) {
            response[0] = '\0';
        }
    }
    vr::DriverPose_t GetPose() override {
        vr::DriverPose_t pose{};
        pose.qWorldFromDriverRotation.w = 1.0;
        pose.qDriverFromHeadRotation.w = 1.0;
        pose.qRotation.w = 1.0;
        pose.poseIsValid = false;
        pose.result = vr::TrackingResult_Running_OutOfRange;
        pose.deviceIsConnected = true;
        return pose;
    }

    // Republish thread.
    void publish(double injection) noexcept {
        if (!active_.load(std::memory_order_acquire)) {
            return;
        }
        vr::IVRDriverInput* input = vr::VRDriverInput();
        (void)input->UpdateScalarComponent(x_, 0.0f, 0.0);
        (void)input->UpdateScalarComponent(y_, combine(0.0f, injection), 0.0);
    }

private:
    std::uint32_t object_id_ = vr::k_unTrackedDeviceIndexInvalid;
    vr::VRInputComponentHandle_t x_ = vr::k_ulInvalidInputComponentHandle;
    vr::VRInputComponentHandle_t y_ = vr::k_ulInvalidInputComponentHandle;
    std::atomic<bool> active_{false};
};

DebugTreadmillDevice g_debug_device;

// --- Threads ---------------------------------------------------------------------------------

void datagram_sink(void*, const std::uint8_t* data, std::size_t size, std::uint64_t arrival_us) noexcept {
    std::lock_guard<std::mutex> lock(g_pipeline_mutex);
    (void)g_pipeline.ingest(data, size, arrival_us);
}

// --- TC01 game profile ------------------------------------------------------------------------

const char* verdict_text(treadmill::config::Verdict v) noexcept {
    switch (v) {
    case treadmill::config::Verdict::Applied:
        return "applique";
    case treadmill::config::Verdict::DeferredInMotion:
        return "differe : joueur en mouvement, application au prochain arret";
    case treadmill::config::Verdict::RejectedBounds:
        return "refuse : valeur hors bornes, profil precedent conserve";
    case treadmill::config::Verdict::UnknownSchema:
        return "refuse : schema inconnu, profil precedent conserve";
    }
    return "?";
}

// Copies the link's active profile into g_game (receiver thread) and logs it.
void refresh_game() noexcept {
    GameOverride next{};
    if (g_config_link.has_active()) {
        const treadmill::config::GameProfile& p = g_config_link.active();
        next.active = true;
        next.generation = p.generation;
        next.full_scale_deg_per_s = static_cast<double>(p.stick_full_scale_mdeg_per_s) / 1000.0;
        next.max_injection = static_cast<double>(p.max_injection_permille) / 1000.0;
        next.sprint.enabled = p.sprint_enabled && p.sprint_threshold_mdeg_per_s > 0;
        next.sprint.threshold_deg_per_s = static_cast<double>(p.sprint_threshold_mdeg_per_s) / 1000.0;
        next.sprint.hysteresis_deg_per_s = static_cast<double>(p.sprint_hysteresis_mdeg_per_s) / 1000.0;
        next.sprint.mode = p.sprint_mode == 1 ? SprintMode::Hold : SprintMode::Pulse;
        next.sprint.pulse_us = p.sprint_pulse_ms != 0 ? static_cast<std::uint64_t>(p.sprint_pulse_ms) * 1000u : 100000u;
    }
    {
        std::lock_guard<std::mutex> lock(g_pipeline_mutex);
        if (next.active == g_game.active && next.generation == g_game.generation) {
            return;
        }
        next.version = g_game.version + 1;
        g_game = next;
    }
    char line[240];
    if (next.active) {
        std::snprintf(line, sizeof(line),
                      "profil ESP32 %u en vigueur : pleine echelle %.1f deg/s, injection max %.2f, sprint %s "
                      "(seuil %.1f deg/s, relache sous %.1f deg/s, %s)",
                      next.generation, next.full_scale_deg_per_s, next.max_injection,
                      next.sprint.enabled ? "actif" : "inactif", next.sprint.threshold_deg_per_s,
                      next.sprint.threshold_deg_per_s - next.sprint.hysteresis_deg_per_s, to_string(next.sprint.mode));
    } else {
        std::snprintf(line, sizeof(line), "aucun profil ESP32 pour cette session : reglages steamvr.vrsettings");
    }
    driver_log(line);
}

void step_config_link() noexcept {
    const std::uint64_t now = treadmill::monotonic_now_us();
    treadmill::config::LinkInputs in{};
    in.now_us = now;
    {
        std::lock_guard<std::mutex> lock(g_pipeline_mutex);
        in.session_known = g_pipeline.has_session();
        in.session = g_pipeline.session();
        in.in_motion = g_pipeline.output(now).angular_mdeg_per_s != 0;
    }
    treadmill::config::LinkReport report{};
    g_config_link.step(in, report);
    bool changed = false;
    char line[160];
    for (std::size_t i = 0; i < report.count; ++i) {
        switch (report.events[i]) {
        case treadmill::config::LinkEvent::Connected:
            driver_log("canal de configuration TC01 connecte (TCP 8083)");
            break;
        case treadmill::config::LinkEvent::Disconnected:
            driver_log("canal de configuration TC01 perdu : profil en vigueur conserve, nouvel essai");
            break;
        case treadmill::config::LinkEvent::ProfileAcked:
            std::snprintf(line, sizeof(line), "profil ESP32 %u %s", report.acks[i].generation,
                          verdict_text(report.acks[i].verdict));
            driver_log(line);
            changed = true;
            break;
        case treadmill::config::LinkEvent::DeferredApplied:
            std::snprintf(line, sizeof(line), "profil ESP32 %u applique a l'arret", report.acks[i].generation);
            driver_log(line);
            changed = true;
            break;
        case treadmill::config::LinkEvent::SessionReset:
            changed = true;
            break;
        case treadmill::config::LinkEvent::None:
            break;
        }
    }
    if (changed) {
        refresh_game();
    }
}

void receiver_main(void*) noexcept {
    treadmill::UdpReceiverConfig config{};
    config.host_ipv4 = g_settings.host_ipv4;
    config.local_port = g_settings.local_port;
    std::uint64_t next_open_us = 0;
    while (g_running.load(std::memory_order_acquire)) {
        if (!g_receiver.is_open()) {
            const std::uint64_t now = treadmill::monotonic_now_us();
            if (now < next_open_us) {
                treadmill::sleep_us(10000u);
                continue;
            }
            const treadmill::UdpError error = g_receiver.open(config, &treadmill::monotonic_now_us);
            if (error != treadmill::UdpError::None) {
                char line[96];
                std::snprintf(line, sizeof(line), "ouverture UDP impossible (%s), nouvel essai dans 1 s",
                              treadmill::to_string(error));
                driver_log(line);
                next_open_us = now + 1000000u;
                continue;
            }
            driver_log("recepteur UDP ouvert, abonnement US01 envoye");
        }
        // Bounded wait so that shutdown and the 1 s renewal are never delayed long.
        (void)g_receiver.wait_readable(5000u);
        (void)g_receiver.poll(&datagram_sink, nullptr);
        step_config_link();
    }
    g_config_link.close();
    g_receiver.close();
}

void log_status(std::uint64_t now) noexcept {
    treadmill::PipelineOutput out{};
    treadmill::PipelineStats stats{};
    {
        std::lock_guard<std::mutex> lock(g_pipeline_mutex);
        out = g_pipeline.output(now);
        stats = g_pipeline.stats();
    }
    const InputHookStats hook = input_hook_stats();
    char line[300];
    std::snprintf(line, sizeof(line),
                  "etat %s, %.1f deg/s, arret %s, mesures %llu, perimees %llu, cibles liees %llu, "
                  "mises a jour physiques %llu, republications %llu, erreurs %llu, composants candidats perdus %llu",
                  treadmill::to_string(out.state), static_cast<double>(out.angular_mdeg_per_s) / 1000.0,
                  g_pipeline.stop_requested() ? "oui" : "non", static_cast<unsigned long long>(stats.measurements),
                  static_cast<unsigned long long>(stats.stale),
                  static_cast<unsigned long long>(hook.injector.targets_bound),
                  static_cast<unsigned long long>(hook.injector.physical_updates),
                  static_cast<unsigned long long>(hook.injector.republished),
                  static_cast<unsigned long long>(hook.republish_errors),
                  static_cast<unsigned long long>(hook.injector.components_dropped));
    driver_log(line);
}

void republish_main(void*) noexcept {
    PrecisionSleeper sleeper;
    sleeper.open();
    if (!sleeper.high_resolution()) {
        driver_log("minuterie haute resolution indisponible : cadence limitee par Sleep()");
    }
    const std::uint64_t period_us = 1000000u / g_settings.republish_hz;
    std::uint64_t next = treadmill::monotonic_now_us();
    std::uint64_t next_status = next + 10000000u;
    while (g_running.load(std::memory_order_acquire)) {
        if (g_settings.injector.track_click) {
            update_sprint();
        }
        input_hook_tick();
        if (g_settings.debug_device) {
            g_debug_device.publish(injection_now(nullptr));
        }
        const std::uint64_t now = treadmill::monotonic_now_us();
        if (now >= next_status) {
            log_status(now);
            next_status = now + 10000000u;
        }
        next += period_us;
        if (next <= now) {
            next = now + period_us; // late: do not burst to catch up
        }
        sleeper.sleep_us(static_cast<std::uint32_t>(next - now));
    }
    sleeper.close();
}

// --- Provider --------------------------------------------------------------------------------

class TreadmillProvider final : public vr::IServerTrackedDeviceProvider {
public:
    vr::EVRInitError Init(vr::IVRDriverContext* context) override {
        VR_INIT_SERVER_DRIVER_CONTEXT(context);

        VrSettingsSource source;
        SettingsDiagnostics diagnostics;
        g_settings = load_settings(source, diagnostics);
        for (std::size_t i = 0; i < diagnostics.count; ++i) {
            driver_log(diagnostics.messages[i]);
        }

        g_sprint.configure(g_settings.sprint);
        if (g_settings.receiver_enabled) {
            // The ESP32 may enable the sprint later through its profile: track the click from
            // the start (a click that is never pressed republishes the physical value only).
            g_settings.injector.track_click = true;
            g_config_link.configure(g_settings.host_ipv4);
        }
        if (g_settings.sprint.enabled) {
            char sprint_line[160];
            std::snprintf(sprint_line, sizeof(sprint_line), "sprint : seuil %.1f deg/s, mode %s",
                          g_settings.sprint.threshold_deg_per_s, to_string(g_settings.sprint.mode));
            driver_log(sprint_line);
        }

        treadmill::PipelineConfig pipeline_config{};
        pipeline_config.roller_diameter_mm = g_settings.roller_diameter_mm;
        if (!g_pipeline.init(pipeline_config)) {
            driver_log("profil de rotation refuse par rotation_core : driver inactif");
            return vr::VRInitError_Driver_Failed;
        }

        InputHookCallbacks callbacks{};
        callbacks.injection = &injection_now;
        callbacks.stop = &stop_flag;
        callbacks.click = &click_now;
        callbacks.role = &resolve_role;
        callbacks.log = &hook_log_sink;
        callbacks.log_components = g_settings.log_components;
        if (!input_hook_configure(g_settings.injector, callbacks)) {
            driver_log("interception precedente non dechargee proprement : driver inactif");
            return vr::VRInitError_Driver_Failed;
        }

        // Every IVRDriverInput version the runtime serves: each may be a distinct class.
        static const char* const kVersions[] = {"IVRDriverInput_005", "IVRDriverInput_004", "IVRDriverInput_003",
                                                "IVRDriverInput_002", "IVRDriverInput_001"};
        vr::IVRDriverInput* interfaces[5] = {};
        for (std::size_t i = 0; i < 5; ++i) {
            vr::EVRInitError error = vr::VRInitError_None;
            interfaces[i] = static_cast<vr::IVRDriverInput*>(context->GetGenericInterface(kVersions[i], &error));
            if (error != vr::VRInitError_None) {
                interfaces[i] = nullptr;
            }
        }
        const std::uint32_t patched = input_hook_install(interfaces, 5);
        char line[200];
        std::snprintf(line, sizeof(line),
                      "%u table(s) IVRDriverInput interceptee(s) ; injection %s, pleine echelle %.1f deg/s, "
                      "main %s, %zu axe(s), %u Hz",
                      patched, g_settings.injector.enabled ? "active" : "desactivee",
                      g_settings.injector.full_scale_deg_per_s, to_string(g_settings.injector.target_role),
                      g_settings.injector.axis_path_count, g_settings.republish_hz);
        driver_log(line);
        for (std::size_t i = 0; i < g_settings.injector.axis_path_count; ++i) {
            std::snprintf(line, sizeof(line), "axe cible : %s", g_settings.injector.axis_paths[i].data());
            driver_log(line);
        }
        if (patched == 0) {
            driver_log("aucune table interceptee : injection impossible (mode debug seul)");
        }

        if (g_settings.debug_device) {
            if (!vr::VRServerDriverHost()->TrackedDeviceAdded("treadmill_debug_0001", vr::TrackedDeviceClass_Controller,
                                                              &g_debug_device)) {
                driver_log("peripherique tapis de debug refuse par SteamVR");
            }
        }

        g_running.store(true, std::memory_order_release);
        if (g_settings.receiver_enabled && !g_receiver_thread.start(&receiver_main, nullptr)) {
            driver_log("thread de reception non demarre : vitesse nulle");
        }
        if (!g_republish_thread.start(&republish_main, nullptr)) {
            driver_log("thread de republication non demarre : injection seulement sur les mises a jour physiques");
        }
        return vr::VRInitError_None;
    }

    void Cleanup() override {
        // Stop first: from here every hook and tick computes an injection of exactly 0.
        g_pipeline.set_stop(treadmill::monotonic_now_us(), true);
        g_running.store(false, std::memory_order_release);
        g_republish_thread.join();
        g_receiver_thread.join();
        if (!input_hook_uninstall(500000u)) {
            driver_log("restauration des tables incomplete ou appels en cours au dechargement");
        }
        VR_CLEANUP_SERVER_DRIVER_CONTEXT();
    }

    const char* const* GetInterfaceVersions() override { return vr::k_InterfaceVersions; }
    void RunFrame() override {
        vr::VREvent_t event{};
        while (vr::VRServerDriverHost()->PollNextEvent(&event, sizeof(event))) {
        }
    }
    bool ShouldBlockStandbyMode() override { return false; }
    void EnterStandby() override { g_pipeline.set_stop(treadmill::monotonic_now_us(), true); }
    void LeaveStandby() override { g_pipeline.set_stop(treadmill::monotonic_now_us(), false); }
};

TreadmillProvider g_provider;

} // namespace
} // namespace treadmill_driver

TREADMILL_DRIVER_EXPORT void* HmdDriverFactory(const char* interface_name, int* return_code) {
    if (std::strcmp(vr::IServerTrackedDeviceProvider_Version, interface_name) == 0) {
        return &treadmill_driver::g_provider;
    }
    if (return_code != nullptr) {
        *return_code = vr::VRInitError_Init_InterfaceNotFound;
    }
    return nullptr;
}
