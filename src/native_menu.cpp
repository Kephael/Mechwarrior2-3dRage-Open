#include "mech2/native_menu.hpp"

#include <algorithm>
#include <charconv>
#include <string>

namespace mech2 {
namespace {

using K = NativeMenuKind;
using C = NativeMenuCallback;
using S = NativeMenuSetting;
constexpr auto kNone = S::Count;
constexpr std::string_view kAccept = "Accept (Esc to cancel)";

#include "native_menu_data.inc"

// Port extension (NativeOverlayState::port_settings): MAIN MENU and GRAPHICS with the port's rows,
// and the CONTROLS page they lead to. Page numbers stay the recovered ones.
constexpr std::int32_t kPortControlsPage = 29;
constexpr std::int32_t kPortValueX = 0x5aab;
constexpr std::array<NativeMenuItem, 7> kPortMainItems{{
    kItems0[0], kItems0[1], kItems0[2], kItems0[3], kItems0[4], // The original's numbers stay.
    {K::Submenu, "Controls", C::None, S::Count, kPortControlsPage, 0, ""},
    kItems0[5],
}};
constexpr std::array<NativeMenuItem, 6> kPortGraphicsItems{{
    kItems2[0], kItems2[1], kItems2[2],
    {K::Value, "Resolution", C::Choice, S::Resolution, -1, 0, ""},
    {K::Value, "Display", C::Choice, S::DisplayMode, -1, 0, ""},
    kItems2[3],
}};
constexpr std::array<NativeMenuItem, 7> kPortControlsItems{{
    {K::Value, "Control Scheme", C::Choice, S::Controls, -1, 0, ""},
    {K::Value, "Mouse Sensitivity", C::Choice, S::MouseSensitivity, -1, 0, ""},
    {K::Value, "Invert Mouse", C::Choice, S::InvertMouse, -1, 0, ""},
    {K::Value, "Throttle Decay", C::Choice, S::ThrottleDecay, -1, 0, ""},
    {K::Value, "Weapons by Kind", C::Choice, S::WeaponGroupsByKind, -1, 0, ""},
    {K::Value, "Mouse Turns Legs", C::Choice, S::MouseTurnsLegs, -1, 0, ""},
    {K::Accept, kAccept, C::None, S::Count, -1, 0, ""},
}};
NativeMenuPage page_at(const NativeOverlayState& s, std::size_t index) noexcept {
    if (s.port_settings) {
        if (index == 0) return {kPages[0].title, kPortMainItems, 0};
        if (index == 2) return {kPages[2].title, kPortGraphicsItems, 0};
    }
    if (index == static_cast<std::size_t>(kPortControlsPage)) return {"CONTROLS", kPortControlsItems, 0};
    return kPages[index];
}

constexpr std::int32_t kSelectSound = 0xe1, kMoveSound = 0xdb;

// Slider shapes (0x10198980): MENDL, MBAR, MENDR, MSLIDE.
constexpr std::array<std::int32_t, 4> kSliderShapes{0x46, 0x43, 0x49, 0x55};
constexpr std::int32_t kSliderStep = 0x199a;

std::int32_t round16(std::int64_t product) noexcept {
    return static_cast<std::int32_t>((product >> 16) + ((product >> 15) & 1));
}
bool digit(std::int32_t key) noexcept { return key > 0x2f && key < 0x3a; }
std::int32_t bump(std::int32_t key) noexcept { return key + 1 > 0x39 ? 0x30 : key + 1; }
std::int32_t choices(const NativeOverlayState& s, S setting) noexcept {
    if (setting == S::Count) return 0;
    const auto& labels = s.choice_labels[static_cast<std::size_t>(setting)];
    return labels.empty() ? 2 : static_cast<std::int32_t>(labels.size());
}
std::string_view choice_text(const NativeOverlayState& s, S setting, std::int32_t value) noexcept {
    const auto& labels = s.choice_labels[static_cast<std::size_t>(setting)];
    if (!labels.empty()) return labels[static_cast<std::size_t>(value)];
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
    std::int32_t value = item.kind == K::Toggle ? s.engine[slot] : s.values[slot];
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
    case 4: s.engine[slot] = value; s.written |= 1u << slot; break; // Setter (+0x1c) on accept.
    default: break;                        // 5: cancel (+0x20, none for the choices).
    }
    if (slider) {
        value = std::clamp(value + delta, 0, 0x10000);
        if (state != 4 && state != 5 && selected == index) { // Live +0x18 (FUN_10030750).
            s.live_calls.push_back(item.setting);
            if (s.engine[slot] != value) s.live_changes.emplace_back(item.setting, value);
            s.engine[slot] = value;
        }
        const std::int32_t cy = y + (d.canvas ? d.canvas->font_height() : 0) / 2;
        const auto bar = d.width(kSliderShapes[1]);
        const auto knob = d.width(kSliderShapes[3]);
        d.shape(kSliderShapes[0], x, cy);
        x += d.width(kSliderShapes[0]);
        d.shape(kSliderShapes[1], x, cy);
        d.shape(kSliderShapes[2], x + bar, cy);
        d.shape(kSliderShapes[3], x + round16(static_cast<std::int64_t>(value) * bar) - knob / 2, cy);
    } else {
        const auto n = choices(s, item.setting);
        value = ((delta + value + n) % n + n) % n;
        d.text(x, y, choice_text(s, item.setting, value), color);
    }
    s.values[slot] = value;
    // Overlay 5's kind-4 items commit each toggle immediately, with fresh getters each frame.
    if (item.kind == K::Toggle && delta != 0) { s.engine[slot] = value; s.written |= 1u << slot; }
}

// FUN_100633a0: input, the page, its items and the stack transition for one frame.
void run_page(NativeOverlayState& s, const Draw& d, const NativeOverlayDescriptor& descriptor) {
    if (s.stack.empty()) return;
    const auto index = static_cast<std::size_t>(s.stack.back());
    auto page = page_at(s, index);
    std::vector<NativeMenuItem> dynamic_items;
    if(s.command_context_bound && index==7) { // FUN_10061a00.
        bool available=false;
        for(int point=1;point<std::min(5,s.lance_members);++point)
            available=available||s.command_available[static_cast<std::size_t>(point)];
        if(available) {
            dynamic_items.push_back(kItems7[0]);
            for(int point=1;point<std::min(5,s.lance_members);++point) {
                auto item=kItems7[static_cast<std::size_t>(point)];
                if(!s.command_available[static_cast<std::size_t>(point)])item.kind=K::Label;
                dynamic_items.push_back(item);
            }
            dynamic_items.push_back(kItems7[5]);dynamic_items.push_back(kItems7[6]);
        } else {dynamic_items.push_back(kItems7[7]);dynamic_items.push_back(kItems7[6]);}
        page.items=dynamic_items;
    } else if(s.command_context_bound && index>=9 && index<=13) { // FUN_10061af0.
        const auto point=static_cast<std::size_t>(page.command_point);
        if(point>=s.command_available.size() || !s.command_available[point]) {
            dynamic_items.push_back({K::Label,"NOT AVAILABLE",C::None,S::Count,-1,0,{}});
            dynamic_items.push_back(page.items.back());page.items=dynamic_items;
        }
    }
    auto& ps = s.pages[index];
    const auto count = static_cast<std::int32_t>(page.items.size());
    const auto rows = std::max(descriptor.rows, count);
    ps.selected=std::clamp(ps.selected,0,count-1);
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
    // Title in +0x34 with a FUN_10006ea0 underline in color 1; with descriptor flag 4 (the
    // programmers' page) FUN_10006e60 rules the pane's full width instead.
    d.text(d.g.title[0], d.g.title[1], page.title, descriptor.text_color);
    if (d.canvas) {
        const auto y = d.g.text.y0 + d.g.title[1] + d.canvas->font_height();
        if ((descriptor.flags & 4) == 0) {
            std::int32_t w = 0;
            for (const char ch : page.title) w += d.canvas->char_width(ch);
            d.canvas->line(d.g.text.x0 + d.g.title[0], y, d.g.text.x0 + d.g.title[0] + w - 1, y, 1, d.g.text);
        } else {
            d.canvas->line(d.g.text.x0, y, d.g.text.x1, y, 1, d.g.text);
        }
    }
    const auto label_x = d.canvas ? d.canvas->char_width('.') + 2 * d.canvas->char_width('0') : 0;
    std::int32_t y_number = d.g.number[1], y_value = d.g.value[1], advance = 0, number = 0;
    for (std::int32_t i = 0; i < count; ++i) {
        const auto& item = page.items[static_cast<std::size_t>(i)];
        const auto color = selected == i ? descriptor.selected_color : descriptor.text_color;
        if ((descriptor.flags & 8) == 0 && accept == i) advance += (rows - i - 1) * d.g.row_height;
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
        case C::FormationStatus:
            d.text(d.g.value[0], y_value, s.formation_status, color);
            break;
        case C::CommandStatus:
            if (item.argument >= 0 && item.argument < static_cast<std::int32_t>(s.command_status.size()))
                d.text(d.g.value[0], y_value, s.command_status[static_cast<std::size_t>(item.argument)], color);
            break;
        case C::Formation: case C::Order:
            // FUN_100621d0 invokes the kind-5 setter on its numbered key.
            if (selected == i && s.key - i == 0x31) {
                s.commands.push_back({item.callback == C::Formation, item.argument, page.command_point});
                native_overlay_close(s, 1); // The callbacks always close overlay 1.
            }
            break;
        case C::TextBlock:
            if (d.canvas) {
                // FUN_10007040 wraps the programmer text inside its pane.
                // Shared pane 0x10196fe0: (0, 0x2666, 0x10000, 0x10000)
                // relative to the descriptor text pane.
                auto clip = d.g.text;
                clip.y0 += native_pane_fraction(d.g.text, 0, 0x2666)[1];
                const auto left = clip.x0, right = clip.x1;
                auto x = left, y = clip.y0;
                std::size_t at = 0;
                while (at < item.body.size() && y <= clip.y1) {
                    if (item.body[at] == '\n') { x = left; y += d.canvas->font_height(); ++at; continue; }
                    auto end = item.body.find_first_of(" \n", at);
                    if (end == std::string_view::npos) end = item.body.size();
                    if (end == at) ++end;
                    const auto word = item.body.substr(at, end - at);
                    std::int32_t width = 0;
                    for (const char ch : word) width += d.canvas->char_width(ch);
                    if (x > left && x + width > right) { x = left; y += d.canvas->font_height(); }
                    d.canvas->text(x, y, word, color, clip);
                    x += width;
                    at = end;
                }
            }
            break;
        default: break;
        }
    }
    if (ps.state == 3) {
        ps.state = 2;
        const auto sub = page.items[static_cast<std::size_t>(selected)].submenu;
        if (sub >= 0 && s.stack.size() < 8) {
            s.pages[static_cast<std::size_t>(sub)] = {};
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

std::span<const NativeMenuPage> native_main_menu_pages() noexcept { return {kPages.data(), 6}; }
std::span<const NativeMenuPage> native_menu_pages() noexcept { return kPages; }
const NativeOverlayDescriptor* native_overlay_descriptor(std::int32_t id) noexcept {
    for (const auto& descriptor : kDescriptors) if (descriptor.id == id) return &descriptor;
    return nullptr;
}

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
        const auto* d = native_overlay_descriptor(o.id);
        if (o.loaded && d && (d->flags & 1) != 0) s.input_enabled = true;
        --s.open_count;
    }
    s.overlays.clear();
    s.stack.clear();
}

bool native_menu_takes_key(const NativeOverlayState& s, std::int32_t key) {
    // FUN_10063930: the first record whose +0x04 is 1.
    const auto it = std::find_if(s.overlays.begin(), s.overlays.end(), [](const auto& o) { return o.active == 1; });
    if (it == s.overlays.end() || !it->loaded || key == 0) return false;
    const auto* descriptor = native_overlay_descriptor(it->id);
    const bool flag1 = descriptor && (descriptor->flags & 1) != 0;
    return key == 0x1b || digit(key) ||
        (flag1 && (key == 9 || key == 0xd || key == 0x20 || (key >= 0xc6 && key <= 0xc9) || key == 0x209));
}

bool native_menu_key(NativeOverlayState& s, std::int32_t key) {
    const bool taken = native_menu_takes_key(s, key);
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
        const auto* descriptor = native_overlay_descriptor(o.id);
        auto active = o.active;
        const auto requested = o.requested;
        if (requested != active) {
            if (requested == 1) { // FUN_10062e30: DAT_101996e8 lookup.
                if (descriptor) {
                    o.loaded = true;
                    s.stack.assign(1, descriptor->root);
                    s.pages[static_cast<std::size_t>(descriptor->root)] = {};
                    ++s.open_count;
                    if ((descriptor->flags & 1) != 0) s.input_enabled = false;
                    active = 1;
                }
            } else if (requested == 0) { // FUN_10062ec0
                active = 0;
                if (o.loaded && descriptor && (descriptor->flags & 1) != 0) s.input_enabled = true;
                --s.open_count;
                o.loaded = false;
            }
        }
        o.active = active;
        o.requested = requested;
        if (active != 1 || !descriptor) continue;
        // FUN_10063260 unless flag 2 is set while DAT_10178af0 moved the view (overlay 4 lacks it).
        if ((descriptor->flags & 2) == 0 || !view_shrunk) {
            const auto shape = descriptor->frame_shape;
            const std::uint32_t bounds = canvas && shape >= 0 ? canvas->shape_bounds(shape + variant).value_or(0) : 0;
            // The port's pages may be longer than the descriptor's rows.
            const auto page_rows = s.stack.empty() ? 0 : static_cast<std::int32_t>(
                page_at(s, static_cast<std::size_t>(s.stack.back())).items.size());
            auto g = native_menu_geometry(width, height, bounds, descriptor->id, s.port_settings ? page_rows : 0);
            // Values such as "3840x2160" outrun the frame from the recovered column.
            if (s.port_settings && !s.stack.empty() && (s.stack.back() == 2 || s.stack.back() == kPortControlsPage))
                g.value[0] = native_pane_fraction(g.text, kPortValueX, 0)[0];
            if (canvas && bounds != 0) canvas->shape(shape + variant, g.frame.x0, g.frame.y0, g.frame);
            run_page(s, Draw{canvas, g, variant}, *descriptor);
            if (s.overlays.empty()) break; // FUN_10062b20 freed the list.
            if (s.stack.empty()) s.overlays[i].requested = 0;
        }
        break;
    }
}

