#pragma once

#include "mech2/scene.hpp"

#include <array>
#include <optional>
#include <span>
#include <vector>

namespace mech2 {

enum class NativeObstacleShape { Sphere, Box, PolygonMesh, Terrain, BoundSphereRay };

struct NativeCollisionPolygon {
    std::vector<math::Vec3> vertices;
    math::Vec3 normal{}; // Euclidean unit normal, with native winding.
    math::Vec3 minimum{}, maximum{};
};

struct NativeCollisionTerrainNode {
    math::Vec3 minimum{}, maximum{};
    std::array<int,4> children{-1,-1,-1,-1};
    std::vector<std::size_t> polygons;
};

struct NativeStaticObstacle {
    std::int32_t object_id{-1};
    NativeObstacleShape shape{NativeObstacleShape::Sphere};
    math::Vec3 center{};
    float radius{};
    math::Vec3 minimum{}, maximum{};
    // BWD OBJ flag word, copied to native object +2 by FUN_10040ac0.
    std::uint32_t flags{};
    bool disabled{};
    std::int16_t native_type{-1};
    // Object +0x14 owning mover and +0x16 OBJL damage location of a mech part (FUN_10026160).
    std::int32_t owner{-1};
    std::uint16_t location{};
    std::vector<NativeCollisionPolygon> polygons;
    std::vector<NativeCollisionTerrainNode> terrain_nodes;
    // Kinds 2 and 7: 0x1000df20 tests the node's current WTB (+0x20), one level of the chain
    // at +0x1c, at its vertices' +0x0c positions. FUN_10029110 makes each level current as
    // FUN_10029120 creates it, so a node starts on its last level in file order, and
    // FUN_10029b30 makes the level it draws current. A level's +0x0c positions are its local
    // ones until a draw transforms them (FUN_10010060 when the level's +0x10 stamp is not
    // the node's +0x48), so a level never drawn collides at the world origin. polygons holds
    // level_polygons[level] once that level was drawn, else level_local_polygons[level];
    // level_begins are the levels' first meshes.
    std::vector<std::vector<NativeCollisionPolygon>> level_polygons, level_local_polygons;
    std::vector<std::size_t> level_begins;
    std::vector<bool> level_drawn;
    std::size_t level{};
};
// FUN_10029b30: the object drew its level starting at mesh `begin`; kinds 2/7 collide with it.
void native_select_obstacle_level(NativeStaticObstacle& obstacle, std::size_t begin);

struct NativeCollisionResult {
    bool collided{};
    math::Vec3 position{};
    math::Vec3 velocity{}; // Native world units/tick, including vertical velocity.
    math::Vec3 normal{};
    std::int32_t object_id{-1};
};

// FUN_100196a0 keeps the first contact's position after a second contact unless the two
// FUN_1000bd50 calls report different obstacles (local_50 against local_44). A mover contact
// (FUN_1000c190) reports no obstacle, so two mover contacts never differ, whichever movers.
constexpr bool native_contact_obstacle_differs(bool first_mover, std::int32_t first_id,
    bool second_mover, std::int32_t second_id) noexcept {
    if (first_mover || second_mover) return first_mover != second_mover;
    return first_id != second_id;
}

// FUN_10028d20 / FUN_10029840 / FUN_1000e010. Type 6 uses a transformed
// local sphere; types 0 and 1 use world vertex bounds. Types 2/7 use polygon
// rays; type 5 uses an ordered native terrain quadtree. Newest registration first.
std::vector<NativeStaticObstacle> build_native_static_obstacles(const Scene& scene);
// An object's world bounding sphere (object +0x34..+0x40): the first mesh's box centre in
// the world, and the farthest scaled vertex from it. Empty without geometry.
struct NativeObjectSphere { math::Vec3 center{}; float radius{}; math::Vec3 local_center{}; };
[[nodiscard]] std::optional<NativeObjectSphere> native_object_bound_sphere(const SceneObject& object);

// FUN_10026160 for a posed mech model placed by `mover`: each part with a mesh is a
// kind-6 sphere (FUN_10028d20) over the unscaled vertices (FUN_1003fc50(1,1,1)) of its
// lowest-threshold level, flags (part & 0xf0) | 0x100, owner and OBJL location.
// Flag-0x70 parts (joint dummies) are removed (FUN_1000e390). `variant` holds the
// selected representation's parts (FUN_10026490): a part with the same raw OBJ ID
// supplies the POLY and subtype, while the posed object keeps its transform.
std::vector<NativeStaticObstacle> native_mover_part_obstacles(const Scene& model,
    const math::Transform& mover, std::int32_t owner, std::span<const SceneObject> variant = {});

// FUN_10028ed0 / FUN_1002f470. The cross product has the opposite sign from
// conventional (b-a)x(c-a). Longest-edge selection uses the approximate metric;
// normal normalization uses a Euclidean square root.
math::Vec3 native_polygon_normal(std::span<const math::Vec3> vertices) noexcept;

// FUN_100105e0: first positive-Y polygon in each terrain leaf, then highest
// surface strictly within reference_y +/-1000, otherwise highest below it.
// Type0 world-box tops also participate (FUN_1000d960 / FUN_1000d9c0 over the bounds
// FUN_1000dfc0 caches); type1 boxes do not; terrain leaves go through FUN_1000de00. No surface returns
// height0 and preserves the caller's cached normal. A terrain leaf with no
// containing face contributes native height0 rather than a missing query.
TerrainSampleResult native_ground_sample(
    float x, float z, float reference_y,
    std::span<const NativeStaticObstacle> obstacles,
    math::Vec3 previous_normal={0,1,0},math::Vec3* scratch_normal=nullptr) noexcept;

// DAT_1017f788, the face normal the last world query left: every accepted box ray
// (FUN_1000da80, an axis), polygon or terrain ray (FUN_10010d90), box height (FUN_1000d960,
// up) and terrain or polygon face found by a height or point test (FUN_10010550, FUN_1000de20)
// writes it, and FUN_100105e0 takes it for the surface it selects. A terrain leaf without a
// containing face writes nothing, so a mech standing there takes the normal of whatever query
// ran last, the player's reticle ray included. Pass it as native_ground_sample's scratch.
[[nodiscard]] math::Vec3& native_shared_face_normal() noexcept;

enum class NativeGroundContactKind { SolidCollision, StepSupport, SpecialMoverSupport };

// FUN_100196a0 after collision recheck and height sampling. StepSupport clears
// the contact count and replaces the ground gap with -1 before vertical snap.
// The optional special mover branch corresponds to native DAT_101842dc.
NativeGroundContactKind native_ground_contact_kind(
    float normal_y,float ground_gap,bool mover_contact=false,
    bool special_mover_support_enabled=false) noexcept;

// Supported static branches of FUN_1000bd50: endpoint type-6 sphere test,
// then the radius/clearance-extended ray against native AABBs and polygons.
// Ordinary type-6 response is FUN_1000c5d0; its 0x50 impulse branch is
// native_detached_part_contact, and mover-vs-mover dispatch is native_mover_collision.
// `spheres` false skips the type-6 endpoint scan, as after a detached-part contact.
NativeCollisionResult native_static_collision(
    math::Vec3 start, math::Vec3 displacement, math::Vec3 proposed_velocity,
    float mover_radius, float clearance,
    std::span<const NativeStaticObstacle> obstacles, bool spheres = true) noexcept;

// FUN_1000c5d0's class-0x50 branch (0x1000c67c, in the body Ghidra splits off at 0x1000c5db):
// the first detached part (registered newest first, so ahead of the static spheres) whose
// sphere holds the endpoint. That contact aborts the type-6 scan with no push-out; the caller
// kicks the part (FUN_10015d30). -1 for none.
std::int32_t native_detached_part_contact(math::Vec3 position, float mover_radius,
    std::span<const NativeStaticObstacle> parts) noexcept;

// FUN_100196a0 rechecks the first result. A second hit against a different
// object cancels displacement; any second hit doubles the first response.
NativeCollisionResult native_static_collision_step(
    math::Vec3 start, math::Vec3 displacement, math::Vec3 proposed_velocity,
    float mover_radius, float clearance,
    std::span<const NativeStaticObstacle> obstacles) noexcept;

struct NativeWorldRayHit {
    bool hit{};
    std::size_t index{};   // Into the list that held the object.
    const NativeStaticObstacle* object{};
    float distance{};      // Native ray length to the hit (FUN_1000b860).
    math::Vec3 normal{};   // DAT_1017f7a0 after the scan.
};

// FUN_10010940 for a nonzero ray: the nearest hit in list order, gated by the
// FUN_100299e0 sphere hint. Kinds 0/1 box, 2/7 first polygon, 5 terrain; kinds
// 3/6 accept the sphere hint (FUN_10010d10); kind 4 and flag-0x800 objects are
// off the list. With self >= 0 its own flag-0x100 parts are skipped; with a
// negative self all flag-0x100 parts are skipped. Zero-length rays take the
// FUN_10010840 point query: select the nearest strictly enclosing sphere,
// then test only that object's point callback, without self filtering. This
// path supplies no ray normal; object may be nonnull even when hit is false.
NativeWorldRayHit native_world_ray(math::Vec3 from, math::Vec3 to,
    std::span<const NativeStaticObstacle> obstacles, std::int32_t self) noexcept;
// How a two-point ray record gets its length +0x30 and direction +0x24: FUN_1000b720 (the
// lazy setup FUN_10010940 runs through FUN_1000b700) divides by the approximate magnitude
// FUN_1002f390; FUN_1000b7d0, which FUN_100427b0 takes for a step longer than 3000, by the
// square root.
enum class NativeRayLength { Approximate, Exact };
// The same scan over two lists in order: newest registrations (mech parts) first.
NativeWorldRayHit native_world_ray(math::Vec3 from, math::Vec3 to,
    std::span<const NativeStaticObstacle> first, std::span<const NativeStaticObstacle> second,
    std::int32_t self, NativeRayLength setup = NativeRayLength::Approximate) noexcept;
// A ray FUN_1000b670 sets up from a unit direction and a length (FUN_100421a0's aim ray, 150000
// units): its +0x30 is that length and +0x34 is set, so no approximate magnitude enters.
NativeWorldRayHit native_world_ray_along(math::Vec3 from, math::Vec3 direction, float length,
    std::span<const NativeStaticObstacle> first, std::span<const NativeStaticObstacle> second,
    std::int32_t self) noexcept;
// The length a two-point ray of this setup divides by.
float native_ray_length(math::Vec3 delta, NativeRayLength setup) noexcept;

// FUN_10020780: a ground-capable kind (0x1017f730 row nonnull: kinds 0 and 5)
// with normal Y above bitfloat(0x3f441892), or an object flag byte of 0x5x.
bool native_ray_passable(const NativeStaticObstacle& obstacle, math::Vec3 normal) noexcept;

} // namespace mech2
