#pragma once

#include "mech2/input.hpp"
#include "mech2/math.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace mech2 {

// FUN_1003a240/FUN_1003a280: a value moving linearly to its target over `duration` ticks
// (seconds * 181), re-based on every step. FUN_1003a350/FUN_1003a3a0/FUN_1003a490 add an
// angular period (360): targets and steps wrap to +-period/2 and the value to fmod(period).
struct NativeCameraFilter {
    std::int64_t start{};   // +0x00 DAT_1017ef94 at the last step
    float target{};         // +0x04
    float value{};          // +0x08
    float duration{};       // +0x0c ticks
    float period{};         // +0x10 (angular filters only)
};
void native_camera_filter_init(NativeCameraFilter& f, float target, float value, double seconds,
    std::int64_t now, float period = 0.0f) noexcept;
[[nodiscard]] float native_camera_filter_step(NativeCameraFilter& f, std::int64_t now) noexcept; // FUN_1003a280
void native_camera_angle_target(NativeCameraFilter& f, float angle) noexcept;                 // FUN_1003a490
[[nodiscard]] float native_camera_angle_step(NativeCameraFilter& f, std::int64_t now) noexcept; // FUN_1003a3a0

// The camera record PTR_DAT_101824dc (0x10182438): position, heading (+0x0c), pitch (+0x10),
// roll (+0x14) and normalized focal (+0x18). Positive pitch looks down (FUN_1002e150 mode 0).
struct NativeCameraRecord {
    math::Vec3 position{};
    float yaw{}, pitch{}, roll{};
    float focal{1.0f};
};

// FUN_1002d240: the subject mech's eye point and orientation. With a scene node (+0x44) the
// eye is the node matrix applied to (0, *DAT_1018299c, 0); alive, the pitch and heading add
// the torso (+0x68/+0x6c) and the roll is half the node's; destroyed, they are the node's.
struct NativeCameraPose {
    math::Vec3 position{};
    float pitch{}, yaw{}, roll{};
};

// FUN_1001dc40: bearing and elevation (FUN_1002f180 table angles) and the horizontal and
// slant distances of a vector, divided through the FUN_1002f090 table sine.
struct NativeBearing {
    float bearing{}, elevation{}, horizontal{}, distance{};
};
[[nodiscard]] NativeBearing native_bearing(float dx, float dy, float dz) noexcept;

struct NativeCameraEvent {
    enum class Kind { Sound, Voice } kind{Kind::Sound};
    std::int32_t id{};
};

// FUN_1002cc40: six eye-relative offsets followed by a duration in native ticks.
struct NativeCameraKeyframe {
    math::Vec3 translation{};
    float yaw{}, pitch{}, roll{};
    std::int32_t duration_ticks{};
};
struct NativeCameraScript {
    std::array<NativeCameraKeyframe, 10> keys{};
    std::int32_t count{}, index{}, elapsed{};
    bool active{}; // DAT_10182950; completion is checked on the following frame.
    std::array<NativeCameraFilter, 6> filters{}; // x, y, z, yaw, pitch, roll (linear).
};

// The external/cockpit camera (FUN_1002cde0 and its mode handlers).
struct NativeCameraState {
    std::int32_t mode{};            // DAT_1018297c: requested mode (FUN_1002d070/FUN_1002d0a0)
    std::int32_t frame_mode{};      // DAT_10182970: mode run by the last FUN_1002cde0; -1 forces re-entry
    std::int32_t previous_mode{};   // DAT_10182974: mode before the ordnance camera
    std::int32_t death_mode{-1};    // DAT_1018298c: replaces every request while DAT_101808e8 is set
    std::int32_t initial_mode{};    // DAT_10182978: FUN_1002ccc0's request
    std::int32_t tracked{};         // DAT_10182998: the tracked mech slot
    std::int32_t subject{-1};       // DAT_10182994 as a slot: the mech FUN_1002d240 reads (-1 none)
    bool cockpit{};                 // DAT_10182984: FUN_1002d8a0 built the cockpit eye (reticle gate)
    bool cockpit_view{};            // DAT_10182988: a cockpit mode (0/6) ran this frame
    bool glance_idle{};             // DAT_101829b0: no glance key was held last frame
    float look_pitch{}, look_yaw{}; // DAT_1008de10 pilot_tilt, DAT_1008de14 pilot_pan
    float zoom_factor{1.0f};        // DAT_1008de2c zoom_factor (FUN_1002ccc0 sets 1)
    float cockpit_focal{1.0f};      // DAT_10182968
    float external_focal{1.0f};     // DAT_1018296c
    float distance{};               // DAT_10182954: 0 until the first external frame
    float min_distance{};           // DAT_10182958
    float max_distance{};           // DAT_1018295c
    float height{};                 // DAT_10182960
    float pan{180.0f};              // DAT_10182964 (.data 180: the camera starts behind the mech)
    float max_height{};             // DAT_10092fc0
    float min_height{};             // DAT_10093024
    float rise_velocity{};          // DAT_101829a4
    float rise_acceleration{0.2368f}; // DAT_101829a8
    std::int64_t rise_start{};      // DAT_101829ac
    NativeCameraFilter x{}, y{}, z{};        // 0x10092f80, 0x10092fb0, 0x10092ff0
    NativeCameraFilter slide{};              // 0x10092f90 (free eye forward motion)
    NativeCameraFilter look_yaw_filter{};    // 0x10092fa0
    NativeCameraFilter look_pitch_filter{};  // 0x10093000
    NativeCameraFilter yaw{}, pitch{};       // 0x10092fd0, 0x10093010 (period 360)
    NativeCameraRecord camera{};             // 0x10182438
    // Camera +0x40 (0x10182478): the far distance, the world's VIEW chunk's (FUN_1003bb70 at
    // 0x1003bd10). FUN_1002d170's copies leave it alone, so every view of a mission draws to it.
    float far_distance{150000.0f};
    NativeCameraRecord saved{};              // 0x10093030 (valid flag +0x18)
    bool saved_valid{};
    bool focal_changed{};                    // DAT_1017d798
    NativeCameraScript script;
    std::vector<NativeCameraEvent> events;   // Requested sounds/voices, oldest first.
};

