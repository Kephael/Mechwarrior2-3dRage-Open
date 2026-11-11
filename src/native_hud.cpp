#include "mech2/native_hud.hpp"
#include "mech2/assets.hpp"
#include "mech2/hud2d.hpp"
#include "mech2/native_metric.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace mech2 {
namespace {

// FUN_10006790 / FUN_10006980 / FUN_10006920: 16.16 product rounded on bit 15.
std::int32_t round16(std::int64_t product) noexcept {
    return static_cast<std::int32_t>((product >> 16) + ((product >> 15) & 1));
}
// FUN_10006ac0 / FUN_10006b60: v << 16 divided by 319 (x) or 199 (y), truncating.
std::int32_t fraction(std::int32_t value, std::int32_t extent) noexcept {
    return static_cast<std::int32_t>((static_cast<std::int64_t>(value) * 65536) / extent);
}
// __ftol truncates toward zero.
std::int32_t ftol(double value) noexcept {
    if (!std::isfinite(value)) return 0;
    if (value >= 2147483647.0) return std::numeric_limits<std::int32_t>::max();
    if (value <= -2147483648.0) return std::numeric_limits<std::int32_t>::min();
    return static_cast<std::int32_t>(value);
}
std::uint32_t float_bits(float value) noexcept {
    std::uint32_t bits{};
    static_assert(sizeof(bits) == sizeof(value));
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}
constexpr std::int32_t kWindowPane = -1;

// DAT_10181068: each instrument's +0x08 (set through +0x50 at 0x1001e436), a mission-clock
// tick the weapon rows' power-up callback FUN_1001ec70 waits for. The rows come up one by
// one, 543..814 ticks (3.0..4.5 s) after the mission starts.
constexpr std::array<std::int32_t, kNativeInstrumentCount> kStartTicks{
    362, 181, 181, 543, 573, 603, 633, 663, 814, 784, 754, 724, 693, 181, 181, 181, 181, 181, 181, 181, 181, 181,
    181, 0, 0, 0};

// DAT_10180e40: 16.16 text origins inside each pane.
constexpr std::array<std::array<std::int32_t, 2>, kNativeInstrumentCount> kTextFractions{{
    {0, 0}, {0, 0}, {0, 0}, {4588, 8520}, {4588, 8520}, {4588, 8520}, {4588, 8520}, {4588, 8520},
    {4588, 8520}, {4588, 8520}, {4588, 8520}, {4588, 8520}, {4588, 8520}, {0, 0}, {0, 0}, {0, 0},
    {0, 0}, {0, 0}, {0, 58982}, {0, 0}, {0, 42598}, {0, 42598}, {0, 42598}, {0, 0}, {0, 0}, {0, 0},
}};

struct Context {
    NativeHudState& state;
    const NativeHudLayout& layout;
    const NativeHudInput& in;
    NativeHudCanvas& canvas;
    NativeRandomSequence* random{};
    [[nodiscard]] const NativeHudRect& pane(std::size_t i) const { return layout.panes[i]; }
    [[nodiscard]] std::int32_t id(std::int32_t base) const { return base + layout.resolution; }
    [[nodiscard]] NativeHudRect window() const { return {0, 0, layout.width - 1, layout.height - 1}; }
    // FUN_100233e0: a resolution shape at pane-relative coordinates, clipped to the pane.
    void pane_shape(std::size_t i, std::int32_t base, std::int32_t x, std::int32_t y) const {
        const auto& p = pane(i);
        canvas.shape(id(base), p.x0 + x, p.y0 + y, p);
    }
    // FUN_10023380 into the full-window pane 0x10178ad0; FUN_10023440 offsets by a pane.
    void window_shape(std::int32_t base, std::int32_t x, std::int32_t y) const {
        canvas.shape(id(base), x, y, window());
    }
    void pane_text(std::size_t i, std::int32_t x, std::int32_t y, std::string_view s, std::uint8_t color) const {
        const auto& p = pane(i);
        canvas.text(p.x0 + x, p.y0 + y, s, color, p);
    }
    void origin_text(std::size_t i, std::string_view s, std::uint8_t color) const {
        pane_text(i, layout.text[i][0], layout.text[i][1], s, color);
    }
    // FUN_10006dd0: the pane outline.
    void outline(std::size_t i, std::uint8_t color) const {
        const auto& p = pane(i);
        canvas.line(p.x0, p.y0, p.x1, p.y0, color, p);
        canvas.line(p.x1, p.y0, p.x1, p.y1, color, p);
        canvas.line(p.x1, p.y1, p.x0, p.y1, color, p);
        canvas.line(p.x0, p.y1, p.x0, p.y0, color, p);
    }
    [[nodiscard]] std::array<std::int32_t, 2> size(std::int32_t base) const {
        return canvas.shape_size(id(base)).value_or(std::array<std::int32_t, 2>{0, 0});
    }
};

// FUN_10002240(pane, index, 0, 0): an animation frame at the pane origin; the shape
// is record +0x14 + DAT_101791e8 (0x10002284).
void draw_animation(const Context& c, const NativeHudRect& pane, std::int32_t index) {
    if (index < 0 || index >= 7) return;
    auto& slot = c.state.animations[static_cast<std::size_t>(index)];
    if (!slot) return;
    const auto id = slot->shape + c.layout.variant;
    if (const auto frame = native_hud_animation_frame(slot, c.in.now, c.canvas.shape_frames(id)))
        c.canvas.shape_frame(id, *frame, pane.x0, pane.y0, pane);
}

// FUN_10011c80 / FUN_100215d0 prologue: at level 1 the static flickers on when
// RNG(10) < 3 and off when RNG(10) < 7; above level 2 it stays. Level 2 draws normally.
bool damage_static(const Context& c, std::size_t instrument, bool& flicker) {
    const auto level = c.state.instrument_damage[instrument];
    if (level == 1) {
        if (flicker) {
            if (c.random && c.random->next(10) < 7) flicker = false;
            return true;
        }
        if (c.random && c.random->next(10) < 3) flicker = true;
        return false;
    }
    return level > 2;
}

std::string format_int(const char* format, long value) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), format, value);
    return buffer;
}

// FUN_1001eaf0: one weapon row. Instruments 3..7 show slots 0,2,..8 and 8..12 show
// slots 1,3,..9 after FUN_1001df90.
void draw_weapon(const Context& c, std::size_t instrument) {
    const auto slot = instrument < 8 ? 2 * (instrument - 3) : 2 * (instrument - 8) + 1;
    const auto& w = c.in.weapons[slot];
    if (w.catalog < 0) return;
    std::uint8_t color = 0x0b;
    switch (w.state) {
    case 0: color = 0x0b; break;
    case 1: color = w.group == 1 ? 0xfe : w.group == 2 ? 3 : 0x0e; break;
    case 2: color = 0x0e; break;
    case -1: color = 8; break;
    default: color = 0x0b; break;
    }
    std::string label(native_weapon_hud_tag(w.catalog));
    if (w.ammo >= 0) label += format_int(" %ld", w.ammo);
    c.origin_text(instrument, label, color);
    if (c.in.selected == static_cast<std::int32_t>(slot)) c.outline(instrument, color);
}

// FUN_1001c580 bar geometry, computed from 16.16 fractions of each pane.
struct GaugeGeometry {
    std::int32_t speed_width{}, speed_height{};                // DAT_10180bd8/bdc
    std::int32_t frame_x0{}, frame_y0{}, frame_x1{}, frame_y1{}; // be0, be4, be8, bec
    std::int32_t bar_x{}, bar_y{};                              // bf0, bf4
    std::array<std::int32_t, 4> heat{}, rate{}, jets{};         // x, y, length, rows
};
GaugeGeometry gauge_geometry(const NativeHudLayout& layout) {
    GaugeGeometry g;
    const auto& speed = layout.panes[kInstrumentSpeed];
    const auto s = native_pane_fraction(speed, 7802, 36297);
    g.speed_width = s[0];
    g.speed_height = s[1];
    const auto width = speed.width(), height = speed.height(); // Instrument +0x44/+0x46.
    g.bar_x = width - g.speed_width;
    g.frame_x0 = g.bar_x - 1;
    g.frame_y0 = height - g.speed_height / 2 - g.speed_height - 3;
    g.frame_x1 = width - 1;
    g.frame_y1 = height - 1;
    g.bar_y = height - g.speed_height / 2 - 2;
    const auto bar = [&](std::size_t instrument, std::int32_t fl, std::int32_t fr) {
        const auto& p = layout.panes[instrument];
        const auto origin = native_pane_fraction(p, 0, 13107);
        const auto extent = native_pane_fraction(p, fl, fr);
        return std::array<std::int32_t, 4>{origin[0], origin[1], extent[0], extent[1]};
    };
    g.heat = bar(kInstrumentHeat, 59982, 21845);
    g.rate = bar(kInstrumentHeatRate, 57134, 21845);
    g.jets = bar(kInstrumentJets, 57134, 21845);
    return g;
}

// FUN_10018830 + FUN_1001c8e0.
void draw_speed(const Context& c, const GaugeGeometry& g) {
    const std::int32_t kph = native_speed_readout(c.in.velocity, c.in.reverse_command);
    const std::uint8_t color = c.in.reverse_command ? 6 : 0x0e;
    c.origin_text(kInstrumentSpeed, format_int("%d kph", kph), color);
    const auto& p = c.pane(kInstrumentSpeed);
    const auto line = [&](std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1) {
        c.canvas.line(p.x0 + x0, p.y0 + y0, p.x0 + x1, p.y0 + y1, 10, p);
    };
    line(g.frame_x0, g.frame_y0, g.frame_x0, g.frame_y1);
    line(g.frame_x1, g.frame_y0, g.frame_x1, g.frame_y1);
    line(g.frame_x0, g.frame_y0, g.frame_x1, g.frame_y0);
    line(g.frame_x0, g.frame_y1, g.frame_x1, g.frame_y1);
    const auto raw = static_cast<std::int32_t>(static_cast<std::uint32_t>(
        ftol(static_cast<double>(c.in.throttle) * 65536.0 + 0.5)) << 16);
    auto target = static_cast<std::int32_t>(static_cast<std::int64_t>(raw) * g.speed_height / 0x400);
    if (c.in.reverse) target = -(target / 2);
    std::int32_t value = c.state.speed.step(target) >> 16;
    std::int32_t y = g.bar_y, color15 = 0x0f;
    if (c.in.reverse) {
        value = std::min(-value, g.speed_height / 2);
        color15 = 7;
        y = g.bar_y + value;
    } else {
        value = std::min(value, g.speed_height);
    }
    native_hud_column(c.canvas, p, g.bar_x, y, g.speed_width - 1, value + 1, color15);
}

// LAB_100189a0 + FUN_1001c680.
void draw_heat(const Context& c, const GaugeGeometry& g) {
    const auto flags = c.in.flags;
    const bool shutdown = (flags & 4) != 0;
    c.origin_text(kInstrumentHeat, shutdown ? ((flags & 8) == 0 ? "Shutdown..." : "Overridden") : "Heat",
        shutdown ? 0x0b : 0x0e);
    const auto& p = c.pane(kInstrumentHeat);
    const auto [x, y, width, rows4] = g.heat;
    const auto rows = rows4 - 1;
    const auto heat = static_cast<std::int64_t>(ftol(c.in.heat));
    auto value = c.state.heat.step(static_cast<std::int32_t>(heat * width / 100));
    if (value >= width) {
        native_hud_bar(c.canvas, p, x, y, width, rows, 0x0b);
        return;
    }
    if (value < 1) {
        native_hud_bar(c.canvas, p, x, y, width, rows, 7);
        return;
    }
    std::int32_t color = 7;
    if (value >= width >> 1) {
        color = 0x0b;
        value = width - value;
    }
    const auto middle = width - 2 * value;
    native_hud_bar(c.canvas, p, x, y, value, rows, 3);
    native_hud_bar(c.canvas, p, x + 1 + value, y, middle, rows, color);
    native_hud_bar(c.canvas, p, x + 1 + value + middle, y, value, rows, 3);
}

// FUN_10018a80 + FUN_1001c7d0.
void draw_heat_rate(const Context& c, const GaugeGeometry& g) {
    c.origin_text(kInstrumentHeatRate, "dH/dT", 0x0e);
    const auto& p = c.pane(kInstrumentHeatRate);
    const auto [x, y, width, rows4] = g.rate;
    const double rate = static_cast<double>(c.in.frame_heat) -
        static_cast<double>(c.in.elapsed_ticks) * static_cast<double>(c.in.cooling_per_tick);
    auto value = c.state.heat_rate.step(static_cast<std::int32_t>(static_cast<std::uint32_t>(ftol(rate)) << 10));
    std::int32_t first = 3, second = 7;
    if (value < 1) {
        first = 7;
        value = 0;
    } else if (value >= 0x300) {
        first = 0x0b;
        second = 3;
        value -= 0x300;
    }
    std::int32_t length = 0;
    if (value > 0) length = std::clamp(static_cast<std::int32_t>(static_cast<std::int64_t>(width) * value / 0x300), 0, width);
    if (length > 0) native_hud_bar(c.canvas, p, x, y, length, rows4 - 1, first);
    if (length < width) native_hud_bar(c.canvas, p, x + length, y, width - length, rows4 - 1, second);
}

// LAB_10018af0 + FUN_1001ca80.
void draw_jets(const Context& c, const GaugeGeometry& g) {
    if (c.in.jump_fuel < 0) return;
    c.origin_text(kInstrumentJets, "Jets", 0x0e);
    const auto& p = c.pane(kInstrumentJets);
    const auto [x, y, width, rows4] = g.jets;
    const auto value = c.state.jets.step(c.in.jump_fuel);
    const auto length = std::min(static_cast<std::int32_t>(static_cast<std::int64_t>(width + 1) * value / 0x712), width);
    native_hud_bar(c.canvas, p, x, y, length, rows4 - 1, 0x0f);
    native_hud_bar(c.canvas, p, x + length, y, width - length, rows4 - 1, 0x0b);
}

