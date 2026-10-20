#include "mech2/shell_ui.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <iterator>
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

namespace {

std::vector<std::uint8_t> read_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + path.string());
    return {std::istreambuf_iterator<char>(in), {}};
}

// The game directory's SMK\ file for `name`, matched without regard to case.
std::filesystem::path movie_path(const std::filesystem::path& directory, const std::string& name) {
    std::string wanted = name + ".smk";
    for (auto& c : wanted) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    std::error_code error;
    for (const auto& folder : std::filesystem::directory_iterator(directory, error)) {
        std::string folder_name = folder.path().filename().string();
        for (auto& c : folder_name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (folder_name != "smk" || !folder.is_directory()) continue;
        for (const auto& file : std::filesystem::directory_iterator(folder.path(), error)) {
            std::string file_name = file.path().filename().string();
            for (auto& c : file_name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (file_name == wanted) return file.path();
        }
    }
    return {};
}

std::string hex(std::uint32_t value) {
    char buffer[16];
    std::snprintf(buffer, sizeof buffer, "0x%x", value);
    return buffer;
}

} // namespace

ShellMovie::ShellMovie(const std::filesystem::path& file, std::uint32_t next, std::uint32_t wparam)
    : video_(read_file(file)), next_(next), wparam_(wparam) {
    SmackerFrame frame;
    if (video_.next(frame)) {
        show(frame);
        shown_ = 1;
    } else {
        ended_ = true;
    }
}

void ShellMovie::show(const SmackerFrame& frame) {
    canvas_.palette = frame.palette;
    const auto w = static_cast<int>(video_.width()), h = static_cast<int>(video_.height());
    const int scale = (w <= ShellCanvas::kWidth / 2 && h <= ShellCanvas::kHeight / 2) ? 2 : 1;
    const int x0 = (ShellCanvas::kWidth - w * scale) / 2, y0 = (ShellCanvas::kHeight - h * scale) / 2;
    std::fill(canvas_.pixels.begin(), canvas_.pixels.end(), std::uint8_t{0});
    for (int y = 0; y < h * scale; ++y) {
        const int py = y0 + y;
        if (py < 0 || py >= ShellCanvas::kHeight) continue;
        for (int x = 0; x < w * scale; ++x) {
            const int px = x0 + x;
            if (px < 0 || px >= ShellCanvas::kWidth) continue;
            canvas_.pixels[static_cast<std::size_t>(py * ShellCanvas::kWidth + px)] =
                frame.pixels[static_cast<std::size_t>((y / scale) * w + x / scale)];
        }
    }
    audio_.insert(audio_.end(), frame.audio[0].begin(), frame.audio[0].end());
}

bool ShellMovie::advance(double ms) {
    if (ended_) return true;
    clock_ += ms;
    SmackerFrame frame;
    while (clock_ >= shown_ * video_.frame_ms()) {
        if (!video_.next(frame)) {
            ended_ = true;
            break;
        }
        show(frame);
        ++shown_;
    }
    return ended_;
}

std::vector<std::uint8_t> ShellMovie::take_audio() {
    std::vector<std::uint8_t> out;
    out.swap(audio_);
    return out;
}

ShellRunner::ShellRunner(std::filesystem::path game_directory)
    : directory_(std::move(game_directory)), database_(read_file(directory_ / "DATABASE.MW2")), menu_(database_) {}

void ShellRunner::post(std::uint32_t message, std::uint32_t wparam) { queue_.emplace_back(message, wparam); }

void ShellRunner::play(const std::vector<std::string>& names, std::uint32_t next, std::uint32_t wparam) {
    // FUN_10007d35: the second name is tried when the first cannot open.
    for (const auto& name : names) {
        const auto path = movie_path(directory_, name);
        if (path.empty()) continue;
        movie_ = std::make_unique<ShellMovie>(path, next, wparam);
        log_.push_back("movie " + name + " -> " + hex(next));
        return;
    }
    log_.push_back("no movie; " + hex(next));
    post(next, wparam);
}

void ShellRunner::dispatch(std::uint32_t message, std::uint32_t wparam) {
    movie_.reset();
    screen_ = message;
    stopped_ = false;
    log_.push_back("message " + hex(message) + " (" + hex(wparam) + ")");
    switch (message) {
    case 0x40e: // FUN_10005190
        break;
    case 0x415: // Landing: mwoland for Wolf (0), mjfland for Jade Falcon (1).
        play(mode_ == 1 ? std::vector<std::string>{"mjfland", "mwoland"} : std::vector<std::string>{"mwoland", "mjfland"},
             0x407, 0x415);
        break;
    case 0x416: // Endings.
        play(mode_ == 1 ? std::vector<std::string>{"mend2", "mend"} : std::vector<std::string>{"mend", "mend2"}, 0x407, 0x416);
        break;
    case 0x407:
        if (flag_ == 0) { // The clan's registration video, then 0x412.
            play({mode_ == 1 ? "ajfrgstr" : "aworgstr"}, 0x412, 0x407);
            break;
        }
        [[fallthrough]];
    default:
        stopped_ = true;
        log_.push_back("screen " + hex(message) + " is not ported yet");
        break;
    }
}

void ShellRunner::step(double ms, int mouse_x, int mouse_y, bool click, bool key) {
    if (movie_ && (click || key)) {
        log_.push_back("movie skipped");
        post(movie_->next(), movie_->wparam());
        movie_.reset();
    } else if (click && screen_ == 0x40e && !movie_) {
        if (const auto action = menu_.click(mouse_x, mouse_y)) {
            mode_ = action->mode; // *param_2 in FUN_100052a5
            post(action->message, 0x40e);
        }
    }
    if (movie_ && movie_->advance(ms)) post(movie_->next(), movie_->wparam());
    while (!queue_.empty()) {
        const auto [message, wparam] = queue_.front();
        queue_.pop_front();
        dispatch(message, wparam);
    }
}

ShellCanvas ShellRunner::frame(int mouse_x, int mouse_y) const {
    if (movie_) return movie_->canvas();
    if (screen_ == 0x40e) return menu_.render(mouse_x, mouse_y);
    return {};
}

std::vector<std::string> ShellRunner::take_log() {
    std::vector<std::string> out;
    out.swap(log_);
    return out;
}

} // namespace mech2
