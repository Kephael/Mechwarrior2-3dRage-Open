#pragma once

#include "mech2/gameplay.hpp"
#include "mech2/movement_modifiers.hpp"
#include <span>
#include <vector>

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

// FUN_1000ba90 (FUN_10019460 class init): every mover except the player plays
// footstep sound 0x103; the player keeps its model's ASND word (FUN_1003bb70).
inline constexpr std::int32_t kNativeNpcFootstepSound = 0x103;
// FUN_1000bc50 (player only, after FUN_1000bb10's footstep): gait transition sound
// from the 16-word table 0x1017f638, indexed 5 + request + current * 4 (current 0
// after previous 2 uses word 1). `previous` is DAT_1013bbc0[player], -2 at load
// (FUN_1000ba70); returns -1 when nothing plays.
std::int32_t native_gait_transition_sound(std::int32_t& previous, std::int32_t current_gait,
                                          std::int32_t requested_gait);

struct NativeGaitStep {
    float delta{}; // This update's applied translation/rotation for the master track.
    bool command_changed{};
    bool footstep{}; // New command has flag 0x800; caller owns effects/audio.
};

// FUN_1000e5b0 for the master TSK:3 record (binding flags >127). Uses real
// resource commands; it cannot synthesize a speed gate from throttle alone.
class NativeGaitRuntime {
public:
    // `tracks` lists the other enabled TSK:3 tracks (binding flags 1..127). They run
    // the same scheduler on their own command index and deltas, but read the master's
    // shared world-object state: running/reset flags +0x80, current gait +0x84,
    // request +0x88 and interval +0x94. Only the master writes that state. They run
    // before the master, in reverse order (FUN_10008ac0 head insertion, FUN_10008c10).
    void bind(Animation animation, std::size_t track_index, int base_interval_ticks,
              std::vector<std::size_t> tracks = {});
    bool bound() const { return !animation_.commands.empty(); }
    void request(NativeGaitRequest request);
    // FUN_1000bb10 class 4 (object +0x00 == 4, 0x1000bbd2): after a nonneutral request
    // the current gait +0x84 takes the request +0x88 directly.
    void adopt_request() { current_gait_ = request_.gait; }
    NativeGaitStep advance(int elapsed_ticks);
    void reset(); // Native world flag0x10 reset, preserving the current request.
    // FUN_100196a0 (gap above clearance, 0x1001a1a2) and the FUN_1001a530 thrust
    // branch (0x1001aa38) clear running bit 0: the next master update restarts it and
    // returns, the other tasks return, so the pose holds for that update.
    void pause() { world_flags_ &= ~1U; }
    // FUN_1000bb10 (0x1000bbee): with a footstep sound (+0x90 != -1) the controller
    // clears world flag 8 and plays it; otherwise the bit stays until the next command.
    bool footstep_pending() const { return (world_flags_ & 8) != 0; }
    bool take_footstep() { const bool set = footstep_pending(); world_flags_ &= ~8U; return set; }
    bool speed_gate() const { return (world_flags_ & 2) != 0; }
    bool running() const { return (world_flags_ & 1) != 0; }
    int current_gait() const { return current_gait_; }
    int requested_gait() const { return request_.gait; }
    int tier() const { return request_.tier; }
    int command_index() const { return master_.index; }
    int remaining_ticks() const { return master_.remaining_ticks; }
    float remaining_delta() const { return master_.remaining_delta; }
    float accumulated_delta() const { return master_.accumulated; }
    // Applied delta of an animation track since binding (FUN_1000fef0/FUN_10010020
    // move its object incrementally); zero for tracks that are not bound.
    float track_delta(std::size_t track_index) const;
    int track_command(std::size_t track_index) const;

private:
    struct Track {
        std::size_t track{};
        int index{-1};           // Task +0x24
        int remaining_ticks{};   // Task +0x14
        float remaining_delta{}; // Task +0x18
        float accumulated{};
    };
    int interval() const;
    // One FUN_1000e5b0 update of a track; returns true at a command change.
    bool step(Track& track, int elapsed_ticks, float& applied, bool& transition, int& desired);
    Animation animation_;
    Track master_;
    std::vector<Track> tracks_;
    int base_ticks_{};
    int command_interval_{};
    int current_gait_{-1};
    NativeGaitRequest request_;
    std::uint32_t world_flags_{};
};

} // namespace mech2
