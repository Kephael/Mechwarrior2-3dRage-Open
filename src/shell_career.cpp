#include "mech2/shell_career.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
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

constexpr std::array<CampaignMission, kCampaignMissions> kClan0{{
    {"yellSCN1", false, "Pyre Light"}, {"oranSCN1", false, "Flame Tongue "}, {"tealSCN1", false, "Blade Splint"},
    {"taupSCN1", false, "Temper Edge"}, {"jennSCN1", true, "Trial 1"}, {"sablSCN1", false, "Sable Flame"},
    {"greySCN1", false, "Burning Chrome"}, {"browSCN1", false, "Scorching Sand"}, {"amy_SCN1", true, "Trial 2"},
    {"silvSCN1", false, "Silver Staff"}, {"aquaSCN1", false, "Aquiline Fire"}, {"kim_SCN1", true, "Trial 3"},
    {"cyanSCN1", false, "Cold Crescent"}, {"maroSCN1", false, "Velvet Hammer"}, {"goldSCN1", false, "Golden Spade"},
    {"irenSCN1", true, "Trial 4"},
}};
constexpr std::array<CampaignMission, kCampaignMissions> kClan1{{
    {"pinkSCN1", false, "Silent Thunder"}, {"greeSCN1", false, "Arkham Bridge"}, {"red_SCN1", false, "Mirror Cage"},
    {"fuchSCN1", false, "Bone Machine"}, {"cindSCN1", true, "Trial 1"}, {"rustSCN1", false, "Bouk Obelisk"},
    {"umbeSCN1", false, "Umber Wall"}, {"tan_SCN1", false, "Rogue Chariot"}, {"heidSCN1", true, "Trial 2"},
    {"plumSCN1", false, "Plum Wine"}, {"whitSCN1", false, "Rust Heart"}, {"jillSCN1", true, "Trial 3"},
    {"puceSCN1", false, "Armor Veil"}, {"blonSCN1", false, "Iron Piston"}, {"bronSCN1", false, "Bronze Anvil"},
    {"marySCN1", true, "Trial 4"},
}};
constexpr std::array<const char*, 9> kRanks{"Mechwarrior", "Star Commander", "Nova Commander", "Star Captain",
    "Nova Captain", "Star Colonel", "Nova Colonel", "Galaxy Commander", "Khan"};

// FUN_1000e8de.
std::string compress_whitespace(const std::string& text) {
    std::string out;
    bool space = false;
    for (const char c : text) {
        if (static_cast<signed char>(c) <= 0x20) {
            if (!space) out += ' ';
            space = true;
        } else {
            out += c;
            space = false;
        }
    }
    return out;
}

} // namespace

std::vector<PilotRecord> decode_career(std::span<const std::uint8_t> bytes) {
    if (bytes.size() < kPilotRecordSize * kCareerPilots) throw std::runtime_error("MW2REG.CFG shorter than 20 records");
    std::vector<PilotRecord> pilots(kCareerPilots);
    for (std::size_t i = 0; i < kCareerPilots; ++i) {
        const auto r = bytes.subspan(i * kPilotRecordSize, kPilotRecordSize);
        auto& p = pilots[i];
        p.exists = s32(r, 0x00);
        p.selected = s32(r, 0x04);
        p.clan = s32(r, 0x08);
        p.mission = s32(r, 0x0c);
        p.rank = s32(r, 0x10);
        p.honor = s32(r, 0x14);
        p.kills = s32(r, 0x18);
        p.hits = s32(r, 0x1c);
        p.shots = s32(r, 0x20);
        p.field_24 = s32(r, 0x24);
        std::copy_n(r.begin() + 0x28, p.name.size(), reinterpret_cast<std::uint8_t*>(p.name.data()));
        p.field_38 = 0; // FUN_10020060 clears +0x38 after reading.
    }
    return pilots;
}

std::vector<std::uint8_t> encode_career(std::span<const PilotRecord> pilots) {
    std::vector<std::uint8_t> out(kPilotRecordSize * kCareerPilots);
    for (std::size_t i = 0; i < std::min(pilots.size(), kCareerPilots); ++i) {
        const auto& p = pilots[i];
        const std::size_t at = i * kPilotRecordSize;
        put32(out, at + 0x00, p.exists);
        put32(out, at + 0x04, p.selected);
        put32(out, at + 0x08, p.clan);
        put32(out, at + 0x0c, p.mission);
        put32(out, at + 0x10, p.rank);
        put32(out, at + 0x14, p.honor);
        put32(out, at + 0x18, p.kills);
        put32(out, at + 0x1c, p.hits);
        put32(out, at + 0x20, p.shots);
        put32(out, at + 0x24, p.field_24);
        std::copy_n(reinterpret_cast<const std::uint8_t*>(p.name.data()), p.name.size(), out.begin() + static_cast<std::ptrdiff_t>(at + 0x28));
        put32(out, at + 0x38, p.field_38);
    }
    return out;
}

