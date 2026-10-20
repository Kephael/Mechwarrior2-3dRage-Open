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
    std::uint32_t transition_tick{};
    std::int32_t last_attacker{-1};
};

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
};

struct NativeDamageResult {
    std::vector<NativeDamageEvent> events;
    bool destroyed{}; // A new accepted destruction, not a repeat notification.
    bool changed{};
};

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

// FUN_10016a50: remove all remaining slots silently, detach/cascade zones and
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
// FUN_10041510 consumption for one streamed projectile, including empty-bin handoff.
bool native_consume_weapon_round(NativeDamageState& state, std::size_t weapon_index);

} // namespace mech2
