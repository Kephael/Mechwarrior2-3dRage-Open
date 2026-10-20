#include "mech2/gameplay.hpp"
#include <bit>
#include <cstring>
#include <stdexcept>

namespace mech2 {
namespace {
using Bytes = std::span<const std::uint8_t>;

[[noreturn]] void invalid(const char* reason) { throw std::runtime_error(reason); }

Bytes strip_data_wrapper(Bytes b) {
    if (b.size() >= 62 && b[0] == 'D' && b[1] == 'A' && b[2] == 'T' && b[3] == 'A')
        return b.subspan(62);
    return b;
}

std::int16_t s16(Bytes b, std::size_t o) {
    if (o > b.size() || b.size() - o < 2) invalid("short integer read outside bounds");
    const auto u = static_cast<std::uint16_t>(b[o] | (static_cast<std::uint16_t>(b[o + 1]) << 8));
    return std::bit_cast<std::int16_t>(u);
}

std::uint16_t u16(Bytes b, std::size_t o) {
    if (o > b.size() || b.size() - o < 2) invalid("unsigned short read outside bounds");
    return static_cast<std::uint16_t>(b[o] | (static_cast<std::uint16_t>(b[o + 1]) << 8));
}

std::int32_t s32(Bytes b, std::size_t o) {
    if (o > b.size() || b.size() - o < 4) invalid("int32 read outside bounds");
    const auto u = static_cast<std::uint32_t>(b[o]) | (static_cast<std::uint32_t>(b[o + 1]) << 8) |
                   (static_cast<std::uint32_t>(b[o + 2]) << 16) | (static_cast<std::uint32_t>(b[o + 3]) << 24);
    return std::bit_cast<std::int32_t>(u);
}

} // namespace

Animation parse_3di(std::span<const std::uint8_t> data) {
    auto b = strip_data_wrapper(data);
    if (b.size() < 8) invalid("truncated 3DI animation header");
    const auto num_tracks = s32(b, 0);
    const auto num_frames = s32(b, 4);
    if (num_tracks < 0 || num_tracks > 64) invalid("invalid 3DI track count");
    if (num_frames < 0 || num_frames > 1024) invalid("invalid 3DI frame count");

    Animation anim;
    anim.track_count = num_tracks;
    anim.frame_count = num_frames;
    anim.tracks.reserve(static_cast<std::size_t>(num_tracks));

    std::size_t offset = 8;
    for (std::int32_t t = 0; t < num_tracks; ++t) {
        if (offset + 8 > b.size()) invalid("truncated 3DI track header");
        AnimationTrack track;
        track.joint_id = s32(b, offset);
        track.track_type = s32(b, offset + 4);
        offset += 8;

        const std::size_t track_bytes = static_cast<std::size_t>(num_frames) * 4;
        if (offset + track_bytes > b.size()) invalid("truncated 3DI track samples");
        track.values.reserve(static_cast<std::size_t>(num_frames));
        for (std::int32_t f = 0; f < num_frames; ++f) {
            const auto raw = s32(b, offset + static_cast<std::size_t>(f) * 4);
            // In FUN_1003df20: track_type > 2 indicates rotation angle divided by 65536.0 (degrees).
            if (track.track_type > 2)
                track.values.push_back(static_cast<float>(raw) * static_cast<float>(1.0 / 65536.0));
            else
                track.values.push_back(static_cast<float>(raw));
        }
        offset += track_bytes;
        anim.tracks.push_back(std::move(track));
    }
    if (offset != b.size()) {
        const auto bytes = static_cast<std::size_t>(num_frames) * 8;
        if (b.size() - offset < bytes) invalid("truncated 3DI command footer");
        anim.commands.reserve(static_cast<std::size_t>(num_frames));
        for (std::int32_t f = 0; f < num_frames; ++f) {
            AnimationCommand command;
            command.flags = std::bit_cast<std::uint32_t>(s32(b, offset));
            for (std::size_t i = 0; i < 4; ++i)
                command.selectors[i] = std::bit_cast<std::int8_t>(b[offset + 4 + i]);
            offset += 8;
            anim.commands.push_back(command);
        }
    }
    return anim;
}

CockpitLayout decode_cpit(std::span<const std::uint8_t> data) {
    auto b = strip_data_wrapper(data);
    if (b.size() < 164) invalid("truncated CPIT cockpit layout");
    CockpitLayout layout;
    std::size_t offset = 0;
    for (std::size_t i = 0; i < 5; ++i) {
        layout.viewports[i] = {s16(b, offset), s16(b, offset + 2), s16(b, offset + 4), s16(b, offset + 6)};
        offset += 8;
    }
    for (std::size_t i = 0; i < 15; ++i) {
        layout.instruments[i] = {s16(b, offset), s16(b, offset + 2), s16(b, offset + 4), s16(b, offset + 6)};
        offset += 8;
    }
    layout.crosshair_x = s16(b, offset);
    layout.crosshair_y = s16(b, offset + 2);
    return layout;
}

DamageDiagram decode_hud(std::span<const std::uint8_t> data) {
    auto b = strip_data_wrapper(data);
    if (b.size() < 292) invalid("truncated HUD damage diagram");
    DamageDiagram diag;
    std::size_t offset = 0;
    for (std::size_t i = 0; i < 5; ++i) {
        diag.anchors[i] = {s32(b, offset), s32(b, offset + 4)};
        offset += 8;
    }
    for (std::size_t i = 0; i < 3; ++i) {
        diag.scale[i] = s32(b, offset);
        offset += 4;
    }
    for (std::size_t i = 0; i < 15; ++i) {
        diag.zones[i] = {static_cast<std::int16_t>(s32(b, offset)),
                         static_cast<std::int16_t>(s32(b, offset + 4)),
                         static_cast<std::int16_t>(s32(b, offset + 8)),
                         static_cast<std::int16_t>(s32(b, offset + 12))};
        offset += 16;
    }
    return diag;
}

MechPhysics decode_mgeo(std::span<const std::uint8_t> data) {
    auto b = strip_data_wrapper(data);
    if (b.size() < 28) invalid("truncated MGEO physics parameters");
    MechPhysics phys;
    phys.mass = s32(b, 0);
    phys.ground_clearance = s32(b, 0);
    phys.max_forward_speed = s32(b, 4);
    phys.max_reverse_speed = s32(b, 8);
    phys.turn_rate = s32(b, 12);
    phys.torso_twist_rate = s32(b, 16);
    phys.torso_twist_limit_deg = static_cast<double>(s32(b, 20)) * (1.0 / 65536.0);
    phys.armor_points = s32(b, 24);
    phys.collision_radius = s32(b, 24);
    return phys;
}

Navpoint parse_navp(std::span<const std::uint8_t> payload) {
    if (payload.size() < 36) invalid("truncated NAVP chunk payload");
    Navpoint nav;
    nav.x = s32(payload, 0);
    nav.y = s32(payload, 4);
    nav.z = s32(payload, 8);
    nav.yaw_deg = static_cast<double>(s32(payload, 12)) * (1.0 / 65536.0);
    nav.type = s16(payload, 16);
    nav.flags = s16(payload, 20);
    nav.native_flags = static_cast<std::uint16_t>(s16(payload, 18));
    nav.team = s16(payload, 22);
    nav.radius = static_cast<double>(u16(payload, 24)) * 100.0;
    for (std::size_t i = 28; i < payload.size(); ++i) {
        if (payload[i] == 0) break;
        nav.name += static_cast<char>(payload[i]);
    }
    return nav;
}

} // namespace mech2
