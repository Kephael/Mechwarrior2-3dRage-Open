#pragma once

#include "mech2/combat.hpp"
#include "mech2/native_random.hpp"
#include "mech2/weapons.hpp"

#include <array>
#include <functional>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace mech2 {

// Native AI attack-state controller and trigger decision.
// FUN_10013580 (state 2), FUN_10023460, FUN_10023570, FUN_100417d0, FUN_10041910.
// Control-record units are preserved: throttle 1/64 is full, rudder 1024 is full.

// FUN_10012560: +0x158 = max(GPS payload byte +0x08, 1) + 1.
[[nodiscard]] std::int32_t native_npc_skill(std::uint8_t gps_skill) noexcept;

// FUN_100138e0: mechs and objects use 10000 world units; navpoints their radius.
// Values below 100 become 100.
[[nodiscard]] float native_engagement_range(TargetCategory category,
    float navpoint_radius = 0.0f) noexcept;

// FUN_10014070 relative bearing and FUN_10013a90 rudder (+0x4c +0xc).
struct NativeAttackSteering {
    float relative_bearing_deg{};
    float rudder_raw{};
};
[[nodiscard]] NativeAttackSteering native_attack_steering(float target_bearing_deg,
    float heading_deg) noexcept;

// FUN_10013950 throttle (+0x4c +8) from horizontal distance (+0xc0) and heat (+0x98).
[[nodiscard]] float native_attack_throttle(float horizontal_distance, float engagement_range,
    float rudder_raw, float heat) noexcept;

// FUN_100155b0: 3 below min, 2 below max, 1 at max, 0 beyond max.
[[nodiscard]] int native_weapon_range_class(float horizontal_distance,
    const WeaponDef& weapon) noexcept;

// Mover weapon record, stride 0x68 at mover +0x54; at most ten slots.
struct NativeNpcWeaponSlot {
    const WeaponDef* weapon{};      // +0x04 catalog entry; null is an empty slot.
    std::int32_t group{};           // +0x0c
    bool enabled{true};             // +0x08 != -1
    std::int32_t ammo_rounds{-1};   // +0x20; -1 is unlimited.
    NativeWeaponCycle cycle;        // +0x08 state, +0x10 clock, +0x24 remaining.
};
inline constexpr std::size_t kNativeWeaponSlots = 10;

struct NativeNpcCombatState {
    std::int32_t skill{2};               // +0x158
    std::int64_t next_attempt_tick{};    // +0x15a
    std::size_t selected{0};             // +0xac
    bool trigger{};                      // Control +0x25.
    bool trigger_latched{};              // +0x10c bit 1.
    bool think_lock{};                   // +0x10c bit 0x80 as FUN_10023570 writes it this think.
    bool lock_warning{};                 // FUN_10031960(0x6f) requested this attempt.
    bool line_reached{};                 // This attempt got as far as the FUN_100154a0 test.
    float heat{};                        // +0x98
    NativeLockState lock;                // +0x10c / +0x8c
    float throttle_raw{};
    float rudder_raw{};
    float torso_azimuth_command{};       // Control +4, degrees.
    float torso_elevation_command{};     // Control +0, degrees, positive down.
    float torso_elevation{};             // Mover +0x1c.
};

// FUN_100417d0: next valid slot (mod 10) in the selected slot's group. When none
// exists and change_group is set, FUN_10041910 selects the next group's first slot.
void native_cycle_weapon(std::span<const NativeNpcWeaponSlot> slots, std::size_t& selected,
    bool change_group) noexcept;

// FUN_10023570. Draws RNG(cooldown/90 + 1) only after the range, heat, ready and
// ammo tests pass, and RNG(skill + 1) for guided weapons when skill < 5.
// A zero draw sets think_lock (+0x10c |= 0x80). FUN_1001a530 runs FUN_10041db0 after the
// think and before the next FUN_10040ff0, so for 'Mechs it is never read and the simulation
// clears it; the turret controller (0x10021d20) thinks before it fires, so there the next
// arming copies the target (+0x18/+0x1c) as if locked.
bool native_npc_choose_weapon(NativeNpcCombatState& state,
    std::span<const NativeNpcWeaponSlot> slots, float horizontal_distance,
    bool target_is_player, NativeRandomSequence& random) noexcept;