std::vector<PilotRecord> default_career() {
    std::vector<PilotRecord> pilots(kCareerPilots);
    for (std::size_t i = 10; i < kCareerPilots; ++i) pilots[i].clan = 1;
    return pilots;
}

void native_create_pilot(PilotRecord& pilot, const std::string& name, std::uint32_t random) {
    pilot.exists = 1;
    pilot.selected = 1;
    pilot.mission = 0;
    pilot.rank = 0;
    // fild rand(); fdiv 32767.0; fmul 1000.0; fadd 1000.0; __ftol.
    pilot.honor = static_cast<std::int32_t>(static_cast<double>(random) / 32767.0 * 1000.0 + 1000.0);
    pilot.kills = pilot.hits = pilot.shots = pilot.field_24 = 0;
    // FUN_10016ea1 takes at most 14 characters; the record keeps the rest of its bytes.
    const auto length = std::min<std::size_t>(name.size(), 14);
    for (std::size_t i = 0; i < length; ++i)
        pilot.name[i] = static_cast<char>(std::toupper(static_cast<unsigned char>(name[i])));
    pilot.name[length] = '\0';
}

void native_delete_pilot(PilotRecord& pilot) noexcept {
    pilot.exists = 0;
    pilot.name[0] = '\0';
}

std::span<const CampaignMission> shell_campaign(std::int32_t clan) noexcept {
    if (clan == 0) return kClan0;
    if (clan == 1) return kClan1;
    return {};
}

const char* shell_rank_name(std::int32_t rank) noexcept {
    return rank >= 0 && rank < static_cast<std::int32_t>(kRanks.size()) ? kRanks[static_cast<std::size_t>(rank)] : "";
}

std::int32_t native_rank_gain(const PilotRecord& pilot, const ShellDifficulty& difficulty,
    const MissionResults& results) {
    // Clan 2 is checked; other values index 0x10078bc0 unchecked, which the port refuses.
    const auto campaign = shell_campaign(pilot.clan);
    if (pilot.clan == 2 || pilot.mission < 0 || static_cast<std::size_t>(pilot.mission) >= campaign.size()) return 0;
    if (!campaign[static_cast<std::size_t>(pilot.mission)].ranked || difficulty.altered_reality() ||
        results.status != 2 || difficulty.bytes[4] != 1)
        return 0;
    return static_cast<std::int32_t>(std::count_if(results.orders.begin(), results.orders.end(),
        [](const auto& order) { return order.priority == 1 && order.succeeded; }));
}

std::vector<DebriefObjectiveRow> native_debrief_objectives(const MissionResults& results) {
    std::vector<const MissionResultOrder*> sorted;
    for (const auto& order : results.orders) sorted.push_back(&order);
    // FUN_1000dcf6 under the CRT qsort: by status time, DNF (negative) last. The CRT's
    // order among equal times is not reproduced; ties keep the file's order.
    std::stable_sort(sorted.begin(), sorted.end(), [](const auto* a, const auto* b) {
        if (a->status_time < 0) return false;
        if (b->status_time < 0) return true;
        return a->status_time < b->status_time;
    });
    std::vector<DebriefObjectiveRow> rows;
    for (const auto* order : sorted) {
        DebriefObjectiveRow row;
        switch (order->priority) {
        case 0: row.type = "Default Objective"; break;
        case 1: row.type = "Primary Objective"; break;
        case 2: row.type = "Secondary Objective"; break;
        case 4: row.type = "Tertiary Objective"; break;
        case 8: row.type = "Return Objective"; break;
        default: row.type = "Unknown"; break;
        }
        // The record's +0 is FUN_1000b3d0's (status == 5): 0 or 1.
        row.status = order->succeeded ? "Successful" : "Failed";
        row.objective = compress_whitespace(order->text);
        if (order->status_time < 0) row.time = "DNF";
        else {
            char buffer[16];
            std::snprintf(buffer, sizeof buffer, "%02d:%02d", (order->status_time / 60) % 60, order->status_time % 60);
            row.time = buffer;
        }
        rows.push_back(std::move(row));
    }
    return rows;
}

ShellMissionReturn native_shell_mission_return(std::int32_t mode, PilotRecord& pilot,
    const ShellDifficulty& difficulty, const NativeMissionStats& stats, const MissionResults& results,
    const DebriefStar& star) {
    ShellMissionReturn out;
    out.objectives = native_debrief_objectives(results);
    out.debrief = native_debrief(difficulty, stats, results, star);
    pilot.kills += out.debrief.career.kills;
    pilot.hits += out.debrief.career.hits;
    pilot.shots += out.debrief.career.shots;
    if (results.status == 2) pilot.honor += out.debrief.honor; // 0x1000edbb
    out.career_honor = pilot.honor;
    if (mode != 2) {
        out.rank_gain = native_rank_gain(pilot, difficulty, results);
        pilot.rank = std::min(pilot.rank + out.rank_gain, 8);
        if (results.status == 2 && !difficulty.altered_reality()) ++pilot.mission;
    }
    return out;
}

} // namespace mech2
