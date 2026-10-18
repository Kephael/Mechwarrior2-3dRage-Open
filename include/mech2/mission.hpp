#pragma once
#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace mech2 {

enum class ObjectiveType : std::uint16_t {
    Primary = 1,       // Essential primary mission target (destroy)
    Secondary = 3,     // Optional secondary target (destroy)
    Defend = 5,        // Protect / defend friendly installation or asset
    Escort = 6,        // Escort mobile ally / convoy
    Inspect = 7,       // Scan / inspect object at close range
    Navpoint = 8       // Reach navigation waypoint
};

struct MissionObjective {
    std::uint16_t target_id{0};
    ObjectiveType type{ObjectiveType::Primary};
    bool completed{false};
    bool failed{false};
};

struct MissionInit {
    std::int32_t player_spawn_flags{0};
    std::int32_t initial_mode{0};
    std::int32_t time_limit_seconds{0}; // 0 = no time limit
    std::int32_t trigger_id{0};
    std::int32_t reserved{0};
};

struct StarmateSpawnDesc {
    std::uint32_t group_id{0};
    std::uint32_t skill_level{100};
    std::uint32_t active_count{0};
    std::uint32_t max_count{0};
    std::vector<std::string> mech_loadouts;
};

struct PlanetBriefingDesc {
    std::string text;
};

// Decodes a 12-byte OBJL chunk (4-byte payload)
MissionObjective decode_objl(std::span<const std::uint8_t> data);

// Decodes a 28-byte INIT chunk (20-byte payload)
MissionInit decode_init(std::span<const std::uint8_t> data);

// Decodes an SDSC chunk (Starmate / Spawn Description)
StarmateSpawnDesc decode_sdsc(std::span<const std::uint8_t> data);

// Decodes a PDSC chunk (Planet / Primary Description)
PlanetBriefingDesc decode_pdsc(std::span<const std::uint8_t> data);

class MissionManager {
public:
    void init(MissionInit mission_init);
    void add_objective(MissionObjective obj);
    void complete_objective(std::uint16_t target_id);
    void fail_objective(std::uint16_t target_id);

    void update(float delta_time);

    bool is_primary_complete() const;
    bool is_failed() const;
    bool is_success() const;

    float time_remaining() const { return time_remaining_; }
    const std::vector<MissionObjective>& objectives() const { return objectives_; }

private:
    MissionInit init_{};
    std::vector<MissionObjective> objectives_;
    float time_remaining_{0.0f};
    bool time_expired_{false};
};

} // namespace mech2
