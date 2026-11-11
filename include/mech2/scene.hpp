#pragma once
#include "mech2/assets.hpp"
#include "mech2/bwd.hpp"
#include "mech2/gameplay.hpp"
#include "mech2/math.hpp"
#include "mech2/terrain.hpp"
#include <array>
#include <optional>
#include <string_view>
#include <utility>

namespace mech2 {
struct MechAnimBinding {
    std::int32_t object_id{};
    std::int16_t raw_object_id{};
    std::int32_t rate{70};
    std::int32_t flags{};
    std::int32_t track_index{};
};

// FUN_1003bb70 events needed to rebuild MTBL order targets in native load order.
// FUN_1003dbd0 marks orders when a document starts; FUN_1003dcc0 binds GPS mechs
// and navpoints whose containing resource name matches an order's target group.
struct SceneOrderEvent {
    enum class Kind : std::uint8_t { Document, Star, Mtbl, Unit, Navpoint, Object };
    Kind kind{};
    std::string name;                  // Containing BWD resource name.
    std::uint16_t mask{};              // FUN_1003bb50 of GPS +0x18 / NAVP +0x1a / GT +0x12.
    std::size_t index{};               // gps_units / navpoints / ground_targets index.
    std::vector<std::uint8_t> payload; // STAR / MTBL payload.
};

struct GpsUnitPlacement {
    std::int16_t mek_id{-1};
    std::int16_t bwd_id{-1};
    std::uint8_t star_id{};
    std::uint8_t is_leader{};
    std::uint8_t is_ai{};
    std::uint16_t navp_slot{};
    // Payload +0x08..+0x17, copied to object +0x130 by FUN_1003bb70. FUN_10012560
    // derives AI skill +0x158 from the low byte of word 0 and three ranges from 1..3.
    std::array<std::uint16_t, 8> ai_words{};
    // Payload +0x1a, the object +0x14 flags: 0x40 objective, 0x400/0x1000 sensor
    // visible (0x1000 also lifts the range limit), 0x800 masked from the player.
    std::uint16_t object_flags{};
    std::string bwd_name;
    std::string mek_name;
    std::string callsign;
    std::string pilot_name; // Payload +0x44: object +0xfe, the HUD designation contents.
    std::int32_t root_object_id{-1};
    math::Vec3 spawn_position{};
    float spawn_yaw_deg{};
};

// Destructible ground target mapped into world Scene (FUN_100252e0 at 0x100252e0)
struct SceneGroundTarget {
    std::int32_t intact_object_id{-1};
    std::int32_t destroyed_object_id{-1};
    std::int16_t raw_intact_id{-1};
    std::int16_t raw_destroyed_id{-1};
    std::int32_t hit_points{0};
    std::uint16_t flags{};   // Payload +0x14: the same sensor bits as GPS objects.
    std::int32_t team{-1};   // Preceding AFFL in the document; -1 is neutral.
    std::string name;        // Payload +0x18, 0x16 bytes.
    std::string contents;    // Payload +0x2e, 0x16 bytes: designation text (object +0x2a).
    bool destroyed{false};
    // FUN_10025a10 / FUN_10018ce0: a flag-0x8000 piece that flew apart; its record is cleared.
    bool removed{false};
};

// FUN_10040ac0 -> FUN_1003fcd0 (DAT_1018e8e4 = OBJ +0x32) -> FUN_100295f0: geometry node +0.
[[nodiscard]] constexpr std::uint16_t native_node_word(std::int16_t selector) noexcept {
    return static_cast<std::uint16_t>(0x8000 | (static_cast<std::uint16_t>(selector) & 0x10f));
}
struct SceneObject {
    std::int32_t id{},parent_id{};
    std::int16_t raw_id{},raw_parent_id{},type{},selector{};
    std::uint32_t flags{};
    // Geometry node +0 (FUN_10029250: 0x8000 | DAT_10182710, never written; FUN_100295f0 with
    // DAT_1018e8e4 = OBJ +0x32 via FUN_1003fcd0): 0x8000 | (selector & 0x10f). Bits 1/2/4
    // pick FUN_1002b370's sort key and 0x100 queues the node whole. The runtime 0x1000
    // (hidden, FUN_1000e3e0) is `hidden` here; 0x800 and 0x200 have no draw effect.
    std::uint16_t node_word{0x8000};
    // Node word bits 0xf0 (FUN_10029460 / FUN_10029480 / FUN_10010460): the zone damage level 0..15 that
    // image enhancement colours mech parts by.
    std::uint8_t damage_level{};
    bool hidden{false}; // GT rubble object until its intact structure is destroyed
    // An OBJ inside REPR..ENDR: a mover part in the registry DAT_10181e1c (FUN_10025ef0).
    bool part{false};
    std::uint64_t render_relink{}; // A later FUN_1000e420/0x10026160 head insertion.
    std::uint16_t mesh_id{};
    std::string mesh_name;
    math::Vec3 scale{1,1,1};
    math::Transform local,world,base_local;
    // Original mesh bytes and parsed geometry borrow the Project's lifetime.
    std::vector<Mesh> meshes;
};
// FUN_1003bb70 XPLO records assign successive slots, including model-less ones.
struct SceneEffectSlot {
    std::int32_t object_id{-1};
    std::int16_t light_id{-1};
    std::int16_t type{3};
};
// FUN_1003bb70 BTHG records: projectile pool slots {template object, catalog +0x00 kind}.
struct SceneProjectileSlot {
    std::int32_t object_id{-1};
    std::int16_t kind{-1};
};
struct SceneMoverRepresentations {
    std::int32_t root{-1};
    bool destroyed{};
    std::int32_t current{};
    std::array<std::vector<SceneObject>,5> parts;
    std::vector<std::int16_t> unlocated_parts;
};
struct Scene {
    std::uint64_t render_relink_clock{};
    bool explosion_chunks{true}; // DAT_10181e9c, applies to future GT descriptor loads.
    bool physical_slot_available{true}; // FUN_10015610's shared 128-slot registry.
    std::vector<SceneObject> objects;
    std::vector<SceneEffectSlot> effect_slots;
    std::vector<SceneProjectileSlot> projectile_slots; // At most 0xaf (DAT_1018df78).
    // Hidden BTHG/XPLO models and their children remain available for spawning.
    std::vector<SceneObject> effect_templates;
    std::vector<SceneMoverRepresentations> mover_representations;
    // At least one: resources with no REPR markers have one implicit view.
    std::size_t representation_count{1};
    std::vector<std::string> limitations;
    std::int16_t anim_id{-1};
    std::string anim_name;
    std::vector<MechAnimBinding> anim_bindings;
    // ASND word: a model's footstep sound (object +0x90); only the player keeps it,
    // NPCs take 0x103. A world scene retains the last GPS model's value.
    // A -1 word is resolved through FUN_10025c20 (native_sound_table_id) at load.
    std::int16_t footstep_sound{-1};
    std::string footstep_sound_name;
    // GP payload +2: object +0x00 class (1 mech, 2/4 ground vehicles, 3 turret, 5/8 air,
    // 7 door); -1 without GP. Classes 1, 2, 4, 5, 6 and 8 share FUN_1001a530.
    std::int16_t mover_class{-1};
    std::vector<std::int32_t> thng_object_ids;
    std::int32_t eye_object_id{-1};
    // LITO (0x1003ce52): the object whose position the light vector follows, -1 for none.
    std::int32_t light_object_id{-1};
    std::array<std::int32_t, 8> pofo_object_ids{-1,-1,-1,-1,-1,-1,-1,-1};
    // OBJL {object, native damage location 1..8}; parts without one keep location 0.
    std::vector<std::pair<std::int32_t, std::int16_t>> object_locations;
    std::vector<GpsUnitPlacement> gps_units;
    std::vector<Navpoint> navpoints;
    std::vector<SceneGroundTarget> ground_targets;
    std::vector<PtblPath> paths;
    // TSK chunks other than type 3 (those are anim_bindings) from every walked document,
    // each with its document's object base. FUN_1003c320 (0x1003c3bb) runs every TSK it
    // loads, so a task in an included area file (AMY_ARE2's drawbridge) is live as well.
    struct TaskRecord {
        std::int64_t object_base{};
        std::vector<std::uint8_t> payload;
        // FUN_10024c10 found the object in the load's chunk table (0x1003cefe): the task runs
        // from its chunk's list (FUN_10025230), else from the global list DAT_1017f0a0.
        bool chunk{};
    };
    std::vector<TaskRecord> task_records;
    std::vector<FtblFormation> formations;
    std::vector<SceneOrderEvent> order_events;
    // SCRG (FUN_10011950): the scrolling ground object, its grid cell size (DAT_1017f7ac,
    // 0 when unset) and recentre threshold (DAT_100712f8); a node with children
    // (DAT_1017f7bc) recentres by distance, one without snaps to the camera's cell.
    std::string unknown_object_text; // HTXT (0x1003bcde): strcpy into 0x10112460.
    std::int32_t scrolling_ground{-1};
    std::int32_t scrolling_cell_size{};
    std::int32_t scrolling_threshold{};
    bool scrolling_by_distance{};
    std::int32_t scrolling_cell_x{}, scrolling_cell_z{}; // DAT_10071300/04
    std::int32_t scrolling_origin_x{}, scrolling_origin_z{}; // DAT_10071308/0c
};

// FUN_1003fce0 / FUN_10029120 / FUN_10029b30: WTBOs without 0x1000 append
// to the current level; 0x1000 starts a level with a numeric name suffix.
struct NativeMeshRange { std::size_t begin{}, end{}; float threshold{}; };
std::vector<NativeMeshRange> native_mesh_levels(const SceneObject& object);
NativeMeshRange native_mesh_level(const SceneObject& object, float depth, float camera_scale);
// Active native node list: newest creation first, with later relinks at the head.
std::vector<const SceneObject*> native_scene_draw_list(const Scene& scene);
void native_scene_relink(Scene& scene, SceneObject& object) noexcept;

// World-space terrain polygon face extracted from object.type == 5 (FUN_1000ccc0)
struct TerrainFace {
    std::int32_t object_id{-1};
    std::vector<math::Vec3> vertices;
    math::Vec3 normal{0.0f, 1.0f, 0.0f};
    float xmin{}, xmax{}, ymin{}, ymax{}, zmin{}, zmax{};
};

// 2D XZ Quadtree node over TerrainFace polygons (FUN_1000cdb0 at 0x1000cdb0)
struct TerrainQuadtreeNode {
    float xmin{}, xmax{}, ymin{}, ymax{}, zmin{}, zmax{};
    std::array<int, 4> children{-1, -1, -1, -1}; // [0]=xL/zL, [1]=xL/zH, [2]=xH/zL, [3]=xH/zH
    std::vector<std::size_t> face_indices;

