#include "mech2/vertical.hpp"

#include <bit>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
void near(float actual, float expected, const char* message, float tolerance = 0.0001f) {
    check(std::isfinite(actual) && std::abs(actual - expected) <= tolerance, message);
}
template <typename F> void rejects(F operation) {
    try { operation(); } catch (const std::invalid_argument&) { return; }
    throw std::runtime_error("invalid vertical input was accepted");
}
}

int main() {
    try {
        // PLNT conversion and FUN_100196a0's pre-contact quadratic integration.
        near(mech2::native_vertical_gravity(1.0f), 0.0296f, "native Earth gravity");
        near(mech2::native_vertical_gravity(0.5f), 0.0148f, "native half gravity");
        const auto falling = mech2::native_vertical_axis(-1.0f, -0.0296f, 10);
        near(falling.velocity, -1.296f, "fall velocity");
        near(falling.displacement, -11.48f, "fall displacement must use initial velocity");
        const auto rising = mech2::native_vertical_axis(1.0f, -0.0296f, 10);
        near(rising.velocity, 0.704f, "rising velocity");
        near(rising.displacement, 8.52f, "rising displacement");
        const auto idle = mech2::native_vertical_axis(0.0f, 0.0f, 10);
        near(idle.displacement, 0.0f, "supported idle axis");
        const auto no_time = mech2::native_vertical_axis(-3.0f, -0.0296f, 0);
        near(no_time.velocity, -3.0f, "zero-time velocity");
        near(no_time.displacement, 0.0f, "zero-time displacement");

        // Strict bit-exact threshold, signed velocity, and per-leg amount.
        constexpr float threshold = -std::bit_cast<float>(std::uint32_t{0x41813b10});
        near(mech2::native_landing_damage(threshold), 0.0f, "threshold must be exclusive");
        check(mech2::native_landing_damage(std::nextafter(
                  threshold, -std::numeric_limits<float>::infinity())) > 0.0f,
              "first damaging velocity below threshold");
        near(mech2::native_landing_damage(-20.0f), 5.952381f, "damage per leg");
        near(mech2::native_landing_damage(-20.0f, false), 0.0f, "fall-damage option gate");
        near(mech2::native_landing_damage(20.0f), 0.0f, "upward speed cannot cause fall damage");

        // Terrain contact preserves the original two distinct height thresholds.
        const auto airborne = mech2::native_ground_contact(1201.0f, -20.0f, 1000.0f, 100.0f);
        check(airborne.airborne && !airborne.grounded && !airborne.landed,
              "airborne above twice model clearance");
        const auto near_ground = mech2::native_ground_contact(1150.0f, -20.0f, 1000.0f, 100.0f);
        check(!near_ground.airborne && !near_ground.grounded && !near_ground.landed,
              "cleared airborne flag does not imply support");
        near(near_ground.position_y, 1150.0f, "positive gap must not snap");
        const auto touching = mech2::native_ground_contact(1100.0f, -20.0f, 1000.0f, 100.0f);
        check(touching.grounded && !touching.landed, "exact terrain contact");
        near(touching.velocity, -20.0f, "exact contact keeps velocity until penetration");
        const auto landed = mech2::native_ground_contact(1099.0f, -20.0f, 1000.0f, 100.0f);
        check(landed.grounded && landed.landed && !landed.airborne, "landing flags");
        near(landed.position_y, 1100.0f, "ground clearance snap");
        near(landed.velocity, 0.0f, "landing stops vertical motion");
        near(landed.damage_per_leg, 5.952381f, "landing captures impact speed before stop");
        const auto disabled = mech2::native_ground_contact(1099.0f, -20.0f, 1000.0f, 100.0f, false);
        near(disabled.damage_per_leg, 0.0f, "disabled damage still snaps to terrain");
        check(disabled.landed, "disabled damage must not disable contact");

        constexpr float epsilon = std::bit_cast<float>(std::uint32_t{0x33d6bf95});
        const auto within_epsilon = mech2::native_ground_contact(1.0e-6f + epsilon * 0.5f,
                                                                0, 0, 1.0e-6f);
        check(within_epsilon.grounded && !within_epsilon.landed,
              "positive sub-epsilon gap sets support without snap");
        check(!mech2::native_ground_contact(1.0e-6f + epsilon * 2.0f,
                                           0, 0, 1.0e-6f).grounded,
              "above-epsilon gap cannot support");
        check(mech2::native_ground_contact(epsilon * 0.5f, 0, 0, 0.0f).airborne,
              "zero-clearance airborne threshold remains distinct");
        check(!mech2::native_ground_contact(2.0f + 1.0f, 0, 0, 1.0f).grounded,
              "positive gap must not set grounded");

        // Slope alters next scalar speed; preserve sign and strict deadband.
        near(mech2::native_terrain_slope_speed_adjustment(0, 1, 0, 1, 0.0296f, 181, true),
             0.00008175049f, "slope adjustment magnitude", 1.0e-9f);
        near(mech2::native_terrain_slope_speed_adjustment(0, 1, 0, -1, 0.0296f, 181, true),
             -0.00008175049f, "opposite heading slope sign", 1.0e-9f);
        near(mech2::native_terrain_slope_speed_adjustment(0.125f, 0, 1, 0, 0.0296f, 181, true),
             0.0f, "slope deadband exclusive boundary");
        near(mech2::native_terrain_slope_speed_adjustment(1, 0, 1, 0, 0.0296f, 181, false),
             0.0f, "airborne ignores slope");
        near(mech2::native_terrain_slope_speed_adjustment(0, 1, 1, 0, 0.0296f, 181, true),
             0.0f, "contour heading ignores slope");

        rejects([] { (void)mech2::native_vertical_gravity(-1.0f); });
        rejects([] { (void)mech2::native_vertical_axis(0, 0, -1); });
        rejects([] { (void)mech2::native_ground_contact(0, 0, 0, -1); });
        rejects([] { (void)mech2::native_landing_damage(std::numeric_limits<float>::quiet_NaN()); });
        rejects([] { (void)mech2::native_terrain_slope_speed_adjustment(0, 1, 0, 1, 1, -1, true); });
        std::cout << "vertical tests passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
