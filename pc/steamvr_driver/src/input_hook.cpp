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
using CreateBooleanFn = vr::EVRInputError (*)(vr::IVRDriverInput* self, vr::PropertyContainerHandle_t container,
                                              const char* name, vr::VRInputComponentHandle_t* handle);
using UpdateBooleanFn = vr::EVRInputError (*)(vr::IVRDriverInput* self, vr::VRInputComponentHandle_t component,
                                              bool value, double time_offset);

constexpr std::size_t kMaxVtables = 8;

struct PatchedVtable {
    void** vtable = nullptr;
    std::array<VtableSlotPatch, kHookedSlotCount> slots{}; // index = vtable slot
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
// Role resolution schedule, used by the republish thread only (reset by configure).
std::uint64_t g_next_pending_us = 0;
std::uint64_t g_next_full_us = 0;

thread_local int t_hook_depth = 0; // static TLS: nested hook calls on this thread

struct DepthGuard {
    DepthGuard() noexcept { ++t_hook_depth; }
    ~DepthGuard() { --t_hook_depth; }
    DepthGuard(const DepthGuard&) = delete;
    DepthGuard& operator=(const DepthGuard&) = delete;
};

bool stop_now() noexcept {
    return g_callbacks.stop != nullptr && g_callbacks.stop(g_callbacks.stop_context);
}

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

bool current_click() noexcept {
    if (g_callbacks.click == nullptr) {
        return false;
    }
    return g_callbacks.click(g_callbacks.click_context);
}

void log_line(const char* line) noexcept {
    if (g_callbacks.log != nullptr) {
        g_callbacks.log(g_callbacks.log_context, line);
    }
}

void record_created(vr::IVRDriverInput* self, vr::PropertyContainerHandle_t container, const char* name,
                    vr::VRInputComponentHandle_t handle, bool boolean) noexcept {
    bool target = false;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_injector.on_component_created(reinterpret_cast<std::uintptr_t>(self), container, name, handle, boolean);
        target = g_injector.is_target(handle);
    }
    if (g_callbacks.log_components) {
        char line[256];
        std::snprintf(line, sizeof(line), "composant %s cree : conteneur %llu, %s, poignee %llu%s",
                      boolean ? "booleen" : "scalaire", static_cast<unsigned long long>(container),
                      name != nullptr ? name : "(null)", static_cast<unsigned long long>(handle),
                      target ? " [cible]" : "");
        log_line(line);
    }
}

vr::EVRInputError hooked_create_boolean(vr::IVRDriverInput* self, vr::PropertyContainerHandle_t container,
                                        const char* name, vr::VRInputComponentHandle_t* handle) {
    InflightGuard guard;
    const PatchedVtable* table = table_for(self);
    if (table == nullptr || table->slots[kCreateBooleanSlot].original == nullptr) {
        return vr::VRInputError_InvalidParam; // unreachable: only patched vtables point here
    }
    const auto original = reinterpret_cast<CreateBooleanFn>(table->slots[kCreateBooleanSlot].original);
    const bool nested = t_hook_depth > 0;
    DepthGuard depth;
    const vr::EVRInputError result = original(self, container, name, handle);
    if (!nested && result == vr::VRInputError_None && handle != nullptr) {
        record_created(self, container, name, *handle, true);
    }
    return result;
}

vr::EVRInputError hooked_update_boolean(vr::IVRDriverInput* self, vr::VRInputComponentHandle_t component,
                                        bool value, double time_offset) {
    InflightGuard guard;
    const PatchedVtable* table = table_for(self);
    if (table == nullptr || table->slots[kUpdateBooleanSlot].original == nullptr) {
        return vr::VRInputError_InvalidParam;
    }
    const auto original = reinterpret_cast<UpdateBooleanFn>(table->slots[kUpdateBooleanSlot].original);
    if (t_hook_depth > 0) {
        return original(self, component, value, time_offset);
    }
    DepthGuard depth;
    const double injection = current_injection();
    const bool click = current_click();
    bool forwarded = value;
    bool target = false;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        forwarded = g_injector.on_physical_update_bool(component, value, injection, click);
        target = g_injector.is_target(component);
    }
    // Same stop re-check as the axis: during a stop, touch and click are the player's own.
    if (target && stop_now()) {
        forwarded = value;
    }
    return original(self, component, forwarded, time_offset);
}

