#include "mech2/mission.hpp"

#include <algorithm>
#include <bit>
#include <stdexcept>

namespace mech2 {

namespace {

std::int32_t s32_le(std::span<const std::uint8_t> data, std::size_t offset) {
    if (offset + 4 > data.size()) throw std::runtime_error("Mission buffer overrun reading int32");
    std::uint32_t val = static_cast<std::uint32_t>(data[offset]) |
                       (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
                       (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
                       (static_cast<std::uint32_t>(data[offset + 3]) << 24);
    return std::bit_cast<std::int32_t>(val);
}

std::uint32_t u32_le(std::span<const std::uint8_t> data, std::size_t offset) {
    if (offset + 4 > data.size()) throw std::runtime_error("Mission buffer overrun reading uint32");
    return static_cast<std::uint32_t>(data[offset]) |
          (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
          (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
          (static_cast<std::uint32_t>(data[offset + 3]) << 24);
}

std::uint16_t u16_le(std::span<const std::uint8_t> data, std::size_t offset) {
    if (offset + 2 > data.size()) throw std::runtime_error("Mission buffer overrun reading uint16");
    return static_cast<std::uint16_t>(data[offset] | (static_cast<std::uint16_t>(data[offset + 1]) << 8));
}

} // namespace

MissionObjective decode_objl(std::span<const std::uint8_t> data) {
    std::size_t payload_offset = 0;
    if (data.size() >= 12 && data[0] == 'O' && data[1] == 'B' && data[2] == 'J' && data[3] == 'L') {
        payload_offset = 8;
    }

    if (data.size() < payload_offset + 4) {
        throw std::runtime_error("OBJL payload too short for target ID and type");
    }

    MissionObjective obj;
    obj.target_id = u16_le(data, payload_offset);
    obj.type = static_cast<ObjectiveType>(u16_le(data, payload_offset + 2));
    return obj;
}

MissionInit decode_init(std::span<const std::uint8_t> data) {
    std::size_t payload_offset = 0;
    if (data.size() >= 28 && data[0] == 'I' && data[1] == 'N' && data[2] == 'I' && data[3] == 'T') {
        payload_offset = 8;
    }

    if (data.size() < payload_offset + 20) {
        throw std::runtime_error("INIT payload too short for 5 int32s");
    }

    MissionInit init;
    init.player_spawn_flags = s32_le(data, payload_offset);
    init.initial_mode = s32_le(data, payload_offset + 4);
    init.time_limit_seconds = s32_le(data, payload_offset + 8);
    init.trigger_id = s32_le(data, payload_offset + 12);
    init.reserved = s32_le(data, payload_offset + 16);
    return init;
}

StarmateSpawnDesc decode_sdsc(std::span<const std::uint8_t> data) {
    std::size_t payload_offset = 0;
    if (data.size() >= 16 && data[0] == 'S' && data[1] == 'D' && data[2] == 'S' && data[3] == 'C') {
        payload_offset = 8;
    }

    if (data.size() < payload_offset + 16) {
        throw std::runtime_error("SDSC payload too short for header");
    }

    StarmateSpawnDesc desc;
    desc.group_id = u32_le(data, payload_offset);
    desc.skill_level = u32_le(data, payload_offset + 4);
    desc.active_count = u32_le(data, payload_offset + 8);
    desc.max_count = u32_le(data, payload_offset + 12);

    // Remaining bytes are 16-byte null-terminated strings for loadout names
    const std::size_t str_start = payload_offset + 16;
    const std::size_t remaining = data.size() - str_start;
    const std::size_t num_strings = remaining / 16;

    for (std::size_t i = 0; i < num_strings; ++i) {
        const std::size_t o = str_start + i * 16;
        std::string name;
        for (std::size_t j = 0; j < 16; ++j) {
            const char c = static_cast<char>(data[o + j]);
            if (c == '\0') break;
            name.push_back(c);
        }
        if (!name.empty()) {
            desc.mech_loadouts.push_back(std::move(name));
        }
    }

    return desc;
}

PlanetBriefingDesc decode_pdsc(std::span<const std::uint8_t> data) {
    std::size_t payload_offset = 0;
    if (data.size() >= 8 && data[0] == 'P' && data[1] == 'D' && data[2] == 'S' && data[3] == 'C') {
        payload_offset = 8;
    }

    if (data.size() < payload_offset + 4) {
        throw std::runtime_error("PDSC payload too short");
    }

    // Offset 0 in payload is formatting length/flag, followed by ASCII text
    PlanetBriefingDesc desc;
    const auto text_span = data.subspan(payload_offset + 4);
    for (auto b : text_span) {
        if (b == '\0') break;
        desc.text.push_back(static_cast<char>(b));
    }
    return desc;
}

void MissionManager::init(MissionInit mission_init) {
    init_ = mission_init;
    time_remaining_ = static_cast<float>(init_.time_limit_seconds);
    time_expired_ = false;
    objectives_.clear();
}

void MissionManager::add_objective(MissionObjective obj) {
    objectives_.push_back(obj);
}

void MissionManager::complete_objective(std::uint16_t target_id) {
    for (auto& obj : objectives_) {
        if (obj.target_id == target_id) {
            obj.completed = true;
        }
    }
}

void MissionManager::fail_objective(std::uint16_t target_id) {
    for (auto& obj : objectives_) {
        if (obj.target_id == target_id) {
            obj.failed = true;
        }
    }
}

void MissionManager::update(float delta_time) {
    if (init_.time_limit_seconds > 0 && !time_expired_) {
        time_remaining_ -= delta_time;
        if (time_remaining_ <= 0.0f) {
            time_remaining_ = 0.0f;
            time_expired_ = true;
        }
    }
}

bool MissionManager::is_primary_complete() const {
    bool has_primary = false;
    for (const auto& obj : objectives_) {
        if (obj.type == ObjectiveType::Primary || obj.type == ObjectiveType::Defend) {
            has_primary = true;
            if (!obj.completed || obj.failed) return false;
        }
    }
    return has_primary;
}

bool MissionManager::is_failed() const {
    if (time_expired_) return true;
    for (const auto& obj : objectives_) {
        // If an essential or defend objective failed, the mission is failed
        if ((obj.type == ObjectiveType::Primary || obj.type == ObjectiveType::Defend) && obj.failed) {
            return true;
        }
    }
    return false;
}

bool MissionManager::is_success() const {
    if (is_failed()) return false;
    return is_primary_complete();
}

} // namespace mech2
