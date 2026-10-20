#pragma once

#include "mech2/debrief.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace mech2 {

// A star as MW2SHELL keeps it (0x10079660 the player's, 0x100796e0 the enemy's; 0x80 bytes).
struct ShellStarMember {
    std::int32_t chassis{};            // +0x00: index into 0x10086484 (shell_chassis_tons).
    std::array<char, 16> mek{};        // +0x04, e.g. "mdg00std".
    std::array<char, 16> pilot{};      // +0x14
};
struct ShellStarRecord {
    std::int32_t field_00{};
    std::int32_t field_04{};           // 2 on the shipped enemy star.
    std::int32_t slots{};              // +0x08
    std::int32_t count{};              // +0x0c members in use
    std::int32_t tons_per_slot{};      // +0x10
    std::array<ShellStarMember, 3> members{}; // +0x14, 0x24 bytes each
};

// mw2prm.cfg (0x10061778, 0x218 bytes): written by FUN_10021782 as the shell hands over to
// SimMain and read back by FUN_10021640 on its return. MECH2.EXE passes +0x118 to SimMain.
struct ShellParams {
    std::int32_t message{};            // +0x000: the shell state to resume (posted as 0x410).
    std::int32_t mode{};               // +0x004: 0/1 campaigns, 2 no career (FUN_1000f159).
    std::int32_t flag{};               // +0x008: a byte widened to a dword.
    std::int32_t player_star_current{};// +0x00c: DAT_10079760 == the player's star (FUN_100055d0).
    std::array<ShellStarRecord, 2> stars{}; // +0x010 and +0x090
    std::int32_t ui_state{};           // +0x110: DAT_1005f148.
    std::int32_t pilot{-1};            // +0x114: MW2REG.CFG slot, or -1.
    std::array<char, 0x100> command_line{}; // +0x118: "<mission> -b=xxxxxxxx.xxx"; stale bytes stay.
};
inline constexpr std::size_t kShellParamsSize = 0x218;

[[nodiscard]] ShellParams decode_shell_params(std::span<const std::uint8_t> bytes);
[[nodiscard]] std::vector<std::uint8_t> encode_shell_params(const ShellParams& params);
// FUN_10021782: the mission (or "exittos" to quit) followed by " -b=" and "xxxxxxxx.xxx".
// The copy is a strcpy over the old line, so bytes past the new terminator remain.
void set_shell_command_line(ShellParams& params, const std::string& mission);
// FUN_10021640 keeps the line up to the first character <= ' '.
[[nodiscard]] std::string shell_command_mission(const ShellParams& params);

// 0x10086490: chassis tonnage by index (stride 0x18), 18 chassis; 0 outside.
[[nodiscard]] std::int32_t shell_chassis_tons(std::int32_t chassis) noexcept;
// FUN_1000dd8d's underweight inputs from a star record.
[[nodiscard]] DebriefStar debrief_star(const ShellStarRecord& star);

// SimMain's command line (FUN_100373e0): tokens split on ' ' and ','. A token starting
// with '/' or '-' is an option keyed by its upper-cased second character; any other token
// is the mission (the last one wins).
struct SimCommandLine {
    std::string mission;
    std::string briefing;              // -B=..., DAT_1017ecb8 (the shell passes "xxxxxxxx.xxx").
    bool debug{};                      // -D, also set by -M and -X (DAT_10184838).
    std::int32_t network{};            // -N[=n] (DAT_101842dc).
    std::int32_t frame_divisor{};      // -F[=n]: DAT_1017efb4 = 181 / n (n defaults to 10).
    std::vector<std::string> other;    // Options the port does not model, verbatim.
};
[[nodiscard]] SimCommandLine parse_sim_command_line(const std::string& line);

} // namespace mech2
