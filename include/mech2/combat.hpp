#pragma once

#include "mech2/ai.hpp"
#include "mech2/collision.hpp"
#include "mech2/math.hpp"
#include "mech2/native_random.hpp"
#include "mech2/scene.hpp"
#include "mech2/weapons.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace mech2 {

// ============================================================================
// 1. Projectile Visual Types & Class Categories (0x1018e9b8, FUN_100427b0, FUN_10043bc0)
// ============================================================================

enum class ProjectileVisualType : std::int32_t {
    Flamer      = -1, // 0xFFFFFFFF: Flamer stream
    LargeLaser  = 0,  // Large Laser / Large Pulse Laser
    MediumLaser = 1,  // Medium Laser / Medium Pulse Laser
    SmallLaser  = 2,  // Small Laser / Small Pulse Laser
    Missile     = 3,  // Guided/Unguided Missiles (LRM, SRM, Streak SRM)
    MachineGun  = 5,  // Machine Gun tracers, AMS
    Ppc         = 6,  // Particle Projection Cannon bolt
    Narc        = 8,  // Narc beacon missile
    Ballistic   = 11, // Autocannon shells, Gauss rifle slug
    Nuclear     = 22  // Nuclear warhead
};

// ============================================================================
// 2. Target Categories & State (FUN_1001d380, FUN_1001cfd0, FUN_1001de30, FUN_1001db40)
// ============================================================================

enum class TargetCategory : std::uint16_t {
    None     = 0x0000,
    Navpoint = 0x0100, // "n" (stride 84 in DAT_10117ef0)
    Mech     = 0x0200, // "p" (pilot / mech in DAT_10113e50)
    Object   = 0x0400  // "t" (terrain / building / GT in DAT_10113f44)
};

struct TargetLockState {
    TargetCategory category{TargetCategory::None};
    std::int32_t target_id{-1}; // Index in active units/objects/navpoints
    math::Vec3 target_position{};
    float distance{0.0f};
    float bearing_deg{0.0f};    // FUN_1001dc40 output stored at mover object +0xd4.
    float elevation_deg{0.0f};  // FUN_1001dc40 output stored at +0xd8; positive is above.
    float relative_azimuth_deg{0.0f};
    float relative_elevation_deg{0.0f};
    bool in_radar_range{false};  // Within 1,750m (175,000 world units in FUN_1001d380)
    bool has_los{false};         // Clear line of sight (not occluded by terrain)
    bool locked{false};          // Weapon-system lock word bit 0x80, copied when firing arms.
};

// FUN_10041db0: weapon-system lock word +0x10c and countdown +0x8c. Lock
// belongs to the selected weapon slot, not the target; switching targets
// does not restart acquisition.
struct NativeLockState {
    bool in_cone{};    // 0x8000: in range and within the 16-degree box.
    bool acquiring{};  // 0x40: countdown armed.
    bool locked{};     // 0x80: recomputed every update.
    std::int32_t countdown_ticks{};
};

struct NativeLockInput {
    bool weapon_selected{};   // Selected slot +0xac is not -1.
    bool target_lockable{};   // +0xdc nonzero and neither 0x1000 (none) nor 0x100 (navpoint).
    bool weapon_guided{};     // Catalog +0x18.
    float distance_squared{}; // To the validated target position, world units.
    std::int32_t min_range_world{};
    std::int32_t max_range_world{};
    float target_bearing_deg{};
    float heading_deg{};          // Object +0x60.
    float torso_azimuth_deg{};    // Object +0x6c, the mover's current torso azimuth.
    float target_elevation_deg{};
    float torso_elevation_deg{};  // Mover +0x1c; positive pitches down.
    std::int32_t elapsed_ticks{};
};

inline constexpr std::int32_t kNativeLockTicks = 0x16a; // 362 ticks, two seconds.
inline constexpr float kNativeLockBoxDeg = 16.0f;
void advance_native_lock(NativeLockState& state, const NativeLockInput& input) noexcept;

