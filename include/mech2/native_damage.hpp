#pragma once

#include "mech2/jump_controls.hpp"
#include "mech2/native_random.hpp"
#include "mech2/weapons.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace mech2 {

struct NativeDamageZone {
    float front_armor{};
    float rear_armor{};
    float internal_structure{};
    std::vector<std::uint16_t> critical_slots;
    std::uint16_t flags{}; // Native +0x26; 0x2000 is zone destruction.
};

struct NativeDamageWeapon {
    std::int32_t instance_id{};
    std::int32_t catalog_id{};
    std::int32_t ammo_rounds{-1}; // Native projectile rounds; -1 is unlimited.
    std::int32_t rounds_per_trigger{1};
    bool enabled{true};
    std::size_t current_ammo_index{static_cast<std::size_t>(-1)};
};

struct NativeDamageAmmo {
    std::uint16_t instance_id{};
    std::size_t weapon_index{};
    std::int32_t rounds{}; // Remaining rounds in this bin, not aggregate shots.
    float damage_per_round{};
};

struct NativeDamageState {
    // Native one-based zones 1..8 index these records at zone-1:
    // HD, LT, CT, RT, LA, RA, LL, RL.
    std::array<NativeDamageZone, 8> zones;
    std::vector<NativeDamageWeapon> weapons;
    std::vector<NativeDamageAmmo> ammo;
    float movement_multiplier{1.0f};
    float cooling_per_tick{};
    NativeJumpState jump;
    std::uint16_t object_flags{}; // 0x6 suppresses repeat destruction.
    std::uint16_t equipment_flags{}; // 0x20 records first leg loss.
    std::int32_t power_state{2}; // Includes native terminal states 4 and 5.
    std::uint32_t transition_tick{}; // Mover +0x8c; also the power-state-4 wreck timer.
    std::int32_t last_attacker{-1};
    bool controller_stopped{}; // Mover +0x10d & 2: FUN_1001a530 returns at entry.
    float armor_scale{1.0f};   // FUN_1003efc0 0x1003f374: the multiplier applied to front/rear armor.
    float level_divisor{1.0f}; // FUN_100175d0's DAT_10180344 (player) / DAT_10180340 (others).
};

// FUN_1003efc0 0x1003eff4: the armor multipliers MW2DIF +5 selects. 0: player 4, friendly 3,
// other 1. 1: player 4, friendly 3, other 3. 2: all 4. Any other byte leaves the previous
// globals untouched in the original; this returns the hard set for it (an assumption, not
// evidence). `other` is also FUN_100175d0's DAT_10180340 divisor for every non-player mover.
struct NativeArmorScales { float player{1.0f}, friendly{1.0f}, other{1.0f}; };
NativeArmorScales native_armor_scales(std::uint8_t difficulty) noexcept;

// FUN_1003efc0 0x1003f374..0x1003f3ba: every zone's front and rear armor is multiplied once
// after the record is built (structure is not). `level_divisor` is what FUN_100175d0 divides
// the armor by for the damage level: DAT_10180344 for the player, DAT_10180340 otherwise.
// The multiplier is applied relative to `armor_scale`, so calling it again only moves the
// armor to the new scale.
void native_scale_armor(NativeDamageState& state, float scale, float level_divisor);

// This context contains actual native gates. It does not assign unverified
// setting names to DAT_1017ee04 or DAT_1018033c.
struct NativeDamageContext {
    bool damage_enabled{true}; // DAT_101808f0.
    bool player{true};
    bool damage_immune{}; // Player-only configuration immunity.
    bool remote_authority{}; // DAT_101842dc != 0: local NPC damage is suppressed.
    bool cockpit_critical_is_fatal{}; // DAT_1017ee04 != 0.
    bool ammo_explosion_is_fatal{}; // DAT_1018033c != 0.
    std::int32_t attacker_id{-1};
    std::int32_t victim_id{};
};

enum class NativeDamageEventKind {
    CriticalRemoved, WeaponDisabled, AmmoExplosion, ZoneDestroyed,
    ModelPartDetached, Destroyed, CockpitInstrumentDisabled, Sound,
    GroupRemoval, TargetRemoval, NetworkRemoval, VisualEffectRequested
};

struct NativeDamageEvent {
    NativeDamageEventKind kind{};
    std::uint16_t zone{}; // Native one-based zone, zero when inapplicable.
    std::uint16_t component_id{};
    std::int32_t value{}; // Sound/instrument ID, ammo rounds, or attacker ID.
    float damage{};
    std::uint32_t native_function{}; // Audio/notification dispatcher VA, zero for state events.
    std::int32_t source{-1};         // VisualEffectRequested: FUN_100433b0's shooter (FUN_10016bc0's ecx).
};

