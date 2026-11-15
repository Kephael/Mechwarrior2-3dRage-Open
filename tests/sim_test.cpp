#include "mech2/assets.hpp"
#include "mech2/bwd.hpp"
#include "mech2/chassis.hpp"
#include "mech2/scene.hpp"
#include "mech2/mission.hpp"
#include "mech2/sim.hpp"
#include "mech2/jump_controls.hpp"
#include "mech2/vertical.hpp"
#include "mech2/terrain.hpp"
#include "mech2/weapons.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <iostream>
#include <numeric>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

void test_player_terminal_controller() {
    mech2::Simulation sim;
    mech2::MechLoadout loadout;
    loadout.tonnage=75;loadout.walk_mp=5;loadout.heat_sinks=15;
    loadout.armor.fill(10);loadout.internal_structure.fill(10);
    sim.init_mech(loadout,{});
    sim.apply_player_damage(mech2::ArmorZone::Head,1000000.0f,7);
    assert(sim.power_state().terminal_state==4 && sim.damage_state().transition_tick==0);
    const auto start=sim.simulation_ticks();
    sim.step(1e-7f,{}); // A controller update even though no native tick elapsed.
    assert(sim.simulation_ticks()==start && sim.damage_state().transition_tick==start+1810);
    assert(sim.power_state().transition_tick==sim.damage_state().transition_tick);
    while(sim.simulation_ticks()<start+1810) {
        assert(!sim.damage_state().controller_stopped);
        sim.step(1.0f/181.0f,{});
        assert(sim.damage_state().transition_tick==start+1810);
    }
    assert(sim.damage_state().controller_stopped);
    // The abort callback performs destruction bookkeeping before the rising view.
    mech2::Simulation abort;
    abort.init_mech(loadout,{});
    abort.native_overlays().action=mech2::NativeMenuAction::AbortMission;
    assert(abort.apply_menu_action()==mech2::NativeMenuAction::AbortMission);
    assert(abort.damage_state().power_state==5 && (abort.damage_state().object_flags&6)==6);
    assert(abort.player_health().is_destroyed());
    abort.native_overlays().action=mech2::NativeMenuAction::AbortMission;
    const auto count=abort.damage_events().size();
    (void)abort.apply_menu_action();
    assert(abort.damage_events().size()==count);
}

// MW2DIF.CFG as SimMain reads it (DAT_1017f0a4): +1 invulnerability, +4 heat tracking.
void test_difficulty_config() {
    mech2::MechLoadout loadout;
    loadout.tonnage=75;loadout.walk_mp=5;loadout.heat_sinks=15;
    loadout.armor.fill(10);loadout.internal_structure.fill(10);
    mech2::Simulation sim;
    sim.init_mech(loadout,{});
    const std::array<std::uint8_t,0x17> invulnerable{0,1,1,1,1,1,0,0,0,1};
    sim.set_difficulty_config(invulnerable);
    sim.apply_player_damage(mech2::ArmorZone::Head,1000000.0f,7);
    assert(!sim.player_health().is_destroyed() && sim.power_state().terminal_state!=4);
    mech2::Simulation cold;
    cold.init_mech(loadout,{});
    const std::array<std::uint8_t,0x17> no_heat{0,0,1,1,0,1,0,0,0,1};
    cold.set_difficulty_config(no_heat);
    cold.mutable_state().current_heat=95;
    for(int i=0;i<400;++i) cold.step(1.0f/181.0f,{});
    assert(cold.state().current_heat==0.0f && !cold.state().shutdown && !cold.power_state().shutdown_pending);
    // +0: a loaded weapon fires without spending; an empty one still fails.
    mech2::NativeDamageState ammo;
    ammo.weapons.resize(1);
    ammo.weapons[0].enabled=true;
    ammo.weapons[0].ammo_rounds=3;
    assert(mech2::native_consume_weapon_round(ammo,0,true) && ammo.weapons[0].ammo_rounds==3);
    assert(mech2::native_consume_weapon_round(ammo,0) && ammo.weapons[0].ammo_rounds==2);
    ammo.weapons[0].ammo_rounds=0;
    assert(!mech2::native_consume_weapon_round(ammo,0,true));
    // +5 selects the cooling: easy cools the player faster than hard.
    const std::array<std::uint8_t,0x17> easy{0,0,1,1,1,0}, hard{0,0,1,1,1,2};
    mech2::Simulation a, b;
    a.init_mech(loadout,{}); b.init_mech(loadout,{});
    a.set_difficulty_config(easy); b.set_difficulty_config(hard);
    a.mutable_state().current_heat=b.mutable_state().current_heat=50;
    a.step(1.0f,{}); b.step(1.0f,{});
    assert(a.state().current_heat<b.state().current_heat);
}

// FUN_10035940: codes typed with CTRL+ALT+SHIFT (key word high byte 7) toggle their effects.
void test_cheats() {
    mech2::NativeCheatMatcher matcher;
    const auto type=[](auto& target,std::string_view text,std::uint16_t high=0x700) {
        std::optional<mech2::NativeCheat> last;
        for(const char c:text) last=target(static_cast<std::uint16_t>(high|static_cast<unsigned char>(c)));
        return last;
    };
    const auto feed=[&](std::uint16_t word) { return matcher.key(word); };
    assert(!type(feed,"blorb",0x100)); // Other modifiers do not enter the buffer.
    assert(type(feed,"xxblorb")==mech2::NativeCheat::Blorb);
    assert(type(feed,"cia")==mech2::NativeCheat::Cia);
    assert(!type(feed,"ci"));
    assert(type(feed,"mightymouse")==mech2::NativeCheat::Mightymouse);
    assert(type(feed,"icanthackit")==mech2::NativeCheat::Icanthackit);
    mech2::MechLoadout loadout;
    loadout.tonnage=75;loadout.walk_mp=5;loadout.heat_sinks=15;
    loadout.armor.fill(10);loadout.internal_structure.fill(10);
    mech2::Simulation sim;
    sim.init_mech(loadout,{});
    const auto frame=[&](std::uint16_t word) {
        (void)sim.native_frame(word,mech2::CommandId::Unknown);
        return std::optional<mech2::NativeCheat>{};
    };
    (void)type(frame,"blorb");
    assert(sim.difficulty_config()[1]==1);
    sim.apply_player_damage(mech2::ArmorZone::Head,1000000.0f,7);
    assert(!sim.player_health().is_destroyed());
    (void)type(frame,"blorb");
    assert(sim.difficulty_config()[1]==0);
    (void)type(frame,"lemmy");
    assert(sim.difficulty_config()[0]==1 && sim.difficulty_config()[1]==1 && sim.difficulty_config()[4]==0);
    // zmak: a second advances a quarter of the native ticks.
    const auto start=sim.simulation_ticks();
    sim.step(1.0f,{});
    const auto normal=sim.simulation_ticks()-start;
    (void)type(frame,"zmak");
    const auto slow=sim.simulation_ticks();
    sim.step(1.0f,{});
    assert(sim.simulation_ticks()-slow==normal>>2);
    (void)type(frame,"zmak");
    // meepmeep enables CRACK_MODE's eightfold compression.
    sim.dispatch_command(mech2::CommandId::CrackMode);
    const auto before=sim.simulation_ticks();
    sim.step(1.0f,{});
    assert(sim.simulation_ticks()-before==normal);
    (void)type(frame,"meepmeep");
    sim.dispatch_command(mech2::CommandId::CrackMode);
    const auto fast=sim.simulation_ticks();
    sim.step(1.0f,{});
    assert(sim.simulation_ticks()-fast==normal*8);
}

