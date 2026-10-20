#include "mech2/movement.hpp"
#include "mech2/sim.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
void near(float actual, float expected, const char* message) {
    check(std::isfinite(actual) && std::abs(actual - expected) < 0.002f, message);
}
mech2::Simulation make_sim() {
    mech2::Simulation sim;
    mech2::MechLoadout loadout;
    loadout.walk_mp = 5;
    loadout.heat_sinks = 32;
    mech2::MechPhysics physics;
    // Deliberately misleading legacy labels must not drive actual movement.
    physics.max_forward_speed = 5000;
    physics.max_reverse_speed = -5000;
    physics.turn_rate = 100;
    physics.torso_twist_rate = 200;
    physics.torso_twist_limit_deg = 90;
    sim.init_mech(loadout, physics);
    return sim;
}
void movement() {
    auto sim = make_sim();
    const float maximum = sim.maximum_forward_speed();
    check(maximum > 1400 && maximum < 1600, "MEK native speed to world/second");
    mech2::AnalogControlState input;
    input.throttle = 1;
    sim.step(0.05f, input);
    near(sim.state().current_speed, 0, "first physics phase precedes new throttle target");
    near(sim.state().pos_z, 0, "new input does not bypass controller phase");
    sim.step(0.05f, input); // Throttle response now advances; speed target updates at end.
    near(sim.state().current_speed, 0, "speed response consumes previous controller target");
    sim.step(0.05f, input);
    near(sim.state().current_speed, maximum * 0.06181130002f, "two staged scalar responses");
    near(sim.state().ground_velocity.z, maximum * 0.01236226000f, "ground velocity response");
    near(sim.state().pos_z, maximum * 0.000307349006f, "ground integrated displacement");
    for (int i = 0; i < 3; ++i) sim.step(0.25f, input);
    near(sim.state().current_speed, maximum, "forward target");
    input.throttle = -1;
    for (int i = 0; i < 3; ++i) sim.step(0.25f, input);
    near(sim.state().current_speed, -maximum * 0.5f, "half-speed reverse gait");
    near(sim.build_hud_state().speed_kph, -maximum * 0.5f / 181 * 6.516f, "HUD native speed units");

    auto yaw = make_sim();
    input = {};
    input.rudder = 1;
    yaw.step(0.1f, input);
    near(yaw.state().heading_deg, 0, "first yaw command sets next-frame target");
    yaw.step(0.1f, input);
    near(yaw.state().heading_deg, 2.9669424f, "yaw response before heading integration");
    yaw.step(0.1f, input);
    near(yaw.state().heading_deg, 7.9173104f, "yaw consumes remaining gap");
    input.rudder = 0;
    yaw.step(0.1f, input);
    near(yaw.state().heading_deg, 14.1936148f, "release updates the next physics phase's yaw target");

    auto torso = make_sim();
    input = {};
    input.torso_yaw = 1;
    torso.step(0.1f, input);
    near(torso.state().torso_twist_deg, 0, "torso target affects the following physics phase");
    input.torso_yaw = 0;
    torso.step(0.1f, input);
    near(torso.state().torso_twist_deg, 2.2252068f, "absolute torso target response");
    input.torso_yaw = 0;
    torso.step(0.1f, input);
    near(torso.state().torso_twist_deg, 3.3439572f, "torso retains target after key release");
}
void cooling() {
    auto sim = make_sim();
    mech2::PlanetEnvironment planet;
    planet.ambient_temperature = -31;
    mech2::ClimateEnvironment climate;
    climate.ambient_temperature = 100;
    sim.init_environment(planet, climate);
    sim.mutable_state().current_heat = 80;
    sim.step(1, {});
    near(sim.state().current_heat, 71.162109375f, "PLNT temperature drives native cooling");

    auto single = make_sim();
    auto split = make_sim();
    single.mutable_state().current_heat = split.mutable_state().current_heat = 50;
    single.step(1, {});
    for (int i = 0; i < 8; ++i) split.step(0.125f, {});
    near(split.state().current_heat, single.state().current_heat, "fractional ticks retained between frames");
    split.set_thermal_difficulty(mech2::ThermalDifficulty::Hard);
    split.mutable_state().current_heat = 50;
    split.step(1, {});
    near(split.state().current_heat, 46.02294921875f, "simulation difficulty selects cooling");

    const float before = single.state().current_heat;
    single.step(0, {});
    near(single.state().current_heat, before, "zero duration leaves state unchanged");
    bool rejected = false;
    try { single.step(std::numeric_limits<float>::infinity(), {}); }
    catch (const std::invalid_argument&) { rejected = true; }
    check(rejected, "nonfinite simulation duration rejected");
}
void ground_clearance() {
    mech2::Scene scene;
    mech2::SceneObject ground;
    ground.id = 1;
    ground.type = 5;
    mech2::Mesh mesh;
    mesh.vertices = {{-1000, 100, -1000}, {1000, 100, -1000},
                     {1000, 100, 1000}, {-1000, 100, 1000}};
    mech2::Face face;
    face.indices = {0, 1, 2, 3};
    mesh.faces.push_back(face);
    ground.meshes.push_back(mesh);
    scene.objects.push_back(ground);
    mech2::Simulation sim;
    mech2::MechPhysics physics;
    physics.ground_clearance = 750;
    sim.init_mech({}, physics);
    sim.bind_world_scene(&scene);
    sim.step(0.1f, {});
    near(sim.state().pos_y, 850, "standing model origin includes MGDF clearance");
    near(sim.state().ground_normal.y, 1, "terrain normal retained");
}
void delayed_shutdown() {
    auto sim = make_sim();
    sim.mutable_state().current_heat = 90;
    sim.step(0.01f, {});
    check(!sim.state().shutdown, "thermal warning must not stop the reactor immediately");
    sim.step(6.125f, {});
    check(sim.state().current_heat < 65 && sim.state().shutdown,
          "pending shutdown persists even after cooling below 65");
    sim.step(4, {});
    check(sim.state().shutdown, "restart delay is strictly greater than 724 ticks");
    sim.step(0.01f, {});
    check(!sim.state().shutdown, "cooled reactor restarts after its delay");
    check(sim.state().power_phase==mech2::NativePowerPhase::Starting,
          "automatic restart still requires native startup sequence");
    sim.step(8.0f,{});
    check(sim.state().power_phase==mech2::NativePowerPhase::Active,"startup eventually reaches active");
    near(sim.build_hud_state().max_heat, 100, "HUD heat scale is independent of the warning threshold");
}
void manual_power_and_centering() {
    auto sim=make_sim();
    mech2::AnalogControlState input; input.throttle=1;
    sim.dispatch_command(mech2::CommandId::ShutdownMech);
    sim.step(0.01f,input);
    check(sim.state().shutdown,"manual toggle enters state3");
    sim.dispatch_command(mech2::CommandId::ShutdownMech); // Both native names toggle.
    sim.step(0.01f,input);
    check(!sim.state().shutdown && sim.state().power_phase==mech2::NativePowerPhase::Starting,
          "second shutdown-named command requests startup");
    const auto deadline=sim.power_state().transition_tick;
    check(deadline>=1086 && deadline<1450,"startup deadline uses native RNG jitter range");
    sim.step(6,input);
    check(sim.state().power_phase==mech2::NativePowerPhase::Starting,"six seconds alone does not bypass jitter");
    near(sim.state().pos_z,0,"startup suppresses control targets");
    sim.step(2,input);
    check(sim.state().power_phase==mech2::NativePowerPhase::Active,"manual startup completes");
    for(int i=0;i<10;++i) sim.step(0.1f,input);
    check(sim.state().pos_z>0,"movement resumes after startup");

    auto turn=make_sim(); input={}; input.rudder=1;
    for(int i=0;i<10;++i) turn.step(0.1f,input);
    check(turn.state().current_speed>0,"native neutral-throttle turn creep is integrated");

    auto center=make_sim(); input={}; input.torso_yaw=1;
    for(int i=0;i<10;++i) center.step(0.1f,input);
    check(center.state().torso_twist_deg>20,"centering starts from a twisted torso");
    input={}; center.dispatch_command(mech2::CommandId::FeetToTorso);
    for(int i=0;i<100;++i) center.step(0.05f,input);
    check(std::abs(center.state().torso_twist_deg)<1,"feet-to-torso centering completes");
    check(center.state().heading_deg>10,"centering turns legs toward the torso");
}
mech2::Scene plane(int near_y, int far_y) {
    mech2::Scene scene;
    mech2::SceneObject ground;
    ground.id = 1;
    ground.type = 5;
    mech2::Mesh mesh;
    mesh.vertices = {{-1000, near_y, -1000}, {1000, near_y, -1000},
                     {1000, far_y, 1000}, {-1000, far_y, 1000}};
    mech2::Face face;
    face.indices = {0, 1, 2, 3};
    mesh.faces.push_back(face);
    ground.meshes.push_back(mesh);
    scene.objects.push_back(ground);
    return scene;
}
mech2::Simulation falling_sim(mech2::Scene& scene) {
    mech2::Simulation sim;
    mech2::MechLoadout loadout;
    loadout.armor.fill(100);
    loadout.internal_structure.fill(50);
    mech2::MechPhysics physics;
    physics.ground_clearance = 100;
    sim.init_mech(loadout, physics);
    sim.bind_world_scene(&scene);
    return sim;
}
// The player's FUN_100196a0 contact: a walkable terrain collision near the ground is step
// support, so a mover held just above rest by the collision is grounded and can walk
// (mech2 play's AMY spawn hovered at ground + clearance + 0.4 with zero ground speed).
void step_support() {
    auto terrain = plane(1000, 1000);
    mech2::Simulation sim;
    mech2::MechLoadout loadout;
    loadout.armor.fill(100);
    loadout.internal_structure.fill(50);
    loadout.walk_mp = 5;
    mech2::MechPhysics physics;
    physics.ground_clearance = 100;
    sim.init_mech(loadout, physics);
    sim.bind_world_scene(&terrain);
    sim.mutable_state().pos_y = 1100.4f;
    sim.mutable_state().grounded = false;
    sim.step(0.1f, {});
    check(sim.state().grounded, "terrain collision near rest grounds the mover");
    near(sim.state().pos_y, 1100, "step support snaps to ground plus clearance");
    mech2::AnalogControlState walk;
    walk.throttle = 1.0f;
    for (int i = 0; i < 20; ++i) sim.step(0.05f, walk);
    const auto& v = sim.state().ground_velocity;
    check(sim.state().grounded && std::hypot(v.x, v.z) > 1.0f, "grounded mover walks under throttle");
}
void falls_and_slopes() {
    auto terrain = plane(1000, 1000);
    auto sim = falling_sim(terrain);
    sim.mutable_state().pos_y = 1500;
    sim.mutable_state().grounded = false;
    sim.step(0.5f, {}); // 90 native ticks, not an immediate terrain clamp.
    near(sim.state().pos_y, 1380.12f, "native gravity and quadratic falling displacement");
    near(sim.state().vertical_velocity, -482.184f, "fall velocity converts back to world/second");
    check(!sim.state().grounded && sim.state().airborne, "height flags while falling");
    sim.step(0.5f, {});
    near(sim.state().pos_y, 1100, "landing snaps origin to terrain plus clearance");
    check(sim.state().grounded && !sim.state().airborne, "landing clears airborne state");
    near(sim.state().vertical_velocity, 0, "landing stops downward velocity");
    near(sim.player_health().total_armor_remaining(), 1100, "safe fall causes no armor damage");

    auto low_g = falling_sim(terrain);
    mech2::PlanetEnvironment planet;
    planet.gravity = 0.5f;
    low_g.init_environment(planet, {});
    low_g.mutable_state().pos_y = 1500;
    low_g.mutable_state().grounded = false;
    low_g.step(0.5f, {});
    near(low_g.state().pos_y, 1440.06f, "planetary gravity scales the fall");

    // The damage formula on the obstacle-free y=0 plane: an up-facing terrain polygon
    // intercepts the fall in the native mover collision first (FUN_1000bd50).
    mech2::Scene open_plane;
    auto hard = falling_sim(open_plane);
    hard.mutable_state().pos_y = 100.5f;
    hard.mutable_state().grounded = false;
    hard.mutable_state().vertical_velocity = -20 * 181;
    hard.step(1.0f / 181.0f, {});
    near(hard.player_health().armor(mech2::ArmorZone::LeftLeg), 94.0018f, "fall damage to left leg");
    near(hard.player_health().armor(mech2::ArmorZone::RightLeg), 94.0018f, "fall damage to right leg");
    near(hard.player_health().armor(mech2::ArmorZone::LeftArm), 100, "native leg ID must not hit arm ID");
    hard.step(0.1f, {});
    near(hard.player_health().armor(mech2::ArmorZone::LeftLeg), 94.0018f, "landing damage applies once");

    auto immune = falling_sim(open_plane);
    immune.set_falling_damage_enabled(false);
    immune.mutable_state().pos_y = 100.5f;
    immune.mutable_state().grounded = false;
    immune.mutable_state().vertical_velocity = -20 * 181;
    immune.step(1.0f / 181.0f, {});
    near(immune.player_health().total_armor_remaining(), 1100, "fall-damage option gates damage");

    auto uphill = plane(-500, 500);
    auto slope = falling_sim(uphill);
    slope.step(0.1f, {});
    check(std::abs(slope.state().current_speed + 0.0006580787f) < 0.0000001f,
          "unit terrain normal applies native slope correction to next scalar state");
    near(slope.state().pos_z, 0, "slope response does not immediately translate the mech");
}
}
int main() {
    try {
        movement();
        cooling();
        ground_clearance();
        delayed_shutdown();
        manual_power_and_centering();
        falls_and_slopes();
        step_support();
        std::cout << "physics integration tests passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
