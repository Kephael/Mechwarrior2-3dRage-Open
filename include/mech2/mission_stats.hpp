#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace mech2 {

struct NativeAiWorld;

// DAT_10177e80: the mission statistics SimMain keeps and FUN_10044580 writes to
// MW2CAR.CFG (0xd6 bytes) as it exits; the shell's debrief (MW2SHELL FUN_1000dd8d)
// scores them. FUN_10042490 zeroes the block as a mission loads.
//
// Triples are indexed by alliance (FUN_10019400 for movers, FUN_10019420 for
// objects): 0 friendly, 1 enemy, 2 neutral. Each is stored at its own offsets.
struct NativeMissionStats {
    std::array<std::uint16_t, 3> player_mech_kills{};     // +0x0b/+0x07/+0x09 (FUN_10016690)
    std::array<std::uint16_t, 3> player_object_kills{};   // +0x11/+0x0d/+0x0f (FUN_100441c0)
    std::uint16_t player_shots{};                         // +0x13 (FUN_10041510)
    std::array<std::uint16_t, 3> player_mech_hits{};      // +0x19/+0x15/+0x17 (FUN_100427b0)
    std::uint16_t player_hits_taken{};                    // +0x1b
    std::uint8_t player_state{};                          // +0x1d: 1 running, 2 aborted, 4 aborted (fatal cockpit)
    std::array<std::uint16_t, 3> visible_mechs_destroyed{}; // +0x22/+0x1e/+0x20: victims with +0x14 & 0x1400
    std::array<std::uint16_t, 3> team_object_kills{};     // +0x28/+0x24/+0x26
    std::uint16_t team_shots{};                           // +0x2a
    std::array<std::uint16_t, 3> team_mech_hits{};        // +0x2c/+0x30/+0x2e
    std::uint16_t team_hits_taken{};                      // +0x32
    std::uint16_t team_losses{};                          // +0x34: player-team movers destroyed
    std::uint16_t team_aborts{};                          // +0x36: ... in power state 5
    std::array<std::uint16_t, 3> mechs_at_start{};        // +0x38/+0x3c/+0x3a (FUN_1003d450)
    std::array<std::uint16_t, 3> objects_at_start{};      // +0x3e/+0x42/+0x40
    std::array<std::uint16_t, 3> player_other_kills{};    // +0x48/+0x44/+0x46: non-mech movers
    std::array<std::uint16_t, 3> visible_others_destroyed{}; // +0x4e/+0x4a/+0x4c
    std::uint16_t net_movers{};                           // +0x50 (FUN_10032500, network only)
    std::array<std::uint16_t, 64> kills{};                // +0x52: [killer * 8 + victim], movers below 8
    std::int32_t net_winner{-1};                          // +0xd2 (FUN_1000a6a0, network only)
};

inline constexpr std::size_t kMissionStatsSize = 0xd6;

[[nodiscard]] std::vector<std::uint8_t> encode_mission_stats(const NativeMissionStats& stats);
[[nodiscard]] NativeMissionStats decode_mission_stats(std::span<const std::uint8_t> bytes);

// SimMain start: FUN_10042490's reset, +0x1d = 1 and +0xd2 = -1 (0x10009767), and
// FUN_1003d450's alliance census of movers and objects.
void native_stats_start(NativeMissionStats& stats, const NativeAiWorld& world);
// FUN_10041510 for an accepted discharge by `shooter` (a mover index).
void native_stats_shot(NativeMissionStats& stats, const NativeAiWorld& world, std::int32_t shooter);
// FUN_100427b0's mech hit: `attacker` may be negative (no attributed mover).
void native_stats_mech_hit(NativeMissionStats& stats, const NativeAiWorld& world, std::int32_t attacker,
    std::int32_t victim);
// FUN_10016690 after its gates, for a new destruction. `aborted` is the victim's power
// state 5 on entry; `cockpit_fatal` is DAT_1017ee04.
void native_stats_mover_destroyed(NativeMissionStats& stats, const NativeAiWorld& world, std::int32_t killer,
    std::int32_t victim, bool aborted, bool cockpit_fatal);
// FUN_100441c0 with DAT_1018e9a4 as `killer` (negative: none).
void native_stats_object_destroyed(NativeMissionStats& stats, const NativeAiWorld& world, std::int32_t killer,
    std::int32_t object);

} // namespace mech2
