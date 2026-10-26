#include "mech2/native_damage.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace {

void check(bool value, std::string_view message) {
    if (!value) throw std::runtime_error(std::string(message));
}

void near(float actual, float expected, std::string_view message) {
    check(std::abs(actual - expected) < 1.0e-6f, message);
}

bool event(const mech2::NativeDamageResult& result, mech2::NativeDamageEventKind kind) {
    return std::any_of(result.events.begin(), result.events.end(),
        [kind](const auto& item) { return item.kind == kind; });
}

mech2::NativeDamageState mech() {
    mech2::NativeDamageState state;
    for (auto& zone : state.zones) {
        zone.front_armor = 10.0f;
        zone.rear_armor = 4.0f;
        zone.internal_structure = 500.0f;
    }
    state.jump = mech2::initialize_native_jump(2, 4.0f);
    return state;
}

void test_mek_metadata_and_initialization() {
    std::vector<std::uint8_t> data(368, 0);
    auto put16 = [&](std::size_t at, unsigned value) {
        data[at] = static_cast<std::uint8_t>(value);
        data[at + 1] = static_cast<std::uint8_t>(value >> 8);
    };
    auto put32 = [&](std::size_t at, std::int32_t value) {
        for (int i = 0; i < 4; ++i) data[at + i] = static_cast<std::uint8_t>(static_cast<unsigned>(value) >> (i * 8));
    };
    put32(0, 50); put32(4, 4); put32(8, 2);
    put32(16, 1); put32(20, 1); // FUN_1003efc0: one weapon pair, one ammo pair.
    put32(24, 9); put32(32, 3);
    put16(36, 5001); put16(38, 1001); put16(40, 11001);
    put16(60, 3); put16(62, 0x8000);
    put32(344, 1001); put32(348, -1);
    put32(352, 11001); put32(356, 1001);
    const auto loadout = mech2::decode_mek(data);
    check(loadout.weapons[0].instance_id == 1001, "weapon instance retained");
    check(loadout.critical_slot_counts[0] == 3 && loadout.critical_slots[0][2] == 11001,
          "native slot order/count retained");
    check(loadout.critical_zone_flags[0] == 0x8000 && loadout.ammo_bindings.size() == 1,
          "zone flags and ammo binding retained");
    auto state = mech2::initialize_native_damage(loadout, 0.02f);
    check(state.zones[0].critical_slots.size() == 3 && state.zones[0].front_armor == 9 &&
          state.zones[0].internal_structure == 3, "native damage initializes body records");
    check((state.equipment_flags & 0x10) != 0, "MASC equipment has true 5000-series ID");
    check(state.ammo[0].rounds == 200 && state.weapons[0].ammo_rounds == 200,
          "machinegun native ammunition initialized");
    put16(60, 13);
    bool rejected = false;
    try { (void)mech2::decode_mek(data); } catch (const std::runtime_error&) { rejected = true; }
    check(rejected, "out-of-range slot count rejected");

    mech2::MechLoadout lrm;
    lrm.weapons.push_back({0, 3, 6, 1, 1});
    lrm.ammo_bindings.push_back({10001, 1});
    state = mech2::initialize_native_damage(lrm);
    check(state.ammo[0].rounds == 120 && state.weapons[0].ammo_rounds == 120 &&
          mech2::native_weapon_ammo_triggers(state, 0) == 6, "LRM bins hold projectile rounds");
    mech2::native_set_weapon_ammo_triggers(state, 0, 5);
    check(state.ammo[0].rounds == 100 && state.weapons[0].ammo_rounds == 100,
          "trigger adapter consumes whole native volley");
    lrm.ammo_bindings.push_back({10002, 1});
    lrm.weapons[0].ammo_count = 12;
    state = mech2::initialize_native_damage(lrm);
    mech2::native_set_weapon_ammo_triggers(state, 0, 6);
    check(state.ammo[0].rounds == 0 && state.ammo[1].rounds == 120,
          "first bin exhausted before native cursor handoff");
    mech2::native_set_weapon_ammo_triggers(state, 0, 5);
    check(state.weapons[0].ammo_rounds == 100 && state.ammo[1].rounds == 101,
          "native empty-bin handoff consumes aggregate without new-bin decrement");
}

