#include "mech2/movement.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace mech2 {

float movement_response(float current, float target, float elapsed_seconds,
                        float response_seconds) {
    if (!std::isfinite(current) || !std::isfinite(target) ||
        !std::isfinite(elapsed_seconds) || !std::isfinite(response_seconds) ||
        elapsed_seconds < 0.0f || response_seconds <= 0.0f) {
        throw std::invalid_argument("invalid movement response input");
    }
    const float remaining = target - current;
    if (std::abs(remaining) < 1.0e-7f) return target;
    const float fraction = std::min(elapsed_seconds / response_seconds, 1.0f);
    return current + remaining * fraction;
}

float speed_response(float current, float target, float elapsed_seconds, float response_seconds) {
    if (std::abs(target / kMovementTicksPerSecond - current / kMovementTicksPerSecond) < 1.0e-7f) return target;
    return movement_response(current, target, elapsed_seconds, response_seconds);
}

NativeGroundAxis native_ground_axis(float velocity, float target_velocity,
                                   std::int32_t elapsed_ticks) {
    if (!std::isfinite(velocity) || !std::isfinite(target_velocity) || elapsed_ticks < 0) {
        throw std::invalid_argument("invalid native ground movement input");
    }
    const float ticks = static_cast<float>(elapsed_ticks);
    const float acceleration = (target_velocity - velocity) / std::max(ticks, 45.0f);
    NativeGroundAxis result{
        velocity + acceleration * ticks,
        (velocity + 0.5f * acceleration * ticks) * ticks};
    // The original independently stops each horizontal axis at this threshold.
    if (std::abs(result.velocity) < 0.0625f) result = {};
    return result;
}

float native_ground_yaw_rate(float native_speed, float normalized_rudder) {
    if (!std::isfinite(native_speed) || !std::isfinite(normalized_rudder)) {
        throw std::invalid_argument("invalid native yaw input");
    }
    const float angle = std::min(native_speed * kNativeSpeedToKph, 80.0f);
    return std::cos(angle * std::numbers::pi_v<float> / 180.0f) *
           normalized_rudder * 90.0f;
}

float native_maximum_ground_speed(std::int32_t walk_mp, float gravity_multiplier) {
    if (walk_mp < 0 || !std::isfinite(gravity_multiplier) || gravity_multiplier <= 0.0f) {
        throw std::invalid_argument("invalid native maximum speed input");
    }
    const float native_gravity = gravity_multiplier * 0.0296f;
    const float speed_divisor = native_gravity * 33.783783f;
    const float speed_coefficient = static_cast<float>(walk_mp) * 105.49451f / speed_divisor;
    return speed_coefficient * 0.015625f;
}

} // namespace mech2