// FUN_1001b9b0 / FUN_1001b5c0: the chassis SHP centered in instrument 2; each zone
// pane redraws it with color 6 remapped to FUN_1001b9b0's damage color.
void draw_paperdoll(const Context& c, const NativeHudPaperdoll& doll) {
    if (doll.shape_id < 0) return;
    const auto variant = doll.shape_id + c.layout.variant; // 0x1001b624, 0x1001b9c5
    const auto base = c.canvas.shape_size(doll.shape_id);
    const auto shown = c.canvas.shape_size(variant);
    if (!base || !shown) return;
    const auto& inst = c.pane(kInstrumentDamage);
    NativeHudRect pane;
    pane.x0 = (inst.width() - (*shown)[0]) / 2 + inst.x0;
    pane.y0 = (inst.height() - (*shown)[1]) / 2 + inst.y0;
    pane.x1 = (*shown)[0] + pane.x0 - 1;
    pane.y1 = (*shown)[1] + pane.y0 - 1;
    c.canvas.shape(variant, pane.x0, pane.y0, pane);
    constexpr std::array<std::size_t, 15> zone_of{0, 2, 2, 1, 1, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7};
    const double w0 = (*base)[0], h0 = (*base)[1];
    for (std::size_t i = 0; i < doll.zones.size(); ++i) {
        const auto& z = doll.zones[i];
        const auto frac = [](double v, double extent) { return ftol(v / extent * 65536.0 + 0.5); };
        const auto fx0 = frac(z.x, w0), fy0 = frac(z.y, h0);
        const auto fx1 = fx0 + frac(z.width, w0) - 1, fy1 = fy0 + frac(z.height, h0) - 1;
        const auto p0 = native_pane_fraction(pane, fx0, fy0);
        const auto p1 = native_pane_fraction(pane, fx1, fy1);
        const NativeHudRect zone{pane.x0 + p0[0], pane.y0 + p0[1], pane.x0 + p1[0], pane.y0 + p1[1]};
        if (zone.x1 - zone.x0 == -1 || zone.x1 - zone.x0 + 1 < 0) continue;
        if (c.in.zone_outlines) { // 0x1001ba26: FUN_10006dd0(zone, 0xe)
            c.canvas.line(zone.x0, zone.y0, zone.x1, zone.y0, 0xe, zone);
            c.canvas.line(zone.x1, zone.y0, zone.x1, zone.y1, 0xe, zone);
            c.canvas.line(zone.x1, zone.y1, zone.x0, zone.y1, 0xe, zone);
            c.canvas.line(zone.x0, zone.y1, zone.x0, zone.y0, 0xe, zone);
        }
        const auto color = native_paperdoll_palette(c.in.zones[zone_of[i]], c.in.armor_scale);
        if (color != 6) c.canvas.shape(variant, pane.x0, pane.y0, zone, color);
    }
}

// FUN_1001bc20: H/T/A/L armor columns hanging below a third of the pane.
void draw_htal(const Context& c) {
    const auto& p = c.pane(kInstrumentDamage);
    constexpr std::array<std::array<std::int32_t, 2>, 4> labels{{{7710, 6554}, {20560, 6554}, {38551, 6554}, {53971, 6554}}};
    constexpr std::array<const char*, 4> text{"H", "T", "A", "L"};
    for (std::size_t i = 0; i < labels.size(); ++i) {
        const auto at = native_pane_fraction(p, labels[i][0], labels[i][1]);
        c.pane_text(kInstrumentDamage, at[0], at[1], text[i], 6);
    }
    constexpr std::array<std::int32_t, 8> columns{0x2323, 0x7373, 0x5a5a, 0x4141, 0xaaab, 0x9192, 0xe1e2, 0xc8c9};
    const auto unit = native_pane_fraction(p, 0x1414, 0x8000);
    const float largest = c.state.largest_armor;
    for (std::size_t zone = 0; zone < 8; ++zone) {
        const auto at = native_pane_fraction(p, columns[zone], 0x5555);
        const bool split = zone > 0 && zone < 4;
        const auto width = split ? unit[0] / 2 : unit[0];
        const auto& z = c.in.zones[zone];
        const bool destroyed = (z.flags & 0x2000u) != 0;
        for (int side = 0; side < (split ? 2 : 1); ++side) {
            const float armor = side == 0 ? z.front_armor : z.rear_armor;
            const float initial = c.in.zone_initial[zone][static_cast<std::size_t>(side)];
            float current = 0.0f;
            std::int32_t color = 0xf3;
            if (!destroyed) {
                color = initial * 0.25f < armor ? 3 : 0x0b;
                current = static_cast<float>(static_cast<double>(unit[1]) / largest * armor);
            }
            const float full = static_cast<float>(static_cast<double>(unit[1]) * initial / largest);
            const auto x = at[0] + (side == 1 ? width : 0);
            const bool draw_current = side == 0 ? std::fabs(current) >= 1.0e-7f : current != 0.0f;
            if (draw_current)
                native_hud_column(c.canvas, p, x, at[1] + ftol(current), width, ftol(current), 0x0f);
            if (current < full)
                native_hud_column(c.canvas, p, x, at[1] + ftol(full), width,
                    ftol(static_cast<double>(full) - static_cast<double>(current)), color);
        }
    }
}

// FUN_10011c80: instrument 2's modes.
void draw_damage_display(const Context& c, const NativeHudPaperdoll& doll) {
    const auto& p = c.pane(kInstrumentDamage);
    const auto label = [&](std::int32_t shape) { // FUN_10011fd0
        c.outline(kInstrumentDamage, 6);
        c.pane_shape(kInstrumentDamage, shape, p.width() >> 1, 2);
    };
    if (c.state.damage_mode == 0) return;
    // FUN_10011c80: paperdoll (1) and HTAL (2) ignore the level; FUN_10011fa0 draws the static.
    if (c.state.damage_mode != 1 && c.state.damage_mode != 2 &&
        damage_static(c, kInstrumentDamage, c.state.damage_flicker)) {
        draw_animation(c, p, 0);
        return;
    }
    switch (c.state.damage_mode) {
    case 0: return;
    case 1: draw_paperdoll(c, doll); return;
    case 2: draw_htal(c); return;
    case 3: {
        // 0x10011d89: DAT_1011cad0 (front) looks along heading + torso instead of behind, and
        // draws only the outline (FUN_10006dd0) instead of the labelled frame.
        const float yaw = c.in.forward_rear_view ? c.in.object_heading + c.in.torso_twist : c.in.object_heading + 180.0f;
        NativeHudView view{NativeHudView::Kind::Rear, c.in.camera_position, yaw, 0.0f, c.in.camera_roll, 2.0f, 0, false};
        c.canvas.view(view, p);
        if (c.in.forward_rear_view) c.outline(kInstrumentDamage, 6);
        else label(0x100);
        return;
    }
    case 4: {
        NativeHudView view{NativeHudView::Kind::Down, c.in.position, c.in.camera_yaw, 90.0f, 0.0f, 2.0f, 0, false};
        c.canvas.view(view, p);
        label(0xfd);
        return;
    }
    default:
        // 0x10011ec0: the tracked shot's camera (FUN_100440e0) with its pitch cleared, the world
        // drawn as for the rear view but with the player's 'Mech in it; without a tracked shot
        // the pane is cleared.
        if (c.in.ordnance) {
            NativeHudView view{NativeHudView::Kind::Ordnance, c.in.ordnance->position, c.in.ordnance->yaw, 0.0f,
                c.in.ordnance->roll, 2.0f, 0, false};
            c.canvas.view(view, p);
        } else {
            c.canvas.fill(p, 0);
        }
        label(0x103);
        return;
    }
}

// FUN_100215d0: the target camera (instrument 13).
void draw_target_view(const Context& c) {
    if (c.state.target_view_mode == 0) return;
    const auto& p = c.pane(kInstrumentTargetView);
    if (damage_static(c, kInstrumentTargetView, c.state.target_flicker)) { // FUN_100219e0
        draw_animation(c, p, 0);
        return;
    }
    const auto code = c.in.target;
    const auto kind = code & 0xf00;
    if (kind == 0 || (code & 0x1000) != 0) {
        c.canvas.fill(p, 0);
        c.outline(kInstrumentTargetView, 8);
        return;
    }
    if (kind == 0x100) {
        c.canvas.fill(p, 0);
        const auto shape = (c.in.target_flags & 0x20) == 0 ? 0x106 : 0x109;
        c.pane_shape(kInstrumentTargetView, shape, (p.x1 - p.x0) / 2, (p.y1 - p.y0) / 2);
        c.outline(kInstrumentTargetView, 8);
        return;
    }
    if (!c.in.target_has_record || !c.in.target_has_model) {
        // FUN_1001daf0 without an object record: absolute SHP 0x5e (NULLSEG) at (1, 1); a
        // record whose +0x6c geometry is not loaded: 0x5b (NULLOBJ).
        c.canvas.fill(p, 0);
        c.canvas.shape(c.in.target_has_record ? 0x5b : 0x5e, p.x0 + 1, p.y0 + 1, p);
        c.outline(kInstrumentTargetView, 8);
        return;
    }
    const double distance = static_cast<double>(c.in.target_radius) * 3.0;
    const double b = static_cast<double>(c.in.relative_bearing) + static_cast<double>(c.in.heading);
    const double rad = b * 3.14159265358979323846 / 180.0;
    NativeHudView view{NativeHudView::Kind::Target,
        {static_cast<float>(c.in.target_position.x - std::sin(rad) * distance), c.in.target_position.y,
         static_cast<float>(c.in.target_position.z - std::cos(rad) * distance)},
        static_cast<float>(b), 0.0f, 0.0f, 2.0f, code, c.state.target_view_mode == 1};
    c.canvas.fill(p, 0);
    if (c.in.power_state == 2) c.canvas.view(view, p);
    c.outline(kInstrumentTargetView, 8);
}

// FUN_10021110: target identification and range text (instrument 14).
void draw_target_text(const Context& c) {
    const auto code = c.in.target;
    const auto kind = code & 0xf00;
    if (kind == 0 || (code & 0x1000) != 0) return;
    auto& s = c.state;
    if (s.last_target != code) s.message_until = 0;
    if (c.in.designation == 2) {
        s.message_until = c.in.now + 0x16a;
        s.target_label = "Out of range";
    } else if (c.in.designation != 0) {
        s.message_until = c.in.now + 0x16a;
        s.target_label = c.in.target_contents;
        if (s.target_label.empty()) s.target_label = "Contents unknown";
    }
    if (s.message_until == 0 || c.in.now > s.message_until) {
        s.message_until = 0;
        const bool unknown = (c.in.target_flags & 0x20) == 0 && (c.in.target_flags & 0x100) != 0;
        if (kind == 0x100) s.target_label = unknown ? "Unknown" : (c.in.target_name.empty() ? "Nav Point" : c.in.target_name);
        else if (kind == 0x200) s.target_label = unknown ? "Unknown" : (c.in.target_name.empty() ? "Mech" : c.in.target_name);
        else if (kind == 0x400) s.target_label = unknown ? c.in.unknown_object_label : (c.in.target_name.empty() ? "Installation" : c.in.target_name);
        else s.target_label.clear();
    }
    std::uint8_t color = 0x0e;
    if (kind == 0x400 || kind == 0x200) {
        color = c.in.target_alliance == 1 ? 10 : c.in.target_alliance == 2 ? 6 : 0x0e;
    } else if (kind == 0x100) {
        color = static_cast<std::uint8_t>(((c.in.target_flags & 0x20) == 0) + 1);
    }
    c.pane_text(kInstrumentTargetText, 0, 0, s.target_label, color);
    // FUN_10007040: word-wrapped paragraph from 1% of the pane; "\n" leaves line one empty.
    const auto meters = ftol(c.in.target_distance) / 100;
    char buffer[64];
    if (meters > 1000) std::snprintf(buffer, sizeof(buffer), "%2.2fk", static_cast<double>(meters) * 0.001f);
    else std::snprintf(buffer, sizeof(buffer), "%3ldm", static_cast<long>(meters));
    const auto& p = c.pane(kInstrumentTargetText);
    const auto origin = native_pane_fraction(p, 655, 655);
    const auto line_y = origin[1] + c.canvas.font_height();
    if (line_y < p.y1 - p.y0) c.pane_text(kInstrumentTargetText, origin[0], line_y, buffer, 0x0e);
    s.last_target = code;
}

// FUN_10022dd0: compass tape, torso-twist bar and center marker (instrument 24).
std::int32_t text_width(const Context& c, std::string_view s) { // FUN_10017a60
    std::int32_t w = 0;
    for (const char ch : s) w += c.canvas.char_width(ch);
    return w;
}

