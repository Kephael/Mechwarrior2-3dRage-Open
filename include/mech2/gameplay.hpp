#pragma once
#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace mech2 {

struct AnimationTrack {
    std::int32_t joint_id{};
    std::int32_t track_type{}; // 1 = linear translation, 3 = angular rotation in degrees
    std::vector<float> values; // keyframe samples (rotation angles in degrees)
};

struct AnimationCommand {
    std::uint32_t flags{};
    // Shared .3DI command footer, four signed selector bytes per command.
    std::array<std::int8_t, 4> selectors{{-1, -1, -1, -1}};
};

struct Animation {
    std::int32_t track_count{};
    std::int32_t frame_count{};
    std::vector<AnimationTrack> tracks;
    // Older pose-only synthetic resources may omit the command footer.
    std::vector<AnimationCommand> commands;
};

struct CockpitRect {
    std::int16_t x{};
    std::int16_t y{};
    std::int16_t width{};
    std::int16_t height{};
};

struct CockpitLayout {
    // 5 Viewports: 0: Forward, 1: Left, 2: Right, 3: Rear, 4: Up
    std::array<CockpitRect, 5> viewports{};
    // 15 MFD / Instrument bounding boxes
    std::array<CockpitRect, 15> instruments{};
    // Targeting reticle calibration point
    std::int16_t crosshair_x{};
    std::int16_t crosshair_y{};
};

struct HudPoint {
    std::int32_t x{};
    std::int32_t y{};
};

struct DamageDiagram {
    // 5 Anchor points
    std::array<HudPoint, 5> anchors{};
    // 3 Scale parameters
    std::array<std::int32_t, 3> scale{};
    // 15 BattleTech Mech Paperdoll Damage Zones (screen percentages 0..100)
    // 0: Center Torso (Front), 1: Head, 2: Center Torso (Rear),
    // 3: Right Torso (Front), 4: Right Torso (Rear), 5: Left Torso (Front), 6: Left Torso (Rear),
    // 7: Right Arm, 8: Right Arm Weapon, 9: Left Arm, 10: Left Arm Weapon,
    // 11: Right Leg, 12: Right Foot, 13: Left Leg, 14: Left Foot
    std::array<CockpitRect, 15> zones{};
};

struct MechPhysics {
    // Legacy inferred names retained for source compatibility. MGDF +4..+16
    // have not been verified as speeds/rates; see physics-movement-observations.
    std::int32_t mass{};
    std::int32_t max_forward_speed{}; // MGDF +4, mover +0xd0: the aim-ray height offset (FUN_100421a0).
    std::int32_t max_reverse_speed{};
    std::int32_t turn_rate{};
    std::int32_t torso_twist_rate{};
    double torso_twist_limit_deg{}; // maximum torso twist angle in degrees
    std::int32_t armor_points{}; // legacy alias (offset +24 in MGDF)
    std::int32_t collision_radius{}; // mover collision radius in world units (offset +24 in MGDF, FUN_1003de10)
    std::int32_t ground_clearance{}; // MGDF +0; mover +0xcc in FUN_100196a0
};

struct Navpoint {
    std::int32_t x{};
    std::int32_t y{};
    std::int32_t z{};
    double yaw_deg{};
    std::int16_t type{};     // Payload +16 -> runtime +0x00; zero fails FUN_1001d1d0.
    std::int16_t flags{};    // Payload +20 (legacy label); native runtime owner +0x08.
    std::uint16_t native_flags{}; // Payload +18 -> runtime +0x24 (bit 1 claimed).
    std::int16_t team{};     // Payload +22 -> runtime +0x0c.
    double radius{};
    std::string name;
};

// Parsers and decoders
Animation parse_3di(std::span<const std::uint8_t> data);
CockpitLayout decode_cpit(std::span<const std::uint8_t> data);
DamageDiagram decode_hud(std::span<const std::uint8_t> data);
MechPhysics decode_mgeo(std::span<const std::uint8_t> data);
Navpoint parse_navp(std::span<const std::uint8_t> payload);

} // namespace mech2