void test_component_effects() {
    auto state = mech();
    mech2::NativeRandomSequence random;
    state.zones[6].critical_slots = {5501, 5800, 5850};
    auto result = mech2::native_component_critical(state, 7, 0, random);
    near(state.movement_multiplier, 0.899993896484375f, "hip critical movement decrement");
    check(state.zones[6].critical_slots == std::vector<std::uint16_t>({5800, 5850}),
          "critical removal compacts list");
    check(event(result, mech2::NativeDamageEventKind::CriticalRemoved), "critical event emitted");
    result = mech2::native_component_critical(state, 7, 0, random);
    check(state.jump.jet_count == 0 && state.jump.fuel_ticks == -2 &&
          state.jump.vertical_acceleration == 0, "engine critical disables jets");
    state.movement_multiplier = 0.4f;
    (void)mech2::native_component_critical(state, 7, 0, random);
    near(state.movement_multiplier, 0.4f, "movement multiplier floor preserved");

    state = mech();
    const float acceleration = state.jump.vertical_acceleration;
    state.zones[1].critical_slots = {7001, 7002, 6001};
    (void)mech2::native_component_critical(state, 2, 0, random);
    check(state.jump.jet_count == 1 && state.jump.fuel_ticks == 1810, "one jet survives");
    near(state.jump.vertical_acceleration, acceleration / 2, "jet thrust decreases proportionally");
    (void)mech2::native_component_critical(state, 2, 0, random);
    check(state.jump.jet_count == 0 && state.jump.fuel_ticks == -2, "last jet sets native sentinel");
    state.cooling_per_tick = 0.001f;
    (void)mech2::native_component_critical(state, 2, 0, random);
    near(state.cooling_per_tick, 0.001f - 0.000762939453125f, "heat sink critical reduces cooling");

    state = mech();
    state.zones[0].critical_slots = {8001, 9001, 5800};
    mech2::NativeRandomSequence reroll;
    result = mech2::native_component_critical(state, 1, 0, reroll);
    check(state.zones[0].critical_slots == std::vector<std::uint16_t>({8001, 9001}) &&
          state.jump.fuel_ticks == -2, "material rerolls once to seeded engine slot");
    check(!event(result, mech2::NativeDamageEventKind::Sound), "material reroll silences secondary warning");

    state = mech();
    state.zones[0].critical_slots = {5700};
    mech2::NativeRandomSequence instruments, comparison;
    result = mech2::native_component_critical(state, 1, 0, instruments);
    std::vector<int> expected;
    for (int i = 0; i < 26; ++i) if (comparison.next(10) < 5) expected.push_back(i);
    std::vector<int> actual;
    for (const auto& item : result.events)
        if (item.kind == mech2::NativeDamageEventKind::CockpitInstrumentDisabled) actual.push_back(item.value);
    check(actual == expected && instruments.next(100) == comparison.next(100),
          "sensor critical consumes 26 native cockpit draws in order");
}

