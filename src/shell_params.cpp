#include "mech2/shell_params.hpp"

#include "mech2/assets.hpp"
#include "mech2/hud2d.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstring>
#include <strings.h>
#include <stdexcept>

namespace mech2 {
namespace {

std::int32_t s32(std::span<const std::uint8_t> b, std::size_t at) {
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(b[at]) | static_cast<std::uint32_t>(b[at + 1]) << 8 |
        static_cast<std::uint32_t>(b[at + 2]) << 16 | static_cast<std::uint32_t>(b[at + 3]) << 24);
}

void put32(std::vector<std::uint8_t>& b, std::size_t at, std::int32_t v) {
    for (std::size_t k = 0; k < 4; ++k) b[at + k] = static_cast<std::uint8_t>(static_cast<std::uint32_t>(v) >> (8 * k));
}

template <std::size_t N>
void get_chars(std::array<char, N>& out, std::span<const std::uint8_t> b, std::size_t at) {
    std::copy_n(b.begin() + static_cast<std::ptrdiff_t>(at), N, reinterpret_cast<std::uint8_t*>(out.data()));
}

template <std::size_t N>
void put_chars(std::vector<std::uint8_t>& b, std::size_t at, const std::array<char, N>& in) {
    std::copy_n(reinterpret_cast<const std::uint8_t*>(in.data()), N, b.begin() + static_cast<std::ptrdiff_t>(at));
}

constexpr std::size_t kStarSize = 0x80;
constexpr std::size_t kMemberSize = 0x24;

ShellStarRecord decode_star(std::span<const std::uint8_t> b, std::size_t at) {
    ShellStarRecord star;
    star.field_00 = s32(b, at);
    star.field_04 = s32(b, at + 4);
    star.slots = s32(b, at + 8);
    star.count = s32(b, at + 0xc);
    star.tons_per_slot = s32(b, at + 0x10);
    for (std::size_t m = 0; m < star.members.size(); ++m) {
        const std::size_t base = at + 0x14 + m * kMemberSize;
        star.members[m].chassis = s32(b, base);
        get_chars(star.members[m].mek, b, base + 4);
        get_chars(star.members[m].pilot, b, base + 0x14);
    }
    return star;
}

void encode_star(std::vector<std::uint8_t>& b, std::size_t at, const ShellStarRecord& star) {
    put32(b, at, star.field_00);
    put32(b, at + 4, star.field_04);
    put32(b, at + 8, star.slots);
    put32(b, at + 0xc, star.count);
    put32(b, at + 0x10, star.tons_per_slot);
    for (std::size_t m = 0; m < star.members.size(); ++m) {
        const std::size_t base = at + 0x14 + m * kMemberSize;
        put32(b, base, star.members[m].chassis);
        put_chars(b, base + 4, star.members[m].mek);
        put_chars(b, base + 0x14, star.members[m].pilot);
    }
}

} // namespace

ShellParams decode_shell_params(std::span<const std::uint8_t> bytes) {
    if (bytes.size() < kShellParamsSize) throw std::runtime_error("mw2prm.cfg shorter than 0x218 bytes");
    ShellParams p;
    p.message = s32(bytes, 0);
    p.mode = s32(bytes, 4);
    p.flag = s32(bytes, 8);
    p.player_star_current = s32(bytes, 0xc);
    p.stars[0] = decode_star(bytes, 0x10);
    p.stars[1] = decode_star(bytes, 0x10 + kStarSize);
    p.ui_state = s32(bytes, 0x110);
    p.pilot = s32(bytes, 0x114);
    get_chars(p.command_line, bytes, 0x118);
    return p;
}

std::vector<std::uint8_t> encode_shell_params(const ShellParams& p) {
    std::vector<std::uint8_t> out(kShellParamsSize);
    put32(out, 0, p.message);
    put32(out, 4, p.mode);
    put32(out, 8, p.flag);
    put32(out, 0xc, p.player_star_current);
    encode_star(out, 0x10, p.stars[0]);
    encode_star(out, 0x10 + kStarSize, p.stars[1]);
    put32(out, 0x110, p.ui_state);
    put32(out, 0x114, p.pilot);
    put_chars(out, 0x118, p.command_line);
    return out;
}

void set_shell_command_line(ShellParams& params, const std::string& mission, const std::string& briefing) {
    const std::string line = mission + " -b=" + briefing; // 0x10089420, 0x10089400
    if (line.size() >= params.command_line.size()) throw std::invalid_argument("command line longer than 0x100 bytes");
    std::copy(line.begin(), line.end(), params.command_line.begin());
    params.command_line[line.size()] = '\0';
}

