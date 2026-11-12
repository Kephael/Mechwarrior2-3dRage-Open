#include "mech2/shell_mechlab.hpp"

#include "mech2/assets.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>

namespace mech2 {
namespace {

// 0x10081930: {rating, mass, manufacturer}.
constexpr std::array<MechLabEngine, 79> kEngines{{
    {10, 50, "Omni"}, {15, 50, "GM"}, {20, 50, "Pitban"}, {25, 50, "Omni"}, {30, 100, "Nissan"},
    {35, 100, "VOX"}, {40, 100, "GM"}, {45, 100, "GM"}, {50, 150, "DAV"}, {55, 150, "VOX"},
    {60, 150, "Leenex"}, {65, 200, "Nissan"}, {70, 200, "Omni"}, {75, 200, "GM"}, {80, 250, "VOX"},
    {85, 250, "DAV"}, {90, 300, "DAV"}, {95, 300, "Nissan"}, {100, 300, "Hermes"}, {105, 350, "DAV"},
    {110, 350, "GM"}, {115, 400, "GM"}, {120, 400, "GM"}, {125, 400, "Vlar"}, {130, 450, "Magna"},
    {135, 450, "Hermes"}, {140, 500, "Leenex"}, {145, 500, "Omni"}, {150, 550, "GM"}, {155, 550, "GM"},
    {160, 600, "LTV"}, {165, 600, "VOX"}, {170, 600, "DAV"}, {175, 700, "Omni"}, {180, 700, "GM"},
    {185, 750, "GM"}, {190, 750, "DAV"}, {195, 800, "Nissan"}, {200, 850, "Nissan"}, {205, 850, "Vlar"},
    {210, 900, "GM"}, {215, 850, "Core Tex"}, {220, 1000, "DAV"}, {225, 1000, "VOX"}, {230, 1050, "Leenex"},
    {235, 1100, "GM"}, {240, 1150, "Pitban"}, {245, 1200, "Magna"}, {250, 1250, "Magna"}, {255, 1300, "Strand"},
    {260, 1350, "Magna"}, {265, 1400, "Vlar"}, {270, 1450, "GM"}, {275, 1550, "Core Tex"}, {280, 1600, "VOX"},
    {285, 1650, "Pitban"}, {290, 1750, "Omni"}, {295, 1800, "GM"}, {300, 1900, "Vlar"}, {305, 1950, "GM"},
    {310, 2050, "Magna"}, {315, 2150, "GM"}, {320, 2250, "Pitban"}, {325, 2350, "VOX"}, {330, 2400, "VOX"},
    {335, 2550, "Leenex"}, {340, 2700, "VOX"}, {345, 2850, "Vlar"}, {350, 2950, "Magna"}, {355, 3150, "LTV"},
    {360, 3300, "Hermes"}, {365, 3450, "Hermes"}, {370, 3650, "Magna"}, {375, 3850, "GM"}, {380, 4100, "GM"},
    {385, 4350, "LTV"}, {390, 4600, "Magna"}, {395, 4900, "Hermes"}, {400, 5250, "LTV"},
}};
// 0x100806c8: internal structure by (tons - 10) / 5: {centre torso, side torso, arm, leg}.
constexpr std::array<std::array<std::int32_t, 4>, 19> kInternal{{
    {4, 3, 1, 2}, {5, 4, 2, 3}, {6, 5, 3, 4}, {8, 6, 4, 6}, {10, 7, 5, 7}, {11, 8, 6, 8},
    {12, 10, 6, 10}, {14, 11, 7, 11}, {16, 12, 8, 12}, {18, 13, 9, 13}, {20, 14, 10, 14}, {21, 15, 10, 15},
    {22, 15, 11, 15}, {23, 16, 12, 16}, {25, 17, 13, 17}, {27, 18, 14, 18}, {29, 19, 15, 19}, {30, 20, 16, 20},
    {31, 21, 17, 21},
}};

// 0x10081e90 (stride 0x28): {heat, damage (negative: per missile), +8, +0xc, +0x10, range, mass,
// criticals, rounds per ton, name}.
constexpr std::array<MechLabWeapon, 31> kWeapons{{
    {6, -1, -1, 7, 14, 1000, 500, 4, 6, "LRM 20"},
    {5, -1, -1, 7, 14, 1000, 350, 2, 8, "LRM 15"},
    {4, -1, -1, 7, 14, 1000, 250, 1, 12, "LRM 10"},
    {2, -1, -1, 7, 14, 1000, 100, 1, 24, "LRM 5"},
    {4, -2, -1, 3, 6, 497, 150, 1, 15, "SRM 6"},
    {3, -2, -1, 3, 6, 497, 100, 1, 25, "SRM 4"},
    {2, -2, -1, 3, 6, 497, 50, 1, 50, "SRM 2"},
    {4, -2, -1, 4, 8, 497, 300, 2, 15, "Streak SRM-6"},
    {3, -2, -1, 4, 8, 497, 200, 1, 25, "Streak SRM-4"},
    {2, -2, -1, 4, 8, 497, 100, 1, 50, "Streak SRM-2"},
    {0, 2, -1, 1, 2, 175, 25, 1, 200, "Machine Gun"},
    {1, 15, 2, 7, 15, 1820, 1200, 6, 8, "Gauss Rifle"},
    {1, 2, 4, 10, 20, 800, 500, 3, 45, "LB 2-X AC"},
    {1, 5, 3, 8, 15, 700, 700, 4, 20, "LB 5-X AC"},
    {2, 10, -1, 6, 12, 600, 1000, 5, 10, "LB 10-X AC"},
    {6, 20, -1, 4, 8, 450, 1200, 9, 5, "LB 20-X AC"},
    {1, 2, 2, 9, 18, 700, 500, 2, 45, "Ultra AC/2"},
    {1, 5, -1, 7, 14, 600, 700, 3, 20, "Ultra AC/5"},
    {3, 10, -1, 6, 12, 500, 1000, 4, 10, "Ultra AC/10"},
    {7, 20, -1, 4, 8, 400, 1200, 8, 5, "Ultra AC/20"},
    {3, 2, -1, 1, 2, 3, 50, 1, 0, "Flamer"},
    {15, 15, -1, 7, 14, 746, 600, 2, 0, "ER PPC"},
    {12, 10, -1, 8, 15, 1019, 400, 1, 0, "ER Laser (Large)"},
    {5, 7, -1, 5, 10, 510, 100, 1, 0, "ER Laser (Medium)"},
    {2, 5, -1, 2, 4, 255, 50, 1, 0, "ER Laser (Small)"},
    {10, 10, -1, 6, 14, 815, 600, 2, 0, "Pulse Laser (Large)"},
    {4, 7, -1, 4, 8, 408, 200, 1, 0, "Pulse Laser (Medium)"},
    {2, 3, -1, 2, 4, 204, 100, 1, 0, "Pulse Laser (Small)"},
    {0, 0, -1, 4, 8, 12, 200, 1, 0, "Narc Missile Beacon"},
    {1, 0, -1, -1, -1, -1, 50, 1, 0, "Anti-Missile System"},
    {0, 0, -1, -1, -1, -1, 0, 1, 0, "Nuke"},
}};

// 0x10080590: {first ID, name}; an equipment ID matches by ID / 50.
constexpr std::array<std::pair<std::int32_t, const char*>, 23> kItems{{
    {5000, "MASC"}, {5050, "Targeting Computer"}, {5100, "ECM"}, {5150, "Artemis IV"},
    {5200, "Beagle Active Probe"}, {5250, "TAG"}, {5300, "Shoulder"}, {5350, "Upper Arm Actuator"},
    {5400, "Lower Arm Actuator"}, {5450, "Hand Actuator"}, {5500, "Hip"}, {5550, "Upper Leg Actuator"},
    {5600, "Lower Leg Actuator"}, {5650, "Foot Actuator"}, {5700, "Sensors"}, {5750, "Cockpit"},
    {5800, "Gyro"}, {5850, "Engine"}, {5900, "Life Support"}, {6000, "Heat Sink"}, {7000, "Jump Jet"},
    {8000, "Endo Steel"}, {9000, "Ferro-Fibrous"},
}};
constexpr std::array<const char*, 8> kSections{"Head", "Right Torso", "Center Torso", "Left Torso", "Right Arm",
    "Left Arm", "Right Leg", "Left Leg"};

std::int32_t s32(std::span<const std::uint8_t> b, std::size_t at) {
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(b[at]) | static_cast<std::uint32_t>(b[at + 1]) << 8 |
        static_cast<std::uint32_t>(b[at + 2]) << 16 | static_cast<std::uint32_t>(b[at + 3]) << 24);
}
std::int32_t u16(std::span<const std::uint8_t> b, std::size_t at) { return b[at] | b[at + 1] << 8; }
std::int32_t s16(std::span<const std::uint8_t> b, std::size_t at) {
    return static_cast<std::int16_t>(static_cast<std::uint16_t>(b[at] | b[at + 1] << 8));
}
void put32(std::vector<std::uint8_t>& b, std::size_t at, std::int32_t v) {
    for (std::size_t k = 0; k < 4; ++k) b[at + k] = static_cast<std::uint8_t>(static_cast<std::uint32_t>(v) >> (8 * k));
}
void put16(std::vector<std::uint8_t>& b, std::size_t at, std::int32_t v) {
    b[at] = static_cast<std::uint8_t>(v);
    b[at + 1] = static_cast<std::uint8_t>(static_cast<std::uint32_t>(v) >> 8);
}

// The MEK image as FUN_1001446c copies it (0x1005ea18 header, 0x1005bc10 sections, ...).
struct RawMek {
    std::array<std::int32_t, 6> header{};
    struct Section {
        std::int32_t front{}, rear{}, internal{};
        std::array<std::int32_t, 12> criticals{};
        std::int32_t count{};
    };
    std::array<Section, 8> sections{};
    std::vector<std::array<std::int32_t, 2>> weapons, items;
    std::string name;
    // FUN_10013c62 / FUN_10013be7: an ID among a section's counted criticals.
    [[nodiscard]] bool has(std::int32_t id, std::size_t only = 8) const {
        for (std::size_t s = 0; s < sections.size(); ++s) {
            if (only < 8 && s != only) continue;
            const auto& sec = sections[s];
            for (std::int32_t i = 0; i < std::min(sec.count, 12); ++i)
                if (sec.criticals[static_cast<std::size_t>(i)] == id) return true;
        }
        return false;
    }
};

// Stable removal of the -1 entries (the compaction FUN_100103e0 and FUN_10010224 share).
void compact(std::array<MechLabMech::Unassigned, 78>& list) {
    std::size_t to = 0;
    for (std::size_t from = 0; from < list.size(); ++from)
        if (list[from].item != -1) {
            if (to != from) { list[to] = list[from]; list[from].item = -1; }
            ++to;
        }
}

} // namespace

