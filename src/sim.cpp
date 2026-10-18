#include "mech2/sim.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace mech2 {

namespace {

constexpr float kDegToRad = static_cast<float>(std::numbers::pi / 180.0);

} // namespace

Simulation::Simulation()
    : input_(InputMap{}), sound_(16) {}

void Simulation::init_mech(MechLoadout loadout, MechPhysics physics) {
    loadout_ = std::move(loadout);
    physics_ = physics;

    state_ = MechSimState{};
    state_.weapon_cooldowns.assign(loadout_.weapons.size(), 0.0f);
    player_health_.init_from_loadout(loadout_);
}

void Simulation::init_environment(PlanetEnvironment planet, ClimateEnvironment climate) {
    planet_ = planet;
    climate_ = climate;
}

void Simulation::bind_world_scene(Scene* scene) {
    bound_scene_ = scene;
    if (scene) {
        terrain_collider_.build_from_scene(*scene);
        building_collider_.build_from_scene(*scene);
        tasks_.bind_paths(scene->paths);
        for (const auto& obj : scene->objects) {
            tasks_.set_object_base_position(obj.id, obj.base_local.translation);
        }
    } else {
        terrain_collider_.clear();
        building_collider_.clear();
        tasks_.bind_paths({});
    }
}

void Simulation::fire_weapons(int group) {
    if (state_.shutdown) return;

    for (std::size_t i = 0; i < loadout_.weapons.size(); ++i) {
        auto& hp = loadout_.weapons[i];
        if (group != 0 && hp.weapon_group != group) continue;

        // Check cooldown
        if (state_.weapon_cooldowns[i] > 0.0f) continue;

        const auto* def = find_weapon_by_id(static_cast<std::size_t>(hp.weapon_id));
        if (!def) continue;

        // Check ammo if ballistic or missile
        if (def->type != WeaponType::Energy && hp.ammo_count <= 0) continue;

        if (def->type != WeaponType::Energy) {
            --hp.ammo_count;
        }

        // Apply heat
        state_.current_heat += def->heat;
        state_.weapon_cooldowns[i] = def->recycle_time;

        // Spawn projectile if non-hitscan
        const float total_yaw = (state_.heading_deg + state_.torso_twist_deg) * kDegToRad;
        const float total_pitch = state_.torso_pitch_deg * kDegToRad;

        const float speed = def->velocity > 0.0f ? def->velocity : 1000.0f; // Hitscan uses high velocity
        ActiveProjectile proj;
        proj.weapon_id = static_cast<std::size_t>(hp.weapon_id);
        proj.pos_x = state_.pos_x;
        proj.pos_y = state_.pos_y + 10.0f; // Cockpit/torso height
        proj.pos_z = state_.pos_z;

        proj.vel_x = std::sin(total_yaw) * std::cos(total_pitch) * speed;
        proj.vel_y = std::sin(total_pitch) * speed;
        proj.vel_z = std::cos(total_yaw) * std::cos(total_pitch) * speed;

        proj.damage = def->damage;
        proj.life_remaining = def->long_range > 0 ? (static_cast<float>(def->long_range) / speed) : 2.0f;
        proj.active = true;

        state_.projectiles.push_back(proj);

        const auto snd_id = static_cast<std::uint16_t>(hp.weapon_id + 1);
        if (sound_.get_sound(snd_id)) {
            sound_.play(snd_id, 0.85f, 0.5f, false);
        } else if (sound_.get_sound(1)) {
            sound_.play(1, 0.85f, 0.5f, false);
        }
    }
}