void append_shell_formations(ShellParams& params) {
    static constexpr std::array<const char*, 6> kNames{"echelonl", "echelonr", "lineabreast", "lineastern",
                                                      "vform", "wedge"};
    std::string line(params.command_line.data());
    const auto name = [&](const ShellStarRecord& star) -> std::string {
        // An index outside the table reads past it natively; the port appends nothing.
        return star.field_00 >= 0 && star.field_00 < 6 ? kNames[static_cast<std::size_t>(star.field_00)] : "";
    };
    line += " -of=" + name(params.stars[0]);
    if (params.stars[1].count != 0) line += " -oe=" + name(params.stars[1]);
    if (line.size() >= params.command_line.size()) throw std::invalid_argument("command line longer than 0x100 bytes");
    std::copy(line.begin(), line.end(), params.command_line.begin());
    params.command_line[line.size()] = '\0';
}

std::string shell_command_mission(const ShellParams& params) {
    std::string out;
    for (const char c : params.command_line) {
        if (static_cast<signed char>(c) <= ' ') break;
        out += c;
    }
    return out;
}

namespace {

constexpr std::array<ShellChassis, 18> kChassis{{
    {"ds", "frm", "firemoth", "Firemoth", 20, 85}, {"kf", "ktf", "kitfox", "Kit Fox", 30, 89},
    {"jn", "jnr", "jenner", "Jenner IIC", 35, 88}, {"bh", "nva", "nova", "Nova", 50, 92},
    {"sc", "stm", "strmcrow", "Stormcrow", 55, 94}, {"md", "mdg", "maddog", "Mad Dog", 60, 90},
    {"lo", "hlb", "hellbrgr", "Hellbringer", 65, 87}, {"rf", "rfl", "rifleman", "Rifleman IIC", 65, 93},
    {"su", "smn", "summoner", "Summoner", 70, 95}, {"mc", "tbr", "timbrwlf", "Timber Wolf", 75, 96},
    {"mw", "grg", "gargoyle", "Gargoyle", 80, 86}, {"wh", "whm", "warhammr", "Warhammer IIC", 80, 97},
    {"mr", "mrd", "marauder", "Marauder IIC ", 85, 91}, {"ms", "whk", "warhawk", "Warhawk", 85, 98},
    {"da", "drw", "direwolf", "Dire Wolf", 100, 83}, {"el", "ele", "elementl", "Elemental", 100, 84},
    {"ta", "tar", "tarantul", "Tarantula", 100, -1}, {"bm", "btm", "btllmstr", "Battle Master IIC", 100, 99},
}};

} // namespace

const ShellChassis* shell_chassis(std::int32_t chassis) noexcept {
    return chassis >= 0 && chassis < static_cast<std::int32_t>(kChassis.size()) ? &kChassis[static_cast<std::size_t>(chassis)]
                                                                                 : nullptr;
}

std::int32_t shell_chassis_tons(std::int32_t chassis) noexcept {
    const auto* row = shell_chassis(chassis);
    return row ? row->tons : 0;
}

DebriefStar debrief_star(const ShellStarRecord& star) {
    DebriefStar out{star.slots, star.tons_per_slot, {}};
    for (std::int32_t i = 0; i < std::min<std::int32_t>(star.count, static_cast<std::int32_t>(star.members.size())); ++i)
        out.member_tons.push_back(shell_chassis_tons(star.members[static_cast<std::size_t>(i)].chassis));
    return out;
}

SimCommandLine parse_sim_command_line(const std::string& line) {
    SimCommandLine out;
    std::size_t at = 0;
    while (at < line.size()) {
        const auto start = line.find_first_not_of(" ,", at);
        if (start == std::string::npos) break;
        const auto end = std::min(line.find_first_of(" ,", start), line.size());
        const std::string token = line.substr(start, end - start);
        at = end;
        if (token[0] != '/' && token[0] != '-') {
            out.mission = token;
            continue;
        }
        const char key = token.size() > 1 ? static_cast<char>(std::toupper(static_cast<unsigned char>(token[1]))) : '\0';
        const auto equals = token.find('=');
        const auto value = [&](std::int32_t fallback) {
            if (token.size() < 3 || token[2] != '=') return fallback;
            std::int32_t v = 0;
            const auto* first = token.data() + 3;
            const auto result = std::from_chars(first, token.data() + token.size(), v);
            return result.ptr == first ? 0 : v; // strtol: no digits is 0.
        };
        switch (key) {
        case 'B':
            if (equals != std::string::npos) out.briefing = token.substr(equals + 1);
            break;
        case 'G':
            if (equals != std::string::npos) out.launch_animation = token.substr(equals + 1);
            break;
        case 'D': out.debug = true; break;
        case 'M': case 'X': out.debug = true; out.other.push_back(token); break;
        case 'N': out.network = value(1); break;
        case 'O': // 0x100375d7: "-OF=" / "-OE=" keep the rest of the token.
            if (token.size() >= 4 && token[3] == '=') {
                const char which = static_cast<char>(std::toupper(static_cast<unsigned char>(token[2])));
                if (which == 'F') out.player_formation = token.substr(4);
                else if (which == 'E') out.other_formation = token.substr(4);
            }
            break;
        case 'F': {
            const auto n = value(10);
            out.frame_divisor = n != 0 ? 181 / n : 0;
            break;
        }
        default: out.other.push_back(token); break;
        }
    }
    return out;
}

