#include "mech2/native_gait.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace mech2 {

NativeGaitRequest native_requested_gait(float throttle, bool reverse) {
    if (!std::isfinite(throttle) || throttle < 0.0f)
        throw std::invalid_argument("invalid native gait throttle");
    if (throttle <= 0.03125f) return {};
    NativeGaitRequest result;
    result.gait = throttle < 0.75f ? 0 : 1;
    result.tier = throttle < 0.25f ? 1 : throttle < 0.75f ? 2 : 3;
    if (reverse) result.gait = 2;
    // The native cap examines the current gait, not the requested reverse flag;
    // NativeGaitRuntime::request applies that cap with its retained state.
    return result;
}

bool native_masc_equipped(std::span<const std::uint16_t> slots) {
    return std::any_of(slots.begin(), slots.end(), [](auto id) { return id >= 5000 && id < 5050; });
}

bool native_toggle_masc(NativeMascState& state, bool equipped, bool operational) {
    if (!equipped || !operational) return false;
    state.enabled = !state.enabled;
    return true;
}

void NativeGaitRuntime::bind(Animation animation, std::size_t track_index, int base_ticks) {
    if (animation.frame_count <= 0 || track_index >= animation.tracks.size() ||
        animation.commands.size() != static_cast<std::size_t>(animation.frame_count) ||
        animation.tracks[track_index].values.size() != animation.commands.size() ||
        base_ticks < 1 || base_ticks > std::numeric_limits<int>::max() / 2)
        throw std::invalid_argument("invalid native master gait animation");
    for (float value : animation.tracks[track_index].values)
        if (!std::isfinite(value)) throw std::invalid_argument("nonfinite native gait sample");
    animation_ = std::move(animation);
    track_index_ = track_index;
    base_ticks_ = base_ticks;
    accumulated_delta_ = 0;
    request_ = {};
    world_flags_ = 0;
    reset();
}

void NativeGaitRuntime::request(NativeGaitRequest value) {
    if (value.gait < -1 || value.gait > 2 || value.tier < 0 || value.tier > 3)
        throw std::invalid_argument("invalid native gait request");
    if (current_gait_ == 2 && value.tier > 2) value.tier = 2;
    request_ = value;
}

void NativeGaitRuntime::reset() {
    command_index_ = -1;
    remaining_ticks_ = 0;
    remaining_delta_ = 0;
    // The native reset resets command state, not the object's actual pose.
    current_gait_ = -1;
    command_interval_ = base_ticks_;
    world_flags_ &= ~0x11U;
}

int NativeGaitRuntime::interval() const {
    if (request_.tier == 1) return base_ticks_ + (base_ticks_ >> 1);
    if (request_.tier == 3) return base_ticks_ - (base_ticks_ >> 2);
    return base_ticks_;
}

NativeGaitStep NativeGaitRuntime::advance(int elapsed_ticks) {
    if (elapsed_ticks < 0) throw std::invalid_argument("negative native animation ticks");
    NativeGaitStep result;
    if (!bound()) return result;
    if (!running()) {
        if (request_.gait != -1 || current_gait_ != -1) {
            world_flags_ |= 1;
            command_interval_ = interval();
        }
        return result;
    }

    float delta = remaining_delta_;
    if (remaining_ticks_ > 0) {
        delta = static_cast<float>(static_cast<double>(elapsed_ticks) * remaining_delta_ / remaining_ticks_);
        if ((remaining_delta_ >= 0 && delta > remaining_delta_) ||
            (remaining_delta_ < 0 && delta < remaining_delta_)) delta = remaining_delta_;
    }
    result.delta = delta;
    accumulated_delta_ += delta;
    remaining_delta_ -= delta;
    // Bound the carried overrun before addition, with wide arithmetic to avoid UB.
    const auto after = static_cast<std::int64_t>(remaining_ticks_) - elapsed_ticks;
    remaining_ticks_ = static_cast<int>(std::max<std::int64_t>(after, -std::numeric_limits<int>::max()));
    if (command_index_ == -1) {
        command_index_ = 0;
        remaining_ticks_ = 0;
        current_gait_ = 0;
    }
    if (remaining_ticks_ > 0) return result;

    const int old = command_index_;
    const auto count = static_cast<int>(animation_.commands.size());
    const auto& outgoing = animation_.commands[static_cast<std::size_t>(old)];
    int next = old + 1;
    remaining_ticks_ = std::max(remaining_ticks_ + command_interval_, -command_interval_);
    bool transition = false;
    int desired = 0;
    bool seek = false;
    if (outgoing.flags & 0x40) {
        desired = outgoing.selectors[1];
        seek = request_.gait == desired;
    }
    if (outgoing.flags & 0x80) {
        desired = outgoing.selectors[1];
        seek = seek || (request_.gait != -1 && current_gait_ != request_.gait);
    }
    if (outgoing.flags & 0x100) {
        desired = outgoing.selectors[2];
        seek = seek || request_.gait == -1;
    }
    if (seek) {
        const int direction = current_gait_ < desired ? 1 : -1;
        int header = old;
        do {
            header += direction;
            if (header < 0 || header >= count) { header = -1; break; }
        } while (!((animation_.commands[static_cast<std::size_t>(header)].flags & 1) &&
                   animation_.commands[static_cast<std::size_t>(header)].selectors[0] == desired));
        if (header != -1) {
            int cursor = header;
            while (cursor < count) {
                const auto& c = animation_.commands[static_cast<std::size_t>(cursor)];
                ++cursor;
                if ((c.flags & 0x200) && c.selectors[3] == current_gait_) {
                    next = cursor;
                    transition = true;
                    break;
                }
            }
        }
    }
    if (!transition && (outgoing.flags & 0xc)) {
        bool loop = (outgoing.flags & 4) == 0;
        if (outgoing.flags & 4) {
            for (const auto selector : outgoing.selectors) {
                if (selector == -1) break;
                if (selector == request_.gait) { loop = true; break; }
            }
        }
        if (loop) {
            next = old - 1;
            while (next >= 0 && !(animation_.commands[static_cast<std::size_t>(next)].flags & 2)) --next;
        }
    }
    if ((!transition && (outgoing.flags & 0x400)) || next >= count) {
        remaining_ticks_ = 0;
        next = -1;
    }
    command_index_ = next;
    if (next != -1)
        remaining_delta_ += animation_.tracks[track_index_].values[static_cast<std::size_t>(next)];
    if (transition) current_gait_ = desired;
    world_flags_ &= ~0xaU;
    if (next != -1) {
        command_interval_ = interval();
        const auto flags = animation_.commands[static_cast<std::size_t>(next)].flags;
        if (flags & 0x10) world_flags_ |= 2;
        if (flags & 0x800) world_flags_ |= 8;
    } else if (request_.gait == -1) {
        current_gait_ = -1;
        world_flags_ &= ~1U;
    }
    result.command_changed = true;
    result.footstep = (world_flags_ & 8) != 0;
    return result;
}

} // namespace mech2
