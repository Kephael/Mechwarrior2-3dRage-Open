#include "mech2/assets.hpp"
#include "mech2/bwd.hpp"
#include "mech2/chassis.hpp"
#include "mech2/collision.hpp"
#include "mech2/native_ai.hpp"
#include "mech2/native_camera.hpp"
#include "mech2/native_metric.hpp"
#include "mech2/sim.hpp"
#include "mech2/weapons.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <utility>
#include <vector>

using namespace mech2;

namespace {

void check(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}

AitStateRule rule(std::uint16_t condition, std::uint16_t set, std::int16_t param, std::uint8_t action,
    std::int16_t next, std::uint16_t target) {
    AitStateRule r;
    r.condition_type = condition;
    r.target_set = set;
    r.param = param;
    r.action = action;
    r.next_state = next;
    r.next_target = target;
    return r;
}

// A DEFLT-shaped table: attack (2) -> close (3) within 350 m; destroyed target pops to follow (5).
std::vector<AitTable> tables() {
    AitTable table;
    table.id = 1;
    table.name = "DEFLT";
    const auto block = [](std::uint16_t state, std::vector<AitStateRule> rules) {
        AitStateBlock b;
        b.state_id = state;
        b.rule_count = static_cast<std::uint16_t>(rules.size());
        b.rules = std::move(rules);
        return b;
    };
    table.states.push_back(block(0, {rule(7, 0x4201, -2, 4, 0, 0)}));
    table.states.push_back(block(2, {rule(3, 0x40, 350, 0, 3, 0x25), rule(6, 0x40, 0, 3, 5, 0x2201)}));
    table.states.push_back(block(3, {rule(6, 0x40, 0, 3, 5, 0x2201), rule(2, 0x40, 350, 0, 2, 0x25)}));
    table.states.push_back(block(5, {rule(7, 0x4201, -2, 4, 5, 0x2201)}));
    std::vector<AitTable> all{table};
    for (std::uint16_t id = 2; id <= 9; ++id) {
        AitTable other;
        other.id = id;
        other.states.push_back(block(5, {}));
        other.states.push_back(block(2, {}));
        all.push_back(other);
    }
    return all;
}

NativeAiWorld world_with(const std::vector<AitTable>& ait) {
    NativeAiWorld world;
    world.ait_tables = ait;
    world.teams.resize(2);
    world.teams[0].alliance = 0;
    world.teams[1].alliance = 1;
    world.movers.resize(3);
    for (std::int32_t i = 0; i < 3; ++i) {
        auto& m = world.movers[static_cast<std::size_t>(i)];
        m.id = i;
        m.team = i == 0 ? 0 : 1;
        m.ai = i != 0;
        world.teams[static_cast<std::size_t>(m.team)].members.push_back(i);
    }
    world.teams[0].leader = 0;
    world.teams[1].leader = 1;
    world.player = 0;
    return world;
}

void rules_and_transitions() {
    const auto ait = tables();
    auto world = world_with(ait);
    NativeRandomSequence random(3);
    world.random = &random;
    int fires = 0;
    world.fire_attempt = [&](NativeAiMover&, float) { ++fires; };
    std::array<std::uint16_t, 8> words{};
    for (auto& m : world.movers) native_ai_initialize(world, m, words);
    auto& npc = world.movers[2];
    check(npc.state == kAiInactiveState && npc.ait[0] == 1, "AI movers start inactive with DEFLT in slot 0");
    world.movers[0].position = {0, 0, 0};
    npc.position = {0, 0, 80000};
    npc.heading_deg = 180.0f;

    native_ai_transition(world, npc, 2, 0x200, false);
    check(npc.state == 2 && npc.target == 0x200 && npc.state_target == 0x200, "transition to attack the player");
    native_ai_think(world, npc);
    check(fires == 1 && npc.controls.throttle > 0.0f, "attack handler steers and attempts to fire");
    check(npc.rules.size() == 2, "rules rebuilt for state 2");

    npc.position = {0, 0, 30000}; // Inside 350 m: condition 3 transitions to state 3 targeting '%'.
    native_ai_think(world, npc);
    check(npc.state == 3 && npc.target == 0x200, "condition 3 within 350 m moves to state 3");

    world.movers[0].destroyed = true; // Condition 6: target destroyed pops to state 5 (empty stack -> rule).
    native_ai_think(world, npc);
    check(npc.state == 5, "destroyed target leaves state 3 for 5");
    std::cout << "[PASS] FUN_10012280 conditions 3/6, actions 0/3 and FUN_10014290 transitions\n";
}

// Mover +0x10 (GPS +0x0e): FUN_100121b0 returns at once for 1, and FUN_10012560 /
// FUN_10012a00 / FUN_100149b0 give tables, the inactive state and orders to 2 only.
void controllers() {
    const auto ait = tables();
    auto world = world_with(ait);
    NativeRandomSequence random(3);
    world.random = &random;
    int fires = 0;
    world.fire_attempt = [&](NativeAiMover&, float) { ++fires; };
    std::array<std::uint16_t, 8> words{};
    auto& idle = world.movers[2];
    idle.controller = 1;
    idle.ai = false;
    for (auto& m : world.movers) native_ai_initialize(world, m, words);
    check(idle.state == 0 && idle.ait[0] == 0, "a controller-1 mover takes no table and is not inactive (12)");
    check(world.movers[1].state == kAiInactiveState && world.movers[1].ait[0] != 0, "an AI mover does");
    idle.position = {0, 0, 30000};
    native_ai_activate_team(world, 1);
    check(idle.state == 0 && idle.flags152 == 0, "FUN_100149b0 orders AI members only");
    // An AI mover whose controller turns 1 no longer thinks.
    auto& npc = world.movers[1];
    world.movers[0].position = {0, 0, 0};
    npc.position = {0, 0, 80000};
    npc.heading_deg = 180.0f;
    native_ai_transition(world, npc, 2, 0x200, false);
    check(npc.state == 2, "the AI mover attacks");
    npc.controller = 1;
    native_ai_think(world, npc);
    check(fires == 0 && npc.controls.throttle == 0.0f, "FUN_100121b0 returns at once for controller 1");
    npc.controller = 2;
    native_ai_think(world, npc);
    check(fires == 1 && npc.controls.throttle > 0.0f, "and runs the rules for controller 2");
    std::cout << "[PASS] FUN_100121b0 / FUN_10012560 / FUN_100149b0 controller gates\n";
}

void radio_completion() {
    const auto ait=tables();
    auto world=world_with(ait);
    NativeRandomSequence random(3);
    world.random=&random;
    NativeMessageQueue messages;
    world.radio=[&](int report,int speaker) {(void)messages.push_radio(report,speaker,world.now);};
    std::array<std::uint16_t,8> words{};
    for (auto& mover:world.movers) native_ai_initialize(world,mover,words);
    auto& npc=world.movers[2];
    npc.formation_slot=1;
    native_ai_transition(world,npc,2,0x200,false);
    npc.flags152|=0x10;
    world.movers[0].destroyed=true;
    native_ai_think(world,npc);
    check(messages.current() && messages.current()->text=="Point 2 reports task complete. Rejoining formation.",
          "FUN_10013b10 task completion reports through FUN_10030600");
}

void lance_and_navs() {
    const auto ait = tables();
    auto world = world_with(ait);
    NativeRandomSequence random(5);
    world.random = &random;
    std::array<std::uint16_t, 8> words{};
    for (auto& m : world.movers) native_ai_initialize(world, m, words);
    world.teams[1].formation_x = {0, 600, -600, 0, 0, 0, 0, 0};
    world.teams[1].formation_z = {0, -600, -600, 0, 0, 0, 0, 0};
    world.movers[1].position = {1000, 0, 2000};
    world.movers[1].heading_deg = 90.0f;
    world.movers[2].formation_slot = 1;

    math::Vec3 point{};
    float angle = 0.0f;
    check(native_ai_formation_point(world, 2, point, angle), "formation point resolves");
    check(std::fabs(point.x - (1000.0f - 600.0f)) < 1.0f && std::fabs(point.z - (2000.0f - 600.0f)) < 1.0f,
        "slot offset rotates with the leader heading");

    native_ai_activate_team(world, 1); // No orders: state 5 for followers, leader to 0.
    check(world.movers[1].state == 0 && world.movers[2].state == 5, "default activation: leader idle, wing follows");
    check(world.movers[2].state_target & 0x100, "follower claims a formation navpoint");
    const auto nav = static_cast<std::size_t>(world.movers[2].state_target & 0xff);
    check(world.navs[nav].owner == (2 | 0x200) && (world.navs[nav].flags & 1), "navpoint claimed by the follower");

    // Releasing an earlier navpoint renumbers later references (FUN_1001ce70).
    NativeAiNav other;
    other.flags = 1;
    other.owner = 1 | 0x200;
    world.navs.insert(world.navs.begin(), other);
    world.movers[2].state_target = static_cast<std::uint16_t>((nav + 1) | 0x100);
    native_ai_release_nav(world, 1, 0x100);
    check(world.movers[2].state_target == static_cast<std::uint16_t>(nav | 0x100), "later navpoint references shift down");
    std::cout << "[PASS] FUN_100149b0 activation, FUN_10019280 formation and FUN_1001ce70 release\n";
}

void maneuvers() {
    const auto ait = tables();
    auto world = world_with(ait);
    NativeRandomSequence random(11);
    world.random = &random;
    int fires = 0;
    world.fire_attempt = [&](NativeAiMover&, float) { ++fires; };
    std::array<std::uint16_t, 8> words{};
    words[4] = 1;
    for (auto& m : world.movers) native_ai_initialize(world, m, words);
    auto& npc = world.movers[2];
    check(npc.skill2 == 1 && npc.behaviour == 0x7f, "FUN_1001f100: skill 1 mech enables every behaviour bit");
    words[4] = 4;
    native_ai_initialize(world, world.movers[1], words);
    check(world.movers[1].behaviour == 0x58, "FUN_1001f100: skill 4 keeps bits 3, 4 and 6");

    world.movers[0].position = {0, 0, 0};
    npc.position = {0, 0, 30000};
    npc.heading_deg = 180.0f;
    npc.torso_limit = 90.0f;
    native_ai_transition(world, npc, 3, 0x200, false);
    world.now = 100;
    native_ai_think(world, npc); // FUN_1001ed10: select and start.
    check(npc.maneuver >= 0 && npc.maneuver <= 12 && npc.maneuver != 4 && npc.maneuver != 5,
        "jetless grounded mech selects a ground maneuver");
    check(npc.timer_178 > world.now, "the maneuver has a time limit");
    const auto first = npc.maneuver;
    for (int frame = 0; frame < 20; ++frame) {
        world.now += 6;
        world.elapsed = 6;
        native_ai_think(world, npc);
    }
    check(fires > 0 || first == 6, "maneuver modes fire through FUN_10023460");
    world.now = npc.timer_178 + 1;
    const bool running = npc.maneuver != -1;
    native_ai_think(world, npc);
    check(!running || (npc.maneuver == -1 && npc.last_maneuver != -1), "time limit ends the maneuver (FUN_1001f7d0)");

    npc.blocked = true; // FUN_100210d0: a blocked mech backs off with mode 10.
    native_ai_think(world, npc);
    check(npc.maneuver == 10 && npc.controls.hold, "blocked mech selects maneuver 10 and holds");
    npc.blocked = false;

    // FUN_10020490: impassable probe hits steer around the obstacle.
    world.ray = [](const math::Vec3&, const math::Vec3&, std::int32_t) {
        return NativeAiRayHit{true, static_cast<std::uint16_t>(1 | 0x200), false};
    };
    npc.maneuver = -1;
    npc.last_maneuver = 6;
    npc.maneuver_request = 6;
    npc.controls.hold = false;
    native_ai_think(world, npc);
    check(npc.maneuver == 6, "a request forces the next maneuver");
    npc.controls.throttle = 0.01f;
    world.now += 200;
    native_ai_think(world, npc);
    check(npc.obstacle_side != 0 && std::fabs(npc.controls.rudder) == 819.2f &&
        npc.controls.throttle == 0.00390625f, "blocked probes bias the rudder and creep at 1/256");
    check(npc.obstacle_tick == world.now + 0x5a, "an obstacle rechecks after 90 ticks");
    // FUN_10020940 sides by the hit node's sphere centre: an obstacle left of the heading turns
    // the mech right (+1), one on the right turns it left, whatever kind of node it is.
    for (const float offset : {-3000.0f, 3000.0f}) {
        auto probe_npc = npc;
        probe_npc.obstacle_side = 0;
        probe_npc.obstacle_tick = 0;
        probe_npc.controls.hold = false;
        probe_npc.controls.throttle = 0.01f;
        const auto ahead = math::make_transform({0.0f, probe_npc.heading_deg, 0.0f}, probe_npc.position).apply({offset, 0.0f, 2000.0f});
        world.ray = [ahead](const math::Vec3&, const math::Vec3&, std::int32_t) {
            return NativeAiRayHit{true, kAiNoTarget, false, ahead};
        };
        check(native_ai_autopilot_steer(world, probe_npc), "a building ahead takes the controls");
        check(probe_npc.obstacle_side == (offset < 0 ? 1 : -1),
              "the side comes from the hit node's centre, not the mover's own position");
    }
    world.ray = [](const math::Vec3&, const math::Vec3&, std::int32_t) {
        return NativeAiRayHit{true, static_cast<std::uint16_t>(1 | 0x200), false};
    };

    // The player's autopilot walk (FUN_10016010) rechecks every 10 ticks.
    auto& player = world.movers[0];
    player.controls.throttle = 0.01f;
    world.now += 200;
    check(native_ai_autopilot_steer(world, player), "the autopilot walk takes the controls when every probe hits");
    check(player.obstacle_tick == world.now + 10 && player.controls.throttle == 0.00390625f,
        "the player's walk rechecks after 10 ticks and creeps at 1/256");
    // Only the edge probe hits (the obstacle is beside the walk): the player takes +0x180, the
    // throttle FUN_10016010 saved on its last clear frame, 0 when the walk began with the
    // autopilot. An NPC walks at 1/64.
    for (const float saved : {0.0f, 0.015625f}) {
        auto walker = player;
        walker.obstacle_side = 1;
        walker.obstacle_tick = 0;
        walker.collision_radius = 500.0f;
        walker.bearing = walker.heading_deg + 30.0f; // Not yet back on course: the side stays.
        walker.autopilot_throttle = saved;
        walker.controls.throttle = 0.015625f;
        world.ray = [&walker](const math::Vec3& from, const math::Vec3&, std::int32_t) {
            const bool edge = std::fabs(from.x - walker.position.x) > 1.0f || std::fabs(from.z - walker.position.z) > 1.0f;
            return NativeAiRayHit{edge, kAiNoTarget, false};
        };
        check(native_ai_autopilot_steer(world, walker), "the edge probe alone takes the controls");
        check(walker.controls.throttle == saved, "the player's edge walk takes the saved throttle +0x180");
        auto npc_walker = walker;
        npc_walker.id = 1;
        npc_walker.obstacle_tick = 0;
        check(native_ai_autopilot_steer(world, npc_walker) && npc_walker.controls.throttle == 0.015625f,
            "an NPC's edge walk goes at 1/64");
    }
    std::cout << "[PASS] FUN_1001ed10 maneuver selection, limits, mode 10 and FUN_10020490 avoidance\n";
}

void jets_and_power() {
    auto ait = tables();
    AitStateBlock shutdown;
    shutdown.state_id = 11;
    ait[0].states.push_back(shutdown);
    auto world = world_with(ait);
    NativeRandomSequence random(5);
    world.random = &random;
    world.fire_attempt = [](NativeAiMover&, float) {};
    std::vector<std::pair<std::int32_t, bool>> power;
    world.power = [&](std::int32_t id, bool off) { power.emplace_back(id, off); };
    std::array<std::uint16_t, 8> words{};
    for (auto& m : world.movers) native_ai_initialize(world, m, words);
    auto& npc = world.movers[2];
    world.movers[0].position = {0, 0, 0};
    npc.position = {0, 5000, 80000};
    npc.heading_deg = 180.0f;
    npc.jump_fuel = 100;
    npc.jet_thrust = 1.0f;
    npc.vertical_velocity = -20.0f; // Below FUN_100203c0's -13.73 units per tick.
    native_ai_transition(world, npc, 2, 0x200, false);
    native_ai_think(world, npc);
    check(npc.state == 2 && npc.controls.jump, "FUN_10013580 runs FUN_100203c0: a fast fall fires the jets");
    npc.vertical_velocity = -1.0f;
    native_ai_think(world, npc);
    check(!npc.controls.jump, "a slow descent releases them");

    // FUN_1001f300: after a jump-in (4) the table offers DFA (5); ground contact cancels it (0x1001f47a).
    npc.vertical_velocity = 0.0f;
    npc.torso_limit = 90.0f;
    npc.position = {0, 0, 30000};
    native_ai_transition(world, npc, 3, 0x200, false);
    world.now = 100;
    bool dfa_on_ground = false, dfa_airborne = false;
    for (int attempt = 0; attempt < 24; ++attempt) {
        npc.grounded = attempt < 12;
        npc.maneuver = -1;
        npc.last_maneuver = 4;
        npc.value_184 = 0;
        npc.maneuver_request = 0;
        native_ai_think(world, npc);
        check(npc.state == 3, "the attack state holds through the selection");
        if (npc.maneuver == 5) (npc.grounded ? dfa_on_ground : dfa_airborne) = true;
    }
    check(!dfa_on_ground && dfa_airborne, "DFA follows a jump-in only while airborne");

    // FUN_10013c20: state 11 shuts the reactor down; the next state entry restarts it.
    native_ai_transition(world, npc, 11, 0, false);
    check(npc.state == 11 && npc.flag10 && !power.empty() && power.back() == std::pair<std::int32_t, bool>{2, true},
        "state 11 requests mover +0xa0 |= 3");
    native_ai_transition(world, npc, 5, 2, false);
    check(npc.state == 5 && !npc.flag10 && power.back() == std::pair<std::int32_t, bool>{2, false},
        "leaving the shutdown state requests +0xa0 = 0");
    std::cout << "[PASS] FUN_100203c0 in FUN_10013580, DFA ground test and FUN_10013c20 power requests\n";
}

void evasion() {
    const auto ait = tables();
    auto world = world_with(ait);
    NativeRandomSequence random(7);
    world.random = &random;
    std::array<std::uint16_t, 8> words{};
    for (auto& m : world.movers) native_ai_initialize(world, m, words);
    check(world.movers[0].behaviour == 0x7f, "FUN_1001f100 also runs for the player (skill 2 clamps to 1)");
    auto& shooter = world.movers[2];
    auto& victim = world.movers[1];
    shooter.current = 0x201;
    victim.jump_fuel = 100;
    victim.jet_thrust = 0.05f;
    int dodges = 0, jumps = 0;
    for (int shot = 0; shot < 60; ++shot) {
        victim.maneuver_request = 0;
        native_ai_evade(world, shooter, 0, false);
        check(victim.maneuver_request == 0, "unguided weapons other than 0x15 never cause evasion");
        native_ai_evade(world, shooter, 3, true);
        dodges += victim.maneuver_request == 11;
        jumps += victim.maneuver_request == 4;
    }
    check(dodges > 0 && jumps > 0, "guided shots request a side hop (11) or a jump (4)");
    world.ray = [](const math::Vec3&, const math::Vec3&, std::int32_t) { return NativeAiRayHit{true, kAiNoTarget, true}; };
    for (int shot = 0; shot < 30; ++shot) {
        victim.maneuver_request = 0;
        native_ai_evade(world, shooter, 0x15, false);
        check(victim.maneuver_request != 11, "blocked side probes never request mode 11");
    }
    victim.heat = 65.0f;
    victim.maneuver_request = 0;
    for (int shot = 0; shot < 30; ++shot) native_ai_evade(world, shooter, 3, true);
    check(victim.maneuver_request == 0, "FUN_10020d00(0x41): an overheated target does not dodge");
    std::cout << "[PASS] FUN_10020d90 evasion requests and FUN_1001f100 for every mover\n";
}

void mek_rating() {
    // FUN_1003f830 on a synthetic image: tonnage 50, zone 0 holds IDs 5900 (band 5850, x3),
    // 5001 (band 5000, x1) and 5101 (band 5100, -60); one weapon record ID 2201 (value 166).
    std::vector<std::uint8_t> mek(344 + 8, 0);
    const auto put16 = [&](std::size_t o, std::uint16_t v) { mek[o] = v & 0xff; mek[o + 1] = v >> 8; };
    put16(0, 50);
    mek[16] = 1;
    mek[24] = 9; // Integer armor reads as a denormal float: no contribution.
    put16(24 + 0xc, 5900);
    put16(24 + 0xe, 5001);
    put16(24 + 0x10, 5101);
    put16(24 + 0x24, 3);
    put16(344, 2201);
    // Every zone re-adds the cumulative bands: 8 * (50*3 + 50*1 + 60 + 3) + 50 + 166.
    check(native_mek_rating(mek) == 8 * 263 + 50 + 166, "FUN_1003f830 bands, cumulative re-adds and weapon value");
    std::cout << "[PASS] FUN_1003f830 lancemate rating\n";
}

void designation() {
    const auto ait = tables();
    auto world = world_with(ait);
    auto& player = world.movers[0];
    player.current = 0x201;
    player.horizontal = 19000.0f;
    world.movers[1].collision_radius = 500.0f;
    check(native_ai_designate(world, player, false) == 0 && !world.movers[1].designated, "no request, no designation");
    check(native_ai_designate(world, player, true) == 1, "FUN_1001d840: within radius + 20000 designates");
    check(native_ai_designated(world, 0x201, 0) && !native_ai_designated(world, 0x201, 1), "FUN_1000a2e0 tests the team bit");
    check(native_ai_designate(world, player, true) == 3, "an already designated target reports code 3");
    player.current = 0x202;
    player.horizontal = 30000.0f;
    check(native_ai_designate(world, player, true) == 2, "beyond radius + 20000 reports code 2");
    NativeAiNav nav;
    nav.radius = 3000.0f;
    world.navs.push_back(nav);
    player.current = 0x100;
    player.horizontal = 2500.0f;
    check(native_ai_designate(world, player, false) == 0 && native_ai_designated(world, 0x100, 0),
        "the player designates a navpoint by entering its radius");
    std::cout << "[PASS] FUN_1001d840 designation and FUN_1000a2e0\n";
}

// FUN_10021d20 / FUN_10021cb0 (turrets) and FUN_100221f0 / FUN_10022130 (doors) in CYANSCN1.
void fixed_movers(const std::filesystem::path& prj) {
    const auto project = Project::load(prj);
    const Entry* world_entry = nullptr;
    const Entry* mek = nullptr;
    for (const auto& e : project.entries()) {
        if (e.filename == "CYANSCN1.BWD") world_entry = &e;
        if (e.filename == "TBR00STD.MEK") mek = &e;
    }
    check(world_entry && mek, "Cyan assets present");
    Simulation sim;
    const auto chassis = load_mech_chassis(project, *mek);
    sim.init_mech(decode_mek(project.data(*mek)), chassis.physics);
    sim.ai_manager().set_ait_tables(load_all_ait_tables(project));
    auto scene = load_world_scene(project, *world_entry, 0);
    sim.bind_world_scene(&scene, project);
    auto& units = sim.ai_manager().units();
    std::vector<std::size_t> turrets, doors;
    for (std::size_t i = 0; i < units.size(); ++i) {
        const auto kind = sim.native_ai().movers[static_cast<std::size_t>(sim.npc_mover_id(i))].kind;
        check(kind == units[i].mover_class || (kind == 1 && units[i].mover_class == 1), "mover kind is the GP class");
        if (units[i].mover_class == 3) turrets.push_back(i);
        if (units[i].mover_class == 7) doors.push_back(i);
    }
    check(turrets.size() == 4 && doors.size() == 2, "CYANSCN1 has four turrets and two doors");
    std::vector<math::Vec3> turret_at;
    std::vector<float> turret_heading;
    for (const auto t : turrets) { turret_at.push_back(units[t].position); turret_heading.push_back(units[t].heading_deg); }
    // Team 6's door: order 2 is type 0x100 to nav 7 ("cyangod1"), 2000 units north.
    const auto door = doors[0];
    const auto mover = static_cast<std::size_t>(sim.npc_mover_id(door));
    const auto team = sim.native_ai().movers[mover].team;
    const auto start = units[door].position;
    for (int i = 0; i < 181; ++i) sim.step(1.0f / 181.0f, {});
    check(units[door].position.z == start.z, "a door holds while its order is not a move");
    auto& orders = sim.mutable_native_orders().teams()[static_cast<std::size_t>(team)];
    check(orders.data.orders[2].type == 0x100 && orders.orders[2].targets.front() == 0x107, "door order 2 is the nav-7 move");
    check(orders.current == 7, "team 6 stands at its closed nav (order 7, type 0x800)");
    // The lever conditions that open the door: clearing them makes order 2 current (FUN_1000b1e0).
    orders.data.orders[2].conditions = {};
    orders.data.orders[2].all_conditions = true;
    sim.step(1.0f / 181.0f, {});
    check(units[door].position.z == start.z, "the controller sets the ramp target after the physics step");
    sim.step(1.0f / 181.0f, {});
    const float first = units[door].position.z - start.z;
    // FUN_1003a280 over 0.3 s (54.3 ticks): one tick covers 1/54.3 of the 2000 units.
    check(std::abs(first - 2000.0f / 54.3f) < 0.5f, "a door ramps toward its nav over 0.3 s");
    for (int i = 0; i < 2 * 181; ++i) sim.step(1.0f / 181.0f, {});
    check(std::abs(units[door].position.z - 156150.0f) < 5.0f && units[door].position.x == start.x,
        "the door arrives at the nav");
    for (std::size_t k = 0; k < turrets.size(); ++k) {
        const auto& u = units[turrets[k]];
        check(u.position.x == turret_at[k].x && u.position.z == turret_at[k].z && u.heading_deg == turret_heading[k],
            "a turret's hull neither moves nor turns");
    }
    {
        NpcMechUnit u;
        u.physics.torso_twist_limit_deg = 361;
        u.torso_twist_deg = 170.0f;
        NativeAiControls c;
        c.azimuth = -170.0f;
        c.elevation = 4.0f;
        Simulation::turret_controls(u, c);
        check(u.turret_twist_target == -170.0f && u.torso_twist_deg == -190.0f && u.turret_pitch_target == 4.0f,
            "an unlimited turret turns the short way through 180");
        u.physics.torso_twist_limit_deg = 50;
        u.turret_twist_target = 80.0f;
        Simulation::turret_controls(u, c);
        check(u.turret_twist_target == 50.0f, "a limited turret clamps its previous target and ignores the pan");
    }
    // Power states: the turret restarts from 3 through the timed start-up; the door goes to 2.
    auto& turret = units[turrets[0]];
    turret.damage.power_state = 3;
    sim.step(1.0f / 181.0f, {});
    check(turret.damage.power_state == 0, "turret power state 3 restarts at 0");
    sim.step(1.0f / 181.0f, {});
    check(turret.damage.power_state == 1 && turret.damage.transition_tick >= sim.simulation_ticks() + 1085,
        "turret start-up arms 0x43e + random(0x16a)");
    units[door].damage.power_state = 0;
    sim.step(1.0f / 181.0f, {});
    check(units[door].damage.power_state == 2, "a door goes straight to power state 2");
    std::cout << "[PASS] turret and door controllers in CYANSCN1\n";
}

// FUN_100408e0: SimMain's -OF= / -OE= replace the STAR records' formation names.
void formation_overrides(const std::filesystem::path& prj) {
    const auto project = Project::load(prj);
    const Entry* world_entry = nullptr;
    const Entry* mek = nullptr;
    for (const auto& e : project.entries()) {
        if (e.filename == "TNW3SCN1.BWD") world_entry = &e;
        if (e.filename == "TBR00STD.MEK") mek = &e;
    }
    check(world_entry && mek, "TNW3SCN1 assets present");
    const auto run = [&](std::string player, std::string others) {
        Simulation sim;
        const auto chassis = load_mech_chassis(project, *mek);
        sim.init_mech(decode_mek(project.data(*mek)), chassis.physics);
        auto scene = load_world_scene(project, *world_entry, 0);
        sim.set_formation_overrides(std::move(player), std::move(others));
        sim.bind_world_scene(&scene, project);
        const auto& world = sim.native_ai();
        const auto team = static_cast<std::size_t>(world.movers[static_cast<std::size_t>(world.player)].team);
        std::vector<std::string> names;
        for (const auto& t : world.teams)
            names.push_back(t.formation >= 0 ? scene.formations[static_cast<std::size_t>(t.formation)].name : "");
        return std::pair{team, names};
    };
    const auto [team, plain] = run("", "");
    check(!plain.empty() && plain[team] == "star", "TNW3SCN1's STAR record names the FTBL star formation");
    const auto [same, changed] = run("WEDGE", "vform");
    check(team == same && team < changed.size() && changed.size() == plain.size(), "teams keep their records");
    for (std::size_t i = 0; i < changed.size(); ++i) {
        std::string upper = changed[i];
        for (auto& c : upper) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        check(upper == (i == team ? "WEDGE" : "VFORM"), "the player's team takes -OF=, the others -OE= (case-insensitive)");
    }
    std::cout << "[PASS] FUN_100408e0 formation overrides\n";
}

// FUN_100254e0 / FUN_10025350 / FUN_10025460: the BLK chunk hierarchy in CYANSCN1.
void chunk_hierarchy(const std::filesystem::path& prj) {
    const auto project = Project::load(prj);
    const Entry* world_entry = nullptr;
    const Entry* mek = nullptr;
    for (const auto& e : project.entries()) {
        if (e.filename == "CYANSCN1.BWD") world_entry = &e;
        if (e.filename == "TBR00STD.MEK") mek = &e;
    }
    check(world_entry && mek, "Cyan assets present");
    const auto chassis = load_mech_chassis(project, *mek);
    const auto run = [&](bool chunks, auto&& body) {
        Simulation sim;
        sim.init_mech(decode_mek(project.data(*mek)), chassis.physics);
        auto scene = load_world_scene(project, *world_entry, 0);
        sim.bind_world_scene(&scene, project);
        sim.native_overlays().engine[static_cast<std::size_t>(NativeMenuSetting::ExplosionChunks)] = chunks ? 1 : 0;
        sim.step(1.0f / 181.0f, {});
        body(sim, scene);
    };
    const auto object = [](const Scene& scene, std::int32_t id) -> const SceneObject* {
        for (const auto& o : scene.objects) if (o.id == id) return &o;
        return nullptr;
    };
    // A building whose rubble carries flag-0x8000 pieces, and a GT placed under another GT.
    std::int32_t building = -1, piece = -1, parent = -1, child = -1;
    {
        auto scene = load_world_scene(project, *world_entry, 0);
        for (const auto& g : scene.ground_targets) {
            for (const auto& p : scene.ground_targets) {
                const auto* o = object(scene, p.intact_object_id);
                if (!o) continue;
                if (building < 0 && g.destroyed_object_id >= 0 && o->parent_id == g.destroyed_object_id && (p.flags & 0x8000)) {
                    building = g.intact_object_id;
                    piece = p.intact_object_id;
                }
                if (child < 0 && o->parent_id == g.intact_object_id && p.intact_object_id != g.intact_object_id) {
                    parent = g.intact_object_id;
                    child = p.intact_object_id;
                }
            }
        }
    }
    check(building >= 0 && parent >= 0, "CYANSCN1 has rubble pieces and GTs under GTs");
    run(true, [&](Simulation& sim, Scene& scene) {
        // FUN_1003d450: GT +0x10 is the census's __ftol of the chunk's sphere radius (node +0x6c
        // -> +0x40); a piece under the hidden rubble has no geometry and keeps 0.
        const auto gt_index = [&](std::int32_t id) {
            for (std::size_t i = 0; i < scene.ground_targets.size(); ++i)
                if (scene.ground_targets[i].intact_object_id == id) return i;
            return scene.ground_targets.size();
        };
        const auto& records = sim.native_ai().objects;
        const auto sphere = native_object_bound_sphere(*object(scene, building));
        const auto b = gt_index(building), q = gt_index(piece);
        check(b < records.size() && sphere && records[b].radius > 0.0f &&
              records[b].radius == static_cast<float>(static_cast<std::int32_t>(sphere->radius)),
              "a standing building's designation radius is its truncated sphere radius");
        check(q < records.size() && records[q].radius == 0.0f, "a rubble piece has no geometry: radius 0");
        const auto before = sim.active_chunks();
        check(sim.destroy_ground_target(building), "the building is destroyed");
        const auto* p = object(scene, piece);
        check(p && (p->flags & 0xf0u) == 0x50u && p->parent_id == -1 && sim.active_chunks() > before,
            "with chunks on, a flag-0x8000 piece of the rubble flies apart");
        bool removed = false;
        for (const auto& g : scene.ground_targets) if (g.intact_object_id == piece) removed = g.removed;
        check(removed && !sim.destroy_ground_target(piece), "the flung piece's record is freed (FUN_10018ce0)");
        if (parent != building) check(sim.destroy_ground_target(parent), "the parent GT is destroyed");
        bool child_destroyed = false;
        for (const auto& g : scene.ground_targets) if (g.intact_object_id == child) child_destroyed = g.destroyed;
        const auto* c = object(scene, child);
        check(child_destroyed && c && c->hidden, "a GT under a destroyed GT is destroyed with it (FUN_10025350)");
    });
    run(false, [&](Simulation& sim, Scene& scene) {
        const auto before = sim.active_chunks();
        check(sim.destroy_ground_target(building), "the building is destroyed without chunks");
        const auto* p = object(scene, piece);
        check(p && p->hidden && (p->flags & 0xf0u) != 0x50u && sim.active_chunks() == before,
            "with chunks off the piece is never loaded (FUN_10025620)");
    });
    std::cout << "[PASS] CYANSCN1 chunk hierarchy and flying rubble pieces\n";
}

// FUN_1000cc40: a wreck flies apart when it lands hard or a mover walks into it. Its whole model
// becomes flying pieces (FUN_10015940), mover +0x10d bit 0 stops its physics and contacts, and
// sound 0xb5 plays.
void wreck_flies_apart(const std::filesystem::path& prj) {
    const auto project = Project::load(prj);
    const Entry* world_entry = nullptr;
    const Entry* mek = nullptr;
    for (const auto& e : project.entries()) {
        if (e.filename == "AMY_SCN1.BWD") world_entry = &e;
        if (e.filename == "TBR00STD.MEK") mek = &e;
    }
    check(world_entry && mek, "Amy assets present");
    const auto chassis = load_mech_chassis(project, *mek);
    Simulation sim;
    sim.init_mech(decode_mek(project.data(*mek)), chassis.physics);
    sim.ai_manager().set_ait_tables(load_all_ait_tables(project));
    auto scene = load_world_scene(project, *world_entry, 0);
    sim.bind_world_scene(&scene, project);
    sim.bind_player_model(project, *chassis.model);
    sim.step(1.0f / 181.0f, {});
    auto& units = sim.ai_manager().units();
    check(units.size() >= 2 && units[0].scene_root_id >= 0 && units[1].scene_root_id >= 0 &&
          units[0].physics_bound && units[1].physics_bound, "Amy has two bound NPCs");
    const auto object = [&](std::int32_t id) -> const SceneObject* {
        for (const auto& o : scene.objects) if (o.id == id) return &o;
        return nullptr;
    };
    // 0x1001a204: the wreck lands at 10 units a tick, faster than 5.38. This scene has no
    // terrain bound, so the ground sample is the y = 0 plane.
    auto& faller = units[0];
    faller.damage.power_state = 4;
    faller.grounded = false;
    faller.position.y = static_cast<float>(faller.physics.ground_clearance) + 1.0f;
    faller.native_velocity = {0.0f, -10.0f, 0.0f};
    const auto before = sim.active_chunks();
    const auto landed_at = faller.position;
    sim.step(0.05f, {});
    check(faller.shattered, "the hard-landing wreck took mover +0x10d bit 0");
    check(sim.active_chunks() > before, "its located parts fly as chunks (FUN_10015820, FUN_100156f0)");
    const auto* root = object(faller.scene_root_id);
    check(root && root->hidden && (root->flags & 0xf0u) == 0x50u, "the unlocated root vanishes (third argument 999)");
    check(std::abs(faller.position.y - landed_at.y) < 1e-3f, "it returned before the position was committed");
    faller.native_velocity = {0.0f, -10.0f, 0.0f};
    faller.grounded = false;
    sim.step(0.05f, {});
    check(std::abs(faller.position.y - landed_at.y) < 1e-3f, "a shattered wreck has no physics (0x100196d1)");
    // FUN_1000c190 for the player: once powered, walking into a grounded wreck breaks it up.
    for (int i = 0; i < 12 && sim.state().power_phase != NativePowerPhase::Active; ++i) sim.step(1.0f, {});
    check(sim.state().power_phase == NativePowerPhase::Active, "the player powers up");
    auto& wreck = units[1];
    wreck.damage.power_state = 4;
    wreck.grounded = true;
    const auto& st = sim.state();
    wreck.position = {st.pos_x, st.pos_y, st.pos_z + 10.0f};
    const auto chunks = sim.active_chunks();
    AnalogControlState walk;
    walk.throttle = 1.0f;
    sim.step(0.05f, walk);
    check(wreck.shattered && sim.active_chunks() > chunks, "the player's contact breaks the wreck up");
    std::cout << "[PASS] FUN_1000cc40 wreck break-up (hard landing and contact)\n";

    // FUN_10016010's walk (FUN_10020490) sizes its probe from the player's mover +0xf4 through
    // FUN_1002f390: at full throttle a walk-5 'Mech's scale is up to 8.24 * 0.12987 = 1.07, not the
    // 0.3 floor (less while its own walk cuts the throttle on probe frames).
    Simulation walker;
    walker.init_mech(decode_mek(project.data(*mek)), chassis.physics);
    walker.ai_manager().set_ait_tables(load_all_ait_tables(project));
    auto walker_scene = load_world_scene(project, *world_entry, 0);
    walker.bind_world_scene(&walker_scene, project);
    walker.bind_player_model(project, *chassis.model);
    for (int i = 0; i < 12 && walker.state().power_phase != NativePowerPhase::Active; ++i) walker.step(1.0f, {});
    walker.dispatch_command(CommandId::ToggleAutopilot);
    AnalogControlState full;
    full.throttle = 1.0f;
    // At the original's ~2.4 ticks a frame: the walk's probe runs every 10 ticks, and at 9 ticks
    // an update it would cut the throttle on nearly every update.
    for (int i = 0; i < 226; ++i) walker.step(2.4f / 181.0f, full);
    const auto& pilot = walker.native_ai().movers[static_cast<std::size_t>(walker.native_ai().player)];
    check(walker.autopilot() == 1, "the autopilot engaged");
    const float speed = native_approximate_length({pilot.velocity.x, 0.0f, pilot.velocity.z});
    check(speed * 0.12987013f > 0.6f, "the player's mover record carries its velocity (the probe's scale)");
    std::cout << "[PASS] FUN_10020490: the player's mover record carries its velocity\n";
}

// FUN_1000c190's persistent-peer guard for an NPC against the player: the player updates first
// (registry 0) and its contact writes the NPC's id to its world +0x7c (0x1000be38); the NPC's
// scan then meets the player even at the exact tangency the player's contact left. ORANSCN1's
// lance lands stacked on one point, and without the guard its first mate was knocked about
// instead of standing (original: frame 662, mover 1 moved one unit).
void player_contact_guard(const std::filesystem::path& prj) {
    const auto project = Project::load(prj);
    const Entry* world_entry = nullptr;
    const Entry* mek = nullptr;
    for (const auto& e : project.entries()) {
        if (e.filename == "AMY_SCN1.BWD") world_entry = &e;
        if (e.filename == "TBR00STD.MEK") mek = &e;
    }
    check(world_entry && mek, "Amy assets present");
    const auto chassis = load_mech_chassis(project, *mek);
    Simulation sim;
    sim.init_mech(decode_mek(project.data(*mek)), chassis.physics);
    sim.ai_manager().set_ait_tables(load_all_ait_tables(project));
    auto scene = load_world_scene(project, *world_entry, 0);
    sim.bind_world_scene(&scene, project);
    sim.bind_player_model(project, *chassis.model);
    for (int i = 0; i < 12 && sim.state().power_phase != NativePowerPhase::Active; ++i) sim.step(1.0f, {});
    check(sim.state().power_phase == NativePowerPhase::Active, "the player powers up");
    auto& units = sim.ai_manager().units();
    check(!units.empty() && units[0].physics_bound, "Amy has a bound NPC");
    auto& mate = units[0];
    mate.damage.power_state = 2; // FUN_1000bd50 dispatches power states 2 and 4.
    const auto& st = sim.state();
    mate.position = {st.pos_x, st.pos_y, st.pos_z + 200.0f};
    mate.native_velocity = {};
    mate.grounded = true;
    sim.step(1.0f / 181.0f, {});
    check(mate.previous_contact_id == 0, "the NPC meets the player through the player's +0x7c");
    std::cout << "[PASS] FUN_1000c190: an NPC's scan honours the player's +0x7c\n";
}

// FUN_100421a0 reads the THNG node of the drawn pose (FUN_1000fe80, object +0x60), so the
// aim origin is the drawn node plus the MGDF +4 height, not a clearance above it.
void aim_follows_drawn_pose(const std::filesystem::path& prj) {
    const auto project = Project::load(prj);
    const Entry* world_entry = nullptr;
    const Entry* mek = nullptr;
    for (const auto& e : project.entries()) {
        if (e.filename == "AMY_SCN1.BWD") world_entry = &e;
        if (e.filename == "MDG00STD.MEK") mek = &e;
    }
    check(world_entry && mek, "Amy and Mad Dog assets present");
    const auto chassis = load_mech_chassis(project, *mek);
    check(chassis.model != nullptr, "MDG00STD names its model");
    Simulation sim;
    sim.init_mech(decode_mek(project.data(*mek)), chassis.physics);
    sim.ai_manager().set_ait_tables(load_all_ait_tables(project));
    BwdWalkOptions walk;
    walk.player_model = chassis.model->name;
    auto scene = load_world_scene(project, *world_entry, 0, walk);
    sim.bind_world_scene(&scene, project);
    sim.bind_player_model(project, *chassis.model);
    for (int frame = 0; frame < 90; ++frame) sim.step(1.0f / 30.0f, {});
    {
        // FUN_10026160 hangs root parts from the mover object unplaced: the hip (raw 1)
        // sits at the mover and the EYEO node 413 above it, as the original's probe shows.
        auto seated = load_scene(project, *chassis.model, 0);
        seat_mover_root_parts(seated);
        for (const auto& object : seated.objects) {
            if (object.raw_id == 1)
                check(object.part && object.world.translation.x == 0 && object.world.translation.y == 0 &&
                      object.world.translation.z == 0, "the Mad Dog hip is a root part at the mover");
            if (object.id == seated.eye_object_id)
                check(std::abs(object.world.translation.y - 413.0f) < 1.0f, "the Mad Dog eye sits 413 above the mover");
        }
        // The cockpit representation (variant 4) gives the original's seven ray spheres.
        const auto cockpit = load_scene(project, *chassis.model, 4);
        const auto spheres = native_mover_part_obstacles(seated, {}, 0, cockpit.objects);
        check(spheres.size() == 7, "variant 4 leaves seven Mad Dog part spheres");
        // Local centre (-0.5, 257.5, -262.5) through the variant-0 torso transform (raw 12).
        math::Vec3 expected{};
        for (const auto& object : seated.objects)
            if (object.raw_id == 12) expected = object.world.apply({-0.5f, 257.5f, -262.5f});
        bool torso = false;
        for (const auto& sphere : spheres)
            torso = torso || (sphere.flags == 0x1a0u && std::abs(sphere.radius - 1022.7f) < 0.5f &&
                std::abs(sphere.center.x - expected.x) < 0.5f && std::abs(sphere.center.y - expected.y) < 0.5f &&
                std::abs(sphere.center.z - expected.z) < 0.5f);
        check(torso, "the cockpit torso sphere matches the original's node +0x34/+0x40");
    }
    // FUN_100421a0 starts the aim ray at object +0x44, which the GP chunk sets to the mover's
    // object and an EYEO chunk to the eye node (0x1003c85d): the camera's node, not THNG.
    const auto model = load_scene(project, *chassis.model, 0);
    check(model.eye_object_id >= 0, "the Mad Dog has an EYEO node");
    std::int16_t raw = -1;
    for (const auto& object : model.objects)
        if (object.id == model.eye_object_id) raw = object.raw_id;
    const auto node = sim.player_node_position(raw);
    const auto aim = sim.player_aim_origin();
    check(node && aim, "drawn EYEO node and aim origin exist");
    if (node && aim)
        check(std::abs(aim->x - node->x) < 1.0f && std::abs(aim->z - node->z) < 1.0f &&
              std::abs(aim->y - node->y - static_cast<float>(chassis.physics.max_forward_speed)) < 1.0f,
              "aim origin is the drawn EYEO node plus the MGDF +4 height");
}

void original_amy(const std::filesystem::path& prj) {
    const auto project = Project::load(prj);
    const Entry* world_entry = nullptr;
    const Entry* mek = nullptr;
    for (const auto& e : project.entries()) {
        if (e.filename == "AMY_SCN1.BWD") world_entry = &e;
        if (e.filename == "TBR00STD.MEK") mek = &e;
    }
    check(world_entry && mek, "Amy assets present");
    Simulation sim;
    const auto chassis = load_mech_chassis(project, *mek);
    sim.init_mech(decode_mek(project.data(*mek)), chassis.physics);
    PlanetEnvironment planet;
    ClimateEnvironment climate;
    for (const auto& c : parse_bwd(project.data(*world_entry))) {
        if (c.tag == "PLNT") planet = decode_plnt(c.payload);
        else if (c.tag == "CLIM") climate = decode_clim(c.payload);
    }
    sim.init_environment(planet, climate);
    sim.ai_manager().set_ait_tables(load_all_ait_tables(project));
    auto scene = load_world_scene(project, *world_entry, 0);
    sim.bind_world_scene(&scene, project);
    check(chassis.model != nullptr, "TBR00STD names its model");
    sim.bind_player_model(project, *chassis.model);
    {
        Simulation controller;controller.init_mech(decode_mek(project.data(*mek)),chassis.physics);
        controller.init_environment(planet,climate);
        controller.ai_manager().set_ait_tables(load_all_ait_tables(project));
        auto control_scene=load_world_scene(project,*world_entry,0);
        controller.bind_world_scene(&control_scene,project);
        std::size_t index=0;
        for(;index<controller.ai_manager().units().size();++index)
            if(controller.native_ai().movers[static_cast<std::size_t>(controller.npc_mover_id(index))].team==1)break;
        check(index<controller.ai_manager().units().size(),"controller test enemy star exists");
        auto& unit=controller.ai_manager().units()[index];
        const auto mover=static_cast<std::size_t>(controller.npc_mover_id(index));
        controller.step(1.0f/181.0f,{});
        unit.damage.power_state=3;
        unit.position.z+=100000;
        const auto before=controller.native_ai().movers[mover].distance;
        controller.step(1e-7f,{});
        const auto& thought=controller.native_ai().movers[mover];
        check(thought.distance!=before,"shutdown NPC still runs AI target validation on a zero-tick frame");
        check(!thought.controls.trigger && !thought.controls.jump && unit.target_speed==0 && unit.target_yaw_rate==0,
            "nonpowered controller clears movement, jets and trigger after AI think");
        unit.damage.power_state=0;
        controller.step(1e-7f,{});
        check(unit.damage.power_state==1 && unit.damage.transition_tick>=controller.simulation_ticks()+1086 &&
            unit.damage.transition_tick<controller.simulation_ticks()+1448,"NPC startup arms native base delay and RNG jitter");
        controller.step(1.0f,{});
        check(unit.damage.power_state==1,"NPC remains starting before its native deadline");
    }
    check(sim.native_ai_bound(), "Amy binds the native AI");
    check(static_cast<bool>(sim.native_ai().radio), "native lance radio is connected to the simulation queue");
    sim.native_ai().radio(10,1); // Same callback used by FUN_10013b10 on task completion.
    check(sim.cockpit_messages().current() &&
          sim.cockpit_messages().current()->text=="Point 2 reports task complete. Rejoining formation.",
          "native AI reports reach the cockpit/radio queue");
    const auto armor_total = [&] {
        float total = 0.0f;
        for (const auto& zone : sim.damage_state().zones) total += zone.front_armor + zone.rear_armor + zone.internal_structure;
        return total;
    };
    const float initial_armor = armor_total();
    AnalogControlState controls;
    // Mechs that entered AI state 10/11 keep +0x14 & 0x10 until they reach power state 2,
    // so the player's sensors cannot select them during startup (FUN_1001d380).
    sim.dispatch_command(CommandId::ResetTarget);
    sim.step(1.0f / 30.0f, controls);
    check(sim.targeting_system().current_target().category != TargetCategory::Mech,
        "starting-up mechs are hidden from the player's target cycling");
    std::size_t npc_footsteps = 0;
    bool footstep_sounds = true;
    for (int frame = 0; frame < 30 * 10; ++frame) {
        sim.step(1.0f / 30.0f, controls);
        for (const auto& request : sim.mover_sound_requests()) {
            if (!request.footstep || request.unit < 0) continue;
            ++npc_footsteps;
            // FUN_1000bb10 plays +0x90 (0x103 from FUN_1000ba90) at the object position.
            const auto& unit = sim.ai_manager().units()[static_cast<std::size_t>(request.unit)];
            footstep_sounds = footstep_sounds && request.sound == 0x103 &&
                request.position.x == unit.position.x && request.position.z == unit.position.z;
        }
    }
    check(npc_footsteps > 0 && footstep_sounds, "walking NPCs request footstep sound 0x103");
    const auto& ai = sim.native_ai();
    for (const auto& m : ai.movers) {
        if (m.team == 1) check((m.state == 2 || m.state == 3) && m.target == (ai.player | 0x200),
            "first star attacks the player under its destroy order");
        if (m.team == 2) check(m.state == 0 || m.state == 5, "second star holds while the player defends");
    }
    check(sim.native_orders().team(1)->current == 1, "first star's current order is the destroy order");
    {
        // Each NPC model binds its own FUN_1000e5b0 TSK:3 runtime; the attacking star walks,
        // and its world-scene joints are its base pose plus the per-track deltas.
        const auto& units = sim.ai_manager().units();
        const auto root_of = [&](std::int32_t id) {
            for (;;) {
                const auto it = std::find_if(scene.objects.begin(), scene.objects.end(),
                    [&](const auto& o) { return o.id == id; });
                if (it == scene.objects.end() || it->raw_parent_id == -1 || it->raw_parent_id == -2) return id;
                id = it->parent_id;
            }
        };
        std::size_t walking = 0, posed = 0;
        for (std::size_t i = 0; i < units.size(); ++i) {
            const auto* gait = sim.npc_gait_state(i);
            check(gait && gait->bound(), "every Amy NPC model binds its master TSK:3 task");
            if (sim.native_ai().movers[static_cast<std::size_t>(sim.npc_mover_id(i))].team != 1) continue;
            if (gait->running() && gait->command_index() >= 0) ++walking;
            for (const auto& binding : scene.anim_bindings) {
                if (binding.flags == 0 || root_of(binding.object_id) != units[i].scene_root_id) continue;
                const auto object = std::find_if(scene.objects.begin(), scene.objects.end(),
                    [&](const auto& o) { return o.id == binding.object_id; });
                check(object != scene.objects.end(), "world binding object exists");
                const auto delta = gait->track_delta(static_cast<std::size_t>(binding.track_index));
                if (std::abs(delta) < 1e-3f) continue;
                const auto& a = object->local;
                const auto& b = object->base_local;
                float change = std::abs(a.translation.x - b.translation.x) +
                    std::abs(a.translation.y - b.translation.y) + std::abs(a.translation.z - b.translation.z);
                for (std::size_t k = 0; k < 9; ++k) change += std::abs(a.rotation[k] - b.rotation[k]);
                check(change > 0.0f, "a joint with a nonzero gait delta is moved from its base pose");
                ++posed;
            }
        }
        check(walking > 0, "the attacking star's gait runs from its own control record");
        check(posed > 0, "NPC world joints follow their gait deltas");
    }
    {
        // RESET_TARGET / NEXT_TARGET run FUN_1001cfd0(0 / 1, 8) on the player's +0xdc; GPS +0x1a
        // makes AMY's mechs sensor visible.
        AnalogControlState idle;
        const auto& player = sim.native_ai().movers[static_cast<std::size_t>(sim.native_ai().player)];
        sim.dispatch_command(CommandId::ResetTarget);
        sim.step(1.0f / 30.0f, idle);
        check(player.current == 0x201, "RESET_TARGET selects the first visible, powered mech");
        const auto& target = sim.targeting_system().current_target();
        check(target.category == TargetCategory::Mech && sim.npc_mover_id(static_cast<std::size_t>(target.target_id)) == 1,
            "the TargetingSystem mirrors +0xdc");
        // FUN_10021110 strings: GPS +0x2e -> mech +0xe8 and GPS +0x44 -> mech +0xfe.
        const auto hud = sim.native_hud_input();
        check(hud.target_name == "Star1-Mech1" && hud.target_contents == "Nv.Cpt.Franzen",
            "target MFD name and designation contents come from the GPS record");
        // LAB_10017f40 rows: the player's MTBL team, visible primary "Destroy First Mech Star".
        bool primary = false;
        for (const auto& o : hud.objectives)
            primary = primary || (o.visible && o.priority == 1 && o.text == "Destroy First Mech Star");
        check(primary && hud.mission_time_limit == 1500, "objective rows and the 1500 s MTBL limit");
        sim.dispatch_command(CommandId::NextTarget);
        sim.step(1.0f / 30.0f, idle);
        check(player.current == 0x202, "NEXT_TARGET advances to the next mech");
        sim.dispatch_command(CommandId::ResetTargetting);
        sim.step(1.0f / 30.0f, idle);
        check(sim.targeting_system().current_target().category == TargetCategory::None,
            "RESET_TARGETTING (FUN_1001d1b0) clears +0xdc");
    }
    {
        const auto& unit = sim.ai_manager().units().front();
        const auto muzzle = sim.npc_weapon_muzzle(0, 0);
        const float dx = muzzle.x - unit.position.x, dy = muzzle.y - unit.position.y, dz = muzzle.z - unit.position.z;
        const float offset = std::sqrt(dx * dx + dy * dy + dz * dz);
        check(offset > 1.0f && offset < 3.0f * static_cast<float>(unit.physics.collision_radius) + 1000.0f,
            "NPC weapons fire from their own model's POFO joint (FUN_100422a0)");
    }
    // Close the distance: the first star enters state 3 and runs FUN_1001ed10 maneuvers that fire.
    bool maneuvered = false;
    std::size_t shots = 0;
    std::vector<int> held(sim.npc_combat_states().size(), 0);
    int longest_hold = 0;
    for (int frame = 0; frame < 30 * 90; ++frame) {
        sim.step(1.0f / 30.0f, controls);
        for (std::size_t i = 0; i < held.size() && i < sim.npc_combat_states().size(); ++i) {
            held[i] = sim.npc_combat_states()[i].trigger ? held[i] + 1 : 0;
            longest_hold = std::max(longest_hold, held[i]);
        }
        for (const auto& m : sim.native_ai().movers)
            if (m.team == 1) maneuvered = maneuvered || m.maneuver != -1;
        shots = std::max(shots, sim.combat_projectiles().size());
        // Stop once the exchange is established: on the S_1PLTFR spawn platform further NPC
        // fire takes out every player weapon through criticals before the shooting check.
        if (maneuvered && shots > 0 && armor_total() < initial_armor) break;
    }
    check(maneuvered && shots > 0, "state 3 maneuvers run and fire on the player");
    // FUN_10023460 sets control +0x25 only on a firing attempt, in the record each think
    // clears (FUN_10013720), so an NPC's trigger never stays held between attempts.
    check(longest_hold > 0 && longest_hold < 10, "NPC triggers are pulled per attempt, not held");
    // FUN_100427b0: shots strike the player's posed part spheres (OBJL locations).
    check(armor_total() < initial_armor, "native part rays deliver FUN_100175d0 damage to the player");
    // The player's shots strike an NPC's OBJL-located parts and turn the player's own
    // record to state 3 against it (FUN_100145a0).
    if (!sim.state().shutdown && !sim.player_health().is_destroyed()) {
        const auto& units = sim.ai_manager().units();
        std::size_t victim = units.size();
        for (std::size_t i = 0; i < units.size(); ++i) if (units[i].is_alive()) { victim = i; break; }
        check(victim < units.size(), "an NPC survives to be shot");
        const auto npc_armor = [&] {
            float total = 0.0f;
            for (const auto& zone : units[victim].damage.zones) total += zone.front_armor + zone.rear_armor + zone.internal_structure;
            return total;
        };
        const float before = npc_armor();
        bool hit = false;
        for (int frame = 0; frame < 30 * 20 && !hit; ++frame) {
            const auto& target = units[victim].position;
            auto& state = sim.mutable_state();
            state.heading_deg = std::atan2(target.x - state.pos_x, target.z - state.pos_z) * 57.29578f;
            state.torso_twist_deg = 0.0f;
            // Pitch the aim ray (positive down) from the drawn THNG node onto the mover.
            const auto from = sim.player_aim_origin().value_or(math::Vec3{state.pos_x, state.pos_y, state.pos_z});
            state.torso_pitch_deg = -std::atan2(target.y - from.y,
                std::hypot(target.x - from.x, target.z - from.z)) * 57.29578f;
            controls.fire_weapon_group = frame % 2 == 0;
            sim.step(1.0f / 30.0f, controls);
            hit = npc_armor() < before;
        }
        controls.fire_weapon_group = false;
        check(hit, "player shots damage an NPC through its part spheres");
        const auto& player = sim.native_ai().movers[static_cast<std::size_t>(sim.native_ai().player)];
        check(player.state == 3 && (player.target & 0xf00) == 0x200, "FUN_100145a0 records the player's attack");
        std::cout << "[PASS] FUN_100427b0 player shots hit NPC part spheres\n";
    }
    std::cout << "[PASS] Original AMY_SCN1: MTBL orders, lance assignment and maneuvers drive native AI\n";
    for (std::size_t i=0;i<sim.ai_manager().units().size();++i) {
        const auto mover=sim.npc_mover_id(i);
        // Self-destruct (power state 7 past its deadline) runs native_destroy_mech; health
        // damage alone would be overwritten by the next native read.
        if (mover>=0 && sim.native_ai().movers[static_cast<std::size_t>(mover)].team==1 &&
            sim.ai_manager().units()[i].is_alive()) {
            auto& damage=sim.ai_manager().units()[i].damage;
            damage.power_state=7;
            damage.transition_tick=0;
        }
    }
    for (int frame=0;frame<16;++frame) sim.step(1.0f/30.0f,controls);
    const auto mission_reports=[&] {
        std::size_t count=0;
        for (const auto& text:sim.cockpit_messages().history()) count+=text=="Destroy First Mech Star successful.";
        return count;
    };
    check(mission_reports()==1,"native MTBL completion produces one objective report in the simulation queue");
    sim.step(1.0f/30.0f,controls);
    check(mission_reports()==1,"order reports are consumed once, not replayed every frame");
    {
        // FUN_10016690/FUN_100260a0 leave a destroyed mover's TSK:3 tasks on the global list;
        // its controller's FUN_1000bac0 requests neutral, so the stop sequence completes.
        std::vector<std::size_t> dead;
        for (std::size_t i=0;i<sim.ai_manager().units().size();++i)
            if (!sim.ai_manager().units()[i].is_alive()) dead.push_back(i);
        check(!dead.empty(),"the first star is destroyed");
        for (const auto i:dead)
            check(sim.npc_gait_state(i)->requested_gait()==-1 && sim.npc_gait_state(i)->tier()==0,
                "destroyed movers request neutral gait tier 0");
        for (int frame=0;frame<30*10;++frame) sim.step(1.0f/30.0f,controls);
        for (const auto i:dead)
            check(!sim.npc_gait_state(i)->running() && sim.npc_gait_state(i)->current_gait()==-1,
                "destroyed movers' gait tasks keep running to the neutral stop");
    }
    {
        // FUN_10016690 on a living NPC, then a zero-tick frame: FUN_10018c00 still runs
        // FUN_1001a530, whose case 4 plays explosion 0x0d and arms +0x8c = now + 0x712;
        // FUN_100260a0 swaps its world parts for the variant-1 wreck.
        auto& units=sim.ai_manager().units();
        std::size_t victim=units.size();
        for (std::size_t i=0;i<units.size();++i) if (units[i].is_alive()&&units[i].damage.power_state==2) {victim=i;break;}
        check(victim<units.size(),"a powered NPC survives");
        const auto root=units[victim].scene_root_id;
        const auto& gps=scene.gps_units[static_cast<std::size_t>(sim.npc_mover_id(victim))];
        const Entry* model=nullptr;
        for (const auto& e:project.entries()) if (e.category=="BWD"&&e.id==static_cast<std::uint16_t>(gps.bwd_id)) model=&e;
        check(model!=nullptr,"victim model");
        const auto intact=load_scene(project,*model);
        const auto wreck=native_wreck_scene(intact,load_scene(project,*model,1));
        const auto subtree_meshes=[&] {
            std::vector<std::pair<std::int16_t,std::uint16_t>> shown;
            for (const auto& object:scene.objects) {
                std::int32_t id=object.id;
                for (std::size_t n=0;n<scene.objects.size()&&id!=root;++n) {
                    const auto it=std::find_if(scene.objects.begin(),scene.objects.end(),[&](const auto& o){return o.id==id;});
                    if (it==scene.objects.end()||it->parent_id<0) break;
                    id=it->parent_id;
                }
                if (id==root&&!object.meshes.empty()) shown.emplace_back(object.raw_id,object.mesh_id);
            }
            std::sort(shown.begin(),shown.end());
            return shown;
        };
        std::vector<std::pair<std::int16_t,std::uint16_t>> expected_intact,expected_wreck;
        for (const auto& o:intact.objects) if (!o.meshes.empty()) expected_intact.emplace_back(o.raw_id,o.mesh_id);
        for (const auto& o:wreck.objects) if (!o.meshes.empty()) expected_wreck.emplace_back(o.raw_id,o.mesh_id);
        std::sort(expected_intact.begin(),expected_intact.end());
        std::sort(expected_wreck.begin(),expected_wreck.end());
        check(subtree_meshes()==expected_intact,"the living NPC's world parts are variant 0");
        (void)units[victim].health.apply_damage(ArmorZone::CenterTorso,1000000.0f);
        NativeDamageContext context;
        context.player=false;
        (void)native_destroy_mech(units[victim].damage,context);
        check(units[victim].damage.power_state==4&&units[victim].damage.transition_tick==0,"FUN_10016690 zeroes +0x8c");
        const auto ticks=sim.simulation_ticks();
        const auto effects_before=sim.native_effects().size();
        sim.step(1.0e-7f,controls);
        check(sim.simulation_ticks()==ticks,"a step without elapsed ticks");
        check(units[victim].damage.transition_tick==ticks+0x712&&!units[victim].damage.controller_stopped,
            "the zero-tick controller arms the 1810-tick stop");
        check(sim.native_effects().size()>effects_before,"case 4 FUN_1001c1d0 explosion");
        check(sim.npc_gait_state(victim)->requested_gait()==-1,"the zero-tick controller requests neutral");
        check(subtree_meshes()==expected_wreck&&expected_wreck!=expected_intact,
            "the world subtree shows the variant-1 wreck parts");
        bool stopped_early=false;
        while (sim.simulation_ticks()<ticks+0x712) {
            sim.step(1.0f/30.0f,controls);
            stopped_early=stopped_early||(units[victim].damage.controller_stopped&&sim.simulation_ticks()<ticks+0x712);
        }
        check(!stopped_early&&units[victim].damage.controller_stopped,"+0x10d & 2 at the first frame with now >= +0x8c");
        for (int frame=0;frame<30;++frame) {
            sim.step(1.0f/30.0f,controls);
            for (const auto& request:sim.mover_sound_requests())
                check(request.unit!=static_cast<std::int32_t>(victim),"a stopped controller consumes no footstep");
        }
        std::cout<<"[PASS] FUN_1001a530 zero-tick frame, case 4 stop and FUN_100260a0 wreck parts\n";
    }
    {
        // Destroy the second star: the mandatory orders then resolve (the type-0x200 hold
        // succeeds on its time limit), "Mission successful" queues, and once no message
        // plays FUN_1000b1e0 sets DAT_10184848; FUN_100360a0 exits 0x71c ticks later.
        for (std::size_t i=0;i<sim.ai_manager().units().size();++i)
            (void)sim.ai_manager().units()[i].health.apply_damage(ArmorZone::CenterTorso,1000000.0f);
        const auto& orders=sim.native_orders();
        int frames=0;
        for (;frames<30*600 && !sim.net_flow().exit;++frames) {
            sim.step(1.0f/30.0f,controls);
            (void)sim.native_frame(0,CommandId::Unknown);
        }
        check(orders.team(orders.player_team())->mission_status==2,"destroying both stars succeeds AMY_SCN1");
        const auto& history=sim.cockpit_messages().history();
        check(std::find(history.begin(),history.end(),"Mission successful.")!=history.end(),
              "FUN_1000a780 reports the mission result");
        check(sim.net_flow().mission_over && sim.net_flow().exit,
              "DAT_10184848 takes FUN_100360a0's exit path");
        check(frames*181>=0x71c*30,"the exit waits FUN_100360a0's 0x71c-tick timer");
        std::cout << "[PASS] FUN_1000b1e0 mission result, DAT_10184848 and the FUN_100360a0 exit\n";
    }
    sim.init_mech(decode_mek(project.data(*mek)),chassis.physics);
    check(sim.cockpit_messages().history().empty() && !sim.cockpit_messages().displayed(),
          "new mech initialization clears old mission messages");
}

} // namespace