struct NativeNpcFireInput {
    std::int64_t now_tick{};
    float relative_bearing_deg{};   // FUN_10013a90 result.
    float torso_azimuth_deg{};      // Object +0x6c.
    float target_elevation_deg{};   // Object +0xd8.
    float horizontal_distance{};    // Object +0xc0.
    bool target_is_player{true};
    bool clear_line{true};          // FUN_100154a0, tested after the weapon pick when +0x19e & 0x10.
    // When set, FUN_100154a0 itself: called only when the attempt reaches the line test, as the
    // original casts that ray only then (its hits write the shared face normal, DAT_1017f788).
    std::function<bool()> line_test;
};

// FUN_10023460. Returns true when it set the trigger; always writes torso commands.
bool native_npc_fire_attempt(NativeNpcCombatState& state,
    std::span<const NativeNpcWeaponSlot> slots, const NativeNpcFireInput& input,
    NativeRandomSequence& random) noexcept;

// FUN_10040ff0 control +0x25 path. A rising trigger arms a ready selected slot and
// returns it; releasing the trigger advances the selection within its group.
std::optional<std::size_t> native_npc_trigger_update(NativeNpcCombatState& state,
    std::span<NativeNpcWeaponSlot> slots) noexcept;

// Player weapon bytes in the control record (+0x4c). INPUT.MAP actions write them
// directly (action table 0x1018a850); GAMEKEY commands via FUN_10036440.
struct NativeWeaponControls {
    bool fire{};                        // +0x25 weapon_fire
    bool cycle{};                       // +0x26 weapon_cycle
    bool fire_group{};                  // +0x27 weapon_fire_group, FIRE_WEAPON_GROUP
    std::array<bool, 3> fire_group_n{}; // +0x28..+0x2a weapon_fire_group_1..3 (cmds 0x9c..0x9e)
    bool cycle_group{};                 // +0x2b weapon_cycle_group, NEXT_WEAPON_GROUP
    bool toggle_group_fire{};           // +0x2c toggle_group_fire, TOGGLE_GROUP_FIRE
    std::int32_t add_to_group{-1};      // ADD_WEAPON_TO_GROUP_1..3 -> FUN_10041ba0(0..2).
};

struct NativePlayerWeaponState {
    std::size_t selected{};  // +0xac
    bool latched{};          // +0x10c bit 0
    bool single_fire{true};  // DAT_1018e960 (initially 1); 0 makes weapon_fire fire the group.
};

struct NativePlayerTriggerResult {
    std::vector<std::size_t> armed; // Arming order; each is followed by FUN_10020d90.
    std::int32_t voice{-1};         // FUN_10030660(7 entering group fire, 6 leaving, 1).
    bool not_ready{};               // FUN_10031960(0x149, 100).
    bool cycled{};                  // FUN_10031960(0xfd, 0x32).
};

// FUN_10041ba0 / FUN_1001b1a0 (+0x26 through FUN_10041880, +0x2b through FUN_10041910)
// then FUN_10040ff0's trigger tree: +0x27 group fire (FUN_10041c90), +0x28..+0x2a
// select a group (FUN_100419b0) and fire it, +0x25 arms the selected weapon. Each is
// edge-latched; releasing every trigger advances within the group (FUN_100417d0).
// Groups are 0..2 and every weapon starts in group 0 (FUN_1003efc0).
NativePlayerTriggerResult native_player_weapon_controls(std::span<NativeNpcWeaponSlot> slots,
    NativePlayerWeaponState& state, NativeWeaponControls controls);

// Held-fire trigger summary for advance_native_weapon_cycle, after the group-fire fold.
[[nodiscard]] NativeCycleTriggers native_cycle_triggers(NativeWeaponControls controls,
    const NativePlayerWeaponState& state, std::size_t slot) noexcept;

// FUN_1001df90 (cockpit setup, player only): the weapon display assigns records to
// instruments 3..7 (locations 5/3/7 first), 8..12 (4/1/6) and alternates 2/0, then
// rewrites the records so instruments 3..7 hold slots 0,2,..,8 and 8..12 hold 1,3,..,9.
// `records` gives each original record's +0x28 location and whether it is empty after
// load (catalog 0 with no ammunition, or beyond the MEK weapon count).
struct NativeWeaponRecordInfo {
    std::int32_t location{};
    bool empty{};
};
struct NativeWeaponDisplayOrder {
    std::array<std::int32_t, 10> slot_record{};   // New slot -> original record, -1 empty.
    std::array<std::int32_t, 26> instrument_record{}; // Instrument +0x0c before rewrite.
};
[[nodiscard]] NativeWeaponDisplayOrder native_weapon_display_order(
    std::span<const NativeWeaponRecordInfo> records) noexcept;

} // namespace mech2