void test_ammo_selection_and_explosion() {
    auto state = mech();
    state.weapons = {{1001, 10, 400, 1, true}};
    state.ammo = {{11001, 0, 200, 1.0f}, {11002, 0, 200, 1.0f}};
    state.zones[0].critical_slots = {5700, 11002};
    state.zones[1].critical_slots = {11001};
    mech2::NativeRandomSequence random;
    auto result = mech2::native_heat_ammo_explosion(state, random);
    check(state.weapons[0].ammo_rounds == 200 && state.ammo[1].rounds == 0 && state.ammo[0].rounds == 200,
          "heat selects first native slot rather than ammo record order");
    near(state.zones[0].internal_structure, 300, "ammo explosion damages internal structure only");
    near(state.zones[0].front_armor, 10, "ammo explosion bypasses armor");
    check(event(result, mech2::NativeDamageEventKind::AmmoExplosion) && !result.destroyed,
          "ammo result emits actual explosion rather than generic destruction");
    state.zones[1].flags |= 0x2000;
    result = mech2::native_heat_ammo_explosion(state, random);
    check(result.destroyed && (state.object_flags & 6) == 6 && state.power_state == 4,
          "no eligible ammo falls back to native destruction");
    result = mech2::native_destroy_mech(state);
    check(!result.destroyed && result.events.empty(), "repeat destruction suppressed");

    state = mech();
    state.weapons = {{1, 0, 120, 20, true}};
    state.ammo = {{10001, 0, 120, 2.0f}};
    state.zones[0].critical_slots = {10001};
    result = mech2::native_heat_ammo_explosion(state, random);
    check(state.zones[0].critical_slots.empty() && state.weapons[0].ammo_rounds == 120 &&
          !event(result, mech2::NativeDamageEventKind::AmmoExplosion),
          "native selector/dispatcher boundary preserves LRM20-bin quirk");

    state = mech();
    state.weapons = {{1001, 10, 200, 1, true}};
    state.ammo = {{11001, 0, 200, 1.0f}};
    state.zones[1].critical_slots = {11001};
    state.zones[1].internal_structure = 200;
    result = mech2::native_heat_ammo_explosion(state, random);
    check(state.zones[1].internal_structure == 0 && (state.zones[1].flags & 0x2000) == 0,
          "exact-zero ammo internal damage does not invoke negative-only destruction");

    state = mech();
    state.weapons = {{1001, 10, 200, 1, true}};
    state.ammo = {{11001, 0, 200, 1.0f}};
    state.zones[1].critical_slots = {11001, 5800};
    state.zones[1].internal_structure = 50;
    state.zones[4].critical_slots = {2301};
    state.weapons.push_back({2301, 23, -1, 1, true});
    result = mech2::native_heat_ammo_explosion(state, random);
    check(state.zones[1].critical_slots.empty() && state.zones[4].critical_slots.empty() &&
          !state.weapons[0].enabled && !state.weapons[1].enabled && state.jump.fuel_ticks == -2,
          "negative torso explosion strips criticals, disables weapons/jets, cascades arm");
    check(!result.destroyed, "side torso loss alone is nonterminal");

    // Two bins of one ammo: the first bin's explosion destroys the zone, whose cascade empties
    // its critical list before the second bin explodes (Marauder's playthrough, slot 8).
    state = mech();
    state.weapons = {{1001, 10, 400, 1, true}};
    state.ammo = {{11001, 0, 200, 1.0f}, {11001, 0, 200, 1.0f}};
    state.zones[1].critical_slots = {5800, 5800, 11001};
    state.zones[1].internal_structure = 50;
    result = mech2::native_component_critical(state, 2, 2, random);
    check(state.zones[1].critical_slots.empty() && state.ammo[0].rounds == 0 && state.ammo[1].rounds == 0,
          "a second bin of the same ammo explodes into the emptied list");
}

void test_destruction_and_damage() {
    auto state = mech();
    mech2::NativeRandomSequence random;
    mech2::NativeDamageContext context;
    context.damage_enabled = false;
    check(!mech2::native_heat_ammo_explosion(state, random, context).changed,
          "global damage gate suppresses heat fallback");
    context.damage_enabled = true;
    context.damage_immune = true;
    check(!mech2::native_destroy_mech(state, context).destroyed, "player immune to destruction");
    context.player = false;
    context.attacker_id = 7;
    state.transition_tick = 999;
    auto result = mech2::native_destroy_mech(state, context);
    check(result.destroyed && state.last_attacker == 7 && state.transition_tick == 0,
          "NPC immunity bypass and attacker/timer side effects");
    check(event(result, mech2::NativeDamageEventKind::GroupRemoval) &&
          event(result, mech2::NativeDamageEventKind::TargetRemoval), "destruction emits bookkeeping events");
    state = mech();
    state.power_state = 5;
    result = mech2::native_destroy_mech(state);
    check(result.destroyed && state.power_state == 5, "native player phase5 retained by default");

    state = mech();
    result = mech2::native_destroy_zone(state, 7, random);
    check(!result.destroyed && state.movement_multiplier == 0 && (state.equipment_flags & 0x20),
          "first leg loss immobilizes without destroying");
    result = mech2::native_destroy_zone(state, 8, random);
    check(result.destroyed && state.power_state == 4 && state.zones[0].internal_structure == 0,
          "second leg loss cascades terminal torso/head destruction");

    state = mech();
    random.reset();
    result = mech2::native_apply_damage(state, 3, 3, random);
    near(state.zones[3].front_armor, 7, "center torso location redistributes to seeded native zone4");
    near(state.zones[2].front_armor, 10, "unselected center torso remains intact");
    result = mech2::native_apply_damage(state, 2, 2, random, {}, true);
    near(state.zones[1].rear_armor, 2, "rear torso damage chooses rear armor");
    state.zones[4].internal_structure = 1;
    result = mech2::native_apply_damage(state, 5, 12, random);
    check((state.zones[4].flags & 0x2000) != 0 && !result.destroyed,
          "armor overflow destroys isolated arm");

    state = mech();
    state.zones[6].critical_slots = {5501, 5850};
    mech2::NativeRandomSequence critical_random, critical_comparison;
    result = mech2::native_apply_damage(state, 7, 11, critical_random);
    (void)critical_comparison.next(5); // 38%5=3 initial condition.
    (void)critical_comparison.next(100); // 7719%100=19: critical accepted.
    (void)critical_comparison.next(2); // 21238%2=0 hip slot.
    (void)critical_comparison.next(5); // 2437%5=2: second attempt accepted.
    (void)critical_comparison.next(100); // 8855%100=55: no critical.
    const auto next_bound = critical_comparison.next(5);
    check(next_bound <= 2, "fixture expects critical loop exit");
    check(critical_random.next(1000) == critical_comparison.next(1000),
          "armor overflow retains native repeated critical-count draws");
    check(state.zones[6].critical_slots == std::vector<std::uint16_t>({5850}),
          "armor overflow dispatches actual selected component critical");
}

