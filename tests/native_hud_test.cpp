#include "mech2/native_hud.hpp"

#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

using namespace mech2;

namespace {

void check(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}

struct Recorder final : NativeHudCanvas {
    struct Text { std::int32_t x, y; std::string s; std::uint8_t color; };
    struct Line { std::int32_t x0, y0, x1, y1; std::uint8_t color; };
    struct Shape { std::int32_t id, x, y, recolor; };
    std::vector<Text> texts;
    std::vector<Line> lines;
    std::vector<Shape> shapes;
    void shape(std::int32_t id, std::int32_t x, std::int32_t y, const NativeHudRect&, std::int32_t recolor) override {
        shapes.push_back({id, x, y, recolor});
    }
    void text(std::int32_t x, std::int32_t y, std::string_view s, std::uint8_t color, const NativeHudRect&) override {
        texts.push_back({x, y, std::string(s), color});
    }
    void line(std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1, std::uint8_t color,
        const NativeHudRect&) override {
        lines.push_back({x0, y0, x1, y1, color});
    }
    std::int32_t font_height() const override { return 7; }
    std::int32_t char_width(char) const override { return 6; }
    std::optional<std::array<std::int32_t, 2>> shape_size(std::int32_t) const override {
        return std::array<std::int32_t, 2>{10, 10};
    }
    std::int32_t shape_origin_y(std::int32_t) const override { return 2; }
    NativeHudProjection project(const math::Vec3& p) const override { return {p.x, p.y, p.z, p.z > 0.0f}; }
    float focal_length() const override { return 160.0f; }
    std::int32_t viewport_width() const override { return 320; }
    void fill(const NativeHudRect&, std::uint8_t) override {}
    const Text* find(const std::string& s) const {
        for (const auto& t : texts) if (t.s == s) return &t;
        return nullptr;
    }
};

CockpitLayout shipped_cpit() {
    // MW2MECH.CPI instrument records (x, y, width, height).
    CockpitLayout cpit;
    cpit.instruments = {{{13, 10, 67, 50}, {260, 145, 52, 52}, {258, 145, 52, 34},
        {214, 15, 52, 8}, {214, 25, 52, 8}, {214, 35, 52, 8}, {214, 45, 52, 8}, {214, 55, 52, 8},
        {268, 15, 52, 8}, {268, 25, 52, 8}, {268, 35, 52, 8}, {268, 45, 52, 8}, {268, 55, 52, 8},
        {10, 145, 52, 34}, {10, 183, 100, 17}}};
    return cpit;
}

void layout_scaling() {
    // FUN_10006ac0 + FUN_10006790 are an identity at 320x200.
    for (const auto& r : native_instrument_defaults())
        check(native_scale_rect(r, 320, 200) == r, "320x200 scaling is the identity");
    check(native_scale_rect({275, 130, 317, 195}, 640, 480).x0 == 551, "x0 275 -> 551 at 640x480");
    check(native_hud_resolution(320, 200) == 0 && native_hud_resolution(640, 480) == 1 &&
          native_hud_resolution(1024, 768) == 2, "FUN_100023b0 resolution entries");
    const auto cpit = shipped_cpit();
    const auto layout = native_hud_layout(&cpit, 320, 200);
    check(layout.panes[kInstrumentDamage] == NativeHudRect{258, 145, 309, 178}, "CPIT overrides instrument 2");
    check(layout.panes[kInstrumentSpeed] == NativeHudRect{275, 130, 317, 195}, "instrument 18 keeps its default");
    check(layout.text[3][0] == 4 && layout.text[3][1] == 1, "weapon text origin 4588/8520 of the pane");
    check(!layout.visible[kInstrumentHidden] && !layout.visible[kInstrumentTargetView] &&
          layout.visible[kInstrumentDamage], "instrument 1 hidden; 13 needs config +9");
    check(native_hud_layout(&cpit, 320, 200, true).visible[kInstrumentTargetView], "config +9 shows instrument 13");
    std::cout << "[PASS] FUN_1001e3c0/FUN_1001e330 instrument layout\n";
}

void commands() {
    NativeHudState s;
    check(s.damage_mode == 1 && s.target_view_mode == 1 && s.hud, "initial MFD modes");
    for (int expected : {2, 3, 4, 5, 1}) {
        native_hud_command(s, CommandId::MfdCycle);
        check(s.damage_mode == expected, "MFD_CYCLE wraps 5 -> 1");
    }
    native_hud_command(s, CommandId::ToggleHtal);
    check(s.damage_mode == 2, "TOGGLE_HTAL selects mode 2");
    native_hud_command(s, CommandId::ToggleHtal);
    check(s.damage_mode == 0, "TOGGLE_HTAL again clears it");
    native_hud_command(s, CommandId::ToggleRearView);
    native_hud_command(s, CommandId::ToggleDamageDisplay);
    check(s.damage_mode == 1, "TOGGLE_DAMAGE_DISPLAY from another mode selects 1");
    native_hud_command(s, CommandId::ToggleDamageDisplay);
    check(s.damage_mode == 0, "TOGGLE_DAMAGE_DISPLAY from 1 clears");
    for (int expected : {2, 0, 1}) {
        native_hud_command(s, CommandId::ToggleTargetDisplay);
        check(s.target_view_mode == expected, "TOGGLE_TARGET_DISPLAY cycles 0..2");
    }
    native_hud_command(s, CommandId::ToggleHud);
    check(!s.hud, "TOGGLE_HUD");
    NativeHudFilter f{0, 0, 1};
    check(f.step(10) == 5 && f.step(10) == 7, "FUN_1003a500 halves the remaining distance");
    std::cout << "[PASS] FUN_10036440 MFD commands and FUN_1003a500 filter\n";
}

void instruments() {
    const auto cpit = shipped_cpit();
    const auto layout = native_hud_layout(&cpit, 320, 200);
    NativeHudState state;
    state.damage_mode = 0;
    NativeHudInput in;
    in.weapons[0] = {0, 1, 1, 12};  // LRM20 ready in group 1 -> 0xfe.
    in.weapons[1] = {23, 0, 0, -1}; // MLASER cooling -> 0x0b, no count.
    in.weapons[2] = {21, -1, 0, -1}; // destroyed PPC -> 8.
    in.selected = 0;
    in.heat = 50.0f;
    in.jump_fuel = -1;
    in.target = 0x205;
    in.target_name = "Kit Fox";
    in.target_alliance = 1;
    in.target_distance = 123456.0f;
    Recorder r;
    draw_native_hud(state, layout, in, {}, r);
    const auto* lrm = r.find("LRM20 12");
    check(lrm && lrm->x == 218 && lrm->y == 16 && lrm->color == 0xfe, "slot 0 on instrument 3, group 1 color");
    const auto* ml = r.find("MLASER");
    check(ml && ml->x == 272 && ml->y == 16 && ml->color == 0x0b, "slot 1 on instrument 8, cooling color");
    const auto* ppc = r.find("PPC");
    check(ppc && ppc->y == 26 && ppc->color == 8, "slot 2 on instrument 4, destroyed color");
    bool outline = false;
    for (const auto& l : r.lines) outline |= l.x0 == 214 && l.y0 == 15 && l.x1 == 265 && l.y1 == 15 && l.color == 0xfe;
    check(outline, "the selected weapon's pane is outlined");
    const auto* name = r.find("Kit Fox");
    check(name && name->x == 10 && name->y == 183 && name->color == 10, "target label colored by alliance");
    const auto* range = r.find("1.23k");
    check(range && range->x == 11 && range->y == 190, "range on the paragraph's second line");
    // Heat 50 at width 54: filter 0 -> 13; caps of 13 in color 3 around a 28-pixel middle.
    std::vector<Recorder::Line> heat;
    for (const auto& l : r.lines) if (l.y0 >= 178 && l.y0 <= 181 && l.x0 >= 110 && l.x1 <= 170) heat.push_back(l);
    check(heat.size() == 12, "three 4-row heat segments");
    check(heat[0].x0 == 110 && heat[0].x1 == 123 && heat[0].color == 2 && heat[1].color == 3 &&
          heat[3].color == 1, "row shading color-1, color, color-1, color-2");
    check(heat[4].x0 == 124 && heat[4].x1 == 152 && heat[5].color == 7, "middle segment color 7");
    check(r.find("Heat") && r.find("dH/dT") && !r.find("Jets"), "gauge labels; no jets without fuel");
    const auto* speed = r.find("0 kph");
    check(speed && speed->x == 275 && speed->y == 188, "speed text at 58982/65536 of instrument 18");
    std::cout << "[PASS] FUN_1001eaf0 weapons, FUN_10021110 target text, gauges\n";
}

void radar() {
    NativeHudState s;
    check(s.radar_layout == 1 && s.radar_range[1] == 200000, "FUN_10003010 starts on layout 1 at 200000");
    native_hud_command(s, CommandId::RadarZoomIn);
    check(s.radar_range[1] == 100000, "zoom in halves");
    native_hud_command(s, CommandId::RadarZoomIn);
    native_hud_command(s, CommandId::RadarZoomIn);
    check(s.radar_range[1] == 400000, "below the 50000 minimum wraps to the maximum");
    native_hud_command(s, CommandId::RadarZoomOut);
    check(s.radar_range[1] == 50000, "above the maximum wraps to the minimum");
    native_hud_command(s, CommandId::RadarResetZoom);
    check(s.radar_range[1] == 200000, "reset zoom");
    for (int expected : {2, 0, 1}) {
        native_hud_command(s, CommandId::NextRadarMode);
        check(s.radar_layout == expected, "NEXT_RADAR_MODE cycles layouts 0..2");
    }
    const auto layout = native_hud_layout(nullptr, 320, 200);
    NativeHudInput in;
    in.radar_contacts.push_back({{0.0f, 0.0f, 20000.0f}, 1}); // 20000 ahead -> 77 px * 0.2 above center.
    in.target = 0x1000;
    Recorder r;
    draw_native_radar(s, layout, in, r);
    // Layout 1 pane: round16(319*1311)=6, round16(199*1311)=4, x1 83, y1 68 -> 78 x 65.
    const auto* label = r.find("R: 1.0km");
    check(label && label->x == 6 && label->y == 4 + 3, "range label at 2621/65536 of the pane height");
    bool center = false, enemy = false;
    for (const auto& sh : r.shapes) {
        center |= sh.id == 178 && sh.x == 6 + 39 && sh.y == 4 + 32;
        enemy |= sh.id == 124 && sh.x == 6 + 39 && sh.y == 4 + 32 - 7;
    }
    check(center, "player marker (SHP 178) at the pane center");
    check(enemy, "enemy contact (SHP 124) projected heading-up at range/width scale");
    std::cout << "[PASS] FUN_100032b0 radar layout, zoom and blips\n";
}

} // namespace

int main() {
    layout_scaling();
    commands();
    instruments();
    radar();
    return 0;
}
