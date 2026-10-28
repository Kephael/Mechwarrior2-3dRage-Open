#include "mech2/native_damage.hpp"
#include "mech2/movement_modifiers.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace mech2 {
namespace {

constexpr std::array<std::size_t, 8> kFrontArmor{0, 3, 1, 5, 7, 8, 9, 10};
constexpr std::array<std::size_t, 8> kInternal{0, 2, 1, 3, 4, 5, 6, 7};
constexpr std::array<int, 31> kVolley{
    20, 15, 10, 5, 6, 4, 2, 6, 4, 2, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 2, 2, 2, 1, 1, 1};

void emit(NativeDamageResult& out, NativeDamageEventKind kind,
          std::uint16_t zone = 0, std::uint16_t component = 0,
          std::int32_t value = 0, float damage = 0.0f,
          std::uint32_t native_function = 0) {
    out.events.push_back({kind, zone, component, value, damage, native_function});
}

void append(NativeDamageResult& out, NativeDamageResult other) {
    out.changed = out.changed || other.changed;
    out.destroyed = out.destroyed || other.destroyed;
    out.flash = out.flash || other.flash;
    out.events.insert(out.events.end(), other.events.begin(), other.events.end());
}

NativeDamageZone& get_zone(NativeDamageState& state, std::uint16_t zone) {
    if (zone < 1 || zone > state.zones.size())
        throw std::out_of_range("native damage zone must be 1..8");
    return state.zones[zone - 1];
}

bool local_damage(const NativeDamageContext& context) {
    return context.player || !context.remote_authority;
}

void warning(NativeDamageResult& out, const NativeDamageState& state,
             const NativeDamageContext& context, bool silent, int id) {
    if (silent || !context.player) return;
    if (state.power_state == 2) emit(out, NativeDamageEventKind::Sound, 0, 0, 0xd0, 0, 0x10031960);
    emit(out, NativeDamageEventKind::Sound, 0, 0, id, 0, 0x10030690);
}

void cockpit_damage(NativeDamageResult& out, const NativeDamageContext& context,
                     NativeRandomSequence& random, unsigned threshold) {
    if (!context.player) return;
    // The native pointer interval 0x101124c0..0x10112528 contains 26 instruments.
    for (int instrument = 0; instrument < 26; ++instrument) {
        if (random.next(10) < threshold)
            emit(out, NativeDamageEventKind::CockpitInstrumentDisabled, 0, 0, instrument);
    }
}

int weapon_sound(unsigned catalog) {
    if (catalog <= 3) return 0x16;
    if (catalog <= 6) return 0x17;
    if (catalog <= 9) return 0x18;
    if (catalog == 10) return 0x19;
    if (catalog == 11) return 0x1a;
    if (catalog <= 15) return 0x1b;
    if (catalog <= 19) return 0x1c;
    if (catalog >= 21 && catalog <= 27) return 0x1d + static_cast<int>(catalog) - 21;
    return -1;
}

} // namespace

NativeArmorScales native_armor_scales(std::uint8_t difficulty) noexcept {
    switch (difficulty) {
    case 0: return {4.0f, 3.0f, 1.0f};
    case 1: return {4.0f, 3.0f, 3.0f};
    default: return {4.0f, 4.0f, 4.0f};
    }
}

void native_scale_armor(NativeDamageState& state, float scale, float level_divisor) {
    if (!std::isfinite(scale) || scale <= 0.0f || !std::isfinite(level_divisor) || level_divisor <= 0.0f)
        throw std::invalid_argument("invalid native armor scale");
    // Relative to the scale already applied, so a repeated call settles on `scale`.
    const float factor = scale / state.armor_scale;
    for (auto& zone : state.zones) {
        zone.front_armor *= factor;
        zone.rear_armor *= factor;
    }
    state.armor_scale = scale;
    state.level_divisor = level_divisor;
}

