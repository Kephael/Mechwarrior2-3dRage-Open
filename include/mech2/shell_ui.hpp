#pragma once

#include "mech2/assets.hpp"
#include "mech2/hud2d.hpp"
#include "mech2/mpack.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace mech2 {

// A 640 x 480 8-bit screen as MW2SHELL composes it, with the palette it shows.
struct ShellCanvas {
    static constexpr int kWidth = 640, kHeight = 480;
    std::vector<std::uint8_t> pixels = std::vector<std::uint8_t>(kWidth * kHeight, 0);
    Palette palette{};
    [[nodiscard]] std::vector<std::uint8_t> rgb() const;
};

// FUN_10019156 / VFX_string_draw: a leading '~' centres the text on x (x - width / 2);
// y is the top. Width sums VFX_character_width (FUN_1001753e). Glyph pixels go through
// `remap`; a result of 255 is transparent.
void draw_shell_text(ShellCanvas& canvas, const VfxFont& font, int x, int y, const std::string& text,
    const std::array<std::uint8_t, 256>& remap);
[[nodiscard]] int shell_text_width(const VfxFont& font, const std::string& text);

// A hotspot record (0x1c bytes): an inclusive rectangle (FUN_100046d1) and a label. A
// '<' label is drawn when the screen is built (FUN_10003b60); any other label only while
// the mouse is inside (FUN_100044b6).
struct ShellHotspot {
    int x1{}, y1{}, x2{}, y2{};
    int label_x{}, label_y{};
    std::string label;
};

// FUN_10003b60's remap: 0 transparent, 1 -> palette 6, others unchanged.
[[nodiscard]] std::array<std::uint8_t, 256> shell_hotspot_remap() noexcept;
// FUN_10003f0a: the last hotspot containing the point, or -1.
[[nodiscard]] int shell_hotspot_at(const std::vector<ShellHotspot>& hotspots, int x, int y) noexcept;

// What a screen asks of ShellMain: post `message` with the mode word set.
struct ShellAction {
    std::uint32_t message{};
    std::int32_t mode{-1};
};

// The main menu (FUN_10005190 / FUN_100052a5): DATABASE.MW2 ID 1, hotspots from
// 0x10077eb8 (three of its four records), font ID 0x1c (DAT_10087a20).
class ShellMainMenu {
public:
    explicit ShellMainMenu(const MPackDatabase& database);
    [[nodiscard]] const std::vector<ShellHotspot>& hotspots() const noexcept { return hotspots_; }
    // The screen with the hovered hotspot's label.
    [[nodiscard]] ShellCanvas render(int mouse_x, int mouse_y) const;
    // A click at the point: Trials 0x40d mode 2, Wolf hall 0x415 mode 0, Jade Falcon hall
    // 0x415 mode 1.
    [[nodiscard]] std::optional<ShellAction> click(int mouse_x, int mouse_y) const;

private:
    PcxImage background_;
    VfxFont font_;
    std::vector<ShellHotspot> hotspots_;
};

} // namespace mech2
