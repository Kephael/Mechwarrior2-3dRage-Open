#include "mech2/mission_stats.hpp"

#include "mech2/native_ai.hpp"

#include <stdexcept>

namespace mech2 {
namespace {

// Offsets of each alliance-indexed triple: {friendly, enemy, neutral}.
using Offsets = std::array<std::size_t, 3>;
constexpr Offsets kPlayerMechKills{0x0b, 0x07, 0x09};
constexpr Offsets kPlayerObjectKills{0x11, 0x0d, 0x0f};
constexpr Offsets kPlayerMechHits{0x19, 0x15, 0x17};
constexpr Offsets kVisibleMechs{0x22, 0x1e, 0x20};
constexpr Offsets kTeamObjectKills{0x28, 0x24, 0x26};
constexpr Offsets kTeamMechHits{0x2c, 0x30, 0x2e};
constexpr Offsets kMechsAtStart{0x38, 0x3c, 0x3a};
constexpr Offsets kObjectsAtStart{0x3e, 0x42, 0x40};
constexpr Offsets kPlayerOtherKills{0x48, 0x44, 0x46};
constexpr Offsets kVisibleOthers{0x4e, 0x4a, 0x4c};

template <class Visit>
void each_field(Visit&& visit, auto& stats) {
    const auto triple = [&](auto& values, const Offsets& at) {
        for (std::size_t i = 0; i < 3; ++i) visit(values[i], at[i]);
    };
    triple(stats.player_mech_kills, kPlayerMechKills);
    triple(stats.player_object_kills, kPlayerObjectKills);
    visit(stats.player_shots, std::size_t{0x13});
    triple(stats.player_mech_hits, kPlayerMechHits);
    visit(stats.player_hits_taken, std::size_t{0x1b});
    triple(stats.visible_mechs_destroyed, kVisibleMechs);
    triple(stats.team_object_kills, kTeamObjectKills);
    visit(stats.team_shots, std::size_t{0x2a});
    triple(stats.team_mech_hits, kTeamMechHits);
    visit(stats.team_hits_taken, std::size_t{0x32});
    visit(stats.team_losses, std::size_t{0x34});
    visit(stats.team_aborts, std::size_t{0x36});
    triple(stats.mechs_at_start, kMechsAtStart);
    triple(stats.objects_at_start, kObjectsAtStart);
    triple(stats.player_other_kills, kPlayerOtherKills);
    triple(stats.visible_others_destroyed, kVisibleOthers);
    visit(stats.net_movers, std::size_t{0x50});
    for (std::size_t i = 0; i < stats.kills.size(); ++i) visit(stats.kills[i], 0x52 + 2 * i);
}

// FUN_10019400/FUN_10019420 give 0, 1 or 2; anything else increments nothing.
void bump(std::array<std::uint16_t, 3>& values, std::int32_t alliance) {
    if (alliance >= 0 && alliance < 3) ++values[static_cast<std::size_t>(alliance)];
}

const NativeAiMover* mover(const NativeAiWorld& world, std::int32_t id) {
    return id >= 0 && static_cast<std::size_t>(id) < world.movers.size() ? &world.movers[static_cast<std::size_t>(id)]
                                                                         : nullptr;
}

std::int32_t mover_alliance(const NativeAiWorld& world, std::int32_t id) {
    return native_ai_alliance(world, static_cast<std::uint16_t>((id & 0xff) | 0x200));
}

// (&DAT_10113e50)[id] + 8 compared with the player's: the player's own team.
bool on_player_team(const NativeAiWorld& world, std::int32_t id) {
    const auto* m = mover(world, id);
    const auto* player = mover(world, world.player);
    return m && player && m->team == player->team;
}

} // namespace

std::vector<std::uint8_t> encode_mission_stats(const NativeMissionStats& stats) {
    std::vector<std::uint8_t> out(kMissionStatsSize);
    each_field([&](std::uint16_t value, std::size_t at) {
        out[at] = static_cast<std::uint8_t>(value);
        out[at + 1] = static_cast<std::uint8_t>(value >> 8);
    }, stats);
    out[0x1d] = stats.player_state;
    const auto winner = static_cast<std::uint32_t>(stats.net_winner);
    for (std::size_t k = 0; k < 4; ++k) out[0xd2 + k] = static_cast<std::uint8_t>(winner >> (8 * k));
    return out;
}

NativeMissionStats decode_mission_stats(std::span<const std::uint8_t> bytes) {
    if (bytes.size() < kMissionStatsSize) throw std::runtime_error("mission statistics shorter than 0xd6 bytes");
    NativeMissionStats stats;
    each_field([&](std::uint16_t& value, std::size_t at) {
        value = static_cast<std::uint16_t>(bytes[at] | bytes[at + 1] << 8);
    }, stats);
    stats.player_state = bytes[0x1d];
    stats.net_winner = static_cast<std::int32_t>(static_cast<std::uint32_t>(bytes[0xd2]) |
        static_cast<std::uint32_t>(bytes[0xd3]) << 8 | static_cast<std::uint32_t>(bytes[0xd4]) << 16 |
        static_cast<std::uint32_t>(bytes[0xd5]) << 24);
    return stats;
}

void native_stats_start(NativeMissionStats& stats, const NativeAiWorld& world) {
    stats = {};
    stats.player_state = 1;
    for (const auto& m : world.movers) bump(stats.mechs_at_start, mover_alliance(world, m.id));
    for (std::size_t i = 0; i < world.objects.size(); ++i)
        bump(stats.objects_at_start, native_ai_alliance(world, static_cast<std::uint16_t>((i & 0xff) | 0x400)));
}

void native_stats_shot(NativeMissionStats& stats, const NativeAiWorld& world, std::int32_t shooter) {
    if (shooter == world.player) ++stats.player_shots;
    if (on_player_team(world, shooter)) ++stats.team_shots;
}

void native_stats_mech_hit(NativeMissionStats& stats, const NativeAiWorld& world, std::int32_t attacker,
    std::int32_t victim) {
    if (attacker == world.player) bump(stats.player_mech_hits, mover_alliance(world, victim));
    if (attacker >= 0 && on_player_team(world, attacker)) bump(stats.team_mech_hits, mover_alliance(world, victim));
    if (victim == world.player) ++stats.player_hits_taken;
    if (on_player_team(world, victim)) ++stats.team_hits_taken;
}

void native_stats_mover_destroyed(NativeMissionStats& stats, const NativeAiWorld& world, std::int32_t killer,
    std::int32_t victim, bool aborted, bool cockpit_fatal) {
    const auto* m = mover(world, victim);
    if (!m) return;
    if (killer >= 0 && killer < 8 && victim < 8) ++stats.kills[static_cast<std::size_t>(killer * 8 + victim)];
    if (aborted && victim == world.player) stats.player_state = cockpit_fatal ? 4 : 2;
    const auto alliance = mover_alliance(world, victim);
    const bool mech = m->kind == 1;
    if (killer == world.player) bump(mech ? stats.player_mech_kills : stats.player_other_kills, alliance);
    if (m->sensor_flags & 0x1400) bump(mech ? stats.visible_mechs_destroyed : stats.visible_others_destroyed, alliance);
    // With DAT_1017ee04 set, FUN_10016690 has already moved a phase-5 victim to 4.
    if (on_player_team(world, victim)) ++(aborted && !cockpit_fatal ? stats.team_aborts : stats.team_losses);
}

void native_stats_object_destroyed(NativeMissionStats& stats, const NativeAiWorld& world, std::int32_t killer,
    std::int32_t object) {
    if (killer < 0) return;
    const auto alliance = native_ai_alliance(world, static_cast<std::uint16_t>((object & 0xff) | 0x400));
    if (killer == world.player) bump(stats.player_object_kills, alliance);
    if (on_player_team(world, killer)) bump(stats.team_object_kills, alliance);
}

} // namespace mech2