    constexpr bool is_leaf() const noexcept {
        return children[0] < 0 && children[1] < 0 && children[2] < 0 && children[3] < 0;
    }
};

struct TerrainSampleResult {
    bool hit{false};
    float ground_y{0.0f};
    math::Vec3 normal{0.0f, 1.0f, 0.0f};
    std::int32_t object_id{-1};
    float distance{0.0f};
};

// 2D XZ Quadtree terrain elevation sampler & 3D raycaster for object.type == 5
// Reconstructs FUN_1000ccc0, FUN_1000cdb0, FUN_1000d110, FUN_1000d460,
// FUN_1000d6f0, FUN_10010550, FUN_10010d90, and FUN_10010ff0.
class TerrainCollider {
public:
    static constexpr std::size_t kMaxLeafFaces = 25; // 0x19 in FUN_1000cdb0
    static constexpr int kMaxQuadtreeDepth = 8;

    void clear();
    void build_from_scene(const Scene& scene);

    bool empty() const noexcept { return faces_.empty(); }
    const std::vector<TerrainFace>& faces() const noexcept { return faces_; }
    const std::vector<TerrainQuadtreeNode>& nodes() const noexcept { return nodes_; }

    // 2D XZ point-in-polygon test (FUN_10010ff0 at 0x10010ff0)
    static bool point_in_polygon_xz(std::span<const math::Vec3> verts, float x, float z) noexcept;