void player_targeting() {
    // FUN_1001cfd0 / FUN_1001d380 / FUN_1001d600 with the player's sensor gates.
    NativeAiWorld world;
    world.teams.resize(2);
    world.teams[0].alliance = 0;
    world.teams[1].alliance = 1;
    world.affiliation_alliance[0] = 0; // A Clan Wolf mission's STAR records (FUN_100408e0).
    world.affiliation_alliance[1] = 1;
    world.player = 0;
    const auto add = [&](std::int32_t team, float z, std::uint16_t sensor) {
        NativeAiMover m;
        m.id = static_cast<std::int32_t>(world.movers.size());
        m.team = team;
        m.position = {0, 0, z};
        m.sensor_flags = sensor;
        m.current = kAiNoTarget;
        world.movers.push_back(m);
    };
    add(0, 0, 0x400);         // 0 player
    add(1, 50000, 0x400);     // 1 enemy
    add(1, 20000, 0);         // 2 enemy, not sensor visible
    add(0, 30000, 0x400);     // 3 friendly
    add(1, 10000, 0xc00);     // 4 enemy, masked
    add(1, 200000, 0x400);    // 5 enemy beyond 175000
    add(1, 300000, 0x1000);   // 6 enemy beyond range, unlimited
    NativeAiObject object;
    object.position = {0, 0, 40000};
    object.flags = 0x400;
    object.team = 1;
    world.objects.push_back(object);
    NativeAiNav nav;
    world.navs.push_back(nav);
    auto& player = world.movers[0];
    const std::uint32_t expected[] = {0x201, 0x203, 0x206, 0x400, 0x201};
    for (const auto code : expected) {
        native_ai_cycle_target(world, player, code == 0x201 && player.current == kAiNoTarget ? 0 : 1, 8);
        check(player.current == code, "cycling skips invisible, masked, out-of-range and navpoint targets");
    }
    check(native_ai_alliance(world, 0x400) == 1 && native_ai_alliance(world, 0x203) == 0, "FUN_10019400/10019420");
    // A Jade Falcon mission's player team has affiliation 1: its AFFL 1 objects (FUCHSCN1's
    // firebase) are friendly and the Wolf ones enemy, whatever team 1's alliance is.
    world.affiliation_alliance = {1, 0};
    check(native_ai_alliance(world, 0x400) == 0 && native_ai_alliance(world, 0x201) == 1,
          "FUN_10019420 maps the object's affiliation through DAT_10113e30");
    world.affiliation_alliance = {0, 1};
    world.objects[0].team = -1;
    check(native_ai_alliance(world, 0x400) == 2, "an object without AFFL is neutral");
    native_ai_cycle_target(world, player, 1, 0x20008);
    check(player.current == 0x203, "TARGET_FRIENDLY cycles friendly mechs and objects");
    player.current = 0x203;
    native_ai_nearest_enemy(world);
    check(player.current == 0x201, "FUN_1001de30 picks the nearest visible enemy within 175000");
    // FUN_1001db40 validates before it sets DAT_10180c30: the first pick of an invisible
    // mech fails, the second succeeds.
    native_ai_target_picked(world, 0x202);
    check(player.current == 0x201 && world.reticle_target, "the first reticle pick still sees the sensor gate");
    native_ai_target_picked(world, 0x202);
    check(player.current == 0x202, "the reticle flag bypasses the sensor gate");
    native_ai_cycle_target(world, player, 1, 8);
    check(!world.reticle_target, "cycling clears DAT_10180c30");
    world.movers[1].flag10 = true;
    player.current = kAiNoTarget;
    native_ai_cycle_target(world, player, 0, 8);
    check(player.current == 0x203, "powered-down mechs are hidden from the player");
    // Other movers ignore the player's sensor gates.
    auto& enemy = world.movers[1];
    native_ai_cycle_target(world, enemy, 0, 8);
    check(enemy.current == 0x200, "AI movers see every live mech");
    // FUN_1001d600 takes the chunk's ray-node centre and rejects a chunk without nodes (-8),
    // keeping the metrics the last validation recorded.
    world.objects[0].position = {0, 3000, 40000};
    check(native_ai_validate(world, enemy, 0x400) && enemy.elevation > 0.0f, "an object's metrics use its record position");
    world.objects[0].ray_node = false;
    const float horizontal = enemy.horizontal;
    world.objects[0].position = {0, 0, 45000};
    check(!native_ai_validate(world, enemy, 0x400) && enemy.horizontal == horizontal && (enemy.current & 0x1000),
        "a chunk without a ray node is no target and leaves the metrics");
    // FUN_1001d380 records FUN_1001dc40's table metrics: the horizontal distance is the larger
    // axis over the table sine of the quantized bearing. Mirror Cage's +0xc0 matched it within
    // 2 units on 2975 of 2998 probed frames, where the Euclidean length was 17.8 off on average.
    world.movers[0].position = {-50339.0f, 675.0f, 48220.0f};
    enemy.position = {-33280.0f, 480.0f, 35315.0f};
    check(native_ai_validate(world, enemy, 0x200), "the enemy validates the player");
    const auto table = native_bearing(-17059.0f, 195.0f, 12905.0f);
    check(enemy.horizontal == table.horizontal && enemy.distance == table.distance &&
              std::fabs(enemy.horizontal - std::hypot(17059.0f, 12905.0f)) > 3.0f,
        "target metrics come from the heading table, not the Euclidean length");
    std::cout << "[PASS] FUN_1001cfd0 player targeting, sensor flags and affiliation\n";
}

