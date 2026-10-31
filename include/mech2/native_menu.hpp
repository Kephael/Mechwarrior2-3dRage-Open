#pragma once

#include "mech2/native_hud.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <string_view>
#include <string>
#include <optional>
#include <vector>

namespace mech2 {

// In-game overlays (FUN_10062a50..FUN_100633a0). SimMain registers overlay records in the order
// 4, 5, 1, 7, 8, 3 (0x10009533..0x1000956a); each is {id, active +4, requested +8, descriptor
// +0x0c, next +0x14}. Descriptors come from DAT_101996e8[id]: 4 MAIN MENU (0x10198e00), 5 SYSTEMS
// STATUS, 1 COMMAND COMPUTER, 7/8 command point pages and 3 the programmers' page.
enum class NativeMenuKind : std::int32_t { Submenu = 0, Value = 1, Accept = 2, Label = 3, Toggle = 4, Action = 5, Exit = 6 };
// Item value records and their getter/setter targets (overlays 4 and 5).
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
    LightAmplification, ImageEnhancement, Hud, AutoEject, // Overlay 5 GAMEKEY getters/setters.
    // Port extension (NativeOverlayState::port_settings); MW2.DLL has no such variables.
    Resolution, DisplayMode, Controls, MouseSensitivity, InvertMouse, ThrottleDecay, WeaponGroupsByKind, MouseTurnsLegs,
    Count
};
inline constexpr std::size_t kNativeMenuSettings = static_cast<std::size_t>(NativeMenuSetting::Count);
enum class NativeMenuCallback : std::int32_t { None, Choice, Slider, Abort, Flee,
    FormationStatus, CommandStatus, Formation, Order, TextBlock };
struct NativeMenuItem {
    NativeMenuKind kind{};
    std::string_view label;
    NativeMenuCallback callback{};
    NativeMenuSetting setting{NativeMenuSetting::Count};
    std::int32_t submenu{-1}; // Page index.
    std::int32_t argument{};
    std::string_view body; // FUN_10062610 formatted text, programmers' pages.
};
struct NativeMenuPage {
    std::string_view title;
    std::span<const NativeMenuItem> items;
    std::int32_t command_point{}; // Page +8, 0 all, otherwise formation slot.
};
// Overlay 4's pages: 0 MAIN MENU (0x10198c78), 1 ABORT MISSION, 2 GRAPHICS, 3 SET AUDIO VOLUME,
// 4 COMBAT VARIABLES, 5 FLEE TO WINDOWS.
[[nodiscard]] std::span<const NativeMenuPage> native_main_menu_pages() noexcept;
[[nodiscard]] std::span<const NativeMenuPage> native_menu_pages() noexcept;
struct NativeOverlayDescriptor {
    std::int32_t id{}, root{}, rows{};
    std::uint32_t flags{};
    NativeHudRect pane{}; // 16.16 fractions.
    std::int32_t frame_shape{-1};
    std::uint8_t text_color{}, selected_color{};
    std::int32_t title_x{}, number_x{}, value_x{};
};
[[nodiscard]] const NativeOverlayDescriptor* native_overlay_descriptor(std::int32_t id) noexcept;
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
struct NativeMenuCommand {
    bool formation{};
    std::int32_t value{}; // Formation 0..5, or FUN_10014820 order 2/3/5/7/11.
    std::int32_t point{}; // 0 all; 1..4 command point 2..5.
};

