#include "mech2/shell_ui.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iterator>
#include <map>
#include <stdexcept>
#include <string_view>
#include <tuple>
#include <utility>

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

// The registry hotspots (0x10076550 Wolf, 0x10077290 Jade Falcon: identical).
const std::vector<ShellHotspot>& registry_hotspots() {
    static const std::vector<ShellHotspot> hotspots = [] {
        std::vector<ShellHotspot> h{{466, 450, 619, 474, 543, 455, "<~NEW ALLEGIANCE"}};
        const std::array<std::array<int, 4>, 10> rows{{{83, 116, 91, 0}, {117, 151, 125, 0}, {152, 186, 160, 0},
            {187, 221, 195, 0}, {222, 256, 230, 0}, {257, 291, 265, 0}, {292, 326, 300, 0}, {327, 361, 335, 0},
            {362, 397, 370, 0}, {398, 432, 406, 0}}};
        for (const auto& r : rows) h.push_back({32, r[0], 297, r[1], 41, r[2], ""});
        h.push_back({294, 450, 393, 474, 344, 455, "<~ACCEPT"});
        h.push_back({20, 450, 221, 474, 121, 455, "<~DELETE MECHWARRIOR"});
        h.push_back({373, 403, 562, 427, 468, 408, "<~LAUNCH OLD MISSION"});
        h.push_back({418, 403, 517, 427, 468, 408, "<~PILOT INFO"});
        return h;
    }();
    return hotspots;
}

std::array<std::uint8_t, 256> identity_remap() noexcept {
    std::array<std::uint8_t, 256> remap{};
    for (std::size_t i = 0; i < remap.size(); ++i) remap[i] = static_cast<std::uint8_t>(i);
    return remap;
}

} // namespace

ShellRegistry::ShellRegistry(const MPackDatabase& database, std::int32_t mode, std::vector<PilotRecord>& pilots)
    : pilots_(pilots), mode_(mode), first_(mode == 1 ? 10 : 0), list_font_(parse_vfx_font(database.raw(0x1a))), background_(decode_pcx(database.unpack(mode == 1 ? 0x18 : 0x11))),
      label_font_(parse_vfx_font(database.raw(0x1c))), name_font_(parse_vfx_font(database.raw(0x1b))),
      hotspots_(registry_hotspots()) {
    if (pilots_.size() < first_ + 10) throw std::runtime_error("career has fewer than 20 pilots");
    enabled_.fill(true);
    // FUN_10017eb7: the first selected live pilot is current; other selections clear.
    for (std::size_t i = first_; i < first_ + 10; ++i) {
        auto& p = pilots_[i];
        if (current_ || p.selected == 0) { if (current_) p.selected = 0; continue; }
        if (p.exists == 1) current_ = &p;
        else p.selected = 0;
    }
    if (!current_) for (const int h : {11, 12, 13, 14}) enabled_[static_cast<std::size_t>(h)] = false;
    else {
        enabled_[14] = false;
        if (current_->mission == 0) enabled_[13] = false;
    }
}

void ShellRegistry::select(PilotRecord* pilot) {
    for (std::size_t i = first_; i < first_ + 10; ++i) pilots_[i].selected = 0;
    pilot->selected = 1;
    current_ = pilot;
}

void ShellRegistry::enable_for_current() {
    mission_list_ = false;
    enabled_[11] = enabled_[12] = true;
    enabled_[13] = current_ && current_->mission != 0;
    enabled_[14] = false;
}

std::vector<ShellRegistry::PanelItem> ShellRegistry::panel() const {
    std::vector<PanelItem> items;
    if (!current_) return items;
    const auto campaign = shell_campaign(mode_);
    const auto title = [&](std::int32_t index) -> std::string {
        return index >= 0 && static_cast<std::size_t>(index) < campaign.size() ? campaign[static_cast<std::size_t>(index)].title : "";
    };
    const std::string name(current_->name.data(), strnlen(current_->name.data(), current_->name.size()));
    // {x, y or 0x80000000 | rows << 4 | offset, font, text}: an encoded y is `rows` of the
    // previous item's height plus `offset` below the previous y; a missing sprite keeps
    // the previous height (FUN_1000fe1d).
    struct Spec { int x; std::uint32_t y; int w; const VfxFont* font; std::string text; int mission; };
    std::vector<Spec> specs;
    specs.push_back({468, 92, -1, &name_font_, "~" + name, -1});
    if (!mission_list_) {
        specs.push_back({468, 209, -1, &label_font_, "~RANK", -1});
        specs.push_back({468, 0x80000013u, -1, &name_font_, std::string("~") + shell_rank_name(current_->rank), -1});
        specs.push_back({468, 0x80000022u, -1, &label_font_, "~HONOR", -1});
        specs.push_back({468, 0x80000013u, -1, &name_font_, "~" + std::to_string(current_->honor), -1});
        specs.push_back({468, 0x80000022u, -1, &label_font_, "~MISSION", -1});
        // FUN_10017e35 reads table[+0x0c] unchecked; past the 16th entry the port shows nothing.
        specs.push_back({468, 0x80000013u, -1, &name_font_, "~" + title(current_->mission), -1});
    } else {
        specs.push_back({468, 200, -1, &label_font_, "~Select Mission", -1});
        for (int row = 0; row < 16; ++row) // FUN_10017cae: rows below the campaign position.
            specs.push_back({418, row == 0 ? 0x80000013u : 0x80000012u, 100, &list_font_,
                row < current_->mission ? "~" + title(row) : std::string(), row});
    }
    int previous_y = 0, previous_h = 0;
    for (const auto& spec : specs) {
        PanelItem item;
        item.x = spec.x;
        item.y = (spec.y & 0x80000000u) ? static_cast<int>((spec.y & 0xff0u) >> 4) * previous_h + static_cast<int>(spec.y & 0xfu) + previous_y
                                        : static_cast<int>(spec.y);
        const bool drawn = spec.text.size() > 1;
        item.w = spec.w >= 0 ? spec.w : drawn ? shell_text_width(*spec.font, spec.text.substr(1)) : 0;
        item.h = drawn ? static_cast<int>(spec.font->point_height) : previous_h;
        if (drawn) { item.text = spec.text; item.font = spec.font; }
        item.mission = spec.mission;
        previous_y = item.y;
        previous_h = item.h;
        items.push_back(std::move(item));
    }
    return items;
}

ShellCanvas ShellRegistry::render(int mouse_x, int mouse_y) const {
    ShellCanvas canvas;
    canvas.pixels = background_.pixels;
    canvas.palette = background_.palette;
    const auto remap = shell_hotspot_remap();
    for (std::size_t i = 0; i < hotspots_.size(); ++i) {
        const auto& h = hotspots_[i];
        if (enabled_[i] && !h.label.empty() && h.label.front() == '<')
            draw_shell_text(canvas, label_font_, h.label_x, h.label_y, h.label.substr(1), remap);
    }
    const auto plain = identity_remap(); // FUN_100175ce passes no remap.
    for (std::size_t row = 0; row < 10; ++row) {
        const auto& p = pilots_[first_ + row];
        const int y = 0x5c + static_cast<int>(row) * 0x23;
        if (static_cast<int>(row) == editing_) draw_shell_text(canvas, name_font_, 0x2a, y, entry_ + "_", plain);
        else if (p.exists) draw_shell_text(canvas, name_font_, 0x2a, y, std::string(p.name.data(), strnlen(p.name.data(), p.name.size())), plain);
    }
    const auto hovered = shell_hotspot_at(hotspots_, mouse_x, mouse_y);
    if (hovered >= 0 && enabled_[static_cast<std::size_t>(hovered)]) {
        const auto& h = hotspots_[static_cast<std::size_t>(hovered)];
        if (!h.label.empty() && h.label.front() != '<') draw_shell_text(canvas, label_font_, h.label_x, h.label_y, h.label, remap);
    }
    for (const auto& item : panel()) {
        if (!item.font) continue;
        // List rows (width 100) are drawn at their centre, x + w / 2 (FUN_10017cae).
        const int x = item.mission >= 0 ? item.x + item.w / 2 : item.x;
        draw_shell_text(canvas, *item.font, x, item.y, item.text, plain);
    }
    return canvas;
}

ShellRegistry::Result ShellRegistry::click(int x, int y, bool double_click) {
    if (editing() || confirming_) return {};
    if (mission_list_ && current_) // FUN_10013b5b over the list rows.
        for (const auto& item : panel())
            if (item.mission >= 0 && item.mission < current_->mission && x >= item.x && x < item.x + item.w &&
                y >= item.y && y < item.y + item.h) {
                // A guard: a mode other than 0 or 1 (from a resumed mw2prm.cfg) has no campaign.
                const auto campaign = shell_campaign(mode_);
                if (static_cast<std::size_t>(item.mission) >= campaign.size()) return {};
                chosen_ = campaign[static_cast<std::size_t>(item.mission)].world;
                return {0x410, false};
            }
    int hit = -1;
    for (std::size_t i = 0; i < hotspots_.size(); ++i) {
        const auto& h = hotspots_[i];
        if (enabled_[i] && x >= h.x1 && x <= h.x2 && y >= h.y1 && y <= h.y2) hit = static_cast<int>(i);
    }
    switch (hit) {
    case 0: // NEW ALLEGIANCE
        current_ = nullptr;
        return {0x40e, false};
    case 11: // ACCEPT
        if (current_) return {0x407, true};
        return {};
    case 12: // DELETE MECHWARRIOR
        if (current_) confirming_ = true;
        return {};
    case 13: // LAUNCH OLD MISSION: the mission list replaces the pilot panel.
        enabled_[13] = false;
        enabled_[14] = true;
        mission_list_ = true;
        return {};
    case 14: // PILOT INFO: back to the panel.
        if (current_ && current_->mission != 0) enabled_[13] = true;
        enabled_[14] = false;
        mission_list_ = false;
        return {};
    default:
        break;
    }
    if (hit >= 1 && hit <= 10) {
        auto& pilot = pilots_[first_ + static_cast<std::size_t>(hit - 1)];
        if (pilot.exists) {
            const bool again = current_ == &pilot && double_click;
            select(&pilot);
            if (again) return {0x407, true};
            enable_for_current();
            return {};
        }
        // An empty row: FUN_10016ea1's name entry.
        for (const int h : {11, 12, 13, 14}) enabled_[static_cast<std::size_t>(h)] = false;
        current_ = nullptr;
        mission_list_ = false;
        editing_ = hit - 1;
        entry_.clear();
    }
    return {};
}

void ShellRegistry::type(char c) {
    if (!editing() || entry_.size() >= 14 || static_cast<unsigned char>(c) < 0x20 || static_cast<unsigned char>(c) > 0x7e) return;
    entry_ += c;
}

void ShellRegistry::backspace() {
    if (editing() && !entry_.empty()) entry_.pop_back();
}

bool ShellRegistry::finish_entry(std::uint32_t random) {
    if (!editing()) return false;
    auto& pilot = pilots_[first_ + static_cast<std::size_t>(editing_)];
    editing_ = -1;
    if (entry_.empty()) return false;
    for (std::size_t i = first_; i < first_ + 10; ++i) pilots_[i].selected = 0;
    native_create_pilot(pilot, entry_, random);
    current_ = &pilot;
    enabled_[11] = enabled_[12] = true;
    return true;
}

void ShellRegistry::answer(bool yes) {
    if (!confirming_) return;
    confirming_ = false;
    if (!yes || !current_) return;
    native_delete_pilot(*current_);
    current_ = nullptr;
    mission_list_ = false;
    for (const int h : {11, 12, 13, 14}) enabled_[static_cast<std::size_t>(h)] = false;
}

namespace {

std::vector<std::uint8_t> read_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + path.string());
    return {std::istreambuf_iterator<char>(in), {}};
}

// The game directory's SMK\ file for `name`, matched without regard to case.
std::filesystem::path movie_path(const std::filesystem::path& directory, const std::string& name,
    const char* extension = ".smk") {
    std::string wanted = name + extension;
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

// FUN_10009178: smk\<name>.smk, or failing that (FUN_10007b22) smk\<name>.shp as a shape
// slot (FUN_1000908e); neither leaves the slot closed (-1).
std::unique_ptr<ShellSlot> open_slot(const std::filesystem::path& directory, const std::string& name, int x, int y,
    std::uint32_t flags, std::uint32_t rate = 0) {
    auto path = movie_path(directory, name);
    if (path.empty()) path = movie_path(directory, name, ".shp");
    if (path.empty()) return nullptr;
    return std::make_unique<ShellSlot>(path, x, y, flags, rate);
}

} // namespace

// FUN_1000832b's order: slots decoded into the background (flag 2, finished) are part of it.
template <std::size_t N>
void draw_slots(ShellCanvas& canvas, const std::array<std::unique_ptr<ShellSlot>, N>& slots) {
    for (const auto& slot : slots)
        if (slot && slot->baked()) slot->draw(canvas);
    for (const auto& slot : slots)
        if (slot && !slot->baked()) slot->draw(canvas);
}

bool ShellSlot::playing() const noexcept { return active_ && !(flags_ & 1); }

void ShellSlot::set_flags(std::uint32_t mask, std::uint32_t value) noexcept {
    flags_ = (flags_ & ~mask) | (value & mask);
}

void ShellSlot::set_frame(std::uint32_t frame) noexcept {
    if (video_) return;
    if (frame >= shapes_.shapes.size()) frame = 0;
    shown_ = frame + 1;
}

void ShellSlot::move(int x, int y) noexcept {
    if (flags_ & 0x80) { x -= width_ / 2; y -= height_; }
    x_ = x;
    y_ = y;
}

void ShellSlot::show() noexcept {
    if (flags_ & 0x20) flags_ &= ~0x20u;
}

namespace {
ShellSound* g_smacker_sound = nullptr; // DAT_10087a04
} // namespace

void ShellSlot::sound_driver(ShellSound* sound) noexcept { g_smacker_sound = sound; }
ShellSound* ShellSlot::sound_driver() noexcept { return g_smacker_sound; }

void ShellSlot::queue_audio() {
    if (!stream_) return;
    const auto& track = video_->audio_tracks()[0];
    stream_->push(frame_.audio[0], track.rate, track.sixteen_bit, track.stereo);
}

ShellSlot::ShellSlot(const std::filesystem::path& file, int x, int y, std::uint32_t flags, std::uint32_t rate)
    : x_(x), y_(y), flags_(flags) {
    const auto bytes = read_file(file);
    if (bytes.size() >= 4 && std::equal(bytes.begin(), bytes.begin() + 4, "1.10")) {
        // FUN_1000908e: a VFX shape table; its frames are the shapes, at `rate` per second
        // (FUN_1000810f, 10 when 0). The size is shape 0's bounds (FUN_10034d67).
        shapes_ = parse_vfx_shape_table(std::span<const std::uint8_t>(bytes));
        if (shapes_.shapes.empty()) { active_ = false; return; }
        shape_ms_ = 1000.0 / (rate ? rate : 10);
        width_ = shapes_.shapes[0].width;
        height_ = shapes_.shapes[0].height;
    } else {
        video_ = std::make_unique<SmackerVideo>(bytes);
        width_ = static_cast<int>(video_->width());
        height_ = static_cast<int>(video_->height());
        // FUN_10008d53: SmackSoundInTrack(0x200) with the driver up reopens it with sound.
        if (g_smacker_sound && video_->audio_tracks()[0].present) stream_ = g_smacker_sound->open_stream();
    }
    if (flags_ & 0x80) { // FUN_10008d53 / FUN_1000908e: x at the centre, y at the bottom.
        x_ -= width_ / 2;
        y_ -= height_;
    }
    if (!video_) shown_ = 1;
    else if (video_->next(frame_)) {
        shown_ = 1;
        queue_audio();
    } else active_ = false;
}

void ShellSlot::advance(double ms) {
    if (!active_ || (flags_ & 1)) return;
    clock_ += ms;
    const double step = video_ ? video_->frame_ms() : shape_ms_;
    const auto frames = video_ ? video_->frame_count() : static_cast<std::uint32_t>(shapes_.shapes.size());
    while (active_ && !(flags_ & 1) && clock_ >= step) {
        clock_ -= step;
        if (shown_ < frames && (!video_ || video_->next(frame_))) {
            ++shown_;
            if (video_) queue_audio();
            continue;
        }
        if (flags_ & 4) flags_ |= 1;                  // Hold the last frame.
        else if ((flags_ & 2) && !(flags_ & 8)) {     // Decoded into the background: it stays there.
            flags_ |= 1;
            baked_ = true;
        }
        else if (flags_ & 8) {                        // Loop: SmackGoto(1), or shape 0.
            if (video_) {
                video_->rewind();
                if (video_->next(frame_)) {
                    shown_ = 1;
                    queue_audio();
                }
            } else shown_ = 1;
        } else active_ = false;                       // 0x40000001: close and erase.
    }
}

void ShellSlot::draw(ShellCanvas& canvas) const {
    if (!active_ || ((flags_ & 0x20) && !baked_)) return;
    if (!video_) { // FUN_1001f5d6: the current shape, transparent where it skips.
        const auto& shape = shapes_.shapes[std::min<std::size_t>(shown_ - 1, shapes_.shapes.size() - 1)];
        for (int y = 0; y < shape.height; ++y)
            for (int x = 0; x < shape.width; ++x) {
                const auto i = static_cast<std::size_t>(y * shape.width + x);
                const int px = x_ + x, py = y_ + y;
                if (i >= shape.opaque_mask.size() || !shape.opaque_mask[i] || px < 0 || py < 0 ||
                    px >= ShellCanvas::kWidth || py >= ShellCanvas::kHeight)
                    continue;
                canvas.pixels[static_cast<std::size_t>(py * ShellCanvas::kWidth + px)] = shape.pixels[i];
            }
        return;
    }
    const auto w = width_, h = height_;
    for (int y = 0; y < h; ++y) {
        const int py = y_ + y;
        if (py < 0 || py >= ShellCanvas::kHeight) continue;
        for (int x = 0; x < w; ++x) {
            const int px = x_ + x;
            if (px < 0 || px >= ShellCanvas::kWidth) continue;
            canvas.pixels[static_cast<std::size_t>(py * ShellCanvas::kWidth + px)] =
                frame_.pixels[static_cast<std::size_t>(y * w + x)];
        }
    }
}

std::unique_ptr<ShellSlot> ShellHall::open(const std::string& name, int x, int y, std::uint32_t flags) const {
    return open_slot(directory_, name, x, y, flags);
}

ShellHall::ShellHall(const MPackDatabase& database, const std::filesystem::path& directory, std::int32_t mode,
    std::uint32_t arrived_from)
    : directory_(directory), mode_(mode), background_(decode_pcx(database.unpack(mode == 1 ? 0x12 : 0xb))),
      font_(parse_vfx_font(database.raw(0x1c))) {
    // 0x10076438 / 0x10077178; FUN_10004730 passes a count of 4, leaving out ~EXIT.
    if (mode == 1) hotspots_ = {{66, 167, 152, 303, 69, 187, "CADET TRAINING"},
        {160, 290, 375, 322, 110, 340, "ARCHIVE HOLOPROJECTOR"}, {523, 154, 636, 332, 450, 200, "READY ROOM"},
        {397, 385, 492, 466, 397, 443, "REGISTER"}};
    else hotspots_ = {{185, 280, 240, 400, 197, 327, "CADET TRAINING"},
        {320, 300, 470, 400, 246, 371, "ARCHIVE HOLOPROJECTOR"}, {20, 245, 90, 411, 25, 307, "READY ROOM"},
        {95, 385, 180, 479, 80, 455, "REGISTER"}};
    if (mode == 0) {
        slots_[0] = open("awoball", 0x5b, 0x17c, 10);
        slots_[1] = open("awoarcht", 0x148, 0x14c, 0x4a);
        slots_[2] = open("awolite1", 0, 0x118, 0x4a);
        slots_[3] = open("awolite2", 0x9e, 300, 0x4a);
        slots_[4] = open("awolite3", 0x244, 0x113, 0x4a);
    } else {
        if (arrived_from == 0x414) slots_[2] = open("ajf8orl1", 0, 0, 2);
        else if (arrived_from == 0x411) slots_[3] = open("ajf8orr1", 0x194, 1, 2);
        else if (arrived_from == 0x412) {
            slots_[2] = open("ajf8orl1", 0, 0, 0x42);
            slots_[3] = open("ajf8orr1", 0x194, 1, 2);
        }
        slots_[1] = open("ajfarcht", 0xdc, 0x118, 0x4a);
        slots_[0] = open("ajfball", 400, 0x180, 0x4a);
    }
}

std::optional<std::uint32_t> ShellHall::advance(double ms) {
    for (auto& slot : slots_)
        if (slot) {
            slot->advance(ms);
            if (!slot->active() && !slot->baked()) slot.reset();
        }
    if (pending_ < 0) return std::nullopt;
    // FUN_10004aca: waits for slot `pending_` to end.
    const auto index = static_cast<std::size_t>(pending_);
    if (index < slots_.size() && slots_[index] && slots_[index]->active()) return std::nullopt;
    if (after_ == 0x404) { // The Jade Falcon doors: the turn clip, then the room.
        if (pending_ == 2) { slots_[2] = open("ajf8torl", 0, 0, 2); after_ = 0x414; }
        else { slots_[3] = open("ajf8torr", 0x194, 1, 2); pending_ = 3; after_ = 0x411; }
        return std::nullopt;
    }
    const auto message = after_;
    pending_ = -1;
    after_ = 0x404;
    return message;
}

bool ShellHall::doors_done() const noexcept {
    return !(slots_[2] && slots_[2]->active()) && !(slots_[3] && slots_[3]->active());
}

std::optional<std::uint32_t> ShellHall::click(int x, int y, std::int32_t campaign_position) {
    if (pending_ >= 0) return std::nullopt;
    switch (shell_hotspot_at(hotspots_, x, y)) {
    case 0: // CADET TRAINING
        if (mode_ == 0) return 0x414;
        slots_[0].reset(); // FUN_10008aa0(0)
        pending_ = 2;
        return std::nullopt;
    case 1: // ARCHIVE HOLOPROJECTOR: the holoprojector clip, then 0x40b.
        after_ = 0x40b;
        slots_[0].reset();
        slots_[1] = mode_ == 1 ? open("ajfholop", 0xd1, 0xca, 2) : open("awoholop", 0x14c, 0xe8, 2);
        pending_ = 1;
        return std::nullopt;
    case 2: // READY ROOM
        if (campaign_position >= 16) return 0x416; // "This pilot has already won the game"
        if (mode_ == 0) return 0x411;
        pending_ = 3;
        return std::nullopt;
    case 3: // REGISTER
        return 0x412;
    default:
        return std::nullopt;
    }
}

ShellCanvas ShellHall::render(int mouse_x, int mouse_y) const {
    ShellCanvas canvas;
    canvas.pixels = background_.pixels;
    canvas.palette = background_.palette;
    draw_slots(canvas, slots_);
    const auto hovered = shell_hotspot_at(hotspots_, mouse_x, mouse_y);
    if (hovered >= 0 && pending_ < 0) {
        const auto& h = hotspots_[static_cast<std::size_t>(hovered)];
        draw_shell_text(canvas, font_, h.label_x, h.label_y, h.label, shell_hotspot_remap());
    }
    return canvas;
}

std::unique_ptr<ShellSlot> ShellReadyRoom::open(const std::string& name, int x, int y, std::uint32_t flags) const {
    return open_slot(directory_, name, x, y, flags);
}

ShellReadyRoom::ShellReadyRoom(const MPackDatabase& database, const std::filesystem::path& directory, std::int32_t mode,
    std::uint32_t arrived_from, bool all_missions, std::int32_t mech_chassis)
    : directory_(directory), mode_(mode), chassis_(mech_chassis), background_(decode_pcx(database.unpack(mode == 1 ? 0x15 : 0xe))),
      font_(parse_vfx_font(database.raw(0x1c))) {
    // 0x10076980 / 0x100776c0.
    if (mode == 1) hotspots_ = {{0, 0, 130, 479, 56, 223, "CLAN HALL"}, {280, 340, 534, 439, 415, 370, "~MECH LAB"},
        {432, 440, 482, 479, 464, 460, "~STAR CONFIG"}, {140, 90, 399, 313, 277, 226, "~MISSION BRIEFING"}};
    else hotspots_ = {{0, 0, 130, 479, 56, 223, "CLAN HALL"}, {300, 320, 559, 419, 450, 364, "~MECH LAB"},
        {510, 420, 559, 469, 542, 455, "~STAR CONFIG"}, {140, 90, 399, 313, 265, 226, "~MISSION BRIEFING"}};
    if (all_missions) { // The rest of the table: one hotspot per campaign mission.
        static constexpr std::array<std::array<const char*, 16>, 2> names{{
            {"<~YELLOW", "<~ORANGE", "<~TEAL", "<~TAUPE", "<~JENNY", "<~SABLE", "<~GREY", "<~BROWN", "<~AMY", "<~SILVER",
             "<~AQUA", "<~KIM", "<~CYAN", "<~MAROON", "<~GOLD", "<~IRENE"},
            {"<~PINK", "<~GREEN", "<~RED", "<~FUCHSIA", "<~CINDY", "<~RUST", "<~UMBER", "<~TAN", "<~HEIDI", "<~PLUM",
             "<~WHITE", "<~JILL", "<~PUCE", "<~BLONDE", "<~BRONZE", "<~MARY"}}};
        for (int i = 0; i < 16; ++i) {
            const int column = i / 8, row = i % 8;
            const int x1 = column ? 520 : 400, y1 = 25 + row * 30;
            hotspots_.push_back({x1, y1, x1 + 119, y1 + 24, x1 + 60, y1 + 5, names[mode == 1 ? 1 : 0][static_cast<std::size_t>(i)]});
        }
    }
    slots_[0] = mode == 1 ? open("ajfgrid1", 0x115, 0x155, 0x44) : open("awogrid1", 0x12f, 0x149, 0x44);
    if (mode == 1 && arrived_from == 0x407) slots_[1] = open("ajfv8trd", 1, 0x6c, 2);
}

ShellReadyRoom::Result ShellReadyRoom::advance(double ms) {
    for (auto& slot : slots_)
        if (slot) {
            slot->advance(ms);
            if (!slot->active() && !slot->baked()) slot.reset();
        }
    // FUN_1001ac40 (0x1001afe8) every frame while no clip is pending: once slot 0 stops
    // (FUN_10008821: open and not stopped; grid1 holds its last frame, flag 4), the
    // second grid loop plays there (Wolf and Jade Falcon only).
    if (pending_ < 0 && (mode_ == 0 || mode_ == 1) && (!slots_[0] || !slots_[0]->playing()))
        slots_[0] = mode_ == 1 ? open("ajfgrid2", 0x115, 0x155, 0x48) : open("awogrid2", 0x12f, 0x149, 0x48);
    if (pending_ < 0) return {};
    const auto& slot = slots_[static_cast<std::size_t>(pending_)];
    if (slot && slot->playing()) return {};
    if (after_ == 0x404) { // The Jade Falcon door rises, then the hall.
        slots_[1] = open("ajfv8tru", 1, 0x6c, 2);
        after_ = 0x407;
        return {};
    }
    Result out;
    out.message = after_;
    pending_ = -1;
    after_ = 0x404;
    return out;
}

ShellReadyRoom::Result ShellReadyRoom::click(int x, int y, bool ranked) {
    if (pending_ >= 0) return {};
    Result out;
    const int hit = shell_hotspot_at(hotspots_, x, y);
    switch (hit) {
    case -1:
        break;
    case 0: // CLAN HALL
        if (mode_ == 0) out.message = 0x407;
        else pending_ = 1;
        break;
    case 1: // MECH LAB
        if (ranked) { // FUN_10002c19 with 0x10087938 ('|' breaks lines, '#' starts the buttons).
            out.notice = "Trial Protocol: X0769-Q|Keshik to determine appropriate|'Mech for trial.#Ok";
            break;
        }
        {
            static constexpr std::array<const char*, 18> codes{"ds", "kf", "jn", "bh", "sc", "md", "lo", "rf", "su", "mc", "mw",
                "wh", "mr", "ms", "da", "el", "ta", "bm"};
            const auto chassis = chassis_ >= 0 && chassis_ < 18 ? chassis_ : 7;
            const std::string clip = std::string(mode_ == 1 ? "ajf" : "awo") + codes[static_cast<std::size_t>(chassis)] + "tbl";
            slots_[0] = mode_ == 1 ? open(clip, 0x114, 0xa4, 6) : open(clip, 0x131, 0xb9, 6);
            pending_ = 0;
            after_ = 0x40f;
            out.table_clip = true;
        }
        break;
    case 2: // STAR CONFIG
        if (ranked) out.notice = "Your 'Mech has been|selected for you.|Prepare for Trial!#Ok"; // 0x1008799c
        else out.message = 0x413;
        break;
    default: // 3: MISSION BRIEFING; 4..19: FREEBIRTHTOAD's mission jump first.
        if (hit >= 4) out.mission = hit - 4;
        slots_[0] = mode_ == 1 ? open("ajfbrief", 0x6b, 0x69, 6) : open("awobrief", 0x69, 100, 6);
        pending_ = 0;
        after_ = 0x406;
        break;
    }
    return out;
}

ShellCanvas ShellReadyRoom::render(int mouse_x, int mouse_y) const {
    ShellCanvas canvas;
    canvas.pixels = background_.pixels;
    canvas.palette = background_.palette;
    draw_slots(canvas, slots_);
    const auto remap = shell_hotspot_remap();
    for (const auto& h : hotspots_)
        if (!h.label.empty() && h.label.front() == '<') draw_shell_text(canvas, font_, h.label_x, h.label_y, h.label.substr(1), remap);
    const auto hovered = shell_hotspot_at(hotspots_, mouse_x, mouse_y);
    if (hovered >= 0 && pending_ < 0) {
        const auto& h = hotspots_[static_cast<std::size_t>(hovered)];
        if (h.label.front() != '<') draw_shell_text(canvas, font_, h.label_x, h.label_y, h.label, remap);
    }
    return canvas;
}

namespace {

// 0x10079408 (Wolf, Trials) / 0x10079528 (Jade Falcon): per formation, the three
// positions {member, x, y, place}.
constexpr std::array<std::array<std::array<std::int32_t, 4>, 3>, 6> kWolfPlaces{{
    {{{2, 430, 346, 2}, {1, 333, 353, 1}, {0, 204, 359, 0}}}, {{{2, 295, 330, 0}, {1, 332, 352, 1}, {0, 385, 395, 2}}},
    {{{2, 245, 341, 0}, {0, 343, 355, 1}, {1, 418, 363, 2}}}, {{{2, 390, 332, 2}, {1, 350, 355, 1}, {0, 277, 374, 0}}},
    {{{0, 390, 332, 1}, {2, 204, 358, 0}, {1, 385, 395, 2}}}, {{{2, 295, 330, 0}, {1, 430, 346, 2}, {0, 288, 376, 1}}},
}};
constexpr std::array<std::array<std::array<std::int32_t, 4>, 3>, 6> kFalconPlaces{{
    {{{2, 425, 345, 2}, {1, 325, 354, 1}, {0, 181, 362, 0}}}, {{{2, 297, 329, 0}, {1, 325, 354, 1}, {0, 377, 408, 2}}},
    {{{2, 251, 341, 0}, {0, 330, 350, 1}, {1, 410, 366, 2}}}, {{{2, 373, 338, 2}, {1, 338, 357, 1}, {0, 258, 385, 0}}},
    {{{0, 373, 338, 1}, {2, 181, 362, 0}, {1, 377, 408, 2}}}, {{{2, 297, 329, 0}, {1, 425, 345, 2}, {0, 258, 385, 1}}},
}};
// The text corner of each place: 0x10079828/38 (Wolf, Trials), 0x10079848/58 (Jade Falcon).
constexpr std::array<std::array<int, 3>, 2> kWolfText{{{81, 313, 508}, {166, 133, 189}}};
constexpr std::array<std::array<int, 3>, 2> kFalconText{{{47, 280, 495}, {172, 127, 217}}};
// 0x100797f8: the formation names.
constexpr std::array<const char*, 6> kFormations{"~Echelon Left", "~Echelon Right", "~Line Abreast", "~Line Astern",
    "~V-Form", "~Wedge"};

std::string field_text(const char* data, std::size_t size) { return std::string(data, strnlen(data, size)); }

} // namespace

ShellStarConfig::ShellStarConfig(const MPackDatabase& database, const std::filesystem::path& directory,
    std::int32_t mode, ShellStarRecord& star, std::string mission_title)
    : directory_(directory), mode_(mode), star_(star), mission_title_(std::move(mission_title)),
      background_(decode_pcx(database.unpack(mode == 1 ? 22 : mode == 0 ? 15 : 10))), // 0x10078d28
      label_font_(parse_vfx_font(database.raw(0x1c))), text_font_(parse_vfx_font(database.raw(0x20))),
      title_font_(parse_vfx_font(database.raw(0x1b))) {
    // 0x10076e68 (Wolf, Trials) / 0x10077ba8 (Jade Falcon), nine hotspots.
    hotspots_ = {{50, 445, 149, 469, 100, 450, "<~EXIT CONFIG"}, {404, 414, 474, 474, 440, 460, "~MECH LAB"},
        {263, 425, 302, 469, 280, 465, "NEXT FORMATION"}, {237, 425, 262, 469, 260, 465, "PREV FORMATION"},
        {303, 425, 330, 469, 300, 465, "ADD STARMATE"}, {200, 425, 236, 469, 240, 465, "DELETE STARMATE"}};
    if (mode == 1)
        for (const auto& h : std::array<ShellHotspot, 3>{{{125, 201, 153, 235, 39, 240, "CHANGE MECH"},
                 {358, 156, 386, 190, 272, 195, "CHANGE MECH"}, {573, 246, 601, 280, 487, 285, "CHANGE MECH"}}})
            hotspots_.push_back(h);
    else
        for (const auto& h : std::array<ShellHotspot, 3>{{{159, 195, 187, 229, 73, 234, "CHANGE MECH"},
                 {391, 162, 419, 196, 305, 201, "CHANGE MECH"}, {586, 218, 614, 252, 500, 257, "CHANGE MECH"}}})
            hotspots_.push_back(h);
    enabled_.assign(hotspots_.size(), true);
    const auto open = [&](std::size_t slot, const std::string& name, int x, int y, std::uint32_t flags) {
        slots_[slot] = open_slot(directory_, name, x, y, flags);
    };
    if (mode == 0) {
        open(0, "awogrid", 0x8c, 0x136, 0x4a); open(1, "awostr1", 0x49, 0x9e, 0x44);
        open(2, "awostr2", 0x131, 0x7d, 0x44); open(3, "awostr3", 500, 0xb5, 0x44);
        open(4, "wwobkg", 0xdb, 0x1ad, 2); open(5, "wwodsgn", 0x197, 0x19a, 0x4a);
        open(6, "wwocn", 0x122, 0x1b1, 100); open(7, "wwocp", 0xf0, 0x1b3, 100);
        open(8, "wwovn", 300, 0x1ad, 100); open(9, "wwovp", 0xdc, 0x1b0, 100);
    } else if (mode == 1) {
        open(0, "ajfgrid", 0x6c, 0x132, 0x4a); open(1, "ajfstr1", 0x27, 0xa4, 0x44);
        open(2, "ajfstr2", 0x110, 0x77, 0x44); open(3, "ajfstr3", 0x1e7, 0xd1, 0x44);
        open(4, "wjfbkg", 0xd8, 0x1b2, 2); open(5, "wjfdsgn", 0x171, 0x1a0, 0x48);
        open(6, "wjfcn", 0x11e, 0x1b6, 100); open(7, "wjfcp", 0xf2, 0x1b6, 100);
        open(8, "wjfvn", 0x128, 0x1b2, 100); open(9, "wjfvp", 0xdc, 0x1b5, 100);
    } else { // The Trials use aiastr1 for all three places.
        open(0, "aiagrid", 0x6c, 0x132, 0x4a); open(1, "aiastr1", 0x49, 0x9e, 0x44);
        open(2, "aiastr1", 0x131, 0x7d, 0x44); open(3, "aiastr1", 500, 0xb5, 0x44);
        open(4, "wiabkg2", 0xdb, 0x19e, 4); open(5, "wiadsgn", 0x19f, 0x1a1, 0x24);
        open(6, "wiacn", 0x109, 0x1ae, 0x24); open(7, "wiacp", 0xee, 0x1b5, 0x24);
        open(8, "wiavn", 0x12e, 0x1af, 0x24); open(9, "wiavp", 0xdf, 0x1b5, 0x24);
    }
    refresh();
}