void Simulation::step(float delta_time, const AnalogControlState& controls) {
    if (delta_time <= 0.0f) return;

    // 1. Heat dissipation: double heat sinks dissipate ~0.2 heat/s per sink
    const float heat_sink_rate = std::max(10.0f, static_cast<float>(loadout_.heat_sinks) * 0.2f);
    state_.current_heat = std::max(0.0f, state_.current_heat - heat_sink_rate * delta_time);

    // Heat shutdown check (30 heat points = emergency reactor shutdown in BattleTech)
    if (state_.current_heat >= state_.max_heat) {
        state_.shutdown = true;
    } else if (state_.shutdown && state_.current_heat <= 10.0f) {
        state_.shutdown = false; // Auto-restart when cooled
    }

    // 2. Weapon cooldown timers
    for (auto& cd : state_.weapon_cooldowns) {
        if (cd > 0.0f) {
            cd = std::max(0.0f, cd - delta_time);
        }
    }

    // 3. Movement & steering (if not shut down)
    if (!state_.shutdown) {
        // Target speed from throttle (-1.0 to +1.0)
        float target_speed = 0.0f;
        if (controls.throttle > 0.0f) {
            target_speed = controls.throttle * static_cast<float>(physics_.max_forward_speed);
        } else if (controls.throttle < 0.0f) {
            target_speed = controls.throttle * static_cast<float>(physics_.max_reverse_speed);
        }

        // Smooth acceleration/braking
        const float accel_rate = 15.0f; // m/s^2
        if (state_.current_speed < target_speed) {
            state_.current_speed = std::min(target_speed, state_.current_speed + accel_rate * delta_time);
        } else if (state_.current_speed > target_speed) {
            state_.current_speed = std::max(target_speed, state_.current_speed - accel_rate * delta_time);
        }

        // Heading turn from rudder
        const float turn_speed = physics_.turn_rate > 0 ? static_cast<float>(physics_.turn_rate) : 30.0f;
        state_.heading_deg += controls.rudder * turn_speed * delta_time;
        while (state_.heading_deg >= 360.0f) state_.heading_deg -= 360.0f;
        while (state_.heading_deg < 0.0f) state_.heading_deg += 360.0f;

        // Torso twist within angular limits (typically 90 degrees for combat mechs)
        const float twist_limit = physics_.torso_twist_limit_deg > 0.0 ? static_cast<float>(physics_.torso_twist_limit_deg) : 90.0f;
        const float twist_rate = physics_.torso_twist_rate > 0 ? static_cast<float>(physics_.torso_twist_rate) : 45.0f;
        state_.torso_twist_deg = std::clamp(state_.torso_twist_deg + controls.torso_yaw * twist_rate * delta_time,
                                           -twist_limit, twist_limit);

        // Torso pitch (-30 to +30 degrees)
        state_.torso_pitch_deg = std::clamp(state_.torso_pitch_deg + controls.torso_pitch * 30.0f * delta_time,
                                           -30.0f, 30.0f);

        // Advance spatial position
        const float rad = state_.heading_deg * kDegToRad;
        const float vx = std::sin(rad) * state_.current_speed;
        const float vz = std::cos(rad) * state_.current_speed;
        state_.pos_x += vx * delta_time;
        state_.pos_z += vz * delta_time;

        // Solid building collision push-out & velocity bounce (FUN_1000c5db)
        if (!building_collider_.empty()) {
            const float mech_radius = physics_.collision_radius > 0
                ? static_cast<float>(physics_.collision_radius)
                : 545.0f; // Timber Wolf default mover radius in world units (FUN_1003de10, FUN_1000c5d0)
            const auto col = building_collider_.resolve_sphere_collision(
                {state_.pos_x, state_.pos_y, state_.pos_z}, mech_radius, {vx, 0.0f, vz});
            if (col.collided) {
                state_.pos_x = col.resolved_position.x;
                state_.pos_z = col.resolved_position.z;
                state_.current_speed *= 0.5f;
            }
        }

        // Firing inputs
        if (controls.fire_primary) {
            fire_weapons(0);
        }
        for (int g = 1; g <= 4; ++g) {
            if (controls.fire_group[g]) {
                fire_weapons(g);
            }
        }
    } else {
        // Decelerate to stop when shut down
        state_.current_speed = std::max(0.0f, state_.current_speed - 20.0f * delta_time);
    }

    // Clamp player mech to 3D terrain heightfield quadtree (FUN_1000d6f0)
    if (!terrain_collider_.empty()) {
        const auto sample = terrain_collider_.sample_height(state_.pos_x, state_.pos_z, state_.pos_y);
        if (sample.hit) {
            state_.pos_y = sample.ground_y;
            state_.ground_normal = sample.normal;
        }
    }

    // 4. Projectile integration with planetary gravity, terrain quadtree, and GT building collision
    const float gravity_accel = 9.8f * (planet_.gravity > 0.0f ? planet_.gravity : 1.0f);
    for (auto& proj : state_.projectiles) {
        if (!proj.active) continue;

        proj.life_remaining -= delta_time;
        if (proj.life_remaining <= 0.0f) {
            proj.active = false;
            continue;
        }

        const math::Vec3 prev_pos{proj.pos_x, proj.pos_y, proj.pos_z};

        // Apply planetary gravity drop to vertical velocity
        proj.vel_y -= gravity_accel * delta_time;

        // Numerical integration: x = x0 + v*dt + 0.5*a*dt^2
        proj.pos_x += proj.vel_x * delta_time;
        proj.pos_y += proj.vel_y * delta_time;
        proj.pos_z += proj.vel_z * delta_time;

        const math::Vec3 next_pos{proj.pos_x, proj.pos_y, proj.pos_z};

        // Check building / GT destructible structure hit (FUN_100252e0)
        if (!building_collider_.empty()) {
            std::int32_t hit_obj_id = -1;
            if (building_collider_.apply_projectile_hit(prev_pos, next_pos, proj.damage, bound_scene_, &hit_obj_id)) {
                proj.active = false;
                if (hit_obj_id != -1) {
                    for (const auto& obs : building_collider_.obstacles()) {
                        if (obs.object_id == hit_obj_id && obs.destroyed) {
                            mission_.complete_objective(hit_obj_id);
                            break;
                        }
                    }
                }
                continue;
            }
        }

        // Ground hit check against TerrainCollider heightfield (or y <= 0 fallback)
        float ground_y = 0.0f;
        if (!terrain_collider_.empty()) {
            const auto sample = terrain_collider_.sample_height(proj.pos_x, proj.pos_z, proj.pos_y);
            if (sample.hit) ground_y = sample.ground_y;
        }
        if (proj.pos_y <= ground_y) {
            proj.pos_y = ground_y;
            proj.active = false;
        }
    }

    // 5. Resolve player projectiles against NPC units and check objective completion
    if (!ai_.units().empty()) {
        std::vector<bool> was_alive(ai_.units().size(), false);
        for (std::size_t i = 0; i < ai_.units().size(); ++i) {
            was_alive[i] = ai_.units()[i].is_alive();
        }
        ai_.resolve_projectiles(state_.projectiles);
        for (std::size_t i = 0; i < ai_.units().size(); ++i) {
            if (was_alive[i] && !ai_.units()[i].is_alive()) {
                mission_.complete_objective(ai_.units()[i].unit_id);
                if (ai_.units()[i].spawn_record.group_id != 0) {
                    mission_.complete_objective(ai_.units()[i].spawn_record.group_id);
                }
            }
        }
    }

    // Clean up expired projectiles
    std::erase_if(state_.projectiles, [](const ActiveProjectile& p) { return !p.active; });

    // 6. Step AI units and scene tasks
    const math::Vec3 player_pos{state_.pos_x, state_.pos_y, state_.pos_z};
    ai_.step(delta_time, player_pos);
    if (!terrain_collider_.empty()) {
        for (auto& npc : ai_.units()) {
            if (!npc.is_alive()) continue;
            const auto sample = terrain_collider_.sample_height(npc.position.x, npc.position.z, npc.position.y);
            if (sample.hit) npc.position.y = sample.ground_y;
        }
    }
    tasks_.step(delta_time, player_pos);
    if (bound_scene_) {
        bool scene_dirty = false;
        for (const auto& task : tasks_.tasks()) {
            const auto* st = tasks_.find_object_state(task.object_id);
            if (!st) continue;
            for (auto& obj : bound_scene_->objects) {
                if (obj.id != task.object_id) continue;
                switch (task.type) {
                    case SceneTaskType::EulerRotation:
                        obj.local.rotation = math::make_transform(st->euler_angles_deg).rotation;
                        scene_dirty = true;
                        break;
                    case SceneTaskType::RepresentationCycling:
                        obj.selector = st->active_representation;
                        break;
                    case SceneTaskType::CircularOrbitSweep:
                        obj.local.translation = st->position;
                        if (task.orbit_flag1 != 0) {
                            obj.local.rotation = math::make_transform(st->euler_angles_deg).rotation;
                        }
                        scene_dirty = true;
                        break;
                    case SceneTaskType::SplinePathFollower:
                        obj.local = math::make_transform(st->euler_angles_deg, st->position);
                        scene_dirty = true;
                        break;
                    case SceneTaskType::KeyframeAnimation:
                    case SceneTaskType::PositionalSound:
                        break;
                }
                break;
            }
        }
        if (scene_dirty) {
            recompute_scene_world_transforms(*bound_scene_);
        }
    }

    // 7. Update mission timer
    mission_.update(delta_time);
}

