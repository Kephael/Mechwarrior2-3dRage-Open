#pragma once

#include "mech2/debrief.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace mech2 {

// MW2REG.CFG: 20 pilot records of 0x3c bytes at DAT_1005f260, read by FUN_10020060 and
// written by FUN_100201cc. DAT_10087c48 points at the current pilot.
struct PilotRecord {
    std::int32_t exists{};        // +0x00: 1 for a live pilot; deleting clears it (FUN_10017b5a).
    std::int32_t selected{};      // +0x04: the clan's current pilot (FUN_10017bee).
    std::int32_t clan{};          // +0x08: campaign table index; 2 has no campaign (FUN_1000f075).
    std::int32_t mission{};       // +0x0c: campaign position; 16 is complete (0x10004da3).
    std::int32_t rank{};          // +0x10: 0..8 (shell_rank_name).
    std::int32_t honor{};         // +0x14: career honor.
    std::int32_t kills{};         // +0x18
    std::int32_t hits{};          // +0x1c
    std::int32_t shots{};         // +0x20
    std::int32_t field_24{};
    std::array<char, 16> name{};  // +0x28; deleting a pilot clears the first byte.
    std::int32_t field_38{};      // Zeroed after every load.
};

inline constexpr std::size_t kPilotRecordSize = 0x3c;
inline constexpr std::size_t kCareerPilots = 20;

[[nodiscard]] std::vector<PilotRecord> decode_career(std::span<const std::uint8_t> bytes);
[[nodiscard]] std::vector<std::uint8_t> encode_career(std::span<const PilotRecord> pilots);
// FUN_10020060 without MW2REG.CFG: empty records, slots 10..19 in clan 1.
[[nodiscard]] std::vector<PilotRecord> default_career();
// The registry's new pilot (0x100185d0..): exists, selected, campaign and rank 0, honor
// trunc(rand() / 32767.0 * 1000 + 1000), no kills, hits or shots, the name upper-cased
// (FUN_10023796). `random` is the next MSVC rand() value.
void native_create_pilot(PilotRecord& pilot, const std::string& name, std::uint32_t random);
// FUN_10017b5a: clears +0x00 and strcpy's "" over the name, so only its first byte changes.
void native_delete_pilot(PilotRecord& pilot) noexcept;

// One entry of the campaign tables at 0x10078bc0 (9 bytes: world, ranked, title).
struct CampaignMission {
    const char* world;
    bool ranked;          // +4: FUN_1000f075 promotes only after these ("Trial" missions).
    const char* title;
};
inline constexpr std::size_t kCampaignMissions = 16;
// Clans 0 (Wolf) and 1 (Jade Falcon), the main menu's hall modes; anything else is empty.
[[nodiscard]] std::span<const CampaignMission> shell_campaign(std::int32_t clan) noexcept;
// 0x10087ae8: rank 0..8; empty outside that range.
[[nodiscard]] const char* shell_rank_name(std::int32_t rank) noexcept;

// FUN_1000f075: the rank gained after a mission (succeeded priority-1 orders), or 0.
[[nodiscard]] std::int32_t native_rank_gain(const PilotRecord& pilot, const ShellDifficulty& difficulty,
    const MissionResults& results);

// FUN_1000e956's objective table, sorted by FUN_1000dcf6.
struct DebriefObjectiveRow {
    std::string time;      // "%02d:%02d" minutes:seconds of the status time, or "DNF".
    std::string type;      // By priority: Default/Primary/Secondary/Tertiary/Return Objective, Unknown.
    std::string objective; // FUN_1000e8de: runs of characters <= 0x20 become one space.
    std::string status;    // Failed, Successful or Unknown.
};
[[nodiscard]] std::vector<DebriefObjectiveRow> native_debrief_objectives(const MissionResults& results);

struct ShellMissionReturn {
    std::vector<DebriefObjectiveRow> objectives;
    Debrief debrief;
    std::int32_t career_honor{}; // "Career Honor" after FUN_1000e956's update.
    std::int32_t rank_gain{};
};

// FUN_1000f159 for the "sim" return: the debrief updates the pilot's kills, hits, shots
// and (on success) honor in every mode; modes 0 and 1 (campaigns) also add the rank gain,
// capped at 8, and advance the campaign after an unaltered success. Saving MW2REG.CFG
// (FUN_100201cc) is the caller's.
[[nodiscard]] ShellMissionReturn native_shell_mission_return(std::int32_t mode, PilotRecord& pilot,
    const ShellDifficulty& difficulty, const NativeMissionStats& stats, const MissionResults& results,
    const DebriefStar& star = {});

} // namespace mech2