// FUN_10017a90: every visible objective of one priority. A lone visible secondary
// objective is labelled "Primary: " when DAT_101842dc is set and config +10 is clear.
void draw_objective_rows(const Context& c, std::array<std::int32_t, 2>& at, std::uint8_t priority) {
    const auto& p = c.pane(kInstrumentObjectives);
    const auto h = c.canvas.font_height();
    bool lone_secondary = false;
    if (c.state.network && !c.in.config_10) {
        int visible = 0;
        bool secondary = false;
        for (const auto& o : c.in.objectives) {
            visible += o.visible ? 1 : 0;
            secondary = secondary || (o.visible && o.priority == 2);
        }
        lone_secondary = secondary && visible == 1;
    }
    for (const auto& o : c.in.objectives) {
        if (!o.visible || o.priority != priority) continue;
        at[0] = c.layout.text[kInstrumentObjectives][0];
        const char* label = "Tertiary: ";
        switch (priority) {
        case 1: label = "Primary: "; break;
        case 2: label = lone_secondary ? "Primary: " : "Secondary: "; break;
        case 8: label = "Return: "; break;
        default: break;
        }
        c.pane_text(kInstrumentObjectives, at[0], at[1], label, 6);
        at[0] += text_width(c, "Secondary: ");
        // Text of 32 or more characters continues from +0x20 on the next line.
        const std::string_view text = o.text;
        const bool two_lines = text.size() >= 0x20;
        c.pane_text(kInstrumentObjectives, at[0], at[1], two_lines ? text.substr(0, 0x20) : text, 0x0e);
        if (two_lines) c.pane_text(kInstrumentObjectives, at[0], at[1] + h, text.substr(0x20), 0x0e);
        const char* status = o.status == 5 ? "Successful" : o.status == 6 ? "Failed" : "In progress";
        const std::uint8_t color = o.status == 5 ? 7 : o.status == 6 ? 0x0b : 0x0e;
        at[0] = (p.x1 - p.x0) - text_width(c, status);
        c.pane_text(kInstrumentObjectives, at[0], at[1], status, color);
        at[1] += two_lines ? 2 * h : h;
    }
}

// LAB_10017f40: the MISSION OBJECTIVES overlay (instrument 15, DAT_1018038c).
void draw_objectives(const Context& c) {
    if (!c.state.objectives) return;
    const auto& p = c.pane(kInstrumentObjectives);
    const auto h = c.canvas.font_height();
    const auto half = h / 2;
    const auto origin = c.layout.text[kInstrumentObjectives];
    auto at = origin;
    constexpr std::string_view title = "MISSION OBJECTIVES";
    c.pane_text(kInstrumentObjectives, at[0], at[1], title, 6);
    // FUN_10006ea0: underline one font height below, color 6.
    c.canvas.line(p.x0 + at[0], p.y0 + at[1] + h, p.x0 + at[0] + text_width(c, title) - 1, p.y0 + at[1] + h, 6, p);
    at[1] += h + half;
    draw_objective_rows(c, at, 1);
    at[1] += half;
    draw_objective_rows(c, at, 2);
    at[1] += half;
    draw_objective_rows(c, at, 4);
    draw_objective_rows(c, at, 0);
    at[1] += half;
    draw_objective_rows(c, at, 8);
    at = {origin[0], at[1] + h + half};
    std::string line;
    const auto now = static_cast<std::int32_t>(c.in.now);
    switch (c.in.mission_status) { // Team +0x38, jump table 0x100181b0.
    case 0:
        line = c.in.mission_time_limit > 0
            ? "Time Remaining: " + native_objective_clock((c.in.mission_start + c.in.mission_time_limit) * 181 - now)
            : "Elapsed Time: " + native_objective_clock(now - c.in.mission_start * 181);
        break;
    case 2: line = "Successful at " + native_objective_time(c.in.mission_end); break;
    case 3: line = "Failed at " + native_objective_time(c.in.mission_end); break;
    case 4: line = "Out of time at " + native_objective_time(c.in.mission_end); break;
    default: return; // Status 1 and above 4 print an uninitialized stack buffer.
    }
    c.pane_text(kInstrumentObjectives, at[0], at[1], line, 6);
}

// FUN_10006f40: a box one pixel outside the text cell of `s` (width + 1 by height + 3).
void text_box(const Context& c, std::size_t i, std::string_view s, std::int32_t x, std::int32_t y, std::uint8_t color) {
    const auto& p = c.pane(i);
    const auto x1 = p.x0 + x + text_width(c, s), y0 = p.y0 + y - 1, y1 = p.y0 + y + c.canvas.font_height() + 1;
    c.canvas.line(p.x0 + x, y0, x1, y0, color, p);
    c.canvas.line(p.x0 + x, y1, x1, y1, color, p);
    c.canvas.line(p.x0 + x, y0, p.x0 + x, y1, color, p);
    c.canvas.line(x1, y0, x1, y1, color, p);
}

// FUN_10006ea0: underline `s` one font height below (x, y).
void underline(const Context& c, std::size_t i, std::string_view s, std::int32_t x, std::int32_t y, std::uint8_t color) {
    const auto& p = c.pane(i);
    const auto ly = p.y0 + y + c.canvas.font_height();
    c.canvas.line(p.x0 + x, ly, p.x0 + x + text_width(c, s) - 1, ly, color, p);
}

// FUN_100181d0: network status and message entry (instrument 16). Every branch is
// network-only: DAT_1018484c and DAT_10180388 stay 0 without DAT_101842dc.
void draw_multiplayer(const Context& c) {
    constexpr std::size_t i = kInstrumentMultiplayer;
    const auto& in = c.in;
    const auto view = c.state.network ? in.net_view : 0;
    const auto to = c.state.network ? c.state.communication : 0;
    if (view == 0 && to == 0) return;
    const auto h = c.canvas.font_height();
    const auto x = c.layout.text[i][0];
    auto y = c.layout.text[i][1];
    const auto mech = [&](std::int32_t slot) -> const NativeHudInput::Mech* {
        if (slot < 0 || slot >= static_cast<std::int32_t>(in.mechs.size())) return nullptr;
        const auto& m = in.mechs[static_cast<std::size_t>(slot)];
        return m.present ? &m : nullptr;
    };
    if (view == 1) {
        // "Tracking: %s %s" (0x101804c0) with "(dead)" (0x101804b8) when +0x14 & 6, else "".
        const auto* m = mech(in.tracked);
        std::string line = "Tracking: ";
        line += m ? std::string_view(m->name).substr(0, 21) : std::string_view{};
        line += ' ';
        if (m && (m->flags & 6)) line += "(dead)";
        c.pane_text(i, x, y, line, m && m->alliance != 0 ? 0x0b : 0x0e);
    } else if (view == 2) {
        c.pane_text(i, x, y, "Press SPACEBAR to regenerate, or CTRL-Q to exit.", 6);
    } else if (view == 3) {
        c.pane_text(i, x, y, "         Waiting for remote players...", 0x0e);
    }
    y += h + h / 2;
    if (to == 0) return;
    if (to == -1) {
        c.pane_text(i, x, y, "Communication", 0x0e);
        underline(c, i, "Communication", x, y, 2);
        y += h + h / 2;
        if (in.config_10) {
            c.pane_text(i, x, y, " [Enter] Send to all", 0x0e);
            y += h;
            c.pane_text(i, x, y, " CTRL-F  Send to friendly mechs", 0x0e);
            y += h;
            c.pane_text(i, x, y, " CTRL-E  Send to enemy mechs", 0x0e);
            y += h;
            c.pane_text(i, x, y, " [Esc] to abort", 0x0e);
        } else {
            c.pane_text(i, x, y, " [Enter] Send to all,    [Esc] to abort", 0x0e);
        }
        y += h + h / 2;
    } else if (to >= 1 && to <= 7) {
        // Player number DAT_1017f0a8 occupies slot 0; the others keep their own slot.
        const auto* m = mech(to == in.player_slot ? 0 : to);
        if (!m || m->kind != 1 || ((m->flags >> 8) & 0x48)) return;
        const auto title = "Communication to " + std::string(std::string_view(m->name).substr(0, 21));
        c.pane_text(i, x, y, title, 0x0e);
        underline(c, i, title, x, y, 2);
        y += h + h / 2;
        c.pane_text(i, x, y, " [Enter] to send,    [ESC] to abort", 0x0e);
        y += h + h / 2;
    }
    // DAT_10117ec0 in a box 40 'M' wide (0x10180614) and the " " cursor (0x10180640)
    // underlined at x = width(message), without the origin.
    const std::string_view message = std::string_view(c.state.message).substr(0, 40);
    c.pane_text(i, x, y, message, 0x0e);
    text_box(c, i, std::string(40, 'M'), x, y, 6);
    underline(c, i, " ", text_width(c, message), y, 0x0e);
}

void draw_compass(const Context& c, const std::array<std::int32_t, 2>& center, float pixels_per_degree,
    std::int32_t marker_origin) {
    const auto& p = c.pane(kInstrumentCompass);
    const double heading = std::fmod(std::fmod(static_cast<double>(c.in.heading), 360.0) + 360.0, 360.0);
    const auto x = center[0] + ftol(heading * pixels_per_degree);
    const auto wrap = ftol(static_cast<double>(pixels_per_degree) * 360.0f);
    const auto x2 = x < p.width() ? x + wrap : x - wrap;
    c.pane_shape(kInstrumentCompass, 0x1c, x, center[1]);
    c.pane_shape(kInstrumentCompass, 0x1c, x2, center[1]);
    const float twist = c.in.torso_twist;
    if (std::fabs(twist) >= 1.0e-7f) {
        const auto t = ftol(twist);
        if (twist < 0.0f) native_hud_bar(c.canvas, p, center[0] + t, center[1] - marker_origin, -t, marker_origin, 0x0f);
        else native_hud_bar(c.canvas, p, center[0], center[1] - marker_origin, t, marker_origin, 0x0f);
    }
    c.pane_shape(kInstrumentCompass, 0x16, center[0], center[1]);
}

// FUN_10022c20: target bearing marker and pitch/turn cues.
void draw_bearing(const Context& c, const std::array<std::int32_t, 2>& center, float pixels_per_degree,
    std::int32_t marker_origin, std::int32_t marker_below) {
    const auto& p = c.pane(kInstrumentCompass);
    const auto code = c.in.target;
    const float bearing = (code & 0x100) == 0 ? c.in.relative_torso_bearing : c.in.relative_bearing;
    const auto up = c.size(0x28), left = c.size(0x22);
    if (c.in.autopilot != 2) {
        if ((code & 0xf00) == 0 || (code & 0x1000) != 0) return;
        const auto pitch = float_bits(c.in.relative_pitch);
        if (pitch < 0xc0400000u) c.window_shape(0x28, p.x0 + center[0], p.y0 + center[1] - marker_origin - up[1]);
        if (static_cast<std::int32_t>(pitch) < 0x40400000)
            c.window_shape(0x1f, p.x0 + center[0], p.y0 + up[1] + marker_below + center[1]);
    }
    if (std::fabs(bearing) < 1.0e-7f) c.pane_shape(kInstrumentCompass, 0x13, center[0], center[1]);
    else c.pane_shape(kInstrumentCompass, 0x10, center[0] + ftol(static_cast<double>(bearing) * pixels_per_degree), center[1]);
    const auto bits = float_bits(bearing);
    if ((bits & 0x7fffffffu) < 0x33d6bf95u) c.pane_shape(kInstrumentCompass, 0x19, center[0], center[1]);
    const auto y = center[1] + left[1] / 2;
    if (bits < 0xc0400000u) {
        const auto x = p.width() - 1 + left[0];
        c.window_shape(0x25, p.x0 + x, p.y0 + y);
        if (static_cast<std::int32_t>(bits) > 0x42b40000) c.window_shape(0x25, p.x0 + x + 1, p.y0 + y);
    }
    if (static_cast<std::int32_t>(bits) < 0x40400000) {
        const auto x = -left[0];
        c.window_shape(0x22, p.x0 + x, p.y0 + y);
        if (bits > 0xc2b40000u) c.window_shape(0x22, p.x0 + x - 1, p.y0 + y);
    }
}

// FUN_100225b0: altitude tape (instrument 23).
void draw_altitude(const Context& c) {
    const auto& p = c.pane(kInstrumentAltitude);
    auto anchor = native_pane_fraction(p, 45875, 32768);
    const auto marker = c.size(1);
    const auto tape = c.size(7);
    const auto marker1_x = anchor[0], marker2_x = anchor[0] + marker[0], target_x = marker2_x + marker[0];
    anchor[0] -= tape[0];
    const float scale = static_cast<float>(tape[1]) * 0.004310345f;
    const auto offset = [&](float delta) { return ftol(static_cast<double>(delta) * scale * 0.01f); };
    const auto y = anchor[1] + offset(c.in.altitude - 20100.0f);
    if (anchor[1] < y) c.pane_shape(kInstrumentAltitude, 0x0a, anchor[0], anchor[1]);
    c.pane_shape(kInstrumentAltitude, 7, anchor[0], y);
    c.pane_shape(kInstrumentAltitude, 1, marker1_x, anchor[1]);
    c.pane_shape(kInstrumentAltitude, 4, marker2_x, anchor[1] + offset(c.in.altitude - c.in.ground));
    const auto code = c.in.target;
    if ((code & 0xf00) == 0 || (code & 0x1000) != 0 || !c.in.target_altitude) return;
    auto m = anchor[1] + offset(c.in.altitude - *c.in.target_altitude);
    auto x = target_x;
    std::int32_t shape = 0x22;
    if (m < 0) {
        m = 0;
        shape = 0x28;
        x += marker[0];
    } else if (m > p.height()) {
        m = p.height();
        shape = 0x1f;
        x += marker[0];
    }
    c.window_shape(shape, p.x0 + x, p.y0 + m);
}

