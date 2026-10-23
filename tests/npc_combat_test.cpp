#include "mech2/npc_combat.hpp"
#include "mech2/movement.hpp"
#include "mech2/native_damage.hpp"
#include "mech2/sim.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <vector>

using namespace mech2;

namespace {

void check(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}

void near(float actual, float expected, const char* message, float tolerance = 1.0e-4f) {
    if (std::fabs(actual - expected) > tolerance) {
        std::cerr << "FAIL: " << message << " (" << actual << " != " << expected << ")\n";
        std::exit(1);
    }
}

WeaponDef instant_weapon(bool guided) {
    WeaponDef weapon;
    weapon.recycle_time = 0.0f; // RNG(0 / 90 + 1) == RNG(1), always zero.
    weapon.heat = 1.0f;
    weapon.is_guided = guided;
    weapon.volley_count = 1;
    weapon.burst_interval_ticks = 1;
    weapon.min_range_world = 0;
    weapon.max_range_world = 100000;
    return weapon;
}

std::uint32_t seed_with_first_draw(std::uint32_t bound, std::uint32_t wanted) {
    for (std::uint32_t seed = 0; seed < 10000; ++seed) {
        NativeRandomSequence random(seed);
        if (random.next(bound) == wanted) return seed;
    }
    check(false, "no seed produced the requested first draw");
    return 0;
}

void skill_range_and_steering() {
    check(native_npc_skill(0) == 2 && native_npc_skill(1) == 2, "skill byte 0/1 becomes 2");
    check(native_npc_skill(3) == 4 && native_npc_skill(6) == 7, "skill is byte + 1");
    near(native_engagement_range(TargetCategory::Mech), 10000.0f, "mech engagement range");
    near(native_engagement_range(TargetCategory::Navpoint, 50.0f), 100.0f, "range floor");
    near(native_engagement_range(TargetCategory::Navpoint, 5000.0f), 5000.0f, "navpoint radius");

    auto steer = native_attack_steering(30.0f, 0.0f);
    near(steer.relative_bearing_deg, 30.0f, "relative bearing");
    near(steer.rudder_raw, 30.0f * 18.204445f, "proportional rudder");
    near(native_attack_steering(100.0f, 0.0f).rudder_raw, 819.2f, "right rudder saturates");
    steer = native_attack_steering(-170.0f, 350.0f);
    near(steer.relative_bearing_deg, -160.0f, "bearing wraps once");
    near(steer.rudder_raw, -819.2f, "left rudder saturates");
    std::cout << "[PASS] FUN_10012560 skill, FUN_100138e0 range, FUN_10013a90 rudder\n";
}

void throttle_law() {
    near(native_attack_throttle(25000, 10000, 0, 0), 0.015625f, "full beyond 2R");
    near(native_attack_throttle(15000, 10000, 0, 0), 0.0125f, "approach band");
    near(native_attack_throttle(5000, 10000, 0, 0), 0.0f, "hold inside R");
    near(native_attack_throttle(25000, 10000, 30, 0), 0.015625f, "small rudder ignored");
    near(native_attack_throttle(25000, 10000, 819.2f, 0), 0.015625f - 819.2f * 1.0172526e-05f,
        "turning reduces throttle", 1.0e-7f);
    near(native_attack_throttle(15000, 10000, 0, 70), 0.00625f, "heat above 65 halves");
    near(native_attack_throttle(5000, 10000, 819.2f, 0), 0.0f, "inside R stays stopped while turning");
    std::cout << "[PASS] FUN_10013950 throttle bands, turning and heat\n";
}

void range_class_and_cycling() {
    WeaponDef lrm;
    lrm.min_range_world = 7500;
    lrm.max_range_world = 100100;
    check(native_weapon_range_class(7000, lrm) == 3, "below minimum");
    check(native_weapon_range_class(50000, lrm) == 2, "in range");
    check(native_weapon_range_class(100100, lrm) == 1, "exactly at maximum");
    check(native_weapon_range_class(100101, lrm) == 0, "beyond maximum");

    const auto weapon = instant_weapon(false);
    std::vector<NativeNpcWeaponSlot> slots(4);
    for (std::size_t i = 0; i < slots.size(); ++i) {
        slots[i].weapon = &weapon;
        slots[i].group = i < 2 ? 1 : 2;
    }
    std::size_t selected = 0;
    native_cycle_weapon(slots, selected, false);
    check(selected == 1, "next slot in group");
    native_cycle_weapon(slots, selected, false);
    check(selected == 0, "group cycling wraps modulo ten");
    slots[1].enabled = false;
    native_cycle_weapon(slots, selected, false);
    check(selected == 0, "no other valid slot keeps the selection");
    native_cycle_weapon(slots, selected, true);
    check(selected == 2, "FUN_10041910 selects the next group's first slot");
    std::cout << "[PASS] FUN_100155b0 range classes and FUN_100417d0/FUN_10041910 cycling\n";
}

void weapon_choice_draws() {
    const auto guided = instant_weapon(true);
    std::vector<NativeNpcWeaponSlot> slots(1);
    slots[0].weapon = &guided;

    // Ranges, heat, readiness and ammo gate the cooldown draw.
    NativeNpcCombatState state;
    NativeRandomSequence random(7), reference(7);
    check(!native_npc_choose_weapon(state, slots, 200000, true, random), "out of range");
    state.heat = 64.5f;
    check(!native_npc_choose_weapon(state, slots, 1000, true, random), "heat gate");
    state.heat = 0;
    slots[0].ammo_rounds = 0;
    check(!native_npc_choose_weapon(state, slots, 1000, true, random), "empty ammo");
    slots[0].ammo_rounds = -1;
    check(random.next(1000) == reference.next(1000), "failed gates consume no draws");

    // Guided success draws RNG(1) and RNG(skill + 1) when skill < 5.
    NativeRandomSequence a(11), expected(11);
    state.skill = 3;
    check(native_npc_choose_weapon(state, slots, 1000, true, a), "guided weapon chosen");
    check(state.lock_warning, "player target requests lock warning");
    (void)expected.next(1);
    const auto lock_draw = expected.next(4);
    check(state.think_lock == (lock_draw == 0), "a zero lock draw writes +0x10c & 0x80 (think_lock)");
    check(a.next(1000) == expected.next(1000), "guided success consumes the lock draw");

    // Skill 0 draws RNG(1), which is always zero: the think always sets the lock bit.
    NativeRandomSequence c(3);
    state.skill = 0;
    state.think_lock = false;
    check(native_npc_choose_weapon(state, slots, 1000, false, c) && state.think_lock, "skill 0 always sets think_lock");

    NativeRandomSequence b(11), expected_b(11);
    state.skill = 5;
    state.think_lock = false;
    check(native_npc_choose_weapon(state, slots, 1000, false, b), "skill 5 chooses");
    (void)expected_b.next(1);
    check(b.next(1000) == expected_b.next(1000), "skill >= 5 skips the lock draw");
    check(!state.think_lock, "skill >= 5 never sets think_lock");
    std::cout << "[PASS] FUN_10023570 gates and RNG draw order\n";
}

void fire_attempt_and_trigger() {
    const auto weapon = instant_weapon(false);
    std::vector<NativeNpcWeaponSlot> slots(2);
    for (auto& slot : slots) {
        slot.weapon = &weapon;
        slot.group = 1;
    }
    NativeNpcFireInput input;
    input.now_tick = 1000;
    input.relative_bearing_deg = 30.0f;
    input.torso_azimuth_deg = 25.0f;
    input.target_elevation_deg = 10.0f;
    input.horizontal_distance = 1000.0f;

    NativeNpcCombatState state;
    state.skill = 2;
    NativeRandomSequence random(seed_with_first_draw(2, 0));
    check(native_npc_fire_attempt(state, slots, input, random), "zero draw and aimed torso fire");
    check(state.trigger && state.next_attempt_tick == 1000, "zero draw retries immediately");
    near(state.torso_azimuth_command, 30.0f, "torso azimuth command", 1.0e-3f);
    near(state.torso_elevation_command, -10.0f, "elevation command raises torso", 1.0e-3f);

    NativeNpcCombatState missed;
    missed.skill = 2;
    NativeRandomSequence one(seed_with_first_draw(2, 1));
    check(!native_npc_fire_attempt(missed, slots, input, one), "nonzero draw holds fire");
    check(missed.next_attempt_tick == 1022, "next attempt waits draw * 22 ticks");
    NativeRandomSequence untouched(0), reference(0);
    input.now_tick = 1021;
    check(!native_npc_fire_attempt(missed, slots, input, untouched), "not yet due");
    check(untouched.next(1000) == reference.next(1000), "not due consumes no draw");

    NativeNpcCombatState wide;
    wide.skill = 2;
    input.now_tick = 1000;
    input.torso_azimuth_deg = 18.0f; // 12 degrees of aim error.
    NativeRandomSequence zero(seed_with_first_draw(2, 0));
    check(!native_npc_fire_attempt(wide, slots, input, zero), "aim error >= 10 holds fire");
    input.relative_bearing_deg = 200.0f;
    input.target_elevation_deg = 80.0f;
    (void)native_npc_fire_attempt(wide, slots, input, zero);
    near(wide.torso_azimuth_command, 180.0f, "azimuth command clamps", 1.0e-3f);
    near(wide.torso_elevation_command, -60.0f, "elevation command clamps", 1.0e-3f);

    // FUN_10040ff0: rising edge arms; release cycles within the group.
    auto armed = native_npc_trigger_update(state, slots);
    check(armed && *armed == 0, "rising trigger arms the selected slot");
    check(slots[0].cycle.phase == NativeWeaponCycle::Phase::Streaming, "slot streams");
    check(!native_npc_trigger_update(state, slots), "held trigger does not re-arm");
    state.trigger = false;
    check(!native_npc_trigger_update(state, slots) && state.selected == 1,
        "release advances the selected slot");
    std::cout << "[PASS] FUN_10023460 cadence/aim gate and FUN_10040ff0 trigger edge\n";
}

void simulation_attack_integration() {
    MechLoadout player;
    player.armor.fill(20);
    player.internal_structure.fill(20);
    MechPhysics physics;
    physics.ground_clearance = 550;
    physics.collision_radius = 545;
    physics.torso_twist_limit_deg = 90;
    Simulation sim;
    sim.init_mech(player, physics);

    MechLoadout npc_loadout;
    npc_loadout.armor.fill(20);
    npc_loadout.internal_structure.fill(20);
    npc_loadout.walk_mp = 5;
    WeaponHardpoint laser;
    laser.weapon_id = 23; // Medium laser: 0..50960 world units.
    laser.location = 1;
    laser.weapon_group = 1;
    npc_loadout.weapons.push_back(laser);
    InitRecord record;
    record.x = 0.0f;
    record.y = 550.0f;
    record.z = 5000.0f;
    const auto index = sim.ai_manager().spawn_unit(record, npc_loadout, AiBehaviorState::Attack);
    auto& npc = sim.ai_manager().units()[index];
    npc.physics_bound = true;
    npc.physics = physics;
    npc.heading_deg = 150.0f; // 30 degrees off the bearing to the player.
    npc.max_speed = native_maximum_ground_speed(5) * kMovementTicksPerSecond;
    npc.damage = initialize_native_damage(npc_loadout);
    npc.health.write_native_health(npc.damage);
    npc.native_skill = 2;

    AnalogControlState controls;
    bool fired = false;
    for (int frame = 0; frame < 300; ++frame) {
        sim.step(1.0f / 30.0f, controls);
        for (const auto& projectile : sim.combat_projectiles())
            fired = fired || projectile.shooter_id == static_cast<std::int32_t>(index);
    }
    const auto& unit = sim.ai_manager().units()[index];
    const auto& state = sim.npc_combat_states()[index];
    check(fired, "bound attacking NPC fires through the native trigger path");
    check(state.heat > 0.0f, "NPC shots add native heat");
    // Throttle is zero inside 10000 units. FUN_1001a530 gives an AI mover (+0x10 == 2) the
    // neutral throttle at zero request whatever its rudder (0x1001a8ca) and turns it from
    // the rudder only while its scalar speed is non-zero (0x1001aab3), so it neither creeps
    // nor turns standing: the legs keep their heading and the torso twist carries the aim.
    check(std::fabs(unit.heading_deg - 150.0f) < 1.0f, "a standing AI mover does not turn from its rudder");
    check(std::fabs(unit.torso_twist_deg - 30.0f) < 5.0f, "the torso twist aims at the player");
    check(state.throttle_raw == 0.0f && std::fabs(unit.position.z - 5000.0f) < 1.0f,
        "no turn creep for an AI mover under the native throttle law");
    std::cout << "[PASS] Simulation drives bound NPCs through native physics, attack controller and trigger\n";
}

} // namespace

