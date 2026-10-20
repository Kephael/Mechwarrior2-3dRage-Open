#include "mech2/combat.hpp"
#include "mech2/native_metric.hpp"
#include "mech2/movement.hpp"
#include "mech2/vertical.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace mech2 {

namespace {

constexpr float kDegToRad = static_cast<float>(std::numbers::pi / 180.0);
constexpr float kRadToDeg = static_cast<float>(180.0 / std::numbers::pi);

float normalize_angle_deg(float deg) noexcept {
    while (deg > 180.0f) deg -= 360.0f;
    while (deg < -180.0f) deg += 360.0f;
    return deg;
}

float dot(const math::Vec3& a, const math::Vec3& b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

} // namespace

const std::array<NativeEffectType, 32>& native_effect_types() noexcept {
    // DAT_1018f460, read from the supplied DLL bytes (combat_test compares them).
    static constexpr std::array<NativeEffectType, 32> table{{
        {271, -1, 251, -1, false, true, 0}, {271, -1, 251, -1, false, true, 0},
        {271, -1, 251, -1, false, true, 0}, {253, 1, 210, -1, true, true, 1},
        {253, 1, 210, -1, true, true, 1}, {90, -1, 250, -1, false, true, 0},
        {579, 2, 235, -1, true, true, 1}, {398, 1, 188, -1, false, true, 1},
        {90, -1, 248, -1, false, true, 0}, {162, -1, 239, 10, false, true, 0},
        {0, -1, -1, -1, false, false, 0}, {1810, -1, -1, -1, false, true, 0},
        {398, 1, 210, -1, true, true, 1}, {579, 1, 246, -1, true, true, 1},
        {72, -1, 249, -1, false, true, 0}, {72, -1, 249, -1, false, true, 0},
        {72, -1, 249, -1, false, true, 0}, {108, 1, 255, -1, true, true, 1},
        {144, -1, 252, -1, false, true, 0}, {362, 1, 210, -1, true, true, 1},
        {362, 1, 210, -1, true, true, 1}, {579, 2, 235, -1, true, true, 1},
        {5430, -1, 209, -1, true, true, 1}, {36, -1, -1, -1, false, true, 0},
        {36, -1, -1, -1, false, true, 0}, {72, -1, -1, -1, false, true, 0},
        {36, -1, -1, -1, false, true, 0}, {36, -1, -1, -1, false, true, 0},
        {36, -1, -1, -1, false, true, 0}, {36, -1, -1, -1, false, true, 0},
        {36, -1, -1, -1, false, true, 0}, {36, -1, -1, -1, false, true, 0},
    }};
    return table;
}

bool arm_native_weapon_cycle(NativeWeaponCycle& cycle, const WeaponDef& weapon) noexcept {
    if (cycle.phase != NativeWeaponCycle::Phase::Ready) return false;
    cycle.phase = NativeWeaponCycle::Phase::Streaming;
    cycle.remaining_shots = std::max(1, weapon.volley_count);
    cycle.elapsed_ticks = 0;
    return true;
}

std::int32_t advance_native_weapon_cycle(NativeWeaponCycle& cycle,
    const WeaponDef& weapon, std::int32_t elapsed_ticks, NativeCycleTriggers triggers) noexcept {
    if (elapsed_ticks < 0) return 0;
    if (cycle.phase == NativeWeaponCycle::Phase::Ready) return 0;
    if (cycle.phase == NativeWeaponCycle::Phase::Streaming && cycle.remaining_shots == 0) {
        cycle.phase = NativeWeaponCycle::Phase::Cooling;
        cycle.elapsed_ticks = 0;
        return 0;
    }
    cycle.elapsed_ticks += elapsed_ticks;
    const auto cooldown = static_cast<int>(std::lround(weapon.recycle_time * kMovementTicksPerSecond));
    if (cycle.phase == NativeWeaponCycle::Phase::Cooling) {
        if (cycle.elapsed_ticks >= cooldown) {
            cycle.phase = NativeWeaponCycle::Phase::Ready;
            cycle.elapsed_ticks = 0;
        }
        return 0;
    }
    if (cycle.phase == NativeWeaponCycle::Phase::Repeat) {
        if (cycle.elapsed_ticks >= cooldown) {
            cycle.phase = triggers.selected || triggers.group
                ? NativeWeaponCycle::Phase::Streaming : NativeWeaponCycle::Phase::Ready;
            cycle.elapsed_ticks = 0;
        }
        return 0;
    }
    const auto interval = std::max(1, weapon.burst_interval_ticks);
    const auto shots = static_cast<std::int32_t>(std::min<std::int64_t>(
        cycle.remaining_shots, cycle.elapsed_ticks / interval));
    cycle.remaining_shots -= shots;
    cycle.elapsed_ticks -= shots * interval;
    if (shots > 0 && cycle.remaining_shots == 0 && weapon.held_fire_repeat && triggers.any) {
        // The repeat clock starts at the final shot's update, not its interval.
        cycle.phase = NativeWeaponCycle::Phase::Repeat;
        cycle.remaining_shots = std::max(1, weapon.volley_count);
        cycle.elapsed_ticks = 0;
    }
    return shots;
}

// ============================================================================
// 1. Line of Sight Raycast
// ============================================================================

bool check_line_of_sight(
    const math::Vec3& from,
    const math::Vec3& to,
    const TerrainCollider& terrain) noexcept {
    if (terrain.empty()) return true;

    const math::Vec3 diff{to.x - from.x, to.y - from.y, to.z - from.z};
    const float dist = std::sqrt(dot(diff, diff));
    if (dist <= 1.0e-3f) return true;

    const math::Vec3 dir{diff.x / dist, diff.y / dist, diff.z / dist};
    const auto sample = terrain.raycast(from, dir, dist);

    // If raycast hit terrain at distance < dist - 1.0f, it's occluded
    if (sample.hit && sample.distance > 0.5f && sample.distance < (dist - 1.0f)) {
        return false;
    }
    return true;
}

// ============================================================================
// 2. Projectile Flight Physics & Steering Guidance (FUN_100427b0, FUN_10043090)
// ============================================================================

void step_combat_projectile(
    CombatProjectile& proj,
    float dt,
    float planet_gravity,
    std::optional<math::Vec3> target_pos) noexcept {
    if (!proj.active || dt <= 0.0f) return;

    proj.life_remaining -= dt;

    // Beam weapons (lasers, flamer) sustain their beam contact
    const bool is_beam = (
        proj.visual_type == ProjectileVisualType::Flamer ||
        proj.visual_type == ProjectileVisualType::LargeLaser ||
        proj.visual_type == ProjectileVisualType::MediumLaser ||
        proj.visual_type == ProjectileVisualType::SmallLaser
    );
    if (is_beam && proj.beam_duration > 0.0f) {
        proj.beam_timer += dt;
        if (proj.beam_timer >= proj.beam_duration) {
            proj.active = false;
            return;
        }
    }

    // FUN_100427b0 integrates using the previous update's acceleration.
    // Initial gravity uses catalog +0x28 * DAT_1017ede0 in world units/tick².
    if (proj.ballistic_gravity && (!proj.guided || !proj.flight_started)) {
        proj.acceleration = {0.0f, -std::max(0.0f, planet_gravity) * 0.0296f *
            kMovementTicksPerSecond * kMovementTicksPerSecond, 0.0f};
    }
    proj.position.x += proj.velocity.x * dt + 0.5f * proj.acceleration.x * dt * dt;
    proj.position.y += proj.velocity.y * dt + 0.5f * proj.acceleration.y * dt * dt;
    proj.position.z += proj.velocity.z * dt + 0.5f * proj.acceleration.z * dt * dt;
    const auto previous_velocity = proj.velocity;
    proj.velocity.x += proj.acceleration.x * dt;
    proj.velocity.y += proj.acceleration.y * dt;
    proj.velocity.z += proj.acceleration.z * dt;
    proj.flight_started = true;
    if (proj.life_remaining <= 0.0f) {
        proj.active = false;
        return;
    }

    // FUN_10043090 computes acceleration for the next update. Its 100-unit
    // threshold sets a forced-impact flag; it does not increase steering power.
    if (proj.guided && target_pos.has_value()) {
        const math::Vec3 diff{
            target_pos->x - proj.position.x,
            target_pos->y - proj.position.y,
            target_pos->z - proj.position.z
        };
        const float dist = native_approximate_length(diff);
        if (dist <= 100.0f) {
            proj.terminal_homing = true;
        }
        if (dist > 0.0f) {
            const math::Vec3 d_target{diff.x / dist, diff.y / dist, diff.z / dist};
            const float speed = native_approximate_length(previous_velocity);
                const math::Vec3 v_norm = speed > 1.0e-7f * kMovementTicksPerSecond
                    ? math::Vec3{previous_velocity.x / speed, previous_velocity.y / speed,
                        previous_velocity.z / speed}
                    : math::Vec3{previous_velocity.x/kMovementTicksPerSecond,
                        previous_velocity.y/kMovementTicksPerSecond, previous_velocity.z/kMovementTicksPerSecond};
                // Steer vector: a_steer = (d_target - v_norm) * steer_power
                constexpr float steer_power = kMovementTicksPerSecond * kMovementTicksPerSecond;
                proj.acceleration.x = (d_target.x - v_norm.x) * steer_power;
                proj.acceleration.y = (d_target.y - v_norm.y) * steer_power;
                proj.acceleration.z = (d_target.z - v_norm.z) * steer_power;
        }
    } else if (proj.guided) proj.acceleration = {};
}

std::int32_t advance_native_interpolator(NativeIntInterpolator& value, std::int64_t now) noexcept {
    const std::int32_t difference = value.target - value.current;
    if (difference == 0 || value.duration == 0) {
        value.last = now;
        return value.current;
    }
    const auto step = static_cast<std::int32_t>(((now - value.last) * difference) / value.duration);
    if ((difference >= 0 || difference < step) && (difference < 1 || step < difference))
        value.current += step;
    else
        value.current = value.target;
    value.last = now;
    return value.current;
}

std::int32_t update_native_convergence(NativeConvergence& convergence,
    std::optional<float> hit_distance, std::int64_t now) noexcept {
    advance_native_interpolator(convergence.hit, now);
    if (hit_distance)
        convergence.hit.current = *hit_distance <= 2000.0f ? 2000 : static_cast<std::int32_t>(*hit_distance);
    convergence.range.target = convergence.hit.current;
    return advance_native_interpolator(convergence.range, now);
}

math::Vec3 native_aim_direction(float yaw_deg, float elevation_deg) noexcept {
    // Mode-0 FUN_1002e460 with roll 0, applied to (0,0,1); positive elevation points down.
    const float yaw = yaw_deg * kDegToRad, pitch = elevation_deg * kDegToRad;
    return {std::sin(yaw) * std::cos(pitch), -std::sin(pitch), std::cos(yaw) * std::cos(pitch)};
}

CombatProjectile spawn_native_projectile(const WeaponDef& def, const WeaponHardpoint& hp,
    std::int32_t shooter_id, const math::Vec3& mount, const math::Vec3& aim_point, float model_radius,
    std::int32_t age_ticks, const TargetLockState& target, NativeRandomSequence& random) {
    CombatProjectile proj;
    proj.weapon_id = static_cast<std::size_t>(hp.weapon_id);
    proj.shooter_id = shooter_id;
    proj.target_category = target.category;
    proj.target_id = target.target_id;
    proj.visual_type = static_cast<ProjectileVisualType>(def.visual_type);
    proj.damage = def.damage;
    proj.life_remaining = static_cast<float>(def.projectile_lifetime_ticks - age_ticks) / kMovementTicksPerSecond;
    proj.ballistic_gravity = def.gravity_affected;
    proj.beam_duration = def.beam_duration;
    proj.active = true;
    math::Vec3 direction{aim_point.x - mount.x, aim_point.y - mount.y, aim_point.z - mount.z};
    const float length = native_approximate_length(direction); // FUN_1002f560
    if (length > 0.0f) direction = {direction.x / length, direction.y / length, direction.z / length};
    proj.model_angles = {-std::asin(std::clamp(direction.y, -1.0f, 1.0f)) / kDegToRad,
        std::atan2(direction.x, direction.z) / kDegToRad, 0.0f};
    math::Vec3 spawn = mount;
    if (def.projectile_kind == 3 || def.projectile_kind == 4) {
        // FUN_10042310 correlated spread with one RNG(200) - 100 draw.
        const float offset = static_cast<float>(static_cast<int>(random.next(200)) - 100);
        math::Vec3 lateral{-direction.z, 0.0f, direction.x};
        const auto lateral_length = native_approximate_length(lateral);
        if (lateral_length > 1.0e-7f) { lateral.x /= lateral_length; lateral.z /= lateral_length; }
        spawn.x += offset * (direction.y * lateral.z + lateral.x);
        spawn.z += offset * (-direction.y * lateral.x + lateral.z);
        spawn.y += offset * (direction.x * lateral.z + direction.z * lateral.x);
    }
    // FUN_1000fef0: two model radii forward along the direction.
    spawn = {spawn.x + direction.x * 2.0f * model_radius, spawn.y + direction.y * 2.0f * model_radius,
             spawn.z + direction.z * 2.0f * model_radius};
    proj.position = spawn;
    const float speed = def.velocity * kMovementTicksPerSecond;
    proj.velocity = {direction.x * speed, direction.y * speed, direction.z * speed};
    proj.guided = def.is_guided && target.locked &&
        (target.category == TargetCategory::Mech || target.category == TargetCategory::Object);
    return proj;
}

std::vector<CombatProjectile> spawn_weapon_salvo(
    const WeaponDef& def,
    const WeaponHardpoint& hp,
    std::int32_t shooter_id,
    const math::Vec3& muzzle_pos,
    float total_yaw_deg,
    float total_pitch_deg,
    const TargetLockState& target,
    NativeRandomSequence& random) {
    std::vector<CombatProjectile> salvo;
    const int count = std::max(1, def.volley_count);
    salvo.reserve(static_cast<std::size_t>(count));

    const float yaw_rad = total_yaw_deg * kDegToRad;
    const float pitch_rad = total_pitch_deg * kDegToRad;

    const math::Vec3 forward{
        std::sin(yaw_rad) * std::cos(pitch_rad),
        -std::sin(pitch_rad),
        std::cos(yaw_rad) * std::cos(pitch_rad)
    };

    const float base_speed = def.velocity;
    const float lifetime = static_cast<float>(def.projectile_lifetime_ticks) / kMovementTicksPerSecond;

    // Split damage across cluster pellets for shotgun-type autocannons (LB-X),
    // or keep full damage per missile/shot for standard volleys.
    float damage_per_shot = def.damage;
    if (count > 1 && def.type == WeaponType::Ballistic) {
        damage_per_shot = def.damage / static_cast<float>(count);
    }

    const bool is_missile = (def.projectile_kind == 3 || def.projectile_kind == 4);
    const auto forward_length = native_approximate_length(forward);
    const math::Vec3 native_forward{forward.x / forward_length, forward.y / forward_length,
        forward.z / forward_length};

    for (int i = 0; i < count; ++i) {
        CombatProjectile proj;
        proj.weapon_id = static_cast<std::size_t>(hp.weapon_id);
        proj.shooter_id = shooter_id;
        proj.target_category = target.category;
        proj.target_id = target.target_id;
        proj.visual_type = static_cast<ProjectileVisualType>(def.visual_type);
        proj.damage = damage_per_shot;
        proj.life_remaining = lifetime;
        proj.ballistic_gravity = def.gravity_affected;
        proj.beam_duration = def.beam_duration;
        proj.active = true;

        math::Vec3 spawn = muzzle_pos;

        // FUN_10042310 draws one shared scalar in [-100,99], not independent
        // horizontal/vertical samples. Preserve its correlated displacement.
        if (is_missile) {
            const float offset = static_cast<float>(static_cast<int>(random.next(200)) - 100);
            math::Vec3 lateral{-native_forward.z, 0.0f, native_forward.x};
            const auto length = native_approximate_length(lateral);
            if (length > 1.0e-7f) { lateral.x /= length; lateral.z /= length; }
            spawn.x += offset * (native_forward.y * lateral.z + lateral.x);
            spawn.z += offset * (-native_forward.y * lateral.x + lateral.z);
            spawn.y += offset * (native_forward.x * lateral.z + native_forward.z * lateral.x);
        }

        proj.position = spawn;
        proj.velocity = {
            native_forward.x * base_speed * kMovementTicksPerSecond,
            native_forward.y * base_speed * kMovementTicksPerSecond,
            native_forward.z * base_speed * kMovementTicksPerSecond
        };

        // Guidance configuration
        proj.guided = def.is_guided && target.locked &&
            (target.category == TargetCategory::Mech || target.category == TargetCategory::Object);

        salvo.push_back(proj);
    }

    return salvo;
}

// ============================================================================
// 3. Limb Loss & Equipment Degradation Consequences
// ============================================================================

bool is_weapon_hardpoint_functional(
    const WeaponHardpoint& hp,
    const MechHealthState& health) noexcept {
    switch (hp.location) {
        case 0: // Head
            return !health.is_zone_destroyed(StructureZone::Head);
        case 1: // Center Torso
            return !health.is_zone_destroyed(StructureZone::CenterTorso);
        case 2: // Left Torso
            return !health.is_zone_destroyed(StructureZone::LeftTorso);
        case 3: // Right Torso
            return !health.is_zone_destroyed(StructureZone::RightTorso);
        case 4: // Left Arm (cascaded if LT destroyed)
            return !health.is_zone_destroyed(StructureZone::LeftArm) &&
                   !health.is_zone_destroyed(StructureZone::LeftTorso);
        case 5: // Right Arm (cascaded if RT destroyed)
            return !health.is_zone_destroyed(StructureZone::RightArm) &&
                   !health.is_zone_destroyed(StructureZone::RightTorso);
        case 6: // Left Leg
            return !health.is_zone_destroyed(StructureZone::LeftLeg);
        case 7: // Right Leg
            return !health.is_zone_destroyed(StructureZone::RightLeg);
        default:
            return true;
    }
}

float compute_leg_speed_multiplier(const MechHealthState& health) noexcept {
    const bool ll_dead = health.is_zone_destroyed(StructureZone::LeftLeg);
    const bool rl_dead = health.is_zone_destroyed(StructureZone::RightLeg);
    if (ll_dead || rl_dead) return 0.0f;
    return 1.0f;
}

// ============================================================================
// 4. Targeting System (FUN_1001d380, FUN_1001cfd0, FUN_1001de30, FUN_1001db40)
// ============================================================================

void TargetingSystem::clear_target() noexcept {
    target_ = TargetLockState{};
}

void TargetingSystem::cycle_target(
    int direction,
    const math::Vec3& player_pos,
    float player_heading_deg,
    std::span<const NpcMechUnit> units,
    std::span<const SceneObjectTaskState> objects,
    std::span<const Navpoint> navpoints,
    const TerrainCollider* terrain) {
    if (direction == 0) return;

    // Collect valid candidate mechs
    std::vector<std::int32_t> valid_mechs;
    for (std::size_t i = 0; i < units.size(); ++i) {
        if (units[i].is_alive()) {
            valid_mechs.push_back(static_cast<std::int32_t>(i));
        }
    }

    if (valid_mechs.empty() && objects.empty() && navpoints.empty()) {
        clear_target();
        return;
    }

    // Default to first living mech if no current target
    if (target_.category == TargetCategory::None) {
        if (!valid_mechs.empty()) {
            target_.category = TargetCategory::Mech;
            target_.target_id = valid_mechs[direction > 0 ? 0 : (valid_mechs.size() - 1)];
        } else if (!navpoints.empty()) {
            target_.category = TargetCategory::Navpoint;
            target_.target_id = 0;
        } else if (!objects.empty()) {
            target_.category = TargetCategory::Object;
            target_.target_id = 0;
        }
    } else if (target_.category == TargetCategory::Mech) {
        // Find current position in valid_mechs
        auto it = std::find(valid_mechs.begin(), valid_mechs.end(), target_.target_id);
        if (it != valid_mechs.end()) {
            auto idx = std::distance(valid_mechs.begin(), it);
            idx += direction;
            if (idx >= 0 && idx < static_cast<long>(valid_mechs.size())) {
                target_.target_id = valid_mechs[static_cast<std::size_t>(idx)];
            } else if (direction > 0) {
                // Wrap to Objects or Navpoints
                if (!objects.empty()) {
                    target_.category = TargetCategory::Object;
                    target_.target_id = 0;
                } else if (!navpoints.empty()) {
                    target_.category = TargetCategory::Navpoint;
                    target_.target_id = 0;
                } else {
                    target_.target_id = valid_mechs[0];
                }
            } else {
                // Wrap backward to Navpoints or Objects
                if (!navpoints.empty()) {
                    target_.category = TargetCategory::Navpoint;
                    target_.target_id = static_cast<std::int32_t>(navpoints.size() - 1);
                } else if (!objects.empty()) {
                    target_.category = TargetCategory::Object;
                    target_.target_id = static_cast<std::int32_t>(objects.size() - 1);
                } else {
                    target_.target_id = valid_mechs.back();
                }
            }
        } else if (!valid_mechs.empty()) {
            target_.target_id = valid_mechs[0];
        } else {
            clear_target();
            return;
        }
    } else if (target_.category == TargetCategory::Object) {
        auto idx = target_.target_id + direction;
        if (idx >= 0 && idx < static_cast<std::int32_t>(objects.size())) {
            target_.target_id = idx;
        } else if (direction > 0) {
            if (!navpoints.empty()) {
                target_.category = TargetCategory::Navpoint;
                target_.target_id = 0;
            } else if (!valid_mechs.empty()) {
                target_.category = TargetCategory::Mech;
                target_.target_id = valid_mechs[0];
            } else {
                target_.target_id = 0;
            }
        } else {
            if (!valid_mechs.empty()) {
                target_.category = TargetCategory::Mech;
                target_.target_id = valid_mechs.back();
            } else if (!navpoints.empty()) {
                target_.category = TargetCategory::Navpoint;
                target_.target_id = static_cast<std::int32_t>(navpoints.size() - 1);
            } else {
                target_.target_id = static_cast<std::int32_t>(objects.size() - 1);
            }
        }
    } else if (target_.category == TargetCategory::Navpoint) {
        auto idx = target_.target_id + direction;
        if (idx >= 0 && idx < static_cast<std::int32_t>(navpoints.size())) {
            target_.target_id = idx;
        } else if (direction > 0) {
            if (!valid_mechs.empty()) {
                target_.category = TargetCategory::Mech;
                target_.target_id = valid_mechs[0];
            } else if (!objects.empty()) {
                target_.category = TargetCategory::Object;
                target_.target_id = 0;
            } else {
                target_.target_id = 0;
            }
        } else {
            if (!objects.empty()) {
                target_.category = TargetCategory::Object;
                target_.target_id = static_cast<std::int32_t>(objects.size() - 1);
            } else if (!valid_mechs.empty()) {
                target_.category = TargetCategory::Mech;
                target_.target_id = valid_mechs.back();
            } else {
                target_.target_id = static_cast<std::int32_t>(navpoints.size() - 1);
            }
        }
    }


    // Immediately refresh target metrics
    const math::Vec3 aim_dir{
        std::sin(player_heading_deg * kDegToRad),
        0.0f,
        std::cos(player_heading_deg * kDegToRad)
    };
    update(0.0f, player_pos, player_heading_deg, aim_dir, units, objects, navpoints, terrain);
}

void TargetingSystem::target_nearest_enemy(
    const math::Vec3& player_pos,
    float player_heading_deg,
    std::span<const NpcMechUnit> units,
    const TerrainCollider* terrain) {
    float best_dist = kMaxRadarRange;
    std::int32_t best_id = -1;

    for (std::size_t i = 0; i < units.size(); ++i) {
        const auto& u = units[i];
        if (!u.is_alive()) continue;
        if (u.spawn_record.group_id == 0) continue; // Skip friendly starmates

        const float dx = u.position.x - player_pos.x;
        const float dy = u.position.y - player_pos.y;
        const float dz = u.position.z - player_pos.z;
        const float d = std::sqrt(dx * dx + dy * dy + dz * dz);

        if (d < best_dist) {
            best_dist = d;
            best_id = static_cast<std::int32_t>(i);
        }
    }

    if (best_id >= 0) {
        target_.category = TargetCategory::Mech;
        target_.target_id = best_id;

        const math::Vec3 aim_dir{
            std::sin(player_heading_deg * kDegToRad),
            0.0f,
            std::cos(player_heading_deg * kDegToRad)
        };
        update(0.0f, player_pos, player_heading_deg, aim_dir, units, {}, {}, terrain);
    }
}

void TargetingSystem::target_friendly(
    const math::Vec3& player_pos,
    float player_heading_deg,
    std::span<const NpcMechUnit> units,
    const TerrainCollider* terrain) {
    // Select friendly living unit (group_id == 0 or starmate)
    for (std::size_t i = 0; i < units.size(); ++i) {
        const auto& u = units[i];
        if (!u.is_alive()) continue;
        if (u.spawn_record.group_id == 0) {
            target_.category = TargetCategory::Mech;
            target_.target_id = static_cast<std::int32_t>(i);

            const math::Vec3 aim_dir{
                std::sin(player_heading_deg * kDegToRad),
                0.0f,
                std::cos(player_heading_deg * kDegToRad)
            };
            update(0.0f, player_pos, player_heading_deg, aim_dir, units, {}, {}, terrain);
            return;
        }
    }
}

void TargetingSystem::target_at_reticle(
    const math::Vec3& player_pos,
    const math::Vec3& aim_dir,
    std::span<const NpcMechUnit> units,
    std::span<const SceneObjectTaskState> objects,
    const TerrainCollider* terrain) {
    float best_score = 1.0e6f;
    std::int32_t best_mech_id = -1;

    for (std::size_t i = 0; i < units.size(); ++i) {
        const auto& u = units[i];
        if (!u.is_alive()) continue;

        const math::Vec3 diff{
            u.position.x - player_pos.x,
            u.position.y - player_pos.y,
            u.position.z - player_pos.z
        };
        const float dist = std::sqrt(dot(diff, diff));
        if (dist > kMaxRadarRange || dist < 1.0f) continue;

        const math::Vec3 dir{diff.x / dist, diff.y / dist, diff.z / dist};
        const float cos_angle = std::clamp(dot(aim_dir, dir), -1.0f, 1.0f);
        const float angle_deg = std::acos(cos_angle) * kRadToDeg;

        if (angle_deg <= kReticleLockAngleDeg) {
            const math::Vec3 from_pos{player_pos.x, player_pos.y, player_pos.z};
            const math::Vec3 to_pos{u.position.x, u.position.y, u.position.z};
            if (!terrain || check_line_of_sight(from_pos, to_pos, *terrain)) {
                const float score = angle_deg * 2.0f + (dist / kMaxRadarRange) * 10.0f;
                if (score < best_score) {
                    best_score = score;
                    best_mech_id = static_cast<std::int32_t>(i);
                }
            }
        }
    }

    if (best_mech_id >= 0) {
        target_.category = TargetCategory::Mech;
        target_.target_id = best_mech_id;
        update(0.0f, player_pos, 0.0f, aim_dir, units, objects, {}, terrain);
    }
}

void TargetingSystem::update(
    float dt,
    const math::Vec3& player_pos,
    float player_heading_deg,
    const math::Vec3& aim_dir,
    std::span<const NpcMechUnit> units,
    std::span<const SceneObjectTaskState> objects,
    std::span<const Navpoint> navpoints,
    const TerrainCollider* terrain) {
    if (target_.category == TargetCategory::None) {
        clear_target();
        return;
    }

    math::Vec3 t_pos{};
    bool valid = false;

    if (target_.category == TargetCategory::Mech) {
        if (target_.target_id >= 0 && static_cast<std::size_t>(target_.target_id) < units.size()) {
            const auto& u = units[static_cast<std::size_t>(target_.target_id)];
            if (u.is_alive()) {
                t_pos = u.position;
                valid = true;
            }
        }
    } else if (target_.category == TargetCategory::Object) {
        if (target_.target_id >= 0 && static_cast<std::size_t>(target_.target_id) < objects.size()) {
            t_pos = objects[static_cast<std::size_t>(target_.target_id)].position;
            valid = true;
        }
    } else if (target_.category == TargetCategory::Navpoint) {
        if (target_.target_id >= 0 && static_cast<std::size_t>(target_.target_id) < navpoints.size()) {
            const auto& nav = navpoints[static_cast<std::size_t>(target_.target_id)];
            t_pos = {static_cast<float>(nav.x), static_cast<float>(nav.y), static_cast<float>(nav.z)};
            valid = true;
        }
    }

    if (!valid) {
        clear_target();
        return;
    }

    target_.target_position = t_pos;
    const math::Vec3 diff{t_pos.x - player_pos.x, t_pos.y - player_pos.y, t_pos.z - player_pos.z};
    target_.distance = std::sqrt(dot(diff, diff));
    target_.in_radar_range = (target_.distance <= kMaxRadarRange);

    // FUN_1001dc40 uses the native quantized heading table for both angles.
    const float horiz_dist = std::sqrt(diff.x * diff.x + diff.z * diff.z);
    target_.bearing_deg = native_heading_degrees(diff.x, diff.z);
    target_.elevation_deg = native_heading_degrees(diff.y, horiz_dist);
    target_.relative_azimuth_deg = normalize_angle_deg(target_.bearing_deg - player_heading_deg);
    target_.relative_elevation_deg = target_.elevation_deg;

    // Line of sight check
    if (terrain) {
        const math::Vec3 eye_pos{player_pos.x, player_pos.y, player_pos.z};
        const math::Vec3 target_center{t_pos.x, t_pos.y, t_pos.z};
        target_.has_los = check_line_of_sight(eye_pos, target_center, *terrain);
    } else {
        target_.has_los = true;
    }
    (void)dt;
    (void)aim_dir;
}

namespace {

// FUN_10041db0 wraps once into [-180, 180] after each subtraction.
float wrap_native_lock_angle(float angle) noexcept {
    if (angle > 180.0f) return angle - 360.0f;
    if (angle < -180.0f) return angle + 360.0f;
    return angle;
}

} // namespace

void advance_native_lock(NativeLockState& state, const NativeLockInput& input) noexcept {
    state.locked = false;
    if (!input.weapon_selected || !input.target_lockable || !input.weapon_guided) {
        state.in_cone = false;
        state.acquiring = false;
        return;
    }
    const double min_sq = static_cast<double>(input.min_range_world) * input.min_range_world;
    const double max_sq = static_cast<double>(input.max_range_world) * input.max_range_world;
    const double distance_sq = input.distance_squared;
    // Out of range uses 17 degrees for both errors, which always fails the box.
    float yaw_error = 17.0f;
    float pitch_error = 17.0f;
    if (min_sq < distance_sq && distance_sq <= max_sq) {
        const float torso = std::fmod(input.torso_azimuth_deg, 360.0f);
        const float heading = std::fmod(std::fmod(input.heading_deg, 360.0f) + 360.0f, 360.0f);
        yaw_error = wrap_native_lock_angle(input.target_bearing_deg - heading);
        yaw_error = wrap_native_lock_angle(yaw_error - torso);
        pitch_error = std::fmod(input.target_elevation_deg + input.torso_elevation_deg, 360.0f);
    }
    if (std::fabs(yaw_error) < kNativeLockBoxDeg && std::fabs(pitch_error) < kNativeLockBoxDeg) {
        state.in_cone = true;
        if (!state.acquiring) {
            state.acquiring = true;
            state.countdown_ticks = kNativeLockTicks;
        } else if (state.countdown_ticks <= 0) {
            state.countdown_ticks = 0;
            state.locked = true;
        } else {
            state.countdown_ticks -= input.elapsed_ticks;
        }
        return;
    }
    state.in_cone = false;
    if (state.acquiring) {
        state.countdown_ticks += input.elapsed_ticks;
        if (state.countdown_ticks >= kNativeLockTicks) state.acquiring = false;
    }
}

void TargetingSystem::advance_lock(const WeaponDef* selected_weapon, float heading_deg,
    float torso_azimuth_deg, float torso_elevation_deg, std::int32_t elapsed_ticks,
    const math::Vec3& player_pos) noexcept {
    NativeLockInput input;
    input.weapon_selected = selected_weapon != nullptr;
    input.target_lockable = target_.category == TargetCategory::Mech ||
        target_.category == TargetCategory::Object;
    if (selected_weapon) {
        input.weapon_guided = selected_weapon->is_guided;
        input.min_range_world = selected_weapon->min_range_world;
        input.max_range_world = selected_weapon->max_range_world;
    }
    const float dx = player_pos.x - target_.target_position.x;
    const float dy = player_pos.y - target_.target_position.y;
    const float dz = player_pos.z - target_.target_position.z;
    input.distance_squared = dy * dy + dz * dz + dx * dx;
    input.target_bearing_deg = target_.bearing_deg;
    input.heading_deg = heading_deg;
    input.torso_azimuth_deg = torso_azimuth_deg;
    input.target_elevation_deg = target_.elevation_deg;
    input.torso_elevation_deg = torso_elevation_deg;
    input.elapsed_ticks = elapsed_ticks;
    advance_native_lock(lock_, input);
    target_.locked = lock_.locked;
}

} // namespace mech2