ShellStarConfig::Place ShellStarConfig::place(std::size_t position) const {
    const auto formation = static_cast<std::size_t>(std::clamp(star_.field_00, 0, 5));
    const auto& row = (mode_ == 1 ? kFalconPlaces : kWolfPlaces)[formation][position];
    return {row[0], row[1], row[2], row[3]};
}

void ShellStarConfig::refresh() {
    for (std::size_t position = 0; position < 3; ++position) { // FUN_10005f30
        const auto p = place(position);
        const auto spot = static_cast<std::size_t>(p.place);
        enabled_[spot + 6] = false;                                // FUN_1000423d
        auto& picture = slots_[position + 10];
        const auto* chassis = p.member < star_.count && p.member < 3
            ? shell_chassis(star_.members[static_cast<std::size_t>(p.member)].chassis) : nullptr;
        if (p.member < star_.count && p.member < 3) {
            if (slots_[spot + 1]) slots_[spot + 1]->show();        // FUN_10008a37
            enabled_[spot + 6] = true;                             // FUN_10004199
            auto& member = star_.members[static_cast<std::size_t>(p.member)];
            // "awosc%s" with the chassis code, anchored and looping (0x88).
            const char* prefix = mode_ == 1 ? "ajfsc" : mode_ == 0 ? "awosc" : "aiasc";
            picture = chassis ? open_slot(directory_, std::string(prefix) + chassis->code, p.x, p.y, 0x88) : nullptr;
            // FUN_10005cfa: the pilot name cut to 0x5c pixels, written back.
            std::string name;
            int width = 0;
            for (const char c : field_text(member.pilot.data(), member.pilot.size())) {
                width += shell_text_width(text_font_, std::string(1, c));
                if (width > 0x5c) break;
                name += c;
            }
            member.pilot.fill('\0');
            std::copy_n(name.begin(), std::min(name.size(), member.pilot.size() - 1), member.pilot.begin());
            member_tons_[static_cast<std::size_t>(p.member)] = chassis ? chassis->tons : 0;
        } else {
            picture.reset();                                       // 0x40000000: closed
            if (slots_[spot + 1]) slots_[spot + 1]->set_flags(0x20, 0x20);
        }
    }
}

std::array<std::string, 5> ShellStarConfig::header() const { // FUN_100062ee
    char buffer[128];
    std::array<std::string, 5> out;
    out[0] = kFormations[static_cast<std::size_t>(std::clamp(star_.field_00, 0, 5))];
    if (mode_ == 2) out[1] = "~Mission: Trial of Grievance";
    else {
        std::snprintf(buffer, sizeof buffer, "~Mission: %s", mission_title_.c_str());
        out[1] = buffer;
    }
    std::snprintf(buffer, sizeof buffer, "~Maximum 'Mechs in current Star: %d", star_.slots);
    out[2] = buffer;
    std::snprintf(buffer, sizeof buffer, "~Keshik Defined Maximum Tonnage (KDMT) per 'Mech: %d.00 T", star_.tons_per_slot);
    out[3] = buffer;
    int total = 0;
    for (std::int32_t i = 0; i < std::min(star_.count, 3); ++i) total += member_tons_[static_cast<std::size_t>(i)];
    std::snprintf(buffer, sizeof buffer, "~Current Total Mass of the Star: %d.00 T", total);
    out[4] = buffer;
    return out;
}

void ShellStarConfig::advance(double ms, int mouse_x, int mouse_y, bool pressed) {
    if (editing()) return; // FUN_10016ea1 runs its own loop; only the slots advance.
    const int hovered = [&] {
        int hit = -1;
        for (std::size_t i = 0; i < hotspots_.size(); ++i) {
            const auto& h = hotspots_[i];
            if (enabled_[i] && mouse_x >= h.x1 && mouse_x <= h.x2 && mouse_y >= h.y1 && mouse_y <= h.y2)
                hit = static_cast<int>(i);
        }
        return hit;
    }();
    // The design light: hidden (Trials) or frozen unless MECH LAB is hovered; the four
    // buttons' pressed frames are hidden unless held.
    if (slots_[5]) slots_[5]->set_flags(mode_ == 2 ? 0x20 : 1, mode_ == 2 ? 0x20 : 1);
    for (std::size_t i = 6; i <= 9; ++i)
        if (slots_[i]) slots_[i]->set_flags(0x20, 0x20);
    if (hovered == 1 && slots_[5]) {
        if (mode_ == 2) slots_[5]->show();
        else slots_[5]->set_flags(1, 0);
    }
    if (hovered >= 2 && hovered <= 5 && pressed && slots_[static_cast<std::size_t>(hovered + 4)])
        slots_[static_cast<std::size_t>(hovered + 4)]->show();
    for (auto& slot : slots_)
        if (slot) slot->advance(ms);
}

ShellStarConfig::Result ShellStarConfig::click(int x, int y, bool double_click) {
    Result out;
    if (editing()) { // A click ends the name entry.
        type('\r');
        return out;
    }
    int hit = -1;
    for (std::size_t i = 0; i < hotspots_.size(); ++i) {
        const auto& h = hotspots_[i];
        if (enabled_[i] && x >= h.x1 && x <= h.x2 && y >= h.y1 && y <= h.y2) hit = static_cast<int>(i);
    }
    switch (hit) {
    case 0: out.message = 0x411; break;                       // EXIT CONFIG
    case 1: out.message = 0x40f; out.starmate = false; out.sound = ShellSoundCue{0x66, 0x32}; break; // MECH LAB
    case 2: star_.field_00 = star_.field_00 + 1 > 5 ? 0 : star_.field_00 + 1; refresh(); break;
    case 3: star_.field_00 = star_.field_00 - 1 < 0 ? 5 : star_.field_00 - 1; refresh(); break;
    case 4: if (star_.count < star_.slots) ++star_.count; refresh(); break;
    case 5: if (star_.count > 1) --star_.count; refresh(); break;
    case 6: case 7: case 8: // CHANGE MECH at a place: the member standing there.
        for (std::size_t position = 0; position < 3; ++position)
            if (place(position).place == hit - 6) {
                star_.field_04 = place(position).member;
                out.message = 0x40f;
                out.starmate = true;
            }
        break;
    default: break;
    }
    if (hit >= 2 && hit <= 8) out.sound = ShellSoundCue{0x65, 0x32}; // FUN_10006be0: DAT_10056914
    // FUN_10005d7e: a click on a starmate's name (the player's own only in the Trials).
    const auto& text = mode_ == 1 ? kFalconText : kWolfText;
    for (std::size_t position = 0; position < 3 && !out.message; ++position) {
        const auto p = place(position);
        if (p.member > star_.count || (p.member == 0 && mode_ != 2) || p.member > 2) continue;
        const int tx = text[0][static_cast<std::size_t>(p.place)], ty = text[1][static_cast<std::size_t>(p.place)];
        if (x < tx || x >= tx + 100 || y < ty || y >= ty + 10) continue;
        editing_ = p.member;
        const auto& pilot = star_.members[static_cast<std::size_t>(p.member)].pilot;
        entry_ = field_text(pilot.data(), pilot.size());
        break;
    }
    // FUN_10005bc0: a double click within 50 pixels across and 100 up of a 'Mech's foot.
    if (double_click && !out.message && !editing())
        for (int position = 2; position >= 0; --position) {
            const auto p = place(static_cast<std::size_t>(position));
            if (x < p.x - 50 || x > p.x + 50 || y < p.y - 100 || y > p.y) continue;
            if (p.member < 0 || p.member > 2 || star_.members[static_cast<std::size_t>(p.member)].chassis < 0) continue;
            star_.field_04 = p.member;
            out.message = 0x40f;
            out.starmate = true;
            break;
        }
    return out;
}

void ShellStarConfig::type(char c) {
    if (!editing()) return;
    if (c == '\r' || c == '\x1b') { // Enter and Escape both keep what was typed.
        auto& pilot = star_.members[static_cast<std::size_t>(editing_)].pilot;
        pilot.fill('\0');
        std::copy_n(entry_.begin(), std::min(entry_.size(), pilot.size() - 1), pilot.begin());
        editing_ = -1;
        refresh();
        return;
    }
    if (c == '\b') {
        if (!entry_.empty()) entry_.pop_back();
        return;
    }
    // At most 15 characters with a glyph, '~' excluded, and narrower than 100 pixels.
    if (static_cast<unsigned char>(c) < 0x20 || static_cast<unsigned char>(c) >= 0x80 || c == '~' || entry_.size() >= 15) return;
    if (shell_text_width(text_font_, std::string(1, c)) == 0) return;
    if (shell_text_width(text_font_, entry_ + c + "_") >= 100) return;
    entry_ += c;
}

ShellCanvas ShellStarConfig::render(int mouse_x, int mouse_y) const {
    ShellCanvas canvas;
    canvas.pixels = background_.pixels;
    canvas.palette = background_.palette;
    draw_slots(canvas, slots_);
    const auto plain = identity_remap(); // The text sprites take no remap.
    const auto lines = header();
    draw_shell_text(canvas, title_font_, 0x140, 4, lines[0], plain);
    for (std::size_t i = 1; i < lines.size(); ++i)
        draw_shell_text(canvas, text_font_, 0x140, std::array{0x23, 0x32, 0x41, 0x50}[i - 1], lines[i], plain);
    const auto& text = mode_ == 1 ? kFalconText : kWolfText;
    for (std::size_t position = 0; position < 3; ++position) {
        const auto p = place(position);
        if (p.member >= star_.count || p.member > 2) continue;
        const auto& member = star_.members[static_cast<std::size_t>(p.member)];
        const int tx = text[0][static_cast<std::size_t>(p.place)], ty = text[1][static_cast<std::size_t>(p.place)];
        const auto* chassis = shell_chassis(member.chassis);
        const std::string name = editing_ == p.member ? entry_ + "_" : field_text(member.pilot.data(), member.pilot.size());
        draw_shell_text(canvas, text_font_, tx, ty, name, plain);
        if (chassis) {
            draw_shell_text(canvas, text_font_, tx, ty + 12, chassis->name, plain);
            char tons[32];
            std::snprintf(tons, sizeof tons, "%d.00 T", chassis->tons); // 0x10079898
            draw_shell_text(canvas, text_font_, tx, ty + 24, tons, plain);
        }
    }
    const auto remap = shell_hotspot_remap();
    int hovered = -1;
    for (std::size_t i = 0; i < hotspots_.size(); ++i) {
        const auto& h = hotspots_[i];
        if (h.label.front() == '<') draw_shell_text(canvas, label_font_, h.label_x, h.label_y, h.label.substr(1), remap);
        if (enabled_[i] && mouse_x >= h.x1 && mouse_x <= h.x2 && mouse_y >= h.y1 && mouse_y <= h.y2)
            hovered = static_cast<int>(i);
    }
    if (hovered >= 0 && hotspots_[static_cast<std::size_t>(hovered)].label.front() != '<') {
        const auto& h = hotspots_[static_cast<std::size_t>(hovered)];
        draw_shell_text(canvas, label_font_, h.label_x, h.label_y, h.label, remap);
    }
    return canvas;
}

struct ShellMechLab::Entry {
    int x{};
    std::uint32_t y{};                       // A high bit: rows of the previous height plus the low nibble
    int w{-1}, h{-1};
    std::optional<std::string> text;         // nullopt: the builder made no sprite
    std::uint8_t colour{6};
    bool title{};
    std::function<void(bool)> click;         // The double-click flag
};

namespace {

constexpr std::uint8_t kNormal = 6, kHighlight = 1;                  // 0x1005ea70 / 0x1005eb70 [1]
constexpr std::uint32_t kSameRow = 0x80000000u, kNextRow = 0x80000011u, kGap = 0x80000022u;

std::string lab_mass(std::int32_t hundredths) { // "%d.%d%d T"
    char b[32];
    std::snprintf(b, sizeof b, "%d.%d%d T", hundredths / 100, hundredths / 10 % 10, hundredths % 10);
    return b;
}

std::string lab_format(const char* pattern, auto... args) {
    char b[96];
    std::snprintf(b, sizeof b, pattern, args...);
    return b;
}

// FUN_10011aa5's weapons-list line.
std::string lab_weapon_line(const MechLabMech& m, std::int32_t id) {
    if (id == -1) return "-";
    const auto* weapon = mechlab_weapon(id / 100);
    if (!weapon) return "-";
    if (weapon->rounds_per_ton == 0) return lab_format("%s #%d", weapon->name, id % 100);
    const auto tons = m.ammo_tons(id);
    return lab_format("%s #%d (ammo %dT/%d)", weapon->name, id % 100, tons, weapon->rounds_per_ton * tons);
}

// FUN_10012317 / FUN_10012500: a critical item's name.
std::string lab_item(std::int32_t v) {
    if (v < 5000) {
        const auto* weapon = mechlab_weapon(v / 100);
        return lab_format("%s #%d", weapon ? weapon->name : "?", v % 100);
    }
    if (v < 10000) {
        const char* name = mechlab_item_name(v);
        return name ? std::string(name) : lab_format("BAD CRITICAL %d", v);
    }
    const auto* weapon = mechlab_weapon((v - 10000) / 10000);
    return lab_format("Ammo (%s #%d) #%d", weapon ? weapon->name : "?", (v / 100) % 100, v % 100);
}

// 0x10082378 / 0x10082398: the section boxes on the diagram (slot 12 at + (0xd8, 0x34)).
constexpr std::array<int, 8> kSectionX{75, 46, 86, 126, 10, 162, 39, 109};
constexpr std::array<int, 8> kSectionY{171, 206, 206, 206, 204, 204, 310, 310};
// The diagram's click regions (armor and criticals panels): {x, y, w, h}.
constexpr std::array<std::array<int, 4>, 8> kDiagram{{{291, 223, 100, 34}, {262, 258, 35, 100}, {301, 258, 35, 100},
    {342, 258, 35, 100}, {226, 256, 35, 100}, {378, 256, 35, 100}, {255, 362, 60, 100}, {325, 362, 60, 100}}};

} // namespace

ShellMechLab::ShellMechLab(const MPackDatabase& database, const std::filesystem::path& directory,
    const std::filesystem::path& user_directory, const Project& project, std::int32_t mode, ShellStars& stars,
    bool starmate, std::uint32_t caller)
    : project_(project), directory_(directory), user_directory_(user_directory), mode_(mode), stars_(stars),
      starmate_(starmate), caller_(caller),
      background_(decode_pcx(database.unpack(mode == 1 ? 22 : mode == 0 ? 15 : 10))), // 0x10078e78
      label_font_(parse_vfx_font(database.raw(0x1c))), text_font_(parse_vfx_font(database.raw(0x20))),
      title_font_(parse_vfx_font(database.raw(0x1b))) {
    // 0x10076ff8 (Wolf, Trials) / 0x10077d38 (Jade Falcon): identical, eleven.
    hotspots_ = {{50, 445, 149, 469, 100, 450, "<~EXIT LAB"}, {404, 414, 474, 474, 440, 460, "~STAR CONFIG"},
        {303, 425, 330, 469, 300, 465, "NEXT CHASSIS"}, {200, 425, 236, 469, 240, 465, "PREV CHASSIS"},
        {263, 425, 302, 469, 280, 465, "NEXT VARIANT"}, {237, 425, 262, 469, 260, 465, "PREV VARIANT"},
        {50, 420, 149, 444, 100, 425, "<~CUSTOMIZE"}, {50, 395, 149, 419, 100, 400, "<~ACCEPT MECH"},
        {50, 420, 149, 444, 100, 425, "<~SAVE"}, {50, 445, 149, 469, 100, 450, "<~ABORT"},
        {490, 445, 589, 469, 540, 450, "<~DELETE"}};
    enabled_.assign(hotspots_.size(), true);
    const auto open = [&](std::size_t slot, const char* name, int x, int y, std::uint32_t flags) {
        slots_[slot] = open_slot(directory_, name, x, y, flags);
    };
    const char* const prefix = mode == 1 ? "wjf" : mode == 0 ? "wwo" : "wia";
    const auto named = [&](const char* tail) { return std::string(prefix) + tail; };
    open(0, mode == 1 ? "ajfgrid" : mode == 0 ? "awogrid" : "aiagrid", mode == 0 ? 0x8c : 0x6c, mode == 0 ? 0x136 : 0x132, 0x4a);
    open(1, named("mp1").c_str(), 0xc, 0x34, 0x42);
    open(10, named("mp4ar").c_str(), 0xd8, 0x34, 100);
    open(11, named("mp7cr").c_str(), 0x1b4, 0x34, 100);
    open(12, named("mp4mp").c_str(), 0x4b, 0xab, 0x21);
    open(13, mode == 1 ? "wjfmp5wa" : named("mp5wa").c_str(), 0xd8, 0x34, 100);
    open(14, named("mp1es").c_str(), 0x1b4, 0x34, 0x42);
    if (mode == 0) {
        open(4, "wwobkg", 0xdb, 0x1ad, 2); open(5, "wwostar", 0x197, 0x19a, 0x4a);
        open(6, "wwocn", 0x122, 0x1b1, 100); open(7, "wwocp", 0xf0, 0x1b3, 100);
        open(8, "wwovn", 300, 0x1ad, 100); open(9, "wwovp", 0xdc, 0x1b0, 100);
    } else if (mode == 1) {
        open(4, "wjfbkg", 0xd8, 0x1b2, 2); open(5, "wjfstar", 0x171, 0x1a0, 8);
        open(6, "wjfcn", 0x11e, 0x1b6, 100); open(7, "wjfcp", 0xf2, 0x1b6, 100);
        open(8, "wjfvn", 0x128, 0x1b2, 100); open(9, "wjfvp", 0xdc, 0x1b5, 100);
    } else {
        open(4, "wiabkg1", 0xdb, 0x19e, 4); open(5, "wiastar", 0x19d, 0x1a1, 0x24);
        open(6, "wiacn", 0x109, 0x1ae, 0x24); open(7, "wiacp", 0xee, 0x1b5, 0x24);
        open(8, "wiavn", 0x12e, 0x1af, 0x24); open(9, "wiavp", 0xdf, 0x1b5, 0x24);
    }
    if (!starmate_) (void)stars_.member(0, nullptr, nullptr);          // The player's own 'Mech
    if (mode == 2) { // FUN_10019c02: the Trials' extra chassis for three pilot names.
        const auto& pilot = stars_.stars[0].members[0].pilot;
        const std::string name(pilot.data(), strnlen(pilot.data(), pilot.size()));
        chassis_count_ = name == "Enzo" ? 0x12 : name == "Hobbes" ? 0x11 : name == "Calvin" ? 0x10 : 0xf;
    }
    auto& star = stars_.active();
    const auto member = star.field_04;
    const bool present = member >= 0 && member < star.slots && member < star.count && member < 3;
    chassis_ = present ? star.members[static_cast<std::size_t>(member)].chassis : -1;   // FUN_1000591c
    if (chassis_ < 0) chassis_ = 0;
    else {
        const auto& mek = star.members[static_cast<std::size_t>(member)].mek;
        variant_ = mechlab_variant_index(std::string(mek.data(), strnlen(mek.data(), mek.size())));
    }
    if (chassis_ >= chassis_count_) chassis_ = 0;
    if (variant_ < 0 || variant_ > 199) variant_ = 0;
    // "~CALLSIGN: %s (%d.00 T MAX)" (0x10086c64): the member's pilot and the slot tonnage.
    char buffer[96];
    const auto& pilot = star.members[static_cast<std::size_t>(std::clamp(member, 0, 2))].pilot;
    std::snprintf(buffer, sizeof buffer, "~CALLSIGN: %s (%d.00 T MAX)",
        std::string(pilot.data(), strnlen(pilot.data(), pilot.size())).c_str(), star.tons_per_slot);
    callsign_ = buffer;
    enabled_[8] = enabled_[9] = false;
    if (!starmate_) {
        if (chassis_ > 0xe) enabled_[6] = false;
        if (variant_ < 100) enabled_[10] = false;
    } else
        enabled_[0] = enabled_[6] = enabled_[7] = enabled_[10] = false;
    chassis_sound();
    load();
}

void ShellMechLab::chassis_sound() {
    if (const auto* chassis = shell_chassis(chassis_); chassis && chassis->sound >= 0)
        sounds_.push_back({chassis->sound, 0x28, true});
}

std::vector<ShellSoundCue> ShellMechLab::take_sounds() {
    std::vector<ShellSoundCue> out;
    out.swap(sounds_);
    return out;
}

void ShellMechLab::load() {
    const auto* chassis = shell_chassis(chassis_);
    if (!chassis) return;
    // The turntable: awomp / ajfmp / aiamp + code at (0x146 or 0x136, 0x17f), 14 a second.
    const std::string turntable = std::string(mode_ == 1 ? "ajfmp" : mode_ == 0 ? "awomp" : "aiamp") + chassis->code;
    slots_[0x10] = open_slot(directory_, turntable, mode_ == 2 ? 0x136 : 0x146, 0x17f, 0x88, 0xe);
    variants_ = mechlab_variants(project_, user_directory_, chassis->prefix);  // FUN_10014e62
    if (const auto loaded = load_mechlab_mech(mechlab_mek_bytes(project_, user_directory_,
            variants_[static_cast<std::size_t>(variant_)])))
        mech_ = *loaded;                         // FUN_1001446c keeps the last 'Mech on a failure.
}

void ShellMechLab::step_variant(int direction) {
    if (direction > 0) { // FUN_100152a5
        do ++variant_; while (variant_ <= 199 && variants_[static_cast<std::size_t>(variant_)].empty());
        if (variant_ > 199) variant_ = 0;
    } else {             // FUN_10015390
        if (variant_ == 0) variant_ = 200;
        do --variant_; while (variant_ >= 0 && variants_[static_cast<std::size_t>(variant_)].empty());
        if (variant_ < 0) variant_ = 0;
    }
    if (const auto loaded = load_mechlab_mech(mechlab_mek_bytes(project_, user_directory_,
            variants_[static_cast<std::size_t>(variant_)])))
        mech_ = *loaded;
}

void ShellMechLab::delete_variant() {
    std::error_code error;
    std::filesystem::remove(user_directory_ / "mek" / (variant_name() + ".mek"), error); // "mek\\%s.mek"
    variants_[static_cast<std::size_t>(variant_)].clear();
    step_variant(1);
    enabled_[10] = variant_ >= 100;
}

void ShellMechLab::advance(double ms, int mouse_x, int mouse_y, bool pressed) {
    int hovered = -1;
    for (std::size_t i = 0; i < hotspots_.size(); ++i) {
        const auto& h = hotspots_[i];
        if (enabled_[i] && mouse_x >= h.x1 && mouse_x <= h.x2 && mouse_y >= h.y1 && mouse_y <= h.y2)
            hovered = static_cast<int>(i);
    }
    if (slots_[5]) slots_[5]->set_flags(mode_ == 2 ? 0x20 : 1, mode_ == 2 ? 0x20 : 1);
    for (std::size_t i = 6; i <= 9; ++i)
        if (slots_[i]) slots_[i]->set_flags(0x20, 0x20);
    if (hovered == 1 && slots_[5]) {
        if (mode_ == 2) slots_[5]->show();
        else slots_[5]->set_flags(1, 0);
    }
    if (designing_ && (sub_ == Panel::Armor || sub_ == Panel::Criticals) && slots_[12] && mech_.section >= 0) {
        const auto section = static_cast<std::size_t>(std::min(mech_.section, 7)); // FUN_1001113c
        slots_[12]->set_frame(static_cast<std::uint32_t>(section));
        slots_[12]->move(kSectionX[section] + 0xd8, kSectionY[section] + 0x34);
        slots_[12]->show();
    }
    // NEXT/PREV CHASSIS press slots 8/9, NEXT/PREV VARIANT 6/7.
    static constexpr std::array<int, 4> kPressed{8, 9, 6, 7};
    if (hovered >= 2 && hovered <= 5 && pressed && slots_[static_cast<std::size_t>(kPressed[static_cast<std::size_t>(hovered - 2)])])
        slots_[static_cast<std::size_t>(kPressed[static_cast<std::size_t>(hovered - 2)])]->show();
    for (auto& slot : slots_)
        if (slot) slot->advance(ms);
}

std::vector<ShellMechLab::Entry> ShellMechLab::main_entries() const {
    const auto& m = mech_;
    const auto* chassis = shell_chassis(chassis_);
    const std::uint8_t over = mode_ == 2 ? 0xca : 0x17;                 // 0x1005ec70 [1]
    const std::uint8_t pick = designing_ ? kHighlight : kNormal;
    auto* self = const_cast<ShellMechLab*>(this);
    const auto go = [self](Panel p) { return [self, p](bool) { self->open_panel(p); }; };
    const auto none = std::function<void(bool)>{};
    std::vector<Entry> e{
        {320, 4, -1, -1, designing_ ? std::string("~CUSTOMIZING") : callsign_, kNormal, true, none},
        {320, 28, -1, -1, std::string("~") + (chassis ? chassis->name : ""), kNormal, true, none},
        {20, 64, -1, -1, "Variant:", kNormal, false, none},
        {65, 64, designing_ ? 130 : -1, -1, editing_ ? entry_ + "_" : m.variant, pick, false,
            designing_ ? std::function<void(bool)>([self](bool) { self->editing_ = true; self->entry_ = self->mech_.variant; }) : none},
        {20, kGap, -1, -1, "COMPONENT", kNormal, false, none}, {98, kSameRow, -1, -1, "MASS", kNormal, false, none},
        {147, kSameRow, -1, -1, "NOTES", kNormal, false, none},
        {20, kGap, designing_ ? 100 : -1, -1, "Engine", pick, false, designing_ ? go(Panel::Engine) : none},
        {98, kSameRow, -1, -1, lab_mass(m.engine_mass), kNormal, false, none},
        {147, kSameRow, -1, -1, m.engine >= 10000 ? lab_format("%dXL", m.rating) : lab_format("%d", m.rating), kNormal, false, none},
        {20, kNextRow, -1, -1, "Gyro", kNormal, false, none}, {98, kSameRow, -1, -1, lab_mass(m.gyro_mass), kNormal, false, none},
        {20, kNextRow, -1, -1, "Cockpit", kNormal, false, none}, {98, kSameRow, -1, -1, lab_mass(m.cockpit_mass), kNormal, false, none},
        {20, kNextRow, designing_ ? 100 : -1, -1, "Heat Sinks", pick, false, designing_ ? go(Panel::HeatSinks) : none},
        {98, kSameRow, -1, -1, lab_mass(m.heat_sink_mass), kNormal, false, none},
        {147, kSameRow, -1, -1, m.heat_sink_kind == 1 ? lab_format("%d", m.heat_sinks())
            : lab_format("%d (%d)", m.heat_sinks(), m.heat_sinks() * 2), kNormal, false, none},
        {20, kNextRow, designing_ ? 100 : -1, -1, "Jump Jets", pick, false, designing_ ? go(Panel::JumpJets) : none},
        {98, kSameRow, -1, -1, lab_mass(m.jump_jet_mass), kNormal, false, none},
        {147, kSameRow, -1, -1, lab_format("%d", m.jump_jets), kNormal, false, none},
        {20, kNextRow, designing_ ? 100 : -1, -1, "Internal", pick, false, designing_ ? go(Panel::Internal) : none},
        {98, kSameRow, -1, -1, lab_mass(m.internal_mass), kNormal, false, none},
        {147, kSameRow, -1, -1, std::string(m.endo_steel ? "Endo-S" : "Std"), kNormal, false, none},
        {20, kNextRow, designing_ ? 100 : -1, -1, "Armor", pick, false, designing_ ? go(Panel::Armor) : none},
        {98, kSameRow, -1, -1, lab_mass(m.armor_mass), kNormal, false, none},
        {147, kSameRow, -1, -1, std::string(m.ferro_fibrous ? "Ferro-F" : "Std"), kNormal, false, none},
        {20, kNextRow, designing_ ? 100 : -1, -1, "Weapons", pick, false, designing_ ? go(Panel::Weapons) : none},
        {98, kSameRow, -1, -1, lab_mass(m.weapons_mass), kNormal, false, none},
        {20, kNextRow, designing_ ? 100 : -1, -1, "Ammo", pick, false, designing_ ? go(Panel::Weapons) : none},
        {98, kSameRow, -1, -1, lab_mass(m.ammo_mass), kNormal, false, none},
        {20, kNextRow, designing_ ? 100 : -1, -1, "Equipment", pick, false, designing_ ? go(Panel::Equipment) : none},
        {98, kSameRow, -1, -1, lab_mass(m.equipment_mass), kNormal, false, none},
        {20, kGap, -1, -1, "Used Mass", kNormal, false, none},
        {98, kSameRow, -1, -1, lab_mass(m.used_mass), m.used_mass > m.max_mass ? over : kNormal, false, none},
        {20, kNextRow, -1, -1, "Max Mass", kNormal, false, none}, {98, kSameRow, -1, -1, lab_mass(m.max_mass), kNormal, false, none},
    };
    if (designing_) {
        e.push_back({20, kGap, -1, -1, "Assign Criticals", kHighlight, false, go(Panel::Criticals)});
        return e;
    }
    e.push_back({444, 64, -1, -1, "WEAPONS AND AMMO", kNormal, false, none});
    for (std::size_t i = 0; i < 10; ++i) { // The weapons list (FUN_10013418 clicks even here)
        const auto id = m.weapons[i];
        e.push_back({444, i == 0 ? kGap : kNextRow, 130, -1, lab_weapon_line(m, id),
            id != -1 && id == m.selected_weapon ? kHighlight : kNormal, false, [self, i](bool twice) {
                const auto id = self->mech_.weapons[i];
                if (id < 0) return;
                if (self->mech_.select_weapon(id) && twice) self->mech_.remove_weapon();
            }});
    }
    return e;
}