// FUN_10036440 commands the controller consumes: TOGGLE_MASC (0x1001b291), JETTISON_AMMO
// (FUN_10041a70) and PAUSE_GAME (FUN_10009f10).
void test_commands() {
    mech2::MechLoadout loadout;
    loadout.tonnage=75;loadout.walk_mp=5;loadout.heat_sinks=15;
    loadout.armor.fill(10);loadout.internal_structure.fill(10);
    mech2::WeaponHardpoint mg;
    mg.location=3;mg.weapon_id=10;mg.weapon_group=1;mg.ammo_count=200;
    loadout.weapons.push_back(mg);
    const auto shown=[](const mech2::Simulation& sim,std::string_view text) {
        for(const auto& slot:sim.hud_text().slots) if(slot.active&&slot.text==text) return true;
        return false;
    };
    mech2::Simulation plain;
    plain.init_mech(loadout,{});
    plain.dispatch_command(mech2::CommandId::ToggleMasc);
    plain.step(1.0f/181.0f,{});
    assert(!plain.state().masc_enabled && shown(plain,"Not equipped with MASC."));
    auto masc_loadout=loadout;
    masc_loadout.critical_slots[2][0]=5000;
    masc_loadout.critical_slot_counts[2]=1;
    mech2::Simulation masc;
    masc.init_mech(masc_loadout,{});
    masc.dispatch_command(mech2::CommandId::ToggleMasc);
    masc.step(1.0f/181.0f,{});
    assert(masc.state().masc_enabled);
    masc.dispatch_command(mech2::CommandId::ToggleMasc);
    masc.step(1.0f/181.0f,{});
    assert(!masc.state().masc_enabled);
    // JETTISON_AMMO empties the selected weapon.
    assert(plain.loadout().weapons[0].ammo_count>0);
    plain.dispatch_command(mech2::CommandId::JettisonAmmo);
    plain.step(1.0f/181.0f,{});
    assert(plain.loadout().weapons[0].ammo_count==0 && shown(plain,"Ammo for current weapon jettisoned"));
    // CTRL-Q exits at any time, not only at the prompts (FUN_10036440 case 0x59, 0x10036b43).
    mech2::Simulation quit;
    quit.init_mech(loadout,{});
    (void)quit.native_frame(0x0171,mech2::CommandId::Unknown);
    assert(!quit.net_flow().exit && !quit.net_flow().exit_prompt);
    (void)quit.native_frame(0x0171,mech2::CommandId::ExitSim);
    assert(quit.net_flow().exit && !quit.net_flow().mission_over);
    {
        // DUMP_GIF (case 0x5b, 0x10036b59): the frame is taken first, then the bar is shown.
        mech2::Simulation keys;
        keys.init_mech(loadout,{});
        assert(!keys.take_image_dump());
        keys.dispatch_command(mech2::CommandId::DumpGif);
        assert(!shown(keys,"Image saved - MW2000?.888"));
        assert(keys.take_image_dump() && shown(keys,"Image saved - MW2000?.888") && !keys.take_image_dump());
        // TOGGLE_AUTOEJECT (0x10036823) and ENHANCED_VISION (0x10036ca0) wait for the player's
        // +0x14 & 0x2000: nothing before the first power-up.
        auto& engine=keys.native_overlays().engine;
        const auto eject=static_cast<std::size_t>(mech2::NativeMenuSetting::AutoEject);
        const auto enhance=static_cast<std::size_t>(mech2::NativeMenuSetting::ImageEnhancement);
        const auto eject_before=engine[eject];
        keys.dispatch_command(mech2::CommandId::ToggleAutoeject);
        keys.dispatch_command(mech2::CommandId::EnhancedVision);
        assert(engine[eject]==eject_before && engine[enhance]==0);
        assert(!shown(keys,"Automatic ejection ON") && !shown(keys,"Automatic ejection OFF"));
        keys.step(1.0f/181.0f,{});
        keys.dispatch_command(mech2::CommandId::ToggleAutoeject);
        assert(engine[eject]!=eject_before);
        assert(shown(keys,engine[eject]?"Automatic ejection ON":"Automatic ejection OFF"));
        keys.dispatch_command(mech2::CommandId::ToggleAutoeject);
        assert(engine[eject]==eject_before);
        keys.dispatch_command(mech2::CommandId::EnhancedVision);
        assert(engine[enhance]==1);
        keys.dispatch_command(mech2::CommandId::EnhancedVision);
        assert(engine[enhance]==0);
        // The world's VIEW chunk sets the camera's far distance (0x1003bd10), kept across a restart.
        assert(keys.native_hud().camera.far_distance==150000.0f);
        keys.init_environment({},{},mech2::ViewportView{64.0f,35000.0f});
        assert(keys.native_hud().camera.far_distance==35000.0f);
        keys.init_mech(loadout,{});
        assert(keys.native_hud().camera.far_distance==35000.0f);
    }
    // PAUSE_GAME pauses with its picture; the next key unpauses.
    (void)plain.native_frame(0x4500,mech2::CommandId::PauseGame);
    assert(plain.native_paused() && plain.pause_picture());
    (void)plain.native_frame(0,mech2::CommandId::Unknown);
    assert(plain.native_paused());
    (void)plain.native_frame(0x2000,mech2::CommandId::Unknown);
    assert(!plain.native_paused() && !plain.pause_picture());
}

