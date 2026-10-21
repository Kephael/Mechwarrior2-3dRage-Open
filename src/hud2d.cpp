#include "mech2/hud2d.hpp"
#include <fstream>
#include <cctype>
#include "mech2/native_damage.hpp"

#include <algorithm>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <stdexcept>

namespace mech2 {
namespace {

using Bytes = std::span<const std::uint8_t>;

Bytes as_u8(std::span<const std::byte> data) noexcept {
    return {reinterpret_cast<const std::uint8_t*>(data.data()), data.size()};
}

[[noreturn]] void invalid(const char* reason) {
    throw std::runtime_error(reason);
}

Bytes slice(Bytes b, std::size_t offset, std::size_t size) {
    if (offset > b.size() || size > b.size() - offset) {
        invalid("hud2d range outside input buffer");
    }
    return b.subspan(offset, size);
}

std::uint16_t u16(Bytes b, std::size_t o) {
    const auto s = slice(b, o, 2);
    return static_cast<std::uint16_t>(
        static_cast<std::uint16_t>(s[0]) |
        (static_cast<std::uint16_t>(s[1]) << 8));
}

std::uint32_t u32(Bytes b, std::size_t o) {
    const auto s = slice(b, o, 4);
    return static_cast<std::uint32_t>(s[0]) |
           (static_cast<std::uint32_t>(s[1]) << 8) |
           (static_cast<std::uint32_t>(s[2]) << 16) |
           (static_cast<std::uint32_t>(s[3]) << 24);
}

std::int16_t s16(Bytes b, std::size_t o) {
    return std::bit_cast<std::int16_t>(u16(b, o));
}

std::int32_t s32(Bytes b, std::size_t o) {
    return std::bit_cast<std::int32_t>(u32(b, o));
}

std::string cstr_slice(Bytes b, std::size_t offset, std::size_t max_len) {
    const auto s = slice(b, offset, max_len);
    std::string out;
    out.reserve(max_len);
    for (const auto ch : s) {
        if (ch == 0) {
            break;
        }
        out.push_back(static_cast<char>(ch));
    }
    while (!out.empty() && out.back() == ' ') {
        out.pop_back();
    }
    return out;
}

bool iequals(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

void put_pixel(std::vector<std::uint8_t>& rgb, int fb_w, int fb_h, int x, int y, RgbColor c) noexcept {
    if (x < 0 || y < 0 || x >= fb_w || y >= fb_h) {
        return;
    }
    const std::size_t idx = (static_cast<std::size_t>(y) * static_cast<std::size_t>(fb_w) +
                             static_cast<std::size_t>(x)) * 3u;
    if (idx + 2 < rgb.size()) {
        rgb[idx + 0] = c.r;
        rgb[idx + 1] = c.g;
        rgb[idx + 2] = c.b;
    }
}

void draw_hline(std::vector<std::uint8_t>& rgb, int fb_w, int fb_h, int x0, int x1, int y, RgbColor c) noexcept {
    if (x0 > x1) {
        std::swap(x0, x1);
    }
    for (int x = x0; x <= x1; ++x) {
        put_pixel(rgb, fb_w, fb_h, x, y, c);
    }
}

void draw_vline(std::vector<std::uint8_t>& rgb, int fb_w, int fb_h, int x, int y0, int y1, RgbColor c) noexcept {
    if (y0 > y1) {
        std::swap(y0, y1);
    }
    for (int y = y0; y <= y1; ++y) {
        put_pixel(rgb, fb_w, fb_h, x, y, c);
    }
}

void draw_rect_outline(std::vector<std::uint8_t>& rgb, int fb_w, int fb_h, int x, int y, int w, int h, RgbColor c) noexcept {
    if (w <= 0 || h <= 0) {
        return;
    }
    draw_hline(rgb, fb_w, fb_h, x, x + w - 1, y, c);
    draw_hline(rgb, fb_w, fb_h, x, x + w - 1, y + h - 1, c);
    draw_vline(rgb, fb_w, fb_h, x, y, y + h - 1, c);
    draw_vline(rgb, fb_w, fb_h, x + w - 1, y, y + h - 1, c);
}

void fill_rect(std::vector<std::uint8_t>& rgb, int fb_w, int fb_h, int x, int y, int w, int h, RgbColor c) noexcept {
    if (w <= 0 || h <= 0) {
        return;
    }
    for (int py = y; py < y + h; ++py) {
        for (int px = x; px < x + w; ++px) {
            put_pixel(rgb, fb_w, fb_h, px, py, c);
        }
    }
}

// Built-in 5x7 fallback ASCII bitmap font when no VfxFont is attached
const std::uint8_t* fallback_glyph_5x7(char ch) noexcept {
    static constexpr std::uint8_t kSpace[7] = {0, 0, 0, 0, 0, 0, 0};
    static constexpr std::uint8_t kColon[7] = {0x00, 0x04, 0x04, 0x00, 0x04, 0x04, 0x00};
    static constexpr std::uint8_t kDash[7]  = {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00};
    static constexpr std::uint8_t kSlash[7] = {0x01, 0x02, 0x04, 0x04, 0x08, 0x10, 0x00};
    static constexpr std::uint8_t kPct[7]   = {0x19, 0x1A, 0x02, 0x04, 0x08, 0x0B, 0x13};
    static constexpr std::uint8_t kDot[7]   = {0x00, 0x00, 0x00, 0x00, 0x00, 0x06, 0x06};
    static constexpr std::uint8_t kDigits[10][7] = {
        {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E}, // 0
        {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E}, // 1
        {0x0E, 0x11, 0x01, 0x06, 0x08, 0x10, 0x1F}, // 2
        {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E}, // 3
        {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}, // 4
        {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E}, // 5
        {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E}, // 6
        {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08}, // 7
        {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}, // 8
        {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C}, // 9
    };
    static constexpr std::uint8_t kLetters[26][7] = {
        {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}, // A
        {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E}, // B
        {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E}, // C
        {0x1C, 0x12, 0x11, 0x11, 0x11, 0x12, 0x1C}, // D
        {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F}, // E
        {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10}, // F
        {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F}, // G
        {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}, // H
        {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E}, // I
        {0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C}, // J
        {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11}, // K
        {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F}, // L
        {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11}, // M
        {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11}, // N
        {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}, // O
        {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10}, // P
        {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D}, // Q
        {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11}, // R
        {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E}, // S
        {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04}, // T
        {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}, // U
        {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04}, // V
        {0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0A}, // W
        {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11}, // X
        {0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04}, // Y
        {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F}, // Z
    };

    const unsigned char u = static_cast<unsigned char>(std::toupper(static_cast<unsigned char>(ch)));
    if (u >= '0' && u <= '9') {
        return kDigits[u - '0'];
    }
    if (u >= 'A' && u <= 'Z') {
        return kLetters[u - 'A'];
    }
    switch (ch) {
        case ':': return kColon;
        case '-': return kDash;
        case '/': return kSlash;
        case '%': return kPct;
        case '.': return kDot;
        default:  return kSpace;
    }
}

void draw_hud_text(
    std::vector<std::uint8_t>& rgb,
    int fb_w,
    int fb_h,
    const VfxFont* font,
    int x,
    int y,
    std::string_view text,
    RgbColor fg) noexcept {
    if (font != nullptr && !font->glyphs.empty()) {
        blit_vfx_text(rgb, fb_w, fb_h, *font, x, y, text, fg, 1);
        return;
    }
    int cx = x;
    for (const char ch : text) {
        const auto* rows = fallback_glyph_5x7(ch);
        for (int ry = 0; ry < 7; ++ry) {
            const std::uint8_t bits = rows[ry];
            for (int rx = 0; rx < 5; ++rx) {
                if ((bits & (1u << (4 - rx))) != 0) {
                    put_pixel(rgb, fb_w, fb_h, cx + rx, y + ry, fg);
                }
            }
        }
        cx += 6;
    }
}

RgbColor health_to_color(float health_ratio) noexcept {
    // Legacy inspection overlay presentation. These RGB thresholds are a
    // modern fallback; native damage selection uses native_paperdoll_palette.
    const float h = std::clamp(health_ratio, 0.0f, 1.0f);
    if (h <= 0.001f) {
        return {55, 55, 60}; // Destroyed: dark gray
    }
    if (h > 0.66f) {
        return {0, 230, 64}; // Healthy: green
    }
    if (h > 0.33f) {
        return {240, 200, 20}; // Damaged: yellow
    }
    return {235, 35, 35}; // Critical: red
}

} // namespace

std::uint8_t native_paperdoll_palette(const NativeDamageZone& zone, float armor_scale) {
    if (!(armor_scale > 0.0f) || !std::isfinite(armor_scale) ||
        !std::isfinite(zone.front_armor) || !std::isfinite(zone.rear_armor) ||
        !std::isfinite(zone.internal_structure)) {
        throw std::invalid_argument("invalid native paperdoll armor state");
    }
    if ((zone.flags & 0x2000u) != 0) return 0;
    const auto level = [&](float armor, unsigned capacity) {
        if (capacity == 0) return 0;
        // Assembly 0x1001ba6b..0x1001bac1 and 0x1001badf..0x1001bb35:
        // 15 - trunc(3 * (armor / DAT_10180344 + structure) / max_nibble).
        // Clamp before conversion to keep malformed/extreme caller input safe.
        const double remaining = 3.0 * (static_cast<double>(armor) / armor_scale +
            zone.internal_structure) / capacity;
        if (remaining <= 0.0) return 15;
        if (remaining >= 15.0) return 0;
        return 15 - static_cast<int>(remaining);
    };
    const int damage = std::max(level(zone.front_armor, zone.flags & 0x0fu),
        level(zone.rear_armor, (zone.flags >> 4) & 0x0fu));
    return damage >= 12 ? 11 : damage > 0 ? 3 : 6;
}

// ============================================================================
// 1. VFX "1.10" Shape Tables (SHP)
// ============================================================================

void apply_vfx_shape_colors(Palette& palette, const VfxShape& shape) noexcept {
    for (const auto& c : shape.colors)
        palette.colors[c.index] = {static_cast<std::uint8_t>((c.r & 0x3f) << 2),
            static_cast<std::uint8_t>((c.g & 0x3f) << 2), static_cast<std::uint8_t>((c.b & 0x3f) << 2)};
}

VfxShapeTable parse_vfx_shape_table(std::span<const std::byte> data, std::string name) {
    return parse_vfx_shape_table(as_u8(data), std::move(name));
}

VfxShapeTable parse_vfx_shape_table(std::span<const std::uint8_t> data, std::string name) {
    if (data.size() < 8) {
        invalid("VFX shape table smaller than 8-byte header");
    }
    const std::string ver(reinterpret_cast<const char*>(data.data()), 4);
    if (ver != "1.10") {
        invalid("VFX shape table unexpected version signature (expected '1.10')");
    }

    const std::uint32_t count = u32(data, 4);
    if (count > (data.size() - 8u) / 8u) {
        invalid("VFX shape table offset table exceeds buffer bounds");
    }

    VfxShapeTable table;
    table.name = std::move(name);
    table.version = ver;
    table.shape_count = count;
    table.shapes.reserve(count);

    for (std::uint32_t i = 0; i < count; ++i) {
        const std::size_t dir_off = 8u + static_cast<std::size_t>(i) * 8u;
        const std::uint32_t shape_off = u32(data, dir_off);
        const std::uint32_t colors_off = u32(data, dir_off + 4u);

        if (shape_off > data.size() || data.size() - shape_off < 24u) {
            invalid("VFX shape header offset outside shape table buffer");
        }

        VfxShape shape;
        shape.shape_offset = shape_off;
        shape.colors_offset = colors_off;
        shape.bounds = u32(data, shape_off + 0x00);
        shape.origin = u32(data, shape_off + 0x04);
        shape.origin_x = static_cast<std::int16_t>(shape.origin >> 16);
        shape.origin_y = static_cast<std::int16_t>(shape.origin & 0xFFFFu);
        shape.xmin = s32(data, shape_off + 0x08);
        shape.ymin = s32(data, shape_off + 0x0C);
        shape.xmax = s32(data, shape_off + 0x10);
        shape.ymax = s32(data, shape_off + 0x14);
        if (colors_off != 0) {
            if (colors_off > data.size() || data.size() - colors_off < 4u) invalid("VFX shape colors outside the table");
            const std::uint32_t entries = u32(data, colors_off);
            if (entries > (data.size() - colors_off - 4u) / 4u) invalid("VFX shape colors exceed the table");
            for (std::uint32_t c = 0; c < entries; ++c) {
                const std::size_t at = colors_off + 4u + c * 4u;
                shape.colors.push_back({data[at], data[at + 1], data[at + 2], data[at + 3]});
            }
        }

        if (shape.xmax < shape.xmin || shape.ymax < shape.ymin) {
            shape.width = 0;
            shape.height = 0;
            table.shapes.push_back(std::move(shape));
            continue;
        }

        const std::int64_t w64 = static_cast<std::int64_t>(shape.xmax) - static_cast<std::int64_t>(shape.xmin) + 1;
        const std::int64_t h64 = static_cast<std::int64_t>(shape.ymax) - static_cast<std::int64_t>(shape.ymin) + 1;
        if (w64 <= 0 || h64 <= 0 || w64 > 4096 || h64 > 4096) {
            invalid("VFX shape dimensions outside valid bounds");
        }

        shape.width = static_cast<std::int32_t>(w64);
        shape.height = static_cast<std::int32_t>(h64);
        const std::size_t total_px = static_cast<std::size_t>(shape.width) * static_cast<std::size_t>(shape.height);
        shape.pixels.assign(total_px, 0u);
        shape.opaque_mask.assign(total_px, 0u);

        // Decode scanline RLE stream starting at shape_off + 0x18 (FUN_1005f8f1)
        std::size_t ptr = static_cast<std::size_t>(shape_off) + 24u;
        std::int32_t y = 0;
        std::int32_t x = 0;

        while (y < shape.height) {
            if (ptr >= data.size()) {
                invalid("VFX shape RLE stream truncated before completing all scanlines");
            }
            const std::uint8_t token = data[ptr++];
            if (token == 0u) {
                ++y;
                x = 0;
            } else if (token == 1u) {
                if (ptr >= data.size()) {
                    invalid("VFX shape RLE skip packet truncated");
                }
                const std::uint8_t skip = data[ptr++];
                x += static_cast<std::int32_t>(skip);
            } else if ((token & 1u) == 0u) {
                // Run packet: fill (token >> 1) pixels with next byte
                const std::int32_t run = static_cast<std::int32_t>(token >> 1);
                if (ptr >= data.size()) {
                    invalid("VFX shape RLE run packet truncated");
                }
                const std::uint8_t color = data[ptr++];
                const std::size_t row_base = static_cast<std::size_t>(y) * static_cast<std::size_t>(shape.width);
                for (std::int32_t k = 0; k < run; ++k) {
                    const std::int32_t px = x + k;
                    if (px >= 0 && px < shape.width) {
                        const std::size_t idx = row_base + static_cast<std::size_t>(px);
                        shape.pixels[idx] = color;
                        shape.opaque_mask[idx] = 1u;
                    }
                }
                x += run;
            } else {
                // String/literal packet: copy (token >> 1) literal bytes
                const std::int32_t run = static_cast<std::int32_t>(token >> 1);
                if (static_cast<std::size_t>(run) > data.size() - ptr) {
                    invalid("VFX shape RLE literal packet truncated");
                }
                const std::size_t row_base = static_cast<std::size_t>(y) * static_cast<std::size_t>(shape.width);
                for (std::int32_t k = 0; k < run; ++k) {
                    const std::uint8_t color = data[ptr++];
                    const std::int32_t px = x + k;
                    if (px >= 0 && px < shape.width) {
                        const std::size_t idx = row_base + static_cast<std::size_t>(px);
                        shape.pixels[idx] = color;
                        shape.opaque_mask[idx] = 1u;
                    }
                }
                x += run;
            }
        }

        table.shapes.push_back(std::move(shape));
    }

    return table;
}

void blit_vfx_shape(
    std::vector<std::uint8_t>& rgb,
    int fb_w,
    int fb_h,
    const VfxShape& shape,
    int dst_x,
    int dst_y,
    const Palette* palette,
    bool use_origin) {
    if (fb_w <= 0 || fb_h <= 0 || shape.width <= 0 || shape.height <= 0) {
        return;
    }
    const int base_x = use_origin ? (dst_x + shape.xmin - shape.origin_x) : dst_x;
    const int base_y = use_origin ? (dst_y + shape.ymin - shape.origin_y) : dst_y;

    for (std::int32_t sy = 0; sy < shape.height; ++sy) {
        const int py = base_y + sy;
        if (py < 0 || py >= fb_h) {
            continue;
        }
        const std::size_t row_off = static_cast<std::size_t>(sy) * static_cast<std::size_t>(shape.width);
        for (std::int32_t sx = 0; sx < shape.width; ++sx) {
            const std::size_t idx = row_off + static_cast<std::size_t>(sx);
            if (idx >= shape.pixels.size()) {
                continue;
            }
            const bool opaque = !shape.opaque_mask.empty()
                                    ? (shape.opaque_mask[idx] != 0u)
                                    : (shape.pixels[idx] != 0u);
            if (!opaque) {
                continue;
            }
            const std::uint8_t pal_idx = shape.pixels[idx];
            const RgbColor color = (palette != nullptr)
                                       ? palette->colors[pal_idx]
                                       : RgbColor{pal_idx, pal_idx, pal_idx};
            put_pixel(rgb, fb_w, fb_h, base_x + sx, py, color);
        }
    }
}

// ============================================================================
// 2. VFX "1.\0\0" Bitmap Fonts (FONT)
// ============================================================================

VfxFont parse_vfx_font(std::span<const std::byte> data, std::string name) {
    return parse_vfx_font(as_u8(data), std::move(name));
}

VfxFont parse_vfx_font(std::span<const std::uint8_t> data, std::string name) {
    if (data.size() < 16u) {
        invalid("VFX font smaller than 16-byte header");
    }
    if (data[0] != 0x31u || data[1] != 0x2Eu || data[2] != 0x00u || data[3] != 0x00u) {
        invalid("VFX font unexpected magic signature (expected '1.\\0\\0')");
    }

    const std::uint32_t char_count = u32(data, 4);
    const std::uint32_t point_height = u32(data, 8);
    const std::uint32_t font_bg = u32(data, 12);

    if (char_count == 0 || char_count > 4096 || point_height == 0 || point_height > 256) {
        invalid("VFX font dimensions outside valid bounds");
    }
    if (char_count > (data.size() - 16u) / 4u) {
        invalid("VFX font glyph offset table exceeds buffer bounds");
    }

    VfxFont font;
    font.name = std::move(name);
    font.version = "1.0";
    font.char_count = char_count;
    font.point_height = point_height;
    font.font_background = font_bg;
    font.glyphs.reserve(char_count);

    for (std::uint32_t ch = 0; ch < char_count; ++ch) {
        const std::uint32_t goff = u32(data, 16u + static_cast<std::size_t>(ch) * 4u);
        if (goff > data.size() || data.size() - goff < 4u) {
            invalid("VFX font glyph offset outside buffer bounds");
        }
        const std::uint32_t gw = u32(data, goff);
        if (gw > 256u) {
            invalid("VFX font glyph width outside valid bounds");
        }
        const std::size_t px_bytes = static_cast<std::size_t>(gw) * static_cast<std::size_t>(point_height);
        if (px_bytes > data.size() - static_cast<std::size_t>(goff) - 4u) {
            invalid("VFX font glyph bitmap exceeds buffer bounds");
        }

        VfxGlyph glyph;
        glyph.width = gw;
        glyph.height = point_height;
        glyph.offset = goff;
        glyph.pixels.assign(
            data.begin() + static_cast<std::ptrdiff_t>(goff + 4u),
            data.begin() + static_cast<std::ptrdiff_t>(goff + 4u + px_bytes));
        font.glyphs.push_back(std::move(glyph));
    }

    return font;
}

int measure_vfx_text_width(const VfxFont& font, std::string_view text, int char_spacing) {
    if (text.empty() || font.glyphs.empty()) {
        return 0;
    }
    int total = 0;
    bool first = true;
    for (const char raw_ch : text) {
        const auto idx = static_cast<unsigned char>(raw_ch);
        if (idx >= font.glyphs.size()) {
            continue;
        }
        if (!first) {
            total += char_spacing;
        }
        first = false;
        total += static_cast<int>(font.glyphs[idx].width);
    }
    return total;
}

void blit_vfx_text(
    std::vector<std::uint8_t>& rgb,
    int fb_w,
    int fb_h,
    const VfxFont& font,
    int x,
    int y,
    std::string_view text,
    RgbColor fg,
    int char_spacing) {
    if (fb_w <= 0 || fb_h <= 0 || font.glyphs.empty()) {
        return;
    }
    int pen_x = x;
    const std::uint8_t bg = static_cast<std::uint8_t>(font.font_background & 0xFFu);

    for (const char raw_ch : text) {
        if (raw_ch == '\n') {
            pen_x = x;
            y += static_cast<int>(font.point_height) + 2;
            continue;
        }
        const auto idx = static_cast<unsigned char>(raw_ch);
        if (idx >= font.glyphs.size()) {
            continue;
        }
        const auto& glyph = font.glyphs[idx];
        for (std::uint32_t gy = 0; gy < glyph.height; ++gy) {
            const std::size_t row_base = static_cast<std::size_t>(gy) * static_cast<std::size_t>(glyph.width);
            for (std::uint32_t gx = 0; gx < glyph.width; ++gx) {
                const std::uint8_t px = glyph.pixels[row_base + gx];
                if (px != bg) {
                    put_pixel(rgb, fb_w, fb_h, pen_x + static_cast<int>(gx), y + static_cast<int>(gy), fg);
                }
            }
        }
        pen_x += static_cast<int>(glyph.width) + char_spacing;
    }
}

// ============================================================================
// 3. Remaining 7 Archive Categories in MW2.PRJ
// ============================================================================

std::optional<std::uint16_t> TablDirectory::find(std::string_view key) const {
    for (const auto& entry : entries) {
        if (iequals(entry.name, key)) {
            return entry.resource_id;
        }
    }
    return std::nullopt;
}

TablDirectory parse_tabl_directory(std::span<const std::byte> data) {
    return parse_tabl_directory(as_u8(data));
}

TablDirectory parse_tabl_directory(std::span<const std::uint8_t> data) {
    if (data.size() < 12u) {
        invalid("TABL payload smaller than 12-byte header");
    }

    // Check for Animator Pro .PIC header template (PIC_HDR.PIC in TABL directory, 32 bytes, magic 0x9119)
    if (data.size() == 32u && u16(data, 0) == 0x9119u) {
        TablDirectory dir;
        dir.is_pic_header = true;
        dir.pic_width = u16(data, 2);
        dir.pic_height = u16(data, 4);
        dir.pic_bpp = data[10];
        return dir;
    }

    if (data[0] != 'T' || data[1] != 'A' || data[2] != 'B' || data[3] != 'L') {
        invalid("TABL directory missing 'TABL' signature");
    }

    TablDirectory dir;
    dir.reserved = u32(data, 4);
    dir.entry_count = u32(data, 8);

    if (dir.entry_count > (data.size() - 12u) / 12u) {
        invalid("TABL directory entry_count exceeds payload size");
    }

    dir.entries.reserve(dir.entry_count);
    for (std::uint32_t i = 0; i < dir.entry_count; ++i) {
        const std::size_t rec_off = 12u + static_cast<std::size_t>(i) * 12u;
        std::string decoded_name;
        decoded_name.reserve(10);
        for (std::size_t j = 0; j < 10u; ++j) {
            const std::uint8_t raw = data[rec_off + j];
            if (raw == 0u) {
                break;
            }
            const std::uint8_t dec = static_cast<std::uint8_t>((256u - raw) & 0xFFu);
            decoded_name.push_back(static_cast<char>(dec));
        }
        const std::uint16_t rid = u16(data, rec_off + 10u);
        dir.entries.push_back(TablEntry{std::move(decoded_name), rid});
    }

    return dir;
}

LumaTable parse_luma_table(std::span<const std::byte> data, std::string name) {
    return parse_luma_table(as_u8(data), std::move(name));
}

LumaTable parse_luma_table(std::span<const std::uint8_t> data, std::string name) {
    if (data.size() < 4096u) {
        invalid("LUMA table smaller than 4096 bytes (16x256)");
    }
    LumaTable table;
    table.name = std::move(name);
    for (std::size_t row = 0; row < 16u; ++row) {
        for (std::size_t col = 0; col < 256u; ++col) {
            table.shade_index[row][col] = data[row * 256u + col];
        }
    }
    return table;
}

XycTable parse_xyc_table(std::span<const std::byte> data, std::string name) {
    return parse_xyc_table(as_u8(data), std::move(name));
}

XycTable parse_xyc_table(std::span<const std::uint8_t> data, std::string name) {
    if (data.size() < 4u) {
        invalid("XYC table smaller than minimum 4 bytes");
    }

    XycTable out;
    out.name = std::move(name);

    // Populate raw 16-bit words and coordinate pairs for general inspection
    const std::size_t word_count = data.size() / 2u;
    out.words.reserve(word_count);
    for (std::size_t i = 0; i < word_count; ++i) {
        out.words.push_back(s16(data, i * 2u));
    }
    out.coords.reserve(word_count / 2u);
    for (std::size_t i = 0; i + 1 < word_count; i += 2u) {
        out.coords.push_back(XycCoord{out.words[i], out.words[i + 1]});
    }

    // Check for "RLE " compressed positioned sprite (MON_01.RLE .. MON_15.RLE)
    if (data.size() >= 12u &&
        data[0] == 'R' && data[1] == 'L' && data[2] == 'E' && data[3] == ' ') {
        out.is_rle = true;
        out.width = s16(data, 4);
        out.height = s16(data, 6);
        out.x = s16(data, 8);
        out.y = s16(data, 10);
        if (out.width <= 0 || out.height <= 0 || out.width > 4096 || out.height > 4096) {
            invalid("XYC RLE sprite dimensions outside valid range");
        }
        const std::size_t total_px = static_cast<std::size_t>(out.width) * static_cast<std::size_t>(out.height);
        out.pixels.assign(total_px, 0u);

        std::size_t ptr = 12u;
        std::size_t dst = 0u;
        while (ptr < data.size()) {
            if (data.size() - ptr < 2u) {
                invalid("XYC RLE command word truncated");
            }
            const std::uint16_t cmd = u16(data, ptr);
            ptr += 2u;
            if ((cmd & 0x8000u) != 0u) {
                const std::size_t skip = static_cast<std::size_t>(cmd & 0x7FFFu);
                if (skip > total_px - dst) {
                    invalid("XYC RLE skip count overflows image dimensions");
                }
                dst += skip;
            } else {
                const std::size_t count = static_cast<std::size_t>(cmd);
                if (count > data.size() - ptr || count > total_px - dst) {
                    invalid("XYC RLE literal packet overflows buffer or image");
                }
                for (std::size_t k = 0; k < count; ++k) {
                    out.pixels[dst++] = data[ptr++];
                }
            }
        }
        return out;
    }

    // Check for raw positioned bitmap (w, h, x, y + w*h pixels: BOTMLINE.XYC, EGO.XYC, PAUSED.XYC, etc.)
    if (data.size() >= 8u) {
        const std::int16_t w = s16(data, 0);
        const std::int16_t h = s16(data, 2);
        const std::int16_t x = s16(data, 4);
        const std::int16_t y = s16(data, 6);
        if (w > 0 && h > 0 &&
            static_cast<std::size_t>(w) * static_cast<std::size_t>(h) + 8u == data.size()) {
            out.width = w;
            out.height = h;
            out.x = x;
            out.y = y;
            out.pixels.assign(data.begin() + 8, data.end());
            return out;
        }
    }

    // Generic coordinate pair list fallback
    if (!out.coords.empty()) {
        out.x = out.coords[0].x;
        out.y = out.coords[0].y;
    }
    return out;
}

std::string decode_xxt_raw(std::span<const std::byte> data) {
    return decode_xxt_raw(as_u8(data));
}

std::string decode_xxt_raw(std::span<const std::uint8_t> data) {
    std::string out;
    out.reserve(data.size());
    for (const std::uint8_t raw : data) {
        if (raw == 0u) {
            out.push_back('\n');
        } else {
            const std::uint8_t dec = static_cast<std::uint8_t>((256u - raw) & 0xFFu);
            out.push_back(static_cast<char>(dec));
        }
    }
    return out;
}

std::vector<std::string> decode_xxt_text(std::span<const std::byte> data) {
    return decode_xxt_text(as_u8(data));
}

std::vector<std::string> decode_xxt_text(std::span<const std::uint8_t> data) {
    const std::string raw = decode_xxt_raw(data);
    std::vector<std::string> lines;
    std::string current;
    for (const char ch : raw) {
        if (ch == '\r' || ch == '\n' || ch == '\0') {
            if (!current.empty()) {
                lines.push_back(std::move(current));
                current.clear();
            }
        } else {
            current.push_back(ch);
        }
    }
    if (!current.empty()) {
        lines.push_back(std::move(current));
    }
    return lines;
}

std::vector<std::string> parse_ntxt_lines(std::span<const std::byte> data) {
    return parse_ntxt_lines(as_u8(data));
}

std::vector<std::string> parse_ntxt_lines(std::span<const std::uint8_t> data) {
    std::vector<std::string> lines;
    std::string current;
    for (const std::uint8_t b : data) {
        const char ch = static_cast<char>(b);
        if (ch == '\r' || ch == '\n' || ch == '\0') {
            if (!current.empty()) {
                lines.push_back(std::move(current));
                current.clear();
            }
        } else {
            current.push_back(ch);
        }
    }
    if (!current.empty()) {
        lines.push_back(std::move(current));
    }
    return lines;
}

const MtabRecord* MtabTable::find_by_code3(std::string_view key) const {
    for (const auto& rec : records) {
        if (iequals(rec.code3, key)) {
            return &rec;
        }
    }
    return nullptr;
}

MtabTable parse_mtab_table(std::span<const std::byte> data) {
    return parse_mtab_table(as_u8(data));
}

MtabTable parse_mtab_table(std::span<const std::uint8_t> data) {
    if (data.size() < 4u) {
        invalid("MTAB table smaller than 4-byte header");
    }
    const std::uint32_t count = u32(data, 0);
    if (count == 0 || count > 1024 || data.size() < 4u + static_cast<std::size_t>(count) * 45u) {
        invalid("MTAB table record count or buffer size mismatch");
    }

    MtabTable table;
    table.count = count;
    table.records.reserve(count);

    for (std::uint32_t i = 0; i < count; ++i) {
        const std::size_t base = 4u + static_cast<std::size_t>(i) * 45u;
        MtabRecord rec;

        // In MW2.PRJ MECH.MTB, each 45-byte record has:
        // +0..+2: code2[3], +3..+6: code3[4], +7..+15: internal_name[9],
        // +16..+40: display_name[25], +41..+44: uint32_t tonnage.
        // Also support synthetic records where uint32_t tonnage is placed at +0..+3.
        const bool tonnage_at_start = (data[base + 1] == 0u && data[base + 2] == 0u && data[base + 3] == 0u);
        if (!tonnage_at_start) {
            rec.code2 = cstr_slice(data, base + 0u, 3u);
            rec.code3 = cstr_slice(data, base + 3u, 4u);
            rec.internal_name = cstr_slice(data, base + 7u, 9u);
            rec.display_name = cstr_slice(data, base + 16u, 25u);
            rec.tonnage = u32(data, base + 41u);
        } else {
            rec.tonnage = u32(data, base + 0u);
            rec.code2 = cstr_slice(data, base + 4u, 3u);
            rec.code3 = cstr_slice(data, base + 7u, 4u);
            rec.internal_name = cstr_slice(data, base + 11u, 16u);
            rec.display_name = cstr_slice(data, base + 27u, 18u);
        }

        table.records.push_back(std::move(rec));
    }

    return table;
}

DispModuleInfo inspect_disp_module(std::span<const std::byte> data, std::string name) {
    return inspect_disp_module(as_u8(data), std::move(name));
}

DispModuleInfo inspect_disp_module(std::span<const std::uint8_t> data, std::string name) {
    if (data.size() < 64u) {
        invalid("DISP module smaller than 64-byte DOS MZ header");
    }

    DispModuleInfo info;
    info.name = std::move(name);
    info.file_size = data.size();
    info.mz_magic = u16(data, 0);
    info.is_valid_mz = (info.mz_magic == 0x5A4Du);
    if (!info.is_valid_mz) {
        invalid("DISP module missing 'MZ' (0x5A4D) executable signature");
    }

    info.e_lfanew = u32(data, 0x3Cu);
    if (info.e_lfanew > data.size() || data.size() - info.e_lfanew < 4u) {
        invalid("DISP module e_lfanew points outside module buffer");
    }

    if (data[info.e_lfanew] == 'P' && data[info.e_lfanew + 1] == 'E' &&
        data[info.e_lfanew + 2] == 0u && data[info.e_lfanew + 3] == 0u) {
        info.header_signature = "PE";
        info.is_pe = true;
        if (data.size() - info.e_lfanew >= 8u) {
            info.machine = u16(data, info.e_lfanew + 4u);
            info.section_count = u16(data, info.e_lfanew + 6u);
        }
    } else if (data[info.e_lfanew] == 'N' && data[info.e_lfanew + 1] == 'E') {
        info.header_signature = "NE";
        info.is_ne = true;
    } else {
        invalid("DISP module missing PE/NE secondary header signature");
    }

    return info;
}

// ============================================================================
// 4. 2D Cockpit & HUD Software Overlay Renderer
// ============================================================================

void render_hud_overlay(
    std::vector<std::uint8_t>& rgb,
    int width,
    int height,
    const HudOverlayState& state) {
    if (width <= 0 || height <= 0) {
        return;
    }
    const std::size_t expected_bytes = static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 3u;
    if (rgb.size() < expected_bytes) {
        rgb.resize(expected_bytes, 0u);
    }

    const RgbColor hud_green{0, 235, 64};
    const RgbColor hud_dim{0, 110, 32};
    const RgbColor hud_amber{245, 195, 25};
    const RgbColor hud_red{240, 45, 45};
    const RgbColor panel_bg{8, 18, 12};

    // 1. Central Targeting Reticle & Torso-vs-Leg Alignment Indicator
    int cx = width / 2;
    int cy = height / 2;
    if (state.cockpit != nullptr &&
        state.cockpit->crosshair_x > 0 && state.cockpit->crosshair_x < width &&
        state.cockpit->crosshair_y > 0 && state.cockpit->crosshair_y < height) {
        cx = state.cockpit->crosshair_x;
        cy = state.cockpit->crosshair_y;
    }

    // Crosshair arms with center gap
    draw_hline(rgb, width, height, cx - 18, cx - 5, cy, hud_green);
    draw_hline(rgb, width, height, cx + 5, cx + 18, cy, hud_green);
    draw_vline(rgb, width, height, cx, cy - 14, cy - 5, hud_green);
    draw_vline(rgb, width, height, cx, cy + 5, cy + 14, hud_green);
    put_pixel(rgb, width, height, cx, cy, hud_amber);

    // Compass & Torso-twist bar at top center
    const int comp_w = std::min(160, width / 2);
    const int comp_x = cx - comp_w / 2;
    const int comp_y = std::max(18, height / 18);
    draw_hline(rgb, width, height, comp_x, comp_x + comp_w, comp_y, hud_dim);
    draw_vline(rgb, width, height, cx, comp_y - 4, comp_y + 4, hud_green);
    const int twist_offset = std::clamp(
        static_cast<int>(std::lround(state.torso_twist_deg * (comp_w / 180.0f))),
        -comp_w / 2,
        comp_w / 2);
    draw_rect_outline(rgb, width, height, cx + twist_offset - 2, comp_y - 3, 5, 7, hud_amber);

    // 2. Top Mission Objective & NavPoint Banner
    if (!state.mission_status.empty()) {
        draw_hud_text(rgb, width, height, state.font, 10, 6, state.mission_status, hud_green);
    }
    char nav_buf[96];
    std::snprintf(
        nav_buf,
        sizeof(nav_buf),
        "%s  %.0fM  HDG %.0f",
        state.nav_name.empty() ? "NAV 0" : state.nav_name.c_str(),
        static_cast<double>(state.nav_distance_m),
        static_cast<double>(state.heading_deg));
    draw_hud_text(rgb, width, height, state.font, 10, comp_y + 8, nav_buf, hud_amber);

    // 3. Left Instrument Panel: Speed, Throttle Bar, Jump Jet Fuel
    const int left_x = 12;
    const int gauge_y = std::max(height - 96, height / 2);
    fill_rect(rgb, width, height, left_x - 4, gauge_y - 6, 128, 84, panel_bg);
    draw_rect_outline(rgb, width, height, left_x - 4, gauge_y - 6, 128, 84, hud_dim);

    char spd_buf[64];
    std::snprintf(spd_buf, sizeof(spd_buf), "SPD %3.0f KPH", static_cast<double>(state.speed_kph));
    draw_hud_text(rgb, width, height, state.font, left_x, gauge_y, spd_buf, hud_green);

    char thr_buf[64];
    std::snprintf(thr_buf, sizeof(thr_buf), "THR %3.0f%%", static_cast<double>(state.throttle_pct));
    draw_hud_text(rgb, width, height, state.font, left_x, gauge_y + 14, thr_buf, hud_green);
    draw_rect_outline(rgb, width, height, left_x, gauge_y + 24, 102, 8, hud_dim);
    const int thr_fill = std::clamp(static_cast<int>(std::lround(std::abs(state.throttle_pct))), 0, 100);
    fill_rect(
        rgb,
        width,
        height,
        left_x + 1,
        gauge_y + 25,
        thr_fill,
        6,
        state.throttle_pct < 0.0f ? hud_amber : hud_green);

    // Heat Bar & Numeric Readout
    const float max_h = (state.max_heat > 0.0f) ? state.max_heat : 30.0f;
    const float heat_ratio = std::clamp(state.heat / max_h, 0.0f, 1.0f);
    const RgbColor heat_col = (heat_ratio > 0.8f) ? hud_red : ((heat_ratio > 0.55f) ? hud_amber : hud_green);
    char heat_buf[64];
    std::snprintf(
        heat_buf,
        sizeof(heat_buf),
        "HEAT %2.0f/%2.0f",
        static_cast<double>(state.heat),
        static_cast<double>(max_h));
    draw_hud_text(rgb, width, height, state.font, left_x, gauge_y + 38, heat_buf, heat_col);
    draw_rect_outline(rgb, width, height, left_x, gauge_y + 48, 102, 8, hud_dim);
    fill_rect(rgb, width, height, left_x + 1, gauge_y + 49, static_cast<int>(std::lround(heat_ratio * 100.0f)), 6, heat_col);

    // Jump Jet Fuel Readout
    char jj_buf[64];
    std::snprintf(jj_buf, sizeof(jj_buf), "JJ  %3.0f%%", static_cast<double>(state.jump_jet_fuel_pct));
    draw_hud_text(rgb, width, height, state.font, left_x, gauge_y + 62, jj_buf, hud_green);

    // 4. 15-Zone BattleTech Paperdoll Damage Diagram (Bottom Center-Left)
    const int doll_w = 80;
    const int doll_h = 84;
    const int doll_x = std::clamp(cx - doll_w / 2, 0, std::max(0, width - doll_w));
    const int doll_y = std::clamp(height - doll_h - 10, 0, std::max(0, height - doll_h));
    fill_rect(rgb, width, height, doll_x - 2, doll_y - 2, doll_w + 4, doll_h + 4, panel_bg);
    draw_rect_outline(rgb, width, height, doll_x - 2, doll_y - 2, doll_w + 4, doll_h + 4, hud_dim);

    // Default 15-zone percentages (0..100) matching MW2 HUD paperdoll layout
    static constexpr std::array<CockpitRect, 15> kDefaultZones = {{
        {42, 22, 16, 22}, // 0: CT Front
        {44,  6, 12, 14}, // 1: Head
        {44, 46, 12, 10}, // 2: CT Rear
        {60, 22, 14, 20}, // 3: RT Front
        {60, 44, 12, 10}, // 4: RT Rear
        {26, 22, 14, 20}, // 5: LT Front
        {28, 44, 12, 10}, // 6: LT Rear
        {76, 20, 12, 22}, // 7: Right Arm
        {78, 44, 10, 10}, // 8: Right Arm Weapon
        {12, 20, 12, 22}, // 9: Left Arm
        {12, 44, 10, 10}, // 10: Left Arm Weapon
        {56, 58, 14, 24}, // 11: Right Leg
        {56, 84, 16, 10}, // 12: Right Foot
        {30, 58, 14, 24}, // 13: Left Leg
        {28, 84, 16, 10}, // 14: Left Foot
    }};

    const auto& zones = (state.diagram != nullptr) ? state.diagram->zones : kDefaultZones;
    for (std::size_t z = 0; z < 15u; ++z) {
        const auto& zr = zones[z];
        const int zx = doll_x + (zr.x * doll_w) / 100;
        const int zy = doll_y + (zr.y * doll_h) / 100;
        const int zw = std::max(3, (zr.width * doll_w) / 100);
        const int zh = std::max(3, (zr.height * doll_h) / 100);
        const RgbColor zcol = health_to_color(state.zone_health[z]);
        fill_rect(rgb, width, height, zx, zy, zw, zh, zcol);
        draw_rect_outline(rgb, width, height, zx, zy, zw, zh, hud_dim);
    }

    // 5. Right Panel: Active Weapon List
    const int wp_w = 148;
    const int wp_x = std::max(0, width - wp_w - 8);
    const int wp_y = gauge_y;
    const int wp_h = 84;
    fill_rect(rgb, width, height, wp_x - 4, wp_y - 6, wp_w + 4, wp_h, panel_bg);
    draw_rect_outline(rgb, width, height, wp_x - 4, wp_y - 6, wp_w + 4, wp_h, hud_dim);
    draw_hud_text(rgb, width, height, state.font, wp_x, wp_y, "WEAPONS", hud_green);

    const std::size_t max_weapons = std::min<std::size_t>(state.weapons.size(), 6u);
    for (std::size_t i = 0; i < max_weapons; ++i) {
        const auto& w = state.weapons[i];
        const RgbColor wcol = !w.ready ? hud_red : (w.selected ? hud_amber : hud_green);
        char wbuf[64];
        if (w.ammo >= 0) {
            std::snprintf(wbuf, sizeof(wbuf), "%d %s [%d]", w.group, w.name.c_str(), w.ammo);
        } else {
            std::snprintf(wbuf, sizeof(wbuf), "%d %s", w.group, w.name.c_str());
        }
        draw_hud_text(
            rgb,
            width,
            height,
            state.font,
            wp_x,
            wp_y + 12 + static_cast<int>(i) * 11,
            wbuf,
            wcol);
    }
}

std::optional<LaunchScreen> render_launch_screen(const std::filesystem::path& game_directory,
    const std::string& picture, bool networked, const std::string& animation, std::uint32_t frame) {
    // Case-insensitive lookup of LAUNCH\<name>6.SHP in the game directory.
    const auto load = [&](const std::string& name) -> std::optional<VfxShapeTable> {
        std::string wanted = name + "6.shp";
        for (auto& c : wanted) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        std::error_code error;
        for (const auto& folder : std::filesystem::directory_iterator(game_directory, error)) {
            auto folder_name = folder.path().filename().string();
            for (auto& c : folder_name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (folder_name != "launch" || !folder.is_directory()) continue;
            for (const auto& file : std::filesystem::directory_iterator(folder.path(), error)) {
                auto file_name = file.path().filename().string();
                for (auto& c : file_name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (file_name != wanted) continue;
                std::ifstream in(file.path(), std::ios::binary);
                const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), {});
                try {
                    auto table = parse_vfx_shape_table(bytes, name);
                    if (!table.shapes.empty()) return table;
                } catch (const std::exception&) {
                }
                return std::nullopt;
            }
        }
        return std::nullopt;
    };
    const auto shown = load(networked ? "netmech" : picture.empty() ? "supanm" : picture);
    if (!shown) return std::nullopt;
    LaunchScreen out;
    out.rgb.assign(static_cast<std::size_t>(LaunchScreen::kWidth * LaunchScreen::kHeight * 3), 0);
    Palette palette;
    apply_vfx_shape_colors(palette, shown->shapes.front());
    blit_vfx_shape(out.rgb, LaunchScreen::kWidth, LaunchScreen::kHeight, shown->shapes.front(), 0, 0, &palette, true);
    if (!networked) { // 0x10007fc2: the animation only in a single-player game.
        if (const auto anim = load(animation.empty() ? "launch" : animation)) {
            const auto x = static_cast<int>(static_cast<double>(LaunchScreen::kWidth - 1) * 0.55); // 0x1017b090
            blit_vfx_shape(out.rgb, LaunchScreen::kWidth, LaunchScreen::kHeight,
                anim->shapes[frame % anim->shapes.size()], x, 0, &palette, true);
        }
    }
    return out;
}

std::vector<std::uint32_t> NativeLaunchTimer::advance(double now) {
    std::vector<std::uint32_t> drawn;
    for (; now >= next; next += 0.33) drawn.push_back(frame++);
    return drawn;
}

} // namespace mech2