void player_orders() {
    const auto ait=tables();auto world=world_with(ait);
    world.movers[1].team=world.movers[2].team=0;
    world.movers[0].formation_slot=0;world.movers[1].formation_slot=1;world.movers[2].formation_slot=2;
    world.teams[0].members={0,1,2};world.teams[1].members={};
    std::array<std::uint16_t,8> words{};
    for(auto& mover:world.movers) {native_ai_initialize(world,mover,words);mover.state=0;}
    std::vector<std::pair<int,int>> radios;
    world.radio=[&](int message,int speaker){radios.emplace_back(message,speaker);};
    world.movers[0].current=kAiNoTarget;
    check(!native_ai_player_order(world,1,2)&&radios.empty(),"attack needs a selected target");
    world.movers[0].current=0x101;
    check(!native_ai_player_order(world,1,2),"attack rejects a navpoint target");
    world.movers[0].current=0x400;
    check(native_ai_player_order(world,1,2),"attack accepts a ground target");
    check(world.movers[1].state==2 && world.movers[1].flags152==0x11 && world.movers[2].state==0,
        "point command changes only its native recipient");
    check(radios.back()==std::pair<int,int>{1,1},"attack radio retains command point");
    check(native_ai_player_order(world,0,5),"join formation accepts the all-points set");
    check(world.movers[1].state==5 && world.movers[2].state==5 && world.movers[1].flags152==0x12,
        "all-points set dispatches to both AI members");
    const auto hostile=world.movers[1].hostile_to_player;
    check(native_ai_player_order(world,1,3) && world.movers[1].hostile_to_player==!hostile,
        "engage toggles the native allegiance word without a state transition");
    check(!native_ai_player_order(world,7,5),"absent point rejects the command");
}