// FUN_100229d0: reticle shape for the selected weapon at the aim point.
void draw_reticle(const Context& c) {
    std::int32_t shape = 0x6a;
    const auto selected = c.in.selected;
    if (selected >= 0 && selected < 10 && c.in.weapons[static_cast<std::size_t>(selected)].state == 1) {
        const bool missile = c.in.selected_kind == 3;
        const auto lock = missile ? 0x6d : 0x76;
        shape = missile ? 0x70 : 0x79;
        if (!c.in.selected_guided) {
            const auto code = c.in.target;
            const auto bearing = float_bits(c.in.relative_torso_bearing), pitch = float_bits(c.in.relative_pitch);
            if (code != 0 && (code & 0x1100) == 0 &&
                static_cast<float>(c.in.selected_min_range) < c.in.aim_distance &&
                c.in.aim_distance < static_cast<float>(c.in.selected_max_range) &&
                static_cast<std::int32_t>(pitch) < 0x40400000 && pitch < 0xc0400000u &&
                static_cast<std::int32_t>(bearing) < 0x40400000 && bearing < 0xc0400000u)
                shape = lock;
        } else {
            shape = (c.in.flags & 0x80) != 0 ? 100 : (c.in.flags & 0x8000) != 0 ? 0x73 : 0x70;
        }
    }
    if (!c.in.reticle) return;
    const auto at = c.canvas.project(*c.in.reticle);
    if (!at.visible) return;
    c.window_shape(shape, ftol(at.x), ftol(at.y));
}

void draw_offscreen(const Context& c, const NativeHudProjection& at, std::int32_t shape) {
    const auto edge = native_hud_edge_point(ftol(at.x), ftol(at.y), c.layout.width, c.layout.height);
    c.window_shape(shape, edge[0], edge[1]);
}

// FUN_10022af0 with FUN_10022f80 (mechs) and FUN_10023160 (objects).
void draw_target_box(const Context& c) {
    const auto code = c.in.target;
    if (code == 0 || (code & 0x1000) != 0) return;
    const auto kind = code & 0xf00;
    const auto at = c.canvas.project(c.in.target_position);
    if (kind == 0x100) {
        if (at.visible) c.window_shape(0xeb, ftol(at.x), ftol(at.y));
        else draw_offscreen(c, at, 0xf1);
        return;
    }
    if (kind != 0x200 && kind != 0x400) return;
    const auto alliance = c.in.target_alliance;
    if (!at.visible) {
        draw_offscreen(c, at, alliance == 0 ? 0xf1 : alliance == 2 ? 0xf4 : 0xee);
        return;
    }
    float size = 0.0f;
    if (kind == 0x200) {
        size = static_cast<float>(static_cast<double>(c.in.target_radius) * c.canvas.focal_length() / at.depth);
    } else {
        size = static_cast<float>(static_cast<double>(c.in.target_radius) * 0.5f * c.canvas.focal_length() / at.depth);
        const float limit = static_cast<float>(c.canvas.viewport_width()) * 0.5f;
        if (limit < size) size = limit;
    }
    std::array<std::int32_t, 4> corners{0xbe, 0xc7, 0xd0, 0xd9};
    if (alliance == 1) corners = {0xc1, 0xca, 0xd3, 0xdc};
    else if (alliance == 2) corners = {0xc4, 0xcd, 0xd6, 0xdf};
    const auto put = [&](std::int32_t shape, float dx, float dy) {
        c.window_shape(shape, ftol(static_cast<double>(at.x) + dx), ftol(static_cast<double>(at.y) + dy));
    };
    put(corners[0], -size, -size);
    put(corners[1], size, -size);
    put(corners[2], -size, size);
    put(corners[3], size, size);
}


// fcom/fcomp also set C0 (and C3) for an unordered compare.
bool fpu_less(double a, double b) noexcept { return std::isnan(a) || std::isnan(b) || a < b; }
bool fpu_less_equal(double a, double b) noexcept { return std::isnan(a) || std::isnan(b) || a <= b; }
// The x87 sequences keep 80-bit intermediates; long double is the 80-bit type on x86-64.
std::int32_t ftol_ld(long double value) noexcept { return ftol(static_cast<double>(std::trunc(value))); }
// FUN_100073a0: slope b / a stored as a float unless |a| < 1e-7. eax is then 1 and the
// caller's slope local stays uninitialized.
bool slope_of(float a, float b, float& slope) noexcept {
    if (std::fabs(a) < 1.0e-7f) return true;
    slope = static_cast<float>(static_cast<long double>(b) / a);
    return false;
}
// FUN_100075a0: the pane-rect point from center c along screen slope m. Flags bit 0: the
// point is left of or on the center, bit 1: above or on it, bit 2: vertical. Cases 4/6 and
// values above 7 return (0, 0).
std::array<std::int32_t, 2> rect_clamp(std::int32_t cx, std::int32_t cy, std::uint32_t flags, float m) noexcept {
    const float r = cx == 0 ? 0.0f : static_cast<float>(static_cast<long double>(cy) / cx);
    const float nr = -r;
    const auto x_at = [&] { return ftol_ld(static_cast<long double>(cy) / m); };
    const auto y_at = [&] { return ftol_ld(static_cast<long double>(cx) * m); };
    switch (flags) {
    case 0: return fpu_less(r, m) ? std::array{x_at() + cx, 2 * cy} : std::array{2 * cx, y_at() + cy};
    case 1: return fpu_less_equal(nr, m) ? std::array{0, cy - y_at()} : std::array{x_at() + cx, 2 * cy};
    case 2: return fpu_less_equal(nr, m) ? std::array{2 * cx, y_at() + cy} : std::array{cx - x_at(), 0};
    case 3: return fpu_less(r, m) ? std::array{cx - x_at(), 0} : std::array{0, cy - y_at()};
    case 5: return {cx, 2 * cy};
    case 7: return {cx, 0};
    default: return {0, 0};
    }
}
// FUN_10007b20: the ellipse point at angle theta (cases 0..3; byte table 0x10007c14),
// straight below/above for 5/7, or (0, 0) for 4/6.
std::array<std::int32_t, 2> ellipse_clamp(const NativeHudRect& pane, std::int32_t cx, std::int32_t cy,
    std::uint32_t flags, float theta, float vertical) noexcept {
    const std::int32_t rx = (pane.x1 - pane.x0 + 1) / 2 - 1;
    const std::int32_t a = rx - 1;
    const std::int32_t b = ftol_ld(static_cast<long double>(rx) * vertical) - 1;
    switch (flags) {
    case 0: case 1: case 2: case 3: {
        const float cosine = native_table_sin(static_cast<float>(static_cast<long double>(theta) + 90.0L));
        const auto x = cx - ftol_ld(static_cast<long double>(cosine) * a);
        return {x, cy - ftol_ld(static_cast<long double>(native_table_sin(theta)) * b)};
    }
    case 5: return {cx, cy + b};
    case 7: return {cx, cy - b};
    default: return {0, 0};
    }
}
// FUN_10007490 / FUN_100079f0 prologue: fmod(fmod(a, 360) + 360, 360) as a float; flags
// bit 0 for 90 <= A <= 270 and bit 1 for A <= 180 (signed compares of the float bits).
float wrap_degrees(float degrees, std::uint32_t& flags) noexcept {
    const auto a = static_cast<float>(std::fmod(std::fmod(static_cast<long double>(degrees), 360.0L) + 360.0L, 360.0L));
    flags = (!fpu_less(a, 90.0f) && static_cast<std::int32_t>(float_bits(a)) <= 0x43870000) ? 1u : 0u;
    if (static_cast<std::int32_t>(float_bits(a)) <= 0x43340000) flags |= 2u;
    return a;
}
std::int32_t half_extent(std::int32_t a0, std::int32_t a1) noexcept { return (a1 - a0 + 1) >> 1; }
// FUN_10007870: the radar ellipse test in 32-bit products.
bool inside_ellipse(const NativeHudRect& pane, const std::array<std::int32_t, 2>& p, float vertical) noexcept {
    const auto w = pane.x1 - pane.x0 + 1;
    const auto dx = static_cast<std::uint32_t>(p[0] - (w >> 1));
    const auto r = static_cast<std::uint32_t>(w / 2 - 1);
    const auto dy = static_cast<std::uint32_t>(
        ftol_ld(static_cast<long double>(p[1] - half_extent(pane.y0, pane.y1)) / vertical));
    return static_cast<std::int32_t>(dy * dy + dx * dx) <= static_cast<std::int32_t>(r * r);
}

} // namespace

float native_table_sin(float degrees) noexcept {
    static const auto table = [] {
        std::array<float, 513> values{};
        for (std::size_t i = 0; i < 512; ++i)
            values[i] = static_cast<float>(std::sin(0.003067961572265625L * static_cast<long double>(i)));
        values[512] = 1.0f; // 0x100926d0
        return values;
    }();
    if (!std::isfinite(degrees) || std::fabs(degrees) < 1.0e-7f) return 0.0f;
    bool negative = false;
    float a = degrees;
    if (std::signbit(a)) {
        a = -a;
        negative = true;
    }
    if (float_bits(a) > 0x43b40000u) { // Subtract 360 until at most 360.
        long double t = a;
        do t -= 360.0L; while (t > 360.0L);
        a = static_cast<float>(t);
    }
    if (float_bits(a) > 0x43340000u) {
        a = static_cast<float>(static_cast<long double>(a) - 180.0L);
        negative = !negative;
    }
    const long double x = float_bits(a) <= 0x42b40000u ? static_cast<long double>(a) : 180.0L - a;
    const auto index = std::clamp(ftol_ld(x * static_cast<long double>(5.688889026641846f) + 0.5L), 0, 512);
    const float value = table[static_cast<std::size_t>(index)];
    return negative ? -value : value;
}

math::Vec3 NativeOrthoCamera::to_camera(const math::Vec3& p) const noexcept {
    // FUN_1002ea00 rotation for {pitch 90, yaw}; the view applies its transpose (CockpitCamera).
    const auto t = math::make_transform({90.0f, yaw, 0.0f}, eye);
    const auto& r = t.rotation;
    const float x = p.x - eye.x, y = p.y - eye.y, z = p.z - eye.z;
    return {r[0] * x + r[3] * y + r[6] * z, (r[1] * x + r[4] * y + r[7] * z) * vertical,
        r[2] * x + r[5] * y + r[8] * z};
}

std::array<std::int32_t, 2> NativeOrthoCamera::to_screen(const math::Vec3& c) const noexcept {
    return {(width >> 1) + ftol_ld(static_cast<long double>(c.x) / scale),
        (height - 1) - (height >> 1) - ftol_ld(static_cast<long double>(c.y) / scale)};
}

std::array<std::int32_t, 2> NativeOrthoCamera::project(const math::Vec3& world, bool& visible) const noexcept {
    const auto c = to_camera(world);
    const auto p = to_screen(c);
    visible = !std::signbit(c.z) && p[0] >= 0 && p[0] <= width - 1 && p[1] >= 0 && p[1] <= height - 1;
    return p;
}

std::int32_t NativeOrthoCamera::cull_sphere(const math::Vec3& center, float radius, float& depth) const noexcept {
    const auto& r = math::make_transform({90.0f, yaw, 0.0f}, eye).rotation;
    using L = long double;
    const float dx = center.x - eye.x, dy = center.y - eye.y, dz = center.z - eye.z;
    // Rows of FUN_1002e640: right r[0,3,6] (DAT_10092f0c..14), up r[1,4,7] (f18..20) and
    // forward r[2,5,8] (f24, f2c, f30), summed in x87 order.
    const L forward = (static_cast<L>(dz) * r[8] + static_cast<L>(dy) * r[5]) + static_cast<L>(dx) * r[2];
    depth = static_cast<float>(forward);
    if (forward + radius < near_z) return 4;            // fst keeps ST0 unrounded.
    if (static_cast<L>(depth) - radius > far_z) return 5;
    const auto outside = [&](L along, float positive, float negative) {
        const auto a = static_cast<float>(along);
        const auto e = std::signbit(a) ? static_cast<float>(static_cast<L>(negative) - a)
                                       : static_cast<float>(static_cast<L>(a) - positive);
        return e > radius;
    };
    const auto half_x = static_cast<float>(static_cast<L>(range) * 0.5L);              // DAT_10179854
    const auto half_y = static_cast<float>(static_cast<L>(height) * scale * 0.5L);     // DAT_10179858
    if (outside((static_cast<L>(r[6]) * dz + static_cast<L>(r[3]) * dy) + static_cast<L>(r[0]) * dx, half_x, -half_x))
        return 6;
    if (outside((static_cast<L>(r[4]) * dy + static_cast<L>(r[1]) * dx) + static_cast<L>(dz) * r[7], half_y, -half_y))
        return 7;
    return 0;
}

NativeOrthoCamera native_ortho_camera(const math::Vec3& origin, std::int32_t range, float yaw, std::int32_t width,
    std::int32_t height, float vertical, float normalized_focal, std::int32_t ramp_start) noexcept {
    NativeOrthoCamera c;
    c.range = range;
    c.eye = {origin.x, static_cast<float>(range), origin.z};
    c.yaw = yaw;
    c.width = std::max(width, 1);
    c.height = std::max(height, 1);
    c.scale = static_cast<float>(static_cast<long double>(range) / c.width);
    c.vertical = vertical;
    const float focal = std::clamp(normalized_focal, 0.5f, 16.0f);
    auto half = c.width >> 1;
    if (half < 2) half = 1;
    c.near_z = focal * static_cast<float>(half) * 0.5f + 1.0f;
    c.far_z = static_cast<float>(ramp_start < 0 ? range - ramp_start : range);
    return c;
}

std::array<std::int32_t, 2> native_rect_edge(const NativeHudRect& pane, const std::array<std::int32_t, 2>& p) noexcept {
    const auto cx = half_extent(pane.x0, pane.x1), cy = half_extent(pane.y0, pane.y1);
    const auto dx = cx - p[0], dy = cy - p[1];
    std::uint32_t flags = (dx >= 0 ? 1u : 0u) | (dy >= 0 ? 2u : 0u);
    float slope = 0.0f; // Uninitialized in the original when dx is 0; cases 5/7 never read it.
    if (slope_of(static_cast<float>(dx), static_cast<float>(dy), slope)) flags |= 4u;
    return rect_clamp(cx, cy, flags, slope);
}