// FUN_100175d0 / FUN_1001e990: a player hit over 2.0 through the head armor flashes
// palette 0x11 (mode 1); the n-th flash lasts trunc(3n / 15 * 362) ticks.
void test_damage_flash() {
    mech2::MechLoadout loadout;
    loadout.tonnage=75;loadout.walk_mp=5;loadout.heat_sinks=15;
    loadout.armor.fill(10);loadout.internal_structure.fill(10);
    mech2::Simulation sim;
    sim.init_mech(loadout,{});
    sim.step(1.0f/181.0f,{});
    assert(!sim.take_palette_flash());
    sim.apply_player_damage(mech2::ArmorZone::Head,15.0f,7);
    sim.step(1.0f/181.0f,{});
    const auto flash=sim.take_palette_flash();
    assert(flash && flash->slot==0x11 && flash->mode==1 && flash->ticks==72);
}

// FUN_100445a0: a class 0x10 object heats a mover inside its collision radius + 2r.
void test_environment_heat() {
    mech2::MechLoadout loadout;
    loadout.tonnage=75;loadout.walk_mp=5;loadout.heat_sinks=0;
    loadout.armor.fill(10);loadout.internal_structure.fill(10);
    mech2::Scene scene;
    mech2::SceneObject vent;
    vent.id=1;vent.parent_id=vent.raw_parent_id=-1;vent.flags=0x10;
    mech2::Mesh mesh;
    mesh.vertices.resize(2);
    mesh.vertices[0].x=-100;mesh.vertices[1].x=100; // r = 100
    vent.meshes.push_back(mesh);
    scene.objects.push_back(vent);
    const auto run=[&](bool tracking) {
        mech2::Simulation sim;
        sim.init_mech(loadout,{});
        sim.bind_world_scene(&scene);
        if(!tracking) sim.set_difficulty_config(std::array<std::uint8_t,0x17>{0,0,1,1,0,1});
        sim.mutable_state().current_heat=0;
        for(int i=0;i<181;++i) sim.step(1.0f/181.0f,{});
        return sim.state().current_heat;
    };
    const float hot=run(true), cold=run(false);
    assert(hot>0.0f && cold==0.0f);
}

mech2::Face mkface(std::vector<std::uint16_t> idx) {
    mech2::Face f;
    f.indices = std::move(idx);
    return f;
}

