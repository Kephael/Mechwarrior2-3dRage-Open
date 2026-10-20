#include "mech2/shell_ui.hpp"

#include <stdexcept>

namespace mech2 {

std::vector<std::uint8_t> ShellCanvas::rgb() const {
    std::vector<std::uint8_t> out;
    out.reserve(pixels.size() * 3);
    for (const auto p : pixels) {
        const auto c = palette.colors[p];
        out.push_back(c.r);
        out.push_back(c.g);
        out.push_back(c.b);
    }
    return out;
}

int shell_text_width(const VfxFont& font, const std::string& text) {
    int width = 0;
    for (const char c : text) {
        // FUN_1001753e passes the signed char; the port measures 0..char_count only.
        const auto index = static_cast<unsigned char>(c);
        if (index < font.glyphs.size()) width += static_cast<int>(font.glyphs[index].width);
    }
    return width;
}

void draw_shell_text(ShellCanvas& canvas, const VfxFont& font, int x, int y, const std::string& text,
    const std::array<std::uint8_t, 256>& remap) {
    std::string body = text;
    if (!body.empty() && body.front() == '~') {
        body.erase(body.begin());
        x -= shell_text_width(font, body) / 2;
    }
    for (const char c : body) {
        const auto index = static_cast<unsigned char>(c);
        if (index >= font.glyphs.size()) continue;
        const auto& glyph = font.glyphs[index];
        for (std::uint32_t gy = 0; gy < glyph.height; ++gy)
            for (std::uint32_t gx = 0; gx < glyph.width; ++gx) {
                const auto value = remap[glyph.pixels[gy * glyph.width + gx]];
                const int px = x + static_cast<int>(gx), py = y + static_cast<int>(gy);
                if (value == 255 || px < 0 || py < 0 || px >= ShellCanvas::kWidth || py >= ShellCanvas::kHeight) continue;
                canvas.pixels[static_cast<std::size_t>(py * ShellCanvas::kWidth + px)] = value;
            }
        x += static_cast<int>(glyph.width);
    }
}

std::array<std::uint8_t, 256> shell_hotspot_remap() noexcept {
    std::array<std::uint8_t, 256> remap{};
    for (std::size_t i = 0; i < remap.size(); ++i) remap[i] = static_cast<std::uint8_t>(i);
    remap[0] = 0xff;
    remap[1] = 6;
    return remap;
}

int shell_hotspot_at(const std::vector<ShellHotspot>& hotspots, int x, int y) noexcept {
    int found = -1;
    for (std::size_t i = 0; i < hotspots.size(); ++i) {
        const auto& h = hotspots[i];
        if (x >= h.x1 && x <= h.x2 && y >= h.y1 && y <= h.y2) found = static_cast<int>(i);
    }
    return found;
}

ShellMainMenu::ShellMainMenu(const MPackDatabase& database)
    : background_(decode_pcx(database.unpack(1))), font_(parse_vfx_font(database.raw(0x1c))) {
    if (background_.width != ShellCanvas::kWidth || background_.height != ShellCanvas::kHeight)
        throw std::runtime_error("main menu picture is not 640x480");
    // 0x10077eb8; FUN_10005190 passes a count of 3, so the EXIT record is never built.
    hotspots_ = {
        {219, 294, 426, 419, 320, 395, "~TRIALS OF GRIEVANCE"},
        {427, 245, 634, 373, 525, 374, "~WOLF CLAN HALL"},
        {10, 197, 200, 370, 124, 374, "~JADE FALCON CLAN HALL"},
    };
}

ShellCanvas ShellMainMenu::render(int mouse_x, int mouse_y) const {
    ShellCanvas canvas;
    canvas.pixels = background_.pixels;
    canvas.palette = background_.palette;
    const auto remap = shell_hotspot_remap();
    for (const auto& h : hotspots_)
        if (!h.label.empty() && h.label.front() == '<')
            draw_shell_text(canvas, font_, h.label_x, h.label_y, h.label.substr(1), remap);
    const auto hovered = shell_hotspot_at(hotspots_, mouse_x, mouse_y);
    if (hovered >= 0) {
        const auto& h = hotspots_[static_cast<std::size_t>(hovered)];
        if (h.label.empty() || h.label.front() != '<') draw_shell_text(canvas, font_, h.label_x, h.label_y, h.label, remap);
    }
    return canvas;
}

std::optional<ShellAction> ShellMainMenu::click(int mouse_x, int mouse_y) const {
    switch (shell_hotspot_at(hotspots_, mouse_x, mouse_y)) {
    case 0: return ShellAction{0x40d, 2};
    case 1: return ShellAction{0x415, 0};
    case 2: return ShellAction{0x415, 1};
    default: return std::nullopt;
    }
}

} // namespace mech2
