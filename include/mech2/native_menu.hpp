#pragma once

#include "mech2/native_hud.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace mech2 {

// In-game overlays (FUN_10062a50..FUN_100633a0). SimMain registers overlay records in the order
// 4, 5, 1, 7, 8, 3 (0x10009533..0x1000956a); each is {id, active +4, requested +8, descriptor
// +0x0c, next +0x14}. Descriptors come from DAT_101996e8[id]: 4 MAIN MENU (0x10198e00), 5 SYSTEMS
// STATUS, 1 COMMAND COMPUTER, 7/8 command point pages and 3 the programmers' page. Only overlay 4's
// descriptor is ported; the others never open.
enum class NativeMenuKind : std::int32_t { Submenu = 0, Value = 1, Accept = 2, Label = 3, Toggle = 4, Action = 5, Exit = 6 };
// Item value records and their getter/setter targets (overlay 4).
enum class NativeMenuSetting : std::int32_t {
    TexturedSky,      // 0x101997c0: DAT_10182508 ("Off"/"On")
    TexturedGround,   // 0x101997e8: DAT_1018250c
    FilterTextures,   // 0x10199810: FUN_100648a0
    ObjectTextmaps,   // 0x10199298: texture flags 0x100 | 0x200
    TerrainTextmaps,  // 0x101992c0: texture flag 0x800
    DisplayDetail,    // 0x101992e8: "Low"/"High"
    ObjectDensity,    // 0x10199310: "Low"/"High"
    ExplosionChunks,  // 0x10199338: DAT_10181e9c
    Music,            // 0x10199560: channel 2, slider 0..0x10000
    Effects,          // 0x10199510: channel 0
    Voice,            // 0x10199538: channel 1
    Count
};
inline constexpr std::size_t kNativeMenuSettings = static_cast<std::size_t>(NativeMenuSetting::Count);
enum class NativeMenuCallback : std::int32_t { None, Choice, Slider, Abort, Flee }; // FUN_10062400, FUN_10061df0, 0x10061930, 0x10061990
struct NativeMenuItem {
    NativeMenuKind kind{};
    std::string_view label;
    NativeMenuCallback callback{};
    NativeMenuSetting setting{NativeMenuSetting::Count};
    std::int32_t submenu{-1}; // Page index.
};
struct NativeMenuPage {
    std::string_view title;
    std::span<const NativeMenuItem> items;
};
// Overlay 4's pages: 0 MAIN MENU (0x10198c78), 1 ABORT MISSION, 2 GRAPHICS, 3 SET AUDIO VOLUME,
// 4 COMBAT VARIABLES, 5 FLEE TO WINDOWS.
[[nodiscard]] std::span<const NativeMenuPage> native_main_menu_pages() noexcept;
inline constexpr std::uint32_t kNativeMainMenuFlags = 0x11; // Descriptor +0x04.

struct NativeOverlay {
    std::int32_t id{};
    std::int32_t active{};     // +0x04
    std::int32_t requested{};  // +0x08
    bool loaded{};             // +0x0c descriptor set by FUN_10062e30
};
struct NativeMenuPageState {
    std::int32_t state{};    // Page +0x00: 0 idle, 1 entered, 2 running, 3 open submenu, 4 accept, 5 back
    std::int32_t selected{}; // Page +0x10
};
enum class NativeMenuAction { None, AbortMission, FleeToWindows };

struct NativeOverlayState {
    std::vector<NativeOverlay> overlays{{4}, {5}, {1}, {7}, {8}, {3}};
    std::int32_t open_count{};     // DAT_100874e4
    bool input_enabled{true};      // DAT_1018548c: INPUT.MAP controls (FUN_10038f80/FUN_10038f90)
    std::int32_t key{};            // DAT_100874e0: this frame's menu key
    std::vector<std::int32_t> keys; // Consumed DAT_1008de64 codes still to be read, one per frame.
    std::vector<std::int32_t> stack; // Descriptor +0x08/+0x0c page stack (at most 8).
    std::array<NativeMenuPageState, 6> pages{};
    std::array<std::int32_t, kNativeMenuSettings> values{}; // Value record +0x04
    // The engine variables the getters read and setters write (DAT_10182508 and so on). The host
    // seeds and reads back the ones it models.
    std::array<std::int32_t, kNativeMenuSettings> engine{};
    std::vector<NativeHudEvent> events;   // FUN_100319f0 sounds (0xdb move, 0xe1 select).
    NativeMenuAction action{};            // Set by the ABORT/FLEE accept callbacks.
};

// FUN_10063890 / FUN_10063960: the record for an id, and its active value (0 when absent).
[[nodiscard]] NativeOverlay* native_overlay_find(NativeOverlayState& s, std::int32_t id) noexcept;
[[nodiscard]] std::int32_t native_overlay_status(const NativeOverlayState& s, std::int32_t id) noexcept;
// FUN_10062ab0: request an overlay while none is open (DAT_100874e4 == 0).
bool native_overlay_open(NativeOverlayState& s, std::int32_t id) noexcept;
// FUN_10062ae0: open when inactive, request close when active.
bool native_overlay_toggle(NativeOverlayState& s, std::int32_t id) noexcept;
// FUN_10062f50: request close.
void native_overlay_close(NativeOverlayState& s, std::int32_t id) noexcept;
// FUN_10062b20: close and free every record (the list stays empty).
void native_overlay_clear(NativeOverlayState& s) noexcept;
// FUN_10063020 for one DAT_1008de64 key code: with an active overlay, Esc and digits always go to
// the menu, and with descriptor flag 1 also Tab (9), Enter (0xd), space, 0xc6..0xc9 and Shift-Tab
// (0x209). Returns true when the key is consumed (DAT_1008de64 cleared, no GAMEKEY dispatch).
bool native_menu_key(NativeOverlayState& s, std::int32_t key);
// FUN_100631d0 for one frame: apply open/close requests, then run the first active overlay
// (FUN_10063260 -> FUN_100633a0), drawing through `canvas` when given. `view_shrunk` is
// DAT_10178af0; `variant` is DAT_101791e8 for the shape IDs.
void native_overlay_frame(NativeOverlayState& s, bool view_shrunk, NativeHudCanvas* canvas,
    std::int32_t width, std::int32_t height, std::int32_t variant);

// FUN_10062b60 geometry of overlay 4 for a window (16.16 descriptor values converted by
// FUN_10006790/FUN_10006980 and the frame shape's FUN_1005e297 bounds).
struct NativeMenuGeometry {
    NativeHudRect text{};   // Descriptor +0x00 pane
    NativeHudRect frame{};  // Descriptor +0x18 pane
    std::array<std::int32_t, 2> title{}, cursor{}, number{}, value{}; // Pane-relative (+0x48..+0x64)
    std::int32_t row_height{};                                        // +0x44
};
[[nodiscard]] NativeMenuGeometry native_menu_geometry(std::int32_t width, std::int32_t height,
    std::uint32_t frame_bounds);

} // namespace mech2