const MechLabEngine* mechlab_engine(std::int32_t index) noexcept {
    return index >= 0 && index < static_cast<std::int32_t>(kEngines.size()) ? &kEngines[static_cast<std::size_t>(index)] : nullptr;
}

const MechLabWeapon* mechlab_weapon(std::int32_t type) noexcept {
    return type >= 0 && type < static_cast<std::int32_t>(kWeapons.size()) ? &kWeapons[static_cast<std::size_t>(type)] : nullptr;
}

const char* mechlab_item_name(std::int32_t item) noexcept {
    for (auto i = kItems.size(); i-- > 0;)
        if (kItems[i].first / 50 == item / 50) return kItems[i].second;
    return nullptr;
}

const char* mechlab_section_name(std::int32_t section) noexcept {
    return section >= 0 && section < 8 ? kSections[static_cast<std::size_t>(section)] : "";
}

std::int32_t MechLabMech::ammo_tons(std::int32_t weapon) const noexcept {
    std::int32_t tons = 0;
    for (const auto id : ammo) {
        if (id == -1) break;
        if (id / 100 == (weapon * 100 + 10000) / 100) ++tons;
    }
    return tons;
}

std::int32_t MechLabMech::take_item(std::int32_t item) {
    if (item < 1) return 0;
    std::int32_t taken = 0;
    for (auto& section : criticals)
        for (auto& slot : section)
            if (slot == item) { slot = 0; ++taken; }
    return taken;
}