vr::EVRInputError hooked_create_scalar(vr::IVRDriverInput* self, vr::PropertyContainerHandle_t container,
                                       const char* name, vr::VRInputComponentHandle_t* handle,
                                       vr::EVRScalarType type, vr::EVRScalarUnits units) {
    InflightGuard guard;
    const PatchedVtable* table = table_for(self);
    if (table == nullptr || table->slots[kCreateScalarSlot].original == nullptr) {
        return vr::VRInputError_InvalidParam; // unreachable: only patched vtables point here
    }
    const auto original = reinterpret_cast<CreateScalarFn>(table->slots[kCreateScalarSlot].original);
    const bool nested = t_hook_depth > 0;
    DepthGuard depth;
    const vr::EVRInputError result = original(self, container, name, handle, type, units);
    if (!nested && result == vr::VRInputError_None && handle != nullptr) {
        record_created(self, container, name, *handle, false);
    }
    return result;
}

vr::EVRInputError hooked_update_scalar(vr::IVRDriverInput* self, vr::VRInputComponentHandle_t component,
                                       float value, double time_offset) {
    InflightGuard guard;
    const PatchedVtable* table = table_for(self);
    if (table == nullptr || table->slots[kUpdateScalarSlot].original == nullptr) {
        return vr::VRInputError_InvalidParam;
    }
    const auto original = reinterpret_cast<UpdateScalarFn>(table->slots[kUpdateScalarSlot].original);
    if (t_hook_depth > 0) {
        return original(self, component, value, time_offset); // nested: already handled outside
    }
    DepthGuard depth;
    // Injection computed now (D-21 state at this instant, stop read first by the source).
    const double injection = current_injection();
    float forwarded = value;
    bool target = false;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        forwarded = g_injector.on_physical_update(component, value, injection);
        target = g_injector.is_target(component);
    }
    // Stop read again just before forwarding: a stop raised while this thread was preempted
    // since the injection was computed still wins. What remains is the window between this load
    // and the store inside SteamVR; the next tick (one period) rewrites the bare value.
    if (target && stop_now()) {
        forwarded = combine(value, 0.0);
    }
    return original(self, component, forwarded, time_offset);
}

void republish(const RepublishBatch& batch) noexcept {
    // Our own writes: if the original forwards to another patched vtable, that hook must pass
    // the value through instead of taking it for a physical value.
    DepthGuard depth;
    for (std::size_t i = 0; i < batch.count; ++i) {
        const RepublishCommand& command = batch.commands[i];
        auto* self = reinterpret_cast<vr::IVRDriverInput*>(command.owner);
        const PatchedVtable* table = self != nullptr ? table_for(self) : nullptr;
        const std::size_t slot = command.boolean ? kUpdateBooleanSlot : kUpdateScalarSlot;
        if (table == nullptr || table->slots[slot].original == nullptr) {
            g_republish_errors.fetch_add(1, std::memory_order_relaxed);
            continue;
        }
        // A stop raised since tick() computed the batch wins (same re-check as the hook).
        const float value = stop_now() ? command.physical : command.value;
        vr::EVRInputError result = vr::VRInputError_None;
        if (command.boolean) {
            const auto original = reinterpret_cast<UpdateBooleanFn>(table->slots[slot].original);
            result = original(self, command.handle, value != 0.0f, 0.0);
        } else {
            const auto original = reinterpret_cast<UpdateScalarFn>(table->slots[slot].original);
            result = original(self, command.handle, value, 0.0);
        }
        if (result != vr::VRInputError_None) {
            g_republish_errors.fetch_add(1, std::memory_order_relaxed);
        }
    }
}

} // namespace

bool input_hook_configure(const InjectorConfig& config, const InputHookCallbacks& callbacks) noexcept {
    if (g_table_count.load(std::memory_order_acquire) != 0) {
        // Hooks installed, or a previous uninstall could not drain them: g_callbacks is read
        // without a lock by the hooks and must not change under them.
        return false;
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    g_injector.configure(config);
    g_callbacks = callbacks;
    g_next_pending_us = 0;
    g_next_full_us = 0;
    return true;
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
        // Prepare the complete entry before any slot points to a hook: the hooks only read
        // entries below g_table_count, published with release ordering.
        PatchedVtable& entry = g_tables[n];
        entry = PatchedVtable{};
        entry.vtable = vtable;
        void* const replacements[kHookedSlotCount] = {
            reinterpret_cast<void*>(&hooked_create_boolean), reinterpret_cast<void*>(&hooked_update_boolean),
            reinterpret_cast<void*>(&hooked_create_scalar), reinterpret_cast<void*>(&hooked_update_scalar)};
        bool ours = false;
        for (std::size_t k = 0; k < kHookedSlotCount; ++k) {
            entry.slots[k].slot = vtable + k;
            entry.slots[k].original = vtable[k];
            entry.slots[k].replacement = replacements[k];
            ours = ours || entry.slots[k].original == replacements[k];
        }
        if (ours) {
            continue; // already ours (should not happen: duplicates are skipped above)
        }
        g_table_count.store(n + 1, std::memory_order_release);
        bool all_ok = true;
        for (std::size_t k = 0; k < kHookedSlotCount && all_ok; ++k) {
            VtableSlotPatch patch{};
            all_ok = patch_vtable_slot(vtable, k, replacements[k], patch);
            // Same original as recorded above; only the installed flag (never read by the
            // hooks) changes.
            entry.slots[k].installed = patch.installed;
        }
        if (all_ok) {
            ++patched;
        } else {
            // Partial patch: undo so that the hooks never see half a table.
            for (VtableSlotPatch& slot_patch : entry.slots) {
                (void)restore_vtable_slot(slot_patch);
            }
        }
    }
    return patched;
}