void test_simulation_synthetic() {
    mech2::Simulation sim;

    // INFRARED (0xa6, FUN_10036440 case 74) queues night-vision toggles for the day clock.
    assert(sim.take_night_vision_toggles() == 0);
    sim.dispatch_command(mech2::CommandId::Infrared);
    sim.dispatch_command(mech2::CommandId::Infrared);
    assert(sim.take_night_vision_toggles() == 2 && sim.take_night_vision_toggles() == 0);

    // 1. Setup Mech loadout: 2 Clan PPCs (id 21) + 1 Machine Gun (id 10)
    mech2::MechLoadout loadout;
    loadout.tonnage = 75;
    loadout.walk_mp = 5;
    loadout.heat_sinks = 15; // Synthetic dissipation capacity, not sink count
    loadout.jump_jets = 0;

    mech2::WeaponHardpoint hp_ppc1;
    hp_ppc1.location = 5; // Right Arm
    hp_ppc1.weapon_id = 21; // PPC
    hp_ppc1.weapon_group = 1;
    loadout.weapons.push_back(hp_ppc1);

    mech2::WeaponHardpoint hp_ppc2;
    hp_ppc2.location = 4; // Left Arm
    hp_ppc2.weapon_id = 21; // PPC
    hp_ppc2.weapon_group = 1;
    loadout.weapons.push_back(hp_ppc2);

    mech2::WeaponHardpoint hp_mg;
    hp_mg.location = 3; // Right Torso
    hp_mg.weapon_id = 10; // Machine Gun
    hp_mg.weapon_group = 2;
    hp_mg.ammo_count = 200;
    loadout.weapons.push_back(hp_mg);

    // Setup Mech physics
    mech2::MechPhysics physics;
    physics.torso_twist_limit_deg = 90.0;

    // Setup Environment
    mech2::PlanetEnvironment planet;
    planet.gravity = 1.0f; // 1.0 G
    planet.atmospheric_density = 1000.0f;
    planet.horizon_distance = 15000.0f;

    mech2::ClimateEnvironment climate;
    climate.ambient_temperature = 25;

    sim.init_mech(loadout, physics);
    sim.init_environment(planet, climate);

    // Initial state checks
    assert(sim.state().current_speed == 0.0f);
    assert(sim.state().heading_deg == 0.0f);
    assert(sim.state().torso_twist_deg == 0.0f);
    assert(sim.state().torso_pitch_deg == 0.0f);
    assert(sim.state().current_heat == 0.0f);
    assert(!sim.state().shutdown);
    assert(sim.state().weapon_cooldowns.size() == 3);

    // 2. Throttle and Acceleration stepping
    mech2::AnalogControlState controls;
    controls.throttle = 1.0f; // Full throttle forward

    // Physics consumes prior controller targets: throttle then speed each
    // require a controller phase before their response can advance.
    sim.step(1.0f, controls);
    assert(sim.state().current_speed == 0.0f);
    sim.step(1.0f, controls);
    assert(sim.state().current_speed == 0.0f);
    // A step longer than the recovered response duration reaches the MEK maximum.
    sim.step(1.0f, controls);
    assert(std::abs(sim.state().current_speed - sim.maximum_forward_speed()) < 0.01f);
    assert(sim.state().pos_z > 0.0f); // Moving along +Z when heading is 0 deg
    assert(std::abs(sim.state().pos_x) < 0.001f);

    // The speed remains at the MEK-derived maximum.
    sim.step(1.0f, controls);
    assert(std::abs(sim.state().current_speed - sim.maximum_forward_speed()) < 0.01f);

    // Neutral throttle propagates through both response targets.
    controls.throttle = 0.0f;
    for (int i = 0; i < 3; ++i) sim.step(1.0f, controls);
    assert(sim.state().current_speed == 0.0f);

    // 3. Rudder and Torso Yaw / Pitch limits
    controls.rudder = 1.0f; // Turn right (90 deg/s at rest)
    sim.step(1.0f, controls); // Controller sets next-frame yaw target.
    sim.step(2.0f, controls);
    assert(std::abs(sim.state().heading_deg - 180.0f) < 0.1f);

    // Rudder wrapping around 360 deg
    sim.step(11.0f, controls); // 180 + 990 = 1170 -> 90 deg
    assert(sim.state().heading_deg >= 0.0f && sim.state().heading_deg < 360.0f);
    assert(std::abs(sim.state().heading_deg - 90.0f) < 0.1f);
    controls.rudder = 0.0f;

    // Torso twist clamping
    controls.torso_yaw = 1.0f; // Twist right (45 deg/s)
    sim.step(3.0f, controls); // Set the native absolute target.
    sim.step(3.0f, controls); // 45 * 3 = 135 deg -> clamped to 90 deg
    assert(std::abs(sim.state().torso_twist_deg - 90.0f) < 0.001f);

    controls.torso_yaw = -1.0f; // Twist left
    sim.step(5.0f, controls); // Set next-frame target.
    sim.step(5.0f, controls); // Clamped to -90 deg
    assert(std::abs(sim.state().torso_twist_deg - (-90.0f)) < 0.001f);
    controls.torso_yaw = 0.0f;

    // Torso pitch clamping (the poller's torso_tilt range, -60 to +60 deg)
    controls.torso_pitch = 1.0f;
    sim.step(3.0f, controls); // Set next-frame target.
    sim.step(3.0f, controls); // 30 * 3 = 90 deg -> clamped to +60 deg
    assert(std::abs(sim.state().torso_pitch_deg - 60.0f) < 0.001f);

    controls.torso_pitch = -1.0f;
    sim.step(5.0f, controls); // Set next-frame target.
    sim.step(5.0f, controls); // Clamped to -60 deg
    assert(std::abs(sim.state().torso_pitch_deg - (-60.0f)) < 0.001f);
    controls.torso_pitch = 0.0f;

    // Center torso
    sim.step(1.0f, controls);

    // 4. Weapon Firing, Cooldowns, Ammo, and Projectiles
    // Every weapon record starts in group 0; FIRE_WEAPON_GROUP (+0x27) arms the group.
    controls.fire_weapon_group = true;
    sim.step(0.01f, controls);
    controls.fire_weapon_group = false;
    sim.step(22.01f/181.0f, controls);

    // Both PPCs (12.5 heat each) + MG fired -> heat = 25.0
    // PPC cadence is recovered from the native scheduling fields.
    assert(sim.state().current_heat > 20.0f);
    assert(sim.state().weapon_cooldowns[0] > 0.0f);
    assert(sim.state().weapon_cooldowns[1] > 0.0f);
    assert(sim.loadout().weapons[2].ammo_count == 199); // MG ammo consumed
    // Downward-facing synthetic shots may already have hit the ground.

    // Cooldown test: firing immediately while on cooldown does not fire PPCs again
    const float heat_before = sim.state().current_heat;
    controls.fire_group[0] = true; // weapon_fire_group_1 fires group 0.
    sim.step(0.01f, controls);
    controls.fire_group[0] = false;
    assert(sim.state().current_heat <= heat_before); // No additional heat added

    // 5. Emergency Reactor Shutdown and Auto-Restart
    {
        mech2::Simulation shutdown_sim;
        mech2::MechLoadout hot_loadout = loadout;
        // Four PPCs provide 50 heat, below the original shutdown warning band.
        hot_loadout.weapons.push_back(hp_ppc1);
        hot_loadout.weapons.push_back(hp_ppc2);
        shutdown_sim.init_mech(hot_loadout, physics);
        shutdown_sim.init_environment(planet, climate);

        // Weapon heat is in the recovered catalog units; 50 is not shutdown heat.
        shutdown_sim.fire_weapons(0);
        shutdown_sim.step(22.01f/181.0f, controls);
        assert(shutdown_sim.state().current_heat >= 49.0f);
        shutdown_sim.step(0.01f, controls);
        assert(!shutdown_sim.state().shutdown);

        // Enter the native 80..100 pending-shutdown region, then wait >1086 ticks.
        shutdown_sim.mutable_state().current_heat = 90.0f;
        shutdown_sim.step(0.01f, controls);
        assert(!shutdown_sim.state().shutdown);
        shutdown_sim.step(6.125f, controls);
        assert(shutdown_sim.state().shutdown);

        controls.throttle = 1.0f;
        shutdown_sim.step(1.0f, controls);
        assert(shutdown_sim.state().current_speed == 0.0f);
        for (int i = 0; i < 80; ++i) shutdown_sim.step(0.125f, controls);
        assert(shutdown_sim.state().current_heat <= 65.0f);
        assert(!shutdown_sim.state().shutdown);
        controls.throttle = 0.0f;
    }

    // 6. Ballistic Projectile Physics under Gravity
    {
        mech2::Simulation ballistics_sim;
        mech2::MechLoadout b_loadout;
        mech2::WeaponHardpoint hp_ac;
        hp_ac.weapon_id = 10; // Machine gun: 300 original world units/tick.
        hp_ac.ammo_count = 500;
        b_loadout.weapons.push_back(hp_ac);
        ballistics_sim.init_mech(b_loadout, physics);
        ballistics_sim.init_environment(planet, climate);

        ballistics_sim.mutable_state().pos_y=1000;
        ballistics_sim.fire_weapons(0);
        assert(ballistics_sim.state().projectiles.empty());
        ballistics_sim.step(11.01f/181.0f, controls);
        assert(ballistics_sim.state().projectiles.size()==1);
        const auto proj=ballistics_sim.state().projectiles[0];
        assert(proj.damage==1.0f);
        assert(proj.vel_y<0.0f);
        assert(proj.vel_z==300.0f*181.0f);
        ballistics_sim.step(0.4f, controls);
        assert(ballistics_sim.state().projectiles.empty());
    }

    // 7. Mission Manager Integration
    {
        mech2::MissionInit minit;
        minit.time_limit_seconds = 100;
        sim.mission_manager().init(minit);

        mech2::MissionObjective obj_kill;
        obj_kill.target_id = 42;
        obj_kill.type = mech2::ObjectiveType::Primary;
        sim.mission_manager().add_objective(obj_kill);

        assert(sim.mission_manager().time_remaining() == 100.0f);
        assert(!sim.mission_manager().is_primary_complete());

        // Step simulation 20 seconds
        for (int i = 0; i < 20; ++i) {
            sim.step(1.0f, controls);
        }
        assert(std::abs(sim.mission_manager().time_remaining() - 80.0f) < 0.01f);

        // Complete objective
        sim.mission_manager().complete_objective(42);
        assert(sim.mission_manager().is_primary_complete());
        assert(!sim.mission_manager().is_failed());
        assert(sim.mission_manager().is_success());
    }

    // 8. Terrain heightfield clamping and building collision
    {
        mech2::Scene scene;
        mech2::SceneObject ground;
        ground.id = 1; ground.raw_id = 1; ground.parent_id = -1; ground.raw_parent_id = -1;
        ground.type = 5;
        mech2::Mesh m;
        m.vertices = {{-1000, 100, -1000, 0, 1, 0, 0, 0}, {1000, 100, -1000, 0, 1, 0, 0, 0},
                      {1000, 100, 1000, 0, 1, 0, 0, 0}, {-1000, 100, 1000, 0, 1, 0, 0, 0}};
        m.faces.push_back(mkface({0, 1, 2, 3}));
        ground.meshes.push_back(m);
        scene.objects.push_back(ground);

        mech2::Simulation tsim;
        tsim.init_mech(loadout, physics);
        tsim.init_environment(planet, climate);
        tsim.bind_world_scene(&scene);
        mech2::AnalogControlState c;
        tsim.step(0.1f, c);
        assert(std::abs(tsim.state().pos_y - 100.0f) < 0.01f);
    }

    // 9. Real Mech Collision Radius (545 for Timber Wolf) Building Push-Out
    {
        mech2::Scene scene;
        mech2::SceneObject bld;
        bld.id = 10; bld.raw_id = 10; bld.parent_id = -1; bld.raw_parent_id = -1;
        bld.type = 0; // Solid structure
        mech2::Mesh m;
        m.vertices = {{2000, 0, -500, 0, 1, 0, 0, 0}, {2500, 0, -500, 0, 1, 0, 0, 0},
                      {2500, 1000, 500, 0, 1, 0, 0, 0}, {2000, 1000, 500, 0, 1, 0, 0, 0}};
        m.faces.push_back(mkface({0, 3, 2, 1}));
        bld.meshes.push_back(m);
        scene.objects.push_back(bld);

        mech2::MechPhysics tw_phys = physics;
        tw_phys.collision_radius = 545; // Real Timber Wolf collision radius from MGDF (FUN_1003de10)

        mech2::Simulation bld_sim;
        bld_sim.init_mech(loadout, tw_phys);
        bld_sim.init_environment(planet, climate);
        bld_sim.bind_world_scene(&scene);

        // Place mech at x = 1600, heading 90 deg (moving along +X into building)
        bld_sim.mutable_state().pos_x = 1600.0f;
        bld_sim.mutable_state().pos_y = 50.0f;
        bld_sim.mutable_state().pos_z = 0.0f;
        bld_sim.mutable_state().heading_deg = 90.0f;
        bld_sim.mutable_state().current_speed = 20.0f; // Moving at 20 m/s forward

        mech2::AnalogControlState c;
        c.throttle = 1.0f;

        // Step 10 seconds: mech reaches building edge [2000..2500] and gets pushed out
        // Outer boundary is exp_xmin = 2000 - 545 = 1455.0f
        for (int i = 0; i < 100; ++i) {
            bld_sim.step(0.1f, c);
        }
        assert(bld_sim.state().pos_x <= 1455.01f);
    }

    // 10. PTBL Path Follower Driving Bound World Scene Objects
    {
        mech2::Scene scene;
        mech2::SceneObject mover;
        mover.id = 50; mover.raw_id = 50; mover.parent_id = -1; mover.raw_parent_id = -1;
        mover.type = 1;
        mover.base_local.translation = {0.0f, 0.0f, 0.0f};
        mover.local = mover.base_local;
        scene.objects.push_back(mover);

        mech2::PtblPath path;
        path.name = "drawbridge";
        // AMY_ARE2's "bridge": raised for 728 ticks, lowered over the next 182.
        path.points = {
            mech2::PtblControlPoint{0.0f, 2680.0f, 0.0f, 0.0f, 45.0f, 0.0f, 182.0f},
            mech2::PtblControlPoint{0.0f, 2680.0f, 0.0f, 0.0f, 45.0f, 0.0f, 546.0f},
            mech2::PtblControlPoint{0.0f, 2410.0f, 0.0f, 0.0f, 45.0f, 90.0f, 182.0f},
            mech2::PtblControlPoint{0.0f, 2400.0f, 0.0f, 0.0f, 45.0f, 90.0f, 182.0f}
        };
        scene.paths.push_back(path);

        mech2::Simulation task_sim;
        task_sim.init_mech(loadout, physics);
        task_sim.init_environment(planet, climate);
        task_sim.bind_world_scene(&scene);

        // Add Type 5 path follower task
        mech2::SceneTask tsk;
        tsk.type = mech2::SceneTaskType::SplinePathFollower;
        tsk.object_id = 50;
        tsk.path_name = "drawbridge";
        tsk.spline_loop_mode = mech2::SplineLoopMode::OneShot;
        tsk.spline_rotate = false;
        task_sim.task_runner().add_task(tsk);

        // FUN_1000f863 holds the segment's start angles: the bridge stays up (rz 0) until
        // 728 ticks, then turns toward 90 through the 0.3 s ramp and stops at the last point.
        mech2::AnalogControlState c;
        for (int k = 0; k < 79; ++k) task_sim.step(0.05f, c); // 3.95 s = 715 ticks.
        const auto* st = task_sim.task_runner().find_object_state(50);
        assert(st != nullptr && std::abs(st->euler_angles_deg.z) < 0.01f);
        assert(std::abs(st->euler_angles_deg.y - 45.0f) < 0.5f);
        for (int k = 0; k < 20; ++k) task_sim.step(0.05f, c); // 4.95 s = 896 ticks.
        assert(st->euler_angles_deg.z > 80.0f && st->euler_angles_deg.z < 90.0f && !st->spline_finished);
        for (int k = 0; k < 20; ++k) task_sim.step(0.05f, c); // 5.95 s: past 910, stopped.
        assert(st->spline_finished && st->euler_angles_deg.z > 85.0f && st->euler_angles_deg.z < 90.0f);
        assert(std::abs(st->position.y - 2410.0f) < 10.0f);
        assert(std::abs(scene.objects[0].local.translation.y - st->position.y) < 0.01f);
    }

    // 11. TSK type 1 (FUN_1000edc0) writes the node's current level, with the face count it
    // read on its first run. Golden Spade's plasma slabs (S_APOWRA: a four-face slab, then a
    // one-face level from 25000) start on the level created last, so the count is 1: the
    // original draws a near slab's top as the cycled colour and its sides as stored (0x1270),
    // which the shim's MW2_CIF_FACES log shows as one 0x210..0x240 and one 0x1270 face a slab.
    {
        mech2::Scene scene;
        mech2::SceneObject slab;
        slab.id = 60; slab.raw_id = 60; slab.parent_id = -1; slab.raw_parent_id = -1;
        mech2::Mesh near_level, far_level;
        near_level.name = "s-1powra_1"; near_level.flags = 0x1000;
        near_level.faces.resize(4);
        far_level.name = "s-2powra_25000"; far_level.flags = 0x1000;
        far_level.faces.resize(1);
        for (auto& f : near_level.faces) f.attr = 0x1270;
        far_level.faces[0].attr = 0x1270;
        slab.meshes = {near_level, far_level};
        scene.objects.push_back(slab);

        mech2::Simulation cycle_sim;
        cycle_sim.init_mech(loadout, physics);
        cycle_sim.init_environment(planet, climate);
        cycle_sim.bind_world_scene(&scene);
        mech2::SceneTask tsk;
        tsk.type = mech2::SceneTaskType::FaceColorCycling;
        tsk.object_id = 60;
        tsk.param1 = 10;
        tsk.face_words = {0x210, 0x220, 0x230};
        cycle_sim.task_runner().add_task(tsk);

        mech2::AnalogControlState c;
        cycle_sim.step(0.05f, c);
        const auto& meshes = scene.objects[0].meshes;
        // Never drawn: the far level is current, and its one face is the count.
        assert(meshes[1].faces[0].attr == mech2::native_face_cycle_word(tsk, 0, cycle_sim.simulation_ticks()));
        for (const auto& f : meshes[0].faces) assert(f.attr == 0x1270);
        // A draw of the near level makes it current: its first face cycles, the rest stay.
        const std::pair<std::int32_t, std::size_t> drawn[] = {{60, 0}};
        cycle_sim.record_drawn_levels(drawn);
        const auto far_word = meshes[1].faces[0].attr;
        for (int k = 0; k < 4; ++k) cycle_sim.step(0.05f, c); // 36 ticks: the task is due again.
        assert(std::find(tsk.face_words.begin(), tsk.face_words.end(), meshes[0].faces[0].attr) != tsk.face_words.end());
        for (std::size_t f = 1; f < 4; ++f) assert(meshes[0].faces[f].attr == 0x1270);
        assert(meshes[1].faces[0].attr == far_word);
    }

    std::cout << "test_simulation_synthetic: PASSED\n";
}