NativeMenuGeometry native_menu_geometry(std::int32_t width, std::int32_t height, std::uint32_t frame_bounds,
    std::int32_t overlay, std::int32_t rows) {
    NativeMenuGeometry g;
    const auto* descriptor = native_overlay_descriptor(overlay);
    if (!descriptor) return g;
    const std::int64_t ex = width - 1, ey = height - 1; // FUN_10006790: the window extent.
    const auto& pane = descriptor->pane;
    g.text = {round16(ex * pane.x0), round16(ey * pane.y0), round16(ex * pane.x1), round16(ey * pane.y1)};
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
    if ((descriptor->flags & 0x10) != 0) { g.frame.x0 -= dx; g.frame.x1 -= dx; }
    const std::int32_t row = 0x10000 / (std::max(descriptor->rows, rows) + 2);
    const auto at = [&](std::int32_t fx, std::int32_t fy) { return native_pane_fraction(g.text, fx, fy); };
    g.title = at(descriptor->title_x, static_cast<std::int32_t>((static_cast<std::int64_t>(row) << 16) / 0x20000));
    g.cursor = at(descriptor->number_x, row * 2);
    g.number = g.cursor;
    g.value = at(descriptor->value_x, row * 2);
    g.row_height = at(0, row)[1];
    return g;
}