void input_hook_tick() noexcept {
    // 1. Roles, resolved outside the lock: pending containers every 100 ms, every candidate
    //    container every second (hands can be reassigned).
    std::uint64_t& next_pending_us = g_next_pending_us;
    std::uint64_t& next_full_us = g_next_full_us;
    const std::uint64_t now = treadmill::monotonic_now_us();
    std::array<std::uint64_t, kMaxComponents> pending{};
    std::size_t pending_count = 0;
    if (now >= next_full_us || now >= next_pending_us) {
        const bool full = now >= next_full_us;
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            pending_count = full ? g_injector.candidate_containers(pending.data(), pending.size())
                                 : g_injector.pending_role_containers(pending.data(), pending.size());
        }
        next_pending_us = now + 100000u;
        if (full) {
            next_full_us = now + 1000000u;
        }
    }
    if (pending_count > 0 && g_callbacks.role != nullptr) {
        for (std::size_t i = 0; i < pending_count; ++i) {
            const HandRole role = g_callbacks.role(g_callbacks.role_context, pending[i]);
            if (role == HandRole::Invalid) {
                continue;
            }
            bool changed = false;
            bool newly_targeted = false;
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                const std::size_t before = g_injector.target_count();
                const std::uint64_t bound_before = g_injector.stats().targets_bound;
                g_injector.set_container_role(pending[i], role);
                newly_targeted = g_injector.stats().targets_bound > bound_before;
                changed = newly_targeted || g_injector.target_count() != before;
            }
            if (changed && g_callbacks.log_components) {
                char line[160];
                std::snprintf(line, sizeof(line), "conteneur %llu : main %s%s",
                              static_cast<unsigned long long>(pending[i]), to_string(role),
                              newly_targeted ? ", axe du stick cible" : ", n'est plus cible");
                log_line(line);
            }
        }
    }

    // 2. Republish at our own cadence.
    const double injection = current_injection();
    const bool click = current_click();
    RepublishBatch batch{};
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_injector.tick(injection, batch, click);
    }
    republish(batch);
}

bool input_hook_uninstall(std::uint32_t timeout_us) noexcept {
    // 1. No new hook call can start once the slots hold the originals again.
    bool restored = true;
    const std::uint32_t count = g_table_count.load(std::memory_order_acquire);
    for (std::uint32_t i = 0; i < count; ++i) {
        for (VtableSlotPatch& slot_patch : g_tables[i].slots) {
            restored = restore_vtable_slot(slot_patch) && restored;
        }
    }
    // 2. Calls already inside a hook finish (they may still publish a sum).
    const std::uint64_t start = treadmill::monotonic_now_us();
    bool drained = true;
    while (g_inflight.load(std::memory_order_acquire) != 0) {
        if (treadmill::monotonic_now_us() - start > timeout_us) {
            drained = false;
            break;
        }
        treadmill::sleep_us(1000u);
    }
    // 3. Only now the player's bare stick value, through the originals: nothing of ours can
    //    overwrite it afterwards. If the controller driver published a newer physical value
    //    between steps 1 and 3, this rewrites the slightly older one we stored (no injection);
    //    its next update corrects it.
    RepublishBatch batch{};
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_injector.neutral(batch);
    }
    republish(batch);
    if (restored && drained) {
        // A later install (driver re-initialised) patches again from a clean table.
        g_table_count.store(0, std::memory_order_release);
    }
    return restored && drained;
}

InputHookStats input_hook_stats() noexcept {
    InputHookStats stats{};
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        stats.injector = g_injector.stats();
    }
    const std::uint32_t count = g_table_count.load(std::memory_order_acquire);
    for (std::uint32_t i = 0; i < count; ++i) {
        if (g_tables[i].slots[kUpdateScalarSlot].installed) {
            ++stats.vtables_patched;
        }
    }
    stats.republish_errors = g_republish_errors.load(std::memory_order_relaxed);
    return stats;
}

} // namespace treadmill_driver
