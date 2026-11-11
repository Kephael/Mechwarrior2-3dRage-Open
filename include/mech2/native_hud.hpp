#pragma once

#include "mech2/gameplay.hpp"
#include "mech2/input.hpp"
#include "mech2/math.hpp"
#include "mech2/native_camera.hpp"
#include "mech2/native_damage.hpp"
#include "mech2/native_random.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace mech2 {

// Native cockpit instruments (FUN_1001e3c0, array DAT_101124c0). Every instrument
// draws into a pane of the HUD window 0x10178ab0; rectangles are authored for
// 320x200 and scaled to the window by FUN_1001e330.
inline constexpr std::size_t kNativeInstrumentCount = 26;

enum NativeInstrument : std::size_t {
    kInstrumentPanel = 0,       // No callback; a panel-layout region (config +9).
    kInstrumentHidden = 1,      // Created hidden (DAT_10112534 = 0).
    kInstrumentDamage = 2,      // FUN_10011c80, mode DAT_10184830.
    kInstrumentWeaponFirst = 3, // 3..12: FUN_1001eaf0 weapon rows.
    kInstrumentTargetView = 13, // FUN_100215d0, mode DAT_101813cc; hidden unless config +9.
    kInstrumentTargetText = 14, // FUN_10021110
    kInstrumentObjectives = 15, // LAB_10017f40 (DAT_1018038c)
    kInstrumentMultiplayer = 16, // FUN_100181d0
    kInstrumentAutopilot = 17,  // LAB_10018790
    kInstrumentSpeed = 18,      // FUN_10018830 + FUN_1001c8e0
    kInstrumentMasc = 19,       // FUN_10018930
    kInstrumentHeat = 20,       // LAB_100189a0 + FUN_1001c680
    kInstrumentHeatRate = 21,   // FUN_10018a80 + FUN_1001c7d0
    kInstrumentJets = 22,       // LAB_10018af0 + FUN_1001ca80
    kInstrumentAltitude = 23,   // FUN_100225b0 (forward HUD)
    kInstrumentCompass = 24,    // FUN_10022dd0 / FUN_10022c20 (forward HUD)
    kInstrumentKills = 25,      // FUN_100186f0
};

// Inclusive window coordinates, as in a VFX pane.
struct NativeHudRect {
    std::int32_t x0{}, y0{}, x1{}, y1{};
    [[nodiscard]] constexpr std::int32_t width() const noexcept { return x1 - x0 + 1; }
    [[nodiscard]] constexpr std::int32_t height() const noexcept { return y1 - y0 + 1; }
    constexpr bool operator==(const NativeHudRect&) const = default;
};

// PTR_DAT_10180c38: 26 x {surface 0x10178ab0, x0, y0, x1, y1} at 320x200.
[[nodiscard]] const std::array<NativeHudRect, kNativeInstrumentCount>& native_instrument_defaults() noexcept;
// FUN_100023b0 (called once per mission by FUN_100045a0 with the display size
// DAT_10178af4): the nearest entry of 0x1017d2a0 {319,199}, {639,479}, {1023,767} with
// |x + 1 - w| + |y + 1 - h| below 7 (first on ties) sets DAT_101791e4 (shape/font
// base offset) and DAT_101791e8. Other sizes keep the previous values, which are the
// .bss zero, so they get 0.
[[nodiscard]] int native_hud_resolution(int width, int height) noexcept;
// DAT_101791e8 (paperdoll and static shapes): the resolution index, except 1 at 512x384.
[[nodiscard]] int native_hud_variant(int width, int height) noexcept;
// FUN_10006ac0 (16.16 fraction of 319/199) followed by FUN_10006790 (times the
// window extent, rounded on bit 15).
[[nodiscard]] NativeHudRect native_scale_rect(const NativeHudRect& rect, int width, int height) noexcept;
// FUN_10006980: 16.16 fractions times the pane extent (x1 - x0, y1 - y0), rounded on bit 15.
[[nodiscard]] std::array<std::int32_t, 2> native_pane_fraction(const NativeHudRect& pane,
    std::int32_t fx, std::int32_t fy) noexcept;

// Modern displays (a port extension, not in MW2.DLL): a frame that is not one of the native
// sizes lays the HUD out for a native 4:3 mode, 1024x768 when the frame holds it at full size and
// 640x480 otherwise, and draws each of its pixels as a block of the frame's centred 4:3 part.
// Native sizes, frames under 640x480 and !modern map one to one.
struct NativeDisplayHudMapping {
    int width{}, height{};      // The mode the HUD lays out for.
    float scale_x{1.0f}, scale_y{1.0f};
    int offset_x{}, offset_y{}; // The 4:3 part's corner in the frame.
    bool identity{true};
    // The frame rectangle [x0, x1) x [y0, y1) a HUD pixel covers.
    [[nodiscard]] std::array<int, 4> block(int x, int y) const noexcept;
};
[[nodiscard]] NativeDisplayHudMapping native_display_hud_mapping(int width, int height, bool modern) noexcept;

struct NativeHudLayout {
    int width{320}, height{200};
    int resolution{};  // DAT_101791e4: shape/font IDs are base + resolution.
    int variant{};     // DAT_101791e8: paperdoll (FUN_1001b5c0/FUN_1001b9b0) and static (FUN_10002240).
    std::array<NativeHudRect, kNativeInstrumentCount> panes{};
    // DAT_10180e40 text origins after FUN_1001e330 scales them by each pane.
    std::array<std::array<std::int32_t, 2>, kNativeInstrumentCount> text{};
    std::array<bool, kNativeInstrumentCount> visible{}; // DAT_10112530 (+0x70/+0x74).
};
// FUN_1003e250 (CPIT overrides instruments 0..14), FUN_1001e330 and FUN_1001e3c0.
// `panels` is config byte +9, which also shows instrument 13.
[[nodiscard]] NativeHudLayout native_hud_layout(const CockpitLayout* cpit, int width, int height,
    bool panels = false);