// FUN_1002cc10 / FUN_1002ca40 / FUN_1002ca70. The first segment starts at the
// rendered camera minus the current cockpit eye; later segments start at the last
// filtered offsets. Native sequences hold at most ten keys and discard tick overshoot.
void native_camera_script_clear(NativeCameraState& s) noexcept;
bool native_camera_script_start(NativeCameraState& s, std::span<const NativeCameraKeyframe> keys,
    const NativeCameraPose& eye, std::int64_t now) noexcept;
struct NativeCameraImpulse;
// FUN_1001c450's three-key sequence; an active script suppresses replacement.
bool native_camera_impulse(NativeCameraState& s, const NativeCameraImpulse& impulse,
    const NativeCameraPose& eye, std::int64_t now) noexcept;

// FUN_1002d070: request a camera mode; while `destroyed` (DAT_101808e8) the request becomes
// DAT_1018298c, which is first set to 1.
void native_camera_request(NativeCameraState& s, std::int32_t mode, bool destroyed) noexcept;
// FUN_1002d0b0: the record's focal is DAT_10182968 in mode 0, else DAT_1018296c; a change sets
// DAT_1017d798 and plays sound 0x147. `reset` first sets both to 1.
void native_camera_apply_focal(NativeCameraState& s, bool reset) noexcept;
// FUN_1002ccc0 (SimMain setup): filter durations, zoom 1, the player as the tracked mech and
// FUN_1002d070(DAT_10182978).
void native_camera_reset(NativeCameraState& s, std::int64_t now, std::int32_t player_slot,
    bool player_present, bool destroyed) noexcept;
// FUN_1002d1c0(next, reset): with mechs present, move DAT_10182998 by +1 (next), -1, or to the
// player (reset), wrapping, skipping slots whose +0x15 & 0x48 is set (`blocked`), and force
// re-entry (DAT_10182970 = -1).
void native_camera_track(NativeCameraState& s, bool next, bool reset, std::int32_t player_slot,
    std::int32_t mech_count, const std::function<bool(std::int32_t)>& blocked);

// FUN_1002cde0 inputs for one frame.
struct NativeCameraInput {
    std::int64_t now{};              // DAT_1017ef94
    std::int32_t elapsed{};          // DAT_1017ef9c
    std::int32_t mech_count{1};      // DAT_101807f0
    std::int32_t player_slot{};      // DAT_1017f0a8
    bool destroyed{};                // DAT_101808e8
    bool net_tracking{};             // DAT_10182990 (network tracking camera)
    std::array<bool, 4> glance{};    // DAT_1008de36..39: left, right, up, down
    float eyepoint_tilt{};           // DAT_1008de18
    float eyepoint_pan{};            // DAT_1008de1c
    float eyepoint_slide{};          // DAT_1008de20
    float track_distance{};          // DAT_1008de24
    float track_height{};            // DAT_1008de28
    float radius{};                  // DAT_10113e50[0] mover +0xe8
    float clearance{};               // DAT_10113e50[0] mover +0xcc
    // FUN_1002d240 for a slot (DAT_10113e50 entry); nullopt when the slot is empty.
    std::function<std::optional<NativeCameraPose>(std::int32_t)> pose;
    // FUN_10010750: terrain height at a point (FUN_1002d020 adds 500 above 1e-7, else 200).
    std::function<float(const math::Vec3&)> ground;
    // FUN_100440e0: the tracked ordnance's camera record, if any.
    std::optional<NativeCameraRecord> ordnance;
};
// FUN_1002cde0: run the requested mode's handler on the camera record and store the mode in
// DAT_10182970. Modes 0/6 cockpit (FUN_1002d790), 1 external (FUN_1002d3d0), 3 ordnance
// (FUN_1002d360), 4 the power-5 rising camera (FUN_1002d920), anything else free eye
// (FUN_1002d9f0); no mechs or no subject also selects free eye.
void native_camera_frame(NativeCameraState& s, const NativeCameraInput& in);

// FUN_10036440 camera commands (and FUN_10035030 when DAT_10184838 debug mode is set).
struct NativeCameraCommandContext {
    bool player_hidden{};       // Player +0x14 & 2
    bool map_active{};          // FUN_10003c70: DAT_10178b7c == 4
    bool debug{};               // DAT_10184838
    bool destroyed{};           // DAT_101808e8
    bool ordnance_available{};  // FUN_10044130
    std::int32_t player_slot{};
    std::int32_t mech_count{1};
    std::function<bool(std::int32_t)> blocked;
};
struct NativeCameraCommandResult {
    bool handled{};
    bool leave_map{}; // FUN_10003c80 -> FUN_10003c90 (RADAR_MAP_TOGGLE from the map)
    bool reset_look{}; // DAT_1008de32/DAT_1008de35 (pilot tilt/pan reset bytes)
    bool reset_zoom{}; // DAT_1008de48 (zoom_factor_reset)
};
NativeCameraCommandResult native_camera_command(NativeCameraState& s, CommandId command,
    const NativeCameraCommandContext& context);

} // namespace mech2