namespace {

// 0x10086484 rows: the 3-letter MEK prefixes in chassis order.
constexpr std::array<const char*, 18> kChassisPrefixes{"frm", "ktf", "jnr", "nva", "stm", "mdg", "hlb", "rfl", "smn",
    "tbr", "grg", "whm", "mrd", "whk", "drw", "ele", "tar", "btm"};

template <std::size_t N>
void put_name(std::array<char, N>& field, const std::string& text) {
    field.fill('\0');
    std::copy_n(text.begin(), std::min(text.size(), N - 1), field.begin());
}

} // namespace

ShellStars::ShellStars() {
    // The DLL's static stars: three slots of 100 tons each; the chassis indices do not
    // match the MEKs until FUN_10005687 rewrites them.
    const std::array<const char*, 3> meks{"tbr00std", "drw00std", "frm00std"};
    const std::array<std::int32_t, 3> chassis{12, 0, 1};
    const std::array<std::array<const char*, 3>, 2> pilots{{{"MechWarrior", "Friend 1", "Friend 2"},
        {"Enemy 1", "Enemy 2", "Enemy 3"}}};
    for (std::size_t s = 0; s < 2; ++s) {
        auto& star = stars[s];
        star.slots = star.count = 3;
        star.tons_per_slot = 100;
        for (std::size_t m = 0; m < 3; ++m) {
            star.members[m].chassis = chassis[m];
            put_name(star.members[m].mek, meks[m]);
            put_name(star.members[m].pilot, pilots[s][m]);
        }
    }
}

void ShellStars::set(std::int32_t star, std::int32_t member_index, std::int32_t slots, std::int32_t count,
    std::int32_t tons) {
    if (star >= 0) current = star == 0 ? 0 : 1;
    auto& s = active();
    if (member_index >= 0) s.field_00 = member_index;
    if (slots >= 0) s.slots = std::min(slots, 3);
    if (count >= 0) s.count = std::min(count, 3);
    if (tons >= 0) s.tons_per_slot = tons;
}

std::int32_t ShellStars::member(std::int32_t index, const char* mek, const char* pilot) {
    auto& s = active();
    if (index < 0) index = s.field_04;
    else s.field_04 = index;
    if (index < 0 || index > 2) return -1;
    auto& m = s.members[static_cast<std::size_t>(index)];
    if (pilot) put_name(m.pilot, pilot);
    if (mek) {
        std::size_t row = 0;
        while (row < kChassisPrefixes.size() && strncasecmp(mek, kChassisPrefixes[row], 3) != 0) ++row;
        if (row == kChassisPrefixes.size()) {
            if (index != 0 && s.count == index + 1) { --s.count; return -1; }
            return s.count <= index ? 1 : 0;
        }
        if (s.tons_per_slot < shell_chassis_tons(static_cast<std::int32_t>(row))) return 0;
        std::string name(mek, strnlen(mek, 8));
        if (name.size() == 3) name += "00std"; // DAT_1007987c
        put_name(m.mek, name);
        m.chassis = static_cast<std::int32_t>(row);
    }
    if (s.count == index && s.count < s.slots) ++s.count;
    return -1;
}

void ShellStars::load_sdsc(std::int32_t star, std::span<const std::uint8_t> sdsc) {
    if (sdsc.size() < 0x10) throw std::runtime_error("SDSC shorter than its header");
    const auto field = [&](std::size_t at) {
        return static_cast<std::int32_t>(static_cast<std::uint32_t>(sdsc[at]) | static_cast<std::uint32_t>(sdsc[at + 1]) << 8 |
            static_cast<std::uint32_t>(sdsc[at + 2]) << 16 | static_cast<std::uint32_t>(sdsc[at + 3]) << 24);
    };
    const auto tons = field(4), count = field(8), slots = field(0xc);
    set(star, 0, slots, count, tons);
    for (std::int32_t i = 0; i < count && 0x10 + static_cast<std::size_t>(i + 1) * 0x10 <= sdsc.size(); ++i) {
        char name[17]{};
        std::copy_n(sdsc.begin() + 0x10 + i * 0x10, 16, name);
        (void)member(i, name, nullptr);
    }
    set(star, 0, slots, count, tons);
}