// FUN_1003a500 {value, target, shift}: value += (target - value) >> shift.
struct NativeHudFilter {
    std::int32_t value{};
    std::int32_t target{};
    std::int32_t shift{};
    std::int32_t step(std::int32_t to) noexcept;
};

// FUN_10001620: lerp the rect pair by a 16.16 fraction, rounded on bit 15.
// Axis 0 moves both axes, 1 only x0/x1 and 2 only y0/y1; other fields keep `out`.
[[nodiscard]] NativeHudRect native_rect_lerp(const NativeHudRect& from, const NativeHudRect& to,
    NativeHudRect out, std::int32_t t, int axis) noexcept;

// Panel open/close transition state {+0 active, +4 previous, +8 elapsed} (0x1017e2b8,
// 0x10180f10/0x10180f20). The data record {duration, A, B, out} is the caller's.
struct NativePanelTransition {
    std::int32_t active{}, previous{}, elapsed{};
    // FUN_10001610: arm the transition (the next step starts from the source rect).
    void reset() noexcept { previous = 0; active = 1; }
    // FUN_10001700 (staged = false) moves both axes together; FUN_100017e0 (staged)
    // moves x then y forward and y then x in reverse, each over half the duration.
    // `reverse` runs B -> A. Returns the frame's rect while active, else nullopt.
    std::optional<NativeHudRect> step(bool reverse, bool staged, std::int32_t duration,
        const NativeHudRect& a, const NativeHudRect& b, std::int32_t ticks) noexcept;
};
// Transition data: 181 ticks from the pane center point (32768 fractions) to the
// whole pane (0..65536), placed with FUN_10006840 (layouts 1/2: 0x1017e2c8/0x1017e328;
// instruments 2/13: 0x10180fd8/0x10180f78 via DAT_10180ff0).
inline constexpr std::int32_t kNativePanelTransitionTicks = 181;
[[nodiscard]] std::array<NativeHudRect, 2> native_panel_transition_rects(const NativeHudRect& pane) noexcept;

// Radar sound and voice requests (FUN_10031960 / FUN_10030660), recorded only.
struct NativeHudEvent {
    enum class Kind { Sound, Voice } kind{Kind::Sound};
    std::int32_t id{};
    std::int32_t volume{};
};
// FUN_10002120 animation records DAT_101791f0 (at most 7, DAT_1017d290 counts them).
// The only ANM2 chunk is in MW2PIT.BWD (BWD:2, the PITF of every mech BWD):
// {flags 0, period 18, kind 1, SHP 181 SNOWCLR}, so record 0 is the static.
struct NativeHudAnimation {
    std::int32_t state{};      // +0x00: 0 new, 2 playing, 1 finished, 3 held on the last frame.
    std::int32_t frames{};     // +0x04: FUN_1005e417 shape count, set on first use.
    std::int32_t period{1};    // +0x08: DAT_1017ef94 ticks per frame.
    std::int64_t start{};      // +0x0c: first-draw time; 0 is unset.
    std::int32_t flags{};      // +0x10: 1 play once, 2 hold the last frame, 8 free when finished.
    std::int32_t shape{};      // +0x14: base SHP ID; drawn as base + DAT_101791e8.
};
// ANM2 payload words {flags, period, kind, shape}; FUN_10002120 accepts kind 1 and shape >= 1.
struct NativeHudAnimationRecord {
    std::int16_t flags{}, period{}, kind{}, shape{};
};
// Every ANM2 chunk of a BWD document (payload +0x00..+0x07).
[[nodiscard]] std::vector<NativeHudAnimationRecord> native_hud_animation_records(std::span<const std::uint8_t> bwd);