    // Solves face plane equation for Y at (x, z) (FUN_10010550 at 0x10010550)
    static float solve_plane_y(const TerrainFace& face, float x, float z) noexcept;

    // Queries terrain elevation at (x, z) via quadtree descent (FUN_1000d6f0 at 0x1000d6f0)
    TerrainSampleResult sample_height(float x, float z, float reference_y = 0.0f) const noexcept;

    // 3D raycast against terrain quadtree (FUN_1000d460 & FUN_10010d90)
    TerrainSampleResult raycast(math::Vec3 origin, math::Vec3 dir, float max_dist) const noexcept;

private:
    int build_node(const std::vector<std::size_t>& candidate_faces,
                   float xmin, float xmax, float zmin, float zmax, int depth);
    void query_height_node(int node_idx, float x, float z, float reference_y,
                           TerrainSampleResult& best, float& best_score) const noexcept;
    void raycast_node(int node_idx, math::Vec3 origin, math::Vec3 dir,
                      TerrainSampleResult& best) const noexcept;

    std::vector<TerrainFace> faces_;
    std::vector<TerrainQuadtreeNode> nodes_;
};

// Solid building / structure proxy (registration and GT evidence below).
struct BuildingObstacle {
    std::int32_t object_id{-1};
    std::int16_t object_type{-1};
    std::int32_t destroyed_object_id{-1};
    math::Vec3 center{};
    float radius{0.0f};
    float xmin{}, xmax{}, ymin{}, ymax{}, zmin{}, zmax{};
    float hit_points{0.0f};
    bool destructible{false};
    bool destroyed{false};
    // A GT's rubble that is itself a GT (Burning Chrome's array: the 4-point SAA* pieces)
    // waits unloaded until its intact chunk falls (FUN_10025350 loads it via FUN_10025620).
    bool hidden{false};
};

struct BuildingCollisionResult {
    bool collided{false};
    math::Vec3 resolved_position{};
    math::Vec3 resolved_velocity{};
    math::Vec3 contact_normal{0.0f, 0.0f, 1.0f};
    std::int32_t object_id{-1};
};

// Solid building collision & GT destructible structure manager
// Prototype solid collection and FUN_100252e0 GT rubble swapping.
// The legacy movement API retains its expanded-AABB approximation. Simulation
// uses the native static dispatcher for types0/1/6 and this proxy for other kinds.
class BuildingCollider {
public:
    void clear();
    void build_from_scene(const Scene& scene);

