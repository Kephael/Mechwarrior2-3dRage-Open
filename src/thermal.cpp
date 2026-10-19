#include "mech2/thermal.hpp"

#include <algorithm>

namespace mech2 {

void update_thermal_power(ThermalPowerState& state, float heat, std::uint32_t now_tick) {
    // Pending shutdown is checked before classifying the new heat value. Cooling
    // into the safe region does not cancel a previously scheduled shutdown.
    if (state.shutdown_pending && !state.override_shutdown && !state.shutdown &&
        now_tick - state.transition_tick > kThermalShutdownDelayTicks) {
        state.shutdown = true;
        state.transition_tick = now_tick;
    }
    if (heat > kThermalDamageHeat) return; // Native explosion/damage branch, not implemented here.
    if (heat > kThermalShutdownWarningHeat) {
        if (!state.shutdown_pending) {
            state.shutdown_pending = true;
            state.transition_tick = now_tick;
        }
    } else if (heat <= kThermalCriticalHeat && state.shutdown_pending) {
        if (state.shutdown && now_tick - state.transition_tick > kThermalRestartDelayTicks) {
            state.shutdown = false;
            state.shutdown_pending = false;
        }
        if (state.override_shutdown) {
            state.override_shutdown = false;
            state.shutdown_pending = false;
        }
    }
}

float heat_sink_cooling_per_tick(int dissipation_capacity, int ambient_temperature,
                                ThermalDifficulty difficulty, bool player) {
    // Hexadecimal float literals preserve the exact shipped float constants.
    float coefficient = 0x1.9p-11f; // 0x3a480000
    if (!player || difficulty == ThermalDifficulty::Normal) {
        if (ambient_temperature < -30) coefficient = 0x1.9p-10f; // 0x3ac80000
        else if (ambient_temperature > 50) coefficient = 0x1.68p-11f; // 0x3a340000
    } else if (difficulty == ThermalDifficulty::Easy) {
        coefficient = ambient_temperature < -30 ? 0x1.18p-9f : 0x1.18p-10f;
    } else if (difficulty == ThermalDifficulty::Hard) {
        coefficient = 0x1.68p-11f;
        if (ambient_temperature < -30) coefficient = 0x1.0ep-10f; // 0x3a870000
        else if (ambient_temperature > 50) coefficient = 0x1.2p-11f; // 0x3a100000
    }
    return static_cast<float>(dissipation_capacity) * coefficient;
}

float cool_heat(float heat, float incoming_heat, float cooling_per_tick,
                int elapsed_ticks, bool reactor_shutdown) {
    const float multiplier = reactor_shutdown ? 2.0f : 1.0f;
    const float balance = incoming_heat - cooling_per_tick * multiplier *
                                         static_cast<float>(elapsed_ticks);
    return std::max(0.0f, heat + balance);
}

} // namespace mech2