// Line-of-sight raycast against recovered TerrainCollider polygons
[[nodiscard]] bool check_line_of_sight(
    const math::Vec3& from,
    const math::Vec3& to,
    const TerrainCollider& terrain) noexcept;

// ============================================================================
// 3. Combat Projectiles with Salvo Spread, Guidance & Ballistic Drop
//    (FUN_10041510, FUN_10042310, FUN_100427b0, FUN_10043090)
// ============================================================================

struct CombatProjectile {
    std::uint64_t render_relink{};
    std::size_t native_model_slot{static_cast<std::size_t>(-1)};
    std::int32_t model_object_id{-1};
    math::Vec3 model_angles{}; // FUN_10042310: pitch, heading, zero roll.
    std::uint64_t identity{}; // Host handle survives removal of other pooled projectiles.
    std::size_t weapon_id{0};
    std::int32_t shooter_id{-1}; // -1 = player, >= 0 = NPC unit ID
    TargetCategory target_category{TargetCategory::None};
    std::int32_t target_id{-1};
    ProjectileVisualType visual_type{ProjectileVisualType::SmallLaser};
    math::Vec3 position{};
    math::Vec3 velocity{};
    math::Vec3 acceleration{};
    float life_remaining{0.0f}; // Seconds
    float damage{0.0f};
    bool guided{false};
    bool ballistic_gravity{false};
    bool terminal_homing{false}; // Native forced-impact bit at <=100 world units (1m).
    bool flight_started{false};
    bool active{true};
    float beam_duration{0.0f}; // For sustained lasers
    float beam_timer{0.0f};
};

// FUN_10043430 effect rows at DAT_1018f460 (0x20 x 7 ints).
struct NativeEffectType {
    std::int32_t lifetime_ticks{};  // +0x00
    std::int32_t flash{-1};         // +0x04 FUN_1002ab80 light index
    std::int32_t sound{-1};         // +0x08 FUN_100319f0 positional sound
    std::int32_t sound_chance{-1};  // +0x0c percent, -1 always
    bool camera_flash{};            // +0x10
    bool pooled{};                  // +0x14 needs a pooled effect model
    std::int32_t extra{};           // +0x18
};
[[nodiscard]] const std::array<NativeEffectType, 32>& native_effect_types() noexcept;

// FUN_100427b0 projectile flags: low byte is the catalog +0x04 visual; hit bits
// 0x100 mech part, 0x200 GT (or flag-0x400 object), 0x400 other impact, 0x1000
// kind-7 projectile on a mech, 0x2000 player location 1..4, 0x4000 player hit.
inline constexpr std::uint32_t kNativeHitMech = 0x100, kNativeHitTarget = 0x200,
    kNativeHitImpact = 0x400, kNativeHitKind7 = 0x1000, kNativeHitPlayerFront = 0x2000,
    kNativeHitPlayer = 0x4000;

struct NativeEffect {
    std::int32_t type{};
    math::Vec3 position{};
    std::int32_t remaining_ticks{};  // Pool +0x10: lifetime + this update's ticks.
    std::int32_t shooter{-1};
    std::size_t slot{};
    math::Transform pose{};
    std::uint64_t render_relink{};
    std::int32_t model_object_id{-1};
    std::int32_t light_id{-1};
    float model_radius{};
    math::Vec3 model_center{};
};
struct NativeEffectSpawn {
    std::int32_t type{-1};          // Effect row used, after the FUN_10043430 remap.
    bool spawned{};                 // A pooled effect was started.
    std::int32_t sound{-1};         // Played sound, after its chance draw.
    bool sound_positional{};        // FUN_100319f0 second argument.
    std::int32_t flash{-1};
    std::int32_t decal_size{};      // Legacy name: requested debris count, not a decal.
    std::size_t slot{256};
};
// FUN_10043310 -> FUN_10043430 for a hit (the recursive 0x10b missile decal included).
// `at` is the hit point and `back` the point 100 units back along the ray. Same-type
// effects under type 0x17 within 500 units (native approximate length) suppress a
// third; the shared RNG draws RNG(100) only for chance-limited sounds.
// Typed pool and effect helpers are declared in native_effects.hpp.

