#pragma once

#include "mech2/assets.hpp"
#include "mech2/bwd.hpp"
#include "mech2/gameplay.hpp"
#include "mech2/math.hpp"
#include "mech2/mission.hpp"
#include "mech2/terrain.hpp"
#include "mech2/weapons.hpp"
#include "mech2/native_damage.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace mech2 {

struct NativeDamageState;
class TerrainCollider;

#ifndef MECH2_ACTIVE_PROJECTILE_DEFINED
#define MECH2_ACTIVE_PROJECTILE_DEFINED
struct ActiveProjectile {
    std::size_t weapon_id{0};
    float pos_x{0.0f}, pos_y{0.0f}, pos_z{0.0f};
    float vel_x{0.0f}, vel_y{0.0f}, vel_z{0.0f};
    float life_remaining{0.0f}; // seconds
    float damage{0.0f};
    bool active{true};
};
#endif

// Type aliases matching reverse-engineering nomenclature and codebase types
using PrjArchive = Project;
using BwdDocument = std::vector<Chunk>;
using MekLoadout = MechLoadout;
using NavPoint = Navpoint;

// ============================================================================
// 1. AI Decision Tables (.AIT in MW2.PRJ, FUN_10014630 / FUN_100123a0 / FUN_10014290)
// ============================================================================

// Native AI state codes from MW2.DLL table at VA 0x1017f9f0
enum class AitNativeStateId : std::uint16_t {
    Nil      = 0xFFFF, // "nil" (-1)
    Idle     = 0x0000, // "idl"
    Avoid    = 0x0001, // "avd"
    Target   = 0x0002, // "tgt"
    Attack   = 0x0003, // "atk"
    Flee     = 0x0004, // "fle"
    Follow   = 0x0005, // "fol"
    Recon    = 0x0006, // "rec"
    Patrol   = 0x0007, // "ptl"
    Guard    = 0x0008, // "god" (Go Destination / Guard)
    Restart  = 0x000A, // "res"
    Shutdown = 0x000B, // "shu"
    Dead     = 0x000C  // "ded"
};

// 12-byte rule as read by FUN_10012280: condition +0, target set +2, condition
// parameter +4, action byte +6, unaligned next state +7 and next target +9.
struct AitStateRule {
    std::uint16_t condition_type{0}; // Index into DAT_1017fff0; 0 ends a rule list.
    std::uint16_t target_set{0};     // Resolved through FUN_10013890.
    std::int16_t param{0};           // Resolved through FUN_10013890.
    std::uint8_t action{0};          // Index into PTR_LAB_10180010.
    std::int16_t next_state{-1};
    std::uint16_t next_target{0};
};

// 4-byte state header entry (state_id, rule_count) + associated 12-byte rules
struct AitStateBlock {
    std::uint16_t state_id{0};
    std::uint16_t rule_count{0};
    std::vector<AitStateRule> rules;
};

struct AitTable {
    std::string name;
    std::uint16_t id{0};
    std::uint16_t state_count{0};
    std::vector<AitStateBlock> states;
    // Some shipped .AIT files (FDEFEND, FDESTROY, FRECON, LDEFEND, LDESTROY)
    // retain unreferenced 12-byte rules from the fixed compiler buffer after the
    // active state rules; we parse both the active state rules and trailing rules
    // so that 2 + state_count * 4 + total_rules_in_file * 12 == raw_byte_size.
    std::vector<AitStateRule> trailing_rules;
    std::vector<std::uint8_t> trailing_slack;
    std::size_t raw_byte_size{0};

    [[nodiscard]] std::size_t active_rule_count() const noexcept {
        std::size_t total = 0;
        for (const auto& s : states) {
            total += s.rules.size();
        }
        return total;
    }

    [[nodiscard]] std::size_t total_rule_count() const noexcept {
        return active_rule_count() + trailing_rules.size();
    }

    [[nodiscard]] std::size_t active_byte_size() const noexcept {
        return 2 + static_cast<std::size_t>(state_count) * 4 + active_rule_count() * 12;
    }

    [[nodiscard]] const AitStateBlock* find_state(std::uint16_t state_id) const noexcept;
};

AitTable parse_ait_table(std::span<const std::byte> data, std::string name = "");
AitTable parse_ait_table(std::span<const std::uint8_t> data, std::string name = "");
std::vector<AitTable> load_all_ait_tables(const PrjArchive& archive);