struct NativeDamageResult {
    std::vector<NativeDamageEvent> events;
    bool destroyed{}; // A new accepted destruction, not a repeat notification.
    bool changed{};
    // DAT_10181060: the player's damage flash (FUN_1001e990 -> FUN_1001c130) is due.
    bool flash{};
    // 0x10017804 -> FUN_10010460: 15 - trunc(3 * (armor + structure) / capacity) for the hit
    // side, written into the mover's nodes whose location is level_zone (the caller's zone).
    std::int16_t level_zone{-1};
    std::int32_t level{};
};

// FUN_1001c1d0 effect request: FUN_100433b0(owner +0x114, type, at, at).
struct NativeWreckEffect {
    std::uint32_t type{};
    float x{}, y{}, z{};
};

// FUN_1001a530 power state 4 (switch case 4). +0x8c is zeroed by FUN_10016690; the
// first call runs FUN_1001c1d0's explosion 0x0d, arms +0x8c = now + 0x712, then (like
// every call while now < +0x8c) FUN_1001c1d0's smoke: RNG(100) < 21 offsets x/z by
// FUN_1003b720 * 0.5 and plays 3 when RNG(100) < 60, else 0x10b. Once now >= +0x8c it
// sets +0x10d & 2 instead, and the controller returns at entry from the next call.
std::vector<NativeWreckEffect> native_wreck_controller(NativeDamageState& state, std::uint32_t now,
    float x, float y, float z, NativeRandomSequence& random);

// FUN_1003efc0 0x1003f2ec..0x1003f36b: each zone's flags keep the MEK's high byte; the low
// byte becomes the capacity nibbles trunc((armor + structure) * 0.2) clamped to 0 (below 1)
// and 15, front in bits 0..3 and rear in bits 4..7, from the unscaled MEK values.
NativeDamageState initialize_native_damage(const MechLoadout& loadout,
                                           float cooling_per_tick = 0.0f);

// FUN_10016690: gates, attacker attribution, timer, inactive flags, phase and
// bookkeeping events. Consumers use the same accepted Destroyed event once for
// mission scoring/group/target state; audio/render/network delivery is external.
NativeDamageResult native_destroy_mech(NativeDamageState& state,
                                       const NativeDamageContext& context = {});

// FUN_10016bc0. zone is native one-based; slot indexes the compact current
// list, not the original MEK array. silent=true is used during zone removal.
// The supplied RNG is shared with startup, MASC and other native consumers.
NativeDamageResult native_component_critical(NativeDamageState& state,
    std::uint16_t zone, std::size_t slot, NativeRandomSequence& random,
    const NativeDamageContext& context = {}, bool silent = false);

// FUN_10016220: ascending zones/slots, skip destroyed zones, first matching
// ammo whose linked weapon has rounds. No candidate falls back to destruction.
NativeDamageResult native_heat_ammo_explosion(NativeDamageState& state,
    NativeRandomSequence& random, const NativeDamageContext& context = {});

// FUN_10016a50: remove all remaining slots silently (FUN_10016a10 per zone), detach/cascade zones and
// handle first-leg mobility loss versus second-leg terminal destruction.
NativeDamageResult native_destroy_zone(NativeDamageState& state,
    std::uint16_t zone, NativeRandomSequence& random,
    const NativeDamageContext& context = {});

// FUN_100175d0: front/rear armor, internal overflow, native center-torso hit
// distribution, critical RNG loop and zone destruction. The caller supplies
// armor values in its chosen native difficulty scale; no scale is guessed here.
NativeDamageResult native_apply_damage(NativeDamageState& state,
    std::uint16_t zone, float damage, NativeRandomSequence& random,
    const NativeDamageContext& context = {}, bool rear = false);

// Convert modern trigger counts when synchronizing the prototype weapon API.
// Per-bin consumption follows FUN_10041510, including its zero-bin handoff:
// that round decrements aggregate ammo and advances the cursor, without taking
// a round from the new bin. Energy stays -1. Replenishment does not invent bins.
void native_set_weapon_ammo_triggers(NativeDamageState& state,
                                     std::size_t weapon_index, std::int32_t triggers);
std::int32_t native_weapon_ammo_triggers(const NativeDamageState& state,
                                        std::size_t weapon_index);
// FUN_10041510 consumption for one streamed projectile, including empty-bin handoff. With
// `unlimited` (MW2DIF +0 for the player's own shots) a loaded weapon fires without
// spending; an empty one still fails. The round that empties the weapon also clears
// `enabled` (record +0x08 = -1, as for a destroyed component).
bool native_consume_weapon_round(NativeDamageState& state, std::size_t weapon_index, bool unlimited = false);

} // namespace mech2
