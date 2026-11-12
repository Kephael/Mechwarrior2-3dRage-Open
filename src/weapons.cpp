#include "mech2/weapons.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <stdexcept>
#include <string_view>
#include <unordered_map>

namespace mech2 {

namespace {

std::int16_t s16_le(std::span<const std::uint8_t> data, std::size_t offset) {
    if (offset + 2 > data.size()) throw std::runtime_error("MEK buffer overrun reading int16");
    std::uint16_t val = static_cast<std::uint16_t>(data[offset]) |
                       (static_cast<std::uint16_t>(data[offset + 1]) << 8);
    return std::bit_cast<std::int16_t>(val);
}

std::int32_t s32_le(std::span<const std::uint8_t> data, std::size_t offset) {
    if (offset + 4 > data.size()) throw std::runtime_error("MEK buffer overrun reading int32");
    std::uint32_t val = static_cast<std::uint32_t>(data[offset]) |
                       (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
                       (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
                       (static_cast<std::uint32_t>(data[offset + 3]) << 24);
    return std::bit_cast<std::int32_t>(val);
}

bool iequals(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

// 88-byte WeaponDef table from MW2.DLL (VA 0x1018e9b8, file offset 0x81db8)
const std::vector<WeaponDef>& make_catalog() {
    static const std::vector<WeaponDef> catalog = {
        // 0: LRM 20 (LRM20)
        {"LRM 20", WeaponType::Missile, 2.000000000f, 0.600000024f, 2534.0f / 181.0f, 100.0f, 75, 210, 420, 1001, 6, 5.0f, 4, 3, 20, false, 0.0f, true, false, 4, 11, 905, 7500, 100100},
        // 1: LRM 15 (LRM15)
        {"LRM 15", WeaponType::Missile, 2.000000000f, 0.600000024f, 2172.0f / 181.0f, 100.0f, 75, 210, 420, 1001, 8, 3.5f, 2, 3, 15, false, 0.0f, true, false, 4, 22, 905, 7500, 100100},
        // 2: LRM 10 (LRM10)
        {"LRM 10", WeaponType::Missile, 2.000000000f, 0.800000012f, 1810.0f / 181.0f, 100.0f, 75, 210, 420, 1001, 12, 2.5f, 1, 3, 10, false, 0.0f, true, false, 4, 45, 905, 7500, 100100},
        // 3: LRM 5 (LRM5)
        {"LRM 5", WeaponType::Missile, 2.000000000f, 0.800000012f, 1448.0f / 181.0f, 100.0f, 75, 210, 420, 1001, 24, 1.0f, 1, 3, 5, false, 0.0f, true, false, 4, 45, 905, 7500, 100100},
        // 4: SRM 6 (SRM6)
        {"SRM 6", WeaponType::Missile, 3.000000000f, 1.340000033f, 1448.0f / 181.0f, 70.0f, 0, 90, 180, 496, 15, 1.5f, 1, 3, 6, false, 0.0f, false, false, 3, 60, 543, 0, 49686},
        // 5: SRM 4 (SRM4)
        {"SRM 4", WeaponType::Missile, 3.000000000f, 1.500000000f, 1267.0f / 181.0f, 70.0f, 0, 90, 180, 496, 25, 1.0f, 1, 3, 4, false, 0.0f, false, false, 3, 45, 543, 0, 49686},
        // 6: SRM 2 (SRM2)
        {"SRM 2", WeaponType::Missile, 3.000000000f, 2.000000000f, 1086.0f / 181.0f, 100.0f, 0, 90, 180, 496, 50, 0.5f, 1, 3, 2, false, 0.0f, false, false, 3, 45, 543, 0, 49686},
        // 7: Streak SRM 6 (SSRM6)
        {"Streak SRM 6", WeaponType::Missile, 3.000000000f, 1.333999991f, 1086.0f / 181.0f, 70.0f, 0, 90, 180, 496, 15, 3.0f, 2, 3, 6, true, 0.0f, true, false, 4, 45, 543, 25, 49686},
        // 8: Streak SRM 4 (SSRM4)
        {"Streak SRM 4", WeaponType::Missile, 3.000000000f, 1.500000000f, 1448.0f / 181.0f, 70.0f, 0, 90, 180, 496, 25, 2.0f, 1, 3, 4, true, 0.0f, true, false, 4, 45, 543, 25, 49686},
        // 9: Streak SRM 2 (SSRM2)
        {"Streak SRM 2", WeaponType::Missile, 3.000000000f, 2.000000000f, 1448.0f / 181.0f, 70.0f, 0, 90, 180, 496, 50, 1.0f, 1, 3, 2, true, 0.0f, true, false, 4, 45, 543, 25, 49686},
        // 10: Machine Gun (MGun)
        {"Machine Gun", WeaponType::Ballistic, 1.000000000f, 0.000000000f, 11.0f / 181.0f, 300.0f, 0, 60, 120, 175, 200, 0.25f, 1, 5, 1, true, 0.0f, false, false, 5, 11, 57, 0, 17500},
        // 11: Gauss Rifle (GAUSS)
        {"Gauss Rifle", WeaponType::Ballistic, 18.000000000f, 0.500000000f, 724.0f / 181.0f, 280.0f, 0, 600, 1200, 1820, 8, 12.0f, 6, 11, 1, false, 0.0f, false, false, 7, 90, 646, 0, 182000},
        // 12: LB 2-X AC (xAC2)
        {"LB 2-X AC", WeaponType::Ballistic, 3.000000000f, 0.500000000f, 45.0f / 181.0f, 240.0f, 0, 270, 540, 800, 45, 5.0f, 3, 11, 1, false, 0.0f, false, false, 5, 45, 331, 0, 80000},
        // 13: LB 5-X AC (xAC5)
        {"LB 5-X AC", WeaponType::Ballistic, 7.500000000f, 0.500000000f, 45.0f / 181.0f, 240.0f, 0, 230, 460, 700, 20, 7.0f, 4, 11, 1, false, 0.0f, false, false, 5, 45, 289, 0, 70000},
        // 14: LB 10-X AC (xAC10)
        {"LB 10-X AC", WeaponType::Ballistic, 15.000000000f, 1.000000000f, 45.0f / 181.0f, 240.0f, 0, 200, 400, 600, 10, 10.0f, 5, 11, 1, false, 0.0f, false, false, 5, 11, 247, 0, 60000},
        // 15: LB 20-X AC (xAC20)
        {"LB 20-X AC", WeaponType::Ballistic, 30.000000000f, 3.000000000f, 45.0f / 181.0f, 240.0f, 0, 150, 300, 450, 5, 12.0f, 9, 11, 1, false, 0.0f, false, false, 5, 11, 186, 0, 45000},
        // 16: Ultra AC/2 (uAC2)
        {"Ultra AC/2", WeaponType::Ballistic, 3.000000000f, 0.500000000f, 22.0f / 181.0f, 220.0f, 0, 230, 460, 700, 45, 5.0f, 2, 11, 1, false, 0.0f, false, false, 5, 11, 316, 0, 70000},
        // 17: Ultra AC/5 (uAC5)
        {"Ultra AC/5", WeaponType::Ballistic, 7.500000000f, 0.500000000f, 22.0f / 181.0f, 220.0f, 0, 200, 400, 600, 20, 7.0f, 3, 11, 1, false, 0.0f, false, false, 5, 11, 271, 0, 60000},
        // 18: Ultra AC/10 (uAC10)
        {"Ultra AC/10", WeaponType::Ballistic, 15.000000000f, 1.500000000f, 22.0f / 181.0f, 220.0f, 0, 170, 340, 500, 10, 10.0f, 4, 11, 1, false, 0.0f, false, false, 5, 11, 226, 0, 50000},
        // 19: Ultra AC/20 (uAC20)
        {"Ultra AC/20", WeaponType::Ballistic, 30.000000000f, 3.500000000f, 22.0f / 181.0f, 220.0f, 0, 130, 260, 400, 5, 12.0f, 8, 11, 1, false, 0.0f, false, false, 5, 11, 181, 0, 40000},
        // 20: Flamer (FLAMER)
        {"Flamer", WeaponType::Energy, 20.000000000f, 12.000000000f, 90.0f / 181.0f, 80.0f, 10, 270, 540, 800, 8, 0.5f, 1, -1, 1, false, 0.0f, false, false, 7, 181, 181, 1000, 80000},
        // 21: PPC (PPC / ER PPC)
        {"PPC", WeaponType::Energy, 17.000000000f, 12.500000000f, 452.0f / 181.0f, 70.0f, 0, 400, 800, 1200, 0, 6.0f, 2, 6, 1, false, 0.0f, false, false, 6, 22, 1705, 0, 120000},
        // 22: Large Laser (LLASER / ER Large Laser)
        {"Large Laser", WeaponType::Energy, 8.000000000f, 6.000000000f, 108.0f / 181.0f, 280.0f, 0, 340, 680, 1019, 0, 4.0f, 1, 0, 1, false, 0.0f, false, false, 0, 60, 362, 0, 101920},
        // 23: Medium Laser (MLASER / ER Medium Laser)
        {"Medium Laser", WeaponType::Energy, 5.000000000f, 2.500000000f, 90.0f / 181.0f, 280.0f, 0, 170, 340, 509, 0, 1.0f, 1, 1, 1, false, 0.0f, false, false, 1, 60, 181, 0, 50960},
        // 24: Small Laser (SLASER / ER Small Laser)
        {"Small Laser", WeaponType::Energy, 3.000000000f, 1.000000000f, 72.0f / 181.0f, 280.0f, 0, 85, 170, 254, 0, 0.5f, 1, 2, 1, false, 0.0f, false, false, 2, 60, 90, 0, 25480},
        // 25: Large Pulse Laser (LPLAS)
        {"Large Pulse Laser", WeaponType::Energy, 4.000000000f, 3.500000000f, 45.0f / 181.0f, 280.0f, 0, 270, 540, 815, 0, 6.0f, 2, 0, 2, false, 0.0f, false, false, 0, 60, 289, 0, 81536},
        // 26: Medium Pulse Laser (MPLAS)
        {"Medium Pulse Laser", WeaponType::Energy, 2.000000000f, 1.500000000f, 36.0f / 181.0f, 280.0f, 0, 135, 270, 407, 0, 2.0f, 1, 1, 2, false, 0.0f, false, false, 1, 11, 144, 0, 40768},
        // 27: Small Pulse Laser (SPLAS)
        {"Small Pulse Laser", WeaponType::Energy, 1.000000000f, 0.500000000f, 18.0f / 181.0f, 280.0f, 0, 70, 140, 203, 0, 1.0f, 1, 2, 2, false, 0.0f, false, false, 2, 11, 72, 0, 20384},
        // 28: Narc (NARC)
        {"Narc", WeaponType::Missile, 0.000000000f, 4.000000000f, 2534.0f / 181.0f, 80.0f, 0, 670, 1340, 2000, 0, 2.0f, 1, 8, 1, true, 0.0f, true, false, 3, 45, 1448, 0, 200000},
        // 29: AMS (AMS)
        {"AMS", WeaponType::Ballistic, 1.000000000f, 0.000000000f, 11.0f / 181.0f, 600.0f, 0, 30, 60, 100, 24, 0.5f, 1, 5, 1, true, 0.0f, false, false, 5, 5, 271, 0, 10000},
        // 30: Nuclear Device (NUKE)
        {"Nuclear Device", WeaponType::Ballistic, 100.000000000f, 0.000000000f, 36200.0f / 181.0f, 0.0f, 0, 670, 1340, 2000, 1, 0.0f, 1, 22, 1, false, 0.0f, false, false, 22, 181, 5430, 0, 200000},
    };
    return catalog;
}

// Catalog +0x10 is nonzero for MGun, autocannons, lasers, pulse lasers, AMS and NUKE;
// +0x38 victim heat is 3.5 for the PPC only.
const std::vector<WeaponDef>& make_flagged_catalog() {
    static const std::vector<WeaponDef> catalog = [] {
        auto result = make_catalog();
        for (const std::size_t i : {10, 12, 13, 14, 15, 16, 17, 18, 19, 22, 23, 24, 25, 26, 27, 29, 30})
            result[i].held_fire_repeat = true;
        result[21].victim_heat = 3.5f;
        result[20].spawns_projectile = false; // Catalog +0x14 is zero only for the Flamer. // Catalog +0x38 is zero for every other entry.
        // Catalog +0x24 shot sounds, in catalog order.
        constexpr std::int32_t sounds[31]{189, 189, 189, 189, 258, 258, 258, 189, 189, 189, 226, 218, 1, 1, 1, 1,
            187, 187, 187, 187, 227, 227, 199, 228, 243, 277, 234, 278, 189, 1, 189};
        for (std::size_t i = 0; i < result.size() && i < 31; ++i) result[i].fire_sound = sounds[i];
        return result;
    }();
    return catalog;
}

struct WeaponAlias {
    std::string_view alias;
    std::size_t index;
};

constexpr WeaponAlias kAliases[] = {
    {"LRM20", 0}, {"LRM 20", 0},
    {"LRM15", 1}, {"LRM 15", 1},
    {"LRM10", 2}, {"LRM 10", 2},
    {"LRM5", 3},  {"LRM 5", 3},
    {"SRM6", 4},  {"SRM 6", 4},
    {"SRM4", 5},  {"SRM 4", 5},
    {"SRM2", 6},  {"SRM 2", 6},
    {"SSRM6", 7}, {"Streak SRM 6", 7}, {"Streak SRM6", 7},
    {"SSRM4", 8}, {"Streak SRM 4", 8}, {"Streak SRM4", 8},
    {"SSRM2", 9}, {"Streak SRM 2", 9}, {"Streak SRM2", 9},
    {"MGun", 10}, {"Machine Gun", 10}, {"MG", 10},
    {"GAUSS", 11}, {"Gauss Rifle", 11}, {"Gauss", 11},
    {"xAC2", 12}, {"LB 2-X AC", 12}, {"LBX2", 12}, {"LB 2-X", 12},
    {"xAC5", 13}, {"LB 5-X AC", 13}, {"LBX5", 13}, {"LB 5-X", 13},
    {"xAC10", 14}, {"LB 10-X AC", 14}, {"LBX10", 14}, {"LB 10-X", 14},
    {"xAC20", 15}, {"LB 20-X AC", 15}, {"LBX20", 15}, {"LB 20-X", 15},
    {"uAC2", 16}, {"Ultra AC/2", 16}, {"UAC2", 16}, {"Ultra AC 2", 16},
    {"uAC5", 17}, {"Ultra AC/5", 17}, {"UAC5", 17}, {"Ultra AC 5", 17},
    {"uAC10", 18}, {"Ultra AC/10", 18}, {"UAC10", 18}, {"Ultra AC 10", 18},
    {"uAC20", 19}, {"Ultra AC/20", 19}, {"UAC20", 19}, {"Ultra AC 20", 19},
    {"FLAMER", 20}, {"Flamer", 20},
    {"PPC", 21}, {"ER PPC", 21}, {"ERPPC", 21},
    {"LLASER", 22}, {"Large Laser", 22}, {"ER Large Laser", 22}, {"ERLL", 22}, {"LLas", 22},
    {"MLASER", 23}, {"Medium Laser", 23}, {"ER Medium Laser", 23}, {"ERML", 23}, {"MLas", 23},
    {"SLASER", 24}, {"Small Laser", 24}, {"ER Small Laser", 24}, {"ERSL", 24}, {"SLas", 24},
    {"LPLAS", 25}, {"Large Pulse Laser", 25}, {"LPL", 25}, {"Large Pulse", 25},
    {"MPLAS", 26}, {"Medium Pulse Laser", 26}, {"MPL", 26}, {"Medium Pulse", 26},
    {"SPLAS", 27}, {"Small Pulse Laser", 27}, {"SPL", 27}, {"Small Pulse", 27},
    {"NARC", 28}, {"Narc", 28}, {"Narc Missile Beacon", 28},
    {"AMS", 29}, {"Anti-Missile System", 29}, {"Anti Missile", 29},
    {"NUKE", 30}, {"Nuclear Device", 30}, {"Nuke", 30},
};

} // namespace

const std::vector<WeaponDef>& get_standard_weapon_catalog() {
    return make_flagged_catalog();
}

const WeaponDef* find_weapon_by_id(std::size_t weapon_id) {
    if (weapon_id >= 100) {
        weapon_id /= 100;
    }
    const auto& catalog = get_standard_weapon_catalog();
    if (weapon_id < catalog.size()) {
        return &catalog[weapon_id];
    }
    return nullptr;
}

const WeaponDef* find_weapon_by_name(std::string_view name) {
    const auto& catalog = get_standard_weapon_catalog();

    // Check direct catalog entries first
    for (const auto& entry : catalog) {
        if (iequals(entry.name, name)) {
            return &entry;
        }
    }

    // Check alias table
    for (const auto& a : kAliases) {
        if (iequals(a.alias, name)) {
            return &catalog[a.index];
        }
    }

    return nullptr;
}

std::int16_t native_mek_rating(std::span<const std::uint8_t> data) {
    // DAT_1018e258: rating per catalog index (weapon record ID / 100).
    static constexpr std::array<std::int16_t, 31> kWeaponValue{183, 137, 91, 46, 51, 34, 17, 74, 49, 25, 2, 228,
        42, 82, 123, 157, 74, 144, 247, 329, 4, 228, 166, 51, 21, 177, 74, 16, 50, 40, 0};
    // Stack table: critical item IDs above each threshold, with a multiplier.
    struct Band { std::int16_t threshold, multiplier, count; };
    std::array<Band, 23> bands{{{5000, 1, 0}, {5050, 1, 0}, {5100, -60, 0}, {5150, -60, 0}, {5200, -50, 0},
        {5250, 1, 0}, {5300, 1, 0}, {5350, 1, 0}, {5400, 1, 0}, {5450, 1, 0}, {5500, 1, 0}, {5550, 1, 0},
        {5600, 1, 0}, {5650, 1, 0}, {5700, 2, 0}, {5750, 0, 0}, {5800, 2, 0}, {5850, 3, 0}, {5900, 2, 0},
        {6000, 1, 0}, {7000, 1, 0}, {8000, 0, 0}, {9000, 0, 0}}};
    if (data.size() < 24 + 8 * 40) return 0;
    // Reads past the end are 0: decode_mek checks the counts first, but this is public.
    const auto u16 = [&](std::size_t o) {
        return o + 2 <= data.size() ? static_cast<std::uint16_t>(data[o] | data[o + 1] << 8) : std::uint16_t{0};
    };
    const auto f32 = [&](std::size_t o) {
        if (o + 4 > data.size()) return 0.0f;
        return std::bit_cast<float>(static_cast<std::uint32_t>(data[o] | data[o + 1] << 8 | data[o + 2] << 16) |
            static_cast<std::uint32_t>(data[o + 3]) << 24);
    };
    // The zone armor and structure words are integers, but FLD reads them as
    // floats: their denormal values truncate to zero.
    const auto ftol = [](float v) { return static_cast<std::int32_t>(v); };
    const auto base = static_cast<std::int16_t>(u16(0));
    std::int16_t rating = base;
    std::int32_t classified = 0;
    std::int32_t armor = 0;
    for (std::size_t zone = 0; zone < 8; ++zone) {
        const std::size_t record = 24 + zone * 40;
        const auto count = static_cast<std::int16_t>(u16(record + 0x24));
        if (count > 0) {
            armor += ftol(f32(record + 4) + f32(record)) * count;
            for (std::int16_t slot = 0; slot < count; ++slot) {
                const auto id = u16(record + 0xc + 2 * static_cast<std::size_t>(slot));
                for (std::size_t k = bands.size(); k-- > 0;)
                    if (bands[k].threshold < id) { ++bands[k].count; ++classified; break; }
            }
        }
        // The counters are cumulative, but every zone re-adds them (bands 21 and 22 are skipped).
        for (std::size_t k = 21; k-- > 0;) {
            const auto& band = bands[k];
            if (band.count == 0) continue;
            if (band.multiplier < 0) rating = static_cast<std::int16_t>(rating - band.multiplier * band.count);
            else rating = static_cast<std::int16_t>(rating + band.multiplier * band.count * base);
        }
        rating = static_cast<std::int16_t>(rating + (bands[21].count != 0 ? classified * 2 : classified));
        rating = static_cast<std::int16_t>(rating + armor + ftol(f32(record + 8)));
    }
    const auto weapons = static_cast<std::int32_t>(data[16] | data[17] << 8 | data[18] << 16 |
        static_cast<std::uint32_t>(data[19]) << 24);
    for (std::int32_t w = 0; w < weapons && w < 10; ++w) {
        const std::size_t record = 344 + static_cast<std::size_t>(w) * 8;
        if (record + 4 > data.size()) break;
        const auto id = static_cast<std::int32_t>(data[record] | data[record + 1] << 8 | data[record + 2] << 16 |
            static_cast<std::uint32_t>(data[record + 3]) << 24) / 100;
        if (id >= 0 && static_cast<std::size_t>(id) < kWeaponValue.size())
            rating = static_cast<std::int16_t>(rating + kWeaponValue[static_cast<std::size_t>(id)]);
    }
    return rating;
}

MechLoadout decode_mek(std::span<const std::uint8_t> data) {
    if (data.size() < 24) {
        throw std::runtime_error("MEK payload too small for header");
    }

    MechLoadout loadout;
    loadout.tonnage = s32_le(data, 0);
    loadout.walk_mp = s32_le(data, 4);
    loadout.jump_jets = s32_le(data, 8);
    loadout.heat_sinks = s32_le(data, 12);

    // Header +16 and +20 are the weapon and ammo pair counts (FUN_1003efc0), not a rating.
    loadout.engine_rating = (loadout.walk_mp > 0 && loadout.tonnage > 0)
                                ? (loadout.tonnage * loadout.walk_mp) : 0;

    // If the 8 40-byte zone records are present (offsets 24..343 = 320 bytes)
    if (data.size() >= 344) {
        // Sequential zone records in MEK:
        // Zone 0: Head
        // Zone 1: Left Torso
        // Zone 2: Center Torso
        // Zone 3: Right Torso
        // Zone 4: Left Arm
        // Zone 5: Right Arm
        // Zone 6: Left Leg
        // Zone 7: Right Leg

        // 11 BattleTech armor zones:
        // 0=HD, 1=CT, 2=CTR, 3=LT, 4=LTR, 5=RT, 6=RTR, 7=LA, 8=RA, 9=LL, 10=RL
        loadout.armor[0] = s32_le(data, 24 + 0 * 40);       // HD front
        loadout.armor[1] = s32_le(data, 24 + 2 * 40);       // CT front
        loadout.armor[2] = s32_le(data, 24 + 2 * 40 + 4);   // CT rear
        loadout.armor[3] = s32_le(data, 24 + 1 * 40);       // LT front
        loadout.armor[4] = s32_le(data, 24 + 1 * 40 + 4);   // LT rear
        loadout.armor[5] = s32_le(data, 24 + 3 * 40);       // RT front
        loadout.armor[6] = s32_le(data, 24 + 3 * 40 + 4);   // RT rear
        loadout.armor[7] = s32_le(data, 24 + 4 * 40);       // LA
        loadout.armor[8] = s32_le(data, 24 + 5 * 40);       // RA
        loadout.armor[9] = s32_le(data, 24 + 6 * 40);       // LL
        loadout.armor[10] = s32_le(data, 24 + 7 * 40);      // RL

        // 8 Internal structure zones:
        // 0=HD, 1=CT, 2=LT, 3=RT, 4=LA, 5=RA, 6=LL, 7=RL
        loadout.internal_structure[0] = s32_le(data, 24 + 0 * 40 + 8); // HD
        loadout.internal_structure[1] = s32_le(data, 24 + 2 * 40 + 8); // CT
        loadout.internal_structure[2] = s32_le(data, 24 + 1 * 40 + 8); // LT
        loadout.internal_structure[3] = s32_le(data, 24 + 3 * 40 + 8); // RT
        loadout.internal_structure[4] = s32_le(data, 24 + 4 * 40 + 8); // LA
        loadout.internal_structure[5] = s32_le(data, 24 + 5 * 40 + 8); // RA
        loadout.internal_structure[6] = s32_le(data, 24 + 6 * 40 + 8); // LL
        loadout.internal_structure[7] = s32_le(data, 24 + 7 * 40 + 8); // RL

        // Map zone index (0..7) to BattleTech hardpoint location (0=HD, 1=CT, 2=LT, 3=RT, 4=LA, 5=RA, 6=LL, 7=RL)
        constexpr std::int32_t kZoneToLocation[8] = {0, 2, 1, 3, 4, 5, 6, 7};
        std::unordered_map<std::int32_t, std::int32_t> item_location;

        for (std::size_t z = 0; z < 8; ++z) {
            const auto count = s16_le(data, 24 + z * 40 + 36);
            if (count < 0 || count > 12)
                throw std::runtime_error("MEK critical slot count exceeds zone capacity");
            loadout.critical_slot_counts[z] = static_cast<std::uint16_t>(count);
            loadout.critical_zone_flags[z] = static_cast<std::uint16_t>(s16_le(data, 24 + z * 40 + 38));
            const std::size_t zo = 24 + z * 40 + 12;
            for (std::size_t s = 0; s < 12; ++s) {
                std::int16_t slot = s16_le(data, zo + s * 2);
                loadout.critical_slots[z][s] = static_cast<std::uint16_t>(slot);
                if (slot > 0) {
                    item_location.try_emplace(static_cast<std::int32_t>(slot), kZoneToLocation[z]);
                }
            }
        }

        // FUN_1003efc0 (0x1003f3ca..): header +16 counts the weapon pairs [item, location] at
        // 344 (records beyond ten are dropped: 0x1003f197), and header +20 counts the ammo
        // pairs [bin id, weapon item] that follow them. A weapon pair's location is stored as
        // the record's +0x28 when it is not negative; -1 derives it from the zone whose
        // critical slots hold the item (0x1003f5f0: the zone index, legs 6/7 to 1/3). A bin
        // binds to every weapon whose item equals its second word, up to 25 bins in all
        // (0x1003f4d8). Pairs past the end of the data are not read.
        const auto header_weapons = s32_le(data, 16);
        const auto weapon_count = static_cast<std::size_t>(std::clamp(header_weapons, 0, 10));
        const auto ammo_count = static_cast<std::size_t>(std::max(s32_le(data, 20), 0));
        const auto pair_at = [&](std::size_t index, std::int32_t& first, std::int32_t& second) {
            const std::size_t pos = 344 + index * 8;
            if (pos + 8 > data.size()) return false;
            first = s32_le(data, pos);
            second = s32_le(data, pos + 4);
            return true;
        };
        // Native record +0x28 codes are 0 HD, 1 LT, 2 CT, 3 RT, 4 LA, 5 RA; WeaponHardpoint
        // numbers the torsos the other way round, and native_weapon_location maps back.
        constexpr std::int32_t kNativeToLocation[8] = {0, 2, 1, 3, 4, 5, 6, 7};
        std::size_t bins = 0;
        for (std::size_t w = 0; w < weapon_count; ++w) {
            std::int32_t item_id = 0, native_location = -1;
            if (!pair_at(w, item_id, native_location)) break;
            WeaponHardpoint hp;
            hp.instance_id = item_id;
            hp.weapon_id = item_id / 100; // 0x1003f3f7: items 1..99 are catalog 0.
            if (hp.weapon_id < 0 || static_cast<std::size_t>(hp.weapon_id) >= get_standard_weapon_catalog().size())
                continue; // Malformed data: no catalog record to index (a guard, not original behavior).
            if (native_location >= 0 && native_location < 8) {
                hp.location = kNativeToLocation[native_location];
            } else {
                auto loc_it = item_location.find(item_id);
                hp.location = (loc_it != item_location.end()) ? loc_it->second : 1;
            }
            std::int32_t bound = 0;
            for (std::size_t a = 0; a < ammo_count && bins < 25; ++a) {
                std::int32_t bin_id = 0, target = 0;
                if (!pair_at(weapon_count + a, bin_id, target)) break;
                if (target != item_id) continue;
                ++bins;
                ++bound;
                loadout.ammo_bindings.push_back({static_cast<std::uint16_t>(bin_id), target});
            }
            const auto* def = find_weapon_by_id(static_cast<std::size_t>(hp.weapon_id));
            if (def && def->ammo_per_ton > 0) hp.ammo_count = bound * def->ammo_per_ton;
            // MEK has no group field: FUN_1003efc0 starts every record in native group 0
            // (Simulation tracks those). This legacy HUD/script grouping is an adapter.
            hp.weapon_group = 1;
            loadout.weapons.push_back(hp);
        }
    }

    loadout.native_rating = native_mek_rating(data);
    return loadout;
}

} // namespace mech2
