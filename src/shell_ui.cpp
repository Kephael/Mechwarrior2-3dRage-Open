#include "mech2/shell_ui.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string_view>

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
    if (confirming_) // The port's stand-in for FUN_10002c19's message box.
        draw_shell_text(canvas, label_font_, 320, 30, "~TERMINATE MECHWARRIOR? (Y/N)", remap);
    return canvas;
}

ShellRegistry::Result ShellRegistry::click(int x, int y, bool double_click) {
    if (editing() || confirming_) return {};
    if (mission_list_ && current_) // FUN_10013b5b over the list rows.
        for (const auto& item : panel())
            if (item.mission >= 0 && item.mission < current_->mission && x >= item.x && x < item.x + item.w &&
                y >= item.y && y < item.y + item.h) {
                chosen_ = shell_campaign(mode_)[static_cast<std::size_t>(item.mission)].world;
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

void ShellRegistry::finish_entry(std::uint32_t random) {
    if (!editing()) return;
    auto& pilot = pilots_[first_ + static_cast<std::size_t>(editing_)];
    editing_ = -1;
    if (entry_.empty()) return;
    for (std::size_t i = first_; i < first_ + 10; ++i) pilots_[i].selected = 0;
    native_create_pilot(pilot, entry_, random);
    current_ = &pilot;
    enabled_[11] = enabled_[12] = true;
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

bool ShellSlot::playing() const noexcept { return active_ && !(flags_ & 1); }

ShellSlot::ShellSlot(const std::filesystem::path& file, int x, int y, std::uint32_t flags)
    : video_(read_file(file)), x_(x), y_(y), flags_(flags) {
    if (flags_ & 0x80) { // FUN_10008d53: x at the centre, y at the bottom.
        x_ -= static_cast<int>(video_.width()) / 2;
        y_ -= static_cast<int>(video_.height());
    }
    if (video_.next(frame_)) shown_ = 1;
    else active_ = false;
}

void ShellSlot::advance(double ms) {
    if (!active_ || (flags_ & 1)) return;
    clock_ += ms;
    while (active_ && !(flags_ & 1) && clock_ >= video_.frame_ms()) {
        clock_ -= video_.frame_ms();
        if (shown_ < video_.frame_count() && video_.next(frame_)) {
            ++shown_;
            continue;
        }
        if (flags_ & 4) flags_ |= 1;                  // Hold the last frame.
        else if (flags_ & 8) {                        // Loop: SmackGoto(1).
            video_.rewind();
            if (video_.next(frame_)) shown_ = 1;
        } else active_ = false;                       // 0x40000001: close and erase.
    }
}

void ShellSlot::draw(ShellCanvas& canvas) const {
    if (!active_ || (flags_ & 0x20)) return;
    const auto w = static_cast<int>(video_.width()), h = static_cast<int>(video_.height());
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
    const auto path = movie_path(directory_, name);
    if (path.empty()) return nullptr; // FUN_10009178 returns -1.
    return std::make_unique<ShellSlot>(path, x, y, flags);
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
            if (!slot->active()) slot.reset();
        }
    if (pending_ < 0) return std::nullopt;
    // FUN_10004aca: waits for slot `pending_` to end.
    const auto index = static_cast<std::size_t>(pending_);
    if (index < slots_.size() && slots_[index]) return std::nullopt;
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
    for (const auto& slot : slots_)
        if (slot) slot->draw(canvas);
    const auto hovered = shell_hotspot_at(hotspots_, mouse_x, mouse_y);
    if (hovered >= 0 && pending_ < 0) {
        const auto& h = hotspots_[static_cast<std::size_t>(hovered)];
        draw_shell_text(canvas, font_, h.label_x, h.label_y, h.label, shell_hotspot_remap());
    }
    return canvas;
}

std::unique_ptr<ShellSlot> ShellReadyRoom::open(const std::string& name, int x, int y, std::uint32_t flags) const {
    const auto path = movie_path(directory_, name);
    if (path.empty()) return nullptr;
    return std::make_unique<ShellSlot>(path, x, y, flags);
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
            if (!slot->active()) slot.reset();
        }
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
    for (const auto& slot : slots_)
        if (slot) slot->draw(canvas);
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

constexpr std::array<int, 19> kTabStops{0, 36, 72, 108, 144, 180, 216, 252, 288, 324, 360, 396, 432, 468, 504, 540, 576,
    612, 640}; // 0x10076260, the last (0x100762a8) for anything past 612

// The next tab stop past `column`.
int next_tab_stop(int column) {
    for (const int stop : kTabStops)
        if (column < stop) return stop;
    return kTabStops.back();
}

// FUN_1002040a's tokens.
enum class Token { End, Newline, Centre, PageBreak, Word, Tab, Link, Back, Goto };

struct Tokenizer {
    const std::string& text;
    std::size_t at{};
    int number{};

    // FUN_100203b8: the spaces after a token stay with it.
    std::string spaces() {
        std::string out;
        while (at < text.size() && text[at] == ' ') { out += ' '; ++at; }
        return out;
    }
    // `word` gets a word with its trailing spaces; Link, Back and Goto set `number`.
    Token next(std::string& word) {
        word.clear();
        if (at >= text.size()) return Token::End;
        if (text[at] == '\\' && at + 1 < text.size()) {
            const char code = static_cast<char>(std::tolower(static_cast<unsigned char>(text[at + 1])));
            const auto digits = [&](std::size_t n) {
                const auto s = text.substr(at + 2, n);
                at = std::min(text.size(), at + 2 + n);
                number = std::atoi(s.c_str());
            };
            Token token = Token::Word;
            switch (code) {
            case 'a': digits(2); token = Token::Link; break;
            case 'b': digits(3); token = Token::Back; break;
            case 'g': digits(3); token = Token::Goto; break;
            case 'c': at += 2; token = Token::Centre; break;
            case 'n': at += 2; token = Token::Newline; break;
            case 's': at += 2; token = Token::PageBreak; break;
            case 't': at += 2; token = Token::Tab; break;
            default: break;
            }
            if (token != Token::Word) { (void)spaces(); return token; }
        }
        // A word runs to a space or the next escape; another "\x" stays inside it.
        while (at < text.size() && text[at] != ' ') {
            if (text[at] == '\\' && at + 1 < text.size() &&
                std::string_view{"abcgnstABCGNST"}.find(text[at + 1]) != std::string_view::npos && !word.empty())
                break;
            if (text[at] == '\\' && at + 1 < text.size()) {
                word += '\\';
                word += static_cast<char>(text[at + 1] & 0x7f);
                at += 2;
                continue;
            }
            word += static_cast<char>(text[at++] & 0x7f);
        }
        word += spaces();
        return Token::Word;
    }
};

// A word's drawn width: "\x" pairs draw only the x (FUN_10018c80 skips the backslash).
int word_width(const VfxFont& font, const std::string& word) {
    std::string drawn;
    for (std::size_t i = 0; i < word.size(); ++i)
        if (word[i] != '\\') drawn += word[i];
    return shell_text_width(font, drawn);
}

std::string three_digits(int n) {
    char buffer[16];
    std::snprintf(buffer, sizeof buffer, "%03d", n);
    return buffer;
}

} // namespace

std::vector<ShellTextPage> layout_shell_text(const VfxFont& font, const std::string& text, int x, int y, int width,
    int height) {
    std::vector<ShellTextPage> pages;
    const int line_height = static_cast<int>(font.point_height) + 2;
    const int space = shell_text_width(font, " ");
    Tokenizer tokens{text};
    while (tokens.at < text.size()) {
        ShellTextPage page;
        int line_y = y - line_height; // FUN_10020240
        std::string line;
        int line_width = 0;
        bool centre = false, link = false;
        std::size_t line_start = tokens.at;
        // The page is full when the line about to be drawn would pass its bottom.
        const auto full = [&] { return !page.lines.empty() && y + height < line_y + 2 * line_height; };
        const auto flush = [&] { // FUN_100208af
            if (centre && space > 0) { // \c: pad with (width - line) / 2 / space spaces.
                const int pad = (width - line_width) / 2;
                if (pad > 0) line.insert(0, static_cast<std::size_t>(pad / space), ' ');
            }
            centre = false;
            line_y += line_height;
            if (!line.empty()) page.lines.push_back({x, line_y, line});
            line.clear();
            line_width = 0;
        };
        for (;;) {
            const auto start = tokens.at;
            std::string word;
            const auto token = tokens.next(word);
            if (token == Token::End || token == Token::PageBreak || token == Token::Newline) {
                if (full()) { tokens.at = line_start; break; }
                flush();
                line_start = tokens.at;
                if (token == Token::Newline) continue;
                break;
            }
            if (token == Token::Centre) { centre = true; continue; }
            if (token == Token::Link) { link = true; continue; }
            if (token == Token::Tab) { line += "\\t"; line_width = next_tab_stop(line_width); continue; }
            if (token == Token::Back) { line += "\\b" + three_digits(tokens.number); line_width -= tokens.number; continue; }
            if (token == Token::Goto) { line += "\\g" + three_digits(tokens.number); line_width = tokens.number; continue; }
            const int w = word_width(font, word);
            if (!line.empty() && width < line_width + w) { // Wrap.
                if (full()) { tokens.at = line_start; break; }
                flush();
                line_start = start;
            }
            if (link) { line += "\\a"; link = false; }
            line += word;
            line_width += w;
        }
        if (!page.lines.empty()) pages.push_back(std::move(page));
    }
    return pages;
}

void draw_shell_line(ShellCanvas& canvas, const VfxFont& font, const ShellTextLine& line,
    const std::array<std::uint8_t, 256>& remap, const std::array<std::uint8_t, 256>& link_remap) {
    int x = line.x;
    const auto* colours = &remap;
    const auto& t = line.text;
    for (std::size_t i = 0; i < t.size();) {
        if (t[i] == '\\' && i + 1 < t.size()) {
            colours = &remap;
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
            ++i; // FUN_10018c80 skips the backslash; the next character draws.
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
}

ShellBriefingScreen::ShellBriefingScreen(const MPackDatabase& database, const Project& project, std::int32_t mode,
    const std::string& mission, bool finale, bool skip_allowed)
    : background_(decode_pcx(database.unpack(mode == 1 ? 0x17 : mode == 0 ? 0x10 : 0xa))),
      text_font_(parse_vfx_font(database.raw(0x20))), label_font_(parse_vfx_font(database.raw(0x1c))) {
    std::string name;
    if (finale) name = mode == 1 ? "KTJFBRF1" : "KTWOBRF1"; // 0x10079a6c / 0x10079a60
    else {
        for (std::size_t i = 0; i < 4; ++i) name += i < mission.size() && mission[i] != '.' ? mission[i] : '_';
        name += "BRF1";
    }
    for (auto& c : name) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    name += ".BWD";
    std::string text;
    for (const auto& e : project.entries())
        if (e.category == "BWD" && e.filename == name)
            for (const auto& chunk : parse_bwd(project.data(e)))
                if (chunk.tag == "ORDR")
                    text.assign(reinterpret_cast<const char*>(chunk.payload.data()), chunk.payload.size());
    if (!text.empty()) text.pop_back(); // FUN_10003325 terminates over the last byte.
    // The text boxes (x, y, width, height).
    const std::array<std::array<int, 4>, 3> boxes{{{0x58, 0x1e, 0x1c6, 400}, {0x62, 0x33, 0x193, 0x174}, {0x58, 0x1e, 0x1c6, 0x198}}};
    const auto& box = boxes[static_cast<std::size_t>(std::clamp(mode, 0, 2))];
    pages_ = layout_shell_text(text_font_, text, box[0], box[1], box[2], box[3]);
    hotspots_ = {{430, 450, 529, 474, 480, 455, "<~ABORT"}, {110, 450, 209, 474, 160, 455, "<~SITUATION"},
        {270, 450, 369, 474, 320, 455, "<~LAUNCH"}};
    if (skip_allowed) hotspots_.push_back({540, 450, 639, 474, 590, 455, "<~SKIP"}); // FERRARI
    enabled_.assign(hotspots_.size(), true);
    if (pages_.size() < 2) enabled_[1] = false;
}

std::optional<std::uint32_t> ShellBriefingScreen::click(int x, int y) const {
    int hit = -1;
    for (std::size_t i = 0; i < hotspots_.size(); ++i) {
        const auto& h = hotspots_[i];
        if (enabled_[i] && x >= h.x1 && x <= h.x2 && y >= h.y1 && y <= h.y2) hit = static_cast<int>(i);
    }
    switch (hit) {
    case 0: return 0x411;
    case 2: return 0x410;
    case 3: return 0x409;
    default: return std::nullopt; // SITUATION's viewer (FUN_1002326d) is not ported.
    }
}

ShellCanvas ShellBriefingScreen::render(int, int) const {
    ShellCanvas canvas;
    canvas.pixels = background_.pixels;
    canvas.palette = background_.palette;
    for (std::size_t i = 0; i < hotspots_.size(); ++i)
        if (enabled_[i]) draw_shell_text(canvas, label_font_, hotspots_[i].label_x, hotspots_[i].label_y,
            hotspots_[i].label.substr(1), shell_hotspot_remap());
    // FUN_100033f2's remap: glyph 1 to palette 1, everything else transparent.
    std::array<std::uint8_t, 256> remap{};
    remap.fill(0xff);
    remap[1] = 1;
    if (!pages_.empty())
        for (const auto& line : pages_.front().lines) draw_shell_line(canvas, text_font_, line, remap, remap);
    return canvas;
}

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

ShellRunner::ShellRunner(std::filesystem::path game_directory, std::filesystem::path save_directory)
    : directory_(std::move(game_directory)), database_(read_file(directory_ / "DATABASE.MW2")), menu_(database_),
      save_directory_(save_directory.empty() ? directory_ : std::move(save_directory)), pilots_(default_career()),
      random_(static_cast<std::uint32_t>(std::time(nullptr))) {
    // FUN_10020060: a missing MW2REG.CFG leaves the default career.
    for (const auto& folder : {save_directory_, directory_}) {
        std::ifstream in(folder / "MW2REG.CFG", std::ios::binary);
        if (!in) continue;
        pilots_ = decode_career(std::vector<std::uint8_t>((std::istreambuf_iterator<char>(in)), {}));
        break;
    }
}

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
    hall_.reset();
    ready_.reset();
    briefing_screen_.reset();
    if (registry_) { // FUN_10018197 leaving: FUN_100201cc writes MW2REG.CFG.
        registry_.reset();
        save_career();
    }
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
        hall_ = std::make_unique<ShellHall>(database_, directory_, mode_, wparam); // FUN_10004730
        break;
    default:
        if (message == 0x410) { // Hand-over (FUN_10021782); the stars are not set up yet.
            ShellParams params;
            params.message = static_cast<std::int32_t>(wparam == 0x406 ? 0x409 : wparam);
            params.mode = mode_;
            params.flag = flag_;
            params.pilot = -1;
            for (std::size_t i = 0; i < pilots_.size(); ++i)
                if (pilots_[i].selected && pilots_[i].exists && static_cast<std::int32_t>(i / 10) == mode_)
                    params.pilot = static_cast<std::int32_t>(i);
            params.stars = stars_.stars;               // FUN_100055d0
            params.player_star_current = stars_.current == 0 ? 1 : 0;
            set_shell_command_line(params, mission_, briefing_picture_);
            const auto bytes = encode_shell_params(params);
            std::ofstream out(save_directory_ / "mw2prm.cfg", std::ios::binary);
            if (!out) throw std::runtime_error("cannot write mw2prm.cfg");
            out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
            launch_ = params;
            log_.push_back("launch " + mission_ + " (resume " + hex(static_cast<std::uint32_t>(params.message)) + ")");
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
            }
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
        if (message == 0x412) { // FUN_10017eb7
            registry_ = std::make_unique<ShellRegistry>(database_, mode_, pilots_);
            flag_ = 0;
            break;
        }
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
    } else if (click && registry_) {
        if (registry_->confirming()) {
            // Clicks wait for Y/N.
        } else {
            const bool double_click = mouse_x == last_click_x_ && mouse_y == last_click_y_;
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
        }
        last_click_x_ = mouse_x;
        last_click_y_ = mouse_y;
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
            if (!result.notice.empty()) { notice_ = result.notice; log_.push_back("notice: " + result.notice); }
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
                if (*message == 0x412) { // FUN_10004aca: REGISTER replays the registration video.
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
    while (!queue_.empty()) {
        const auto [message, wparam] = queue_.front();
        queue_.pop_front();
        dispatch(message, wparam);
    }
}

void ShellRunner::type(char c) {
    if (!registry_) return;
    if (registry_->confirming()) {
        if (c == 'y' || c == 'Y') registry_->answer(true);
        else if (c == 'n' || c == 'N' || c == '\x1b') registry_->answer(false);
    } else if (c == '\r') registry_->finish_entry(random_.next());
    else if (c == '\b') registry_->backspace();
    else registry_->type(c);
}

ShellCanvas ShellRunner::frame(int mouse_x, int mouse_y) const {
    if (movie_) return movie_->canvas();
    if (registry_) return registry_->render(mouse_x, mouse_y);
    if (hall_) return hall_->render(mouse_x, mouse_y);
    if (ready_) return ready_->render(mouse_x, mouse_y);
    if (briefing_screen_) return briefing_screen_->render(mouse_x, mouse_y);
    if (screen_ == 0x40e) return menu_.render(mouse_x, mouse_y);
    return {};
}

std::vector<std::string> ShellRunner::take_log() {
    std::vector<std::string> out;
    out.swap(log_);
    return out;
}

} // namespace mech2
