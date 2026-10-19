#include "mech2/chassis.hpp"
#include "mech2/sim.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
void near(float actual, float expected, const char* message) {
    check(std::isfinite(actual) && std::abs(actual - expected) < 0.002f, message);
}
mech2::Simulation make_sim(int jets = 5) {
    mech2::MechLoadout loadout;
    loadout.tonnage = 50;
    loadout.walk_mp = 6;
    loadout.jump_jets = jets;
    loadout.armor.fill(100);
    loadout.internal_structure.fill(50);
    mech2::MechPhysics physics;
    physics.ground_clearance = 100;
    mech2::Simulation sim;
    sim.init_mech(loadout, physics);
    sim.set_falling_damage_enabled(false);
    return sim;
}
void synthetic() {
    mech2::AnalogControlState input;
    input.jumpjets = true;
    auto sim = make_sim();
    sim.step(0.125f, input); // 22 whole ticks; MP=6, jets=5, gravity=.0296.
    near(sim.state().pos_y, 116.714133f, "jet lift uses jump MP / movement MP, not tonnage");
    near(sim.state().vertical_velocity, 275.023467f, "native jet acceleration converted to world/second");
    check(sim.state().jump.fuel_ticks == 1788 && sim.state().jump_jets_firing,
          "physics thrust precedes this update's fuel burn");
    near(sim.state().current_heat, 0.64453125f, "jump controller adds native per-tick heat");
    near(sim.build_hud_state().jump_jet_fuel_pct, 1788.0f / 1810 * 100, "HUD shows remaining fuel");
    check(!sim.state().grounded, "vertical jets leave ground support");
    for (int i = 0; i < 7; ++i) sim.step(0.125f, input);
    check(sim.state().jump.fuel_ticks == 1629 && sim.state().pos_y > 200 &&
          !sim.state().grounded && !sim.state().airborne,
          "sustained jets clear the native airborne flag without restoring support");
    input.jumpjets = false;
    const float before = sim.state().pos_y;
    sim.step(0.125f, input);
    check(sim.state().pos_y > before, "release preserves rising momentum");
    check(sim.state().airborne, "release exposes the terrain-derived airborne flag");
    for (int i = 0; i < 7; ++i) sim.step(0.125f, input);
    check(sim.state().jump.fuel_ticks == 1669, "recharge truncates each frame rather than wall-time total");
    for (int i = 0; i < 240 && !sim.state().grounded; ++i) sim.step(0.125f, input);
    near(sim.state().pos_y, 100, "released jets eventually return to the standing origin");
    check(sim.state().grounded, "flight returns to ground support");

    auto last = make_sim();
    last.mutable_state().jump.fuel_ticks = 1;
    input.jumpjets = true;
    last.step(1.0f / 181, input);
    check(last.state().jump.fuel_ticks == 0 && last.state().jump_jets_firing,
          "last pre-burn fuel tick produces physics thrust");
    check(last.state().pos_y > 100, "last fuel tick is not removed before physics");
    near(last.state().current_heat, 0, "post-burn empty controller adds no heat");
    last.step(1.0f / 181, input);
    check(last.state().jump.fuel_ticks == 0 && !last.state().jump_jets_firing,
          "held empty jets cannot thrust or refill");

    auto absent = make_sim(0);
    absent.step(0.125f, input);
    near(absent.state().pos_y, 100, "jet-less chassis cannot lift");
    near(absent.build_hud_state().jump_jet_fuel_pct, 0, "jet-less HUD fuel is empty");
    auto shutdown = make_sim();
    shutdown.mutable_state().shutdown = true;
    shutdown.step(0.125f, input);
    near(shutdown.state().pos_y, 100, "shutdown reactor cannot generate thrust");
    check(shutdown.state().jump.fuel_ticks == 1810, "shutdown does not burn fuel");

    auto steer = make_sim();
    input.rudder = 1;
    steer.step(0.125f, input);
    near(steer.state().pos_y, 100, "rudder diverts vertical power at rest");
    near(steer.state().heading_deg, 0, "jump yaw target takes effect next physics phase");
    steer.step(0.125f, input);
    check(steer.state().heading_deg > 0, "held jump uses the 180-degree yaw command");

    auto directional = make_sim();
    input = {};
    input.jet_forward = true; // Direction alone activates demand in the adapter.
    directional.step(0.125f, input);
    check(directional.state().pos_z > 10 && directional.state().jump.fuel_ticks == 1788,
          "directional jets produce horizontal motion without throttle");
    near(directional.state().pos_y, 100, "directional jets divert vertical thrust");
    auto momentum = make_sim();
    momentum.mutable_state().grounded = false;
    momentum.mutable_state().pos_y = 500;
    momentum.mutable_state().ground_velocity.x = 181;
    momentum.step(0.125f, {});
    near(momentum.state().ground_velocity.x, 181, "undirected free fall retains horizontal momentum");
    near(momentum.state().pos_x, 22, "airborne position uses retained momentum");

    const auto map = mech2::InputMap::parse_input_map(
        "jumpjet_fire_forward {\n + keyboard I\n}\n"
        "jumpjet_fire_left {\n + keyboard U\n}\n");
    mech2::InputDispatcher dispatcher(map);
    dispatcher.set_key_down("I", true);
    dispatcher.update(0.1f);
    check(dispatcher.state().jumpjets && dispatcher.state().jet_forward && !dispatcher.state().jet_left,
          "input dispatcher preserves directional jet actions");
    dispatcher.set_key_down("I", false);
    dispatcher.set_key_down("U", true);
    dispatcher.update(0.1f);
    check(dispatcher.state().jet_left && !dispatcher.state().jet_forward, "directional input release");
}
void corpus(const std::filesystem::path& path) {
    const auto project = mech2::Project::load(path);
    int checked = 0;
    for (const auto& entry : project.entries()) {
        if (entry.category != "MEK" ||
            (entry.filename != "NVA00STD.MEK" && entry.filename != "TBR00STD.MEK")) continue;
        const auto loadout = mech2::decode_mek(project.data(entry));
        const auto chassis = mech2::load_mech_chassis(project, entry);
        mech2::Simulation sim;
        sim.init_mech(loadout, chassis.physics);
        mech2::AnalogControlState input;
        input.jumpjets = true;
        sim.step(0.125f, input);
        const float clearance = static_cast<float>(chassis.physics.ground_clearance);
        if (entry.filename == "NVA00STD.MEK") {
            near(sim.state().jump.vertical_acceleration, 0.098666667f, "Nova corpus thrust from movement rating");
            near(sim.state().pos_y, clearance + 16.714133f, "Nova corpus vertical jet lift");
            check(sim.state().jump.fuel_ticks == 1788, "Nova corpus fuel burn");
        } else {
            near(sim.state().pos_y, clearance, "Timber Wolf corpus has no installed jets");
            check(sim.state().jump.fuel_ticks == -2, "Timber Wolf absent-jet sentinel");
        }
        ++checked;
    }
    check(checked == 2, "both corpus chassis checked");
}
}
int main(int argc, char** argv) {
    try {
        synthetic();
        if (argc == 2) corpus(argv[1]);
        std::cout << "jump simulation tests passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n'; return 1;
    }
}