// ============================================================================
// 2. BWD Scene Task (TSK) Chunk Parser & Executor (VA 0x1018e928, FUN_1003c320)
// ============================================================================

enum class SceneTaskType : std::uint16_t {
    EulerRotation         = 0, // FUN_1000ef60: "<obj_id>;<rx>,<ry>,<rz>,<period_sec>"
    FaceColorCycling      = 1, // FUN_1000edc0: "<obj_id>;<n0>,<n1>,..." (palette indices)
    CircularOrbitSweep    = 2, // FUN_1000f130: "<obj_id>;<radius>,<period_sec>,<flag1>[,<flag2>]"
    KeyframeAnimation     = 3, // FUN_1000e5b0: "<obj_id>;<anim_id>,<flags>,<track_idx>"
    PositionalSound       = 4, // FUN_1000f370: "<obj_id>;<max_dist>,<sound_name>[,<loop_flag>]"
    SplinePathFollower    = 5  // FUN_1000f4f0: "<obj_id>;<loop_mode>,<rotate_mode>,<path_name>"
};

enum class SplineLoopMode : std::uint8_t {
    OneShot = 0, // "oneshot"
    Loop    = 1, // "loop"
    Repeat  = 2  // "repeat"
};

struct SceneTask {
    SceneTaskType type{SceneTaskType::EulerRotation};
    std::uint16_t param1{0}; // frame delay / period parameter
    std::uint16_t param2{0}; // secondary flags
    std::int32_t object_id{0};
    std::string raw_descriptor;
    // On its chunk's task list (Scene::TaskRecord::chunk). A type 4 task off the list has no
    // emitter (FUN_1000f370 init fails on FUN_10024c10 = -1), and only listed tasks pause.
    bool chunk{true};

    // Type 0: Continuous Euler rotation
    math::Vec3 rotation_degrees{};
    float period_seconds{0.0f};

    // Type 1: face colour cycling. FUN_1000edc0 keeps up to 16 numbers, each shifted left 4
    // (0x1000ee64): a mode 0 face word whose palette index, (light << 4) | (colour >> 4) in
    // LAB_1002a0c0, is the number. See native_face_cycle_word.
    std::vector<std::uint16_t> face_words;

    // Type 2: Circular orbit / turret sweep
    float orbit_radius{0.0f};
    std::int32_t orbit_flag1{0};
    std::int32_t orbit_flag2{0};

    // Type 3: Keyframe animation track playback
    std::int32_t anim_id{0};
    std::int32_t anim_flags{0};
    std::int32_t track_index{0};

    // Type 4: 3D positional sound emitter
    float max_sound_distance{0.0f};
    std::string sound_name;
    bool sound_loop{false};

    // Type 5: Spline path follower
    SplineLoopMode spline_loop_mode{SplineLoopMode::OneShot};
    bool spline_rotate{false};
    std::string path_name;
};

SceneTask parse_tsk_chunk(std::span<const std::byte> payload);
SceneTask parse_tsk_chunk(std::span<const std::uint8_t> payload);
std::vector<SceneTask> extract_bwd_scene_tasks(const BwdDocument& chunks);
std::vector<SceneTask> extract_bwd_scene_tasks(std::span<const std::uint8_t> bwd_bytes);

// FUN_1000edc0's run (message 1, 0x1000eebe..0x1000ef3d): face `face` of the object's mesh (FUN_100295a0)
// takes word[(face + (now / period) % count) % count], `now` being the tick counter
// DAT_1017ef94 and a zero period counting as 1. FUN_10008c10 runs it every `period` ticks, so
// the colours step one face along the mesh each period: the lights of a runway or a tower run,
// and Golden Spade's shield dome (33 nine times and 34 once, every 10 ticks) is solid dark blue
// with one brighter facet in ten moving round it. 0 for a task without numbers.
[[nodiscard]] std::uint16_t native_face_cycle_word(const SceneTask& task, std::size_t face,
                                                   std::uint32_t now) noexcept;