std::vector<ShellMechLab::Entry> ShellMechLab::sub_entries() const {
    std::vector<Entry> e;
    if (!designing_) return e;
    const auto& m = mech_;
    auto* self = const_cast<ShellMechLab*>(this);
    const auto none = std::function<void(bool)>{};
    const auto act = [self](void (MechLabMech::*f)()) {
        return [self, f](bool) {
            if (f == &MechLabMech::next_section) self->sounds_.push_back({0x50, 0x28}); // FUN_100134f5
            (self->mech_.*f)();
        };
    };
    const auto label = [&](int x, std::uint32_t y, std::string text) { e.push_back({x, y, -1, -1, std::move(text), kNormal, false, none}); };
    const auto button = [&](int x, std::uint32_t y, int w, std::string text, std::function<void(bool)> f) {
        e.push_back({x, y, w, -1, std::move(text), kHighlight, false, std::move(f)});
    };
    const auto diagram = [&] {
        for (std::int32_t s = 0; s < 8; ++s) {
            const auto& r = kDiagram[static_cast<std::size_t>(s)];
            e.push_back({r[0], static_cast<std::uint32_t>(r[1]), r[2], r[3], std::nullopt, kNormal, false,
                [self, s](bool) { // FUN_10013537: 0x50 at volume 40
                    self->sounds_.push_back({0x50, 0x28});
                    self->mech_.section = s;
                }});
        }
    };
    switch (sub_) {
    case Panel::Engine: // 0x10082478
        label(444, 64, "ENGINE");
        label(444, kGap, "Rating");
        label(544, kSameRow, m.engine >= 10000 ? lab_format("%dXL", m.rating) : lab_format("%d", m.rating));
        label(444, kNextRow, "Type");
        button(544, kSameRow, 50, m.engine >= 10000 ? "XL" : "Std", act(&MechLabMech::toggle_engine_type));
        label(444, kNextRow, "Manufactur");
        if (const auto* engine = mechlab_engine(m.engine % 10000)) label(544, kSameRow, engine->maker);
        label(444, kNextRow, "Mass");
        label(544, kSameRow, lab_mass(m.engine_mass));
        label(444, kNextRow, "Walking Speed");
        label(544, kSameRow, lab_format("%1.1f kph", m.walk * 10.8));
        label(444, kNextRow, "Running Speed");
        label(544, kSameRow, lab_format("%1.1f kph", m.run * 10.8));
        button(444, kGap, -1, "FASTER", act(&MechLabMech::faster));
        button(444, kNextRow, -1, "SLOWER", act(&MechLabMech::slower));
        break;
    case Panel::HeatSinks: // 0x10082798
        label(444, 64, "HEAT SINKS");
        label(444, kGap, "Count");
        label(544, kSameRow, m.heat_sink_kind == 1 ? lab_format("%d", m.heat_sinks())
            : lab_format("%d (%d)", m.heat_sinks(), m.heat_sinks() * 2));
        label(444, kNextRow, "Type");
        button(544, kSameRow, 50, m.heat_sink_kind == 1 ? "Single" : "Double", act(&MechLabMech::toggle_heat_sink_type));
        label(444, kNextRow, "Mass");
        label(544, kSameRow, lab_mass(m.heat_sink_mass));
        button(444, kGap, -1, "ADD", act(&MechLabMech::add_heat_sink));
        button(444, kNextRow, -1, "DELETE", act(&MechLabMech::remove_heat_sink));
        break;
    case Panel::JumpJets: // 0x100829a0
        label(444, 64, "JUMP JETS");
        label(444, kGap, "Count");
        label(544, kSameRow, lab_format("%d", m.jump_jets));
        label(444, kNextRow, "Mass");
        label(544, kSameRow, lab_mass(m.jump_jet_mass));
        button(444, kGap, -1, "ADD", act(&MechLabMech::add_jump_jet));
        button(444, kNextRow, -1, "DELETE", act(&MechLabMech::remove_jump_jet));
        break;
    case Panel::Internal: { // 0x10082c08
        label(444, 64, "INTERNAL STRUCTURE");
        label(444, kGap, "Type");
        button(544, kSameRow, 50, m.endo_steel ? "Endo-S" : "Std", act(&MechLabMech::toggle_endo_steel));
        label(444, kNextRow, "Mass");
        label(544, kSameRow, lab_mass(m.internal_mass));
        static constexpr std::array<const char*, 8> kNames{"Head", "Right Torso", "Center Torso", "Left Torso",
            "Right Arm", "Left Arm", "Right Leg", "Left Leg"};
        for (std::size_t s = 0; s < 8; ++s) {
            label(444, s == 0 ? kGap : kNextRow, kNames[s]);
            label(544, kSameRow, lab_format("%d", m.sections[s].internal));
        }
        break;
    }
    case Panel::Armor: { // 0x10083088
        e.push_back({0, 0, -1, -1, std::nullopt, kNormal, false, none}); // FUN_1001113c: the diagram highlight
        label(444, 64, "ARMOR");
        label(444, kGap, "Factor");
        label(544, kSameRow, lab_format("%d", m.armor_points));
        label(444, kNextRow, "Allocated");
        label(544, kSameRow, lab_format("%d", m.armor_allocated));
        label(444, kNextRow, "Mass");
        label(544, kSameRow, lab_mass(m.armor_mass));
        label(444, kNextRow, "Type");
        button(544, kSameRow, 100, m.ferro_fibrous ? "Ferro-F" : "Std", act(&MechLabMech::toggle_ferro_fibrous));
        button(444, kGap, -1, "ADD", act(&MechLabMech::add_armor));
        button(444, kNextRow, -1, "DELETE", act(&MechLabMech::remove_armor));
        const auto s = static_cast<std::size_t>(std::clamp(m.section, 0, 7));
        if (m.section != -1)
            button(444, 0x80000033u, 100, lab_format("%s (%d)", mechlab_section_name(m.section), m.sections[s].max_armor),
                act(&MechLabMech::next_section));
        else e.push_back({444, 0x80000033u, 100, -1, std::nullopt, kHighlight, false, act(&MechLabMech::next_section)});
        label(554, kSameRow, lab_format("~%d", m.sections[s].front));
        label(584, kSameRow, m.sections[s].rear < 0 ? std::string("~--") : lab_format("~%d", m.sections[s].rear));
        button(551, 168, -1, "\x01", act(&MechLabMech::front_up));
        button(581, kSameRow, -1, "\x01", act(&MechLabMech::rear_up));
        button(551, 202, -1, "\x02", act(&MechLabMech::front_down));
        button(581, kSameRow, -1, "\x02", act(&MechLabMech::rear_down));
        label(224, 64, "ARMOR ALLOCATION");
        for (std::size_t i = 0; i < 8; ++i) {
            label(224, i == 0 ? kGap : kNextRow, lab_format("%s (%d)", mechlab_section_name(static_cast<std::int32_t>(i)),
                m.sections[i].max_armor));
            label(344, kSameRow, m.sections[i].rear < 0 ? lab_format("~%d", m.sections[i].front)
                : lab_format("~%d/%d", m.sections[i].front, m.sections[i].rear));
        }
        diagram();
        break;
    }
    case Panel::Weapons: { // 0x10083c18
        label(224, 64, "WEAPONS AND AMMO");
        for (std::size_t i = 0; i < 10; ++i) {
            const auto id = m.weapons[i];
            e.push_back({224, i == 0 ? kGap : kNextRow, 130, -1, lab_weapon_line(m, id),
                id != -1 && id == m.selected_weapon ? kHighlight : kNormal, false, [self, i](bool twice) {
                    const auto id = self->mech_.weapons[i];
                    if (id < 0) return;
                    if (self->mech_.select_weapon(id) && twice) self->mech_.remove_weapon();
                }});
        }
        button(224, kGap, -1, "ADD WEAPON", act(&MechLabMech::add_weapon));
        button(324, kSameRow, -1, "ADD AMMO", act(&MechLabMech::add_ammo));
        button(224, kNextRow, -1, "DELETE WEAPON", act(&MechLabMech::remove_weapon));
        button(324, kSameRow, -1, "DELETE AMMO", act(&MechLabMech::remove_ammo));
        label(224, kGap, "WEAPON INFO");
        // FUN_10011d0e: nothing until a weapon or type is chosen.
        const auto b = m.selected_weapon;
        const auto* w = b >= 0 ? mechlab_weapon(b / 100) : nullptr;
        const auto info = [&](int x, std::uint32_t y, std::string text) {
            e.push_back({x, y, -1, -1, w ? std::optional<std::string>(std::move(text)) : std::nullopt, kNormal, false, none});
        };
        label(224, kGap, "Type");
        info(264, kSameRow, w ? (b % 100 == 0 ? std::string(w->name) : lab_format("%s #%d", w->name, b % 100)) : "");
        label(224, kGap, "Heat");
        info(274, kSameRow, w ? lab_format("%d", w->heat) : "");
        label(324, kSameRow, "Mass");
        info(374, kSameRow, !w ? "" : w->mass % 10 != 0 ? lab_format("%d.%d%dT", w->mass / 100, w->mass / 10 % 10, w->mass % 10)
            : w->mass % 100 != 0 ? lab_format("%d.%dT", w->mass / 100, w->mass / 10 % 10) : lab_format("%dT", w->mass / 100));
        label(224, kNextRow, "Damage");
        info(274, kSameRow, !w ? "" : w->damage == 0 ? "-" : w->damage < 0 ? lab_format("%d/missile", -w->damage)
            : lab_format("%d", w->damage));
        label(324, kSameRow, "Crit");
        info(374, kSameRow, w ? lab_format("%d", w->criticals) : "");
        label(224, kNextRow, "Range");
        info(274, kSameRow, !w ? "" : w->range == -1 ? "-" : lab_format("%d", w->range));
        label(324, kSameRow, "Ammo");
        info(374, kSameRow, !w ? "" : w->rounds_per_ton == 0 ? "-" : lab_format("%d", w->rounds_per_ton));
        label(444, 64, "WEAPONS TABLE");
        // The table's order: lasers, autocannon and the rest, missiles.
        static constexpr std::array<std::int32_t, 27> kOrder{0x16, 0x17, 0x18, 0x15, 0x19, 0x1a, 0x1b, 0xb, 0xc, 0xd, 0xe,
            0xf, 0xa, 0x10, 0x11, 0x12, 0x13, 6, 5, 4, 9, 8, 7, 3, 2, 1, 0};
        for (std::size_t i = 0; i < kOrder.size(); ++i) {
            const auto type = kOrder[i];
            e.push_back({444, i == 0 || i == 7 || i == 17 ? kGap : kNextRow, -1, -1, std::string(mechlab_weapon(type)->name),
                type * 100 == m.selected_weapon ? kHighlight : kNormal, false, [self, type](bool twice) {
                    // FUN_10013484: a second (double) click on the chosen type adds one.
                    if (type * 100 == self->mech_.selected_weapon) { if (twice) self->mech_.add_weapon(); }
                    else self->mech_.selected_weapon = type * 100;
                }});
        }
        break;
    }
    case Panel::Equipment: { // 0x10083878
        label(444, 64, "EQUIPMENT");
        label(444, kGap, "Yes");
        label(474, kSameRow, "CASE");
        static constexpr std::array<std::pair<std::int32_t, const char*>, 5> kRows{{{0x1388, "MASC"},
            {0x1519, "Right Lower Arm Actuator"}, {0x154b, "Right Hand Actuator"}, {0x151a, "Left Lower Arm Actuator"},
            {0x154c, "Left Hand Actuator"}}};
        const std::array<bool, 5> flags{m.masc, m.right_lower_arm, m.right_hand, m.left_lower_arm, m.left_hand};
        for (std::size_t i = 0; i < kRows.size(); ++i) {
            const auto item = kRows[i].first;
            button(444, kNextRow, 100, flags[i] ? "Yes" : "No", [self, item](bool) { self->mech_.toggle_equipment(item); });
            label(474, kSameRow, kRows[i].second);
        }
        break;
    }
    case Panel::Criticals: { // 0x10084670
        e.push_back({0, 0, -1, -1, std::nullopt, kNormal, false, none});
        e.push_back({224, 64, 100, -1, m.section == -1 ? std::nullopt : std::optional<std::string>(mechlab_section_name(m.section)),
            kHighlight, false, act(&MechLabMech::next_section)});
        for (std::int32_t i = 0; i < 12; ++i) {
            std::optional<std::string> text;
            if (m.section != -1) {
                const auto raw = m.criticals[static_cast<std::size_t>(m.section)][static_cast<std::size_t>(i)];
                if (raw != -1) {
                    const auto v = raw & 0x7fffffff;
                    text = v == 0 ? std::string("-") : lab_item(v);
                }
            }
            e.push_back({224, i == 0 ? 0x80000015u : kNextRow, 100, -1, text, kNormal, false, [self, i](bool) {
                if (!self->mech_.unassign_slot(i)) self->pending_notice_ = "Selected critical|can not be removed.#Ok";
            }});
        }
        label(444, 64, "UNASSIGNED CRITICALS");
        for (std::int32_t i = 0; i < 34; ++i) {
            const auto& u = m.unassigned[static_cast<std::size_t>(i)];
            std::optional<std::string> text;
            if (m.section != -1 && u.item != -1 && u.item != 0 && u.criticals != 0) {
                if (u.item < 5000 || u.item >= 10000) text = lab_item(u.item) + lab_format(" (%d)", u.criticals);
                else text = lab_format("%s (%d)", mechlab_item_name(u.item) ? mechlab_item_name(u.item) : "?", u.criticals);
            }
            e.push_back({444, i == 0 ? kGap : kNextRow, 100, -1, text, kNormal, false, [self, i](bool) {
                const auto outcome = self->mech_.assign(i);
                if (outcome == "jump") self->pending_notice_ = "Jump Jets may only|be assigned to torso|or leg sections.#Ok";
                else if (outcome == "full") self->pending_notice_ = "Insufficient criticals|for item placement.#Ok";
            }});
        }
        e.push_back({444, kNextRow, 100, -1, m.unassigned[34].item >= 1 ? std::optional<std::string>("More...") : std::nullopt,
            kNormal, false, none});
        diagram();
        break;
    }
    }
    return e;
}

std::vector<ShellMechLab::Text> ShellMechLab::layout(const std::vector<Entry>& entries) const {
    std::vector<Text> out;
    int previous_y = 0, previous_h = 0;
    for (const auto& e : entries) { // FUN_1000fe1d
        int y = static_cast<int>(e.y);
        if (e.y & 0x80000000u) y = static_cast<int>((e.y & 0xff0) >> 4) * previous_h + static_cast<int>(e.y & 0xf) + previous_y;
        const auto& font = e.title ? title_font_ : text_font_;
        int w = e.w, h = e.h;
        if (e.text) {
            if (w == -1) w = shell_text_width(font, *e.text);
            if (h == -1) h = static_cast<int>(font.point_height);
        }
        if (w == -1) w = 0;
        if (h == -1) h = previous_h;
        previous_y = y;
        previous_h = h;
        out.push_back({e.x, y, w, h, e.text.value_or(""), e.colour, e.title, static_cast<bool>(e.click)});
    }
    return out;
}

std::vector<ShellMechLab::Text> ShellMechLab::panel() const {
    auto out = layout(main_entries());
    const auto sub = layout(sub_entries());
    out.insert(out.end(), sub.begin(), sub.end());
    return out;
}

void ShellMechLab::open_panel(Panel panel) {
    sub_ = panel;
    for (std::size_t i = 10; i <= 13; ++i)
        if (slots_[i]) slots_[i]->set_flags(0x20, 0x20);
    if (slots_[14]) slots_[14]->show();
    const auto show = [&](std::size_t i) { if (slots_[i]) slots_[i]->show(); };
    const auto hide14 = [&] { if (slots_[14]) slots_[14]->set_flags(0x20, 0x20); };
    if (panel == Panel::Armor) { show(10); show(12); hide14(); }                        // FUN_10012923
    if (panel == Panel::Weapons) { mech_.selected_weapon = -1; show(11); show(13); hide14(); } // FUN_100128db
    if (panel == Panel::Criticals) { show(10); show(11); show(12); hide14(); }         // FUN_10012961
}

ShellMechLab::Result ShellMechLab::click(int x, int y, bool double_click) {
    Result out;
    if (editing_) { type('\r'); return out; }   // FUN_10016ea1 ends on a click.
    // FUN_10013b5b over the main panel, then the design's sub-panel.
    const auto hit = [&](const std::vector<Entry>& entries) -> std::function<void(bool)> {
        const auto texts = layout(entries);
        for (std::size_t i = 0; i < entries.size(); ++i) {
            const auto& t = texts[i];
            if (entries[i].click && x >= t.x && x < t.x + t.w && y >= t.y && y < t.y + t.h) return entries[i].click;
        }
        return {};
    };
    if (auto f = hit(main_entries())) f(double_click);
    else if (auto g = hit(sub_entries())) g(double_click);
    if (!pending_notice_.empty()) { out.notice = pending_notice_; pending_notice_.clear(); }
    int hotspot = -1;
    for (std::size_t i = 0; i < hotspots_.size(); ++i) {
        const auto& h = hotspots_[i];
        if (enabled_[i] && x >= h.x1 && x <= h.x2 && y >= h.y1 && y <= h.y2) hotspot = static_cast<int>(i);
    }
    const auto assign = [&] { // FUN_10005687(-1, variant): 0 when the slot's KDMT refuses it.
        return stars_.member(-1, variant_name().c_str(), nullptr) != 0;
    };
    static constexpr const char* kTooHeavy = "'Mech exceeds|Keshik Defined Maximum Tonnage (KDMT)|for mission.#Ok";
    switch (hotspot) {
    case 0: out.message = 0x411; break;
    case 1: // STAR CONFIG: a starmate's 'Mech is taken first.
        sounds_.push_back({0x66, 0x32});
        if (!starmate_) out.message = 0x413;
        else if (!assign()) out.notice = kTooHeavy;      // 0x10086c80
        else out.message = 0x413;
        break;
    case 2: case 3: // NEXT / PREV CHASSIS (FUN_10015225 / FUN_1001526a): variant 0 of the next.
        chassis_ += hotspot == 2 ? 1 : -1;
        if (chassis_ >= chassis_count_) chassis_ = 0;
        if (chassis_ < 0) chassis_ = chassis_count_ - 1;
        variant_ = 0;
        chassis_sound();
        load();
        enabled_[6] = chassis_ < 0xf && !starmate_;
        enabled_[10] = false;
        break;
    case 4: case 5: // NEXT / PREV VARIANT
        sounds_.push_back({0x65, 0x32});
        step_variant(hotspot == 4 ? 1 : -1);
        enabled_[10] = variant_ >= 100;
        break;
    case 6: { // CUSTOMIZE: a free user slot is needed.
        std::int32_t slot = 100;
        while (slot < 200 && !variants_[static_cast<std::size_t>(slot)].empty()) ++slot;
        if (slot >= 200) { out.notice = "Error: Too many mechs|of this variant to save.#Ok"; break; } // 0x10086cf8
        mech_.variant = lab_format("User Variant #%d", slot - 99);  // 0x10086d2c
        if (slots_[0]) slots_[0]->set_flags(1, 1);
        slots_[0x10].reset();                     // FUN_100150d1
        designing_ = true;
        sub_ = Panel::Engine;
        for (const int i : {0, 1, 2, 3, 4, 5, 6, 7, 10}) enabled_[static_cast<std::size_t>(i)] = false;
        enabled_[8] = enabled_[9] = true;
        break;
    }
    case 7: // ACCEPT MECH: back to the caller with the variant in the star.
        if (!assign()) out.notice = kTooHeavy;           // 0x10086d40
        else out.message = caller_;
        break;
    case 8: { // SAVE (FUN_1001548c): a refusal stays in the design.
        const auto notice = save();
        if (!notice.empty()) out.notice = notice;
        if (notice.empty() || notice.starts_with("Error")) leave_design();
        break;
    }
    case 9: leave_design(); break;                       // ABORT
    case 10: // DELETE (user variants only)
        out.notice = "Delete this 'Mech?|Are you sure?#Yes|No"; // 0x10086cc4
        out.confirm_delete = true;
        break;
    default: break;
    }
    out.sounds = take_sounds();
    return out;
}

std::string ShellMechLab::save() {
    if (mech_.unassigned[0].item != -1) return "Invalid 'Mech specification:|Unassigned criticals detected.#Ok";
    if (mech_.max_mass < mech_.used_mass)
        return "Invalid 'Mech specification:|Chassis can not support|current mass.#Ok";
    std::int32_t slot = 100;
    while (slot < 200 && !variants_[static_cast<std::size_t>(slot)].empty()) ++slot;
    if (slot >= 200) return "Error: Too many mechs|of this variant to save.#Ok";
    const auto* chassis = shell_chassis(chassis_);
    const auto name = lab_format("%s%02dusr", chassis ? chassis->prefix : "", slot - 100);  // "%s%02dusr.mek"
    variants_[static_cast<std::size_t>(slot)] = name;
    // FUN_10013cdf: mek\\ is made when missing.
    std::error_code error;
    std::filesystem::create_directories(user_directory_ / "mek", error);
    const auto bytes = encode_mechlab_mech(mech_);
    std::ofstream file(user_directory_ / "mek" / (name + ".mek"), std::ios::binary);
    if (!file || !file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())))
        return "Error saving 'Mech.#Ok";
    variant_ = slot;
    return {};
}

void ShellMechLab::leave_design() {
    for (std::size_t i = 10; i <= 13; ++i)
        if (slots_[i]) slots_[i]->set_flags(0x20, 0x20);
    if (slots_[14]) slots_[14]->show();
    designing_ = false;
    editing_ = false;
    load();                                       // FUN_10014ffa
    if (slots_[0]) slots_[0]->set_flags(1, 0);
    for (const int i : {0, 1, 2, 3, 4, 5, 6, 7}) enabled_[static_cast<std::size_t>(i)] = true;
    enabled_[8] = enabled_[9] = false;
    enabled_[10] = variant_ >= 100;
}

void ShellMechLab::type(char c) {
    if (!editing_) return;
    if (c == '\r' || c == '\x1b') { editing_ = false; mech_.variant = entry_; return; }
    if (c == '\b') { if (!entry_.empty()) entry_.pop_back(); return; }
    if (static_cast<unsigned char>(c) < 0x20 || static_cast<unsigned char>(c) >= 0x80 || c == '~' || entry_.size() >= 0x1c) return;
    if (shell_text_width(text_font_, std::string(1, c)) == 0) return;
    if (shell_text_width(text_font_, entry_ + c + "_") >= 130) return;
    entry_ += c;
}

ShellCanvas ShellMechLab::render(int mouse_x, int mouse_y) const {
    ShellCanvas canvas;
    canvas.pixels = background_.pixels;
    canvas.palette = background_.palette;
    draw_slots(canvas, slots_);
    for (const auto& t : panel()) {
        if (t.text.empty()) continue;
        auto remap = identity_remap();
        remap[1] = t.colour;
        draw_shell_text(canvas, t.title_font ? title_font_ : text_font_, t.x, t.y, t.text, remap);
    }
    const auto remap = shell_hotspot_remap();
    int hovered = -1;
    for (std::size_t i = 0; i < hotspots_.size(); ++i) {
        const auto& h = hotspots_[i];
        if (!enabled_[i]) continue;
        if (h.label.front() == '<') draw_shell_text(canvas, label_font_, h.label_x, h.label_y, h.label.substr(1), remap);
        if (mouse_x >= h.x1 && mouse_x <= h.x2 && mouse_y >= h.y1 && mouse_y <= h.y2) hovered = static_cast<int>(i);
    }
    if (hovered >= 0 && hotspots_[static_cast<std::size_t>(hovered)].label.front() != '<') {
        const auto& h = hotspots_[static_cast<std::size_t>(hovered)];
        draw_shell_text(canvas, label_font_, h.label_x, h.label_y, h.label, remap);
    }
    return canvas;
}


namespace {

// 0x100877b0, the Trials' worlds (a null ends the list).
constexpr std::array<const char*, 10> kTrials{"jackscn1", "chedscn1", "edamscn1", "provscn1", "goudscn1", "colbscn1",
    "goatscn1", "whizscn1", "ricoscn1", "swisscn1"};
// 0x10087818: the clan pictures each side cycles through.
constexpr std::array<const char*, 6> kClanPictures{"wiawolf", "wiajf", "wiaghost", "wiasmoke", "wianova", "wiasteel"};
constexpr std::array<const char*, 6> kFormationNames{"Echelon Left", "Echelon Right", "Line Abreast", "Line Astern",
    "V-Form", "Wedge"};

// FUN_10019c02: the Trials' chassis count by the player's pilot.
std::int32_t trials_chassis_count(const ShellStars& stars) {
    const auto& pilot = stars.stars[0].members[0].pilot;
    const std::string name(pilot.data(), strnlen(pilot.data(), pilot.size()));
    return name == "Enzo" ? 0x12 : name == "Hobbes" ? 0x11 : name == "Calvin" ? 0x10 : 0xf;
}

// FUN_1000591c on a star: its member's chassis, or -1 past the slots or members.
std::int32_t member_chassis_of(const ShellStarRecord& star, std::int32_t member) {
    return member < star.slots && member < star.count && member < 3 ? star.members[static_cast<std::size_t>(member)].chassis : -1;
}

} // namespace

ShellTrials::ShellTrials(const MPackDatabase& database, const std::filesystem::path& directory, const Project& project,
    ShellStars& stars, std::int32_t& trial, std::uint32_t arrived_from)
    : directory_(directory), project_(project), stars_(stars), trial_(trial),
      background_(decode_pcx(database.unpack(9))), text_font_(parse_vfx_font(database.raw(0x20))),
      label_font_(parse_vfx_font(database.raw(0x1c))) {
    chassis_count_ = trials_chassis_count(stars_);
    // 0x10077ff8: 25 hotspots, none labelled but EXIT.
    hotspots_ = {{209, 371, 420, 452, 0, 0, ""}, {50, 445, 149, 469, 100, 450, "<~EXIT"}, {238, 67, 400, 102, 239, 69, ""},
        {13, 124, 103, 137, 29, 126, ""}, {13, 138, 103, 151, 29, 140, ""}, {13, 152, 103, 165, 29, 154, ""},
        {13, 181, 103, 194, 29, 183, ""}, {4, 124, 12, 137, 29, 126, ""}, {4, 138, 12, 151, 29, 140, ""},
        {4, 152, 12, 165, 29, 154, ""}, {4, 181, 12, 194, 29, 183, ""}, {13, 205, 160, 352, 0, 0, ""},
        {134, 122, 172, 166, 0, 0, ""}, {134, 168, 172, 200, 0, 0, ""}, {481, 249, 572, 262, 498, 251, ""},
        {481, 263, 572, 276, 498, 265, ""}, {481, 277, 572, 290, 498, 279, ""}, {481, 306, 572, 319, 498, 308, ""},
        {472, 249, 480, 262, 498, 251, ""}, {472, 263, 480, 276, 498, 265, ""}, {472, 277, 480, 290, 498, 279, ""},
        {472, 306, 480, 319, 498, 308, ""}, {482, 330, 629, 477, 0, 0, ""}, {583, 247, 621, 291, 0, 0, ""},
        {583, 293, 621, 325, 0, 0, ""}};
    if (arrived_from == 0x40e) trial_ = 0;        // From the main menu: the first Trial
    if (trial_ < 0 || trial_ >= static_cast<std::int32_t>(kTrials.size())) trial_ = 0;
    load_trial(arrived_from == 0x40e);
    slots_[1] = open_slot(directory_, kClanPictures[0], 0xd, 0xcd, 6);
    slots_[2] = open_slot(directory_, kClanPictures[1], 0x1e3, 0x149, 6);
    slots_[0x10] = open_slot(directory_, "wialanch", 0xd1, 0x173, 0x24);
    stars_.set(0, -1, -1, -1, -1);
}

void ShellTrials::load_trial(bool load_stars) {
    mission_ = kTrials[static_cast<std::size_t>(trial_)];
    if (const auto briefing = load_shell_briefing(project_, mission_)) {
        briefing_ = *briefing;
        apply_shell_briefing(stars_, briefing_, load_stars);
        // The planet zooms in (aplanNN, 0x42), then aplanNNc loops (FUN_1001a102).
        planet_ = briefing_.planet - 1;
        if (planet_ < 0 || planet_ > 0xb) planet_ = 0;
        char name[32];
        std::snprintf(name, sizeof name, "aplan%02d", planet_ + 1);
        slots_[0] = open_slot(directory_, name, 0x19e, 10, 0x42);
    } else briefing_ = {};
    refresh_names();
}

void ShellTrials::refresh_names() {
    for (std::size_t star = 0; star < 2; ++star)
        for (std::size_t member = 0; member < 3; ++member)
            chassis_[star][member] = member_chassis_of(stars_.stars[star], static_cast<std::int32_t>(member));
}

void ShellTrials::cycle(std::size_t star, std::size_t member, int direction) {
    auto c = chassis_[star][member];
    // A guard: a chassis id outside the table (from a resumed mw2prm.cfg) starts from empty.
    if (c < -1 || c >= chassis_count_) c = -1;
    const auto prefix = [](std::int32_t id) {
        const auto* chassis = shell_chassis(id);
        return chassis ? std::string(chassis->prefix) : std::string();
    };
    // Until FUN_10005687 takes it (a chassis over the slot's tonnage is refused).
    for (int guard = 0; guard < 64; ++guard) {
        std::string name;
        if (direction > 0) {
            if (++c < chassis_count_) name = prefix(c);
            else c = -1;
        } else {
            if (--c == -2) c = chassis_count_ - 1;
            if (c >= 0) name = prefix(c);
        }
        stars_.set(static_cast<std::int32_t>(star), -1, -1, -1, -1);
        if (stars_.member(static_cast<std::int32_t>(member), name.c_str(), nullptr) != 0) break;
    }
    chassis_[star][member] = member_chassis_of(stars_.stars[star], static_cast<std::int32_t>(member));
    stars_.set(0, -1, -1, -1, -1);
}

ShellTrials::Result ShellTrials::click(int x, int y) {
    Result out;
    switch (shell_hotspot_at(hotspots_, x, y)) {
    case 0: // LAUNCH
        if (slots_[0x10]) slots_[0x10]->show();
        out.clans = clans_;
        out.message = 0x410;
        break;
    case 1: out.message = 0x40e; break;           // EXIT
    case 2: // The next Trial, its stars loaded.
        if (++trial_ >= static_cast<std::int32_t>(kTrials.size())) trial_ = 0;
        load_trial(true);
        stars_.set(0, -1, -1, -1, -1);
        break;
    case 3: case 4: case 5: cycle(0, static_cast<std::size_t>(shell_hotspot_at(hotspots_, x, y) - 3), 1); break;
    case 7: case 8: case 9: cycle(0, static_cast<std::size_t>(shell_hotspot_at(hotspots_, x, y) - 7), -1); break;
    case 14: case 15: case 16: cycle(1, static_cast<std::size_t>(shell_hotspot_at(hotspots_, x, y) - 14), 1); break;
    case 18: case 19: case 20: cycle(1, static_cast<std::size_t>(shell_hotspot_at(hotspots_, x, y) - 18), -1); break;
    case 6: case 10: case 17: case 21: { // Formations
        const int hit = shell_hotspot_at(hotspots_, x, y);
        const auto star = hit == 6 || hit == 10 ? 0 : 1;
        auto f = stars_.stars[static_cast<std::size_t>(star)].field_00 + (hit == 6 || hit == 17 ? 1 : -1);
        if (f > 5) f = 0;
        if (f < 0) f = 5;
        stars_.set(star, f, -1, -1, -1);
        stars_.set(0, -1, -1, -1, -1);
        break;
    }
    case 11: case 22: { // The clan pictures (and camouflage), never both sides the same.
        const auto side = shell_hotspot_at(hotspots_, x, y) == 11 ? 0u : 1u;
        auto& pick = clans_[side];
        if (++pick > 5) pick = 0;
        if (pick == clans_[1 - side]) ++pick;
        if (pick > 5) pick = 0;
        slots_[side + 1] = side == 0 ? open_slot(directory_, kClanPictures[static_cast<std::size_t>(pick)], 0xd, 0xcd, 6)
                                     : open_slot(directory_, kClanPictures[static_cast<std::size_t>(pick)], 0x1e3, 0x149, 6);
        break;
    }
    case 12: case 23: // The mech lab for that star.
        stars_.set(shell_hotspot_at(hotspots_, x, y) == 12 ? 0 : 1, -1, -1, -1, -1);
        out.message = 0x40f;
        break;
    case 13: case 24: // Its star configuration.
        stars_.set(shell_hotspot_at(hotspots_, x, y) == 13 ? 0 : 1, -1, -1, -1, -1);
        out.message = 0x413;
        break;
    default: break;
    }
    return out;
}

void ShellTrials::advance(double ms) {
    for (auto& slot : slots_)
        if (slot) slot->advance(ms);
    if (!slots_[0] || !slots_[0]->active()) { // FUN_10008821(0): the planet's loop
        char name[32];
        std::snprintf(name, sizeof name, "aplan%02dc", planet_ + 1);
        slots_[0] = open_slot(directory_, name, 0x19e, 10, 0x4a);
    }
}

ShellCanvas ShellTrials::render(int, int) const {
    ShellCanvas canvas;
    canvas.pixels = background_.pixels;
    canvas.palette = background_.palette;
    draw_slots(canvas, slots_);
    auto remap = identity_remap();                // 0x1005f040: glyph 1 to palette 0x22
    remap[0] = 0xff;
    remap[1] = 0x22;
    for (std::size_t i = 0; i < 3; ++i)            // The briefing's lines (FUN_10019737)
        draw_shell_text(canvas, text_font_, 0xef, 0x45 + static_cast<int>(i) * 12, briefing_.lines[i], remap);
    for (std::size_t star = 0; star < 2; ++star) {
        for (std::size_t m = 0; m < 3; ++m) {    // FUN_10019a2b at the member hotspots' label corners
            const auto& h = hotspots_[(star == 0 ? 3 : 14) + m];
            const auto* chassis = shell_chassis(chassis_[star][m]);
            draw_shell_text(canvas, text_font_, h.label_x, h.label_y, chassis ? chassis->name : "[none]", remap);
        }
        const auto& h = hotspots_[star == 0 ? 6 : 17]; // FUN_10019ad3
        draw_shell_text(canvas, text_font_, h.label_x, h.label_y,
            kFormationNames[static_cast<std::size_t>(std::clamp(stars_.stars[star].field_00, 0, 5))], remap);
    }
    draw_shell_text(canvas, label_font_, hotspots_[1].label_x, hotspots_[1].label_y, "~EXIT", shell_hotspot_remap());
    return canvas;
}

ShellTraining::ShellTraining(const MPackDatabase& database, const std::filesystem::path& directory, std::int32_t mode)
    : directory_(directory), mode_(mode), background_(decode_pcx(database.unpack(mode == 1 ? 20 : 13))), // 0x10078e48
      font_(parse_vfx_font(database.raw(0x1c))) {
    // 0x100767f0 / 0x10077530: CLAN HALL and the six courses (FUN_10003b60 builds one at first).
    hotspots_ = {{5, 149, 57, 440, 18, 203, "CLAN HALL"}, {450, 13, 629, 37, 540, 18, "<~NAV COMPUTER"},
        {450, 38, 629, 62, 540, 43, "<~MECH HANDLING"}, {450, 63, 629, 87, 540, 68, "<~WEAPONS USAGE"},
        {450, 88, 629, 112, 540, 93, "<~HUNTING"}, {450, 113, 629, 137, 540, 118, "<~INSPECTION"},
        {450, 138, 629, 162, 540, 143, "<~TRIAL"}};
    slots_[0] = open_slot(directory_, mode == 1 ? "ajftrnwn" : "awotrnwn", mode == 1 ? 0x1a0 : 0x1c5, 0, 0x42);
    slots_[3] = open_slot(directory_, mode == 1 ? "ajftrnwa" : "awotrnwa", 0x48, 0xe0, 2);
}

ShellTraining::Result ShellTraining::click(int x, int y) {
    Result out;
    if (door_) return out;
    std::vector<ShellHotspot> live(hotspots_.begin(), hotspots_.begin() + (courses_open_ ? 7 : 1));
    const auto hit = shell_hotspot_at(live, x, y);
    if (hit == 0) out.message = 0x407;
    else if (hit > 0) { // 0x10078c88[mode][hit - 1], then the door.
        char name[16];
        std::snprintf(name, sizeof name, mode_ == 1 ? "tnj%dSCN1" : "tnw%dSCN1", hit);
        mission_ = name;
        out.mission = mission_;
        slots_[0x10] = open_slot(directory_, mode_ == 1 ? "ajftrndr" : "awotrndr", mode_ == 1 ? 0x21c : 0x230, 0xa8, 2);
        door_ = true;
        if (!slots_[0x10]) { door_ = false; out.message = 0x410; } // FUN_10009178 failed: -1 is already "ended"
    }
    return out;
}

ShellTraining::Result ShellTraining::advance(double ms) {
    Result out;
    for (auto& slot : slots_)
        if (slot) slot->advance(ms);
    if (!courses_open_ && (!slots_[0] || !slots_[0]->active())) courses_open_ = true;
    // The idle clip, alternating; the countdown runs a tick at a time while slot 3 is idle
    // and restarts at 20000.
    for (tick_clock_ += ms; tick_clock_ >= kShellTickMs; tick_clock_ -= kShellTickMs) {
        if (slots_[3] && slots_[3]->active()) continue;
        if (countdown_ == 0) {
            slots_[3] = open_slot(directory_, mode_ == 1 ? (alternate_ ? "ajftrnwa" : "ajftrnwb")
                                                          : (alternate_ ? "awotrnwa" : "awotrnwb"), 0x48, 0xe0, 2);
            alternate_ = !alternate_;
        }
        if (--countdown_ < 0) countdown_ = 20000;
    }
    if (door_ && (!slots_[0x10] || !slots_[0x10]->active())) {
        door_ = false;
        out.mission = mission_;
        out.message = 0x410;
    }
    return out;
}