// FUN_10040ff0: ready(1), streaming(2), cooling(0), repeat(3). The input edge arms
// the burst; its first shot waits +0x48 ticks. Cooldown starts on the update
// after the last shot, and uses +0x44. A held-fire weapon (catalog +0x10) whose
// last shot leaves a trigger held enters repeat at once; after +0x44 ticks it
// streams again if it is selected or a group trigger is held, else it is ready.
struct NativeWeaponCycle {
    enum class Phase { Ready, Streaming, Cooling, Repeat };
    Phase phase{Phase::Ready};
    std::int32_t remaining_shots{};
    std::int64_t elapsed_ticks{};
};
struct NativeCycleTriggers {
    bool any{};      // Control +0x25 or +0x27..+0x2a.
    bool group{};    // Control +0x27..+0x2a.
    bool selected{}; // This slot is the mover's +0xac selection.
};
bool arm_native_weapon_cycle(NativeWeaponCycle& cycle, const WeaponDef& weapon) noexcept;
std::int32_t advance_native_weapon_cycle(NativeWeaponCycle& cycle,
    const WeaponDef& weapon, std::int32_t elapsed_ticks, NativeCycleTriggers triggers = {}) noexcept;

// FUN_1003a1a0 / FUN_1003a1e0 integer interpolator {+0 last tick, +4 target, +8 current,
// +0xc duration ticks}. Steps truncate toward zero; a zero step still stamps the tick.
struct NativeIntInterpolator {
    std::int64_t last{};
    std::int32_t target{};
    std::int32_t current{};
    std::int32_t duration{1};
};
std::int32_t advance_native_interpolator(NativeIntInterpolator& value, std::int64_t now) noexcept;

// Mover object +0x98 (aim range, 0.2 s) and +0xa8 (hit range, 20 s), both starting at
// 50000 world units (FUN_10018de0).
struct NativeConvergence {
    NativeIntInterpolator range{0, 50000, 50000, 36};
    NativeIntInterpolator hit{0, 50000, 50000, 3620};
};
// FUN_10042060 after its aim ray: a mech/GT hit (flags & 0x300) sets the hit range to
// max(distance, 2000); +0xa0 then eases toward it. Returns the convergence distance.
std::int32_t update_native_convergence(NativeConvergence& convergence,
    std::optional<float> hit_distance, std::int64_t now) noexcept;
// FUN_10042220: (0,0,1) through the aim node's yaw and the torso elevation (+0x1c,
// positive down), mode-0 Euler; the result is Euclidean unit length.
math::Vec3 native_aim_direction(float yaw_deg, float elevation_deg) noexcept;

// FUN_10041510 / FUN_10042130 / FUN_10042310 for one projectile: the velocity points from
// the mount to `aim_point` (approximate normalization), missiles take the correlated spread,
// then the position steps 2 * model radius along the direction. The life is the catalog
// lifetime minus the weapon clock at emission (`age_ticks`).
CombatProjectile spawn_native_projectile(const WeaponDef& def, const WeaponHardpoint& hp,
    std::int32_t shooter_id, const math::Vec3& mount, const math::Vec3& aim_point, float model_radius,
    std::int32_t age_ticks, const TargetLockState& target, NativeRandomSequence& random);

// Advances a single projectile forward by dt seconds with gravity and steering guidance
void step_combat_projectile(
    CombatProjectile& proj,
    float dt,
    float planet_gravity,
    std::optional<math::Vec3> target_pos = std::nullopt) noexcept;