// Remote 'Mechs: AMY_SCN1 with its second GPS unit made human becomes slot 1's mover.
// The world loader's GPS case (0x1003d0d1..0x1003d14f): every record whose +0x0e is 0 stores
// its star in DAT_101807f8, so the last human slot's star is the player team, and +0x0e is
// the mover's controller. The disc's EN01STAR.BWD (a 0 leader and a 1) does this to a Trial
// of Grievance started without an enemy star; AMY's first enemy star stands in for it here.
void gps_controllers(const std::filesystem::path& prj) {
    const auto project = Project::load(prj);
    const Entry* world_entry = nullptr;
    const Entry* mek = nullptr;
    for (const auto& e : project.entries()) {
        if (e.filename == "AMY_SCN1.BWD") world_entry = &e;
        if (e.filename == "MDG00STD.MEK") mek = &e;
    }
    check(world_entry && mek, "AMY assets present");
    Simulation sim;
    const auto chassis = load_mech_chassis(project, *mek);
    sim.init_mech(decode_mek(project.data(*mek)), chassis.physics);
    sim.ai_manager().set_ait_tables(load_all_ait_tables(project));
    auto scene = load_world_scene(project, *world_entry, 0);
    check(scene.gps_units.size() == 5 && scene.gps_units[1].star_id == 1 && scene.gps_units[2].star_id == 1 &&
          scene.gps_units[3].is_ai == 2, "AMY: the player, star 1 and star 2");
    scene.gps_units[1].is_ai = 0;
    scene.gps_units[2].is_ai = 1;
    sim.bind_world_scene(&scene, project);
    const auto& movers = sim.native_ai().movers;
    check(sim.native_ai().player == 0 && sim.native_orders().player_team() == 1,
          "the player stays mover 0; the player team is the last human slot's star");
    check(movers[1].controller == 0 && !movers[1].ai && movers[2].controller == 1 && !movers[2].ai &&
          movers[3].controller == 2 && movers[3].ai, "the controller is GPS +0x0e");
    const auto at = sim.ai_manager().units()[1].position; // Mover 2 is the second unit.
    for (int i = 0; i < 181 * 8; ++i) sim.step(1.0f / 181.0f, {});
    check(movers[1].state == 0 && movers[1].target == 0 && movers[2].state == 0 && movers[2].target == 0,
          "neither the human slot nor the controller-1 mover takes an AI state");
    const auto now = sim.ai_manager().units()[1].position;
    check(std::abs(now.x - at.x) < 1.0f && std::abs(now.z - at.z) < 1.0f, "the controller-1 mover stands where it was placed");
    check(movers[3].state != kAiInactiveState, "the AI star is active");
    std::cout << "[PASS] GPS +0x0e controllers and the player team (0x1003d0d1)\n";
}