bool MechLabMech::place(std::int32_t section, std::int32_t item, std::int32_t count) {
    if (item < 1 || section < 0 || section > 7) return false;
    auto& slots = criticals[static_cast<std::size_t>(section)];
    for (auto& slot : slots)
        if (count != 0 && slot == 0) { slot = item; --count; }
    if (count == 0) return true;
    for (auto& slot : slots)
        if (slot == item) slot = 0;
    return false;
}

void MechLabMech::push_unassigned(std::int32_t item, std::int32_t count) {
    if (item > 0 && unassigned_count < 78) {
        unassigned[static_cast<std::size_t>(unassigned_count)] = {item, count};
        ++unassigned_count;
    }
}

void MechLabMech::drop_unassigned(std::int32_t item) {
    if (item < 1) return;
    for (auto& entry : unassigned)
        if (entry.item == item) { entry.item = -1; --unassigned_count; }
    compact(unassigned);
}

void MechLabMech::unassign(std::int32_t item) {
    if (item < 1) return;
    if (const auto count = take_item(item)) push_unassigned(item, count);
}

void MechLabMech::remove_item(std::int32_t item) {
    if (item <= 0) return;
    const auto type = item / 100, instance = item % 100;
    // Later instances of the same weapon renumber down, and a weapon takes its ammo along.
    const auto renumber = [&](std::int32_t v, std::int32_t gone) {
        if (v == item) return gone;
        if (v > 0 && (v < 5000 || v > 9999)) {
            if (v / 100 == type && instance < v % 100) return v - 1;
            if (item < 5000 && v > 9999) {
                if ((v - 10000) / 100 == item) return gone;
                if ((v - 10000) / 10000 == type && instance < (v / 100) % 100) return v - 100;
            }
        }
        return v;
    };
    for (auto& section : criticals)
        for (auto& slot : section) slot = renumber(slot, 0);
    for (auto& entry : unassigned) {
        const auto v = renumber(entry.item, -1);
        if (v == -1 && entry.item != -1) --unassigned_count;
        entry.item = v;
    }
    compact(unassigned);
}

std::int32_t MechLabMech::add_ammo_item(std::int32_t id) {
    id = id - id % 100 + 1;
    std::size_t slot = 0;
    for (; slot < 25 && ammo[slot] != -1; ++slot)
        if (ammo[slot] / 100 == id / 100) ++id;
    if (slot >= 25 || id % 100 > 10) return 0;
    ammo[slot] = id;
    return id;
}

void MechLabMech::set_slot(std::int32_t section, std::int32_t slot, std::int32_t item) {
    auto& cell = criticals[static_cast<std::size_t>(section)][static_cast<std::size_t>(slot)];
    const auto old = cell;
    const auto count = old != 0 ? take_item(old) : 0;
    cell = item;
    if (!place(section, old, count)) push_unassigned(old, count);
}

void MechLabMech::derive_engine() {
    if (const auto* e = mechlab_engine(engine % 10000)) {
        rating = e->rating;
        engine_mass = engine >= 10000 ? e->mass / 2 : e->mass;
    }
}

