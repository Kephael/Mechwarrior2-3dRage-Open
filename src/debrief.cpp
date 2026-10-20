#include "mech2/debrief.hpp"

#include <algorithm>
#include <cstdio>
#include <stdexcept>

namespace mech2 {
namespace {

template <class... Args>
std::string format(const char* pattern, Args... args) {
    char buffer[160];
    std::snprintf(buffer, sizeof buffer, pattern, args...);
    return buffer;
}

} // namespace

ShellDifficulty decode_shell_difficulty(std::span<const std::uint8_t> bytes) {
    if (bytes.size() < 0x17) throw std::runtime_error("MW2DIF.CFG shorter than 0x17 bytes");
    ShellDifficulty out;
    std::copy_n(bytes.begin(), out.bytes.size(), out.bytes.begin());
    return out;
}

Debrief native_debrief(const ShellDifficulty& difficulty, const NativeMissionStats& stats,
    const MissionResults& results, const DebriefStar& star) {
    Debrief out;
    const auto scored = [&](std::string text, std::int32_t points, std::string markup) {
        out.lines.push_back({std::move(text), points, true, std::move(markup)});
        out.honor += points;
    };
    const auto note = [&](std::string text, std::string markup) {
        out.lines.push_back({std::move(text), 0, false, std::move(markup)});
    };

    // 5000 unless a primary (priority 1) objective failed.
    const bool primary_failed = std::any_of(results.orders.begin(), results.orders.end(),
        [](const auto& order) { return order.priority == 1 && !order.succeeded; });
    scored("Mission Completion:", primary_failed ? 0 : 5000, "\\nMission Completion:");
    std::int32_t secondary = 0, tertiary = 0;
    for (const auto& order : results.orders) {
        if (!order.succeeded) continue;
        if (order.priority == 2) ++secondary;
        else if (order.priority == 4) ++tertiary;
    }
    // The pushes give each multiplier first: "1500 (x2)".
    if (secondary > 0)
        scored(format("Secondary Objective Completed: %d (x%d)", 1500, secondary), secondary * 1500,
            format("Secondary Objective Completed:\\t\\t%d\\t(x%d)", 1500, secondary));
    if (tertiary > 0)
        scored(format("Tertiary Objective Completed: %d (x%d)", 500, tertiary), tertiary * 500,
            format("Tertiary Objective Completed:\\t\\t%d\\t(x%d)", 500, tertiary));
    // +0x34, only on success.
    if (stats.team_losses != 0 && results.status == 2)
        scored(format("Wingman Deaths: %d (x%d)", -4000, static_cast<int>(stats.team_losses)), stats.team_losses * -4000,
            format("Wingman Deaths:\\t\\t\\t\\t%d\\t(x%d)", -4000, static_cast<int>(stats.team_losses)));
    note("direct total", "\\t\\t\\t\\t\\t\\tdirect\\ttotal\\n");
    // +0x07 direct and +0x1e sensor-visible enemy mechs; the points use the latter.
    const std::int32_t mechs = stats.visible_mechs_destroyed[1];
    out.career.kills += mechs;
    scored(format("Enemy Mechs Destroyed: %d %d", stats.player_mech_kills[1], mechs), mechs * 250,
        format("Enemy Mechs Destroyed:\\t\\t\\t%d\\t%d", stats.player_mech_kills[1], mechs));
    // +0x44 direct and +0x4a visible non-mech movers. The career count takes +0x44.
    const std::int32_t vehicles = stats.visible_others_destroyed[1];
    out.career.kills += stats.player_other_kills[1];
    scored(format("Enemy Vehicles Destoyed: %d %d", stats.player_other_kills[1], vehicles), vehicles * 125,
        format("Enemy Vehicles Destoyed:\\t\\t\\t%d\\t%d", stats.player_other_kills[1], vehicles));
    std::int32_t spare = star.slots * star.tons_per_slot;
    for (const auto tons : star.member_tons) spare -= tons;
    if (spare > 0)
        scored(format("Star Underweight Bonus: %d (x%d tons)", 25, spare), spare * 25,
            format("Star Underweight Bonus:\\t\\t\\t%d\\t(x%d tons)", 25, spare));
    // +0x15 enemy hits over +0x13 shots. Above 1.0 (several hits per discharge) the line and
    // its bonus are skipped.
    const double ratio = stats.player_shots == 0 ? 0.0
        : static_cast<double>(stats.player_mech_hits[1]) / static_cast<double>(stats.player_shots);
    if (ratio <= 1.0)
        scored(format("Hit Percentage: %3.1f", ratio * 100.0), ratio < 0.7 ? 0 : 750,
            format("Hit Percentage:\\t\\t\\t\\t%3.1f", ratio * 100.0));
    out.career.hits += stats.player_mech_hits[1];
    out.career.shots += stats.player_shots;

    // MW2DIF +5: EASY 0.8, MEDIUM 1.0, HARD 1.3 (doubles 0x3fe999999999999a, 1.0,
    // 0x3ff4cccccccccccd). Other values leave the original's locals unset; 1.0 here.
    static constexpr std::array<const char*, 3> names{"EASY", "MEDIUM", "HARD"};
    static constexpr std::array<double, 3> factors{0.8, 1.0, 1.3};
    const auto level = difficulty.level();
    const char* name = level < 3 ? names[level] : "";
    const double factor = level < 3 ? factors[level] : 1.0;
    if (!difficulty.heat_tracking()) {
        note("The Keshik deems it Dishonorable to Alter Heat Tracking",
            "\\n\\cThe Keshik deems it Dishonorable to Alter Heat Tracking\\n");
        out.honor = 0;
    } else if (results.status == 2) {
        out.lines.push_back({"Mission Honor:", out.honor, true, "\\nMission Honor:"});
        // FUN_10049290 (__ftol) truncates the product.
        out.honor = static_cast<std::int32_t>(static_cast<double>(out.honor) * factor);
        out.lines.push_back({format("Difficulty Multiplier: (%s = %1.1f)", name, factor), out.honor, true,
            format("Difficulty Multiplier:\\t(%s = %1.1f)", name, factor)});
    }
    if (difficulty.altered_reality()) {
        note("No Career Advancement with Altered Reality Enabled",
            "\\n\\cNo Career Advancement with Altered Reality Enabled\\n");
        out.honor = 0;
    }
    if (results.status == 3) {
        note("Mission Failed:  NO HONOR ACQUIRED", "\\n\\cMission Failed:  NO HONOR ACQUIRED\\n");
        out.honor = 0;
    }
    return out;
}

} // namespace mech2
