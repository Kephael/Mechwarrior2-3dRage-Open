#include "mech2/weapons.hpp"
#include <algorithm>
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
        {"LRM 20", WeaponType::Missile, 2.0f, 0.60f, 5.0f, 100.0f, 75, 210, 420, 1001, 6, 5.0f, 4, 3, 20, false, 0.0f, true, false},
        // 1: LRM 15 (LRM15)
        {"LRM 15", WeaponType::Missile, 2.0f, 0.60f, 5.0f, 100.0f, 75, 210, 420, 1001, 8, 3.5f, 2, 3, 15, false, 0.0f, true, false},
        // 2: LRM 10 (LRM10)
        {"LRM 10", WeaponType::Missile, 2.0f, 0.80f, 5.0f, 100.0f, 75, 210, 420, 1001, 12, 2.5f, 1, 3, 10, false, 0.0f, true, false},
        // 3: LRM 5 (LRM5)
        {"LRM 5", WeaponType::Missile, 2.0f, 0.80f, 5.0f, 100.0f, 75, 210, 420, 1001, 24, 1.0f, 1, 3, 5, false, 0.0f, true, false},
        // 4: SRM 6 (SRM6)
        {"SRM 6", WeaponType::Missile, 3.0f, 1.34f, 3.0f, 70.0f, 0, 90, 180, 496, 15, 1.5f, 1, 3, 6, false, 0.0f, false, false},
        // 5: SRM 4 (SRM4)
        {"SRM 4", WeaponType::Missile, 3.0f, 1.50f, 3.0f, 70.0f, 0, 90, 180, 496, 25, 1.0f, 1, 3, 4, false, 0.0f, false, false},
        // 6: SRM 2 (SRM2)
        {"SRM 2", WeaponType::Missile, 3.0f, 2.00f, 3.0f, 100.0f, 0, 90, 180, 496, 50, 0.5f, 1, 3, 2, false, 0.0f, false, false},
        // 7: Streak SRM 6 (SSRM6)
        {"Streak SRM 6", WeaponType::Missile, 3.0f, 1.33f, 3.0f, 70.0f, 0, 90, 180, 496, 15, 3.0f, 2, 3, 6, false, 0.0f, true, true},
        // 8: Streak SRM 4 (SSRM4)
        {"Streak SRM 4", WeaponType::Missile, 3.0f, 1.50f, 3.0f, 70.0f, 0, 90, 180, 496, 25, 2.0f, 1, 3, 4, false, 0.0f, true, true},
        // 9: Streak SRM 2 (SSRM2)
        {"Streak SRM 2", WeaponType::Missile, 3.0f, 2.00f, 3.0f, 70.0f, 0, 90, 180, 496, 50, 1.0f, 1, 3, 2, false, 0.0f, true, true},
        // 10: Machine Gun (MGun)
        {"Machine Gun", WeaponType::Ballistic, 1.0f, 0.00f, 0.315f, 300.0f, 0, 60, 120, 175, 200, 0.25f, 1, 5, 1, true, 0.0f, false, false},
        // 11: Gauss Rifle (GAUSS)
        {"Gauss Rifle", WeaponType::Ballistic, 18.0f, 0.50f, 3.569f, 280.0f, 0, 600, 1200, 1820, 8, 12.0f, 6, 11, 1, false, 0.0f, false, false},
        // 12: LB 2-X AC (xAC2)
        {"LB 2-X AC", WeaponType::Ballistic, 3.0f, 0.50f, 1.829f, 240.0f, 0, 270, 540, 800, 45, 5.0f, 3, 11, 1, true, 0.0f, false, false},
        // 13: LB 5-X AC (xAC5)
        {"LB 5-X AC", WeaponType::Ballistic, 7.5f, 0.50f, 1.597f, 240.0f, 0, 230, 460, 700, 20, 7.0f, 4, 11, 1, true, 0.0f, false, false},
        // 14: LB 10-X AC (xAC10)
        {"LB 10-X AC", WeaponType::Ballistic, 15.0f, 1.00f, 1.365f, 240.0f, 0, 200, 400, 600, 10, 10.0f, 5, 11, 1, true, 0.0f, false, false},
        // 15: LB 20-X AC (xAC20)
        {"LB 20-X AC", WeaponType::Ballistic, 30.0f, 3.00f, 1.028f, 240.0f, 0, 150, 300, 450, 5, 12.0f, 9, 11, 1, true, 0.0f, false, false},
        // 16: Ultra AC/2 (uAC2)
        {"Ultra AC/2", WeaponType::Ballistic, 3.0f, 0.50f, 1.746f, 220.0f, 0, 230, 460, 700, 45, 5.0f, 2, 11, 1, true, 0.0f, false, false},
        // 17: Ultra AC/5 (uAC5)
        {"Ultra AC/5", WeaponType::Ballistic, 7.5f, 0.50f, 1.497f, 220.0f, 0, 200, 400, 600, 20, 7.0f, 3, 11, 1, true, 0.0f, false, false},
        // 18: Ultra AC/10 (uAC10)
        {"Ultra AC/10", WeaponType::Ballistic, 15.0f, 1.50f, 1.249f, 220.0f, 0, 170, 340, 500, 10, 10.0f, 4, 11, 1, true, 0.0f, false, false},
        // 19: Ultra AC/20 (uAC20)
        {"Ultra AC/20", WeaponType::Ballistic, 30.0f, 3.50f, 1.000f, 220.0f, 0, 130, 260, 400, 5, 12.0f, 8, 11, 1, true, 0.0f, false, false},
        // 20: Flamer (FLAMER)
        {"Flamer", WeaponType::Energy, 20.0f, 12.00f, 1.000f, 80.0f, 10, 270, 540, 800, 8, 0.5f, 1, -1, 1, false, 1.000f, false, false},
        // 21: PPC (PPC / ER PPC)
        {"PPC", WeaponType::Energy, 17.0f, 12.50f, 3.5f, 70.0f, 0, 400, 800, 1200, 0, 6.0f, 2, 6, 1, false, 0.0f, false, false},
        // 22: Large Laser (LLASER / ER Large Laser)
        {"Large Laser", WeaponType::Energy, 8.0f, 6.00f, 2.000f, 280.0f, 0, 340, 680, 1019, 0, 4.0f, 1, 0, 1, false, 0.331f, false, false},
        // 23: Medium Laser (MLASER / ER Medium Laser)
        {"Medium Laser", WeaponType::Energy, 5.0f, 2.50f, 1.000f, 280.0f, 0, 170, 340, 509, 0, 1.0f, 1, 1, 1, false, 0.331f, false, false},
        // 24: Small Laser (SLASER / ER Small Laser)
        {"Small Laser", WeaponType::Energy, 3.0f, 1.00f, 0.497f, 280.0f, 0, 85, 170, 254, 0, 0.5f, 1, 2, 1, false, 0.331f, false, false},
        // 25: Large Pulse Laser (LPLAS)
        {"Large Pulse Laser", WeaponType::Energy, 4.0f, 3.50f, 1.597f, 280.0f, 0, 270, 540, 815, 0, 6.0f, 2, 0, 2, false, 0.331f, false, false},
        // 26: Medium Pulse Laser (MPLAS)
        {"Medium Pulse Laser", WeaponType::Energy, 2.0f, 1.50f, 0.796f, 280.0f, 0, 135, 270, 407, 0, 2.0f, 1, 1, 2, false, 0.061f, false, false},
        // 27: Small Pulse Laser (SPLAS)
        {"Small Pulse Laser", WeaponType::Energy, 1.0f, 0.50f, 0.398f, 280.0f, 0, 70, 140, 203, 0, 1.0f, 1, 2, 2, false, 0.061f, false, false},
        // 28: Narc (NARC)
        {"Narc", WeaponType::Missile, 0.0f, 4.00f, 8.000f, 80.0f, 0, 670, 1340, 2000, 0, 2.0f, 1, 8, 1, false, 0.0f, true, false},
        // 29: AMS (AMS)
        {"AMS", WeaponType::Ballistic, 1.0f, 0.00f, 1.497f, 600.0f, 0, 30, 60, 100, 24, 0.5f, 1, 5, 1, false, 0.0f, false, false},
        // 30: Nuclear Device (NUKE)
        {"Nuclear Device", WeaponType::Ballistic, 100.0f, 0.00f, 30.0f, 0.0f, 0, 670, 1340, 2000, 1, 0.0f, 1, 22, 1, false, 0.0f, false, false},
    };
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
    return make_catalog();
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