// Cockpit display state set by commands and the draw callbacks.
struct NativeHudState {
    std::int32_t damage_mode{1};      // DAT_10184830: 0 off, 1 damage, 2 HTAL, 3 rear, 4 down, 5 ordnance.
    std::int32_t target_view_mode{1}; // DAT_101813cc: 0..2.
    bool hud{true};                   // DAT_101814a0
    bool hud_reticle{true};           // DAT_101814a4
    bool hud_target{true};            // DAT_101814a8
    bool hud_compass{true};           // DAT_101814ac
    bool hud_altitude{true};          // DAT_101814b4
    NativeHudFilter heat{0, 0, 1};      // 0x10180b98
    NativeHudFilter speed{0, 0, 1};     // 0x10180ba8
    NativeHudFilter heat_rate{0, 0, 4}; // 0x10180bb8
    NativeHudFilter jets{0, 0, 1};      // 0x10180bc8
    // Radar panels (config +9), FUN_10003010 initial values: DAT_10178b7c current layout
    // (0 off, 1 small, 2 large, 4 map), DAT_10178b88 requested layout (3 enter map,
    // 5 leave map) and DAT_10178b04 the previous layout.
    std::int32_t radar_layout{0};
    std::int32_t radar_request{1};
    std::int32_t radar_previous{0};
    std::array<std::int32_t, 5> radar_range{0, 200000, 200000, 0, 100000}; // Layout +0x18.
    std::int32_t radar_power{};          // DAT_10178afc: 4 powered, 1 power-up, 3 power-down.
    std::int32_t radar_power_previous{}; // DAT_10178b74
    bool map_view{};                     // DAT_1018253c == FUN_10003290 (saved in PTR_LAB_1017d744).
    bool map_saved{};                    // DAT_1017d754
    bool map_saved_reticle{true};        // DAT_1017d748
    bool map_saved_target{true};         // DAT_1017d750
    bool map_saved_hud{true};            // DAT_1017d74c
    NativePanelTransition radar_transition; // 0x1017e2b8, shared by layouts 1 and 2.
    NativePanelTransition damage_transition; // Instrument 2 +0x38 (0x10180f20).
    NativePanelTransition target_transition; // Instrument 13 +0x38 (0x10180f10).
    std::int32_t damage_power{};          // Instrument 2 +0x3c: power state at its last +0x78/+0x80.
    std::int32_t target_power{};          // Instrument 13 +0x3c.
    std::vector<NativeHudEvent> events;   // Requested radar sounds/voices, oldest first.
    std::uint32_t last_target{};        // DAT_101813d8
    std::int64_t message_until{};       // DAT_101813d4
    std::string target_label;           // Instrument 14 label (+0x10).
    float largest_armor{};              // DAT_101809a0: never reset by the original.
    bool objectives{};                  // DAT_1018038c: DISPLAY_OBJECTIVES (instrument 15).
    // Network play. DAT_101842dc is set only by SimMain (0x1000928d) when its session
    // argument is non-null, so single player keeps every field below at its default.
    bool network{};                     // DAT_101842dc
    std::int32_t communication{};       // DAT_10180388: -1 everyone, 1..7 one player (commands 0x42..0x49).
    std::string message;                // DAT_10117ec0: the 40-byte message being typed (FUN_10035ed0).
    // Instrument +0x06 damage levels (+0x6c setter): FUN_1001e940 increments, FUN_1001e5a0 clears.
    std::array<std::int16_t, kNativeInstrumentCount> instrument_damage{};
    bool damage_flicker{};              // DAT_1017f7c4 (instrument 2)
    bool target_flicker{};              // DAT_101813dc (instrument 13)
    bool radar_static{};                // DAT_1017d768 (radar panel, instrument 0 level)
    std::array<std::optional<NativeHudAnimation>, 7> animations{}; // DAT_101791f0
    std::int32_t animation_count{};     // DAT_1017d290
    bool animations_loaded{};           // PITF -> MW2PIT.BWD ANM2 replayed into `animations`.
    // FUN_10004280 damaged-map glitch: DAT_1017d740 (0 idle, 1 waiting, 2 shrinking), the
    // wait and end times DAT_10070008/DAT_1007000c and layout 4's transition state 0x1017e388.
    std::int32_t map_glitch{};
    std::int64_t map_glitch_start{}, map_glitch_end{};
    NativePanelTransition map_transition;
    bool view_shrunk{};                 // DAT_10178af0: FUN_10004140 moved the main view pane.
    // FUN_10004a20's present rect (DAT_1017d2e4 +0x20) for the frame just drawn; nullopt is a full present.
    std::optional<NativeHudRect> present_rect;
    // FUN_1001b1a0 (player power states 4 and 5) and FUN_100238a0 (restart).
    bool death_view{};                  // DAT_101808e8: forces the map exit and FUN_1002d070's camera.
    bool death_latch{};                 // DAT_101808fc
    bool disable_latch{};               // DAT_10180900 (never cleared by FUN_100238a0).
    std::int64_t disable_until{};       // Player mover +0x8c: now + 0x389 at the first power-5 tick.
    // FUN_1002cde0's camera: `mode` is DAT_1018297c (FUN_1002d070 forces DAT_1018298c, 1, while
    // DAT_101808e8 is set) and `frame_mode` DAT_10182970, the mode its last frame ran.
    NativeCameraState camera;
};
// FUN_10002120: append an ANM2 record; returns its index or -1.
std::int32_t native_hud_add_animation(NativeHudState& state, const NativeHudAnimationRecord& record) noexcept;
// FUN_10002240 frame selection: the frame to draw, or nullopt when nothing is drawn.
// `frames` is the shape count (FUN_1005e417); 0 frees the record (FUN_100021d0).
[[nodiscard]] std::optional<std::int32_t> native_hud_animation_frame(std::optional<NativeHudAnimation>& animation,
    std::int64_t now, std::int32_t frames) noexcept;
// FUN_1001e940 for the player: one draw RNG(10) per instrument; below 2 (edx 0) or 5
// (edx 1) increments that instrument's level. native_damage.cpp emits the same draws
// as CockpitInstrumentDisabled events; this applies one of them.
void native_hud_damage_instrument(NativeHudState& state, std::int32_t instrument) noexcept;
// FUN_1001e5a0 (FUN_100238a0 restart): every level back to 0.
void native_hud_reset_damage(NativeHudState& state) noexcept;
// FUN_10003010 radar layouts DAT_1017e5a8[1], [2] and [4] (0x1017e3c8, 0x1017e470,
// 0x1017e518): 16.16 window fractions, default/min/max range (+0x20/+0x24/+0x28),
// range label origin (+0x60/+0x64), bearing label origin (+0x68/+0x6c), the range
// prefix (+0x3c) and the map sounds (+0x0c enter, +0x10 leave; -1 none).
struct NativeRadarLayout {
    std::array<std::int32_t, 4> pane{};
    std::int32_t default_range{}, min_range{}, max_range{};
    std::array<std::int32_t, 2> label{};
    std::array<std::int32_t, 2> bearing_label{};
    std::string_view prefix;
    std::int32_t enter_sound{-1}, leave_sound{-1};
    // +0x78 -> +0x08 animation index for damage static (FUN_100043a0); -1 (none) in both
    // shipped layouts (0x1017e228, 0x1017e240), and nothing writes it.
    std::int32_t static_animation{-1};
};
[[nodiscard]] const NativeRadarLayout& native_radar_layout(std::int32_t layout) noexcept;
// FUN_10003cd0 on the current layout: 0 resets, 1 halves (below the minimum wraps
// to the maximum), 2 doubles (above the maximum wraps to the minimum).
void native_radar_zoom(NativeHudState& state, int direction) noexcept;
// FUN_100030b0: apply the requested layout. `forced_exit` is the map's own exit
// test (DAT_101808e8, or player +0x14 & 6). Leaving the map requests voice 0x11 only
// when DAT_10182970 (`state.camera.frame_mode`) is 1. Returns true when a transition ran.
bool native_radar_update(NativeHudState& state, bool forced_exit = false);
// FUN_1001b1a0 for the player: power state 4 sets DAT_101808e8 once (DAT_101808fc) and
// selects camera 1; power state 5 arms +0x8c = now + 0x389 once (DAT_10180900), selects
// camera 4 until then and sets DAT_101808e8 from that tick on.
void native_hud_player_power(NativeHudState& state, std::int32_t power_state, std::int64_t now) noexcept;
// FUN_100238a0 for the player (FUN_1001e5a0, DAT_101808e8 = DAT_101808fc = 0) and the
// restart command's FUN_1002d070(0).
void native_hud_restart_player(NativeHudState& state) noexcept;