std::array<std::int32_t, 2> native_ellipse_edge(const NativeHudRect& pane, const std::array<std::int32_t, 2>& p,
    float vertical) noexcept {
    const auto cx = half_extent(pane.x0, pane.x1), cy = half_extent(pane.y0, pane.y1);
    const auto dx = cx - p[0], dy = cy - p[1];
    std::uint32_t flags = (dx >= 0 ? 1u : 0u) | (dy >= 0 ? 2u : 0u);
    if (dx == 0 || dy / dx > 0x7fff || dy / dx < -0x8000) flags |= 4u;
    const auto scaled = ftol_ld(static_cast<long double>(dy) / vertical);
    const float theta = native_heading_degrees(static_cast<float>(scaled), static_cast<float>(dx));
    return ellipse_clamp(pane, cx, cy, flags, theta, vertical);
}

std::array<std::int32_t, 2> native_ellipse_cone(const NativeHudRect& pane, float degrees, float vertical) noexcept {
    std::uint32_t flags = 0;
    const float a = wrap_degrees(degrees, flags);
    const float cosine = native_table_sin(static_cast<float>(static_cast<long double>(a) + 90.0L));
    const auto sine = static_cast<float>(static_cast<long double>(native_table_sin(a)) * vertical);
    if (std::fabs(cosine) < 1.0e-7f) flags |= 4u;
    const float theta = native_heading_degrees(sine, -cosine);
    return ellipse_clamp(pane, half_extent(pane.x0, pane.x1), half_extent(pane.y0, pane.y1), flags, theta, vertical);
}

std::array<std::int32_t, 2> native_rect_cone(const NativeHudRect& pane, float degrees, float vertical) noexcept {
    std::uint32_t flags = 0;
    const float a = wrap_degrees(degrees, flags);
    const float cosine = native_table_sin(static_cast<float>(static_cast<long double>(a) + 90.0L));
    const auto sine = static_cast<float>(static_cast<long double>(native_table_sin(a)) * vertical);
    float slope = 0.0f; // Uninitialized in the original when the cosine is below 1e-7.
    if (slope_of(cosine, sine, slope)) flags |= 4u;
    return rect_clamp(half_extent(pane.x0, pane.x1), half_extent(pane.y0, pane.y1), flags, -slope);
}

std::array<NativeHudRect, 2> native_map_transition_rects(int width, int height, float vertical) noexcept {
    const auto k = static_cast<float>(vertical * 1.2f); // Camera +0x44 * DAT_1017b048.
    const auto place = [&](std::int32_t fx0, std::int32_t fy0, std::int32_t fx1, std::int32_t fy1) {
        const auto x0 = round16(static_cast<std::int64_t>(fx0) * 319);
        const auto x1 = round16(static_cast<std::int64_t>(fx1) * 319);
        const auto y0 = ftol_ld(static_cast<long double>(round16(static_cast<std::int64_t>(fy0) * 199)) * k);
        const auto y1 = ftol_ld(static_cast<long double>(round16(static_cast<std::int64_t>(fy1) * 199)) * k);
        const auto w = x1 - x0, h = y1 - y0; // FUN_10006bc0 against DAT_10178aac/DAT_10178aec.
        const auto nx = ((width - 1) - w - 2) / 2, ny = ((height - 1) - h - 2) / 2;
        return NativeHudRect{nx, ny, nx + w, ny + h};
    };
    return {place(0x599a, 0x599a, 0xa666, 0xa666), place(0, 0, 0x10000, 0x10000)};
}

std::int32_t NativeHudFilter::step(std::int32_t to) noexcept {
    target = to;
    value += (target - value) >> (shift & 0x1f);
    return value;
}

const std::array<NativeHudRect, kNativeInstrumentCount>& native_instrument_defaults() noexcept {
    static constexpr std::array<NativeHudRect, kNativeInstrumentCount> table{{
        {13, 10, 80, 60}, {260, 145, 312, 197}, {258, 145, 309, 175},
        {214, 15, 256, 23}, {214, 25, 256, 33}, {214, 35, 256, 43}, {214, 45, 256, 53}, {214, 55, 256, 63},
        {268, 15, 319, 23}, {268, 25, 319, 33}, {268, 35, 319, 43}, {268, 45, 319, 53}, {268, 55, 319, 63},
        {10, 145, 62, 179}, {10, 183, 70, 199}, {30, 70, 300, 170}, {30, 70, 300, 170},
        {55, 190, 120, 199}, {275, 130, 317, 195}, {250, 188, 273, 199},
        {110, 175, 169, 189}, {170, 175, 209, 189}, {210, 175, 249, 189},
        {1, 74, 35, 111}, {115, 1, 205, 35}, {10, 136, 70, 145},
    }};
    return table;
}

int native_hud_resolution(int width, int height) noexcept {
    constexpr std::array<std::array<int, 2>, 3> table{{{319, 199}, {639, 479}, {1023, 767}}};
    int best = 0, distance = 7;
    for (int i = 0; i < 3; ++i) {
        const int d = std::abs(table[static_cast<std::size_t>(i)][0] - width + 1) +
            std::abs(table[static_cast<std::size_t>(i)][1] - height + 1);
        if (d < distance) {
            distance = d;
            best = i;
        }
    }
    return best;
}

int native_hud_variant(int width, int height) noexcept {
    return width == 0x200 && height == 0x180 ? 1 : native_hud_resolution(width, height);
}

NativeDisplayHudMapping native_display_hud_mapping(int width, int height, bool modern) noexcept {
    NativeDisplayHudMapping m;
    m.width = width;
    m.height = height;
    constexpr std::array<std::array<int, 2>, 4> native{{{320, 200}, {512, 384}, {640, 480}, {1024, 768}}};
    const bool native_size = std::any_of(native.begin(), native.end(), [&](const auto& n) {
        return std::abs(n[0] - width) + std::abs(n[1] - height) < 7;
    });
    if (!modern || native_size || width < 640 || height < 480) return m;
    const bool large = width >= 1024 && height >= 768;
    m.width = large ? 1024 : 640;
    m.height = large ? 768 : 480;
    const float scale = std::min(static_cast<float>(width) / static_cast<float>(m.width),
                                 static_cast<float>(height) / static_cast<float>(m.height));
    m.scale_x = m.scale_y = scale;
    m.offset_x = (width - static_cast<int>(std::lround(static_cast<float>(m.width) * scale))) / 2;
    m.offset_y = (height - static_cast<int>(std::lround(static_cast<float>(m.height) * scale))) / 2;
    m.identity = false;
    return m;
}

std::array<int, 4> NativeDisplayHudMapping::block(int x, int y) const noexcept {
    if (identity) return {x, y, x + 1, y + 1};
    return {offset_x + static_cast<int>(std::floor(static_cast<float>(x) * scale_x)),
            offset_y + static_cast<int>(std::floor(static_cast<float>(y) * scale_y)),
            offset_x + static_cast<int>(std::floor(static_cast<float>(x + 1) * scale_x)),
            offset_y + static_cast<int>(std::floor(static_cast<float>(y + 1) * scale_y))};
}

NativeHudRect native_scale_rect(const NativeHudRect& r, int width, int height) noexcept {
    const std::int64_t ex = width - 1, ey = height - 1; // DAT_10178aac / DAT_10178aec
    return {round16(ex * fraction(r.x0, 319)), round16(ey * fraction(r.y0, 199)),
        round16(ex * fraction(r.x1, 319)), round16(ey * fraction(r.y1, 199))};
}

std::array<std::int32_t, 2> native_pane_fraction(const NativeHudRect& pane, std::int32_t fx, std::int32_t fy) noexcept {
    return {round16(static_cast<std::int64_t>(pane.x1 - pane.x0) * fx),
        round16(static_cast<std::int64_t>(pane.y1 - pane.y0) * fy)};
}

std::int32_t native_speed_readout(math::Vec3 velocity, bool reverse) noexcept {
    // 0x10018867: FUN_1002f390's result stays on the x87 stack through both multiplies.
    const std::int32_t kph = ftol(native_approximate_length_unrounded(velocity) * static_cast<double>(6.516f) * 1.5);
    return reverse ? -kph : kph;
}

NativeHudLayout native_hud_layout(const CockpitLayout* cpit, int width, int height, bool panels) {
    NativeHudLayout layout;
    layout.width = std::max(width, 1);
    layout.height = std::max(height, 1);
    layout.resolution = native_hud_resolution(layout.width, layout.height);
    layout.variant = native_hud_variant(layout.width, layout.height);
    for (std::size_t i = 0; i < kNativeInstrumentCount; ++i) {
        auto rect = native_instrument_defaults()[i];
        if (cpit && i < cpit->instruments.size()) {
            const auto& c = cpit->instruments[i];
            rect = {c.x, c.y, c.x + c.width - 1, c.y + c.height - 1};
        }
        layout.panes[i] = native_scale_rect(rect, layout.width, layout.height);
        layout.text[i] = native_pane_fraction(layout.panes[i], kTextFractions[i][0], kTextFractions[i][1]);
        layout.visible[i] = true;
    }
    layout.visible[kInstrumentHidden] = false;
    layout.visible[kInstrumentTargetView] = panels;
    return layout;
}

bool native_hud_command(NativeHudState& state, CommandId command) noexcept {
    auto toggle = [&](std::int32_t mode) { state.damage_mode = state.damage_mode == mode ? 0 : mode; };
    switch (command) {
    case CommandId::MfdCycle:
        if (++state.damage_mode == 6) state.damage_mode = 1;
        return true;
    case CommandId::ToggleHtal: toggle(2); return true;
    case CommandId::ToggleRearView: toggle(3); return true;
    case CommandId::ToggleDownView: toggle(4); return true;
    case CommandId::ToggleWeaponDisplay: toggle(5); return true;
    case CommandId::ToggleDamageDisplay: state.damage_mode = state.damage_mode != 1 ? 1 : 0; return true;
    case CommandId::ToggleTargetDisplay:
        if (++state.target_view_mode > 2) state.target_view_mode = 0;
        return true;
    case CommandId::ToggleHud: state.hud = !state.hud; return true;
    // Case 0x41 (0x1003691a) also clears DAT_10180388.
    case CommandId::DisplayObjectives:
        state.communication = 0;
        state.objectives = !state.objectives;
        return true;
    // 0x42..0x49 (0x10036939..0x10036a6b) clear DAT_1018038c. Networked, they open the
    // message prompt (DAT_10180388 -1, 1..7); otherwise 0x42..0x44 call FUN_10062ae0(1, 7, 8)
    // and 0x45..0x49 do nothing more.
    case CommandId::StarmateMenu: case CommandId::StarmateOneMenu: case CommandId::StarmateTwoMenu:
    case CommandId::StarmateThreeMenu: case CommandId::StarmateFourMenu: case CommandId::StarmateFiveMenu:
    case CommandId::StarmateSixMenu: case CommandId::StarmateSevenMenu:
        state.objectives = false;
        if (!state.network) return false;
        state.communication = command == CommandId::StarmateMenu
            ? -1 : static_cast<std::int32_t>(command) - static_cast<std::int32_t>(CommandId::StarmateMenu);
        return true;
    // FUN_10003c40: request the next of layouts 0..2 while neither is a map layout.
    case CommandId::NextRadarMode:
        if (state.radar_layout < 3 && state.radar_request < 3) state.radar_request = (state.radar_layout + 1) % 3;
        return true;
    // FUN_10003c90: request map entry (3) from a panel, or exit (5) from the map.
    case CommandId::RadarMapToggle:
        if (state.radar_layout == 4 && state.radar_request == 4) state.radar_request = 5;
        else if (state.radar_layout < 3 && state.radar_request < 3) state.radar_request = 3;
        return true;
    case CommandId::RadarZoomIn: native_radar_zoom(state, 1); return true;
    case CommandId::RadarZoomOut: native_radar_zoom(state, 2); return true;
    case CommandId::RadarResetZoom: native_radar_zoom(state, 0); return true;
    default: return false;
    }
}

std::string_view native_weapon_hud_tag(std::int32_t id) noexcept {
    static constexpr std::array<std::string_view, 31> tags{
        "LRM20", "LRM15", "LRM10", "LRM5", "SRM6", "SRM4", "SRM2", "SSRM6", "SSRM4", "SSRM2",
        "MGun", "GAUSS", "xAC2", "xAC5", "xAC10", "xAC20", "uAC2", "uAC5", "uAC10", "uAC20",
        "FLAMER", "PPC", "LLASER", "MLASER", "SLASER", "LPLAS", "MPLAS", "SPLAS", "NARC", "AMS", "NUKE"};
    return id >= 0 && id < static_cast<std::int32_t>(tags.size()) ? tags[static_cast<std::size_t>(id)] : std::string_view{};
}

void native_hud_bar(NativeHudCanvas& canvas, const NativeHudRect& pane, std::int32_t x, std::int32_t y,
    std::int32_t length, std::int32_t rows, std::int32_t color) {
    if (length <= 0) return;
    const auto half = rows / 2, quarter = half / 2, third = half + (rows - half) / 2;
    const auto end = x + length;
    for (std::int32_t r = 0; r < rows; ++r) {
        const std::int32_t c = r < quarter ? color - 1 : r < half ? color : r < third ? color - 1 : color - 2;
        canvas.line(pane.x0 + x, pane.y0 + y + r, pane.x0 + end, pane.y0 + y + r,
            static_cast<std::uint8_t>(c), pane);
    }
}

void native_hud_column(NativeHudCanvas& canvas, const NativeHudRect& pane, std::int32_t x, std::int32_t y,
    std::int32_t columns, std::int32_t height, std::int32_t color) {
    if (height <= 0) return;
    const auto half = columns / 2, quarter = half / 2, third = half + (columns - half) / 2;
    for (std::int32_t k = 0; k < columns; ++k) {
        const std::int32_t c = k < quarter ? color - 1 : k < half ? color : k < third ? color - 1 : color - 2;
        canvas.line(pane.x0 + x + k, pane.y0 + y, pane.x0 + x + k, pane.y0 + y - height,
            static_cast<std::uint8_t>(c), pane);
    }
}

