#pragma once

#include "mech2/scene.hpp"

#include <span>
#include <vector>

namespace mech2 {

enum class NativeObstacleShape { Sphere, Box };

struct NativeStaticObstacle {
    std::int32_t object_id{-1};
    NativeObstacleShape shape{NativeObstacleShape::Sphere};
    math::Vec3 center{};
    float radius{};
    math::Vec3 minimum{}, maximum{};
    // BWD OBJ flag word, copied to native object +2 by FUN_10040ac0.
    std::uint32_t flags{};
    bool disabled{};
};

struct NativeCollisionResult {
    bool collided{};
    math::Vec3 position{};
    math::Vec3 velocity{}; // Native world units/tick, including vertical velocity.
    math::Vec3 normal{};
    std::int32_t object_id{-1};
};

// FUN_10028d20 / FUN_10029840 / FUN_1000e010. Type 6 uses a transformed
// local sphere; types 0 and 1 use world vertex bounds. Newest registration first.
std::vector<NativeStaticObstacle> build_native_static_obstacles(const Scene& scene);

// Supported static branches of FUN_1000bd50: endpoint type-6 sphere test,
// then the radius/clearance-extended ray against native type-0/1 world AABBs.
// Ordinary type-6 response is FUN_1000c5d0; the separate 0x50 impulse branch,
// terrain, other collision kinds and mover-vs-mover dispatch are not handled here.
NativeCollisionResult native_static_collision(
    math::Vec3 start, math::Vec3 displacement, math::Vec3 proposed_velocity,
    float mover_radius, float clearance,
    std::span<const NativeStaticObstacle> obstacles) noexcept;

// FUN_100196a0 rechecks the first result. A second hit against a different
// object cancels displacement; any second hit doubles the first response.
NativeCollisionResult native_static_collision_step(
    math::Vec3 start, math::Vec3 displacement, math::Vec3 proposed_velocity,
    float mover_radius, float clearance,
    std::span<const NativeStaticObstacle> obstacles) noexcept;

} // namespace mech2
