#include "mech2/combat.hpp"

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

math::Vec3 normalize(const math::Vec3& v) noexcept {
    const float len = std::sqrt(dot(v, v));
    if (len <= 1.0e-5f) return {0.0f, 0.0f, 1.0f};
    return {v.x / len, v.y / len, v.z / len};
}

math::Vec3 cross(const math::Vec3& a, const math::Vec3& b) noexcept {
    return {
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x
    };
}

} // namespace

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
    if (proj.life_remaining <= 0.0f) {
        proj.active = false;
        return;
    }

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

    // Guided missile steering acceleration (FUN_10043090)
    if (proj.guided && target_pos.has_value()) {
        const math::Vec3 diff{
            target_pos->x - proj.position.x,
            target_pos->y - proj.position.y,
            target_pos->z - proj.position.z
        };
        const float dist = std::sqrt(dot(diff, diff));
        if (dist <= 100.0f) {
            proj.terminal_homing = true;
        }
        if (dist > 1.0e-2f) {
            const math::Vec3 d_target{diff.x / dist, diff.y / dist, diff.z / dist};
            const float speed = std::sqrt(dot(proj.velocity, proj.velocity));
            if (speed > 1.0e-2f) {
                const math::Vec3 v_norm{
                    proj.velocity.x / speed,
                    proj.velocity.y / speed,
                    proj.velocity.z / speed
                };
                // Steer vector: a_steer = (d_target - v_norm) * steer_power
                const float steer_power = proj.terminal_homing ? (speed * 4.0f) : (speed * 1.5f);
                proj.acceleration.x = (d_target.x - v_norm.x) * steer_power;
                proj.acceleration.y = (d_target.y - v_norm.y) * steer_power;
                proj.acceleration.z = (d_target.z - v_norm.z) * steer_power;
            }
        }
    } else if (proj.ballistic_gravity) {
        // Ballistic drop under planetary gravity
        const float g = 9.8f * (planet_gravity > 0.0f ? planet_gravity : 1.0f);
        proj.acceleration = {0.0f, -g, 0.0f};
    } else {
        proj.acceleration = {0.0f, 0.0f, 0.0f};
    }

    // Numerical integration: x = x0 + v*dt + 0.5*a*dt^2; v = v0 + a*dt (FUN_100427b0)
    proj.position.x += proj.velocity.x * dt + 0.5f * proj.acceleration.x * dt * dt;
    proj.position.y += proj.velocity.y * dt + 0.5f * proj.acceleration.y * dt * dt;
    proj.position.z += proj.velocity.z * dt + 0.5f * proj.acceleration.z * dt * dt;

    proj.velocity.x += proj.acceleration.x * dt;
    proj.velocity.y += proj.acceleration.y * dt;
    proj.velocity.z += proj.acceleration.z * dt;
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
        std::sin(pitch_rad),
        std::cos(yaw_rad) * std::cos(pitch_rad)
    };

    math::Vec3 up{0.0f, 1.0f, 0.0f};
    if (std::abs(forward.y) > 0.95f) {
        up = {1.0f, 0.0f, 0.0f};
    }
    const math::Vec3 right = normalize(cross(up, forward));
    const math::Vec3 real_up = cross(forward, right);

    const float base_speed = def.velocity > 0.0f ? def.velocity : 1000.0f;
    const float lifetime = def.long_range > 0 ? (static_cast<float>(def.long_range) / base_speed) : 2.5f;

    // Split damage across cluster pellets for shotgun-type autocannons (LB-X),
    // or keep full damage per missile/shot for standard volleys.
    float damage_per_shot = def.damage;
    if (count > 1 && def.type == WeaponType::Ballistic) {
        damage_per_shot = def.damage / static_cast<float>(count);
    }

    const bool is_missile = (def.visual_type == 3 || def.visual_type == 4);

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

        // Cluster spread for missiles (FUN_10042310: random in [-100, +100] units = [-1.0, +1.0]m)
        if (is_missile && count > 1) {
            const int rand_x = static_cast<int>(random.next(201)) - 100;
            const int rand_y = static_cast<int>(random.next(201)) - 100;
            const float off_x = static_cast<float>(rand_x) * 0.01f;
            const float off_y = static_cast<float>(rand_y) * 0.01f;

            spawn.x += right.x * off_x + real_up.x * off_y;
            spawn.y += right.y * off_x + real_up.y * off_y;
            spawn.z += right.z * off_x + real_up.z * off_y;
        }

        proj.position = spawn;
        proj.velocity = {
            forward.x * base_speed,
            forward.y * base_speed,
            forward.z * base_speed
        };

        // Guidance configuration
        if (def.is_guided && target.category != TargetCategory::None) {
            // Streak SRMs require full lock; standard LRMs track if locked or targeted
            if (!def.requires_lock || target.locked) {
                proj.guided = true;
            }
        }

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
    if (ll_dead && rl_dead) return 0.0f; // Both legs gone -> immobilized
    if (ll_dead || rl_dead) return 0.5f; // One leg destroyed -> half speed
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

    target_.locked = false;
    target_.lock_duration = 0.0f;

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
        target_.locked = false;
        target_.lock_duration = 0.0f;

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
            target_.locked = false;
            target_.lock_duration = 0.0f;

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
            (u.position.y + 6.0f) - (player_pos.y + 8.0f),
            u.position.z - player_pos.z
        };
        const float dist = std::sqrt(dot(diff, diff));
        if (dist > kMaxRadarRange || dist < 1.0f) continue;

        const math::Vec3 dir{diff.x / dist, diff.y / dist, diff.z / dist};
        const float cos_angle = std::clamp(dot(aim_dir, dir), -1.0f, 1.0f);
        const float angle_deg = std::acos(cos_angle) * kRadToDeg;

        if (angle_deg <= kReticleLockAngleDeg) {
            const math::Vec3 from_pos{player_pos.x, player_pos.y + 8.0f, player_pos.z};
            const math::Vec3 to_pos{u.position.x, u.position.y + 6.0f, u.position.z};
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
        target_.locked = false;
        target_.lock_duration = 0.0f;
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

    // Azimuth relative to player heading
    const float abs_bearing = std::atan2(diff.x, diff.z) * kRadToDeg;
    target_.relative_azimuth_deg = normalize_angle_deg(abs_bearing - player_heading_deg);

    // Elevation angle
    const float horiz_dist = std::sqrt(diff.x * diff.x + diff.z * diff.z);
    target_.relative_elevation_deg = (horiz_dist > 1.0e-3f) ? (std::atan2(diff.y, horiz_dist) * kRadToDeg) : 0.0f;

    // Line of sight check
    if (terrain) {
        const math::Vec3 eye_pos{player_pos.x, player_pos.y + 8.0f, player_pos.z};
        const math::Vec3 target_center{t_pos.x, t_pos.y + 6.0f, t_pos.z};
        target_.has_los = check_line_of_sight(eye_pos, target_center, *terrain);
    } else {
        target_.has_los = true;
    }

    // Reticle lock cone check
    if (target_.distance > 1.0f) {
        const math::Vec3 to_target{diff.x / target_.distance, diff.y / target_.distance, diff.z / target_.distance};
        const float cos_angle = std::clamp(dot(aim_dir, to_target), -1.0f, 1.0f);
        const float angle_deg = std::acos(cos_angle) * kRadToDeg;
        target_.in_reticle_cone = (angle_deg <= kReticleLockAngleDeg);
    } else {
        target_.in_reticle_cone = true;
    }

    // Lock duration progression (for guided missiles)
    // Matches authentic MW2 behavior: 360-degree radar/magnetic sensors track contacts
    // within 1,750m, allowing missile lock within the reticle cone even when occluded by terrain
    // (enabling indirect LRM fire). has_los tracks visual line of sight for AI and HUD.
    if (target_.in_radar_range && target_.in_reticle_cone) {
        target_.lock_duration += dt;
        if (target_.lock_duration >= kLockAcquireTime) {
            target_.locked = true;
        }
    } else {
        target_.lock_duration = std::max(0.0f, target_.lock_duration - dt * 2.0f);
        target_.locked = false;
    }
}

} // namespace mech2
