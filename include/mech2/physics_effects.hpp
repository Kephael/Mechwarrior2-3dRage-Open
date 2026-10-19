#pragma once

#include "mech2/math.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace mech2 {

// FUN_1002f390, also used by the original normalization helper. This is a
// max-axis approximation, not Euclidean length.
float native_effect_vector_length(math::Vec3 vector);

// FUN_1002f180: signed degrees from +Z, using its generated 513-entry atan
// lookup and rounded ratio index. Native (0,0) returns 45 degrees.
float native_effect_heading(float x, float z);

struct NativePhysicsDamagePacket {
    std::uint16_t zone{}; // One-based native HD LT CT RT LA RA LL RL.
    float damage{};
    std::int32_t attacker_id{-2};
};

enum class NativePhysicsEffectKind { VisualEffect, ObstacleDamage, RemoveObstacle, PositionalSound };
struct NativePhysicsEffect {
    NativePhysicsEffectKind kind{};
    std::int32_t id{}; // Native visual/sound ID or obstacle identity.
    math::Vec3 position{};
    float damage{};
};

struct NativePhysicsEffectResult {
    std::vector<NativePhysicsDamagePacket> damage;
    std::vector<NativePhysicsEffect> effects;
};

struct NativeCollisionDamageContext {
    bool collision_damage_enabled{true}; // Configuration +3; separate from global damage immunity.
    bool remote_authority{}; // DAT_101842dc != 0.
    float leg_heading_deg{};
    float torso_twist_deg{};
    std::int32_t tonnage{1};
};

struct NativeCollisionOtherMover {
    std::int32_t id{};
    std::int32_t tonnage{1};
    math::Vec3 native_velocity{}; // World units/native tick, mover +0x100.
};

struct NativeCollisionObstacle {
    std::uint16_t flags{}; // Native descriptor +2.
    std::uint16_t id{};
    math::Vec3 position{}; // Native descriptor +0x34.
};

// Native speed threshold and damage scaling; returns zero at/below threshold.
float native_collision_damage_amount(float native_speed);

// FUN_1000c960 geometry mapping. Exposed for controlled replay and for the
// dispatcher callers below. Does not perform RNG or mutate health itself.
std::vector<NativePhysicsDamagePacket> native_collision_damage_packets(
    float damage, math::Vec3 contact_normal, const NativeCollisionDamageContext& context,
    std::optional<NativeCollisionOtherMover> other = std::nullopt);

// FUN_1000c8d0 uses native relative speed; FUN_1000cb30 uses own native speed.
NativePhysicsEffectResult native_mover_collision_effects(math::Vec3 native_velocity,
    const NativeCollisionOtherMover& other, math::Vec3 contact_normal,
    const NativeCollisionDamageContext& context = {});
NativePhysicsEffectResult native_static_collision_effects(math::Vec3 native_velocity,
    math::Vec3 contact_normal, const NativeCollisionDamageContext& context = {},
    std::optional<NativeCollisionObstacle> obstacle = std::nullopt);

struct NativeCameraImpulseKey {
    math::Vec3 translation{};
    float pitch{};
    std::int32_t duration_ticks{};
};
struct NativeCameraImpulse {
    bool requested{};
    std::array<NativeCameraImpulseKey, 3> keys{};
};

// FUN_1001c450: normalization, axis-dependent pitch, native three-key impulse.
// Existing active impulse suppresses a new request.
NativeCameraImpulse native_physics_camera_impulse(math::Vec3 impulse,
                                                  bool already_active = false);

struct NativeLandingEffectResult {
    NativePhysicsEffect sound;
    NativeCameraImpulse camera;
};

// FUN_1001c3d0. Caller uses the actual negative pre-contact native vertical
// velocity. Sound position is mover-camera with ground clearance subtracted Y.
NativeLandingEffectResult native_landing_effects(float native_vertical_velocity,
    math::Vec3 mover_position, math::Vec3 camera_position, float ground_clearance,
    bool player = true, bool camera_impulse_active = false);

} // namespace mech2