struct SceneObjectTaskState {
    std::int32_t object_id{0};
    math::Vec3 position{};
    math::Vec3 euler_angles_deg{};
    float orbit_angle_deg{0.0f};
    float tangential_speed{0.0f};
    // FUN_1000f130's accumulated moves of the object's node: the sum of its type 2 tasks'
    // tangent steps (FUN_1000fef0) and turns about its own y (FUN_10010020), modulo 360.
    math::Vec3 orbit_offset{};
    float orbit_yaw_deg{0.0f};
    float keyframe_cursor{0.0f};
    bool keyframe_is_angular{false};
    float spline_progress{0.0f};
    bool spline_finished{false};
};

struct ActiveSoundCue3d {
    std::int32_t object_id{0};
    std::string sound_name;
    float max_distance{0.0f};
    float current_distance{0.0f};
    float attenuated_volume{0.0f}; // 0.0 .. 1.0 (FUN_10031ac0 linear attenuation)
    bool loop{false};
};

class SceneTaskRunner {
public:
    static constexpr float kTicksPerSecond = 181.0f; // 181.0f ticks/sec in FUN_1000ef60

    void load_tasks(std::vector<SceneTask> tasks);
    void add_task(SceneTask task);
    void set_object_base_position(std::int32_t object_id, math::Vec3 pos);

    void bind_paths(std::span<const PtblPath> paths);
    void add_path(PtblPath path);
    [[nodiscard]] const PtblPath* find_path(std::string_view name) const noexcept;
    [[nodiscard]] std::span<const PtblPath> bound_paths() const noexcept { return bound_paths_; }
    [[nodiscard]] const std::vector<PtblPath>& paths() const noexcept { return paths_; }

    // Advances all registered scene tasks by dt_seconds and evaluates 3D sound attenuation
    void step(float dt_seconds, math::Vec3 listener_pos = {});
    // FUN_10025260 runs a chunk's own task list only while the chunk is loaded: tasks of these
    // objects hold still (their timers do not advance).
    void set_paused_objects(std::unordered_set<std::int32_t> objects) { paused_ = std::move(objects); }
    [[nodiscard]] bool paused(std::int32_t object_id) const noexcept { return paused_.contains(object_id); }

    [[nodiscard]] const std::vector<SceneTask>& tasks() const noexcept { return tasks_; }
    [[nodiscard]] const SceneObjectTaskState* find_object_state(std::int32_t object_id) const noexcept;
    [[nodiscard]] const std::vector<SceneObjectTaskState>& object_states() const noexcept { return object_states_; }
    [[nodiscard]] const std::vector<ActiveSoundCue3d>& sound_cues() const noexcept { return sound_cues_; }

private:
    SceneObjectTaskState& get_or_create_state(std::int32_t object_id);

    std::vector<SceneTask> tasks_;

    // FUN_1000f4f0's per-task follower state: the path clock (+0x0c) and its six ramps,
    // x/y/z (+0x1c/+0x2c/+0x3c, FUN_1003a280) and rx/ry/rz (+0x4c/+0x60/+0x74, FUN_1003a3a0).
    struct SplineFollowerState {
        bool started{false};
        bool stopped{false}; // A finished "oneshot" path stops updating (0x1000f91f).
        float start_tick{0.0f};
        std::array<float, 3> position{}, position_target{};
        std::array<float, 3> angles{}, angle_targets{};
    };

    std::unordered_set<std::int32_t> paused_;
    std::vector<float> task_timers_;
    std::vector<SplineFollowerState> spline_states_;
    // FUN_1000f130's per-task angle (+0x08) and the tick of its last run (+0x18).
    struct OrbitState {
        float angle_deg{0.0f};
        float last_tick{0.0f};
    };
    std::vector<OrbitState> orbit_states_;
    std::vector<SceneObjectTaskState> object_states_;
    std::vector<ActiveSoundCue3d> sound_cues_;
    std::vector<PtblPath> paths_;
    std::span<const PtblPath> bound_paths_;
};

// ============================================================================
// 3. 3D Ray-AABB Hit Detection (FUN_1000da80, FUN_1000b9a0, FUN_1000dc90)
//    & BattleTech 11-Zone Armor / 8-Zone Internal Structure Damage Model
// ============================================================================

struct Aabb3d {
    math::Vec3 min{};
    math::Vec3 max{};

    [[nodiscard]] math::Vec3 center() const noexcept {
        return {
            0.5f * (min.x + max.x),
            0.5f * (min.y + max.y),
            0.5f * (min.z + max.z)
        };
    }