// FUN_1002f090: the table sine of an angle in degrees. FUN_1002f010 fills DAT_10091ed0 with
// 512 quarter-wave floats sin(i * 0.003067961572265625) plus 1.0 at [512]; the index is
// ftol(x * 5.688889 + 0.5) of the angle folded into 0..90, and |angle| < 1e-7 returns 0.
[[nodiscard]] float native_table_sin(float degrees) noexcept;

// FUN_10001000's orthographic camera for one pane: the record {aim x, range, aim z, yaw,
// 90, 0}, DAT_10179844 = range / width units per pixel, camera +0x8c = 1 and +0x90 = +0x44.
struct NativeOrthoCamera {
    math::Vec3 eye{};
    float yaw{};
    float scale{1.0f};          // DAT_10179844
    float vertical{1.0f};       // Camera +0x90 (= +0x44): the up row DAT_10092f64..6c.
    std::int32_t width{1}, height{1};
    float near_z{1.0f};         // Camera +0x3c (FUN_1002e820): +0x18 * max(1, w >> 1) * 0.5 + 1.
    float far_z{};              // Camera +0x40: FUN_100032b0's fourth FUN_10001000 value.
    // FUN_1002ac80 rows of FUN_1002e640: {right . d, (up . d) * +0x90, forward . d}.
    [[nodiscard]] math::Vec3 to_camera(const math::Vec3& world) const noexcept;
    // LAB_100013a0: (w >> 1) + ftol(x / scale), (h - 1) - (h >> 1) - ftol(y / scale).
    [[nodiscard]] std::array<std::int32_t, 2> to_screen(const math::Vec3& camera) const noexcept;
    // FUN_100014b0: the screen point, visible when the depth's sign bit is clear and it is
    // inside 0..w-1 x 0..h-1.
    [[nodiscard]] std::array<std::int32_t, 2> project(const math::Vec3& world, bool& visible) const noexcept;
    std::int32_t range{};       // FUN_10001000's third argument (DAT_10179850/54 = -/+range/2).
    // FUN_10001220 without its +1 & 0x10 test: 4 nearer than +0x3c, 5 beyond +0x40, 6/7
    // outside the x/y extents (the up row unscaled), else 0. `depth` (DAT_100e4ea4) is the
    // forward distance of the sphere centre.
    [[nodiscard]] std::int32_t cull_sphere(const math::Vec3& center, float radius, float& depth) const noexcept;
};
// FUN_100032b0 + FUN_10001000 + FUN_1002e820: `ramp_start` is DAT_1017d758; a negative
// start extends the far plane to range - start. `normalized_focal` is camera +0x18.
[[nodiscard]] NativeOrthoCamera native_ortho_camera(const math::Vec3& origin, std::int32_t range, float yaw,
    std::int32_t width, std::int32_t height, float vertical, float normalized_focal, std::int32_t ramp_start) noexcept;

// Radar edge and cone points, relative to `pane` (only its extents are used).
// FUN_100073e0 -> FUN_100075a0: the rectangle point toward p from ((w)>>1, (h)>>1).
[[nodiscard]] std::array<std::int32_t, 2> native_rect_edge(const NativeHudRect& pane,
    const std::array<std::int32_t, 2>& p) noexcept;
// FUN_100078f0 -> FUN_10007b20: the ellipse point toward p (radii w/2-1-1 and ftol((w/2-1)*vs)-1).
[[nodiscard]] std::array<std::int32_t, 2> native_ellipse_edge(const NativeHudRect& pane,
    const std::array<std::int32_t, 2>& p, float vertical) noexcept;
// FUN_100079f0 (layouts 1/2) and FUN_10007490 (map): the cone end point at an angle in
// degrees (0 right, 90 up). A cosine below 1e-7 with the angle outside 90..270 selects
// FUN_100075a0/FUN_10007b20 cases 4/6, which return the pane origin.
[[nodiscard]] std::array<std::int32_t, 2> native_ellipse_cone(const NativeHudRect& pane, float degrees,
    float vertical) noexcept;
[[nodiscard]] std::array<std::int32_t, 2> native_rect_cone(const NativeHudRect& pane, float degrees,
    float vertical) noexcept;
// FUN_10002ee0 for layout 4's transition data 0x1017e398: A (0.35..0.65) and B (0..1) are
// FUN_100069f0 (x * 319, y * 199 * ftol-scaled by camera +0x44 * 1.2) then FUN_10006bc0
// (centered in the window, ((w - 1) - width - 2) / 2).
[[nodiscard]] std::array<NativeHudRect, 2> native_map_transition_rects(int width, int height,
    float vertical) noexcept;
