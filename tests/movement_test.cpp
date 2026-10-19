#include "mech2/movement.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
void near(float actual, float expected, const char* message) {
    if (!std::isfinite(actual) || std::abs(actual - expected) > 0.0001f) {
        throw std::runtime_error(message);
    }
}

template <typename F> void rejects(F operation) {
    try { operation(); } catch (const std::invalid_argument&) { return; }
    throw std::runtime_error("invalid movement input was accepted");
}
}

int main() {
    try {
        // FUN_1003a280: 9.05 ticks / 36.2 ticks consumes a quarter of the gap.
        near(mech2::movement_response(0.0f, 20.0f, 0.05f, mech2::kSpeedResponseSeconds),
             5.0f, "speed response quarter step");
        near(mech2::movement_response(5.0f, 20.0f, 0.05f, mech2::kSpeedResponseSeconds),
             8.75f, "response must use the remaining gap");
        near(mech2::movement_response(8.0f, -4.0f, 0.1f, mech2::kSpeedResponseSeconds),
             2.0f, "response through zero");
        near(mech2::movement_response(8.0f, -4.0f, 3.0f, mech2::kSpeedResponseSeconds),
             -4.0f, "response overshoot clamp");
        near(mech2::movement_response(3.0f, 6.0f, 0.0f, 0.2f), 3.0f, "zero time");
        near(mech2::movement_response(0.0f, 90.0f, 0.1f, mech2::kPlayerTorsoResponseSeconds),
             45.0f, "player torso response");
        near(mech2::movement_response(0.0f, 90.0f, 0.1f, mech2::kNpcTorsoResponseSeconds),
             15.0f, "NPC torso response");

        // FUN_100196a0: accelerate by target gap / 45 ticks, integrate v*t+a*t*t/2.
        const auto first = mech2::native_ground_axis(0.0f, 9.0f, 9);
        near(first.velocity, 1.8f, "ground velocity ramp");
        near(first.displacement, 8.1f, "ground quadratic displacement");
        const auto long_step = mech2::native_ground_axis(3.0f, -9.0f, 90);
        near(long_step.velocity, -9.0f, "ground long step clamp");
        near(long_step.displacement, -270.0f, "ground long step integration");
        const auto stopped = mech2::native_ground_axis(0.1f, 0.0f, 20);
        near(stopped.velocity, 0.0f, "native velocity deadband");
        near(stopped.displacement, 0.0f, "native displacement deadband");

        near(mech2::native_ground_yaw_rate(0.0f, 1.0f), 90.0f, "stationary yaw");
        near(mech2::native_ground_yaw_rate(100.0f, 1.0f), 15.628336f, "fast yaw cap");
        near(mech2::native_ground_yaw_rate(0.0f, -0.5f), -45.0f, "yaw direction");
        near(mech2::native_maximum_ground_speed(5), 8.241758f, "MEK forward maximum");
        near(mech2::native_maximum_ground_speed(5, 0.5f), 16.483517f,
             "native gravity speed divisor");
        near(mech2::native_maximum_ground_speed(0), 0.0f, "zero walk MP");
        near(mech2::native_maximum_ground_speed(8) * mech2::kNativeSpeedToKph,
             85.925278f, "Timber Wolf 8 MP native speed conversion");
        rejects([] { (void)mech2::movement_response(0, 1, -1, 0.2f); });
        rejects([] { (void)mech2::movement_response(0, 1, 1, 0); });
        rejects([] { (void)mech2::native_ground_axis(0, 1, -1); });
        rejects([] { (void)mech2::native_maximum_ground_speed(-1); });
        rejects([] { (void)mech2::native_maximum_ground_speed(5, 0.0f); });
        std::cout << "movement tests passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