    [[nodiscard]] math::Vec3 extents() const noexcept {
        return {
            0.5f * (max.x - min.x),
            0.5f * (max.y - min.y),
            0.5f * (max.z - min.z)
        };
    }
};

struct Ray3d {
    math::Vec3 origin{};
    math::Vec3 direction{}; // need not be normalized; max_distance scales along direction if unit
    float max_distance{1.0e6f};
};

struct RayHitResult {
    bool hit{false};
    float distance{0.0f};
    math::Vec3 point{};
    math::Vec3 normal{};
    int hit_axis{0}; // 0 = X, 1 = Y, 2 = Z (matches %edi in FUN_1000da80)
};

// Matches FUN_1000da80 + FUN_1000b9a0 3-axis slab intersection
[[nodiscard]] RayHitResult intersect_ray_aabb(const Ray3d& ray, const Aabb3d& box) noexcept;

// Matches FUN_1000dc90 2D horizontal (XZ plane) point-in-AABB containment test
[[nodiscard]] bool point_in_aabb_xz(math::Vec3 point, const Aabb3d& box) noexcept;

// 11 BattleTech Armor Zones matching MechLoadout::armor in include/mech2/weapons.hpp:
// 0=HD, 1=CT, 2=CTR, 3=LT, 4=LTR, 5=RT, 6=RTR, 7=LA, 8=RA, 9=LL, 10=RL
enum class ArmorZone : std::uint8_t {
    Head             = 0,
    CenterTorso      = 1,
    CenterTorsoRear  = 2,
    LeftTorso        = 3,
    LeftTorsoRear    = 4,
    RightTorso       = 5,
    RightTorsoRear   = 6,
    LeftArm          = 7,
    RightArm         = 8,
    LeftLeg          = 9,
    RightLeg         = 10
};

// 8 BattleTech Internal Structure Zones matching MechLoadout::internal_structure:
// 0=Head, 1=CT, 2=LT, 3=RT, 4=LA, 5=RA, 6=LL, 7=RL
enum class StructureZone : std::uint8_t {
    Head        = 0,
    CenterTorso = 1,
    LeftTorso   = 2,
    RightTorso  = 3,
    LeftArm     = 4,
    RightArm    = 5,
    LeftLeg     = 6,
    RightLeg    = 7
};

[[nodiscard]] StructureZone armor_to_structure_zone(ArmorZone az) noexcept;

struct DamageApplicationResult {
    ArmorZone armor_zone{ArmorZone::CenterTorso};
    StructureZone structure_zone{StructureZone::CenterTorso};
    float armor_damage_applied{0.0f};
    float structure_damage_applied{0.0f};
    bool zone_destroyed{false};
    bool mech_destroyed{false};
};

class MechHealthState {
public:
    MechHealthState();
    explicit MechHealthState(const MekLoadout& loadout);

    void init_from_loadout(const MekLoadout& loadout);
    // Preserve the public HUD/prototype API while native damage owns criticals,
    // zones and terminal state. These adapters only translate zone ordering.
    void write_native_health(NativeDamageState& state) const;
    void read_native_health(const NativeDamageState& state);

    // Resolves which of the 11 armor zones was struck given world hit point,
    // incoming ray direction, mech world AABB, and mech heading in degrees.
    [[nodiscard]] ArmorZone resolve_hit_zone(math::Vec3 hit_point,
                                             math::Vec3 incoming_dir,
                                             const Aabb3d& mech_box,
                                             float mech_heading_deg) const noexcept;

    // Applies damage to the specified armor zone, overflowing excess into internal structure.
    DamageApplicationResult apply_damage(ArmorZone zone, float damage) noexcept;

    [[nodiscard]] float armor(ArmorZone zone) const noexcept {
        return armor_[static_cast<std::size_t>(zone)];
    }
    [[nodiscard]] float structure(StructureZone zone) const noexcept {
        return internal_structure_[static_cast<std::size_t>(zone)];
    }
    [[nodiscard]] bool is_zone_destroyed(StructureZone zone) const noexcept {
        return zone_destroyed_[static_cast<std::size_t>(zone)];
    }
    [[nodiscard]] bool is_destroyed() const noexcept;
    [[nodiscard]] float total_armor_remaining() const noexcept;
    [[nodiscard]] float total_structure_remaining() const noexcept;
    [[nodiscard]] float health_fraction() const noexcept;

private:
    std::array<float, 11> armor_{};
    std::array<float, 8> internal_structure_{};
    std::array<bool, 8> zone_destroyed_{};
    bool terminal_destroyed_{};
    float initial_total_health_{1.0f};
};

