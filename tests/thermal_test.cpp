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

    // The original tick clock wraps; short elapsed intervals remain valid.
    power = {};
    mech2::update_thermal_power(power, 90, 0xfffffff0u);
    mech2::update_thermal_power(power, 90, 0x430u); // 1088 elapsed across wrap.
    check(power.shutdown);
    std::cout << "Thermal coefficient, heat balance and power transition tests passed\n";
}