    bool empty() const noexcept { return obstacles_.empty(); }
    const std::vector<BuildingObstacle>& obstacles() const noexcept { return obstacles_; }
    std::vector<BuildingObstacle>& obstacles() noexcept { return obstacles_; }

    // Prototype horizontal push-out against expanded building AABBs. Simulation
    // sets skip_native_static_types after its native type0/1/6 collision pass.
    BuildingCollisionResult resolve_sphere_collision(
        math::Vec3 pos, float radius, math::Vec3 velocity,
        bool skip_native_static_types = false) const noexcept;

    // Tests projectile segment against buildings; deducts HP and swaps GT rubble state in Scene
    bool apply_projectile_hit(
        math::Vec3 prev_pos, math::Vec3 next_pos, float damage,
        Scene* scene = nullptr, std::int32_t* out_hit_object_id = nullptr) noexcept;

    // FUN_10044350 for a GT object: subtracts the truncated damage from its integer
    // hit points and swaps in the rubble below 1. Returns true when this destroys it.
    bool damage_ground_target(std::int32_t object_id, float damage, Scene* scene = nullptr) noexcept;
    // FUN_10025350 without the hit points: a GT under a destroyed one (FUN_100254e0) swaps in
    // its rubble. Returns false when it was not a live GT.
    bool destroy_ground_target(std::int32_t object_id, Scene* scene = nullptr) noexcept;
    // FUN_10025a10: the GT's record is freed, so it takes no more damage.
    void remove_ground_target(std::int32_t object_id) noexcept;

private:
    std::vector<BuildingObstacle> obstacles_;
};

// Static single-resource OBJ assembly. Includes/blocks and procedural transform
// commands are explicitly unsupported. Throws rather than omit their geometry.
Scene load_scene(const Project& project,const Entry& entry,std::size_t representation=0);

// Recomputes world transforms from local transforms across the parent-child graph (0x10010290).
void recompute_scene_world_transforms(Scene& scene);
// FUN_10026160 creates a root part (its parent is not a part) under the mover's own
// object and never places it (FUN_1000fec0 runs only for a parent part), so the part
// stands at the mover position with an identity transform. Applies that to the parts
// below `root_id`, or below the first unregistered root OBJ when `root_id` is -1.
void seat_mover_root_parts(Scene& scene, std::int32_t root_id = -1);
// FUN_10011ad0, once per camera update: moves the SCRG object to the camera's ground cell.
// Returns true when it moved (world transforms then need recomputing).
bool update_scrolling_ground(Scene& scene, math::Vec3 camera);
// FUN_10011c30 (the terrain textmaps setter): hides the SCRG node (FUN_10010080) or shows
// it again (FUN_100100b0).
void set_scrolling_ground_visible(Scene& scene, bool visible);
// FUN_1002dbd0, FUN_1002cde0's last step once per frame: every class 0x10 (fire) and 0x60
// (smoke) object turns to the camera, heading FUN_1002f180(camera - position) on x/z at pitch
// 0, or heading 180 at pitch -45 while the map is up (FUN_10003c70). FUN_1000ffe0 replaces the
// local rotation only; FUN_10010290 then updates the world transforms.
void face_scene_sprites(Scene& scene, math::Vec3 camera, bool map_active);

// FUN_10025c20: the SNDTABLE (TABL 11) ID of a sound name, compared case-insensitively;
// -1 when absent. Used by the ASND handler (0x1003bdf8) when the ASND word is -1.
std::int32_t native_sound_table_id(const Project& project,std::string_view name);

// FUN_100260a0(mover, 1) after FUN_10016690 sets object +0x14 |= 6. Every part keeps its
// object and variant-0 transform (FUN_10026160 creates DAT_100e5438 once; FUN_1000fec0
// places only a new one). An OBJL-located part takes its variant-1 node: the REPR-1 OBJ
// of the same ID supplies the POLY and the +0x34 subtype (FUN_10025ef0 copies variant 0
// forward when REPR 1 lacks the OBJ); a 0x70 node is hidden (FUN_1000e3e0). A location-0
// part's node is hidden (FUN_1000e3e0). Hidden geometry is removed from the part only.
Scene native_wreck_scene(const Scene& intact,const Scene& variant1);
// Swaps the parts below `root_id` in a world scene for the wreck's parts with the same
// raw OBJ IDs: geometry and the subtype bits (the FUN_10029490 code), not transforms.
void apply_wreck_subtree(Scene& world,std::int32_t root_id,const Scene& wreck);
// FUN_10025ef0 variant-0 fallback and FUN_10026490 distance/camera selection.
void bind_mover_representations(Scene& world,std::int32_t root,const Project&,const Entry&);
void apply_mover_representations(Scene& world,math::Vec3 eye,float camera_scale,
    std::int32_t player_root,bool internal_camera);
// A mover's subtree alone, in one representation: FUN_100215d0 calls FUN_100260a0(mover, 0)
// before the target camera draws, so the target shows its full model whatever the distance
// gave the main view. A destroyed mover keeps the parts it has.
[[nodiscard]] Scene mover_representation_scene(const Scene& world,std::int32_t root,std::size_t representation);
// FUN_10025620 load gate for a GT chunk with flag 0x8000 (object record byte +1 & 0x80): it
// loads only with explosion chunks on (DAT_10181e9c) and a physical slot free (FUN_10015610).
// Unrelated to XPLO effect selection. Rubble chunks carry no record, so no gate.
[[nodiscard]] constexpr bool native_gt_descriptor_enabled(std::uint16_t flags,bool chunks,bool physical_free) noexcept {
    return (flags&0x8000u)==0 || (chunks && physical_free);
}

// Evaluates cumulative .3DI keyframe deltas from frame 0 to frame_cursor
// and applies torso yaw/pitch pivots (0x1000e5b0, 0x1000fef0, 0x10010020).
void apply_animation_pose(Scene& scene,const Animation& anim,float frame_cursor,
                          float torso_yaw_deg=0.0f,float torso_pitch_deg=0.0f);

// Evaluates the 6-frame closed forward walk loop (frames 3..8 after wind-up 0..2)
// for continuous normalized phase in [0, 1), plus optional torso yaw/pitch.
// FUN_1000e5b0 posing: every TSK:3 task moves its own object incrementally, so a
// binding's object is its base pose plus that track's applied delta (FUN_1000fef0
// translation for track types 0..2, FUN_10010020 rotation for 3..5).
void apply_track_deltas_pose(Scene& scene, const Animation& anim, std::span<const float> track_deltas,
                             float torso_yaw_deg = 0.0f, float torso_pitch_deg = 0.0f);
// The same posing for one mover subtree of an assembled world scene: the TSK:3
// bindings and THNG pivots below `root_id` take its gait's per-track deltas. The
// root (mover position/heading) is left to the caller; world transforms are not
// recomputed.
void apply_subtree_track_deltas(Scene& world, std::int32_t root_id, const Animation& anim,
                                std::span<const float> track_deltas, float torso_yaw_deg = 0.0f,
                                float torso_pitch_deg = 0.0f);
void apply_walk_cycle_pose(Scene& scene,const Animation& anim,float walk_phase_0_to_1,
                           float torso_yaw_deg=0.0f,float torso_pitch_deg=0.0f);

// Resolves the ANIM (.3DI) resource referenced by a Scene from the Project archive.
std::optional<Animation> load_scene_animation(const Project& project,const Scene& scene);

// Recursive multi-document BWD world/mission scene assembly (0x1003bb70).
// Resolves INCL, STBL, GPS, BLK, BLKX, ELSB, ENDB, POS, ROT, GOFF, NAVP, GT, PTBL, FTBL,
// and filters unspawned BTHG/XPLO effect templates.
Scene load_world_scene(const Project& project,const Entry& entry,
                       std::size_t representation=0,
                       const BwdWalkOptions& options={});
} // namespace mech2
