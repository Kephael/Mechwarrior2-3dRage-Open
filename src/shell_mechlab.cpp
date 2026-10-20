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

// 0x10081930: {rating, mass} (the third word names the manufacturer).
constexpr std::array<MechLabEngine, 79> kEngines{{
    {10, 50}, {15, 50}, {20, 50}, {25, 50}, {30, 100}, {35, 100}, {40, 100}, {45, 100},
    {50, 150}, {55, 150}, {60, 150}, {65, 200}, {70, 200}, {75, 200}, {80, 250}, {85, 250},
    {90, 300}, {95, 300}, {100, 300}, {105, 350}, {110, 350}, {115, 400}, {120, 400}, {125, 400},
    {130, 450}, {135, 450}, {140, 500}, {145, 500}, {150, 550}, {155, 550}, {160, 600}, {165, 600},
    {170, 600}, {175, 700}, {180, 700}, {185, 750}, {190, 750}, {195, 800}, {200, 850}, {205, 850},
    {210, 900}, {215, 850}, {220, 1000}, {225, 1000}, {230, 1050}, {235, 1100}, {240, 1150}, {245, 1200},
    {250, 1250}, {255, 1300}, {260, 1350}, {265, 1400}, {270, 1450}, {275, 1550}, {280, 1600}, {285, 1650},
    {290, 1750}, {295, 1800}, {300, 1900}, {305, 1950}, {310, 2050}, {315, 2150}, {320, 2250}, {325, 2350},
    {330, 2400}, {335, 2550}, {340, 2700}, {345, 2850}, {350, 2950}, {355, 3150}, {360, 3300}, {365, 3450},
    {370, 3650}, {375, 3850}, {380, 4100}, {385, 4350}, {390, 4600}, {395, 4900}, {400, 5250},
}};
// 0x10081ea8: {mass, criticals, rounds per ton, name}.
constexpr std::array<MechLabWeapon, 31> kWeapons{{
    {500, 4, 6, "LRM 20"},
    {350, 2, 8, "LRM 15"},
    {250, 1, 12, "LRM 10"},
    {100, 1, 24, "LRM 5"},
    {150, 1, 15, "SRM 6"},
    {100, 1, 25, "SRM 4"},
    {50, 1, 50, "SRM 2"},
    {300, 2, 15, "Streak SRM-6"},
    {200, 1, 25, "Streak SRM-4"},
    {100, 1, 50, "Streak SRM-2"},
    {25, 1, 200, "Machine Gun"},
    {1200, 6, 8, "Gauss Rifle"},
    {500, 3, 45, "LB 2-X AC"},
    {700, 4, 20, "LB 5-X AC"},
    {1000, 5, 10, "LB 10-X AC"},
    {1200, 9, 5, "LB 20-X AC"},
    {500, 2, 45, "Ultra AC/2"},
    {700, 3, 20, "Ultra AC/5"},
    {1000, 4, 10, "Ultra AC/10"},
    {1200, 8, 5, "Ultra AC/20"},
    {50, 1, 0, "Flamer"},
    {600, 2, 0, "ER PPC"},
    {400, 1, 0, "ER Laser (Large)"},
    {100, 1, 0, "ER Laser (Medium)"},
    {50, 1, 0, "ER Laser (Small)"},
    {600, 2, 0, "Pulse Laser (Large)"},
    {200, 1, 0, "Pulse Laser (Medium)"},
    {100, 1, 0, "Pulse Laser (Small)"},
    {200, 1, 0, "Narc Missile Beacon"},
    {50, 1, 0, "Anti-Missile System"},
    {0, 1, 0, "Nuke"},
}};

std::int32_t s32(std::span<const std::uint8_t> b, std::size_t at) {
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(b[at]) | static_cast<std::uint32_t>(b[at + 1]) << 8 |
        static_cast<std::uint32_t>(b[at + 2]) << 16 | static_cast<std::uint32_t>(b[at + 3]) << 24);
}
std::int32_t u16(std::span<const std::uint8_t> b, std::size_t at) { return b[at] | b[at + 1] << 8; }
std::int32_t s16(std::span<const std::uint8_t> b, std::size_t at) {
    return static_cast<std::int16_t>(static_cast<std::uint16_t>(b[at] | b[at + 1] << 8));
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

// FUN_10010bd6, then FUN_10010ca7.
void derive_masses(MechLabMech& m) {
    // fild rating; fdiv 100.0; fmul 100.0; __ftol; FUN_1000fda0 rounds up to a whole ton.
    auto gyro = static_cast<std::int32_t>(static_cast<double>(m.rating) / 100.0 * 100.0);
    if (gyro % 100) gyro += 100 - gyro % 100;
    m.gyro_mass = gyro;
    m.internal_mass = m.max_mass / (m.endo_steel ? 20 : 10);
    m.cockpit_mass = 300;
    m.used_mass = m.jump_jet_mass + m.heat_sink_mass + m.equipment_mass + m.weapons_mass + m.armor_mass +
        m.internal_mass + 300 + m.ammo_mass + m.engine_mass + m.gyro_mass;
    m.walk = m.max_mass ? m.rating * 100 / m.max_mass : 0;
    m.run = (m.walk * 3 + 2) / 2;
}

} // namespace

