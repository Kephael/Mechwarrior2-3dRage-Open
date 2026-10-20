#include "mech2/native_menu.hpp"

#include <algorithm>
#include <string>

namespace mech2 {
namespace {

using K = NativeMenuKind;
using C = NativeMenuCallback;
using S = NativeMenuSetting;
constexpr auto kNone = S::Count;
constexpr std::string_view kAccept = "Accept (Esc to cancel)";

// .data 0x10198c78 and the pages it links (item stride 0x14 from page +0x18).
constexpr std::array<NativeMenuItem, 6> kMain{{
    {K::Submenu, "Abort Mission", C::None, kNone, 1},
    {K::Submenu, "Graphics", C::None, kNone, 2},
    {K::Submenu, "Audio Ctrl", C::None, kNone, 3},
    {K::Submenu, "Combat Variables", C::None, kNone, 4},
    {K::Submenu, "Flee to Windows", C::None, kNone, 5},
    {K::Accept, kAccept, C::None, kNone, -1}}};
constexpr std::array<NativeMenuItem, 2> kAbort{{
    {K::Label, "Confirmation requested", C::None, kNone, -1},
    {K::Value, kAccept, C::Abort, kNone, -1}}};
constexpr std::array<NativeMenuItem, 4> kGraphics{{
    {K::Value, "Textured Sky", C::Choice, S::TexturedSky, -1},
    {K::Value, "Textured Ground", C::Choice, S::TexturedGround, -1},
    {K::Value, "Filter Textures", C::Choice, S::FilterTextures, -1},
    {K::Accept, kAccept, C::None, kNone, -1}}};
constexpr std::array<NativeMenuItem, 4> kAudio{{
    {K::Value, "Music", C::Slider, S::Music, -1},
    {K::Value, "Sound Effects", C::Slider, S::Effects, -1},
    {K::Value, "Voice", C::Slider, S::Voice, -1},
    {K::Accept, kAccept, C::None, kNone, -1}}};
constexpr std::array<NativeMenuItem, 6> kCombat{{
    {K::Value, "Object textmaps", C::Choice, S::ObjectTextmaps, -1},
    {K::Value, "Terrain textmaps", C::Choice, S::TerrainTextmaps, -1},
    {K::Value, "Display detail", C::Choice, S::DisplayDetail, -1},
    {K::Value, "Object density", C::Choice, S::ObjectDensity, -1},
    {K::Value, "Explosion chunks", C::Choice, S::ExplosionChunks, -1},
    {K::Accept, kAccept, C::None, kNone, -1}}};
constexpr std::array<NativeMenuItem, 2> kFlee{{
    {K::Label, "Confirm your cowardice", C::None, kNone, -1},
    {K::Value, kAccept, C::Flee, kNone, -1}}};
constexpr std::array<NativeMenuPage, 6> kPages{{
    {"MAIN MENU", kMain}, {"ABORT MISSION", kAbort}, {"GRAPHICS", kGraphics},
    {"SET AUDIO VOLUME", kAudio}, {"COMBAT VARIABLES", kCombat}, {"FLEE TO WINDOWS", kFlee}}};

// Descriptor 0x10198e00: text pane 0x10198dd0, sounds +0x24 (select) / +0x28 (move), frame SHP
// +0x10, font +0x2c, colors +0x34/+0x38 and six rows (+0x3c).
constexpr std::int32_t kSelectSound = 0xe1, kMoveSound = 0xdb;
constexpr std::int32_t kFrameShape = 0x118;   // WESCSIM (+ DAT_101791e8)
constexpr std::uint8_t kTextColor = 0xfa, kSelectedColor = 0x0a;
constexpr std::int32_t kRows = 6;
// Slider shapes (0x10198980): MENDL, MBAR, MENDR, MSLIDE.
constexpr std::array<std::int32_t, 4> kSliderShapes{0x46, 0x43, 0x49, 0x55};
constexpr std::int32_t kSliderStep = 0x199a;

std::int32_t round16(std::int64_t product) noexcept {
    return static_cast<std::int32_t>((product >> 16) + ((product >> 15) & 1));
}
bool digit(std::int32_t key) noexcept { return key > 0x2f && key < 0x3a; }
std::int32_t bump(std::int32_t key) noexcept { return key + 1 > 0x39 ? 0x30 : key + 1; }
std::int32_t choices(S setting) noexcept { return setting == S::Count ? 0 : 2; }
std::string_view choice_text(S setting, std::int32_t value) noexcept {
    const bool level = setting == S::DisplayDetail || setting == S::ObjectDensity; // 0x101988f0
    if (value == 0) return level ? "Low" : "Off";                                // 0x10198860
    return level ? "High" : "On";
}

// FUN_100632f0: Tab/199 next, 0xc6/Shift-Tab previous, Enter acts on the item kind, Esc backs out.
void menu_key(std::int32_t key, K kind, std::int32_t& state, std::int32_t& delta) noexcept {
    if (key == 9 || key == 199) delta = 1;
    else if (key == 0xc6 || key == 0x209) delta = -1;
    else if (key == 0x1b) state = 5;
    else if (key == 0xd) {
        if (kind == K::Submenu) state = 3;
        else if (kind == K::Accept) state = 4;
        else if (kind == K::Action || kind == K::Exit) state = 5;
    }
}

struct Draw {
    NativeHudCanvas* canvas;
    const NativeMenuGeometry& g;
    std::int32_t variant;
    void text(std::int32_t x, std::int32_t y, std::string_view s, std::uint8_t color) const {
        if (canvas) canvas->text(g.text.x0 + x, g.text.y0 + y, s, color, g.text);
    }
    void shape(std::int32_t id, std::int32_t x, std::int32_t y) const {
        if (canvas) canvas->shape(id + variant, g.text.x0 + x, g.text.y0 + y, g.text);
    }
    std::int32_t width(std::int32_t id) const {
        const auto b = canvas ? canvas->shape_bounds(id + variant) : std::nullopt;
        return b ? static_cast<std::int32_t>(*b) >> 16 : 0;
    }
};

// FUN_10062400 (choices) and FUN_10061df0 (slider) for item `index` of the current page.
void value_item(NativeOverlayState& s, const NativeMenuItem& item, std::int32_t index, std::int32_t state,
    std::int32_t selected, std::int32_t x, std::int32_t y, std::uint8_t color, const Draw& d) {
    const auto slot = static_cast<std::size_t>(item.setting);
    if (slot >= kNativeMenuSettings) return;
    const bool slider = item.callback == C::Slider;
    const bool digit_hit = s.key - index == 0x31;
    std::int32_t value = s.values[slot];
    std::int32_t delta = 0;
    switch (state) {
    case 1: value = s.engine[slot]; break; // Getter (+0x14).
    case 2:
        if (selected == index) {
            const std::int32_t step = slider ? kSliderStep : 1;
            if (s.key == 0x20 || s.key == 200) delta = step;
            else if (s.key == 0xc9) delta = -step;
            else if (digit_hit) delta = step;
        }
        break;
    case 4: s.engine[slot] = value; break; // Setter (+0x1c) on accept.
    default: break;                        // 5: cancel (+0x20, none for the choices).
    }
    if (slider) {
        value = std::clamp(value + delta, 0, 0x10000);
        if (state != 4 && state != 5 && selected == index) s.engine[slot] = value; // Live +0x18 (0x10030750).
        const std::int32_t cy = y + (d.canvas ? d.canvas->font_height() : 0) / 2;
        const auto bar = d.width(kSliderShapes[1]);
        const auto knob = d.width(kSliderShapes[3]);
        d.shape(kSliderShapes[0], x, cy);
        x += d.width(kSliderShapes[0]);
        d.shape(kSliderShapes[1], x, cy);
        d.shape(kSliderShapes[2], x + bar, cy);
        d.shape(kSliderShapes[3], x + round16(static_cast<std::int64_t>(value) * bar) - knob / 2, cy);
    } else {
        const auto n = choices(item.setting);
        value = ((delta + value + n) % n + n) % n;
        d.text(x, y, choice_text(item.setting, value), color);
    }
    s.values[slot] = value;
}

// FUN_100633a0: input, the page, its items and the stack transition for one frame.
void run_page(NativeOverlayState& s, const Draw& d) {
    if (s.stack.empty()) return;
    const auto index = static_cast<std::size_t>(s.stack.back());
    const auto& page = kPages[index];
    auto& ps = s.pages[index];
    const auto count = static_cast<std::int32_t>(page.items.size());
    std::int32_t accept = -1, label = 0x10, has_label = 0;
    for (std::int32_t i = 0; i < count; ++i) {
        const auto kind = page.items[static_cast<std::size_t>(i)].kind;
        if (kind == K::Accept || kind == K::Exit) accept = i;
        if (kind == K::Label) { has_label = 1; label = i; }
    }
    if (accept == -1) has_label = 0;
    std::int32_t selected = ps.selected, delta = 0, key = s.key;
    const auto kind_at = [&](std::int32_t i) { return page.items[static_cast<std::size_t>(i)].kind; };
    if (ps.state == 0) {
        ps.state = 1;
    } else {
        if (ps.state == 1) ps.state = 2;
        if (s.key != 0) {
            if (digit(s.key)) { // A digit selects its numbered row and acts as Enter.
                const auto n = s.key - 0x30;
                if (n == 0) {
                    if (accept != -1) { selected = accept; key = 0xd; }
                } else if (n < count - has_label) {
                    if (label < n) { selected = n; s.key = bump(s.key); } // The label row is unnumbered.
                    else selected = n - 1;
                    key = 0xd;
                }
            }
            menu_key(key, kind_at(selected), ps.state, delta);
            if (delta != 0) selected = (delta + selected + count) % count;
            if (ps.selected != selected) s.events.push_back({NativeHudEvent::Kind::Sound, kMoveSound, -1});
        }
    }
    if (delta == 0) delta = 1;
    if (kind_at(selected) == K::Label) { // A label row is skipped in the last direction.
        selected = (delta + selected + count) % count;
        if (digit(s.key)) {
            s.key = bump(s.key);
            menu_key(key, kind_at(selected), ps.state, delta);
        }
    }
    ps.selected = selected;
    // Title in +0x34 with a FUN_10006ea0 underline in color 1 (descriptor flag 4 clear).
    d.text(d.g.title[0], d.g.title[1], page.title, kTextColor);
    if (d.canvas) {
        std::int32_t w = 0;
        for (const char ch : page.title) w += d.canvas->char_width(ch);
        const auto y = d.g.text.y0 + d.g.title[1] + d.canvas->font_height();
        d.canvas->line(d.g.text.x0 + d.g.title[0], y, d.g.text.x0 + d.g.title[0] + w - 1, y, 1, d.g.text);
    }
    const auto label_x = d.canvas ? d.canvas->char_width('.') + 2 * d.canvas->char_width('0') : 0;
    std::int32_t y_number = d.g.number[1], y_value = d.g.value[1], advance = 0, number = 0;
    for (std::int32_t i = 0; i < count; ++i) {
        const auto& item = page.items[static_cast<std::size_t>(i)];
        const auto color = selected == i ? kSelectedColor : kTextColor;
        if ((kNativeMainMenuFlags & 8) == 0 && accept == i) advance += (kRows - i - 1) * d.g.row_height;
        y_number += advance;
        y_value += advance;
        advance = d.g.row_height;
        if (item.kind != K::Label) {
            number = accept == i ? 0 : number + 1;
            d.text(d.g.number[0], y_number, std::to_string(number), color);
        }
        if (!item.label.empty()) d.text(d.g.number[0] + label_x, y_number, item.label, color);
        switch (item.callback) {
        case C::Choice: case C::Slider:
            value_item(s, item, i, ps.state, selected, d.g.value[0], y_value, color, d);
            break;
        case C::Abort: case C::Flee: // 0x10061930 / 0x10061990
            if ((selected == i && s.key == 0xd) || s.key - i == 0x31) {
                s.action = item.callback == C::Abort ? NativeMenuAction::AbortMission : NativeMenuAction::FleeToWindows;
                native_overlay_clear(s);
                return;
            }
            break;
        default: break;
        }
    }
    if (ps.state == 3) {
        ps.state = 2;
        const auto sub = page.items[static_cast<std::size_t>(selected)].submenu;
        if (sub >= 0 && s.stack.size() < 8) {
            s.stack.push_back(sub);
            s.events.push_back({NativeHudEvent::Kind::Sound, kSelectSound, -1});
        }
    } else if (ps.state == 4 || ps.state == 5) {
        ps.state = 0;
        ps.selected = 0;
        s.stack.pop_back();
    }
}

} // namespace

std::span<const NativeMenuPage> native_main_menu_pages() noexcept { return kPages; }

NativeOverlay* native_overlay_find(NativeOverlayState& s, std::int32_t id) noexcept {
    for (auto& o : s.overlays) if (o.id == id) return &o;
    return nullptr;
}

std::int32_t native_overlay_status(const NativeOverlayState& s, std::int32_t id) noexcept {
    for (const auto& o : s.overlays) if (o.id == id) return o.active;
    return 0;
}

bool native_overlay_open(NativeOverlayState& s, std::int32_t id) noexcept {
    if (s.open_count != 0) return false;
    auto* o = native_overlay_find(s, id);
    if (!o) return false;
    o->requested = 1;
    return true;
}

bool native_overlay_toggle(NativeOverlayState& s, std::int32_t id) noexcept {
    const auto status = native_overlay_status(s, id);
    if (status == 0) {
        native_overlay_open(s, id);
        return true;
    }
    if (status == 1) native_overlay_close(s, id);
    return false;
}

void native_overlay_close(NativeOverlayState& s, std::int32_t id) noexcept {
    if (auto* o = native_overlay_find(s, id)) o->requested = 0;
}

void native_overlay_clear(NativeOverlayState& s) noexcept {
    for (const auto& o : s.overlays) { // FUN_10062ec0 on every record, open or not.
        if (o.loaded && o.id == 4 && (kNativeMainMenuFlags & 1) != 0) s.input_enabled = true;
        --s.open_count;
    }
    s.overlays.clear();
    s.stack.clear();
}

bool native_menu_key(NativeOverlayState& s, std::int32_t key) {
    // FUN_10063930: the first record whose +0x04 is 1.
    const auto it = std::find_if(s.overlays.begin(), s.overlays.end(), [](const auto& o) { return o.active == 1; });
    if (it == s.overlays.end() || !it->loaded || key == 0) return false;
    const bool flag1 = (kNativeMainMenuFlags & 1) != 0;
    const bool taken = key == 0x1b || digit(key) ||
        (flag1 && (key == 9 || key == 0xd || key == 0x20 || (key >= 0xc6 && key <= 0xc9) || key == 0x209));
    if (taken) s.keys.push_back(key);
    return taken;
}

void native_overlay_frame(NativeOverlayState& s, bool view_shrunk, NativeHudCanvas* canvas,
    std::int32_t width, std::int32_t height, std::int32_t variant) {
    s.key = 0;
    if (!s.keys.empty()) {
        s.key = s.keys.front();
        s.keys.erase(s.keys.begin());
    }
    for (std::size_t i = 0; i < s.overlays.size(); ++i) {
        auto& o = s.overlays[i];
        auto active = o.active;
        const auto requested = o.requested;
        if (requested != active) {
            if (requested == 1) { // FUN_10062e30: only overlay 4's descriptor is ported.
                if (o.id == 4) {
                    o.loaded = true;
                    s.stack.assign(1, 0); // FUN_10063910 + FUN_100638f0(descriptor +0x68).
                    ++s.open_count;
                    if ((kNativeMainMenuFlags & 1) != 0) s.input_enabled = false;
                    active = 1;
                }
            } else if (requested == 0) { // FUN_10062ec0
                active = 0;
                if (o.loaded && (kNativeMainMenuFlags & 1) != 0) s.input_enabled = true;
                --s.open_count;
                o.loaded = false;
            }
        }
        o.active = active;
        o.requested = requested;
        if (active != 1) continue;
        // FUN_10063260 unless flag 2 is set while DAT_10178af0 moved the view (overlay 4 lacks it).
        if ((kNativeMainMenuFlags & 2) == 0 || !view_shrunk) {
            const std::uint32_t bounds = canvas ? canvas->shape_bounds(kFrameShape + variant).value_or(0) : 0;
            const auto g = native_menu_geometry(width, height, bounds);
            if (canvas && bounds != 0) canvas->shape(kFrameShape + variant, g.frame.x0, g.frame.y0, g.frame);
            run_page(s, Draw{canvas, g, variant});
            if (s.overlays.empty()) break; // FUN_10062b20 freed the list.
            if (s.stack.empty()) s.overlays[i].requested = 0;
        }
        break;
    }
}

NativeMenuGeometry native_menu_geometry(std::int32_t width, std::int32_t height, std::uint32_t frame_bounds) {
    NativeMenuGeometry g;
    const std::int64_t ex = width - 1, ey = height - 1; // FUN_10006790: the window extent.
    g.text = {round16(ex * 0x4000), round16(ey * 0x3333), round16(ex * 0x10000), round16(ey * 0xcccd)};
    // FUN_10062b60: the frame pane shrinks about its centre to the shape's share of the window.
    NativeHudRect frame{0, 0, 0x10000, 0x10000};
    if (frame_bounds != 0 && width > 0 && height > 0) {
        const std::int64_t fw = (static_cast<std::int64_t>(frame_bounds >> 16) << 16) / width;
        const std::int64_t fh = (static_cast<std::int64_t>(frame_bounds & 0xffffu) << 16) / height;
        const std::int64_t sx = (fw << 16) / 0x10001, sy = (fh << 16) / 0x10001;
        const std::int32_t c = 0x8000; // FUN_10006c30: ((x1 - x0 + 1) >> 1) + x0.
        frame = {round16(-0x8000LL * sx) + c, round16(-0x8000LL * sy) + c,
            round16(0x8000LL * sx) + c, round16(0x8000LL * sy) + c};
    }
    g.frame = {round16(ex * frame.x0), round16(ey * frame.y0), round16(ex * frame.x1), round16(ey * frame.y1)};
    const auto dx = g.frame.x0 - g.text.x0; // Descriptor flag 0x10: align the frame with the text pane.
    g.frame.x0 -= dx;
    g.frame.x1 -= dx;
    const std::int32_t row = 0x10000 / (kRows + 2);
    const auto at = [&](std::int32_t fx, std::int32_t fy) { return native_pane_fraction(g.text, fx, fy); };
    g.title = at(0xa3d, static_cast<std::int32_t>((static_cast<std::int64_t>(row) << 16) / 0x20000));
    g.cursor = at(0xa3d, row * 2);
    g.number = at(0xa3d, row * 2);
    g.value = at(0x7852, row * 2);
    g.row_height = at(0, row)[1];
    return g;
}

} // namespace mech2
