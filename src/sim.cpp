#include "mech2/sim.hpp"
#include "mech2/movement.hpp"
#include "mech2/vertical.hpp"
#include "mech2/airborne.hpp"
#include "mech2/chassis.hpp"
#include "mech2/npc_physics.hpp"
#include "mech2/native_metric.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <bit>
#include <cctype>
#include <cmath>
#include <numbers>
#include <limits>
#include <stdexcept>

namespace mech2 {

namespace {
std::vector<float> gait_track_deltas(const Animation& animation, const NativeGaitRuntime& gait) {
    std::vector<float> deltas(animation.tracks.size());
    for (std::size_t i = 0; i < deltas.size(); ++i) deltas[i] = gait.track_delta(i);
    return deltas;
}

// Poses a mover model: its joints follow the native per-track gait deltas; movers
// without a bound gait runtime (no master TSK:3 task) keep the gait phase-0 pose.
void pose_model(Scene& model, const std::optional<Animation>& animation, const NativeGaitRuntime* gait,
    float twist_deg, float pitch_deg) {
    if (!animation) return;
    if (gait && gait->bound()) {
        apply_track_deltas_pose(model, *animation, gait_track_deltas(*animation, *gait), twist_deg, pitch_deg);
        return;
    }
    apply_walk_cycle_pose(model, *animation, 0.0f, twist_deg, pitch_deg);
}

// FUN_1000e5b0 tasks of a mover model: the master TSK:3 record (flags >127) and the
// other enabled records (flags 1..127), in TSK order. Every mover's model is bound
// the same way; models without a master keep an unbound runtime.
void bind_model_gait(NativeGaitRuntime& gait, const Scene& scene, const std::optional<Animation>& animation) {
    if (!animation) return;
    for (const auto& binding : scene.anim_bindings) {
        if (binding.flags <= 127) continue;
        if (binding.track_index < 0) throw std::runtime_error("negative master animation track");
        std::vector<std::size_t> tracks;
        for (const auto& other : scene.anim_bindings)
            if (other.flags > 0 && other.flags <= 127 && other.track_index >= 0 &&
                static_cast<std::size_t>(other.track_index) < animation->tracks.size() &&
                animation->tracks[static_cast<std::size_t>(other.track_index)].values.size() ==
                    animation->commands.size())
                tracks.push_back(static_cast<std::size_t>(other.track_index));
        gait.bind(*animation, static_cast<std::size_t>(binding.track_index), binding.rate, std::move(tracks));
        return;
    }
}

// The posed model hangs from the mover's own object (seat_mover_root_parts).
math::Vec3 model_point(math::Vec3 mover, float heading_deg, math::Vec3 local) {
    return math::make_transform({0, heading_deg, 0}, mover).apply(local);
}

// FUN_100422a0: a weapon fires from its location's POFO joint in the posed model;
// without one it uses the mover origin, with no invented offsets.
math::Vec3 pofo_muzzle(Scene& model, const std::optional<Animation>& animation, std::int32_t location,
    math::Vec3 origin, float heading_deg, float twist_deg, float pitch_deg, const NativeGaitRuntime* gait = nullptr) {
    if (location < 0 || location >= 8) return origin;
    pose_model(model, animation, gait, twist_deg, pitch_deg);
    // FUN_100422a0: mover mount +0x68 + 4 * record +0x28, from POFO slot +0x28.
    const auto joint = model.pofo_object_ids[static_cast<std::size_t>(native_weapon_location(location))];
    const auto found = std::find_if(model.objects.begin(), model.objects.end(),
        [joint](const auto& object) { return object.id == joint; });
    if (found == model.objects.end()) return origin;
    return model_point(origin, heading_deg, found->world.translation);
}

// FUN_100421a0 origin: object +0x44 after posing. The GP chunk points it at the mover's own
// object (0x1003c5dc) and an EYEO chunk then at the eye node (0x1003c85d), the camera's.
math::Vec3 aim_node(Scene& model, const std::optional<Animation>& animation, math::Vec3 origin,
    float heading_deg, float twist_deg, float pitch_deg, const NativeGaitRuntime* gait = nullptr) {
    if (model.eye_object_id < 0) return origin;
    pose_model(model, animation, gait, twist_deg, pitch_deg);
    const auto joint = model.eye_object_id;
    const auto found = std::find_if(model.objects.begin(), model.objects.end(),
        [joint](const auto& object) { return object.id == joint; });
    if (found == model.objects.end()) return origin;
    return model_point(origin, heading_deg, found->world.translation);
}

// Index in the 0x1018e9b8 catalog; definitions outside it are never catalog entry 0x15.
std::size_t catalog_index(const WeaponDef& weapon) {
    const auto& catalog = get_standard_weapon_catalog();
    if (catalog.empty() || &weapon < catalog.data() || &weapon >= catalog.data() + catalog.size())
        return catalog.size();
    return static_cast<std::size_t>(&weapon - catalog.data());
}
} // namespace


namespace {

constexpr float kDegToRad = static_cast<float>(std::numbers::pi / 180.0);
constexpr float kRadToDeg = static_cast<float>(180.0 / std::numbers::pi);

inline float dot(const math::Vec3& a, const math::Vec3& b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}


} // namespace

Simulation::Simulation()
    : input_(InputMap{}) {
    for(const auto setting:{NativeMenuSetting::TexturedSky,NativeMenuSetting::TexturedGround,
            NativeMenuSetting::FilterTextures,NativeMenuSetting::ObjectTextmaps,
            NativeMenuSetting::TerrainTextmaps,NativeMenuSetting::DisplayDetail,
            NativeMenuSetting::ObjectDensity,NativeMenuSetting::ExplosionChunks,NativeMenuSetting::Hud})
        native_overlays_.engine[static_cast<std::size_t>(setting)]=1;
}

void Simulation::init_mech(MechLoadout loadout, MechPhysics physics) {
    loadout_ = std::move(loadout);
    physics_ = physics;

    state_ = MechSimState{};
    state_.pos_y = static_cast<float>(physics_.ground_clearance);
    tick_remainder_ = 0.0;
    simulation_ticks_ = 0;
    thermal_power_ = {};
    thermal_heat_last_ = 0.0f;
    thermal_power_.startup_requested = mission_power_up_; // +0xa0 = 0: FUN_1001a530 powers up.
    state_.power_phase = native_power_phase(thermal_power_); // The first frame sees +0xa0 = 0.
    power_sound_phase_ = 0;
    lock_tone_played_ = seek_tone_played_ = false;
    random_ = NativeRandomSequence{};
    leg_center_ = {};
    gait_ = {};
    gait_transition_previous_ = -2;
    mover_sound_requests_.clear();
    masc_ = {};
    speed_response_seconds_=kSpeedResponseSeconds;
    masc_toggle_requested_=false;
    jettison_requested_=false;
    autopilot_=0;autopilot_avoiding_=false;punch_in_heading_=false;autopilot_toggle_requested_=false;
    cooling_damage_delta_=0;
    damage_events_.clear();
    notified_damage_events_ = notified_hud_events_ = 0;
    pending_sounds_.clear();
    sound_requests_.clear();
    sound_emitters_.clear();
    sound_emitter_due_.clear();
    face_cycles_.clear();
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
    weapon_cycles_.assign(loadout_.weapons.size(), {});
    weapon_targets_.assign(loadout_.weapons.size(), {});
    player_weapons_ = {};
    player_weapon_groups_.assign(kNativeWeaponSlots, 0);
    player_weapon_controls_ = {};
    pending_victim_heat_ = 0.0f;
    player_convergence_ = {};
    player_convergence_.range.last = player_convergence_.hit.last = simulation_ticks_;
    reticle_pick_ = 0;
    reticle_hit_ = false;
    messages_ = {};
    messages_.set_voice(sound_runtime_); // The queue keeps the attached voice port.
    shown_messages_ = 0;
    hud_text_ = {};
    reported_order_events_ = 0;
    combat_projectiles_.clear();
    next_projectile_identity_=1; last_projectile_identity_=tracked_projectile_identity_=0;
    hit_effects_.clear();
    player_model_ = {};
    player_animation_.reset();
    player_health_.init_from_loadout(loadout_);
    native_damage_=initialize_native_damage(loadout_);
    player_health_.write_native_health(native_damage_);
    for (std::size_t z = 0; z < native_damage_.zones.size(); ++z)
        hud_zone_initial_[z] = {native_damage_.zones[z].front_armor, native_damage_.zones[z].rear_armor};
    native_hud_.last_target = 0;
    native_hud_.message_until = 0;
    native_hud_restart_player(native_hud_); // FUN_100238a0 -> FUN_1001e5a0, DAT_101808e8/DAT_101808fc
    spawn_loadout_ = loadout_;
    spawn_pose_ = {state_.pos_x, state_.pos_y, state_.pos_z, state_.heading_deg};
    native_hud_.camera = {};
    native_hud_.camera.far_distance = view_.far_distance; // The world's, kept across a restart.
    native_camera_reset(native_hud_.camera, simulation_ticks_, 0, true, false); // FUN_1002ccc0 (0x100094fd)
    native_overlays_ = {}; // SimMain registers overlays 4, 5, 1, 7, 8, 3 (0x10009533).
    for(const auto setting:{NativeMenuSetting::TexturedSky,NativeMenuSetting::TexturedGround,
            NativeMenuSetting::FilterTextures,NativeMenuSetting::ObjectTextmaps,
            NativeMenuSetting::TerrainTextmaps,NativeMenuSetting::DisplayDetail,
            NativeMenuSetting::ObjectDensity,NativeMenuSetting::ExplosionChunks,NativeMenuSetting::Hud})
        native_overlays_.engine[static_cast<std::size_t>(setting)]=1;
    exit_requested_ = false;
    // FUN_1001e3c0 -> FUN_1001df90 after FUN_1003efc0 built the records.
    {
        std::vector<NativeWeaponRecordInfo> records;
        for (std::size_t i = 0; i < std::min(loadout_.weapons.size(), kNativeWeaponSlots); ++i) {
            const auto& hp = loadout_.weapons[i];
            // Catalog 0 without ammunition becomes empty (+0x04 = -1) after the rewrite.
            const bool no_ammo = i < native_damage_.weapons.size() && native_damage_.weapons[i].ammo_rounds == 0;
            records.push_back({native_weapon_location(hp.location), hp.weapon_id == 0 && no_ammo});
        }
        player_slot_hardpoint_ = native_weapon_display_order(records).slot_record;
    }
}

void Simulation::init_environment(PlanetEnvironment planet, ClimateEnvironment climate, ViewportView view) {
    planet_ = planet;
    climate_ = climate;
    view_ = view;
    native_hud_.camera.far_distance = view.far_distance; // 0x1003bd25: VIEW +4 -> camera +0x40.
    native_effects_.gravity=planet.gravity;
}

void Simulation::bind_world_scene(Scene* scene) {
    bound_scene_ = scene;
    light_object_previous_.reset();
    light_object_current_.reset();
    if (scene) {
        bind_native_effect_pool(native_effects_,*scene);
        projectile_slots_.fill(0);
        projectile_radius_.fill(0.0f);
        native_projectile_pool_ = !scene->projectile_slots.empty();
        for (const auto& slot : scene->projectile_slots) {
            if (slot.kind < 0 || slot.kind >= 32) continue;
            const auto kind = static_cast<std::size_t>(slot.kind);
            const SceneObject* object = nullptr;
            for (const auto* list : {&scene->objects, &scene->effect_templates})
                for (const auto& candidate : *list) if (candidate.id == slot.object_id) object = &candidate;
            if (!object || object->meshes.empty() || object->meshes.front().vertices.empty()) continue;
            if (projectile_slots_[kind]++ != 0) continue;
            // FUN_10028d20: Euclidean radius about the first mesh's bounds midpoint.
            float low[3]{3.4e38f, 3.4e38f, 3.4e38f}, high[3]{-3.4e38f, -3.4e38f, -3.4e38f};
            const auto& vertices = object->meshes.front().vertices;
            for (const auto& v : vertices) {
                const float p[3]{v.x * object->scale.x, v.y * object->scale.y, v.z * object->scale.z};
                for (int a = 0; a < 3; ++a) { low[a] = std::min(low[a], p[a]); high[a] = std::max(high[a], p[a]); }
            }
            float radius_squared = 0.0f;
            for (const auto& v : vertices) {
                const float p[3]{v.x * object->scale.x, v.y * object->scale.y, v.z * object->scale.z};
                float d = 0.0f;
                for (int a = 0; a < 3; ++a) { const float e = p[a] - (low[a] + high[a]) * 0.5f; d += e * e; }
                radius_squared = std::max(radius_squared, d);
            }
            projectile_radius_[kind] = std::sqrt(radius_squared);
        }
        terrain_collider_.build_from_scene(*scene);
        building_collider_.build_from_scene(*scene);
        if (static const bool trace = std::getenv("MW2_GT_TRACE") != nullptr; trace)
            for (std::size_t g = 0; g < scene->ground_targets.size(); ++g) {
                const auto& gt = scene->ground_targets[g];
                for (const auto& o : scene->objects)
                    if (o.id == gt.intact_object_id)
                        std::fprintf(stderr, "gt load index=%zu object=%d type=%d rubble=%d hp=%d flags=0x%x at=(%.0f,%.0f,%.0f) %s\n", g,
                            gt.intact_object_id, o.type, gt.destroyed_object_id, static_cast<int>(gt.hit_points),
                            static_cast<unsigned>(gt.flags), o.world.translation.x, o.world.translation.y,
                            o.world.translation.z, o.mesh_name.c_str());
            }
        native_static_obstacles_ = build_native_static_obstacles(*scene);
        // MW2_TRACE_OBSTACLES="x,z,r": the static obstacles whose bounds come within r of (x, z).
        if (static const char* near = std::getenv("MW2_TRACE_OBSTACLES"); near) {
            float x = 0, z = 0, r = 0;
            if (std::sscanf(near, "%f,%f,%f", &x, &z, &r) == 3)
                for (const auto& o : native_static_obstacles_) {
                    const float dx = std::max({o.minimum.x - x, 0.0f, x - o.maximum.x});
                    const float dz = std::max({o.minimum.z - z, 0.0f, z - o.maximum.z});
                    if (dx * dx + dz * dz > r * r) continue;
                    std::string name;
                    for (const auto& so : scene->objects) if (so.id == o.object_id) name = so.mesh_name;
                    std::fprintf(stderr, "obstacle obj=%d type=%d flags=0x%x min=(%.0f,%.0f,%.0f) max=(%.0f,%.0f,%.0f) %s\n",
                        o.object_id, o.native_type, static_cast<unsigned>(o.flags), o.minimum.x, o.minimum.y,
                        o.minimum.z, o.maximum.x, o.maximum.y, o.maximum.z, name.c_str());
                }
        }
        native_shared_face_normal() = {}; // A fresh process's .bss; the original never clears it.
        drawn_levels_.clear();
        apply_drawn_levels();
        chunks_ = {}; // FUN_10015e10 (ZeroChunx)
        detached_parts_.clear();
        heat_sources_.clear(); // FUN_100445a0 walks the world list for class 0x10 objects.
        for (const auto& obj : scene->objects)
            if ((obj.flags & 0xf0u) == 0x10u)
                if (const auto sphere = native_object_bound_sphere(obj)) heat_sources_.push_back(*sphere);
        tasks_.bind_paths(scene->paths);
        for (const auto& obj : scene->objects) {
            tasks_.set_object_base_position(obj.id, obj.base_local.translation);
        }
    } else {
        terrain_collider_.clear();
        building_collider_.clear();
        native_static_obstacles_.clear();
        heat_sources_.clear();
        tasks_.bind_paths({});
    }
}

void Simulation::bind_player_model(const Project& project,const Entry& model) {
    player_model_=load_scene(project,model);
    seat_mover_root_parts(player_model_);
    player_wreck_=native_wreck_scene(player_model_,
        player_model_.representation_count>1?load_scene(project,model,1):player_model_);
    player_wreck_shown_=false;
    player_animation_=load_scene_animation(project,player_model_);
    gait_={};
    gait_transition_previous_=-2;
    bind_model_gait(gait_,player_model_,player_animation_);
}

void Simulation::bind_world_scene(Scene* scene,const Project& project) {
    bind_world_scene(scene);
    ai_.units().clear();
    if(!scene) return;
    bool placed_player=false;
    std::int32_t player_gps=-1;
    unit_mover_.clear();
    npc_models_.clear();
    player_scene_root_=-1;
    player_wreck_shown_=false;
    player_shattered_=false;
    player_shatter_snapshot_.clear();
    native_ai_bound_=false;
    scene->mover_representations.clear();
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
    remote_units_.fill(-1);
    remote_ticks_.fill(0);
    for(const auto& gps:scene->gps_units) {
        if(gps.is_ai==0) {
            if(!placed_player) {
                player_gps=static_cast<std::int32_t>(&gps-scene->gps_units.data());
                state_.pos_x=gps.spawn_position.x;
                state_.pos_z=gps.spawn_position.z;
                state_.pos_y=gps.spawn_position.y+static_cast<float>(physics_.ground_clearance);
                state_.heading_deg=gps.spawn_yaw_deg;
                player_scene_root_=gps.root_object_id;
                seat_mover_root_parts(*scene,gps.root_object_id);
                bind_mover_representations(*scene,gps.root_object_id,project,
                    reference("BWD",gps.bwd_id,gps.bwd_name));
                spawn_pose_={state_.pos_x,state_.pos_y,state_.pos_z,state_.heading_deg};
                placed_player=true;
                continue;
            }
            // Another human slot (DAT_10113e50[slot]): a remote mover driven by "DA" records.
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
        // Mover +0xa0 starts at 0 (startup requested): FUN_1001a530 powers every mech up at
        // mission start, playing MECTURX2 (0xf7) for enemies.
        if(mission_power_up_) unit.damage.power_state=0;
        unit.health.write_native_health(unit.damage);
        unit.native_skill=native_npc_skill(static_cast<std::uint8_t>(gps.ai_words[0]&0xffu));
        unit_mover_.push_back(static_cast<std::int32_t>(&gps-scene->gps_units.data()));
        NpcModel npc_model{load_scene(project,model),std::nullopt,{},{},false};
        seat_mover_root_parts(npc_model.scene);
        seat_mover_root_parts(*scene,gps.root_object_id);
        if(npc_model.scene.mover_class>0) unit.mover_class=npc_model.scene.mover_class;
        if(unit.mover_class==3 || unit.mover_class==7) {
            // FUN_10021b80 / FUN_10021ff0: no legs; the door ramps start after placement.
            unit.max_speed=0;
            unit.door_speed=static_cast<float>(loadout.walk_mp)*105.49451f; // 0x1003f675
        }
        npc_model.animation=load_scene_animation(project,npc_model.scene);
        bind_model_gait(npc_model.gait,npc_model.scene,npc_model.animation);
        npc_model.wreck=native_wreck_scene(npc_model.scene,
            npc_model.scene.representation_count>1?load_scene(project,model,1):npc_model.scene);
        npc_models_.resize(index);
        npc_models_.push_back(std::move(npc_model));
        bind_mover_representations(*scene,gps.root_object_id,project,model);
        if(gps.is_ai==0) {
            const auto slot=static_cast<std::int32_t>(&gps-scene->gps_units.data());
            unit.remote_slot=slot;
            unit.native_controlled=true; // No prototype AI either.
            if(slot<8) remote_units_[static_cast<std::size_t>(slot)]=static_cast<std::int32_t>(index);
        }
    }
    reset_npc_combat();
    bind_native_ai(*scene,player_gps);
    // SimMain places the teams before the first frame, so the first frame's eye
    // (DAT_101824dc) already sits in the placed cockpit: the power-up turbines
    // (MECTURX2) of the first update are heard. Seat the placed movers now.
    sync_npc_scene_transforms();
    pause_unloaded_chunk_tasks(); // The rubble chunks start hidden (FUN_100252e0).
    // FUN_10021ff0: a door's ramps start where the placement (FUN_100190c0) put it.
    for(auto& unit:ai_.units())
        if(unit.mover_class==7)
            unit.door_target={unit.position.x,unit.position.y-static_cast<float>(unit.physics.ground_clearance),unit.position.z};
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
        peer.mover_flags_10d=unit.shattered?1u:0u;
        peer.tonnage=static_cast<std::int32_t>(unit.loadout.tonnage);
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

std::int32_t Simulation::attacker_mover(std::int32_t attacker) const noexcept {
    if (!native_ai_bound_) return -1;
    if (attacker == -1) return native_ai_.player;
    if (attacker >= 0 && static_cast<std::size_t>(attacker) < unit_mover_.size()) return unit_mover_[static_cast<std::size_t>(attacker)];
    return -1;
}

void Simulation::record_mover_destroyed(std::int32_t victim, std::int32_t killer, bool aborted) {
    if (!native_ai_bound_ || victim < 0) return;
    if (static const bool trace = std::getenv("MW2_KILL_TRACE") != nullptr; trace)
        std::fprintf(stderr, "kill tick=%lld victim=%d killer=%d aborted=%d\n",
            static_cast<long long>(simulation_ticks_), victim, killer, aborted ? 1 : 0);
    native_stats_mover_destroyed(mission_stats_, native_ai_, killer, victim, aborted,
        damage_context_.cockpit_critical_is_fatal);
    if (static_cast<std::size_t>(victim) >= native_ai_.movers.size()) return;
    const auto& m = native_ai_.movers[static_cast<std::size_t>(victim)];
    // FUN_10016690 (0x100168ab): an enemy victim (FUN_10019400 == 1) is voiced by its kind,
    // whoever destroyed it: 1 'Mech 0x15 (BET75 "Enemy mech destroyed"), 2 and 4 vehicles
    // 0x16, 3 0x19, 5 and 8 0x17.
    if (native_ai_alliance(native_ai_, static_cast<std::uint16_t>(victim | 0x200)) == 1) {
        std::int32_t message = -1;
        switch (m.kind) {
        case 1: message = 0x15; break;
        case 2: case 4: message = 0x16; break;
        case 3: message = 0x19; break;
        case 5: case 8: message = 0x17; break;
        default: break;
        }
        if (message >= 0) (void)messages_.push_message(message, -1, simulation_ticks_);
    }
    // 0x10016a3c: outside network play a teammate's death radios message 6 from its
    // formation slot (+0x0c) when the player leads the team (FUN_10019350).
    const bool player_leads = m.team >= 0 && static_cast<std::size_t>(m.team) < native_ai_.teams.size() &&
        native_ai_.teams[static_cast<std::size_t>(m.team)].leader == native_ai_.player;
    if (!network() && victim != native_ai_.player && player_leads)
        (void)messages_.push_radio(6, m.formation_slot, simulation_ticks_);
    // FUN_10012a00 outside network play: the victim's AI leaves its state and targets, so it
    // no longer counts as tracking the player (FUN_10030c20) or as a lance member.
    if (!network() && victim != native_ai_.player) {
        auto& victim_mover = native_ai_.movers[static_cast<std::size_t>(victim)];
        victim_mover.destroyed = true;
        native_ai_deactivate(native_ai_, victim_mover);
    }
}

void Simulation::apply_native_damage_result(const NativeDamageResult& result, std::int32_t killer, bool aborted) {
    damage_flash_pending_ = damage_flash_pending_ || result.flash;
    damage_events_.insert(damage_events_.end(),result.events.begin(),result.events.end());
    detach_zones(-1,result.events,result.level_zone,result.level);
    if (result.destroyed && native_ai_bound_)
        record_mover_destroyed(native_ai_.player, killer == -2 ? attacker_mover(native_damage_.last_attacker) : killer, aborted);
    // FUN_1001e940 (player only): each accepted RNG(10) draw raises one instrument level.
    for (const auto& event : result.events)
        if (event.kind == NativeDamageEventKind::CockpitInstrumentDisabled)
            native_hud_damage_instrument(native_hud_, event.value);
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
    apply_native_damage_result(native_component_critical(native_damage_,zone,slot,random_,damage_context_),-1);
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
    sync_native_damage_input();
    for (std::size_t i = 0; i < loadout_.weapons.size(); ++i) {
        const auto& hp = loadout_.weapons[i];
        if (group != 0 && hp.weapon_group != group) continue;
        const auto* def = find_weapon_by_id(static_cast<std::size_t>(hp.weapon_id));
        if (!def || !is_weapon_hardpoint_functional(hp, player_health_) ||
            !native_damage_.weapons[i].enabled || native_damage_.weapons[i].ammo_rounds == 0) continue;
        if (arm_native_weapon_cycle(weapon_cycles_[i], *def)) arm_player_weapon(i, *def);
    }
}

void Simulation::arm_player_weapon(std::size_t i, const WeaponDef& def) {
    weapon_targets_[i] = targeting_system_.current_target();
    if (!native_ai_bound_) return;
    // FUN_10040ff0 / FUN_10041c90 -> FUN_10020d90 for each armed weapon.
    auto shooter = native_ai_.movers[static_cast<std::size_t>(native_ai_.player)];
    const auto& target = weapon_targets_[i];
    shooter.target = shooter.current = 0;
    if (target.category == TargetCategory::Mech && target.target_id >= 0 &&
        static_cast<std::size_t>(target.target_id) < unit_mover_.size())
        shooter.target = shooter.current =
            static_cast<std::uint16_t>(unit_mover_[static_cast<std::size_t>(target.target_id)] | 0x200);
    shooter.position = {state_.pos_x, state_.pos_y, state_.pos_z};
    shooter.heading_deg = state_.heading_deg;
    native_ai_evade(native_ai_, shooter, catalog_index(def), def.is_guided);
}

// FUN_1001b1a0's weapon bytes, then FUN_10040ff0's trigger tree on the weapon records.
void Simulation::trigger_native_weapons(const AnalogControlState& controls) {
    NativeWeaponControls bytes;
    bytes.fire = controls.fire_primary;
    bytes.cycle = controls.weapon_cycle;
    bytes.fire_group = controls.fire_weapon_group;
    for (std::size_t g = 0; g < 3; ++g) bytes.fire_group_n[g] = controls.fire_group[g];
    bytes.cycle_group = controls.cycle_group;
    bytes.toggle_group_fire = controls.toggle_group_fire;
    bytes.add_to_group = controls.add_to_group >= 0 ? controls.add_to_group : pending_add_to_group_;
    pending_add_to_group_ = -1;
    player_weapon_controls_ = bytes;
    sync_native_damage_input();
    auto slots = player_weapon_slots();
    const auto result = native_player_weapon_controls(slots, player_weapons_, bytes);
    // 0x1001b1fa/0x1001b236: power state 2 steps the selection (control +0x26) with
    // FUN_10031960(0xfd, 0x32, 0x40, 5, 0x32), MECWPTG1 at half volume, while +0xb4 (only
    // ever zeroed) is clear.
    if (result.cycled && native_damage_.power_state == 2) {
        NativeSoundRequest request;
        request.sound = 0xfd;
        request.volume = 0x32;
        request.pan = 0x40;
        request.priority = 0x32;
        queue_sound(request);
    }
    // FUN_10040ff0 (power state 2): TOGGLE_GROUP_FIRE (control +0x2c) says "Group fire
    // engaged" or "Chain fire engaged", FUN_10030660(7 or 6, 1) at 0x10041053; a single shot
    // at a weapon record that is not ready (+8 != 1) plays WEPNBUSY, FUN_10031960(0x149, 100,
    // 0x40, 5, 0x32) at 0x10041207.
    if (native_damage_.power_state == 2) {
        if (result.voice >= 0) (void)messages_.push_message(result.voice, 1, simulation_ticks_);
        if (result.not_ready) {
            NativeSoundRequest request;
            request.sound = 0x149;
            request.pan = 0x40;
            request.priority = 0x32;
            queue_sound(request);
        }
    }
    for (std::size_t n = 0; n < slots.size(); ++n) {
        player_weapon_groups_[n] = slots[n].group;
        const auto h = player_slot_hardpoint_[n];
        if (h >= 0 && static_cast<std::size_t>(h) < weapon_cycles_.size()) weapon_cycles_[static_cast<std::size_t>(h)] = slots[n].cycle;
    }
    for (const auto n : result.armed)
        arm_player_weapon(static_cast<std::size_t>(player_slot_hardpoint_[n]), *slots[n].weapon);
}

std::int32_t Simulation::player_slot_of(std::size_t hardpoint) const noexcept {
    for (std::size_t n = 0; n < player_slot_hardpoint_.size(); ++n)
        if (player_slot_hardpoint_[n] == static_cast<std::int32_t>(hardpoint)) return static_cast<std::int32_t>(n);
    return -1;
}

void Simulation::emit_weapon_shot(std::size_t index, std::int32_t age_ticks, bool& sound_flag) {
    auto& hp = loadout_.weapons[index];
    const auto* def = find_weapon_by_id(static_cast<std::size_t>(hp.weapon_id));
    if (!def || !is_weapon_hardpoint_functional(hp, player_health_) ||
        !native_consume_weapon_round(native_damage_, index, difficulty_config_[0] != 0)) return;
    if (native_ai_bound_) native_stats_shot(mission_stats_, native_ai_, native_ai_.player); // 0x10041565
    if (native_damage_.weapons[index].ammo_rounds >= 0)
        hp.ammo_count = native_weapon_ammo_triggers(native_damage_, index);
    // FUN_10041510 still emits the final round but returns zero when ammo
    // reaches zero. FUN_10040ff0 then skips its normal heat/sound path.
    const bool depleted = native_damage_.weapons[index].ammo_rounds == 0;
    if (!depleted) {
        state_.current_heat += def->heat;
        frame_shot_heat_ += def->heat;
    }
    else { // FUN_10041510 failing ends the burst without the held-fire repeat and clears
           // the trigger latch (+0x10c bit 0), so a still-held trigger presses again.
        weapon_cycles_[index].remaining_shots = 0;
        weapon_cycles_[index].phase = NativeWeaponCycle::Phase::Streaming;
        player_weapons_.latched = false;
    }
    const float yaw = state_.heading_deg + state_.torso_twist_deg;
    const auto muzzle = pofo_muzzle(player_model_, player_animation_, hp.location,
        {state_.pos_x, state_.pos_y, state_.pos_z}, state_.heading_deg,
        state_.torso_twist_deg, state_.torso_pitch_deg, &gait_);
    if (native_projectile_pool_) {
        auto origin = aim_node(player_model_, player_animation_, {state_.pos_x, state_.pos_y, state_.pos_z},
            state_.heading_deg, state_.torso_twist_deg, state_.torso_pitch_deg, &gait_);
        origin.y += aim_height_offset();
        emit_native_projectile(*def, hp, -1, muzzle, origin, native_aim_direction(yaw, state_.torso_pitch_deg),
            player_convergence_.range.current, age_ticks, weapon_targets_[index]);
    } else {
        // Scenes without BTHG pools keep the torso-axis adapter.
        auto single = *def;
        single.volley_count = 1;
        auto salvo = spawn_weapon_salvo(single, hp, -1, muzzle, yaw,
            state_.torso_pitch_deg, weapon_targets_[index], random_);
        register_projectile(std::move(salvo.front()));
    }
    // 0x10041362: catalog +0x24 for the player (FUN_1001bfc0 in the cockpit view), skipped
    // when FUN_10041510 depleted the ammunition. FUN_10040ff0 sets its sound flag while a
    // record's +0x24 still equals the catalog volley (0x100412ae) and the next round fired
    // clears it, so a two-round pulse laser volley sounds once (the original's player holding
    // the trigger logs one PULSEBIG per 0.92 s cycle while its heat climbs by two rounds).
    // The flag is one local for the whole record walk: a record armed but not yet firing
    // leaves it set for a later record's round (Plum Wine's group volleys: the lasers' first
    // rounds wait 48 ticks, and the LRM 20 rounds in those frames sound).
    if (!depleted && sound_flag) {
        sound_flag = false;
        if (network() && index < 10) net_fired_ = static_cast<std::uint16_t>(net_fired_ | (1u << index)); // 0x10041357
    }
    else return;
    if (def->fire_sound > 0) {
        NativeSoundRequest request;
        request.kind = NativeSoundRequest::Kind::Weapon;
        request.sound = def->fire_sound;
        request.position = {state_.pos_x, state_.pos_y, state_.pos_z};
        request.player = true;
        request.location = native_weapon_location(hp.location);
        queue_sound(request);
    }
}

void Simulation::advance_weapon_cycles(std::int32_t elapsed_ticks) {
    if (state_.shutdown || !native_power_is_active(thermal_power_)) return;
    // FUN_10040ff0 walks the weapon records (+0x54) in order with one shot-sound flag, cleared
    // on entry (0x10041004); hardpoints without a record follow.
    bool sound_flag = false;
    std::vector<std::size_t> order;
    for (std::size_t n = 0; n < player_slot_hardpoint_.size(); ++n) {
        const auto h = player_slot_hardpoint_[n];
        if (h >= 0 && static_cast<std::size_t>(h) < weapon_cycles_.size()) order.push_back(static_cast<std::size_t>(h));
    }
    for (std::size_t i = 0; i < weapon_cycles_.size(); ++i)
        if (std::find(order.begin(), order.end(), i) == order.end()) order.push_back(i);
    for (const auto i : order) {
        const auto* def = find_weapon_by_id(static_cast<std::size_t>(loadout_.weapons[i].weapon_id));
        if (!def) continue;
        auto& cycle = weapon_cycles_[i];
        // FUN_10041510 copies the record clock +0x10 as it stands before each shot.
        const auto clock = static_cast<std::int32_t>(cycle.elapsed_ticks);
        // 0x100412ae: a streaming record at its catalog count (+0x24 == +0x1c) sets the flag;
        // the round that takes it marks the record's original index (+0x5c) in DAT_1008d4b0
        // for "WE" (0x10041357).
        if (cycle.phase == NativeWeaponCycle::Phase::Streaming && cycle.remaining_shots == std::max(1, def->volley_count))
            sound_flag = true;
        const auto shots = advance_native_weapon_cycle(cycle, *def, elapsed_ticks,
            native_cycle_triggers(player_weapon_controls_, player_weapons_,
                static_cast<std::size_t>(player_slot_of(i))));
        for (int shot = 0; shot < shots; ++shot)
            emit_weapon_shot(i, shot == 0 ? clock : clock + elapsed_ticks - shot * std::max(1, def->burst_interval_ticks),
                sound_flag);
        state_.weapon_cooldowns[i] = cycle.phase == NativeWeaponCycle::Phase::Cooling
            ? std::max(0.0f, def->recycle_time - static_cast<float>(cycle.elapsed_ticks)/181.0f)
            : cycle.phase == NativeWeaponCycle::Phase::Streaming
                ? cycle.remaining_shots == 0 ? def->recycle_time
                    : static_cast<float>(cycle.remaining_shots*def->burst_interval_ticks)/181.0f
                : 0.0f;
    }
}

void Simulation::set_network(bool network, std::int32_t role, const NativeGameConfig& config,
    std::int32_t player_slot, std::int32_t mech_count) {
    native_hud_.network = network;
    net_role_ = network ? role : 0;
    game_config_ = config;
    net_player_slot_ = player_slot;
    net_mech_count_ = std::clamp(mech_count, 0, static_cast<std::int32_t>(net_mechs_.size()));
    net_flow_ = {};
    net_flow_.tracked = player_slot; // FUN_1002ccc0
    net_score_ = {};
}

NativeNetFrameResult Simulation::native_frame(std::uint16_t key, CommandId command) {
    NativeNetFrameInput in;
    in.now = simulation_ticks_;
    in.network = native_hud_.network;
    in.role = net_role_;
    in.regenerate = game_config_.regenerate();
    in.player_destroyed = native_hud_.death_view;
    in.player_slot = net_player_slot_;
    const auto& self = net_mechs_[static_cast<std::size_t>(std::clamp(net_player_slot_, 0, 7))];
    in.player_name = self.name;
    in.mechs = std::span<const NativeHudInput::Mech>(net_mechs_.data(), static_cast<std::size_t>(net_mech_count_));
    in.key = key;
    in.command = command;
    in.paused = native_paused();
    auto out = native_net_frame(net_flow_, native_hud_, in);
    // 0x1003628c: in single player the key word goes to the code matcher (FUN_10035940).
    if (!in.network && key != 0)
        if (const auto cheat = cheats_.key(key)) apply_cheat(*cheat);
    for (const auto& notice : out.notices)
        hud_text_.show(notice.text, 1, notice.ticks, notice.priority, simulation_ticks_);
    if (out.chat) hud_text_.show(out.chat->echo, 1, 0x2d4, 0x32, simulation_ticks_); // FUN_10035ed0 echo.
    if (out.respawn) {
        respawn_player();
        if (control_record_) { // DAT_1008de32/35/48: pilot tilt/pan and zoom resets.
            control_record_->set_b(native_control::kPilotTiltReset, 1);
            control_record_->set_b(native_control::kPilotPanReset, 1);
            control_record_->set_b(native_control::kZoomFactorReset, 1);
        }
    }
    if (out.main_menu) native_overlay_open(native_overlays_,4);
    if (in.player_destroyed && net_flow_.advance) {
        native_hud_.camera.tracked=net_flow_.tracked;
        native_hud_.camera.subject=net_flow_.tracked;
    }
    if (out.command) dispatch_command(*out.command);
    update_pause(key);
    return out;
}

void Simulation::update_pause(std::uint16_t key) {
    // FUN_10009f10 after FUN_100360a0: PAUSE_GAME (DAT_1017f10c) or the main menu pauses the
    // timer (DAT_1017f108); with the request pending, any key unpauses (FUN_10035010: sound
    // 0xf1 at 0x32). Network play and an open menu drop the request.
    const bool menu = native_overlay_status(native_overlays_, 4) != 0;
    const auto sound = [&](std::int32_t id, std::int32_t volume) {
        NativeSoundRequest request;
        request.sound = id;
        request.volume = volume;
        request.draws_rate = true; // Both draw FUN_10031a50 first.
        queue_sound(request);
    };
    if (pause_requested_) {
        if (paused_ && key != 0) {
            sound(0xf1, 0x32);
            pause_requested_ = false;
        } else if (native_hud_.network || menu) {
            pause_requested_ = false;
        }
    }
    if (!menu && !pause_requested_) {
        paused_ = false;
    } else if (!paused_ && !native_hud_.network) {
        if (pause_requested_) sound(0xc6, 100); // FUN_10034ff0
        paused_ = true;
    }
}

void Simulation::respawn_player() {
    loadout_ = spawn_loadout_;
    const auto projectiles = std::move(state_.projectiles);
    state_ = MechSimState{};
    state_.projectiles = projectiles;
    state_.pos_x = spawn_pose_[0];
    state_.pos_y = spawn_pose_[1];
    state_.pos_z = spawn_pose_[2];
    state_.heading_deg = spawn_pose_[3];
    state_.jump = initialize_native_jump(loadout_.jump_jets, static_cast<float>(loadout_.walk_mp));
    state_.weapon_cooldowns.assign(loadout_.weapons.size(), 0.0f);
    thermal_power_ = {};
    thermal_heat_last_ = 0.0f;
    thermal_power_.startup_requested = mission_power_up_; // FUN_10019460 (0x1001954c): +0xa0 = 0.
    state_.power_phase = native_power_phase(thermal_power_); // The first frame sees +0xa0 = 0.
    masc_ = {};
    leg_center_ = {};
    cooling_damage_delta_ = 0;
    override_requested_ = false;
    yaw_rate_deg_ = throttle_ = throttle_target_ = speed_target_ = yaw_target_ = 0.0f;
    torso_yaw_target_ = torso_pitch_target_ = 0.0f;
    self_destruct_deadline_.reset();
    weapon_cycles_.assign(loadout_.weapons.size(), {});
    weapon_targets_.assign(loadout_.weapons.size(), {});
    player_weapons_ = {};
    player_weapon_controls_ = {};
    pending_victim_heat_ = 0.0f;
    player_health_.init_from_loadout(loadout_);
    native_damage_ = initialize_native_damage(loadout_);
    player_health_.write_native_health(native_damage_);
    scale_player_armor();
    native_hud_restart_player(native_hud_);
    // FUN_1000bd10's mover reset (+0x80 |= 0x10, targets -1, +0x8c timer 0) is the fresh MechSimState.
    // FUN_100238a0 rebuilds the mover from its variant-0 model; undo the wreck parts. A wreck
    // that flew apart gets its nodes back (the original builds new ones; its flying pieces
    // stay until they expire, which the port ends here).
    if (bound_scene_ && player_shattered_) {
        for (const auto& saved : player_shatter_snapshot_) {
            for (std::size_t c = 0; c < chunks_.size(); ++c)
                if (chunks_[c].active && chunks_[c].object_id == saved.id) remove_chunk(c);
            for (auto& object : bound_scene_->objects)
                if (object.id == saved.id) { object = saved; native_scene_relink(*bound_scene_, object); }
            std::erase(detached_parts_, std::pair{std::int32_t{-1}, static_cast<std::int32_t>(saved.raw_id)});
        }
    }
    player_shattered_ = false;
    player_shatter_snapshot_.clear();
    if (bound_scene_ && player_scene_root_ >= 0 && player_wreck_shown_) {
        apply_wreck_subtree(*bound_scene_, player_scene_root_, player_model_);
        player_wreck_shown_ = false;
    }
}

NativeNetMechState Simulation::network_state() const {
    NativeNetMechState s;
    const auto fixed = [](float v) { return static_cast<std::int32_t>(std::clamp(v * 65536.0f, -2.1e9f, 2.1e9f)); };
    s.slot = static_cast<std::uint8_t>(net_player_slot_);
    s.target = static_cast<std::int16_t>(native_hud_input().target);
    s.attacker = -1;
    s.flags = static_cast<std::uint16_t>((self_destruct_deadline_ ? 7 : static_cast<std::int32_t>(state_.power_phase)) & 0xf);
    if (hud_reverse_) s.flags |= 0x10;
    for (std::size_t z = 0; z < native_damage_.zones.size() && z < 8; ++z) {
        s.front[z] = fixed(native_damage_.zones[z].front_armor);
        s.internal[z] = fixed(native_damage_.zones[z].internal_structure);
        if (z >= 1 && z <= 3) s.rear[z - 1] = fixed(native_damage_.zones[z].rear_armor);
    }
    s.tick = simulation_ticks_;
    s.position = {static_cast<std::int32_t>(state_.pos_x), static_cast<std::int32_t>(state_.pos_y),
        static_cast<std::int32_t>(state_.pos_z)};
    s.orientation = {fixed(state_.torso_pitch_deg), fixed(state_.heading_deg), 0};
    // +0x71..+0x81: speed (+0x2c, world units/tick), throttle (+0x4c), leg yaw target (+0x38),
    // torso azimuth (+0x08) and elevation (+0x18) targets.
    s.mover = {fixed(state_.current_speed / kMovementTicksPerSecond), fixed(throttle_), fixed(yaw_target_),
        fixed(torso_yaw_target_), fixed(torso_pitch_target_)};
    s.flags = static_cast<std::uint16_t>(s.flags | net_jet_flags_); // Control +0x1d..+0x21
    return s;
}

std::int32_t Simulation::remote_unit(std::int32_t slot) const noexcept {
    return slot >= 0 && slot < 8 ? remote_units_[static_cast<std::size_t>(slot)] : -1;
}

bool Simulation::apply_remote_state(std::int32_t slot, const NativeNetMechState& s) {
    const auto index = remote_unit(slot);
    if (index < 0 || static_cast<std::int32_t>(s.slot) == net_player_slot_) return false;
    auto& last = remote_ticks_[static_cast<std::size_t>(slot)];
    if (!(static_cast<std::int32_t>(last) < static_cast<std::int32_t>(s.tick))) return false; // DAT_1008df80
    last = static_cast<std::int32_t>(s.tick);
    auto& unit = ai_.units()[static_cast<std::size_t>(index)];
    const auto unfixed = [](std::int32_t v) { return static_cast<float>(v) * 1.5258789e-05f; };
    NativeAiMover* mover = native_ai_bound_ && static_cast<std::size_t>(index) < unit_mover_.size()
        ? &native_ai_.movers[static_cast<std::size_t>(unit_mover_[static_cast<std::size_t>(index)])] : nullptr;
    // +3 target (+0xdc); with flag 0x400 a GT target is designated with the sender's team bit.
    const auto target = static_cast<std::uint16_t>(s.target);
    if (mover) mover->current = target;
    if (((target >> 8) & 0xf) == 4 && (s.flags & 0x400) && native_ai_bound_ && mover) {
        const auto object = static_cast<std::size_t>(target & 0xff);
        if (object < native_ai_.objects.size()) {
            native_ai_.objects[object].designated = true;
            native_ai_.objects[object].designated_by = static_cast<std::uint16_t>(
                native_ai_.objects[object].designated_by | (1u << (static_cast<unsigned>(mover->team) & 0x1f)));
        }
    }
    unit.remote_attacker = s.attacker; // +0x114
    // +0x59 position and +0x65 orientation onto the object (FUN_1000fec0, FUN_1000ffe0).
    unit.position = {static_cast<float>(s.position[0]), static_cast<float>(s.position[1]),
        static_cast<float>(s.position[2])};
    unit.heading_deg = unfixed(s.orientation[1]);
    // +0x71..+0x81: speed [0xa]/[0xb] (world units/tick), throttle [0x12]/[0x13], leg yaw
    // target [0xe], torso azimuth [2] and elevation [6] targets. FUN_100196a0 never moves
    // a remote mover's ramps, so only the targets and these currents change.
    unit.current_speed = unit.target_speed = unfixed(s.mover[0]) * kMovementTicksPerSecond;
    unit.smoothed_throttle = unit.throttle_target = unfixed(s.mover[1]);
    unit.target_yaw_rate = unfixed(s.mover[2]);
    const auto flags = s.flags;
    unit.damage.power_state = flags & 0xf; // [0x28]
    unit.remote_lock = (flags & 0x800) != 0;
    unit.remote_reverse = (flags & 0x10) != 0;
    unit.jump_held = (flags & 0x20) != 0;
    unit.jet_left = (flags & 0x40) != 0;
    unit.jet_right = (flags & 0x80) != 0;
    unit.jet_forward = (flags & 0x100) != 0;
    unit.jet_backward = (flags & 0x200) != 0;
    // Zones: armor and structure, the damage level (FUN_10010460) and zone destruction.
    const float armor_divisor = native_armor_scales(difficulty_config_[5]).player; // DAT_10180344
    for (std::size_t z = 0; z < 8 && z < unit.damage.zones.size(); ++z) {
        auto& zone = unit.damage.zones[z];
        zone.front_armor = unfixed(s.front[z]);
        zone.internal_structure = unfixed(s.internal[z]);
        std::int32_t rear_level = 0, front_level = 0;
        if (z >= 1 && z <= 3) {
            zone.rear_armor = unfixed(s.rear[z - 1]);
            if (const auto capacity = (zone.flags >> 4) & 0xfu)
                rear_level = 15 - static_cast<std::int32_t>(3.0f * (zone.rear_armor / armor_divisor + zone.internal_structure) /
                    static_cast<float>(capacity));
        }
        if (const auto capacity = zone.flags & 0xfu)
            front_level = 15 - static_cast<std::int32_t>(3.0f * (zone.front_armor / armor_divisor + zone.internal_structure) /
                static_cast<float>(capacity));
        detach_zones(index, {}, static_cast<std::int16_t>(z + 1), std::max(rear_level, front_level));
        if (zone.internal_structure < 1e-7f && !(zone.flags & 0x2000u)) {
            NativeDamageContext context;
            context.player = false;
            context.victim_id = part_owner_npc(static_cast<std::size_t>(index));
            context.attacker_id = -2;
            const auto result = native_destroy_zone(unit.damage, static_cast<std::uint16_t>(z + 1), random_, context);
            damage_events_.insert(damage_events_.end(), result.events.begin(), result.events.end());
            detach_zones(index, result.events);
        }
    }
    unit.damage.power_state = flags & 0xf; // Zone destruction does not override the sender.
    unit.health.read_native_health(unit.damage);
    // Power state 4 or 5 destroys the mover once (FUN_10016690); the kill credit and notice
    // are the net layer's (NativeNetGame::receive_state).
    const auto power = flags & 0xf;
    if (power == 4 || power == 5) {
        if (!unit.remote_destroyed) {
            NativeDamageContext context;
            context.player = false;
            context.victim_id = part_owner_npc(static_cast<std::size_t>(index));
            context.attacker_id = -2;
            const auto result = native_destroy_mech(unit.damage, context);
            damage_events_.insert(damage_events_.end(), result.events.begin(), result.events.end());
            detach_zones(index, result.events);
            unit.damage.power_state = power;
            unit.health.read_native_health(unit.damage);
            report_npc_destroyed(static_cast<std::size_t>(index));
            unit.remote_destroyed = true;
        }
    } else if (unit.remote_destroyed) {
        respawn_remote(slot);
        unit.damage.power_state = power;
    }
    return true;
}

void Simulation::respawn_remote(std::int32_t slot) {
    const auto index = remote_unit(slot);
    if (index < 0) return;
    auto& unit = ai_.units()[static_cast<std::size_t>(index)];
    // FUN_100238a0: ramps and controls cleared, records reloaded, the variant-0 model, target
    // 0x1000, and the mover reinitialised (FUN_10019460: power state 0).
    unit.current_speed = unit.target_speed = unit.target_yaw_rate = unit.yaw_rate = 0.0f;
    unit.smoothed_throttle = unit.throttle_target = 0.0f;
    unit.torso_twist_deg = 0.0f;
    unit.jump_held = unit.jet_left = unit.jet_right = unit.jet_forward = unit.jet_backward = false;
    unit.remote_reverse = false;
    unit.damage = initialize_native_damage(unit.loadout);
    unit.damage.power_state = 0;
    unit.health.init_from_loadout(unit.loadout);
    unit.health.write_native_health(unit.damage);
    scale_unit_armor(static_cast<std::size_t>(index));
    unit.behavior = AiBehaviorState::Attack;
    unit.remote_destroyed = false;
    if (native_ai_bound_ && static_cast<std::size_t>(index) < unit_mover_.size())
        native_ai_.movers[static_cast<std::size_t>(unit_mover_[static_cast<std::size_t>(index)])].current = 0x1000;
    if (bound_scene_ && static_cast<std::size_t>(index) < npc_models_.size() && npc_models_[static_cast<std::size_t>(index)].wreck_shown &&
        unit.scene_root_id >= 0) {
        apply_wreck_subtree(*bound_scene_, unit.scene_root_id, npc_models_[static_cast<std::size_t>(index)].scene);
        npc_models_[static_cast<std::size_t>(index)].wreck_shown = false;
    }
}

void Simulation::fire_remote_weapons(std::int32_t slot, std::uint16_t fired) {
    const auto index = remote_unit(slot);
    if (index < 0 || static_cast<std::size_t>(index) >= npc_weapon_slots_.size()) return;
    auto& slots = npc_weapon_slots_[static_cast<std::size_t>(index)];
    // FUN_10041bf0: every named record not destroyed (+8 != -1) starts its volley (+8 = 2,
    // +0x10 = 0, +0x24 = the catalog's shots), whatever its cycle state.
    for (std::size_t w = 0; w < 10 && w < slots.size(); ++w) {
        if (!(fired & (1u << w)) || !slots[w].weapon) continue;
        if (w < ai_.units()[static_cast<std::size_t>(index)].damage.weapons.size() &&
            !ai_.units()[static_cast<std::size_t>(index)].damage.weapons[w].enabled) continue;
        slots[w].cycle.phase = NativeWeaponCycle::Phase::Streaming;
        slots[w].cycle.remaining_shots = std::max(1, slots[w].weapon->volley_count);
        slots[w].cycle.elapsed_ticks = 0;
        // +0x18/+0x1c: a guided weapon takes the mover's target while +0x10c & 0x80 is set.
        npc_slot_locked_[static_cast<std::size_t>(index)][w] =
            slots[w].weapon->is_guided && ai_.units()[static_cast<std::size_t>(index)].remote_lock;
        if (native_ai_bound_ && static_cast<std::size_t>(index) < unit_mover_.size())
            npc_shot_target_[static_cast<std::size_t>(index)][w] =
                native_ai_.movers[static_cast<std::size_t>(unit_mover_[static_cast<std::size_t>(index)])].current;
    }
}

void Simulation::apply_remote_collision(std::int32_t slot, const std::array<std::int32_t, 6>& values) {
    const auto index = remote_unit(slot);
    if (index < 0 || slot == net_player_slot_) return;
    auto& unit = ai_.units()[static_cast<std::size_t>(index)];
    const auto unfixed = [](std::int32_t v) { return static_cast<float>(v) * 1.5258789e-05f; };
    // FUN_10033f60: DAT_1017f7a0..a8 takes the contact normal; the sender's mover +0x100..+0x108
    // its velocity.
    const math::Vec3 normal{unfixed(values[0]), unfixed(values[1]), unfixed(values[2])};
    unit.native_proposed_velocity = {unfixed(values[3]), unfixed(values[4]), unfixed(values[5])};
    const auto speed = std::min(static_cast<float>(native_approximate_length(unit.native_proposed_velocity)),
                                23.020258f); // 0x1017b8ac
    NativeSoundRequest request; // FUN_10031960(0xf0, ftol(speed * 200 / 150 / 6.516), 0x40, 5, 0x32)
    request.sound = 0xf0;
    request.volume = static_cast<std::int32_t>(speed * 200.0f / 150.0f / 6.516f);
    request.pan = 0x40;
    request.priority = 0x32;
    queue_sound(request);
    // FUN_1000c8d0(player mover, sender mover) with this contact normal.
    NativeCollisionDamageContext context;
    context.collision_damage_enabled = difficulty_config_[3] != 0;
    context.remote_authority = network();
    context.leg_heading_deg = state_.heading_deg;
    context.torso_twist_deg = state_.torso_twist_deg;
    context.tonnage = static_cast<std::int32_t>(loadout_.tonnage);
    NativeCollisionOtherMover other;
    other.id = index;
    other.tonnage = static_cast<std::int32_t>(unit.loadout.tonnage);
    other.native_velocity = unit.native_proposed_velocity;
    apply_collision_effects(-1, native_mover_collision_effects(state_.native_proposed_velocity, other, normal, context));
}

void Simulation::contact_effects(std::int32_t unit_index, const NpcMechUnit::Contact& contact) {
    const bool player = unit_index < 0;
    auto& units = ai_.units();
    if (!player && static_cast<std::size_t>(unit_index) >= units.size()) return;
    const auto bits = [](float f) { return std::bit_cast<std::int32_t>(f); };
    const auto speed = static_cast<float>(native_approximate_length(contact.velocity)); // FUN_1002f390
    constexpr float kThreshold = 3.0693676f; // 0x1017b38c, as FUN_1000c8d0's
    constexpr float kLoudest = 23.020258f;   // 0x41b8297d
    // The other mover: the player (collision id), or a unit by id.
    std::int32_t other_unit = -1;
    bool other_player = false;
    if (contact.mover) {
        if (contact.id == collision_self_id_ && !player) other_player = true;
        else for (std::size_t u = 0; u < units.size(); ++u)
            if (static_cast<std::int32_t>(units[u].unit_id) == contact.id) other_unit = static_cast<std::int32_t>(u);
    }
    const auto play = [&](std::int32_t sound, float volume) { // FUN_10031960(id, volume, 0x40, 5, 0x32)
        NativeSoundRequest request;
        request.sound = sound;
        request.volume = static_cast<std::int32_t>(volume);
        request.pan = 0x40;
        request.priority = 0x32;
        queue_sound(request);
    };
    const auto send_co = [&] { // 0x10019f3d / 0x1001a09c: FUN_10033e50(slot of the other mover).
        if (!player || other_unit < 0 || units[static_cast<std::size_t>(other_unit)].remote_slot < 0) return;
        const auto fixed = [](float v) { return static_cast<std::int32_t>(std::clamp(v * 65536.0f, -2.1e9f, 2.1e9f)); };
        pending_collision_packets_.push_back({units[static_cast<std::size_t>(other_unit)].remote_slot,
            {fixed(contact.normal.x), fixed(contact.normal.y), fixed(contact.normal.z),
             fixed(contact.velocity.x), fixed(contact.velocity.y), fixed(contact.velocity.z)}});
    };
    const bool cockpit = sound_listener_.cockpit; // DAT_10182988
    // 0x10019eea: in a network game a steep contact with a mover only sends "CO" and plays
    // 0xf0; the receiver works out the damage.
    if (network() && bits(contact.normal.y) <= 0x3f5db22d && contact.mover) {
        send_co();
        if (player && cockpit && !collision_sound_latch_) {
            collision_sound_latch_ = true;
            if (speed > kThreshold) play(0xf0, std::min(speed, kLoudest) * 0.20462452f);
        }
        return;
    }
    // 0x10019fe0: a walkable normal within the ground gap is step support.
    if (bits(contact.normal.y) > 0x3f350481 && bits(contact.gap) < 0x447a0000 &&
        std::bit_cast<std::uint32_t>(contact.gap) < 0xc61c4000u) return;
    const NativeStaticObstacle* obstacle = nullptr;
    if (!contact.mover)
        for (const auto& o : native_static_obstacles_) if (o.object_id == contact.id) obstacle = &o;
    if (player && cockpit && !collision_sound_latch_) {
        collision_sound_latch_ = true;
        if (speed > kThreshold) {
            std::int32_t sound = 0xe5;
            if (contact.mover) {
                if (network()) send_co();
                sound = 0xf0;
            } else if (obstacle && (obstacle->flags & 0x200u)) sound = 0xc8;
            play(sound, (speed > kLoudest ? 1.0f : speed * 0.04344f) * 200.0f);
            // FUN_1001c450 with the contact normal.
            const auto impulse = native_physics_camera_impulse(contact.normal,
                hit_camera_impulse_.requested || native_hud_.camera.script.active);
            if (impulse.requested) hit_camera_impulse_ = impulse;
        }
    }
    // 0x1001a11a: FUN_1000c8d0 against a mover, else FUN_1000cb30 against the obstacle.
    NativeCollisionDamageContext context;
    context.collision_damage_enabled = difficulty_config_[3] != 0;
    context.remote_authority = network();
    if (player) {
        context.leg_heading_deg = state_.heading_deg;
        context.torso_twist_deg = state_.torso_twist_deg;
        context.tonnage = static_cast<std::int32_t>(loadout_.tonnage);
    } else {
        const auto& unit = units[static_cast<std::size_t>(unit_index)];
        context.leg_heading_deg = unit.heading_deg;
        context.torso_twist_deg = unit.torso_twist_deg;
        context.tonnage = static_cast<std::int32_t>(unit.loadout.tonnage);
    }
    NativePhysicsEffectResult effects;
    if (contact.mover) {
        if (!other_player && other_unit < 0) return;
        NativeCollisionOtherMover other;
        other.id = other_player ? -1 : other_unit; // The damage attacker, in the unit convention.
        if (other_player) {
            other.tonnage = static_cast<std::int32_t>(loadout_.tonnage);
            other.native_velocity = state_.native_proposed_velocity;
        } else {
            const auto& unit = units[static_cast<std::size_t>(other_unit)];
            other.tonnage = static_cast<std::int32_t>(unit.loadout.tonnage);
            other.native_velocity = unit.native_proposed_velocity;
        }
        effects = native_mover_collision_effects(contact.velocity, other, contact.normal, context);
    } else {
        std::optional<NativeCollisionObstacle> described;
        if (obstacle) described = NativeCollisionObstacle{static_cast<std::uint16_t>(obstacle->flags),
            static_cast<std::uint16_t>(obstacle->object_id), obstacle->center};
        effects = native_static_collision_effects(contact.velocity, contact.normal, context, described);
    }
    apply_collision_effects(unit_index, effects);
}

void Simulation::apply_collision_effects(std::int32_t unit_index, const NativePhysicsEffectResult& effects) {
    for (const auto& packet : effects.damage) {
        if (unit_index < 0) {
            sync_native_damage_input();
            auto context = damage_context_;
            context.attacker_id = packet.attacker_id;
            apply_native_damage_result(native_apply_damage(native_damage_, packet.zone, packet.damage, random_, context),
                packet.attacker_id >= -1 ? attacker_mover(packet.attacker_id) : -2);
        } else {
            auto& unit = ai_.units()[static_cast<std::size_t>(unit_index)];
            NativeDamageContext context;
            context.player = false;
            context.victim_id = part_owner_npc(static_cast<std::size_t>(unit_index));
            context.attacker_id = packet.attacker_id;
            const auto result = native_apply_damage(unit.damage, packet.zone, packet.damage, random_, context);
            if (static const bool trace = std::getenv("MW2_COLLISION_TRACE") != nullptr; trace)
                std::fprintf(stderr, "collision damage tick=%lld unit=%d zone=%d damage=%.2f attacker=%d destroyed=%d\n",
                    static_cast<long long>(simulation_ticks_), unit_index, packet.zone, static_cast<double>(packet.damage),
                    packet.attacker_id, result.destroyed ? 1 : 0);
            damage_events_.insert(damage_events_.end(), result.events.begin(), result.events.end());
            if (result.destroyed)
                record_mover_destroyed(attacker_mover(unit_index), attacker_mover(packet.attacker_id), false);
            detach_zones(unit_index, result.events, result.level_zone, result.level);
            unit.health.read_native_health(unit.damage);
            if (result.destroyed) report_npc_destroyed(static_cast<std::size_t>(unit_index));
        }
    }
    for (const auto& effect : effects.effects) {
        switch (effect.kind) {
        case NativePhysicsEffectKind::VisualEffect:
            spawn_native_hit_effects(static_cast<std::uint32_t>(effect.id), effect.position, effect.position, -2);
            break;
        case NativePhysicsEffectKind::ObstacleDamage: // FUN_10044350 on the touched object.
            if (bound_scene_ && building_collider_.damage_ground_target(effect.id, effect.damage, bound_scene_)) {
                ground_target_destroyed(effect.id);
                mission_.complete_objective(effect.id);
            }
            break;
        case NativePhysicsEffectKind::RemoveObstacle:
            if (bound_scene_ && building_collider_.destroy_ground_target(effect.id, bound_scene_)) {
                ground_target_destroyed(effect.id);
                mission_.complete_objective(effect.id);
            }
            break;
        case NativePhysicsEffectKind::PositionalSound: {
            NativeSoundRequest request;
            request.kind = NativeSoundRequest::Kind::Positional;
            request.sound = effect.id;
            request.position = effect.position;
            queue_sound(request);
            break;
        }
        }
    }
}

void Simulation::register_projectile(CombatProjectile projectile) {
    if(bound_scene_ && native_projectile_pool_) {
        const auto* weapon=find_weapon_by_id(projectile.weapon_id);
        for(std::size_t slot=0;weapon && slot<bound_scene_->projectile_slots.size();++slot) {
            const auto& candidate=bound_scene_->projectile_slots[slot];
            if(candidate.kind!=weapon->projectile_kind || candidate.object_id<0) continue;
            const SceneObject* model=nullptr;
            for(const auto* list:{&bound_scene_->objects,&bound_scene_->effect_templates})
                for(const auto& object:*list) if(object.id==candidate.object_id) model=&object;
            if(!model || model->meshes.empty() || model->meshes.front().vertices.empty()) continue;
            const auto used=std::any_of(combat_projectiles_.begin(),combat_projectiles_.end(),
                [slot](const auto& shot){return shot.active && shot.native_model_slot==slot;});
            if(used) continue;
            projectile.native_model_slot=slot;
            projectile.model_object_id=candidate.object_id;
            break;
        }
    }
    projectile.identity=next_projectile_identity_++;
    if(bound_scene_) {
        projectile.render_relink=bound_scene_->render_relink_clock+1;
        bound_scene_->render_relink_clock+=bound_scene_->effect_templates.size()+1;
    }
    last_projectile_identity_=projectile.identity;
    combat_projectiles_.push_back(std::move(projectile));
}

void Simulation::track_latest_ordnance() {
    // FUN_10044130 tests the latest allocation, rather than searching
    // backwards for an older player shot when an NPC fired last.
    const auto shot=std::find_if(combat_projectiles_.begin(),combat_projectiles_.end(),
        [this](const auto& p){return p.identity==last_projectile_identity_;});
    tracked_projectile_identity_=shot!=combat_projectiles_.end() && shot->active && shot->shooter_id<0
        ?shot->identity:0;
}

std::optional<NativeCameraRecord> Simulation::native_ordnance_camera() const {
    if(!tracked_projectile_identity_) return std::nullopt;
    for(const auto& shot:combat_projectiles_)
        if(shot.identity==tracked_projectile_identity_ && shot.active)
            // FUN_100427b0 writes position, velocity bearing, zero pitch/roll, focal 1.
            return NativeCameraRecord{shot.position,native_heading_degrees(shot.velocity.x,shot.velocity.z),0,0,1};
    return std::nullopt; // FUN_100440e0: the tracked slot has ended.
}

NativeCameraInput Simulation::native_camera_input(const NativeCameraPose& eye, std::int64_t elapsed) const {
    NativeCameraInput in;
    in.now = simulation_ticks_;
    in.elapsed = static_cast<std::int32_t>(elapsed);
    in.destroyed = native_hud_.death_view;
    in.net_tracking = net_flow_.advance;
    in.ordnance = native_ordnance_camera();
    in.clearance = static_cast<float>(physics_.ground_clearance);
    const bool bound = native_ai_bound_ && native_ai_.player >= 0 &&
        static_cast<std::size_t>(native_ai_.player) < native_ai_.movers.size();
    in.player_slot = bound ? native_ai_.player : 0;
    in.mech_count = bound ? static_cast<std::int32_t>(native_ai_.movers.size()) : 1;
    in.radius = static_cast<float>(physics_.collision_radius); // Mover +0xe8 (MGDF); slot 0 is the player here.
    // FUN_1002d240: the player's eye (the EYEO node); another mover has no eye node, so its
    // position (+0x50..) and heading (+0x60) are used.
    in.pose = [this, eye, slot = in.player_slot, bound](std::int32_t s) -> std::optional<NativeCameraPose> {
        if (s == slot) return eye;
        if (!bound || s < 0 || static_cast<std::size_t>(s) >= native_ai_.movers.size()) return std::nullopt;
        const auto& m = native_ai_.movers[static_cast<std::size_t>(s)];
        return NativeCameraPose{m.position, 0.0f, m.heading_deg, 0.0f};
    };
    in.ground = [this](const math::Vec3& at) {
        const auto g = terrain_collider_.sample_height(at.x, at.z, at.y);
        return g.hit ? g.ground_y : 0.0f;
    };
    return in;
}

void Simulation::update_native_camera(const NativeCameraPose& eye,std::int64_t elapsed) {
    // FUN_10011c80 case 5 (0x10011ea0): instrument 2's ordnance view picks the latest shot
    // when none is tracked, each frame it is drawn.
    if(native_hud_.damage_mode==5 && !native_ordnance_camera()) track_latest_ordnance();
    auto& view=native_hud_.camera;
    if(hit_camera_impulse_.requested && view.frame_mode==0 && view.mode==0) {
        (void)native_camera_impulse(view,hit_camera_impulse_,eye,simulation_ticks_);
        hit_camera_impulse_={};
    }
    auto in=native_camera_input(eye,elapsed);
    if(control_record_) { // FUN_1002cde0 reads and writes the control record directly.
        namespace c=native_control;
        const auto& r=*control_record_;
        view.look_pitch=r.f(c::kPilotTilt);
        view.look_yaw=r.f(c::kPilotPan);
        view.zoom_factor=r.f(c::kZoomFactor);
        for(std::uint16_t g=0;g<4;++g) in.glance[g]=r.b(static_cast<std::uint16_t>(c::kGlanceLeft+g))!=0;
        in.eyepoint_tilt=r.f(c::kEyepointTilt);
        in.eyepoint_pan=r.f(c::kEyepointPan);
        in.eyepoint_slide=r.f(c::kEyepointSlide);
        in.track_distance=r.f(c::kTrackDistance);
        in.track_height=r.f(c::kTrackHeight);
    }
    native_camera_frame(view,in);
    if(control_record_) {
        namespace c=native_control;
        control_record_->set_f(c::kPilotTilt,view.look_pitch);
        control_record_->set_f(c::kPilotPan,view.look_yaw);
        control_record_->set_f(c::kZoomFactor,view.zoom_factor);
    }
}

NativeMenuAction Simulation::apply_menu_action() {
    native_effects_.allow_three_nearby=native_overlays_.engine[static_cast<std::size_t>(NativeMenuSetting::DisplayDetail)]!=0;
    if(bound_scene_) {
        bound_scene_->explosion_chunks=native_overlays_.engine[static_cast<std::size_t>(NativeMenuSetting::ExplosionChunks)]!=0;
        bound_scene_->physical_slot_available=std::any_of(native_effects_.debris.begin(),native_effects_.debris.end(),
            [](const auto& entry){return !entry.active;});
    }
    damage_context_.ammo_explosion_is_fatal=native_overlays_.engine[static_cast<std::size_t>(NativeMenuSetting::AutoEject)]!=0;
    const bool enhanced=native_overlays_.engine[static_cast<std::size_t>(NativeMenuSetting::ImageEnhancement)]!=0;
    if(enhanced && !image_enhancement_) (void)messages_.push_message(0x1b,1,simulation_ticks_);
    if(enhanced!=image_enhancement_) xray_=false; // The setting overwrites DAT_1018251c's 2.
    image_enhancement_=enhanced;
    for(const auto& command:native_overlays_.commands) {
        if(!native_ai_bound_) continue;
        if(!command.formation) {
            (void)native_ai_player_order(native_ai_,command.point,static_cast<std::int16_t>(command.value));
        } else if(bound_scene_ && command.value>=0 && command.value<32 &&
            static_cast<std::size_t>(command.value)<bound_scene_->formations.size()) {
            auto& player=native_ai_.movers[static_cast<std::size_t>(native_ai_.player)];
            auto& team=native_ai_.teams[static_cast<std::size_t>(player.team)];
            const auto& form=bound_scene_->formations[static_cast<std::size_t>(command.value)];
            team.formation=command.value;
            team.formation_x={};team.formation_z={};team.formation_angle={};
            for(std::size_t k=0;k<form.slots.size() && k<8;++k) {
                team.formation_x[k]=form.slots[k].offset_x;
                team.formation_z[k]=form.slots[k].offset_z;
                team.formation_angle[k]=form.slots[k].angle_deg;
            }
            // FUN_10030640 records at DAT_10183050 (prefix) and +0x0c.
            static constexpr std::array<NativeMessageRecord,6> formations{{
                {79,"echelon left"},{81,"echelon right"},{82,"line abreast"},
                {83,"line astern"},{86,"vee form"},{87,"wedge"}}};
            if(command.value<6) (void)messages_.push(NativeMessageRecord{11,"Formation change to"},
                formations[static_cast<std::size_t>(command.value)],simulation_ticks_);
        }
    }
    native_overlays_.commands.clear();
    const auto action = std::exchange(native_overlays_.action, NativeMenuAction::None);
    if (action == NativeMenuAction::AbortMission) {
        // FUN_10061930 clears DAT_1017ee04, then FUN_100178f0(player,1)
        // enters phase 5 and still calls FUN_10016690 for destruction bookkeeping.
        if (thermal_power_.terminal_state != 4 && thermal_power_.terminal_state != 5) {
            sync_native_damage_input();
            native_damage_.power_state=5;
            auto context=damage_context_;context.player=true;context.cockpit_critical_is_fatal=false;
            context.victim_id=part_owner_player();context.attacker_id=-1;
            apply_native_damage_result(native_destroy_mech(native_damage_,context),native_ai_bound_?native_ai_.player:-1,true);
            NativeSoundRequest request; request.sound=0xc5; queue_sound(request);
        }
    } else if (action == NativeMenuAction::FleeToWindows) {
        exit_requested_ = true; // 0x10061990: DAT_10195ae0 = 1, read by FUN_100360a0.
    }
    return action;
}

void Simulation::refresh_native_menu() {
    native_overlays_.command_context_bound=true;
    native_overlays_.command_available.fill(false);
    native_overlays_.lance_members=0;
    native_overlays_.command_status.fill("None ");
    native_overlays_.formation_status.clear();
    if(!native_ai_bound_ || !bound_scene_) return;
    const auto& player=native_ai_.movers[static_cast<std::size_t>(native_ai_.player)];
    const auto& team=native_ai_.teams[static_cast<std::size_t>(player.team)];
    native_overlays_.lance_members=static_cast<std::int32_t>(team.members.size());
    if(team.formation>=0 && static_cast<std::size_t>(team.formation)<bound_scene_->formations.size())
        native_overlays_.formation_status=bound_scene_->formations[static_cast<std::size_t>(team.formation)].name;
    // FUN_10061be0 returns state+1; DAT_10194cd8 supplies these labels.
    static constexpr std::array<std::string_view,14> states{"None ","Idle ","Avoiding ","Targeting ",
        "Engaging ","Disengaging ","In Formation ","Reconning ","Defending ","En Route ",
        "Disengaging ","Silent ","Shutdown ","Destroyed "};
    for(std::size_t point=0;point<native_overlays_.command_status.size();++point) {
        const auto id=native_ai_command_point(native_ai_,static_cast<int>(point));
        native_overlays_.command_available[point]=id>=0 &&
            native_ai_.movers[static_cast<std::size_t>(id)].state!=kAiInactiveState;
        if(id>=0) native_overlays_.command_status[point]=states[std::min<std::size_t>(
            native_ai_.movers[static_cast<std::size_t>(id)].state+1,states.size()-1)];
    }
}

void Simulation::update_render_representations(math::Vec3 eye,float camera_scale,bool internal_camera) {
    if(!bound_scene_)return;
    for(auto& mover:bound_scene_->mover_representations) {
        mover.destroyed=mover.root==player_scene_root_?player_health_.is_destroyed():false;
        for(const auto& unit:ai_.units())if(unit.scene_root_id==mover.root)mover.destroyed=!unit.is_alive();
    }
    apply_mover_representations(*bound_scene_,eye,camera_scale,player_scene_root_,internal_camera);
}

void Simulation::queue_jet_sound(bool player, std::int32_t fuel, std::int32_t elapsed, math::Vec3 position) {
    // FUN_1001c2c0 from the thrust branch: the player's fuel (+0xc0) crossing below 450
    // ticks this update plays the cockpit warning 0xde, otherwise every thrusting update
    // plays the jets (0xdf) at the attachment, halved with DAT_10182988.
    if (player && fuel < 0x1c4 && 0x1c4 < fuel + elapsed) {
        NativeSoundRequest warning;
        warning.sound = 0xde;
        warning.priority = 0x32;
        queue_sound(warning);
        return;
    }
    NativeSoundRequest jets;
    jets.kind = NativeSoundRequest::Kind::Positional;
    jets.sound = 0xdf;
    jets.position = position;
    queue_sound(jets);
}

void Simulation::queue_lock_warning(const NativeNpcCombatState& state) {
    // 0x100236e1: a guided weapon chosen against the player (+0x14e == player | 0x200)
    // plays the ENEMYFIR cockpit warning, FUN_10031960(0x6f, 100, 0x40, 5, 0x32).
    if (!state.lock_warning) return;
    NativeSoundRequest request;
    request.sound = 0x6f;
    request.priority = 0x32;
    queue_sound(request);
}

std::optional<math::Vec3> Simulation::player_node_position(std::int16_t raw_id) const {
    if(!bound_scene_||player_scene_root_<0)return std::nullopt;
    std::unordered_map<std::int32_t,const SceneObject*> by_id;
    for(const auto& object:bound_scene_->objects)by_id.emplace(object.id,&object);
    for(const auto& object:bound_scene_->objects) {
        if(object.raw_id!=raw_id)continue;
        const SceneObject* node=&object;
        for(std::size_t n=0;n<=bound_scene_->objects.size()&&node->id!=player_scene_root_;++n) {
            const auto parent=by_id.find(node->parent_id);
            if(parent==by_id.end()||parent->second==node){node=nullptr;break;}
            node=parent->second;
        }
        if(node&&node->id==player_scene_root_)return object.world.translation;
    }
    return std::nullopt;
}

// FUN_10036440's display commands (MFD_CYCLE, TOGGLE_HTAL, TOGGLE_REAR_VIEW, TOGGLE_DOWN_VIEW,
// TOGGLE_WEAPON_DISPLAY, TOGGLE_DAMAGE_DISPLAY, TOGGLE_TARGET_DISPLAY and TOGGLE_HUD, cases
// 0x100364b0..0x10036613 and 0x100366e9) change their display first, then click with
// FUN_10031960(0xdc, 100, 0x40, k, 0x32) when the player's mover has +0x14 & 0x2000. The rate
// index k (0 to 8 by command) is never read (FUN_100316e0).
bool Simulation::take_image_dump() {
    if (!image_dump_requested_) return false;
    image_dump_requested_ = false;
    // 0x10036b91: the text is fixed, whatever the file's number and whether it was written.
    (void)hud_text_.show("Image saved - MW2000?.888", 1, 0x16a, 0x32, simulation_ticks_);
    return true;
}

void Simulation::display_click() {
    if (!player_powered_) return;
    NativeSoundRequest request;
    request.sound = 0xdc;
    request.volume = 100;
    request.pan = 0x40;
    request.priority = 0x32;
    queue_sound(request);
}

void Simulation::dispatch_command(CommandId command) {
    if (command == CommandId::ToggleAutopilot) autopilot_toggle_requested_ = true; // Control byte 0x92.
    if (control_record_) { // FUN_10036440 writes the player's control record directly.
        const auto id = static_cast<int>(command);
        if (id >= 0x97 && id <= 0x99) {
            pending_add_to_group_ = static_cast<std::int8_t>(id - 0x97);
            return;
        }
        if (native_control_command(*control_record_, command)) return;
    }
    switch (command) {
    case CommandId::MainMenu: native_overlay_open(native_overlays_, 4); return;   // 0x100367f4: FUN_10062ab0(4)
    case CommandId::UserMenu: native_overlay_toggle(native_overlays_, 5); return; // 0x10036803: FUN_10062ae0(5)
    // 0x10036b43: CTRL-Q at any time sets DAT_1017f098 and adds 2 to DAT_1017f09c, which
    // SimMain's pass then raises to 3, ending its loop after this pass (as the prompt's 0x29a).
    case CommandId::ExitSim: net_flow_.exit = true; return;
    case CommandId::StarmateMenu:
    case CommandId::StarmateOneMenu:
    case CommandId::StarmateTwoMenu:
        if(!native_hud_.network) {
            native_overlay_toggle(native_overlays_,command==CommandId::StarmateMenu?1:
                command==CommandId::StarmateOneMenu?7:8);return;
        }
        break;
    case CommandId::CrackMode: // 0x10036bba: only once the meepmeep code unlocked it.
        if (!time_compression_key_) break;
        time_compression_ = !time_compression_;
        (void)hud_text_.show(time_compression_ ? "Time compression enabled" : "Time compression disabled", 1,
            time_compression_ ? 0xb50 : 0x16a, 0x32, simulation_ticks_);
        break;
    case CommandId::Eject:
        if(thermal_power_.terminal_state!=4 && thermal_power_.terminal_state!=5) {
            sync_native_damage_input();
            if(!damage_context_.cockpit_critical_is_fatal) {
                native_damage_.power_state=5;
                NativeSoundRequest request;request.sound=0xc5;queue_sound(request);
            } else (void)messages_.push_message(0x20,-1,simulation_ticks_);
            const bool aborted=native_damage_.power_state==5;
            auto context=damage_context_;context.victim_id=part_owner_player();context.attacker_id=-1;
            apply_native_damage_result(native_destroy_mech(native_damage_,context),native_ai_bound_?native_ai_.player:-1,aborted);
        }
        return;
    case CommandId::ToggleHud: { // 0x100366e9
        auto& value=native_overlays_.engine[static_cast<std::size_t>(NativeMenuSetting::Hud)];value=value==0;
        (void)apply_menu_action();
        display_click();
        return;
    }
    case CommandId::ToggleAutoeject: { // 0x10036823: nothing until the player has powered up.
        if (!player_powered_) return;
        auto& value=native_overlays_.engine[static_cast<std::size_t>(NativeMenuSetting::AutoEject)];value=value==0;
        (void)apply_menu_action();
        (void)hud_text_.show(value ? "Automatic ejection ON" : "Automatic ejection OFF", 1, 0x16a, 0x32, simulation_ticks_);
        return;
    }
    case CommandId::EnhancedVision: {
        // 0x10036ca0: on (DAT_1018251c = 1, voice 0x1b) only from another value and once the
        // player has powered up; otherwise 0, which also ends the xray cheat's 2.
        auto& value=native_overlays_.engine[static_cast<std::size_t>(NativeMenuSetting::ImageEnhancement)];
        const bool on=image_enhancement_&&!xray_;
        if (!on&&player_powered_) {
            image_enhancement_=false; // apply_menu_action then announces the change from the cheat's 2 too.
            value=1;
        } else value=0;
        xray_=false;
        (void)apply_menu_action();
        return;
    }
    case CommandId::DumpGif: // 0x10036b59: FUN_1003e680 saves the frame, then the bar is shown.
        image_dump_requested_=true;
        return;
    default: break;
    }
    {
        NativeCameraCommandContext context;
        const bool bound = native_ai_bound_ && native_ai_.player >= 0 &&
            static_cast<std::size_t>(native_ai_.player) < native_ai_.movers.size();
        context.player_hidden = bound && native_ai_.movers[static_cast<std::size_t>(native_ai_.player)].hidden;
        context.map_active = native_hud_.radar_layout == 4;
        context.debug = native_debug_;
        context.destroyed = native_hud_.death_view;
        if(command==CommandId::OrdinanceView) track_latest_ordnance();
        context.ordnance_available=native_ordnance_camera().has_value();
        context.player_slot = bound ? native_ai_.player : 0;
        context.mech_count = bound ? static_cast<std::int32_t>(native_ai_.movers.size()) : 1;
        context.blocked = [this](std::int32_t slot) { // Object +0x15 & 0x48.
            return native_ai_bound_ && slot >= 0 && static_cast<std::size_t>(slot) < native_ai_.movers.size() &&
                (native_ai_.movers[static_cast<std::size_t>(slot)].sensor_flags & 0x4800) != 0;
        };
        const auto r = native_camera_command(native_hud_.camera, command, context);
        if (r.leave_map) native_hud_command(native_hud_, CommandId::RadarMapToggle);
        if (control_record_) { // DAT_1008de32/35 and DAT_1008de48 reset the analog positions.
            namespace c = native_control;
            if (r.reset_look) {
                control_record_->set_b(c::kPilotTiltReset, 1);
                control_record_->set_b(c::kPilotPanReset, 1);
            }
            if (r.reset_zoom) control_record_->set_b(c::kZoomFactorReset, 1);
            control_record_->set_f(c::kPilotTilt, native_hud_.camera.look_pitch);
            control_record_->set_f(c::kPilotPan, native_hud_.camera.look_yaw);
            control_record_->set_f(c::kZoomFactor, native_hud_.camera.zoom_factor);
        }
        if (r.handled) return;
    }
    if (native_hud_command(native_hud_, command)) {
        switch (command) {
        case CommandId::MfdCycle: case CommandId::ToggleHtal: case CommandId::ToggleRearView:
        case CommandId::ToggleDownView: case CommandId::ToggleWeaponDisplay: case CommandId::ToggleDamageDisplay:
        case CommandId::ToggleTargetDisplay:
            display_click();
            break;
        default: break;
        }
        return;
    }
    // FUN_10036440 target bytes (+0x30..+0x3b) are consumed by FUN_1001a530.
    if (native_ai_bound_) switch (command) {
    case CommandId::NextTarget: case CommandId::PrevTarget: case CommandId::ResetTarget:
    case CommandId::ResetTargetting: case CommandId::TargetNearestEnemy: case CommandId::TargetFriendly:
    case CommandId::TargetAtReticle: case CommandId::TargetLastShot: case CommandId::NextObjective:
    case CommandId::NextNavpoint: case CommandId::PrevNavpoint: case CommandId::ResetNavpoint:
    case CommandId::NextGamething: case CommandId::PrevGamething: case CommandId::ResetGamething:
    case CommandId::NextGamepiece: case CommandId::PrevGamepiece: case CommandId::ResetGamepiece:
        pending_target_commands_.push_back(command);
        return;
    default: break;
    }
    switch (command) {
    case CommandId::StartupMech:
    case CommandId::ShutdownMech:
        queue_power_toggle(thermal_power_);
        break;
    case CommandId::OverrideShutdown:
        override_requested_ = true;
        break;
    case CommandId::ToggleMasc: // 0x10036b19: DAT_101808d0, consumed by the controller.
        masc_toggle_requested_ = true;
        break;
    case CommandId::JettisonAmmo: // 0x1003671d: DAT_101808cc, consumed by the controller.
        jettison_requested_ = true;
        break;
    case CommandId::PunchInAutoHdg: // 0x10036b0a: DAT_1018105c, FUN_100161e0 next frame.
        punch_in_heading_ = true;
        break;
    case CommandId::PauseGame: // 0x10036b34: DAT_1017f10c, acted on by FUN_10009f10.
        pause_requested_ = true;
        break;
    case CommandId::Infrared: // FUN_10036440 case 0xa6 -> FUN_100083b0
        ++night_vision_toggles_;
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
            -std::sin(total_pitch), // Mode-0 positive pitch points down.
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

// FUN_1001a530's target section for the player: queued +0x30..+0x3b bytes in byte
// order, then FUN_1001d840 validation/designation; the TargetingSystem mirrors +0xdc.
void Simulation::update_native_player_target() {
    auto& player = native_ai_.movers[static_cast<std::size_t>(native_ai_.player)];
    player.position = {state_.pos_x, state_.pos_y, state_.pos_z};
    player.heading_deg = state_.heading_deg;
    // FUN_1001a530 reads the target bytes, validates (FUN_1001d840) and designates only in
    // power state 2 (0x1001a5f7). The bytes are pulses: FUN_10038c60's poll clears them every
    // frame, so a targeting key pressed while the reactor is still coming up is lost, as the
    // original's first cheat round showed (docs/gameplay-comparison.md).
    if (!native_power_is_active(thermal_power_)) {
        pending_target_commands_.clear();
        return;
    }
    const auto has = [&](CommandId id) {
        return std::find(pending_target_commands_.begin(), pending_target_commands_.end(), id) !=
            pending_target_commands_.end();
    };
    // RESET_TARGETTING (0x27) is FUN_1001d1b0, applied when the command is dispatched.
    if (has(CommandId::ResetTargetting)) player.current |= 0x1000;
    const std::pair<CommandId, std::pair<int, std::uint32_t>> cycles[] = {
        {CommandId::NextNavpoint, {1, 1}}, {CommandId::PrevNavpoint, {-1, 1}}, {CommandId::ResetNavpoint, {0, 1}},
        {CommandId::NextTarget, {1, 8}}, {CommandId::PrevTarget, {-1, 8}}, {CommandId::ResetTarget, {0, 8}}};
    for (const auto& [id, cycle] : cycles)
        if (has(id)) native_ai_cycle_target(native_ai_, player, cycle.first, cycle.second);
    if (has(CommandId::TargetNearestEnemy)) native_ai_nearest_enemy(native_ai_);
    if (has(CommandId::TargetFriendly)) native_ai_cycle_target(native_ai_, player, 1, 0x20008);
    // +0x39 target_last_shot is cleared without effect.
    if (has(CommandId::NextObjective)) native_ai_cycle_target(native_ai_, player, 1, 0x10008);
    const std::pair<CommandId, std::pair<int, std::uint32_t>> debug[] = {
        {CommandId::NextGamething, {1, 4}}, {CommandId::PrevGamething, {-1, 4}}, {CommandId::ResetGamething, {0, 4}},
        {CommandId::NextGamepiece, {1, 2}}, {CommandId::PrevGamepiece, {-1, 2}}, {CommandId::ResetGamepiece, {0, 2}}};
    for (const auto& [id, cycle] : debug)
        if (has(id)) native_ai_cycle_target(native_ai_, player, cycle.first, cycle.second);
    if (has(CommandId::TargetAtReticle)) native_ai_target_picked(native_ai_, reticle_pick_);
    pending_target_commands_.clear();
    if ((player.current & 0x1000) == 0) // FUN_1001d840
        native_ai_validate(native_ai_, player, static_cast<std::uint16_t>(player.current));
    if ((player.current & 0x1000) == 0) {
        bool arrived = false;
        const auto code = native_ai_designate(native_ai_, player, designate_requested_, autopilot_ == 1, &arrived);
        if (arrived) {
            NativeSoundRequest request;
            request.sound = 0xe7;
            queue_sound(request);
        }
        // FUN_1001d840 clears DAT_10180c2c on each validation; a request sets it.
        designation_message_ = designate_requested_ ? code : 0;
        // FUN_10021110, instrument 14's draw (every frame in power state 2 while TOGGLE_HUD
        // is on), reads it: 2 queues message 0x14 "Target is beyond inspection radius", any
        // other code clicks FUN_10031960(0xdc, 100, 0x40, 5, 0x32) at 0x10021223 (a nav, mech
        // or GT target; designation codes come only for the last two).
        if (designation_message_ != 0 && native_damage_.power_state == 2 && native_hud_.hud) {
            if (designation_message_ == 2) {
                (void)messages_.push_message(0x14, -1, simulation_ticks_);
            } else {
                NativeSoundRequest request;
                request.sound = 0xdc;
                request.volume = 100;
                request.pan = 0x40;
                request.priority = 0x32;
                queue_sound(request);
            }
        }
    }
    designate_requested_ = false;
    // Mirror +0xdc and its FUN_1001dc40 metrics for the lock, HUD and weapons.
    TargetLockState target;
    const auto index = static_cast<std::size_t>(player.current & 0xff);
    if ((player.current & 0x1000) == 0) {
        if ((player.current & 0xf00) == 0x200 && index < mover_unit_.size() && mover_unit_[index] >= 0) {
            target.category = TargetCategory::Mech;
            target.target_id = mover_unit_[index];
            target.target_position = native_ai_.movers[index].position;
        } else if ((player.current & 0xf00) == 0x400 && index < native_ai_.objects.size()) {
            target.category = TargetCategory::Object;
            target.target_id = static_cast<std::int32_t>(index);
            target.target_position = native_ai_.objects[index].position;
        } else if ((player.current & 0xf00) == 0x100 && index < native_ai_.navs.size()) {
            target.category = TargetCategory::Navpoint;
            target.target_id = static_cast<std::int32_t>(index);
            target.target_position = native_ai_.navs[index].position;
        }
    }
    if (target.category != TargetCategory::None) {
        target.distance = player.distance;
        target.bearing_deg = player.bearing;
        target.elevation_deg = player.elevation;
        float relative = std::fmod(player.bearing - (state_.heading_deg + state_.torso_twist_deg), 360.0f);
        if (relative > 180.0f) relative -= 360.0f;
        else if (relative < -180.0f) relative += 360.0f;
        target.relative_azimuth_deg = relative;
        target.relative_elevation_deg = player.elevation + state_.torso_pitch_deg;
        target.in_radar_range = player.distance <= 175000.0f;
        target.has_los = native_ai_line_clear(native_ai_, player, player.position.y);
    }
    target.locked = targeting_system_.lock_state().locked;
    targeting_system_.set_target(target);
}

void Simulation::set_mover_collision_peers(std::int32_t self_id,
    std::vector<NativeMoverCollisionPeer> peers) {
    if (!std::is_sorted(peers.begin(),peers.end(),[](const auto& a,const auto& b) {
            return a.registry_index<b.registry_index;
        })) throw std::invalid_argument("mover collision peers must be in native registry order");
    collision_self_id_=self_id;
    collision_peers_=std::move(peers);
    manual_collision_peers_=true;
}

void Simulation::step(float delta_time, const AnalogControlState& controls) {
    if (ai_pilot_ && native_ai_bound_) step_controls(delta_time, ai_pilot_controls(controls));
    else step_controls(delta_time, autopilot_controls(controls));
}

AnalogControlState Simulation::autopilot_controls(const AnalogControlState& manual) {
    AnalogControlState out = manual;
    if (!native_ai_bound_ || native_ai_.player < 0 ||
        static_cast<std::size_t>(native_ai_.player) >= native_ai_.movers.size()) return out;
    auto& m = native_ai_.movers[static_cast<std::size_t>(native_ai_.player)];
    namespace c = native_control;
    // 0x1001a861: control byte 0x92 (TOGGLE_AUTOPILOT) flips mover +0xbc with FUN_10030660(0x1d,
    // 1 engaged / 2 disengaged) and is cleared (0x1001a8bb).
    if (autopilot_toggle_requested_ || (control_record_ && control_record_->b(0x92))) {
        autopilot_toggle_requested_ = false;
        if (control_record_) control_record_->set_b(0x92, 0);
        autopilot_ = autopilot_ == 0 ? 1 : 0;
        (void)messages_.push_message(0x1d, autopilot_ ? 1 : 2, simulation_ticks_);
    }
    // PUNCH_IN_AUTO_HDG (FUN_100161e0, power state 2): off nav autopilot, +0xd4 holds the torso heading.
    if (punch_in_heading_) {
        punch_in_heading_ = false;
        if (autopilot_ != 1 && native_damage_.power_state == 2)
            m.bearing = std::fmod(std::fmod(state_.torso_twist_deg + state_.heading_deg, 360.0f) + 360.0f, 360.0f);
    }
    if (autopilot_ == 0) return out;
    m.position = {state_.pos_x, state_.pos_y, state_.pos_z};
    m.heading_deg = state_.heading_deg;
    // FUN_10020490 sizes its probe from mover +0xf4 (the probe scale is |v| / 7.7, at least
    // 0.3): at full throttle a walk-5 'Mech probes about 5350 units ahead, not the floor's 1500.
    m.velocity = player_native_velocity();
    m.vertical_velocity = m.velocity.y;
    m.movable = native_power_is_active(thermal_power_);
    m.blocked = player_blocked_;
    m.contact_mover = player_contact_mover_;
    m.collision_radius = static_cast<float>(physics_.collision_radius);
    native_ai_.now = simulation_ticks_;
    const auto nav_index = [&] { return static_cast<std::size_t>(m.current & 0xff); };
    const auto is_nav = [&] { return (m.current & 0xf00) == 0x100 && nav_index() < native_ai_.navs.size(); };
    // FUN_10016010: hold a nav target, skipping navs already reached.
    if (!is_nav() || (m.current & 0x1000)) {
        native_ai_cycle_target(native_ai_, m, 0, 1); // FUN_1001dd90(obj, 0, 0)
        const auto first = nav_index();
        while (is_nav() && (native_ai_.navs[nav_index()].flags & 0x20)) {
            native_ai_cycle_target(native_ai_, m, 1, 1);
            if (nav_index() == first) {
                m.current |= 0x1000;
                return out;
            }
        }
    }
    if (is_nav()) {
        (void)native_ai_validate(native_ai_, m, static_cast<std::uint16_t>(m.current)); // +0xc0 / +0xd4
        auto& nav = native_ai_.navs[nav_index()];
        if (m.horizontal < nav.radius) {
            if (!(nav.flags & 0x20)) { // Arrival: the team's bit and sound 0xe7.
                nav.flags |= 0x20;
                nav.designated_by |= static_cast<std::uint16_t>(1u << (static_cast<unsigned>(m.team) & 0x1f));
                NativeSoundRequest request;
                request.sound = 0xe7;
                queue_sound(request);
            }
            const auto from = nav_index();
            native_ai_cycle_target(native_ai_, m, 1, 1);
            if (nav_index() < from) { // The last nav: autopilot off, throttle 0.
                m.current |= 0x1000;
                autopilot_ = 0;
                out.throttle = 0.0f;
                if (control_record_) {
                    control_record_->set_f(c::kThrottle, 0.0f);
                    control_record_->set_b(c::kThrottleSet, 1);
                }
                return out;
            }
            (void)native_ai_validate(native_ai_, m, static_cast<std::uint16_t>(m.current));
        }
    }
    // FUN_10020490 / FUN_10013a90 through the AI controls. The pilot's throttle reaches the
    // record every frame; a walking frame sets +0x184, and the first clear frame after it
    // puts back +0x180 (0x100161ab) before saving the record's throttle there again
    // (0x100161c8). So +0x180 holds the throttle of the last clear frame, not the pilot's.
    m.controls.throttle = std::clamp(manual.throttle, -1.0f, 1.0f) / 64.0f;
    if (native_ai_autopilot_steer(native_ai_, m)) {
        autopilot_avoiding_ = true;
    } else {
        if (autopilot_avoiding_) {
            autopilot_avoiding_ = false;
            m.controls.throttle = m.autopilot_throttle;
        }
        m.autopilot_throttle = m.controls.throttle;
    }
    out.throttle = std::clamp(m.controls.throttle * 64.0f, -1.0f, 1.0f);
    out.rudder = std::clamp(m.controls.rudder / 1024.0f, -1.0f, 1.0f);
    return out;
}

AnalogControlState Simulation::ai_pilot_controls(const AnalogControlState& manual) {
    // The player's mover runs FUN_100121b0 as an AI mover would; its control record
    // (+0x4c) is translated into the player's analog controls.
    auto& m = native_ai_.movers[static_cast<std::size_t>(native_ai_.player)];
    native_ai_.now = simulation_ticks_;
    // The fields sync_native_ai keeps for NPC movers.
    m.position = {state_.pos_x, state_.pos_y, state_.pos_z};
    m.heading_deg = state_.heading_deg;
    m.heat = state_.current_heat;
    m.grounded = state_.grounded;
    m.blocked = player_blocked_;
    m.contact_mover = player_contact_mover_;
    m.movable = native_power_is_active(thermal_power_);
    m.jump_fuel = state_.jump.fuel_ticks;
    m.jet_thrust = state_.jump.vertical_acceleration;
    m.velocity = player_native_velocity();
    m.vertical_velocity = m.velocity.y;
    m.torso_limit = static_cast<float>(physics_.torso_twist_limit_deg);
    m.collision_radius = static_cast<float>(physics_.collision_radius);
    m.jump_table = state_.jump.fuel_ticks != -2;
    // When the target is gone (+0xdc & 0x1000, or destroyed) the pilot attacks the
    // nearest live enemy mech, wherever it is.
    const auto target_index = static_cast<std::size_t>(m.current & 0xff);
    const bool target_gone = (m.current & 0x1000) || (m.current & 0xf00) != 0x200 ||
        target_index >= native_ai_.movers.size() || native_ai_.movers[target_index].destroyed;
    if (m.movable && target_gone) {
        float best = 3.4e38f;
        std::int32_t pick = -1;
        for (const auto& other : native_ai_.movers) {
            if (other.id == m.id || other.destroyed || other.hidden ||
                native_ai_alliance(native_ai_, static_cast<std::uint16_t>(other.id | 0x200)) != 1) continue;
            const float dx = other.position.x - m.position.x, dz = other.position.z - m.position.z;
            if (dx * dx + dz * dz < best) { best = dx * dx + dz * dz; pick = other.id; }
        }
        if (pick >= 0) {
            const auto code = static_cast<std::uint16_t>(pick | 0x200);
            native_ai_transition(native_ai_, m, 3, code, false);
            m.current = code;
        }
    }
    native_ai_think(native_ai_, m);
    AnalogControlState out = manual;
    // Aim the torso at the current mech or object and fire while it bears with a clear line.
    m.controls.trigger = false;
    const auto index = static_cast<std::size_t>(m.current & 0xff);
    const math::Vec3* target = nullptr;
    if ((m.current & 0x1000) == 0) {
        if ((m.current & 0xf00) == 0x200 && index < native_ai_.movers.size() && !native_ai_.movers[index].destroyed)
            target = &native_ai_.movers[index].position;
        else if ((m.current & 0xf00) == 0x400 && index < native_ai_.objects.size() && !native_ai_.objects[index].destroyed)
            target = &native_ai_.objects[index].position;
    }
    if (target && native_ai_alliance(native_ai_, static_cast<std::uint16_t>(m.current & 0xfff)) == 1) {
        const float dx = target->x - state_.pos_x, dz = target->z - state_.pos_z;
        const float distance = std::sqrt(dx * dx + dz * dz);
        float relative = std::atan2(dx, dz) * kRadToDeg - state_.heading_deg;
        relative = std::remainder(relative, 360.0f);
        const float limit = static_cast<float>(physics_.torso_twist_limit_deg);
        m.controls.azimuth = std::clamp(relative, -limit, limit);
        m.controls.elevation = -std::atan2(target->y - state_.pos_y, std::max(distance, 1.0f)) * kRadToDeg;
        const auto hit = native_ai_ray(m.position, *target, m.id);
        // Hold fire above the critical heat (65) so the pilot never cooks itself.
        m.controls.trigger = distance < 60000.0f && std::fabs(relative - state_.torso_twist_deg) < 6.0f &&
            (!hit.hit || hit.target == (m.current & 0xfff)) && state_.current_heat < kThermalCriticalHeat - 15.0f;
    }
    const float throttle = std::clamp(m.controls.throttle * 64.0f, -1.0f, 1.0f);
    out.throttle = m.controls.hold ? -throttle : throttle; // +0x2f is the AI's reverse byte.
    out.rudder = std::clamp(m.controls.rudder / 1024.0f, -1.0f, 1.0f);
    // Beyond sensor range FUN_100121b0 marks the target lost (0x1000) and stops
    // closing on it; the pilot then walks straight at the enemy it picked.
    if (m.movable && (m.current & 0x1000) && (m.current & 0xf00) == 0x200 && index < native_ai_.movers.size() &&
        !native_ai_.movers[index].destroyed &&
        native_ai_alliance(native_ai_, static_cast<std::uint16_t>(m.current & 0xfff)) == 1) {
        const auto& far = native_ai_.movers[index].position;
        const float bearing = std::remainder(
            std::atan2(far.x - state_.pos_x, far.z - state_.pos_z) * kRadToDeg - state_.heading_deg, 360.0f);
        out.rudder = std::clamp(bearing / 30.0f, -1.0f, 1.0f);
        out.throttle = std::fabs(bearing) < 45.0f ? 1.0f : 0.3f;
    }
    // A blocked walk backs away for a second and a half, then turns for three seconds before
    // resuming; successive detours alternate the turn so a concave obstacle is not circled
    // forever. Harness behaviour, not the original's (its AI walks FUN_1001f560's retry).
    if (m.movable && player_blocked_ && out.throttle > 0.0f && simulation_ticks_ >= ai_pilot_detour_until_) {
        ai_pilot_reverse_until_ = static_cast<std::uint32_t>(simulation_ticks_ + 270);
        ai_pilot_detour_until_ = ai_pilot_reverse_until_ + 540;
        ++ai_pilot_detours_;
    }
    if (simulation_ticks_ < ai_pilot_reverse_until_) {
        out.rudder = 0.0f;
        out.throttle = -0.6f;
    } else if (simulation_ticks_ < ai_pilot_detour_until_) {
        out.rudder = (ai_pilot_detours_ & 1) ? 1.0f : -1.0f;
        out.throttle = 0.6f;
    }
    out.torso_pan_deg = m.controls.azimuth;
    out.torso_tilt_deg = m.controls.elevation;
    out.jumpjets = m.controls.jump;
    out.jet_left = m.controls.jet_left;
    out.jet_right = m.controls.jet_right;
    out.jet_forward = m.controls.jet_forward;
    out.jet_backward = m.controls.jet_backward;
    // The trigger latches until released (native_player_weapon_controls), so it is
    // pulsed on alternate updates; group fire then fires the selected weapon's group
    // as it recycles.
    ai_pilot_pulse_ = m.controls.trigger && !ai_pilot_pulse_;
    out.fire_primary = ai_pilot_pulse_;
    return out;
}

void Simulation::step_controls(float delta_time, const AnalogControlState& controls) {
    // "DA" flags 0x20..0x200: control +0x1d..+0x21, sent with jump fuel in power state 2.
    net_jet_flags_ = 0;
    if (state_.jump.fuel_ticks > 0 && native_power_is_active(thermal_power_))
        net_jet_flags_ = static_cast<std::uint16_t>((controls.jumpjets ? 0x20 : 0) | (controls.jet_left ? 0x40 : 0) |
            (controls.jet_right ? 0x80 : 0) | (controls.jet_forward ? 0x100 : 0) | (controls.jet_backward ? 0x200 : 0));
    if (!std::isfinite(delta_time) ||
        static_cast<double>(delta_time) * kMovementTicksPerSecond > std::numeric_limits<int>::max()) {
        throw std::invalid_argument("simulation delta time is not a finite tick interval");
    }
    if (delta_time <= 0.0f) return;
    designate_requested_ = designate_requested_ || controls.designate;
    mover_sound_requests_.clear();
    native_effect_sounds_.clear();

    // Retain fractional ticks across frames instead of rounding each frame's
    // cooling independently. FUN_1003a240 establishes the 181 Hz time scale.
    tick_remainder_ += static_cast<double>(delta_time) * kMovementTicksPerSecond;
    int elapsed_ticks = static_cast<int>(tick_remainder_);
    tick_remainder_ -= elapsed_ticks;
    // FUN_10008810 in single player: time compression (CRACK_MODE) runs the clock x 8, time
    // expansion (zmak) at a quarter, the remainder of the shift dropped.
    if (!native_hud_.network && (time_compression_ || time_expansion_)) {
        elapsed_ticks = time_compression_ ? elapsed_ticks * 8 : elapsed_ticks >> 2;
        delta_time = static_cast<float>(elapsed_ticks) / kMovementTicksPerSecond;
    }
    last_elapsed_ticks_=elapsed_ticks;
    simulation_ticks_ += static_cast<std::uint32_t>(elapsed_ticks);
    if (static const bool trace = std::getenv("MW2_RNG_TRACE") != nullptr; trace) // Frames for the draws.
        std::fprintf(stderr, "rng step tick=%lld\n", static_cast<long long>(simulation_ticks_));
    if (sound_runtime_) sound_runtime_->set_clock(simulation_ticks_, elapsed_ticks);
    messages_.update(simulation_ticks_);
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

    // FUN_10008c10(&DAT_1017f0a0) runs the global task list before FUN_10018bc0 with
    // the previous controller's gait request. GPS model OBJs (REPR, not BLK) never
    // enter the FUN_10024c10 chunk table, so FUN_1003bb70 puts every mover TSK on that
    // list. It has no tick gate: a frame without elapsed ticks still runs the tasks.
    (void)gait_.advance(elapsed_ticks);

    const bool jump_held = controls.jumpjets || controls.jet_left || controls.jet_right ||
                           controls.jet_forward || controls.jet_backward;
    thermal_power_.shutdown = state_.shutdown;
    // FUN_100196a0 returns at once for a wreck on the ground (power state 4 with object +0x78,
    // 0x100196bb..0x100196cb) or one that flew apart (mover +0x10d bit 0, 0x100196d1).
    const bool physics_runs = !player_shattered_ &&
        !(state_.power_phase == NativePowerPhase::Dying && state_.grounded);
    if (physics_runs) [&] {
        // Native physics consumes the previous controller targets. FUN_10018bc0
        // dispatches physics before FUN_10018c00 dispatches controls/fuel/heat.
        state_.current_speed = speed_response(state_.current_speed, speed_target_,
                                              movement_delta, speed_response_seconds_);
        throttle_ = movement_response(throttle_, throttle_target_, movement_delta, kSpeedResponseSeconds);
        yaw_rate_deg_ = movement_response(yaw_rate_deg_, yaw_target_, movement_delta, kYawResponseSeconds);
        state_.heading_deg = std::fmod(state_.heading_deg + yaw_rate_deg_ * movement_delta, 360.0f);
        if (state_.heading_deg < 0) state_.heading_deg += 360.0f;
        // MW2_TRACE_YAW: the player's heading, the leg yaw response (target +0x38, current +0x3c)
        // and the scalar speed and throttle it follows, as the shim probe's hd=, yr= and csb=.
        if (static const bool trace = std::getenv("MW2_TRACE_YAW") != nullptr; trace)
            std::fprintf(stderr, "yaw tick=%lld h=%.2f yr=%.2f/%.2f speed=%.4f throttle=%.4f/%.4f rudder=%.1f\n",
                static_cast<long long>(simulation_ticks_), state_.heading_deg, yaw_target_, yaw_rate_deg_,
                state_.current_speed / kMovementTicksPerSecond, throttle_, throttle_target_, controls.rudder * 1024.0f);
        state_.torso_twist_deg = movement_response(state_.torso_twist_deg, torso_yaw_target_,
                                                  movement_delta, kPlayerTorsoResponseSeconds);
        state_.torso_pitch_deg = movement_response(state_.torso_pitch_deg, torso_pitch_target_,
                                                  movement_delta, kPlayerTorsoResponseSeconds);

        const bool powered = native_power_is_active(thermal_power_);
        const bool dying = state_.power_phase == NativePowerPhase::Dying;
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
        const auto mover_velocity=proposed_velocity; // Mover +0xf4 for a detached-part kick.
        const auto detached_parts=detached_part_spheres();
        bool mover_contact=false; // The latest resolve met a mover (FUN_1000c190), not an obstacle.
        std::int32_t last_mover=-1; // Object +0x7c: -1, then each mover FUN_1000c190 meets (0x1000be38).
        // The bound NPC movers (or a test's manual list) in registry order.
        auto mover_peers=npc_collision_peers();
        const auto resolve_collision=[&](math::Vec3 position) {
            const auto mover=native_mover_collision({collision_self_id_,dying?4:2,mech_radius,
                                                     position,proposed_velocity},mover_peers);
            proposed_velocity=mover.proposed_velocity;
            mover_contact=mover.kind==NativeMoverContactKind::Contact;
            if (mover_contact) last_mover=mover.peer_id;
            // FUN_1000c190: a wreck the player touches flies apart (FUN_1000cc40) and the scan stops.
            if (mover.kind==NativeMoverContactKind::State4Effect)
                for (std::size_t u=0;u<ai_.units().size();++u)
                    if (static_cast<std::int32_t>(ai_.units()[u].unit_id)==mover.peer_id && shatter_wreck(static_cast<std::int32_t>(u)))
                        for (auto& peer:mover_peers) if (peer.object_id==mover.peer_id) peer.mover_flags_10d|=1u;
            if (mover.kind==NativeMoverContactKind::Contact)
                return NativeCollisionResult{true,mover.position,mover.response_velocity,mover.normal,mover.peer_id};
            const auto part=native_detached_part_contact(position,mech_radius,detached_parts);
            if (part>=0) kick_detached_part(part,mover_velocity);
            return native_static_collision(previous_position,
                {position.x-previous_position.x,position.y-previous_position.y,position.z-previous_position.z},
                proposed_velocity,mech_radius,static_cast<float>(physics_.ground_clearance),native_static_obstacles_,
                part<0);
        };
        // FUN_1000bd50 dispatches power states 2 and 4.
        auto collision=powered || dying ? resolve_collision({state_.pos_x,state_.pos_y,state_.pos_z}) : NativeCollisionResult{};
        const bool first_contact_mover=mover_contact;
        if (collision.collided) {
            const auto second=resolve_collision(collision.position);
            if (second.collided) {
                if (native_contact_obstacle_differs(first_contact_mover,collision.object_id,mover_contact,second.object_id))
                    collision.position=previous_position;
                collision.velocity={collision.velocity.x*2,collision.velocity.y*2,collision.velocity.z*2};
                collision.normal=second.normal; // DAT_1017f7a0..a8: the latest contact's normal.
            }
            player_contact_mover_=last_mover;
            if (dying) {
                // 0x10019e91..0x10019eae, after the recheck: the wreck's own contact calls
                // FUN_1000cc40, sets object +0x78 and returns before the position is committed.
                state_.pos_x=previous_position.x; state_.pos_y=previous_position.y; state_.pos_z=previous_position.z;
                state_.grounded=true;
                (void)shatter_wreck(-1);
                return;
            }
            static const bool trace_contacts = std::getenv("MW2_COLLISION_TRACE") != nullptr;
            if (trace_contacts)
                std::fprintf(stderr, "contact tick=%lld prev=(%.1f,%.1f,%.1f) proposed=(%.1f,%.1f,%.1f) pos=(%.1f,%.1f,%.1f) obj=%d n=(%.2f,%.2f,%.2f) v=(%.2f,%.2f,%.2f) second=%d/%d\n",
                    static_cast<long long>(simulation_ticks_), previous_position.x, previous_position.y, previous_position.z,
                    state_.pos_x, state_.pos_y, state_.pos_z, collision.position.x, collision.position.y, collision.position.z,
                    collision.object_id, collision.normal.x, collision.normal.y, collision.normal.z, collision.velocity.x,
                    collision.velocity.y, collision.velocity.z, second.collided ? 1 : 0, second.object_id);
            if (trace_contacts)
                for (const auto& o : native_static_obstacles_)
                    if (o.object_id == collision.object_id)
                        std::fprintf(stderr, "contact obstacle obj=%d flags=0x%x type=%d\n", o.object_id,
                            static_cast<unsigned>(o.flags), o.native_type);
            state_.pos_x=collision.position.x; state_.pos_y=collision.position.y;
            state_.pos_z=collision.position.z;
            state_.ground_velocity={collision.velocity.x*kMovementTicksPerSecond, 0,
                                    collision.velocity.z*kMovementTicksPerSecond};
            state_.vertical_velocity=collision.velocity.y*kMovementTicksPerSecond;
        }
        player_blocked_=collision.collided && !(collision.normal.y>0.707f && std::fabs(collision.velocity.y)<1.0e-3f);
        player_contact_mover_=last_mover; // Object +0x7c.
        // FUN_1000bd50 is the whole static response: types 2/7 are one-sided polygon rays
        // inside native_static_collision. The prototype BuildingCollider AABB push-out has no
        // native counterpart (it ejected the AMY spawn from S_1WCRNA, a type-7 mesh).

        // FUN_100196a0 contact preserves airborne motion until penetration, then
        // snaps to ground + clearance. The ground is FUN_100105e0 over the native
        // obstacles (terrain leaves and type-0 box tops), as for NPCs. Scenes without native
        // obstacles use the terrain collider; missing terrain keeps the prototype Y=0 plane.
        float ground_y = 0.0f;
        state_.ground_normal = {0.0f, 1.0f, 0.0f};
        const auto native_ground = native_ground_sample(state_.pos_x, state_.pos_z, state_.pos_y,
                                                        native_static_obstacles_, {0, 0, 0}, &native_shared_face_normal());
        if (native_ground.hit) {
            ground_y = native_ground.ground_y;
            state_.ground_normal = native_ground.normal;
        } else if (!terrain_collider_.empty()) {
            const auto sample = terrain_collider_.sample_height(state_.pos_x, state_.pos_z, state_.pos_y);
            if (sample.hit) {
                ground_y = sample.ground_y;
                state_.ground_normal = sample.normal;
            }
        }
        // FUN_100196a0's contact branch after the ground sample: sounds, camera, damage and "CO".
        if (collision.collided)
            // local_60: the last mover met in either call, else the first call's obstacle (local_50).
            contact_effects(-1, {true, last_mover >= 0, last_mover >= 0 ? last_mover : collision.object_id, collision.normal, proposed_velocity,
                (state_.pos_y - static_cast<float>(physics_.ground_clearance)) - ground_y});
        else collision_sound_latch_ = false; // 0x1001a13f
        // A walkable collision normal near the ground is step support: the gap becomes -1
        // and the vertical snap places the mover (native_ground_contact_kind).
        float contact_y = state_.pos_y;
        if (collision.collided && native_ground_contact_kind(collision.normal.y,
                (state_.pos_y - static_cast<float>(physics_.ground_clearance)) - ground_y)
                == NativeGroundContactKind::StepSupport)
            contact_y = ground_y + static_cast<float>(physics_.ground_clearance) - 1.0f;
        const float landing_velocity=state_.vertical_velocity/kMovementTicksPerSecond;
        const auto contact = native_ground_contact(contact_y,
            landing_velocity, ground_y,
            static_cast<float>(physics_.ground_clearance), falling_damage_enabled_);
        if (dying && contact.landed && landing_velocity < std::bit_cast<float>(0xc0ac4ec0u)) {
            // 0x1001a204..0x1001a221: a wreck landing faster than 5.38 units a tick flies apart
            // (FUN_1000cc40) and returns before the position is committed (0x1001a350).
            state_.pos_x = previous_position.x; state_.pos_y = previous_position.y; state_.pos_z = previous_position.z;
            state_.grounded = true;
            (void)shatter_wreck(-1);
            return;
        }
        state_.pos_y = contact.position_y;
        state_.vertical_velocity = contact.velocity * kMovementTicksPerSecond;
        state_.grounded = contact.grounded;
        state_.airborne = contact.airborne;
        if(contact.grounded && landing_velocity < std::bit_cast<float>(0xc0ac4ec0u)) {
            // FUN_100196a0 -> FUN_1001c3d0. This tests pre-contact velocity,
            // including zero-tick frames; contact has already placed the mover.
            const math::Vec3 position{state_.pos_x,state_.pos_y,state_.pos_z};
            const auto effect=native_landing_effects(landing_velocity,position,
                sound_listener_.eye,static_cast<float>(physics_.ground_clearance),true,
                hit_camera_impulse_.requested || native_hud_.camera.script.active);
            if(effect.camera.requested) hit_camera_impulse_=effect.camera;
            NativeSoundRequest sound;sound.kind=NativeSoundRequest::Kind::Positional;
            sound.sound=effect.sound.id;sound.half=sound_listener_.cockpit?1:0;
            sound.position={position.x,position.y-static_cast<float>(physics_.ground_clearance),position.z};
            queue_sound(sound);
        }
        if (contact.airborne) gait_.pause(); // 0x1001a1a2 clears object +0x80 bit 0.
        if (contact.damage_per_leg > 0.0f) {
            // Native locations 8 then 7 are the one-based MEK right and left legs.
            player_health_.apply_damage(ArmorZone::RightLeg, contact.damage_per_leg);
            player_health_.apply_damage(ArmorZone::LeftLeg, contact.damage_per_leg);
        }
        // Native slope response changes the scalar command for the next update.
        const float slope_delta = native_terrain_slope_speed_adjustment(
            state_.ground_normal.x, state_.ground_normal.z, std::sin(rad), std::cos(rad),
            native_vertical_gravity(planet_.gravity > 0.0f ? planet_.gravity : 1.0f),
            elapsed_ticks, state_.grounded, planet_.slope_threshold);
        state_.current_speed += slope_delta * kMovementTicksPerSecond;
    }();

    // Native controller follows physics: burn/refill fuel, set next-frame
    // response targets, add this frame's heat, then evaluate thermal power.
    dispatch_power_command(thermal_power_);
    if (override_requested_) request_shutdown_override(thermal_power_);
    override_requested_ = false;
    state_.shutdown = thermal_power_.shutdown;
    const bool controller_powered = !native_damage_.controller_stopped && native_power_is_active(thermal_power_);
    // FUN_1001a530 (0x1001a94a): a mech without jets (fuel -2, also once every jet is
    // destroyed) whose control +0x44 is set gets full fuel, three jets and three gravities.
    if (state_.jump.fuel_ticks == -2 && control_record_ && control_record_->b(native_control::kJetPack)) {
        state_.jump.fuel_ticks = kNativeJumpFuelCapacity;
        state_.jump.jet_count = 3;
        state_.jump.vertical_acceleration =
            native_vertical_gravity(planet_.gravity > 0.0f ? planet_.gravity : 1.0f) * 3.0f;
    }
    const auto jump = native_jump_controls(state_.jump, jump_held, controller_powered,
                                           elapsed_ticks, controls.rudder, infinite_jump_fuel_); // 0x1001a99d
    if (jump.thrusting) { // 0x1001aa29: the controller clears object +0x80 bits 2 and 0.
        state_.airborne = false;
        gait_.pause();
        queue_jet_sound(true, state_.jump.fuel_ticks, elapsed_ticks, {state_.pos_x, state_.pos_y, state_.pos_z});
    }
    {
        // FUN_100196a0 runs FUN_10042060 for the player every update: convergence and the
        // reticle pick DAT_1018e95c.
        auto origin = aim_node(player_model_, player_animation_, {state_.pos_x, state_.pos_y, state_.pos_z},
            state_.heading_deg, state_.torso_twist_deg, state_.torso_pitch_deg, &gait_);
        origin.y += aim_height_offset();
        const auto direction = native_aim_direction(state_.heading_deg + state_.torso_twist_deg, state_.torso_pitch_deg);
        const auto hit = native_aim_hit(origin, direction, part_owner_player(), &reticle_pick_);
        reticle_hit_ = hit.has_value();
        if (static const bool trace = std::getenv("MW2_TRACE_RETICLE") != nullptr; trace)
            std::fprintf(stderr, "reticle tick=%lld origin=(%.0f,%.0f,%.0f) dir=(%.4f,%.4f,%.4f) hit=%.0f pick=0x%x\n",
                static_cast<long long>(simulation_ticks_), origin.x, origin.y, origin.z, direction.x, direction.y,
                direction.z, hit ? static_cast<double>(*hit) : -1.0, hit ? reticle_pick_ : 0u);
        update_native_convergence(player_convergence_, hit, simulation_ticks_);
        hud_aim_origin_ = origin;
    }
    float incoming_heat = jump.incoming_heat + pending_victim_heat_; // +0x94 includes hits.
    pending_victim_heat_ = 0.0f;
    // FUN_1000bb10 runs in every power state: it requests the gait from smoothed
    // throttle and control +0x2f, plays a pending footstep (+0x90 is the ASND word)
    // and, for the player, FUN_1000bc50's transition sound. Outside power state 2
    // FUN_1000bac0 then replaces the request with neutral (0x1001ae9a).
    if (!native_damage_.controller_stopped)
        gait_.request(native_requested_gait(throttle_, controls.throttle < 0));
    if (player_model_.mover_class == 4 && gait_.requested_gait() != -1) gait_.adopt_request(); // 0x1000bbd2
    if (gait_.bound() && !native_damage_.controller_stopped) {
        const math::Vec3 position{state_.pos_x, state_.pos_y, state_.pos_z};
        auto play = [&](std::int32_t sound, bool footstep) {
            mover_sound_requests_.push_back({-1, sound, position, footstep});
            NativeSoundRequest positional; // FUN_1000bae0: eye minus position, DAT_10182988.
            positional.kind = NativeSoundRequest::Kind::Positional;
            positional.sound = sound;
            positional.position = position;
            queue_sound(positional);
        };
        if (player_model_.footstep_sound != -1 && gait_.take_footstep()) play(player_model_.footstep_sound, true);
        const auto previous = gait_transition_previous_;
        const auto sound = native_gait_transition_sound(gait_transition_previous_,
            gait_.current_gait(), gait_.requested_gait());
        if (sound != -1) play(sound, false);
        // MW2_GAIT_TRACE: the player's gait each update it or its request changes.
        if (static const bool trace = std::getenv("MW2_GAIT_TRACE") != nullptr; trace) {
            static std::int64_t last = -1;
            const auto key = static_cast<std::int64_t>((gait_.current_gait() + 2) * 16 + (gait_.requested_gait() + 2) * 4 +
                (previous + 2));
            if (key != last || sound != -1)
                std::fprintf(stderr, "gait tick=%lld throttle=%.4f current=%d request=%d previous=%d sound=0x%x\n",
                    static_cast<long long>(simulation_ticks_), static_cast<double>(throttle_), gait_.current_gait(),
                    gait_.requested_gait(), previous, static_cast<unsigned>(sound));
            last = key;
        }
    }
    if (!controller_powered && !native_damage_.controller_stopped) gait_.request({});
    if (controller_powered) {
        throttle_target_ = native_throttle_target(std::abs(std::clamp(controls.throttle,-1.0f,1.0f)),
            controls.rudder, state_.movement_damage_multiplier, false, leg_center_.active);
        // TOGGLE_MASC (0x1001b291, DAT_101808d0): only a mech with MASC (+0x10c & 0x10).
        if (masc_toggle_requested_) {
            masc_toggle_requested_ = false;
            if (native_damage_.equipment_flags & 0x10) {
                masc_.enabled = !masc_.enabled;
                NativeSoundRequest request;
                request.sound = masc_.enabled ? 0xcb : 0xca;
                queue_sound(request);
                (void)messages_.push_message(0x1f, masc_.enabled ? 1 : 0, simulation_ticks_);
            } else {
                (void)hud_text_.show("Not equipped with MASC.", 1, 0x16a, 0x32, simulation_ticks_);
            }
        }
        // JETTISON_AMMO (0x1001b277, DAT_101808cc -> FUN_10041a70): the selected weapon's
        // rounds (+0x20) go when it uses ammo and has some; the bins stay.
        if (jettison_requested_) {
            jettison_requested_ = false;
            const auto selected = player_weapons_.selected;
            if (selected < native_damage_.weapons.size() && native_damage_.weapons[selected].ammo_rounds > 0) {
                for (int i = 0; i < 2; ++i) {
                    NativeSoundRequest request;
                    request.sound = 0xb3;
                    queue_sound(request);
                }
                (void)hud_text_.show("Ammo for current weapon jettisoned", 1, 0x16a, 0x32, simulation_ticks_);
                native_damage_.weapons[selected].ammo_rounds = 0;
                if (selected < loadout_.weapons.size()) loadout_.weapons[selected].ammo_count = 0;
            }
        }
        // 0x1001acf3: while MASC runs, an RNG(60) draw of 12 more than 181 ticks after the last
        // check malfunctions it (difficulty +1 clear, power state 2): "MASC malfunction.",
        // sound 0xc9 and the accumulated heat (+0x98) times 1.25.
        if (native_masc_check_due(masc_, static_cast<std::uint32_t>(simulation_ticks_), true,
                gait_.speed_gate(), jump.commanded) &&
            native_masc_check(masc_, static_cast<std::uint32_t>(simulation_ticks_), true, gait_.speed_gate(),
                jump.commanded, masc_malfunction_enabled_, native_damage_.power_state == 2, static_cast<int>(random_.next(60)),
                state_.current_heat)) {
            (void)hud_text_.show("MASC malfunction.", 1, 0x16a, 0x32, simulation_ticks_);
            NativeSoundRequest request;
            request.sound = 0xc9;
            queue_sound(request);
        }
        state_.masc_enabled = masc_.enabled;
        // The speed target reverses on the CURRENT gait 2 (world object +0x84,
        // 0x1001acba) and reads the animation gate +0x80 bit2; MASC multiplies it by 1.5.
        // Without a bound runtime the reverse control is used directly.
        const auto speed = native_ground_speed_command(throttle_,
            maximum_forward_speed()/kMovementTicksPerSecond,
            gait_.bound() ? gait_.current_gait() == 2 : controls.throttle < 0,
            gait_.speed_gate(), jump.commanded, masc_.enabled);
        speed_target_ = speed.target * kMovementTicksPerSecond;
        if (speed.extend_response) speed_response_seconds_ = kSpeedGateResponseSeconds;
        // 0x1001aafb: airborne, the yaw target (+0x38) is cleared only with the autopilot off
        // (+0xbc); under the autopilot it keeps its last value, so a player that jumped on
        // a mover's back keeps turning at the jump's last rate.
        yaw_target_ = jump.commanded ? jump.yaw_target_deg_per_second :
            (state_.airborne ? (autopilot_ != 0 ? yaw_target_ : 0.0f) : native_ground_yaw_rate(
                state_.current_speed / kMovementTicksPerSecond,
                std::clamp(controls.rudder, -1.0f, 1.0f)));
        // Keyboard rate controls adapt to native absolute torso targets.
        const float limit = std::max(0.0f, static_cast<float>(physics_.torso_twist_limit_deg));
        // INPUT.MAP torso_pan/torso_tilt are absolute targets in degrees (FUN_10038c60).
        const float pan = controls.torso_pan_deg ? *controls.torso_pan_deg :
            torso_yaw_target_ + controls.torso_yaw * 45 * movement_delta;
        torso_yaw_target_ = std::clamp(pan, -limit, limit);
        // 0x1001ae74 copies the record's tilt (+0x00) to the elevation target (+0x18) without a
        // clamp; the poller's torso_tilt descriptor already bounds it to -60..60 degrees.
        torso_pitch_target_ = std::clamp(controls.torso_tilt_deg ? *controls.torso_tilt_deg :
            torso_pitch_target_ + controls.torso_pitch * 30 * movement_delta, -60.0f, 60.0f);
        // 0x1001ae22..0x1001ae62: a target past the twist limit (+0xe0) is clamped and written
        // back to the record's pan with its set byte (DAT_1008de6b), so the poller resumes
        // from the limit instead of winding past it.
        const auto write_back_pan = [&](float wanted) {
            if (!control_record_ || wanted == torso_yaw_target_) return;
            control_record_->set_f(native_control::kTorsoPan, torso_yaw_target_);
            control_record_->set_b(native_control::kTorsoPanSet, 1);
        };
        if (controls.torso_pan_deg) write_back_pan(pan);
        if (leg_center_.active) {
            const auto centered=native_center_legs(leg_center_,state_.heading_deg,
                                                   torso_yaw_target_,state_.torso_twist_deg);
            yaw_target_=centered.yaw_target;
            torso_yaw_target_=std::clamp(centered.torso_target,-limit,limit);
            write_back_pan(centered.torso_target);
            state_.torso_twist_deg=centered.torso_current;
            if (centered.completed) {
                yaw_rate_deg_=0;
                // 0x1001ac0d..0x1001ac2d: the finished centring also zeroes the record's pan
                // and sets its reset byte (DAT_1008de6c), so the torso stays at the centre.
                if (control_record_) {
                    control_record_->set_f(native_control::kTorsoPan, 0.0f);
                    control_record_->set_b(native_control::kTorsoPanReset, 1);
                }
            }
        }
        incoming_heat += std::abs(throttle_) * cooling * 0.1f; // FUN_1001a530 +0x94.
        trigger_native_weapons(controls);
    } else {
        throttle_target_ = speed_target_ = yaw_target_ = 0;
        torso_yaw_target_ = torso_pitch_target_ = 0;
    }
    // 0x1001b0f4, FUN_1001a530's tail in every power state: while the player's torso target
    // (+8) lies more than 2 (0x1017b384) from its current twist (+0xc), the cockpit view
    // (DAT_10182988) requests TORSLOOP, FUN_100319f0(0x13c, DAT_10182988, object - eye).
    if (sound_listener_.cockpit && (state_.torso_twist_deg + 2.0f < torso_yaw_target_ ||
                                    !(state_.torso_twist_deg - 2.0f <= torso_yaw_target_))) {
        NativeSoundRequest sound;
        sound.kind = NativeSoundRequest::Kind::Positional;
        sound.sound = 0x13c;
        sound.position = {state_.pos_x, state_.pos_y, state_.pos_z};
        sound.reversed = true;
        queue_sound(sound);
    }
    advance_weapon_cycles(elapsed_ticks);
    state_.current_heat = cool_heat(state_.current_heat, incoming_heat, cooling,
                                    elapsed_ticks, state_.shutdown);
    hud_frame_heat_ = incoming_heat + frame_shot_heat_;
    frame_shot_heat_ = 0.0f;
    hud_cooling_ = cooling;
    hud_reverse_ = controls.throttle < 0.0f;
    hud_throttle_ = std::abs(std::clamp(controls.throttle, -1.0f, 1.0f));
    thermal_power_.shutdown = state_.shutdown;
    // FUN_10016360 with heat tracking off (config +4) zeroes the player's heat and frame heat
    // and returns: no warnings, shutdowns or heat damage.
    const bool heat_tracking = difficulty_config_[4] != 0;
    if (!heat_tracking) state_.current_heat = hud_frame_heat_ = 0.0f;
    const auto thermal_events = heat_tracking ? update_thermal_power(thermal_power_, state_.current_heat,
        simulation_ticks_, state_.current_heat - thermal_heat_last_) : ThermalPowerEvents{};
    thermal_heat_last_ = state_.current_heat;
    // FUN_10016360's player announcements.
    if (thermal_events.critical) (void)messages_.push_message(0, -1, simulation_ticks_);
    if (thermal_events.shutdown_initiated) {
        (void)messages_.push_message(3, -1, simulation_ticks_);
        NativeSoundRequest request; request.sound = 0xe9; queue_sound(request); // FUN_10031960(0xe9, 100)
    }
    if (thermal_events.shutting_down) (void)messages_.push_message(0xd, -1, simulation_ticks_);
    // Above 100: without an override, FUN_10016690 once 4525 ticks have passed on the shared
    // timer; with one, RNG(4000 / elapsed) < 3 runs FUN_10016220. Invulnerability (config +1)
    // spares the player.
    if (heat_tracking && thermal_power_.terminal_state != 4 && thermal_power_.terminal_state != 5) {
        const bool immune = difficulty_config_[1] != 0;
        auto decision = thermal_damage_decision(thermal_power_, state_.current_heat, simulation_ticks_,
                                                elapsed_ticks, immune);
        if (decision.random_bound != 0)
            decision = thermal_damage_decision(thermal_power_, state_.current_heat, simulation_ticks_, elapsed_ticks,
                                               immune, random_.next(decision.random_bound));
        if (decision.action == ThermalDamageAction::Destroy || decision.action == ThermalDamageAction::AmmoExplosion) {
            sync_native_damage_input();
            auto context = damage_context_;
            context.player = true;
            context.victim_id = part_owner_player();
            context.attacker_id = -1;
            apply_native_damage_result(decision.action == ThermalDamageAction::Destroy
                    ? native_destroy_mech(native_damage_, context)
                    : native_heat_ammo_explosion(native_damage_, random_, context),
                native_ai_bound_ ? native_ai_.player : -1);
        }
    }
    // FUN_1001a530 outside power state 2 (0x1001aea3): every update clears the player's control
    // record (mover +0x4c = record +0x50), so a throttle preset given while starting up is lost.
    // 0x1001a5e4: in power state 2 a SELF_DESTRUCT (control +0x43) enters state 7 with the
    // deadline now + 0x16a; the player hears voice 4 (FUN_10030660(4, -1)). The byte waits
    // for power state 2 otherwise. At the deadline case 7 runs FUN_100178f0(mover, 0).
    if(control_record_ && control_record_->b(native_control::kSelfDestruct) &&
       native_power_is_active(thermal_power_) && !self_destruct_deadline_) {
        self_destruct_deadline_=simulation_ticks_+0x16a;
        (void)messages_.push_message(4,-1,simulation_ticks_);
        control_record_->set_b(native_control::kSelfDestruct,0);
    }
    if(self_destruct_deadline_ &&
       std::bit_cast<std::int32_t>(*self_destruct_deadline_)<std::bit_cast<std::int32_t>(simulation_ticks_)) {
        self_destruct_deadline_.reset();
        if(thermal_power_.terminal_state!=4 && thermal_power_.terminal_state!=5) {
            sync_native_damage_input();
            auto context=damage_context_;context.player=true;
            context.victim_id=part_owner_player();context.attacker_id=-1;
            apply_native_damage_result(native_destroy_mech(native_damage_,context),native_ai_bound_?native_ai_.player:-1);
        }
    }
    if(control_record_ && (native_power_phase(thermal_power_)!=NativePowerPhase::Active || self_destruct_deadline_)) {
        namespace c=native_control;
        control_record_->set_f(c::kThrottle,0.0f);                         // +0x08
        for(const std::uint16_t offset:{c::kJumpjet,c::kJetLeft,c::kJetRight,c::kJetForward,c::kJetBackward,
                c::kWeaponFire,c::kWeaponCycle,std::uint16_t{0x7d},std::uint16_t{0x7e},c::kReverse,
                c::kAdvanceNav,std::uint16_t{0x92}})                          // +0x1d..+0x21, +0x25/26, +0x2d..+0x30, +0x42
            control_record_->set_b(offset,0);
        control_record_->set_b(c::kThrottleSet,1);                          // +0x24
    }
    const auto jitter=thermal_power_.startup_requested ? random_.next(kPowerStartupJitterTicks) : 0;
    const bool startup_requested=thermal_power_.startup_requested;
    advance_power_startup(thermal_power_,simulation_ticks_,jitter);
    if(startup_requested && thermal_power_.starting) {
        // FUN_1001a530 case 0 (0x1001af76): a mover whose team alliance (FUN_10019400) is
        // not 1, the player among them, plays MECTURX2 (0xf7) at its position, halved
        // outside the cockpit view (DAT_10182988 < 1).
        const auto player=native_ai_.player;
        const bool hostile=native_ai_bound_ && player>=0 &&
            native_ai_alliance(native_ai_,static_cast<std::uint16_t>(player|0x200))==1;
        if(!hostile) {
            NativeSoundRequest sound;sound.kind=NativeSoundRequest::Kind::Positional;
            sound.sound=0xf7;sound.position={state_.pos_x,state_.pos_y,state_.pos_z};
            sound.half=static_cast<std::int8_t>(!sound_listener_.cockpit);
            queue_sound(sound);
        }
    }
    state_.shutdown = thermal_power_.shutdown;
    state_.power_phase=native_power_phase(thermal_power_);
    // FUN_1001a530's switch keeps the player's +0x14 & 0x2000 as an NPC's: case 0 clears it
    // (0x1001af42), case 1 sets it on reaching 2 (0x1001b00b) and case 4 clears it (0x1001b089).
    // FUN_1000a3b0 reads it before marking a reached nav, FUN_10036440 before a display click.
    if (state_.power_phase == NativePowerPhase::Active) player_powered_ = true;
    else if (state_.power_phase == NativePowerPhase::StartupRequested || state_.power_phase == NativePowerPhase::Dying)
        player_powered_ = false;
    if (native_ai_bound_ && native_ai_.player >= 0 && static_cast<std::size_t>(native_ai_.player) < native_ai_.movers.size()) {
        auto& self = native_ai_.movers[static_cast<std::size_t>(native_ai_.player)];
        if (player_powered_) self.sensor_flags |= 0x2000u;
        else self.sensor_flags &= static_cast<std::uint16_t>(~0x2000u);
    }
    // FUN_1001e990 in the internal camera: a change of +0xa0 to 0 or 4 plays MECTRDXX
    // (0xf6, pan 0x40), to 2 MECBSYRX (0xce, pan 0x2f); DAT_101810d0 follows +0xa0 always.
    const auto power=static_cast<std::int32_t>(state_.power_phase);
    if(power!=power_sound_phase_ && sound_listener_.cockpit && (power==0||power==2||power==4)) {
        NativeSoundRequest request;
        request.sound=power==2?0xce:0xf6;
        request.pan=power==2?0x2f:0x40;
        request.priority=0x32;
        queue_sound(request);
    }
    power_sound_phase_=power;
    // FUN_1001e990 -> FUN_1001c130: a pending damage flash fades to palette 0x11 and back;
    // the n-th flash lasts trunc(3n / 15 * 362) ticks, 362 from the sixth on.
    if (damage_flash_pending_) {
        damage_flash_pending_ = false;
        const auto n = ++damage_flash_count_ * 3;
        const auto ticks = n > 15 ? 0x16a : static_cast<std::int32_t>(
            static_cast<float>(n) * std::bit_cast<float>(0x3d888889u) * 362.0f);
        palette_flash_ = PaletteFlash{0x11, ticks, 1};
    }
    if (state_.power_phase==NativePowerPhase::Dying && !native_damage_.controller_stopped) {
        // FUN_1001a530 case 4 applies to the player as well as NPCs. +0x8c
        // is the same word used by startup and the destruction controller.
        sync_native_damage_input();
        last_elapsed_ticks_=elapsed_ticks;
        for(const auto& effect:native_wreck_controller(native_damage_,simulation_ticks_,
                state_.pos_x,state_.pos_y,state_.pos_z,random_))
            spawn_native_hit_effects(effect.type,{effect.x,effect.y,effect.z},
                {effect.x,effect.y,effect.z},native_damage_.last_attacker);
        thermal_power_.transition_tick=native_damage_.transition_tick;
    }
    // FUN_1001b1a0 power states 4/5: DAT_101808e8 (forced map exit) and the camera mode.
    native_hud_player_power(native_hud_, static_cast<std::int32_t>(state_.power_phase), simulation_ticks_);
    show_message_text();
    hud_text_.update(simulation_ticks_); // FUN_10002cf0 expiry.

    // Update targeting system with current aim direction
    const float aim_yaw_deg = state_.heading_deg + state_.torso_twist_deg;
    const float aim_pitch_deg = state_.torso_pitch_deg;
    const float aim_yaw_rad = aim_yaw_deg * kDegToRad;
    const float aim_pitch_rad = aim_pitch_deg * kDegToRad;
    const math::Vec3 aim_dir{
        std::sin(aim_yaw_rad) * std::cos(aim_pitch_rad),
        -std::sin(aim_pitch_rad),
        std::cos(aim_yaw_rad) * std::cos(aim_pitch_rad)
    };
    if (native_ai_bound_) {
        update_native_player_target();
    } else {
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
    }
    // FUN_1001a530 fires (FUN_10040ff0) before validating the target and
    // advancing FUN_10041db0, so this update's lock is seen by the next trigger.
    const auto selected_hardpoint = player_slot_hardpoint(player_weapons_.selected);
    const WeaponDef* selected = selected_hardpoint >= 0 &&
            static_cast<std::size_t>(selected_hardpoint) < loadout_.weapons.size()
        ? find_weapon_by_id(static_cast<std::size_t>(loadout_.weapons[static_cast<std::size_t>(selected_hardpoint)].weapon_id))
        : nullptr;
    targeting_system_.advance_lock(selected, state_.heading_deg, state_.torso_twist_deg,
        state_.torso_pitch_deg, elapsed_ticks, {state_.pos_x, state_.pos_y, state_.pos_z});
    // FUN_1001e990, from the HUD frame (FUN_1001e610: TOGGLE_HUD on, power state not 4 or 5),
    // in the cockpit view (DAT_10182988): +0x10c & 0x80 plays MECXLOCK (0xfe, pan 0x5f) once
    // while the selected weapon record is ready (+8 == 1) in power state 2; otherwise its
    // latch clears and +0x10c & 0x40 plays MECBYHLX (0xcf, pan 0x1f) once per acquisition.
    if (sound_listener_.cockpit && native_hud_.hud && native_damage_.power_state != 4 &&
        native_damage_.power_state != 5) {
        const auto& lock = targeting_system_.lock_state();
        const auto tone = [&](std::int32_t sound, std::int32_t pan) {
            NativeSoundRequest request;
            request.sound = sound;
            request.pan = pan;
            request.priority = 0x32;
            queue_sound(request);
        };
        if (lock.locked) {
            const bool ready = selected_hardpoint >= 0 && static_cast<std::size_t>(selected_hardpoint) < weapon_cycles_.size() &&
                weapon_cycles_[static_cast<std::size_t>(selected_hardpoint)].phase == NativeWeaponCycle::Phase::Ready;
            if (!lock_tone_played_ && ready && native_damage_.power_state == 2) {
                lock_tone_played_ = true;
                tone(0xfe, 0x5f);
            }
        } else {
            lock_tone_played_ = false;
            if (!lock.acquiring) seek_tone_played_ = false;
            else if (!seek_tone_played_ && native_damage_.power_state == 2) {
                seek_tone_played_ = true;
                tone(0xcf, 0x1f);
            }
        }
    }

    // 4. Projectile integration with missile guidance, ballistic drop, and collision
    if (native_ai_bound_) rebuild_native_mover_parts();
    last_elapsed_ticks_ = elapsed_ticks;
    advance_native_effects(native_effects_, elapsed_ticks,random_,&terrain_collider_);
    if(bound_scene_)bound_scene_->physical_slot_available=std::any_of(native_effects_.debris.begin(),native_effects_.debris.end(),
        [](const auto& entry){return !entry.active;});
    advance_nuke(elapsed_ticks); // FUN_10043bc0 opens with FUN_10044860
    apply_native_effect_areas();
    apply_environment_heat(elapsed_ticks); // FUN_10043bc0 -> FUN_100445a0 with heat tracking
    advance_chunks(); // FUN_100159c0
    for (auto& proj : combat_projectiles_) {
        if (!proj.active) continue;

        std::optional<math::Vec3> target_pos = std::nullopt;
        if (proj.guided && proj.shooter_id >= 0 && proj.target_id == -1) {
            // Native NPC shots copy their +0xdc target; -1 is the player.
            target_pos = math::Vec3{state_.pos_x, state_.pos_y, state_.pos_z};
        } else if (proj.guided && proj.target_category != TargetCategory::None) {
            if (proj.target_category == TargetCategory::Mech &&
                proj.target_id >= 0 &&
                static_cast<std::size_t>(proj.target_id) < ai_.units().size() &&
                ai_.units()[static_cast<std::size_t>(proj.target_id)].is_alive()) {
                const auto& u_pos = ai_.units()[static_cast<std::size_t>(proj.target_id)].position;
                target_pos = math::Vec3{u_pos.x, u_pos.y, u_pos.z};
            } else if (proj.target_category == TargetCategory::Object && proj.target_id >= 0 &&
                       native_ai_bound_ && static_cast<std::size_t>(proj.target_id) < native_ai_.objects.size()) {
                // FUN_10043090: a GT target is its record's chunk centre (FUN_10025970); once the
                // record is destroyed (+0x00 & 4) the accelerations and category clear.
                const auto& object = native_ai_.objects[static_cast<std::size_t>(proj.target_id)];
                if (object.destroyed) proj.target_category = TargetCategory::None;
                else target_pos = object.position;
            } else if (proj.target_category == TargetCategory::Navpoint &&
                       proj.target_id >= 0 &&
                       static_cast<std::size_t>(proj.target_id) < ai_.navpoints().size()) {
                const auto& nav = ai_.navpoints()[static_cast<std::size_t>(proj.target_id)];
                target_pos = math::Vec3{static_cast<float>(nav.x), static_cast<float>(nav.y), static_cast<float>(nav.z)};
            }
        }

        const math::Vec3 prev_pos = proj.position;
        step_combat_projectile(proj, movement_delta, planet_.gravity, target_pos);
        const math::Vec3 next_pos = proj.position;
        if (static const bool trace = std::getenv("MW2_FIRE_TRACE") != nullptr; trace && !proj.active && proj.shooter_id >= 0) {
            const float dx = proj.position.x - state_.pos_x, dy = proj.position.y - state_.pos_y, dz = proj.position.z - state_.pos_z;
            std::fprintf(stderr, "expire tick=%lld shooter=%d wpn=%zu at=(%.0f,%.0f,%.0f) dplayer=%.0f sm=%d\n",
                static_cast<long long>(simulation_ticks_), proj.shooter_id, proj.weapon_id,
                proj.position.x, proj.position.y, proj.position.z, std::sqrt(dx * dx + dy * dy + dz * dz),
                attacker_mover(proj.shooter_id));
        }

        // Bound missions use the native FUN_100427b0 ray dispatch. Without a player
        // model, NPC shots still test the legacy player box below.
        if (native_ai_bound_ && (native_projectile_hit(proj, prev_pos, next_pos) ||
                                 proj.shooter_id < 0 || !player_model_.objects.empty()))
            continue;

        // Check building / GT destructible structure hit (FUN_100252e0)
        if (!building_collider_.empty()) {
            std::int32_t hit_obj_id = -1;
            if (building_collider_.apply_projectile_hit(prev_pos, next_pos, proj.damage, bound_scene_, &hit_obj_id)) {
                if (bound_scene_) rebuild_static_obstacles();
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
        if (proj.position.y < ground_y) {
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
            // Hit-geometry adapter in world units: MGDF radius, ground to clearance.
            const float r = std::max(3.0f, static_cast<float>(physics_.collision_radius));
            const float h = static_cast<float>(physics_.ground_clearance);
            const Aabb3d player_box = h > 0.0f
                ? Aabb3d{{state_.pos_x - r, state_.pos_y - h, state_.pos_z - r},
                         {state_.pos_x + r, state_.pos_y, state_.pos_z + r}}
                : Aabb3d{{state_.pos_x - 3.0f, state_.pos_y, state_.pos_z - 3.0f},
                         {state_.pos_x + 3.0f, state_.pos_y + 12.0f, state_.pos_z + 3.0f}};
            const auto hit = intersect_ray_aabb(ray, player_box);
            // Native-AI shots may strike another NPC first (never the shooter).
            if (native_ai_bound_) {
                Ray3d nearer = ray;
                if (hit.hit) nearer.max_distance = hit.distance;
                if (ai_.resolve_ray_attack(nearer, proj.damage, nullptr,
                        static_cast<std::size_t>(proj.shooter_id)).has_value()) {
                    proj.active = false;
                    hit_effects_.push_back(CombatHitEffect{CombatEffectType::HitSparks, next_pos, 1.2f, 0.4f, 0.0f, true});
                    continue;
                }
            }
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

    // 6. Step AI units and scene tasks. Bound NPCs follow the native order:
    // physics (FUN_10018bc0 -> FUN_100196a0), then FUN_1001a530 controls.
    const math::Vec3 player_pos{state_.pos_x, state_.pos_y, state_.pos_z};
    // Every mover's TSK:3 tasks run in the same FUN_10008c10 pass before physics. A
    // destroyed mover keeps them: FUN_10016690/FUN_100260a0 only swap part geometry
    // under the same objects, and its controller requests neutral (FUN_1000bac0).
    for (std::size_t i = 0; i < ai_.units().size() && i < npc_models_.size(); ++i)
        if (ai_.units()[i].physics_bound) (void)npc_models_[i].gait.advance(elapsed_ticks);
    {
        NativeMoverCollisionPeer player_peer;
        player_peer.object_id = collision_self_id_;
        player_peer.registry_index = 0;
        player_peer.power_state = state_.power_phase == NativePowerPhase::Dying ? 4 : thermal_power_.shutdown ? 3 : 2;
        player_peer.mover_flags_10d = player_shattered_ ? 1u : 0u;
        player_peer.radius = static_cast<float>(physics_.collision_radius);
        player_peer.previous_contact_id = player_contact_mover_; // World +0x7c for the persistent-peer guard.
        player_peer.position = player_pos;
        player_peer.proposed_velocity = state_.native_proposed_velocity;
        player_peer.tonnage = static_cast<std::int32_t>(loadout_.tonnage);
        std::vector<std::pair<std::int32_t, math::Vec3>> kicks;
        (void)advance_native_npc_physics(ai_.units(), player_peer, native_static_obstacles_,
            elapsed_ticks, planet_.gravity > 0.0f ? planet_.gravity : 1.0f, random_,
            falling_damage_enabled_, detached_part_spheres(), &kicks,
            planet_.horizon_distance > 0 ? planet_.horizon_distance : 100000.0f, planet_.slope_threshold,
            [&](std::int32_t id) {
                if (id == collision_self_id_) return shatter_wreck(-1);
                for (std::size_t u = 0; u < ai_.units().size(); ++u)
                    if (static_cast<std::int32_t>(ai_.units()[u].unit_id) == id) return shatter_wreck(static_cast<std::int32_t>(u));
                return false;
            });
        for (const auto& [part, velocity] : kicks) kick_detached_part(part, velocity);
        // Each NPC's FUN_100196a0 contact branch, applied after the physics pass.
        for (std::size_t i = 0; i < ai_.units().size(); ++i)
            if (ai_.units()[i].contact.hit) contact_effects(static_cast<std::int32_t>(i), ai_.units()[i].contact);
        // FUN_100196a0 -> FUN_1001c3d0 for every mover: a landing faster than 5.38 units/tick
        // plays MECMTNSF or MECMTNSH at the feet (the original's lance mates land audibly).
        for (std::size_t i = 0; i < ai_.units().size(); ++i) {
            const auto& unit = ai_.units()[i];
            if (!unit.grounded || unit.landing_velocity >= std::bit_cast<float>(0xc0ac4ec0u)) continue;
            if (unit.remote_slot >= 0 || !unit.is_alive()) continue;
            const auto effect = native_landing_effects(unit.landing_velocity, unit.position, sound_listener_.eye,
                static_cast<float>(unit.physics.ground_clearance), false, false);
            NativeSoundRequest sound;
            sound.kind = NativeSoundRequest::Kind::Positional;
            sound.sound = effect.sound.id;
            sound.half = sound_listener_.cockpit ? 1 : 0;
            sound.position = {unit.position.x, unit.position.y - static_cast<float>(unit.physics.ground_clearance), unit.position.z};
            queue_sound(sound);
        }
        for (std::size_t i = 0; i < ai_.units().size() && i < npc_models_.size(); ++i)
            if (ai_.units()[i].running_cleared) npc_models_[i].gait.pause();
    }
    ai_.step(delta_time, player_pos, &terrain_collider_);
    advance_npc_combat(elapsed_ticks);
    sync_npc_scene_transforms();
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
        register_projectile(cp);
    }
    ai_.npc_projectiles().clear();
    if (!terrain_collider_.empty()) {
        for (auto& npc : ai_.units()) {
            if (!npc.is_alive() || npc.physics_bound) continue;
            const auto sample = terrain_collider_.sample_height(npc.position.x, npc.position.z, npc.position.y);
            if (sample.hit) npc.position.y = sample.ground_y;
        }
    }
    tasks_.step(delta_time, player_pos);
    update_face_cycles();
    if (bound_scene_) {
        // Only a pose that changed recomputes the world matrices, and only a change to an
        // object with geometry or children rebuilds the static obstacles.
        bool scene_dirty = false, obstacles_dirty = false;
        const auto place = [&](SceneObject& obj, const math::Transform& local) {
            if (local.translation.x == obj.local.translation.x && local.translation.y == obj.local.translation.y &&
                local.translation.z == obj.local.translation.z && local.rotation == obj.local.rotation) return;
            obj.local = local;
            scene_dirty = true;
            obstacles_dirty |= !obj.meshes.empty() || std::any_of(bound_scene_->objects.begin(),
                bound_scene_->objects.end(), [&](const SceneObject& child) { return child.parent_id == obj.id; });
        };
        for (const auto& task : tasks_.tasks()) {
            const auto* st = tasks_.find_object_state(task.object_id);
            if (!st) continue;
            for (auto& obj : bound_scene_->objects) {
                if (obj.id != task.object_id) continue;
                auto local = obj.local;
                switch (task.type) {
                    case SceneTaskType::EulerRotation:
                        local.rotation = math::make_transform(st->euler_angles_deg).rotation;
                        place(obj, local);
                        break;
                    case SceneTaskType::FaceColorCycling: // update_face_cycles
                        break;
                    case SceneTaskType::CircularOrbitSweep:
                        // FUN_1000fef0 adds to the node's translation and FUN_1000ff90 multiplies
                        // the turn into its rotation, so the OBJ pose stays underneath.
                        if (task.orbit_flag1 == 0) break;
                        local.translation = {obj.base_local.translation.x + st->orbit_offset.x,
                            obj.base_local.translation.y + st->orbit_offset.y, obj.base_local.translation.z + st->orbit_offset.z};
                        local.rotation = math::compose({obj.base_local.rotation, {}},
                            math::make_transform({0.0f, st->orbit_yaw_deg, 0.0f})).rotation;
                        place(obj, local);
                        break;
                    case SceneTaskType::SplinePathFollower:
                        place(obj, math::make_transform(st->euler_angles_deg, st->position));
                        break;
                    case SceneTaskType::KeyframeAnimation:
                    case SceneTaskType::PositionalSound:
                        break;
                }
                break;
            }
        }
        if (scene_dirty) recompute_scene_world_transforms(*bound_scene_);
        if (obstacles_dirty) rebuild_static_obstacles();
        // 0x100048db: this update's frame stores the light object's position for the next.
        light_object_previous_ = light_object_current_;
        if (bound_scene_->light_object_id >= 0)
            for (const auto& obj : bound_scene_->objects) {
                if (obj.id != bound_scene_->light_object_id) continue;
                // FUN_10025970: the chunk's node centre (+0x34), or its position without one.
                const auto sphere = native_object_bound_sphere(obj);
                light_object_current_ = sphere ? sphere->center : obj.world.translation;
                break;
            }
    }

    // 7. Update mission timer
    mission_.update(delta_time);
    process_native_notifications();
    update_sound_emitters();
    dispatch_native_sounds();
}

void Simulation::apply_cheat(NativeCheat cheat) {
    // FUN_10035940: each code's effect and its FUN_10002c00 line (font 1, 0x16a ticks unless noted).
    const auto say = [&](const char* text, std::int32_t ticks = 0x16a, std::int32_t priority = 0x32) {
        (void)hud_text_.show(text, 1, ticks, priority, simulation_ticks_);
    };
    auto config = difficulty_config_;
    const auto target = [&]() -> std::int32_t { // FUN_1001dac0: the player's mech target (+0xdc).
        if (!native_ai_bound_ || native_ai_.player < 0) return -1;
        const auto word = native_ai_.movers[static_cast<std::size_t>(native_ai_.player)].current;
        return ((word >> 8) & 0xf) == 2 ? static_cast<std::int32_t>(word & 0xff) : -1;
    };
    switch (cheat) {
    case NativeCheat::Blorb:
        config[1] = config[1] == 0;
        set_difficulty_config(config);
        say(config[1] ? "Invulnerability ON" : "Invulnerability OFF");
        return;
    case NativeCheat::Lemmy:
        infinite_jump_fuel_ = true;
        if (control_record_) control_record_->set_b(native_control::kJetPack, 1); // 0x100359cf
        config[1] = 1; config[0] = 1; config[4] = 0;
        set_difficulty_config(config);
        say("Invulnerable, Lot's o' Ammo, No Heat, & Jets");
        return;
    case NativeCheat::Cia:
        config[0] = config[0] == 0;
        set_difficulty_config(config);
        say(config[0] ? "Unlimited Ammo ON" : "Unlimited Ammo OFF");
        return;
    case NativeCheat::Coldmiser:
        config[4] = config[4] == 0;
        set_difficulty_config(config);
        say(config[4] ? "Heat tracking ON" : "Heat tracking OFF");
        return;
    case NativeCheat::Dei: say("F E I F"); return;
    case NativeCheat::Enolagay: { // FUN_10044750 on the target mover.
        const auto mover = target();
        if (mover < 0) return;
        nuke_mover(mover);
        return;
    }
    case NativeCheat::Flygirl: // 0x10035ae3
        if (control_record_) control_record_->set_b(native_control::kJetPack, 1);
        say("Jumpjets");
        return;
    case NativeCheat::Front:
        forward_rear_view_ = !forward_rear_view_;
        say(forward_rear_view_ ? "forward view instead of rear ON" : "forward view instead of rear OFF");
        return;
    case NativeCheat::Fuck:
    case NativeCheat::Shit: say("Freebirth vulgarity will not be tolerated!"); return;
    case NativeCheat::Gankem: { // FUN_10016690(player, target)
        const auto mover = target();
        if (mover < 0) return;
        for (std::size_t u = 0; u < ai_.units().size() && u < mover_unit_.size(); ++u) {
            if (static_cast<std::size_t>(mover) >= mover_unit_.size() || mover_unit_[static_cast<std::size_t>(mover)] != static_cast<std::int32_t>(u)) continue;
            auto& unit = ai_.units()[u];
            NativeDamageContext context; context.player = false;
            // FUN_10016690 keeps the attacker at object +0x114 for the wreck's effects and their kill
            // credit. The port holds it as a shooter (-1 the player, else a unit index), so the
            // player's mover id here would name unit 0.
            context.victim_id = part_owner_npc(u); context.attacker_id = -1;
            const auto result = native_destroy_mech(unit.damage, context);
            damage_events_.insert(damage_events_.end(), result.events.begin(), result.events.end());
            detach_zones(static_cast<std::int32_t>(u), result.events);
            unit.health.read_native_health(unit.damage);
            if (result.destroyed) {
                record_mover_destroyed(mover, native_ai_.player, false);
                report_npc_destroyed(u);
            }
        }
        return;
    }
    case NativeCheat::Hangaround:
        native_debug_ = !native_debug_;
        say(native_debug_ ? "That's better........" : "Now how do I win!", 0xb5);
        return;
    case NativeCheat::Icanthackit: native_orders_.set_success_override(true); return;
    case NativeCheat::Idkfa:
        say("This ain't DOOM, Bub.", 0x16a, 0x50);
        dispatch_command(CommandId::Eject);
        return;
    case NativeCheat::Lairdo:
        native_ai_.any_target = !native_ai_.any_target;
        say("ATTENTION ENEMIES: Don't mess with the blimp.", 0xb5);
        return;
    case NativeCheat::Meepmeep:
        time_compression_key_ = !time_compression_key_;
        say(time_compression_key_ ? "Time Compression key enabled" : "Time Compression key disabled", 0xb5);
        return;
    case NativeCheat::Michelin:
        bounding_spheres_ = !bounding_spheres_;
        say("bounding spheres");
        return;
    case NativeCheat::Mightymouse:
        infinite_jump_fuel_ = !infinite_jump_fuel_;
        say(infinite_jump_fuel_ ? "Infinite Jumpjet juice ON" : "Infinite Jumpjet juice OFF");
        return;
    case NativeCheat::Tinkerbell:
        native_camera_request(native_hud_.camera, 2, native_hud_.death_view); // FUN_1002d070(2)
        say("Free-eye mode ON");
        return;
    case NativeCheat::Xray:
        xray_ = true;
        say("X-Ray vision enabled");
        return;
    case NativeCheat::Zmak:
        time_expansion_ = !time_expansion_;
        say(time_expansion_ ? "Time expansion enabled" : "Time expansion disabled");
        return;
    }
}

void Simulation::advance_nuke(std::int32_t elapsed_ticks) {
    // FUN_10044860: while the blast lasts its sphere grows 200 a tick to its limit and burns
    // mechs, ground targets and detached parts at 0.0625 a tick (not gated by config +2).
    if (nuke_.remaining <= 0) return;
    nuke_.radius = std::min(nuke_.radius + static_cast<float>(elapsed_ticks * 200), nuke_.max_radius);
    native_effects_.areas.push_back({nuke_.center, nuke_.radius, static_cast<float>(elapsed_ticks) * 0.0625f, -2, true});
    nuke_.remaining -= elapsed_ticks;
}

void Simulation::set_difficulty_config(std::span<const std::uint8_t> bytes) {
    difficulty_config_.fill(0);
    std::copy_n(bytes.begin(), std::min(bytes.size(), difficulty_config_.size()), difficulty_config_.begin());
    damage_context_.damage_immune = difficulty_config_[1] != 0;
    masc_malfunction_enabled_ = difficulty_config_[1] == 0;
    falling_damage_enabled_ = difficulty_config_[3] != 0;
    thermal_difficulty_ = difficulty_config_[5] == 0 ? ThermalDifficulty::Easy
        : difficulty_config_[5] == 1 ? ThermalDifficulty::Normal : ThermalDifficulty::Hard;
    // A config set after the mission bound moves the armor to its multipliers.
    if (native_ai_bound_) {
        scale_player_armor();
        for (std::size_t i = 0; i < ai_.units().size(); ++i) scale_unit_armor(i);
    }
}

void Simulation::attach_sound(NativeSoundRuntime* runtime) {
    sound_runtime_ = runtime;
    messages_.set_voice(runtime);
    pending_sounds_.clear();
    sound_requests_.clear();
    sound_emitters_.clear();
    sound_emitter_due_.clear();
    face_cycles_.clear();
}

void Simulation::show_message_text() {
    // The queue's text-only start (FUN_10030230 at 0x1003039e, without the voice system)
    // installs each shown message into the FUN_10002c00 slots with font 0 (1), 0x712 ticks
    // and priority 0x32.
    const auto& history = messages_.history();
    shown_messages_ = std::min(shown_messages_, history.size());
    for (; shown_messages_ < history.size(); ++shown_messages_)
        (void)hud_text_.show(history[shown_messages_], 0, 0x712, 0x32, simulation_ticks_);
}

void Simulation::present_native_audio() {
    const auto& camera=native_hud_.camera;
    sound_listener_={camera.camera.position,camera.camera.yaw,camera.cockpit_view};
    for(const auto& event:native_hud_.camera.events) {
        if(event.kind==NativeCameraEvent::Kind::Voice)
            (void)messages_.push_message(event.id,-1,simulation_ticks_);
        else {NativeSoundRequest request;request.sound=event.id;queue_sound(request);}
    }
    native_hud_.camera.events.clear();
    for(const auto& event:native_overlays_.events) {
        NativeSoundRequest request;request.sound=event.id;
        request.kind=NativeSoundRequest::Kind::Positional;
        request.position=sound_listener_.eye;
        queue_sound(request);
    }
    native_overlays_.events.clear();
    // FUN_10030750's previews when a slider moves: effects FUN_10031830 (0xd2), voice
    // FUN_100303e0 (0x36 while the voice flag is set, else 0x54), both FUN_100316e0 at 100.
    // Music only changes the CD volume (FUN_1002ff30), which the host applies every frame.
    for(const auto& [setting,value]:native_overlays_.live_changes) {
        NativeSoundRequest request;
        if(setting==NativeMenuSetting::Effects) {request.sound=0xd2;request.draws_rate=true;} // FUN_10031830
        else if(setting==NativeMenuSetting::Voice) request.sound=value!=0?0x36:0x54;
        else continue;
        queue_sound(request);
    }
    native_overlays_.live_changes.clear();
    process_native_notifications();
    dispatch_native_sounds();
    show_message_text();
}

void Simulation::report_night_vision() {
    NativeSoundRequest request; // 0x100083f0: FUN_10031960(0xb2, 100, 0x40, 5, 0x50).
    request.sound = 0xb2;
    queue_sound(request);
    (void)messages_.push_message(0x1c, 1, simulation_ticks_);
}

void Simulation::process_native_notifications() {
    // Damage dispatchers recorded by native_damage: FUN_10030660 (channel -1), FUN_10030690,
    // FUN_10031960(id, 100, 0x40, 5, 0x50) and 0x10016f64's FUN_100319f0 at mover - eye.
    for (; notified_damage_events_ < damage_events_.size(); ++notified_damage_events_) {
        const auto& event = damage_events_[notified_damage_events_];
        if (event.kind != NativeDamageEventKind::Sound) continue;
        NativeSoundRequest request;
        request.sound = event.value;
        switch (event.native_function) {
        case 0x10030660: (void)messages_.push_message(event.value, -1, simulation_ticks_); break;
        case 0x10030690: (void)messages_.push_critical(event.value, simulation_ticks_); break;
        case 0x10031960: queue_sound(request); break;
        case 0x100319f0:
            request.kind = NativeSoundRequest::Kind::Positional;
            request.position = {state_.pos_x, state_.pos_y, state_.pos_z};
            request.reversed = true;
            queue_sound(request);
            break;
        default: break;
        }
    }
    // Radar/map requests recorded by the HUD state machines (FUN_10031960 at 100, 0x40,
    // 5, 0x50; FUN_10030660 with channel -1).
    auto& events = native_hud_.events;
    if (notified_hud_events_ > events.size()) notified_hud_events_ = 0;
    for (; notified_hud_events_ < events.size(); ++notified_hud_events_) {
        const auto& event = events[notified_hud_events_];
        if (event.kind == NativeHudEvent::Kind::Voice) {
            (void)messages_.push_message(event.id, -1, simulation_ticks_);
            continue;
        }
        NativeSoundRequest request;
        request.sound = event.id;
        request.volume = event.volume;
        queue_sound(request);
    }
}

void Simulation::queue_sound(const NativeSoundRequest& request) {
    if (native_sound_draws_rate(request, sound_listener_)) {
        if (static const bool trace = std::getenv("MW2_RNG_TRACE") != nullptr; trace)
            std::fprintf(stderr, "rng sound=0x%x kind=%d\n", request.sound, static_cast<int>(request.kind));
        (void)random_.next(10);
    }
    if (sound_runtime_) pending_sounds_.push_back(request);
}

void Simulation::dispatch_native_sounds() {
    if (!sound_runtime_) return;
    sound_requests_ = std::exchange(pending_sounds_, {});
    static const bool trace_sounds = std::getenv("MW2_SOUND_TRACE") != nullptr;
    for (const auto& request : sound_requests_) {
        const int result = sound_runtime_->request(request, sound_listener_);
        if (trace_sounds)
            std::fprintf(stderr, "sound tick=%lld id=0x%x kind=%d pri=0x%x half=%d pos=(%.0f,%.0f,%.0f) eye=(%.0f,%.0f,%.0f) -> %d\n",
                static_cast<long long>(simulation_ticks_), request.sound, static_cast<int>(request.kind),
                request.priority, static_cast<int>(request.half), request.position.x, request.position.y, request.position.z,
                sound_listener_.eye.x, sound_listener_.eye.y, sound_listener_.eye.z, result);
        if (trace_sounds && result == NativeSoundRuntime::kBusy) {
            const auto channels = sound_runtime_->channels();
            for (std::size_t c = 0; c < kNativeSoundPoolChannels; ++c)
                std::fprintf(stderr, "  busy ch=%zu active=%d sound=0x%x pri=0x%x start=%d\n", c, channels[c].active ? 1 : 0,
                    static_cast<unsigned>(channels[c].sound), channels[c].priority, channels[c].start);
        }
    }
    sound_runtime_->service(sound_listener_);
    // FUN_10030c20 after FUN_10031500: every 0x389 ticks (first armed by FUN_10030bf0), a
    // mover other than the player that targets it (+0x14e) in AI state 2 or 3 within
    // +0xc4 <= 150000 (an integer compare of the float bits) plays MISLTRCK,
    // FUN_10031960(0x100, 100), unless the player has +0x14 & 0x16.
    if (!track_warning_tick_) track_warning_tick_ = simulation_ticks_ + 0x389;
    if (*track_warning_tick_ <= simulation_ticks_) {
        track_warning_tick_ = simulation_ticks_ + 0x389;
        const auto player = native_ai_.player;
        if (native_ai_bound_ && player >= 0 && static_cast<std::size_t>(player) < native_ai_.movers.size()) {
            const auto& self = native_ai_.movers[static_cast<std::size_t>(player)];
            const bool tracked = std::any_of(native_ai_.movers.begin(), native_ai_.movers.end(), [&](const auto& m) {
                return m.id != player && (m.target & 0xff) == player && (m.state == 2 || m.state == 3) &&
                    std::bit_cast<std::int32_t>(m.distance) <= 0x48127c00;
            });
            if (!self.hidden && !self.destroyed && !self.flag10 && tracked) {
                NativeSoundRequest request;
                request.sound = 0x100;
                request.priority = 0x32;
                sound_runtime_->request(request, sound_listener_);
            }
        }
    }
}

// FUN_1000edc0, the TSK type 1 handler: it rewrites the attribute words of its object's mesh
// (FUN_100295a0) from its list of numbers, shifted one face along for every period of the tick
// counter (native_face_cycle_word). The words are mode 0, so a mesh the file stores as outlines
// (mode 2: Golden Spade's shield dome TL1SHIEL, every word 0x2070) is drawn as flat palette
// colours that run round it. FUN_10008c10 runs the handler once its due tick comes round and
// sets it the TSK period word ahead (FUN_10008ac0: due at once), and FUN_10025260 runs a
// chunk's list only while the chunk is loaded.
//
// The mesh is the node's current level (+0x20): the level created last (FUN_10029110) until a
// draw picks one (FUN_10029b30). The handler reads the face count once, from the level current
// on its first run (0x1000ef13, kept while it is not -1), and from then on writes that many
// faces of whichever level is current, as far as that level has them (FUN_100295a0's bound).
// Golden Spade's plasma slabs (S_APOWRA..D: a four-face slab, then a one-face far level) so
// cycle one face only: the far quad, and the near slab's top with its sides left as stored.
void Simulation::update_face_cycles() {
    if (!bound_scene_) return;
    std::size_t index = 0;
    for (const auto& task : tasks_.tasks()) {
        if (task.type != SceneTaskType::FaceColorCycling) continue;
        if (index == face_cycles_.size()) face_cycles_.push_back({simulation_ticks_, -1});
        auto& cycle = face_cycles_[index++];
        if (simulation_ticks_ < cycle.due || task.face_words.empty()) continue;
        if (task.chunk && tasks_.paused(task.object_id)) continue;
        cycle.due = simulation_ticks_ + task.param1;
        for (auto& object : bound_scene_->objects) {
            if (object.id != task.object_id) continue;
            // A level is one mesh block: its WTBOs' faces are numbered on from one another
            // (FUN_10029380 appends to the block's face array).
            const auto levels = native_mesh_levels(object);
            if (levels.empty()) break;
            const auto drawn = drawn_levels_.find(object.id);
            auto current = levels.front();
            for (const auto& level : levels) {
                if (drawn != drawn_levels_.end() ? level.begin == drawn->second : level.begin > current.begin) current = level;
            }
            std::int32_t faces = 0;
            for (std::size_t m = current.begin; m < current.end; ++m)
                faces += static_cast<std::int32_t>(object.meshes[m].faces.size());
            if (cycle.count < 0) cycle.count = faces;
            std::int32_t face = 0;
            for (std::size_t m = current.begin; m < current.end && face < cycle.count; ++m)
                for (auto& f : object.meshes[m].faces) {
                    if (face >= cycle.count) break;
                    f.attr = native_face_cycle_word(task, static_cast<std::size_t>(face++), simulation_ticks_);
                }
            break;
        }
    }
}

// FUN_1000f370, the TSK type 4 handler, on its chunk's task list: each update moves its
// emitter's sample and draws FUN_10031a50's rate. Presenting audio does not run it.
void Simulation::update_sound_emitters() {
    if (!sound_runtime_) return;
    // One record per TSK type 4 task in task order. FUN_10025260 runs a chunk's list only while
    // the chunk is not hidden (+0x0c & 0x800), and FUN_10008c10 runs a task once its due tick
    // comes round, then sets it the TSK period word ahead (PINKSCN1's 1376258 sound: 20 ticks).
    // A task whose object was not in the load's chunk table has no emitter: FUN_1000f370's
    // init returns 0 and FUN_10008ac0 drops it (BRONSCN1's helicopter units).
    static const bool trace = std::getenv("MW2_SOUND_TRACE") != nullptr;
    std::size_t index = 0;
    for (const auto& task : tasks_.tasks()) {
        if (task.type != SceneTaskType::PositionalSound || !task.chunk) continue;
        if (index == sound_emitters_.size()) {
            NativeSoundEmitter emitter;
            emitter.max_distance = static_cast<std::int32_t>(task.max_sound_distance) * 100;
            emitter.object = task.object_id;
            emitter.enabled = task.sound_loop; // The third "%d" field.
            emitter.sound = sound_runtime_->sound_id(task.sound_name);
            if (trace)
                std::fprintf(stderr, "emitter object=%d sound=%s(%d) range=%d enabled=%d period=%u\n", emitter.object,
                    task.sound_name.c_str(), emitter.sound, emitter.max_distance, emitter.enabled, task.param1);
            sound_emitters_.push_back(emitter);
            sound_emitter_due_.push_back(simulation_ticks_); // FUN_10008ac0: due at once.
        }
        auto& due = sound_emitter_due_[index];
        auto& emitter = sound_emitters_[index++];
        const SceneObject* object = nullptr;
        if (bound_scene_)
            for (const auto& candidate : bound_scene_->objects)
                if (candidate.id == task.object_id) { object = &candidate; break; }
        // A destroyed GT chunk's list is freed before the chunk is hidden: FUN_10025350 ->
        // FUN_100252a0 -> FUN_10008ba0, whose FUN_10008b40 runs each handler in mode 2
        // (0x10008b80), and FUN_1000f370's mode 2 stops the sample (FUN_10031d00).
        const bool freed = bound_scene_ && std::any_of(bound_scene_->ground_targets.begin(),
            bound_scene_->ground_targets.end(), [&](const auto& gt) {
                return gt.intact_object_id == task.object_id && gt.destroyed;
            });
        if (freed) {
            sound_runtime_->stop_emitter(emitter);
            continue;
        }
        if (object && object->hidden) continue;
        if (due > simulation_ticks_) continue;
        due = simulation_ticks_ + task.param1;
        if (!object || !emitter.enabled) {
            sound_runtime_->stop_emitter(emitter);
            continue;
        }
        const auto channel = emitter.channel;
        sound_runtime_->update_emitter(emitter, object->world.translation, sound_listener_, random_);
        if (trace && channel != emitter.channel) {
            const auto& at = object->world.translation;
            const auto& eye = sound_listener_.eye;
            std::fprintf(stderr, "emitter tick=%lld object=%d channel %d -> %d at=(%.0f,%.0f,%.0f) distance=%.0f\n",
                static_cast<long long>(simulation_ticks_), emitter.object, channel, emitter.channel, at.x, at.y, at.z,
                std::sqrt((at.x - eye.x) * (at.x - eye.x) + (at.y - eye.y) * (at.y - eye.y) + (at.z - eye.z) * (at.z - eye.z)));
        }
    }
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

    // With MTBL orders bound, FUN_1000b1e0's player-team status (+0x38) decides the
    // mission; the OBJL MissionManager remains the adapter for scenes without orders.
    const auto* orders = native_ai_bound_ ? native_orders_.team(native_orders_.player_team()) : nullptr;
    if (orders) {
        hud.mission_status = orders->mission_status == 2 ? "MISSION SUCCESSFUL"
            : orders->mission_status == 3 || orders->mission_status == 4 ? "MISSION FAILED"
            : "OBJECTIVE: IN PROGRESS";
    } else if (mission_.is_success()) {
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

void Simulation::reset_npc_combat() {
    const auto& units = ai_.units();
    npc_combat_states_.assign(units.size(), NativeNpcCombatState{});
    npc_weapon_slots_.assign(units.size(), {});
    npc_slot_locked_.assign(units.size(), {});
    npc_shot_target_.assign(units.size(), {});
    for (std::size_t i = 0; i < units.size(); ++i) {
        npc_combat_states_[i].skill = units[i].native_skill;
        auto& slots = npc_weapon_slots_[i];
        // FUN_1003efc0 fills the MEK's records into a table of ten, the rest dead (+8 = -1);
        // the class's init then sets the count (+0xa8): FUN_10021ff0 (class 7) none,
        // FUN_10021b80 (class 3, turrets and dropships) all ten, so FUN_10023570 tries ten
        // records and FUN_10020b50 calls a class-3 mover without weapons exhausted.
        const auto count = units[i].mover_class == 7 ? 0 : std::min(units[i].loadout.weapons.size(), kNativeWeaponSlots);
        for (std::size_t w = 0; w < count; ++w) {
            const auto& hp = units[i].loadout.weapons[w];
            NativeNpcWeaponSlot slot;
            slot.weapon = find_weapon_by_id(static_cast<std::size_t>(hp.weapon_id));
            slot.group = 0; // FUN_1003efc0 starts every record in group 0.
            slots.push_back(slot);
        }
        if (units[i].mover_class == 3)
            while (slots.size() < kNativeWeaponSlots) {
                NativeNpcWeaponSlot dead;
                dead.enabled = false;
                slots.push_back(dead);
            }
        npc_slot_locked_[i].assign(slots.size(), false);
        npc_shot_target_[i].assign(slots.size(), kAiNoTarget);
    }
    npc_victim_heat_.assign(units.size(), 0.0f);
    NativeConvergence convergence; // FUN_10018de0 stamps both interpolators at creation.
    convergence.range.last = convergence.hit.last = simulation_ticks_;
    npc_convergence_.assign(units.size(), convergence);
}

void Simulation::place_teams_at_drop_navs(const Scene& scene, std::int32_t player_gps) {
    // SimMain (0x1000959d) calls FUN_1000a1c0 for every team: when the drop order's
    // target list (+0x128 count, +0x129 index, +0x12a category) starts with a navpoint,
    // FUN_10019190 puts the leader there with the nav's heading; otherwise at the origin.
    // Each member then takes its FTBL offset through the leader's matrix
    // (FUN_10019280), the nav's height and its slot's absolute heading.
    for (std::size_t t = 0; t < native_ai_.teams.size(); ++t) {
        const auto& team = native_ai_.teams[t];
        if (team.leader < 0 || static_cast<std::size_t>(team.leader) >= native_ai_.movers.size()) continue;
        math::Vec3 at{};
        float heading = 0.0f;
        const auto* orders = native_orders_.team(static_cast<std::int32_t>(t));
        if (orders && !orders->orders.empty() && !orders->orders.front().targets.empty()) {
            const auto id = orders->orders.front().targets.front();
            const auto nav = static_cast<std::size_t>(id & 0xff);
            if ((id >> 8) == 1 && nav < scene.navpoints.size()) {
                const auto& n = scene.navpoints[nav];
                at = {static_cast<float>(n.x), static_cast<float>(n.y), static_cast<float>(n.z)};
                heading = static_cast<float>(n.yaw_deg);
            }
        }
        const auto leader = math::make_transform({0.0f, heading, 0.0f}, at);
        // The leader is placed first; its matrix positions the rest.
        std::vector<std::int32_t> order{team.leader};
        for (const auto member : team.members) if (member != team.leader) order.push_back(member);
        for (const auto member : order) {
            if (member < 0 || static_cast<std::size_t>(member) >= native_ai_.movers.size()) continue;
            auto& m = native_ai_.movers[static_cast<std::size_t>(member)];
            math::Vec3 p = at;
            float yaw = heading;
            if (member != team.leader) {
                const auto slot = static_cast<std::size_t>(std::clamp(m.formation_slot, 0, 7));
                const auto offset = leader.apply({team.formation_x[slot], 0.0f, team.formation_z[slot]});
                p = {offset.x, at.y, offset.z};
                yaw = team.formation_angle[slot];
            }
            m.position = p;
            m.heading_deg = yaw;
            if (member == player_gps) {
                state_.pos_x = p.x; state_.pos_z = p.z;
                state_.pos_y = p.y + static_cast<float>(physics_.ground_clearance);
                state_.heading_deg = yaw;
                spawn_pose_ = {state_.pos_x, state_.pos_y, state_.pos_z, state_.heading_deg};
            } else if (static_cast<std::size_t>(member) < mover_unit_.size() && mover_unit_[static_cast<std::size_t>(member)] >= 0) {
                auto& unit = ai_.units()[static_cast<std::size_t>(mover_unit_[static_cast<std::size_t>(member)])];
                unit.position = {p.x, p.y + static_cast<float>(unit.physics.ground_clearance), p.z};
                unit.heading_deg = yaw;
            }
        }
    }
}

void Simulation::bind_native_ai(const Scene& scene, std::int32_t player_gps) {
    native_ai_ = NativeAiWorld{};
    native_orders_ = NativeOrderSystem{};
    hud_mover_text_.clear();
    hud_nav_text_.clear();
    hud_object_text_.clear();
    mover_unit_.assign(scene.gps_units.size(), -1);
    for (std::size_t i = 0; i < unit_mover_.size(); ++i)
        mover_unit_[static_cast<std::size_t>(unit_mover_[i])] = static_cast<std::int32_t>(i);
    bool has_orders = false;
    for (const auto& event : scene.order_events) has_orders = has_orders || event.kind == SceneOrderEvent::Kind::Mtbl;
    if (player_gps < 0 || !has_orders) return;

    // STAR records define teams (affiliation at +0, alliance at +4, formation name at +8).
    auto upper = [](std::string text) { for (auto& c : text) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c))); return text; };
    // DAT_101807f8 (0x1003d0d1..0x1003d0e6): every GPS record whose +0x0e is 0 stores its star
    // there (0 for a star past 15), so the last human slot's star is the player team.
    std::size_t player_team = 0;
    for (const auto& gps : scene.gps_units)
        if (gps.is_ai == 0) player_team = gps.star_id < 16 ? gps.star_id : 0u;
    for (const auto& event : scene.order_events) {
        if (event.kind != SceneOrderEvent::Kind::Star) continue;
        for (std::size_t off = 0; off + 24 <= event.payload.size(); off += 24) {
            const auto record = native_ai_.teams.size();
            NativeAiTeam team;
            team.affiliation = static_cast<std::int32_t>(event.payload[off] | event.payload[off + 1] << 8 |
                event.payload[off + 2] << 16 | static_cast<std::uint32_t>(event.payload[off + 3]) << 24);
            team.alliance = static_cast<std::int32_t>(event.payload[off + 4] | event.payload[off + 5] << 8 |
                event.payload[off + 6] << 16 | static_cast<std::uint32_t>(event.payload[off + 7]) << 24);
            // FUN_100408e0: DAT_10113e30[affiliation] = alliance. Jade Falcon missions give the
            // player's team affiliation 1, so their Wolf objects (AFFL 0) are the enemy's.
            if (team.affiliation >= 0 && static_cast<std::size_t>(team.affiliation) < native_ai_.affiliation_alliance.size())
                native_ai_.affiliation_alliance[static_cast<std::size_t>(team.affiliation)] = team.alliance;
            std::string name;
            for (std::size_t c = off + 8; c < off + 24 && event.payload[c] != 0; ++c) name += static_cast<char>(event.payload[c]);
            // FUN_100408e0: the -OF= name for the player's record, -OE= for every other one.
            const auto& override_name = record == player_team ? player_formation_ : other_formation_;
            if (!override_name.empty()) name = override_name;
            for (const auto& formation : scene.formations) { // FUN_10018f70
                if (upper(formation.name) != upper(name)) continue;
                team.formation=static_cast<std::int32_t>(&formation-scene.formations.data());
                for (std::size_t k = 0; k < formation.slots.size() && k < 8; ++k) {
                    team.formation_x[k] = formation.slots[k].offset_x;
                    team.formation_z[k] = formation.slots[k].offset_z;
                    team.formation_angle[k] = formation.slots[k].angle_deg;
                }
                break;
            }
            native_ai_.teams.push_back(team);
        }
    }
    native_ai_.movers.resize(scene.gps_units.size());
    native_ai_.player = player_gps;
    for (std::size_t i = 0; i < scene.gps_units.size(); ++i) {
        const auto& gps = scene.gps_units[i];
        auto& m = native_ai_.movers[i];
        m.id = static_cast<std::int32_t>(i);
        m.team = gps.star_id < 16 ? gps.star_id : 0;
        const bool has_unit = mover_unit_[i] >= 0;
        m.controller = gps.is_ai;
        m.ai = has_unit && gps.is_ai == 2;
        // Object +0x00 is the model's GP class (FUN_1003bb70 0x1003c578).
        const Scene* model = has_unit ? &npc_models_[static_cast<std::size_t>(mover_unit_[i])].scene
            : static_cast<std::int32_t>(i) == player_gps ? &player_model_ : nullptr;
        if (model && model->mover_class > 0) m.kind = model->mover_class;
        m.sensor_flags = gps.object_flags; // 0x1003d147: object +0x14 from GPS +0x1a.
        // FUN_1003efc0 stores the FUN_1003f830 rating at +0x150.
        m.rating = has_unit ? ai_.units()[static_cast<std::size_t>(mover_unit_[i])].loadout.native_rating
            : static_cast<std::int32_t>(i) == player_gps ? loadout_.native_rating : 0;
        m.position = {gps.spawn_position.x, gps.spawn_position.y, gps.spawn_position.z};
        m.heading_deg = gps.spawn_yaw_deg;
        if (static_cast<std::size_t>(m.team) >= native_ai_.teams.size()) native_ai_.teams.resize(static_cast<std::size_t>(m.team) + 1);
        auto& team = native_ai_.teams[static_cast<std::size_t>(m.team)];
        if (team.members.size() < 8) m.formation_slot = static_cast<std::int32_t>(team.members.size()); // FUN_10019090
        team.members.push_back(m.id);
        if (gps.is_leader == 1) { // FUN_100190c0 re-centres the formation on the leader's slot.
            team.leader = m.id;
            const auto slot = static_cast<std::size_t>(std::clamp(m.formation_slot, 0, 7));
            const float x = team.formation_x[slot], z = team.formation_z[slot];
            for (std::size_t k = 0; k < 8; ++k) { team.formation_x[k] -= x; team.formation_z[k] -= z; }
        }
    }
    for (const auto& nav : scene.navpoints) {
        NativeAiNav record;
        record.exists = nav.type;
        record.owner = nav.flags;
        record.team = nav.team;
        record.radius = static_cast<float>(nav.radius);
        record.position = {static_cast<float>(nav.x), static_cast<float>(nav.y), static_cast<float>(nav.z)};
        record.flags = nav.native_flags;
        native_ai_.navs.push_back(record);
    }
    // FUN_10021110 strings, each copied with strncpy(0x16) and a 22nd-byte terminator.
    const auto hud_text = [](const std::string& text, std::size_t limit) { return text.substr(0, std::min(text.size(), limit)); };
    hud_mover_text_.clear();
    for (const auto& gps : scene.gps_units) // 0x1003d152/0x1003d172: payload +0x2e -> +0xe8, +0x44 -> +0xfe.
        hud_mover_text_.push_back({hud_text(gps.callsign, 21), hud_text(gps.pilot_name, 21)});
    hud_nav_text_.clear();
    for (const auto& nav : scene.navpoints) // 0x1003cc8c: payload +0x1c -> nav +0x28 (HUD +0x04); +0x3e unwritten.
        hud_nav_text_.push_back({hud_text(nav.name, 21), {}});
    hud_object_text_.clear();
    for (const auto& gt : scene.ground_targets) // 0x1003c921/0x1003c937: payload +0x18 -> +0x14, +0x2e -> +0x2a.
        hud_object_text_.push_back({hud_text(gt.name, 21), hud_text(gt.contents, 21)});
    // A hidden chunk's children are unloaded with it (FUN_100254e0 -> FUN_10025900).
    std::unordered_map<std::int32_t, const SceneObject*> objects_by_id;
    for (const auto& o : scene.objects) objects_by_id.emplace(o.id, &o);
    const auto unloaded = [&](const SceneObject& o) {
        const SceneObject* node = &o;
        for (std::size_t n = 0; node && n <= scene.objects.size(); ++n) {
            if (node->hidden) return true;
            const auto parent = objects_by_id.find(node->parent_id);
            node = parent == objects_by_id.end() || parent->second == node ? nullptr : parent->second;
        }
        return false;
    };
    for (const auto& gt : scene.ground_targets) {
        NativeAiObject object;
        if (const auto found = objects_by_id.find(gt.intact_object_id); found != objects_by_id.end()) {
            const auto& o = *found->second;
            object.position = o.world.translation;
            // FUN_1003d450 (0x1003d506..0x1003d526), the start census: +0x10 is __ftol of the
            // intact chunk's sphere radius (node +0x6c -> +0x40), left 0 when the chunk has no
            // node or geometry (a piece under hidden rubble). Nothing else writes it.
            if (!unloaded(o))
                if (const auto sphere = native_object_bound_sphere(o))
                    object.radius = static_cast<float>(static_cast<std::int32_t>(sphere->radius));
        }
        object.destroyed = gt.destroyed;
        object.flags = gt.flags;
        object.team = gt.team;
        native_ai_.objects.push_back(object);
    }
    ground_target_scene_objects_.assign(scene.ground_targets.size(), -1);
    for (std::size_t i = 0; i < scene.ground_targets.size(); ++i)
        for (std::size_t k = 0; k < scene.objects.size(); ++k)
            if (scene.objects[k].id == scene.ground_targets[i].intact_object_id) {
                ground_target_scene_objects_[i] = static_cast<std::int32_t>(k);
                break;
            }
    index_ground_target_obstacles(); // The ray-node centres replace the translations.
    std::vector<std::int32_t> identity(scene.gps_units.size());
    for (std::size_t i = 0; i < identity.size(); ++i) identity[i] = static_cast<std::int32_t>(i);
    native_orders_.load(scene.order_events, identity, static_cast<std::int32_t>(player_team));
    native_ai_.orders = &native_orders_;
    place_teams_at_drop_navs(scene, player_gps);
    native_ai_.ait_tables = ai_.ait_tables();
    native_ai_.random = &random_;
    native_ai_.now = simulation_ticks_;
    if (ai_pilot_) { // Harness: the player's mover takes AI tables and state.
        native_ai_.pilot_player = true;
        native_ai_.movers[static_cast<std::size_t>(player_gps)].ai = true;
        native_ai_.movers[static_cast<std::size_t>(player_gps)].controller = 2;
    }
    for (std::size_t i = 0; i < scene.gps_units.size(); ++i)
        native_ai_initialize(native_ai_, native_ai_.movers[i], std::span<const std::uint16_t, 8>(scene.gps_units[i].ai_words));
    native_ai_.fire_attempt = [this](NativeAiMover& m, float relative) {
        if (m.id == native_ai_.player) return; // The harness pilot aims and fires each update.
        const auto unit = mover_unit_[static_cast<std::size_t>(m.id)];
        auto& state = npc_combat_states_[static_cast<std::size_t>(unit)];
        state.next_attempt_tick = m.next_attempt;
        // FUN_10023460 only ever sets control +0x25, in the record the think cleared
        // (FUN_10013720); the trigger is not held from an earlier attempt.
        state.trigger = m.controls.trigger;
        NativeNpcFireInput input;
        input.now_tick = simulation_ticks_;
        input.relative_bearing_deg = relative;
        input.torso_azimuth_deg = ai_.units()[static_cast<std::size_t>(unit)].torso_twist_deg;
        input.target_elevation_deg = m.elevation;
        input.horizontal_distance = m.horizontal;
        input.target_is_player = (m.target & 0xff) == native_ai_.player;
        if (m.behaviour & 0x10) { // FUN_100154a0(1): no shot over the back arc or through an obstruction.
            input.line_test = [&] {
                float facing = std::fmod(input.torso_azimuth_deg + m.heading_deg - m.bearing + 360.0f, 360.0f);
                if (facing < 0.0f) facing += 360.0f;
                const auto index = static_cast<std::size_t>(m.current & 0xff);
                const math::Vec3* target = nullptr;
                if ((m.current & 0xf00) == 0x200 && index < native_ai_.movers.size()) target = &native_ai_.movers[index].position;
                else if ((m.current & 0xf00) == 0x400 && index < native_ai_.objects.size()) target = &native_ai_.objects[index].position;
                bool clear = !(facing > 90.0f && facing < 270.0f);
                if (clear && target) {
                    const auto hit = native_ai_ray(m.position, *target, m.id);
                    clear = !hit.hit || hit.target == m.current;
                }
                input.clear_line = clear;
                return clear;
            };
        }
        const bool triggered = native_npc_fire_attempt(state, npc_weapon_slots_[static_cast<std::size_t>(unit)], input, random_);
        if (static const bool trace = std::getenv("MW2_AI_TRACE") != nullptr; trace && state.line_reached && (m.behaviour & 0x10))
            std::fprintf(stderr, "line now=%lld m=%d -> %d\n", static_cast<long long>(simulation_ticks_), m.id,
                         input.clear_line ? 1 : 0); // As the shim's "line" records (FUN_100154a0 at 0x10023514).
        if (static const bool trace = std::getenv("MW2_FIRE_TRACE") != nullptr; trace && triggered) {
            const auto index = static_cast<std::size_t>(m.current & 0xff);
            const math::Vec3* target = nullptr;
            if ((m.current & 0xf00) == 0x200 && index < native_ai_.movers.size()) target = &native_ai_.movers[index].position;
            NativeAiRayHit hit;
            if (target) hit = native_ai_ray(m.position, *target, m.id);
            std::fprintf(stderr, "los tick=%lld unit=%d behaviour=0x%x current=0x%x clear=%d from=(%.0f,%.0f,%.0f) to=(%.0f,%.0f,%.0f) hit=%d target=0x%x passable=%d\n",
                static_cast<long long>(simulation_ticks_), m.id, m.behaviour, m.current, input.clear_line ? 1 : 0,
                m.position.x, m.position.y, m.position.z, target ? target->x : 0.0f, target ? target->y : 0.0f, target ? target->z : 0.0f,
                hit.hit ? 1 : 0, hit.target, hit.passable ? 1 : 0);
        }
        queue_lock_warning(state);
        m.next_attempt = state.next_attempt_tick;
        m.controls.trigger = state.trigger;
        m.controls.azimuth = state.torso_azimuth_command;
        m.controls.elevation = state.torso_elevation_command;
    };
    native_ai_.ray = [this](const math::Vec3& from, const math::Vec3& to, std::int32_t self) {
        return native_ai_ray(from, to, self);
    };
    native_ai_.radio = [this](std::int32_t message, std::int32_t speaker) {
        (void)messages_.push_radio(message, speaker, simulation_ticks_);
    };
    native_ai_.power = [this](std::int32_t mover, bool shutdown) { request_unit_power(mover, shutdown); };
    native_ai_.nuke = [this](std::int32_t mover) { nuke_mover(mover); };
    native_orders_.start(static_cast<std::int32_t>(simulation_ticks_ / 181));
    reported_order_events_ = 0;
    native_ai_start_mission(native_ai_);
    native_ai_bound_ = true;
    // FUN_1003efc0 built every mover's record with the config loaded: the player's armor is
    // multiplied by DAT_10180344, the others' by the friendly or DAT_10180340 factor.
    scale_player_armor();
    for (std::size_t i = 0; i < ai_.units().size(); ++i) scale_unit_armor(i);
    native_stats_start(mission_stats_, native_ai_); // FUN_10042490, 0x10009767, FUN_1003d450.
    native_hud_.camera.tracked = native_hud_.camera.subject = native_ai_.player; // FUN_1002ccc0: DAT_1017f0a8.
    for (auto& unit : ai_.units()) unit.native_controlled = true;
}

// FUN_10044750: the type-0x16 effect, its palette flash and the burn sphere centred on a
// mover (the Enolagay cheat, and FUN_10014ff0 for a type-0x1000 lance order).
void Simulation::nuke_mover(std::int32_t mover) {
    if (mover < 0 || static_cast<std::size_t>(mover) >= native_ai_.movers.size()) return;
    const auto& m = native_ai_.movers[static_cast<std::size_t>(mover)];
    nuke_.max_radius = 400000.0f;
    for (std::size_t s = native_effects_.slots.size(); s-- > 0;) {
        const auto& slot = native_effects_.slots[s];
        if (slot.type == 0x16 && slot.model_available) { nuke_.max_radius = slot.model_radius * 100.0f; break; }
    }
    nuke_.remaining = native_effect_types()[0x16].lifetime_ticks * 2;
    nuke_.center = m.position;
    nuke_.radius = 0.0f;
    palette_flash_ = PaletteFlash{0x12, nuke_.remaining}; // FUN_1002a970(0x12, ticks, 2)
    spawn_native_hit_effects(0x16, m.position, m.position, -2);
}

// FUN_10013c20: AI states 10/11 write mover +0xa0 |= 3 (reactor shutdown); the next state
// entry with +0x14 & 0x10 set writes +0xa0 = 0 (startup requested). The player's own mover
// is left to the cockpit's power controls.
void Simulation::request_unit_power(std::int32_t mover, bool shutdown) {
    if (mover < 0 || static_cast<std::size_t>(mover) >= mover_unit_.size()) return;
    const auto unit_index = mover_unit_[static_cast<std::size_t>(mover)];
    if (unit_index < 0 || static_cast<std::size_t>(unit_index) >= ai_.units().size()) return;
    auto& unit = ai_.units()[static_cast<std::size_t>(unit_index)];
    // 0x100223c7: the door controller's switch returns every state to 2 in the same frame.
    if (unit.mover_class == 7) return;
    auto& power = unit.damage.power_state;
    if (shutdown) {
        if (power <= 3) power |= 3; // 4..7 (destroyed, self-destructing) are not touched.
    } else {
        power = 0;
    }
}

// The player's weapon records as FUN_10040ff0 sees them (mover +0x54, ten 0x68-byte slots).
std::vector<NativeNpcWeaponSlot> Simulation::player_weapon_slots() const {
    std::vector<NativeNpcWeaponSlot> slots(kNativeWeaponSlots);
    for (std::size_t n = 0; n < slots.size(); ++n) {
        const auto h = player_slot_hardpoint_[n];
        if (h < 0 || static_cast<std::size_t>(h) >= loadout_.weapons.size()) continue; // Empty record.
        const auto i = static_cast<std::size_t>(h);
        const auto& hp = loadout_.weapons[i];
        auto& slot = slots[n];
        slot.weapon = find_weapon_by_id(static_cast<std::size_t>(hp.weapon_id));
        // Record +0x08 is -1 once the component is destroyed.
        slot.enabled = is_weapon_hardpoint_functional(hp, player_health_) && native_damage_.weapons[i].enabled;
        slot.group = player_weapon_groups_[n];
        slot.ammo_rounds = native_damage_.weapons[i].ammo_rounds;
        slot.cycle = weapon_cycles_[i];
    }
    return slots;
}

void Simulation::scale_player_armor() {
    if (!native_ai_bound_) return;
    const auto scales = native_armor_scales(difficulty_config_[5]);
    native_scale_armor(native_damage_, scales.player, scales.player);
    player_health_.read_native_health(native_damage_);
    for (std::size_t z = 0; z < native_damage_.zones.size(); ++z)
        hud_zone_initial_[z] = {native_damage_.zones[z].front_armor, native_damage_.zones[z].rear_armor};
}

void Simulation::scale_unit_armor(std::size_t unit_index) {
    if (!native_ai_bound_ || unit_index >= ai_.units().size() || unit_index >= unit_mover_.size()) return;
    const auto scales = native_armor_scales(difficulty_config_[5]);
    auto& unit = ai_.units()[unit_index];
    // 0x1003f38f: FUN_10019400 == 0 (friendly) takes the friendly factor, else DAT_10180340.
    const auto alliance = native_ai_alliance(native_ai_, static_cast<std::uint16_t>(unit_mover_[unit_index] | 0x200));
    native_scale_armor(unit.damage, alliance == 0 ? scales.friendly : scales.other, scales.other);
    unit.health.read_native_health(unit.damage);
}

void Simulation::sync_native_ai() {
    native_ai_.now = simulation_ticks_;
    rebuild_native_mover_parts(); // Probes and LOS see this update's poses.
    auto& player = native_ai_.movers[static_cast<std::size_t>(native_ai_.player)];
    player.position = {state_.pos_x, state_.pos_y, state_.pos_z};
    player.heading_deg = state_.heading_deg;
    player.velocity = player_native_velocity(); // Mover +0xf4..+0xfc.
    player.vertical_velocity = player.velocity.y;
    player.destroyed = player_health_.is_destroyed();
    player.blocked = player_blocked_;              // Physics +0xa4.
    player.contact_mover = player_contact_mover_;  // +0x7c: FUN_100121b0's contact attack.
    // +0xdc, its validation and designation are updated by update_native_player_target().
    for (std::size_t i = 0; i < unit_mover_.size(); ++i) {
        const auto& unit = ai_.units()[i];
        auto& m = native_ai_.movers[static_cast<std::size_t>(unit_mover_[i])];
        m.position = unit.position;
        m.heading_deg = unit.heading_deg;
        m.destroyed = !unit.is_alive();
        m.heat = npc_combat_states_[i].heat;
        m.grounded = unit.grounded;
        m.blocked = unit.blocked;
        m.contact_mover = unit.previous_contact_id;
        m.movable = unit.damage.power_state == 2;
        // FUN_1001a530: power state 3 sets +0x14 & 0x10 (power state 2 clears it after the think).
        if (unit.damage.power_state == 3) m.flag10 = true;
        m.jump_fuel = unit.damage.jump.fuel_ticks;
        m.jet_thrust = unit.damage.jump.vertical_acceleration;
        m.velocity = unit.native_velocity;
        m.vertical_velocity = unit.native_velocity.y;
        m.torso_limit = static_cast<float>(unit.physics.torso_twist_limit_deg);
        m.collision_radius = static_cast<float>(unit.physics.collision_radius);
        m.jump_table = unit.damage.jump.fuel_ticks != -2;
        bool usable = false; // FUN_10020b50
        for (const auto& slot : npc_weapon_slots_[i]) usable = usable || (slot.enabled && slot.ammo_rounds != 0);
        m.weapons_exhausted = !npc_weapon_slots_[i].empty() && !usable;
    }
    if (bound_scene_)
        for (std::size_t i = 0; i < native_ai_.objects.size() && i < bound_scene_->ground_targets.size(); ++i) {
            native_ai_.objects[i].destroyed = bound_scene_->ground_targets[i].destroyed;
            // FUN_10025970 off the obstacle list: the chunk node's live translation (a task object
            // without geometry moves without rebuilding the obstacles).
            if (i < ground_target_obstacles_.size() && ground_target_obstacles_[i] < 0 &&
                i < ground_target_scene_objects_.size() && ground_target_scene_objects_[i] >= 0)
                native_ai_.objects[i].position =
                    bound_scene_->objects[static_cast<std::size_t>(ground_target_scene_objects_[i])].world.translation;
        }
    NativeOrderQueries queries;
    queries.target_inactive = [this](std::uint16_t t) { // FUN_1000a280
        if ((t >> 8) == 4) {
            const auto index = static_cast<std::size_t>(t & 0xff);
            return index < native_ai_.objects.size() && native_ai_.objects[index].destroyed;
        }
        if ((t >> 8) != 2) return false;
        const auto index = static_cast<std::size_t>(t & 0xff);
        return index < native_ai_.movers.size() && (native_ai_.movers[index].destroyed || native_ai_.movers[index].hidden);
    };
    queries.designated = [this](std::uint16_t t, std::int32_t team) { // FUN_1000a2e0
        return native_ai_designated(native_ai_, t, team);
    };
    queries.leader_near = [this](std::uint16_t t, std::int32_t team) { // FUN_1000a3b0
        if (team < 0 || static_cast<std::size_t>(team) >= native_ai_.teams.size()) return false;
        const auto leader = native_ai_.teams[static_cast<std::size_t>(team)].leader;
        if (leader < 0 || static_cast<std::size_t>(leader) >= native_ai_.movers.size()) return false;
        const auto& from = native_ai_.movers[static_cast<std::size_t>(leader)].position;
        const auto index = static_cast<std::size_t>(t & 0xff);
        math::Vec3 to{};
        float radius = 20000.0f;
        if ((t >> 8) == 1 && index < native_ai_.navs.size()) {
            to = native_ai_.navs[index].position;
            if (static_cast<int>(native_ai_.navs[index].radius) >= 1) radius = native_ai_.navs[index].radius;
        } else if ((t >> 8) == 2 && index < native_ai_.movers.size()) {
            to = native_ai_.movers[index].position;
        } else if ((t >> 8) == 4 && index < native_ai_.objects.size()) {
            to = native_ai_.objects[index].position;
        } else {
            return false;
        }
        const float dx = from.x - to.x, dy = from.y - to.y, dz = from.z - to.z;
        const bool inside = dx * dx + dy * dy + dz * dz <= radius * radius;
        // 0x1000a47e: a player leader that has powered up (+0x14 & 0x2000) marks an existing nav
        // it reaches as the autopilot's arrival does: +0x24 |= 0x20, the team's bit in +0x26
        // and FUN_10031960(0xe7, 100). The autopilot then passes the nav over.
        if (inside && (t >> 8) == 1 && leader == native_ai_.player) {
            auto& nav = native_ai_.navs[index];
            const auto& self = native_ai_.movers[static_cast<std::size_t>(leader)];
            if ((self.sensor_flags & 0x2000u) && !(nav.flags & 0x20) && nav.exists != 0) {
                nav.flags |= 0x20;
                nav.designated_by |= static_cast<std::uint16_t>(1u << (static_cast<unsigned>(self.team) & 0x1f));
                NativeSoundRequest request;
                request.sound = 0xe7;
                queue_sound(request);
            }
        }
        return inside;
    };
    const auto* player_team = native_orders_.team(native_orders_.player_team());
    const bool player_team_ended = player_team && player_team->mission_status != 0;
    for (const auto team : native_orders_.update(static_cast<std::int32_t>(simulation_ticks_ / 181), queries))
        native_ai_activate_team(native_ai_, team);
    // 0x1000b310: an update after the player team's result, outside debug mode and once
    // no message is playing (DAT_101839cc), ends the mission (DAT_10184848 = 1) and
    // clears DAT_10184834/DAT_1018481c so FUN_100360a0 takes the CTRL-Q path.
    if (player_team_ended && !native_debug_ && !messages_.current() && !net_flow_.mission_over) {
        net_flow_.deadline = 0;
        net_flow_.exit_prompt = false;
        net_flow_.mission_over = true;
    }
    const auto& events=native_orders_.events();
    for (;reported_order_events_<events.size();++reported_order_events_) {
        const auto& event=events[reported_order_events_];
        const auto* team=native_orders_.team(event.team);
        if (!team) continue;
        const auto text=native_order_report_text(*team,event);
        // FUN_1000a590 / FUN_1000a780: the MTBL sound (FUN_10025c20(0xb) at load), or the
        // keating\<name>.sfl data (FUN_10008ec0), which replaces it; time exceeded is BET68.
        using Kind=NativeOrderEvent::Kind;
        std::string voice;
        if (event.kind==Kind::MissionSucceeded) voice=team->data.success_sound;
        else if (event.kind==Kind::MissionFailed) voice=team->data.failure_sound;
        else if (event.kind==Kind::MissionTimeExceeded) voice="BET68";
        else if (event.order>=0 && static_cast<std::size_t>(event.order)<team->data.orders.size()) {
            const auto& order=team->data.orders[static_cast<std::size_t>(event.order)];
            voice=event.kind==Kind::OrderSucceeded?order.success_sound:order.failure_sound;
        }
        std::int32_t sound=0;
        if (sound_runtime_ && !voice.empty()) {
            sound=sound_runtime_->loose_voice(voice);
            if (sound==0) sound=std::max(0,sound_runtime_->sound_id(voice));
        }
        (void)messages_.push(NativeMessageRecord{sound,text},std::nullopt,simulation_ticks_,80);
    }
}

// FUN_10010940 for AI probes and line of sight: posed mech-part spheres (FUN_10026160;
// flag-0x70 joint dummies such as each root are removed), then the world list.
NativeAiRayHit Simulation::native_ai_ray(const math::Vec3& from, const math::Vec3& to, std::int32_t self) const {
    NativeAiRayHit result;
    const auto hit = native_world_ray(from, to, native_mover_parts_, native_static_obstacles_, self);
    if (!hit.hit) return result;
    const auto& obstacle = *hit.object;
    std::uint16_t target = kAiNoTarget;
    if ((obstacle.flags & 0x100u) && obstacle.owner >= 0) {
        target = static_cast<std::uint16_t>(obstacle.owner | 0x200);
    } else if (bound_scene_) {
        // A GT object's +0x14 is its GT index (FUN_10025620).
        for (std::size_t g = 0; g < bound_scene_->ground_targets.size(); ++g)
            if (bound_scene_->ground_targets[g].intact_object_id == obstacle.object_id)
                target = static_cast<std::uint16_t>(g | 0x400);
    }
    return {true, target, native_ray_passable(obstacle, hit.normal), obstacle.center};
}

// Owners are mover IDs when the native AI is bound; otherwise private positive IDs.
std::int32_t Simulation::part_owner_player() const noexcept {
    return native_ai_bound_ ? native_ai_.player : 0x7f00;
}

std::int32_t Simulation::part_owner_npc(std::size_t unit) const noexcept {
    if (native_ai_bound_ && unit < unit_mover_.size()) return unit_mover_[unit];
    return 0x7f01 + static_cast<std::int32_t>(unit);
}

void Simulation::rebuild_native_mover_parts() {
    native_mover_parts_.clear();
    const auto append = [this](Scene& model, const Scene& locations, const std::optional<Animation>& animation,
                               math::Vec3 origin, float heading, float twist, float pitch, std::int32_t owner, bool wreck,
                               const NativeGaitRuntime* gait, std::int32_t root) {
        if (model.objects.empty()) return;
        pose_model(model, animation, gait, twist, pitch);
        // FUN_10026160 swaps each part's node for the representation FUN_10026490 selected.
        std::span<const SceneObject> variant;
        if (bound_scene_ && !wreck)
            for (const auto& mover : bound_scene_->mover_representations)
                if (mover.root == root && root >= 0 && mover.current >= 0 && mover.current < 5)
                    variant = mover.parts[static_cast<std::size_t>(mover.current)];
        auto parts = native_mover_part_obstacles(model, math::make_transform({0, heading, 0}, origin), owner, variant);
        const std::int32_t mover = owner == part_owner_player() ? -1 : [&] {
            for (std::size_t u = 0; u < ai_.units().size(); ++u) if (part_owner_npc(u) == owner) return static_cast<std::int32_t>(u);
            return -2;
        }();
        for (auto& part : parts) {
            // A detached part (FUN_10010310) is no longer in its mover's tree.
            const auto source = std::find_if(model.objects.begin(), model.objects.end(),
                [&](const auto& o) { return o.id == part.object_id; });
            if (source != model.objects.end() &&
                std::find(detached_parts_.begin(), detached_parts_.end(), std::pair{mover, source->raw_id}) != detached_parts_.end())
                continue;
            for (const auto& [id, location] : locations.object_locations)
                if (id == part.object_id) part.location = static_cast<std::uint16_t>(location);
            // FUN_100260a0 takes every location-0 part off the ray list (FUN_1000e390), on any
            // representation change, so a destroyed mover keeps only its OBJL-located parts.
            if (part.location != 0) native_mover_parts_.push_back(std::move(part));
        }
    };
    auto& units = ai_.units();
    for (std::size_t i = units.size(); i-- > 0;) {
        if (i >= npc_models_.size()) continue;
        const bool dead = !units[i].is_alive();
        auto& model = dead ? npc_models_[i].wreck : npc_models_[i].scene;
        const float pitch = i < npc_combat_states_.size() ? npc_combat_states_[i].torso_elevation : 0.0f;
        append(model, npc_models_[i].scene, npc_models_[i].animation, units[i].position, units[i].heading_deg,
            units[i].torso_twist_deg, pitch, part_owner_npc(i), dead, &npc_models_[i].gait, units[i].scene_root_id);
    }
    const bool player_dead = player_health_.is_destroyed();
    append(player_dead ? player_wreck_ : player_model_, player_model_, player_animation_,
        math::Vec3{state_.pos_x, state_.pos_y, state_.pos_z}, state_.heading_deg, state_.torso_twist_deg, state_.torso_pitch_deg,
        part_owner_player(), player_dead, &gait_, player_scene_root_);
    // Detached parts lie in the world list as class 0x50 objects (FUN_10010170).
    if (bound_scene_)
        for (const auto& chunk : chunks_) {
            if (!chunk.active) continue;
            for (const auto& object : bound_scene_->objects) {
                if (object.id != chunk.object_id) continue;
                NativeStaticObstacle part;
                part.object_id = object.id;
                part.shape = NativeObstacleShape::Sphere;
                part.center = object.world.apply(chunk.local_center);
                part.radius = chunk.radius;
                part.flags = 0x50u;
                native_mover_parts_.push_back(std::move(part));
            }
        }
}

bool Simulation::native_projectile_hit(CombatProjectile& proj, math::Vec3 from, math::Vec3 to) {
    const std::int32_t shooter = proj.shooter_id < 0 ? part_owner_player()
        : part_owner_npc(static_cast<std::size_t>(proj.shooter_id));
    const NativeStaticObstacle* object = nullptr;
    math::Vec3 point = to;
    const auto victim_of = [&](std::int32_t owner) -> std::int32_t { // -1 player, unit index, or -2.
        if (owner == part_owner_player()) return -1;
        for (std::size_t i = 0; i < ai_.units().size(); ++i)
            if (part_owner_npc(i) == owner) return static_cast<std::int32_t>(i);
        return -2;
    };
    std::int32_t forced_victim = -2;
    // 0x8000 against a GT target (0x100429e6): the hit is on the record's chunk ray node
    // (FUN_10025950) at the projectile's old position.
    bool forced_object = false;
    if (proj.terminal_homing && proj.target_category == TargetCategory::Object && proj.target_id >= 0 &&
        static_cast<std::size_t>(proj.target_id) < ground_target_obstacles_.size()) {
        const auto index = ground_target_obstacles_[static_cast<std::size_t>(proj.target_id)];
        if (index >= 0 && static_cast<std::size_t>(index) < native_static_obstacles_.size()) {
            object = &native_static_obstacles_[static_cast<std::size_t>(index)];
            forced_object = true;
        }
    }
    if (proj.terminal_homing && proj.target_category == TargetCategory::Mech) {
        // 0x8000 forces impact on the target's root-node object (FUN_1000fe30) at the old position.
        if (proj.shooter_id >= 0 && proj.target_id == -1) forced_victim = -1;
        else if (proj.target_id >= 0 && static_cast<std::size_t>(proj.target_id) < ai_.units().size() &&
                 ai_.units()[static_cast<std::size_t>(proj.target_id)].is_alive())
            forced_victim = proj.target_id;
    }
    // FUN_100427b0 sets the step's ray up with FUN_1000b720 (the approximate magnitude) when
    // FUN_1002f390 puts the step within 3000, else with FUN_1000b7d0 (the square root).
    const math::Vec3 step{to.x - from.x, to.y - from.y, to.z - from.z};
    const auto setup = native_approximate_length(step) <= 3000.0f ? NativeRayLength::Approximate : NativeRayLength::Exact;
    if (forced_victim != -2 || forced_object) {
        point = from;
    } else {
        const auto hit = native_world_ray(from, to, native_mover_parts_, native_static_obstacles_, shooter, setup);
        if (hit.hit) {
            object = hit.object;
            const auto direction = step;
            const float length = native_ray_length(step, setup);
            point = length > 0 ? math::Vec3{from.x + direction.x * hit.distance / length,
                from.y + direction.y * hit.distance / length, from.z + direction.z * hit.distance / length} : from;
        } else if (to.y < 0.0f) {
            // FUN_100105e0 only below y = 0 when the ray found nothing.
            const auto ground = native_ground_sample(to.x, to.z, to.y, native_static_obstacles_, {0, 1, 0},
                &native_shared_face_normal());
            if (!(to.y < ground.ground_y)) return false;
            point = {to.x, ground.ground_y, to.z};
        } else {
            return false;
        }
    }
    proj.active = false;
    if (static const bool trace = std::getenv("MW2_FIRE_TRACE") != nullptr; trace)
        std::fprintf(stderr, "end tick=%lld shooter=%d wpn=%zu at=(%.0f,%.0f,%.0f) victim=%d type=%d obj=%d flags=0x%x sm=%d vm=%d\n",
            static_cast<long long>(simulation_ticks_), proj.shooter_id, proj.weapon_id, point.x, point.y, point.z,
            object ? victim_of(object->owner) : forced_victim, object ? object->native_type : -1,
            object ? object->object_id : -1, object ? object->flags : 0u, attacker_mover(proj.shooter_id),
            (object ? victim_of(object->owner) : forced_victim) >= -1
                ? attacker_mover(object ? victim_of(object->owner) : forced_victim) : -2);
    const auto* weapon = find_weapon_by_id(proj.weapon_id);
    // Effect points: the hit and 100 units back along the native-normalized ray.
    math::Vec3 back = point;
    {
        const math::Vec3 d = step;
        const float length = native_ray_length(d, setup);
        if (length > 0) back = {point.x - d.x / length * 100.0f, point.y - d.y / length * 100.0f,
                                point.z - d.z / length * 100.0f};
        if (forced_victim != -2 || forced_object) back = point;
    }
    std::uint32_t flags = weapon ? static_cast<std::uint32_t>(weapon->visual_type) & 0xffu : 0u;
    const bool mech_part = forced_victim != -2 || (object && (object->flags & 0x100u));
    if (!mech_part) {
        bool ground_target = false;
        if (object && bound_scene_)
            for (const auto& gt : bound_scene_->ground_targets)
                ground_target = ground_target || (!gt.removed && gt.intact_object_id == object->object_id);
        if (ground_target || (object && (object->flags & 0x400u))) flags |= kNativeHitTarget;
        else if (!object || (object->flags & 0xf0u) != 0x50u) flags |= kNativeHitImpact;
        // 0x10042e65: a 0x5x object (a detached part) takes the damage on its record (FUN_10015ad0).
        if (object && (object->flags & 0xf0u) == 0x50u)
            for (std::size_t c = 0; c < chunks_.size(); ++c)
                if (chunks_[c].active && chunks_[c].object_id == object->object_id) damage_chunk(c, proj.damage);
        // FUN_10044350 runs before FUN_10043310's impact effect.
        if (ground_target && building_collider_.damage_ground_target(object->object_id, proj.damage, bound_scene_)) {
            // FUN_10044350 destruction: effect 0x0d for a 0xbx object, else 3 and the 0x20b scorch.
            const auto id = object->object_id;
            if ((object->flags & 0xf0u) == 0xb0u) spawn_native_hit_effects(0x0d, point, point, proj.shooter_id);
            else {
                spawn_native_hit_effects(0x03, point, point, proj.shooter_id);
                spawn_native_hit_effects(0x20b, point, point, proj.shooter_id);
            }
            ground_target_destroyed(id);
            mission_.complete_objective(id);
            if (native_ai_bound_) // FUN_100441c0 with DAT_1018e9a4 the shooter.
                for (std::size_t g = 0; g < bound_scene_->ground_targets.size(); ++g)
                    if (bound_scene_->ground_targets[g].intact_object_id == id)
                        native_stats_object_destroyed(mission_stats_, native_ai_, attacker_mover(proj.shooter_id),
                            static_cast<std::int32_t>(g));
        }
        spawn_native_hit_effects(flags, point, back, proj.shooter_id);
        return true;
    }
    flags |= kNativeHitMech;
    if (weapon && weapon->projectile_kind == 7) flags |= kNativeHitKind7;
    std::uint16_t location = object ? object->location : 0;
    const auto victim = forced_victim != -2 ? forced_victim : victim_of(object->owner);
    float victim_heading = state_.heading_deg;
    if (victim >= 0 && static_cast<std::size_t>(victim) < ai_.units().size())
        victim_heading = ai_.units()[static_cast<std::size_t>(victim)].heading_deg;
    if (forced_victim != -2 && (victim < 0 || static_cast<std::size_t>(victim) < npc_models_.size())) {
        const auto& model = victim < 0 ? player_model_ : npc_models_[static_cast<std::size_t>(victim)].scene;
        if (!model.objects.empty())
            for (const auto& [id, loc] : model.object_locations)
                if (id == model.objects.front().id) location = static_cast<std::uint16_t>(loc);
    }
    // Rear armor when the shot travels within 90 degrees of the victim's facing.
    float relative = victim_heading - native_heading_degrees(proj.velocity.x, proj.velocity.z);
    relative = std::fmod(relative, 360.0f);
    if (relative > 180.0f) relative -= 360.0f;
    else if (relative < -180.0f) relative += 360.0f;
    const bool rear = relative < 90.0f && relative > -90.0f;
    const float victim_heat = weapon ? weapon->victim_heat : 0.0f;
    if (native_ai_bound_ && victim >= -1) // FUN_100427b0's hit counters (0x10042bb7).
        native_stats_mech_hit(mission_stats_, native_ai_, attacker_mover(proj.shooter_id), attacker_mover(victim));
    if (victim == -1) {
        flags |= kNativeHitPlayer;
        if (location >= 1 && location <= 4) flags |= kNativeHitPlayerFront;
        pending_victim_heat_ += victim_heat;
        // FUN_1001c450 with the projectile's integrated velocity (native units per tick).
        const auto impulse = native_physics_camera_impulse({proj.velocity.x / kMovementTicksPerSecond,
            proj.velocity.y / kMovementTicksPerSecond, proj.velocity.z / kMovementTicksPerSecond},
            hit_camera_impulse_.requested || native_hud_.camera.script.active);
        if (impulse.requested) hit_camera_impulse_ = impulse;
        if (location >= 1 && location <= 8) {
            sync_native_damage_input();
            auto context = damage_context_;
            context.attacker_id = proj.shooter_id;
            apply_native_damage_result(native_apply_damage(native_damage_, location, proj.damage, random_, context, rear));
        }
    } else if (victim >= 0) {
        const auto index = static_cast<std::size_t>(victim);
        auto& unit = ai_.units()[index];
        if (index < npc_victim_heat_.size()) npc_victim_heat_[index] += victim_heat;
        if (location >= 1 && location <= 8) {
            NativeDamageContext context;
            context.player = false;
            context.victim_id = static_cast<std::int32_t>(unit.unit_id);
            context.attacker_id = proj.shooter_id;
            const auto result = native_apply_damage(unit.damage, location, proj.damage, random_, context, rear);
            damage_events_.insert(damage_events_.end(), result.events.begin(), result.events.end());
            detach_zones(static_cast<std::int32_t>(index), result.events, result.level_zone, result.level);
            unit.health.read_native_health(unit.damage);
            if (result.destroyed) record_mover_destroyed(attacker_mover(victim), attacker_mover(proj.shooter_id), false);
            if (result.destroyed || unit.health.is_destroyed()) {
                report_npc_destroyed(index);
            }
        }
        // FUN_100145a0: the player's own record attacks what it just hit.
        if (proj.shooter_id < 0 && native_ai_bound_ && index < unit_mover_.size())
            native_ai_player_attacks(native_ai_, unit_mover_[index]);
    }
    // FUN_100427b0 reaches FUN_10043310 after the damage dispatch.
    spawn_native_hit_effects(flags, point, back, proj.shooter_id);
    return true;
}

void Simulation::spawn_native_hit_effects(std::uint32_t flags, math::Vec3 at, math::Vec3 back, std::int32_t shooter) {
    // MW2_EFFECT_TRACE=1: each FUN_100433b0 request, as the shim's MW2_CIF_EFFECTS logs it.
    if (static const bool trace = std::getenv("MW2_EFFECT_TRACE") != nullptr; trace)
        std::fprintf(stderr, "fx tick=%lld flags=0x%x shooter=%d at=%.0f,%.0f,%.0f\n",
            static_cast<long long>(simulation_ticks_), flags, shooter, at.x, at.y, at.z);
    for (const auto& spawn : native_spawn_effect(native_effects_, flags, at, back, shooter,
                                                 last_elapsed_ticks_, random_)) {
        if(bound_scene_) for(auto& effect:native_effects_.active)
            if(effect.slot==spawn.slot && effect.render_relink==0) {
                effect.render_relink=bound_scene_->render_relink_clock+1;
                bound_scene_->render_relink_clock+=bound_scene_->effect_templates.size()+1;
            }
        if (spawn.sound < 0) continue;
        // 0x10043b95: eye minus the hit point, with the effect's own FUN_100319f0 flag.
        NativeSoundRequest request;
        request.kind = NativeSoundRequest::Kind::Positional;
        request.sound = spawn.sound;
        request.position = at;
        request.half = spawn.sound_positional ? 1 : 0;
        native_effect_sounds_.push_back(request);
        queue_sound(request);
    }
    if(bound_scene_)bound_scene_->physical_slot_available=std::any_of(native_effects_.debris.begin(),native_effects_.debris.end(),
        [](const auto& entry){return !entry.active;});
}

namespace {
// MW2_CHUNK_TRACE=1: detached parts (FUN_10015820), their damage and removal.
bool chunk_trace() {
    static const bool trace = std::getenv("MW2_CHUNK_TRACE") != nullptr;
    return trace;
}
} // namespace

void Simulation::detach_zones(std::int32_t owner, std::span<const NativeDamageEvent> events,
    std::int16_t level_zone, std::int32_t level) {
    if (!bound_scene_ || (events.empty() && !(level > 0 && level < 16 && level_zone > 0))) return;
    const std::int32_t root = owner < 0 ? player_scene_root_
        : (static_cast<std::size_t>(owner) < ai_.units().size() ? ai_.units()[static_cast<std::size_t>(owner)].scene_root_id : -1);
    if (root < 0) return;
    auto& objects = bound_scene_->objects;
    const auto index_of = [&](std::int32_t id) -> std::optional<std::size_t> {
        for (std::size_t i = 0; i < objects.size(); ++i) if (objects[i].id == id) return i;
        return std::nullopt;
    };
    const auto location_of = [&](std::int32_t id) -> std::int16_t {
        for (const auto& [object, location] : bound_scene_->object_locations) if (object == id) return location;
        return 0;
    };
    const auto under_root = [&](std::size_t i) {
        const SceneObject* node = &objects[i];
        for (std::size_t n = 0; n <= objects.size() && node->id != root; ++n) {
            const auto parent = index_of(node->parent_id);
            if (!parent || &objects[*parent] == node) return false;
            node = &objects[*parent];
        }
        return node->id == root;
    };
    // FUN_10010420(root, zone): pre-order from the model root, a node before its children and
    // the child list newest first (FUN_1000fcb0 links each loaded child at its head).
    const auto zone_node = [&](std::int16_t zone) -> std::optional<std::size_t> {
        std::optional<std::size_t> hit;
        // A tree is no deeper than its node count; a cyclic parent chain stops there (a guard).
        const auto walk = [&](auto& self, std::size_t i, std::size_t depth) -> bool {
            if (location_of(objects[i].id) == zone) { hit = i; return true; }
            if (depth >= objects.size()) return false;
            for (std::size_t c = objects.size(); c-- > 0;)
                if (objects[c].parent_id == objects[i].id && objects[c].id != objects[i].id && self(self, c, depth + 1))
                    return true;
            return false;
        };
        if (const auto r = index_of(root)) walk(walk, *r, 0);
        return hit;
    };
    bool detached = false;
    for (const auto& event : events) {
        if (event.kind == NativeDamageEventKind::VisualEffectRequested) {
            // 0x10016f73: an ammo explosion's effect 7 at its zone's node, else at zone 3's,
            // before the zone cascade detaches anything (FUN_100433b0 with FUN_10016bc0's ecx).
            auto node = zone_node(static_cast<std::int16_t>(event.zone));
            if (!node) node = zone_node(3);
            if (chunk_trace() && node)
                std::fprintf(stderr, "chunk ammo zone=%d node=%d location=%d at=(%.0f,%.0f,%.0f) root=%d\n", event.zone,
                    objects[*node].id, location_of(objects[*node].id), objects[*node].world.translation.x,
                    objects[*node].world.translation.y, objects[*node].world.translation.z, root);
            if (node) {
                const auto at = objects[*node].world.translation;
                spawn_native_hit_effects(static_cast<std::uint32_t>(event.value), at, at, event.source);
            }
            continue;
        }
        if (event.kind != NativeDamageEventKind::ModelPartDetached) continue;
        // FUN_100104d0(root, zone): the mover part whose OBJL location (+0x16) is the zone.
        std::optional<std::size_t> found;
        for (std::size_t i = 0; i < objects.size() && !found; ++i)
            if (objects[i].id != root && !objects[i].hidden && (objects[i].flags & 0xf0u) != 0x50u &&
                location_of(objects[i].id) == static_cast<std::int16_t>(event.zone) && under_root(i))
                found = i;
        if (chunk_trace())
            std::fprintf(stderr, "chunk detach tick=%lld owner=%d zone=%d part=%d\n", static_cast<long long>(simulation_ticks_),
                owner, static_cast<int>(event.zone), found ? objects[*found].id : -1);
        if (!found) continue;
        detach_subtree(objects[*found].id, owner, true);
        detached = true;
    }
    // FUN_10010460: a level of 1..15 raises the zone's nodes (word +0 bits 0xf0).
    if (level > 0 && level < 16 && level_zone > 0)
        for (std::size_t i = 0; i < objects.size(); ++i)
            if (location_of(objects[i].id) == level_zone && objects[i].damage_level < level && under_root(i))
                objects[i].damage_level = static_cast<std::uint8_t>(level);
    if (detached) rebuild_static_obstacles();
}

void Simulation::detach_subtree(std::int32_t object_id, std::int32_t owner, bool vanish_unlocated) {
    auto& objects = bound_scene_->objects;
    const auto index_of = [&](std::int32_t id) -> std::optional<std::size_t> {
        for (std::size_t i = 0; i < objects.size(); ++i) if (objects[i].id == id) return i;
        return std::nullopt;
    };
    const auto location_of = [&](std::int32_t id) -> std::int16_t {
        for (const auto& [object, location] : bound_scene_->object_locations) if (object == id) return location;
        return 0;
    };
    // FUN_10015940 registers the part's subtree, children first, then FUN_10015820 the part.
    std::vector<std::int32_t> order;
    // A tree is no deeper than its node count; a cyclic parent chain stops there (a guard).
    const auto collect = [&](auto& self, std::int32_t id, std::size_t depth) -> void {
        if (depth < objects.size())
            for (const auto& child : objects) if (child.parent_id == id && child.id != id) self(self, child.id, depth + 1);
        order.push_back(id);
    };
    collect(collect, object_id, 0);
    for (const auto id : order) {
        const auto i = index_of(id);
        if (!i) continue;
        auto& object = objects[*i];
        detached_parts_.emplace_back(owner, object.raw_id);
        // FUN_10015820: a 0x70 node, or with the third argument an OBJL location-0 one, vanishes.
        const bool vanish = (object.flags & 0xf0u) == 0x70u || (vanish_unlocated && location_of(object.id) == 0);
        object.flags = 0x50u;                 // FUN_10029490 / FUN_10010170
        object.parent_id = object.raw_parent_id = -1; // FUN_10010310: the world transform becomes local.
        object.local = object.world;
        const auto record = std::find_if(chunks_.begin(), chunks_.end(), [](const auto& c) { return !c.active; });
        const auto sphere = native_object_bound_sphere(object);
        int slot = -1;
        if (!vanish && record != chunks_.end() && sphere)
            slot = launch_object_debris(native_effects_, object.id, object.world,
                sphere->local_center, sphere->radius, random_);
        if (slot < 0) { // No record or physical slot: FUN_10015990 hides it.
            object.hidden = true;
            continue;
        }
        *record = {true, object.id, sphere->local_center, sphere->radius, 16.0f,
                   static_cast<std::int64_t>(simulation_ticks_), slot};
        if (chunk_trace())
            std::fprintf(stderr, "chunk add tick=%lld object=%d owner=%d radius=%.0f at=(%.0f,%.0f,%.0f)\n",
                static_cast<long long>(simulation_ticks_), object.id, owner, sphere->radius,
                object.world.translation.x, object.world.translation.y, object.world.translation.z);
        native_scene_relink(*bound_scene_, object);
    }
}

bool Simulation::shatter_wreck(std::int32_t unit) {
    // 0x1000cc41..0x1000cc56: in network play (DAT_10184320) only the local player's wreck.
    if (network() && unit != -1) return false;
    if (unit >= 0 && static_cast<std::size_t>(unit) >= ai_.units().size()) return false;
    auto* npc = unit >= 0 ? &ai_.units()[static_cast<std::size_t>(unit)] : nullptr;
    bool& shattered = npc ? npc->shattered : player_shattered_;
    if (shattered) return false; // FUN_1000c190 and FUN_100196a0 never reach it again.
    const std::int32_t root = npc ? npc->scene_root_id : player_scene_root_;
    if (bound_scene_ && root >= 0) {
        if (!npc) {
            std::unordered_set<std::int32_t> subtree{root};
            for (bool grew = true; grew;) {
                grew = false;
                for (const auto& object : bound_scene_->objects)
                    if (subtree.contains(object.parent_id) && subtree.insert(object.id).second) grew = true;
            }
            for (const auto& object : bound_scene_->objects)
                if (subtree.contains(object.id)) player_shatter_snapshot_.push_back(object);
        }
        // FUN_10015940(object +0x40, 0x10026660, 999): the whole model, children first. The
        // third argument is nonzero, so FUN_10015820 hides the unlocated nodes, the root among
        // them, and launches the located parts with FUN_100156f0's random velocity and spin.
        detach_subtree(root, unit, true);
    }
    shattered = true; // 0x1000cc73: OR byte [mover +0x10d], 1.
    // FUN_100319f0(0xb5, DAT_10182988, object +0x50 - eye).
    NativeSoundRequest sound;
    sound.kind = NativeSoundRequest::Kind::Positional;
    sound.sound = 0xb5;
    sound.position = npc ? npc->position : math::Vec3{state_.pos_x, state_.pos_y, state_.pos_z};
    sound.reversed = true;
    queue_sound(sound);
    return true;
}

// The BLK chunk table (DAT_100f2340, 0x7c-byte records): FUN_10024cc0 registers each OBJ of a
// BLK document under its parent OBJ's chunk, which the port keeps as SceneObject::parent_id, and
// FUN_100252e0 marks GT chunks (+0x14 rubble, +0x18 object record). FUN_10024be0 reruns
// FUN_100254e0 after a change and FUN_10025260 runs the loaded chunks' tasks; the port applies
// each change as the GT dies.
void Simulation::ground_target_destroyed(std::int32_t intact_object_id) {
    if (!bound_scene_) return;
    auto& scene = *bound_scene_;
    const auto parent_of = [&](std::int32_t id) {
        for (const auto& o : scene.objects) if (o.id == id) return o.parent_id;
        return -1;
    };
    const auto gt = std::find_if(scene.ground_targets.begin(), scene.ground_targets.end(),
        [&](const auto& g) { return g.intact_object_id == intact_object_id; });
    if (gt == scene.ground_targets.end()) return;
    const auto rubble = gt->destroyed_object_id;
    // MW2_GT_TRACE: each destroyed GT with its table index, object, rubble and parent.
    if (static const bool trace = std::getenv("MW2_GT_TRACE") != nullptr; trace) {
        std::string name;
        for (const auto& o : scene.objects) if (o.id == intact_object_id) name = o.mesh_name;
        std::fprintf(stderr, "gt destroyed tick=%lld index=%td object=%d rubble=%d parent=%d %s\n",
            static_cast<long long>(simulation_ticks_), gt - scene.ground_targets.begin(), intact_object_id, rubble,
            parent_of(intact_object_id), name.c_str());
    }
    // Parent destroyed (+0xc & 0x200): every live GT chunk directly under it goes too.
    std::vector<std::int32_t> cascade;
    for (const auto& child : scene.ground_targets)
        if (!child.destroyed && !child.removed && parent_of(child.intact_object_id) == intact_object_id)
            cascade.push_back(child.intact_object_id);
    // The rubble appeared, so its hidden children load in chunk order (FUN_100254e0's 0x800 path).
    if (rubble >= 0) {
        std::vector<std::int32_t> children;
        for (const auto& o : scene.objects) if (o.parent_id == rubble && o.id != rubble) children.push_back(o.id);
        // FUN_1000fcb0 puts each loaded child at the head of the rubble's list, so a piece's
        // sibling chain (+8) is every earlier child still attached; FUN_10015940 walks it too.
        std::vector<std::int32_t> attached;
        for (const auto id : children) {
            const auto piece = std::find_if(scene.ground_targets.begin(), scene.ground_targets.end(),
                [&](const auto& g) { return g.intact_object_id == id && !g.removed; });
            if (piece == scene.ground_targets.end() || !(piece->flags & 0x8000u)) {
                attached.push_back(id);
                continue;
            }
            const bool slot_free = std::any_of(native_effects_.debris.begin(), native_effects_.debris.end(),
                [](const auto& d) { return !d.active; });
            const bool chunks = native_overlays_.engine[static_cast<std::size_t>(NativeMenuSetting::ExplosionChunks)] != 0; // DAT_10181e9c
            if (!native_gt_descriptor_enabled(piece->flags, chunks, slot_free)) {
                for (auto& o : scene.objects) if (o.id == id) o.hidden = true; // Not loaded.
                continue;
            }
            detach_subtree(id, kGroundTargetPartOwner, false);
            for (auto sibling = attached.rbegin(); sibling != attached.rend(); ++sibling)
                detach_subtree(*sibling, kGroundTargetPartOwner, false);
            attached.clear();
            // FUN_10025a10 -> FUN_10018ce0: the piece's object record is cleared.
            piece->removed = true;
            building_collider_.remove_ground_target(id);
            const auto index = static_cast<std::size_t>(piece - scene.ground_targets.begin());
            if (index < native_ai_.objects.size()) native_ai_.objects[index] = {};
        }
    }
    for (const auto id : cascade)
        if (building_collider_.destroy_ground_target(id, bound_scene_)) ground_target_destroyed(id);
    rebuild_static_obstacles();
    pause_unloaded_chunk_tasks();
}

void Simulation::pause_unloaded_chunk_tasks() {
    if (!bound_scene_) return;
    const auto& scene = *bound_scene_;
    // Unloaded chunks: a destroyed GT's intact object, a live GT's rubble, a piece that was never
    // loaded, and every chunk under them (FUN_100254e0 hides children with their parent).
    std::unordered_set<std::int32_t> unloaded;
    for (const auto& gt : scene.ground_targets) {
        if (gt.destroyed) unloaded.insert(gt.intact_object_id);
        else if (gt.destroyed_object_id >= 0) unloaded.insert(gt.destroyed_object_id);
        if (!gt.destroyed && !gt.removed)
            for (const auto& o : scene.objects)
                if (o.id == gt.intact_object_id && o.hidden) unloaded.insert(o.id);
    }
    for (bool changed = !unloaded.empty(); changed;) {
        changed = false;
        for (const auto& o : scene.objects)
            if (o.parent_id != o.id && unloaded.contains(o.parent_id) && unloaded.insert(o.id).second) changed = true;
    }
    tasks_.set_paused_objects(std::move(unloaded));
}

void Simulation::rebuild_static_obstacles() {
    if (!bound_scene_) return;
    native_static_obstacles_ = build_native_static_obstacles(*bound_scene_);
    // Detached parts (class 0x50, FUN_10010170) answer rays as the chunk spheres instead.
    std::erase_if(native_static_obstacles_, [&](const NativeStaticObstacle& o) {
        return std::any_of(chunks_.begin(), chunks_.end(), [&](const auto& c) { return c.active && c.object_id == o.object_id; });
    });
    index_ground_target_obstacles();
    apply_drawn_levels();
}

void Simulation::apply_drawn_levels() {
    obstacle_by_object_.clear();
    for (std::size_t k = 0; k < native_static_obstacles_.size(); ++k) {
        auto& obstacle = native_static_obstacles_[k];
        obstacle_by_object_.try_emplace(obstacle.object_id, k);
        if (const auto found = drawn_levels_.find(obstacle.object_id); found != drawn_levels_.end())
            native_select_obstacle_level(obstacle, found->second);
    }
}

void Simulation::record_drawn_levels(std::span<const std::pair<std::int32_t, std::size_t>> drawn) {
    for (const auto& [id, begin] : drawn) {
        const auto [entry, inserted] = drawn_levels_.try_emplace(id, begin);
        if (!inserted && entry->second == begin) continue;
        entry->second = begin;
        if (const auto found = obstacle_by_object_.find(id); found != obstacle_by_object_.end())
            native_select_obstacle_level(native_static_obstacles_[found->second], begin);
    }
}

// FUN_10025970, the position every reader of a GT record's chunk takes (FUN_1001d600's target
// metrics among them): the chunk's ray-list node world centre (chunk +0x1c -> +0x34..+0x3c),
// else its node's translation (+0x20 -> +0x60, FUN_1000fe80). The ray node's centre is the
// mesh's bounding-box centre, a building's middle rather than its foot; a node that answers no
// ray (type 4, the port's objects off the obstacle list) is centred on its translation. Every
// loaded chunk has both nodes; a chunk under a hidden one has neither (FUN_10025900), and
// FUN_1001d600 rejects it (-8). Moving chunks move their ray nodes, so the records follow each
// rebuild; the sync keeps the translations of the others.
void Simulation::index_ground_target_obstacles() {
    ground_target_obstacles_.assign(bound_scene_ ? bound_scene_->ground_targets.size() : 0, -1);
    if (!bound_scene_) return;
    std::unordered_map<std::int32_t, std::int32_t> by_object;
    for (std::size_t k = 0; k < native_static_obstacles_.size(); ++k)
        by_object.try_emplace(native_static_obstacles_[k].object_id, static_cast<std::int32_t>(k));
    std::unordered_map<std::int32_t, const SceneObject*> objects_by_id;
    for (const auto& o : bound_scene_->objects) objects_by_id.emplace(o.id, &o);
    const auto loaded = [&](std::int32_t id) {
        auto found = objects_by_id.find(id);
        if (found == objects_by_id.end()) return false;
        for (std::size_t n = 0; found != objects_by_id.end() && n <= objects_by_id.size(); ++n) {
            if (found->second->hidden) return false;
            const auto parent = objects_by_id.find(found->second->parent_id);
            found = parent == found || parent == objects_by_id.end() || parent->second == found->second ? objects_by_id.end() : parent;
        }
        return true;
    };
    for (std::size_t i = 0; i < ground_target_obstacles_.size(); ++i) {
        const auto id = bound_scene_->ground_targets[i].intact_object_id;
        const auto found = by_object.find(id);
        if (found != by_object.end()) ground_target_obstacles_[i] = found->second;
        if (i >= native_ai_.objects.size()) continue;
        native_ai_.objects[i].ray_node = loaded(id);
        if (found != by_object.end())
            native_ai_.objects[i].position = native_static_obstacles_[static_cast<std::size_t>(found->second)].center;
        else if (const auto object = objects_by_id.find(id); object != objects_by_id.end())
            native_ai_.objects[i].position = object->second->world.translation;
    }
}

std::vector<NativeStaticObstacle> Simulation::detached_part_spheres() const {
    std::vector<std::pair<std::int64_t, NativeStaticObstacle>> parts;
    if (!bound_scene_) return {};
    for (const auto& chunk : chunks_) {
        if (!chunk.active) continue;
        for (const auto& object : bound_scene_->objects) {
            if (object.id != chunk.object_id) continue;
            NativeStaticObstacle part;
            part.object_id = object.id;
            part.shape = NativeObstacleShape::Sphere;
            part.center = object.world.apply(chunk.local_center);
            part.radius = chunk.radius;
            part.flags = 0x50u;
            part.disabled = object.hidden;
            parts.emplace_back(chunk.created, std::move(part));
            break;
        }
    }
    std::stable_sort(parts.begin(), parts.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    std::vector<NativeStaticObstacle> out;
    out.reserve(parts.size());
    for (auto& [created, part] : parts) out.push_back(std::move(part));
    return out;
}

void Simulation::kick_detached_part(std::int32_t object_id, math::Vec3 mover_velocity) {
    if (!bound_scene_ || !(native_approximate_length(mover_velocity) > 0.0f)) return; // FUN_1002f390 > 0
    const auto chunk = std::find_if(chunks_.begin(), chunks_.end(),
        [&](const auto& c) { return c.active && c.object_id == object_id; });
    const auto object = std::find_if(bound_scene_->objects.begin(), bound_scene_->objects.end(),
        [&](const auto& o) { return o.id == object_id; });
    if (chunk == chunks_.end() || object == bound_scene_->objects.end()) return;
    // FUN_10015640 takes the slot already holding the part (or a free one) and FUN_10015d30's
    // FUN_100156f0 relaunches it with a random velocity and spin.
    const int slot = launch_object_debris(native_effects_, object_id, object->world,
        chunk->local_center, chunk->radius, random_);
    if (slot < 0) return;
    chunk->debris = slot;
    kick_debris(native_effects_.debris[static_cast<std::size_t>(slot)],
        {mover_velocity.x * 2.0f, mover_velocity.y * 2.0f, mover_velocity.z * 2.0f}); // 0x1017b0f0
    NativeSoundRequest sound; // 0x1000c757: FUN_100319f0(0xb5, DAT_10182988, part - eye).
    sound.kind = NativeSoundRequest::Kind::Positional;
    sound.sound = 0xb5;
    sound.position = object->world.apply({0.0f, 0.0f, 0.0f});
    sound.reversed = true;
    queue_sound(sound);
}

void Simulation::remove_chunk(std::size_t index) {
    auto& chunk = chunks_[index];
    if (!chunk.active) return;
    if (chunk_trace())
        std::fprintf(stderr, "chunk remove tick=%lld object=%d\n", static_cast<long long>(simulation_ticks_), chunk.object_id);
    if (bound_scene_)
        for (auto& object : bound_scene_->objects) if (object.id == chunk.object_id) object.hidden = true; // FUN_10015ff0
    if (chunk.debris >= 0 && native_effects_.debris[static_cast<std::size_t>(chunk.debris)].object_id == chunk.object_id)
        native_effects_.debris[static_cast<std::size_t>(chunk.debris)] = {}; // FUN_10015e60
    chunk = {};
}

void Simulation::damage_chunk(std::size_t index, float damage) {
    auto& chunk = chunks_[index];
    if (!chunk.active) return;
    chunk.hit_points -= damage;
    if (chunk_trace())
        std::fprintf(stderr, "chunk hit tick=%lld object=%d damage=%.2f hp=%.2f\n",
            static_cast<long long>(simulation_ticks_), chunk.object_id, damage, chunk.hit_points);
    if (!std::signbit(chunk.hit_points)) return;
    // FUN_10015a30: explosion 7 at the part, then it goes.
    if (bound_scene_)
        for (const auto& object : bound_scene_->objects)
            if (object.id == chunk.object_id) {
                const auto at = object.world.apply(chunk.local_center);
                spawn_native_hit_effects(7, at, at, -2);
            }
    remove_chunk(index);
}

void Simulation::advance_chunks() {
    if (!bound_scene_) return;
    for (std::size_t i = 0; i < chunks_.size(); ++i) {
        auto& chunk = chunks_[i];
        if (!chunk.active) continue;
        // The part follows its physical slot (FUN_10015b00) until that frees on settling.
        if (chunk.debris >= 0) {
            const auto& debris = native_effects_.debris[static_cast<std::size_t>(chunk.debris)];
            if (debris.active && debris.object_id == chunk.object_id) {
                for (auto& object : bound_scene_->objects)
                    if (object.id == chunk.object_id) object.local = object.world = debris.pose;
            } else chunk.debris = -1;
        }
        // FUN_100159c0: 0xe24 ticks after detaching, unless the death view holds (DAT_101808e8).
        if (std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(simulation_ticks_ - chunk.created)) > 0xe24 &&
            !native_hud_.death_view)
            remove_chunk(i);
    }
}

void Simulation::apply_environment_heat(std::int32_t elapsed_ticks) {
    // FUN_100445a0 (heat tracking, config +4): every class 0x10 object with sphere radius r
    // heats each active mover (flags 2 and 4 clear) whose position lies within its collision
    // radius + 2r (FUN_1002f390): +0x94 += elapsed * (h - h * distance / range) / 4, with
    // h = 2r / 65536.
    if (difficulty_config_[4] == 0 || elapsed_ticks <= 0) return;
    for (const auto& source : heat_sources_) {
        const float twice = source.radius * 2.0f;
        const auto heat = [&](math::Vec3 position, float mover_radius) {
            const float range = mover_radius + twice;
            const float distance = native_approximate_length({position.x - source.center.x,
                position.y - source.center.y, position.z - source.center.z});
            if (!(distance < range)) return 0.0f;
            const float h = twice * 1.5258789e-05f;
            return static_cast<float>(elapsed_ticks) * ((h - h * distance / range) * 0.25f);
        };
        if ((native_damage_.object_flags & 6u) == 0)
            pending_victim_heat_ += heat({state_.pos_x, state_.pos_y, state_.pos_z},
                                         static_cast<float>(physics_.collision_radius));
        for (std::size_t i = 0; i < ai_.units().size() && i < npc_victim_heat_.size(); ++i) {
            const auto& unit = ai_.units()[i];
            if ((unit.damage.object_flags & 6u) != 0) continue;
            npc_victim_heat_[i] += heat(unit.position, static_cast<float>(unit.physics.collision_radius));
        }
    }
}

void Simulation::apply_native_effect_areas() {
    // FUN_10043e30: native registry order, strict approximate sphere overlap,
    // every zone (head half), including phase-4 wrecks at double damage.
    for(const auto& area:native_effects_.areas) {
        const auto hit_mech=[&](std::int32_t unit_index) {
            auto& damage=unit_index<0?native_damage_:ai_.units()[static_cast<std::size_t>(unit_index)].damage;
            if(damage.equipment_flags&0x100u) return;
            const auto position=unit_index<0?math::Vec3{state_.pos_x,state_.pos_y,state_.pos_z}:
                ai_.units()[static_cast<std::size_t>(unit_index)].position;
            const float radius=static_cast<float>(unit_index<0?physics_.collision_radius:
                ai_.units()[static_cast<std::size_t>(unit_index)].physics.collision_radius);
            if(!(native_approximate_length({position.x-area.position.x,position.y-area.position.y,
                                           position.z-area.position.z})<radius+area.radius)) return;
            if(unit_index<0) sync_native_damage_input();
            const float amount=damage.power_state==4?area.damage*2.0f:area.damage;
            if(chunk_trace())
                std::fprintf(stderr,"chunk area tick=%lld unit=%d power=%d damage=%.2f radius=%.0f\n",
                    static_cast<long long>(simulation_ticks_),unit_index,damage.power_state,amount,area.radius);
            auto context=unit_index<0?damage_context_:NativeDamageContext{};
            context.player=unit_index<0; context.attacker_id=area.shooter;
            context.victim_id=unit_index<0?part_owner_player():part_owner_npc(static_cast<std::size_t>(unit_index));
            for(std::uint16_t zone=1;zone<=8;++zone) {
                const auto result=native_apply_damage(damage,zone,zone==1?amount*0.5f:amount,random_,context);
                if(chunk_trace())
                    for(const auto& e:result.events)
                        std::fprintf(stderr,"chunk event tick=%lld unit=%d zone=%d kind=%d component=%d value=%d\n",
                            static_cast<long long>(simulation_ticks_),unit_index,e.zone,static_cast<int>(e.kind),e.component_id,e.value);
                if(unit_index<0) apply_native_damage_result(result,attacker_mover(area.shooter));
                else {
                    if(result.destroyed) record_mover_destroyed(attacker_mover(unit_index),attacker_mover(area.shooter),false);
                    damage_events_.insert(damage_events_.end(),result.events.begin(),result.events.end());
                    detach_zones(unit_index,result.events,result.level_zone,result.level);
                    auto& unit=ai_.units()[static_cast<std::size_t>(unit_index)];
                    unit.health.read_native_health(damage);
                    if(result.destroyed) report_npc_destroyed(static_cast<std::size_t>(unit_index));
                }
            }
        };
        if(difficulty_config_[2]==0 && !area.always_mechs) {} // 0x10043c69: config +2 clear skips FUN_10043e30.
        else if(native_ai_bound_) {
            for(std::size_t mover=native_ai_.movers.size();mover-- >0;) {
                if(static_cast<std::int32_t>(mover)==native_ai_.player) hit_mech(-1);
                else if(mover<mover_unit_.size() && mover_unit_[mover]>=0) hit_mech(mover_unit_[mover]);
            }
        } else {
            for(std::size_t i=ai_.units().size();i-- >0;) hit_mech(static_cast<std::int32_t>(i));
            hit_mech(-1);
        }
        // FUN_10043fe0: GT bounds use the actual intact model sphere; each
        // fractional hit is independently truncated by FUN_10044350.
        if(!bound_scene_) continue;
        bool changed=false;
        for(std::size_t i=bound_scene_->ground_targets.size();i-- >0;) {
            const auto& gt=bound_scene_->ground_targets[i];
            if(gt.destroyed) continue;
            const auto object=std::find_if(native_static_obstacles_.begin(),native_static_obstacles_.end(),
                [&](const auto& o){return o.object_id==gt.intact_object_id;});
            if(object==native_static_obstacles_.end()) continue;
            const auto center=object->center;const float radius=object->radius;
            if(!(native_approximate_length({center.x-area.position.x,center.y-area.position.y,
                                           center.z-area.position.z})<area.radius+radius)) continue;
            const bool special=(object->flags&0xf0u)==0xb0u;
            if(building_collider_.damage_ground_target(gt.intact_object_id,area.damage,bound_scene_)) {
                changed=true;
                spawn_native_hit_effects(special?0x0du:3u,center,center,area.shooter);
                if(!special) spawn_native_hit_effects(0x20b,center,center,area.shooter);
                ground_target_destroyed(gt.intact_object_id);
                mission_.complete_objective(gt.intact_object_id);
                if(native_ai_bound_)
                    native_stats_object_destroyed(mission_stats_,native_ai_,attacker_mover(area.shooter),static_cast<std::int32_t>(i));
            }
        }
        if(changed) rebuild_static_obstacles();
        // FUN_10015ee0: detached parts, records 0x7f down, by exact squared distance.
        for(std::size_t c=chunks_.size();c-- >0;) {
            if(!chunks_[c].active) continue;
            for(const auto& object:bound_scene_->objects) {
                if(object.id!=chunks_[c].object_id) continue;
                const auto at=object.world.apply(chunks_[c].local_center);
                const float dx=at.x-area.position.x,dy=at.y-area.position.y,dz=at.z-area.position.z;
                const float reach=chunks_[c].radius+area.radius;
                if(dy*dy+dz*dz+dx*dx<=reach*reach) {damage_chunk(c,area.damage);break;}
            }
        }
    }
}

void Simulation::report_npc_destroyed(std::size_t index) {
    auto& unit=ai_.units()[index];
    unit.behavior=AiBehaviorState::Dead;
    unit.native_state_id=static_cast<std::uint16_t>(AitNativeStateId::Dead);
    mission_.complete_objective(unit.unit_id);
    if(unit.spawn_record.group_id!=0) mission_.complete_objective(unit.spawn_record.group_id);
}

void Simulation::emit_npc_shot(std::size_t unit_index, std::size_t slot_index, float& incoming_heat, std::int32_t age_ticks,
    bool& sound_flag) {
    auto& unit = ai_.units()[unit_index];
    auto& slot = npc_weapon_slots_[unit_index][slot_index];
    auto& state = npc_combat_states_[unit_index];
    if (!slot.weapon) return;
    bool depleted = false;
    if (slot_index < unit.damage.weapons.size()) {
        if (!native_consume_weapon_round(unit.damage, slot_index)) return;
        slot.ammo_rounds = unit.damage.weapons[slot_index].ammo_rounds;
        depleted = slot.ammo_rounds == 0;
    }
    if (native_ai_bound_) native_stats_shot(mission_stats_, native_ai_, attacker_mover(static_cast<std::int32_t>(unit_index)));
    if (!depleted) {
        incoming_heat += slot.weapon->heat;
        // 0x10041347: the round takes the record walk's sound flag, as for the player.
        if (std::exchange(sound_flag, false) && slot.weapon->fire_sound > 0) {
            NativeSoundRequest request; // 0x100413a9: a non-player shooter is always positional.
            request.kind = NativeSoundRequest::Kind::Weapon;
            request.sound = slot.weapon->fire_sound;
            request.position = unit.position;
            queue_sound(request);
        }
    }
    else { // FUN_10041510 returned zero: the burst ends and +0x10c bit 0 clears.
        slot.cycle.remaining_shots = 0;
        state.trigger_latched = false;
    }
    TargetLockState target;
    target.category = TargetCategory::Mech;
    target.target_id = -1; // The player.
    if (native_ai_bound_) {
        // The arming update copied +0xdc; guided shots follow that mover.
        const auto copied = npc_shot_target_[unit_index][slot_index];
        const auto mover = static_cast<std::size_t>(copied & 0xff);
        if ((copied & 0xf00) != 0x200 || (copied & 0x1000)) target.category = TargetCategory::None;
        else if (static_cast<std::int32_t>(mover) != native_ai_.player && mover < mover_unit_.size())
            target.target_id = mover_unit_[mover];
    }
    target.locked = npc_slot_locked_[unit_index][slot_index];
    if (native_projectile_pool_ && unit_index < npc_models_.size()) {
        auto origin = aim_node(npc_models_[unit_index].scene, npc_models_[unit_index].animation,
            unit.position, unit.heading_deg, unit.torso_twist_deg, state.torso_elevation, &npc_models_[unit_index].gait);
        origin.y += aim_height_offset();
        const auto direction = native_aim_direction(unit.heading_deg + unit.torso_twist_deg, state.torso_elevation);
        // FUN_10041510 runs FUN_10042060 for a non-player shooter once a pool slot is free.
        const auto kind = static_cast<std::size_t>(slot.weapon->projectile_kind);
        if (unit_index < npc_convergence_.size() && slot.weapon->spawns_projectile && kind < 32 &&
            native_pool_free(kind))
            update_native_convergence(npc_convergence_[unit_index],
                native_aim_hit(origin, direction, part_owner_npc(unit_index), nullptr), simulation_ticks_);
        const bool emitted = emit_native_projectile(*slot.weapon, unit.loadout.weapons[slot_index], static_cast<std::int32_t>(unit_index),
            npc_weapon_muzzle(unit_index, slot_index), origin, direction,
            unit_index < npc_convergence_.size() ? npc_convergence_[unit_index].range.current : 50000, age_ticks, target);
        if (static const bool trace = std::getenv("MW2_FIRE_TRACE") != nullptr; trace) {
            // MW2_FIRE_TRACE: the torso aim of each NPC shot against the player's box centre.
            const float h = static_cast<float>(physics_.ground_clearance);
            const math::Vec3 d{state_.pos_x - origin.x, state_.pos_y - h * 0.5f - origin.y, state_.pos_z - origin.z};
            const float horizontal = std::sqrt(d.x * d.x + d.z * d.z);
            std::fprintf(stderr, "fire tick=%lld unit=%zu slot=%zu emitted=%d origin=(%.0f,%.0f,%.0f) yaw=%.1f pitch=%.1f conv=%d hit=%d dist=%.0f need_yaw=%.1f need_elev=%.1f tgt=0x%x\n",
                static_cast<long long>(simulation_ticks_), unit_index, slot_index, emitted ? 1 : 0, origin.x, origin.y, origin.z,
                unit.heading_deg + unit.torso_twist_deg, state.torso_elevation,
                unit_index < npc_convergence_.size() ? npc_convergence_[unit_index].range.current : 50000,
                unit_index < npc_convergence_.size() ? npc_convergence_[unit_index].hit.current : 50000,
                std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z), native_heading_degrees(d.x, d.z), native_heading_degrees(d.y, horizontal),
                static_cast<unsigned>(npc_shot_target_[unit_index][slot_index]));
        }
        return;
    }
    auto single = *slot.weapon;
    single.volley_count = 1;
    auto salvo = spawn_weapon_salvo(single, unit.loadout.weapons[slot_index],
        static_cast<std::int32_t>(unit_index), npc_weapon_muzzle(unit_index, slot_index),
        unit.heading_deg + unit.torso_twist_deg, state.torso_elevation, target, random_);
    register_projectile(std::move(salvo.front()));
}

bool Simulation::native_pool_free(std::size_t kind) const {
    std::int32_t live = 0;
    for (const auto& proj : combat_projectiles_) {
        const auto* def = find_weapon_by_id(proj.weapon_id);
        if (proj.active && def && static_cast<std::size_t>(def->projectile_kind) == kind) ++live;
    }
    return kind < projectile_slots_.size() && live < projectile_slots_[kind];
}

std::optional<float> Simulation::native_aim_hit(const math::Vec3& origin, const math::Vec3& direction,
    std::int32_t self, std::uint16_t* picked) const {
    // FUN_1000b670 sets the ray up from the unit direction and 150000: no approximate magnitude.
    const auto hit = native_world_ray_along(origin, direction, 150000.0f, native_mover_parts_,
        native_static_obstacles_, self);
    if (static const bool trace = std::getenv("MW2_TRACE_RETICLE") != nullptr; trace && picked)
        std::fprintf(stderr, "reticle ray hit=%d object=%d flags=0x%x distance=%.0f\n", hit.hit ? 1 : 0,
            hit.object ? hit.object->object_id : -1, hit.object ? static_cast<unsigned>(hit.object->flags) : 0u,
            hit.hit ? static_cast<double>(hit.distance) : -1.0);
    if (!hit.hit || !hit.object) return std::nullopt;
    std::uint16_t code = 0;
    if ((hit.object->flags & 0x100u) && hit.object->owner >= 0) {
        code = static_cast<std::uint16_t>(hit.object->owner | 0x200);
    } else if (bound_scene_) {
        for (std::size_t g = 0; g < bound_scene_->ground_targets.size(); ++g)
            if (bound_scene_->ground_targets[g].intact_object_id == hit.object->object_id)
                code = static_cast<std::uint16_t>(g | 0x400);
    }
    if (code == 0) return std::nullopt; // Only flags & 0x300 objects count.
    if (picked) *picked = code;
    return hit.distance;
}

bool Simulation::emit_native_projectile(const WeaponDef& def, const WeaponHardpoint& hp, std::int32_t shooter,
    const math::Vec3& mount, const math::Vec3& aim_origin, const math::Vec3& aim_direction,
    std::int32_t convergence, std::int32_t age_ticks, const TargetLockState& target) {
    // FUN_10041510: catalog +0x14 and a free BTHG slot of kind +0x00 are required.
    const auto kind = static_cast<std::size_t>(def.projectile_kind);
    if (!def.spawns_projectile || kind >= 32 || !native_pool_free(kind)) return false;
    // FUN_10042130: aim at the convergence point along the aim ray.
    const float range = static_cast<float>(convergence);
    const math::Vec3 aim_point{aim_origin.x + aim_direction.x * range, aim_origin.y + aim_direction.y * range,
        aim_origin.z + aim_direction.z * range};
    if (static const bool trace = std::getenv("MW2_TRACE_SHOTS") != nullptr; trace && shooter < 0)
        std::fprintf(stderr, "shot tick=%lld weapon=%d location=%d pos=(%.0f,%.0f) heading=%.2f twist=%.2f mount=(%.0f,%.0f,%.0f) aim=(%.0f,%.0f,%.0f) convergence=%d\n",
            static_cast<long long>(simulation_ticks_), hp.weapon_id, hp.location, state_.pos_x, state_.pos_z,
            state_.heading_deg, state_.torso_twist_deg, mount.x, mount.y, mount.z,
            aim_point.x, aim_point.y, aim_point.z, convergence);
    auto proj = spawn_native_projectile(def, hp, shooter, mount, aim_point, projectile_radius_[kind], age_ticks,
        target, random_);
    if (static const bool trace = std::getenv("MW2_FIRE_TRACE") != nullptr; trace) {
        // As the shim's MW2_CIF_SHOTS launch line: the start after FUN_1000fef0 and the direction.
        const float speed = native_approximate_length(proj.velocity);
        std::fprintf(stderr, "launch tick=%lld m=%d wpn=%d k=%zu range=%d from=(%.0f,%.0f,%.0f) dir=(%.0f,%.0f,%.0f) player=(%.0f,%.0f,%.0f)\n",
            static_cast<long long>(simulation_ticks_), attacker_mover(shooter), hp.weapon_id, kind, convergence,
            proj.position.x, proj.position.y, proj.position.z,
            speed > 0 ? proj.velocity.x / speed * 10000.0f : 0.0f, speed > 0 ? proj.velocity.y / speed * 10000.0f : 0.0f,
            speed > 0 ? proj.velocity.z / speed * 10000.0f : 0.0f, state_.pos_x, state_.pos_y, state_.pos_z);
    }
    register_projectile(std::move(proj));
    return true;
}

math::Vec3 Simulation::npc_weapon_muzzle(std::size_t unit_index, std::size_t slot) {
    const auto& unit = ai_.units().at(unit_index);
    if (unit_index >= npc_models_.size() || slot >= unit.loadout.weapons.size()) return unit.position;
    const float pitch = unit_index < npc_combat_states_.size() ? npc_combat_states_[unit_index].torso_elevation : 0.0f;
    return pofo_muzzle(npc_models_[unit_index].scene, npc_models_[unit_index].animation,
        unit.loadout.weapons[slot].location, unit.position,
        unit.heading_deg, unit.torso_twist_deg, pitch,
        &npc_models_[unit_index].gait);
}

void Simulation::npc_gait_controller(std::size_t unit_index, bool reverse, bool powered) {
    if (unit_index >= npc_models_.size() || unit_index >= ai_.units().size()) return;
    auto& gait = npc_models_[unit_index].gait;
    if (!gait.bound()) return;
    const auto& unit = ai_.units()[unit_index];
    gait.request(native_requested_gait(unit.smoothed_throttle, reverse));
    if (npc_models_[unit_index].scene.mover_class == 4 && gait.requested_gait() != -1) gait.adopt_request();
    // 0x1000bbee: FUN_1000ba90 gave every mover but the player footstep sound 0x103.
    if (gait.take_footstep()) {
        mover_sound_requests_.push_back({static_cast<std::int32_t>(unit_index), kNativeNpcFootstepSound,
            unit.position, true});
        NativeSoundRequest positional;
        positional.kind = NativeSoundRequest::Kind::Positional;
        positional.sound = kNativeNpcFootstepSound;
        positional.position = unit.position;
        queue_sound(positional);
    }
    if (!powered) gait.request({});
}

void Simulation::apply_npc_controls(NpcMechUnit& unit, NativeNpcCombatState& state,
    const NativeAiControls& controls, float dt, NativeGaitRuntime* gait, std::size_t unit_index) {
    // FUN_1001a530 consumes the control record: throttle, rudder, torso and jets.
    unit.jump_held = controls.jump || controls.jet_left || controls.jet_right ||
        controls.jet_forward || controls.jet_backward;
    unit.jet_left = controls.jet_left;
    unit.jet_right = controls.jet_right;
    unit.jet_forward = controls.jet_forward;
    unit.jet_backward = controls.jet_backward;
    unit.rudder_raw = controls.rudder;
    const float rudder = controls.rudder / 1024.0f;
    // +0x48 for the next physics update; this controller reads the +0x4c value that
    // this update's FUN_100196a0 already smoothed (advance_native_npc_physics).
    // 0x1001a8ca: an AI mover (mover +0x10 == 2) keeps the neutral throttle at zero request
    // whatever its rudder; only the player (type 0) takes the 0.125 turn creep.
    unit.throttle_target = native_throttle_target(std::max(0.0f, controls.throttle * 64.0f), rudder,
        unit.damage.movement_multiplier, true, false);
    // FUN_1000bb10 (0x1001a935) runs for every mover: the AI's control +0x2f (set by
    // maneuvers 8/10) is its reverse byte. The speed target reverses on current gait
    // 2 and its response duration +0x30 becomes 90.5 ticks under the animation gate.
    bool reverse = false, gate = false;
    if (gait && gait->bound()) {
        npc_gait_controller(unit_index, controls.hold, true);
        reverse = gait->current_gait() == 2;
        gate = gait->speed_gate();
    }
    const auto speed = native_ground_speed_command(unit.smoothed_throttle,
        unit.max_speed / kMovementTicksPerSecond, reverse, gate, controls.jump, false, false);
    unit.target_speed = speed.target * kMovementTicksPerSecond;
    if (speed.extend_response) unit.speed_response_seconds = kSpeedGateResponseSeconds;
    // 0x1001aab3: FUN_1001a530 turns a mover from its rudder (cos(kph) * rudder * 90) only
    // while its scalar speed (+0x2c) is non-zero; only the player turns standing (its +0xb0
    // coefficient is always positive). A standing AI mover therefore ignores its rudder,
    // which is what keeps a lance in formation still: its steer toward a zero offset is a
    // full 45-degree rudder (FUN_1002f180(0, 0) is 45).
    unit.target_yaw_rate = unit.current_speed != 0.0f
        ? native_ground_yaw_rate(unit.current_speed / kMovementTicksPerSecond, rudder) : 0.0f;
    if (static const char* id = std::getenv("MW2_TRACE_NPC_YAW"); id && std::atoi(id) == static_cast<int>(unit_index))
        std::fprintf(stderr, "npcyaw tick=%lld unit=%zu h=%.3f yr=%.3f/%.3f speed=%.6g throttle=%.5f rudder=%.2f pos=%.0f,%.0f\n",
            static_cast<long long>(simulation_ticks_), unit_index, unit.heading_deg, unit.target_yaw_rate, unit.yaw_rate,
            unit.current_speed / kMovementTicksPerSecond, controls.throttle, controls.rudder, unit.position.x, unit.position.z);
    const float limit = std::max(0.0f, static_cast<float>(unit.physics.torso_twist_limit_deg));
    unit.torso_twist_deg = movement_response(unit.torso_twist_deg,
        std::clamp(controls.azimuth, -limit, limit), dt, kNpcTorsoResponseSeconds);
    state.torso_elevation = movement_response(state.torso_elevation, controls.elevation, dt,
        kPlayerTorsoResponseSeconds);
}

void Simulation::turret_controls(NpcMechUnit& unit, const NativeAiControls& controls) {
    // FUN_10021d20 power state 2: the hull never turns or moves and the jets stay off.
    unit.throttle_target = unit.target_speed = unit.target_yaw_rate = unit.rudder_raw = 0.0f;
    unit.jump_held = unit.jet_left = unit.jet_right = unit.jet_forward = unit.jet_backward = false;
    const auto limit = static_cast<float>(unit.physics.torso_twist_limit_deg); // +0xe0
    if (limit >= 360.0f) {
        // 0x10021dbb: the target is the control pan (+4) and the current twist is moved by
        // whole turns so that the ramp takes the short way round.
        float delta = controls.azimuth - unit.torso_twist_deg;
        while (delta > 180.0f) delta -= 360.0f;
        while (delta < -180.0f) delta += 360.0f;
        unit.turret_twist_target = controls.azimuth;
        unit.torso_twist_deg = controls.azimuth - delta;
    } else {
        // 0x10021e2d only clamps the previous target; the control pan is not read.
        if (limit < unit.turret_twist_target) unit.turret_twist_target = limit;
        else if (-limit > unit.turret_twist_target) unit.turret_twist_target = -limit;
    }
    unit.turret_pitch_target = controls.elevation; // Control +0 -> +0x18.
}

void Simulation::door_controls(NpcMechUnit& unit, std::int32_t team, std::int32_t elapsed_ticks) {
    // The team's current order record: type (+0x3c) 0x100 whose first target (+0x128..+0x12a)
    // is a navpoint.
    const auto* orders = native_orders_.team(team);
    if (!orders || !bound_scene_ || orders->current < 0 ||
        static_cast<std::size_t>(orders->current) >= orders->orders.size() ||
        static_cast<std::size_t>(orders->current) >= orders->data.orders.size()) return;
    const auto current = static_cast<std::size_t>(orders->current);
    const auto& targets = orders->orders[current].targets;
    if (orders->data.orders[current].type != 0x100 || targets.empty() || (targets.front() >> 8) != 1) return;
    const auto nav_index = static_cast<std::size_t>(targets.front() & 0xff);
    if (nav_index >= bound_scene_->navpoints.size()) return;
    const auto& n = bound_scene_->navpoints[nav_index];
    const math::Vec3 nav{static_cast<float>(n.x), static_cast<float>(n.y), static_cast<float>(n.z)};
    const math::Vec3 at{unit.position.x, unit.position.y - static_cast<float>(unit.physics.ground_clearance),
        unit.position.z};
    math::Vec3 d{nav.x - at.x, nav.y - at.y, nav.z - at.z};
    const float step = static_cast<float>(elapsed_ticks) * unit.door_speed * 0.009479167f; // 0x1017b5c4
    if (step * step < d.x * d.x + d.y * d.y + d.z * d.z) {
        unit.door_target = nav;
    } else {
        // 0x10022336: within one step the target becomes the step along the direction,
        // not added to the door's position.
        const float length = native_approximate_length(d); // FUN_1002f560
        if (length > 0.0f) d = {d.x / length, d.y / length, d.z / length};
        unit.door_target = {step * d.x, step * d.y, step * d.z};
    }
}

void Simulation::advance_npc_combat(std::int32_t elapsed_ticks) {
    auto& units = ai_.units();
    if (npc_combat_states_.size() != units.size()) reset_npc_combat();
    // FUN_10018c00 runs FUN_1001a530 every frame, so a zero-tick step still runs the
    // controller (with DAT_1017ef9c == 0), its gait request and footstep consumption.
    if (elapsed_ticks < 0) return;
    const float dt = static_cast<float>(elapsed_ticks) / kMovementTicksPerSecond;
    if (native_ai_bound_) {
        native_ai_.elapsed = elapsed_ticks;
        sync_native_ai();
        // FUN_10018c00 runs FUN_1001a530, and with it FUN_100121b0, for mover 0 first.
        if (!ai_pilot_ && native_ai_.player >= 0 && static_cast<std::size_t>(native_ai_.player) < native_ai_.movers.size())
            native_ai_think(native_ai_, native_ai_.movers[static_cast<std::size_t>(native_ai_.player)]);
    }
    const math::Vec3 player{state_.pos_x, state_.pos_y, state_.pos_z};
    for (std::size_t i = 0; i < units.size(); ++i) {
        auto& unit = units[i];
        if (!unit.physics_bound) continue;
        // +0x10d & 2 (set by case 4 below, 0x712 ticks after destruction) returns at
        // entry: no request, no footstep consumption and no effects.
        if (unit.damage.controller_stopped) continue;
        const bool fixed_mover = unit.mover_class == 3 || unit.mover_class == 7;
        if (unit.mover_class == 3) {
            // FUN_10021cb0 (the turret's physics, before its controller): the twist (THNG 0)
            // and pitch (THNG 1) ramp 0.8 s toward the controller's targets.
            unit.torso_twist_deg = movement_response(unit.torso_twist_deg, unit.turret_twist_target, dt, 0.8f);
            auto& pose = npc_combat_states_[i];
            pose.torso_elevation = movement_response(pose.torso_elevation, unit.turret_pitch_target, dt, 0.8f);
        } else if (unit.mover_class == 7 && unit.damage.power_state == 2) {
            // FUN_10022130: three 0.3 s ramps carry the door's position toward its targets.
            const float clearance = static_cast<float>(unit.physics.ground_clearance);
            unit.position = {movement_response(unit.position.x, unit.door_target.x, dt, 0.3f),
                movement_response(unit.position.y - clearance, unit.door_target.y, dt, 0.3f) + clearance,
                movement_response(unit.position.z, unit.door_target.z, dt, 0.3f)};
        }
        if (!unit.is_alive() || unit.damage.power_state != 2) {
            // FUN_1001a530 outside power state 2: FUN_1000bb10 reads control +0x2f, then
            // 0x1001ae98 sets +0x48 = 1/64, a neutral request and clears +0x2f.
            NativeAiMover* mover = native_ai_bound_
                ? &native_ai_.movers[static_cast<std::size_t>(unit_mover_[i])] : nullptr;
            // FUN_100121b0 precedes the power-state-2 gate in FUN_1001a530.
            // Its state machine still runs while shut down or starting.
            if(mover) native_ai_think(native_ai_,*mover);
            unit.throttle_target = 0.0f;
            npc_gait_controller(i, mover && mover->controls.hold, false);
            unit.target_speed=unit.target_yaw_rate=unit.rudder_raw=0.0f;
            unit.jump_held=unit.jet_left=unit.jet_right=unit.jet_forward=unit.jet_backward=false;
            auto& combat=npc_combat_states_[i];
            combat.trigger=false;
            float incoming=0;
            if(i<npc_victim_heat_.size()) std::swap(incoming,npc_victim_heat_[i]);
            combat.heat=cool_heat(combat.heat,incoming,
                heat_sink_cooling_per_tick(unit.loadout.heat_sinks,planet_.ambient_temperature,
                    thermal_difficulty_,false),elapsed_ticks,false);
            if (mover) {
                // 0x1001aeb1..0x1001aeef clear the control record's throttle (+0x08), jet bytes
                // (+0x1d..+0x21), trigger (+0x25) and hold (+0x2f) but keep the rudder (+0x0c)
                // and the torso aim the think just set, so a 'Mech that powers up already
                // steering takes the turning throttle (FUN_10013580 reads the old rudder) on its
                // first update.
                auto& c=mover->controls;
                c.throttle=0.0f;
                c.jump=c.jet_left=c.jet_right=c.jet_forward=c.jet_backward=c.trigger=c.hold=false;
                mover->heat=combat.heat;
            }
            if (unit.mover_class == 3) unit.turret_twist_target = unit.turret_pitch_target = 0.0f; // 0x10021e71
            else if (unit.is_alive()) {
                // 0x1001aeb1 / 0x1001aec1 zero the torso targets (+0x08, +0x18) and FUN_100196a0
                // still runs their responses, so a 'Mech shutting down or starting up turns its
                // torso back to the front.
                unit.torso_twist_deg = movement_response(unit.torso_twist_deg, 0.0f, dt, kNpcTorsoResponseSeconds);
                combat.torso_elevation = movement_response(combat.torso_elevation, 0.0f, dt, kPlayerTorsoResponseSeconds);
            }
            if (fixed_mover) {
                // The turret's switch (0x10021ea3..) starts up like a mech's but silently and
                // restarts from 3; the door's (0x100223c7..) goes straight to 2.
                if (unit.damage.power_state == 0) {
                    if (unit.mover_class == 7) unit.damage.power_state = 2;
                    else {
                        unit.damage.transition_tick = simulation_ticks_ + 0x43e + random_.next(0x16a);
                        unit.damage.power_state = 1;
                    }
                } else if (unit.damage.power_state == 1 && (unit.mover_class == 7 ||
                    std::bit_cast<std::int32_t>(unit.damage.transition_tick) < std::bit_cast<std::int32_t>(simulation_ticks_))) {
                    unit.damage.power_state = 2;
                } else if (unit.damage.power_state == 3) {
                    unit.damage.power_state = unit.mover_class == 7 ? 2 : 0;
                }
            } else if(unit.damage.power_state==0) {
                unit.damage.transition_tick=simulation_ticks_ + 0x43e + random_.next(0x16a);
                unit.damage.power_state=1;
                if(mover) {
                    mover->sensor_flags&=static_cast<std::uint16_t>(~0x2000u);
                    const auto alliance=native_ai_alliance(native_ai_,static_cast<std::uint16_t>(mover->id|0x200));
                    if(alliance!=1 || native_power_is_active(thermal_power_)) {
                        NativeSoundRequest sound;sound.kind=NativeSoundRequest::Kind::Positional;
                        sound.sound=alliance==1?0x104:0xf7;sound.position=unit.position;
                        sound.half=alliance==1?static_cast<int>(sound_listener_.cockpit):static_cast<int>(!sound_listener_.cockpit);queue_sound(sound);
                    }
                }
            } else if(unit.damage.power_state==1 &&
                std::bit_cast<std::int32_t>(unit.damage.transition_tick)<std::bit_cast<std::int32_t>(simulation_ticks_)) {
                unit.damage.power_state=2;
                if(mover) mover->sensor_flags|=0x2000u;
            } else if(unit.damage.power_state==3 && mover) mover->flag10=true;
            else if(unit.damage.power_state==7 &&
                std::bit_cast<std::int32_t>(unit.damage.transition_tick)<std::bit_cast<std::int32_t>(simulation_ticks_)) {
                NativeDamageContext context;context.player=false;
                context.victim_id=part_owner_npc(i);context.attacker_id=static_cast<std::int32_t>(i);
                const auto result=native_destroy_mech(unit.damage,context);
                damage_events_.insert(damage_events_.end(),result.events.begin(),result.events.end());
                detach_zones(static_cast<std::int32_t>(i),result.events);
                unit.health.read_native_health(unit.damage);
                if(result.destroyed) record_mover_destroyed(attacker_mover(static_cast<std::int32_t>(i)),
                    attacker_mover(static_cast<std::int32_t>(i)),false);
                if(result.destroyed) report_npc_destroyed(i);
            }
            if (unit.damage.power_state == 4) { // Switch case 4: FUN_1001c1d0 and the stop timer.
                if(mover) mover->sensor_flags&=static_cast<std::uint16_t>(~0x2000u);
                // The turret's and the door's case 4 (0x10021efb, 0x10022404) arm +0x8c at
                // now + 0x712 themselves (FUN_1000b570 is empty) and call FUN_1001c1d0 only
                // while it lies ahead, so they smoke without the 0x0d wreck explosion.
                bool smoke = true;
                if (fixed_mover) {
                    if (unit.damage.transition_tick == 0) unit.damage.transition_tick = simulation_ticks_ + 0x712;
                    smoke = std::bit_cast<std::int32_t>(unit.damage.transition_tick) >
                        std::bit_cast<std::int32_t>(simulation_ticks_);
                }
                if (smoke)
                    for (const auto& effect : native_wreck_controller(unit.damage, simulation_ticks_,
                             unit.position.x, unit.position.y, unit.position.z, random_))
                        spawn_native_hit_effects(effect.type, {effect.x, effect.y, effect.z},
                            {effect.x, effect.y, effect.z}, unit.damage.last_attacker);
            }
            continue;
        }
        auto& state = npc_combat_states_[i];
        auto& slots = npc_weapon_slots_[i];
        for (std::size_t w = 0; w < slots.size(); ++w) {
            if (w >= unit.loadout.weapons.size()) { slots[w].enabled = false; continue; } // A dead record.
            slots[w].enabled = is_weapon_hardpoint_functional(unit.loadout.weapons[w], unit.health) &&
                (w >= unit.damage.weapons.size() || unit.damage.weapons[w].enabled);
            if (w < unit.damage.weapons.size()) slots[w].ammo_rounds = unit.damage.weapons[w].ammo_rounds;
        }
        NativeAiMover* mover = native_ai_bound_
            ? &native_ai_.movers[static_cast<std::size_t>(unit_mover_[i])] : nullptr;
        if (unit.mover_class == 7) {
            // FUN_100221f0: the AI thinks, its target (+0xdc) is cleared; no weapons or heat.
            unit.throttle_target = unit.target_speed = unit.target_yaw_rate = unit.rudder_raw = 0.0f;
            unit.jump_held = unit.jet_left = unit.jet_right = unit.jet_forward = unit.jet_backward = false;
            state.trigger = false;
            if (mover) {
                native_ai_think(native_ai_, *mover);
                mover->current = 0;
                mover->controls = {};
                door_controls(unit, mover->team, elapsed_ticks);
            }
            continue;
        }

        // FUN_10040ff0: the previous update's trigger arms the selected slot.
        float incoming_heat = 0.0f;
        if (i < npc_victim_heat_.size()) std::swap(incoming_heat, npc_victim_heat_[i]);
        if (const auto armed = native_npc_trigger_update(state, slots)) {
            // +0x18/+0x1c copy while +0x10c & 0x80: the lock routine's bit, or the think's own
            // write (FUN_10023570) when the controller fires after thinking (turrets).
            npc_slot_locked_[i][*armed] = (state.lock.locked || state.think_lock) && slots[*armed].weapon->is_guided;
            npc_shot_target_[i][*armed] = mover ? mover->current : 0x200u;
            if (mover) native_ai_evade(native_ai_, *mover, catalog_index(*slots[*armed].weapon),
                slots[*armed].weapon->is_guided);
        }
        state.think_lock = false;
        bool sound_flag = false; // FUN_10040ff0's flag, shared by the record walk.
        for (std::size_t w = 0; w < slots.size(); ++w) {
            if (!slots[w].weapon) continue;
            const auto clock = static_cast<std::int32_t>(slots[w].cycle.elapsed_ticks);
            if (slots[w].cycle.phase == NativeWeaponCycle::Phase::Streaming &&
                slots[w].cycle.remaining_shots == std::max(1, slots[w].weapon->volley_count))
                sound_flag = true;
            const auto shots = advance_native_weapon_cycle(slots[w].cycle, *slots[w].weapon, elapsed_ticks,
                {state.trigger, false, w == state.selected});
            for (int shot = 0; shot < shots; ++shot)
                emit_npc_shot(i, w, incoming_heat, shot == 0 ? clock
                    : clock + elapsed_ticks - shot * std::max(1, slots[w].weapon->burst_interval_ticks),
                    sound_flag);
        }
        // FUN_1003efc0 burns fuel and adds heat for the jets held by this update's physics.
        if (native_ai_bound_) {
            const auto jump = native_jump_controls(unit.damage.jump, unit.jump_held, true, elapsed_ticks,
                unit.rudder_raw / 1024.0f);
            incoming_heat += jump.incoming_heat;
            if (jump.thrusting) { // 0x1001aa29 clears object +0x80 bits 2 and 0.
                unit.airborne = false;
                if (i < npc_models_.size()) npc_models_[i].gait.pause();
                queue_jet_sound(false, unit.damage.jump.fuel_ticks, elapsed_ticks, unit.position);
            }
        }
        const float cooling = heat_sink_cooling_per_tick(unit.loadout.heat_sinks,
            planet_.ambient_temperature, thermal_difficulty_, false);
        state.heat = cool_heat(state.heat, incoming_heat, cooling, elapsed_ticks, false);
        if (unit.remote_slot >= 0) {
            // A network slot's mover: no AI think or controls. Its weapons fire from "WE"
            // (FUN_10041bf0) and its gait follows the speed "DA" sets.
            state.trigger = false;
            if (mover) { mover->controls = {}; }
            npc_gait_controller(i, unit.remote_reverse, unit.damage.power_state == 2);
            continue;
        }

        NativeLockInput lock;
        if (mover) {
            // FUN_100121b0: AIT rules or the state handler, then validate +0x14e.
            mover->heat = state.heat;
            native_ai_think(native_ai_, *mover);
            // FUN_1001a530 runs FUN_10041db0 after the think, which clears the think's
            // +0x10c & 0x80 before the next FUN_10040ff0 reads it. The turret controller
            // (0x10021d28 think, 0x10021d3e fire, 0x10021d7f lock) fires first, so there the
            // bit reaches the next arming.
            if (unit.mover_class != 3) state.think_lock = false;
            if(mover->controls.arrived) {
                unit.damage.power_state=7;
                unit.damage.transition_tick=simulation_ticks_+362;
                mover->controls.arrived=false;
            }
            // FUN_1001a530 power state 2, after the think: clear +0x14 & 0x10 (set by AI
            // states 10/11 or power state 3), set 0x2000 and report an enemy power-up (message
            // 0x1a) once the player's own +0x14 has 0x2000 (0x1001b026..0x1001b072). The turret
            // controller (0x10021d20) does none of this: its state 2 only fires, so a turret or
            // dropship the AI holds in state 10 keeps 0x10 and stays out of t and e.
            if (unit.mover_class != 3) {
                if (mover->flag10) {
                    mover->flag10 = false;
                    if (native_ai_alliance(native_ai_, static_cast<std::uint16_t>(mover->id | 0x200)) == 1 &&
                        player_powered_)
                        (void)messages_.push_message(0x1a, -1, simulation_ticks_);
                }
                mover->sensor_flags|=0x2000u;
            }
            state.trigger = mover->controls.trigger;
            if (unit.mover_class == 3) turret_controls(unit, mover->controls);
            else apply_npc_controls(unit, state, mover->controls, dt, i < npc_models_.size() ? &npc_models_[i].gait : nullptr, i);
            if(unit.damage.power_state==7) {
                unit.throttle_target=unit.target_speed=unit.target_yaw_rate=0;
                unit.jump_held=unit.jet_left=unit.jet_right=unit.jet_forward=unit.jet_backward=false;
                state.trigger=false;mover->controls={};
                if(i<npc_models_.size())npc_models_[i].gait.request({});
            }
            lock.target_lockable = (mover->current & 0x1000) == 0 &&
                ((mover->current & 0xf00) == 0x200 || (mover->current & 0xf00) == 0x400);
            lock.target_bearing_deg = mover->bearing;
            lock.target_elevation_deg = mover->elevation;
            const float d = mover->horizontal;
            const float vertical = std::tan(mover->elevation / kRadToDeg) * d;
            lock.distance_squared = d * d + vertical * vertical;
        } else {
            // Synthetic units without mission data keep the attack-the-player adapter.
            const float dx = player.x - unit.position.x, dy = player.y - unit.position.y, dz = player.z - unit.position.z;
            const float horizontal = std::sqrt(dx * dx + dz * dz);
            const float bearing = native_heading_degrees(dx, dz);
            const float elevation = native_heading_degrees(dy, horizontal);
            NativeAiControls controls;
            controls.azimuth = state.torso_azimuth_command;
            controls.elevation = state.torso_elevation_command;
            state.trigger = false;
            if (unit.behavior == AiBehaviorState::Attack) {
                controls.throttle = native_attack_throttle(horizontal,
                    native_engagement_range(TargetCategory::Mech), state.rudder_raw, state.heat);
                const auto steering = native_attack_steering(bearing, unit.heading_deg);
                state.rudder_raw = steering.rudder_raw;
                controls.rudder = steering.rudder_raw;
                NativeNpcFireInput fire;
                fire.now_tick = simulation_ticks_;
                fire.relative_bearing_deg = steering.relative_bearing_deg;
                fire.torso_azimuth_deg = unit.torso_twist_deg;
                fire.target_elevation_deg = elevation;
                fire.horizontal_distance = horizontal;
                (void)native_npc_fire_attempt(state, slots, fire, random_);
                state.think_lock = false; // 'Mech order: FUN_10041db0 clears it before the next trigger.
                queue_lock_warning(state);
                controls.azimuth = state.torso_azimuth_command;
                controls.elevation = state.torso_elevation_command;
                state.throttle_raw = controls.throttle;
            } else {
                controls.azimuth = controls.elevation = 0.0f;
            }
            apply_npc_controls(unit, state, controls, dt, i < npc_models_.size() ? &npc_models_[i].gait : nullptr, i);
            lock.target_lockable = true;
            lock.target_bearing_deg = bearing;
            lock.target_elevation_deg = elevation;
            lock.distance_squared = dx * dx + dy * dy + dz * dz;
        }

        // FUN_10041db0 for the NPC's selected slot.
        const auto* selected = state.selected < slots.size() ? &slots[state.selected] : nullptr;
        lock.weapon_selected = selected && selected->weapon;
        if (lock.weapon_selected) {
            lock.weapon_guided = selected->weapon->is_guided;
            lock.min_range_world = selected->weapon->min_range_world;
            lock.max_range_world = selected->weapon->max_range_world;
        }
        lock.heading_deg = unit.heading_deg;
        lock.torso_azimuth_deg = unit.torso_twist_deg;
        lock.torso_elevation_deg = state.torso_elevation;
        lock.elapsed_ticks = elapsed_ticks;
        advance_native_lock(state.lock, lock);
    }
}

// FUN_10016690 -> FUN_100260a0(mover, 1): the world scene's GPS parts of a destroyed
// mover take the variant-1 nodes and codes, as its collision parts do (rebuild_native_mover_parts).
void Simulation::show_scene_wrecks() {
    if (!bound_scene_) return;
    for (std::size_t i = 0; i < ai_.units().size() && i < npc_models_.size(); ++i) {
        const auto& unit = ai_.units()[i];
        if (unit.is_alive() || npc_models_[i].wreck_shown || unit.scene_root_id < 0) continue;
        apply_wreck_subtree(*bound_scene_, unit.scene_root_id, npc_models_[i].wreck);
        npc_models_[i].wreck_shown = true;
    }
    if (player_scene_root_ >= 0 && !player_wreck_shown_ && !player_wreck_.objects.empty() &&
        player_health_.is_destroyed()) {
        apply_wreck_subtree(*bound_scene_, player_scene_root_, player_wreck_);
        player_wreck_shown_ = true;
    }
}

void Simulation::sync_npc_scene_transforms() {
    if (!bound_scene_) return;
    show_scene_wrecks();
    bool moved = false;
    for (std::size_t i = 0; i < ai_.units().size(); ++i) {
        const auto& unit = ai_.units()[i];
        if (!unit.physics_bound || unit.scene_root_id < 0) continue;
        for (auto& object : bound_scene_->objects) {
            if (object.id != unit.scene_root_id) continue;
            object.local = math::make_transform({0.0f, unit.heading_deg, 0.0f}, unit.position);
            moved = true;
            break;
        }
        // FUN_1000fef0/FUN_10010020 move the unit's own world objects: its TSK:3
        // joints take the gait deltas, and its THNG pivots the torso pose.
        if (i < npc_models_.size() && npc_models_[i].animation && npc_models_[i].gait.bound()) {
            const auto& animation = *npc_models_[i].animation;
            const float pitch = i < npc_combat_states_.size() ? npc_combat_states_[i].torso_elevation : 0.0f;
            apply_subtree_track_deltas(*bound_scene_, unit.scene_root_id, animation,
                gait_track_deltas(animation, npc_models_[i].gait), unit.torso_twist_deg, pitch);
            moved = true;
        }
    }
    // The external view draws the player's GPS subtree, so it follows the mover
    // and the same gait/torso transforms used by the cockpit aim joints.
    if (player_scene_root_ >= 0) {
        for (auto& object : bound_scene_->objects) {
            if (object.id != player_scene_root_) continue;
            object.local = math::make_transform({0.0f, state_.heading_deg, 0.0f},
                {state_.pos_x, state_.pos_y, state_.pos_z});
            moved = true;
            break;
        }
        if (player_animation_ && gait_.bound())
            apply_subtree_track_deltas(*bound_scene_, player_scene_root_, *player_animation_,
                gait_track_deltas(*player_animation_, gait_), state_.torso_twist_deg, state_.torso_pitch_deg);
    }
    if (moved) recompute_scene_world_transforms(*bound_scene_);
}


// FUN_1001e610 inputs: the player's mover, weapon records and +0xdc target in native units.
NativeHudInput Simulation::native_hud_input() const {
    NativeHudInput in;
    in.power_state = static_cast<std::int32_t>(state_.power_phase);
    in.cockpit_camera = native_hud_.camera.cockpit;                       // DAT_10182984
    in.main_menu_open = native_overlay_status(native_overlays_, 4) != 0; // FUN_10063960(4)
    in.now = simulation_ticks_;
    in.map_ramp_start = native_map_ramp(static_cast<std::int32_t>(planet_.max_clip_distance),
        static_cast<std::int32_t>(planet_.min_clip_distance))[0]; // DAT_1017d758 (FUN_1003bb70, FUN_10003010)
    in.elapsed_ticks = last_elapsed_ticks_;
    in.heat = state_.current_heat;
    in.frame_heat = hud_frame_heat_;
    in.cooling_per_tick = hud_cooling_;
    in.jump_fuel = state_.jump.fuel_ticks;
    in.velocity = {state_.ground_velocity.x / kMovementTicksPerSecond,
        state_.vertical_velocity / kMovementTicksPerSecond, state_.ground_velocity.z / kMovementTicksPerSecond};
    in.reverse_command = state_.current_speed < 0.0f;
    in.throttle = hud_throttle_ / 64.0f;
    in.reverse = hud_reverse_;
    in.masc = state_.masc_enabled;
    in.autopilot = autopilot_; // +0xbc
    const auto& lock = targeting_system_.lock_state();
    in.flags = static_cast<std::uint16_t>((thermal_power_.shutdown_pending ? 4 : 0) |
        (thermal_power_.override_shutdown ? 8 : 0) | (lock.locked ? 0x80 : 0) | (lock.in_cone ? 0x8000 : 0));
    for (std::size_t slot = 0; slot < in.weapons.size(); ++slot) {
        const auto h = player_slot_hardpoint(slot);
        if (h < 0 || static_cast<std::size_t>(h) >= loadout_.weapons.size()) continue;
        const auto index = static_cast<std::size_t>(h);
        auto& w = in.weapons[slot];
        w.catalog = loadout_.weapons[index].weapon_id;
        w.group = player_weapon_group(slot);
        const bool enabled = index >= native_damage_.weapons.size() || native_damage_.weapons[index].enabled;
        if (index < native_damage_.weapons.size()) w.ammo = native_damage_.weapons[index].ammo_rounds;
        switch (index < weapon_cycles_.size() ? weapon_cycles_[index].phase : NativeWeaponCycle::Phase::Ready) {
        case NativeWeaponCycle::Phase::Ready: w.state = 1; break;
        case NativeWeaponCycle::Phase::Streaming: w.state = 2; break;
        case NativeWeaponCycle::Phase::Cooling: w.state = 0; break;
        case NativeWeaponCycle::Phase::Repeat: w.state = 3; break;
        }
        if (!enabled || !is_weapon_hardpoint_functional(loadout_.weapons[index], player_health_)) w.state = -1;
    }
    in.selected = static_cast<std::int32_t>(player_weapons_.selected);
    if (in.selected >= 0 && in.selected < 10) {
        if (const auto* def = find_weapon_by_id(static_cast<std::size_t>(
                std::max(0, in.weapons[static_cast<std::size_t>(in.selected)].catalog)))) {
            in.selected_kind = def->projectile_kind;
            in.selected_guided = def->is_guided;
            in.selected_min_range = def->min_range_world;
            in.selected_max_range = def->max_range_world;
        }
    }
    in.zones = native_damage_.zones;
    in.armor_scale = native_damage_.level_divisor; // DAT_10180344
    in.zone_initial = hud_zone_initial_;
    // Forward HUD arguments (FUN_1001e610).
    in.heading = state_.heading_deg;
    in.torso_twist = std::fmod(state_.torso_twist_deg, 360.0f);
    in.forward_rear_view = forward_rear_view_;
    in.ordnance = native_ordnance_camera();
    in.zone_outlines = bounding_spheres_;
    in.position = {state_.pos_x, state_.pos_y, state_.pos_z};
    in.object_heading = state_.heading_deg;
    in.altitude = state_.pos_y - static_cast<float>(physics_.ground_clearance);
    { // Object +0x74: FUN_100105e0 ground height under the mover.
        const auto ground = terrain_collider_.sample_height(state_.pos_x, state_.pos_z, state_.pos_y);
        in.ground = ground.hit ? ground.ground_y : state_.pos_y - static_cast<float>(physics_.ground_clearance);
    }
    in.camera_position = in.position;
    in.camera_yaw = state_.heading_deg + state_.torso_twist_deg;
    if (hud_aim_origin_) { // FUN_10022f00: the aim ray cut at the convergence distance +0xa0.
        const auto origin = *hud_aim_origin_;
        const auto direction = native_aim_direction(state_.heading_deg + state_.torso_twist_deg, state_.torso_pitch_deg);
        const auto range = static_cast<float>(player_convergence_.range.current);
        in.reticle = math::Vec3{origin.x + direction.x * range, origin.y + direction.y * range, origin.z + direction.z * range};
    }
    const auto wrap = [](float a) {
        if (a > 180.0f) return a - 360.0f;
        if (a < -180.0f) return a + 360.0f;
        return a;
    };
    in.designation = designation_message_;
    if (native_ai_bound_ && native_ai_.player >= 0 &&
        static_cast<std::size_t>(native_ai_.player) < native_ai_.movers.size()) {
        const auto& player = native_ai_.movers[static_cast<std::size_t>(native_ai_.player)];
        in.target = player.current;
        in.player_flags = static_cast<std::uint16_t>((player.hidden ? 2 : 0) | (player.destroyed ? 4 : 0) |
            (player.flag10 ? 0x10 : 0));
        in.target_distance = player.distance;
        in.target_alliance = native_ai_alliance(native_ai_, static_cast<std::uint16_t>(player.current));
        const auto index = static_cast<std::size_t>(player.current & 0xff);
        const auto kind = player.current & 0xf00;
        const auto* text = kind == 0x200 ? &hud_mover_text_ : kind == 0x100 ? &hud_nav_text_ : kind == 0x400 ? &hud_object_text_ : nullptr;
        // FUN_10021110 (0x10021392): an empty HTXT buffer gets "Unknown" copied in.
        if (bound_scene_ && !bound_scene_->unknown_object_text.empty())
            in.unknown_object_label = bound_scene_->unknown_object_text;
        if (text && index < text->size()) {
            in.target_name = (*text)[index][0];
            in.target_contents = (*text)[index][1];
        }
        if (kind == 0x200 && index < native_ai_.movers.size()) {
            const auto& m = native_ai_.movers[index];
            in.target_position = m.position;
            in.target_flags = m.sensor_flags;
            in.target_radius = m.collision_radius;
            in.target_altitude = m.position.y - (index < mover_unit_.size() && mover_unit_[index] >= 0 &&
                static_cast<std::size_t>(mover_unit_[index]) < ai_.units().size()
                ? static_cast<float>(ai_.units()[static_cast<std::size_t>(mover_unit_[index])].physics.ground_clearance) : 0.0f);
        } else if (kind == 0x400 && index < native_ai_.objects.size()) {
            const auto& o = native_ai_.objects[index];
            in.target_position = o.position;
            in.target_flags = o.flags;
            in.target_radius = o.radius;
            in.target_altitude = o.position.y;
            if (bound_scene_ && index < bound_scene_->ground_targets.size()) {
                // FUN_1001daf0 -> FUN_10025930(GT +4): destruction (FUN_10025350) sets +4 to -1
                // and a removed piece's record is cleared (FUN_10025a10), so neither has a
                // record; a loaded record keeps its +0x6c geometry only while shown.
                const auto& gt = bound_scene_->ground_targets[index];
                in.target_has_record = !gt.destroyed && !gt.removed;
                if (in.target_has_record) {
                    const auto object = std::find_if(bound_scene_->objects.begin(), bound_scene_->objects.end(),
                        [&](const auto& candidate) { return candidate.id == gt.intact_object_id; });
                    in.target_has_model = object != bound_scene_->objects.end() && !object->hidden &&
                        !object->meshes.empty();
                }
            }
        } else if (kind == 0x100 && index < native_ai_.navs.size()) {
            const auto& n = native_ai_.navs[index];
            in.target_position = n.position;
            in.target_flags = n.flags;
            in.target_altitude = n.position.y;
        }
        // FUN_1001e610: target bearing (+0xd4) relative to the heading, then the torso.
        const float bearing = wrap(std::fmod(player.bearing - std::fmod(std::fmod(state_.heading_deg, 360.0f) + 360.0f, 360.0f), 360.0f));
        in.relative_bearing = bearing;
        in.relative_torso_bearing = wrap(bearing - in.torso_twist);
        in.relative_pitch = std::fmod(state_.torso_pitch_deg + player.elevation, 360.0f);
        const math::Vec3 d{in.target_position.x - in.position.x, in.target_position.y - in.position.y,
            in.target_position.z - in.position.z};
        in.aim_distance = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
        if (kind == 0x200) in.target_sensor_visible = (in.target_flags & 0x1400) != 0 && (in.target_flags & 0x800) == 0;
        if (kind == 0x100) in.target_nav_designated = (in.target_flags & 0x20) != 0;
        // FUN_100035f0: sensor-visible movers (+0x14 & 0x1400, none of 0x4816) and objects
        // (& 0x1400, none of 0x1e); FUN_100038a0: unclaimed navs of the player's team.
        for (const auto& m : native_ai_.movers) {
            if (m.id == native_ai_.player || m.destroyed || m.hidden || m.flag10) continue;
            if ((m.sensor_flags & 0x1400) == 0 || (m.sensor_flags & 0x4800) != 0) continue;
            in.radar_contacts.push_back({m.position,
                native_ai_alliance(native_ai_, static_cast<std::uint16_t>(0x200 | (m.id & 0xff)))});
        }
        for (std::size_t i = 0; i < native_ai_.objects.size(); ++i) {
            const auto& o = native_ai_.objects[i];
            if (o.destroyed || (o.flags & 0x1400) == 0 || (o.flags & 0x1e) != 0) continue;
            in.radar_contacts.push_back({o.position,
                native_ai_alliance(native_ai_, static_cast<std::uint16_t>(0x400 | (i & 0xff)))});
        }
        for (const auto& n : native_ai_.navs)
            if (n.exists != 0 && n.team == player.team && (n.flags & 1) == 0)
                in.radar_navs.push_back({n.position, (n.flags & 0x20) != 0});
    }
    in.radar_origin = hud_aim_origin_.value_or(in.position);
    // LAB_10017f40: the player's team order table (DAT_101807f8).
    if (const auto* team = native_ai_bound_ ? native_orders_.team(native_orders_.player_team()) : nullptr) {
        in.mission_status = team->mission_status;
        in.mission_start = team->start;
        in.mission_end = team->end;
        in.mission_time_limit = team->data.time_limit;
        for (std::size_t i = 0; i < team->orders.size() && i < team->data.orders.size(); ++i) {
            const auto& data = team->data.orders[i];
            in.objectives.push_back({team->orders[i].status, data.field_2e, team->orders[i].visible,
                data.text.substr(0, std::min<std::size_t>(data.text.size(), 0x40))});
        }
    }
    // Instruments 16 and 25 (network only): FUN_100360a0/SimMain view, FUN_1002d1c0 slot,
    // DAT_10113e50 names and flags, DAT_1018034c and config +10.
    in.net_view = net_flow_.view;
    in.tracked = net_flow_.tracked;
    in.player_slot = net_player_slot_;
    in.mechs = net_mechs_;
    in.kills = net_score_.kills;
    in.config_10 = game_config_.team_play();
    return in;
}

} // namespace mech2