HudOverlayState Simulation::build_hud_state(
    const VfxFont* font,
    const CockpitConfig* cockpit,
    const HudDiagramConfig* diagram) const {
    HudOverlayState hud;
    hud.speed_kph = state_.current_speed * 3.6f;
    const float max_fwd = physics_.max_forward_speed > 0 ? static_cast<float>(physics_.max_forward_speed) : 24.0f;
    hud.throttle_pct = std::clamp((state_.current_speed / max_fwd) * 100.0f, -100.0f, 100.0f);
    hud.heat = state_.current_heat;
    hud.max_heat = state_.max_heat;
    hud.jump_jet_fuel_pct = loadout_.jump_jets > 0 ? 100.0f : 0.0f;
    hud.heading_deg = state_.heading_deg;
    hud.torso_twist_deg = state_.torso_twist_deg;
    hud.torso_pitch_deg = state_.torso_pitch_deg;

    // Populate 15 paperdoll zones from MechHealthState (11 armor + 4 core internal zones)
    for (std::size_t i = 0; i < 11; ++i) {
        const float max_armor = std::max(1.0f, static_cast<float>(loadout_.armor[i]));
        hud.zone_health[i] = std::clamp(player_health_.armor(static_cast<ArmorZone>(i)) / max_armor, 0.0f, 1.0f);
    }
    for (std::size_t i = 0; i < 4; ++i) {
        const float max_is = std::max(1.0f, static_cast<float>(loadout_.internal_structure[i]));
        hud.zone_health[11 + i] = std::clamp(player_health_.structure(static_cast<StructureZone>(i)) / max_is, 0.0f, 1.0f);
    }

    for (std::size_t i = 0; i < loadout_.weapons.size(); ++i) {
        const auto& hp = loadout_.weapons[i];
        const auto* def = find_weapon_by_id(static_cast<std::size_t>(hp.weapon_id));
        HudWeaponEntry wep;
        wep.name = def ? std::string(def->name) : ("WPN " + std::to_string(hp.weapon_id));
        wep.group = hp.weapon_group > 0 ? hp.weapon_group : 1;
        wep.ammo = (def && def->type == WeaponType::Energy) ? -1 : static_cast<int>(hp.ammo_count);
        wep.cooldown = i < state_.weapon_cooldowns.size() ? state_.weapon_cooldowns[i] : 0.0f;
        wep.ready = (wep.cooldown <= 0.0f) && (wep.ammo != 0);
        wep.selected = (i == 0);
        hud.weapons.push_back(std::move(wep));
    }

    if (mission_.is_success()) {
        hud.mission_status = "MISSION SUCCESSFUL";
    } else if (mission_.is_failed()) {
        hud.mission_status = "MISSION FAILED";
    } else {
        hud.mission_status = "OBJECTIVE: IN PROGRESS";
    }

    hud.font = font;
    hud.cockpit = cockpit;
    hud.diagram = diagram;
    return hud;
}

} // namespace mech2
