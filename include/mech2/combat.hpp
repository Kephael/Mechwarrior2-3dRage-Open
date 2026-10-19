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
    float relative_azimuth_deg{0.0f};
    float relative_elevation_deg{0.0f};
    bool in_radar_range{false};  // Within 1,750m (175,000 units in FUN_1001d380)
    bool has_los{false};         // Clear line of sight (not occluded by terrain)
    bool in_reticle_cone{false}; // Within reticle aim cone (<= 20 degrees)
    float lock_duration{0.0f};   // Accumulates while in cone with clear LOS
    bool locked{false};          // True once lock_duration >= kLockAcquireTime
};

// Line-of-sight raycast against TerrainCollider heightfield
[[nodiscard]] bool check_line_of_sight(
    const math::Vec3& from,
    const math::Vec3& to,
    const TerrainCollider& terrain) noexcept;

// ============================================================================
// 3. Combat Projectiles with Salvo Spread, Guidance & Ballistic Drop
//    (FUN_10041510, FUN_10042310, FUN_100427b0, FUN_10043090)
// ============================================================================

struct CombatProjectile {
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
    bool terminal_homing{false}; // True when distance <= 100 units (FUN_10043090)
    bool active{true};
    float beam_duration{0.0f}; // For sustained lasers
    float beam_timer{0.0f};
};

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

// Mobility multiplier from leg damage (1.0 = normal, 0.5 = 1 leg lost, 0.0 = destroyed)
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
    static constexpr float kMaxRadarRange = 1750.0f; // 175,000 units (FUN_1001d380)
    static constexpr float kLockAcquireTime = 0.8f; // Seconds in reticle cone for missile lock
    static constexpr float kReticleLockAngleDeg = 20.0f; // Reticle lock cone angle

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

    void update(
        float dt,
        const math::Vec3& player_pos,
        float player_heading_deg,
        const math::Vec3& aim_dir,
        std::span<const NpcMechUnit> units,
        std::span<const SceneObjectTaskState> objects,
        std::span<const Navpoint> navpoints,
        const TerrainCollider* terrain);

    [[nodiscard]] const TargetLockState& current_target() const noexcept { return target_; }
    [[nodiscard]] bool has_target() const noexcept { return target_.category != TargetCategory::None; }
    [[nodiscard]] bool has_lock() const noexcept { return target_.locked; }

private:
    TargetLockState target_;
};

} // namespace mech2