void test_simulation_archive(const std::string& prj_path) {
    const auto project = mech2::Project::load(prj_path);

    // 1. Load TBR00STD.MEK (Timber Wolf)
    const mech2::Entry* mek_entry = nullptr;
    for (const auto& entry : project.entries()) {
        if (entry.filename == "TBR00STD.MEK") {
            mek_entry = &entry;
            break;
        }
    }
    assert(mek_entry != nullptr && "TBR00STD.MEK must exist in MW2.PRJ");
    const auto loadout = mech2::decode_mek(project.data(*mek_entry));
    assert(loadout.tonnage == 75);
    const int total_armor = std::accumulate(loadout.armor.begin(), loadout.armor.end(), 0);
    assert(total_armor == 230);
    assert(!loadout.weapons.empty());

    // 2. Load PROVPLT1.BWD (World environment)
    const mech2::Entry* bwd_entry = nullptr;
    for (const auto& entry : project.entries()) {
        if (entry.filename == "PROVPLT1.BWD") {
            bwd_entry = &entry;
            break;
        }
    }
    assert(bwd_entry != nullptr && "PROVPLT1.BWD must exist in MW2.PRJ");
    const auto chunks = mech2::parse_bwd(project.data(*bwd_entry));

    mech2::PlanetEnvironment planet;
    mech2::ClimateEnvironment climate;
    bool found_plnt = false, found_clim = false;

    for (const auto& chunk : chunks) {
        if (chunk.tag == "PLNT") {
            planet = mech2::decode_plnt(chunk.payload);
            found_plnt = true;
        } else if (chunk.tag == "CLIM") {
            climate = mech2::decode_clim(chunk.payload);
            found_clim = true;
        }
    }
    assert(found_plnt);
    assert(found_clim);

    // 3. Initialize simulation with archive data
    mech2::Simulation sim;
    mech2::MechPhysics physics;
    physics.torso_twist_limit_deg = 90.0; // Until the selected chassis MGDF is bound

    sim.init_mech(loadout, physics);
    sim.init_environment(planet, climate);

    // 4. Step through combat simulation maneuvers
    mech2::AnalogControlState controls;
    controls.throttle = 0.8f;
    controls.rudder = 0.2f;

    for (int step = 0; step < 100; ++step) {
        // Fire weapons occasionally
        if (step % 20 == 0) {
            controls.fire_primary = true;
        } else {
            controls.fire_primary = false;
        }

        sim.step(0.05f, controls);

        // Invariants
        assert(!std::isnan(sim.state().pos_x));
        assert(!std::isnan(sim.state().pos_y));
        assert(!std::isnan(sim.state().pos_z));
        assert(!std::isnan(sim.state().current_speed));
        assert(!std::isnan(sim.state().current_heat));
        assert(sim.state().current_heat >= 0.0f);
        assert(sim.state().heading_deg >= 0.0f && sim.state().heading_deg < 360.0f);
        assert(sim.state().torso_twist_deg >= -90.0f && sim.state().torso_twist_deg <= 90.0f);
        assert(sim.state().torso_pitch_deg >= -60.0f && sim.state().torso_pitch_deg <= 60.0f);
    }

    // 5. Verify AI Manager, SceneTaskRunner, and HUD overlay integration in Simulation
    sim.ai_manager().set_ait_tables(mech2::load_all_ait_tables(project));
    assert(sim.ai_manager().ait_tables().size() == 9);
    sim.task_runner().load_tasks(mech2::extract_bwd_scene_tasks(chunks));

    // Spawn an enemy target right in front of the player and register an objective for its destruction
    mech2::Simulation combat_sim;
    // This mission-scoring fixture uses the legacy 12-unit NPC proxy. Place
    // an unbound shooter origin at its middle; this is not native muzzle parity.
    auto scoring_physics = physics;
    scoring_physics.ground_clearance = 6;
    combat_sim.init_mech(loadout, scoring_physics);
    combat_sim.init_environment(planet, climate);
    combat_sim.ai_manager().set_ait_tables(sim.ai_manager().ait_tables());

    mech2::InitRecord enemy_spawn{};
    enemy_spawn.x = 0.0f;
    enemy_spawn.y = 0.0f;
    enemy_spawn.z = 50.0f; // 50m directly ahead along +Z
    enemy_spawn.group_id = 77;
    mech2::MechLoadout light_target = loadout;
    light_target.armor.fill(1);
    light_target.internal_structure.fill(1);
    combat_sim.ai_manager().spawn_unit(enemy_spawn, light_target, mech2::AiBehaviorState::Defend, 0);

    mech2::MissionInit minit;
    minit.time_limit_seconds = 300;
    combat_sim.mission_manager().init(minit);
    mech2::MissionObjective kill_obj;
    kill_obj.target_id = 77;
    kill_obj.type = mech2::ObjectiveType::Primary;
    combat_sim.mission_manager().add_objective(kill_obj);

    mech2::AnalogControlState fire_ctrl{};
    fire_ctrl.fire_primary = true;
    for (int t = 0; t < 40; ++t) {
        combat_sim.step(0.02f, fire_ctrl);
        fire_ctrl.fire_primary = false;
    }
    assert(!combat_sim.ai_manager().units()[0].is_alive());
    assert(combat_sim.mission_manager().is_primary_complete());
    assert(combat_sim.mission_manager().is_success());

    // Build and render 2D HUD overlay from simulation telemetry
    const auto hud_state = combat_sim.build_hud_state();
    assert(!hud_state.weapons.empty());
    assert(hud_state.mission_status == "MISSION SUCCESSFUL");
    std::vector<std::uint8_t> fb(320 * 200 * 3, 0);
    mech2::render_hud_overlay(fb, 320, 200, hud_state);
    const bool any_lit = std::any_of(fb.begin(), fb.end(), [](std::uint8_t v) { return v > 0; });
    assert(any_lit);

    std::cout << "test_simulation_archive (Timber Wolf on PROVPLT1 + AI + HUD): PASSED\n";
}

} // namespace

