#pragma once

#include "mech2/assets.hpp"
#include "mech2/gameplay.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace mech2 {

using CockpitConfig = CockpitLayout;
using HudDiagramConfig = DamageDiagram;

struct NativeDamageZone;
// FUN_1001b9b0: packed capacity nibbles and current armor/structure select
// logical VFX colors 6 (normal), 3 (damage), 11 (severe), or 0 (destroyed).
// These are selectors into the runtime VFX color map, not fixed RGB values.
std::uint8_t native_paperdoll_palette(const NativeDamageZone& zone, float armor_scale = 1.0f);

// ============================================================================
// 1. VFX "1.10" Shape Tables (SHP category in MW2.PRJ)
// ============================================================================

struct VfxShape {
    std::uint32_t bounds{};
    std::uint32_t origin{};
    std::int16_t origin_x{};
    std::int16_t origin_y{};
    std::int32_t xmin{};
    std::int32_t ymin{};
    std::int32_t xmax{};
    std::int32_t ymax{};
    std::int32_t width{};
    std::int32_t height{};
    std::uint32_t shape_offset{};
    std::uint32_t colors_offset{};
    // Decoded 8-bit palette indices (width * height, row-major)
    std::vector<std::uint8_t> pixels;
    // Opaque pixel mask (width * height: 1 = opaque pixel drawn, 0 = transparent skip)
    std::vector<std::uint8_t> opaque_mask;
    // VFX_shape_colors at colors_offset: a U32 count, then {U8 index, 6-bit r, g, b}
    // entries. The shell's full-screen pictures carry one; most shapes do not.
    struct ColorEntry { std::uint8_t index{}, r{}, g{}, b{}; };
    std::vector<ColorEntry> colors;
};
// Overlays a shape's VFX_shape_colors onto `palette` (6-bit channels scaled by << 2).
void apply_vfx_shape_colors(Palette& palette, const VfxShape& shape) noexcept;

struct VfxShapeTable {
    std::string name;
    std::string version;
    std::uint32_t shape_count{};
    std::vector<VfxShape> shapes;
};

VfxShapeTable parse_vfx_shape_table(std::span<const std::byte> data, std::string name = {});
VfxShapeTable parse_vfx_shape_table(std::span<const std::uint8_t> data, std::string name = {});

void blit_vfx_shape(
    std::vector<std::uint8_t>& rgb,
    int fb_w,
    int fb_h,
    const VfxShape& shape,
    int dst_x,
    int dst_y,
    const Palette* palette = nullptr,
    bool use_origin = false);

// ============================================================================
// 2. VFX "1.\0\0" Bitmap Fonts (FONT category in MW2.PRJ)
// ============================================================================

struct VfxGlyph {
    std::uint32_t width{};
    std::uint32_t height{};
    std::uint32_t offset{};
    // Raw 8-bit row-major pixel indices (width * height)
    std::vector<std::uint8_t> pixels;
};

struct VfxFont {
    std::string name;
    std::string version;
    std::uint32_t char_count{};
    std::uint32_t point_height{};
    std::uint32_t font_background{};
    std::vector<VfxGlyph> glyphs;
};

VfxFont parse_vfx_font(std::span<const std::byte> data, std::string name = {});
VfxFont parse_vfx_font(std::span<const std::uint8_t> data, std::string name = {});

int measure_vfx_text_width(const VfxFont& font, std::string_view text, int char_spacing = 1);

void blit_vfx_text(
    std::vector<std::uint8_t>& rgb,
    int fb_w,
    int fb_h,
    const VfxFont& font,
    int x,
    int y,
    std::string_view text,
    RgbColor fg = {0, 255, 64},
    int char_spacing = 1);

// ============================================================================
// 3. Remaining 7 Archive Categories in MW2.PRJ
//    (TABL, LUMA, XYC, TEXT, NTXT, MTAB, DISP)
// ============================================================================

struct TablEntry {
    std::string name;
    std::uint16_t resource_id{};
};

struct TablDirectory {
    std::uint32_t reserved{};
    std::uint32_t entry_count{};
    bool is_pic_header{false};
    std::uint16_t pic_width{};
    std::uint16_t pic_height{};
    std::uint8_t pic_bpp{};
    std::vector<TablEntry> entries;

    std::optional<std::uint16_t> find(std::string_view key) const;
};

TablDirectory parse_tabl_directory(std::span<const std::byte> data);
TablDirectory parse_tabl_directory(std::span<const std::uint8_t> data);

struct LumaTable {
    std::string name;
    std::array<std::array<std::uint8_t, 256>, 16> shade_index{};

    std::uint8_t shade(std::size_t level, std::uint8_t color_index) const noexcept {
        return shade_index[level & 0x0f][color_index];
    }
};

LumaTable parse_luma_table(std::span<const std::byte> data, std::string name = {});
LumaTable parse_luma_table(std::span<const std::uint8_t> data, std::string name = {});

struct XycCoord {
    std::int16_t x{};
    std::int16_t y{};
};