void MechLabMech::derive_jump_jets() {
    walk = max_mass ? rating * 100 / max_mass : 0;
    run = (walk * 3 + 2) / 2;
    for (; walk < jump_jets; --jump_jets) remove_item(jump_jets + 7000);
    jump_jet_each = max_mass < 0x157d ? 50 : max_mass < 0x2135 ? 100 : 200;
    jump_jet_mass = jump_jets * jump_jet_each;
}

void MechLabMech::derive_weapons() {
    weapons_mass = 0;
    for (const auto w : weapons)
        if (w != -1)
            if (const auto* weapon = mechlab_weapon(w / 100)) weapons_mass += weapon->mass;
}

void MechLabMech::derive_ammo() {
    ammo_mass = 0;
    for (const auto a : ammo) {
        if (a == -1) break;
        ammo_mass += 100;
    }
}

void MechLabMech::derive_armor() {
    // Std: mass * 16; ferro-fibrous: __ftol(mass * 16 * 1.2); then (x + 49) / 100 points.
    const auto raw = ferro_fibrous ? static_cast<std::int32_t>(static_cast<double>(armor_mass * 16) * 1.2) : armor_mass * 16;
    armor_points = (raw + 0x31) / 100;
    armor_allocated = 0;
    for (const auto& s : sections) {
        armor_allocated += s.front;
        if (s.rear >= 0) armor_allocated += s.rear;
    }
    // Over the factor: take a point from each section in turn, front then rear.
    while (armor_allocated > armor_points) {
        auto& s = sections[static_cast<std::size_t>(armor_cursor)];
        if (s.front > 0) { --s.front; --armor_allocated; }
        if (armor_allocated <= armor_points) break;
        if (s.rear > 0) { --s.rear; --armor_allocated; }
        if (++armor_cursor > 7) armor_cursor = 0;
    }
}

void MechLabMech::derive_heat_sinks() {
    const auto old = heat_sink_items;
    heat_sink_items = std::max(heat_sink_mass / 100 + 10 - rating / 25, 0);
    if (old < 0 || heat_sink_items == old) return;
    auto at = old;
    for (; heat_sink_items < at; --at) remove_item(at + 6000);
    for (; at < heat_sink_items; ++at) push_unassigned(at + 6001, heat_sink_kind);
}

void MechLabMech::derive_masses() {
    // FUN_10010bd6: fild rating; fdiv 100.0; fmul 100.0; __ftol; FUN_1000fda0 to a whole ton.
    auto gyro = static_cast<std::int32_t>(static_cast<double>(rating) / 100.0 * 100.0);
    if (gyro % 100) gyro += 100 - gyro % 100;
    gyro_mass = gyro;
    internal_mass = max_mass / (endo_steel ? 20 : 10);
    cockpit_mass = 300;
    used_mass = jump_jet_mass + heat_sink_mass + equipment_mass + weapons_mass + armor_mass + internal_mass + 300 +
        ammo_mass + engine_mass + gyro_mass;
    // FUN_10010ca7
    walk = max_mass ? rating * 100 / max_mass : 0;
    run = (walk * 3 + 2) / 2;
}

