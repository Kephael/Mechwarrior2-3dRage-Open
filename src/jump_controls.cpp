#include "mech2/jump_controls.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace mech2 {

NativeJumpState initialize_native_jump(std::int32_t jet_count, float movement_rating) {
    if (jet_count == 0) return {};
    if (jet_count < 0) return {-1, 0, 0.0f};
    if (!std::isfinite(movement_rating) || movement_rating <= 0.0f) {
        throw std::invalid_argument("jump-equipped mech requires positive finite movement rating");
    }
    const float acceleration = static_cast<float>(jet_count) / movement_rating * 0.1184f;
    if (!std::isfinite(acceleration)) {
        throw std::invalid_argument("jump acceleration is not finite");
    }
    return {kNativeJumpFuelCapacity, jet_count, acceleration};
}

NativeJumpCommand native_jump_controls(NativeJumpState& state, bool held, bool powered,
                                       std::int32_t elapsed_ticks, float normalized_rudder,
                                       bool infinite_player_fuel) {
    if (elapsed_ticks < 0 || !std::isfinite(normalized_rudder)) {
        throw std::invalid_argument("invalid jump controller interval or rudder");
    }
    NativeJumpCommand command;
    if (state.fuel_ticks < 0) return command;

    if (!held || !powered) {
        if (state.fuel_ticks < kNativeJumpFuelCapacity) {
            // Deliberately per-update integer division, with no fractional
            // carry and no post-addition cap: this is the executable's order.
            state.fuel_ticks += elapsed_ticks / 4;
        } else {
            state.fuel_ticks = kNativeJumpFuelCapacity;
        }
        return command;
    }

    command.commanded = true;
    if (!infinite_player_fuel) {
        state.fuel_ticks = std::max<std::int32_t>(0, state.fuel_ticks - elapsed_ticks);
    }
    if (state.fuel_ticks == 0) return command;

    command.thrusting = true;
    command.incoming_heat = static_cast<float>(elapsed_ticks) *
                            static_cast<float>(state.jet_count) * kNativeJumpHeatPerJetTick;
    command.yaw_target_deg_per_second = std::clamp(normalized_rudder, -1.0f, 1.0f) * 180.0f;
    return command;
}

float native_jump_fuel_percent(const NativeJumpState& state) {
    return static_cast<float>(std::clamp(state.fuel_ticks, 0, kNativeJumpFuelCapacity)) *
           100.0f / static_cast<float>(kNativeJumpFuelCapacity);
}

} // namespace mech2
