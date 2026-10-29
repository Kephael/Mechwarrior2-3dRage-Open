#include "mech2/npc_combat.hpp"
#include <cstdio>
#include <cstdlib>

#include <algorithm>
#include <cmath>

namespace mech2 {
namespace {

bool slot_valid(const NativeNpcWeaponSlot& slot) noexcept {
    return slot.weapon != nullptr && slot.enabled;
}

const NativeNpcWeaponSlot* slot_at(std::span<const NativeNpcWeaponSlot> slots,
    std::size_t index) noexcept {
    return index < slots.size() ? &slots[index] : nullptr;
}

// FUN_10014920 with a zero offset: clamp to +-1/64 in normalized control units.
float clamp_control(float value) noexcept {
    if (value > 0.015625f) return 0.015625f;
    if (value < -0.015625f) return -0.015625f;
    return value;
}

std::int32_t cooldown_ticks(const WeaponDef& weapon) noexcept {
    return static_cast<std::int32_t>(std::lround(weapon.recycle_time * 181.0f));
}

} // namespace

std::int32_t native_npc_skill(std::uint8_t gps_skill) noexcept {
    return std::max<std::int32_t>(gps_skill, 1) + 1;
}

float native_engagement_range(TargetCategory category, float navpoint_radius) noexcept {
    float range = 100.0f;
    if (category == TargetCategory::Navpoint) range = navpoint_radius;
    else if (category == TargetCategory::Mech || category == TargetCategory::Object) range = 10000.0f;
    return range < 100.0f ? 100.0f : range;
}

NativeAttackSteering native_attack_steering(float target_bearing_deg, float heading_deg) noexcept {
    float relative = target_bearing_deg - heading_deg;
    if (relative > 180.0f) relative -= 360.0f;
    else if (relative < -180.0f) relative += 360.0f;
    relative = std::fmod(relative, 360.0f);
    float rudder = relative * 18.204445f;
    if (relative > 45.0f) rudder = 819.2f;
    else if (relative < -45.0f) rudder = -819.2f;
    return {relative, rudder};
}

float native_attack_throttle(float horizontal_distance, float engagement_range,
    float rudder_raw, float heat) noexcept {
    float throttle = 0.015625f;
    if (horizontal_distance <= engagement_range * 2.0f)
        throttle = engagement_range <= horizontal_distance ? 0.0125f : 0.0f;
    const float turning = std::fabs(rudder_raw);
    if (std::fabs(throttle) >= 1.0e-7f && turning > 45.0f) {
        throttle = 0.015625f - turning * 1.0172526e-05f;
        if (throttle < 0.0015625f) throttle = 0.0015625f;
    }
    if (heat > 65.0f) throttle *= 0.5f;
    if (throttle < 0.0015625f) throttle = 0.0f;
    return throttle;
}

int native_weapon_range_class(float horizontal_distance, const WeaponDef& weapon) noexcept {
    const auto min_range = static_cast<float>(weapon.min_range_world);
    const auto max_range = static_cast<float>(weapon.max_range_world);
    if (horizontal_distance < min_range) return 3;
    if (horizontal_distance < max_range) return 2;
    if (max_range < horizontal_distance) return 0;
    return 1;
}

void native_cycle_weapon(std::span<const NativeNpcWeaponSlot> slots, std::size_t& selected,
    bool change_group) noexcept {
    const auto* current = slot_at(slots, selected);
    if (!current || slots.empty()) return;
    std::size_t index = selected;
    for (std::size_t step = 1; step < kNativeWeaponSlots; ++step) {
        index = (index + 1) % kNativeWeaponSlots;
        const auto* slot = slot_at(slots, index);
        if (slot && slot_valid(*slot) && slot->group == current->group && index != selected) {
            selected = index;
            return;
        }
    }
    if (!change_group) return;
    // FUN_10041910 walks group IDs modulo 10 and picks each group's first valid slot.
    const auto start = static_cast<std::int32_t>(current->group);
    std::int32_t group = start;
    for (;;) {
        group = (group + 1) % static_cast<std::int32_t>(kNativeWeaponSlots);
        if (group == start) return;
        for (std::size_t i = 0; i < kNativeWeaponSlots; ++i) {
            const auto* slot = slot_at(slots, i);
            if (slot && slot_valid(*slot) && slot->group == group) {
                selected = i;
                return;
            }
        }
    }
}

bool native_npc_choose_weapon(NativeNpcCombatState& state,
    std::span<const NativeNpcWeaponSlot> slots, float horizontal_distance,
    bool target_is_player, NativeRandomSequence& random) noexcept {
    bool chosen = false;
    for (std::size_t attempt = 0; attempt < slots.size() && !chosen; ++attempt) {
        const auto* slot = slot_at(slots, state.selected);
        if (slot && slot->weapon) {
            const auto& weapon = *slot->weapon;
            const int range = native_weapon_range_class(horizontal_distance, weapon);
            if (static const bool trace = std::getenv("MW2_CHOOSE_TRACE") != nullptr; trace) // FUN_10023570's checks.
                std::fprintf(stderr, "choose slot=%zu dist=%.0f range=%d (%d..%d) heat=%.1f+%.1f ready=%d ammo=%d\n", state.selected,
                    horizontal_distance, range, weapon.min_range_world, weapon.max_range_world, state.heat, weapon.heat,
                    slot->cycle.phase == NativeWeaponCycle::Phase::Ready ? 1 : 0, slot->ammo_rounds);
            if (range >= 1 && range <= 2) {
                chosen = state.heat + weapon.heat < 65.0f &&
                    slot->cycle.phase == NativeWeaponCycle::Phase::Ready &&
                    slot->ammo_rounds != 0 &&
                    random.next(static_cast<std::uint32_t>(cooldown_ticks(weapon) / 90 + 1)) == 0;
            }
        }
        if (!chosen) native_cycle_weapon(slots, state.selected, true);
    }
    if (!chosen) return false;
    // The +1.875/+3.75 elevation offsets for catalog 0 and 4 are overwritten by
    // FUN_10023460's elevation command before the control record is consumed.
    const auto& weapon = *slots[state.selected].weapon;
    if (weapon.is_guided) {
        if (state.skill < 5 && random.next(static_cast<std::uint32_t>(state.skill + 1)) == 0)
            state.think_lock = true; // +0x10c |= 0x80
        if (target_is_player) state.lock_warning = true;
    }
    return true;
}

bool native_npc_fire_attempt(NativeNpcCombatState& state,
    std::span<const NativeNpcWeaponSlot> slots, const NativeNpcFireInput& input,
    NativeRandomSequence& random) noexcept {
    bool triggered = false;
    state.lock_warning = false;
    state.line_reached = false;
    if (state.next_attempt_tick <= input.now_tick) {
        const auto draw = random.next(static_cast<std::uint32_t>(std::max(state.skill, 1)));
        const float aim_error = input.relative_bearing_deg - input.torso_azimuth_deg;
        state.next_attempt_tick = input.now_tick + static_cast<std::int64_t>(draw) * 22;
        if (static const bool trace = std::getenv("MW2_CHOOSE_TRACE") != nullptr; trace)
            std::fprintf(stderr, "attempt tick=%lld draw=%u relative=%.1f twist=%.1f player=%d\n", static_cast<long long>(input.now_tick),
                draw, input.relative_bearing_deg, input.torso_azimuth_deg, input.target_is_player ? 1 : 0);
        // FUN_100138c0 only refreshes target metrics here; its result is discarded.
        if (aim_error < 10.0f && aim_error > -10.0f &&
            (input.target_is_player || random.next(3) == 0) && draw == 0 &&
            native_npc_choose_weapon(state, slots, input.horizontal_distance,
                input.target_is_player, random)) {
            state.line_reached = true;
            if (input.line_test ? input.line_test() : input.clear_line) {
                triggered = true;
                state.trigger = true;
            }
        }
    }
    state.torso_azimuth_command = clamp_control(input.relative_bearing_deg * 8.680556e-05f) * 11520.0f;
    state.torso_elevation_command = clamp_control(input.target_elevation_deg * 0.00026041668f) * -3840.0f;
    return triggered;
}

std::optional<std::size_t> native_npc_trigger_update(NativeNpcCombatState& state,
    std::span<NativeNpcWeaponSlot> slots) noexcept {
    if (state.selected >= slots.size()) return std::nullopt;
    if (!state.trigger) {
        if (state.trigger_latched) {
            state.trigger_latched = false;
            native_cycle_weapon(slots, state.selected, false);
        }
        return std::nullopt;
    }
    if (state.trigger_latched) return std::nullopt;
    state.trigger_latched = true;
    auto& slot = slots[state.selected];
    if (!slot.weapon || !arm_native_weapon_cycle(slot.cycle, *slot.weapon)) return std::nullopt;
    return state.selected;
}

namespace {

bool slot_ready(const NativeNpcWeaponSlot* slot) noexcept {
    return slot && slot->weapon && slot->enabled && slot->cycle.phase == NativeWeaponCycle::Phase::Ready;
}

// FUN_10041c90: arm every ready slot of the selected slot's group, starting after
// the selection and ending with it; the selection is restored.
void fire_group(std::span<NativeNpcWeaponSlot> slots, std::size_t& selected, std::vector<std::size_t>& armed) {
    const auto saved = selected;
    native_cycle_weapon(slots, selected, false);
    const auto start = selected;
    do {
        auto* slot = selected < slots.size() ? &slots[selected] : nullptr;
        if (slot_ready(slot) && arm_native_weapon_cycle(slot->cycle, *slot->weapon)) armed.push_back(selected);
        native_cycle_weapon(slots, selected, false);
    } while (selected != start);
    selected = saved;
}

// FUN_100419b0: keep the selection if it is in the group, else the group's first valid slot.
bool select_group(std::span<const NativeNpcWeaponSlot> slots, std::size_t& selected, std::int32_t group) noexcept {
    if (group < 0 || group >= 3 || slots.empty()) return false;
    if (selected < slots.size() && slots[selected].group == group) return true;
    for (std::size_t i = 0; i < std::min(slots.size(), kNativeWeaponSlots); ++i)
        if (slots[i].weapon && slots[i].enabled && slots[i].group == group) {
            selected = i;
            return true;
        }
    return false;
}

} // namespace

NativePlayerTriggerResult native_player_weapon_controls(std::span<NativeNpcWeaponSlot> slots,
    NativePlayerWeaponState& state, NativeWeaponControls controls) {
    NativePlayerTriggerResult result;
    if (slots.empty()) return result;
    if (controls.add_to_group >= 0 && controls.add_to_group < 3 && state.selected < slots.size())
        slots[state.selected].group = controls.add_to_group;
    if (controls.cycle) {
        // FUN_10041880 for the player: the next slot holding a weapon, even a disabled one.
        result.cycled = true;
        for (std::size_t step = 0; step < kNativeWeaponSlots; ++step) {
            state.selected = (state.selected + 1) % kNativeWeaponSlots;
            if (state.selected < slots.size() && slots[state.selected].weapon) break;
        }
    }
    if (controls.cycle_group) {
        // FUN_10041910 through FUN_10041bd0.
        const auto start = state.selected < slots.size() ? slots[state.selected].group : 0;
        for (std::int32_t step = 1; step < static_cast<std::int32_t>(kNativeWeaponSlots); ++step) {
            const auto group = (start + step) % static_cast<std::int32_t>(kNativeWeaponSlots);
            bool found = false;
            for (std::size_t i = 0; i < slots.size() && !found; ++i)
                if (slots[i].weapon && slots[i].enabled && slots[i].group == group) {
                    state.selected = i;
                    found = true;
                }
            if (found) break;
        }
    }
    if (controls.toggle_group_fire) {
        result.voice = state.single_fire ? 7 : 6;
        state.single_fire = !state.single_fire;
    }
    if (!state.single_fire) {
        // The player's +0x25 replaces +0x27 and is cleared.
        controls.fire_group = controls.fire;
        controls.fire = false;
    }
    const bool any = controls.fire_group || controls.fire_group_n[0] || controls.fire_group_n[1] ||
        controls.fire_group_n[2] || controls.fire;
    if (!any) {
        if (state.latched) {
            state.latched = false;
            native_cycle_weapon(slots, state.selected, false);
        }
        return result;
    }
    if (state.latched) return result;
    state.latched = true;
    if (controls.fire_group) {
        fire_group(slots, state.selected, result.armed);
    } else if (controls.fire_group_n[0] || controls.fire_group_n[1] || controls.fire_group_n[2]) {
        const std::int32_t group = controls.fire_group_n[0] ? 0 : (controls.fire_group_n[1] ? 1 : 2);
        if (select_group(slots, state.selected, group)) fire_group(slots, state.selected, result.armed);
    } else {
        auto* slot = state.selected < slots.size() ? &slots[state.selected] : nullptr;
        if (slot_ready(slot) && arm_native_weapon_cycle(slot->cycle, *slot->weapon)) result.armed.push_back(state.selected);
        else result.not_ready = true;
    }
    return result;
}

NativeCycleTriggers native_cycle_triggers(NativeWeaponControls controls,
    const NativePlayerWeaponState& state, std::size_t slot) noexcept {
    if (!state.single_fire) {
        controls.fire_group = controls.fire;
        controls.fire = false;
    }
    const std::size_t selected = state.selected;
    const bool group = controls.fire_group || controls.fire_group_n[0] || controls.fire_group_n[1] ||
        controls.fire_group_n[2];
    return {group || controls.fire, group, slot == selected};
}

NativeWeaponDisplayOrder native_weapon_display_order(std::span<const NativeWeaponRecordInfo> records) noexcept {
    NativeWeaponDisplayOrder order;
    order.instrument_record.fill(-1);
    order.slot_record.fill(-1);
    // Records beyond the MEK weapon count are zero: location 0, catalog 0, no ammunition.
    const auto location = [&](std::size_t j) { return j < records.size() ? records[j].location : 0; };
    const auto assign = [&](std::int32_t instrument, std::int32_t record) {
        if (instrument >= 0 && instrument < static_cast<std::int32_t>(order.instrument_record.size()))
            order.instrument_record[static_cast<std::size_t>(instrument)] = record;
    };
    std::int32_t column_b = 8;
    for (std::size_t j = 0; j < 10; ++j) {
        const auto l = location(j);
        if (l == 4 || l == 1 || l == 6) ++column_b;
    }
    std::int32_t a = 3;
    for (std::size_t j = 0; j < 10; ++j) {
        const auto l = location(j);
        if (l == 5 || l == 3 || l == 7) assign(a++, static_cast<std::int32_t>(j));
        if (a == 8) a = column_b;
    }
    std::int32_t b = 8;
    for (std::size_t j = 0; j < 10; ++j) {
        const auto l = location(j);
        if (l == 4 || l == 1 || l == 6) assign(b++, static_cast<std::int32_t>(j));
        if (b > 12) b = a;
    }
    bool alternate = true;
    for (std::size_t j = 0; j < 10; ++j) {
        const auto l = location(j);
        if (l != 2 && l != 0) continue;
        std::int32_t use = b;
        if (alternate && a < b) {
            if (b == 13) use = a++;
            else ++b;
            alternate = false;
        } else {
            if (a == 8) ++b;
            else use = a++;
            alternate = true;
        }
        assign(use, static_cast<std::int32_t>(j));
    }
    // Rewrite: instruments 3..7 fill even slots, 8..12 odd slots, in instrument order.
    std::size_t even = 0, odd = 1;
    for (std::size_t i = 3; i < 8; ++i) {
        const auto record = order.instrument_record[i];
        if (record == -1) continue;
        if (even < 10) order.slot_record[even] = record;
        if (i != 7) even += 2;
    }
    for (std::size_t i = 8; i < 13; ++i) {
        const auto record = order.instrument_record[i];
        if (record == -1) continue;
        if (odd < 10) order.slot_record[odd] = record;
        if (i != 12) odd += 2;
    }
    for (auto& record : order.slot_record)
        if (record >= 0 && (static_cast<std::size_t>(record) >= records.size() ||
                            records[static_cast<std::size_t>(record)].empty))
            record = -1;
    return order;
}

} // namespace mech2