std::optional<MechLabMech> load_mechlab_mech(std::span<const std::uint8_t> mek) {
    RawMek raw;
    if (mek.size() < 0x158) return std::nullopt;
    for (std::size_t i = 0; i < 6; ++i) raw.header[i] = s32(mek, i * 4);
    for (std::size_t s = 0; s < 8; ++s) {
        const auto at = 0x18 + s * 0x28;
        auto& sec = raw.sections[s];
        sec.front = s32(mek, at);
        sec.rear = s32(mek, at + 4);
        sec.internal = s32(mek, at + 8);
        for (std::size_t c = 0; c < 12; ++c) sec.criticals[c] = u16(mek, at + 0xc + c * 2);
        sec.count = s16(mek, at + 0x24);
    }
    const auto weapon_count = raw.header[4], item_count = raw.header[5];
    if (weapon_count < 0 || item_count < 0) return std::nullopt;
    std::size_t at = 0x158;
    // Each count against the records that fit, before adding: their int32 sum can overflow.
    const auto records = (mek.size() - at) / 8;
    const auto weapons = static_cast<std::size_t>(weapon_count), items = static_cast<std::size_t>(item_count);
    if (weapons > records || items > records - weapons) return std::nullopt;
    const auto end = at + (weapons + items) * 8;
    for (std::int32_t i = 0; i < weapon_count; ++i, at += 8) raw.weapons.push_back({s32(mek, at), s32(mek, at + 4)});
    for (std::int32_t i = 0; i < item_count; ++i, at += 8) raw.items.push_back({s32(mek, at), s32(mek, at + 4)});
    for (; at < mek.size() && at < end + 0x32 && mek[at]; ++at) raw.name += static_cast<char>(mek[at]);

    MechLabMech m;
    m.ammo.fill(-1);
    for (std::size_t i = 0; i < 10; ++i)
        m.weapons[i] = i < raw.weapons.size() ? raw.weapons[i][0] : -1;
    // FUN_100106ef for each item; every item counts a ton whether or not it found room.
    for (std::size_t i = 0; i < std::min<std::size_t>(raw.items.size(), 25); ++i) {
        (void)m.add_ammo_item(raw.items[i][1] * 100 + 10001);
        m.ammo_mass += 100;
    }
    // The criticals, with item IDs (above 9999) turned into their ammo IDs.
    for (std::size_t s = 0; s < 8; ++s)
        for (std::size_t c = 0; c < 12; ++c) {
            const auto& sec = raw.sections[s];
            if (static_cast<std::int32_t>(c) >= sec.count) { m.criticals[s][c] = -1; continue; }
            auto id = sec.criticals[c];
            if (id > 9999)
                for (std::size_t k = 0; k < std::min<std::size_t>(raw.items.size(), 25); ++k)
                    if (raw.items[k][0] == id) { id = m.ammo[k]; break; }
            m.criticals[s][c] = id;
        }
    m.variant = raw.name;
    m.tons = raw.header[0];
    m.max_mass = raw.header[0] * 100;
    m.walk = raw.header[1];
    m.jump_jets = raw.header[2];
    m.heat_sink_mass = (raw.header[3] * 4 - 40) * 25;
    m.rating = std::clamp((m.walk * raw.header[0] * 5 + 4) / 5, 10, 400);
    m.engine = (m.rating - 10) / 5;
    if (raw.has(0x16da, 1)) m.engine += 10000;      // XL engine criticals in the right torso
    m.endo_steel = raw.has(0x1f41);
    m.ferro_fibrous = raw.has(0x2329);
    for (const auto& sec : raw.sections) m.armor_points += sec.rear + sec.front;
    // fild; fdiv 19.2 or 16.0; fmul 100.0; __ftol; FUN_1000fdfe(x * 2) / 2: half tons.
    const auto armor = static_cast<std::int32_t>(static_cast<double>(m.armor_points) / (m.ferro_fibrous ? 19.2 : 16.0) * 100.0);
    m.armor_mass = ((armor * 2 + 50) - (armor * 2 + 50) % 100) / 2;
    m.armor_allocated = m.armor_points;
    // Internal structure by tonnage (head 3); the maximum armor is twice it (head 9).
    const auto& internal = kInternal[static_cast<std::size_t>(std::clamp((m.max_mass / 100 - 10) / 5, 0, 18))];
    const std::array<std::int32_t, 8> structure{3, internal[1], internal[0], internal[1], internal[2], internal[2],
        internal[3], internal[3]};
    for (std::size_t s = 0; s < 8; ++s) {
        m.sections[s].internal = structure[s];
        m.sections[s].max_armor = s == 0 ? 9 : structure[s] * 2;
        m.sections[s].front = raw.sections[s].front;
        m.sections[s].rear = s >= 1 && s <= 3 ? raw.sections[s].rear : -1;
    }
    m.section = 0;
    m.masc_items = (m.max_mass / 25 + 50) / 100;
    if (raw.has(0x1389)) { m.equipment_mass = m.masc_items * 100; m.masc = true; }
    // The arm actuators: shoulders and upper arms always, lower arms and hands as fitted.
    (void)m.take_item(0x14b5);
    (void)m.take_item(0x14e7);
    m.right_lower_arm = m.take_item(0x1519) != 0;
    m.right_hand = m.take_item(0x154b) != 0;
    (void)m.take_item(0x14b6);
    (void)m.take_item(0x14e8);
    m.left_lower_arm = m.take_item(0x151a) != 0;
    m.left_hand = m.take_item(0x154c) != 0;
    m.set_slot(4, 0, 0x14b5);
    m.set_slot(4, 1, 0x14e7);
    if (m.right_lower_arm) m.set_slot(4, 2, 0x1519);
    if (m.right_hand) m.set_slot(4, 3, 0x154b);
    m.set_slot(5, 0, 0x14b6);
    m.set_slot(5, 1, 0x14e8);
    if (m.left_lower_arm) m.set_slot(5, 2, 0x151a);
    if (m.left_hand) m.set_slot(5, 3, 0x154c);
    m.derive_engine();
    m.derive_jump_jets();
    m.derive_weapons();
    m.derive_masses();
    // Double heat sinks: a heat sink critical (6001), or an overweight design whose extra
    // heat sinks halve into whole tons past five.
    if (raw.has(0x1771)) m.heat_sink_kind = 2;
    else if (m.max_mass < m.used_mass && m.heat_sink_mass > 999 && (m.heat_sink_mass / 2) % 100 == 0)
        m.heat_sink_kind = 2;
    if (m.heat_sink_kind == 2) {
        m.heat_sink_mass = m.heat_sink_mass / 2 - 500;
        m.derive_masses();
    }
    m.heat_sink_items = -1;
    m.derive_heat_sinks();
    return m;
}

