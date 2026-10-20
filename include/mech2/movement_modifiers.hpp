#pragma once

#include <cstdint>

namespace mech2 {

// FUN_1001a530 input normalization, expressed after removing its native 1/64
// neutral bias and multiplying by 64. Reverse direction remains a separate gait.
float native_throttle_target(float requested_magnitude, float normalized_rudder,
                             float damage_multiplier, bool type2_object = false,
                             bool centering_legs = false);

// FUN_1001a530 stores 90.5 native ticks (0x42b50000) in mover +0x30 under the gate.
inline constexpr float kSpeedGateResponseSeconds = 90.5f / 181.0f;

struct NativeSpeedCommand {
    float target{}; // World units/native tick.
    bool extend_response{}; // Store 0.5 seconds; otherwise retain previous duration.
};

// The animation gate is world object +0x80 bit2, controlled by ANIM command
// flags&0x10. It must not be guessed from the requested throttle alone.
NativeSpeedCommand native_ground_speed_command(float smoothed_throttle,
    float maximum_native_speed, bool reverse, bool animation_speed_gate,
    bool jump_commanded, bool masc_enabled, bool player = true);

// FUN_10016bc0's movement-affecting component criticals. Call once per native
// critical removal, not once per frame or merely upon armor damage.
float native_movement_critical_multiplier(float current, std::uint16_t component_id);

struct NativeMascState {
    bool enabled{};
    std::uint32_t last_check_tick{};
};

// FUN_1001a530 calls RNG(60) only when due. Caller supplies its retained draw;
// the RNG algorithm and global sequence are deliberately outside this helper.
bool native_masc_check_due(const NativeMascState& state, std::uint32_t now,
                          bool player, bool animation_speed_gate, bool jump_commanded);
// Returns true on a malfunction. The native persistent heat field (+0x98)
// increases by 25%; state.enabled becomes false before computing speed target.
bool native_masc_check(NativeMascState& state, std::uint32_t now,
    bool player, bool animation_speed_gate, bool jump_commanded,
    bool malfunction_allowed, bool operational, int random_draw,
    float& persistent_heat);

struct NativeLegCenterState {
    bool active{};
    // Native global DAT_101808f4 is updated only by active centering. Preserve
    // across activations; the discrete command itself only sets active.
    float previous_heading_deg{};
};

struct NativeLegCenterCommand {
    float yaw_target{}; // Degrees/second; previous yaw current is zeroed on completion.
    float torso_target{};
    float torso_current{};
    bool completed{};
};

// FUN_1001a530 compensates torso orientation for the last leg-heading change.
// Called in controller phase after this frame's physics. Caller performs its
// usual torso-limit clamp afterwards, including any associated input feedback.
NativeLegCenterCommand native_center_legs(NativeLegCenterState& state,
    float heading_deg, float torso_target, float torso_current);

} // namespace mech2