ShellCanvas ShellTraining::render(int mouse_x, int mouse_y) const {
    ShellCanvas canvas;
    canvas.pixels = background_.pixels;
    canvas.palette = background_.palette;
    draw_slots(canvas, slots_);
    const auto remap = shell_hotspot_remap();
    const std::size_t live = courses_open_ ? 7 : 1;
    for (std::size_t i = 0; i < live; ++i)
        if (hotspots_[i].label.front() == '<')
            draw_shell_text(canvas, font_, hotspots_[i].label_x, hotspots_[i].label_y, hotspots_[i].label.substr(1), remap);
    std::vector<ShellHotspot> shown(hotspots_.begin(), hotspots_.begin() + static_cast<std::ptrdiff_t>(live));
    const auto hovered = shell_hotspot_at(shown, mouse_x, mouse_y);
    if (hovered >= 0 && hotspots_[static_cast<std::size_t>(hovered)].label.front() != '<') {
        const auto& h = hotspots_[static_cast<std::size_t>(hovered)];
        draw_shell_text(canvas, font_, h.label_x, h.label_y, h.label, remap);
    }
    return canvas;
}

namespace {

constexpr std::array<int, 19> kTabStops{0, 36, 72, 108, 144, 180, 216, 252, 288, 324, 360, 396, 432, 468, 504, 540, 576,
    612, 640}; // 0x10076260, the last (0x100762a8) for anything past 612

// The next tab stop past `column`.
int next_tab_stop(int column) {
    for (const int stop : kTabStops)
        if (column < stop) return stop;
    return kTabStops.back();
}

// FUN_1002040a's tokens.
enum class Token { End = 0, Newline = 1, Centre = 2, PageBreak = 3, Word = 4, Tab = 5, Link = 6, Back = 7, Goto = 8 };

struct Tokenizer {
    const std::string& text;
    std::size_t at{};
    bool back_pending{}, goto_pending{};      // DAT_10089388 / DAT_1008938c
    // FUN_100203b8
    int spaces() {
        int n = 0;
        while (at < text.size() && text[at] == ' ') { ++at; ++n; }
        return n;
    }
    // `word` gets the token's text; `link` and `adjust` are set by \a## and \b### / \g###.
    Token next(std::string& word, int& link, int& adjust) {
        word.clear();
        if (at >= text.size()) return Token::End;
        if (back_pending) { back_pending = false; word = lab_format("\\b%03d", adjust); return Token::Word; }
        if (goto_pending) { goto_pending = false; word = lab_format("\\g%03d", adjust); return Token::Word; }
        for (;;) {
            while (at < text.size() && text[at] != ' ' && text[at] != '\\')
                word += static_cast<char>(text[at++] & 0x7f);
            if (at >= text.size()) return Token::End;
            if (!word.empty()) { // The spaces after a word stay with it.
                word.append(static_cast<std::size_t>(spaces()), ' ');
                return Token::Word;
            }
            if (text[at] != '\\') { ++at; return Token::Word; } // A stray space (the original would stall)
            const char code = at + 1 < text.size() ? text[at + 1] : '\0';
            const auto digits = [&](std::size_t n) {
                const auto s = text.substr(at + 2, n);
                at = std::min(text.size(), at + 2 + n);
                return std::atoi(s.c_str());
            };
            switch (code) {
            case 'a': case 'A': link = digits(2); (void)spaces(); return Token::Link;
            case 'b': case 'B': adjust = digits(3); back_pending = true; (void)spaces(); return Token::Back;
            case 'g': case 'G': adjust = digits(3); goto_pending = true; (void)spaces(); return Token::Goto;
            case 'c': case 'C': at += 2; (void)spaces(); return Token::Centre;
            case 'n': case 'N': at += 2; (void)spaces(); return Token::Newline;
            case 's': case 'S': at += 2; (void)spaces(); return Token::PageBreak;
            case 't': case 'T': at += 2; (void)spaces(); return Token::Tab;
            default: at += 2; word += '\\'; continue; // The backslash stays, the next character goes.
            }
        }
    }
};

} // namespace

std::vector<ShellTextPage> layout_shell_text(const VfxFont& font, const std::string& text, int x, int y, int width,
    int height) {
    std::vector<ShellTextPage> pages;
    const int line_height = static_cast<int>(font.point_height) + 2;  // +0x1c
    const int bottom = height >= 0 ? y + height : 0;                  // +0x18
    Tokenizer tokens{text};
    while (tokens.at < text.size()) {
        // FUN_10020240 / FUN_100209e3: one page.
        const auto page_start = tokens.at;
        ShellTextPage page;
        int line_y = y - line_height;                                // +0x10
        std::string line;
        int line_width = 0, tabs = 0, link = -1, adjust = -1, word_width = 0;
        bool centre = false, wrapped = false;
        const auto flush = [&](const std::string& carry) {          // FUN_100208af
            line_y += line_height;
            if (line.empty()) { line = carry; return carry.empty() ? 0 : shell_text_width(font, carry); }
            page.lines.push_back({x, line_y, line});
            line = carry;
            return carry.empty() ? 0 : shell_text_width(font, carry);
        };
        const auto full = [&] { return bottom > 0 && bottom < line_height + line_y; };
        const auto record = [&](int full_width) {                   // The link's rectangle
            if (link == -1) return;
            ShellTextLink r;
            if (wrapped) { r.x1 = x; r.y1 = line_y; }
            else { r.x1 = x + line_width - full_width; r.y1 = static_cast<int>(font.point_height) + line_y; }
            r.x2 = r.x1 + full_width;
            r.y2 = r.y1 + line_height;
            r.id = link;
            page.links.push_back(r);
            link = -1;
        };
        bool done = false;
        for (;;) {
            const auto start = tokens.at;
            std::string word;
            int link_id = link;
            const auto token = tokens.next(word, link_id, adjust);
            if (token == Token::Link) link = link_id;
            wrapped = false;
            if (token == Token::End) {
                if (!word.empty()) { // The last word goes on bare (FUN_10020979).
                    line += word;
                    line_width += shell_text_width(font, word);
                }
                (void)flush("");
                record(shell_text_width(font, word));
                done = true;
                break;
            }
            if (token == Token::PageBreak) break;
            if (token == Token::Centre) { centre = true; continue; }
            if (token == Token::Tab) { ++tabs; line_width = next_tab_stop(line_width); continue; }
            if (token == Token::Link || token == Token::Back || token == Token::Goto) continue;
            if (token == Token::Newline) {
                if (centre && shell_text_width(font, " ") > 0) { // Spaces to centre it
                    centre = false;
                    const int pad = (width - line_width) / 2 / shell_text_width(font, " ");
                    if (pad > 0) line.insert(0, static_cast<std::size_t>(pad), ' ');
                }
                if (full()) break;                     // The line is dropped, as in the original.
                line_width = flush("");
                record(word_width);
                continue;
            }
            // A word: its tabs and link mark in front; \b### and \g### take their value off.
            word_width = shell_text_width(font, word);
            std::string piece;
            for (int t = 0; t < tabs; ++t) piece += "\\t";
            tabs = 0;
            if (link != -1) piece += "\\a";
            piece += word;
            if (adjust != -1) {
                line_width -= adjust;
                adjust = -1;
            }
            const int full_width = shell_text_width(font, piece);
            if (width < line_width + full_width) {
                line_width = flush(piece);
                wrapped = true;
            } else {
                line += piece;
                line_width += word_width;
            }
            record(full_width);
            if (full()) { tokens.at = start; break; }
        }
        if (!page.lines.empty() || !page.links.empty()) pages.push_back(std::move(page));
        if (done) break;
        // A guard: a page that took nothing (a font taller than the box) would repeat forever.
        if (tokens.at == page_start) break;
    }
    return pages;
}

std::size_t draw_shell_line(ShellCanvas& canvas, const VfxFont& font, const ShellTextLine& line,
    const std::array<std::uint8_t, 256>& remap, const std::array<std::uint8_t, 256>& link_remap, std::size_t limit) {
    int x = line.x;
    const auto* colours = &remap;
    const auto& t = line.text;
    std::size_t steps = 0;
    // FUN_10018c80: a step is a character, or a backslash with the code it consumes.
    for (std::size_t i = 0; i < t.size() && steps < limit; ++steps) {
        if (t[i] == '\\') {
            colours = &remap;
            if (i + 1 == t.size()) { ++i; continue; } // A closing backslash draws nothing.
            const char code = static_cast<char>(std::tolower(static_cast<unsigned char>(t[i + 1])));
            if (code == 'a') { colours = &link_remap; i += 2; continue; }
            if ((code == 'b' || code == 'g') && i + 4 < t.size()) {
                const int n = std::atoi(t.substr(i + 2, 3).c_str());
                x = code == 'b' ? x - n : line.x + n;
                i += 5;
                continue;
            }
            if (code == 't') {
                x = line.x + next_tab_stop(x - line.x);
                i += 2;
                continue;
            }
            ++i; // The backslash alone; the next character draws on the next step.
            continue;
        }
        if (t[i] == ' ') colours = &remap;
        const auto index = static_cast<unsigned char>(t[i]);
        if (index < font.glyphs.size()) {
            const auto& glyph = font.glyphs[index];
            for (std::uint32_t gy = 0; gy < glyph.height; ++gy)
                for (std::uint32_t gx = 0; gx < glyph.width; ++gx) {
                    const auto value = (*colours)[glyph.pixels[gy * glyph.width + gx]];
                    const int px = x + static_cast<int>(gx), py = line.y + static_cast<int>(gy);
                    if (value == 255 || px < 0 || py < 0 || px >= ShellCanvas::kWidth || py >= ShellCanvas::kHeight) continue;
                    canvas.pixels[static_cast<std::size_t>(py * ShellCanvas::kWidth + px)] = value;
                }
            x += static_cast<int>(glyph.width);
        }
        ++i;
    }
    return steps;
}

namespace {

} // namespace

std::size_t shell_page_ticks(const ShellTextPage& page) {
    ShellCanvas scratch;
    const VfxFont none{};
    std::size_t ticks = 0;
    for (const auto& line : page.lines) ticks += draw_shell_line(scratch, none, line, {}, {}) + 1;
    return ticks;
}

namespace {

// FUN_10021356: each tick steps the first unfinished line (FUN_100190fd / FUN_10018c80);
// the tick after a line's last step only marks it done.
void draw_typed_page(ShellCanvas& canvas, const VfxFont& font, const ShellTextPage& page,
    const std::array<std::uint8_t, 256>& remap, std::size_t typed) {
    const auto links = shell_link_remap();
    for (const auto& line : page.lines) {
        if (typed == 0) break;
        typed -= draw_shell_line(canvas, font, line, remap, links, typed);
        if (typed > 0) --typed;
    }
}

void draw_shape_centred(ShellCanvas& canvas, const std::vector<std::uint8_t>& bytes) {
    if (bytes.size() < 4) return;
    const auto table = parse_vfx_shape_table(std::span<const std::uint8_t>(bytes));
    if (table.shapes.empty()) return;
    const auto& shape = table.shapes[0];
    // FUN_10019350: centred on the 640 x 480 screen, with a pixel of border each side.
    const int x0 = (0x280 - (shape.width + 2)) / 2 + 1, y0 = (0x1e0 - (shape.height + 2)) / 2 + 1;
    for (int y = 0; y < shape.height; ++y)
        for (int x = 0; x < shape.width; ++x) {
            const auto i = static_cast<std::size_t>(y * shape.width + x);
            const int px = x0 + x, py = y0 + y;
            if (i >= shape.opaque_mask.size() || !shape.opaque_mask[i] || px < 0 || py < 0 || px >= ShellCanvas::kWidth ||
                py >= ShellCanvas::kHeight)
                continue;
            canvas.pixels[static_cast<std::size_t>(py * ShellCanvas::kWidth + px)] = shape.pixels[i];
        }
}

} // namespace

std::array<std::uint8_t, 256> shell_link_remap() noexcept {
    std::array<std::uint8_t, 256> remap{};
    for (std::size_t i = 0; i < remap.size(); ++i) remap[i] = static_cast<std::uint8_t>(i);
    remap[0] = 0xff;
    remap[1] = 1;
    return remap;
}

ShellViewer::ShellViewer(const MPackDatabase& archive, std::int32_t topic, const VfxFont& font, const VfxFont& title_font,
    const VfxFont& label_font, std::vector<ShellHotspot> table, std::size_t initial, std::shared_ptr<ShellVoice> topic_sound)
    : archive_(&archive), font_(&font), title_font_(&title_font), label_font_(&label_font), table_(std::move(table)),
      initial_(initial), topic_sound_(std::move(topic_sound)) {
    if (topic_sound_) topic_sound_->start(); // FUN_10022c0b
    for (std::size_t i = 0; i < std::min(initial_, table_.size()); ++i) spots_.push_back({table_[i], static_cast<int>(i)});
    add(3);
    // FUN_10022c0b
    const auto bytes = archive.raw(static_cast<std::uint32_t>(topic));
    std::size_t at = 0;
    const auto u16 = [&]() -> int {
        if (at + 2 > bytes.size()) { at += 2; return 0xff00; }
        const int v = bytes[at] | bytes[at + 1] << 8;
        at += 2;
        return v;
    };
    const auto string = [&] {
        std::string out;
        while (at < bytes.size() && bytes[at]) out += static_cast<char>(bytes[at++]);
        ++at;
        return out;
    };
    if (u16() != 0x100) throw std::runtime_error("archive topic without its title command");
    title_ = "~" + string();                      // DAT_10089524 + the title
    remap_ = shell_link_remap();                  // this + 0x24: glyph 1 to palette 5
    remap_[1] = 5;
    int current = -1;                             // A page a picture opened
    for (int link_index = 0;;) {
        const auto command = u16();
        if (command == 0xff00) break;
        if (command == 0x300) {                   // A picture: entry, flag
            const auto entry = at < bytes.size() ? bytes[at] : 0;
            at += 2;
            if (current < 0) {
                pages_.push_back({});
                pictures_.push_back({});
                current = static_cast<int>(pages_.size()) - 1;
            }
            const auto picture = archive.raw(entry);
            pictures_[static_cast<std::size_t>(current)].assign(picture.begin(), picture.end());
        } else if (command == 0x400) {            // A link: topic, label
            const auto target = u16();
            (void)string();
            links_.push_back({link_index + 4, static_cast<std::int16_t>(target)});
            ++link_index;
        } else if (command == 0x200) {            // Text lines up to a NUL, joined with spaces
            std::string text;
            for (;;) {
                std::string line;
                while (at < bytes.size() && bytes[at] != '\n' && bytes[at] != 0) line += static_cast<char>(bytes[at++]);
                if (at >= bytes.size() || bytes[at] == 0) break; // The part before the NUL is dropped.
                ++at;
                text += line + " ";
            }
            ++at;                                 // The NUL
            auto laid = layout_shell_text(*font_, text, 0x58, 0x46, 0x1d2, 0xde);
            for (std::size_t i = 0; i < laid.size(); ++i) {
                if (i == 0 && current >= 0) {
                    auto& into = pages_[static_cast<std::size_t>(current)];
                    into.lines = std::move(laid[0].lines);
                    into.links = std::move(laid[0].links);
                } else {
                    pages_.push_back(std::move(laid[i]));
                    pictures_.push_back({});
                }
            }
            current = -1;
        } else throw std::runtime_error("Unknown Archive Command Code");
    }
    previous();
}

ShellViewer::ShellViewer(std::vector<ShellTextPage> pages, const std::array<std::uint8_t, 256>& remap, const VfxFont& font,
    const VfxFont& title_font, const VfxFont& label_font, std::vector<ShellHotspot> table, std::size_t initial)
    : font_(&font), title_font_(&title_font), label_font_(&label_font), table_(std::move(table)), initial_(initial),
      pages_(std::move(pages)), remap_(remap) {
    pictures_.resize(pages_.size());
    for (std::size_t i = 0; i < std::min(initial_, table_.size()); ++i) spots_.push_back({table_[i], static_cast<int>(i)});
    add(3);
    page_ = 0;                                    // The pages were given: +0x131 = 0
    previous();
}

ShellViewer::~ShellViewer() = default;

void ShellViewer::remove(int id) {
    std::erase_if(spots_, [&](const Spot& s) { return s.id == id; });
}

void ShellViewer::add(int record) {
    if (record >= 0 && static_cast<std::size_t>(record) < table_.size())
        spots_.push_back({table_[static_cast<std::size_t>(record)], record});
}

void ShellViewer::show_links() {
    typed_ = 0;                                   // FUN_1002129a: the page types out again
    clock_ = 0;
    if (typing_ && !typing_->playing()) typing_->start();
    if (page_ < 0 || static_cast<std::size_t>(page_) >= pages_.size()) return;
    for (const auto& link : pages_[static_cast<std::size_t>(page_)].links)
        spots_.push_back({{link.x1, link.y1, link.x2, link.y2, 0, 0, ""}, link.id + 4});
}

void ShellViewer::previous() {
    const auto n = static_cast<int>(pages_.size());
    if (n == 1) remove(2);
    if (page_ > 0 && page_ < n && archive_) std::erase_if(spots_, [](const Spot& s) { return s.id >= 4; });
    if (--page_ < 0) page_ = 0;
    if (page_ == 0) remove(1);
    if (page_ < n && n > 1) { remove(2); add(2); }
    if (n > 0) show_links();
}

void ShellViewer::next() {
    const auto n = static_cast<int>(pages_.size());
    if (page_ >= 0 && page_ < n - 1 && archive_) std::erase_if(spots_, [](const Spot& s) { return s.id >= 4; });
    if (++page_ >= n) page_ = n - 1;
    if (page_ == n - 1) remove(2);
    if (page_ > 0) { remove(1); add(1); }
    show_links();
}

void ShellViewer::first() {
    const auto n = static_cast<int>(pages_.size());
    if (n == 1) remove(2);
    if (page_ > 0 && page_ < n && archive_) std::erase_if(spots_, [](const Spot& s) { return s.id >= 4; });
    page_ = 0;
    previous();
}

std::vector<int> ShellViewer::hotspot_ids() const {
    std::vector<int> ids;
    for (const auto& s : spots_) ids.push_back(s.id);
    return ids;
}

std::uint32_t ShellViewer::click(int x, int y) {
    if (child_) {
        const auto result = child_->click(x, y);
        if (result != 0x40b) child_.reset();
        return result == 0x403 ? 0x40b : result;
    }
    int hit = -1;                                 // FUN_10003f0a: the last hotspot containing it
    for (const auto& s : spots_)
        if (x >= s.box.x1 && x <= s.box.x2 && y >= s.box.y1 && y <= s.box.y2) hit = s.id;
    return act(hit);
}

std::uint32_t ShellViewer::key(std::uint32_t code) {
    if (child_) {
        const auto result = child_->key(code);
        if (result != 0x40b) child_.reset();
        return result == 0x403 ? 0x40b : result;
    }
    switch (code) {
    case 0xc2: return act(3);
    case 0xc4: return act(1);
    case 0xc5: return act(2);
    default: return 0x40b;
    }
}

std::uint32_t ShellViewer::act(int hit) {
    switch (hit) {
    case 0: return 0x405;
    case 1: previous(); break;
    case 2: next(); break;
    case 3:
        if (page_ == 0) return 0x403;
        first();
        break;
    default:
        if (archive_ && hit != -1) // FUN_100227ba: the link's topic in a child viewer
            for (const auto& link : links_)
                if (link.hotspot == hit) {
                    child_ = std::make_unique<ShellViewer>(*archive_, link.topic, *font_, *title_font_, *label_font_, table_,
                        initial_, topic_sound_);
                    if (typing_) child_->typing_sound(typing_);
                    break;
                }
        break;
    }
    return 0x40b;
}

void ShellViewer::advance(double ms) {
    if (child_) { child_->advance(ms); return; }
    clock_ += ms;
    while (clock_ >= kShellTickMs) { clock_ -= kShellTickMs; ++typed_; }
    if (typing_ && page_ >= 0 && static_cast<std::size_t>(page_) < pages_.size() &&
        typed_ >= shell_page_ticks(pages_[static_cast<std::size_t>(page_)]))
        typing_->stop();
}

void ShellViewer::typing_sound(std::shared_ptr<ShellVoice> voice) {
    typing_ = std::move(voice);
    if (typing_ && !typing_->playing()) typing_->start();
    if (child_) child_->typing_sound(typing_);
}

void ShellViewer::draw(ShellCanvas& canvas, int mouse_x, int mouse_y) const {
    if (child_) { child_->draw(canvas, mouse_x, mouse_y); return; }
    if (page_ >= 0 && static_cast<std::size_t>(page_) < pages_.size()) {
        draw_shape_centred(canvas, pictures_[static_cast<std::size_t>(page_)]);
        draw_typed_page(canvas, *font_, pages_[static_cast<std::size_t>(page_)], remap_, typed_);
    }
    draw_shell_text(canvas, *title_font_, 0x140, 0x32, title_, identity_remap()); // FUN_100175ce, no remap
    const auto remap = shell_hotspot_remap();
    int hovered = -1;
    for (std::size_t i = 0; i < spots_.size(); ++i) {
        const auto& b = spots_[i].box;
        if (!b.label.empty() && b.label.front() == '<') draw_shell_text(canvas, *label_font_, b.label_x, b.label_y, b.label.substr(1), remap);
        if (mouse_x >= b.x1 && mouse_x <= b.x2 && mouse_y >= b.y1 && mouse_y <= b.y2) hovered = static_cast<int>(i);
    }
    if (hovered >= 0) {
        const auto& b = spots_[static_cast<std::size_t>(hovered)].box;
        if (!b.label.empty() && b.label.front() != '<') draw_shell_text(canvas, *label_font_, b.label_x, b.label_y, b.label, remap);
    }
}

