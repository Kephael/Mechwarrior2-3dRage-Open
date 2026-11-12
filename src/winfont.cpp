#include "mech2/winfont.hpp"
#include "mech2/launcher.hpp"

#include <cstdlib>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace mech2 {
namespace {

std::uint32_t u8(std::span<const std::uint8_t> b, std::size_t at) {
    if (at >= b.size()) throw std::runtime_error("FON read past the end");
    return b[at];
}
std::uint32_t u16(std::span<const std::uint8_t> b, std::size_t at) { return u8(b, at) | u8(b, at + 1) << 8; }
std::uint32_t u32(std::span<const std::uint8_t> b, std::size_t at) { return u16(b, at) | u16(b, at + 2) << 16; }

WinFont parse_fnt(std::span<const std::uint8_t> f) {
    const auto version = u16(f, 0);
    if (version != 0x200 && version != 0x300) throw std::runtime_error("unsupported FNT version");
    if (u16(f, 0x42) & 1) throw std::runtime_error("vector FNT fonts are not supported");
    WinFont font;
    font.points = static_cast<std::uint16_t>(u16(f, 0x44));
    font.ascent = static_cast<std::uint16_t>(u16(f, 0x4a));
    font.internal_leading = static_cast<std::uint16_t>(u16(f, 0x4c));
    font.height = static_cast<std::uint16_t>(u16(f, 0x58));
    font.first_char = static_cast<std::uint8_t>(u8(f, 0x5f));
    font.last_char = static_cast<std::uint8_t>(u8(f, 0x60));
    font.default_char = static_cast<std::uint8_t>(u8(f, 0x61));
    for (auto at = u32(f, 0x69); at < f.size() && f[at]; ++at) font.face += static_cast<char>(f[at]);
    // The character table: {width, offset} with a 16-bit (2.0) or 32-bit (3.0) offset; the
    // bitmap is stored in 8-pixel columns, each `height` bytes, top to bottom.
    const std::size_t table = version == 0x200 ? 0x76 : 0x94, entry = version == 0x200 ? 4 : 6;
    for (std::size_t c = font.first_char; c <= font.last_char; ++c) {
        const auto at = table + (c - font.first_char) * entry;
        WinFont::Glyph glyph;
        glyph.width = static_cast<std::uint16_t>(u16(f, at));
        const auto offset = version == 0x200 ? u16(f, at + 2) : u32(f, at + 2);
        glyph.bits.resize(static_cast<std::size_t>(glyph.width) * font.height);
        for (std::size_t x = 0; x < glyph.width; ++x)
            for (std::size_t y = 0; y < font.height; ++y) {
                const auto byte = u8(f, offset + (x / 8) * font.height + y);
                glyph.bits[y * glyph.width + x] = (byte >> (7 - x % 8)) & 1;
            }
        font.glyphs.push_back(std::move(glyph));
    }
    return font;
}

} // namespace

const WinFont::Glyph& WinFont::glyph(unsigned char c) const {
    if (c < first_char || c > last_char) c = static_cast<unsigned char>(first_char + default_char);
    if (c < first_char || c > last_char) c = first_char;
    return glyphs.at(static_cast<std::size_t>(c - first_char));
}

int WinFont::text_width(const std::string& text) const {
    int width = 0;
    for (const char c : text) width += glyph(static_cast<unsigned char>(c)).width;
    return width;
}

int WinFont::average_width() const {
    int total = 0;
    for (char c = 'a'; c <= 'z'; ++c) total += glyph(static_cast<unsigned char>(c)).width;
    for (char c = 'A'; c <= 'Z'; ++c) total += glyph(static_cast<unsigned char>(c)).width;
    return (total + 26) / 52;
}

std::vector<WinFont> parse_fon(std::span<const std::uint8_t> bytes) {
    if (u16(bytes, 0) != 0x5a4d) throw std::runtime_error("not an MZ file");
    const auto ne = u32(bytes, 0x3c);
    if (u16(bytes, ne) != 0x454e) throw std::runtime_error("not an NE font file");
    auto at = ne + u16(bytes, ne + 0x24); // The resource table.
    const auto shift = u16(bytes, at);
    // The alignment shift scales 16-bit offsets; a larger one than 15 is undefined to shift by
    // on some widths and describes no real font.
    if (shift > 15) throw std::runtime_error("FON alignment shift too large");
    at += 2;
    std::vector<WinFont> fonts;
    for (;;) {
        const auto type = u16(bytes, at), count = u16(bytes, at + 2);
        at += 8;
        if (type == 0) break;
        for (std::size_t i = 0; i < count; ++i, at += 12) {
            if (type != 0x8008) continue; // RT_FONT
            const std::size_t offset = static_cast<std::size_t>(u16(bytes, at)) << shift;
            const std::size_t length = static_cast<std::size_t>(u16(bytes, at + 2)) << shift;
            if (offset > bytes.size() || length > bytes.size() - offset) throw std::runtime_error("FON resource past the end");
            fonts.push_back(parse_fnt(bytes.subspan(offset, length)));
        }
    }
    return fonts;
}

std::optional<WinFont> find_ms_sans_serif(const std::filesystem::path& game_directory, int points) {
    std::vector<std::filesystem::path> folders;
    if (const char* dir = std::getenv("MECH2_FONT_DIR")) folders.emplace_back(dir);
    folders.push_back(game_directory);
    if (const auto data = user_data_directory(); !data.empty()) folders.push_back(data); // launcher.hpp
    if (const char* windows = std::getenv("WINDIR")) folders.push_back(std::filesystem::path(windows) / "Fonts");
    for (const char* dir : {"C:/Windows/Fonts", "/usr/share/wine/fonts", "/usr/local/share/wine/fonts",
             "/opt/wine-stable/share/wine/fonts", "/opt/wine-staging/share/wine/fonts", "/usr/lib/wine/fonts"})
        folders.emplace_back(dir);
    // GDI's height for `points` at 96 dpi; the face's character height is pixel height
    // minus internal leading.
    const int wanted = (points * 96 + 36) / 72;
    for (const auto& folder : folders)
        for (const char* name : {"sserife.fon", "SSERIFE.FON"}) {
            std::error_code error;
            if (!std::filesystem::is_regular_file(folder / name, error)) continue;
            std::ifstream in(folder / name, std::ios::binary);
            const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), {});
            try {
                std::optional<WinFont> best;
                for (auto& font : parse_fon(bytes)) {
                    if (font.face != "MS Sans Serif") continue;
                    const auto distance = [&](const WinFont& f) { return std::abs(f.height - f.internal_leading - wanted); };
                    if (!best || distance(font) < distance(*best)) best = std::move(font);
                }
                if (best) return best;
            } catch (const std::exception&) {
                continue; // Not a usable font file; keep looking.
            }
        }
    return std::nullopt;
}

} // namespace mech2