inline constexpr std::int32_t kNativeMapTransitionTicks = 543; // 0x1017e398

// FUN_10003d40: the map skips mechs (code kind 0x100) whose +0x14 has 0x16 and other
// nodes with subtype 0x30/0x70. `code` is the geometry node +2 (OBJ +0x34).
[[nodiscard]] bool native_map_culled(std::uint16_t code, std::uint16_t mech_flags) noexcept;
// FUN_10026160: each GPS model part node gets (OBJ +0x34 & 0xf0) | 0x100 of its loaded
// REPR variant (FUN_10029490), owner +0x14 and OBJL location +0x16. Its subtype-0xa0
// FUN_10010170(obj, 0x1a0) subtree pass precedes the later parts' own codes, so it
// yields the same per-part code for shipped models (no 0xa0 part follows a child).
[[nodiscard]] constexpr std::uint16_t native_mover_part_code(std::uint16_t object_code) noexcept {
    return static_cast<std::uint16_t>(0x100 | (object_code & 0xf0));
}
// FUN_10003d90: the map's face attribute for a node code. Mechs (0x100) and GT objects
// (0x200) take the 0x1017e1f0 color of their alliance, 0x400 objects color 2, and
// 0x800 terrain and unclassified nodes the 0x4000 height ramp of the face's light nibble.
[[nodiscard]] std::uint16_t native_map_face_attr(std::uint16_t code, std::uint16_t attr,
    std::int32_t alliance, bool high_bank = false) noexcept;
// FUN_100040d0: ramp shade 0..15 of a vertex at camera depth `depth` under the map
// camera at height `range`; `start`/`span` are DAT_1017d758/DAT_1017d760.
[[nodiscard]] std::int32_t native_map_shade(std::int32_t range, float depth, std::int32_t start,
    std::int32_t span) noexcept;
// FUN_1003bb70 (PLNT +36/+40 into DAT_1017d75c/758, kept when both are zero) and
// FUN_10003010 (start - 1000): {DAT_1017d758, DAT_1017d760}.
[[nodiscard]] std::array<std::int32_t, 2> native_map_ramp(std::int32_t plnt36, std::int32_t plnt40) noexcept;
inline constexpr std::uint8_t kNativeMapBackground = 0xef; // DAT_10182728 (FUN_10027b60).

// FUN_1006003a (VFX): the midpoint ellipse at pane-relative (cx, cy) with radii (a, b),
// clipped to the pane and the 0..`limit_x` x 0..`limit_y` buffer. Points are absolute and
// in plotting order; a zero radius instead draws the FUN_1005ee13 line returned in `line`.
struct NativeEllipse {
    std::vector<std::array<std::int32_t, 2>> points;
    std::optional<std::array<std::int32_t, 4>> line;
};
[[nodiscard]] NativeEllipse native_vfx_ellipse(const NativeHudRect& pane, std::int32_t cx, std::int32_t cy,
    std::int32_t a, std::int32_t b, std::int32_t limit_x, std::int32_t limit_y);

// The world draw queue: FUN_10029cb0 walks the geometry node list, FUN_10029b30 runs
// FUN_1002b370 for each face of a node, and FUN_10029da0 sorts the queue (FUN_10029c20),
// expands whole-node entries and draws it through FUN_10029fa0. FUN_10025af0(320, 3000)
// sizes it; FUN_10004620 sets DAT_1018271c.
inline constexpr std::size_t kNativeQueueCapacity = 3000;   // DAT_10181eb4
inline constexpr std::int32_t kNativeQueueMultiLimit = 0xaf0; // DAT_1018271c
inline constexpr std::int64_t kNativeQueueArena = 320 << 10;  // DAT_10181eb8
// An entry: a polygon (item >= 0) or a whole node (~node index).
struct NativeQueueEntry {
    std::int32_t item{};
    float key{};
};
// FUN_1002b370's sort key from the depths (+8) of the clipped vertices under the node word
// DAT_100e4ebc: bit 2 the float average, else bit 4 the minimum (from 3.4e38), else the
// maximum (from 0); bit 1 then adds 2^28 (0x1017b6e0).
[[nodiscard]] float native_sort_key(std::uint16_t node_word, std::span<const float> depths) noexcept;
// FUN_10029c20: the unstable descending quicksort (pivot the first entry; scans stop on
// key <= pivot from the left and key >= pivot from the right).
void native_queue_sort(std::span<NativeQueueEntry> entries) noexcept;
struct NativeDrawQueue {
    std::vector<NativeQueueEntry> entries; // DAT_100e4ec0: DAT_10181ea4, then DAT_10181ea0.
    bool go{true};                         // DAT_100e4ea8
    std::int32_t multi{};                  // DAT_10182718: queued polygons of 2+ vertices.
    std::uint16_t node_word{};             // DAT_100e4ebc: the last node not culled.
    // DAT_10181eb0 / DAT_10181eac as offsets into the DAT_10181ea8 arena (FUN_10025b90).
    std::int64_t low{0}, high{kNativeQueueArena - 0x30};
    // FUN_10025bb0: one 0x3c-byte screen vertex from the top.
    void vertex() noexcept;
    // FUN_10025be0 and the tail of FUN_1002b370 for `count` clipped vertices: a 0x10-byte
    // record plus 4 * count bytes, then the entry when fewer than 3000 are queued. Returns
    // whether it was queued.
    bool polygon(std::int32_t item, std::span<const float> depths);
};
// FUN_10029cb0 + FUN_10029da0 over nodes in list order. `cull(node, depth)` is the
// DAT_10182540 hook (true culls; it sets the node depth DAT_100e4ea4); `walk(node, depth,
// queue)` is FUN_10029b30, which queues the node's faces and stops when `go` clears.
// Returns the draw order.
[[nodiscard]] std::vector<NativeQueueEntry> native_draw_order(std::span<const std::uint16_t> node_words,
    const std::function<bool(std::size_t, float&)>& cull,
    const std::function<void(std::size_t, float, NativeDrawQueue&)>& walk);