struct XycTable {
    std::string name;
    bool is_rle{false};
    std::int16_t width{};
    std::int16_t height{};
    std::int16_t x{};
    std::int16_t y{};
    std::vector<std::uint8_t> pixels;
    std::vector<std::int16_t> words;
    std::vector<XycCoord> coords;
};

XycTable parse_xyc_table(std::span<const std::byte> data, std::string name = {});
XycTable parse_xyc_table(std::span<const std::uint8_t> data, std::string name = {});

std::string decode_xxt_raw(std::span<const std::byte> data);
std::string decode_xxt_raw(std::span<const std::uint8_t> data);
std::vector<std::string> decode_xxt_text(std::span<const std::byte> data);
std::vector<std::string> decode_xxt_text(std::span<const std::uint8_t> data);

std::vector<std::string> parse_ntxt_lines(std::span<const std::byte> data);
std::vector<std::string> parse_ntxt_lines(std::span<const std::uint8_t> data);

struct MtabRecord {
    std::uint32_t tonnage{};
    std::string code2;
    std::string code3;
    std::string internal_name;
    std::string display_name;
};

struct MtabTable {
    std::uint32_t count{};
    std::vector<MtabRecord> records;

    const MtabRecord* find_by_code3(std::string_view code3) const;
};

MtabTable parse_mtab_table(std::span<const std::byte> data);
MtabTable parse_mtab_table(std::span<const std::uint8_t> data);

struct DispModuleInfo {
    std::string name;
    std::size_t file_size{};
    std::uint16_t mz_magic{};
    std::uint32_t e_lfanew{};
    std::string header_signature;
    std::uint16_t machine{};
    std::uint16_t section_count{};
    bool is_valid_mz{false};
    bool is_pe{false};
    bool is_ne{false};
};

DispModuleInfo inspect_disp_module(std::span<const std::byte> data, std::string name = {});
DispModuleInfo inspect_disp_module(std::span<const std::uint8_t> data, std::string name = {});

// ============================================================================
// 4. 2D Cockpit & HUD Software Overlay Renderer
// ============================================================================

struct HudWeaponEntry {
    std::string name;
    int group{1};
    int ammo{-1}; // < 0 means energy weapon (no ammo counter)
    float cooldown{0.0f};
    bool ready{true};
    bool selected{false};
};

struct HudOverlayState {
    float speed_kph{0.0f};
    float throttle_pct{0.0f};
    float heat{0.0f};
    float max_heat{30.0f};
    float jump_jet_fuel_pct{100.0f};
    float heading_deg{0.0f};
    float torso_twist_deg{0.0f};
    float torso_pitch_deg{0.0f};

    // 15 BattleTech paperdoll damage zones: health ratio in [0.0, 1.0]
    std::array<float, 15> zone_health{
        1.0f, 1.0f, 1.0f, 1.0f, 1.0f,
        1.0f, 1.0f, 1.0f, 1.0f, 1.0f,
        1.0f, 1.0f, 1.0f, 1.0f, 1.0f
    };

    std::vector<HudWeaponEntry> weapons;
    std::string nav_name{"NAV ALPHA"};
    float nav_distance_m{0.0f};
    float nav_bearing_deg{0.0f};
    std::string mission_status{"OBJECTIVE: ENGAGE ALL HOSTILES"};

    const VfxFont* font{nullptr};
    const CockpitConfig* cockpit{nullptr};
    const HudDiagramConfig* diagram{nullptr};
};

void render_hud_overlay(
    std::vector<std::uint8_t>& rgb,
    int width,
    int height,
    const HudOverlayState& state);

// FUN_10007d10 (StartSupanim): the mission loading screen, 640 x 480. The picture is
// LAUNCH\<name>6.SHP: the -B= briefing name, "netmech" in a network game, else "supanm"
// (format "%c:%s\\%s6.%s"). Its shape 0 is drawn at (0, 0) with its own palette
// (FUN_1005e33a). In a single-player game the animation LAUNCH\<-G= name or "launch">6.SHP
// follows at x = trunc((640 - 1) * 0.55), y 0, frame `frame` mod its shape count; 0x10008090
// advances the frame every 0.33 s. Empty when the picture is missing.
struct LaunchScreen {
    static constexpr int kWidth = 640, kHeight = 480;
    std::vector<std::uint8_t> rgb; // kWidth * kHeight * 3
};
[[nodiscard]] std::optional<LaunchScreen> render_launch_screen(const std::filesystem::path& game_directory,
    const std::string& picture, bool networked, const std::string& animation = {}, std::uint32_t frame = 0);

// 0x10008090, the timer FUN_10007d10 starts at 0x10008050 with period 330000 (0.33 s): each
// tick redraws the picture and animation frame DAT_1017ecf0, then advances it. Only the timer
// writes DAT_1017ecf0 (zero at load), so the first tick redraws frame 0.
struct NativeLaunchTimer {
    std::uint32_t frame{}; // DAT_1017ecf0
    double next{0.33};     // Seconds after FUN_10007d10.
    // The frames drawn by `now` seconds after the picture, in order.
    std::vector<std::uint32_t> advance(double now);
};

} // namespace mech2