// FUN_1001a530 case 4 with FUN_1001c1d0: explosion 0x0d when +0x8c is zero, then
// +0x8c = now + 0x712 and smoke on every call while now < +0x8c; then +0x10d & 2.
void test_wreck_controller() {
    mech2::NativeDamageState state;
    state.transition_tick = 0; // FUN_10016690.
    mech2::NativeRandomSequence random(11), mirror(11);
    std::size_t smoke = 0, fire = 0;
    const auto expect_smoke = [&](const std::vector<mech2::NativeWreckEffect>& effects, std::size_t first) {
        if (mirror.next(100) >= 21) { check(effects.size() == first, "no smoke above RNG 20"); return; }
        const float x = static_cast<float>(mirror.next_signed()) * 0.5f + 1.0f;
        const float z = static_cast<float>(mirror.next_signed()) * 0.5f + 3.0f;
        const auto type = mirror.next(100) < 60 ? 3u : 0x10bu;
        check(effects.size() == first + 1 && effects.back().type == type, "smoke type from RNG(100) < 60");
        near(effects.back().x, x, "smoke x offset by FUN_1003b720 / 2");
        near(effects.back().y, 2.0f, "smoke keeps y");
        near(effects.back().z, z, "smoke z offset by FUN_1003b720 / 2");
        ++(type == 3u ? smoke : fire);
    };
    auto effects = mech2::native_wreck_controller(state, 100, 1.0f, 2.0f, 3.0f, random);
    check(!effects.empty() && effects[0].type == 0x0d && effects[0].x == 1.0f && effects[0].z == 3.0f,
          "first call plays explosion 0x0d at the mover");
    check(state.transition_tick == 100 + 0x712 && !state.controller_stopped, "timer armed at now + 1810");
    expect_smoke(effects, 1);
    for (std::uint32_t now = 101; now < 1910; ++now) {
        effects = mech2::native_wreck_controller(state, now, 1.0f, 2.0f, 3.0f, random);
        expect_smoke(effects, 0);
        check(!state.controller_stopped, "controller runs before the timer");
    }
    check(smoke > 0 && fire > 0, "both smoke effects occur");
    effects = mech2::native_wreck_controller(state, 1910, 1.0f, 2.0f, 3.0f, random);
    check(effects.empty() && state.controller_stopped && state.transition_tick == 1910,
          "now == +0x8c sets +0x10d & 2 without effects");
    check(random.next(1000) == mirror.next(1000), "the stopping call draws nothing");
}

} // namespace

