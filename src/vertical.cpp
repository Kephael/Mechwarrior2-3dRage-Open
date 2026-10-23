#include "mech2/vertical.hpp"

#include <bit>
#include <cmath>
#include <stdexcept>

namespace mech2 {
namespace {
constexpr float kContactEpsilon = std::bit_cast<float>(std::uint32_t{0x33d6bf95});
constexpr float kLandingDamageThreshold = std::bit_cast<float>(std::uint32_t{0x41813b10});
constexpr float kLandingDamageScale = std::bit_cast<float>(std::uint32_t{0xbfc61867});
}

float native_vertical_gravity(float gravity_multiplier) {
    if (!std::isfinite(gravity_multiplier) || gravity_multiplier < 0.0f) {
        throw std::invalid_argument("invalid native gravity multiplier");
    }
    return gravity_multiplier * 0.0296f;
}

NativeVerticalAxis native_vertical_axis(float velocity, float acceleration,
                                        std::int32_t elapsed_ticks) {
    if (!std::isfinite(velocity) || !std::isfinite(acceleration) || elapsed_ticks < 0) {
        throw std::invalid_argument("invalid native vertical movement input");
    }
    const float velocity_change = acceleration * static_cast<float>(elapsed_ticks);
    return {velocity + velocity_change,
            (velocity + 0.5f * velocity_change) * static_cast<float>(elapsed_ticks)};
}

float native_landing_damage(float velocity, bool enabled) {
    if (!std::isfinite(velocity)) {
        throw std::invalid_argument("invalid native landing velocity");
    }
    if (!enabled || velocity >= -kLandingDamageThreshold) return 0.0f;
    return (velocity + kLandingDamageThreshold) * kLandingDamageScale;
}

NativeGroundContact native_ground_contact(float proposed_y, float velocity,
                                          float terrain_y, float clearance,
                                          bool falling_damage_enabled) {
    if (!std::isfinite(proposed_y) || !std::isfinite(velocity) ||
        !std::isfinite(terrain_y) || !std::isfinite(clearance) || clearance < 0.0f) {
        throw std::invalid_argument("invalid native ground contact input");
    }
    const float gap = (proposed_y - clearance) - terrain_y;
    NativeGroundContact result{proposed_y, velocity, false, gap > clearance, false, 0.0f};
    if (result.airborne || gap >= kContactEpsilon) return result;
    result.grounded = true;
    if (gap < 0.0f) {
        result.position_y = terrain_y + clearance;
        result.velocity = 0.0f;
        result.landed = true;
        result.damage_per_leg = native_landing_damage(velocity, falling_damage_enabled);
    }
    return result;
}

float native_terrain_slope_speed_adjustment(float normal_x, float normal_z,
                                           float heading_sine, float heading_cosine,
                                           float gravity, std::int32_t elapsed_ticks,
                                           bool grounded, float projection_threshold) {
    if (!std::isfinite(normal_x) || !std::isfinite(normal_z) ||
        !std::isfinite(heading_sine) || !std::isfinite(heading_cosine) ||
        !std::isfinite(gravity) || gravity < 0.0f || elapsed_ticks < 0) {
        throw std::invalid_argument("invalid native slope input");
    }
    if (!grounded || (std::abs(normal_x) < 1.0e-7f && std::abs(normal_z) < 1.0e-7f)) {
        return 0.0f;
    }
    const float projection = heading_sine * normal_x + heading_cosine * normal_z;
    if (std::abs(projection) <= projection_threshold) return 0.0f;
    return gravity * projection * static_cast<float>(elapsed_ticks) * (1.0f / 65536.0f);
}

} // namespace mech2
