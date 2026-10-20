#pragma once

#include "mech2/mission_orders.hpp"
#include "mech2/mission_stats.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace mech2 {

// MW2DIF.CFG: 0x17 bytes the shell reads into DAT_10087f90 (FUN_100027d0).
struct ShellDifficulty {
    std::array<std::uint8_t, 0x17> bytes{};
    // FUN_1000dca0: byte 0 or 1 equal to 1, or byte 3 zero.
    [[nodiscard]] bool altered_reality() const noexcept { return bytes[0] == 1 || bytes[1] == 1 || bytes[3] == 0; }
    [[nodiscard]] bool heat_tracking() const noexcept { return bytes[4] != 0; } // +4
    [[nodiscard]] std::uint8_t level() const noexcept { return bytes[5]; }      // +5: 0 easy, 1 medium, 2 hard
};
[[nodiscard]] ShellDifficulty decode_shell_difficulty(std::span<const std::uint8_t> bytes);

// The player's star record (FUN_100059ce(0), 0x10079660): +0x08 slots, +0x10 tons per
// slot, and each member's chassis tonnage (0x10086490, stride 0x18).
struct DebriefStar {
    std::int32_t slots{};
    std::int32_t tons_per_slot{};
    std::vector<std::int32_t> member_tons;
};

struct DebriefLine {
    std::string text;           // The line, without the shell's \g/\b column codes.
    std::int32_t points{};      // The right-hand column (0 for text-only lines).
    bool scored{};              // Whether the line has a points column.
    // The shell's own text (0x1007d81c..): with \n, \t and \c, and for a scored line
    // everything before "\g350\b<width><points>\n" (shell_debrief_markup).
    std::string markup;
};

// Pilot-record increments (DAT_10087c48): +0x18 kills, +0x1c hits, +0x20 shots.
struct DebriefCareer {
    std::int32_t kills{};
    std::int32_t hits{};
    std::int32_t shots{};
};

struct Debrief {
    std::vector<DebriefLine> lines;
    std::int32_t honor{};       // FUN_1000dd8d's return.
    DebriefCareer career;
};

// MW2SHELL FUN_1000dd8d: mission honor from mw2msn.cfg, the first 0x50 bytes of
// MW2CAR.CFG (the shell reads only those, 0x1000f24a), MW2DIF.CFG and the player's star.
[[nodiscard]] Debrief native_debrief(const ShellDifficulty& difficulty, const NativeMissionStats& stats,
    const MissionResults& results, const DebriefStar& star = {});

} // namespace mech2