ShellArchive::ShellArchive(const MPackDatabase& database, const std::filesystem::path& directory, std::int32_t mode,
    ShellSound* sound)
    : background_(decode_pcx(database.unpack(mode == 1 ? 19 : 12))),          // 0x10078cf8
      archive_([&] {
          const std::string wanted = mode == 1 ? "archjf.mw2" : "archwo.mw2";  // 0x100762d8
          std::error_code error;
          for (const auto& file : std::filesystem::directory_iterator(directory, error)) {
              auto name = file.path().filename().string();
              for (auto& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
              if (name == wanted) return MPackDatabase(read_file(file.path()));
          }
          throw std::runtime_error("Could not open archive database");
      }()),
      font_(parse_vfx_font(database.raw(0x20))), title_font_(parse_vfx_font(database.raw(0x1b))),
      label_font_(parse_vfx_font(database.raw(0x1c))) {
    // 0x10076720 / 0x10077460: EXIT only at first (FUN_1002326d's count 1), BACK added.
    std::vector<ShellHotspot> table = mode == 1
        ? std::vector<ShellHotspot>{{0, 440, 639, 479, 320, 455, "~EXIT"}, {405, 364, 479, 397, 449, 346, "~PREV PAGE"},
              {480, 364, 556, 397, 511, 400, "~NEXT PAGE"}, {67, 358, 120, 410, 92, 400, "~BACK"}}
        : std::vector<ShellHotspot>{{0, 440, 639, 479, 320, 455, "~EXIT"}, {405, 372, 479, 405, 449, 354, "~PREV PAGE"},
              {480, 372, 556, 405, 511, 408, "~NEXT PAGE"}, {67, 358, 120, 410, 92, 408, "~BACK"}};
    if (sound) { // 0x67 at volume 50; FUN_10021f10 starts it and so does topic 1's load.
        sound_ = sound->load(0x67);
        sound_->volume(0x32);
    }
    viewer_ = std::make_unique<ShellViewer>(archive_, 1, font_, title_font_, label_font_, std::move(table), 1, sound_);
}

std::optional<std::uint32_t> ShellArchive::click(int x, int y) {
    const auto result = viewer_->click(x, y);
    if (result == 0x40b) return std::nullopt;
    return result;
}

std::optional<std::uint32_t> ShellArchive::key(std::uint32_t code) {
    const auto result = viewer_->key(code);
    if (result == 0x40b) return std::nullopt;
    return result;
}

ShellCanvas ShellArchive::render(int mouse_x, int mouse_y) const {
    ShellCanvas canvas;
    canvas.pixels = background_.pixels;
    canvas.palette = background_.palette;
    viewer_->draw(canvas, mouse_x, mouse_y);
    return canvas;
}


ShellPagedScreen::ShellPagedScreen(const MPackDatabase& database, std::int32_t mode)
    : background_(decode_pcx(database.unpack(mode == 1 ? 0x17 : mode == 0 ? 0x10 : 0xa))), // 0x10078de8 / 0x10078d88
      text_font_(parse_vfx_font(database.raw(0x20))), label_font_(parse_vfx_font(database.raw(0x1c))),
      title_font_(parse_vfx_font(database.raw(0x1b))) {
    // FUN_100033f2's remap: glyph 1 to palette 1, everything else transparent.
    remap_.fill(0xff);
    remap_[1] = 1;
}

void ShellPagedScreen::advance(double ms) {
    if (viewer_) { viewer_->advance(ms); return; }
    clock_ += ms;
    while (clock_ >= kShellTickMs) { clock_ -= kShellTickMs; ++typed_; }
    if (typing_ && !pages_.empty() && typed_ >= shell_page_ticks(pages_.front())) typing_->stop(); // FUN_10021356
}

void ShellPagedScreen::typing_sound(std::shared_ptr<ShellVoice> voice) {
    typing_ = std::move(voice);
    if (typing_ && !pages_.empty()) typing_->start(); // FUN_1002129a as the screen opens
}

void ShellPagedScreen::open_viewer(const std::vector<ShellHotspot>& table) {
    // FUN_100213db stops the type-out, the screen's hotspots go, and FUN_1002326d gets every
    // page with no title (DAT_10079a88 is empty) and four records.
    if (typing_) typing_->stop(); // FUN_100213db
    viewer_ = std::make_unique<ShellViewer>(pages_, remap_, text_font_, title_font_, label_font_, table, 4);
    if (typing_) viewer_->typing_sound(typing_);
}

bool ShellPagedScreen::viewer_click(int x, int y) {
    if (!viewer_) return false;
    viewer_result(viewer_->click(x, y));
    return true;
}

void ShellPagedScreen::key(std::uint32_t code) {
    if (viewer_) viewer_result(viewer_->key(code));
}

void ShellPagedScreen::viewer_result(std::uint32_t result) {
    // FUN_10022934 is never 0x402 or 0x40e here; anything but 0x40b closes the viewer and
    // FUN_1002129a types the first page again.
    if (result != 0x40b) {
        viewer_.reset();
        typed_ = 0;
        clock_ = 0;
        if (typing_) typing_->start(); // FUN_1002129a
    }
}

std::array<int, 4> ShellPagedScreen::text_box(std::int32_t mode) noexcept {
    if (mode == 0) return {0x58, 0x1e, 0x1c6, 400};
    if (mode == 1) return {0x62, 0x33, 0x193, 0x174};
    return {0x58, 0x1e, 0x1c6, 0x198};
}

int ShellPagedScreen::hit(int x, int y) const {
    int hit = -1;
    for (std::size_t i = 0; i < hotspots_.size(); ++i) {
        const auto& h = hotspots_[i];
        if (enabled_[i] && x >= h.x1 && x <= h.x2 && y >= h.y1 && y <= h.y2) hit = static_cast<int>(i);
    }
    return hit;
}

ShellCanvas ShellPagedScreen::render(int mouse_x, int mouse_y) const {
    ShellCanvas canvas;
    canvas.pixels = background_.pixels;
    canvas.palette = background_.palette;
    if (viewer_) {
        viewer_->draw(canvas, mouse_x, mouse_y);
        return canvas;
    }
    for (std::size_t i = 0; i < hotspots_.size(); ++i)
        if (enabled_[i]) draw_shell_text(canvas, label_font_, hotspots_[i].label_x, hotspots_[i].label_y,
            hotspots_[i].label.substr(1), shell_hotspot_remap());
    if (!pages_.empty()) draw_typed_page(canvas, text_font_, pages_.front(), remap_, typed_);
    return canvas;
}

std::string shell_orders_text(const Project& project, const std::string& name) {
    std::string upper = name;
    for (auto& c : upper) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    upper += ".BWD";
    std::string text;
    for (const auto& e : project.entries())
        if (e.category == "BWD" && e.filename == upper)
            for (const auto& chunk : parse_bwd(project.data(e)))
                if (chunk.tag == "ORDR")
                    text.assign(reinterpret_cast<const char*>(chunk.payload.data()), chunk.payload.size());
    if (!text.empty()) text.pop_back(); // FUN_10003325 terminates over the last byte.
    if (const auto end = text.find('\0'); end != std::string::npos) text.resize(end);
    return text;
}

namespace {

// FUN_1000eebd / FUN_10007280: the world's first four letters, '_'-padded, up to a '.'.
std::string shell_world_prefix(const std::string& mission) {
    std::string name;
    for (std::size_t i = 0; i < 4; ++i) {
        if (i >= mission.size() || mission[i] == '.' || mission[i] == '\0') {
            name.append(4 - i, '_');
            break;
        }
        name += mission[i];
    }
    return name;
}

} // namespace

ShellBriefingScreen::ShellBriefingScreen(const MPackDatabase& database, const Project& project, std::int32_t mode,
    const std::string& mission, bool finale, bool skip_allowed)
    : ShellPagedScreen(database, mode) {
    // KTJFBRF1 0x10079a6c, KTWOBRF1 0x10079a60.
    const std::string name = finale ? (mode == 1 ? "KTJFBRF1" : "KTWOBRF1") : shell_world_prefix(mission) + "BRF1";
    const auto box = text_box(mode);
    pages_ = layout_shell_text(text_font_, shell_orders_text(project, name), box[0], box[1], box[2], box[3]);
    hotspots_ = {{430, 450, 529, 474, 480, 455, "<~ABORT"}, {110, 450, 209, 474, 160, 455, "<~SITUATION"},
        {270, 450, 369, 474, 320, 455, "<~LAUNCH"}};
    if (skip_allowed) hotspots_.push_back({540, 450, 639, 474, 590, 455, "<~SKIP"}); // FERRARI
    enabled_.assign(hotspots_.size(), true);
    if (pages_.size() < 2) enabled_[1] = false;
}

namespace {

// 0x10076c70 / 0x100779b0 (SITUATION) and 0x10076d78 / 0x10077ab8 (AFTERMATH) hold the
// same records; the fourth is off the screen.
std::vector<ShellHotspot> shell_pager_table() {
    return {{110, 450, 209, 474, 160, 455, "<~EXIT"}, {270, 450, 369, 474, 320, 455, "<~PREV PAGE"},
        {430, 450, 529, 474, 480, 455, "<~NEXT PAGE"}, {510, 550, 609, 574, 560, 555, ""}};
}

} // namespace

std::optional<std::uint32_t> ShellBriefingScreen::click(int x, int y) {
    if (viewer_click(x, y)) return std::nullopt;
    switch (hit(x, y)) {
    case 0: return 0x411;
    case 1: open_viewer(shell_pager_table()); return std::nullopt;
    case 2: return 0x410;
    case 3: return 0x409;
    default: return std::nullopt;
    }
}

std::string shell_debrief_markup(const VfxFont& font, const ShellMissionReturn& result) {
    char buffer[512];
    // "Time\g050Type\g170Objective\g370Status\n\n" (0x1007db28).
    std::string text = "Time\\g050Type\\g170Objective\\g370Status\\n\\n";
    for (const auto& row : result.objectives) {
        std::snprintf(buffer, sizeof buffer, "%s\\g050%s\\g170%s\\g370%s\\n", row.time.c_str(), row.type.c_str(),
            row.objective.c_str(), row.status.c_str());
        text += buffer;
    }
    // A points column: "\g%03d\b%03d%s\n" with x = 0x15e and FUN_1001753e's width.
    const auto column = [&](std::int32_t points) {
        const auto value = std::to_string(points);
        std::snprintf(buffer, sizeof buffer, "\\g%03d\\b%03d%s\\n", 0x15e, shell_text_width(font, value), value.c_str());
        return std::string(buffer);
    };
    for (const auto& line : result.debrief.lines) text += line.scored ? line.markup + column(line.points) : line.markup;
    return text + "\\nCareer Honor:" + column(result.career_honor);
}

std::string expand_shell_text(const std::string& text, const std::string& quote, const PilotRecord& pilot) {
    std::string out;
    const auto rank = [&](int step) { return std::string(shell_rank_name(std::min(pilot.rank + step, 9))); };
    for (std::size_t i = 0; i < text.size();) {
        if (text[i] != '\\') { out += text[i++]; continue; }
        const char code = i + 1 < text.size() ? text[i + 1] : '\0';
        switch (code) {
        case 'H': case 'h': out += std::to_string(pilot.honor); i += 2; break; // "%d" (0x10079248)
        case 'Q': case 'q': out += quote; i += 2; break;
        case 'R': case 'r': {
            const char which = i + 2 < text.size() ? text[i + 2] : '\0';
            if (which >= '0' && which <= '2') { out += rank(which - '0'); i += 3; }
            else i += 2; // An unknown \R drops the two characters.
            break;
        }
        default: out += '\\'; out += code; i += 2; break;
        }
    }
    return out;
}

ShellDebriefScreen::ShellDebriefScreen(const MPackDatabase& database, const Project* project, std::int32_t mode,
    const std::string& mission, bool success, const PilotRecord& pilot, const std::string& debrief)
    : ShellPagedScreen(database, mode) {
    if (mode != 2 && project) { // FUN_1000eebd
        std::string name = shell_world_prefix(mission);
        if (success && pilot.rank > 7) {
            if (mode == 0) name = "KTWO";   // 0x1007dc3c
            else if (mode == 1) name = "KTJF"; // 0x1007dc44
        }
        name += success ? "DBFS" : "DBFF"; // 0x1007dc4c / 0x1007dc54
        const auto text = shell_orders_text(*project, name);
        const auto box = text_box(mode);
        if (!text.empty())
            pages_ = layout_shell_text(text_font_, expand_shell_text(text, debrief, pilot), box[0], box[1], box[2], box[3]);
    }
    // 0x10076d00 (Wolf and mode 2) / 0x10077a40 (Jade Falcon).
    hotspots_ = {{270, 450, 369, 474, 320, 455, "<~EXIT"}, {110, 450, 209, 474, 160, 455, "<~AFTERMATH"},
        {430, 450, 529, 474, 480, 455, "<~REPLAY"}};
    enabled_.assign(hotspots_.size(), true);
    if (pages_.empty() || !success) enabled_[1] = false; // FUN_1000423d(hotspots, 1)
}

std::optional<ShellDebriefScreen::Action> ShellDebriefScreen::click(int x, int y) {
    if (viewer_click(x, y)) return std::nullopt;
    switch (hit(x, y)) {
    case 0: return Action::Exit;
    case 1: open_viewer(shell_pager_table()); return std::nullopt;
    case 2: return Action::Replay;
    default: return std::nullopt;
    }
}

namespace {

std::uint32_t le32(std::span<const std::uint8_t> b, std::size_t at) {
    if (at + 4 > b.size()) throw std::runtime_error("PE read past the end");
    return static_cast<std::uint32_t>(b[at]) | static_cast<std::uint32_t>(b[at + 1]) << 8 |
        static_cast<std::uint32_t>(b[at + 2]) << 16 | static_cast<std::uint32_t>(b[at + 3]) << 24;
}
std::uint16_t le16(std::span<const std::uint8_t> b, std::size_t at) {
    if (at + 2 > b.size()) throw std::runtime_error("PE read past the end");
    return static_cast<std::uint16_t>(b[at] | b[at + 1] << 8);
}

// The first language of resource (type, id) in a PE32 image, or empty.
std::span<const std::uint8_t> pe_resource(std::span<const std::uint8_t> pe, std::uint16_t type, std::uint16_t id) {
    if (pe.size() < 0x40) return {};
    const auto nt = le32(pe, 0x3c);
    if (le32(pe, nt) != 0x4550) return {};
    const auto sections = le16(pe, nt + 6);
    const auto optional_size = le16(pe, nt + 0x14);
    const auto optional = nt + 0x18;
    const auto resource_rva = le32(pe, optional + 0x70); // Data directory 2 (PE32).
    const auto to_offset = [&](std::uint32_t rva) -> std::optional<std::size_t> {
        for (std::size_t i = 0; i < sections; ++i) {
            const auto at = optional + optional_size + i * 40;
            const auto va = le32(pe, at + 12), size = std::max(le32(pe, at + 8), le32(pe, at + 16));
            if (rva >= va && rva < va + size) return le32(pe, at + 20) + (rva - va);
        }
        return std::nullopt;
    };
    const auto base = to_offset(resource_rva);
    if (!base) return {};
    // Each level: named entries, then ID entries; the high bit marks a subdirectory.
    const auto find = [&](std::size_t directory, std::optional<std::uint16_t> wanted) -> std::optional<std::uint32_t> {
        const auto count = static_cast<std::size_t>(le16(pe, directory + 12)) + le16(pe, directory + 14);
        for (std::size_t i = 0; i < count; ++i) {
            const auto entry = directory + 16 + i * 8;
            const auto name = le32(pe, entry);
            if (!wanted || (!(name & 0x80000000u) && name == *wanted)) return le32(pe, entry + 4);
        }
        return std::nullopt;
    };
    auto level = find(*base, type);
    if (!level || !(*level & 0x80000000u)) return {};
    level = find(*base + (*level & 0x7fffffffu), id);
    if (!level || !(*level & 0x80000000u)) return {};
    level = find(*base + (*level & 0x7fffffffu), std::nullopt);
    if (!level || (*level & 0x80000000u)) return {};
    const auto data = *base + *level;
    const auto offset = to_offset(le32(pe, data));
    const auto size = le32(pe, data + 4);
    if (!offset || *offset + size > pe.size()) return {};
    return pe.subspan(*offset, size);
}

// Windows 95's 3D colours, as the shell's palette best shows them.
std::uint8_t nearest(const Palette& palette, int r, int g, int b) {
    int best = 0, best_distance = 1 << 30;
    for (int i = 0; i < 256; ++i) {
        const auto& c = palette.colors[static_cast<std::size_t>(i)];
        const int dr = c.r - r, dg = c.g - g, db = c.b - b;
        const int distance = dr * dr + dg * dg + db * db;
        if (distance < best_distance) { best = i; best_distance = distance; }
    }
    return static_cast<std::uint8_t>(best);
}

void fill(ShellCanvas& canvas, int x, int y, int w, int h, std::uint8_t colour) {
    for (int py = std::max(y, 0); py < std::min(y + h, ShellCanvas::kHeight); ++py)
        for (int px = std::max(x, 0); px < std::min(x + w, ShellCanvas::kWidth); ++px)
            canvas.pixels[static_cast<std::size_t>(py * ShellCanvas::kWidth + px)] = colour;
}

// A raised edge: top/left `light`, bottom/right `dark`.
void edge(ShellCanvas& canvas, int x, int y, int w, int h, std::uint8_t light, std::uint8_t dark) {
    fill(canvas, x, y, w, 1, light);
    fill(canvas, x, y, 1, h, light);
    fill(canvas, x, y + h - 1, w, 1, dark);
    fill(canvas, x + w - 1, y, 1, h, dark);
}

// MapDialogRect: MulDiv by the dialog font's base units (MS Sans Serif 8: 6 x 13).
int mul_div(int value, int numerator, int denominator) {
    return (value * numerator + denominator / 2) / denominator;
}

} // namespace

namespace {

// Icon 103: RT_GROUP_ICON 103 names an RT_ICON, a 32 x 32 4-bit DIB with its AND mask.
void load_icon_103(std::span<const std::uint8_t> shell_dll, std::vector<RgbColor>& icon, std::vector<bool>& mask_out) {
    const auto group = pe_resource(shell_dll, 14, 103);
    if (group.size() < 6 + 14) return;
    const auto image = pe_resource(shell_dll, 3, le16(group, 6 + 12));
    if (image.size() < 40 || le32(image, 0) != 40 || le32(image, 4) != 32 || le16(image, 14) != 4) return;
    const std::size_t colours = 40, pixels = colours + 16 * 4, mask = pixels + 32 * 16;
    if (image.size() < mask + 32 * 4) return;
    icon.resize(32 * 32);
    mask_out.resize(32 * 32);
    for (std::size_t y = 0; y < 32; ++y)
        for (std::size_t x = 0; x < 32; ++x) {
            const std::size_t row = 31 - y; // Bottom-up.
            const auto byte = image[pixels + row * 16 + x / 2];
            const auto index = static_cast<std::size_t>(x % 2 ? byte & 0xf : byte >> 4);
            const auto quad = colours + index * 4; // B, G, R, 0
            icon[y * 32 + x] = {image[quad + 2], image[quad + 1], image[quad]};
            mask_out[y * 32 + x] = (image[mask + row * 4 + x / 8] >> (7 - x % 8)) & 1;
        }
}

// Windows 95's dialog drawing in the shell's palette, MS Sans Serif when there is one.
struct DialogInk {
    ShellCanvas& canvas;
    const VfxFont& font;
    const std::optional<WinFont>& dialog_font;
    std::uint8_t face, white, shadow, black, caption;
    DialogInk(ShellCanvas& c, const VfxFont& f, const std::optional<WinFont>& d)
        : canvas(c), font(f), dialog_font(d), face(nearest(c.palette, 192, 192, 192)), white(nearest(c.palette, 255, 255, 255)),
          shadow(nearest(c.palette, 128, 128, 128)), black(nearest(c.palette, 0, 0, 0)), caption(nearest(c.palette, 0, 0, 128)) {}
    [[nodiscard]] int height() const { return dialog_font ? dialog_font->height : static_cast<int>(font.point_height); }
    [[nodiscard]] int width(const std::string& t) const { return dialog_font ? dialog_font->text_width(t) : shell_text_width(font, t); }
    void text(int x, int y, const std::string& t, std::uint8_t colour, bool bold = false) const {
        if (!dialog_font) {
            std::array<std::uint8_t, 256> ink{};
            ink.fill(0xff);
            ink[1] = colour;
            draw_shell_text(canvas, font, x, y, t, ink);
            return;
        }
        for (const char ch : t) { // `bold` is GDI's simulation: one pixel over.
            const auto& g = dialog_font->glyph(static_cast<unsigned char>(ch));
            for (int gy = 0; gy < dialog_font->height; ++gy)
                for (int gx = 0; gx < g.width; ++gx)
                    if (g.bits[static_cast<std::size_t>(gy * g.width + gx)]) fill(canvas, x + gx, y + gy, bold ? 2 : 1, 1, colour);
            x += g.width + (bold ? 1 : 0);
        }
    }
    // DS_MODALFRAME: light grey / black outside, white / dark grey inside, the face, and the
    // caption with its title in bold white.
    void frame(int x, int y, int w, int h, const std::string& title) const {
        edge(canvas, x, y, w, h, face, black);
        edge(canvas, x + 1, y + 1, w - 2, h - 2, white, shadow);
        fill(canvas, x + 2, y + 2, w - 4, h - 4, face);
        fill(canvas, x + 3, y + 3, w - 6, 17, caption);
        text(x + 5, y + 3 + (17 - height()) / 2, title, white, true);
    }
    // A push button, its label centred with the '&' mnemonic underlined.
    void button(int x, int y, int w, int h, const std::string& label_text, bool primary) const {
        const int lx = x, ly = y, lw = w, lh = h;
        if (primary) { // BS_DEFPUSHBUTTON: a black outline.
            edge(canvas, x, y, w, h, black, black);
            ++x; ++y; w -= 2; h -= 2;
        }
        edge(canvas, x, y, w, h, white, black);
        fill(canvas, x + w - 2, y + 1, 1, h - 2, shadow);
        fill(canvas, x + 1, y + h - 2, w - 2, 1, shadow);
        std::string label;
        int underline = -1;
        for (const char ch : label_text) {
            if (ch == '&') { underline = static_cast<int>(label.size()); continue; }
            label += ch;
        }
        const int tx = lx + (lw - width(label)) / 2, ty = ly + (lh - height()) / 2;
        text(tx, ty, label, black);
        if (underline >= 0) {
            const int ux = tx + width(label.substr(0, static_cast<std::size_t>(underline)));
            const int uy = ty + (dialog_font ? dialog_font->ascent + 1 : height());
            fill(canvas, ux, uy, width(label.substr(static_cast<std::size_t>(underline), 1)), 1, black);
        }
    }
    // BS_AUTOCHECKBOX: a sunken 13-pixel box, its check, and the text 16 pixels on.
    void check_box(int x, int y, int h, const std::string& label, bool checked) const {
        const int by = y + (h - 13) / 2;
        edge(canvas, x, by, 13, 13, shadow, white);
        edge(canvas, x + 1, by + 1, 11, 11, black, face);
        fill(canvas, x + 2, by + 2, 9, 9, white);
        if (checked) // The tick: three pixels thick, from (3, 5) down to (5, 7) and up to (9, 3).
            for (int i = 0; i < 7; ++i) {
                const int cx = x + 3 + i, cy = by + (i < 3 ? 5 + i : 7 - (i - 2));
                fill(canvas, cx, cy, 1, 3, black);
            }
        text(x + 16, y + (h - height()) / 2, label, black);
    }
    // DrawText with DT_WORDBREAK: words to the width, lines a font height apart.
    void wrapped(int x, int y, int w, const std::string& t, bool centre) const {
        std::vector<std::string> lines;
        std::string line;
        std::size_t at = 0;
        while (at < t.size()) {
            const auto end = t.find(' ', at);
            const auto word = t.substr(at, end == std::string::npos ? std::string::npos : end - at);
            const auto candidate = line.empty() ? word : line + " " + word;
            if (!line.empty() && width(candidate) > w) {
                lines.push_back(line);
                line = word;
            } else line = candidate;
            if (end == std::string::npos) break;
            at = end + 1;
        }
        if (!line.empty()) lines.push_back(line);
        for (std::size_t i = 0; i < lines.size(); ++i)
            text(centre ? x + (w - width(lines[i])) / 2 : x, y + static_cast<int>(i) * height(), lines[i], black);
    }
    void icon(int x, int y, const std::vector<RgbColor>& pixels, const std::vector<bool>& mask) const {
        if (pixels.empty()) return;
        for (int iy = 0; iy < 32; ++iy)
            for (int ix = 0; ix < 32; ++ix) {
                const auto i = static_cast<std::size_t>(iy * 32 + ix);
                if (mask[i]) continue;
                fill(canvas, x + ix, y + iy, 1, 1, nearest(canvas.palette, pixels[i].r, pixels[i].g, pixels[i].b));
            }
    }
};

} // namespace

ShellMessageBox::ShellMessageBox(const std::string& text, const VfxFont& font, std::span<const std::uint8_t> shell_dll,
    std::optional<WinFont> dialog_font)
    : font_(font), dialog_font_(std::move(dialog_font)) {
    // FUN_10002c19: up to '#', lines split at '|'.
    std::size_t at = 0;
    std::vector<std::string> lines;
    while (at < text.size() && text[at] != '#') {
        std::string line;
        while (at < text.size() && text[at] != '|' && text[at] != '#') line += text[at++];
        if (at < text.size() && text[at] == '|') ++at;
        lines.push_back(line);
    }
    if (lines.size() == 1) lines_[1] = lines[0];
    else for (std::size_t i = 0; i < std::min<std::size_t>(lines.size(), 3); ++i) lines_[i] = lines[i];
    // The buttons after '#' are only counted.
    int buttons = 0;
    while (at < text.size()) {
        do ++at; while (at < text.size() && text[at] != '|');
        ++buttons;
    }
    yes_no_ = buttons == 2;
    // The DIALOG templates 0x80 and 0x81 ask for MS Sans Serif 8 and 9; at 96 dpi GDI gives
    // both the 13-pixel face, so they share its base units.
    const int unit_x = dialog_font_ ? dialog_font_->average_width() : 6;
    const int unit_y = dialog_font_ ? dialog_font_->height : 13;
    const auto dialog_x = [&](int units) { return mul_div(units, unit_x, 4); };
    const auto dialog_y = [&](int units) { return mul_div(units, unit_y, 8); };
    const std::array<int, 4> box = yes_no_ ? std::array{125, 90, 172, 85} : std::array{125, 90, 171, 84};
    const auto rect = [&](const std::array<int, 4>& r) { return Rect{dialog_x(r[0]), dialog_y(r[1]), dialog_x(r[2]), dialog_y(r[3])}; };
    const auto client = rect(box);
    // DS_MODALFRAME's 3-pixel frame and the 18-pixel caption around the client area.
    window_ = {client.x, client.y, client.w + 6, client.h + 6 + 18};
    client_ = {window_.x + 3, window_.y + 3 + 18, client.w, client.h};
    const auto place = [&](const std::array<int, 4>& r, std::string label, int id) {
        auto c = rect(r);
        c.x += client_.x;
        c.y += client_.y;
        controls_.push_back({c, std::move(label), id});
    };
    if (yes_no_) {
        place({26, 59, 50, 14}, "&Yes", 6);
        place({94, 59, 50, 14}, "&No", 7);
        place({62, 15, 103, 9}, lines_[0], 1005);
        place({62, 26, 103, 7}, lines_[1], 1006);
        place({62, 37, 103, 10}, lines_[2], 1007);
        icon_rect_ = rect({27, 20, 18, 20});
    } else {
        place({60, 57, 50, 14}, "OK", 1);
        place({59, 14, 112, 9}, lines_[0], 1005);
        place({59, 25, 112, 9}, lines_[1], 1006);
        place({59, 37, 112, 9}, lines_[2], 1007);
        icon_rect_ = rect({25, 19, 18, 20});
    }
    icon_rect_.x += client_.x;
    icon_rect_.y += client_.y;
    load_icon_103(shell_dll, icon_, icon_mask_);
}

std::optional<int> ShellMessageBox::click(int x, int y) const {
    for (const auto& c : controls_) {
        if (c.id >= 1000 || x < c.rect.x || y < c.rect.y || x >= c.rect.x + c.rect.w || y >= c.rect.y + c.rect.h) continue;
        return c.id == 7 ? 1 : 0; // FUN_10002d8e: IDOK and IDYES end with 0, IDNO with 1.
    }
    return std::nullopt;
}

std::optional<int> ShellMessageBox::key(char c) const {
    if (c == '\r' || c == ' ') return 0; // The default button (BS_DEFPUSHBUTTON), which has the focus.
    if (yes_no_ && (c == 'y' || c == 'Y')) return 0;
    if (yes_no_ && (c == 'n' || c == 'N')) return 1;
    return std::nullopt; // Escape sends IDCANCEL, which FUN_10002d8e ignores.
}

void ShellMessageBox::draw(ShellCanvas& canvas) const {
    const DialogInk ink(canvas, font_, dialog_font_);
    ink.frame(window_.x, window_.y, window_.w, window_.h, "MECHWARRIOR 2");
    for (const auto& c : controls_) {
        if (c.id >= 1000) ink.text(c.rect.x, c.rect.y, c.text, ink.black); // SS_LEFT statics
        else ink.button(c.rect.x, c.rect.y, c.rect.w, c.rect.h, c.text, c.id != 7); // "&No" is not the default
    }
    ink.icon(icon_rect_.x, icon_rect_.y, icon_, icon_mask_); // SS_ICON: the icon at its size, from the corner
}

ShellDialog::ShellDialog(std::span<const std::uint8_t> shell_dll, std::uint16_t id, const VfxFont& font,
    std::optional<WinFont> dialog_font)
    : id_(id), font_(font), dialog_font_(std::move(dialog_font)) {
    const auto t = pe_resource(shell_dll, 5, id);
    if (t.size() < 18) throw std::runtime_error("no DIALOG " + std::to_string(id) + " in MW2SHELL.DLL");
    std::size_t at = 0;
    const auto u16 = [&] { const auto v = le16(t, at); at += 2; return v; };
    const auto s16 = [&] { return static_cast<std::int16_t>(u16()); };
    const auto wide = [&] {
        std::string out;
        for (auto c = u16(); c != 0; c = u16()) out += c < 0x80 ? static_cast<char>(c) : '?';
        return out;
    };
    const auto name = [&]() -> std::string { // sz_Or_Ord
        const auto first = le16(t, at);
        if (first == 0) { at += 2; return {}; }
        if (first == 0xffff) { at += 4; return "#" + std::to_string(le16(t, at - 2)); }
        return wide();
    };
    const auto style = le32(t, 0);
    at = 8;
    const auto count = u16();
    const int x = s16(), y = s16(), cx = s16(), cy = s16();
    (void)name();           // Menu
    (void)name();           // Class
    title_ = wide();
    if (style & 0x40) {     // DS_SETFONT: point size and face (MS Sans Serif 8 throughout).
        (void)u16();
        (void)wide();
    }
    const int unit_x = dialog_font_ ? dialog_font_->average_width() : 6;
    const int unit_y = dialog_font_ ? dialog_font_->height : 13;
    const auto rect = [&](int rx, int ry, int rw, int rh) {
        return Rect{mul_div(rx, unit_x, 4), mul_div(ry, unit_y, 8), mul_div(rw, unit_x, 4), mul_div(rh, unit_y, 8)};
    };
    const auto client = rect(x, y, cx, cy);
    window_ = {client.x, client.y, client.w + 6, client.h + 6 + 18}; // The frame and caption
    client_ = {window_.x + 3, window_.y + 3 + 18, client.w, client.h};
    for (std::uint16_t i = 0; i < count; ++i) {
        at = (at + 3) & ~std::size_t{3};
        const auto control_style = le32(t, at);
        at += 8;
        const int ix = s16(), iy = s16(), icx = s16(), icy = s16();
        const int control_id = u16();
        const auto kind_name = name();
        const auto text = name();
        at += 2 + le16(t, at);  // Creation data
        Control c;
        c.rect = rect(ix, iy, icx, icy);
        c.rect.x += client_.x;
        c.rect.y += client_.y;
        c.text = text;
        c.id = control_id;
        if (kind_name == "#128") { // BUTTON
            const auto type = control_style & 0xf;
            c.kind = type == 1 ? Kind::DefaultPush : type == 3 ? Kind::CheckBox : Kind::Push;
        } else if (kind_name == "#130") { // STATIC
            const auto type = control_style & 0xf;
            c.kind = type == 3 ? Kind::Icon : Kind::Static;
            c.centre = type == 1;
        } else continue;
        controls_.push_back(std::move(c));
    }
    load_icon_103(shell_dll, icon_, icon_mask_);
}

std::optional<int> ShellDialog::click(int x, int y) {
    for (auto& c : controls_) {
        if (c.kind == Kind::Static || c.kind == Kind::Icon) continue;
        if (x < c.rect.x || y < c.rect.y || x >= c.rect.x + c.rect.w || y >= c.rect.y + c.rect.h) continue;
        if (c.kind == Kind::CheckBox) c.checked = !c.checked;
        return c.id;
    }
    return std::nullopt;
}

std::optional<int> ShellDialog::key(char c) const {
    if (c != '\r' && c != ' ') return std::nullopt;
    for (const auto& control : controls_)
        if (control.kind == Kind::DefaultPush) return control.id;
    return std::nullopt;
}

bool ShellDialog::checked(int id) const noexcept {
    for (const auto& c : controls_)
        if (c.id == id) return c.checked;
    return false;
}

void ShellDialog::check(int id, bool on) noexcept {
    for (auto& c : controls_)
        if (c.id == id) c.checked = on;
}

void ShellDialog::draw(ShellCanvas& canvas) const {
    const DialogInk ink(canvas, font_, dialog_font_);
    ink.frame(window_.x, window_.y, window_.w, window_.h, title_);
    for (const auto& c : controls_) {
        const auto& r = c.rect;
        switch (c.kind) {
        case Kind::Push:
        case Kind::DefaultPush: ink.button(r.x, r.y, r.w, r.h, c.text, c.kind == Kind::DefaultPush); break;
        case Kind::CheckBox: ink.check_box(r.x, r.y, r.h, c.text, c.checked); break;
        case Kind::Static: ink.wrapped(r.x, r.y, r.w, c.text, c.centre); break;
        case Kind::Icon: ink.icon(r.x, r.y, icon_, icon_mask_); break;
        }
    }
}

ShellCombatVariables::ShellCombatVariables(const MPackDatabase& database, const std::filesystem::path& directory,
    std::span<const std::uint8_t> sound_cfg, std::span<const std::uint8_t> difficulty_cfg,
    const DisplaySettings& display, ControlScheme controls)
    : display_(display), controls_(controls), background_(decode_pcx(database.unpack(3))),
      font_(parse_vfx_font(database.raw(0x1b))), slider_(parse_vfx_shape_table(database.raw(8))) {
    // fread of 0x3c / 0x17 bytes: a short or missing file leaves the rest as it was (zero).
    std::copy_n(sound_cfg.begin(), std::min(sound_cfg.size(), sound_.size()), sound_.begin());
    std::copy_n(difficulty_cfg.begin(), std::min(difficulty_cfg.size(), difficulty_.size()), difficulty_.begin());
    logo_ = open_slot(directory, "amwlogo1", 0x78, 4, 8); // FUN_10007d82, looping (FUN_1000801b)
}

const std::vector<ShellCombatVariables::Row>& ShellCombatVariables::rows() noexcept {
    using K = Row::Kind;
    // 0x10078ed0: the value rows centre their text in x 393..492; the sliders are 285 wide.
    static const std::vector<Row> table{
        {393, 219, 100, K::Level, 5, true},             // DIFFICULTY (0x10087f95)
        {393, 239, 100, K::OnOff, 4, true},             // HEAT TRACKING (0x10087f94, a byte)
        {393, 277, 100, K::OnOff, 0x14, false},         // OBJECT TEXTURES (0x10087f64)
        {393, 297, 100, K::OnOff, 0x18, false},         // TERRAIN TEXTURES
        {393, 317, 100, K::HighLow, 0x1c, false},       // DISPLAY DETAIL
        {393, 337, 100, K::HighLow, 0x20, false},       // OBJECT DENSITY
        {393, 357, 100, K::OnOff, 0x24, false},         // CHUNKY EXPLOSIONS
        {393, 416, 100, K::Dishonorable, 1, true},      // INVULNERABILITY (0x10087f91)
        {393, 436, 100, K::Dishonorable, 0, true},      // UNLIMITED AMMO (0x10087f90)
        {393, 456, 100, K::DishonorableOff, 3, true},   // NO COLLISION DAMAGE (0x10087f93, set means off)
        {335, 128, 285, K::Volume, 0x0c, false},        // MUSIC (0x10087f5c)
        {335, 152, 285, K::Volume, 0x04, false},        // EFFECTS (0x10087f54)
        {335, 176, 285, K::Volume, 0x08, false},        // VOICE (0x10087f58)
    };
    return table;
}

std::int32_t ShellCombatVariables::value(const Row& row) const noexcept {
    if (row.difficulty) return difficulty_[static_cast<std::size_t>(row.offset)];
    const auto at = static_cast<std::size_t>(row.offset);
    return static_cast<std::int32_t>(sound_[at] | sound_[at + 1] << 8 | sound_[at + 2] << 16 |
        static_cast<std::uint32_t>(sound_[at + 3]) << 24);
}

void ShellCombatVariables::set(const Row& row, std::int32_t v) noexcept {
    if (row.difficulty) { difficulty_[static_cast<std::size_t>(row.offset)] = static_cast<std::uint8_t>(v); return; }
    for (int i = 0; i < 4; ++i) sound_[static_cast<std::size_t>(row.offset + i)] = static_cast<std::uint8_t>(static_cast<std::uint32_t>(v) >> (8 * i));
}

bool ShellCombatVariables::click(int x, int y) {
    // The port's display rows share the value rows' band (x 393..492, 20 high).
    if (x >= 393 && x < 493 && y >= kResolutionRowY && y < kResolutionRowY + 20) {
        const auto presets = display_resolution_presets();
        const auto current = std::find(presets.begin(), presets.end(), std::pair{display_.width, display_.height});
        const auto next = current == presets.end() || current + 1 == presets.end() ? presets.begin() : current + 1;
        std::tie(display_.width, display_.height) = *next;
        return false;
    }
    if (x >= 393 && x < 493 && y >= kDisplayRowY && y < kDisplayRowY + 20) {
        display_.fullscreen = !display_.fullscreen;
        return false;
    }
    if (x >= 393 && x < 493 && y >= kControlsRowY && y < kControlsRowY + 18) { // Up to OBJECT TEXTURES' band.
        controls_ = controls_ == ControlScheme::Modern ? ControlScheme::Classic : ControlScheme::Modern;
        return false;
    }
    // FUN_10013b5b: the row whose band holds the point (the text rows are 20 apart, the
    // sliders 21 high).
    for (const auto& row : rows()) {
        const int h = row.kind == Row::Kind::Volume ? 21 : 20;
        if (x < row.x || x >= row.x + row.w || y < row.y || y >= row.y + h) continue;
        const auto v = value(row);
        switch (row.kind) {
        case Row::Kind::Level: set(row, v + 1 > 2 ? 0 : v + 1); break;    // FUN_100024a9
        case Row::Kind::Volume: {                                         // FUN_10002673
            const auto next = std::clamp(x - (row.x + 0xf), 0, 0x100) << 8;
            set(row, next);
            return std::abs(next - v) > 0x9ff && row.offset == 0x04;      // The effects slider's preview
        }
        default: set(row, v == 0 ? 1 : 0); break;                         // FUN_1000251f / FUN_100024e0
        }
        return false;
    }
    return false;
}

void ShellCombatVariables::advance(double ms) {
    if (logo_) logo_->advance(ms);
}

ShellCanvas ShellCombatVariables::render() const {
    ShellCanvas canvas;
    canvas.pixels = background_.pixels;
    canvas.palette = background_.palette;
    const auto fill = [&](int x0, int y0, int w, int h) { // FUN_1001f353 with fill 0
        for (int y = y0; y < y0 + h; ++y)
            for (int x = x0; x < x0 + w; ++x) canvas.pixels[static_cast<std::size_t>(y * ShellCanvas::kWidth + x)] = 0;
    };
    fill(0x177, 0x7c, 0x102, 0x160);
    fill(335, 128, 285, 78);                         // FUN_100025b0: the sliders' band
    if (logo_) logo_->draw(canvas);
    const auto shape = [&](std::size_t frame, int x0, int y0) { // FUN_1001f559
        if (frame >= slider_.shapes.size()) return;
        const auto& s = slider_.shapes[frame];
        for (int y = 0; y < s.height; ++y)
            for (int x = 0; x < s.width; ++x) {
                const auto i = static_cast<std::size_t>(y * s.width + x);
                const int px = x0 + x, py = y0 + y;
                if (!s.opaque_mask[i] || px < 0 || py < 0 || px >= ShellCanvas::kWidth || py >= ShellCanvas::kHeight) continue;
                canvas.pixels[static_cast<std::size_t>(py * ShellCanvas::kWidth + px)] = s.pixels[i];
            }
    };
    const auto plain = identity_remap(); // FUN_100175ce with no remap, font 0x1b
    for (const auto& row : rows()) {
        const auto v = value(row);
        const int centre = row.x + row.w / 2;
        switch (row.kind) {
        case Row::Kind::Level: {
            static constexpr std::array<const char*, 3> kLevels{"~EASY", "~MEDIUM", "~HARD"}; // 0x10078ec0
            draw_shell_text(canvas, font_, centre, row.y, kLevels[static_cast<std::size_t>(std::clamp(v, 0, 2))], plain);
            break;
        }
        case Row::Kind::OnOff: draw_shell_text(canvas, font_, centre, row.y, v ? "~ON" : "~OFF", plain); break;
        case Row::Kind::HighLow: draw_shell_text(canvas, font_, centre, row.y, v ? "~HIGH" : "~LOW", plain); break;
        case Row::Kind::Dishonorable: // "ON (Dishonorable)" starts 14 left of the centre.
            if (v) draw_shell_text(canvas, font_, centre - 0xe, row.y, "ON (Dishonorable)", plain);
            else draw_shell_text(canvas, font_, centre, row.y, "~OFF", plain);
            break;
        case Row::Kind::DishonorableOff:
            if (!v) draw_shell_text(canvas, font_, centre - 0xe, row.y, "ON (Dishonorable)", plain);
            else draw_shell_text(canvas, font_, centre, row.y, "~OFF", plain);
            break;
        case Row::Kind::Volume: // FUN_100025e8: the track, then the knob at x + v / 256 + 8
            shape(1, row.x, row.y);
            shape(0, row.x + v / 256 + 8, row.y - 1);
            break;
        }
    }
    // The port's display rows: labels ending where the picture's labels end (x 361), values
    // centred on the value column.
    const auto label = [&](int y, const std::string& text) {
        draw_shell_text(canvas, font_, 361 - shell_text_width(font_, text), y, text, plain);
    };
    label(kResolutionRowY, "RESOLUTION");
    draw_shell_text(canvas, font_, 443, kResolutionRowY,
        "~" + format_display_resolution(display_.width, display_.height), plain);
    label(kDisplayRowY, "DISPLAY");
    draw_shell_text(canvas, font_, 443, kDisplayRowY, display_.fullscreen ? "~FULLSCREEN" : "~WINDOW", plain);
    label(kControlsRowY, "CONTROLS");
    draw_shell_text(canvas, font_, 443, kControlsRowY, controls_ == ControlScheme::Modern ? "~MODERN" : "~CLASSIC", plain);
    return canvas;
}

ShellHallOfHonor::ShellHallOfHonor(const MPackDatabase& database, const std::filesystem::path& directory,
    std::span<const PilotRecord> pilots)
    : background_(decode_pcx(database.unpack(2))), header_font_(parse_vfx_font(database.raw(0x1c))),
      row_font_(parse_vfx_font(database.raw(0x20))) {
    logo_ = open_slot(directory, "amwlogo1", 0x78, 4, 8);
    std::vector<const PilotRecord*> order;
    for (const auto& p : pilots) order.push_back(&p);
    // FUN_100034c0 under qsort: rank, then honor, then campaign position, larger first.
    std::stable_sort(order.begin(), order.end(), [](const PilotRecord* a, const PilotRecord* b) {
        if (a->rank != b->rank) return a->rank > b->rank;
        if (a->honor != b->honor) return a->honor > b->honor;
        return a->mission > b->mission;
    });
    static constexpr std::array<const char*, 3> kClans{"Wolf", "Jade Falcon", "Ghost Bear"}; // 0x10087b58
    for (std::size_t i = 0; i < std::min<std::size_t>(order.size(), 8); ++i) {
        const auto& p = *order[i];
        if (!p.exists) continue;
        Row row;
        row.pilot = std::string(p.name.data(), strnlen(p.name.data(), p.name.size()));
        row.clan = p.clan >= 0 && p.clan < 3 ? kClans[static_cast<std::size_t>(p.clan)] : "";
        row.rank = shell_rank_name(p.rank) ? shell_rank_name(p.rank) : "";
        row.honor = std::to_string(p.honor);                                   // "%d"
        row.kills = std::to_string(p.kills);
        row.hit = p.shots == 0 ? "-" : std::to_string(p.hits * 100 / p.shots) + "%"; // "%d%%"
        const auto campaign = shell_campaign(p.clan);
        if (p.mission == 0 || static_cast<std::size_t>(p.mission) > campaign.size()) row.last_mission = "----";
        else row.last_mission = campaign[static_cast<std::size_t>(p.mission - 1)].title;
        rows_.push_back(std::move(row));
    }
}

void ShellHallOfHonor::advance(double ms) {
    if (logo_) logo_->advance(ms);
}

ShellCanvas ShellHallOfHonor::render() const {
    ShellCanvas canvas;
    canvas.pixels = background_.pixels;
    canvas.palette = background_.palette;
    if (logo_) logo_->draw(canvas);
    const auto plain = identity_remap(); // FUN_1001f678 with no remap
    static constexpr std::array<int, 7> kColumns{0, 0x7d, 200, 0x145, 400, 0x1cc, 0x208};
    static constexpr std::array<const char*, 7> kHeaders{"Pilot", "Clan", "Rank", "Honor", "Kills", "Hit %", "Last Mission"};
    for (std::size_t c = 0; c < kColumns.size(); ++c) draw_shell_text(canvas, header_font_, kColumns[c], 0x96, kHeaders[c], plain);
    int y = 0xb6;
    for (const auto& row : rows_) {
        const std::array<const std::string*, 7> cells{&row.pilot, &row.clan, &row.rank, &row.honor, &row.kills, &row.hit,
            &row.last_mission};
        for (std::size_t c = 0; c < kColumns.size(); ++c) draw_shell_text(canvas, row_font_, kColumns[c], y, *cells[c], plain);
        y += 0x10;
    }
    return canvas;
}

ShellKeshik::ShellKeshik(const MPackDatabase& database, const std::filesystem::path& directory,
    std::span<const std::uint8_t> shell_dll)
    : background_(decode_pcx(database.unpack(5))), small_(parse_vfx_font(database.raw(0x20))),
      title_(parse_vfx_font(database.raw(0x1b))), label_(parse_vfx_font(database.raw(0x1c))) {
    logo_ = open_slot(directory, "amwlogo1", 0x78, 4, 8);
    // 0x1007fad8 in the DLL's data: 512 string pointers (image base 0x10000000).
    const auto read_va = [&](std::uint32_t va) -> std::optional<std::size_t> {
        if (shell_dll.size() < 0x40) return std::nullopt;
        const auto nt = le32(shell_dll, 0x3c);
        const auto sections = le16(shell_dll, nt + 6);
        const auto optional = nt + 0x18;
        const auto base = le32(shell_dll, optional + 0x1c);
        for (std::size_t i = 0; i < sections; ++i) {
            const auto at = optional + le16(shell_dll, nt + 0x14) + i * 40;
            const auto rva = va - base, start = le32(shell_dll, at + 12), size = le32(shell_dll, at + 16);
            if (rva >= start && rva < start + size) return le32(shell_dll, at + 20) + (rva - start);
        }
        return std::nullopt;
    };
    if (const auto table = read_va(0x1007fad8))
        for (std::size_t i = 0; i < 0x200; ++i) {
            const auto pointer = le32(shell_dll, *table + i * 4);
            std::string line;
            if (const auto at = pointer ? read_va(pointer) : std::nullopt)
                for (auto c = *at; c < shell_dll.size() && shell_dll[c]; ++c) line += static_cast<char>(shell_dll[c]);
            lines_.push_back(std::move(line));
        }
}

void ShellKeshik::advance(double ms) {
    if (logo_) logo_->advance(ms);
    for (clock_ += ms; clock_ >= kTickMs; clock_ -= kTickMs) {
        // FUN_1000f9d2: lines above y 105 drop off the front; the top moves up a pixel.
        int y = static_cast<int>(first_) * 0x14 + top_;
        for (auto i = first_; i < 0x200 && y < 0x1cc; ++i, y += 0x14)
            if (y < 0x69) first_ = i;
        --top_;
    }
}

ShellCanvas ShellKeshik::render() const {
    ShellCanvas canvas;
    canvas.pixels = background_.pixels;
    canvas.palette = background_.palette;
    const auto fill = [&](int y0, int h) {
        std::fill(canvas.pixels.begin() + y0 * ShellCanvas::kWidth, canvas.pixels.begin() + (y0 + h) * ShellCanvas::kWidth,
            std::uint8_t{0});
    };
    fill(0x7d, 0x14f);
    const auto plain = identity_remap();
    auto tinted = identity_remap(); // 0x1005bb00: 0 clear, glyph 1 in palette 0x10
    tinted[0] = 0xff;
    tinted[1] = 0x10;
    int y = static_cast<int>(first_) * 0x14 + top_;
    for (auto i = first_; i < 0x200 && i < lines_.size() && y < 0x1cc; ++i, y += 0x14) {
        const auto& line = lines_[i];
        if (y < 0x69 || line.empty()) continue;
        const VfxFont* font = &small_;
        const auto* remap = &plain;
        std::string text = line;
        if (line[0] == '<') { font = &title_; text = line.substr(1); }
        else if (line[0] == '>') { font = &label_; text = line.substr(1); }
        else if (line[0] == '~') { font = &title_; text = line.substr(1); remap = &tinted; }
        draw_shell_text(canvas, *font, 0x140 - shell_text_width(*font, text) / 2, y, text, *remap);
    }
    fill(0x69, 0x14);
    fill(0x1cc, 0x14);
    if (logo_) logo_->draw(canvas);
    return canvas;
}

struct ShellCockpitControls::Entry {
    int x{};
    std::uint32_t y{};                // A high bit: rows of the previous height plus the low nibble
    int w{-1}, h{-1};
    std::optional<std::string> text;  // nullopt: the draw function made no sprite
    int ink{};
    bool after_previous{};            // x is the previous sprite's right edge + 1 (param_1[-5] + 0x2d)
    bool fit_width{};                 // FUN_10009992 sets the width to its sprite's for a pair
    bool line{};                      // FUN_1000b4bd: a line down to y 470 in colour 0x10
    int id{-1};                       // The click (Click below)
};

namespace {

enum Click {
    kToggleDevice, kNoJoysticks, kControlPanel, kRefresh, kAccept, kCustom, kAbort, kCycleSet, kSign, kModifier,
    kControl, kSecond, kAxis, kScroll, kButton, kSelectDevice, kEditName, kReset, kLoad, kSave, kAcceptExit
};
constexpr int kClickShift = 8;        // id = click << 8 | argument
constexpr std::uint32_t kCcSame = 0x80000000u, kCcNext = 0x80000011u, kCcGap = 0x80000022u;
constexpr std::array<const char*, 31> kRowLabels{"Throttle ", "Chassis ", "Turret Turn", "Turret Tilt", "Eye Point ",
    "Eye Point ", "Eye Point ", "Recenter Torso", "Glance Left", "Glance Right", "Glance Up", "Glance Down",
    "Jump Jets On", "Jump Jets Front", "Jump Jets Back", "Jump Jets Left", "Jump Jets Right", "Fire Weapon",
    "Cycle Weapon", "Cycle Group", "Fire Group 1", "Fire Group 2", "Fire Group 3", "Group Toggle", "Target Next",
    "Target Prev", "Target Reticle", "Target Friendly", "Nearest Enemy", "Inspect Target", "Next Nav Point"}; // 0x1007a620
constexpr std::array<const char*, 8> kSigns{"-/+", "+/-", "L/R", "R/L", "D/U", "U/D", "I/O", "O/I"}; // 0x1007a9e0
constexpr std::array<int, 7> kSignKind{0, 1, 1, 2, 1, 2, 3};                                        // The rows' param[10]
constexpr std::array<const char*, 5> kModifiers{"~--", "~Ctrl", "~Alt", "~--", "~Shft"};            // 0x1007aa20
constexpr std::array<const char*, 4> kSets{"Primary Controls", "Secondary Controls", "Tertiary Controls",
    "Quaternary Controls"};                                                                         // 0x1007a9b0
constexpr std::array<const char*, 5> kSlots{"Default", "Custom 1", "Custom 2", "Custom 3", "Custom 4"}; // 0x1007aa70

bool nameable(const std::vector<std::string>& names, std::int32_t i) {
    return i >= 0 && static_cast<std::size_t>(i) < names.size() && !names[static_cast<std::size_t>(i)].empty() &&
        names[static_cast<std::size_t>(i)][0] != '*';
}

} // namespace

ShellCockpitControls::ShellCockpitControls(const MPackDatabase& database, const std::filesystem::path& directory,
    std::filesystem::path save_directory, std::span<const std::uint8_t> shell_dll, std::span<const GiddiJoystick> joysticks)
    : directory_(directory), save_directory_(std::move(save_directory)), font_(parse_vfx_font(database.raw(0x20))),
      palette_(decode_pcx(database.unpack(4)).palette), devices_(giddi_devices(joysticks, shell_dll)) {
    logo_ = open_slot(directory, "amwlogo1", 0x78, 4, 8);
    // FUN_1000d62f: the device table from the live devices, "NO CONFIG", config00, the count.
    for (std::size_t i = 0; i < devices_.size() && i < 16; ++i) {
        config_.devices[i].index = static_cast<std::int32_t>(i);
        std::memcpy(config_.devices[i].kind_bytes.data(), devices_[i].kind.data(), std::min<std::size_t>(devices_[i].kind.size(), 12));
    }
    std::memcpy(config_.name_bytes.data(), "NO CONFIG", 10);
    reset_bindings();
    load(0);
    count_devices();
}

std::optional<std::vector<std::uint8_t>> ShellCockpitControls::read(const std::string& name) const {
    for (const auto& folder : {save_directory_, directory_}) {
        std::error_code error;
        for (const auto& sub : std::filesystem::directory_iterator(folder, error)) {
            auto dir = sub.path().filename().string();
            for (auto& c : dir) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (dir != "giddi" || !sub.is_directory()) continue;
            for (const auto& file : std::filesystem::directory_iterator(sub.path(), error)) {
                auto n = file.path().filename().string();
                for (auto& c : n) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (n == name) {
                    std::ifstream in(file.path(), std::ios::binary);
                    return std::vector<std::uint8_t>((std::istreambuf_iterator<char>(in)), {});
                }
            }
        }
    }
    return std::nullopt;
}

void ShellCockpitControls::write(const std::string& name, std::span<const std::uint8_t> bytes) const {
    std::filesystem::create_directories(save_directory_ / "giddi");
    std::ofstream(save_directory_ / "giddi" / name, std::ios::binary)
        .write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

CockpitBinding& ShellCockpitControls::row_binding(std::size_t action) noexcept {
    return config_.bindings[static_cast<std::size_t>(set_) * 37 + action];
}

const CockpitBinding& ShellCockpitControls::row(std::size_t action) const noexcept {
    return config_.bindings[static_cast<std::size_t>(set_) * 37 + action];
}

void ShellCockpitControls::reset_bindings() { // FUN_1000cb4b
    for (std::size_t i = 0; i < config_.bindings.size(); ++i) config_.bindings[i] = unbound_binding(i % 37);
    set_ = 0;
    slot_ = 0;
}

void ShellCockpitControls::count_devices() { // FUN_1000c51c
    for (std::size_t i = 0; i < used_.size(); ++i) used_[i] = i < devices_.size() && devices_[i].name == "keyboard";
    for (std::size_t i = 0; i < config_.bindings.size(); ++i) {
        auto& b = config_.bindings[i];
        if (b.device < 0) continue;
        if (static_cast<std::size_t>(b.device) < devices_.size()) {
            // DAT_100587e0 has 16 entries; a device past them (15 joysticks) cannot be marked.
            if (static_cast<std::size_t>(b.device) < used_.size()) used_[static_cast<std::size_t>(b.device)] = true;
        }
        else b = {i < 7 ? 0 : 1, -1, 0, 0, -1, -1}; // FUN_1000cade with the raw index
    }
    used_count_ = 0;
    for (std::size_t i = 0; i < used_.size(); ++i) {
        if (i >= devices_.size() || !used_[i] || used_count_ > 3) used_[i] = false;
        else {
            ++used_count_;
            current_ = static_cast<std::int32_t>(i);
        }
    }
}

bool ShellCockpitControls::load(int slot) { // FUN_1000d033
    slot_ = slot;
    char name[32];
    std::snprintf(name, sizeof name, "config%02d.cpc", slot);
    const auto bytes = read(name);
    if (!bytes || bytes->size() < 0xf20) return false;
    config_ = decode_control_config(*bytes);
    attach_cockpit_devices(config_, devices_);
    count_devices();
    set_ = 0;
    return true;
}

std::string ShellCockpitControls::save(int slot) { // FUN_1000d147
    slot_ = slot;
    const auto name = config_.name();
    char buffer[64];
    if (slot != 0) {
        if (name == "Default Config" || name.compare(0, 15, "Custom Config #") == 0) {
            std::snprintf(buffer, sizeof buffer, "Custom Config #%d", slot);
            std::memcpy(config_.name_bytes.data(), buffer, std::strlen(buffer) + 1);
        }
    }
    std::snprintf(buffer, sizeof buffer, "config%02d.cpc", slot);
    write(buffer, encode_control_config(config_));
    if (slot == 0) return {};
    std::snprintf(buffer, sizeof buffer, "Configuration %d Saved.#Ok", slot);
    return buffer;
}

void ShellCockpitControls::merge_defaults() { // FUN_1000d2fc
    const auto saved = current_;
    reset_bindings();
    for (std::size_t i = 0; i < 16; ++i) {
        if (!used_[i]) continue;
        current_ = static_cast<std::int32_t>(i);
        // FUN_1000cd74: giddi\<class>.cpc, its name and device table in place of ours.
        const auto bytes = read(devices_[i].kind + ".cpc");
        if (!bytes || bytes->size() < 0xf20) continue;
        auto file = decode_control_config(*bytes);
        attach_cockpit_devices(file, devices_);
        config_.name_bytes = file.name_bytes;
        config_.devices = file.devices;
        for (std::size_t set = 0; set < 4; ++set)
            for (std::size_t action = 0; action < 37; ++action) {
                const auto& loaded = file.bindings[set * 37 + action];
                if (loaded.device != current_) continue;
                // The first set whose binding differs: a free one takes it, a bound one passes.
                for (std::size_t k = 0; k < 4; ++k) {
                    auto& mine = config_.bindings[k * 37 + action];
                    const bool same = mine.device == loaded.device && mine.type == loaded.type &&
                        mine.modifiers == loaded.modifiers && mine.control == loaded.control &&
                        mine.second_control == loaded.second_control && mine.second_modifiers == loaded.second_modifiers;
                    if (same) break;
                    if (mine.device < 0) {
                        mine = loaded;
                        break;
                    }
                }
            }
        set_ = 0;
    }
    std::memcpy(config_.name_bytes.data(), "Default Config", 15);
    current_ = saved;
}

std::vector<ShellCockpitControls::Entry> ShellCockpitControls::entries() const {
    std::vector<Entry> e;
    const auto text = [](std::string t) { return std::optional<std::string>(std::move(t)); };
    const auto click = [](Click c, int argument = 0) { return static_cast<int>(c) << kClickShift | (argument & 0xff); };
    const auto device_name = [&](std::size_t i) -> std::optional<std::string> { // FUN_1000b1ff / FUN_1000b0dc
        if (i >= devices_.size()) return std::nullopt;
        auto name = devices_[i].display;
        while (shell_text_width(font_, name) > 0xaf && name.size() > 4) name = name.substr(0, name.size() - 4) + "...";
        return name;
    };
    e.push_back({172, 120, -1, -1, std::nullopt, 0, false, false, true});
    e.push_back({477, 120, -1, -1, std::nullopt, 0, false, false, true});
    if (page_ == 0) { // 0x1007ca90
        e.push_back({0, 110, -1, -1, text("Current Config:"), 2});
        e.push_back({80, kCcSame, -1, -1, text(config_.name()), 2});
        e.push_back({0, kCcGap, -1, -1, text("SELECT INPUT DEVICES"), 2});
        for (std::size_t i = 0; i < 12; ++i) {
            int ink = used_[i] ? 1 : used_count_ > 3 ? 2 : 0;
            e.push_back({0, i == 0 ? kCcGap : kCcNext, 100, -1, device_name(i), ink, false, false, false,
                click(kToggleDevice, static_cast<int>(i))});
        }
        e.push_back({0, kCcNext, 100, -1, devices_.size() < 3 ? text("No joysticks configured") : std::nullopt, 1, false,
            false, false, click(kNoJoysticks)});
        e.push_back({0, kCcGap, 100, -1, text("JOYSTICK CONTROL PANEL"), 0, false, false, false, click(kControlPanel)});
        e.push_back({0, kCcGap, 100, -1, text("REFRESH"), 0, false, false, false, click(kRefresh)});
        e.push_back({0, 400, 100, -1, text("ACCEPT"), 0, false, false, false, click(kAccept)});
        e.push_back({0, 420, 100, -1, text("CUSTOM CONFIGURATION"), 0, false, false, false, click(kCustom)});
        e.push_back({0, 440, 100, -1, text("ABORT"), 0, false, false, false, click(kAbort)});
        return e;
    }
    // 0x1007ac70: the binding grid.
    const auto* current = current_ >= 0 && static_cast<std::size_t>(current_) < devices_.size()
        ? &devices_[static_cast<std::size_t>(current_)] : nullptr;
    e.push_back({175, 110, -1, -1, text("GAME CONTROLS"), 2});
    e.push_back({325, kCcSame, -1, -1, text(kSets[static_cast<std::size_t>(set_)]), 0, false, false, false, click(kCycleSet)});
    for (std::size_t r = 0; r < kRowLabels.size(); ++r) {
        const auto& b = row(r);
        e.push_back({175, r == 0 ? kCcGap : kCcNext, -1, -1, text(kRowLabels[r]), 2});
        if (r < 7) // FUN_10009dfe
            e.push_back({225, kCcSame, -1, -1,
                text(kSigns[static_cast<std::size_t>(kSignKind[r] * 2 + ((b.modifiers & 0x80000000u) ? 1 : 0))]), 0, true,
                false, false, click(kSign, static_cast<int>(r))});
        e.push_back({260, kCcSame, 20, -1, text(kModifiers[std::min<std::size_t>(b.modifiers & 7, 4)]), 0, false, false,
            false, click(kModifier, static_cast<int>(r))});
        // FUN_10009992: "<device> <control>", the keyboard as "key".
        const auto* d = b.device >= 0 && static_cast<std::size_t>(b.device) < devices_.size()
            ? &devices_[static_cast<std::size_t>(b.device)] : nullptr;
        std::string cell = "----";
        if (d) {
            const auto& names = b.type == 0 ? d->axes : d->buttons;
            cell = (d->name == "keyboard" ? std::string("key") : d->name) + " " +
                (nameable(names, b.control) ? names[static_cast<std::size_t>(b.control)] : std::string("----"));
        }
        const bool picked = static_cast<int>(r) == selected_;
        e.push_back({285, kCcSame, 100, -1, text(cell), picked && half_ == 0 ? 1 : 0, false, b.type == 2, false,
            click(kControl, static_cast<int>(r))});
        if (r < 7) { // FUN_10009b96: "/<second control>" for a pair
            std::optional<std::string> second;
            if (d && b.type == 2)
                second = "/" + (nameable(d->buttons, b.second_control) ? d->buttons[static_cast<std::size_t>(b.second_control)]
                                                                      : std::string("----"));
            e.push_back({345, kCcSame, 50, -1, second, picked && half_ == 1 ? 1 : 0, true, false, false,
                click(kSecond, static_cast<int>(r))});
        }
    }
    // The current device's controls (FUN_1000affe: "Joystick N" or its name).
    std::optional<std::string> header;
    if (current) {
        if (current->name.compare(0, 8, "joystick") == 0) {
            const auto digit = current->name.find_first_of("1234567890");
            header = "Joystick " + (digit == std::string::npos ? std::string() : current->name.substr(digit));
        } else header = current->display;
    }
    e.push_back({480, 110, -1, -1, header, 2});
    e.push_back({480, kCcGap, -1, -1, text("Directional"), 2});
    const int selected_type = selected_ >= 0 ? row(static_cast<std::size_t>(selected_)).type : -1;
    for (std::size_t a = 0; a < 7; ++a) { // FUN_1000a8db
        std::optional<std::string> axis;
        if (current && a < current->axes.size() && !current->axes[a].empty() && a < current->axis_descriptions.size() &&
            !current->axis_descriptions[a].empty())
            axis = current->axis_descriptions[a];
        e.push_back({480, a == 0 ? kCcGap : kCcNext, 100, -1, axis, selected_ < 0 || selected_type == 1 ? 2 : 0, false,
            false, false, click(kAxis, static_cast<int>(a))});
    }
    e.push_back({480, kCcGap, -1, -1, text("Buttons"), 2});
    const int buttons = current ? static_cast<int>(current->buttons.size()) : 0;
    e.push_back({600, kCcGap, 10, -1, buttons >= 0x13 ? text("\x01") : std::nullopt, scroll_ == 0 ? 2 : 0, false, false,
        false, click(kScroll, -1)});
    for (int k = 0; k < 18; ++k) { // FUN_1000a9f5
        const int i = k + scroll_;
        std::optional<std::string> label;
        int ink = 0;
        if (current && i < buttons) {
            const auto& name = current->buttons[static_cast<std::size_t>(i)];
            const auto& description = static_cast<std::size_t>(i) < current->button_descriptions.size()
                ? current->button_descriptions[static_cast<std::size_t>(i)] : std::string();
            if (name.empty() || description.empty()) { label = "----"; ink = 2; }
            else { label = description; if (name[0] == '*') ink = 2; }
            if (selected_ < 0) ink = 2;
        }
        e.push_back({480, k == 0 ? kCcSame : kCcNext, 100, -1, label, ink, false, false, false, click(kButton, k)});
    }
    e.push_back({600, kCcSame, 10, -1, buttons >= 0x13 ? text("\x02") : std::nullopt,
        scroll_ >= buttons - 0x12 ? 2 : 0, false, false, false, click(kScroll, 1)});
    // The devices and the configuration files.
    e.push_back({0, 110, -1, -1, text("INPUT DEVICES"), 2});
    for (std::size_t i = 0; i < 12; ++i) {
        int ink = !used_[i] ? 2 : 0;
        if (static_cast<std::int32_t>(i) == current_) ink = 1;
        e.push_back({0, i == 0 ? kCcGap : kCcNext, 100, -1, device_name(i), ink, false, false, false,
            click(kSelectDevice, static_cast<int>(i))});
    }
    e.push_back({0, kCcGap, -1, -1, text("Current Config:"), 2});
    e.push_back({90, kCcSame, -1, -1, text(kSlots[static_cast<std::size_t>(std::clamp(slot_, 0, 4))]), 2});
    e.push_back({20, kCcNext, 150, -1, text(config_.name() + (editing_ ? "_" : "")), 0, false, false, false, click(kEditName)});
    e.push_back({0, kCcGap, -1, -1, text("RESET DEFAULTS"), 0, false, false, false, click(kReset)});
    for (int n = 1; n <= 4; ++n)
        e.push_back({0, n == 1 ? kCcGap : kCcNext, -1, -1, text("Load Custom " + std::to_string(n)), 0, false, false,
            false, click(kLoad, n)});
    for (int n = 1; n <= 4; ++n)
        e.push_back({0, n == 1 ? kCcGap : kCcNext, -1, -1, text("Save Custom " + std::to_string(n)), 0, false, false,
            false, click(kSave, n)});
    e.push_back({0, kCcGap, -1, -1, text("ACCEPT CONFIG AND EXIT"), 0, false, false, false, click(kAcceptExit)});
    e.push_back({0, kCcGap, -1, -1, text("ABORT"), 0, false, false, false, click(kAbort)});
    return e;
}

std::vector<ShellCockpitControls::Cell> ShellCockpitControls::layout(const std::vector<Entry>& list) const {
    std::vector<Cell> out;
    int previous_y = 0, previous_h = 0, previous_right = 0;
    const int text_h = static_cast<int>(font_.point_height);
    for (const auto& e : list) { // FUN_1000fe1d, then the draw functions' adjustments
        int y = static_cast<int>(e.y);
        if (e.y & 0x80000000u) y = static_cast<int>((e.y & 0xff0) >> 4) * previous_h + static_cast<int>(e.y & 0xf) + previous_y;
        int x = e.after_previous ? previous_right : e.x;
        int sprite_x = x, sprite_w = 0;
        if (e.text) {
            auto body = *e.text;
            if (!body.empty() && body[0] == '~') {
                body.erase(body.begin());
                sprite_w = shell_text_width(font_, body);
                sprite_x = x + (e.w > 0 ? e.w / 2 : 0) - sprite_w / 2;
            } else sprite_w = shell_text_width(font_, body);
        }
        int w = e.w, h = e.h;
        if (e.fit_width && e.text) w = sprite_w;
        if (w == -1) w = e.text ? sprite_w : 0;
        if (h == -1) h = e.text ? text_h : previous_h;
        previous_y = y;
        previous_h = h;
        if (e.text) previous_right = sprite_x + sprite_w;
        out.push_back({x, y, w, h, e.text.value_or(""), e.ink, e.line, e.id >= 0, e.id});
    }
    return out;
}

std::vector<ShellCockpitControls::Cell> ShellCockpitControls::cells() const { return layout(entries()); }

ShellCockpitControls::Result ShellCockpitControls::click(int x, int y, bool right) {
    Result out;
    if (editing_) { editing_ = false; return out; }
    // FUN_1000d97f: a left press, or a right one on page 1, reaches the cell; a right press on
    // page 0 ends the screen.
    if (right && page_ == 0) { out.close = true; return out; }
    int id = -1;
    for (const auto& c : cells())
        if (c.clickable && x >= c.x && x < c.x + c.w && y >= c.y && y < c.y + c.h) { id = c.id; break; }
    if (id < 0) return out;
    const auto action = static_cast<Click>(id >> kClickShift);
    const int argument = static_cast<std::int8_t>(id & 0xff);
    const auto* current = current_ >= 0 && static_cast<std::size_t>(current_) < devices_.size()
        ? &devices_[static_cast<std::size_t>(current_)] : nullptr;
    const auto step = [&](CockpitBinding& b, int which) { // FUN_1000a0d7: the next nameable control
        const auto* d = b.device >= 0 && static_cast<std::size_t>(b.device) < devices_.size()
            ? &devices_[static_cast<std::size_t>(b.device)] : nullptr;
        if (!d) return;
        const auto& names = b.type == 0 ? d->axes : d->buttons;
        int i = which == 0 ? b.control : b.second_control;
        if (i < 0) i = -1;
        do ++i; while (i < static_cast<int>(names.size()) && !nameable(names, i));
        if (i >= static_cast<int>(names.size())) { b.device = -1; i = -1; }
        (which == 0 ? b.control : b.second_control) = i;
    };
    const auto clear = [&](CockpitBinding& b, int row) {
        b.device = -1;
        if (b.type == 2) b.type = 0;
        b.modifiers = b.second_modifiers = 0;
        b.control = b.second_control = -1;
        selected_ = row;
        half_ = 0;
    };
    const auto follow = [&] { // FUN_10009ff0: the button list scrolls to the cell's control
        if (selected_ < 0 || !current) return;
        const auto& b = row(static_cast<std::size_t>(selected_));
        if (b.device != current_ || b.type == 0) return;
        scroll_ = std::max(half_ == 1 ? b.second_control : b.control, 0);
        if (static_cast<int>(current->buttons.size()) <= scroll_ + 0x12) scroll_ = static_cast<int>(current->buttons.size()) - 0x12;
        scroll_ = std::max(scroll_, 0);
    };
    switch (action) {
    case kToggleDevice: { // FUN_1000b322: the keyboard stays; at most four
        const auto i = static_cast<std::size_t>(argument);
        if (i >= devices_.size() || config_.devices[i].kind() == "keyboard") break;
        if (!used_[i]) {
            if (used_count_ < 4) { ++used_count_; dirty_ = true; used_[i] = true; current_ = argument; }
        } else {
            --used_count_;
            dirty_ = true;
            used_[i] = false;
            if (argument == current_) do --current_; while (current_ > 0 && !used_[static_cast<std::size_t>(current_)]);
        }
        break;
    }
    case kNoJoysticks: // FUN_1000b5ee: message 0x66 (a MessageBoxA)
        if (devices_.size() < 3) out.notice = "There are no joystick devices|currently configured.#Ok";
        break;
    case kControlPanel: break; // FUN_1000b727 runs control.exe joy.cpl
    case kRefresh: merge_defaults(); break; // FUN_1000b681
    case kAccept: // FUN_1000b557
        if (dirty_) merge_defaults();
        [[fallthrough]];
    case kAcceptExit: { // FUN_1000d3a0
        auto map = cockpit_input_map(config_, devices_);
        if (!map.ok) {
            out.notice = "Error: Sim can not|handle that many controls.#Ok";
        } else {
            std::error_code error;
            std::filesystem::remove(save_directory_ / "input.bak", error);
            std::filesystem::rename(save_directory_ / "input.map", save_directory_ / "input.bak", error);
            std::ofstream(save_directory_ / "input.map", std::ios::binary) << map.text;
            (void)save(0);
            out.notice = "Cockpit Control Configured.#Ok";
            out.close = true;
        }
        if (action == kAccept) out.close = true;
        break;
    }
    case kCustom: // FUN_1000b6d2
        if (dirty_) merge_defaults();
        page_ = 1;
        break;
    case kAbort: out.close = true; break;
    case kCycleSet: set_ = (set_ + 1) % 4; break; // FUN_10009dab
    case kSign: row_binding(static_cast<std::size_t>(argument)).modifiers ^= 0x80000000u; break; // FUN_10009e8e
    case kModifier: { // FUN_10009f1e: none, Ctrl, Shift
        auto& m = row_binding(static_cast<std::size_t>(argument)).modifiers;
        if ((m & 7) == 0) m |= 1;
        else if ((m & 7) == 1) m = (m & ~1u) | 4;
        else if ((m & 7) == 4) m &= ~7u;
        break;
    }
    case kControl: { // FUN_1000a1ee
        auto& b = row_binding(static_cast<std::size_t>(argument));
        if (right) { clear(b, argument); break; }
        if (argument == selected_ && half_ == 0 && current) {
            if (b.type == 0) {
                if (!current->axes.empty()) {
                    if (b.device == current_) step(b, 0);
                    else { b.device = current_; b.control = 0; }
                }
            } else if (b.type == 1) {
                if (!current->buttons.empty()) {
                    if (b.device != current_) { b.device = current_; b.control = -1; }
                    step(b, 0);
                }
            } else if (b.device == current_) {
                step(b, 0);
                if (b.control < 0) {
                    if (b.second_control < 0) b.type = 0;
                    else b.device = current_;
                }
            } else if (current->buttons.empty()) {
                if (!current->axes.empty()) { b.type = 0; b.device = current_; b.control = b.second_control = -1; step(b, 0); }
            } else { b.device = current_; b.control = b.second_control = -1; step(b, 0); }
        } else { selected_ = argument; half_ = 0; }
        follow();
        break;
    }
    case kSecond: { // FUN_1000a613
        auto& b = row_binding(static_cast<std::size_t>(argument));
        if (right) { clear(b, argument); break; }
        if (argument == selected_ && half_ == 1 && current) {
            if (b.device == current_) {
                step(b, 1);
                if (b.second_control < 0) {
                    if (b.control < 0) { b.type = 0; half_ = 0; }
                    else b.device = current_;
                }
            } else if (current->buttons.empty()) {
                if (!current->axes.empty()) { b.device = current_; b.type = 0; b.control = 0; b.second_control = -1; half_ = 0; }
            } else { b.device = current_; b.control = -1; b.second_control = 0; }
        } else if (b.type == 2) { selected_ = argument; half_ = 1; }
        follow();
        break;
    }
    case kAxis: { // FUN_1000ab17
        if (selected_ < 0 || !current || argument >= static_cast<int>(current->axes.size())) break;
        auto& b = row_binding(static_cast<std::size_t>(selected_));
        if (b.type == 1) break;
        b = {0, current_, b.modifiers, b.second_modifiers, argument, -1};
        half_ = 0;
        break;
    }
    case kScroll: { // FUN_1000acd2 (doubled with the right button)
        if (!current) break;
        scroll_ += argument * (right ? 2 : 1);
        scroll_ = std::clamp(scroll_, 0, std::max(static_cast<int>(current->buttons.size()) - 0x12, 0));
        break;
    }
    case kButton: { // FUN_1000adae
        const int i = argument + scroll_;
        if (selected_ < 0 || !current || !nameable(current->buttons, i)) break;
        auto& b = row_binding(static_cast<std::size_t>(selected_));
        if (half_ == 1) {
            if (b.device != current_) { b.device = current_; b.control = -1; }
            b.second_control = i;
            if (b.control < 0) half_ = 0;
        } else {
            if (b.type == 0) { b.type = 2; b.second_control = -1; }
            if (b.device != current_) b.second_control = -1;
            b.device = current_;
            b.control = i;
            if (b.type == 2 && b.second_control < 0) half_ = 1;
        }
        break;
    }
    case kSelectDevice: // FUN_1000b46d
        if (used_[static_cast<std::size_t>(argument)] && static_cast<std::size_t>(argument) < devices_.size()) {
            current_ = argument;
            scroll_ = 0;
        }
        break;
    case kEditName: editing_ = true; break; // FUN_1000989e
    case kReset: merge_defaults(); break;
    case kLoad: load(argument); break;
    case kSave: out.notice = save(argument); break;
    }
    return out;
}

ShellCockpitControls::Result ShellCockpitControls::key(char c) {
    Result out;
    if (editing_) { // FUN_1000946f: up to 0x3e characters inside 150 pixels
        auto name = config_.name();
        if (c == '\r' || c == '\x1b') editing_ = false;
        else if (c == '\b') { if (!name.empty()) name.pop_back(); }
        else if (c >= 0x20 && c < 0x7f && name.size() < 0x3e && shell_text_width(font_, name + c + "_") < 150) name += c;
        config_.name_bytes.fill(0);
        std::memcpy(config_.name_bytes.data(), name.data(), name.size());
        return out;
    }
    if (c == '\x1b') out.close = true; // FUN_10016bd9 returns 3 for Escape
    return out;
}

void ShellCockpitControls::advance(double ms) {
    if (logo_) logo_->advance(ms);
}

ShellCanvas ShellCockpitControls::render() const {
    ShellCanvas canvas; // FUN_1001f990 cleared PCX 4 away; its palette stays.
    canvas.palette = palette_;
    if (logo_) logo_->draw(canvas);
    auto plain = identity_remap(), highlight = identity_remap(), dim = identity_remap();
    highlight[0] = dim[0] = 0xff;
    highlight[1] = 0x10; // 0x10058920
    dim[1] = 7;          // 0x10058a20
    for (const auto& c : cells()) {
        if (c.line) { // FUN_1001eff7(x, y, x, 0x1d6, 0x10)
            for (int y = c.y; y <= 0x1d6 && y < ShellCanvas::kHeight; ++y)
                canvas.pixels[static_cast<std::size_t>(y * ShellCanvas::kWidth + c.x)] = 0x10;
            continue;
        }
        if (c.text.empty()) continue;
        const auto& remap = c.ink == 1 ? highlight : c.ink == 2 ? dim : plain;
        const int x = !c.text.empty() && c.text[0] == '~' ? c.x + c.w / 2 : c.x;
        draw_shell_text(canvas, font_, x, c.y, c.text, remap);
    }
    return canvas;
}

namespace {

// What the table calls the default actions; any other action shows its file name.
std::string modern_action_label(const std::string& action) {
    static const std::map<std::string, std::string, std::less<>> kLabels{
        {"THROTTLE_UP", "Throttle Up"}, {"THROTTLE_DOWN", "Throttle Down"}, {"legs_pan_minus", "Turn Left"},
        {"legs_pan_plus", "Turn Right"}, {"FULL_STOP", "Full Stop"}, {"jumpjet_enabled", "Jump Jets"},
        {"torso_pan_reset", "Centre Torso"}, {"FEET_TO_TORSO", "Centre Legs"}, {"FREE_LOOK", "Free Look"},
        {"THROTTLE_DECAY", "Throttle Decay"}, {"TOGGLE_MASC", "MASC"}, {"JETTISON_AMMO", "Jettison Ammo"},
        {"TOGGLE_POWER", "Power"}, {"TOGGLE_AUTOPILOT", "Autopilot"}, {"NEXT_NAVPOINT", "Next Nav Point"},
        {"PREV_NAVPOINT", "Previous Nav Point"}, {"FIRE_GROUP_1", "Fire Group 1"}, {"FIRE_GROUP_2", "Fire Group 2"},
        {"FIRE_GROUP_3", "Fire Group 3"}, {"weapon_fire", "Fire Weapon"}, {"TOGGLE_GROUP_FIRE", "Group / Chain Fire"},
        {"DEFAULT_WEAPON_GROUPS", "Groups by Kind"}, {"TARGET_AT_RETICLE", "Target at Reticle"},
        {"NEXT_TARGET", "Next Target"}, {"PREV_TARGET", "Previous Target"}, {"TARGET_NEAREST_ENEMY", "Nearest Enemy"},
        {"TARGET_FRIENDLY", "Target Friendly"}, {"ZOOM_IN", "Zoom In"}, {"ZOOM_OUT", "Zoom Out"},
        {"CYCLE_ZOOM", "Cycle Zoom"}, {"COCKPIT_VIEW", "First / Third Person"}, {"ENHANCED_VISION", "Night Vision"},
        {"INFRARED", "Heat Vision"}, {"RADAR_ZOOM_IN", "Radar Zoom In"}, {"RADAR_ZOOM_OUT", "Radar Zoom Out"},
    };
    if (action.starts_with("THROTTLE_") && std::isdigit(static_cast<unsigned char>(action[9])))
        return "Throttle " + action.substr(9) + "%";
    const auto it = kLabels.find(action);
    return it != kLabels.end() ? it->second : action;
}

// Under the logo (its rows end at 85): the title, two columns of options, a line of help, the
// table and its buttons.
constexpr int kControlsTitleY = 88, kControlsRowH = 13, kControlsOptionsY = kControlsTitleY + kControlsRowH;
constexpr int kControlsLabelX = 20, kControlsValueX = 190, kControlsColumn = 320, kControlsValueW = 100;
constexpr int kControlsHelpY = kControlsOptionsY + 3 * kControlsRowH;
constexpr int kTableY = kControlsHelpY + 2 * kControlsRowH, kTableInputX = 230, kTableInputW = 150;

} // namespace

ShellModernControls::ShellModernControls(const MPackDatabase& database, const std::filesystem::path& directory, ControlSettings settings)
    : font_(parse_vfx_font(database.raw(0x20))), palette_(decode_pcx(database.unpack(4)).palette), settings_(std::move(settings)) {
    logo_ = open_slot(directory, "amwlogo1", 0x78, 4, 8);
    const auto add = [&](const std::vector<ModernBinding>& table) {
        for (const auto& b : table) {
            auto name = modern_action_name(b);
            if (std::find(actions_.begin(), actions_.end(), name) == actions_.end()) actions_.push_back(std::move(name));
        }
    };
    add(default_modern_bindings());
    add(settings_.bindings);
}

std::vector<const ModernBinding*> ShellModernControls::bindings(const std::string& action) const {
    std::vector<const ModernBinding*> out;
    for (const auto& b : settings_.bindings)
        if (modern_action_name(b) == action) out.push_back(&b);
    return out;
}

std::vector<ShellModernControls::Cell> ShellModernControls::cells() const {
    std::vector<Cell> out;
    const int text_h = static_cast<int>(font_.point_height);
    out.push_back({ShellCanvas::kWidth / 2, kControlsTitleY, 0, text_h, "~MODERN CONTROLS"});
    const auto option = [&](int index, const char* label, std::string value, Click click) {
        const int x = (index / 3) * kControlsColumn, y = kControlsOptionsY + (index % 3) * kControlsRowH;
        out.push_back({x + kControlsLabelX, y, 0, text_h, label});
        out.push_back({x + kControlsValueX, y, kControlsValueW, kControlsRowH, "~" + std::move(value), 1, click});
    };
    const auto on_off = [](bool on) { return std::string(on ? "ON" : "OFF"); };
    option(0, "CONTROL SCHEME", settings_.scheme == ControlScheme::Modern ? "MODERN" : "CLASSIC", Click::Scheme);
    option(1, "MOUSE SENSITIVITY", format_mouse_sensitivity(settings_.mouse_sensitivity), Click::Sensitivity);
    option(2, "INVERT MOUSE", on_off(settings_.invert_mouse), Click::Invert);
    option(3, "THROTTLE DECAY", on_off(settings_.throttle_decay), Click::Decay);
    option(4, "WEAPON GROUPS BY KIND", on_off(settings_.weapon_groups_by_type), Click::Groups);
    option(5, "MOUSE TURNS LEGS", on_off(settings_.mouse_turns_legs), Click::Legs);
    const auto help = capturing() ? std::string("~PRESS A KEY, CHORD, MOUSE BUTTON OR WHEEL (ESCAPE CANCELS)")
        : !notice_.empty() ? "~" + notice_ : std::string("~CLICK AN INPUT TO CHANGE IT, RIGHT CLICK TO CLEAR IT");
    out.push_back({ShellCanvas::kWidth / 2, kControlsHelpY, 0, text_h, help, capturing() || !notice_.empty() ? 1 : 2});
    const int head = kTableY - kControlsRowH;
    out.push_back({kControlsLabelX, head, 0, text_h, "ACTION", 2});
    out.push_back({kTableInputX, head, kTableInputW, text_h, "~INPUT", 2});
    out.push_back({kTableInputX + kTableInputW, head, kTableInputW, text_h, "~SECOND INPUT", 2});
    const auto visible = std::min<int>(kVisibleRows, static_cast<int>(actions_.size()) - scroll_);
    for (int i = 0; i < visible; ++i) {
        const int row = scroll_ + i, y = kTableY + i * kControlsRowH;
        const auto& action = actions_[static_cast<std::size_t>(row)];
        const auto bound = bindings(action);
        out.push_back({kControlsLabelX, y, 0, text_h, modern_action_label(action)});
        for (int column = 0; column < 2; ++column) {
            const bool waiting = capture_row_ == row && capture_column_ == column;
            std::string text = waiting ? "PRESS..." : "--";
            if (!waiting && static_cast<std::size_t>(column) < bound.size())
                text = modern_chord_name(bound[static_cast<std::size_t>(column)]->input, bound[static_cast<std::size_t>(column)]->modifiers);
            out.push_back({kTableInputX + column * kTableInputW, y, kTableInputW, kControlsRowH, "~" + text, waiting ? 1 : text == "--" ? 2 : 0,
                Click::Binding, row, column});
        }
    }
    const int bottom = kTableY + kVisibleRows * kControlsRowH + 3;
    const auto button = [&](int x, int w, const char* label, Click click) {
        out.push_back({x, bottom, w, kControlsRowH + 2, std::string("~") + label, 0, click});
    };
    button(kControlsLabelX, 120, "RESET DEFAULTS", Click::Reset);
    button(160, 130, "ACCEPT AND EXIT", Click::Accept);
    button(300, 60, "ABORT", Click::Abort);
    if (scroll_ > 0) button(460, 60, "PAGE UP", Click::Up);
    if (scroll_ + kVisibleRows < static_cast<int>(actions_.size())) button(540, 80, "PAGE DOWN", Click::Down);
    return out;
}

void ShellModernControls::scroll(int rows) noexcept {
    scroll_ = std::clamp(scroll_ + rows, 0, std::max(0, static_cast<int>(actions_.size()) - kVisibleRows));
}

void ShellModernControls::clear(int row, int column) {
    const auto bound = bindings(actions_[static_cast<std::size_t>(row)]);
    if (static_cast<std::size_t>(column) >= bound.size()) return;
    settings_.bindings.erase(settings_.bindings.begin() + (bound[static_cast<std::size_t>(column)] - settings_.bindings.data()));
}

void ShellModernControls::bind(ModernInput input, std::uint8_t modifiers) {
    const auto row = std::exchange(capture_row_, -1);
    lone_modifier_.reset();
    const auto& action = actions_[static_cast<std::size_t>(row)];
    auto made = parse_modern_binding(action, modern_chord_name(input, modifiers));
    if (!made) {
        notice_ = "THAT INPUT CANNOT BE BOUND";
        return;
    }
    notice_.clear();
    auto bound = bindings(action);
    std::optional<ModernBinding> replaced;
    if (static_cast<std::size_t>(capture_column_) < bound.size()) replaced = *bound[static_cast<std::size_t>(capture_column_)];
    if (replaced == made) return;
    // An input drives one action: a second binding would never be reached.
    std::erase_if(settings_.bindings, [&](const ModernBinding& b) {
        if (b.input != input || b.modifiers != modifiers) return false;
        if (auto other = modern_action_name(b); other != action)
            notice_ = modern_chord_name(input, modifiers) + " NO LONGER: " + modern_action_label(other);
        return true;
    });
    if (replaced) *std::find(settings_.bindings.begin(), settings_.bindings.end(), *replaced) = *made;
    else settings_.bindings.push_back(*made);
    // A modifier key with an action of its own is no modifier in a mission
    // (ModernControls::modifiers), so a chord made with it would not fire with it.
    namespace mi = modern_input;
    for (const auto& [key, bit] : {std::pair{mi::kLeftCtrl, kModernCtrl}, std::pair{mi::kRightCtrl, kModernCtrl},
                                   std::pair{mi::kLeftShift, kModernShift}, std::pair{mi::kRightShift, kModernShift},
                                   std::pair{mi::kLeftAlt, kModernAlt}, std::pair{mi::kRightAlt, kModernAlt}}) {
        if (!(modifiers & bit) || !modifier_down_[static_cast<std::size_t>(key - mi::kLeftCtrl)]) continue;
        for (const auto& b : settings_.bindings)
            if (b.input == key)
                notice_ = modern_chord_name(input, modifiers) + " WILL NOT FIRE WITH " + modern_chord_name(key, 0) + ": IT IS " +
                          modern_action_label(modern_action_name(b));
    }
}

void ShellModernControls::input(ModernInput input, bool down) {
    namespace mi = modern_input;
    const bool modifier = input >= mi::kLeftCtrl && input <= mi::kRightAlt;
    if (modifier) modifier_down_[static_cast<std::size_t>(input - mi::kLeftCtrl)] = down;
    if (!capturing()) return;
    const auto held = [&](ModernInput a, ModernInput b) {
        return modifier_down_[static_cast<std::size_t>(a - mi::kLeftCtrl)] || modifier_down_[static_cast<std::size_t>(b - mi::kLeftCtrl)];
    };
    if (modifier) { // A modifier alone binds as it is let go; with another input it is a chord's.
        if (down) lone_modifier_ = input;
        else if (lone_modifier_ == input) bind(input, 0);
        return;
    }
    if (!down) return;
    if (input == 0x29) return; // Escape reaches key(), which cancels; it stays the original's.
    bind(input, static_cast<std::uint8_t>((held(mi::kLeftCtrl, mi::kRightCtrl) ? kModernCtrl : 0) |
                                          (held(mi::kLeftShift, mi::kRightShift) ? kModernShift : 0) |
                                          (held(mi::kLeftAlt, mi::kRightAlt) ? kModernAlt : 0)));
}

void ShellModernControls::track_modifier(ModernInput input, bool down) {
    namespace mi = modern_input;
    if (input < mi::kLeftCtrl || input > mi::kRightAlt) return;
    modifier_down_[static_cast<std::size_t>(input - mi::kLeftCtrl)] = down;
    if (!down && lone_modifier_ == input) lone_modifier_.reset();
}

void ShellModernControls::wheel(int steps) {
    if (capturing()) {
        if (steps != 0) input(steps > 0 ? modern_input::kWheelUp : modern_input::kWheelDown, true);
        return;
    }
    scroll(-steps * 3);
}

void ShellModernControls::key_code(std::uint32_t code) {
    if (capturing()) return;
    if (code == 0xc2) scroll_ = 0;
    else if (code == 0xc4) scroll(-kVisibleRows);
    else if (code == 0xc5) scroll(kVisibleRows);
}

ShellModernControls::Result ShellModernControls::key(char c) {
    Result out;
    if (c != '\x1b') return out;
    if (capturing()) {
        capture_row_ = -1;
        lone_modifier_.reset();
    } else out.close = true;
    return out;
}

ShellModernControls::Result ShellModernControls::click(int x, int y, bool right) {
    Result out;
    for (const auto& c : cells()) {
        if (!c.click || x < c.x || x >= c.x + c.w || y < c.y || y >= c.y + c.h) continue;
        if (right) {
            if (*c.click == Click::Binding) clear(c.row, c.column);
            return out;
        }
        notice_.clear();
        switch (*c.click) {
        case Click::Scheme:
            settings_.scheme = settings_.scheme == ControlScheme::Modern ? ControlScheme::Classic : ControlScheme::Modern;
            break;
        case Click::Sensitivity: {
            const auto values = modern_mouse_sensitivities(settings_.mouse_sensitivity);
            const auto at = std::find(values.begin(), values.end(), settings_.mouse_sensitivity);
            settings_.mouse_sensitivity = at + 1 == values.end() ? values.front() : *(at + 1);
            break;
        }
        case Click::Invert: settings_.invert_mouse = !settings_.invert_mouse; break;
        case Click::Decay: settings_.throttle_decay = !settings_.throttle_decay; break;
        case Click::Groups: settings_.weapon_groups_by_type = !settings_.weapon_groups_by_type; break;
        case Click::Legs: settings_.mouse_turns_legs = !settings_.mouse_turns_legs; break;
        case Click::Binding:
            capture_row_ = c.row;
            capture_column_ = c.column;
            lone_modifier_.reset();
            break;
        case Click::Up: scroll(-kVisibleRows); break;
        case Click::Down: scroll(kVisibleRows); break;
        case Click::Reset: settings_.bindings = default_modern_bindings(); break;
        case Click::Accept: out.close = out.save = true; break;
        case Click::Abort: out.close = true; break;
        }
        return out;
    }
    return out;
}

void ShellModernControls::advance(double ms) {
    if (logo_) logo_->advance(ms);
}

ShellCanvas ShellModernControls::render() const {
    ShellCanvas canvas; // As Cockpit Controls: black, with PCX 4's palette.
    canvas.palette = palette_;
    if (logo_) logo_->draw(canvas);
    auto plain = identity_remap(), highlight = identity_remap(), dim = identity_remap();
    highlight[0] = dim[0] = 0xff;
    highlight[1] = 0x10;
    dim[1] = 7;
    for (const auto& c : cells()) {
        const auto& remap = c.ink == 1 ? highlight : c.ink == 2 ? dim : plain;
        draw_shell_text(canvas, font_, !c.text.empty() && c.text[0] == '~' ? c.x + c.w / 2 : c.x, c.y, c.text, remap);
    }
    return canvas;
}

ShellMenuBar::ShellMenuBar(std::span<const std::uint8_t> shell_dll, std::optional<WinFont> font) : font_(std::move(font)) {
    // MENUITEMTEMPLATE: a header of two words, then items: flags; an ID unless MF_POPUP
    // (0x10); a wide string. MF_END (0x80) closes a popup, or the bar on a popup.
    const auto t = pe_resource(shell_dll, 4, 0x68);
    if (t.size() < 4) return;
    std::size_t at = 4;
    const auto u16 = [&] { const auto v = le16(t, at); at += 2; return v; };
    const auto wide = [&] {
        std::string out;
        for (auto c = u16(); c != 0; c = u16()) out += c < 0x80 ? static_cast<char>(c) : '?';
        return out;
    };
    while (at + 2 <= t.size()) {
        const auto flags = u16();
        if (!(flags & 0x10)) break;
        Popup popup{wide(), !(flags & 0x01), {}};
        while (at + 4 <= t.size()) {
            const auto item_flags = u16();
            Item item;
            item.id = u16();
            item.text = wide();
            item.separator = item.id == 0 && item.text.empty();
            item.enabled = !(item_flags & 0x01);  // MF_GRAYED
            item.checked = (item_flags & 0x08) != 0; // MF_CHECKED
            popup.items.push_back(std::move(item));
            if (item_flags & 0x80) break;
        }
        popups_.push_back(std::move(popup));
        if (flags & 0x80) break;
    }
    // Port extension: the modern controls' screen, under the original's Options items.
    if (popups_.size() > 1) popups_[1].items.push_back({kModernControlsItem, "&Modern Controls..."});
}

void ShellMenuBar::enable_all(bool on) noexcept {
    for (auto& p : popups_) {
        p.enabled = on;
        for (auto& i : p.items) if (!i.separator) i.enabled = on;
    }
    if (!on) open_ = -1;
}

void ShellMenuBar::enable(int id, bool on) noexcept {
    for (auto& p : popups_)
        for (auto& i : p.items) if (i.id == id) i.enabled = on;
}

void ShellMenuBar::check(int id, bool on) noexcept {
    for (auto& p : popups_)
        for (auto& i : p.items) if (i.id == id) i.checked = on;
}

int ShellMenuBar::text_width(const std::string& text) const {
    std::string plain;
    for (const char c : text) if (c != '&') plain += c;
    return font_ ? font_->text_width(plain) : static_cast<int>(plain.size()) * 6;
}

ShellMenuBar::Box ShellMenuBar::bar_box(std::size_t popup) const {
    int x = 0;
    for (std::size_t i = 0; i < popup; ++i) x += text_width(popups_[i].text) + 12;
    return {x, 0, text_width(popups_[popup].text) + 12, kHeight - 1};
}

ShellMenuBar::Box ShellMenuBar::popup_box(std::size_t popup) const {
    int w = 0, h = 0;
    for (const auto& item : popups_[popup].items) {
        w = std::max(w, text_width(item.text));
        h += item.separator ? 8 : 17;
    }
    return {bar_box(popup).x, kHeight, w + 17 + 24 + 6, h + 6};
}

ShellMenuBar::Box ShellMenuBar::item_box(std::size_t popup, std::size_t item) const {
    const auto box = popup_box(popup);
    int y = box.y + 3;
    for (std::size_t i = 0; i < item; ++i) y += popups_[popup].items[i].separator ? 8 : 17;
    return {box.x + 3, y, box.w - 6, popups_[popup].items[item].separator ? 8 : 17};
}

bool ShellMenuBar::click(int x, int y, std::optional<int>& command) {
    command.reset();
    const auto inside = [&](const Box& b) { return x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h; };
    if (open_ >= 0) {
        const auto popup = static_cast<std::size_t>(open_);
        for (std::size_t i = 0; i < popups_[popup].items.size(); ++i) {
            const auto& item = popups_[popup].items[i];
            if (!inside(item_box(popup, i))) continue;
            if (item.separator || !item.enabled) return true; // Stays open
            command = item.id;
            open_ = -1;
            return true;
        }
        if (inside(popup_box(popup))) return true;
        open_ = -1;
        // A click on another title opens that popup; anywhere else only closes this one.
        for (std::size_t p = 0; p < popups_.size(); ++p)
            if (p != popup && inside(bar_box(p)) && popups_[p].enabled) open_ = static_cast<int>(p);
        return true;
    }
    if (y >= kHeight) return false;
    for (std::size_t p = 0; p < popups_.size(); ++p)
        if (inside(bar_box(p)) && popups_[p].enabled) open_ = static_cast<int>(p);
    return true;
}

void ShellMenuBar::draw(std::vector<RgbColor>& window, int mouse_x, int mouse_y) const {
    constexpr int kWidth = ShellCanvas::kWidth;
    const RgbColor face{192, 192, 192}, white{255, 255, 255}, shadow{128, 128, 128}, black{0, 0, 0}, select{0, 0, 128};
    const auto rows = static_cast<int>(window.size() / kWidth);
    const auto fill_rgb = [&](int x, int y, int w, int h, RgbColor c) {
        for (int py = std::max(y, 0); py < std::min(y + h, rows); ++py)
            for (int px = std::max(x, 0); px < std::min(x + w, kWidth); ++px) window[static_cast<std::size_t>(py * kWidth + px)] = c;
    };
    // Text with the '&' mnemonic underlined; grey items are etched (white, then grey over it).
    const auto text = [&](int x, int y, const std::string& t, RgbColor colour) {
        int underline = -1, at = x;
        for (const char ch : t) {
            if (ch == '&') { underline = at; continue; }
            if (font_) {
                const auto& g = font_->glyph(static_cast<unsigned char>(ch));
                for (int gy = 0; gy < font_->height; ++gy)
                    for (int gx = 0; gx < g.width; ++gx)
                        if (g.bits[static_cast<std::size_t>(gy * g.width + gx)]) fill_rgb(at + gx, y + gy, 1, 1, colour);
                if (underline == at) fill_rgb(at, y + font_->ascent + 1, g.width, 1, colour);
                at += g.width;
            } else at += 6;
        }
    };
    const auto label = [&](int x, int y, const std::string& t, bool enabled, RgbColor colour) {
        if (!enabled) {
            text(x + 1, y + 1, t, white);
            text(x, y, t, shadow);
        } else text(x, y, t, colour);
    };
    const int text_h = font_ ? font_->height : 13;
    fill_rgb(0, 0, kWidth, kHeight, face);
    for (std::size_t p = 0; p < popups_.size(); ++p) {
        const auto b = bar_box(p);
        if (static_cast<int>(p) == open_) { // A pressed title: sunken by one pixel
            fill_rgb(b.x, b.y, b.w, 1, shadow);
            fill_rgb(b.x, b.y, 1, b.h, shadow);
            fill_rgb(b.x, b.y + b.h - 1, b.w, 1, white);
            fill_rgb(b.x + b.w - 1, b.y, 1, b.h, white);
        }
        const int shift = static_cast<int>(p) == open_ ? 1 : 0;
        label(b.x + 6 + shift, b.y + (b.h - text_h) / 2 + shift, popups_[p].text, popups_[p].enabled, black);
    }
    if (open_ < 0) return;
    const auto popup = static_cast<std::size_t>(open_);
    const auto box = popup_box(popup);
    // The popup's raised frame: face / white, then grey / black, around the face.
    fill_rgb(box.x, box.y, box.w, box.h, face);
    fill_rgb(box.x + 1, box.y + 1, box.w - 2, 1, white);
    fill_rgb(box.x + 1, box.y + 1, 1, box.h - 2, white);
    fill_rgb(box.x, box.y + box.h - 1, box.w, 1, black);
    fill_rgb(box.x + box.w - 1, box.y, 1, box.h, black);
    fill_rgb(box.x + 1, box.y + box.h - 2, box.w - 2, 1, shadow);
    fill_rgb(box.x + box.w - 2, box.y + 1, 1, box.h - 2, shadow);
    for (std::size_t i = 0; i < popups_[popup].items.size(); ++i) {
        const auto& item = popups_[popup].items[i];
        const auto r = item_box(popup, i);
        if (item.separator) {
            fill_rgb(r.x + 1, r.y + 3, r.w - 2, 1, shadow);
            fill_rgb(r.x + 1, r.y + 4, r.w - 2, 1, white);
            continue;
        }
        const bool hot = mouse_x >= r.x && mouse_x < r.x + r.w && mouse_y >= r.y && mouse_y < r.y + r.h;
        if (hot) fill_rgb(r.x, r.y, r.w, r.h, select);
        const auto ink = hot && item.enabled ? white : black;
        if (item.checked) // The check mark in the left column
            for (int k = 0; k < 7; ++k) fill_rgb(r.x + 4 + k, r.y + (k < 3 ? 7 + k : 9 - (k - 2)), 1, 3, ink);
        if (!item.enabled && hot) text(r.x + 17, r.y + (r.h - text_h) / 2, item.text, shadow);
        else label(r.x + 17, r.y + (r.h - text_h) / 2, item.text, item.enabled, ink);
    }
}

ShellMovie::ShellMovie(const std::filesystem::path& file, std::uint32_t next, std::uint32_t wparam, Placement placement)
    : video_(read_file(file)), next_(next), wparam_(wparam), placement_(placement) {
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
    std::fill(canvas_.pixels.begin(), canvas_.pixels.end(), std::uint8_t{0});
    // The frame's (sx, sy) for a screen pixel, by placement.
    int x0 = 0, y0 = 0, out_w = w, out_h = h;
    if (placement_ == Placement::Little) { x0 = 0xa0; y0 = 0x8c; }       // FUN_1002a240
    else if (placement_ == Placement::Stretched) { out_w = ShellCanvas::kWidth; out_h = ShellCanvas::kHeight; }
    for (int y = 0; y < out_h; ++y) {
        const int py = y0 + y;
        if (py < 0 || py >= ShellCanvas::kHeight) continue;
        const int sy = y * h / out_h;
        for (int x = 0; x < out_w; ++x) {
            const int px = x0 + x;
            if (px < 0 || px >= ShellCanvas::kWidth) continue;
            canvas_.pixels[static_cast<std::size_t>(py * ShellCanvas::kWidth + px)] =
                frame.pixels[static_cast<std::size_t>(sy * w + x * w / out_w)];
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

void ShellRunner::save_career() {
    const auto bytes = encode_career(pilots_);
    std::ofstream out(save_directory_ / "MW2REG.CFG", std::ios::binary);
    if (!out) throw std::runtime_error("Error Writing Career File");
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    log_.push_back("career saved");
}

PilotRecord* ShellRunner::current_pilot() noexcept {
    for (std::size_t i = 0; i < pilots_.size(); ++i)
        if (pilots_[i].selected && pilots_[i].exists && static_cast<std::int32_t>(i / 10) == mode_) return &pilots_[i];
    return nullptr;
}

void ShellRunner::load_mission(const std::string& world, bool load_stars) {
    if (!project_) {
        const auto path = directory_ / "MW2.PRJ";
        if (std::filesystem::exists(path)) project_ = std::make_unique<Project>(Project::load(path));
    }
    const auto briefing = project_ ? load_shell_briefing(*project_, world) : std::nullopt;
    if (!briefing) {
        log_.push_back("no briefing for " + world);
        stars_.set(0, -1, -1, -1, -1);
        (void)stars_.member(0, nullptr, nullptr);
        return;
    }
    if (!briefing->launch_picture.empty()) briefing_picture_ = briefing->launch_picture;
    apply_shell_briefing(stars_, *briefing, load_stars);
    log_.push_back("briefing " + world + " (" + briefing_picture_ + ")");
}

ShellRunner::~ShellRunner() {
    if (ShellSlot::sound_driver() == &sound_) ShellSlot::sound_driver(nullptr);
}

ShellRunner::ShellRunner(std::filesystem::path game_directory, std::filesystem::path save_directory)
    : directory_(std::move(game_directory)), database_(read_file(directory_ / "DATABASE.MW2")), menu_(database_), sound_(database_),
      menu_bar_({}, std::nullopt),
      save_directory_(save_directory.empty() ? directory_ : std::move(save_directory)), pilots_(default_career()),
      random_(static_cast<std::uint32_t>(std::time(nullptr))) {
    ShellSlot::sound_driver(&sound_); // FUN_10024d30: the digital driver Smacker shares
    for (const char* name : {"MW2SHELL.DLL", "mw2shell.dll"}) // The message box's icon.
        if (std::filesystem::exists(directory_ / name)) { shell_dll_ = read_file(directory_ / name); break; }
    dialog_font_ = find_ms_sans_serif(directory_, 8);
    menu_bar_ = ShellMenuBar(shell_dll_, dialog_font_);
    display_ = load_display_settings(save_directory_); // MECH2DSP.CFG (a port extension)
    controls_ = load_control_settings(save_directory_ / kControlSettingsFile); // MECH2CTL.CFG (likewise)
    for (const auto& folder : {save_directory_, directory_}) // FUN_1000277e: MW2SND.CFG
        if (std::ifstream in(folder / "MW2SND.CFG", std::ios::binary); in) {
            apply_sound_cfg(std::vector<std::uint8_t>((std::istreambuf_iterator<char>(in)), {}));
            break;
        }
    if (std::ifstream in(save_directory_ / "MW2SHELL.REG"); in) // FUN_1001d052's registry values
        for (std::string line; std::getline(in, line);) {
            if (line.rfind("QuickTips=", 0) == 0) quick_tips_ = line.substr(10) != "0";
            if (line.rfind("ShowDialog=", 0) == 0) show_dialog_ = line.substr(11) != "0";
            if (line.rfind("LittleMovies=", 0) == 0) little_movies_ = line.substr(13) != "0";
        }
    // FUN_10020060: a missing MW2REG.CFG leaves the default career.
    for (const auto& folder : {save_directory_, directory_}) {
        std::ifstream in(folder / "MW2REG.CFG", std::ios::binary);
        if (!in) continue;
        pilots_ = decode_career(std::vector<std::uint8_t>((std::istreambuf_iterator<char>(in)), {}));
        break;
    }
}

ShellParams ShellRunner::hand_over(std::int32_t message, const std::string& mission) {
    // FUN_10021782(message, mode, flag, mission).
    ShellParams params;
    params.message = message;
    params.mode = mode_;
    params.flag = flag_;
    params.pilot = -1;
    for (std::size_t i = 0; i < pilots_.size(); ++i)
        if (pilots_[i].selected && pilots_[i].exists && static_cast<std::int32_t>(i / 10) == mode_)
            params.pilot = static_cast<std::int32_t>(i);
    params.stars = stars_.stars;               // FUN_100055d0
    params.player_star_current = stars_.current == 0 ? 1 : 0;
    params.ui_state = trial_;                  // DAT_1005f148
    set_shell_command_line(params, mission, briefing_picture_);
    if (message != 0x414 && message != 0x402) append_shell_formations(params); // 0x1002185a
    const auto bytes = encode_shell_params(params);
    std::ofstream out(save_directory_ / "mw2prm.cfg", std::ios::binary);
    if (!out) throw std::runtime_error("cannot write mw2prm.cfg");
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return params;
}

void ShellRunner::message_box(const std::string& text, std::function<void(int)> done) {
    box_ = std::make_unique<ShellMessageBox>(text, parse_vfx_font(database_.raw(0x20)), shell_dll_, dialog_font_);
    box_done_ = std::move(done);
    notice_ = text;
    log_.push_back("notice: " + text);
}

void ShellRunner::close_box(int result) {
    auto done = std::move(box_done_);
    box_done_ = {};
    box_.reset();
    log_.push_back("notice answered " + std::to_string(result));
    if (done) done(result);
}

void ShellRunner::open_dialog(std::uint16_t id, std::function<bool(int)> command) {
    dialog_ = std::make_unique<ShellDialog>(shell_dll_, id, parse_vfx_font(database_.raw(0x20)), dialog_font_);
    dialog_command_ = std::move(command);
    log_.push_back("dialog " + hex(id) + ": " + dialog_->title());
}

void ShellRunner::set_quick_tips(bool on) {
    quick_tips_ = on;
    save_settings();
}

void ShellRunner::save_settings() const {
    // FUN_1001d1ae writes these back to the registry as ShellMain ends.
    std::ofstream(save_directory_ / "MW2SHELL.REG") << "QuickTips=" << (quick_tips_ ? 1 : 0)
                                                    << "\nShowDialog=" << (show_dialog_ ? 1 : 0)
                                                    << "\nLittleMovies=" << (little_movies_ ? 1 : 0) << '\n';
}

void ShellRunner::tips_tick() {
    if (shell_dll_.empty()) return;
    // FUN_1001d2ef: OK (1) ends a QuickTip.
    const auto tip = [&](std::uint16_t id) {
        tip_shown_ = true;
        open_dialog(id, [](int command) { return command == 1; });
    };
    if (registry_ && show_dialog_ && (mode_ == 0 || mode_ == 1) && !welcome_shown_[static_cast<std::size_t>(mode_)]) {
        // FUN_10018197: 0x66 (Wolf) or 0x65 (Jade Falcon), FUN_100188d6 for its buttons.
        welcome_shown_[static_cast<std::size_t>(mode_)] = true;
        open_dialog(mode_ == 0 ? 0x66 : 0x65, [this](int command) {
            auto& d = *dialog_;
            if (command == 1000) d.check(1001, !d.checked(1000));
            if (command == 1001) d.check(1000, !d.checked(1001));
            if (command == 1002) show_dialog_ = !d.checked(1002);
            quick_tips_ = d.checked(1000);
            save_settings();
            return command == 1;
        });
        dialog_->check(quick_tips_ ? 1000 : 1001, true);
        return;
    }
    if (!quick_tips_) return;
    if (mech_lab_ && mech_lab_->designing() && !design_tip_shown_) { // CUSTOMIZE's own tip
        design_tip_shown_ = true;
        open_dialog(0x72, [](int command) { return command == 1; });
        return;
    }
    if (tip_shown_) return;
    if (star_config_) tip(0x7c);                                                       // FUN_10006be0
    else if (mech_lab_ && !(replacing_ && replacing_->playing())) tip(0x71);           // FUN_10015fb7
    else if (trials_ && arrived_from_ == 0x40e) tip(0x6f);                             // FUN_1001a102
    else if (ready_ && arrived_from_ == 0x407 && !ready_->door_active()) tip(0x70);    // FUN_1001af4d
    else if (training_ && arrived_from_ == 0x407 && training_->courses_open()) tip(0x68); // FUN_10021a10
}

void ShellRunner::flee() {
    if (box_ || quit_) return;
    message_box("Embrace cowardice?#Yes|No", [this](int answer) { // 0x10087fc8
        if (answer != 0) return;
        (void)hand_over(0x402, "exittos"); // 0x1001c0df: ShellMain returns 0x402.
        quit_ = true;
        stopped_ = true;
        log_.push_back("quit (exittos)");
    });
}

void ShellRunner::sync_menu(ShellMenuBar& bar) const {
    // FUN_10007d35 greys the menu for a movie-mode movie; FUN_10008aa0 enables every item as
    // a 0x1000 slot closes, and ShellMain's FUN_1001ceac does on a resume.
    bar.enable_all(!(movie_ && movie_->placement() != ShellMovie::Placement::Slot));
    if (combat_) bar.enable(0x9c94, false); // Each greys its own item until it closes
    if (hall_of_honor_) bar.enable(0x9c42, false);
    if (keshik_) bar.enable(0x9c92, false);
    if (cockpit_) bar.enable(0x9c4b, false);
    // Combat Variables' CONTROLS row saves the same scheme, and Cockpit Controls runs first.
    if (combat_ || cockpit_) bar.enable(ShellMenuBar::kModernControlsItem, false);
    if (modern_controls_) bar.enable_all(false); // Modal: it holds the raw inputs.
    bar.check(0x9c72, quick_tips_);
}

bool ShellRunner::menu_click(int x, int y) {
    if (box_ || dialog_) return false; // Modal: the menu is not reached.
    sync_menu(menu_bar_);
    std::optional<int> command;
    if (!menu_bar_.click(x, y, command)) return false;
    if (command) menu_command(*command);
    return true;
}

int ShellRunner::music_volume() const noexcept {
    return static_cast<int>(((music_level_ * 0x32) >> 16) * 1.27); // FUN_100251f1
}

void ShellRunner::apply_sound_cfg(std::span<const std::uint8_t> cfg) {
    // MW2SND.CFG: +4 effects (DAT_10087f54), +0xc music (DAT_10087f5c), 0..0x10000.
    const auto level = [&](std::size_t at) {
        return at + 4 <= cfg.size() ? static_cast<std::int32_t>(cfg[at] | cfg[at + 1] << 8 | cfg[at + 2] << 16 |
                                          static_cast<std::uint32_t>(cfg[at + 3]) << 24)
                                    : 0x10000;
    };
    sound_.master(level(4));
    music_level_ = level(0xc);
    music_.set_volume(music_volume());
}

void ShellRunner::close_combat_variables() {
    // FUN_10002a13's end: FUN_10002877 / FUN_10002824 write both files back.
    const auto write = [&](const char* name, std::span<const std::uint8_t> bytes) {
        std::ofstream(save_directory_ / name, std::ios::binary)
            .write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    };
    write("MW2SND.CFG", combat_->sound_cfg());
    apply_sound_cfg(combat_->sound_cfg());
    write("MW2DIF.CFG", combat_->difficulty_cfg());
    display_ = combat_->display();
    save_display_settings(save_directory_, display_);
    controls_.scheme = combat_->controls();
    save_control_settings(save_directory_ / kControlSettingsFile, controls_);
    combat_.reset();
    combat_voice_.reset();
    log_.push_back("combat variables saved");
}

void ShellRunner::cockpit_result(const ShellCockpitControls::Result& result) {
    if (!result.notice.empty()) message_box(result.notice);
    if (result.close) { // FUN_1000d97f's end
        cockpit_.reset();
        log_.push_back("cockpit controls closed");
    }
}

void ShellRunner::modern_controls_result(const ShellModernControls::Result& result) {
    if (result.save) {
        controls_ = modern_controls_->settings();
        save_control_settings(save_directory_ / kControlSettingsFile, controls_);
        log_.push_back("modern controls saved");
    }
    if (result.close) modern_controls_.reset();
}

void ShellRunner::control_input(ModernInput input, bool down) {
    if (!modern_controls_ || cockpit_) return;
    if (box_) modern_controls_->track_modifier(input, down);
    else modern_controls_->input(input, down);
}

void ShellRunner::control_wheel(int steps) {
    if (modern_controls_ && !box_ && !cockpit_) modern_controls_->wheel(steps);
}

void ShellRunner::right_click(int mouse_x, int mouse_y) {
    if (box_ || dialog_) return;
    if (cockpit_) {
        cockpit_result(cockpit_->click(mouse_x, mouse_y, true));
        return;
    }
    if (modern_controls_) {
        modern_controls_result(modern_controls_->click(mouse_x, mouse_y, true));
        return;
    }
    if (combat_) close_combat_variables();
    hall_of_honor_.reset();
    keshik_.reset();
}

void ShellRunner::menu_command(int id) {
    // ShellWindowProc's WM_COMMAND (0x1001b88c).
    log_.push_back("menu " + hex(static_cast<std::uint32_t>(id)));
    switch (id) {
    case 0x9c41: // New Allegiance: the screen's procedure with 0x40e, which closes it and posts that.
        movie_.reset();
        post(0x40e, 0x40e);
        break;
    case 0x9c43: flee(); break; // Flee to Windows
    case 0x9c72: set_quick_tips(!quick_tips_); break; // QuickTips: the check flips with it
    case 0x9c96: // Movie Playback: dialog 0x8a, FUN_1001d394
        open_dialog(0x8a, [this](int command) {
            auto& d = *dialog_;
            if (command == 1000) d.check(1001, !d.checked(1000));
            if (command == 1001) d.check(1000, !d.checked(1001));
            if (command == 1) {
                little_movies_ = d.checked(1000);
                save_settings();
            }
            return command == 1 || command == 2; // OK or Cancel
        });
        dialog_->check(little_movies_ ? 1000 : 1001, true);
        break;
    case 0x9c4c: case 0x9c95: // Codes and Procedures, Technical Help: WinHelp
        log_.push_back("WinHelp is not available");
        break;
    case 0x9c94: { // Combat Variables: FUN_100028ca over whatever screen is up
        const auto read_cfg = [&](const char* name) {
            for (const auto& folder : {save_directory_, directory_})
                if (std::ifstream in(folder / name, std::ios::binary); in)
                    return std::vector<std::uint8_t>((std::istreambuf_iterator<char>(in)), {});
            return std::vector<std::uint8_t>{};
        };
        combat_ = std::make_unique<ShellCombatVariables>(database_, directory_, read_cfg("MW2SND.CFG"), read_cfg("MW2DIF.CFG"),
                                                         display_, controls_.scheme);
        voices_.push_back(sound_.load(0x66)); // FUN_100028ca: DAT_100545d8, 0x66 at volume 50
        voices_.back()->volume(0x32);
        combat_voice_ = voices_.back();
        break;
    }
    case 0x9c42: // Hall of Honor
        hall_of_honor_ = std::make_unique<ShellHallOfHonor>(database_, directory_, pilots_);
        break;
    case 0x9c92: // The Keshik
        keshik_ = std::make_unique<ShellKeshik>(database_, directory_, shell_dll_);
        break;
    case 0x9c4b: // Cockpit Controls
        cockpit_ = std::make_unique<ShellCockpitControls>(database_, directory_, save_directory_, shell_dll_, joysticks_);
        break;
    case ShellMenuBar::kModernControlsItem:
        modern_controls_ = std::make_unique<ShellModernControls>(database_, directory_, controls_);
        break;
    default:
        log_.push_back("menu command " + hex(static_cast<std::uint32_t>(id)) + " is not ported yet");
        break;
    }
    while (!queue_.empty()) {
        const auto [message, wparam] = queue_.front();
        queue_.pop_front();
        dispatch(message, wparam);
    }
}

std::vector<RgbColor> ShellRunner::window_rgb(int mouse_x, int mouse_y) const {
    const auto frame_canvas = frame(mouse_x, mouse_y - ShellMenuBar::kHeight);
    std::vector<RgbColor> window(static_cast<std::size_t>(ShellCanvas::kWidth * (ShellMenuBar::kHeight + ShellCanvas::kHeight)));
    for (std::size_t i = 0; i < frame_canvas.pixels.size(); ++i)
        window[static_cast<std::size_t>(ShellMenuBar::kHeight * ShellCanvas::kWidth) + i] =
            frame_canvas.palette.colors[frame_canvas.pixels[i]];
    auto bar = menu_bar_;
    sync_menu(bar);
    bar.draw(window, mouse_x, mouse_y);
    return window;
}

void ShellRunner::start() {
    cursor_shown_ = false;
    play({"mintro"}, 0x40e, 0x40e); // FUN_10007d35(s_mintro_100880ac, 0x40e, 0x40e)
    while (!queue_.empty()) {
        const auto [message, wparam] = queue_.front();
        queue_.pop_front();
        dispatch(message, wparam);
    }
}

void ShellRunner::resume() {
    const auto bytes = read_file(save_directory_ / "mw2prm.cfg");
    if (bytes.size() < kShellParamsSize) throw std::runtime_error("mw2prm.cfg is shorter than 0x218 bytes");
    const auto params = decode_shell_params(bytes);
    mode_ = params.mode;
    flag_ = static_cast<std::uint8_t>(params.flag);
    mission_ = shell_command_mission(params);
    trial_ = params.ui_state;
    stars_.stars = params.stars; // FUN_1000562d
    stars_.current = params.player_star_current ? 0 : 1;
    // DAT_10087c48 = slot +0x114: the clan's selected pilot, as the launch recorded it.
    resuming_ = true;
    cursor_shown_ = true; // ShellMain with "sim" on its command line shows the cursor.
    log_.push_back("resume " + mission_ + " at " + hex(static_cast<std::uint32_t>(params.message)));
    post(0x410, static_cast<std::uint32_t>(params.message));
}

void ShellRunner::post(std::uint32_t message, std::uint32_t wparam) { queue_.emplace_back(message, wparam); }

void ShellRunner::play(const std::vector<std::string>& names, std::uint32_t next, std::uint32_t wparam, bool movie_mode) {
    // FUN_10007d35: the second name is tried when the first cannot open.
    for (const auto& name : names) {
        const auto path = movie_path(directory_, name);
        if (path.empty()) continue;
        const auto placement = !movie_mode ? ShellMovie::Placement::Slot
            : little_movies_                ? ShellMovie::Placement::Little
                                            : ShellMovie::Placement::Stretched;
        movie_ = std::make_unique<ShellMovie>(path, next, wparam, placement);
        log_.push_back("movie " + name + " -> " + hex(next));
        return;
    }
    log_.push_back("no movie; " + hex(next));
    post(next, wparam);
}

void ShellRunner::dispatch(std::uint32_t message, std::uint32_t wparam) {
    dispatch_screen(message, wparam);
    // ShellWindowProc then runs FUN_1001cb3c(message, mode) (0x1001c227).
    if (const auto song = shell_music_for(message, mode_)) {
        if (*song == 0) {
            if (music_.playing()) log_.push_back("music stops");
            music_.stop();
        } else if (music_.playing() != *song) {
            music_.play(*song, parse_xmidi(database_.unpack(*song)), music_volume());
            log_.push_back("music " + std::to_string(*song));
        }
    }
}

void ShellRunner::dispatch_screen(std::uint32_t message, std::uint32_t wparam) {
    movie_.reset();
    hall_.reset();
    ready_.reset();
    briefing_screen_.reset();
    debrief_screen_.reset();
    star_config_.reset();
    mech_lab_.reset();
    trials_.reset();
    training_.reset();
    archive_.reset();
    voices_.clear(); // Each screen frees its samples as it goes (FUN_1002538f).
    menu_intro_.reset();
    menu_loop_.reset();
    greeting_.reset();
    replacing_.reset();
    training_loop_ = false;
    tip_shown_ = false;
    design_tip_shown_ = false;
    arrived_from_ = wparam;
    if (registry_) { // FUN_10018197 leaving: FUN_100201cc writes MW2REG.CFG.
        registry_.reset();
        save_career();
    }
    screen_ = message;
    stopped_ = false;
    log_.push_back("message " + hex(message) + " (" + hex(wparam) + ")");
    switch (message) {
    case 0x40e: // FUN_10005190: 0x68 at volume 120; FUN_100052a5 follows it with 0x4a.
        cursor_shown_ = true;
        menu_intro_ = sound_.load(0x68);
        menu_intro_->volume(0x78);
        menu_intro_->start();
        break;
    case 0x415: // Landing: mwoland for Wolf (0), mjfland for Jade Falcon (1).
        cursor_shown_ = false;
        play(mode_ == 1 ? std::vector<std::string>{"mjfland", "mwoland"} : std::vector<std::string>{"mwoland", "mjfland"},
             0x407, 0x415);
        break;
    case 0x416: // Endings.
        cursor_shown_ = false;
        play(mode_ == 1 ? std::vector<std::string>{"mend2", "mend"} : std::vector<std::string>{"mend", "mend2"}, 0x407, 0x416);
        break;
    case 0x407:
        if (flag_ == 0) { // The clan's registration video, then 0x412.
            play({mode_ == 1 ? "ajfrgstr" : "aworgstr"}, 0x412, 0x407, false); // FUN_10007c68
            break;
        }
        cursor_shown_ = true;
        hall_ = std::make_unique<ShellHall>(database_, directory_, mode_, wparam); // FUN_10004730
        if (wparam == 0x412 && new_pilot_) { // A new pilot's greeting, 0x69 at volume 127
            greeting_ = sound_.load(0x69);
            greeting_->volume(0x7f);
            if (mode_ == 0) greeting_->start();  // Jade Falcon's waits for the doors (FUN_10004aca).
            else if (mode_ != 1) greeting_.reset();
            new_pilot_ = false;
        }
        if (mode_ == 0) { // Wolf's hall loop, 0x4f at volume 50
            voices_.push_back(sound_.load(0x4f));
            voices_.back()->volume(0x32);
            voices_.back()->loop_forever();
            voices_.back()->start();
        }
        break;
    default:
        if (message == 0x410 && resuming_) { // FUN_10021640's post: no mission is ready.
            resuming_ = false;
            post(wparam, 0x410);
            break;
        }
        if (message == 0x409) { // FUN_1000f159
            // SimMain's files, from the save directory first; DOS names in either case.
            const auto read_save = [&](std::string name) {
                for (const auto& folder : {save_directory_, directory_})
                    for (int pass = 0; pass < 2; ++pass) {
                        for (auto& c : name)
                            c = static_cast<char>(pass ? std::tolower(static_cast<unsigned char>(c))
                                                       : std::toupper(static_cast<unsigned char>(c)));
                        if (std::filesystem::exists(folder / name)) return read_file(folder / name);
                    }
                return std::vector<std::uint8_t>{};
            };
            auto car = read_save("MW2CAR.CFG");
            const auto msn = read_save("MW2MSN.CFG");
            if (car.empty() || msn.empty()) { stopped_ = true; log_.push_back("debrief without SimMain's files"); break; }
            car.resize(std::max(car.size(), kMissionStatsSize)); // Only the first 0x50 bytes are read.
            std::fill(car.begin() + 0x50, car.end(), std::uint8_t{0});
            const auto stats = decode_mission_stats(car);
            const auto results = decode_mission_results(msn);
            // FUN_100027d0; without MW2DIF.CFG the port takes medium with heat tracking.
            ShellDifficulty difficulty;
            difficulty.bytes[3] = difficulty.bytes[4] = difficulty.bytes[5] = 1;
            if (const auto dif = read_save("MW2DIF.CFG"); dif.size() >= 0x17) difficulty = decode_shell_difficulty(dif);
            auto* pilot = current_pilot();
            PilotRecord scratch;
            if (mode_ == 2 || !pilot) pilot = &scratch; // Mode 2's changes are never saved.
            else debrief_snapshot_ = *pilot;
            const auto result = native_shell_mission_return(mode_, *pilot, difficulty, stats, results,
                debrief_star(stars_.stars[0]));
            if (mode_ != 2) save_career();
            if (!project_ && std::filesystem::exists(directory_ / "MW2.PRJ"))
                project_ = std::make_unique<Project>(Project::load(directory_ / "MW2.PRJ"));
            const auto font = parse_vfx_font(database_.raw(0x20));
            debrief_success_ = results.status == 2;
            debrief_screen_ = std::make_unique<ShellDebriefScreen>(database_, project_.get(), mode_, mission_,
                results.status == 2, *pilot, shell_debrief_markup(font, result));
            debrief_screen_->typing_sound(typing_voice());
            log_.push_back("debrief " + mission_ + ": honor " + std::to_string(result.debrief.honor) + ", career " +
                std::to_string(result.career_honor));
            break;
        }
        if (message == 0x410) { // Hand-over: ShellMain returns 0x401.
            launch_ = hand_over(static_cast<std::int32_t>(wparam == 0x406 ? 0x409 : wparam), mission_);
            log_.push_back("launch " + mission_ + " (resume " + hex(static_cast<std::uint32_t>(launch_->message)) + ")");
            stopped_ = true;
            break;
        }
        if (message == 0x406) { // FUN_10007280
            auto* pilot = current_pilot();
            if (!project_ && std::filesystem::exists(directory_ / "MW2.PRJ"))
                project_ = std::make_unique<Project>(Project::load(directory_ / "MW2.PRJ"));
            if (!project_) { stopped_ = true; break; }
            const std::string name = pilot ? std::string(pilot->name.data(), strnlen(pilot->name.data(), 16)) : "";
            const bool finale = pilot && pilot->mission == 15 && pilot->rank > 5;
            briefing_screen_ = std::make_unique<ShellBriefingScreen>(database_, *project_, mode_, mission_, finale,
                name == "FERRARI");
            if (briefing_screen_->empty()) { // No text: launch at once.
                briefing_screen_.reset();
                post(0x410, 0x406);
            } else briefing_screen_->typing_sound(typing_voice());
            break;
        }
        if (message == 0x411 && mode_ != 2) { // FUN_1001acd2
            auto* pilot = current_pilot();
            if (!pilot) { stopped_ = true; log_.push_back("ready room without a pilot"); break; }
            const auto campaign = shell_campaign(mode_);
            if (wparam == 0x407 || wparam == 0x409) {
                stars_.set(0, 0, 3, 1, 100);
                if (pilot->mission >= 0 && static_cast<std::size_t>(pilot->mission) < campaign.size())
                    mission_ = campaign[static_cast<std::size_t>(pilot->mission)].world;
                load_mission(mission_, true);
            }
            stars_.set(1, 0, 0, 0, 100);
            stars_.set(0, -1, -1, -1, -1);
            (void)stars_.member(0, nullptr, nullptr);
            const bool cheat = std::string(pilot->name.data(), strnlen(pilot->name.data(), pilot->name.size())) == "FREEBIRTHTOAD";
            const auto& member = stars_.stars[0].members[static_cast<std::size_t>(std::clamp(stars_.stars[0].field_04, 0, 2))];
            const auto chassis = stars_.stars[0].field_04 < stars_.stars[0].slots && stars_.stars[0].field_04 < stars_.stars[0].count
                ? member.chassis : -1;
            ready_ = std::make_unique<ShellReadyRoom>(database_, directory_, mode_, wparam, cheat, chassis);
            break;
        }
        if (message == 0x40b) { // FUN_10021f10
            archive_ = std::make_unique<ShellArchive>(database_, directory_, mode_, &sound_);
            archive_->typing_sound(typing_voice());
            archive_from_ = wparam;
            break;
        }
        if (message == 0x414 && mode_ != 2) { // FUN_100218d0
            training_ = std::make_unique<ShellTraining>(database_, directory_, mode_);
            break;
        }
        if (message == 0x40d || (message == 0x411 && mode_ == 2)) { // FUN_10019d26
            if (!project_ && std::filesystem::exists(directory_ / "MW2.PRJ"))
                project_ = std::make_unique<Project>(Project::load(directory_ / "MW2.PRJ"));
            if (!project_) { stopped_ = true; break; }
            mode_ = 2;
            trials_ = std::make_unique<ShellTrials>(database_, directory_, *project_, stars_, trial_, wparam);
            if (wparam == 0x40e) { // FUN_10019d26: 0x52 at volume 30, arriving from the main menu
                voices_.push_back(sound_.load(0x52));
                voices_.back()->volume(0x1e);
                voices_.back()->start();
            }
            mission_ = trials_->mission();
            if (!trials_->briefing().launch_picture.empty()) briefing_picture_ = trials_->briefing().launch_picture;
            break;
        }
        if (message == 0x40f) { // FUN_10015614
            if (!project_ && std::filesystem::exists(directory_ / "MW2.PRJ"))
                project_ = std::make_unique<Project>(Project::load(directory_ / "MW2.PRJ"));
            if (!project_) { stopped_ = true; break; }
            const bool starmate = starmate_ && wparam == 0x413;
            starmate_ = false;
            mech_lab_ = std::make_unique<ShellMechLab>(database_, directory_, save_directory_, *project_, mode_, stars_,
                starmate, wparam);
            for (const auto& c : mech_lab_->take_sounds()) cue(c); // FUN_10015614's FUN_1001512d
            break;
        }
        if (message == 0x413) { // FUN_100065da on the active star
            const auto campaign = shell_campaign(mode_);
            auto* pilot = current_pilot();
            std::string title;
            if (pilot && pilot->mission >= 0 && static_cast<std::size_t>(pilot->mission) < campaign.size())
                title = campaign[static_cast<std::size_t>(pilot->mission)].title;
            star_config_ = std::make_unique<ShellStarConfig>(database_, directory_, mode_, stars_.active(), title);
            break;
        }
        if (message == 0x412) { // FUN_10017eb7
            cursor_shown_ = true;
            voices_.push_back(sound_.load(0x51)); // 0x51 at volume 30
            voices_.back()->volume(0x1e);
            voices_.back()->start();
            registry_ = std::make_unique<ShellRegistry>(database_, mode_, pilots_);
            flag_ = 0;
            break;
        }
        stopped_ = true;
        log_.push_back("screen " + hex(message) + " is not ported yet");
        break;
    }
}

std::shared_ptr<ShellVoice> ShellRunner::typing_voice() {
    auto voice = voices_.emplace_back(sound_.load(0x4d)); // FUN_10020240: looped, volume left at 1
    voice->loop_forever();
    return voice;
}

void ShellRunner::cue(const ShellSoundCue& c) {
    if (c.replaces) { // FUN_1001512d stops and frees the last, then loads the new one.
        replacing_ = sound_.load(c.id);
        replacing_->volume(c.volume);
        replacing_->start();
        return;
    }
    // A screen keeps one sample object per sound and restarts it (FUN_1002553b).
    std::shared_ptr<ShellVoice> voice;
    for (const auto& v : voices_)
        if (v->id() == c.id) voice = v;
    if (!voice) voice = voices_.emplace_back(sound_.load(c.id));
    voice->volume(c.volume);
    voice->start();
}

std::vector<std::int16_t> ShellRunner::take_sound() {
    std::vector<std::int16_t> out;
    out.swap(sound_buffer_);
    return out;
}

void ShellRunner::sound_tick() {
    // FUN_100052a5: once 0x68 is over, 0x4a loops, fading in from 0 to 30 a step per 500
    // ticks; each later tick steps the fade.
    if (screen_ == 0x40e && !movie_) {
        if (!menu_loop_ && menu_intro_ && !menu_intro_->playing()) {
            menu_loop_ = sound_.load(0x4a);
            menu_loop_->loop_forever();
            menu_loop_->start();
            menu_loop_->fade(500, 1000, 0, 0x1e);
        } else if (menu_loop_) menu_loop_->fade_step();
    }
    // FUN_10004aca: Jade Falcon's greeting once both doors are done.
    if (greeting_ && hall_ && !greeting_->playing() && hall_->doors_done()) {
        greeting_->start();
        voices_.push_back(std::move(greeting_));
    }
    // FUN_10021a10: with the courses open, 0x4c loops at volume 50.
    if (training_ && !training_loop_ && training_->courses_open()) {
        training_loop_ = true;
        voices_.push_back(sound_.load(0x4c));
        voices_.back()->volume(0x32);
        voices_.back()->loop_forever();
        voices_.back()->start();
    }
}

void ShellRunner::step(double ms, int mouse_x, int mouse_y, bool click, bool key) {
    if (std::exchange(key_taken_, false)) key = false;
    // AIL mixes in the background, whatever the shell is doing.
    sound_clock_ += ms * ShellSound::kRate / 1000.0;
    const auto frames = static_cast<std::size_t>(sound_clock_);
    sound_clock_ -= static_cast<double>(frames);
    if (frames) {
        std::vector<float> sum(frames, 0.0f);
        sound_.mix_into(sum);
        music_.render(sum, ShellSound::kRate);
        if (sound_out_)
            for (const auto v : sum) sound_buffer_.push_back(static_cast<std::int16_t>(std::clamp(v, -32768.0f, 32767.0f)));
    }
    for (const auto id : sound_.take_started()) log_.push_back("sound " + std::to_string(id));
    if (launch_voice_) { // FUN_10025589 holds the shell until the sample ends.
        if (launch_voice_->playing()) return;
        launch_voice_.reset();
        post(0x410, 0x40d);
        while (!queue_.empty()) {
            const auto [message, wparam] = queue_.front();
            queue_.pop_front();
            dispatch(message, wparam);
        }
        return;
    }
    if (box_) { // DialogBoxParamA is modal: nothing else runs until it ends.
        if (click)
            if (const auto result = box_->click(mouse_x, mouse_y)) close_box(*result);
        return;
    }
    if (cockpit_) { // FUN_1000d97f
        last_mouse_x_ = mouse_x;
        last_mouse_y_ = mouse_y;
        cockpit_->advance(ms);
        if (click) cockpit_result(cockpit_->click(mouse_x, mouse_y));
        return;
    }
    if (modern_controls_) {
        last_mouse_x_ = mouse_x;
        last_mouse_y_ = mouse_y;
        modern_controls_->advance(ms);
        if (click) modern_controls_result(modern_controls_->click(mouse_x, mouse_y));
        return;
    }
    // FUN_100039f5 / FUN_1000f9d2: any press or key closes the Hall of Honor and the Keshik.
    if (hall_of_honor_ || keshik_) {
        if (hall_of_honor_) hall_of_honor_->advance(ms);
        if (keshik_) keshik_->advance(ms);
        if (click || key) {
            hall_of_honor_.reset();
            keshik_.reset();
        }
        return;
    }
    if (combat_) { // FUN_1001d610 holds the screen's procedure until it closes.
        combat_->advance(ms);
        if (key) close_combat_variables();
        else if (click) {
            const bool preview = combat_->click(mouse_x, mouse_y);
            apply_sound_cfg(combat_->sound_cfg()); // The sliders act at once (FUN_10024f7c)
            if (preview && combat_voice_) combat_voice_->start(); // FUN_10002673
        }
        return;
    }
    if (dialog_) {
        if (click)
            if (const auto command = dialog_->click(mouse_x, mouse_y); command && dialog_command_(*command)) {
                log_.push_back("dialog " + hex(dialog_->id()) + " closed");
                dialog_.reset();
            }
        return;
    }
    for (sound_ticks_ += ms; sound_ticks_ >= kShellTickMs && !dialog_; sound_ticks_ -= kShellTickMs) {
        tips_tick();
        if (!dialog_) sound_tick();
    }
    if (dialog_) return;
    // FUN_10001335: a press within 200 ms of the last one recorded is a double click (+0x1c),
    // wherever it lands; a double click leaves the recorded time alone.
    clock_ms_ += ms;
    if (movie_ && (mouse_x != last_mouse_x_ || mouse_y != last_mouse_y_)) cursor_shown_ = false;
    last_mouse_x_ = mouse_x;
    last_mouse_y_ = mouse_y;
    bool double_click = false;
    if (click) {
        if (last_press_ms_ && clock_ms_ - *last_press_ms_ <= 200) double_click = true;
        else last_press_ms_ = clock_ms_;
    }
    if (movie_ && (click || key)) {
        log_.push_back("movie skipped");
        post(movie_->next(), movie_->wparam());
        movie_.reset();
    } else if (click && registry_) {
        {
            const auto result = registry_->click(mouse_x, mouse_y, double_click);
            if (result.enter_hall) flag_ = 1;
            if (result.message && *result.message == 0x410) { // FUN_10018197's launch of an old mission
                mission_ = registry_->chosen_mission();
                stars_.set(0, 0, 3, 1, 100);
                load_mission(mission_, true);
                stars_.set(1, 0, 0, 0, 100);
                stars_.set(0, -1, -1, -1, -1);
                if (auto* pilot = registry_->current())
                    (void)stars_.member(0, nullptr, std::string(pilot->name.data(), strnlen(pilot->name.data(), 16)).c_str());
            }
            if (result.message) post(*result.message, 0x412);
            if (registry_->confirming()) // 0x100183bc
                message_box("Terminate MechWarrior?#Yes|No", [this](int answer) {
                    if (answer == 0) new_pilot_ = false; // 0x100183e0
                    if (registry_) registry_->answer(answer == 0);
                });
        }
    } else if (archive_) {
        if (click) // FUN_1002201d: leaving posts back the wParam 0x40b came with.
            if (archive_->click(mouse_x, mouse_y)) post(archive_from_, 0x40b);
    } else if (training_) {
        if (click) {
            const auto result = training_->click(mouse_x, mouse_y);
            if (!result.mission.empty()) load_mission(mission_ = result.mission, false); // FUN_10019737(world, 0, 0)
            if (result.message) post(*result.message, 0x414);
        }
    } else if (trials_) {
        if (click) {
            const auto result = trials_->click(mouse_x, mouse_y);
            mission_ = trials_->mission();
            if (!trials_->briefing().launch_picture.empty()) briefing_picture_ = trials_->briefing().launch_picture;
            if (result.message == 0x410) { // FUN_10001f1f: the camouflage for the launch
                // FUN_1001a102 first plays 0x4e (volume 1, never set) through FUN_10025589,
                // which waits for it to end; the launch follows it.
                launch_voice_ = sound_.load(0x4e);
                launch_voice_->start();
                const auto bytes = encode_shell_instmap(*project_, result.clans[0], result.clans[1]);
                std::ofstream(save_directory_ / "instmap1.bwd", std::ios::binary)
                    .write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
            } else if (result.message) post(*result.message, 0x40d);
        }
    } else if (mech_lab_) {
        if (click) {
            const auto result = mech_lab_->click(mouse_x, mouse_y, double_click);
            for (const auto& c : result.sounds) cue(c);
            if (!result.notice.empty()) {
                if (result.confirm_delete)
                    message_box(result.notice, [this](int answer) {
                        if (answer != 1 && mech_lab_) mech_lab_->delete_variant(); // Not "No"
                    });
                else message_box(result.notice);
            }
            if (result.message) post(*result.message, 0x40f);
        }
    } else if (star_config_) {
        if (click) {
            const auto result = star_config_->click(mouse_x, mouse_y, double_click);
            if (result.sound) cue(*result.sound);
            if (result.message) {
                starmate_ = result.starmate;
                post(*result.message, 0x413);
            }
        }
    } else if (debrief_screen_) {
        if (click)
            if (const auto action = debrief_screen_->click(mouse_x, mouse_y)) {
                auto* pilot = current_pilot();
                if (*action == ShellDebriefScreen::Action::Exit) { // FUN_1000f49e
                    std::uint32_t next = 0x411;
                    if (mode_ != 2 && debrief_success_ && pilot) {
                        const auto campaign = shell_campaign(mode_);
                        if (pilot->mission < 16) {
                            if (static_cast<std::size_t>(pilot->mission) < campaign.size())
                                mission_ = campaign[static_cast<std::size_t>(pilot->mission)].world;
                        } else next = 0x416;
                    }
                    post(next, 0x409);
                } else if (*action == ShellDebriefScreen::Action::Replay) {
                    if (debrief_success_) // 0x1007dc70; Yes undoes the mission's career change.
                        message_box("Are you Sure?#Yes|No", [this](int answer) {
                            if (answer != 0) return;
                            if (auto* current = current_pilot(); current && debrief_snapshot_) *current = *debrief_snapshot_;
                            save_career();
                            post(0x406, 0x409);
                        });
                    else post(0x406, 0x409);
                }
            }
    } else if (briefing_screen_) {
        if (click)
            if (const auto message = briefing_screen_->click(mouse_x, mouse_y)) post(*message, 0x406);
    } else if (ready_) {
        if (click) {
            auto* pilot = current_pilot();
            const auto campaign = shell_campaign(mode_);
            const bool ranked = pilot && pilot->mission >= 0 && static_cast<std::size_t>(pilot->mission) < campaign.size() &&
                campaign[static_cast<std::size_t>(pilot->mission)].ranked;
            const auto result = ready_->click(mouse_x, mouse_y, ranked);
            if (result.table_clip) { // FUN_1001af4d: 0x64 at volume 50 with the clip
                voices_.push_back(sound_.load(0x64));
                voices_.back()->volume(0x32);
                voices_.back()->start();
            }
            if (!result.notice.empty()) message_box(result.notice);
            if (result.mission && pilot) { // FREEBIRTHTOAD: jump, save, load
                pilot->mission = *result.mission;
                save_career();
                mission_ = campaign[static_cast<std::size_t>(*result.mission)].world;
                stars_.set(0, 0, 3, 1, 100);
                load_mission(mission_, true);
            }
            if (result.message) post(*result.message, 0x411);
        }
    } else if (hall_) {
        if (click) {
            std::int32_t position = 0;
            for (std::size_t i = 0; i < pilots_.size(); ++i)
                if (pilots_[i].selected && pilots_[i].exists && static_cast<std::int32_t>(i / 10) == mode_)
                    position = pilots_[i].mission;
            if (const auto message = hall_->click(mouse_x, mouse_y, position)) {
                if (*message == 0x416) // 0x10004db4, then the ending.
                    message_box("This pilot has|already won the game.#Finale", [this](int) { post(0x416, 0x407); });
                else if (*message == 0x412) { // FUN_10004aca: REGISTER replays the registration video.
                    flag_ = 0;
                    post(0x407, 0x407);
                } else post(*message, 0x407);
            }
        }
    } else if (click && screen_ == 0x40e && !movie_) {
        if (const auto action = menu_.click(mouse_x, mouse_y)) {
            mode_ = action->mode; // *param_2 in FUN_100052a5
            post(action->message, 0x40e);
        }
    }
    if (movie_ && movie_->advance(ms)) post(movie_->next(), movie_->wparam());
    if (hall_)
        if (const auto message = hall_->advance(ms)) post(*message, 0x407);
    if (ready_)
        if (const auto result = ready_->advance(ms); result.message) post(*result.message, 0x411);
    if (star_config_) star_config_->advance(ms, mouse_x, mouse_y, click);
    if (mech_lab_) mech_lab_->advance(ms, mouse_x, mouse_y, click);
    if (trials_) trials_->advance(ms);
    if (training_)
        if (const auto result = training_->advance(ms); result.message) post(*result.message, 0x414);
    if (archive_) archive_->advance(ms);
    if (briefing_screen_) briefing_screen_->advance(ms);
    if (debrief_screen_) debrief_screen_->advance(ms);
    while (!queue_.empty()) {
        const auto [message, wparam] = queue_.front();
        queue_.pop_front();
        dispatch(message, wparam);
    }
}

void ShellRunner::key_code(std::uint32_t code) {
    if (box_) return;
    if (modern_controls_ && !cockpit_) modern_controls_->key_code(code);
    else if (archive_) {
        if (archive_->key(code)) post(archive_from_, 0x40b);
    } else if (briefing_screen_) briefing_screen_->key(code);
    else if (debrief_screen_) debrief_screen_->key(code);
}

void ShellRunner::type(char c) {
    if (box_) {
        if (const auto result = box_->key(c)) close_box(*result);
        return;
    }
    if (cockpit_ && !box_) {
        cockpit_result(cockpit_->key(c));
        return;
    }
    if (modern_controls_ && !box_) {
        modern_controls_result(modern_controls_->key(c));
        key_taken_ = !modern_controls_;
        return;
    }
    if (dialog_) {
        if (const auto command = dialog_->key(c); command && dialog_command_(*command)) {
            log_.push_back("dialog " + hex(dialog_->id()) + " closed");
            dialog_.reset();
        }
        return;
    }
    if (star_config_) {
        star_config_->type(c);
        return;
    }
    if (mech_lab_) {
        mech_lab_->type(c);
        return;
    }
    if (!registry_) return;
    if (c == '\r') {
        if (registry_->finish_entry(random_.next())) new_pilot_ = true; // DAT_10087c4c
    }
    else if (c == '\b') registry_->backspace();
    else registry_->type(c);
}

ShellCanvas ShellRunner::frame(int mouse_x, int mouse_y) const {
    auto canvas = screen_frame(mouse_x, mouse_y);
    if (box_) box_->draw(canvas);
    if (dialog_) dialog_->draw(canvas);
    return canvas;
}

ShellCanvas ShellRunner::screen_frame(int mouse_x, int mouse_y) const {
    if (cockpit_) return cockpit_->render();
    if (modern_controls_) return modern_controls_->render();
    if (keshik_) return keshik_->render();
    if (hall_of_honor_) return hall_of_honor_->render();
    if (combat_) return combat_->render();
    if (movie_) return movie_->canvas();
    if (registry_) return registry_->render(mouse_x, mouse_y);
    if (hall_) return hall_->render(mouse_x, mouse_y);
    if (ready_) return ready_->render(mouse_x, mouse_y);
    if (briefing_screen_) return briefing_screen_->render(mouse_x, mouse_y);
    if (debrief_screen_) return debrief_screen_->render(mouse_x, mouse_y);
    if (star_config_) return star_config_->render(mouse_x, mouse_y);
    if (mech_lab_) return mech_lab_->render(mouse_x, mouse_y);
    if (trials_) return trials_->render(mouse_x, mouse_y);
    if (training_) return training_->render(mouse_x, mouse_y);
    if (archive_) return archive_->render(mouse_x, mouse_y);
    if (screen_ == 0x40e) return menu_.render(mouse_x, mouse_y);
    return {};
}

std::vector<std::string> ShellRunner::take_log() {
    for (const auto id : sound_.take_started()) log_.push_back("sound " + std::to_string(id));
    std::vector<std::string> out;
    out.swap(log_);
    return out;
}

} // namespace mech2
