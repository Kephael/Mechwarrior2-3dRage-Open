#include "mech2/movement_modifiers.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace mech2 {
namespace {

float signed_heading(float degrees) {
    degrees = std::fmod(degrees, 360.0f);
    if (degrees > 180.0f) degrees -= 360.0f;
    if (degrees < -180.0f) degrees += 360.0f;
    return degrees;
}

} // namespace

float native_throttle_target(float requested_magnitude, float normalized_rudder,
                             float damage_multiplier, bool type2_object,
                             bool centering_legs) {
    if (!std::isfinite(requested_magnitude) || requested_magnitude < 0.0f ||
        !std::isfinite(normalized_rudder) || !std::isfinite(damage_multiplier) ||
        damage_multiplier < 0.0f) {
        throw std::invalid_argument("invalid native throttle input");
    }
    if (requested_magnitude != 0.0f) return requested_magnitude * damage_multiplier;
    // Native rudder has range +/-1024; its epsilon comparison occurs before
    // normalization. Centering takes this branch even with neutral rudder.
    if (!type2_object && (std::abs(normalized_rudder * 1024.0f) >= 1.0e-7f || centering_legs)) {
        return 0.125f;
    }
    return 0.0f;
}

NativeSpeedCommand native_ground_speed_command(float smoothed_throttle,
    float maximum_native_speed, bool reverse, bool animation_speed_gate,
    bool jump_commanded, bool masc_enabled, bool player) {
    if (!std::isfinite(smoothed_throttle) || !std::isfinite(maximum_native_speed) ||
        smoothed_throttle < 0.0f || maximum_native_speed < 0.0f) {
        throw std::invalid_argument("invalid native speed command input");
    }
    float target = smoothed_throttle >= 0.03125f
        ? maximum_native_speed * smoothed_throttle : 0.0f;
    if (reverse) target *= -0.5f;
    const bool extend = !jump_commanded && animation_speed_gate;
    if (extend && masc_enabled && player) target = target * 0.5f + target;
    return {target, extend};
}

float native_movement_critical_multiplier(float current, std::uint16_t component_id) {
    if (!std::isfinite(current) || current < 0.0f) {
        throw std::invalid_argument("invalid native movement damage multiplier");
    }
    // The dispatcher rounds component instance IDs down to their tens group.
    const unsigned group = component_id / 10 * 10;
    switch (group) {
    case 5500: // Hip
    case 5550: // Upper leg
    case 5600: // Lower leg
    case 5650: // Foot
    case 5800: // Engine (also disables jets in the full critical dispatcher)
    case 5850: // Gyro
        current = std::max(0.0f, current - 0.100006103515625f);
        break;
    default:
        return current;
    }
    if (std::abs(current) >= 1.0e-7f && current < 0.4f) current = 0.4f;
    return current;
}

bool native_masc_check_due(const NativeMascState& state, std::uint32_t now,
                          bool player, bool animation_speed_gate, bool jump_commanded) {
    // The executable compares a signed elapsed tick difference against 181.
    const std::uint32_t difference = now - state.last_check_tick;
    return state.enabled && player && animation_speed_gate && !jump_commanded &&
           difference > 181 && difference <= 0x7fffffffu;
}

bool native_masc_check(NativeMascState& state, std::uint32_t now,
    bool player, bool animation_speed_gate, bool jump_commanded,
    bool malfunction_allowed, bool operational, int random_draw,
    float& persistent_heat) {
    if (!std::isfinite(persistent_heat)) {
        throw std::invalid_argument("invalid native MASC persistent heat");
    }
    if (!native_masc_check_due(state, now, player, animation_speed_gate, jump_commanded)) {
        return false;
    }
    if (random_draw < 0 || random_draw >= 60) {
        throw std::invalid_argument("native MASC draw outside RNG(60) range");
    }
    state.last_check_tick = now;
    if (random_draw != 12 || !malfunction_allowed || !operational) return false;
    state.enabled = false;
    persistent_heat = persistent_heat * 0.25f + persistent_heat;
    return true;
}

NativeLegCenterCommand native_center_legs(NativeLegCenterState& state,
    float heading_deg, float torso_target, float torso_current) {
    if (!std::isfinite(heading_deg) || !std::isfinite(torso_target) ||
        !std::isfinite(torso_current) || !std::isfinite(state.previous_heading_deg)) {
        throw std::invalid_argument("invalid native leg centering input");
    }
    NativeLegCenterCommand result{0.0f, torso_target, torso_current, false};
    if (!state.active) return result;

    float current_heading = signed_heading(heading_deg);
    const float previous_heading = signed_heading(state.previous_heading_deg);
    if (current_heading > 90.0f && previous_heading < -90.0f) current_heading -= 360.0f;
    else if (previous_heading > 90.0f && current_heading < -90.0f) current_heading += 360.0f;
    const float delta = current_heading - previous_heading;
    if (std::abs(torso_current) < 1.0f) {
        state.active = false;
        result = {0.0f, 0.0f, 0.0f, true};
    } else {
        // Direction is selected from current torso orientation before applying
        // this frame's heading compensation, as in the native controller.
        result.yaw_target = torso_current > 1.0e-7f ? 55.0f : -55.0f;
        if (delta != 0.0f) {
            result.torso_target = torso_current - delta;
            result.torso_current = result.torso_target;
        }
    }
    state.previous_heading_deg = heading_deg;
    return result;
}

} // namespace mech2
