#pragma once
#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace mech2 {

enum class WeaponType : std::uint8_t {
    Energy,
    Ballistic,
    Missile
};

struct WeaponDef {
    std::string name;
    WeaponType type{WeaponType::Energy};
    float damage{0.0f};
    float heat{0.0f};
    float recycle_time{0.0f}; // seconds
    float velocity{0.0f};     // Original world units/native tick (181 ticks/sec).
    std::int32_t min_range{0}; // Range fields are truncated meters, for display/legacy AI.
    std::int32_t short_range{0};
    std::int32_t med_range{0};
    std::int32_t long_range{0};
    std::int32_t ammo_per_ton{0};
    float tonnage{0.0f};
    std::int32_t critical_slots{0};
    // Reverse-engineered fields from MW2.DLL table at VA 0x1018e9b8
    std::int32_t visual_type{0}; // 0..7 matching ProjectileVisualType
    std::int32_t volley_count{1}; // Volley / missile count (e.g. 20 for LRM20, 6 for SRM6, 2 for Pulse)
    bool gravity_affected{false}; // Catalog +0x28; initial downward acceleration.
    float beam_duration{0.0f};    // Optional presentation duration; not a table field.
    bool is_guided{false};        // Guided missile tracking (LRMs, Streak SRMs, Narc)
    bool requires_lock{false};    // Optional policy; no native firing prohibition recovered.
    std::int32_t projectile_kind{}; // Catalog +0x00, distinct from visual type +0x04.
    std::int32_t burst_interval_ticks{1}; // +0x48, between individual shots.
    std::int32_t projectile_lifetime_ticks{}; // +0x4c, not the recycle timer.
    std::int32_t min_range_world{}; // +0x3c, untruncated world units (lock gate, FUN_10041db0).
    std::int32_t max_range_world{}; // +0x40, untruncated world units.
    bool held_fire_repeat{}; // +0x10: FUN_10040ff0 re-arms after cooldown while a trigger is held.
    float victim_heat{};     // +0x38, projectile +0x48: added to the victim's +0x94 on a hit.
    bool spawns_projectile{true}; // +0x14: FUN_10041510 takes a BTHG pool slot only when set.
    std::int32_t fire_sound{};    // +0x24: FUN_10040ff0 shot sound (0x10041362), played when positive.
};

// FUN_1003efc0 weapon record +0x28 from a hardpoint's MEK zone: zones 0..5 keep their
// index; the leg zones 6 and 7 become 1 and 3, so leg weapons use torso mounts.
// WeaponHardpoint::location is the decoder's {0,2,1,3,4,5,6,7} zone permutation.
[[nodiscard]] constexpr std::int32_t native_weapon_location(std::int32_t location) noexcept {
    constexpr std::int32_t zone[8]{0, 2, 1, 3, 4, 5, 6, 7};
    if (location < 0 || location >= 8) return 0;
    const auto z = zone[location];
    return z == 6 ? 1 : (z == 7 ? 3 : z);
}

struct WeaponHardpoint {
    std::int32_t weapon_id{0};
    std::int32_t location{0}; // 0=Head, 1=CT, 2=LT, 3=RT, 4=LA, 5=RA, 6=LL, 7=RL
    std::int32_t ammo_count{0};
    std::int32_t weapon_group{0}; // 1..5
    std::int32_t instance_id{}; // Original MEK item ID, retained for component criticals.
};

struct MechAmmoBinding {
    std::uint16_t instance_id{};
    std::int32_t weapon_instance_id{};
};

struct MechLoadout {
    std::int32_t tonnage{0};
    std::int32_t walk_mp{0};
    std::int32_t jump_jets{0};
    std::int32_t heat_sinks{0};
    std::int32_t engine_rating{0};
    // Armor per zone (11 BattleTech zones: HD, CT, CTR, LT, LTR, RT, RTR, LA, RA, LL, RL)
    std::array<std::int32_t, 11> armor{};
    // Internal structure points per zone (0=Head, 1=CT, 2=LT, 3=RT, 4=LA, 5=RA, 6=LL, 7=RL)
    std::array<std::int32_t, 8> internal_structure{};
    std::vector<WeaponHardpoint> weapons;
    // Native MEK order: HD, LT, CT, RT, LA, RA, LL, RL. These are component
    // instance IDs, not weapon catalog indices. Preserve repeated slots.
    std::array<std::array<std::uint16_t, 12>, 8> critical_slots{};
    std::array<std::uint16_t, 8> critical_slot_counts{};
    std::array<std::uint16_t, 8> critical_zone_flags{};
    std::vector<MechAmmoBinding> ammo_bindings;
    std::int16_t native_rating{}; // FUN_1003f830, copied to mover +0x150.
};

// Returns standard weapon catalog dictionary indexed by weapon ID (0..30 matching MW2.DLL)
const std::vector<WeaponDef>& get_standard_weapon_catalog();
const WeaponDef* find_weapon_by_id(std::size_t weapon_id);
const WeaponDef* find_weapon_by_name(std::string_view name);

// Decodes a 394..514 byte .MEK asset payload
MechLoadout decode_mek(std::span<const std::uint8_t> data);
// FUN_1003f830: lancemate rating from the raw MEK image (16-bit arithmetic).
std::int16_t native_mek_rating(std::span<const std::uint8_t> data);

} // namespace mech2