void remote_mechs(const std::filesystem::path& prj) {
    const auto project = Project::load(prj);
    const Entry* world_entry = nullptr;
    const Entry* mek = nullptr;
    for (const auto& e : project.entries()) {
        if (e.filename == "AMY_SCN1.BWD") world_entry = &e;
        if (e.filename == "MDG00STD.MEK") mek = &e;
    }
    check(world_entry && mek, "AMY assets present");
    Simulation sim;
    const auto chassis = load_mech_chassis(project, *mek);
    sim.init_mech(decode_mek(project.data(*mek)), chassis.physics);
    sim.ai_manager().set_ait_tables(load_all_ait_tables(project));
    auto scene = load_world_scene(project, *world_entry, 0);
    scene.gps_units[1].is_ai = 0;
    sim.bind_world_scene(&scene, project);
    sim.set_network(true, 1, native_game_config({}, 1), 0, 2);
    const auto index = sim.remote_unit(1);
    check(index >= 0 && sim.ai_manager().units()[static_cast<std::size_t>(index)].remote_slot == 1,
          "a second human GPS unit is slot 1's remote mover");
    auto& unit = sim.ai_manager().units()[static_cast<std::size_t>(index)];
    // FUN_10033330: a newer "DA" places it and sets its speed, throttle and controls.
    NativeNetMechState s;
    s.slot = 1;
    s.tick = 100;
    s.flags = 2 | 0x10 | 0x20;
    s.position = {1000, 2000, 3000};
    s.orientation = {0, 90 << 16, 0};
    s.mover = {5 << 16, 1 << 14, 0, 0, 0};
    for (std::size_t z = 0; z < 8; ++z) {
        s.front[z] = static_cast<std::int32_t>(unit.damage.zones[z].front_armor * 65536.0f);
        s.internal[z] = static_cast<std::int32_t>(unit.damage.zones[z].internal_structure * 65536.0f);
        if (z >= 1 && z <= 3) s.rear[z - 1] = static_cast<std::int32_t>(unit.damage.zones[z].rear_armor * 65536.0f);
    }
    check(sim.apply_remote_state(1, s), "a newer record applies");
    check(unit.position.x == 1000 && unit.position.y == 2000 && unit.position.z == 3000 &&
          std::abs(unit.heading_deg - 90.0f) < 1e-3f, "+0x59 position and +0x65 heading");
    check(std::abs(unit.current_speed - 5.0f * 181.0f) < 1e-2f && std::abs(unit.smoothed_throttle - 0.25f) < 1e-6f &&
          unit.remote_reverse && unit.jump_held && unit.damage.power_state == 2, "speed, throttle and controls");
    check(!sim.apply_remote_state(1, s), "DAT_1008df80: an equal tick is stale");
    // 0x100196fa: no physics between records.
    for (int i = 0; i < 20; ++i) sim.step(1.0f / 181.0f, {});
    check(unit.position.x == 1000 && unit.position.z == 3000, "a remote mover holds its place between records");
    // FUN_10041bf0: "WE" bit 0 starts slot 0's volley.
    sim.fire_remote_weapons(1, 1);
    const auto slots = sim.npc_weapon_slots(static_cast<std::size_t>(index));
    check(!slots.empty() && slots[0].cycle.phase == NativeWeaponCycle::Phase::Streaming, "\"WE\" arms the record");
    // FUN_10016a50 for a zone whose structure is gone; then destruction and resurrection.
    s.tick = 200;
    s.internal[6] = 0;
    check(sim.apply_remote_state(1, s) && (unit.damage.zones[6].flags & 0x2000u), "a zone at zero structure is destroyed");
    s.tick = 300;
    s.flags = 4;
    (void)sim.apply_remote_state(1, s);
    check(!unit.is_alive() && unit.remote_destroyed, "power state 4 destroys the remote mover");
    s.tick = 400;
    s.flags = 2;
    s.internal[6] = static_cast<std::int32_t>(10.0f * 65536.0f);
    (void)sim.apply_remote_state(1, s);
    check(unit.is_alive() && !unit.remote_destroyed && unit.damage.power_state == 2, "FUN_100238a0 resurrects it");
    // FUN_10033f60: "CO" damages the player above 3.07 units a tick of relative speed.
    float before = 0.0f;
    for (const auto& z : sim.damage_state().zones) before += z.front_armor + z.rear_armor + z.internal_structure;
    const auto fixed = [](float v) { return static_cast<std::int32_t>(v * 65536.0f); };
    sim.apply_remote_collision(1, {0, 0, fixed(1.0f), fixed(30.0f), 0, 0});
    float after = 0.0f;
    for (const auto& z : sim.damage_state().zones) after += z.front_armor + z.rear_armor + z.internal_structure;
    check(after < before, "\"CO\" runs FUN_1000c8d0 against the player");
    std::cout << "[PASS] FUN_10033330 / FUN_10033db0 / FUN_10033f60 remote movers\n";
}

int main(int argc, char** argv) {
    player_orders();
    rules_and_transitions();
    controllers();
    radio_completion();
    lance_and_navs();
    maneuvers();
    jets_and_power();
    evasion();
    mek_rating();
    designation();
    player_targeting();
    if (argc > 1) original_amy(argv[1]);
    if (argc > 1) aim_follows_drawn_pose(argv[1]);
    if (argc > 1) fixed_movers(argv[1]);
    if (argc > 1) formation_overrides(argv[1]);
    if (argc > 1) chunk_hierarchy(argv[1]);
    if (argc > 1) wreck_flies_apart(argv[1]);
    if (argc > 1) player_contact_guard(argv[1]);
    if (argc > 1) gps_controllers(argv[1]);
    if (argc > 1) remote_mechs(argv[1]);
    return 0;
}
