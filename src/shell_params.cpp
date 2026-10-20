#include "mech2/shell_params.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstring>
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

void set_shell_command_line(ShellParams& params, const std::string& mission) {
    const std::string line = mission + " -b=" + "xxxxxxxx.xxx"; // 0x10089420, 0x10089400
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

std::int32_t shell_chassis_tons(std::int32_t chassis) noexcept {
    static constexpr std::array<std::int32_t, 18> tons{20, 30, 35, 50, 55, 60, 65, 65, 70, 75, 80, 80, 85, 85,
        100, 100, 100, 100};
    return chassis >= 0 && chassis < static_cast<std::int32_t>(tons.size()) ? tons[static_cast<std::size_t>(chassis)] : 0;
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
        case 'D': out.debug = true; break;
        case 'M': case 'X': out.debug = true; out.other.push_back(token); break;
        case 'N': out.network = value(1); break;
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

} // namespace mech2
