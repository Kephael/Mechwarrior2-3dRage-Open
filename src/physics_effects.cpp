#include "mech2/physics_effects.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <stdexcept>

namespace mech2 {
namespace {

constexpr float kEpsilon = 1.0e-7f;
constexpr float kCollisionSpeedThreshold = std::bit_cast<float>(0x40447085u);
constexpr float kCollisionDamageScale = std::bit_cast<float>(0x3d4d4ddbu);

void validate(math::Vec3 vector) {
    if (!std::isfinite(vector.x) || !std::isfinite(vector.y) || !std::isfinite(vector.z))
        throw std::invalid_argument("native physics effect vector must be finite");
}

long double wide_length(math::Vec3 vector) {
    validate(vector);
    std::array<float, 3> axes{std::abs(vector.x), std::abs(vector.y), std::abs(vector.z)};
    // Native compares X/Z, then the current maximum/Y, preserving the other
    // two axes. Their sum is symmetric, so sorting recovers the same formula.
    std::sort(axes.begin(), axes.end());
    return static_cast<long double>(axes[2]) +
        (static_cast<long double>(axes[0]) + static_cast<long double>(axes[1])) * 0.25L;
}

const std::array<float, 513>& atan_table() {
    static const auto table = [] {
        std::array<float, 513> values{};
        // FUN_1002f010 generates this table at startup. Recompute from its
        // formula; no original lookup-table bytes are copied into the port.
        for (std::size_t i = 0; i < 512; ++i)
            values[i] = static_cast<float>(std::atan(static_cast<long double>(i) / 512.0L) *
                                           57.29577957855229L);
        values[512] = 45.0f;
        return values;
    }();
    return table;
}

float damage_amount(long double speed) {
    if (speed <= static_cast<long double>(kCollisionSpeedThreshold)) return 0.0f;
    const float stored_speed = static_cast<float>(speed);
    return static_cast<float>((static_cast<long double>(stored_speed) - kCollisionSpeedThreshold) *
                              kCollisionDamageScale * 3.0L);
}

} // namespace

float native_effect_vector_length(math::Vec3 vector) {
    return static_cast<float>(wide_length(vector));
}

float native_effect_heading(float x, float z) {
    if (!std::isfinite(x) || !std::isfinite(z))
        throw std::invalid_argument("native heading arguments must be finite");
    const float ax = std::abs(x), az = std::abs(z);
    if (ax < kEpsilon) {
        if (az < kEpsilon) return 45.0f;
        return std::signbit(z) ? 180.0f : 0.0f;
    }
    if (az < kEpsilon) return std::signbit(x) ? -90.0f : 90.0f;
    float heading = 45.0f;
    if (std::abs(static_cast<long double>(ax) - az) >= kEpsilon) {
        const auto ratio = static_cast<long double>(std::min(ax, az)) / std::max(ax, az);
        const auto index = static_cast<std::size_t>(ratio * 512.0L + 0.5L);
        const float angle = atan_table()[index];
        heading = ax < az ? angle : 90.0f - angle;
    }
    if (std::signbit(z)) heading = 180.0f - heading;
    if (std::signbit(x)) heading = -heading;
    return heading;
}

float native_collision_damage_amount(float native_speed) {
    if (!std::isfinite(native_speed) || native_speed < 0.0f)
        throw std::invalid_argument("native collision speed must be nonnegative and finite");
    return damage_amount(native_speed);
}

std::vector<NativePhysicsDamagePacket> native_collision_damage_packets(
    float damage, math::Vec3 normal, const NativeCollisionDamageContext& context,
    std::optional<NativeCollisionOtherMover> other) {
    validate(normal);
    if (!std::isfinite(damage) || damage < 0.0f ||
        !std::isfinite(context.leg_heading_deg) || !std::isfinite(context.torso_twist_deg))
        throw std::invalid_argument("invalid native collision damage geometry");
    const auto attacker = other ? other->id : -2;
    const auto y_bits = std::bit_cast<std::uint32_t>(normal.y);
    // Preserve the original signed/unsigned integer comparisons of float bits.
    if (y_bits > 0xbf5db22du) {
        float head_damage = damage;
        if (other) {
            const auto scaled = static_cast<long double>(other->tonnage) * damage * 2.0L /
                                std::max(context.tonnage, 1);
            if (scaled >= damage) head_damage = static_cast<float>(scaled);
        }
        return {{1, head_damage, attacker}};
    }
    if (std::bit_cast<std::int32_t>(normal.y) > 0x3f350481) {
        const float half = damage * 0.5f;
        return {{7, half, attacker}, {8, half, attacker}};
    }
    const long double raw_heading = static_cast<long double>(native_effect_heading(-normal.x, -normal.z)) -
        context.torso_twist_deg - context.leg_heading_deg;
    float angle = static_cast<float>(raw_heading);
    if (raw_heading < -180.0L) angle += 360.0f;
    else if (std::bit_cast<std::int32_t>(angle) > 0x43340000) angle -= 360.0f;
    const auto bits = std::bit_cast<std::uint32_t>(angle);
    const auto signed_bits = std::bit_cast<std::int32_t>(angle);
    std::uint16_t zone;
    if (signed_bits > 0x33d6bf95) zone = signed_bits >= 0x42340000 && signed_bits <= 0x43070000 ? 5 : 2;
    else zone = bits >= 0xc2340000u && bits <= 0xc3070000u ? 6 : 4;
    return {{zone, damage, attacker}};
}

NativePhysicsEffectResult native_mover_collision_effects(math::Vec3 velocity,
    const NativeCollisionOtherMover& other, math::Vec3 normal,
    const NativeCollisionDamageContext& context) {
    NativePhysicsEffectResult result;
    if (!context.collision_damage_enabled) return result;
    validate(velocity);
    validate(other.native_velocity);
    const math::Vec3 relative{velocity.x - other.native_velocity.x,
                             velocity.y - other.native_velocity.y,
                             velocity.z - other.native_velocity.z};
    const auto speed = wide_length(relative);
    if (speed > kCollisionSpeedThreshold)
        result.damage = native_collision_damage_packets(damage_amount(speed), normal, context, other);
    return result;
}

NativePhysicsEffectResult native_static_collision_effects(math::Vec3 velocity,
    math::Vec3 normal, const NativeCollisionDamageContext& context,
    std::optional<NativeCollisionObstacle> obstacle) {
    NativePhysicsEffectResult result;
    if (context.remote_authority && obstacle && (obstacle->flags & 0xf0) == 0xb0) {
        result.damage = {{7, 50.0f, -2}, {8, 50.0f, -2}};
        result.effects.push_back({NativePhysicsEffectKind::VisualEffect, 0xd, obstacle->position, 0});
        result.effects.push_back({NativePhysicsEffectKind::RemoveObstacle, obstacle->id, obstacle->position, 0});
        return result;
    }
    const auto speed = wide_length(velocity);
    if (speed <= kCollisionSpeedThreshold) return result;
    const float damage = damage_amount(speed);
    if (context.collision_damage_enabled)
        result.damage = native_collision_damage_packets(damage, normal, context);
    if (obstacle && (obstacle->flags & 0x200) != 0)
        result.effects.push_back({NativePhysicsEffectKind::ObstacleDamage, obstacle->id, obstacle->position, damage});
    return result;
}

NativeCameraImpulse native_physics_camera_impulse(math::Vec3 impulse, bool already_active) {
    NativeCameraImpulse result;
    if (already_active) return result;
    const float length = static_cast<float>(wide_length(impulse));
    if (length > kEpsilon) {
        impulse.x /= length;
        impulse.y /= length;
        impulse.z /= length;
    }
    const float pitch = impulse.x == 0.0f && impulse.z == 0.0f
        ? impulse.y * 30.0f : (impulse.y - impulse.z) * 5.0f;
    const math::Vec3 translation{impulse.x * -25.0f, impulse.y * -25.0f, impulse.z * -25.0f};
    result.requested = true;
    result.keys[0] = {translation, pitch, 36}; // trunc(0.2 * 181).
    result.keys[1] = {{translation.x * -0.5f, translation.y * -0.5f, translation.z * -0.5f},
                      pitch * -0.5f, 90}; // trunc(0.5 * 181).
    result.keys[2] = {{}, 0, 36};
    return result;
}

NativeLandingEffectResult native_landing_effects(float native_vertical_velocity,
    math::Vec3 mover_position, math::Vec3 camera_position, float ground_clearance,
    bool player, bool camera_impulse_active) {
    if (!std::isfinite(native_vertical_velocity) || !std::isfinite(ground_clearance))
        throw std::invalid_argument("invalid native landing effect input");
    validate(mover_position);
    validate(camera_position);
    NativeLandingEffectResult result;
    const int sound = std::bit_cast<std::uint32_t>(native_vertical_velocity) <= 0xc1813b10u ? 0xe6 : 0xe5;
    result.sound = {NativePhysicsEffectKind::PositionalSound, sound,
        {mover_position.x - camera_position.x, mover_position.y - camera_position.y - ground_clearance,
         mover_position.z - camera_position.z}, 0};
    if (player) result.camera = native_physics_camera_impulse({0, -native_vertical_velocity, 0}, camera_impulse_active);
    return result;
}

} // namespace mech2