NativeDamageState initialize_native_damage(const MechLoadout& loadout, float cooling_per_tick) {
    if (!std::isfinite(cooling_per_tick) || cooling_per_tick < 0.0f)
        throw std::invalid_argument("invalid native damage cooling rate");
    NativeDamageState state;
    state.cooling_per_tick = cooling_per_tick;
    state.jump = initialize_native_jump(loadout.jump_jets, static_cast<float>(loadout.walk_mp));
    for (std::size_t z = 0; z < state.zones.size(); ++z) {
        const auto count = loadout.critical_slot_counts[z];
        if (count > loadout.critical_slots[z].size())
            throw std::invalid_argument("invalid native critical slot count");
        auto& zone = state.zones[z];
        zone.front_armor = static_cast<float>(loadout.armor[kFrontArmor[z]]);
        zone.internal_structure = static_cast<float>(loadout.internal_structure[kInternal[z]]);
        if (z == 1) zone.rear_armor = static_cast<float>(loadout.armor[4]);
        if (z == 2) zone.rear_armor = static_cast<float>(loadout.armor[2]);
        if (z == 3) zone.rear_armor = static_cast<float>(loadout.armor[6]);
        // 0x1003f2ec..0x1003f36b: capacity nibbles from the unscaled values, 0.2 at 0x1017c4c0.
        const auto nibble = [](float armor, float structure) {
            const auto value = static_cast<std::int32_t>((armor + structure) * 0.2f);
            return static_cast<std::uint16_t>(value > 15 ? 15 : value < 1 ? 0 : value);
        };
        zone.flags = static_cast<std::uint16_t>((loadout.critical_zone_flags[z] & 0xff00u) |
            nibble(zone.front_armor, zone.internal_structure) |
            (nibble(zone.rear_armor, zone.internal_structure) << 4));
        zone.critical_slots.assign(loadout.critical_slots[z].begin(),
                                  loadout.critical_slots[z].begin() + count);
        for (const auto slot : loadout.critical_slots[z])
            if (slot >= 5000 && slot < 5050) state.equipment_flags |= 0x10;
    }
    for (const auto& hp : loadout.weapons) {
        if (hp.weapon_id < 0 || static_cast<std::size_t>(hp.weapon_id) >= kVolley.size())
            throw std::invalid_argument("unknown native damage weapon catalog index");
        const auto& def = get_standard_weapon_catalog()[static_cast<std::size_t>(hp.weapon_id)];
        state.weapons.push_back({hp.instance_id, hp.weapon_id,
            def.ammo_per_ton > 0 ? 0 : -1, kVolley[static_cast<std::size_t>(hp.weapon_id)], true});
    }
    // Native loader iterates weapons first, then all matching ammo bindings.
    for (std::size_t w = 0; w < state.weapons.size(); ++w) {
        auto& weapon = state.weapons[w];
        const auto& def = get_standard_weapon_catalog()[static_cast<std::size_t>(weapon.catalog_id)];
        for (const auto& binding : loadout.ammo_bindings) {
            if (binding.weapon_instance_id != weapon.instance_id) continue;
            const int rounds = def.ammo_per_ton > 0 ? def.ammo_per_ton * weapon.rounds_per_trigger : 0;
            if (weapon.current_ammo_index == static_cast<std::size_t>(-1))
                weapon.current_ammo_index = state.ammo.size();
            state.ammo.push_back({binding.instance_id, w, rounds, def.damage});
            if (weapon.ammo_rounds >= 0) weapon.ammo_rounds += rounds;
        }
        // Synthetic callers may omit bin metadata. Preserve aggregate ammo for
        // their weapons, while heat selection correctly cannot invent a bin.
        if (weapon.ammo_rounds == 0 && loadout.weapons[w].ammo_count > 0) {
            const auto rounds = static_cast<std::int64_t>(loadout.weapons[w].ammo_count) * weapon.rounds_per_trigger;
            if (rounds > std::numeric_limits<std::int32_t>::max())
                throw std::invalid_argument("native ammo count overflows");
            weapon.ammo_rounds = static_cast<std::int32_t>(rounds);
        }
    }
    return state;
}

std::vector<NativeWreckEffect> native_wreck_controller(NativeDamageState& state, std::uint32_t now,
    float x, float y, float z, NativeRandomSequence& random) {
    std::vector<NativeWreckEffect> out;
    const auto smoke = [&] { // FUN_1001c1d0 with +0x8c != 0.
        if (random.next(100) >= 0x15) return;
        const float sx = static_cast<float>(random.next_signed()) * 0.5f + x;
        const float sz = static_cast<float>(random.next_signed()) * 0.5f + z;
        out.push_back({random.next(100) < 0x3c ? 3u : 0x10bu, sx, y, sz});
    };
    if (state.transition_tick == 0) {
        out.push_back({0x0d, x, y, z}); // FUN_1001c1d0 with +0x8c == 0.
        state.transition_tick = now + 0x712;
    }
    // Signed tick comparison (DAT_1017ef94 < +0x8c).
    if (static_cast<std::int32_t>(now) < static_cast<std::int32_t>(state.transition_tick)) smoke();
    else state.controller_stopped = true;
    return out;
}