// ============================================================================
// 4. NPC Mech AI Controller (AiBehaviorState, NpcMechUnit, AiManager)
// ============================================================================

enum class AiBehaviorState : std::uint8_t {
    Idle    = 0,
    Patrol  = 1,
    Defend  = 2,
    Attack  = 3,
    Evade   = 4, // Retreat / FLEAVE.AIT when heavily damaged
    Dead    = 5
};

struct InitRecord {
    float x{0.0f};
    float y{0.0f};
    float z{0.0f};
    std::uint16_t unit_type{0};
    std::uint16_t group_id{0};
    std::string config_str;
};

struct NpcMechUnit {
    std::uint32_t unit_id{0};
    InitRecord spawn_record{};
    math::Vec3 position{};
    float heading_deg{0.0f};
    float torso_twist_deg{0.0f};
    float current_speed{0.0f};
    float max_speed{64.8f};     // m/s
    float turn_rate_deg{60.0f}; // deg/s

    // Present only when actual BWD/MGDF physics have been bound. Unbound units
    // keep the earlier AI prototype path instead of inventing chassis geometry.
    bool physics_bound{};
    MechPhysics physics;
    // GP class (scene mover_class): 3 turrets (FUN_10021d20) and 7 doors (FUN_100221f0) have
    // their own controllers and no ground physics; the other classes share FUN_1001a530.
    std::int16_t mover_class{1};
    float turret_twist_target{};  // Turret +0x08 and +0x18: the 0.8 s ramp targets of the
    float turret_pitch_target{};  // twist (+0x0c) and pitch (+0x1c), FUN_10021cb0.
    math::Vec3 door_target{};     // Door +0x28 / +0x48 / +0x38: the 0.3 s position ramps' targets.
    float door_speed{};           // Mover +0x88: MEK +4 * 105.4945.
    std::int32_t scene_root_id{-1};
    math::Vec3 native_velocity{};
    math::Vec3 native_proposed_velocity{};
    float target_speed{}; // World units/second, selected in controller phase.
    // Mover +0x30 speed response duration: 0.2 s until the animation gate sets 90.5 ticks.
    float speed_response_seconds{0.2f};
    float target_yaw_rate{};
    float yaw_rate{};
    // Mover +0x48/+0x4c (normalized, bias removed): the controller sets the target and
    // FUN_100196a0 smooths it at the start of physics (0x1001972f), before the next
    // controller's FUN_1000bb10 reads the smoothed value.
    float throttle_target{};
    float smoothed_throttle{};
    bool grounded{true};
    float landing_velocity{}; // Vertical speed (units/tick) before this update's ground contact.
    bool airborne{};        // Object +0x80 & 4 from the last contact test.
    bool running_cleared{}; // This physics update cleared object +0x80 bit 0 (0x1001a1a2).
    std::int32_t previous_contact_id{-1};
    // Mover +0x10d bit 0, set by FUN_1000cc40 as the wreck flies apart: FUN_100196a0 returns at
    // once (0x100196d1) and FUN_1000c190 skips it as a contact candidate.
    bool shattered{};
    bool blocked{};               // Mover +0xa4: collided this update off walkable ground.
    // This update's contact after the ground sample (FUN_100196a0, 0x10019eba), for the
    // caller's effects: mover or obstacle, its id, the contact normal (DAT_1017f7a0..a8),
    // the proposed velocity (+0x100) and the clearance gap to the sampled ground.
    struct Contact {
        bool hit{};
        bool mover{};
        std::int32_t id{-1};
        math::Vec3 normal{};
        math::Vec3 velocity{};
        float gap{};
    } contact;
    // A network slot's mover (object +0x14 & 1): FUN_10033330 places it from "DA" records,
    // FUN_100196a0 skips its physics (0x100196fa) and no AI drives it.
    std::int32_t remote_slot{-1};
    bool remote_lock{};           // Mover +0x10c & 0x80 from "DA" flag 0x800.
    bool remote_reverse{};        // Control +0x2f from "DA" flag 0x10.
    std::int32_t remote_attacker{-1}; // Object +0x114.
    bool remote_destroyed{};      // DAT_1008dfa0[slot].
    math::Vec3 ground_normal{};
    NativeDamageState damage;
    std::int32_t native_skill{2}; // FUN_10012560 +0x158 from the GPS AI words.
    bool native_controlled{};     // Driven by native_ai (MTBL/AIT); prototype step skips it.
    // Native control record jump inputs (+0x1d held, +0x1e..+0x21 jet directions).
    bool jump_held{};
    bool jet_left{}, jet_right{}, jet_forward{}, jet_backward{};
    float rudder_raw{};           // Control +0x0c, +-1024.

