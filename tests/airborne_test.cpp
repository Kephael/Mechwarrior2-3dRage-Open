#include "mech2/airborne.hpp"

#include <bit>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
void near(float actual, float expected, const char* message, float tolerance = 1e-5f) {
    if (!std::isfinite(actual) || std::abs(actual - expected) > tolerance) {
        throw std::runtime_error(std::string(message) + ": got " + std::to_string(actual));
    }
}
} // namespace

int main() {
    using namespace mech2;
    try {
        check(native_uses_airborne_motion(false, false, 0), "fall selects airborne branch");
        check(native_uses_airborne_motion(true, true, 1), "held fueled jets skip ground response");
        check(!native_uses_airborne_motion(true, true, 0), "empty tank preserves ground response");

        NativeAirborneInput in;
        in.gravity = 0.1f;
        in.jet_thrust = 0.4f;
        in.speed_coefficient = 25.6f; // Reference speed exactly 1 world unit/tick.
        in.fuel_ticks = 100;
        in.velocity = {2.0f, 0.0f, -1.0f};
        auto out = native_airborne_motion(in, 10);
        near(out.velocity.x, 2.0f, "free fall retains horizontal momentum");
        near(out.displacement.x, 20.0f, "free fall horizontal travel");
        near(out.velocity.y, -1.0f, "gravity is native acceleration");
        near(out.displacement.y, -5.0f, "gravity integrates quadratically");

        in.jump_held = true;
        out = native_airborne_motion(in, 10);
        near(out.velocity.y, 3.0f, "stationary vertical thrust subtracts gravity");
        near(out.displacement.y, 15.0f, "vertical thrust displacement");
        near(out.velocity.x, 2.0f, "vertical-only jets do not apply computed drag");

        in.velocity.y = 10.0f;
        out = native_airborne_motion(in, 1);
        near(out.acceleration.y, 0.1914f, "upward jet damping");
        in.vertical_damping_denominator = 50000.0f;
        out = native_airborne_motion(in, 1);
        near(out.acceleration.y, 0.0828f, "PLNT controls upward damping");
        in.vertical_damping_denominator = 100000.0f;
        in.velocity.y = -10.0f;
        out = native_airborne_motion(in, 1);
        near(out.acceleration.y, 0.3f, "falling thrust has no upward damping");

        in.velocity = {2.0f, 1.0f, 0.0f};
        in.jet_forward = true;
        out = native_airborne_motion(in, 1);
        near(out.acceleration.x, -2.9333334f, "directional jets apply recovered drag curve");
        near(out.acceleration.z, 0.4f, "forward jet follows cached heading");
        near(out.acceleration.y, -0.1f, "directional jets divert lift while rising");
        near(out.displacement.x, 0.5333333f, "directional drag quadratic displacement");
        in.velocity = {2.0f,1.0f,-1.0f};
        out = native_airborne_motion(in,1);
        near(out.acceleration.x,-3.4666667f,"diagonal drag uses approximate speed2.25");
        near(out.acceleration.z,2.1333334f,"diagonal direction divides by approximate speed");
        in.velocity = {2.0f,1.0f,0.0f};
        in.jet_backward = true;
        in.jet_left = true;
        in.jet_right = true;
        out = native_airborne_motion(in, 1);
        near(out.acceleration.x, -3.3333333f, "left direction wins conflicting input");
        near(out.acceleration.z, 0.0f, "left ignores forward and back");
        in.jet_left = false;
        out = native_airborne_motion(in, 1);
        near(out.acceleration.x, -2.5333333f, "right wins forward and backward");
        in.jet_right = false;
        in.jet_forward = false;
        out = native_airborne_motion(in, 1);
        near(out.acceleration.z, -0.4f, "backward jet direction");

        in.heading_sine = 1.0f;
        in.heading_cosine = 0.0f;
        in.velocity = {};
        in.jet_backward = false;
        in.jet_left = true;
        out = native_airborne_motion(in, 1);
        near(out.velocity.z, 0.4f, "direction rotates with heading");
        near(out.acceleration.y, 0.0f, "directional jets arrest acceleration when descending");
        in.velocity.y = std::bit_cast<float>(std::uint32_t{0x33d6bf95});
        out = native_airborne_motion(in, 1);
        near(out.acceleration.y, -0.1f, "directional vertical threshold equality keeps gravity");
        in.velocity.y = 0.0f;
        in.rudder = 0.001f;
        in.velocity = {2.0f, -1.0f, 0.0f};
        out = native_airborne_motion(in, 5);
        near(out.velocity.x, 2.0f, "rudder suppresses directional thrust and drag");
        near(out.velocity.y, -1.0f, "rudder removes downward acceleration below epsilon");
        near(out.displacement.y, -5.0f, "rudder does not reset falling velocity");

        in.rudder = std::bit_cast<float>(std::uint32_t{0x33d6bf95});
        out = native_airborne_motion(in, 1);
        near(out.acceleration.z, 0.0f, "rudder threshold equality suppresses directional jets");

        in.rudder = 0.0f;
        in.jet_left = false;
        in.fuel_ticks = 0;
        out = native_airborne_motion(in, 2);
        near(out.velocity.y, -1.2f, "exhausted fuel disables thrust");
        in.fuel_ticks = 100;
        in.operational = false;
        out = native_airborne_motion(in, 2);
        near(out.velocity.y, -1.2f, "nonoperational mover has no thrust");
        in.grounded = true;
        in.velocity = {};
        out = native_airborne_motion(in, 2);
        near(out.velocity.y, 0.0f, "ground support suppresses gravity without thrust");

        in.grounded = false;
        in.velocity = {0.0624f, 1.0f, -0.0625f};
        out = native_airborne_motion(in, 10);
        near(out.velocity.x, 0.0f, "strict horizontal deadband zeroes velocity");
        near(out.displacement.x, 0.0f, "horizontal deadband discards displacement too");
        near(out.velocity.z, -0.0625f, "deadband equality survives");
        near(out.displacement.z, -0.625f, "deadband equality displacement survives");
        out = native_airborne_motion(in, 0);
        near(out.velocity.x, in.velocity.x, "zero-time adapter preserves state");
        near(out.displacement.y, 0.0f, "zero-time adapter does not advance");
        std::cout << "airborne movement regressions passed\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