NativeDamageResult native_destroy_mech(NativeDamageState& state,
                                       const NativeDamageContext& context) {
    NativeDamageResult out;
    if ((context.player && context.damage_immune) || (state.object_flags & 6) != 0) return out;
    state.last_attacker = context.attacker_id;
    state.transition_tick = 0;
    state.object_flags |= 6;
    if (state.power_state == 5 && context.player)
        emit(out, NativeDamageEventKind::Sound, 0, 0,
             context.cockpit_critical_is_fatal ? 0x20 : 0xc, 0, 0x10030660);
    if (state.power_state != 5 || !context.player || context.remote_authority ||
        context.cockpit_critical_is_fatal) state.power_state = 4;
    out.destroyed = true;
    out.changed = true;
    emit(out, NativeDamageEventKind::Destroyed, 0, 0, context.attacker_id);
    if (!context.remote_authority) emit(out, NativeDamageEventKind::GroupRemoval);
    emit(out, NativeDamageEventKind::TargetRemoval);
    emit(out, NativeDamageEventKind::NetworkRemoval, 0, 0, context.victim_id);
    return out;
}

NativeDamageResult native_component_critical(NativeDamageState& state,
    std::uint16_t zone_number, std::size_t slot, NativeRandomSequence& random,
    const NativeDamageContext& context, bool silent) {
    auto& zone = get_zone(state, zone_number);
    NativeDamageResult out;
    if (slot >= zone.critical_slots.size()) return out;
    std::uint16_t id = zone.critical_slots[slot];
    unsigned group = id / 100;
    if (group >= 50 && group <= 100 && (id / 10 * 10 == 8000 || id / 10 * 10 == 9000) && !silent) {
        slot = random.next(static_cast<std::uint32_t>(zone.critical_slots.size()));
        silent = true; // Native reroll occurs once and silences all secondary effects.
        id = zone.critical_slots[slot];
        group = id / 100;
    }
    if (group < 50) {
        for (auto& weapon : state.weapons) {
            if (weapon.catalog_id >= 0 && weapon.instance_id == id) {
                if (weapon.enabled && !silent && context.player) {
                    const int sound = weapon_sound(group);
                    if (sound >= 0) emit(out, NativeDamageEventKind::Sound, 0, 0, sound, 0, 0x10030690);
                    warning(out, state, context, silent, 0);
                }
                weapon.enabled = false;
                emit(out, NativeDamageEventKind::WeaponDisabled, zone_number, id);
                break;
            }
        }
    } else if (group > 100) {
        for (auto& bin : state.ammo) {
            if (bin.instance_id != id || bin.weapon_index >= state.weapons.size()) continue;
            auto& weapon = state.weapons[bin.weapon_index];
            if (weapon.ammo_rounds < 1) break;
            weapon.ammo_rounds -= bin.rounds;
            if (weapon.ammo_rounds == 0) {
                weapon.enabled = false;
                emit(out, NativeDamageEventKind::WeaponDisabled, zone_number, id);
            }
            if (!silent && bin.rounds != 0) {
                if (context.player) {
                    out.flash = true; // 0x10016f1f
                    if (state.power_state == 2)
                        emit(out, NativeDamageEventKind::Sound, 0, 0, 0xd0, 0, 0x10031960);
                    emit(out, NativeDamageEventKind::Sound, 0, 0, 0xbc, 0, 0x100319f0);
                    emit(out, NativeDamageEventKind::Sound, 0, 0, 1, 0, 0x10030690);
                }
                const float damage = static_cast<float>(bin.rounds) * bin.damage_per_round;
                emit(out, NativeDamageEventKind::AmmoExplosion, zone_number, id, bin.rounds, damage);
                // Native resolves the zone model joint, then fallback joint 3;
                // delivery requires that transform and is left to the caller.
                emit(out, NativeDamageEventKind::VisualEffectRequested, zone_number, id, 7, 0, 0x100433b0);
                out.events.back().source = context.attacker_id;
                zone.internal_structure -= damage;
                if (std::signbit(zone.internal_structure)) {
                    zone.internal_structure = 0.0f;
                    // A second bin of the same ammo meets the list the first bin's zone cascade
                    // emptied; FUN_10016bc0 writes into its fixed 12-entry array past the count.
                    if (slot < zone.critical_slots.size()) zone.critical_slots[slot] = 0;
                    // Do not apply this ammo bin again in recursive silent removal.
                    // Native avoids it by replacing the selected slot with zero.
                    append(out, native_destroy_zone(state, zone_number, random, context));
                }
                if (context.ammo_explosion_is_fatal && local_damage(context)) {
                    state.power_state = 5;
                    append(out, native_destroy_mech(state, context));
                }
            }
            bin.rounds = 0;
        }
    } else {
        const unsigned component = id / 10 * 10;
        switch (component) {
        case 5300: case 5350: case 5400: case 5450:
            warning(out, state, context, silent, component == 5300 ? 9 : 12);
            cockpit_damage(out, context, random, 2);
            break;
        case 5500: case 5550: case 5600: case 5650:
            warning(out, state, context, silent, component == 5500 ? 11 : 10);
            state.movement_multiplier = native_movement_critical_multiplier(state.movement_multiplier, id);
            break;
        case 5700:
            warning(out, state, context, silent, 9);
            cockpit_damage(out, context, random, 5);
            break;
        case 5750:
            if (local_damage(context)) append(out, native_destroy_mech(state, context));
            break;
        case 5800:
            warning(out, state, context, silent, 8);
            state.movement_multiplier = native_movement_critical_multiplier(state.movement_multiplier, id);
            state.jump = {-2, 0, 0.0f};
            break;
        case 5850:
            warning(out, state, context, silent, 7);
            state.movement_multiplier = native_movement_critical_multiplier(state.movement_multiplier, id);
            break;
        case 5900:
            warning(out, state, context, silent, 6);
            if (context.cockpit_critical_is_fatal && local_damage(context))
                append(out, native_destroy_mech(state, context));
            break;
        case 6000:
            if (state.cooling_per_tick != 0.0f) warning(out, state, context, silent, 5);
            state.cooling_per_tick = state.cooling_per_tick <= 0.0f
                ? 0.0f : state.cooling_per_tick - 0.000762939453125f;
            break;
        case 7000:
            if (state.jump.fuel_ticks != 2) warning(out, state, context, silent, 4);
            if (state.jump.jet_count < 1) state.jump.vertical_acceleration = 0.0f;
            else {
                state.jump.vertical_acceleration -= state.jump.vertical_acceleration /
                    static_cast<float>(state.jump.jet_count);
                --state.jump.jet_count;
            }
            if (state.jump.jet_count == 0) state.jump.fuel_ticks = -2;
            break;
        default: break;
        }
        if (std::abs(state.movement_multiplier) >= 1.0e-7f && state.movement_multiplier < 0.4f)
            state.movement_multiplier = 0.4f;
    }
    // A zone-destruction cascade may already have emptied this compact list.
    if (slot < zone.critical_slots.size()) zone.critical_slots.erase(zone.critical_slots.begin() + slot);
    emit(out, NativeDamageEventKind::CriticalRemoved, zone_number, id);
    out.changed = true;
    return out;
}

