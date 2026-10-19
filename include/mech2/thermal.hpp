#pragma once

#include <cstdint>

namespace mech2 {

enum class ThermalDifficulty { Easy = 0, Normal = 1, Hard = 2 };

inline constexpr float kThermalCriticalHeat = 65.0f;
inline constexpr float kThermalShutdownWarningHeat = 80.0f;
inline constexpr float kThermalDamageHeat = 100.0f;
inline constexpr std::uint32_t kThermalShutdownDelayTicks = 1086;
inline constexpr std::uint32_t kThermalRestartDelayTicks = 724;

struct ThermalPowerState {
    bool shutdown{}; // Native power state 3; other native states are outside this subset.
    bool shutdown_pending{}; // Native flag 0x4, sticky until restart/override cleanup.
    bool override_shutdown{}; // Native flag 0x8.
    std::uint32_t transition_tick{};
};

// FUN_10016360 automatic power transitions after this frame's heat balance.
// Manual startup/shutdown dispatch, warnings and >100 heat damage are separate.
void update_thermal_power(ThermalPowerState& state, float heat, std::uint32_t now_tick);

// MEK +12 is dissipation capacity, not the physical number of double sinks.
// Returns heat points removed per original simulation tick, before the state-3
// (reactor shutdown) multiplier. FUN_1003efc0, 0x1003f634..0x1003f72e.
float heat_sink_cooling_per_tick(int dissipation_capacity, int ambient_temperature,
                                ThermalDifficulty difficulty = ThermalDifficulty::Normal,
                                bool player = true);

// Apply the heat balance from FUN_10016360. incoming_heat is this frame's
// accumulator (weapons and other sources), not heat per second. The caller owns
// the original clock conversion and power-state transitions.
float cool_heat(float heat, float incoming_heat, float cooling_per_tick,
                int elapsed_ticks, bool reactor_shutdown);

} // namespace mech2
