// MW2.DLL's exit statistics (MW2CAR.CFG, FUN_10044580) and MW2SHELL's debrief scoring
// (FUN_1000dd8d). With a game directory argument, the shipped files are checked too.
#include "mech2/debrief.hpp"
#include "mech2/native_ai.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <vector>

using namespace mech2;

namespace {

void check(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}

std::vector<std::uint8_t> read(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

void layout() {
    NativeMissionStats stats;
    stats.player_mech_kills = {1, 2, 3};
    stats.player_shots = 0x1234;
    stats.player_mech_hits = {4, 5, 6};
    stats.player_state = 4;
    stats.visible_mechs_destroyed = {7, 8, 9};
    stats.team_mech_hits = {10, 11, 12};
    stats.team_losses = 13;
    stats.mechs_at_start = {14, 15, 16};
    stats.player_other_kills = {17, 18, 19};
    stats.kills[9] = 20;
    stats.net_winner = -1;
    const auto bytes = encode_mission_stats(stats);
    check(bytes.size() == 0xd6, "MW2CAR.CFG is 0xd6 bytes (FUN_1003e4c0)");
    const auto at = [&](std::size_t o) { return bytes[o] | bytes[o + 1] << 8; };
    check(at(0x0b) == 1 && at(0x07) == 2 && at(0x09) == 3, "player mech kills: friendly +0x0b, enemy +0x07, neutral +0x09");
    check(at(0x13) == 0x1234 && bytes[0x1d] == 4, "shots +0x13 and the player state byte +0x1d");
    check(at(0x19) == 4 && at(0x15) == 5 && at(0x17) == 6, "player hits +0x19/+0x15/+0x17");
    check(at(0x22) == 7 && at(0x1e) == 8 && at(0x20) == 9, "visible mech kills +0x22/+0x1e/+0x20");
    check(at(0x2c) == 10 && at(0x30) == 11 && at(0x2e) == 12, "team hits +0x2c/+0x30/+0x2e");
    check(at(0x34) == 13, "team losses +0x34");
    check(at(0x38) == 14 && at(0x3c) == 15 && at(0x3a) == 16, "mech census +0x38/+0x3c/+0x3a");
    check(at(0x48) == 17 && at(0x44) == 18 && at(0x46) == 19, "other mover kills +0x48/+0x44/+0x46");
    check(at(0x52 + 18) == 20, "kill matrix +0x52, [killer * 8 + victim]");
    check(bytes[0xd2] == 0xff && bytes[0xd5] == 0xff, "net winner -1 at +0xd2");
    check(encode_mission_stats(decode_mission_stats(bytes)) == bytes, "MW2CAR.CFG round-trips");
    std::cout << "[PASS] MW2CAR.CFG statistics layout\n";
}

void counters() {
    NativeAiWorld world;
    world.teams.resize(3);
    world.teams[0].alliance = 0;
    world.teams[1].alliance = 1;
    world.teams[2].alliance = 2;
    for (int i = 0; i < 4; ++i) {
        NativeAiMover m;
        m.id = i;
        m.team = i == 0 || i == 1 ? 0 : i == 2 ? 1 : 2;
        world.movers.push_back(m);
    }
    world.movers[2].sensor_flags = 0x400; // Seen by the player's sensors.
    world.player = 0;
    NativeMissionStats stats;
    native_stats_start(stats, world);
    check(stats.player_state == 1 && stats.net_winner == -1, "SimMain start state");
    check(stats.mechs_at_start[0] == 2 && stats.mechs_at_start[1] == 1 && stats.mechs_at_start[2] == 1,
        "FUN_1003d450 census by FUN_10019400 alliance");
    native_stats_shot(stats, world, 0);
    native_stats_shot(stats, world, 1);
    native_stats_shot(stats, world, 2);
    check(stats.player_shots == 1 && stats.team_shots == 2, "FUN_10041510: the player's team includes the player");
    native_stats_mech_hit(stats, world, 0, 2);
    native_stats_mech_hit(stats, world, 2, 1);
    check(stats.player_mech_hits[1] == 1 && stats.team_mech_hits[1] == 1, "FUN_100427b0 hits by alliance");
    check(stats.team_hits_taken == 1 && stats.player_hits_taken == 0, "hits taken by the player's team");
    native_stats_mover_destroyed(stats, world, 0, 2, false, false);
    check(stats.player_mech_kills[1] == 1 && stats.visible_mechs_destroyed[1] == 1, "FUN_10016690 kill counts");
    check(stats.kills[2] == 1, "kill matrix [killer 0 * 8 + victim 2]");
    native_stats_mover_destroyed(stats, world, 2, 3, false, false);
    check(stats.visible_mechs_destroyed[2] == 0, "a victim the player never saw is not a visible kill");
    native_stats_mover_destroyed(stats, world, 2, 1, true, false);
    check(stats.team_aborts == 1 && stats.team_losses == 0, "a phase-5 wingman counts at +0x36");
    native_stats_mover_destroyed(stats, world, 2, 0, true, true);
    check(stats.player_state == 4 && stats.team_losses == 1, "DAT_1017ee04 turns the player's abort into a loss");
    std::cout << "[PASS] FUN_10041510/FUN_100427b0/FUN_10016690 statistics\n";
}

void scoring() {
    ShellDifficulty difficulty;
    difficulty.bytes[3] = difficulty.bytes[4] = 1;
    difficulty.bytes[5] = 2; // HARD 1.3
    NativeMissionStats stats;
    stats.visible_mechs_destroyed[1] = 3;   // 750
    stats.player_mech_kills[1] = 2;
    stats.visible_others_destroyed[1] = 2;  // 250
    stats.player_shots = 10;
    stats.player_mech_hits[1] = 7;          // 70%: 750
    stats.team_losses = 1;                  // -4000
    MissionResults results;
    results.status = 2;
    results.orders = {{true, 1, 0, 10, 1, "a"}, {true, 2, 0, 20, 0, "b"}, {true, 4, 0, 30, 0, "c"}, {false, 4, 0, -1, 0, "d"}};
    const DebriefStar star{3, 100, {85, 65, 100}}; // 50 spare tons: 1250
    auto debrief = native_debrief(difficulty, stats, results, star);
    // 5000 + 1500 + 500 - 4000 + 750 + 250 + 1250 + 750 = 6000, then __ftol(6000 * 1.3).
    check(debrief.honor == 7800, "FUN_1000dd8d honor with the HARD multiplier");
    check(debrief.lines[1].text == "Secondary Objective Completed: 1500 (x1)", "multiplier-first argument order");
    check(debrief.career.kills == 3 && debrief.career.hits == 7 && debrief.career.shots == 10,
        "pilot record: +0x1e kills plus +0x44 vehicles, hits and shots");
    stats.player_mech_hits[1] = 11; // Above 1.0: no line and no bonus.
    debrief = native_debrief(difficulty, stats, results, star);
    check(debrief.honor == static_cast<std::int32_t>(5250 * 1.3), "a hit ratio above 1.0 is skipped");
    results.orders[0].succeeded = false;
    stats.player_mech_hits[1] = 7;
    check(native_debrief(difficulty, stats, results, star).lines[0].points == 0, "a failed primary objective zeroes completion");
    results.status = 4; // Time exceeded: no multiplier, the sum stands.
    check(native_debrief(difficulty, stats, results, star).honor == 5000 - 5000 + 1500 + 500 + 750 + 250 + 1250 + 750,
        "time exceeded keeps the unmultiplied sum and drops wingman deaths");
    results.status = 3;
    check(native_debrief(difficulty, stats, results, star).honor == 0, "a failed mission earns no honor");
    results.status = 2;
    difficulty.bytes[4] = 0;
    check(native_debrief(difficulty, stats, results, star).honor == 0, "altered heat tracking earns no honor");
    difficulty.bytes[4] = 1;
    difficulty.bytes[0] = 1;
    check(native_debrief(difficulty, stats, results, star).honor == 0, "altered reality earns no honor");
    std::cout << "[PASS] FUN_1000dd8d debrief scoring\n";
}

void shipped(const std::filesystem::path& directory) {
    const auto car = read(directory / "MW2CAR.CFG");
    const auto msn = read(directory / "MW2MSN.CFG");
    const auto dif = read(directory / "MW2DIF.CFG");
    if (car.size() < 0x50 || msn.empty() || dif.size() < 0x17) return;
    auto padded = car;
    padded.resize(kMissionStatsSize);
    const auto stats = decode_mission_stats(padded);
    check(stats.player_shots == 14 && stats.player_mech_hits[1] == 2, "shipped MW2CAR.CFG: 14 shots, 2 enemy hits");
    const auto difficulty = decode_shell_difficulty(dif);
    check(!difficulty.altered_reality() && difficulty.heat_tracking() && difficulty.level() == 1,
        "shipped MW2DIF.CFG: medium, heat tracking, unaltered");
    const auto debrief = native_debrief(difficulty, stats, decode_mission_results(msn));
    check(debrief.honor == 0 && debrief.lines.back().text == "Mission Failed:  NO HONOR ACQUIRED",
        "the shipped failed mission earns no honor");
    std::cout << "[PASS] Shipped MW2CAR/MW2MSN/MW2DIF debrief\n";
}

} // namespace

int main(int argc, char** argv) {
    layout();
    counters();
    scoring();
    if (argc > 1) shipped(argv[1]);
    return 0;
}