std::vector<std::uint8_t> encode_mechlab_mech(const MechLabMech& m) {
    std::vector<std::int32_t> weapons, item_ids, item_weapons;
    for (std::size_t i = 0; i < 10 && m.weapons[i] != -1; ++i) weapons.push_back(m.weapons[i]);
    for (std::size_t i = 0; i < 25 && m.ammo[i] != -1; ++i) {
        // The item ID: weapon type * 100 + 10001, past any taken.
        auto id = ((m.ammo[i] - 10000) / 10000) * 100 + 0x2711;
        for (const auto existing : item_ids)
            if (existing == id) ++id;
        item_ids.push_back(id);
        item_weapons.push_back((m.ammo[i] - 10000) / 100);
    }
    std::vector<std::uint8_t> out(0x18 + 8 * 0x28 + (weapons.size() + item_ids.size()) * 8 + 0x32, 0);
    put32(out, 0, (m.max_mass + 0x32) / 100);
    put32(out, 4, m.walk);
    put32(out, 8, m.jump_jets);
    put32(out, 12, ((m.heat_sink_mass + 0x32) / 100 + 10) * m.heat_sink_kind);
    put32(out, 16, static_cast<std::int32_t>(weapons.size()));
    put32(out, 20, static_cast<std::int32_t>(item_ids.size()));
    for (std::size_t s = 0; s < 8; ++s) {
        const auto at = 0x18 + s * 0x28;
        const auto& sec = m.sections[s];
        put32(out, at, s == 0 ? static_cast<std::int16_t>(sec.front) : sec.front);
        if (s >= 1 && s <= 3) put32(out, at + 4, sec.rear);
        put32(out, at + 8, sec.internal);
        std::int32_t count = 12;
        for (std::size_t c = 0; c < 12; ++c) {
            const auto v = m.criticals[s][c];
            std::int32_t stored = 0;
            if (v == -1) count = 6;
            else if (v < 10000) stored = v;
            else
                for (std::size_t k = 0; k < 25; ++k)
                    if (v == m.ammo[k]) { stored = k < item_ids.size() ? item_ids[k] : 0; break; }
            put16(out, at + 0xc + c * 2, stored);
        }
        put16(out, at + 0x24, count);
        put16(out, at + 0x26, 1);
    }
    std::size_t at = 0x158;
    for (const auto w : weapons) { put32(out, at, w); put32(out, at + 4, -1); at += 8; }
    for (std::size_t i = 0; i < item_ids.size(); ++i) { put32(out, at, item_ids[i]); put32(out, at + 4, item_weapons[i]); at += 8; }
    for (std::size_t i = 0; i < m.variant.size() && i < 0x31; ++i) out[at + i] = static_cast<std::uint8_t>(m.variant[i]);
    return out;
}

// The design operations.

void MechLabMech::faster() {
    const auto v = ((max_mass / 100) * (walk + 1) * 5 + 4) / 5;
    if (v < 10 || v > 400) return;
    engine = (v - 10) / 5 + (engine > 9999 ? 10000 : 0);
    derive_engine();
    derive_heat_sinks();
    derive_jump_jets();
    derive_masses();
}

void MechLabMech::slower() {
    if (walk == 0) return;
    const auto v = ((max_mass / 100) * (walk - 1) * 5 + 4) / 5;
    if (v < 10 || v > 400) return;
    engine = (v - 10) / 5 + (engine > 9999 ? 10000 : 0);
    derive_engine();
    derive_heat_sinks();
    derive_jump_jets();
    derive_masses();
}

void MechLabMech::toggle_engine_type() {
    auto& r0 = criticals[1][0];
    auto& r1 = criticals[1][1];
    auto& l0 = criticals[3][0];
    auto& l1 = criticals[3][1];
    if (engine < 10000) {
        engine += 10000;
        for (auto* slot : {&l0, &l1, &r0, &r1})
            if (*slot > 0) unassign(*slot);
        l0 = l1 = r0 = r1 = 0x16da;
    } else {
        engine -= 10000;
        for (auto section : {1, 3})
            for (auto& slot : criticals[static_cast<std::size_t>(section)])
                if (slot == 0x16da) slot = 0;
    }
    derive_engine();
    derive_masses();
}

void MechLabMech::add_heat_sink() {
    heat_sink_mass += 100;
    derive_heat_sinks();
    derive_masses();
}

void MechLabMech::remove_heat_sink() {
    if (heat_sink_mass != 0) heat_sink_mass -= 100;
    derive_heat_sinks();
    derive_masses();
}

void MechLabMech::toggle_heat_sink_type() {
    heat_sink_kind = 3 - heat_sink_kind;
    derive_heat_sinks();
    for (std::int32_t i = 1; i <= heat_sink_items; ++i) remove_item(i + 6000);
    for (std::int32_t i = 1; i <= heat_sink_items; ++i) push_unassigned(i + 6000, heat_sink_kind);
    derive_masses();
}

void MechLabMech::add_jump_jet() {
    if (jump_jets >= walk) return;
    push_unassigned(jump_jets + 0x1b59, 1);
    ++jump_jets;
    derive_jump_jets();
    derive_masses();
}

void MechLabMech::remove_jump_jet() {
    if (jump_jets != 0) {
        remove_item(jump_jets + 7000);
        --jump_jets;
    }
    derive_jump_jets();
    derive_masses();
}