NativeDamageResult native_heat_ammo_explosion(NativeDamageState& state,
    NativeRandomSequence& random, const NativeDamageContext& context) {
    if (!context.damage_enabled) return {};
    for (std::size_t z = 0; z < state.zones.size(); ++z) {
        const auto& zone = state.zones[z];
        if ((zone.flags & 0x2000) != 0) continue;
        for (std::size_t slot = 0; slot < zone.critical_slots.size(); ++slot) {
            const auto id = zone.critical_slots[slot];
            if (id <= 10000) continue;
            for (const auto& bin : state.ammo) {
                if (bin.instance_id == id && bin.weapon_index < state.weapons.size() &&
                    state.weapons[bin.weapon_index].ammo_rounds > 0)
                    return native_component_critical(state, static_cast<std::uint16_t>(z + 1),
                        slot, random, context);
            }
        }
    }
    NativeDamageResult out;
    if (context.player) emit(out, NativeDamageEventKind::Sound, 0, 0, 0, 0, 0x10030660);
    append(out, native_destroy_mech(state, context));
    return out;
}

NativeDamageResult native_destroy_zone(NativeDamageState& state,
    std::uint16_t zone_number, NativeRandomSequence& random, const NativeDamageContext& context) {
    auto& zone = get_zone(state, zone_number);
    NativeDamageResult out;
    if ((zone.flags & 0x2000) != 0) return out;
    zone.flags |= 0x2000;
    zone.internal_structure = 0.0f;
    emit(out, NativeDamageEventKind::ZoneDestroyed, zone_number);
    out.changed = true;
    const auto count = zone.critical_slots.size();
    for (std::size_t i = 0; i < count; ++i)
        append(out, native_component_critical(state, zone_number, 0, random, context, true));
    if (zone_number == 2 || zone_number == 4) {
        append(out, native_destroy_zone(state, zone_number == 2 ? 5 : 6, random, context));
        zone.flags &= static_cast<std::uint16_t>(~0x2000u); // Native torso flags deliberately clear again.
        return out;
    }
    if (zone_number == 3) {
        for (std::uint16_t child : {5, 2, 4, 6, 1})
            append(out, native_destroy_zone(state, child, random, context));
    } else if (zone_number == 7 || zone_number == 8) {
        if ((state.equipment_flags & 0x20) == 0) {
            state.movement_multiplier = 0.0f;
            state.equipment_flags |= 0x20;
            emit(out, NativeDamageEventKind::ModelPartDetached, zone_number);
            return out;
        }
        append(out, native_destroy_zone(state, 1, random, context));
        append(out, native_destroy_zone(state, 3, random, context));
    }
    emit(out, NativeDamageEventKind::ModelPartDetached, zone_number);
    if (zone_number != 5 && zone_number != 6 && state.power_state != 4 && state.power_state != 5 && local_damage(context))
        append(out, native_destroy_mech(state, context));
    return out;
}

