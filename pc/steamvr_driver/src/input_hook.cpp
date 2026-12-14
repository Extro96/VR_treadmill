#include "input_hook.hpp"

#include <array>
#include <atomic>
#include <cstdio>
#include <mutex>

#include "treadmill/clock.hpp"
#include "treadmill_driver/driver_settings.hpp"
#include "treadmill_driver/vtable_patch.hpp"

namespace treadmill_driver {
namespace {

using CreateScalarFn = vr::EVRInputError (*)(vr::IVRDriverInput* self, vr::PropertyContainerHandle_t container,
                                             const char* name, vr::VRInputComponentHandle_t* handle,
                                             vr::EVRScalarType type, vr::EVRScalarUnits units);
using UpdateScalarFn = vr::EVRInputError (*)(vr::IVRDriverInput* self, vr::VRInputComponentHandle_t component,
                                             float value, double time_offset);

constexpr std::size_t kMaxVtables = 8;

struct PatchedVtable {
    void** vtable = nullptr;
    VtableSlotPatch create{};
    VtableSlotPatch update{};
};

// Static storage, no allocation. g_tables is written only by install/uninstall (driver Init and
// Cleanup, before any hook can run / after the hooks are removed), then read by the hooks.
std::array<PatchedVtable, kMaxVtables> g_tables{};
std::atomic<std::uint32_t> g_table_count{0};
std::atomic<std::int32_t> g_inflight{0};
std::atomic<std::uint64_t> g_republish_errors{0};

std::mutex g_mutex; // guards g_injector only
StickInjector g_injector;
InputHookCallbacks g_callbacks{};

struct InflightGuard {
    InflightGuard() noexcept { g_inflight.fetch_add(1, std::memory_order_acq_rel); }
    ~InflightGuard() { g_inflight.fetch_sub(1, std::memory_order_acq_rel); }
    InflightGuard(const InflightGuard&) = delete;
    InflightGuard& operator=(const InflightGuard&) = delete;
};

const PatchedVtable* table_for(const void* self) noexcept {
    void** const vtable = vtable_of(self);
    const std::uint32_t count = g_table_count.load(std::memory_order_acquire);
    for (std::uint32_t i = 0; i < count; ++i) {
        if (g_tables[i].vtable == vtable) {
            return &g_tables[i];
        }
    }
    return nullptr;
}

double current_injection() noexcept {
    if (g_callbacks.injection == nullptr) {
        return 0.0;
    }
    return g_callbacks.injection(g_callbacks.injection_context);
}

void log_line(const char* line) noexcept {
    if (g_callbacks.log != nullptr) {
        g_callbacks.log(g_callbacks.log_context, line);
    }
}

vr::EVRInputError hooked_create_scalar(vr::IVRDriverInput* self, vr::PropertyContainerHandle_t container,
                                       const char* name, vr::VRInputComponentHandle_t* handle,
                                       vr::EVRScalarType type, vr::EVRScalarUnits units) {
    InflightGuard guard;
    const PatchedVtable* table = table_for(self);
    if (table == nullptr || table->create.original == nullptr) {
        return vr::VRInputError_InvalidParam; // unreachable: only patched vtables point here
    }
    const auto original = reinterpret_cast<CreateScalarFn>(table->create.original);
    const vr::EVRInputError result = original(self, container, name, handle, type, units);
    if (result == vr::VRInputError_None && handle != nullptr) {
        bool target = false;
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            g_injector.on_component_created(reinterpret_cast<std::uintptr_t>(self), container, name, *handle);
            target = g_injector.is_target(*handle);
        }
        if (g_callbacks.log_components) {
            char line[256];
            std::snprintf(line, sizeof(line), "composant scalaire cree : conteneur %llu, %s, poignee %llu%s",
                          static_cast<unsigned long long>(container), name != nullptr ? name : "(null)",
                          static_cast<unsigned long long>(*handle), target ? " [cible]" : "");
            log_line(line);
        }
    }
    return result;
}

vr::EVRInputError hooked_update_scalar(vr::IVRDriverInput* self, vr::VRInputComponentHandle_t component,
                                       float value, double time_offset) {
    InflightGuard guard;
    const PatchedVtable* table = table_for(self);
    if (table == nullptr || table->update.original == nullptr) {
        return vr::VRInputError_InvalidParam;
    }
    const auto original = reinterpret_cast<UpdateScalarFn>(table->update.original);
    // Injection computed now (D-21 state at this instant, stop read first by the source).
    const double injection = current_injection();
    float forwarded = value;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        forwarded = g_injector.on_physical_update(component, value, injection);
    }
    return original(self, component, forwarded, time_offset);
}