std::optional<ShellBriefing> load_shell_briefing(const Project& project, const std::string& world) {
    // local_24 holds the world, cut to four characters, then "brf2".
    std::string name = world.substr(0, std::min<std::size_t>(4, world.size())) + "brf2.bwd";
    for (auto& c : name) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    const Entry* entry = nullptr;
    for (const auto& e : project.entries())
        if (e.category == "BWD" && e.filename == name) entry = &e;
    if (!entry) return std::nullopt;
    ShellBriefing out;
    for (const auto& chunk : parse_bwd(project.data(*entry))) {
        const auto& p = chunk.payload;
        if (chunk.tag == "SUPS") out.launch_picture = std::string(reinterpret_cast<const char*>(p.data()), strnlen(reinterpret_cast<const char*>(p.data()), p.size()));
        else if (chunk.tag == "SDSC" && out.stars.size() < 2) out.stars.emplace_back(p.begin(), p.end());
        else if (chunk.tag == "PDSC" && p.size() >= 4) {
            out.planet = static_cast<std::int32_t>(p[0] | p[1] << 8 | p[2] << 16 | static_cast<std::uint32_t>(p[3]) << 24);
            // FUN_10019737: three lines, each ended by any character below 0x20.
            std::size_t at = 4;
            for (auto& line : out.lines) {
                while (at < p.size() && p[at] >= 0x20) line += static_cast<char>(p[at++]);
                ++at;
            }
        }
    }
    if (out.stars.size() > 1 && out.stars[1].size() >= 4)
        out.enemy_skill = static_cast<std::int32_t>(out.stars[1][0] | out.stars[1][1] << 8 | out.stars[1][2] << 16 |
            static_cast<std::uint32_t>(out.stars[1][3]) << 24);
    return out;
}

void apply_shell_briefing(ShellStars& stars, const ShellBriefing& briefing, bool load_stars) {
    if (load_stars)
        for (std::size_t i = 0; i < briefing.stars.size(); ++i) stars.load_sdsc(static_cast<std::int32_t>(i), briefing.stars[i]);
    stars.set(0, -1, -1, -1, -1);   // FUN_10005a15(0, -1, ...)
    (void)stars.member(0, nullptr, nullptr); // FUN_10005687(0, 0, 0)
}

std::vector<std::uint8_t> encode_shell_instmap(const Project& project, std::int32_t player_clan, std::int32_t enemy_clan) {
    static constexpr std::array<const char*, 6> kCamouflage{"l1wolfcl", "l1jadefn", "l1gostbr", "l1smojag", "l1novact",
        "l1steelv"};
    std::vector<std::uint8_t> out;
    const auto u32 = [&](std::uint32_t v) { for (int k = 0; k < 4; ++k) out.push_back(static_cast<std::uint8_t>(v >> (8 * k))); };
    const auto u16 = [&](std::uint16_t v) { out.push_back(static_cast<std::uint8_t>(v)); out.push_back(static_cast<std::uint8_t>(v >> 8)); };
    const auto tag = [&](const char* t) { out.insert(out.end(), t, t + 4); };
    std::uint32_t largest = 0;
    tag("BWD"); out.back() = 0; u32(0); u32(0);       // "BWD\0", the size, the largest chunk
    tag("REV"); out.back() = 0; u32(0xc); tag("1.22");
    tag("DTBL"); u32(0x1c); out.resize(out.size() + 0x14, 0);
    largest = 0x1c;
    const auto bitmap = [&](const char* name, std::uint16_t texture) {
        // FUN_1002acc0(8, name): MAPTABLE.TBL (TABL 8), case-insensitively, or -1.
        std::int32_t id = -1;
        for (const auto& e : project.entries())
            if (e.category == "TABL" && e.id == 8)
                if (const auto found = parse_tabl_directory(project.data(e)).find(name)) id = *found;
        const auto length = std::strlen(name) + 1;
        const auto size = static_cast<std::uint32_t>((length + 0x16) & ~std::size_t{3});
        largest = std::max(largest, size);
        const auto start = out.size();
        tag("BMPJ"); u32(size); u16(static_cast<std::uint16_t>(id));
        out.insert(out.end(), name, name + length);
        out.resize(start + size, 0);
        tag("BMID"); u32(0xc); u16(texture); u16(0xffff);
    };
    bitmap(kCamouflage[static_cast<std::size_t>(std::clamp(player_clan, 0, 5))], 0x114);
    bitmap(kCamouflage[static_cast<std::size_t>(std::clamp(enemy_clan, 0, 5))], 0x115);
    bitmap("jscamoia", 0x101);
    const auto total = static_cast<std::uint32_t>(out.size());
    for (int k = 0; k < 4; ++k) {
        out[4 + static_cast<std::size_t>(k)] = static_cast<std::uint8_t>(total >> (8 * k));
        out[8 + static_cast<std::size_t>(k)] = static_cast<std::uint8_t>(largest >> (8 * k));
    }
    return out;
}

} // namespace mech2