NativeDamageResult native_apply_damage(NativeDamageState& state,
    std::uint16_t zone_number, float damage, NativeRandomSequence& random,
    const NativeDamageContext& context, bool rear) {
    if (!std::isfinite(damage) || damage < 0.0f)
        throw std::invalid_argument("invalid native damage amount");
    if (!context.damage_enabled || (context.player && context.damage_immune) ||
        !local_damage(context) || damage <= 1.0e-7f) return {};
    get_zone(state, zone_number);
    const auto hit_zone = zone_number; // The caller's zone, before the centre-torso spread.
    if (zone_number == 3) zone_number = static_cast<std::uint16_t>(2 + random.next(3));
    auto& zone = get_zone(state, zone_number);
    auto& armor = rear && zone_number >= 2 && zone_number <= 4 ? zone.rear_armor : zone.front_armor;
    NativeDamageResult out;
    armor -= damage;
    zone.flags |= 0x8000;
    out.changed = true;
    if (armor < 1.0e-7f) {
        if ((zone.flags & 0x4000) == 0 && context.player && state.power_state == 2)
            emit(out, NativeDamageEventKind::Sound, 0, 0, 0xec, 0, 0x10031960);
        zone.flags |= 0x4000;
        zone.internal_structure += armor;
        armor = 0.0f;
        // 0x10017761: a player hit over 2.0 through the head or centre torso flashes.
        if (context.player && (hit_zone == 1 || hit_zone == 3) && state.power_state != 4 && damage > 2.0f)
            out.flash = true;
        if (zone.internal_structure < 1.0e-7f) {
            append(out, native_destroy_zone(state, zone_number, random, context));
            return out;
        }
        // Native redraws RNG(5) on every loop condition; this is not one fixed
        // critical count. Even the exit check consumes a draw.
        for (unsigned attempt = 0; attempt < random.next(5); ++attempt) {
            const unsigned chance = random.next(100);
            if (chance >= 20 || zone.critical_slots.empty()) continue;
            if (chance == 12) {
                append(out, native_destroy_zone(state, zone_number, random, context));
                return out;
            }
            const auto slot = random.next(static_cast<std::uint32_t>(zone.critical_slots.size()));
            append(out, native_component_critical(state, zone_number, slot, random, context));
        }
    }
    const bool rear_side = &armor == &zone.rear_armor;
    const unsigned capacity = rear_side ? (zone.flags >> 4) & 0x0fu : zone.flags & 0x0fu;
    if (capacity != 0) {
        out.level_zone = static_cast<std::int16_t>(hit_zone);
        // 0x10017810: the armor is divided by DAT_10180344 (player) or DAT_10180340 (others)
        // before the structure is added; the player's branch multiplies by 3 before the
        // division by the capacity, the other branch after it.
        const float scaled = armor / state.level_divisor;
        const float remaining = context.player
            ? 3.0f * (scaled + zone.internal_structure) / static_cast<float>(capacity)
            : (scaled + zone.internal_structure) / static_cast<float>(capacity) * 3.0f;
        out.level = 15 - static_cast<std::int32_t>(remaining);
    }
    return out;
}