// FUN_10036440 cases MFD_CYCLE (FUN_10011c60), TOGGLE_HTAL..TOGGLE_DAMAGE_DISPLAY,
// TOGGLE_TARGET_DISPLAY, TOGGLE_HUD, DISPLAY_OBJECTIVES (0x41) and the radar commands
// (FUN_10003c40, FUN_10003c90, FUN_10003cd0). STARMATE_MENU..STARMATE_SEVEN_MENU
// (0x42..0x49) hide the objectives; networked they open the message prompt, otherwise
// they return false so their own handling still runs.
// Returns true when the command was a HUD command.
bool native_hud_command(NativeHudState& state, CommandId command) noexcept;

// Catalog +0x50 instrument label (FUN_1001df90 passes it to instrument +0x58).
[[nodiscard]] std::string_view native_weapon_hud_tag(std::int32_t catalog_id) noexcept;

// Weapon record fields read by FUN_1001eaf0, in native display order.
struct NativeHudWeapon {
    std::int32_t catalog{-1};  // +0x04; negative is an empty record.
    // +0x08: -1 destroyed, 0 cooling, 1 ready, 2 streaming, 3 repeat. FUN_1003efc0 leaves the
    // records past the MEK's weapons dead (-1), so a 'Mech without weapons shows reticle 0x6a.
    std::int32_t state{-1};
    std::int32_t group{};      // +0x0c
    std::int32_t ammo{-1};     // +0x20; negative shows no count.
};

struct NativeHudProjection {
    float x{}, y{}, depth{};
    bool visible{};
};

// FUN_100035f0 / FUN_100038a0 radar contacts that pass the sensor filters.
struct NativeHudRadarContact {
    math::Vec3 position{};
    std::int32_t alliance{2};
};
struct NativeHudRadarNav {
    math::Vec3 position{};
    bool designated{};           // FUN_100036c0: nav +0x24 & 0x20.
};
// Mission objective rows (LAB_10017f40 / FUN_10017a90): the player team's order table
// DAT_1013bdd0 + team * 0x3c0a, records of 0x13f bytes from +0x3a.
struct NativeHudObjective {
    std::uint8_t status{};       // +0x3a: 5 succeeded, 6 failed, else in progress.
    std::uint8_t priority{};     // +0x3b (MTBL +0x2e): 1 primary, 2 secondary, 4 tertiary, 8 return.
    bool visible{};              // +0xae (MTBL +0x04 'V').
    std::string text;            // +0xe7 (MTBL +0x57), 0x40 bytes; drawn as two 32-byte lines.
};

