#include "mech2/thermal.hpp"

#include <bit>
#include <stdexcept>
#include <cstdint>
#include <iostream>

namespace {

void check(bool condition) {
    if (!condition) throw std::runtime_error("thermal regression failed");
}


void expect_coefficient(int temperature, mech2::ThermalDifficulty difficulty,
                        std::uint32_t expected, bool player = true) {
    const float result = mech2::heat_sink_cooling_per_tick(1, temperature, difficulty, player);
    check(std::bit_cast<std::uint32_t>(result) == expected);
}

} // namespace

int main() {
    using mech2::ThermalDifficulty;
    // Exact float bit patterns from 0x1003f64a..0x1003f71e, including the strict
    // environment boundaries and the separate player/NPC difficulty branches.
    for (const int temperature : {-30, 0, 50}) {
        expect_coefficient(temperature, ThermalDifficulty::Normal, 0x3a480000);
        expect_coefficient(temperature, ThermalDifficulty::Easy, 0x3a8c0000);
        expect_coefficient(temperature, ThermalDifficulty::Hard, 0x3a340000);
    }
    expect_coefficient(-31, ThermalDifficulty::Normal, 0x3ac80000);
    expect_coefficient(51, ThermalDifficulty::Normal, 0x3a340000);
    expect_coefficient(-31, ThermalDifficulty::Easy, 0x3b0c0000);
    expect_coefficient(51, ThermalDifficulty::Easy, 0x3a8c0000);
    expect_coefficient(-31, ThermalDifficulty::Hard, 0x3a870000);
    expect_coefficient(51, ThermalDifficulty::Hard, 0x3a100000);
    for (const auto difficulty : {ThermalDifficulty::Easy, ThermalDifficulty::Hard}) {
        expect_coefficient(-31, difficulty, 0x3ac80000, false);
        expect_coefficient(25, difficulty, 0x3a480000, false);
        expect_coefficient(51, difficulty, 0x3a340000, false);
    }

    // 32 MEK capacity (Timber Wolf Prime) removes exactly 6.25 heat in 256
    // ticks, doubled in original power state 3. This tests explicit clock units
    // without assuming a host frame duration or a rounded ticks/second value.
    const float cooling = mech2::heat_sink_cooling_per_tick(32, 25);
    check(mech2::cool_heat(20.0f, 0.0f, cooling, 256, false) == 13.75f);
    check(mech2::cool_heat(20.0f, 0.0f, cooling, 256, true) == 7.5f);
    check(mech2::cool_heat(20.0f, 12.5f, cooling, 256, false) == 26.25f);
    check(mech2::cool_heat(2.0f, 0.0f, cooling, 256, false) == 0.0f);
    check(mech2::cool_heat(20.0f, 12.5f, cooling, 0, false) == 32.5f);
    check(mech2::heat_sink_cooling_per_tick(0, 25) == 0.0f);
    // Native automatic shutdown is delayed and has strict tick boundaries.
    mech2::ThermalPowerState power;
    mech2::update_thermal_power(power, 80, 100);
    check(!power.shutdown_pending);
    mech2::update_thermal_power(power, 90, 101);
    check(power.shutdown_pending && !power.shutdown && power.transition_tick == 101);
    mech2::update_thermal_power(power, 65, 1187); // Exactly 1086 elapsed; pending persists.
    check(power.shutdown_pending && !power.shutdown);
    mech2::update_thermal_power(power, 65, 1188);
    check(power.shutdown && power.transition_tick == 1188);
    mech2::update_thermal_power(power, 65, 1912); // Exactly 724 elapsed.
    check(power.shutdown);
    mech2::update_thermal_power(power, 66, 1913); // Warm reactor cannot restart yet.
    check(power.shutdown);
    mech2::update_thermal_power(power, 65, 1914);
    check(!power.shutdown && !power.shutdown_pending);
    check(mech2::native_power_phase(power) == mech2::NativePowerPhase::StartupRequested);
    mech2::advance_power_startup(power, 1914, 0);
    check(power.starting && !mech2::native_power_is_active(power));
    mech2::advance_power_startup(power, 3000, 0);
    check(power.starting); // Strict absolute deadline, not >=.
    mech2::advance_power_startup(power, 3001, 0);
    check(mech2::native_power_is_active(power));

    power = {};
    mech2::update_thermal_power(power, 100.01f, 2000); // Separate damage branch.
    check(!power.shutdown_pending);
    mech2::update_thermal_power(power, 100, 2001);
    check(power.shutdown_pending);
    power.override_shutdown = true;
    mech2::update_thermal_power(power, 90, 4000);
    check(!power.shutdown && power.shutdown_pending && power.override_shutdown);
    mech2::update_thermal_power(power, 65, 4001);
    check(!power.shutdown_pending && !power.override_shutdown);

    // FUN_10016360's announcements: the critical warning needs rising heat and latches for
    // 724 ticks below 65; "Shutdown sequence initiated" once per excursion; "Shutting down".
    power = {};
    auto events = mech2::update_thermal_power(power, 70, 10, 0.0f);
    check(!events.critical && !power.critical_warned);
    events = mech2::update_thermal_power(power, 71, 11, 1.0f);
    check(events.critical && power.critical_warned && power.critical_tick == 11);
    events = mech2::update_thermal_power(power, 72, 12, 1.0f);
    check(!events.critical);
    events = mech2::update_thermal_power(power, 85, 13, 1.0f);
    check(events.shutdown_initiated && power.shutdown_announced && power.shutdown_pending);
    events = mech2::update_thermal_power(power, 101, 14, 1.0f);
    check(!events.shutdown_initiated && !events.shutting_down);
    events = mech2::update_thermal_power(power, 101, 13 + 1087, 1.0f);
    check(events.shutting_down && power.shutdown);
    power = {};
    power.critical_warned = true;
    power.critical_tick = 0;
    power.shutdown_announced = true;
    mech2::update_thermal_power(power, 60, 724);
    check(power.critical_warned && !power.shutdown_announced);
    mech2::update_thermal_power(power, 60, 725);
    check(!power.critical_warned);
    // Straight past 100: no shutdown is scheduled, and the shared timer's age decides.
    power = {};
    power.transition_tick = 100;
    mech2::update_thermal_power(power, 120, 200, 5.0f);
    check(!power.shutdown_pending);
    check(mech2::thermal_damage_decision(power, 120, 100 + 4525, 1).action == mech2::ThermalDamageAction::None);
    check(mech2::thermal_damage_decision(power, 120, 100 + 4526, 1).action == mech2::ThermalDamageAction::Destroy);

    // The original tick clock wraps; short elapsed intervals remain valid.
    power = {};
    mech2::update_thermal_power(power, 90, 0xfffffff0u);
    mech2::update_thermal_power(power, 90, 0x430u); // 1088 elapsed across wrap.
    check(power.shutdown);

    // Both shipped power command IDs queue the same toggle. Manual shutdown
    // preserves the shared timer, and a held thermal flag blocks manual startup.
    power = {};
    power.transition_tick = 123;
    mech2::queue_power_toggle(power);
    check(power.pending_command == mech2::NativePowerCommand::Shutdown);
    check(mech2::dispatch_power_command(power));
    check(power.shutdown && power.transition_tick == 123);
    check(!mech2::dispatch_power_command(power));
    power.shutdown_pending = true;
    mech2::queue_power_toggle(power);
    check(!mech2::dispatch_power_command(power));
    check(power.pending_command == mech2::NativePowerCommand::Startup);
    check(!mech2::request_shutdown_override(power)); // Too late once shut down.
    power.override_shutdown = true;
    check(mech2::dispatch_power_command(power));
    check(power.startup_requested && !power.shutdown);
    check(power.pending_command == mech2::NativePowerCommand::None);
    mech2::advance_power_startup(power, 1000, 361);
    check(power.starting && power.transition_tick == 2447);
    mech2::advance_power_startup(power, 2447, 0);
    check(power.starting);
    mech2::advance_power_startup(power, 2448, 0);
    check(mech2::native_power_is_active(power));

    // Override requires an existing warning, is one-way until cool cleanup, and
    // suppresses the delayed shutdown without cancelling its pending flag.
    power = {};
    check(!mech2::request_shutdown_override(power));
    mech2::update_thermal_power(power, 90, 20);
    check(mech2::request_shutdown_override(power));
    check(!mech2::request_shutdown_override(power));
    mech2::update_thermal_power(power, 90, 2000);
    check(power.shutdown_pending && mech2::native_power_is_active(power));
    mech2::update_thermal_power(power, 65, 2001);
    check(!power.shutdown_pending && !power.override_shutdown);

    // Cancelling a startup with the same command shuts down and retains the
    // startup deadline, just as the manual dispatch does for every non-3 state.
    power = {};
    power.startup_requested = true;
    mech2::advance_power_startup(power, 500, 7);
    mech2::queue_power_toggle(power);
    check(mech2::dispatch_power_command(power));
    check(power.shutdown && !power.starting && power.transition_tick == 1593);

    // Non-overridden excess heat destroys only after 4525 ticks from the
    // shared timer. Player invulnerability bypasses both damage branches.
    using mech2::ThermalDamageAction;
    power = {};
    power.transition_tick = 200;
    check(mech2::thermal_damage_decision(power, 100, 5000, 9).action == ThermalDamageAction::None);
    check(mech2::thermal_damage_decision(power, 101, 4725, 9).action == ThermalDamageAction::None);
    check(mech2::thermal_damage_decision(power, 101, 4726, 9).action == ThermalDamageAction::Destroy);
    check(mech2::thermal_damage_decision(power, 101, 5000, 9, true).action == ThermalDamageAction::None);
    // The same +0x8c field can hold a future startup deadline. Native signed
    // subtraction must not interpret that deadline as billions of elapsed ticks.
    power.transition_tick = 6000;
    check(mech2::thermal_damage_decision(power, 101, 5000, 9).action == ThermalDamageAction::None);
    power.shutdown_pending = true;
    mech2::update_thermal_power(power, 101, 5000);
    check(!power.shutdown);
    power.override_shutdown = true;
    check(mech2::thermal_damage_decision(power, 101, 5000, 0).random_bound == 0);
    check(mech2::thermal_damage_decision(power, 101, 5000, 9).random_bound == 444);
    check(mech2::thermal_damage_decision(power, 101, 5000, 9, false, 2).action ==
          ThermalDamageAction::AmmoExplosion);
    check(mech2::thermal_damage_decision(power, 101, 5000, 9, false, 3).action ==
          ThermalDamageAction::None);
    check(mech2::thermal_damage_decision(power, 101, 5000, 2000, false, 1).action ==
          ThermalDamageAction::AmmoExplosion);
    check(mech2::thermal_damage_decision(power, 101, 5000, 4001).action ==
          ThermalDamageAction::UnsupportedClockStep);
    bool rejected = false;
    try { (void)mech2::thermal_damage_decision(power, 101, 5000, 9, false, 444); }
    catch (const std::invalid_argument&) { rejected = true; }
    check(rejected);
    power = {};
    power.startup_requested = true;
    rejected = false;
    try { mech2::advance_power_startup(power, 0, 362); }
    catch (const std::invalid_argument&) { rejected = true; }
    check(rejected && power.startup_requested);
    std::cout << "Thermal coefficient, heat balance and power transition tests passed\n";
}