void native_set_weapon_ammo_triggers(NativeDamageState& state,
    std::size_t weapon_index, std::int32_t triggers) {
    auto& weapon = state.weapons.at(weapon_index);
    if (weapon.ammo_rounds < 0) return;
    if (triggers < 0) throw std::invalid_argument("negative native ammo trigger count");
    const auto rounds = static_cast<std::int64_t>(triggers) * weapon.rounds_per_trigger;
    if (rounds > std::numeric_limits<std::int32_t>::max())
        throw std::invalid_argument("native ammo count overflows");
    auto consumed = weapon.ammo_rounds - static_cast<std::int32_t>(rounds);
    // Synthetic states may set bins directly, without the loader's cursor.
    if (weapon.current_ammo_index >= state.ammo.size()) {
        for (std::size_t i = 0; i < state.ammo.size(); ++i) {
            if (state.ammo[i].weapon_index == weapon_index) {
                weapon.current_ammo_index = i;
                break;
            }
        }
    }
    while (consumed > 0 && weapon.current_ammo_index < state.ammo.size()) {
        auto& bin = state.ammo[weapon.current_ammo_index];
        if (bin.weapon_index != weapon_index) break;
        if (bin.rounds > 0) {
            const auto count = std::min(bin.rounds, consumed);
            bin.rounds -= count;
            consumed -= count;
        } else {
            // FUN_10041510 checks an empty bin before decrementing it. This
            // handoff itself consumes aggregate ammo but leaves the new bin.
            --consumed;
            const auto next = weapon.current_ammo_index + 1;
            if (next < state.ammo.size() && state.ammo[next].weapon_index == weapon_index)
                weapon.current_ammo_index = next;
            else break;
        }
    }
    weapon.ammo_rounds = static_cast<std::int32_t>(rounds);
}

std::int32_t native_weapon_ammo_triggers(const NativeDamageState& state, std::size_t weapon_index) {
    const auto& weapon = state.weapons.at(weapon_index);
    return weapon.ammo_rounds < 0 ? -1 : weapon.ammo_rounds / weapon.rounds_per_trigger;
}

bool native_consume_weapon_round(NativeDamageState& state, std::size_t weapon_index, bool unlimited) {
    auto& weapon = state.weapons.at(weapon_index);
    if (!weapon.enabled || weapon.ammo_rounds == 0) return false;
    if (weapon.ammo_rounds < 0 || unlimited) return true; // 0x100415a0: config +0 for DAT_1017f0a8
    --weapon.ammo_rounds;
    if (weapon.current_ammo_index < state.ammo.size()) {
        auto& bin = state.ammo[weapon.current_ammo_index];
        if (bin.weapon_index == weapon_index) {
            if (bin.rounds != 0) --bin.rounds;
            else {
                const auto next = weapon.current_ammo_index + 1;
                if (next < state.ammo.size() && state.ammo[next].weapon_index == weapon_index)
                    weapon.current_ammo_index = next;
            }
        }
    }
    // The round that empties the weapon writes record +0x08 = -1 (FUN_10041510), the value a
    // destroyed component gets: cycling skips it, the HUD draws it destroyed and it is never
    // ready again. The caller still emits this projectile and gets the zero return.
    if (weapon.ammo_rounds == 0) weapon.enabled = false;
    return true;
}

} // namespace mech2
