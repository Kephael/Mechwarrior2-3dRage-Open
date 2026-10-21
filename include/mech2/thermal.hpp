#pragma once

#include <cstdint>
#include <optional>

namespace mech2 {

enum class ThermalDifficulty { Easy = 0, Normal = 1, Hard = 2 };

inline constexpr float kThermalCriticalHeat = 65.0f;
inline constexpr float kThermalShutdownWarningHeat = 80.0f;
inline constexpr float kThermalDamageHeat = 100.0f;
inline constexpr std::uint32_t kThermalShutdownDelayTicks = 1086;
inline constexpr std::uint32_t kThermalRestartDelayTicks = 724;
inline constexpr std::uint32_t kPowerStartupJitterTicks = 362;
inline constexpr std::uint32_t kThermalDestructionDelayTicks = 4525;

enum class NativePowerPhase { StartupRequested = 0, Starting = 1, Active = 2, Shutdown = 3, Dying = 4, Disabled = 5 };
enum class NativePowerCommand { Shutdown = -1, None = 0, Startup = 1 };

struct ThermalPowerState {
    bool shutdown{}; // Native power state 3.
    bool shutdown_pending{}; // Native flag 0x4, sticky until restart/override cleanup.
    bool override_shutdown{}; // Native flag 0x8.
    std::uint32_t transition_tick{};
    bool startup_requested{}; // Native state 0; defaults preserve an already active mission.
    bool starting{}; // Native state 1; transition_tick is its absolute deadline.
    NativePowerCommand pending_command{}; // Native DAT_101808ec latch.
    int terminal_state{}; // Native lifecycle states4/5, retained after damage.
    bool shutdown_announced{}; // Native flag 0x1000: "Shutdown sequence initiated" said.
    bool critical_warned{};    // DAT_10180350: "Heat level critical" latch (player).
    std::uint32_t critical_tick{}; // DAT_10071310: when it was said.
};

// The player's FUN_10016360 announcements: FUN_10030660(0) "Heat level critical",
// FUN_10030660(3) "Shutdown sequence initiated" with FUN_10031960(0xe9, 100), and
// FUN_10030660(0xd) "Shutting down".
struct ThermalPowerEvents {
    bool critical{}, shutdown_initiated{}, shutting_down{};
};

NativePowerPhase native_power_phase(const ThermalPowerState& state);
bool native_power_is_active(const ThermalPowerState& state);

// Both STARTUP_MECH (0x3d) and SHUTDOWN_MECH (0x3e) queue this same toggle.
// Dispatch after physics, before the mover controller. Blocked startup requests
// remain latched, matching FUN_1001b1a0.
void queue_power_toggle(ThermalPowerState& state);
bool dispatch_power_command(ThermalPowerState& state);

// FUN_1001e610: override is accepted only with a pending thermal shutdown while
// not shut down, and cannot be toggled off by pressing the command again.
bool request_shutdown_override(ThermalPowerState& state);

// Call after update_thermal_power, once per controller update. The caller supplies
// RNG(362), rather than silently substituting a host RNG. Only state 0 uses it.
void advance_power_startup(ThermalPowerState& state, std::uint32_t now_tick,
                           std::uint32_t startup_jitter_ticks);

// FUN_10016360 automatic power transitions after this frame's heat balance.
// Automatic restart enters state 0, then the normal startup sequence above.
// `heat_delta` is this frame's balance (incoming minus cooling, fVar4); the critical
// warning needs it positive.
ThermalPowerEvents update_thermal_power(ThermalPowerState& state, float heat, std::uint32_t now_tick,
    float heat_delta = 0.0f);

enum class ThermalDamageAction { None, Destroy, AmmoExplosion, UnsupportedClockStep };
struct ThermalDamageDecision {
    ThermalDamageAction action{};
    // Nonzero with no supplied sample means the caller must draw RNG(bound) and
    // query again. AmmoExplosion requests FUN_10016220 selection, not blanket damage.
    std::uint32_t random_bound{};
};

// Query after thermal transitions. Player damage immunity bypasses both branches.
// elapsed_ticks > 4000 in the override branch would divide by zero in the native
// RNG; report it explicitly instead of inventing behavior. No RNG or damage side
// effects occur in this helper. A supplied sample must be in [0, random_bound).
ThermalDamageDecision thermal_damage_decision(const ThermalPowerState& state,
    float heat, std::uint32_t now_tick, std::uint32_t elapsed_ticks,
    bool damage_immune = false, std::optional<std::uint32_t> random_sample = std::nullopt);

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