void test_power_up_clears_controls() {
    // FUN_1001a530 outside power state 2 (0x1001aea3) clears the control record each update.
    mech2::MechLoadout loadout;
    loadout.tonnage=75;loadout.walk_mp=5;loadout.heat_sinks=15;
    loadout.armor.fill(10);loadout.internal_structure.fill(10);
    mech2::Simulation sim;
    sim.set_mission_power_up(true);
    sim.init_mech(loadout,{});
    // Before the first update the HUD sees +0xa0 = 0 (FUN_10019460, 0x1001954c), not a powered 'Mech.
    assert(sim.state().power_phase==mech2::NativePowerPhase::StartupRequested);
    mech2::NativeControlRecord record;
    sim.set_control_record(&record);
    namespace c=mech2::native_control;
    record.set_f(c::kThrottle,1.0f);
    record.set_b(c::kReverse,1);
    record.set_b(c::kWeaponFire,1);
    sim.step(1.0f/181.0f,{});
    assert(sim.state().power_phase!=mech2::NativePowerPhase::Active);
    assert(record.f(c::kThrottle)==0.0f && record.b(c::kReverse)==0 && record.b(c::kWeaponFire)==0 &&
           record.b(c::kThrottleSet)==1);
    for(int i=0;i<2000 && sim.state().power_phase!=mech2::NativePowerPhase::Active;++i) sim.step(1.0f/181.0f,{});
    assert(sim.state().power_phase==mech2::NativePowerPhase::Active);
    record.set_f(c::kThrottle,1.0f);
    sim.step(1.0f/181.0f,{});
    assert(record.f(c::kThrottle)==1.0f); // Powered, the record is the player's again.
}

