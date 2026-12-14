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

bool sibling_path_for(const char* axis_path, const char* leaf, char* out, std::size_t size) noexcept {
    if (axis_path == nullptr || leaf == nullptr || out == nullptr || size == 0) {
        return false;
    }
    const char* slash = std::strrchr(axis_path, '/');
    if (slash == nullptr || slash == axis_path) {
        return false;
    }
    const std::size_t prefix = static_cast<std::size_t>(slash - axis_path) + 1; // keeps '/'
    const std::size_t leaf_bytes = std::strlen(leaf) + 1;
    if (prefix + leaf_bytes > size) {
        return false;
    }
    std::memcpy(out, axis_path, prefix);
    std::memcpy(out + prefix, leaf, leaf_bytes);
    return true;
}

bool touch_path_for(const char* axis_path, char* out, std::size_t size) noexcept {
    return sibling_path_for(axis_path, "touch", out, size);
}

bool combine_touch(bool physical, double injection) noexcept {
    return physical || (injection != 0.0 && std::isfinite(injection));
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
    touch_paths_ = {};
    touch_path_count = 0;
    click_paths_ = {};
    click_path_count = 0;
    auto derive = [this](const char* leaf, std::array<std::array<char, kAxisPathBytes>, kMaxAxisPaths>& paths,
                         std::size_t& count) {
        for (std::size_t i = 0; i < config_.axis_path_count; ++i) {
            char path[kAxisPathBytes] = {};
            if (!sibling_path_for(config_.axis_paths[i].data(), leaf, path, sizeof(path))) {
                continue;
            }
            bool duplicate = false;
            for (std::size_t k = 0; k < count; ++k) {
                duplicate = duplicate || std::strncmp(paths[k].data(), path, kAxisPathBytes) == 0;
            }
            if (!duplicate) {
                std::memcpy(paths[count].data(), path, kAxisPathBytes);
                ++count;
            }
        }
    };
    if (config_.force_touch) {
        derive("touch", touch_paths_, touch_path_count);
    }
    if (config_.track_click) {
        derive("click", click_paths_, click_path_count);
    }
}

bool StickInjector::name_matches(const char* name, bool boolean, bool& click) const noexcept {
    click = false;
    if (name == nullptr) {
        return false;
    }
    if (!boolean) {
        for (std::size_t i = 0; i < config_.axis_path_count; ++i) {
            if (std::strncmp(name, config_.axis_paths[i].data(), kAxisPathBytes) == 0) {
                return true;
            }
        }
        return false;
    }
    for (std::size_t i = 0; i < touch_path_count; ++i) {
        if (std::strncmp(name, touch_paths_[i].data(), kAxisPathBytes) == 0) {
            return true;
        }
    }
    for (std::size_t i = 0; i < click_path_count; ++i) {
        if (std::strncmp(name, click_paths_[i].data(), kAxisPathBytes) == 0) {
            click = true;
            return true;
        }
    }
    return false;
}

float StickInjector::bare(const Component& c) const noexcept {
    if (c.boolean) {
        return (c.has_physical && c.physical != 0.0f) ? 1.0f : 0.0f;
    }
    return combine(c.has_physical ? c.physical : 0.0f, 0.0);
}

float StickInjector::output(const Component& c, double injection, bool click_press) const noexcept {
    if (c.boolean) {
        const bool physical = c.has_physical && c.physical != 0.0f;
        if (c.click) {
            return (physical || click_press) ? 1.0f : 0.0f;
        }
        return combine_touch(physical, injection) ? 1.0f : 0.0f;
    }
    return combine(c.has_physical ? c.physical : 0.0f, injection);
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
                                         std::uint64_t handle, bool boolean) noexcept {
    ++stats_.components_seen;
    Component* slot = find(handle); // a handle reused by the runtime replaces the old entry
    bool click = false;
    if (!name_matches(name, boolean, click)) {
        // Only candidates are tracked, so that the other components of every driver (buttons,
        // triggers, trackers, reconnections) can never fill the table before the stick.
        ++stats_.components_ignored;
        if (slot != nullptr) {
            *slot = Component{};
        }
        return;
    }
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
    slot->boolean = boolean;
    slot->click = click;
    slot->candidate = true;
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
            } else if (was_target && !is_now_target && c.has_sent) {
                c.settle_ticks = kSettleTicks; // bare value back, see tick()
            }
        }
    }
}

float StickInjector::on_physical_update(std::uint64_t handle, float value, double injection) noexcept {
    Component* c = find(handle);
    if (c == nullptr) {
        return value; // not a candidate (or created before the hooks)
    }
    if (c->boolean) {
        return value; // not ours to interpret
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
    if (injection != 0.0) {
        // This write may land late (thread preempted after its last stop check): the bare
        // value will be rewritten at every tick of the settle window once the injection is 0.
        c->settle_ticks = kSettleTicks;
    }
    return out;
}

bool StickInjector::on_physical_update_bool(std::uint64_t handle, bool value, double injection,
                                            bool click_press) noexcept {
    Component* c = find(handle);
    if (c == nullptr) {
        return value;
    }
    if (!c->boolean) {
        return value;
    }
    if (c->candidate) {
        c->physical = value ? 1.0f : 0.0f;
        c->has_physical = true;
    }
    if (!target(*c)) {
        return value;
    }
    ++stats_.physical_updates;
    const bool forced = c->click ? (click_press && combine_touch(false, injection)) : combine_touch(false, injection);
    const bool out = value || forced;
    c->last_sent = out ? 1.0f : 0.0f;
    c->has_sent = true;
    if (forced) {
        c->settle_ticks = kSettleTicks; // same late-write protection as the axis
    }
    return out;
}

void StickInjector::tick(double injection, RepublishBatch& batch, bool click_press) noexcept {
    batch.count = 0;
    const bool injecting = injection != 0.0 && std::isfinite(injection);
    for (Component& c : components_) {
        if (!c.used || !c.candidate) {
            continue;
        }
        const bool is_target = target(c);
        const float bare_value = bare(c);
        float value = bare_value;
        bool send = false;
        if (is_target && injecting) {
            // Own cadence, independent of the controller driver.
            value = output(c, injection, click_press);
            c.settle_ticks = kSettleTicks;
            send = true;
        } else if (c.settle_ticks > 0) {
            // Injection gone (zero, stop, link lost) or no longer a target: the bare value is
            // rewritten every tick for the whole window, so that a sum written late by another
            // thread never stays on the stick longer than one period after the window began.
            --c.settle_ticks;
            send = true;
        } else if (is_target && c.has_sent && c.last_sent != bare_value) {
            send = true;
        }
        if (!send) {
            continue;
        }
        if (batch.count >= batch.commands.size()) {
            ++stats_.targets_overflow;
            break;
        }
        RepublishCommand& command = batch.commands[batch.count++];
        command.owner = c.owner;
        command.handle = c.handle;
        command.boolean = c.boolean;
        command.value = value;
        command.physical = bare_value;
        c.last_sent = value;
        c.has_sent = true;
        ++stats_.republished;
    }
}

void StickInjector::neutral(RepublishBatch& batch) noexcept {
    batch.count = 0;
    for (Component& c : components_) {
        if (batch.count >= batch.commands.size()) {
            break;
        }
        if (!c.used || !c.candidate || !c.has_sent || (!target(c) && c.settle_ticks == 0)) {
            continue;
        }
        c.settle_ticks = 0;
        const float value = bare(c);
        batch.commands[batch.count].owner = c.owner;
        batch.commands[batch.count].handle = c.handle;
        batch.commands[batch.count].boolean = c.boolean;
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