void MechLabMech::toggle_endo_steel() {
    endo_steel = !endo_steel;
    for (std::int32_t id = 0x1f41; id <= 0x1f47; ++id) {
        if (endo_steel) push_unassigned(id, 1);
        else remove_item(id);
    }
    derive_armor();
    derive_masses();
}

void MechLabMech::toggle_ferro_fibrous() {
    ferro_fibrous = !ferro_fibrous;
    for (std::int32_t id = 0x2329; id <= 0x232f; ++id) {
        if (ferro_fibrous) push_unassigned(id, 1);
        else remove_item(id);
    }
    derive_armor();
    derive_masses();
}

void MechLabMech::add_armor() {
    armor_mass += 0x32;
    derive_armor();
    derive_masses();
}

void MechLabMech::remove_armor() {
    if (armor_mass != 0) armor_mass -= 0x32;
    derive_armor();
    derive_masses();
}

void MechLabMech::next_section() {
    if (++section > 7) section = 0;
}

void MechLabMech::front_up() {
    auto& s = sections[static_cast<std::size_t>(section)];
    if (armor_allocated < armor_points) {
        if (s.rear < 0) {
            if (s.front < s.max_armor) { ++s.front; ++armor_allocated; }
        } else if (s.front + s.rear < s.max_armor) { ++s.front; ++armor_allocated; }
        else if (s.rear != 0) { ++s.front; --s.rear; }
    } else if (s.rear > 0) { ++s.front; --s.rear; }
}

void MechLabMech::rear_up() {
    auto& s = sections[static_cast<std::size_t>(section)];
    if (s.rear < 0) return;
    if (armor_allocated < armor_points) {
        if (s.front + s.rear < s.max_armor) { ++s.rear; ++armor_allocated; }
        else if (s.front != 0) { --s.front; ++s.rear; }
    } else if (s.front > 0) { --s.front; ++s.rear; }
}

void MechLabMech::front_down() {
    auto& s = sections[static_cast<std::size_t>(section)];
    if (s.front > 0) { --s.front; --armor_allocated; }
}

void MechLabMech::rear_down() {
    auto& s = sections[static_cast<std::size_t>(section)];
    if (s.rear > 0) { --s.rear; --armor_allocated; }
}

bool MechLabMech::select_weapon(std::int32_t id) {
    const bool repeat = selected_weapon == id;
    selected_weapon = id;
    return repeat;
}

void MechLabMech::add_weapon() {
    if (selected_weapon < 0) return;
    // FUN_10010926: the next instance of the type in the first free slot of ten.
    auto id = selected_weapon - selected_weapon % 100 + 1;
    std::size_t slot = 0;
    for (; slot < 10 && weapons[slot] != -1; ++slot)
        if (weapons[slot] / 100 == id / 100) ++id;
    if (slot >= 10) return;
    weapons[slot] = id;
    const auto* weapon = mechlab_weapon(id / 100);
    push_unassigned(id, weapon ? weapon->criticals : 1);
    if (ammo_tons(id) >= 10) return;
    if (weapon && weapon->rounds_per_ton != 0) push_unassigned(add_ammo_item(id * 100 + 10000), 1);
    derive_weapons();
    derive_ammo();
    derive_masses();
}

void MechLabMech::add_ammo() {
    if (selected_weapon < 0 || selected_weapon % 100 == 0 || ammo_tons(selected_weapon) >= 10) return;
    const auto* weapon = mechlab_weapon(selected_weapon / 100);
    if (!weapon || weapon->rounds_per_ton == 0) return;
    push_unassigned(add_ammo_item(selected_weapon * 100 + 10000), 1);
    derive_ammo();
    derive_masses();
}

void MechLabMech::remove_weapon() {
    if (selected_weapon < 0 || selected_weapon % 100 == 0) return;
    const auto gone = selected_weapon;
    // FUN_100109c0: out of the list, later instances renumbered, and its ammo with it.
    std::size_t to = 0;
    for (std::size_t from = 0; from < 10; ++from) {
        if (weapons[from] == gone) weapons[from] = -1;
        if (weapons[from] == -1) continue;
        if (weapons[to] == -1) { weapons[to] = weapons[from]; weapons[from] = -1; }
        if (weapons[to] / 100 == gone / 100 && gone % 100 < weapons[to] % 100) --weapons[to];
        ++to;
    }
    const auto ammo_id = gone * 100 + 0x2711;
    to = 0;
    for (std::size_t from = 0; from < 25; ++from) {
        if (ammo[from] / 100 == ammo_id / 100) ammo[from] = -1;
        if (ammo[from] == -1) continue;
        if (ammo[to] == -1) { ammo[to] = ammo[from]; ammo[from] = -1; }
        if (ammo[to] / 10000 == ammo_id / 10000 && (ammo_id / 100) % 100 < (ammo[to] / 100) % 100) ammo[to] -= 100;
        ++to;
    }
    remove_item(gone);
    selected_weapon = weapons[0];
    derive_weapons();
    derive_ammo();
    derive_masses();
}