// Spawns a volley of projectiles (handling cluster spread for missiles and burst counts)
std::vector<CombatProjectile> spawn_weapon_salvo(
    const WeaponDef& def,
    const WeaponHardpoint& hp,
    std::int32_t shooter_id,
    const math::Vec3& muzzle_pos,
    float total_yaw_deg,
    float total_pitch_deg,
    const TargetLockState& target,
    NativeRandomSequence& random);

// ============================================================================
// 4. Limb Loss & Equipment Degradation Consequences on Combat
// ============================================================================

// Evaluates whether a weapon hardpoint can fire, given mech health / limb status
[[nodiscard]] bool is_weapon_hardpoint_functional(
    const WeaponHardpoint& hp,
    const MechHealthState& health) noexcept;

// First leg loss zeros the native damage movement field (FUN_10016a50).
[[nodiscard]] float compute_leg_speed_multiplier(const MechHealthState& health) noexcept;

// ============================================================================
// 5. Combat Visual & Explosive Effects (BTHG, XPLO)
// ============================================================================

enum class CombatEffectType : std::uint8_t {
    HitSparks = 0, // BTHG battle hit sparks / metal debris
    Explosion = 1, // XPLO fireball
    SmokePuff = 2  // Missile smoke trail / impact puff
};

struct CombatHitEffect {
    CombatEffectType type{CombatEffectType::HitSparks};
    math::Vec3 position{};
    float scale{1.0f};
    float lifetime{0.4f}; // Seconds
    float age{0.0f};
    bool active{true};
};

// ============================================================================
// 6. Targeting System (FUN_1001d380, FUN_1001cfd0, FUN_1001de30, FUN_1001db40)
// ============================================================================

class TargetingSystem {
public:
    static constexpr float kMaxRadarRange = 175000.0f; // 1750m, in original world units.
    // Prototype reticle-pick cone; native picking uses the renderer (FUN_1001db40).
    static constexpr float kReticleLockAngleDeg = 20.0f;

    void cycle_target(
        int direction, // +1 for next, -1 for previous
        const math::Vec3& player_pos,
        float player_heading_deg,
        std::span<const NpcMechUnit> units,
        std::span<const SceneObjectTaskState> objects,
        std::span<const Navpoint> navpoints,
        const TerrainCollider* terrain);

    void target_nearest_enemy(
        const math::Vec3& player_pos,
        float player_heading_deg,
        std::span<const NpcMechUnit> units,
        const TerrainCollider* terrain);

    void target_friendly(
        const math::Vec3& player_pos,
        float player_heading_deg,
        std::span<const NpcMechUnit> units,
        const TerrainCollider* terrain);

    void target_at_reticle(
        const math::Vec3& player_pos,
        const math::Vec3& aim_dir,
        std::span<const NpcMechUnit> units,
        std::span<const SceneObjectTaskState> objects,
        const TerrainCollider* terrain);

    void clear_target() noexcept;
    // Mirror of an externally validated native target (+0xdc); the lock is untouched.
    void set_target(const TargetLockState& target) noexcept { target_ = target; }

    void update(
        float dt,
        const math::Vec3& player_pos,
        float player_heading_deg,
        const math::Vec3& aim_dir,
        std::span<const NpcMechUnit> units,
        std::span<const SceneObjectTaskState> objects,
        std::span<const Navpoint> navpoints,
        const TerrainCollider* terrain);

    // FUN_10041db0 for the selected weapon; null means no selected slot.
    void advance_lock(const WeaponDef* selected_weapon, float heading_deg,
        float torso_azimuth_deg, float torso_elevation_deg, std::int32_t elapsed_ticks,
        const math::Vec3& player_pos) noexcept;

    [[nodiscard]] const TargetLockState& current_target() const noexcept { return target_; }
    [[nodiscard]] const NativeLockState& lock_state() const noexcept { return lock_; }
    [[nodiscard]] bool has_target() const noexcept { return target_.category != TargetCategory::None; }
    [[nodiscard]] bool has_lock() const noexcept { return lock_.locked; }

private:
    TargetLockState target_;
    NativeLockState lock_;
};

} // namespace mech2
