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
                if (bound_scene_) native_static_obstacles_=build_native_static_obstacles(*bound_scene_);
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
