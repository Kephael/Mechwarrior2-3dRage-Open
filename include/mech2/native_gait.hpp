#pragma once

#include "mech2/gameplay.hpp"
#include "mech2/movement_modifiers.hpp"
#include <span>

namespace mech2 {

struct NativeGaitRequest {
    int gait{-1}; // -1 neutral, 0 walk, 1 run, 2 reverse.
    int tier{};   // Animation interval selector, independent of the current gait.
};

// FUN_1000bb10 reads smoothed throttle, expressed here without its 1/64 bias.
NativeGaitRequest native_requested_gait(float normalized_smoothed_throttle, bool reverse);
bool native_masc_equipped(std::span<const std::uint16_t> critical_slots);
// FUN_1001b1a0: retained malfunction timestamp is unaffected by a toggle.
bool native_toggle_masc(NativeMascState& state, bool equipped, bool operational);

struct NativeGaitStep {
    float delta{}; // This update's applied translation/rotation for the master track.
    bool command_changed{};
    bool footstep{}; // New command has flag 0x800; caller owns effects/audio.
};

// FUN_1000e5b0 for the master TSK:3 record (binding flags >127). Uses real
// resource commands; it cannot synthesize a speed gate from throttle alone.
class NativeGaitRuntime {
public:
    void bind(Animation animation, std::size_t track_index, int base_interval_ticks);
    bool bound() const { return !animation_.commands.empty(); }
    void request(NativeGaitRequest request);
    NativeGaitStep advance(int elapsed_ticks);
    void reset(); // Native world flag0x10 reset, preserving the current request.
    bool speed_gate() const { return (world_flags_ & 2) != 0; }
    bool running() const { return (world_flags_ & 1) != 0; }
    int current_gait() const { return current_gait_; }
    int requested_gait() const { return request_.gait; }
    int tier() const { return request_.tier; }
    int command_index() const { return command_index_; }
    int remaining_ticks() const { return remaining_ticks_; }
    float remaining_delta() const { return remaining_delta_; }
    float accumulated_delta() const { return accumulated_delta_; }

private:
    int interval() const;
    Animation animation_;
    std::size_t track_index_{};
    int base_ticks_{};
    int command_interval_{};
    int command_index_{-1};
    int remaining_ticks_{};
    float remaining_delta_{};
    float accumulated_delta_{};
    int current_gait_{-1};
    NativeGaitRequest request_;
    std::uint32_t world_flags_{};
};

} // namespace mech2