// Player and target state read by the instruments, in native units.
struct NativeHudInput {
    std::int32_t power_state{2};  // Mover +0xa0
    bool cockpit_camera{true};    // DAT_10182984
    std::int64_t now{};           // DAT_1017ef94
    std::int32_t elapsed_ticks{}; // DAT_1017ef9c
    // Gauges.
    float heat{};                 // +0x98
    float frame_heat{};           // +0x94
    float cooling_per_tick{};     // +0x9c
    std::int32_t jump_fuel{-1};   // +0xc0; negative hides the jets gauge.
    math::Vec3 velocity{};        // +0xf4..+0xfc, world units per tick.
    bool reverse_command{};       // Mover +0x2c above 0x80000000 (negative).
    float throttle{};             // Control +0x08; 1/64 is full.
    bool reverse{};               // Control +0x2f
    std::int32_t autopilot{};     // +0xbc: 1 and 2 show AUTOPILOT.
    bool masc{};                  // DAT_101808d4
    std::uint16_t flags{};        // +0x10c: 4 shutdown scheduled, 8 overridden, 0x80 lock, 0x8000 in cone.
    // Network play (instruments 16 and 25), read only when NativeHudState::network is set.
    std::int32_t net_view{};      // DAT_1018484c: 1 tracking, 2 regenerate prompt, 3 waiting (FUN_100360a0, SimMain).
    std::int32_t tracked{};       // DAT_10182998: the mech slot the death camera follows.
    std::int32_t player_slot{};   // DAT_1017f0a8
    struct Mech {                 // DAT_10113e50 slot
        bool present{};
        std::int32_t kind{1};     // +0x00
        std::uint16_t flags{};    // +0x14: 2 hidden, 4 destroyed; +0x15 & 0x48 blocks messages.
        std::int32_t alliance{};  // FUN_10019400
        std::string name;         // +0xe8
    };
    std::array<Mech, 8> mechs{};
    std::int32_t kills{};         // DAT_1018034c
    bool config_10{};             // Config byte +10 (MW2NET.CFG): team play.
    // Objectives (instrument 15): the player's team record (+0x04/+0x08/+0x0c seconds, +0x38 status).
    std::vector<NativeHudObjective> objectives;
    std::uint8_t mission_status{}; // 0 running, 2 success, 3 failure, 4 time exceeded.
    std::int32_t mission_start{}, mission_end{-1}, mission_time_limit{-1};
    // Weapons.
    std::array<NativeHudWeapon, 10> weapons{};
    std::int32_t selected{-1};    // +0xac
    // Damage.
    std::array<NativeDamageZone, 8> zones{};
    std::array<std::array<float, 2>, 8> zone_initial{}; // DAT_10071388 (front, rear) at setup.
    float armor_scale{1.0f};      // DAT_10180344
    // Target (+0xdc and its FUN_1001dc40 metrics).
    std::uint32_t target{0x1000};
    // GPS payload +0x2e -> mech +0xe8, NAVP +0x1c -> nav +0x04, GT +0x18 -> object +0x14.
    std::string target_name;
    // GPS payload +0x44 -> mech +0xfe, GT +0x2e -> object +0x2a; nav +0x1a is never written.
    std::string target_contents;
    std::uint16_t target_flags{}; // Object +0x14 / nav or object record +0x00.
    // 0x10112460: the mission's HTXT label for unidentified installations ("Unknown"
    // written in when empty); mechs and navs use their own fixed "Unknown".
    std::string unknown_object_label{"Unknown"};
    std::int32_t target_alliance{2}; // FUN_10019400 / FUN_10019420.
    float target_distance{};      // +0xc4
    math::Vec3 target_position{}; // +0xc8..+0xd0
    float target_radius{};        // Mech +0x20 -> +0xe8; objects use FUN_100294c0.
    std::int32_t designation{};   // DAT_10180c2c
    // Forward HUD (FUN_1001e610 arguments).
    float heading{};              // fmod(fmod(+0x60, 360) + 360, 360)
    float torso_twist{};          // fmod(player +0x0c, 360)
    // FUN_100440e0: the tracked shot's camera record, for instrument 2's ordnance view (mode 5).
    std::optional<NativeCameraRecord> ordnance;
    bool forward_rear_view{};     // DAT_1011cad0 (front): instrument 2's rear view looks along the torso
    bool zone_outlines{};         // DAT_10180b80 (michelin): FUN_1001b9b0 outlines each zone in 0xe
    float relative_bearing{};     // Target bearing - heading, wrapped to +-180.
    float relative_torso_bearing{}; // ... minus the torso twist, wrapped.
    float relative_pitch{};       // fmod(+0x1c + target elevation, 360)
    float aim_distance{};         // FUN_1002f390 to the target position.
    float altitude{};             // Object +0x54 - mover +0xcc
    float ground{};               // Object +0x74
    std::optional<float> target_altitude; // Target height reference, if any.
    std::optional<math::Vec3> reticle;    // FUN_10022f00 aim point.
    // Views: main camera position/yaw/roll, object +0x50.., +0x60, torso +0x6c.
    math::Vec3 camera_position{};
    float camera_yaw{}, camera_roll{};
    math::Vec3 position{};
    float object_heading{};
    bool target_has_record{true};         // FUN_1001daf0 found the target's object record (else SHP 0x5e NULLSEG).
    bool target_has_model{true};          // That record's +0x6c geometry is loaded (else SHP 0x5b NULLOBJ).
    // Radar: aim-node origin, torso twist (+0x0c) and the filtered contacts.
    math::Vec3 radar_origin{};
    std::vector<NativeHudRadarContact> radar_contacts;
    std::vector<NativeHudRadarNav> radar_navs;
    bool target_sensor_visible{true};     // Mech +0x14 & 0x1400 and not 0x800.
    std::uint16_t player_flags{};         // Player +0x14: 2 hidden, 4 destroyed, 0x10 shut down.
    // FUN_10063960(4): overlay 4 (MAIN_MENU, FUN_10062ab0) is active; FUN_10004280 then draws normally.
    bool main_menu_open{};
    // DAT_1017d758 (native_map_ramp()[0]): a negative start moves the radar far plane to range - start.
    std::int32_t map_ramp_start{-1000};
    bool target_nav_designated{};
    // Selected weapon (FUN_100229d0).
    std::int32_t selected_kind{};   // Catalog +0x00
    bool selected_guided{};         // Catalog +0x18
    std::int32_t selected_min_range{}; // Catalog +0x3c
    std::int32_t selected_max_range{}; // Catalog +0x40
};

// FUN_1001bfe0 3D views drawn into an instrument pane: the camera record
// {x, y, z, yaw, pitch, roll} with camera +0x18 (normalized focal) set to 2.0.
struct NativeHudView {
    // Rear and Down hide the player's own model while they draw (FUN_10010080 / FUN_100100b0
    // round FUN_1001bfe0 in FUN_10011c80); Ordnance, the tracked shot's camera, does not.
    enum class Kind { Rear, Down, Target, Radar, Map, Ordnance } kind{Kind::Rear};
    math::Vec3 eye{};
    float yaw{}, pitch{}, roll{};
    float focal{2.0f};
    std::uint32_t target{};      // Kind::Target: the +0xdc code rendered alone (FUN_10029eb0).
    // Kind::Target: DAT_1018251c for the view, 1 in target display mode 1 and 0 in mode 2
    // (0x100217e3): mode 1 draws the image enhancement's black faces and coloured edges.
    bool enhanced{};
    float range{};               // Kind::Radar/Map: FUN_10001000 orthographic width in world units.
    // Kind::Radar/Map: FUN_10001000's camera for the pane (see NativeOrthoCamera). FUN_10001180(0)
    // renders without clearing or depth testing; Kind::Map adds the FUN_100032b0 hooks
    // (0x10003d40/0x10003d90/0x10003f70) over a pane already filled with 0xef.
    std::optional<NativeOrthoCamera> ortho{};
};

