#pragma once
#include "mech2/assets.hpp"
#include "mech2/bwd.hpp"
#include "mech2/gameplay.hpp"
#include "mech2/math.hpp"
#include <optional>

namespace mech2 {
struct MechAnimBinding {
    std::int32_t object_id{};
    std::int16_t raw_object_id{};
    std::int32_t rate{70};
    std::int32_t flags{};
    std::int32_t track_index{};
};

struct GpsUnitPlacement {
    std::int16_t mek_id{-1};
    std::int16_t bwd_id{-1};
    std::uint8_t star_id{};
    std::uint8_t is_leader{};
    std::uint8_t is_ai{};
    std::uint16_t navp_slot{};
    std::string bwd_name;
    std::string mek_name;
    std::string callsign;
    std::string pilot_name;
    std::int32_t root_object_id{-1};
    math::Vec3 spawn_position{};
    float spawn_yaw_deg{};
};

struct SceneObject {
    std::int32_t id{},parent_id{};
    std::int16_t raw_id{},raw_parent_id{},type{},selector{};
    std::uint32_t flags{};
    std::uint16_t mesh_id{};
    std::string mesh_name;
    math::Vec3 scale{1,1,1};
    math::Transform local,world,base_local;
    // Original mesh bytes and parsed geometry borrow the Project's lifetime.
    std::vector<Mesh> meshes;
};
struct Scene {
    std::vector<SceneObject> objects;
    // At least one: resources with no REPR markers have one implicit view.
    std::size_t representation_count{1};
    std::vector<std::string> limitations;
    std::int16_t anim_id{-1};
    std::string anim_name;
    std::vector<MechAnimBinding> anim_bindings;
    std::vector<std::int32_t> thng_object_ids;
    std::int32_t eye_object_id{-1};
    std::array<std::int32_t, 8> pofo_object_ids{-1,-1,-1,-1,-1,-1,-1,-1};
    std::vector<GpsUnitPlacement> gps_units;
    std::vector<Navpoint> navpoints;
};
// Static single-resource OBJ assembly. Includes/blocks and procedural transform
// commands are explicitly unsupported. Throws rather than omit their geometry.
Scene load_scene(const Project& project,const Entry& entry,std::size_t representation=0);

// Recomputes world transforms from local transforms across the parent-child graph (0x10010290).
void recompute_scene_world_transforms(Scene& scene);

// Evaluates cumulative .3DI keyframe deltas from frame 0 to frame_cursor
// and applies torso yaw/pitch pivots (0x1000e5b0, 0x1000fef0, 0x10010020).
void apply_animation_pose(Scene& scene,const Animation& anim,float frame_cursor,
                          float torso_yaw_deg=0.0f,float torso_pitch_deg=0.0f);

// Evaluates the 6-frame closed forward walk loop (frames 3..8 after wind-up 0..2)
// for continuous normalized phase in [0, 1), plus optional torso yaw/pitch.
void apply_walk_cycle_pose(Scene& scene,const Animation& anim,float walk_phase_0_to_1,
                           float torso_yaw_deg=0.0f,float torso_pitch_deg=0.0f);

// Resolves the ANIM (.3DI) resource referenced by a Scene from the Project archive.
std::optional<Animation> load_scene_animation(const Project& project,const Scene& scene);

// Recursive multi-document BWD world/mission scene assembly (0x1003bb70).
// Resolves INCL, STBL, GPS, BLK, BLKX, ELSB, ENDB, POS, ROT, GOFF, NAVP, and filters
// unspawned BTHG/XPLO effect templates.
Scene load_world_scene(const Project& project,const Entry& entry,
                       std::size_t representation=0,
                       const BwdWalkOptions& options={});
} // namespace mech2
