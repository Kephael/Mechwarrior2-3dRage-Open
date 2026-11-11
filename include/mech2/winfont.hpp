#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace mech2 {

// A Windows raster font (FNT 2.0/3.0) from a .FON file's NE RT_FONT resources: what GDI
// draws dialog text with. The port does not ship one; see find_ms_sans_serif.
struct WinFont {
    std::string face;
    std::uint16_t points{};
    std::uint16_t height{};          // dfPixHeight
    std::uint16_t ascent{};
    std::uint16_t internal_leading{};
    std::uint8_t first_char{}, last_char{}, default_char{};
    struct Glyph {
        std::uint16_t width{};
        std::vector<std::uint8_t> bits; // width x height, 1 = ink
    };
    std::vector<Glyph> glyphs;       // first_char..last_char
    [[nodiscard]] const Glyph& glyph(unsigned char c) const;
    [[nodiscard]] int text_width(const std::string& text) const;
    // GdiGetCharDimensions: (widths of "a".."z" "A".."Z" + 26) / 52, the dialog base unit x.
    [[nodiscard]] int average_width() const;
};

// Every font in a .FON file.
[[nodiscard]] std::vector<WinFont> parse_fon(std::span<const std::uint8_t> bytes);

// The 96-dpi "MS Sans Serif" (sserife.fon) at `points`, looked for in $MECH2_FONT_DIR,
// the game directory, the per-user folder (launcher.hpp), Windows' Fonts folder and Wine's
// fonts (whose sserife.fon is Wine's own metric-compatible font). The size GDI would pick: the nearest character height.
[[nodiscard]] std::optional<WinFont> find_ms_sans_serif(const std::filesystem::path& game_directory, int points);

} // namespace mech2
