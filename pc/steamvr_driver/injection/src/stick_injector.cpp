#include "treadmill_driver/stick_injector.hpp"

#include <cmath>
#include <cstring>

namespace treadmill_driver {

bool add_axis_path(InjectorConfig& config, const char* path) noexcept {
    if (path == nullptr || config.axis_path_count >= kMaxAxisPaths) {
        return false;
    }
    const std::size_t length = std::strlen(path);
    if (length == 0 || length >= kAxisPathBytes) {
        return false;
    }
    std::array<char, kAxisPathBytes>& slot = config.axis_paths[config.axis_path_count];
    slot.fill('\0');
    std::memcpy(slot.data(), path, length);
    ++config.axis_path_count;
    return true;
}

double injection_from_output(const InjectorConfig& config, bool stop_requested,
                             std::int32_t angular_mdeg_per_s) noexcept {
    // Stop first: nothing else is even looked at.
    if (stop_requested) {
        return 0.0;
    }
    if (!config.enabled || angular_mdeg_per_s == 0) {
        return 0.0;
    }
    const double full_scale = config.full_scale_deg_per_s;
    if (!(full_scale > 0.0) || !std::isfinite(full_scale)) {
        return 0.0; // gain not configured: never invent one
    }
    double cap = config.max_injection;
    if (!(cap > 0.0) || !std::isfinite(cap)) {
        return 0.0;
    }
    if (cap > 1.0) {
        cap = 1.0;
    }
    const double direction = config.direction < 0 ? -1.0 : 1.0;
    double injection = direction * (static_cast<double>(angular_mdeg_per_s) / 1000.0) / full_scale;
    if (injection > cap) {
        injection = cap;
    } else if (injection < -cap) {
        injection = -cap;
    }
    return injection;
}

float combine(float physical, double injection) noexcept {
    double base = std::isfinite(physical) ? static_cast<double>(physical) : 0.0;
    if (base > 1.0) {
        base = 1.0;
    } else if (base < -1.0) {
        base = -1.0;
    }
    double sum = base + (std::isfinite(injection) ? injection : 0.0);
    if (sum > 1.0) {
        sum = 1.0;
    } else if (sum < -1.0) {
        sum = -1.0;
    }
    return static_cast<float>(sum);
}

void StickInjector::configure(const InjectorConfig& config) noexcept {
    // Names are not kept (bounded memory), so the table restarts: call before the hooks.
    config_ = config;
    components_ = {};
    stats_ = InjectorStats{};
}

bool StickInjector::name_matches(const char* name) const noexcept {
    if (name == nullptr) {
        return false;
    }
    for (std::size_t i = 0; i < config_.axis_path_count; ++i) {
        if (std::strncmp(name, config_.axis_paths[i].data(), kAxisPathBytes) == 0) {
            return true;
        }
    }
    return false;
}

StickInjector::Component* StickInjector::find(std::uint64_t handle) noexcept {
    for (Component& c : components_) {
        if (c.used && c.handle == handle) {
            return &c;
        }
    }
    return nullptr;
}

const StickInjector::Component* StickInjector::find(std::uint64_t handle) const noexcept {
    for (const Component& c : components_) {
        if (c.used && c.handle == handle) {
            return &c;
        }
    }
    return nullptr;
}

bool StickInjector::target(const Component& c) const noexcept {
    return c.used && c.candidate && c.role_known && c.role == config_.target_role;
}

void StickInjector::on_component_created(std::uintptr_t owner, std::uint64_t container, const char* name,
                                         std::uint64_t handle) noexcept {
    ++stats_.components_seen;
    Component* slot = find(handle); // a handle reused by the runtime replaces the old entry
    if (slot == nullptr) {
        for (Component& c : components_) {
            if (!c.used) {
                slot = &c;
                break;
            }
        }
    }
    if (slot == nullptr) {
        ++stats_.components_dropped;
        return;
    }
    *slot = Component{};
    slot->used = true;
    slot->owner = owner;
    slot->handle = handle;
    slot->container = container;
    slot->candidate = name_matches(name);
    // Inherit a role already resolved for the same container.
    for (const Component& c : components_) {
        if (&c != slot && c.used && c.container == container && c.role_known) {
            slot->role = c.role;
            slot->role_known = true;
            break;
        }
    }
    if (target(*slot)) {
        ++stats_.targets_bound;
    }
}

std::size_t StickInjector::pending_role_containers(std::uint64_t* out, std::size_t capacity) const noexcept {
    std::size_t count = 0;
    for (const Component& c : components_) {
        if (!c.used || !c.candidate || c.role_known) {
            continue;
        }
        bool duplicate = false;
        for (std::size_t i = 0; i < count; ++i) {
            if (out[i] == c.container) {
                duplicate = true;
                break;
            }
        }
        if (!duplicate) {
            if (count >= capacity) {
                break;
            }
            out[count++] = c.container;
        }
    }
    return count;
}

std::size_t StickInjector::candidate_containers(std::uint64_t* out, std::size_t capacity) const noexcept {
    std::size_t count = 0;
    for (const Component& c : components_) {
        if (!c.used || !c.candidate) {
            continue;
        }
        bool duplicate = false;
        for (std::size_t i = 0; i < count; ++i) {
            duplicate = duplicate || out[i] == c.container;
        }
        if (!duplicate) {
            if (count >= capacity) {
                break;
            }
            out[count++] = c.container;
        }
    }
    return count;
}

void StickInjector::set_container_role(std::uint64_t container, HandRole role) noexcept {
    if (role == HandRole::Invalid) {
        return;
    }
    for (Component& c : components_) {
        if (c.used && c.container == container) {
            const bool was_target = target(c);
            c.role = role;
            c.role_known = true;
            const bool is_now_target = target(c);
            if (!was_target && is_now_target) {
                ++stats_.targets_bound;
                c.needs_restore = false;
            } else if (was_target && !is_now_target && c.has_sent) {
                c.needs_restore = true;
            }
        }
    }
}

float StickInjector::on_physical_update(std::uint64_t handle, float value, double injection) noexcept {
    Component* c = find(handle);
    if (c == nullptr) {
        ++stats_.unknown_updates;
        return value;
    }
    if (c->candidate) {
        // Kept even before the role is known, so a later binding starts from the real stick.
        c->physical = value;
        c->has_physical = true;
    }
    if (!target(*c)) {
        return value;
    }
    ++stats_.physical_updates;
    const float out = combine(value, injection);
    c->last_sent = out;
    c->has_sent = true;
    return out;
}

void StickInjector::tick(double injection, RepublishBatch& batch) noexcept {
    batch.count = 0;
    const bool injecting = injection != 0.0 && std::isfinite(injection);
    for (Component& c : components_) {
        if (c.used && c.needs_restore && !target(c)) {
            if (batch.count >= batch.commands.size()) {
                ++stats_.targets_overflow;
                break;
            }
            batch.commands[batch.count].owner = c.owner;
            batch.commands[batch.count].handle = c.handle;
            batch.commands[batch.count].value = combine(c.has_physical ? c.physical : 0.0f, 0.0);
            batch.commands[batch.count].physical = batch.commands[batch.count].value;
            ++batch.count;
            c.needs_restore = false;
            c.has_sent = false;
            ++stats_.republished;
            continue;
        }
        if (!target(c)) {
            continue;
        }
        if (batch.count >= batch.commands.size()) {
            ++stats_.targets_overflow;
            break;
        }
        const float physical = c.has_physical ? c.physical : 0.0f;
        const float value = combine(physical, injecting ? injection : 0.0);
        // While injecting: republish every tick (own cadence, independent of the controller
        // driver). At zero: republish only if what SteamVR last received differs.
        if (injecting || !c.has_sent || c.last_sent != value) {
            if (!injecting && !c.has_sent) {
                continue; // never touched this component: leave it to its own driver
            }
            batch.commands[batch.count].owner = c.owner;
        batch.commands[batch.count].handle = c.handle;
            batch.commands[batch.count].value = value;
            batch.commands[batch.count].physical = combine(physical, 0.0);
            ++batch.count;
            c.last_sent = value;
            c.has_sent = true;
            ++stats_.republished;
        }
    }
}

void StickInjector::neutral(RepublishBatch& batch) noexcept {
    batch.count = 0;
    for (Component& c : components_) {
        if (batch.count >= batch.commands.size()) {
            break;
        }
        if (!target(c) || !c.has_sent) {
            continue;
        }
        const float value = combine(c.has_physical ? c.physical : 0.0f, 0.0);
        batch.commands[batch.count].owner = c.owner;
        batch.commands[batch.count].handle = c.handle;
        batch.commands[batch.count].value = value;
        batch.commands[batch.count].physical = value;
        ++batch.count;
        c.last_sent = value;
    }
}

bool StickInjector::is_target(std::uint64_t handle) const noexcept {
    const Component* c = find(handle);
    return c != nullptr && target(*c);
}

std::size_t StickInjector::target_count() const noexcept {
    std::size_t count = 0;
    for (const Component& c : components_) {
        if (target(c)) {
            ++count;
        }
    }
    return count;
}

} // namespace treadmill_driver
