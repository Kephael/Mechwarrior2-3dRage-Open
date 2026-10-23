#pragma once

#include "mech2/scene.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <vector>

namespace mech2 {

// MTBL lance orders: FUN_1003d660 loader, FUN_1003dbd0/FUN_1003dcc0 target
// binding, FUN_1000aa00 order evaluation and FUN_1000b1e0 scheduling.
// Statuses: 0 loaded, 3 pending, 5 succeeded, 6 failed, 7 has targets, 8 lost.

struct MtblCondition {
    std::uint8_t code{};  // 'C' any result 1, 'S' success 2, 'F' failure 3; 0 ends the list.
    std::uint8_t order{};
    std::uint8_t team{};
};

struct MtblOrder {
    std::int32_t type{};             // Record +0x00, runtime +0x3c.
    bool visible{};                  // +0x04 == 'V'
    bool all_conditions{};           // +0x06 nonzero: AND; zero: OR.
    std::uint8_t field_2e{};         // +0x2e, runtime +0x3b: debrief priority 1, 2 or 4 (mw2msn.cfg).
    bool mandatory{};                // +0x2f == 'M'
    std::uint8_t member_limit{};     // +0x30, runtime +0xb3.
    std::uint8_t aggression{};       // +0x31, runtime +0xb7 (FUN_10014b70).
    std::int32_t time_limit{-1};     // +0x2a seconds, runtime +0xa9.
    std::string success_sound;       // +0x34
    std::string failure_sound;       // +0x3f
    std::string target_group;        // +0x4a, matched against resource names.
    std::int16_t script_team{-1};    // +0x53
    std::int16_t script_order{-1};   // +0x55
    std::string text;                // +0x57
    std::array<MtblCondition, 8> conditions{};
};

struct MtblTeamOrders {
    std::int32_t team{};
    std::int32_t time_limit{-1};     // Header +0x04 seconds.
    std::string success_sound;
    std::string failure_sound;
    std::vector<MtblOrder> orders;
};

// Payload excludes the 8-byte chunk header; records are 0x97 bytes from +0x1e.
[[nodiscard]] MtblTeamOrders decode_mtbl(std::span<const std::uint8_t> payload);

struct NativeOrderRuntime {
    std::uint8_t status{};
    std::int32_t start{-1};          // +0xa1
    std::int32_t status_time{-1};    // +0xa5
    bool started{};                  // +0xad
    bool visible{};
    std::vector<std::uint16_t> targets; // +0x128/+0x129: index | category << 8.
};

struct NativeOrderTeam {
    MtblTeamOrders data;
    std::uint8_t mission_status{};   // +0x38: 2 success, 3 failure, 4 time exceeded.
    std::int32_t start{};            // +0x04
    std::int32_t end{-1};            // +0x08
    std::int32_t current{-1};        // DAT_1013bcc0
    std::vector<NativeOrderRuntime> orders;
};

// World predicates used by FUN_1000aa00. Target IDs use byte index and category
// byte (1 navpoint, 2 mech, 4 object).
struct NativeOrderQueries {
    std::function<bool(std::uint16_t)> target_inactive;                  // FUN_1000a280
    std::function<bool(std::uint16_t, std::int32_t team)> designated;    // FUN_1000a2e0
    std::function<bool(std::uint16_t, std::int32_t team)> leader_near;   // FUN_1000a3b0
};

struct NativeOrderEvent {
    enum class Kind : std::uint8_t { OrderSucceeded, OrderFailed, MissionSucceeded, MissionFailed, MissionTimeExceeded };
    Kind kind{};
    std::int32_t team{};
    std::int32_t order{-1};
};

// Voice-disabled report text from FUN_1000a590/FUN_1000a780. Empty means the
// order is hidden or has no reportable text. Queue with FUN_100306b0 priority 80.
[[nodiscard]] std::string native_order_report_text(const NativeOrderTeam&, const NativeOrderEvent&);

// mw2msn.cfg, written by FUN_1000b3d0 as SimMain exits (0x10009b30) and read by the
// shell's debrief (MW2SHELL FUN_1000dd8d). 0x9d4 bytes: "MW2M", the record count, the
// player team's +0x04 start and +0x08 end seconds and +0x38 result, then 0x34-byte
// records for the visible (+0xae) orders.
struct MissionResultOrder {
    bool succeeded{};                // Runtime +0x3a == 5.
    std::uint32_t priority{};        // +0x3b (record +0x2e): 1 primary, 2 secondary, 4 tertiary.
    std::int32_t start{-1};          // +0xa1
    std::int32_t status_time{-1};    // +0xa5
    std::int32_t mandatory{};        // +0xaf
    std::string text;                // +0xe7, strcpy'd: a long one runs into the next record.
};

struct MissionResults {
    std::int32_t start{};
    std::int32_t end{-1};
    std::uint32_t status{};          // 2 success, 3 failure, 4 time exceeded.
    std::vector<MissionResultOrder> orders;
};

inline constexpr std::size_t kMissionResultsSize = 0x9d4;
inline constexpr std::size_t kMissionResultOrderSize = 0x34;

class NativeOrderSystem;
// FUN_1000b3d0's record for the player team.
[[nodiscard]] MissionResults native_mission_results(const NativeOrderSystem& orders);
[[nodiscard]] std::vector<std::uint8_t> encode_mission_results(const MissionResults& results);
[[nodiscard]] MissionResults decode_mission_results(std::span<const std::uint8_t> bytes);

class NativeOrderSystem {
public:
    // Replays STAR/MTBL/GPS/NAVP load events. Unit IDs are their mover indices.
    void load(std::span<const SceneOrderEvent> events, std::span<const std::int32_t> unit_mover_ids,
        std::int32_t player_team);
    // Mission start: each team's start time and result; the orders keep their load status.
    void start(std::int32_t now_seconds);
    // DAT_1017f5ac (the icanthackit code): FUN_1000b1e0 ends each team's mission in success.
    void set_success_override(bool on) noexcept { success_override_ = on; }
    // FUN_1000b1e0. Returns teams whose current order changed (FUN_100149a0).
    std::vector<std::int32_t> update(std::int32_t now_seconds, const NativeOrderQueries& queries);

    [[nodiscard]] const std::vector<NativeOrderTeam>& teams() const noexcept { return teams_; }
    [[nodiscard]] std::vector<NativeOrderTeam>& teams() noexcept { return teams_; }
    [[nodiscard]] const NativeOrderTeam* team(std::int32_t index) const noexcept;
    [[nodiscard]] const std::vector<NativeOrderEvent>& events() const noexcept { return events_; }
    void clear_events() noexcept { events_.clear(); }
    [[nodiscard]] std::int32_t player_team() const noexcept { return player_team_; }

private:
    void mark(const std::string& name);
    void bind(const std::string& name, std::uint16_t mask, std::uint16_t id);
    bool conditions_met(std::int32_t team, std::int32_t order) const;
    void evaluate(std::int32_t team, std::int32_t order, std::int32_t now, const NativeOrderQueries& queries);
    void report(std::int32_t team, std::int32_t order, std::uint8_t status);
    void finish(std::int32_t team, std::uint8_t status);
    NativeOrderTeam* team_mut(std::int32_t index) noexcept;

    std::vector<NativeOrderTeam> teams_;
    std::vector<NativeOrderEvent> events_;
    std::vector<bool> reported_;     // DAT_1013bd00 per player order.
    std::int32_t player_team_{};
    bool success_override_{};
    bool mission_reported_{};        // DAT_1017f5b0
};

} // namespace mech2