std::array<std::int32_t, 2> native_hud_edge_point(std::int32_t x, std::int32_t y,
    std::int32_t width, std::int32_t height) noexcept {
    return native_rect_edge({0, 0, width - 1, height - 1}, {x, y});
}

const NativeRadarLayout& native_radar_layout(std::int32_t layout) noexcept {
    // FUN_10002ee0 layouts; +0x3c prefixes "R: " (0x1017e09c) and "Range: " (0x1017e0c8).
    static constexpr std::array<NativeRadarLayout, 5> table{{
        {},
        {{1311, 1311, 17039, 22282}, 200000, 50000, 400000, {0, 2621}, {0, 0}, "R: ", -1, -1},
        {{8520, 0, 57016, 65536}, 200000, 50000, 400000, {5243, 8520}, {0, 0}, "R: ", -1, -1},
        {},
        {{0, 0, 65536, 65536}, 100000, 6250, 100000, {655, 655}, {655, 3277}, "Range: ", 232, 232},
    }};
    return table[static_cast<std::size_t>(layout >= 0 && layout < 5 ? layout : 0)];
}

void native_radar_zoom(NativeHudState& state, int direction) noexcept {
    const auto layout = state.radar_layout;
    if (layout != 1 && layout != 2 && layout != 4) return; // DAT_1017e5a8[0] and [3] are null.
    const auto& l = native_radar_layout(layout);
    auto& range = state.radar_range[static_cast<std::size_t>(layout)];
    if (direction == 0) range = l.default_range;
    else if (direction == 1) {
        range /= 2;
        if (range < l.min_range) range = l.max_range;
    } else if (direction == 2) {
        range *= 2;
        if (range > l.max_range) range = l.min_range;
    }
}

bool native_radar_update(NativeHudState& s, bool forced_exit) {
    // Leaving the map restores the reticle and target-box flags saved on entry.
    if (s.radar_layout < 3 && s.radar_previous == 4 && s.map_saved) {
        s.hud_reticle = s.map_saved_reticle;
        s.hud_target = s.map_saved_target;
        s.map_saved = false;
    }
    if (s.radar_layout == 4 && forced_exit) s.radar_request = 5;
    if (s.radar_layout == s.radar_request) return false;
    const auto& map = native_radar_layout(4);
    switch (s.radar_request) {
    case 0: case 1: case 2:
        s.radar_previous = s.radar_layout;
        s.radar_layout = s.radar_request;
        break;
    case 3: // Install FUN_10003290 as the main view; the layout switches on the next call.
        s.radar_request = 4;
        s.map_view = true;
        if (map.enter_sound != -1) s.events.push_back({NativeHudEvent::Kind::Sound, map.enter_sound, 100});
        s.events.push_back({NativeHudEvent::Kind::Voice, 0x12, -1});
        break;
    case 4:
        s.radar_previous = s.radar_layout;
        s.radar_layout = 4;
        if (!s.map_saved) {
            s.map_saved_reticle = s.hud_reticle;
            s.hud_reticle = false;
            s.map_saved_target = s.hud_target;
            s.map_saved = true;
            s.hud_target = false;
            s.map_saved_hud = s.hud;
        }
        break;
    case 5: // Restore the main view; the previous layout is applied on the next call.
        s.map_view = false;
        s.radar_request = s.radar_previous;
        if (map.leave_sound != -1) s.events.push_back({NativeHudEvent::Kind::Sound, map.leave_sound, 100});
        // 0x10003259: only while DAT_10182970 (FUN_1002cde0's camera mode) is 1.
        if (s.camera.frame_mode == 1) s.events.push_back({NativeHudEvent::Kind::Voice, 0x11, -1});
        break;
    default: break;
    }
    return true;
}

void native_hud_player_power(NativeHudState& s, std::int32_t power_state, std::int64_t now) noexcept {
    if (power_state == 4) { // 0x1001b344: FUN_1001c110, DAT_101808e8 = 1, FUN_1002d070(1).
        if (s.death_latch) return;
        s.death_latch = true;
        s.death_view = true;
        native_camera_request(s.camera, 1, true);
    } else if (power_state == 5) { // 0x1001b373
        if (!s.disable_latch) {
            s.disable_until = now + 0x389;
            s.disable_latch = true;
        } else if (s.disable_until <= now) {
            s.death_view = true;
        } else {
            native_camera_request(s.camera, 4, s.death_view); // FUN_1002d070(4)
        }
    }
}

void native_hud_restart_player(NativeHudState& s) noexcept {
    native_hud_reset_damage(s);
    s.death_view = false;
    s.death_latch = false;
    // 0x10036350: FUN_1002d070(0) after FUN_100238a0, then DAT_1008de32/35/48 (look and zoom resets).
    native_camera_request(s.camera, 0, false);
    s.camera.look_pitch = s.camera.look_yaw = 0.0f;
    s.camera.zoom_factor = 1.0f;
}

NativeHudRect native_rect_lerp(const NativeHudRect& from, const NativeHudRect& to, NativeHudRect out,
    std::int32_t t, int axis) noexcept {
    const auto lerp = [t](std::int32_t a, std::int32_t b) {
        return a + round16(static_cast<std::int64_t>(t) * (static_cast<std::int64_t>(b) - a));
    };
    if (axis != 2) {
        out.x0 = lerp(from.x0, to.x0);
        out.x1 = lerp(from.x1, to.x1);
    }
    if (axis != 1) {
        out.y0 = lerp(from.y0, to.y0);
        out.y1 = lerp(from.y1, to.y1);
    }
    return out;
}

std::optional<NativeHudRect> NativePanelTransition::step(bool reverse, bool staged, std::int32_t duration,
    const NativeHudRect& a, const NativeHudRect& b, std::int32_t ticks) noexcept {
    auto next = active;
    std::optional<NativeHudRect> out;
    if (active == 1) {
        const auto& from = reverse ? b : a;
        const auto& to = reverse ? a : b;
        if (previous == 0) {
            out = from;
            elapsed = 0;
        } else {
            elapsed += ticks;
            const auto t = duration != 0
                ? static_cast<std::int32_t>((static_cast<std::int64_t>(elapsed) << 16) / duration) : 0x10000;
            if (t >= 0x10000) {
                out = to;
                elapsed = 0;
                next = 0;
            } else if (!staged) {
                out = native_rect_lerp(from, to, from, t, 0);
            } else if (t < 0x8001) { // FUN_100017e0: x first forward, y first in reverse.
                out = native_rect_lerp(from, to, from, t * 2, reverse ? 2 : 1);
            } else {
                out = native_rect_lerp(from, to, to, (t - 0x8000) * 2, reverse ? 1 : 2);
            }
        }
    }
    previous = active;
    active = next;
    return out;
}

std::array<NativeHudRect, 2> native_panel_transition_rects(const NativeHudRect& p) noexcept {
    // FUN_10006840: pane origin + round16(fraction * (x1 - x0)).
    const auto place = [&](std::int32_t fx0, std::int32_t fy0, std::int32_t fx1, std::int32_t fy1) {
        const std::int64_t w = p.x1 - p.x0, h = p.y1 - p.y0;
        return NativeHudRect{p.x0 + round16(w * fx0), p.y0 + round16(h * fy0),
            p.x0 + round16(w * fx1), p.y0 + round16(h * fy1)};
    };
    return {place(32768, 32768, 32768, 32768), place(0, 0, 65536, 65536)};
}

bool native_map_culled(std::uint16_t code, std::uint16_t mech_flags) noexcept {
    if (((code >> 8) & 0xf) == 1) return (mech_flags & 0x16) != 0;
    const auto sub = code & 0xf0;
    return sub == 0x30 || sub == 0x70;
}

std::uint16_t native_map_face_attr(std::uint16_t code, std::uint16_t attr, std::int32_t alliance,
    bool high_bank) noexcept {
    // 0x1017e1f0: layout +0x74 colors.
    static constexpr std::array<std::uint16_t, 14> colors{14, 10, 6, 15, 11, 245, 2, 3, 249, 255, 240, 1, 2, 0};
    const std::uint16_t bank = high_bank ? 0xf0 : 0; // DAT_10182528
    const auto a = static_cast<std::size_t>(std::clamp(alliance, 0, 2));
    const auto ramp = [attr]() -> std::uint16_t {
        return static_cast<std::uint16_t>(((attr & 0xf000) == 0x3000 ? colors[10] : (attr & 0xf00) >> 4) | 0x4000);
    };
    switch (code & 0xf00) {
    case 0x100: return static_cast<std::uint16_t>(bank | colors[a]);     // FUN_10019400 alliance.
    case 0x200: return static_cast<std::uint16_t>(bank | colors[3 + a]); // FUN_10019420 alliance.
    case 0x400: return static_cast<std::uint16_t>(bank | colors[6]);
    case 0x800: return ramp();
    default: break;
    }
    switch (code & 0xf0) { // Jump table 0x10003ed8 indexed by 0x10003ef4.
    case 0x10: case 0x20: case 0x60: return attr;
    case 0x40: return static_cast<std::uint16_t>(bank | colors[7]);
    case 0x50: return static_cast<std::uint16_t>(bank | colors[8]);
    case 0x80: return static_cast<std::uint16_t>(bank | colors[9]);
    default: return ramp();
    }
}

std::int32_t native_map_shade(std::int32_t range, float depth, std::int32_t start, std::int32_t span) noexcept {
    if (span == 0) return 0;
    const auto value = range - ftol(static_cast<double>(depth)) - start;
    return std::clamp(ftol(static_cast<double>(value) / span * 16.0), 0, 15);
}

std::array<std::int32_t, 2> native_map_ramp(std::int32_t plnt36, std::int32_t plnt40) noexcept {
    std::int32_t end = 6400, start = 0; // .data defaults of DAT_1017d75c / DAT_1017d758.
    if (plnt36 != 0 || plnt40 != 0) {
        end = plnt36;
        start = plnt40;
    }
    start -= 1000;
    return {start, end - start};
}

NativeEllipse native_vfx_ellipse(const NativeHudRect& pane, std::int32_t cx, std::int32_t cy, std::int32_t a,
    std::int32_t b, std::int32_t limit_x, std::int32_t limit_y) {
    NativeEllipse out;
    if (a == 0 || b == 0) { // FUN_1005ee13(pane, cx - a, cy - b, cx + a, cy + b, 0, color).
        out.line = std::array<std::int32_t, 4>{cx - a, cy - b, cx + a, cy + b};
        return out;
    }
    if (limit_x + 1 <= 0 || limit_y + 1 <= 0) return out; // -1
    const auto x0 = std::max(pane.x0, 0), y0 = std::max(pane.y0, 0);
    const auto x1 = std::min(pane.x1, limit_x), y1 = std::min(pane.y1, limit_y);
    if (x1 < x0 || y1 < y0) return out; // -2
    const auto ox = cx + pane.x0, oy = cy + pane.y0;
    const auto plot = [&](std::int32_t x, std::int32_t y) {
        const std::array<std::array<std::int32_t, 2>, 4> p{{{ox + x, oy + y}, {ox + x, oy - y}, {ox - x, oy + y},
            {ox - x, oy - y}}};
        for (const auto& q : p)
            if (q[0] >= x0 && q[0] <= x1 && q[1] >= y0 && q[1] <= y1) out.points.push_back(q);
    };
    // 32-bit unsigned products (mul) and signed tests, as the original.
    using U = std::uint32_t;
    const auto s = [](U v) { return static_cast<std::int32_t>(v); };
    const U a2 = static_cast<U>(a) * static_cast<U>(a), b2 = static_cast<U>(b) * static_cast<U>(b);
    const U ta2 = a2 << 1, tb2 = b2 << 1;
    U px = 0, py = ta2 * static_cast<U>(b), d = (a2 >> 2) + b2 - a2 * static_cast<U>(b);
    std::int32_t x = 0, y = b;
    while (s(px - py) < 0) {
        plot(x, y);
        if (s(d) >= 0) {
            --y;
            py -= ta2;
            d -= py;
        }
        ++x;
        px += tb2;
        d += px + b2;
    }
    const auto t = s(a2 - b2);
    d += static_cast<U>(((t >> 1) + t - s(px) - s(py)) >> 1);
    do {
        plot(x, y);
        if (s(d) < 0) {
            ++x;
            px += tb2;
            d += px;
        }
        --y;
        py -= ta2;
        d -= py - a2;
    } while (y >= 0);
    return out;
}

float native_sort_key(std::uint16_t node_word, std::span<const float> depths) noexcept {
    float key = 0.0f;
    if ((node_word & 2) != 0) {
        float sum = 0.0f;
        for (const auto d : depths) sum = d + sum;
        key = static_cast<float>(static_cast<double>(sum) / static_cast<double>(static_cast<std::int32_t>(depths.size())));
    } else if ((node_word & 4) != 0) {
        key = 3.4e38f; // 0x7f7fc99e
        for (const auto d : depths) if (d < key) key = d;
    } else {
        for (const auto d : depths) if (d > key) key = d;
    }
    if ((node_word & 1) != 0) key = static_cast<float>(static_cast<double>(key) + 268435456.0); // 0x1017b6e0
    return key;
}