void test_lemmy_jump_pack() {
    // LEMMY (0x100359cf) and FLYGIRL set DAT_1008de94, the player's control +0x44; then
    // FUN_1001a530 (0x1001a93a) gives a mech without jets (fuel -2) fuel 0x712, three jets
    // and three gravities of thrust.
    mech2::MechLoadout loadout;
    loadout.tonnage=75;loadout.walk_mp=5;loadout.heat_sinks=15;
    loadout.armor.fill(10);loadout.internal_structure.fill(10);
    mech2::Simulation sim;
    sim.init_mech(loadout,{});
    mech2::NativeControlRecord record;
    sim.set_control_record(&record);
    namespace c=mech2::native_control;
    sim.step(1.0f/181.0f,{});
    assert(sim.state().jump.fuel_ticks==-2);
    for(const char ch:std::string_view("lemmy")) (void)sim.native_frame(static_cast<std::uint16_t>(0x700|ch),mech2::CommandId::Unknown);
    assert(record.b(c::kJetPack)==1);
    sim.step(1.0f/181.0f,{});
    assert(sim.state().jump.fuel_ticks==mech2::kNativeJumpFuelCapacity && sim.state().jump.jet_count==3);
    assert(std::abs(sim.state().jump.vertical_acceleration-mech2::native_vertical_gravity(1.0f)*3.0f)<1e-7f);
    std::cout << "test_lemmy_jump_pack: PASSED\n";
}

void test_torso_pan_write_back() {
    // FUN_1001a530: a pan past the twist limit is clamped and written back to the control
    // record with its set byte (0x1001ae22..0x1001ae62); a finished feet-to-torso centring
    // zeroes the record's pan and sets its reset byte (0x1001ac0d..0x1001ac2d).
    mech2::MechLoadout loadout;
    loadout.tonnage=75;loadout.walk_mp=5;loadout.heat_sinks=15;
    loadout.armor.fill(10);loadout.internal_structure.fill(10);
    mech2::MechPhysics physics;
    physics.torso_twist_limit_deg=60;
    mech2::Simulation sim;
    sim.set_mission_power_up(true);
    sim.init_mech(loadout,physics);
    mech2::NativeControlRecord record;
    sim.set_control_record(&record);
    namespace c=mech2::native_control;
    for(int i=0;i<2000 && sim.state().power_phase!=mech2::NativePowerPhase::Active;++i) sim.step(1.0f/181.0f,{});
    assert(sim.state().power_phase==mech2::NativePowerPhase::Active);
    mech2::AnalogControlState in;
    in.torso_pan_deg=90.0f;
    record.set_f(c::kTorsoPan,90.0f);
    sim.step(1.0f/75.0f,in);
    assert(record.f(c::kTorsoPan)==60.0f && record.b(c::kTorsoPanSet)==1);
    record.set_b(c::kTorsoPanSet,0);
    in.torso_pan_deg=-40.0f;
    record.set_f(c::kTorsoPan,-40.0f);
    for(int i=0;i<150;++i) sim.step(1.0f/75.0f,in);
    assert(std::abs(sim.state().torso_twist_deg+40.0f)<0.5f && record.b(c::kTorsoPanSet)==0);
    sim.dispatch_command(mech2::CommandId::FeetToTorso);
    bool reset=false;
    for(int i=0;i<300 && !reset;++i) {
        sim.step(1.0f/75.0f,in);
        reset=record.b(c::kTorsoPanReset)==1;
    }
    assert(reset && record.f(c::kTorsoPan)==0.0f && std::abs(sim.state().torso_twist_deg)<1.0f);
    std::cout << "test_torso_pan_write_back: PASSED\n";
}