void MechLabMech::remove_ammo() {
    if (selected_weapon < 0 || selected_weapon % 100 == 0) return;
    const auto tons = ammo_tons(selected_weapon);
    if (tons == 0) return;
    const auto id = selected_weapon * 100 + tons + 10000;
    // FUN_1001082e
    std::size_t to = 0;
    for (std::size_t from = 0; from < 25; ++from) {
        if (ammo[from] == id) ammo[from] = -1;
        if (ammo[from] == -1) continue;
        if (ammo[to] == -1) { ammo[to] = ammo[from]; ammo[from] = -1; }
        if (ammo[to] / 100 == id / 100 && id % 100 < ammo[to] % 100) --ammo[to];
        ++to;
    }
    remove_item(id);
    derive_ammo();
    derive_masses();
}

void MechLabMech::toggle_equipment(std::int32_t item) {
    bool* flag = item == 5000 ? &masc : item == 0x1519 ? &right_lower_arm : item == 0x154b ? &right_hand
        : item == 0x151a ? &left_lower_arm : item == 0x154c ? &left_hand : nullptr;
    if (!flag) return;
    *flag = !*flag;
    if (item == 5000) {
        for (std::int32_t i = 1; i <= masc_items; ++i) {
            if (*flag) push_unassigned(i + 5000, 1);
            else remove_item(i + 5000);
        }
        equipment_mass = *flag ? masc_items * 100 : 0;
        derive_masses();
        return;
    }
    if (!*flag) { remove_item(item); return; }
    // The actuator's own slot: the lower arm the third, the hand the fourth.
    auto& slot = criticals[item == 0x1519 || item == 0x154b ? 4 : 5][item == 0x1519 || item == 0x151a ? 2 : 3];
    if (slot > 0) unassign(slot);
    slot = item;
}

bool MechLabMech::unassign_slot(std::int32_t slot) {
    if (section < 0 || slot < 0 || slot > 11) return true;
    const auto v = criticals[static_cast<std::size_t>(section)][static_cast<std::size_t>(slot)];
    if (v < 0) return true;
    if (v >= 0x14b4 && v <= 5999) return false;
    unassign(v);
    return true;
}

std::string MechLabMech::assign(std::int32_t entry) {
    if (entry < 0 || entry >= 78) return {};
    const auto item = unassigned[static_cast<std::size_t>(entry)].item;
    if (item < 0 || section < 0) return {};
    if (item - item % 100 == 7000 && (section == 0 || section == 4 || section == 5)) return "jump";
    if (item < 1 || !place(section, item, unassigned[static_cast<std::size_t>(entry)].criticals)) return "full";
    drop_unassigned(item);
    return {};
}

std::int32_t mechlab_variant_index(const std::string& mek) noexcept {
    if (mek.size() < 5) return 0;
    std::int32_t index = (mek[3] * 5 - 0xf0) * 2 + mek[4] - 0x30;
    if (mek.size() < 8 || strncasecmp(mek.c_str() + 5, "std", 3) != 0) index += 100;
    return index;
}

std::array<std::string, 200> mechlab_variants(const Project& project, const std::filesystem::path& user_directory,
    const std::string& prefix) {
    std::array<std::string, 200> out;
    char name[32];
    std::snprintf(name, sizeof name, "%s%02dstd", prefix.c_str(), 0);
    out[0] = name;
    for (int i = 1; i < 100; ++i) { // FUN_10001656: the MEK category of MW2.PRJ
        std::snprintf(name, sizeof name, "%s%02dstd", prefix.c_str(), i);
        std::string wanted = std::string(name) + ".MEK";
        for (auto& c : wanted) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        for (const auto& e : project.entries())
            if (e.category == "MEK" && e.filename == wanted) { out[static_cast<std::size_t>(i)] = name; break; }
    }
    // mek\<prefix>??usr.mek, slot 100 + the two digits.
    std::error_code error;
    for (const auto& file : std::filesystem::directory_iterator(user_directory / "mek", error)) {
        auto stem = file.path().filename().string();
        for (auto& c : stem) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (stem.size() != 12 || stem.compare(0, 3, prefix) != 0 || stem.compare(5, 7, "usr.mek") != 0 ||
            !std::isdigit(static_cast<unsigned char>(stem[3])) || !std::isdigit(static_cast<unsigned char>(stem[4])))
            continue;
        out[static_cast<std::size_t>(100 + (stem[3] - '0') * 10 + stem[4] - '0')] = stem.substr(0, 8);
    }
    return out;
}

std::vector<std::uint8_t> mechlab_mek_bytes(const Project& project, const std::filesystem::path& user_directory,
    const std::string& variant) {
    if (variant.size() >= 8 && strncasecmp(variant.c_str() + 5, "std", 3) == 0) {
        std::string wanted = variant + ".MEK";
        for (auto& c : wanted) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        for (const auto& e : project.entries())
            if (e.category == "MEK" && e.filename == wanted) {
                const auto data = project.data(e);
                return {data.begin(), data.end()};
            }
        return {};
    }
    std::ifstream in(user_directory / "mek" / (variant + (variant.find('.') == std::string::npos ? ".mek" : "")),
        std::ios::binary);
    if (!in) return {};
    std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), {});
    if (bytes.size() > 0x800) bytes.resize(0x800);
    return bytes;
}

} // namespace mech2