// Drawing services. Shape IDs are absolute SHP resource IDs; text color replaces
// glyph index 14 (0x1017953c). Coordinates are window pixels.
class NativeHudCanvas {
public:
    virtual ~NativeHudCanvas() = default;
    // FUN_1005f8f1 at (x + xmin, y + ymin), clipped to `clip`; color index 6 may be remapped.
    virtual void shape(std::int32_t id, std::int32_t x, std::int32_t y, const NativeHudRect& clip,
        std::int32_t recolor6 = -1) = 0;
    // FUN_100614f9
    virtual void text(std::int32_t x, std::int32_t y, std::string_view text, std::uint8_t color,
        const NativeHudRect& clip) = 0;
    // FUN_1005ee13
    virtual void line(std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1,
        std::uint8_t color, const NativeHudRect& clip) = 0;
    // One pixel (FUN_1006003a writes the buffer directly).
    virtual void pixel(std::int32_t x, std::int32_t y, std::uint8_t color, const NativeHudRect& clip) {
        line(x, y, x, y, color, clip);
    }
    [[nodiscard]] virtual std::int32_t font_height() const = 0;           // FUN_1005d834
    [[nodiscard]] virtual std::int32_t char_width(char c) const = 0;     // FUN_1005d847
    // FUN_1005e2dc (width, height) and FUN_1005e2b9 origin low word; nullopt when absent.
    [[nodiscard]] virtual std::optional<std::array<std::int32_t, 2>> shape_size(std::int32_t id) const = 0;
    [[nodiscard]] virtual std::int32_t shape_origin_y(std::int32_t id) const = 0;
    // FUN_1005e297(shape, 0): image 0's header bounds dword (xmax << 16 | height); nullopt when absent.
    [[nodiscard]] virtual std::optional<std::uint32_t> shape_bounds(std::int32_t) const { return std::nullopt; }
    // FUN_1002ea50 into the full-window pane 0x10178ad0.
    [[nodiscard]] virtual NativeHudProjection project(const math::Vec3& world) const = 0;
    [[nodiscard]] virtual float focal_length() const = 0;                // Camera +0x8c
    [[nodiscard]] virtual std::int32_t viewport_width() const = 0;       // Camera +0x7c
    [[nodiscard]] virtual float vertical_scale() const { return 1.0f; }  // Camera +0x44
    // FUN_1005ff51: fill the pane with a color.
    virtual void fill(const NativeHudRect& pane, std::uint8_t color) = 0;
    // FUN_1001bfe0; returns false when the view cannot be rendered.
    virtual bool view(const NativeHudView&, const NativeHudRect&) { return false; }
    // FUN_1005e417: images in a shape table (0 when absent).
    [[nodiscard]] virtual std::int32_t shape_frames(std::int32_t id) const { return shape_size(id) ? 1 : 0; }
    // FUN_1005f8f1 with an image index.
    virtual void shape_frame(std::int32_t id, std::int32_t frame, std::int32_t x, std::int32_t y,
        const NativeHudRect& clip) {
        if (frame == 0) shape(id, x, y, clip);
    }
};

// Paperdoll resources (FUN_1003e100 loads the HUDF file): integer 0 (DAT_101125a0) and its
// 15 zone rectangles.
struct NativeHudPaperdoll {
    std::int32_t shape_id{-1};     // Base SHP ID; the drawn shape adds DAT_101791e8.
    std::array<CockpitRect, 15> zones{};
};

// FUN_1001e610 for one frame: the power state selects the callback set, then
// FUN_10022500 draws the forward HUD. Gauge filters and labels advance in `state`.
// `panels` is config byte +9, which enables the radar (FUN_10003070 / FUN_100032b0).
// `random` is the shared FUN_1003b6f0 stream; the damage flicker draws from it. Without
// it, level-1 instruments keep their current flicker flag.
void draw_native_hud(NativeHudState& state, const NativeHudLayout& layout, const NativeHudInput& input,
    const NativeHudPaperdoll& paperdoll, NativeHudCanvas& canvas, bool panels = false,
    NativeRandomSequence* random = nullptr);
// FUN_10018830's "%d kph": FUN_1002f390's approximate length (not the Euclidean one) of the
// velocity at mover +0xf4..+0xfc in units per tick, * 6.516f * 1.5, truncated; negated
// while the scalar speed +0x2c is negative. Level headings read from 11.6% low (45 degrees)
// to 3.1% high (about 14 degrees off an axis).
[[nodiscard]] std::int32_t native_speed_readout(math::Vec3 velocity, bool reverse) noexcept;
// FUN_10017960: ticks as "%2.2d:%2.2d:%05.2f" (hours, minutes, ticks / 181 seconds).
[[nodiscard]] std::string native_objective_clock(std::int32_t ticks);
// FUN_100179f0: seconds as "%2.2d:%2.2d:%2.2d".
[[nodiscard]] std::string native_objective_time(std::int32_t seconds);
// FUN_100032b0 for the current radar layout; `pane` replaces the layout's pane
// while a FUN_10004140 transition runs (labels keep their original offsets).
void draw_native_radar(NativeHudState& state, const NativeHudLayout& layout, const NativeHudInput& input,
    NativeHudCanvas& canvas, const std::optional<NativeHudRect>& pane = std::nullopt);

// FUN_1001cc90: a horizontal bar of `rows` rows; rows are shaded color-1, color,
// color-1, color-2 by quarter. FUN_1001cb40 is the vertical form, drawn upward from y.
void native_hud_bar(NativeHudCanvas& canvas, const NativeHudRect& pane, std::int32_t x, std::int32_t y,
    std::int32_t length, std::int32_t rows, std::int32_t color);
void native_hud_column(NativeHudCanvas& canvas, const NativeHudRect& pane, std::int32_t x, std::int32_t y,
    std::int32_t columns, std::int32_t height, std::int32_t color);

// FUN_10022f80/FUN_10023160/FUN_10022af0: FUN_100073e0 on the main view pane 0x10178ad0
// (the window): the edge point toward (x, y), up to (w >> 1) * 2 and (h >> 1) * 2.
[[nodiscard]] std::array<std::int32_t, 2> native_hud_edge_point(std::int32_t x, std::int32_t y,
    std::int32_t width, std::int32_t height) noexcept;

} // namespace mech2