// FUN_10021b80 sets a class-3 mover's weapon count to ten (the records past the MEK's dead),
// so the RED_SCN1 dropship (DRP00RED.MEK, no weapon pairs) is exhausted for FUN_10020b50 and
// never answers the enemy-sighted event; class-3 turrets try all ten records per attempt.
void test_legless_weapon_records(const std::string& prj_path) {
    const auto project = mech2::Project::load(prj_path);
    const auto find = [&](std::string_view name) {
        for (const auto& entry : project.entries()) if (entry.filename == name) return &entry;
        throw std::runtime_error("missing " + std::string(name));
    };
    const auto& mek = *find("NVA00STD.MEK");
    const auto chassis = mech2::load_mech_chassis(project, mek);
    mech2::Simulation sim;
    sim.init_mech(mech2::decode_mek(project.data(mek)), chassis.physics);
    sim.ai_manager().set_ait_tables(mech2::load_all_ait_tables(project));
    mech2::BwdWalkOptions walk;
    walk.player_model = chassis.model->name;
    auto world = mech2::load_world_scene(project, *find("RED_SCN1.BWD"), 0, walk);
    sim.bind_world_scene(&world, project);
    sim.step(0.05f, {});
    const auto& units = sim.ai_manager().units();
    bool dropship = false;
    for (std::size_t i = 0; i < units.size(); ++i) {
        if (units[i].spawn_record.config_str != "DRP00RED.MEK") continue;
        const auto& slots = sim.npc_weapon_slots()[i];
        assert(slots.size() == 10 && std::none_of(slots.begin(), slots.end(), [](const auto& s) { return s.enabled; }));
        dropship = true;
    }
    assert(dropship);
    const auto& movers = sim.native_ai().movers;
    assert(std::any_of(movers.begin(), movers.end(), [](const auto& m) { return m.kind == 3 && m.weapons_exhausted; }));
    std::cout << "test_legless_weapon_records: PASSED\n";
}

// LITO (0x1003ce52) and the frame routine (0x100048db): TEALPLT1's object 0, which three TSK
// orbits carry round the origin, is the light. The original's camera light vector, read from
// its memory in CHEDSCN1 (the same planet chunks), was (0, 2000, 18000) at tick 0,
// (9745.5, 2000, 15638.7) at tick 496 and (18145.6, 2000, 7905.8) at tick 1063.
void test_light_object(const std::string& prj_path) {
    const auto project = mech2::Project::load(prj_path);
    const auto find = [&](std::string_view name) {
        for (const auto& entry : project.entries()) if (entry.filename == name) return &entry;
        throw std::runtime_error("missing " + std::string(name));
    };
    const auto& mek = *find("NVA00STD.MEK");
    const auto chassis = mech2::load_mech_chassis(project, mek);
    mech2::BwdWalkOptions walk;
    walk.player_model = chassis.model->name;
    const auto run = [&](std::string_view name) {
        mech2::Simulation sim;
        sim.init_mech(mech2::decode_mek(project.data(mek)), chassis.physics);
        sim.ai_manager().set_ait_tables(mech2::load_all_ait_tables(project));
        auto world = mech2::load_world_scene(project, *find(name), 0, walk);
        std::vector<mech2::SceneTask> tasks;
        for (const auto& record : world.task_records) {
            auto task = mech2::parse_tsk_chunk(std::span<const std::uint8_t>(record.payload));
            task.object_id = static_cast<std::int32_t>(record.object_base + static_cast<std::int16_t>(task.object_id));
            task.chunk = record.chunk;
            tasks.push_back(std::move(task));
        }
        sim.task_runner().load_tasks(std::move(tasks));
        sim.bind_world_scene(&world, project);
        std::vector<std::optional<mech2::math::Vec3>> seen;
        seen.push_back(sim.light_object_position());
        for (int i = 0; i < 188; ++i) {
            sim.step(0.0147f, {});
            if (i < 2) seen.push_back(sim.light_object_position());
        }
        seen.push_back(sim.light_object_position());
        return std::pair{world.light_object_id, seen};
    };
    const auto [teal_id, teal] = run("TEALSCN1.BWD");
    assert(teal_id >= 0);
    // The first frame is lit by the LITE chunk; each later one from the update before it.
    assert(!teal[0] && !teal[1] && teal[2]);
    assert(std::abs(teal[2]->x) < 120.0f && teal[2]->y == 2000.0f && std::abs(teal[2]->z - 18000.0f) < 5.0f);
    const auto& late = *teal[3]; // After 188 updates of 2.66 ticks: the object at tick 497.
    assert(std::abs(late.x - 9745.5f) < 150.0f && late.y == 2000.0f && std::abs(late.z - 15638.7f) < 150.0f);
    const auto [amy_id, amy] = run("AMY_SCN1.BWD");
    assert(amy_id == -1 && !amy[3]);
    std::cout << "test_light_object: PASSED\n";
}

int main(int argc, char** argv) {
    test_player_terminal_controller();
    test_torso_pan_write_back();
    test_lemmy_jump_pack();
    test_difficulty_config();
    test_cheats();
    test_commands();
    test_power_up_clears_controls();
    test_damage_flash();
    test_environment_heat();
    test_simulation_synthetic();

    if (argc >= 2) {
        test_simulation_archive(argv[1]);
        test_legless_weapon_records(argv[1]);
        test_light_object(argv[1]);
    }

    std::cout << "All simulation tests PASSED.\n";
    return 0;
}
