// MW2.DLL's exit statistics (MW2CAR.CFG, FUN_10044580) and MW2SHELL's debrief scoring
// (FUN_1000dd8d). With a game directory argument, the shipped files are checked too.
#include "mech2/debrief.hpp"
#include "mech2/shell_career.hpp"
#include "mech2/shell_params.hpp"
#include "mech2/native_ai.hpp"

#include <cstdlib>
#include <string>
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

void career() {
    auto pilots = default_career();
    check(pilots.size() == 20 && pilots[9].clan == 0 && pilots[10].clan == 1, "FUN_10020060 default clans");
    pilots[3].name = {'H', 'O', 'B', 'B', 'E', 'S'};
    pilots[3].honor = 1234;
    const auto bytes = encode_career(pilots);
    check(bytes.size() == 1200, "MW2REG.CFG is 20 x 0x3c bytes");
    check(bytes[3 * 0x3c + 0x28] == 'H' && bytes[3 * 0x3c + 0x14] == 0xd2, "name at +0x28, honor at +0x14");
    check(encode_career(decode_career(bytes)) == bytes, "MW2REG.CFG round-trips");

    check(shell_campaign(0).size() == 16 && std::string(shell_campaign(0)[8].world) == "amy_SCN1" &&
        shell_campaign(0)[8].ranked, "campaign 0 entry 8 is the ranked amy_SCN1");
    check(shell_campaign(2).empty(), "clan 2 has no campaign");
    check(std::string(shell_rank_name(0)) == "Mechwarrior" && std::string(shell_rank_name(8)) == "Khan",
        "0x10087ae8 ranks");

    ShellDifficulty difficulty;
    difficulty.bytes[3] = difficulty.bytes[4] = difficulty.bytes[5] = 1;
    MissionResults results;
    results.status = 2;
    results.end = 300;
    results.orders = {{true, 1, 0, 125, 1, "Destroy\t  First Star "}, {true, 1, 0, 61, 1, "b"},
        {false, 2, 0, -1, 0, "c"}, {true, 7, 0, 3700, 0, "d"}};
    const auto rows = native_debrief_objectives(results);
    check(rows[0].objective == "b" && rows[0].time == "01:01" && rows[3].time == "DNF",
        "FUN_1000dcf6 sorts by time with DNF last");
    check(rows[1].objective == "Destroy First Star " && rows[1].type == "Primary Objective",
        "FUN_1000e8de compresses whitespace");
    check(rows[2].time == "01:40" && rows[2].type == "Unknown", "minutes wrap at an hour; unknown priority");
    check(rows[3].status == "Failed" && rows[3].type == "Secondary Objective", "failed secondary");

    PilotRecord pilot;
    pilot.clan = 0;
    pilot.mission = 8; // amy_SCN1, a Trial
    pilot.rank = 7;
    pilot.honor = 100;
    NativeMissionStats stats;
    stats.player_shots = 4;
    const auto back = native_shell_mission_return(0, pilot, difficulty, stats, results);
    check(back.rank_gain == 2 && pilot.rank == 8, "FUN_1000f075: two primaries, capped at Khan");
    check(pilot.mission == 9 && pilot.honor == 100 + back.debrief.honor && back.career_honor == pilot.honor,
        "the campaign advances and career honor grows");
    check(pilot.shots == 4, "the pilot record takes the shots");
    PilotRecord trial = pilot;
    trial.mission = 9; // Not a Trial.
    check(native_rank_gain(trial, difficulty, results) == 0, "only ranked missions promote");
    PilotRecord instant{};
    (void)native_shell_mission_return(2, instant, difficulty, stats, results);
    check(instant.mission == 0 && instant.rank == 0 && instant.honor > 0, "mode 2 keeps rank and campaign");
    results.status = 3;
    PilotRecord failed{};
    failed.mission = 8;
    (void)native_shell_mission_return(0, failed, difficulty, stats, results);
    check(failed.mission == 8 && failed.honor == 0, "a failed mission does not advance");
    std::cout << "[PASS] MW2REG.CFG pilots, campaign tables, FUN_1000f075 and FUN_1000f159\n";
}