NativeGraphicsRegistry parse_graphics_registry(std::string_view text) {
    NativeGraphicsRegistry values;
    while (!text.empty()) {
        const auto end = text.find('\n');
        auto line = text.substr(0, end);
        text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        const auto equals = line.find('=');
        if (equals == std::string_view::npos) continue;
        const auto name = line.substr(0, equals), number = line.substr(equals + 1);
        std::int32_t value{};
        const auto [ptr, error] = std::from_chars(number.data(), number.data() + number.size(), value);
        if (error != std::errc{} || ptr != number.data() + number.size()) continue;
        if (name == "Sky") values.sky = value;
        else if (name == "Ground") values.ground = value;
        else if (name == "Filter") values.filter = value;
    }
    return values;
}

std::string format_graphics_registry(const NativeGraphicsRegistry& values) {
    std::string text;
    const auto line = [&](std::string_view name, const std::optional<std::int32_t>& value) {
        if (value) text.append(name).append("=").append(std::to_string(*value)).append("\n");
    };
    line("Sky", values.sky);
    line("Ground", values.ground);
    line("Filter", values.filter);
    return text;
}

void native_apply_sound_config(std::array<std::int32_t, kNativeMenuSettings>& engine,
                               std::span<const std::uint8_t> config) {
    if (config.size() < 0x28) return;
    const auto field = [&](std::size_t i) {
        const auto* p = config.data() + i * 4;
        return static_cast<std::int32_t>(p[0] | p[1] << 8 | p[2] << 16 | static_cast<std::uint32_t>(p[3]) << 24);
    };
    using S = NativeMenuSetting;
    const auto set = [&](S setting, std::int32_t value) { engine[static_cast<std::size_t>(setting)] = value; };
    set(S::Effects, field(1));
    set(S::Voice, (field(4) & 2) ? field(2) : 0);
    set(S::Music, field(3));
    set(S::ObjectTextmaps, field(5) != 0);
    set(S::TerrainTextmaps, field(6) != 0);
    set(S::DisplayDetail, field(7) != 0);
    set(S::ObjectDensity, field(8) != 0);
    set(S::ExplosionChunks, field(9) != 0);
}

