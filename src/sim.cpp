#include "mech2/sim.hpp"
#include "mech2/movement.hpp"
#include "mech2/vertical.hpp"
#include "mech2/airborne.hpp"
#include "mech2/chassis.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <limits>
#include <stdexcept>

namespace mech2 {

namespace {

constexpr float kDegToRad = static_cast<float>(std::numbers::pi / 180.0);

inline float dot(const math::Vec3& a, const math::Vec3& b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

// Hardpoint local offsets by zone (Head=0, CT=1, LT=2, RT=3, LA=4, RA=5, LL=6, RL=7)
// Derived from 3DI hardpoint mount geometry and FUN_10042130
math::Vec3 compute_hardpoint_muzzle_pos(
    const math::Vec3& mech_pos,
    float total_yaw_deg,
    std::uint8_t location) noexcept {
    math::Vec3 local{0.0f, 10.0f, 0.0f};
    switch (location) {
        case 0: local = {0.0f, 10.0f, 0.0f}; break; // Head / Cockpit
        case 1: local = {0.0f, 7.5f, 0.5f}; break;  // Center Torso
        case 2: local = {-1.5f, 8.5f, 0.5f}; break; // Left Torso
        case 3: local = {1.5f, 8.5f, 0.5f}; break;  // Right Torso
        case 4: local = {-2.8f, 6.5f, 1.0f}; break; // Left Arm
        case 5: local = {2.8f, 6.5f, 1.0f}; break;  // Right Arm
        case 6: local = {-1.0f, 3.5f, 0.0f}; break; // Left Leg
        case 7: local = {1.0f, 3.5f, 0.0f}; break;  // Right Leg
        default: local = {0.0f, 10.0f, 0.0f}; break;
    }
    const float yaw_rad = total_yaw_deg * kDegToRad;
    const float cos_y = std::cos(yaw_rad);
    const float sin_y = std::sin(yaw_rad);
    return {
        mech_pos.x + local.x * cos_y + local.z * sin_y,
        mech_pos.y + local.y,
        mech_pos.z - local.x * sin_y + local.z * cos_y
    };
}

} // namespace

Simulation::Simulation()
    : input_(InputMap{}), sound_(16) {}

void Simulation::init_mech(MechLoadout loadout, MechPhysics physics) {
    loadout_ = std::move(loadout);
    physics_ = physics;

    state_ = MechSimState{};
    state_.pos_y = static_cast<float>(physics_.ground_clearance);
    tick_remainder_ = 0.0;
    simulation_ticks_ = 0;
    thermal_power_ = {};
    random_ = NativeRandomSequence{};
    leg_center_ = {};
    gait_ = {};
    masc_ = {};
    speed_response_seconds_=kSpeedResponseSeconds;
    masc_toggle_requested_=false;
    cooling_damage_delta_=0;
    damage_events_.clear();
    override_requested_ = false;
    manual_collision_peers_=false;
    collision_self_id_ = 0;
    collision_peers_.clear();
    yaw_rate_deg_ = 0.0f;
    throttle_ = 0.0f;
    throttle_target_ = 0.0f;
    speed_target_ = 0.0f;
    yaw_target_ = 0.0f;
    state_.jump = initialize_native_jump(loadout_.jump_jets, static_cast<float>(loadout_.walk_mp));
    torso_yaw_target_ = 0.0f;
    torso_pitch_target_ = 0.0f;
    state_.weapon_cooldowns.assign(loadout_.weapons.size(), 0.0f);
    player_health_.init_from_loadout(loadout_);
    native_damage_=initialize_native_damage(loadout_);
    player_health_.write_native_health(native_damage_);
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
        native_static_obstacles_ = build_native_static_obstacles(*scene);
        tasks_.bind_paths(scene->paths);
        for (const auto& obj : scene->objects) {
            tasks_.set_object_base_position(obj.id, obj.base_local.translation);
        }
    } else {
        terrain_collider_.clear();
        building_collider_.clear();
        native_static_obstacles_.clear();
        tasks_.bind_paths({});
    }
}

void Simulation::bind_player_model(const Project& project,const Entry& model) {
    const auto scene=load_scene(project,model);
    const auto animation=load_scene_animation(project,scene);
    if(!animation) return;
    for(const auto& binding:scene.anim_bindings) {
        if(binding.flags<=127) continue;
        if(binding.track_index<0) throw std::runtime_error("negative master animation track");
        gait_.bind(*animation,static_cast<std::size_t>(binding.track_index),binding.rate);
        return;
    }
}

void Simulation::bind_world_scene(Scene* scene,const Project& project) {
    bind_world_scene(scene);
    ai_.units().clear();
    if(!scene) return;
    bool placed_player=false;
    ai_.set_navpoints(scene->navpoints);
    const auto reference=[&](const char* category,std::int16_t id,const std::string& name) -> const Entry& {
        const Entry* selected=nullptr;
        auto upper=[](std::string text) {for(auto& c:text) if(c>='a'&&c<='z') c=static_cast<char>(c-'a'+'A');return text;};
        for(const auto& entry:project.entries()) {
            if(entry.category!=category) continue;
            const bool matches=id>=0 ? entry.id==static_cast<std::uint16_t>(id) : upper(entry.name)==upper(name);
            if(!matches) continue;
            if(selected) throw std::runtime_error("ambiguous GPS asset reference");
            selected=&entry;
        }
        if(!selected) throw std::runtime_error("missing GPS "+std::string(category)+" resource: "+name);
        return *selected;
    };
    for(const auto& gps:scene->gps_units) {
        if(gps.is_ai==0) {
            if(!placed_player) {
                state_.pos_x=gps.spawn_position.x;
                state_.pos_z=gps.spawn_position.z;
                state_.pos_y=gps.spawn_position.y+static_cast<float>(physics_.ground_clearance);
                state_.heading_deg=gps.spawn_yaw_deg;
                placed_player=true;
            }
            continue;
        }
        const auto& mek=reference("MEK",gps.mek_id,gps.mek_name);
        const auto& model=reference("BWD",gps.bwd_id,gps.bwd_name);
        const auto binding=load_chassis_physics(project,model);
        auto loadout=decode_mek(project.data(mek));
        InitRecord record;
        record.x=gps.spawn_position.x;
        record.y=gps.spawn_position.y+static_cast<float>(binding.physics.ground_clearance);
        record.z=gps.spawn_position.z;
        record.config_str=mek.filename;
        const auto index=ai_.spawn_unit(record,loadout);
        auto& unit=ai_.units()[index];
        unit.physics=binding.physics;
        unit.physics_bound=true;
        unit.scene_root_id=gps.root_object_id;
        unit.heading_deg=gps.spawn_yaw_deg;
        unit.max_speed=native_maximum_ground_speed(loadout.walk_mp,planet_.gravity)*kMovementTicksPerSecond;
        unit.damage=initialize_native_damage(loadout);
        unit.health.write_native_health(unit.damage);
    }
}

std::vector<NativeMoverCollisionPeer> Simulation::npc_collision_peers() const {
    if(manual_collision_peers_) return collision_peers_;
    std::vector<NativeMoverCollisionPeer> peers;
    for(std::size_t i=0;i<ai_.units().size();++i) {
        const auto& unit=ai_.units()[i];
        if(!unit.physics_bound) continue;
        NativeMoverCollisionPeer peer;
        peer.object_id=static_cast<std::int32_t>(unit.unit_id);
        peer.registry_index=static_cast<std::int32_t>(i+1);
        peer.previous_contact_id=unit.previous_contact_id;
        peer.power_state=unit.damage.power_state;
        peer.radius=static_cast<float>(unit.physics.collision_radius);
        peer.position=unit.position;
        peer.proposed_velocity=unit.native_proposed_velocity;
        peer.present=unit.is_alive() || peer.power_state==4;
        peers.push_back(peer);
    }
    return peers;
}

void Simulation::sync_native_damage_input() {
    player_health_.write_native_health(native_damage_);
    native_damage_.movement_multiplier=state_.movement_damage_multiplier;
    native_damage_.jump=state_.jump;
    native_damage_.power_state=static_cast<int>(native_power_phase(thermal_power_));
    native_damage_.transition_tick=thermal_power_.transition_tick;
    native_damage_.cooling_per_tick=std::max(0.0f,heat_sink_cooling_per_tick(loadout_.heat_sinks,
        planet_.ambient_temperature,thermal_difficulty_)+cooling_damage_delta_);
    for(std::size_t i=0;i<loadout_.weapons.size();++i)
        if(native_damage_.weapons[i].ammo_rounds>=0 &&
           native_weapon_ammo_triggers(native_damage_,i)!=loadout_.weapons[i].ammo_count)
            native_set_weapon_ammo_triggers(native_damage_,i,loadout_.weapons[i].ammo_count);
}

void Simulation::apply_native_damage_result(const NativeDamageResult& result) {
    damage_events_.insert(damage_events_.end(),result.events.begin(),result.events.end());
    player_health_.read_native_health(native_damage_);
    state_.movement_damage_multiplier=native_damage_.movement_multiplier;
    state_.jump=native_damage_.jump;
    cooling_damage_delta_=native_damage_.cooling_per_tick-heat_sink_cooling_per_tick(loadout_.heat_sinks,
        planet_.ambient_temperature,thermal_difficulty_);
    if(native_damage_.power_state>=4) {
        thermal_power_.terminal_state=native_damage_.power_state;
        thermal_power_.transition_tick=native_damage_.transition_tick;
        state_.power_phase=native_power_phase(thermal_power_);
        if(result.destroyed) {
            throttle_target_=speed_target_=yaw_target_=0;
            masc_.enabled=false;
        }
    }
    for(std::size_t i=0;i<loadout_.weapons.size();++i)
        if(native_damage_.weapons[i].ammo_rounds>=0)
            loadout_.weapons[i].ammo_count=native_weapon_ammo_triggers(native_damage_,i);
}

void Simulation::apply_component_critical(std::uint16_t zone,std::size_t slot) {
    sync_native_damage_input();
    apply_native_damage_result(native_component_critical(native_damage_,zone,slot,random_,damage_context_));
}

void Simulation::apply_player_damage(ArmorZone zone,float amount,std::int32_t attacker) {
    constexpr std::array<std::uint16_t,11> native_zone{1,3,3,2,2,4,4,5,6,7,8};
    const auto index=static_cast<std::size_t>(zone);
    if(index>=native_zone.size()) throw std::invalid_argument("unknown damage armor zone");
    sync_native_damage_input();
    auto context=damage_context_;
    context.attacker_id=attacker;
    const bool rear=zone==ArmorZone::CenterTorsoRear || zone==ArmorZone::LeftTorsoRear || zone==ArmorZone::RightTorsoRear;
    apply_native_damage_result(native_apply_damage(native_damage_,native_zone[index],amount,random_,context,rear));
}

void Simulation::fire_weapons(int group) {
    if (state_.shutdown || !native_power_is_active(thermal_power_)) return;

    const float total_yaw_deg = state_.heading_deg + state_.torso_twist_deg;
    const float total_pitch_deg = state_.torso_pitch_deg;

    for (std::size_t i = 0; i < loadout_.weapons.size(); ++i) {
        auto& hp = loadout_.weapons[i];
        if (group != 0 && hp.weapon_group != group) continue;

        // Check cooldown
        if (state_.weapon_cooldowns[i] > 0.0f) continue;

        // Check if mounted limb is functional
        if (!is_weapon_hardpoint_functional(hp, player_health_)) continue;

        const auto* def = find_weapon_by_id(static_cast<std::size_t>(hp.weapon_id));
        if (!def) continue;

        // Streak SRM requires confirmed target lock before firing
        if (def->requires_lock && !targeting_system_.has_lock()) continue;

        // Check ammo if ballistic or missile
        if (def->type != WeaponType::Energy && hp.ammo_count <= 0) continue;

        if (def->type != WeaponType::Energy) {
            --hp.ammo_count;
        }

        // Apply heat
        state_.current_heat += def->heat;
        state_.weapon_cooldowns[i] = def->recycle_time;

        const math::Vec3 muzzle_pos = compute_hardpoint_muzzle_pos(
            {state_.pos_x, state_.pos_y, state_.pos_z},
            total_yaw_deg,
            hp.location
        );
        auto salvo = spawn_weapon_salvo(
            *def,
            hp,
            -1,
            muzzle_pos,
            total_yaw_deg,
            total_pitch_deg,
            targeting_system_.current_target(),
            random_
        );

        for (auto& cp : salvo) {
            ActiveProjectile ap;
            ap.weapon_id = cp.weapon_id;
            ap.pos_x = cp.position.x;
            ap.pos_y = cp.position.y;
            ap.pos_z = cp.position.z;
            ap.vel_x = cp.velocity.x;
            ap.vel_y = cp.velocity.y;
            ap.vel_z = cp.velocity.z;
            ap.life_remaining = cp.life_remaining;
            ap.damage = cp.damage;
            ap.active = true;
            state_.projectiles.push_back(ap);

            combat_projectiles_.push_back(std::move(cp));
        }

        const auto snd_id = static_cast<std::uint16_t>(hp.weapon_id + 1);
        if (sound_.get_sound(snd_id)) {
            sound_.play(snd_id, 0.85f, 0.5f, false);
        } else if (sound_.get_sound(1)) {
            sound_.play(1, 0.85f, 0.5f, false);
        }
    }
}

void Simulation::dispatch_command(CommandId command) {
    switch (command) {
    case CommandId::StartupMech:
    case CommandId::ShutdownMech:
        queue_power_toggle(thermal_power_);
        break;
    case CommandId::OverrideShutdown:
        override_requested_ = true;
        break;
    case CommandId::FeetToTorso:
        leg_center_.active = true;
        break;
    case CommandId::NextTarget:
    case CommandId::NextGamething:
    case CommandId::NextGamepiece:
        targeting_system_.cycle_target(
            +1,
            {state_.pos_x, state_.pos_y, state_.pos_z},
            state_.heading_deg + state_.torso_twist_deg,
            ai_.units(),
            tasks_.object_states(),
            ai_.navpoints(),
            &terrain_collider_
        );
        break;
    case CommandId::PrevTarget:
    case CommandId::PrevGamething:
    case CommandId::PrevGamepiece:
        targeting_system_.cycle_target(
            -1,
            {state_.pos_x, state_.pos_y, state_.pos_z},
            state_.heading_deg + state_.torso_twist_deg,
            ai_.units(),
            tasks_.object_states(),
            ai_.navpoints(),
            &terrain_collider_
        );
        break;
    case CommandId::TargetNearestEnemy:
        targeting_system_.target_nearest_enemy(
            {state_.pos_x, state_.pos_y, state_.pos_z},
            state_.heading_deg + state_.torso_twist_deg,
            ai_.units(),
            &terrain_collider_
        );
        break;
    case CommandId::TargetFriendly:
        targeting_system_.target_friendly(
            {state_.pos_x, state_.pos_y, state_.pos_z},
            state_.heading_deg + state_.torso_twist_deg,
            ai_.units(),
            &terrain_collider_
        );
        break;
    case CommandId::TargetAtReticle: {
        const float total_yaw = (state_.heading_deg + state_.torso_twist_deg) * kDegToRad;
        const float total_pitch = state_.torso_pitch_deg * kDegToRad;
        const math::Vec3 aim_dir{
            std::sin(total_yaw) * std::cos(total_pitch),
            std::sin(total_pitch),
            std::cos(total_yaw) * std::cos(total_pitch)
        };
        targeting_system_.target_at_reticle(
            {state_.pos_x, state_.pos_y, state_.pos_z},
            aim_dir,
            ai_.units(),
            tasks_.object_states(),
            &terrain_collider_
        );
        break;
    }
    case CommandId::ResetTarget:
    case CommandId::ResetTargetting:
        targeting_system_.clear_target();
        break;
    default: break;
    }
}

void Simulation::set_mover_collision_peers(std::int32_t self_id,
    std::vector<NativeMoverCollisionPeer> peers) {
    if (!std::is_sorted(peers.begin(),peers.end(),[](const auto& a,const auto& b) {
            return a.registry_index<b.registry_index;
        })) throw std::invalid_argument("mover collision peers must be in native registry order");
    collision_self_id_=self_id;
    collision_peers_=std::move(peers);
}

void Simulation::step(float delta_time, const AnalogControlState& controls) {
    if (!std::isfinite(delta_time) ||
        static_cast<double>(delta_time) * kMovementTicksPerSecond > std::numeric_limits<int>::max()) {
        throw std::invalid_argument("simulation delta time is not a finite tick interval");
    }
    if (delta_time <= 0.0f) return;

    // Retain fractional ticks across frames instead of rounding each frame's
    // cooling independently. FUN_1003a240 establishes the 181 Hz time scale.
    tick_remainder_ += static_cast<double>(delta_time) * kMovementTicksPerSecond;
    const int elapsed_ticks = static_cast<int>(tick_remainder_);
    tick_remainder_ -= elapsed_ticks;
    simulation_ticks_ += static_cast<std::uint32_t>(elapsed_ticks);
    const float movement_delta = static_cast<float>(elapsed_ticks) / kMovementTicksPerSecond;
    const float cooling = heat_sink_cooling_per_tick(loadout_.heat_sinks,
        planet_.ambient_temperature, thermal_difficulty_);
    // 2. Weapon cooldown timers
    for (auto& cd : state_.weapon_cooldowns) {
        if (cd > 0.0f) {
            cd = std::max(0.0f, cd - delta_time);
        }
    }

    // The native ground stage uses cached sine/cosine from the previous heading;
    // FUN_100196a0 refreshes that cache after integrating yaw at the end.
    const float movement_heading_deg = state_.heading_deg;
    const math::Vec3 previous_position{state_.pos_x, state_.pos_y, state_.pos_z};

    // Native physics consumes the previous controller targets. FUN_10018bc0
    // dispatches physics before FUN_10018c00 dispatches controls/fuel/heat.
    state_.current_speed = movement_response(state_.current_speed, speed_target_,
                                              movement_delta, kSpeedResponseSeconds);
    throttle_ = movement_response(throttle_, throttle_target_, movement_delta, kSpeedResponseSeconds);
    yaw_rate_deg_ = movement_response(yaw_rate_deg_, yaw_target_, movement_delta, kYawResponseSeconds);
    state_.heading_deg = std::fmod(state_.heading_deg + yaw_rate_deg_ * movement_delta, 360.0f);
    if (state_.heading_deg < 0) state_.heading_deg += 360.0f;
    state_.torso_twist_deg = movement_response(state_.torso_twist_deg, torso_yaw_target_,
                                              movement_delta, kPlayerTorsoResponseSeconds);
    state_.torso_pitch_deg = movement_response(state_.torso_pitch_deg, torso_pitch_target_,
                                              movement_delta, kPlayerTorsoResponseSeconds);

    const bool jump_held = controls.jumpjets || controls.jet_left || controls.jet_right ||
                           controls.jet_forward || controls.jet_backward;
    thermal_power_.shutdown = state_.shutdown;
    const bool powered = native_power_is_active(thermal_power_);
    const float rad = movement_heading_deg * kDegToRad;
    const float native_gravity = native_vertical_gravity(planet_.gravity > 0 ? planet_.gravity : 1.0f);
    state_.jump_jets_firing = jump_held && state_.jump.fuel_ticks > 0 && powered;
    if (native_uses_airborne_motion(state_.grounded, jump_held, state_.jump.fuel_ticks)) {
        NativeAirborneInput input;
        input.velocity = {state_.ground_velocity.x / kMovementTicksPerSecond,
                          state_.vertical_velocity / kMovementTicksPerSecond,
                          state_.ground_velocity.z / kMovementTicksPerSecond};
        input.heading_sine = std::sin(rad);
        input.heading_cosine = std::cos(rad);
        input.gravity = native_gravity;
        input.speed_coefficient = maximum_forward_speed() / kMovementTicksPerSecond * 64.0f;
        input.jet_thrust = state_.jump.vertical_acceleration;
        input.vertical_damping_denominator = planet_.horizon_distance > 0
            ? planet_.horizon_distance : 100000.0f;
        input.rudder = controls.rudder * 1024.0f;
        input.grounded = state_.grounded;
        input.jump_held = jump_held;
        input.fuel_ticks = state_.jump.fuel_ticks; // Before this frame's burn.
        input.operational = powered;
        input.jet_left = controls.jet_left;
        input.jet_right = controls.jet_right;
        input.jet_forward = controls.jet_forward;
        input.jet_backward = controls.jet_backward;
        const auto motion = native_airborne_motion(input, elapsed_ticks);
        state_.pos_x += motion.displacement.x;
        state_.pos_y += motion.displacement.y;
        state_.pos_z += motion.displacement.z;
        state_.ground_velocity = {motion.velocity.x * kMovementTicksPerSecond, 0,
                                  motion.velocity.z * kMovementTicksPerSecond};
        state_.vertical_velocity = motion.velocity.y * kMovementTicksPerSecond;
    } else {
        const auto x_motion = native_ground_axis(state_.ground_velocity.x / kMovementTicksPerSecond,
            std::sin(rad) * state_.current_speed / kMovementTicksPerSecond, elapsed_ticks);
        const auto z_motion = native_ground_axis(state_.ground_velocity.z / kMovementTicksPerSecond,
            std::cos(rad) * state_.current_speed / kMovementTicksPerSecond, elapsed_ticks);
        state_.pos_x += x_motion.displacement;
        state_.pos_z += z_motion.displacement;
        state_.ground_velocity = {x_motion.velocity * kMovementTicksPerSecond, 0,
                                  z_motion.velocity * kMovementTicksPerSecond};
        const float vy = state_.vertical_velocity / kMovementTicksPerSecond;
        const auto vertical = native_vertical_axis(vy,
            state_.grounded && std::abs(vy) < 1.0e-7f ? 0.0f : -native_gravity, elapsed_ticks);
        state_.pos_y += vertical.displacement;
        state_.vertical_velocity = vertical.velocity * kMovementTicksPerSecond;
    }

    // Native static dispatch: type-6 endpoint spheres precede the type-0/1
    // extended AABB ray. Velocity response uses native units per tick in 3D.
    const float mech_radius = std::max(0.0f, static_cast<float>(physics_.collision_radius));
    math::Vec3 proposed_velocity{state_.ground_velocity.x/kMovementTicksPerSecond,
         state_.vertical_velocity/kMovementTicksPerSecond,
         state_.ground_velocity.z/kMovementTicksPerSecond};
    const auto resolve_collision=[&](math::Vec3 position) {
        const auto mover=native_mover_collision({collision_self_id_,2,mech_radius,
                                                 position,proposed_velocity},collision_peers_);
        proposed_velocity=mover.proposed_velocity;
        if (mover.kind==NativeMoverContactKind::Contact)
            return NativeCollisionResult{true,mover.position,mover.response_velocity,mover.normal,mover.peer_id};
        return native_static_collision(previous_position,
            {position.x-previous_position.x,position.y-previous_position.y,position.z-previous_position.z},
            proposed_velocity,mech_radius,static_cast<float>(physics_.ground_clearance),native_static_obstacles_);
    };
    auto collision=powered ? resolve_collision({state_.pos_x,state_.pos_y,state_.pos_z}) : NativeCollisionResult{};
    if (collision.collided) {
        const auto second=resolve_collision(collision.position);
        if (second.collided) {
            if (second.object_id!=collision.object_id) collision.position=previous_position;
            collision.velocity={collision.velocity.x*2,collision.velocity.y*2,collision.velocity.z*2};
        }
        state_.pos_x=collision.position.x; state_.pos_y=collision.position.y;
        state_.pos_z=collision.position.z;
        state_.ground_velocity={collision.velocity.x*kMovementTicksPerSecond, 0,
                                collision.velocity.z*kMovementTicksPerSecond};
        state_.vertical_velocity=collision.velocity.y*kMovementTicksPerSecond;
    }
    // Unsupported static kinds retain the existing prototype proxy.
    if (!building_collider_.empty()) {
        const auto col = building_collider_.resolve_sphere_collision(
            {state_.pos_x, state_.pos_y, state_.pos_z}, mech_radius, state_.ground_velocity, true);
        if (col.collided) {
            state_.pos_x = col.resolved_position.x;
            state_.pos_z = col.resolved_position.z;
            state_.ground_velocity = col.resolved_velocity;
        }
    }

    // FUN_100196a0 contact preserves airborne motion until penetration, then
    // snaps to terrain + clearance. Missing terrain keeps the prototype Y=0 plane.
    float ground_y = 0.0f;
    state_.ground_normal = {0.0f, 1.0f, 0.0f};
    if (!terrain_collider_.empty()) {
        const auto sample = terrain_collider_.sample_height(state_.pos_x, state_.pos_z, state_.pos_y);
        if (sample.hit) {
            ground_y = sample.ground_y;
            state_.ground_normal = sample.normal;
        }
    }
    const auto contact = native_ground_contact(state_.pos_y,
        state_.vertical_velocity / kMovementTicksPerSecond, ground_y,
        static_cast<float>(physics_.ground_clearance), falling_damage_enabled_);
    state_.pos_y = contact.position_y;
    state_.vertical_velocity = contact.velocity * kMovementTicksPerSecond;
    state_.grounded = contact.grounded;
    state_.airborne = contact.airborne;
    if (contact.damage_per_leg > 0.0f) {
        // Native locations 8 then 7 are the one-based MEK right and left legs.
        player_health_.apply_damage(ArmorZone::RightLeg, contact.damage_per_leg);
        player_health_.apply_damage(ArmorZone::LeftLeg, contact.damage_per_leg);
    }
    // Native slope response changes the scalar command for the next update.
    const float slope_delta = native_terrain_slope_speed_adjustment(
        state_.ground_normal.x, state_.ground_normal.z, std::sin(rad), std::cos(rad),
        native_vertical_gravity(planet_.gravity > 0.0f ? planet_.gravity : 1.0f),
        elapsed_ticks, state_.grounded);
    state_.current_speed += slope_delta * kMovementTicksPerSecond;

    // Native controller follows physics: burn/refill fuel, set next-frame
    // response targets, add this frame's heat, then evaluate thermal power.
    dispatch_power_command(thermal_power_);
    if (override_requested_) request_shutdown_override(thermal_power_);
    override_requested_ = false;
    state_.shutdown = thermal_power_.shutdown;
    const bool controller_powered = native_power_is_active(thermal_power_);
    const auto jump = native_jump_controls(state_.jump, jump_held, controller_powered,
                                           elapsed_ticks, controls.rudder);
    if (jump.thrusting) state_.airborne = false; // Controller clears native object flag 4.
    float incoming_heat = jump.incoming_heat;
    if (controller_powered) {
        throttle_target_ = native_throttle_target(std::abs(std::clamp(controls.throttle,-1.0f,1.0f)),
            controls.rudder, state_.movement_damage_multiplier, false, leg_center_.active);
        // ANIM's speed gate and MASC equipment are not yet bound; preserve the
        // ordinary response until their actual native state is available.
        speed_target_ = native_ground_speed_command(throttle_,
            maximum_forward_speed()/kMovementTicksPerSecond, controls.throttle<0,
            false, jump.commanded, false).target * kMovementTicksPerSecond;
        yaw_target_ = jump.commanded ? jump.yaw_target_deg_per_second :
            (state_.airborne ? 0.0f : native_ground_yaw_rate(
                state_.current_speed / kMovementTicksPerSecond,
                std::clamp(controls.rudder, -1.0f, 1.0f)));
        // Keyboard rate controls adapt to native absolute torso targets.
        const float limit = std::max(0.0f, static_cast<float>(physics_.torso_twist_limit_deg));
        torso_yaw_target_ = std::clamp(torso_yaw_target_ + controls.torso_yaw * 45 * movement_delta,
                                     -limit, limit);
        torso_pitch_target_ = std::clamp(torso_pitch_target_ + controls.torso_pitch * 30 * movement_delta,
                                       -30.0f, 30.0f);
        if (leg_center_.active) {
            const auto centered=native_center_legs(leg_center_,state_.heading_deg,
                                                   torso_yaw_target_,state_.torso_twist_deg);
            yaw_target_=centered.yaw_target;
            torso_yaw_target_=std::clamp(centered.torso_target,-limit,limit);
            state_.torso_twist_deg=centered.torso_current;
            if (centered.completed) yaw_rate_deg_=0;
        }
        incoming_heat += std::abs(throttle_) * cooling * 0.1f; // FUN_1001a530 +0x94.
        if (controls.fire_primary) fire_weapons(0);
        for (int group = 1; group <= 4; ++group) {
            if (controls.fire_group[group]) fire_weapons(group);
        }
    } else {
        throttle_target_ = speed_target_ = yaw_target_ = 0;
        torso_yaw_target_ = torso_pitch_target_ = 0;
    }
    state_.current_heat = cool_heat(state_.current_heat, incoming_heat, cooling,
                                    elapsed_ticks, state_.shutdown);
    thermal_power_.shutdown = state_.shutdown;
    update_thermal_power(thermal_power_, state_.current_heat, simulation_ticks_);
    const auto jitter=thermal_power_.startup_requested ? random_.next(kPowerStartupJitterTicks) : 0;
    advance_power_startup(thermal_power_,simulation_ticks_,jitter);
    state_.shutdown = thermal_power_.shutdown;
    state_.power_phase=native_power_phase(thermal_power_);

    // Update targeting system with current aim direction
    const float aim_yaw_deg = state_.heading_deg + state_.torso_twist_deg;
    const float aim_pitch_deg = state_.torso_pitch_deg;
    const float aim_yaw_rad = aim_yaw_deg * kDegToRad;
    const float aim_pitch_rad = aim_pitch_deg * kDegToRad;
    const math::Vec3 aim_dir{
        std::sin(aim_yaw_rad) * std::cos(aim_pitch_rad),
        std::sin(aim_pitch_rad),
        std::cos(aim_yaw_rad) * std::cos(aim_pitch_rad)
    };
    targeting_system_.update(
        delta_time,
        {state_.pos_x, state_.pos_y, state_.pos_z},
        aim_yaw_deg,
        aim_dir,
        ai_.units(),
        tasks_.object_states(),
        ai_.navpoints(),
        &terrain_collider_
    );

    // Apply leg loss speed multiplier
    const float leg_mult = compute_leg_speed_multiplier(player_health_);
    if (leg_mult < 1.0f) {
        state_.movement_damage_multiplier *= leg_mult;
    }

    // 4. Projectile integration with missile guidance, ballistic drop, and collision
    for (auto& proj : combat_projectiles_) {
        if (!proj.active) continue;

        std::optional<math::Vec3> target_pos = std::nullopt;
        if (proj.guided && proj.target_category != TargetCategory::None) {
            if (proj.target_category == TargetCategory::Mech &&
                proj.target_id >= 0 &&
                static_cast<std::size_t>(proj.target_id) < ai_.units().size() &&
                ai_.units()[static_cast<std::size_t>(proj.target_id)].is_alive()) {
                const auto& u_pos = ai_.units()[static_cast<std::size_t>(proj.target_id)].position;
                target_pos = math::Vec3{u_pos.x, u_pos.y + 6.0f, u_pos.z};
            } else if (proj.target_category == TargetCategory::Object &&
                       proj.target_id >= 0 &&
                       static_cast<std::size_t>(proj.target_id) < tasks_.object_states().size()) {
                target_pos = tasks_.object_states()[static_cast<std::size_t>(proj.target_id)].position;
            } else if (proj.target_category == TargetCategory::Navpoint &&
                       proj.target_id >= 0 &&
                       static_cast<std::size_t>(proj.target_id) < ai_.navpoints().size()) {
                const auto& nav = ai_.navpoints()[static_cast<std::size_t>(proj.target_id)];
                target_pos = math::Vec3{static_cast<float>(nav.x), static_cast<float>(nav.y), static_cast<float>(nav.z)};
            }
        }

        const math::Vec3 prev_pos = proj.position;
        step_combat_projectile(proj, delta_time, planet_.gravity, target_pos);
        const math::Vec3 next_pos = proj.position;

        // Check building / GT destructible structure hit (FUN_100252e0)
        if (!building_collider_.empty()) {
            std::int32_t hit_obj_id = -1;
            if (building_collider_.apply_projectile_hit(prev_pos, next_pos, proj.damage, bound_scene_, &hit_obj_id)) {
                if (bound_scene_) native_static_obstacles_ = build_native_static_obstacles(*bound_scene_);
                proj.active = false;
                hit_effects_.push_back(CombatHitEffect{CombatEffectType::HitSparks, next_pos, 1.0f, 0.4f, 0.0f, true});
                if (hit_obj_id != -1) {
                    for (const auto& obs : building_collider_.obstacles()) {
                        if (obs.object_id == hit_obj_id && obs.destroyed) {
                            mission_.complete_objective(hit_obj_id);
                            hit_effects_.push_back(CombatHitEffect{CombatEffectType::Explosion, next_pos, 3.0f, 0.8f, 0.0f, true});
                            break;
                        }
                    }
                }
                continue;
            }
        }

        // Ground hit check against TerrainCollider heightfield
        float ground_y = 0.0f;
        if (!terrain_collider_.empty()) {
            const auto sample = terrain_collider_.sample_height(proj.position.x, proj.position.z, proj.position.y);
            if (sample.hit) ground_y = sample.ground_y;
        }
        if (proj.position.y <= ground_y) {
            proj.position.y = ground_y;
            proj.active = false;
            hit_effects_.push_back(CombatHitEffect{CombatEffectType::HitSparks, {proj.position.x, ground_y, proj.position.z}, 0.8f, 0.3f, 0.0f, true});
            continue;
        }

        // Mech hit check (continuous segment collision from prev_pos to next_pos)
        const math::Vec3 move_vec{next_pos.x - prev_pos.x, next_pos.y - prev_pos.y, next_pos.z - prev_pos.z};
        const float move_dist = std::sqrt(dot(move_vec, move_vec));
        const Ray3d ray{
            prev_pos,
            (move_dist > 1.0e-4f) ? math::Vec3{move_vec.x / move_dist, move_vec.y / move_dist, move_vec.z / move_dist}
                                  : math::Vec3{0.0f, 0.0f, 1.0f},
            move_dist + 2.0f
        };

        if (proj.shooter_id == -1) {
            std::uint32_t hit_unit_id = 0;
            auto hit_res = ai_.resolve_ray_attack(ray, proj.damage, &hit_unit_id);
            if (hit_res.has_value()) {
                proj.active = false;
                hit_effects_.push_back(CombatHitEffect{CombatEffectType::HitSparks, next_pos, 1.2f, 0.4f, 0.0f, true});
                if (hit_res->mech_destroyed) {
                    hit_effects_.push_back(CombatHitEffect{CombatEffectType::Explosion, next_pos, 4.0f, 1.2f, 0.0f, true});
                    mission_.complete_objective(hit_unit_id);
                    for (const auto& u : ai_.units()) {
                        if (u.unit_id == hit_unit_id && u.spawn_record.group_id != 0) {
                            mission_.complete_objective(u.spawn_record.group_id);
                            break;
                        }
                    }
                }
            }
        } else {
            const Aabb3d player_box{
                {state_.pos_x - 3.0f, state_.pos_y, state_.pos_z - 3.0f},
                {state_.pos_x + 3.0f, state_.pos_y + 12.0f, state_.pos_z + 3.0f}
            };
            const auto hit = intersect_ray_aabb(ray, player_box);
            if (hit.hit) {
                proj.active = false;
                const ArmorZone zone = player_health_.resolve_hit_zone(hit.point, ray.direction, player_box, state_.heading_deg);
                apply_player_damage(zone, proj.damage, proj.shooter_id);
                hit_effects_.push_back(CombatHitEffect{CombatEffectType::HitSparks, hit.point, 1.2f, 0.4f, 0.0f, true});
            }
        }
    }

    // Clean up expired combat projectiles
    std::erase_if(combat_projectiles_, [](const CombatProjectile& p) { return !p.active; });

    // Synchronize state_.projectiles from combat_projectiles_ for backwards compatibility
    state_.projectiles.clear();
    for (const auto& cp : combat_projectiles_) {
        if (cp.active && cp.shooter_id == -1) {
            ActiveProjectile ap;
            ap.weapon_id = cp.weapon_id;
            ap.pos_x = cp.position.x;
            ap.pos_y = cp.position.y;
            ap.pos_z = cp.position.z;
            ap.vel_x = cp.velocity.x;
            ap.vel_y = cp.velocity.y;
            ap.vel_z = cp.velocity.z;
            ap.life_remaining = cp.life_remaining;
            ap.damage = cp.damage;
            ap.active = true;
            state_.projectiles.push_back(ap);
        }
    }

    // Step active hit effects
    for (auto& fx : hit_effects_) {
        if (!fx.active) continue;
        fx.age += delta_time;
        if (fx.age >= fx.lifetime) {
            fx.active = false;
        }
    }
    std::erase_if(hit_effects_, [](const CombatHitEffect& fx) { return !fx.active; });

    // 6. Step AI units and scene tasks
    const math::Vec3 player_pos{state_.pos_x, state_.pos_y, state_.pos_z};
    ai_.step(delta_time, player_pos, &terrain_collider_);
    for (auto& np : ai_.npc_projectiles()) {
        if (!np.active) continue;
        CombatProjectile cp;
        cp.weapon_id = np.weapon_id;
        cp.position = {np.pos_x, np.pos_y, np.pos_z};
        cp.velocity = {np.vel_x, np.vel_y, np.vel_z};
        cp.damage = np.damage;
        cp.life_remaining = np.life_remaining;
        cp.active = true;
        cp.shooter_id = 1;
        combat_projectiles_.push_back(cp);
    }
    ai_.npc_projectiles().clear();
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
            native_static_obstacles_=build_native_static_obstacles(*bound_scene_);
        }
    }

    // 7. Update mission timer
    mission_.update(delta_time);
}

float Simulation::maximum_forward_speed() const {
    return native_maximum_ground_speed(loadout_.walk_mp,
        planet_.gravity > 0.0f ? planet_.gravity : 1.0f) * kMovementTicksPerSecond;
}

HudOverlayState Simulation::build_hud_state(
    const VfxFont* font,
    const CockpitConfig* cockpit,
    const HudDiagramConfig* diagram) const {
    HudOverlayState hud;
    hud.speed_kph = state_.current_speed / kMovementTicksPerSecond * kNativeSpeedToKph;
    const float max_fwd = std::max(1.0f, maximum_forward_speed());
    hud.throttle_pct = std::clamp((state_.current_speed / max_fwd) * 100.0f, -100.0f, 100.0f);
    hud.heat = state_.current_heat;
    hud.max_heat = state_.max_heat;
    hud.jump_jet_fuel_pct = native_jump_fuel_percent(state_.jump);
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