    MekLoadout loadout{};
    MechHealthState health{};
    std::vector<float> weapon_cooldowns;

    AiBehaviorState behavior{AiBehaviorState::Idle};
    std::size_t active_ait_index{0};
    std::uint16_t native_state_id{0}; // matches AitStateBlock::state_id
    std::size_t current_navpoint_index{0};
    math::Vec3 defend_center{};
    float defend_radius{300.0f};

    [[nodiscard]] Aabb3d world_aabb() const noexcept {
        // Hit-geometry adapter, not native per-polygon hits. Bound units use their
        // MGDF collision radius and clearance in original world units; unbound
        // prototype units keep the earlier metre-scale box.
        if (physics_bound) {
            const auto r = static_cast<float>(physics.collision_radius);
            const auto h = static_cast<float>(physics.ground_clearance);
            return Aabb3d{{position.x - r, position.y - h, position.z - r},
                          {position.x + r, position.y, position.z + r}};
        }
        return Aabb3d{
            {position.x - 3.0f, position.y, position.z - 3.0f},
            {position.x + 3.0f, position.y + 12.0f, position.z + 3.0f}
        };
    }

    [[nodiscard]] bool is_alive() const noexcept {
        return !health.is_destroyed() && behavior != AiBehaviorState::Dead;
    }
};

class AiManager {
public:
    void set_ait_tables(std::vector<AitTable> tables);
    void set_navpoints(std::vector<NavPoint> navpoints);

    std::size_t spawn_unit(const InitRecord& record,
                           const MekLoadout& loadout,
                           AiBehaviorState initial_behavior = AiBehaviorState::Idle,
                           std::size_t ait_index = 0);

    // Steps all NPC mechs forward by dt_seconds, evaluating AIT state rules,
    // steering/moving, and firing cooled-down weapons at player_pos.
    void step(float dt_seconds, math::Vec3 player_pos, const TerrainCollider* terrain = nullptr);

    // Evaluates a weapon ray against all living NPC mechs and applies damage to the closest hit.
    std::optional<DamageApplicationResult> resolve_ray_attack(
        const Ray3d& ray,
        float damage,
        std::uint32_t* out_hit_unit_id = nullptr,
        std::size_t exclude_index = static_cast<std::size_t>(-1)); // Shooter unit index.

    // Evaluates active projectiles against all living NPC mech AABBs.
    std::size_t resolve_projectiles(std::vector<ActiveProjectile>& projectiles);

    [[nodiscard]] std::vector<NpcMechUnit>& units() noexcept { return units_; }
    [[nodiscard]] const std::vector<NpcMechUnit>& units() const noexcept { return units_; }
    [[nodiscard]] std::vector<ActiveProjectile>& npc_projectiles() noexcept {
        return npc_projectiles_;
    }
    [[nodiscard]] const std::vector<ActiveProjectile>& npc_projectiles() const noexcept {
        return npc_projectiles_;
    }
    [[nodiscard]] const std::vector<AitTable>& ait_tables() const noexcept { return ait_tables_; }
    [[nodiscard]] const std::vector<NavPoint>& navpoints() const noexcept { return navpoints_; }

private:
    void evaluate_ait_transitions(NpcMechUnit& unit, float dist_to_player, const TerrainCollider* terrain, math::Vec3 player_pos);

    std::vector<AitTable> ait_tables_;
    std::vector<NavPoint> navpoints_;
    std::vector<NpcMechUnit> units_;
    std::vector<ActiveProjectile> npc_projectiles_;
};

} // namespace mech2