void player_trigger_controls() {
    // FUN_10040ff0 with FUN_1003efc0's initial records: every slot in group 0.
    const auto weapon = instant_weapon(false);
    std::vector<NativeNpcWeaponSlot> slots(3);
    for (auto& slot : slots) slot.weapon = &weapon;
    NativePlayerWeaponState state;
    NativeWeaponControls fire;
    fire.fire = true;
    auto result = native_player_weapon_controls(slots, state, fire);
    check(result.armed == std::vector<std::size_t>{0}, "single fire arms only the selection");
    check(native_player_weapon_controls(slots, state, fire).armed.empty(), "held trigger is edge latched");
    check(native_player_weapon_controls(slots, state, {}).armed.empty() && state.selected == 1,
        "release advances within the group");
    result = native_player_weapon_controls(slots, state, fire);
    check(result.armed == std::vector<std::size_t>{1}, "chain fire uses the advanced selection");
    native_player_weapon_controls(slots, state, {});
    check(state.selected == 2, "chain fire continues");
    native_player_weapon_controls(slots, state, fire);
    native_player_weapon_controls(slots, state, {});
    check(state.selected == 0, "chain fire wraps");
    result = native_player_weapon_controls(slots, state, fire);
    check(result.armed.empty() && result.not_ready, "a cooling selection plays 0x149");
    for (auto& slot : slots) slot.cycle = {};
    native_player_weapon_controls(slots, state, {});
    state.selected = 0;

    // FIRE_WEAPON_GROUP arms the group after the selection, ending with it.
    NativeWeaponControls group;
    group.fire_group = true;
    result = native_player_weapon_controls(slots, state, group);
    check((result.armed == std::vector<std::size_t>{1, 2, 0}) && state.selected == 0, "FUN_10041c90 order");
    native_player_weapon_controls(slots, state, {});
    for (auto& slot : slots) slot.cycle = {};

    // TOGGLE_GROUP_FIRE folds weapon_fire into +0x27.
    NativeWeaponControls toggle;
    toggle.toggle_group_fire = true;
    result = native_player_weapon_controls(slots, state, toggle);
    check(!state.single_fire && result.voice == 7, "first toggle enters group fire");
    result = native_player_weapon_controls(slots, state, fire);
    check(result.armed.size() == 3, "weapon_fire fires the group in group mode");
    native_player_weapon_controls(slots, state, {});
    for (auto& slot : slots) slot.cycle = {};
    check(native_player_weapon_controls(slots, state, toggle).voice == 6 && state.single_fire, "second toggle");

    // ADD_WEAPON_TO_GROUP_2 moves the selection; weapon_fire_group_2 selects and fires it.
    state.selected = 2;
    NativeWeaponControls add;
    add.add_to_group = 1;
    native_player_weapon_controls(slots, state, add);
    check(slots[2].group == 1, "FUN_10041ba0 assigns the selection's group");
    state.selected = 0;
    NativeWeaponControls second;
    second.fire_group_n[1] = true;
    result = native_player_weapon_controls(slots, state, second);
    check(state.selected == 2 && result.armed == std::vector<std::size_t>{2}, "FUN_100419b0 then group fire");
    native_player_weapon_controls(slots, state, {});
    check(state.selected == 2, "a single-slot group keeps its selection on release");

    // weapon_cycle steps to the next slot holding a weapon, even a disabled one.
    slots[0].enabled = false;
    NativeWeaponControls cycle;
    cycle.cycle = true;
    result = native_player_weapon_controls(slots, state, cycle);
    check(result.cycled && state.selected == 0, "FUN_10041880 player cycling ignores +0x08");
    NativeWeaponControls next_group;
    next_group.cycle_group = true;
    native_player_weapon_controls(slots, state, next_group);
    check(state.selected == 2, "FUN_10041910 moves to group 1");
    native_player_weapon_controls(slots, state, next_group);
    check(state.selected == 1, "and wraps to group 0's first valid slot");

    // Held-fire repeat summary follows the group-fire fold.
    state.single_fire = false;
    const auto held = native_cycle_triggers(fire, state, 0);
    check(held.any && held.group, "group mode turns weapon_fire into a group trigger");
    std::cout << "[PASS] FUN_10040ff0 trigger tree, chain fire, groups and cycling\n";
}