void republish(const RepublishBatch& batch) noexcept {
    for (std::size_t i = 0; i < batch.count; ++i) {
        const RepublishCommand& command = batch.commands[i];
        auto* self = reinterpret_cast<vr::IVRDriverInput*>(command.owner);
        const PatchedVtable* table = self != nullptr ? table_for(self) : nullptr;
        if (table == nullptr || table->update.original == nullptr) {
            g_republish_errors.fetch_add(1, std::memory_order_relaxed);
            continue;
        }
        const auto original = reinterpret_cast<UpdateScalarFn>(table->update.original);
        if (original(self, command.handle, command.value, 0.0) != vr::VRInputError_None) {
            g_republish_errors.fetch_add(1, std::memory_order_relaxed);
        }
    }
}

} // namespace

void input_hook_configure(const InjectorConfig& config, const InputHookCallbacks& callbacks) noexcept {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_injector.configure(config);
    g_callbacks = callbacks;
}

std::uint32_t input_hook_install(vr::IVRDriverInput* const* interfaces, std::size_t count) noexcept {
    std::uint32_t patched = 0;
    for (std::size_t i = 0; i < count; ++i) {
        if (interfaces[i] == nullptr) {
            continue;
        }
        void** const vtable = vtable_of(interfaces[i]);
        std::uint32_t n = g_table_count.load(std::memory_order_acquire);
        bool known = false;
        for (std::uint32_t k = 0; k < n; ++k) {
            known = known || g_tables[k].vtable == vtable;
        }
        if (known || n >= kMaxVtables) {
            continue;
        }
        PatchedVtable& entry = g_tables[n];
        entry = PatchedVtable{};
        entry.vtable = vtable;
        // Originals must be visible before a hook can run: patch only after recording them.
        entry.create.original = vtable[kCreateScalarSlot];
        entry.update.original = vtable[kUpdateScalarSlot];
        g_table_count.store(n + 1, std::memory_order_release);
        VtableSlotPatch create{};
        VtableSlotPatch update{};
        const bool create_ok = patch_vtable_slot(vtable, kCreateScalarSlot,
                                                 reinterpret_cast<void*>(&hooked_create_scalar), create);
        const bool update_ok = patch_vtable_slot(vtable, kUpdateScalarSlot,
                                                 reinterpret_cast<void*>(&hooked_update_scalar), update);
        if (create_ok) {
            entry.create = create;
        }
        if (update_ok) {
            entry.update = update;
        }
        if (create_ok && update_ok) {
            ++patched;
        } else {
            // Partial patch: undo so that the hooks never see half a table.
            (void)restore_vtable_slot(entry.create);
            (void)restore_vtable_slot(entry.update);
            entry.create.installed = false;
            entry.update.installed = false;
        }
    }
    return patched;
}

void input_hook_tick() noexcept {
    // 1. Roles of candidate containers, resolved outside the lock.
    std::array<std::uint64_t, kMaxComponents> pending{};
    std::size_t pending_count = 0;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        pending_count = g_injector.pending_role_containers(pending.data(), pending.size());
    }
    if (pending_count > 0 && g_callbacks.role != nullptr) {
        for (std::size_t i = 0; i < pending_count; ++i) {
            const HandRole role = g_callbacks.role(g_callbacks.role_context, pending[i]);
            if (role == HandRole::Invalid) {
                continue;
            }
            bool newly_targeted = false;
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                const std::size_t before = g_injector.target_count();
                g_injector.set_container_role(pending[i], role);
                newly_targeted = g_injector.target_count() > before;
            }
            if (g_callbacks.log_components) {
                char line[160];
                std::snprintf(line, sizeof(line), "conteneur %llu : main %s%s",
                              static_cast<unsigned long long>(pending[i]), to_string(role),
                              newly_targeted ? ", axe du stick cible" : "");
                log_line(line);
            }
        }
    }

    // 2. Republish at our own cadence.
    const double injection = current_injection();
    RepublishBatch batch{};
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_injector.tick(injection, batch);
    }
    republish(batch);
}

bool input_hook_uninstall(std::uint32_t timeout_us) noexcept {
    RepublishBatch batch{};
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_injector.neutral(batch);
    }
    republish(batch); // the player's own stick value, without injection
    bool restored = true;
    const std::uint32_t count = g_table_count.load(std::memory_order_acquire);
    for (std::uint32_t i = 0; i < count; ++i) {
        restored = restore_vtable_slot(g_tables[i].create) && restored;
        restored = restore_vtable_slot(g_tables[i].update) && restored;
    }
    const std::uint64_t start = treadmill::monotonic_now_us();
    while (g_inflight.load(std::memory_order_acquire) != 0) {
        if (treadmill::monotonic_now_us() - start > timeout_us) {
            return false;
        }
        treadmill::sleep_us(1000u);
    }
    return restored;
}

InputHookStats input_hook_stats() noexcept {
    InputHookStats stats{};
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        stats.injector = g_injector.stats();
    }
    const std::uint32_t count = g_table_count.load(std::memory_order_acquire);
    for (std::uint32_t i = 0; i < count; ++i) {
        if (g_tables[i].update.installed) {
            ++stats.vtables_patched;
        }
    }
    stats.republish_errors = g_republish_errors.load(std::memory_order_relaxed);
    return stats;
}

} // namespace treadmill_driver
