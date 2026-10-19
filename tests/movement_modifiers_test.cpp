#include "mech2/movement_modifiers.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
void check(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
void near(float actual, float expected, const char* message) {
    check(std::isfinite(actual) && std::abs(actual - expected) <= 1.0e-6f, message);
}
template <typename F> void rejects(F operation) {
    try { operation(); } catch (const std::invalid_argument&) { return; }
    throw std::runtime_error("invalid movement modifier input was accepted");
}
}

int main() {
    try {
        using namespace mech2;
        near(native_throttle_target(1.0f, 0.0f, 0.8f), 0.8f,
             "critical damage reduces throttle target before smoothing");
        near(native_throttle_target(0.0f, 0.0f, 1.0f), 0.0f, "neutral throttle");
        near(native_throttle_target(0.0f, 1.0f, 0.0f), 0.125f,
             "turn creep bypasses input damage multiplier");
        near(native_throttle_target(0.0f, 1.0f, 1.0f, true), 0.0f,
             "type2 object does not request turn creep");
        near(native_throttle_target(0.0f, 0.0f, 1.0f, false, true), 0.125f,
             "feet to torso requests creep with neutral rudder");
        near(native_throttle_target(0.0f, 1.0e-12f, 1.0f), 0.0f,
             "rudder epsilon applies in original input units");

        auto speed = native_ground_speed_command(1.0f, 10.0f, false, false, false, true);
        near(speed.target, 10.0f, "MASC needs animation phase gate");
        check(!speed.extend_response, "inactive phase preserves previous response duration");
        speed = native_ground_speed_command(1.0f, 10.0f, false, true, false, true);
        near(speed.target, 15.0f, "MASC increases target by fifty percent");
        check(speed.extend_response, "animation phase stores half second response");
        near(native_ground_speed_command(0.5f, 10.0f, true, true, false, true).target,
             -3.75f, "reverse half speed precedes MASC multiplier");
        near(native_ground_speed_command(1.0f, 10.0f, false, true, true, true).target,
             10.0f, "held jump command suppresses MASC speed branch");
        check(!native_ground_speed_command(1, 10, false, true, true, true).extend_response,
              "jump does not overwrite response duration");
        near(native_ground_speed_command(1, 10, false, true, false, true, false).target,
             10.0f, "MASC bonus is player only");
        near(native_ground_speed_command(0.03125f, 32, false, false, false, false).target,
             1.0f, "exact native throttle deadband boundary advances");
        near(native_ground_speed_command(std::nextafter(0.03125f, 0.0f), 32,
             false, false, false, false).target, 0.0f, "below native deadband stops");

        for (auto item : {5501, 5502, 5551, 5602, 5651, 5800, 5850}) {
            near(native_movement_critical_multiplier(1.0f, item), 0.899993896484375f,
                 "component critical uses exact native decrement");
        }
        float multiplier = 1.0f;
        for (int n = 0; n < 9; ++n) multiplier = native_movement_critical_multiplier(multiplier, 5501);
        near(multiplier, 0.4f, "nonzero damage multiplier floors at forty percent");
        near(native_movement_critical_multiplier(0.05f, 5501), 0.0f,
             "negative critical result clamps to zero before nonzero floor");
        near(native_movement_critical_multiplier(0.9f, 5301), 0.9f,
             "arm critical does not decrement movement multiplier");

        NativeMascState masc{true, 0};
        float heat = 8.0f;
        check(!native_masc_check_due(masc, 181, true, true, false), "strict MASC check interval");
        check(native_masc_check_due(masc, 182, true, true, false), "MASC check after 181 ticks");
        check(!native_masc_check(masc, 182, true, true, false, true, true, 11, heat),
              "ordinary retained RNG draw does not malfunction");
        check(masc.last_check_tick == 182 && masc.enabled, "check timestamp advances on miss");
        check(!native_masc_check_due(masc, 363, true, true, false), "interval measured from prior draw");
        check(!native_masc_check(masc, 364, true, true, false, false, true, 12, heat),
              "difficulty guard suppresses malfunction but consumes check");
        check(native_masc_check(masc, 546, true, true, false, true, true, 12, heat),
              "native draw twelve malfunctions when eligible");
        check(!masc.enabled, "malfunction disables MASC before speed target");
        near(heat, 10.0f, "malfunction increases persistent heat field by one quarter");
        masc = {true, 0xfffffff0u};
        check(native_masc_check_due(masc, 0x100u, true, true, false), "native tick wrap difference");
        check(!native_masc_check_due(masc, 0xffffff00u, true, true, false),
              "negative signed elapsed difference is not due");

        NativeLegCenterState center{true, 350.0f};
        auto command = native_center_legs(center, 5.0f, 30.0f, 30.0f);
        near(command.yaw_target, 55.0f, "centering selects positive fixed yaw");
        near(command.torso_target, 15.0f, "zero degree heading wrap compensation");
        near(command.torso_current, 15.0f, "centering compensation updates current instantly");
        command = native_center_legs(center, 5.0f, 12.0f, 10.0f);
        near(command.torso_target, 12.0f, "stationary legs preserve previous response target");
        command = native_center_legs(center, 5.0f, 1.0f, 1.0f);
        check(!command.completed && center.active, "exact one degree keeps centering active");
        command = native_center_legs(center, 6.0f, 0.5f, 0.5f);
        check(command.completed && !center.active, "strictly within one degree completes");
        near(command.yaw_target, 0.0f, "centering completion stops leg yaw target");
        near(command.torso_target, 0.0f, "centering completion zeroes torso target");
        near(command.torso_current, 0.0f, "centering completion zeroes torso current");
        center = {true, 175.0f};
        command = native_center_legs(center, 185.0f, -20.0f, -20.0f);
        near(command.yaw_target, -55.0f, "negative torso selects negative fixed yaw");
        near(command.torso_current, -30.0f, "signed heading wrap compensation");
        center = {true, 185.0f};
        command = native_center_legs(center, 175.0f, 20.0f, 20.0f);
        near(command.torso_current, 30.0f, "reverse signed heading wrap compensation");

        rejects([] { (void)native_throttle_target(-1, 0, 1); });
        rejects([] { (void)native_movement_critical_multiplier(-1, 5501); });
        rejects([] { (void)native_ground_speed_command(1, -1, false, false, false, false); });
        rejects([] {
            NativeMascState m{true, 0}; float h = 0;
            (void)native_masc_check(m, 182, true, true, false, true, true, 60, h);
        });
        rejects([] {
            NativeLegCenterState s{true, 0};
            (void)native_center_legs(s, std::numeric_limits<float>::infinity(), 0, 0);
        });
        std::cout << "movement modifier tests passed\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
