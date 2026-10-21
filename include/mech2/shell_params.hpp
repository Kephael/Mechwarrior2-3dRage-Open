#pragma once

#include "mech2/debrief.hpp"

#include <array>
#include <optional>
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
// FUN_10021782: the mission (or "exittos" to quit), " -b=" and DAT_10089400: the
// briefing's SUPS launch picture, "xxxxxxxx.xxx" until one is read. The copy is a strcpy
// over the old line, so bytes past the new terminator remain.
void set_shell_command_line(ShellParams& params, const std::string& mission,
    const std::string& briefing = "xxxxxxxx.xxx");
// FUN_10021640 keeps the line up to the first character <= ' '.
[[nodiscard]] std::string shell_command_mission(const ShellParams& params);

// The chassis table at 0x10086480 (stride 0x18): the clip code (awo<code>tbl, awosc<code>),
// the MEK prefix, the model and display names, tons, and the DATABASE sample the mech lab
// plays for it (0x10086494, FUN_1001512d; -1 none).
struct ShellChassis {
    const char* code;
    const char* prefix;
    const char* model;
    const char* name;
    std::int32_t tons;
    std::int32_t sound;
};
[[nodiscard]] const ShellChassis* shell_chassis(std::int32_t chassis) noexcept; // nullptr outside 0..17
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
    std::string launch_animation;      // -G=..., DAT_1017ecbc: the loading screen's animation.
    bool debug{};                      // -D, also set by -M and -X (DAT_10184838).
    std::int32_t network{};            // -N[=n] (DAT_101842dc).
    std::int32_t frame_divisor{};      // -F[=n]: DAT_1017efb4 = 181 / n (n defaults to 10).
    std::string player_formation;      // -OF=name, DAT_1018e918 (0x1003760b).
    std::string other_formation;       // -OE=name, DAT_1018e91c: every other team.
    std::vector<std::string> other;    // Options the port does not model, verbatim.
};
[[nodiscard]] SimCommandLine parse_sim_command_line(const std::string& line);
// FUN_10005ac1 (from FUN_10021782 unless the message is 0x414 or 0x402): appends
// " -of=<player star formation>" and, when the enemy star has members (+0x0c), " -oe=<its
// formation>"; record +0x00 indexes the names at 0x100797fc.
void append_shell_formations(ShellParams& params);

// The shell's two stars (0x10079660 player, 0x100796e0 enemy) and DAT_10079760, the one
// the star functions act on. They start as the DLL's static data.
struct ShellStars {
    std::array<ShellStarRecord, 2> stars;
    std::int32_t current{0};
    ShellStars();
    [[nodiscard]] ShellStarRecord& active() noexcept { return stars[static_cast<std::size_t>(current)]; }
    // FUN_10005a15(star, member, slots, count, tons): negative arguments leave a field;
    // slots and count are clamped to 3.
    void set(std::int32_t star, std::int32_t member, std::int32_t slots, std::int32_t count, std::int32_t tons);
    // FUN_10005687(member, mek, pilot) on the active star (member < 0: its +0x04). A
    // 3-letter MEK gets "00std"; a chassis heavier than +0x10 is refused (0) and the member
    // keeps its old contents. Setting member == count while count < slots grows the star.
    std::int32_t member(std::int32_t index, const char* mek, const char* pilot);
    // FUN_100196a0: an SDSC payload {+0, tons per slot, count, slots, 16-byte MEKs}.
    void load_sdsc(std::int32_t star, std::span<const std::uint8_t> sdsc);
};

// FUN_10019737's mission briefing: <first four letters of the world>brf2.BWD in MW2.PRJ.
struct ShellBriefing {
    std::string launch_picture;            // SUPS: copied to DAT_10089400 (the "-b=" value).
    std::vector<std::vector<std::uint8_t>> stars; // SDSC payloads: the player's, then the enemy's.
    std::int32_t enemy_skill{-1};          // The second SDSC's +0 (DAT_1007618c).
    std::int32_t planet{-1};               // PDSC +0, aplanNN index (1-based).
    std::array<std::string, 3> lines;      // PDSC text, up to three lines.
};
class Project;
[[nodiscard]] std::optional<ShellBriefing> load_shell_briefing(const Project& project, const std::string& world);
// FUN_10019737(world, load_stars, ...): applies a briefing to the stars.
void apply_shell_briefing(ShellStars& stars, const ShellBriefing& briefing, bool load_stars);

// FUN_10001f1f: instmap1.bwd for a Trial. Header {"BWD", size, largest chunk}, REV "1.22",
// an empty DTBL, then BMPJ {CEL id (FUN_1002acc0), name} + BMID {texture, -1} for 0x114
// (the player's camouflage), 0x115 (the enemy's) and 0x101 (jscamoia). `clan` indexes
// 0x100761d8: l1wolfcl, l1jadefn, l1gostbr, l1smojag, l1novact, l1steelv. The original
// leaves stack bytes after each name; the port writes zeros.
[[nodiscard]] std::vector<std::uint8_t> encode_shell_instmap(const Project& project, std::int32_t player_clan,
    std::int32_t enemy_clan);

} // namespace mech2