void params() {
    ShellParams p;
    p.command_line.fill('Z');
    set_shell_command_line(p, "amy_SCN1");
    check(std::string(p.command_line.data()) == "amy_SCN1 -b=xxxxxxxx.xxx" && p.command_line[25] == 'Z',
        "FUN_10021782's strcpy leaves the old tail");
    check(shell_command_mission(p) == "amy_SCN1", "FUN_10021640 keeps the first word");
    const auto line = parse_sim_command_line("amy_SCN1 -b=xxxxxxxx.xxx,/d -n=3 -F=20 -Q");
    check(line.mission == "amy_SCN1" && line.briefing == "xxxxxxxx.xxx" && line.debug && line.network == 3 &&
        line.frame_divisor == 9 && line.other == std::vector<std::string>{"-Q"}, "FUN_100373e0 tokens and options");
    check(parse_sim_command_line("-N -F x").network == 1 && parse_sim_command_line("-F").frame_divisor == 18 &&
        parse_sim_command_line("-F x").mission == "x", "-N defaults to 1, -F to 181 / 10");
    {
        ShellParams f;
        set_shell_command_line(f, "amy_SCN1");
        f.stars[0].field_00 = 5;
        f.stars[1].field_00 = 2;
        append_shell_formations(f);
        check(std::string(f.command_line.data()) == "amy_SCN1 -b=xxxxxxxx.xxx -of=wedge",
            "FUN_10005ac1 adds -oe= only for an enemy star with members");
        f.stars[1].count = 3;
        set_shell_command_line(f, "amy_SCN1");
        append_shell_formations(f);
        const auto parsed = parse_sim_command_line(f.command_line.data());
        check(parsed.player_formation == "wedge" && parsed.other_formation == "lineabreast" && parsed.other.empty(),
            "SimMain's OF= / OE= options (0x100375d7)");
        check(parse_sim_command_line("x -g=launch").launch_animation == "launch", "-G= names the loading animation");
    }
    check(shell_chassis_tons(0) == 20 && shell_chassis_tons(14) == 100 && shell_chassis_tons(18) == 0, "chassis tonnage");
    std::cout << "[PASS] mw2prm.cfg command line and SimMain's parser\n";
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
    const auto reg = read(directory / "MW2REG.CFG");
    if (reg.size() < 1200) return;
    const auto pilots = decode_career(reg);
    const auto& toad = pilots[10];
    check(toad.clan == 1 && toad.mission == 6 && toad.honor == 1606 && toad.kills == 10 && toad.hits == 615 &&
        toad.shots == 1214, "shipped MW2REG.CFG pilot 10");
    check(toad.name[0] == 0 && std::string(toad.name.data() + 1) == "REEBIRTHTOAD", "a deleted pilot's cleared name");
    check(encode_career(pilots) == std::vector<std::uint8_t>(reg.begin(), reg.begin() + 1200), "shipped MW2REG.CFG round-trips");
    std::cout << "[PASS] Shipped MW2REG.CFG\n";
    const auto prm = read(directory / "MW2PRM.CFG");
    if (prm.size() < kShellParamsSize) return;
    auto params = decode_shell_params(prm);
    check(params.message == 0x402 && params.mode == 2 && params.pilot == -1, "shipped mw2prm.cfg header");
    check(params.stars[0].slots == 3 && params.stars[0].count == 1 && params.stars[0].tons_per_slot == 100 &&
        std::string(params.stars[0].members[0].mek.data()) == "mdg00std" && params.stars[0].members[0].chassis == 5,
        "shipped player star: one Mad Dog in three 100-ton slots");
    check(std::string(params.stars[1].members[2].mek.data()) == "ktf01std" && params.stars[1].field_04 == 2,
        "shipped enemy star");
    check(shell_command_mission(params) == "exittos", "the shell's quit command line");
    check(encode_shell_params(params) == std::vector<std::uint8_t>(prm.begin(), prm.begin() + kShellParamsSize),
        "mw2prm.cfg round-trips");
    const auto star = debrief_star(params.stars[0]);
    check(star.slots == 3 && star.member_tons == std::vector<std::int32_t>{60}, "a Mad Dog is 60 tons");
    std::cout << "[PASS] Shipped mw2prm.cfg\n";
}

} // namespace

int main(int argc, char** argv) {
    layout();
    counters();
    scoring();
    career();
    params();
    if (argc > 1) shipped(argv[1]);
    return 0;
}
