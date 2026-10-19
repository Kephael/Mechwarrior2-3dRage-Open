#pragma once

#include <cstdint>

namespace mech2 {

inline constexpr std::int32_t kNativeJumpFuelCapacity = 1810;
inline constexpr float kNativeJumpHeatPerJetTick = 0.005859375f;

struct NativeJumpState {
    // FUN_1003efc0: -2 means no installed jets; -1 is the negative-MEK sentinel.
    std::int32_t fuel_ticks{-2};
    std::int32_t jet_count{};
    float vertical_acceleration{}; // World units per native tick squared.
};

struct NativeJumpCommand {
    // An empty tank still selects the jump controller while the button is held.
    bool commanded{};
    bool thrusting{}; // Fuel must remain positive after this update's consumption.
    float incoming_heat{}; // Heat points to add to this update's heat accumulator.
    float yaw_target_deg_per_second{};
};

// FUN_1003efc0: positive MEK jet count / movement_rating * 0.1184 thrust acceleration.
NativeJumpState initialize_native_jump(std::int32_t jet_count, float movement_rating);

// FUN_1001a530. powered represents native power state 2. normalized_rudder is
// the controller +0x0c value divided by 1024. infinite_player_fuel models only
// the local-player consumption bypass; it cannot refill an empty tank.
NativeJumpCommand native_jump_controls(NativeJumpState& state, bool held, bool powered,
                                       std::int32_t elapsed_ticks, float normalized_rudder,
                                       bool infinite_player_fuel = false);

// Presentation adapter: sentinel values and transient native recharge overshoot
// are represented as 0..100 percent for the reconstructed HUD.
float native_jump_fuel_percent(const NativeJumpState& state);

} // namespace mech2