void weapon_display_order() {
    // FUN_1001df90: locations 5/3/7 fill instruments 3.., 4/1/6 fill 8.., 2/0 alternate
    // (records beyond the MEK count are location 0); then 3..7 -> even, 8..12 -> odd slots.
    const std::vector<NativeWeaponRecordInfo> records{{5, false}, {4, false}, {2, false}, {0, false}, {3, false}};
    const auto order = native_weapon_display_order(records);
    const std::array<std::int32_t, 10> expected{0, 1, 4, 2, 3, -1, -1, -1, -1, -1};
    check(order.slot_record == expected, "display order rewrites the records");
    check(order.instrument_record[5] == 3 && order.instrument_record[9] == 2, "loc 2/0 alternate between columns");
    // Catalog 0 with no ammunition becomes an empty record.
    const std::vector<NativeWeaponRecordInfo> lrm{{5, true}, {5, false}};
    check(native_weapon_display_order(lrm).slot_record[0] == -1 && native_weapon_display_order(lrm).slot_record[2] == 1,
        "an ammunition-less catalog-0 record is emptied");
    check(native_weapon_location(6) == 1 && native_weapon_location(7) == 3 && native_weapon_location(2) == 1 &&
          native_weapon_location(1) == 2, "leg weapons use the torso mounts");
    std::cout << "[PASS] FUN_1001df90 weapon display order and FUN_1003efc0 locations\n";
}

int main() {
    weapon_display_order();
    player_trigger_controls();
    skill_range_and_steering();
    throttle_law();
    range_class_and_cycling();
    weapon_choice_draws();
    fire_attempt_and_trigger();
    simulation_attack_integration();
    return 0;
}
