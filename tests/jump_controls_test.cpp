#include "mech2/jump_controls.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
void near(float actual, float expected, const char* message) {
    check(std::isfinite(actual) && std::abs(actual - expected) < 0.00001f, message);
}
template <typename F> void rejects(F operation) {
    try { operation(); } catch (const std::invalid_argument&) { return; }
    throw std::runtime_error("invalid jump controls input was accepted");
}
}

int main() {
    try {
        auto absent = mech2::initialize_native_jump(0, 75.0f);
        auto sentinel = mech2::initialize_native_jump(-1, 75.0f);
        check(absent.fuel_ticks == -2 && absent.jet_count == 0, "no-jet sentinel");
        check(sentinel.fuel_ticks == -1 && sentinel.jet_count == 0, "negative-MEK sentinel");
        near(absent.vertical_acceleration, 0.0f, "absent jet acceleration");
        check(!mech2::native_jump_controls(absent, true, true, 181, 1.0f).commanded,
              "absent jets must not select jump controller");
        check(!mech2::native_jump_controls(sentinel, false, true, 181, 1.0f).commanded,
              "negative-MEK sentinel must not select jump controller");
        check(absent.fuel_ticks == -2 && sentinel.fuel_ticks == -1,
              "sentinel tanks must not recharge");
        near(mech2::native_jump_fuel_percent(absent), 0.0f, "absent HUD fuel");

        auto jets = mech2::initialize_native_jump(5, 6.0f);
        check(jets.fuel_ticks == 1810 && jets.jet_count == 5, "positive jets fuel capacity");
        near(jets.vertical_acceleration, 0.098666667f, "MEK movement-rating denominator, not tonnage");
        near(mech2::native_jump_fuel_percent(jets), 100.0f, "initial HUD fuel");
        const auto burn = mech2::native_jump_controls(jets, true, true, 181, -0.5f);
        check(burn.commanded && burn.thrusting && jets.fuel_ticks == 1629, "one-second burn");
        near(burn.incoming_heat, 5.302734375f, "jump heat in native ticks");
        near(burn.yaw_target_deg_per_second, -90.0f, "jump yaw target");

        jets.fuel_ticks = 2;
        const auto last = mech2::native_jump_controls(jets, true, true, 2, 1.0f);
        check(last.commanded && !last.thrusting && jets.fuel_ticks == 0,
              "fuel is consumed before the thrust gate");
        near(last.incoming_heat, 0.0f, "emptying frame must not produce heat");
        near(last.yaw_target_deg_per_second, 0.0f, "emptying frame yaw must be zero");
        const auto empty = mech2::native_jump_controls(jets, true, true, 181, 1.0f);
        check(empty.commanded && !empty.thrusting && jets.fuel_ticks == 0,
              "held empty tank selects jump branch and cannot recharge");
        const auto off = mech2::native_jump_controls(jets, true, false, 181, 1.0f);
        check(!off.commanded && !off.thrusting && jets.fuel_ticks == 45,
              "non-powered state recharges despite held jump input");
        near(off.incoming_heat, 0.0f, "non-powered state must not produce jump heat");

        jets.fuel_ticks = 0;
        for (int frame = 0; frame < 4; ++frame) {
            (void)mech2::native_jump_controls(jets, false, true, 1, 0.0f);
        }
        check(jets.fuel_ticks == 0, "native recharge discards each frame's fractional quarter");
        (void)mech2::native_jump_controls(jets, false, true, 4, 0.0f);
        check(jets.fuel_ticks == 1, "four ticks in one frame recharge one tick");
        jets.fuel_ticks = 1809;
        (void)mech2::native_jump_controls(jets, false, true, 8, 0.0f);
        check(jets.fuel_ticks == 1811, "native recharge may temporarily overshoot capacity");
        near(mech2::native_jump_fuel_percent(jets), 100.0f, "HUD caps native overshoot");
        (void)mech2::native_jump_controls(jets, false, true, 0, 0.0f);
        check(jets.fuel_ticks == 1810, "following inactive update clamps overshoot");

        jets.fuel_ticks = 1;
        const auto bypass = mech2::native_jump_controls(jets, true, true, 181, 1.0f, true);
        check(bypass.thrusting && jets.fuel_ticks == 1, "local infinite-fuel consumption bypass");
        jets.fuel_ticks = 0;
        check(!mech2::native_jump_controls(jets, true, true, 181, 1.0f, true).thrusting,
              "consumption bypass cannot restore an empty tank");
        rejects([] { (void)mech2::initialize_native_jump(5, 0.0f); });
        rejects([] { (void)mech2::initialize_native_jump(5, -1.0f); });
        rejects([] { (void)mech2::initialize_native_jump(5,
                           std::numeric_limits<float>::infinity()); });
        rejects([&] { (void)mech2::native_jump_controls(jets, true, true, -1, 0.0f); });
        rejects([&] { (void)mech2::native_jump_controls(jets, true, true, 1,
                           std::numeric_limits<float>::quiet_NaN()); });
        std::cout << "jump controls tests passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