const MechLabEngine* mechlab_engine(std::int32_t index) noexcept {
    return index >= 0 && index < static_cast<std::int32_t>(kEngines.size()) ? &kEngines[static_cast<std::size_t>(index)] : nullptr;
}

const MechLabWeapon* mechlab_weapon(std::int32_t type) noexcept {
    return type >= 0 && type < static_cast<std::int32_t>(kWeapons.size()) ? &kWeapons[static_cast<std::size_t>(type)] : nullptr;
}

std::int32_t MechLabMech::ammo_tons(std::int32_t weapon) const noexcept {
    std::int32_t tons = 0;
    for (const auto id : ammo) {
        if (id == -1) break;
        if (id / 100 == (weapon * 100 + 10000) / 100) ++tons;
    }
    return tons;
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
    const auto weapons = raw.header[4], items = raw.header[5];
    if (weapons < 0 || items < 0) return std::nullopt;
    std::size_t at = 0x158;
    const auto end = at + static_cast<std::size_t>(weapons + items) * 8;
    if (end > mek.size()) return std::nullopt;
    for (std::int32_t i = 0; i < weapons; ++i, at += 8) raw.weapons.push_back({s32(mek, at), s32(mek, at + 4)});
    for (std::int32_t i = 0; i < items; ++i, at += 8) raw.items.push_back({s32(mek, at), s32(mek, at + 4)});
    for (; at < mek.size() && at < end + 0x32 && mek[at]; ++at) raw.name += static_cast<char>(mek[at]);

    MechLabMech m;
    m.ammo.fill(-1);
    for (std::size_t i = 0; i < 10; ++i)
        m.weapons[i] = i < raw.weapons.size() ? raw.weapons[i][0] : -1;
    // FUN_100106ef for each item: 10000 + weapon id * 100, numbered from 1 per weapon, at
    // most ten; every item counts a ton whether or not it found room.
    for (std::size_t i = 0; i < std::min<std::size_t>(raw.items.size(), 25); ++i) {
        auto id = raw.items[i][1] * 100 + 10001;
        id = id - id % 100 + 1;
        std::size_t slot = 0;
        for (; slot < 25 && m.ammo[slot] != -1; ++slot)
            if (m.ammo[slot] / 100 == id / 100) ++id;
        if (slot < 25 && id % 100 <= 10) m.ammo[slot] = id;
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
    if (raw.has(0x16da, 1)) m.engine += 10000;      // An XL engine's criticals in the centre torso
    m.endo_steel = raw.has(0x1f41);
    m.ferro_fibrous = raw.has(0x2329);
    for (const auto& sec : raw.sections) m.armor_points += sec.rear + sec.front;
    // fild; fdiv 19.2 or 16.0; fmul 100.0; __ftol; FUN_1000fdfe(x * 2) / 2: half tons.
    const auto armor = static_cast<std::int32_t>(static_cast<double>(m.armor_points) / (m.ferro_fibrous ? 19.2 : 16.0) * 100.0);
    m.armor_mass = ((armor * 2 + 50) - (armor * 2 + 50) % 100) / 2;
    if (raw.has(0x1389)) m.equipment_mass = (m.max_mass / 25 + 50) / 100 * 100;
    // FUN_10010dba
    if (const auto* engine = mechlab_engine(m.engine % 10000)) {
        m.rating = engine->rating;
        m.engine_mass = m.engine >= 10000 ? engine->mass / 2 : engine->mass;
    }
    // FUN_10010e5a: jump jets no more than the walking speed; 0.5, 1 or 2 tons each.
    m.walk = m.max_mass ? m.rating * 100 / m.max_mass : 0;
    m.run = (m.walk * 3 + 2) / 2;
    if (m.walk < m.jump_jets) m.jump_jets = m.walk;
    const auto per_jet = m.max_mass < 0x157d ? 50 : m.max_mass < 0x2135 ? 100 : 200;
    m.jump_jet_mass = m.jump_jets * per_jet;
    // FUN_10010f16
    for (const auto w : m.weapons)
        if (w != -1)
            if (const auto* weapon = mechlab_weapon(w / 100)) m.weapons_mass += weapon->mass;
    derive_masses(m);
    // Double heat sinks: a heat sink critical (6001), or an overweight design whose extra
    // heat sinks halve into whole tons past five.
    if (raw.has(0x1771)) m.heat_sink_kind = 2;
    else if (m.max_mass < m.used_mass && m.heat_sink_mass > 999 && (m.heat_sink_mass / 2) % 100 == 0)
        m.heat_sink_kind = 2;
    if (m.heat_sink_kind == 2) {
        m.heat_sink_mass = m.heat_sink_mass / 2 - 500;
        derive_masses(m);
    }
    return m;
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