// 0x10017804: the hit side's level 15 - trunc(3 * (armor + structure) / capacity), for the
// caller's zone (before the centre-torso spread), and the damage flash conditions.
void test_damage_level_and_flash() {
    auto state = mech();
    auto& zone = state.zones[1];
    zone.front_armor = 10.0f;
    zone.internal_structure = 10.0f;
    zone.flags = 0x24; // Front capacity 4, rear 2.
    mech2::NativeRandomSequence random;
    mech2::NativeDamageContext npc;
    npc.player = false;
    auto result = mech2::native_apply_damage(state, 2, 5.0f, random, npc);
    check(result.level_zone == 2 && result.level == 4, "front level 15 - trunc(45 / 4)");
    check(!result.flash, "an NPC hit never flashes");
    result = mech2::native_apply_damage(state, 2, 1.0f, random, npc, true);
    check(result.level == 15 - static_cast<int>(3.0f * (3.0f + 10.0f) / 2.0f), "rear level from the rear capacity");
    mech2::NativeDamageContext player;
    auto head = mech();
    head.zones[0].front_armor = 2.0f;
    head.zones[0].internal_structure = 100.0f;
    check(mech2::native_apply_damage(head, 1, 5.0f, random, player).flash, "a head breach over 2.0 flashes");
    auto torso = mech();
    check(!mech2::native_apply_damage(torso, 2, 50.0f, random, player).flash, "the left torso does not");
}

void test_armor_scales_and_capacity() {
    // FUN_1003efc0 0x1003f2ec..0x1003f36b on MDG00STD's centre torso (front 23, rear 7,
    // structure 20): trunc(43 * 0.2) = 8 front, trunc(27 * 0.2) = 5 rear, MEK high byte kept.
    mech2::MechLoadout loadout;
    loadout.armor[1] = 23; loadout.armor[2] = 7; loadout.internal_structure[1] = 20;
    loadout.critical_zone_flags[2] = 0x8001;
    loadout.armor[0] = 2; loadout.internal_structure[0] = 2;       // head: 0.8 truncates to 0
    loadout.armor[9] = 200; loadout.internal_structure[6] = 100;   // left leg: 60 clamps to 15
    auto state = mech2::initialize_native_damage(loadout);
    check(state.zones[2].flags == 0x8058, "capacity nibbles from the unscaled armor and structure");
    check((state.zones[0].flags & 0x0f) == 0 && (state.zones[6].flags & 0x0f) == 15, "capacity clamps to 0 and 15");
    // 0x1003eff4: MW2DIF +5 selects player / friendly / other multipliers.
    const auto easy = mech2::native_armor_scales(0), normal = mech2::native_armor_scales(1), hard = mech2::native_armor_scales(2);
    check(easy.player == 4.0f && easy.friendly == 3.0f && easy.other == 1.0f, "easy: 4 / 3 / 1");
    check(normal.player == 4.0f && normal.friendly == 3.0f && normal.other == 3.0f, "normal: 4 / 3 / 3");
    check(hard.player == 4.0f && hard.friendly == 4.0f && hard.other == 4.0f, "hard: 4 / 4 / 4");
    // 0x1003f374: front and rear armor are multiplied, structure is not.
    mech2::native_scale_armor(state, 4.0f, 4.0f);
    check(state.zones[2].front_armor == 92.0f && state.zones[2].rear_armor == 28.0f &&
          state.zones[2].internal_structure == 20.0f && state.armor_scale == 4.0f, "player armor x4");
    mech2::native_scale_armor(state, 3.0f, 3.0f);
    check(state.zones[2].front_armor == 69.0f && state.armor_scale == 3.0f, "a repeated call settles on the new scale");
    // 0x10017810: the damage level divides the armor by the scale first.
    mech2::native_scale_armor(state, 4.0f, 4.0f);
    state.zones[1].front_armor = 44.0f;
    state.zones[1].internal_structure = 20.0f;
    state.zones[1].flags = 0x08;
    mech2::NativeRandomSequence random;
    mech2::NativeDamageContext player;
    const auto result = mech2::native_apply_damage(state, 2, 4.0f, random, player);
    check(result.level == 15 - static_cast<int>(3.0f * (40.0f / 4.0f + 20.0f) / 8.0f), "level uses armor / DAT_10180344");
}

int main() {
    try {
        test_armor_scales_and_capacity();
        test_mek_metadata_and_initialization();
        test_component_effects();
        test_ammo_selection_and_explosion();
        test_destruction_and_damage();
        test_wreck_controller();
        test_damage_level_and_flash();
        std::cout << "Native damage runtime checks passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