MechLoadout decode_mek(std::span<const std::uint8_t> data) {
    if (data.size() < 24) {
        throw std::runtime_error("MEK payload too small for header");
    }

    MechLoadout loadout;
    loadout.tonnage = s32_le(data, 0);
    loadout.walk_mp = s32_le(data, 4);
    loadout.jump_jets = s32_le(data, 8);
    loadout.heat_sinks = s32_le(data, 12);

    // True engine rating is tonnage * walk_mp (or engine rating factor if walk_mp == 0)
    loadout.engine_rating = (loadout.walk_mp > 0 && loadout.tonnage > 0)
                                ? (loadout.tonnage * loadout.walk_mp)
                                : s32_le(data, 16);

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

        // Binding table at offset 344+
        // Pairs of int32: [item_id, target_id]
        // target_id == -1: equipped weapon instance
        // target_id != -1: ammo bin linked to weapon instance target_id
        std::vector<std::int32_t> equipped_weapons;
        std::unordered_map<std::int32_t, std::int32_t> ammo_bins; // target weapon instance -> bin count

        for (std::size_t pos = 344; pos + 8 <= data.size(); pos += 8) {
            std::int32_t item_id = s32_le(data, pos);
            std::int32_t target = s32_le(data, pos + 4);

            bool is_weap = (item_id >= 0 && item_id <= 30) || (item_id >= 100 && item_id <= 4999);
            bool is_ammo = (item_id >= 10000 && item_id <= 19999);
            if (!is_weap && !is_ammo) {
                break;
            }

            if (target == -1) {
                if (!is_weap) break;
                equipped_weapons.push_back(item_id);
            } else {
                bool is_valid_tgt = (target >= 0 && target <= 30) || (target >= 100 && target <= 4999);
                if (!is_valid_tgt) break;
                ammo_bins[target] += 1;
                if (is_ammo)
                    loadout.ammo_bindings.push_back({static_cast<std::uint16_t>(item_id), target});
            }
        }

        for (std::int32_t item_id : equipped_weapons) {
            WeaponHardpoint hp;
            hp.instance_id = item_id;
            hp.weapon_id = (item_id >= 100) ? (item_id / 100) : 0;
            auto loc_it = item_location.find(item_id);
            hp.location = (loc_it != item_location.end()) ? loc_it->second : 1;

            const auto* def = find_weapon_by_id(static_cast<std::size_t>(hp.weapon_id));
            if (def && def->ammo_per_ton > 0) {
                auto ammo_it = ammo_bins.find(item_id);
                if (ammo_it != ammo_bins.end()) {
                    hp.ammo_count = ammo_it->second * def->ammo_per_ton;
                }
            }
            hp.weapon_group = 1;
            loadout.weapons.push_back(hp);
        }
    }

    return loadout;
}

} // namespace mech2