namespace {
void queue_sort(std::span<NativeQueueEntry> e, std::ptrdiff_t l, std::ptrdiff_t r) noexcept {
    while (l < r) {
        const float pivot = e[static_cast<std::size_t>(l)].key;
        std::ptrdiff_t i = l, j = r + 1;
        const auto key = [&](std::ptrdiff_t k) { return e[static_cast<std::size_t>(k)].key; };
        for (;;) {
            // The original reads past r when every key exceeds the pivot; j <= r < i then ends
            // the pass whatever it reads.
            do ++i; while (i <= r && key(i) > pivot);
            do --j; while (key(j) < pivot);
            if (j <= i) break;
            std::swap(e[static_cast<std::size_t>(i)], e[static_cast<std::size_t>(j)]);
        }
        std::swap(e[static_cast<std::size_t>(l)], e[static_cast<std::size_t>(j)]);
        if (j - 1 > l) queue_sort(e, l, j - 1);
        l = j + 1;
    }
}
} // namespace

void native_queue_sort(std::span<NativeQueueEntry> entries) noexcept {
    if (entries.size() > 1) queue_sort(entries, 0, static_cast<std::ptrdiff_t>(entries.size()) - 1);
}

void NativeDrawQueue::vertex() noexcept {
    if (high - 0x104 <= low) go = false;
    high -= 0x3c;
}

bool NativeDrawQueue::polygon(std::int32_t item, std::span<const float> depths) {
    low += 0x10; // FUN_10025be0
    if (low + 0xc8 >= high) go = false;
    low += 4 * static_cast<std::int64_t>(depths.size());
    const float key = native_sort_key(node_word, depths);
    if (entries.size() >= kNativeQueueCapacity) {
        go = false;
        return false;
    }
    if (depths.size() > 1) ++multi;
    entries.push_back({item, key});
    return true;
}

std::vector<NativeQueueEntry> native_draw_order(std::span<const std::uint16_t> node_words,
    const std::function<bool(std::size_t, float&)>& cull,
    const std::function<void(std::size_t, float, NativeDrawQueue&)>& walk) {
    NativeDrawQueue q; // FUN_10025b90 resets the arena; DAT_100e4ea8 = 1.
    for (std::size_t n = 0; n < node_words.size(); ++n) {
        float depth = 0.0f;
        if (cull(n, depth)) continue;
        q.node_word = node_words[n];
        if ((node_words[n] & 0x100) == 0) {
            walk(n, depth, q);
            if (!q.go || q.multi >= kNativeQueueMultiLimit) break;
        } else { // Queued whole without a capacity check; +0 keeps its 0x8000.
            q.entries.push_back({~static_cast<std::int32_t>(n), depth});
        }
    }
    // FUN_10029da0: sort, then copy into DAT_10181ea0 while expanding node entries in place.
    auto first = std::move(q.entries);
    native_queue_sort(first);
    q.entries.clear();
    for (const auto& e : first) {
        if (e.item >= 0) {
            q.entries.push_back(e);
        } else if (q.go) {
            const auto start = q.entries.size();
            walk(static_cast<std::size_t>(~e.item), e.key, q);
            if (!q.go) break;
            if (q.entries.size() - start > 1) native_queue_sort(std::span(q.entries).subspan(start));
        }
        if (q.multi >= kNativeQueueMultiLimit) break;
    }
    return std::move(q.entries);
}

void draw_native_radar(NativeHudState& state, const NativeHudLayout& layout, const NativeHudInput& in,
    NativeHudCanvas& canvas, const std::optional<NativeHudRect>& transition) {
    const auto mode = state.radar_layout;
    if (mode != 1 && mode != 2 && mode != 4) return;
    const bool map = mode == 4;
    const auto& l = native_radar_layout(mode);
    const std::int64_t ex = layout.width - 1, ey = layout.height - 1;
    const NativeHudRect full{round16(ex * l.pane[0]), round16(ey * l.pane[1]), round16(ex * l.pane[2]),
        round16(ey * l.pane[3])};
    const NativeHudRect pane = transition.value_or(full);
    const auto w = pane.width(), h = pane.height();
    if (w < 1 || h < 1) return;
    const auto range = state.radar_range[static_cast<std::size_t>(mode)];
    const float vs = canvas.vertical_scale();
    // Camera +0x18 is the main view's normalized focal (FUN_10001000 keeps it).
    const double half_width = std::floor(layout.width * 0.5);
    const auto focal = static_cast<float>(half_width > 0.0 ? canvas.focal_length() / half_width : 1.0);
    // FUN_100032b0: yaw +0x60 for layouts 1/2 (heading up), 0 for the map (north up).
    const auto camera = native_ortho_camera(in.radar_origin, range, map ? 0.0f : in.heading, w, h, vs, focal,
        in.map_ramp_start);
    const std::int32_t cx = w >> 1, cy = h >> 1;
    NativeHudView view{map ? NativeHudView::Kind::Map : NativeHudView::Kind::Radar, camera.eye, camera.yaw, 90.0f,
        0.0f, focal, 0, false, static_cast<float>(range), camera};
    // FUN_100032b0 sets up the orthographic camera for every layout (FUN_10001000) but
    // draws world geometry only on the map (0x100033de: layout 4 -> FUN_10001180(0), no
    // clear). Radar layouts 1/2 show only the cone, blips and labels.
    if (map) {
        canvas.fill(pane, kNativeMapBackground); // FUN_1005ff51 with DAT_10182728.
        canvas.view(view, pane);
    }
    const auto put = [&](std::int32_t base, const std::array<std::int32_t, 2>& p) {
        canvas.shape(base + layout.resolution, pane.x0 + p[0], pane.y0 + p[1], pane);
    };
    const auto line = [&](std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1, std::uint8_t c) {
        canvas.line(pane.x0 + x0, pane.y0 + y0, pane.x0 + x1, pane.y0 + y1, c, pane);
    };
    // FUN_100039d0: the view cone at the torso twist (map: heading + twist) from the pane
    // center, half angle FUN_1002f180(1, camera +0x18), to the [0x22] end points
    // (FUN_100079f0 ellipse, FUN_10007490 rectangle), color table[11]. The map skips it
    // when player +0x14 & 0x16.
    if (!map || (in.player_flags & 0x16) == 0) {
        const auto angle = map ? static_cast<float>(static_cast<long double>(in.heading) + in.torso_twist) : in.torso_twist;
        const auto twist = static_cast<float>(std::fmod(std::fmod(static_cast<long double>(angle), 360.0L) + 360.0L, 360.0L));
        const float half = native_heading_degrees(1.0f, focal);
        const auto base = static_cast<float>(90.0L - twist);
        for (const auto a : {static_cast<float>(static_cast<long double>(base) - half),
                 static_cast<float>(static_cast<long double>(base) + half)}) {
            const auto e = map ? native_rect_cone(pane, a, vs) : native_ellipse_cone(pane, a, vs);
            line(half_extent(pane.x0, pane.x1), half_extent(pane.y0, pane.y1), e[0], e[1], 1);
        }
    }
    // FUN_100034c0 shape table 0x1017e0e8 / 0x1017e198 (identical for all layouts).
    constexpr std::array<std::int32_t, 21> shapes{178, 178, 178, 127, 124, 130, 151, 148, 154, 160, 157, 163,
        136, 139, 136, 166, 142, 166, 172, 169, 175};
    // FUN_100014b0 visibility, then [0x20] FUN_10007870 for layouts 1/2 (the map has none).
    const auto project = [&](const math::Vec3& world, bool& shown) {
        const auto p = camera.project(world, shown);
        shown = shown && (map || inside_ellipse(pane, p, vs));
        return p;
    };
    for (const auto& nav : in.radar_navs) { // FUN_100038a0
        bool shown = false;
        const auto p = project(nav.position, shown);
        if (shown) put(nav.designated ? shapes[13] : shapes[12], p);
    }
    if (!map) { // FUN_100034c0 skips the center marker and FUN_100035f0 on the map.
        put(shapes[0], {cx, cy});
        for (const auto& contact : in.radar_contacts) { // FUN_10003560 per contact.
            bool shown = false;
            const auto p = project(contact.position, shown);
            if (shown) put(shapes[3 + static_cast<std::size_t>(std::clamp(contact.alliance, 0, 2))], p);
        }
    }
    // FUN_100036f0: the current target, clamped by [0x21] (FUN_100078f0 ellipse, FUN_100073e0
    // rectangle) when off the radar.
    const auto code = in.target;
    if (code != 0 && (code & 0x1000) == 0) {
        const auto kind = code & 0xf00;
        bool shown = false;
        const auto p = project(in.target_position, shown);
        std::int32_t row = -1, column = 0;
        if (kind == 0x100) {
            row = 5;
            column = shown && in.target_nav_designated ? 1 : 0;
        } else if (kind == 0x200) {
            row = in.target_sensor_visible ? 2 : 3;
            column = std::clamp(in.target_alliance, 0, 2);
        } else if (kind == 0x400) {
            row = 2 + ((in.target_flags & 0x1400) == 0 ? 1 : 0);
            column = std::clamp(in.target_alliance, 0, 2);
        }
        if (row >= 0) {
            if (!shown) row = 6;
            const auto shape = shapes[static_cast<std::size_t>(row * 3 + column)];
            put(shape, shown ? p : map ? native_rect_edge(pane, p) : native_ellipse_edge(pane, p, vs));
        }
    }
    // [0x1f] FUN_10007800: FUN_1006003a ellipse at (w >> 1, h >> 1), radii w/2-1 and
    // ftol((w/2-1) * +0x44), color table[12] (null for the map).
    if (!map) {
        const auto rx = w / 2 - 1, ry = ftol_ld(static_cast<long double>(rx) * vs);
        const auto e = native_vfx_ellipse(pane, cx, cy, rx, ry, layout.width - 1, layout.height - 1);
        if (e.line) line((*e.line)[0], (*e.line)[1], (*e.line)[2], (*e.line)[3], 2);
        for (const auto& p : e.points) canvas.pixel(p[0], p[1], 2, pane);
    }
    // FUN_10003ae0 only while DAT_10178afc is 4 (FUN_10003070) and, on the map, DAT_1017d740
    // (the FUN_10004280 glitch phase) is below 2. Offsets were scaled by FUN_10002ee0 against
    // the layout's own pane and stay fixed during a transition.
    if (state.radar_power != 4 || (map && state.map_glitch >= 2)) return;
    const auto half = range / 2;
    const bool km = static_cast<float>(half) >= 100000.0f;
    const auto value = static_cast<double>(static_cast<float>(half) * (km ? 1.0e-5f : 0.01f));
    const std::string prefix(l.prefix);
    char label[48];
    std::snprintf(label, sizeof(label), "%s%3.1lf%s", prefix.c_str(), value, km ? "km" : "m");
    const auto at = native_pane_fraction(full, l.label[0], l.label[1]);
    canvas.text(pane.x0 + at[0], pane.y0 + at[1], label, 0x0e, pane);
    if (map) { // "%s%3.1lf" with "Bearing: " (0x1017e0d0) and the wrapped heading +0x60.
        const auto bearing = static_cast<float>(std::fmod(std::fmod(static_cast<double>(in.heading), 360.0) + 360.0, 360.0));
        std::snprintf(label, sizeof(label), "Bearing: %3.1lf", static_cast<double>(bearing));
        const auto b = native_pane_fraction(full, l.bearing_label[0], l.bearing_label[1]);
        canvas.text(pane.x0 + b[0], pane.y0 + b[1], label, 0x0e, pane);
    }
}

std::vector<NativeHudAnimationRecord> native_hud_animation_records(std::span<const std::uint8_t> bwd) {
    std::vector<NativeHudAnimationRecord> out;
    const auto word = [](std::span<const std::uint8_t> b, std::size_t o) {
        return static_cast<std::int16_t>(b[o] | b[o + 1] << 8);
    };
    for (const auto& chunk : parse_bwd(bwd)) {
        if (chunk.tag != "ANM2" || chunk.payload.size() < 8) continue;
        out.push_back({word(chunk.payload, 0), word(chunk.payload, 2), word(chunk.payload, 4), word(chunk.payload, 6)});
    }
    return out;
}

std::int32_t native_hud_add_animation(NativeHudState& state, const NativeHudAnimationRecord& r) noexcept {
    if (state.animation_count >= 7 || r.kind != 1 || r.shape < 1) return -1;
    auto& slot = state.animations[static_cast<std::size_t>(state.animation_count)];
    slot = NativeHudAnimation{};
    slot->flags = r.flags;
    slot->period = r.period;
    slot->shape = r.shape;
    return state.animation_count++;
}

std::optional<std::int32_t> native_hud_animation_frame(std::optional<NativeHudAnimation>& slot, std::int64_t now,
    std::int32_t frames) noexcept {
    if (!slot || slot->state == 1) return std::nullopt;
    auto& a = *slot;
    if (a.frames == 0) { // +0x18 shape load; a missing shape frees the record (FUN_100021d0).
        if (frames <= 0) {
            slot.reset();
            return std::nullopt;
        }
        a.frames = frames;
    }
    if (a.state == 0) a.state = 2;
    std::int64_t frame = 0;
    if (a.start == 0) a.start = now;
    else frame = std::max<std::int64_t>(0, (now - a.start) / std::max(a.period, 1)); // Period 0 would fault.
    if ((a.flags & 1) == 0) frame = (frame % a.frames) & 0xffff;
    else if (frame >= a.frames) {
        if ((a.flags & 2) != 0) {
            frame = a.frames - 1;
            a.state = 3;
        } else {
            a.state = 1;
        }
    }
    if (a.state != 1) return static_cast<std::int32_t>(frame);
    if ((a.flags & 8) != 0) slot.reset();
    return std::nullopt;
}

void native_hud_damage_instrument(NativeHudState& state, std::int32_t instrument) noexcept {
    if (instrument < 0 || instrument >= static_cast<std::int32_t>(kNativeInstrumentCount)) return;
    auto& level = state.instrument_damage[static_cast<std::size_t>(instrument)];
    level = static_cast<std::int16_t>(level + 1); // movsx, inc, then +0x6c stores the word.
}

