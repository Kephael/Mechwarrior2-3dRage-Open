#include "mech2/thermal.hpp"

#include <algorithm>
#include <bit>
#include <stdexcept>

namespace mech2 {

NativePowerPhase native_power_phase(const ThermalPowerState& state) {
    if(state.terminal_state==4) return NativePowerPhase::Dying;
    if(state.terminal_state==5) return NativePowerPhase::Disabled;
    if (state.shutdown) return NativePowerPhase::Shutdown;
    if (state.startup_requested) return NativePowerPhase::StartupRequested;
    if (state.starting) return NativePowerPhase::Starting;
    return NativePowerPhase::Active;
}

bool native_power_is_active(const ThermalPowerState& state) {
    return native_power_phase(state) == NativePowerPhase::Active;
}

void queue_power_toggle(ThermalPowerState& state) {
    state.pending_command = state.shutdown ? NativePowerCommand::Startup : NativePowerCommand::Shutdown;
}

bool dispatch_power_command(ThermalPowerState& state) {
    if(state.terminal_state>=4) return false;
    if (state.pending_command == NativePowerCommand::Shutdown && !state.shutdown) {
        state.shutdown = true;
        state.starting = false;
        state.startup_requested = false;
        state.pending_command = NativePowerCommand::None;
        // Manual shutdown deliberately does not rewrite +0x8c.
        return true;
    }
    if (state.pending_command == NativePowerCommand::Startup && state.shutdown &&
        (!state.shutdown_pending || state.override_shutdown)) {
        state.shutdown = false;
        state.starting = false;
        state.startup_requested = true;
        state.pending_command = NativePowerCommand::None;
        return true;
    }
    return false;
}

bool request_shutdown_override(ThermalPowerState& state) {
    if(state.terminal_state>=4) return false;
    if (state.shutdown || !state.shutdown_pending || state.override_shutdown) return false;
    state.override_shutdown = true;
    return true;
}

void advance_power_startup(ThermalPowerState& state, std::uint32_t now_tick,
                           std::uint32_t startup_jitter_ticks) {
    if(state.terminal_state>=4) return;
    if (state.shutdown) return;
    if (state.startup_requested) {
        if (startup_jitter_ticks >= kPowerStartupJitterTicks)
            throw std::invalid_argument("native startup RNG sample must be below 362");
        state.startup_requested = false;
        state.starting = true;
        state.transition_tick = now_tick + kThermalShutdownDelayTicks + startup_jitter_ticks;
    } else if (state.starting && std::bit_cast<std::int32_t>(state.transition_tick) <
                                  std::bit_cast<std::int32_t>(now_tick)) {
        // The binary compares signed absolute deadlines here, unlike the thermal
        // elapsed-time checks; retain that distinction even across clock rollover.
        state.starting = false;
    }
}

ThermalPowerEvents update_thermal_power(ThermalPowerState& state, float heat, std::uint32_t now_tick,
    float heat_delta) {
    ThermalPowerEvents events;
    if(state.terminal_state>=4) return events;
    // Pending shutdown is checked before classifying the new heat value. Cooling
    // into the safe region does not cancel a previously scheduled shutdown.
    if (state.shutdown_pending && !state.override_shutdown && !state.shutdown &&
        std::bit_cast<std::int32_t>(now_tick - state.transition_tick) >
            static_cast<std::int32_t>(kThermalShutdownDelayTicks)) {
        state.shutdown = true;
        state.starting = false;
        state.startup_requested = false;
        state.transition_tick = now_tick;
        events.shutting_down = true; // FUN_10030660(0xd)
    }
    if (heat > kThermalDamageHeat) return events; // thermal_damage_decision
    if (heat > kThermalShutdownWarningHeat) {
        if (!state.shutdown_pending) {
            state.shutdown_pending = true;
            state.transition_tick = now_tick;
            if (!state.shutdown_announced) {
                state.shutdown_announced = true;
                events.shutdown_initiated = true;
            }
        }
    } else if (heat > kThermalCriticalHeat) {
        if (!state.critical_warned && heat_delta > 0.0f) { // (int)fVar4 > 0
            state.critical_warned = true;
            state.critical_tick = now_tick;
            events.critical = true;
        }
    } else if (!state.shutdown_pending) {
        // 0x2d4 ticks after the warning the latch may be said again; flag 0x1000 clears.
        if (state.critical_warned && std::bit_cast<std::int32_t>(now_tick - state.critical_tick) >
                                         static_cast<std::int32_t>(kThermalRestartDelayTicks))
            state.critical_warned = false;
        state.shutdown_announced = false;
    } else {
        if (state.shutdown && std::bit_cast<std::int32_t>(now_tick - state.transition_tick) >
                                  static_cast<std::int32_t>(kThermalRestartDelayTicks)) {
            state.shutdown = false;
            state.shutdown_pending = false;
            state.starting = false;
            state.startup_requested = true;
        }
        if (state.override_shutdown) {
            state.override_shutdown = false;
            state.shutdown_pending = false;
        }
    }
    return events;
}

ThermalDamageDecision thermal_damage_decision(const ThermalPowerState& state,
    float heat, std::uint32_t now_tick, std::uint32_t elapsed_ticks,
    bool damage_immune, std::optional<std::uint32_t> random_sample) {
    if (heat <= kThermalDamageHeat || damage_immune) return {};
    if (!state.override_shutdown) {
        return {std::bit_cast<std::int32_t>(now_tick - state.transition_tick) >
                    static_cast<std::int32_t>(kThermalDestructionDelayTicks) ?
                    ThermalDamageAction::Destroy : ThermalDamageAction::None, 0};
    }
    if (elapsed_ticks == 0) return {};
    if (elapsed_ticks > 4000) return {ThermalDamageAction::UnsupportedClockStep, 0};
    const auto bound = 4000 / elapsed_ticks;
    if (!random_sample) return {ThermalDamageAction::None, bound};
    if (*random_sample >= bound)
        throw std::invalid_argument("native thermal RNG sample is outside its requested range");
    return {*random_sample < 3 ? ThermalDamageAction::AmmoExplosion : ThermalDamageAction::None, bound};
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
