#include "mech2/native_gait.hpp"
#include <algorithm>
#include <array>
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

std::int32_t native_gait_transition_sound(std::int32_t& previous, std::int32_t current, std::int32_t request) {
    // 0x1017f638 (.data raw 0x72a38).
    static constexpr std::array<std::int32_t, 16> table{
        -1, 0x12e, 0x12e, -1, 0x14f, -1, -1, 0x14f, 0x11a, 0x11a, 0x148, 0x11a, 0x119, 0x119, 0x119, 0x12d};
    if (current < -1 || current > 2 || request < -1 || request > 2)
        throw std::invalid_argument("invalid native gait transition");
    if (current != request ? previous == current : previous == -2) return -1;
    const auto sound = current == 0 && previous == 2 ? table[1]
        : table[static_cast<std::size_t>(5 + request + current * 4)];
    previous = request == current ? -2 : current;
    return sound;
}

void NativeGaitRuntime::bind(Animation animation, std::size_t track_index, int base_ticks,
                             std::vector<std::size_t> tracks) {
    if (animation.frame_count <= 0 || track_index >= animation.tracks.size() ||
        animation.commands.size() != static_cast<std::size_t>(animation.frame_count) ||
        animation.tracks[track_index].values.size() != animation.commands.size() ||
        base_ticks < 1 || base_ticks > std::numeric_limits<int>::max() / 2)
        throw std::invalid_argument("invalid native master gait animation");
    for (const auto t : tracks)
        if (t >= animation.tracks.size() || animation.tracks[t].values.size() != animation.commands.size())
            throw std::invalid_argument("invalid native gait track");
    for (const auto& t : animation.tracks)
        for (float value : t.values)
            if (!std::isfinite(value)) throw std::invalid_argument("nonfinite native gait sample");
    animation_ = std::move(animation);
    master_ = {track_index};
    tracks_.clear();
    for (const auto t : tracks)
        if (t != track_index) tracks_.push_back({t});
    base_ticks_ = base_ticks;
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
    // The native reset resets command state, not the objects' actual pose.
    for (auto* t : {&master_}) { t->index = -1; t->remaining_ticks = 0; t->remaining_delta = 0; }
    for (auto& t : tracks_) { t.index = -1; t.remaining_ticks = 0; t.remaining_delta = 0; }
    current_gait_ = -1;
    command_interval_ = base_ticks_;
    world_flags_ &= ~0x11U;
}

int NativeGaitRuntime::interval() const { // FUN_1000ecf0
    if (request_.tier == 1) return base_ticks_ + (base_ticks_ >> 1);
    if (request_.tier == 3) return base_ticks_ - (base_ticks_ >> 2);
    return base_ticks_;
}

float NativeGaitRuntime::track_delta(std::size_t track_index) const {
    if (bound() && master_.track == track_index) return master_.accumulated;
    for (const auto& t : tracks_) if (t.track == track_index) return t.accumulated;
    return 0.0f;
}

int NativeGaitRuntime::track_command(std::size_t track_index) const {
    if (bound() && master_.track == track_index) return master_.index;
    for (const auto& t : tracks_) if (t.track == track_index) return t.index;
    return -1;
}

bool NativeGaitRuntime::step(Track& track, int elapsed_ticks, float& applied, bool& transition, int& desired) {
    float delta = track.remaining_delta;
    if (track.remaining_ticks > 0) {
        delta = static_cast<float>(static_cast<double>(elapsed_ticks) * track.remaining_delta / track.remaining_ticks);
        if ((track.remaining_delta >= 0 && delta > track.remaining_delta) ||
            (track.remaining_delta < 0 && delta < track.remaining_delta)) delta = track.remaining_delta;
    }
    applied = delta;
    track.accumulated += delta;
    track.remaining_delta -= delta;
    // Bound the carried overrun before addition, with wide arithmetic to avoid UB.
    const auto after = static_cast<std::int64_t>(track.remaining_ticks) - elapsed_ticks;
    track.remaining_ticks = static_cast<int>(std::max<std::int64_t>(after, -std::numeric_limits<int>::max()));
    if (track.index == -1) {
        // Every task writes current gait 0 here, not only the master.
        track.index = 0;
        track.remaining_ticks = 0;
        current_gait_ = 0;
    }
    if (track.remaining_ticks > 0) return false;

    const int old = track.index;
    const auto count = static_cast<int>(animation_.commands.size());
    const auto& outgoing = animation_.commands[static_cast<std::size_t>(old)];
    int next = old + 1;
    // The shared interval +0x94 (written by the master's previous change).
    track.remaining_ticks = std::max(track.remaining_ticks + command_interval_, -command_interval_);
    transition = false;
    desired = 0;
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
        track.remaining_ticks = 0;
        next = -1;
    }
    track.index = next;
    if (next != -1)
        track.remaining_delta += animation_.tracks[track.track].values[static_cast<std::size_t>(next)];
    return true;
}

NativeGaitStep NativeGaitRuntime::advance(int elapsed_ticks) {
    if (elapsed_ticks < 0) throw std::invalid_argument("negative native animation ticks");
    NativeGaitStep result;
    if (!bound()) return result;
    if (!running()) {
        // The other tasks return while the shared running bit is clear; only the
        // master (flags & 1) starts it.
        if (request_.gait != -1 || current_gait_ != -1) {
            world_flags_ |= 1;
            command_interval_ = interval();
        }
        return result;
    }
    // FUN_10008ac0 pushes each registered task at the list head and FUN_10008c10 runs
    // from the head, so later TSK:3 records run first: the other tracks see the
    // shared state (gait +0x84, interval +0x94) before the master changes it.
    for (auto track = tracks_.rbegin(); track != tracks_.rend(); ++track) {
        float applied = 0.0f;
        bool t = false;
        int d = 0;
        step(*track, elapsed_ticks, applied, t, d);
    }
    bool transition = false;
    int desired = 0;
    if (step(master_, elapsed_ticks, result.delta, transition, desired)) {
        const int next = master_.index;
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
    }
    return result;
}

} // namespace mech2