void native_hud_reset_damage(NativeHudState& state) noexcept {
    state.instrument_damage.fill(0);
}

std::string native_objective_clock(std::int32_t ticks) {
    const auto hours = ticks / 651600;                     // 3600 * 181
    const auto minutes = (ticks - hours * 651600) / 10860; // 60 * 181
    const auto rest = ticks - 10860 * (hours * 60 + minutes);
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%2.2d:%2.2d:%05.2f", hours, minutes,
        static_cast<double>(rest) * 0.0055248618784530384); // 0x1017b2f0
    return buffer;
}

std::string native_objective_time(std::int32_t seconds) {
    const auto hours = seconds / 3600;
    const auto minutes = (seconds - hours * 3600) / 60;
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%2.2d:%2.2d:%2.2d", hours, minutes, seconds - 60 * (hours * 60 + minutes));
    return buffer;
}
namespace {

// FUN_10004280: the damaged map (instrument 0 level != 0, layout 4). Unless overlay 4 (the
// in-game menu) is active, it waits RNG(543) ticks, then for RNG(543) more ticks turns the
// HUD off (DAT_101814a0) and draws the map into the layout-4 transition rect run in reverse
// (B -> A) with a random elapsed time RNG(543 - DAT_1017ef9c - 1) every frame
// (FUN_10004140(1, ..., 1)), which also moves the main view pane (DAT_10178af0).
// DAT_10178b78, the other "draw normally" flag, is only ever cleared, so it is not kept.
void draw_map_glitch(NativeHudState& s, const NativeHudLayout& layout, const NativeHudInput& in,
    NativeHudCanvas& canvas, NativeRandomSequence* random) {
    if (in.main_menu_open || !random) { // Without the shared stream nothing can be drawn from it.
        draw_native_radar(s, layout, in, canvas);
        return;
    }
    if (s.map_glitch == 0) {
        s.map_glitch = 1;
        s.map_glitch_start = random->next(kNativeMapTransitionTicks) + in.now;
    }
    if (s.map_glitch == 1) {
        if (in.now < s.map_glitch_start) {
            draw_native_radar(s, layout, in, canvas);
            return;
        }
        s.map_glitch = 2;
        s.map_glitch_end = random->next(kNativeMapTransitionTicks) + in.now;
        s.map_transition.reset();
    }
    if (s.map_glitch != 2) return;
    s.hud = false;
    // FUN_1003b6f0 faults on a non-positive bound; frames of 542 ticks or more draw elapsed 0 instead.
    const auto bound = kNativeMapTransitionTicks - in.elapsed_ticks - 1;
    s.map_transition.elapsed = bound > 0 ? static_cast<std::int32_t>(random->next(static_cast<std::uint32_t>(bound))) : 0;
    const auto rects = native_map_transition_rects(layout.width, layout.height, canvas.vertical_scale());
    const auto r = s.map_transition.step(true, false, kNativeMapTransitionTicks, rects[0], rects[1], in.elapsed_ticks)
        .value_or(rects[0]); // FUN_10004140 with param_4 falls back to data +4 (A) in reverse.
    draw_native_radar(s, layout, in, canvas, r);
    s.view_shrunk = true;
    s.present_rect = r;
    if (in.now > s.map_glitch_end) s.map_glitch = 0;
}

// FUN_10003290 after FUN_100030b0: FUN_100032b0, or FUN_100043a0 when instrument 0 is
// damaged: FUN_10004280 for the map, the static animation for layouts 1/2. That animation
// is -1 in both shipped layouts, so the original makes no RNG draw there.
void draw_radar_main(NativeHudState& state, const NativeHudLayout& layout, const NativeHudInput& in,
    NativeHudCanvas& canvas, NativeRandomSequence* random) {
    const auto mode = state.radar_layout;
    const auto level = state.instrument_damage[kInstrumentPanel];
    if (level != 0 && mode == 4) {
        draw_map_glitch(state, layout, in, canvas, random);
        return;
    }
    draw_native_radar(state, layout, in, canvas);
    const auto& l = native_radar_layout(mode);
    if (level != 0 && mode >= 1 && mode <= 2 && l.static_animation >= 0) {
        if (level == 1 && random) state.radar_static = random->next(10) < (state.radar_static ? 7u : 3u);
        else if (level == 2) state.radar_static = true;
        if (state.radar_static) {
            const std::int64_t ex = layout.width - 1, ey = layout.height - 1;
            const NativeHudRect pane{round16(ex * l.pane[0]), round16(ey * l.pane[1]),
                round16(ex * l.pane[2]), round16(ey * l.pane[3])};
            draw_animation(Context{state, layout, in, canvas, random}, pane, l.static_animation);
        }
    }
}

// FUN_100041f0 (power-up, DAT_10178afc 1, A -> B) and FUN_10004460 (power-down, 3,
// B -> A): FUN_10004140 draws the radar into the FUN_10001700 rect while the
// 181-tick transition runs. After a power-up the radar draws normally (FUN_10003290);
// after a power-down nothing is drawn.
void radar_power_transition(NativeHudState& s, const NativeHudLayout& layout, const NativeHudInput& in,
    NativeHudCanvas& canvas, bool down, bool forced, NativeRandomSequence* random) {
    if (s.radar_layout >= 3) {
        if (s.radar_layout == 4 && s.radar_request < 3) native_radar_update(s, forced);
        return;
    }
    native_radar_update(s, forced);
    if (s.radar_layout >= 3 || s.radar_layout == 0) return;
    s.radar_power_previous = s.radar_power;
    s.radar_power = down ? 3 : 1;
    if (s.radar_power_previous != s.radar_power) s.radar_transition.reset();
    const auto& l = native_radar_layout(s.radar_layout);
    const std::int64_t ex = layout.width - 1, ey = layout.height - 1;
    const NativeHudRect pane{round16(ex * l.pane[0]), round16(ey * l.pane[1]), round16(ex * l.pane[2]),
        round16(ey * l.pane[3])};
    const auto rects = native_panel_transition_rects(pane);
    const auto r = s.radar_transition.step(down, false, kNativePanelTransitionTicks, rects[0], rects[1],
        in.elapsed_ticks);
    if (r) {
        draw_native_radar(s, layout, in, canvas, r);
    } else if (!down) {
        native_radar_update(s, forced);
        draw_radar_main(s, layout, in, canvas, random);
    }
}

void draw_hud_frame(NativeHudState& state, const NativeHudLayout& layout, const NativeHudInput& in,
    const NativeHudPaperdoll& paperdoll, NativeHudCanvas& canvas, bool panels, NativeRandomSequence* random) {
    const Context c{state, layout, in, canvas, random};
    if (state.largest_armor <= 0.0f)
        for (const auto& z : in.zone_initial) state.largest_armor = std::max(state.largest_armor, z[0]);
    // FUN_100030b0 leaves the map when DAT_101808e8 is set or player +0x14 & 6.
    const bool forced = state.death_view || (in.player_flags & 6) != 0;
    // While the map is the main view (DAT_1018253c = FUN_10003290) it replaces the 3D
    // view before the instruments, whatever the power state or TOGGLE_HUD.
    if (panels && state.map_view) {
        native_radar_update(state, forced);
        draw_radar_main(state, layout, in, canvas, random);
    }
    // FUN_1001e610 first calls instrument 16's +0x7c (DAT_10112500) in every power state
    // but 2, ahead of the TOGGLE_HUD and power-state 4/5 tests.
    if (in.power_state != 2 && layout.visible[kInstrumentMultiplayer]) draw_multiplayer(c);
    // FUN_1001e610: power state 2 runs every +0x7c callback; 4 and 5 draw nothing.
    // Power state 1 runs +0x78 (instruments 2, 13 and the weapon rows) and 0/3 run +0x80
    // (2 and 13).
    // FUN_1001e610 skips every instrument when DAT_101814a0 (TOGGLE_HUD) is clear.
    if (in.power_state == 4 || in.power_state == 5 || !state.hud) return;
    const auto shown = [&](std::size_t i) { return layout.visible[i]; };
    if (in.power_state != 2) {
        const bool up = in.power_state == 1;
        if (panels) radar_power_transition(state, layout, in, canvas, !up, forced, random);
        // FUN_10012000/LAB_100120d0 (camera modes 3..5) and FUN_10021a00/FUN_10021ac0
        // (target modes 1..2): FUN_100017e0 opens x then y on power-up and closes y then
        // x on power-down. Instrument +0x3c keeps the power state of the last call.
        const auto animate = [&](std::size_t i, NativePanelTransition& t, std::int32_t& last, auto&& draw) {
            if (up ? last != 1 : last != 0 && last != 3 && last != 4) t.reset();
            const auto rects = native_panel_transition_rects(layout.panes[i]);
            const auto r = t.step(!up, true, kNativePanelTransitionTicks, rects[0], rects[1], in.elapsed_ticks);
            if (r) {
                NativeHudLayout moved = layout;
                moved.panes[i] = *r;
                draw(Context{state, moved, in, canvas, random});
            } else if (up) {
                draw(c);
            }
            last = in.power_state;
        };
        if (shown(kInstrumentDamage) && state.damage_mode >= 3)
            animate(kInstrumentDamage, state.damage_transition, state.damage_power,
                [&](const Context& cc) { draw_damage_display(cc, paperdoll); });
        // The weapon instruments' +0x78 (FUN_1001ec70, installed beside FUN_1001eaf0 at
        // 0x1001e02d): while powering up, each weapon's name alone (+0x10, no ammo, no
        // selection box) in the standing colour 0x0e, once the row's start tick +0x08 is
        // below DAT_1017ef94. They have no +0x80.
        if (up)
            for (std::size_t i = kInstrumentWeaponFirst; i < kInstrumentWeaponFirst + 10; ++i) {
                if (!shown(i) || kStartTicks[i] >= in.now) continue;
                const auto slot = i < 8 ? 2 * (i - 3) : 2 * (i - 8) + 1;
                const auto& w = in.weapons[slot];
                if (w.catalog >= 0) c.origin_text(i, std::string(native_weapon_hud_tag(w.catalog)), 0x0e);
            }
        if (shown(kInstrumentTargetView) && state.target_view_mode != 0)
            animate(kInstrumentTargetView, state.target_transition, state.target_power,
                [&](const Context& cc) { draw_target_view(cc); });
        return;
    }
    // FUN_10003070 draws the radar before the instruments.
    if (panels) {
        state.radar_power_previous = state.radar_power;
        state.radar_power = 4;
        if (state.radar_layout < 3) {
            native_radar_update(state, forced);
            draw_radar_main(state, layout, in, canvas, random);
        } else if (state.radar_layout == 4 && state.radar_request < 3) {
            native_radar_update(state, forced);
        }
    }
    if (shown(kInstrumentDamage)) draw_damage_display(c, paperdoll);
    for (std::size_t i = kInstrumentWeaponFirst; i < kInstrumentWeaponFirst + 10; ++i)
        if (shown(i)) draw_weapon(c, i);
    if (shown(kInstrumentTargetView)) draw_target_view(c);
    if (shown(kInstrumentTargetText)) draw_target_text(c);
    if (shown(kInstrumentObjectives)) draw_objectives(c);
    if (shown(kInstrumentMultiplayer)) draw_multiplayer(c);
    if (shown(kInstrumentAutopilot) && (in.autopilot == 1 || in.autopilot == 2))
        c.origin_text(kInstrumentAutopilot, "AUTOPILOT", 0x0e);
    const auto geometry = gauge_geometry(layout);
    if (shown(kInstrumentSpeed)) draw_speed(c, geometry);
    if (shown(kInstrumentMasc) && in.masc) c.origin_text(kInstrumentMasc, "MASC", 0x0e);
    if (shown(kInstrumentHeat)) draw_heat(c, geometry);
    if (shown(kInstrumentHeatRate)) draw_heat_rate(c, geometry);
    if (shown(kInstrumentJets)) draw_jets(c, geometry);
    // FUN_100186f0: DAT_1018034c while networked, not in a net view and not destroyed (DAT_101808e8).
    if (shown(kInstrumentKills) && state.network && in.net_view == 0 && !state.death_view)
        c.origin_text(kInstrumentKills, format_int("Kills: %i", in.kills), 0x0e);
    // FUN_10022500 (FUN_10022760 metrics: compass and tape shapes).
    const auto& compass = c.pane(kInstrumentCompass);
    const auto center = native_pane_fraction(compass, 32768, 26214);
    const float ppd = static_cast<float>(c.size(0x1c)[0]) * 0.0027777778f;
    const auto marker = c.size(0x16);
    const auto origin = canvas.shape_origin_y(c.id(0x16));
    if (state.hud_compass) {
        draw_compass(c, center, ppd, origin);
        draw_bearing(c, center, ppd, origin, marker[1] - origin);
    }
    if (in.cockpit_camera && state.hud_reticle) draw_reticle(c);
    if (state.hud_target) draw_target_box(c);
    if (state.hud_altitude) draw_altitude(c);
}

} // namespace

void draw_native_hud(NativeHudState& state, const NativeHudLayout& layout, const NativeHudInput& in,
    const NativeHudPaperdoll& paperdoll, NativeHudCanvas& canvas, bool panels, NativeRandomSequence* random) {
    state.present_rect.reset();
    draw_hud_frame(state, layout, in, paperdoll, canvas, panels, random);
    // FUN_10004a20 after the frame: a FUN_10004140 view-pane change presents only that rect
    // (DAT_1017d2e4 +0x20), restores DAT_10178ad0 from DAT_10070010 and DAT_101814a0 from
    // DAT_1017d74c.
    if (state.view_shrunk) {
        state.hud = state.map_saved_hud;
        state.view_shrunk = false;
    }
}

} // namespace mech2