std::vector<std::uint8_t> native_sound_config_after(std::span<const std::uint8_t> original,
    const NativeOverlayState& state) {
    std::vector<std::uint8_t> out(original.begin(), original.end());
    out.resize(0x3c);
    const auto put = [&](std::size_t at, std::int32_t v) {
        for (std::size_t b = 0; b < 4; ++b) out[at + b] = static_cast<std::uint8_t>(static_cast<std::uint32_t>(v) >> (8 * b));
    };
    const auto get = [&](std::size_t at) {
        return out[at] | out[at + 1] << 8 | out[at + 2] << 16 | static_cast<std::uint32_t>(out[at + 3]) << 24;
    };
    using S = NativeMenuSetting;
    const auto set = [&](S setting, std::size_t at) {
        const auto slot = static_cast<std::size_t>(setting);
        if (state.written & (1u << slot)) put(at, state.engine[slot]);
        return (state.written & (1u << slot)) != 0;
    };
    set(S::Effects, 4);
    set(S::Voice, 8); // Index 1 changes only the live flags (DAT_101839f8), not +0x10.
    if (set(S::Music, 0xc)) {
        const auto flags = get(0x10);
        put(0x10, static_cast<std::int32_t>(state.engine[static_cast<std::size_t>(S::Music)] != 0 ? flags | 0xcu : flags & ~0xcu));
    }
    set(S::ObjectTextmaps, 0x14);
    set(S::TerrainTextmaps, 0x18);
    set(S::DisplayDetail, 0x1c);
    set(S::ObjectDensity, 0x20);
    set(S::ExplosionChunks, 0x24);
    return out;
}

} // namespace mech2