struct NativeOverlayState {
    std::vector<NativeOverlay> overlays{{4}, {5}, {1}, {7}, {8}, {3}};
    std::int32_t open_count{};     // DAT_100874e4
    bool input_enabled{true};      // DAT_1018548c: INPUT.MAP controls (FUN_10038f80/FUN_10038f90)
    std::int32_t key{};            // DAT_100874e0: this frame's menu key
    std::vector<std::int32_t> keys; // Consumed DAT_1008de64 codes still to be read, one per frame.
    std::vector<std::int32_t> stack; // Descriptor +0x08/+0x0c page stack (at most 8).
    std::array<NativeMenuPageState, 30> pages{}; // The recovered 29 and the port's CONTROLS.
    std::array<std::int32_t, kNativeMenuSettings> values{}; // Value record +0x04
    // The engine variables the getters read and setters write (DAT_10182508 and so on). The host
    // seeds and reads back the ones it models.
    std::array<std::int32_t, kNativeMenuSettings> engine{};
    std::uint32_t written{};              // Bit per setting whose setter ran (accept or toggle).
    // FUN_10030750 calls that changed Effects, Voice or Music: the host plays the preview.
    std::vector<std::pair<NativeMenuSetting, std::int32_t>> live_changes;
    // FUN_10061df0 calls the selected slider's live setter (+0x18) on every draw, changed or
    // not: the settings it ran for since the host last cleared the list.
    std::vector<NativeMenuSetting> live_calls;
    std::vector<NativeHudEvent> events;   // FUN_100319f0 sounds (0xdb move, 0xe1 select).
    NativeMenuAction action{};            // Set by the ABORT/FLEE accept callbacks.
    std::vector<NativeMenuCommand> commands;
    std::string formation_status;
    std::array<std::string, 5> command_status{};
    bool command_context_bound{};
    std::int32_t lance_members{5};
    std::array<bool,5> command_available{true,true,true,true,true};
    // Port extension (port_menu.hpp): GRAPHICS gains Resolution and Display and MAIN MENU a
    // CONTROLS page, drawn with as many rows as they need. Off, every page is the recovered one.
    bool port_settings{};
    // A setting with labels takes that many choices, its value indexing them.
    std::array<std::vector<std::string>, kNativeMenuSettings> choice_labels{};
};

// SimMain's mw2snd.cfg (0x10009112, 0x3c bytes into DAT_101839e8..): +4 effects, +8 voice
// (live only with flags +0x10 bit 1, the voice path), +0xc music; then FUN_100628b0 runs the
// menu setters on +0x14 object textmaps (FUN_10062960), +0x18 terrain textmaps (FUN_100629b0),
// +0x1c display detail (FUN_10062a00), +0x20 object density (FUN_10062a30) and +0x24 explosion
// chunks (FUN_10025ac0): the Combat Variables switches the shell saved. The port keeps each
// switch as its menu choice (nonzero is 1). A file shorter than 0x28 bytes changes nothing.
void native_apply_sound_config(std::array<std::int32_t, kNativeMenuSettings>& engine,
                               std::span<const std::uint8_t> config);

// FUN_10030ce0 -> FUN_1003e630 at SimMain exit: mw2snd.cfg written back (0x3c bytes) from the
// buffer SimMain read, with the fields of each setting whose setter ran: FUN_10030830 for
// effects (+4), voice (+8) and music (+0xc, flags +0x10 bits 0xc), FUN_10062960 / 0x100629b0 /
// 0x10062a00 / 0x10062a30 / FUN_10025ac0 for +0x14..+0x24. Shorter input is zero-filled.
[[nodiscard]] std::vector<std::uint8_t> native_sound_config_after(std::span<const std::uint8_t> original,
    const NativeOverlayState& state);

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
// Whether native_menu_key would consume `key`, without queueing it.
[[nodiscard]] bool native_menu_takes_key(const NativeOverlayState& s, std::int32_t key);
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
// `rows` above the descriptor's fits a longer page into the same pane (the port's pages).
[[nodiscard]] NativeMenuGeometry native_menu_geometry(std::int32_t width, std::int32_t height,
    std::uint32_t frame_bounds, std::int32_t overlay = 4, std::int32_t rows = 0);

// The REG_DWORD values Sky, Ground and Filter under HKLM\Software\Activision\MechWarrior 2:
// the menu setters 0x100639d0/0x10063a40/0x10063aa0 save through FUN_1003bab0 and the getters
// 0x10063990/0x10063a00/0x10063a70 read them back (FUN_1003ba10), Filter falling back to 1. The
// port keeps them as "Name=value" lines in a settings file.
struct NativeGraphicsRegistry {
    std::optional<std::int32_t> sky, ground, filter;
    bool operator==(const NativeGraphicsRegistry&) const = default;
};
[[nodiscard]] NativeGraphicsRegistry parse_graphics_registry(std::string_view text);
[[nodiscard]] std::string format_graphics_registry(const NativeGraphicsRegistry& values);

} // namespace mech2
