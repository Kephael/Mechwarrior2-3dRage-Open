#include "mech2/native_hud.hpp"

#include <algorithm>

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>
#include <utility>
#include <array>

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
    struct Frame { std::int32_t id, frame, x, y; };
    std::vector<Text> texts;
    std::vector<Frame> frames;
    std::vector<Line> lines;
    std::vector<Shape> shapes;
    struct Fill { NativeHudRect pane; std::uint8_t color; };
    struct View { NativeHudView::Kind kind; NativeHudRect pane; float eye_y; bool enhanced{}; float yaw{}, pitch{}, roll{}; };
    std::vector<Fill> fills;
    std::vector<View> views;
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
    void fill(const NativeHudRect& p, std::uint8_t c) override { fills.push_back({p, c}); }
    bool view(const NativeHudView& v, const NativeHudRect& p) override {
        views.push_back({v.kind, p, v.eye.y, v.enhanced, v.yaw, v.pitch, v.roll});
        return true;
    }
    std::int32_t shape_frames(std::int32_t id) const override { return id == 181 ? 4 : 1; }
    void shape_frame(std::int32_t id, std::int32_t frame, std::int32_t x, std::int32_t y, const NativeHudRect&) override {
        frames.push_back({id, frame, x, y});
    }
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
    // 0x10021392: an unidentified installation shows the mission's HTXT text.
    NativeHudState unknown_state;
    unknown_state.damage_mode = 0;
    NativeHudInput unidentified = in;
    unidentified.target = 0x403;
    unidentified.target_flags = 0x100;
    unidentified.unknown_object_label = "Empty";
    Recorder u;
    draw_native_hud(unknown_state, layout, unidentified, {}, u);
    check(u.find("Empty") && !u.find("Kit Fox"), "HTXT labels an unidentified installation");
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
    // 0x10018867 measures +0xf4 with FUN_1002f390, not sqrt: the Mad Dog at full throttle
    // (8.24 units/tick) reads 80 kph along an axis and 71 kph heading 315 degrees, as the
    // original showed on AMY_SCN1.
    check(native_speed_readout({0.0f, 0.0f, 8.24f}, false) == 80, "an axis heading reads the full length");
    check(native_speed_readout({-5.827f, 0.0f, 5.827f}, false) == 71, "a diagonal reads FUN_1002f390's length");
    check(native_speed_readout({0.0f, 0.0f, -8.24f}, true) == -80, "negated while +0x2c is negative");
    NativeHudState moving_state;
    moving_state.damage_mode = 0;
    NativeHudInput moving = in;
    moving.velocity = {-5.827f, 0.0f, 5.827f};
    Recorder m;
    draw_native_hud(moving_state, layout, moving, {}, m);
    const auto* diagonal = m.find("71 kph");
    check(diagonal && diagonal->color == 0x0e, "the drawn readout uses the same length");
    std::cout << "[PASS] FUN_1001eaf0 weapons, FUN_10021110 target text, gauges\n";
}

void radar() {
    NativeHudState s;
    check(s.radar_layout == 0 && s.radar_request == 1 && s.radar_range[1] == 200000,
        "FUN_10003010 starts on layout 0 with layout 1 requested, range 200000");
    check(native_radar_update(s) && s.radar_layout == 1 && s.radar_previous == 0 && !native_radar_update(s),
        "FUN_100030b0 applies the request once");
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
        check(s.radar_request == expected && s.radar_layout != expected, "FUN_10003c40 only requests");
        native_radar_update(s);
        check(s.radar_layout == expected, "NEXT_RADAR_MODE cycles layouts 0..2");
    }
    const auto layout = native_hud_layout(nullptr, 320, 200);
    NativeHudInput in;
    in.radar_contacts.push_back({{0.0f, 0.0f, 20000.0f}, 1}); // 20000 ahead -> 77 px * 0.2 above center.
    in.target = 0x1000;
    s.radar_power = 4; // DAT_10178afc after FUN_10003070.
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
    check(r.views.empty(), "radar layouts 1/2 draw no world geometry (0x100033de: map only)");
    check(enemy, "enemy contact (SHP 124) projected heading-up at range/width scale");
    // FUN_10007800 ring: FUN_1006003a at (39, 32) with radii 38 and ftol(38 * 1.0), color 2,
    // one pixel per point. Rows 74 and -6 fall outside the pane (4..68).
    std::size_t ring = 0;
    bool left = false, right = false, outside = false;
    for (const auto& l : r.lines) {
        if (l.color != 2 || l.x0 != l.x1 || l.y0 != l.y1) continue;
        ++ring;
        left |= l.x0 == 6 + 39 - 38 && l.y0 == 4 + 32;
        right |= l.x0 == 6 + 39 + 38 && l.y0 == 4 + 32;
        outside |= l.y0 < 4 || l.y0 > 68 || l.x0 < 6 || l.x0 > 83;
    }
    check(ring == native_vfx_ellipse({6, 4, 83, 68}, 39, 32, 38, 38, 319, 199).points.size() && left && right && !outside,
          "the radar ring is the clipped VFX ellipse");
    s.radar_power = 1;
    Recorder quiet;
    draw_native_radar(s, layout, in, quiet);
    check(!quiet.find("R: 1.0km"), "FUN_10003ae0 needs DAT_10178afc == 4");
    std::cout << "[PASS] FUN_100032b0 radar layout, zoom and blips\n";
}

void map_state() {
    NativeHudState s;
    native_radar_update(s);
    native_hud_command(s, CommandId::RadarMapToggle);
    check(s.radar_request == 3, "FUN_10003c90 requests 3 from a panel");
    native_radar_update(s);
    check(s.radar_request == 4 && s.radar_layout == 1 && s.map_view, "case 3 installs FUN_10003290 first");
    check(s.events.size() == 2 && s.events[0].kind == NativeHudEvent::Kind::Sound && s.events[0].id == 232 &&
          s.events[0].volume == 100 && s.events[1].kind == NativeHudEvent::Kind::Voice && s.events[1].id == 0x12,
          "entry requests sound 232 (layout 4 +0x0c) and FUN_10030660(0x12)");
    native_radar_update(s);
    check(s.radar_layout == 4 && s.radar_previous == 1 && !s.hud_reticle && !s.hud_target && s.map_saved,
          "case 4 saves and clears DAT_101814a4/a8");
    native_hud_command(s, CommandId::NextRadarMode);
    check(s.radar_request == 4, "NEXT_RADAR_MODE is ignored on the map");
    native_hud_command(s, CommandId::RadarZoomIn);
    check(s.radar_range[4] == 50000, "zoom acts on the map layout");
    for (int i = 0; i < 3; ++i) native_hud_command(s, CommandId::RadarZoomIn);
    check(s.radar_range[4] == 6250, "map minimum 6250");
    native_hud_command(s, CommandId::RadarZoomIn);
    check(s.radar_range[4] == 100000, "below 6250 wraps to the 100000 maximum");
    native_hud_command(s, CommandId::RadarZoomOut);
    check(s.radar_range[4] == 6250, "above 100000 wraps to the minimum");
    native_hud_command(s, CommandId::RadarMapToggle);
    check(s.radar_request == 5, "FUN_10003c90 requests 5 on the map");
    native_radar_update(s);
    check(!s.map_view && s.radar_request == 1 && s.radar_layout == 4 && s.events.size() == 3 &&
          s.events[2].id == 232, "case 5 restores the view and requests the old layout; no voice in camera 0");
    native_radar_update(s);
    check(s.radar_layout == 1 && s.radar_previous == 4 && !s.hud_reticle, "the old layout returns a call later");
    check(!native_radar_update(s) && s.hud_reticle && s.hud_target && !s.map_saved, "then the flags are restored");
    NativeHudState f;
    f.radar_layout = 4;
    f.radar_request = 4;
    f.radar_previous = 2;
    f.map_view = true;
    f.camera.frame_mode = 1; // DAT_10182970 == 1 (0x10003259).
    native_radar_update(f, true);
    check(f.radar_request == 2 && !f.map_view && f.events.size() == 2 && f.events[1].kind == NativeHudEvent::Kind::Voice &&
          f.events[1].id == 0x11, "a forced exit runs case 5; camera 1 requests FUN_10030660(0x11)");
    std::cout << "[PASS] FUN_10003c90/FUN_100030b0 map state machine\n";
}

void transitions() {
    const auto lerp = native_rect_lerp({0, 0, 0, 0}, {100, 50, 201, 150}, {7, 8, 9, 10}, 0x8000, 1);
    check(lerp == NativeHudRect{50, 8, 101, 10}, "FUN_10001620 axis 1 moves x only, rounding on bit 15");
    // Layout 1 at 320x200 is (6,4)-(83,68): FUN_10006840 places 32768 at (45,36).
    const auto rects = native_panel_transition_rects({6, 4, 83, 68});
    check(rects[0] == NativeHudRect{45, 36, 45, 36} && rects[1] == NativeHudRect{6, 4, 83, 68},
          "transition from the pane center point to the whole pane");
    NativePanelTransition t;
    check(!t.step(false, false, 181, rects[0], rects[1], 10), "inactive transitions return nothing");
    t.reset();
    check(t.step(false, false, 181, rects[0], rects[1], 10) == rects[0], "the first step is the source rect");
    // t = (10 << 16) / 181 = 3620: 45 + round16(3620 * -39) = 43, ...
    check(t.step(false, false, 181, rects[0], rects[1], 10) == NativeHudRect{43, 34, 47, 38}, "FUN_10001700 lerp");
    check(t.step(false, false, 181, rects[0], rects[1], 171) == rects[1] && t.active == 0, "ends on the target");
    check(!t.step(false, false, 181, rects[0], rects[1], 10), "then stops");
    // FUN_100017e0: 50 ticks -> t 18103 < 0x8001, x at 2t; 100 ticks -> t 36207, y at 2(t - 0x8000).
    NativePanelTransition staged;
    staged.reset();
    staged.step(false, true, 181, rects[0], rects[1], 0);
    check(staged.step(false, true, 181, rects[0], rects[1], 50) == NativeHudRect{23, 36, 66, 36}, "x opens first");
    check(staged.step(false, true, 181, rects[0], rects[1], 50) == NativeHudRect{6, 33, 83, 39}, "then y");
    NativePanelTransition closing;
    closing.reset();
    check(closing.step(true, true, 181, rects[0], rects[1], 0) == rects[1], "closing starts from the pane");
    // 4 + round16(36206 * 32) = 22, 68 + round16(36206 * -32) = 50.
    check(closing.step(true, true, 181, rects[0], rects[1], 50) == NativeHudRect{6, 22, 83, 50},
          "closing moves y first");
    std::cout << "[PASS] FUN_10001620/FUN_10001700/FUN_100017e0 panel transitions\n";
}

void map_hooks() {
    check(native_map_face_attr(0x0800, 0x5a12, 0) == 0x40a0, "terrain: 0x4000 ramp on row (attr & 0xf00) >> 4");
    check(native_map_face_attr(0x0000, 0x3123, 0) == 0x40f0, "sprite faces ramp on table[10] 240");
    check(native_map_face_attr(0x04c0, 0x5a12, 0) == 2, "0x400 objects take color 2");
    check(native_map_face_attr(0x0100, 0x5a12, 1) == 10 && native_map_face_attr(0x0200, 0x5a12, 2) == 245,
          "mechs and GT objects take their alliance colors");
    check(native_map_face_attr(0x0020, 0x5a12, 0) == 0x5a12, "subtype 0x20 keeps the face");
    check(native_map_face_attr(0x0040, 0x5a12, 0) == 3 && native_map_face_attr(0x0080, 0, 0) == 255,
          "subtypes 0x40/0x80 take colors 3/255");
    check(native_map_face_attr(0x0400, 0, 0, true) == 0xf2, "DAT_10182528 adds bank 0xf0");
    check(native_map_culled(0x0070, 0) && native_map_culled(0x0030, 0) && !native_map_culled(0x04c0, 0) &&
          !native_map_culled(0x0130, 0) && native_map_culled(0x0100, 4), "FUN_10003d40 filters");
    static_assert(native_mover_part_code(0x0000) == 0x100 && native_mover_part_code(0x0070) == 0x170 &&
                  native_mover_part_code(0x00a0) == 0x1a0 && native_mover_part_code(0x04c3) == 0x1c0);
    check(!native_map_culled(native_mover_part_code(0x0070), 0) &&
          native_map_face_attr(native_mover_part_code(0x00a0), 0x5a12, 2) == 6,
          "FUN_10026160 part codes keep mech kind 0x100 under the map hooks");
    const auto ramp = native_map_ramp(0, 0);
    check(ramp[0] == -1000 && ramp[1] == 7400, "defaults 0/6400, start - 1000");
    check(native_map_ramp(20000, 500) == std::array<std::int32_t, 2>{-500, 20500}, "PLNT +36/+40");
    check(native_map_shade(100000, 94000.7f, -1000, 7400) == 15, "7000 / 7400 * 16 = 15.1 -> 15");
    check(native_map_shade(100000, 99000.0f, -1000, 7400) == 4, "2000 / 7400 * 16 = 4.3 -> 4");
    check(native_map_shade(100000, 102000.0f, -1000, 7400) == 0, "below the ramp clamps to 0");
    std::cout << "[PASS] FUN_10003d40/FUN_10003d90/FUN_100040d0 map hooks\n";
}

void map_draw() {
    const auto layout = native_hud_layout(nullptr, 320, 200);
    NativeHudState s;
    native_radar_update(s);
    native_hud_command(s, CommandId::RadarMapToggle);
    NativeHudInput in;
    in.heading = 45.0f;
    in.target = 0x1000;
    Recorder first;
    draw_native_hud(s, layout, in, {}, first, true); // FUN_10003070 runs case 3; the panel still draws.
    check(s.map_view && s.radar_layout == 1, "map requested");
    Recorder r;
    draw_native_hud(s, layout, in, {}, r, true);
    check(s.radar_layout == 4, "the main view applies case 4");
    check(!r.fills.empty() && r.fills[0].pane == NativeHudRect{0, 0, 319, 199} && r.fills[0].color == 0xef,
          "the full-window pane is filled with DAT_10182728");
    check(!r.views.empty() && r.views[0].kind == NativeHudView::Kind::Map && r.views[0].eye_y == 100000.0f,
          "the map camera sits at height range 100000");
    // Labels at round16(319*655)=3, round16(199*655)=2 and round16(199*3277)=10.
    const auto* range = r.find("Range: 500.0m");
    const auto* bearing = r.find("Bearing: 45.0");
    check(range && range->x == 3 && range->y == 2 && bearing && bearing->x == 3 && bearing->y == 10,
          "map range and bearing labels");
    bool center = false;
    for (const auto& sh : r.shapes) center |= sh.id == 178;
    check(!center, "the map draws no center marker");
    std::cout << "[PASS] FUN_100032b0 map layout 4\n";
}

void power_transitions() {
    const auto layout = native_hud_layout(nullptr, 320, 200, true);
    NativeHudState s;
    s.damage_mode = 3;
    NativeHudInput in;
    in.power_state = 1;
    in.elapsed_ticks = 10;
    in.target = 0x1000;
    Recorder first;
    draw_native_hud(s, layout, in, {}, first, true);
    check(s.radar_layout == 1 && s.radar_power == 1 && s.radar_transition.active == 1, "FUN_100041f0 arms");
    // Instrument 2 (258,145)-(309,175) opens from (284,160).
    bool opening = false;
    for (const auto& v : first.views)
        opening |= v.kind == NativeHudView::Kind::Rear && v.pane == NativeHudRect{284, 160, 284, 160};
    check(opening, "FUN_10012000 draws the rear view into the transition rect");
    check(s.damage_power == 1, "+0x3c records the power state");
    Recorder second;
    draw_native_hud(s, layout, in, {}, second, true);
    bool center = false;
    for (const auto& sh : second.shapes) center |= sh.id == 178 && sh.x == 43 + 2 && sh.y == 34 + 2;
    check(center, "the radar draws into (43,34)-(47,38) after 10 ticks");
    in.power_state = 3;
    Recorder closing;
    draw_native_hud(s, layout, in, {}, closing, true);
    check(s.radar_power == 3 && s.radar_transition.active == 1 && s.radar_transition.previous == 1,
          "FUN_10004460 re-arms on the power change");
    bool full = false;
    for (const auto& sh : closing.shapes) full |= sh.id == 178 && sh.x == 6 + 39 && sh.y == 4 + 32;
    check(full, "power-down starts from the whole pane");
    std::cout << "[PASS] FUN_100041f0/FUN_10004460/FUN_10012000 power transitions\n";
}

void power_up_weapon_names() {
    const auto cpit = shipped_cpit();
    const auto layout = native_hud_layout(&cpit, 320, 200);
    NativeHudState state;
    state.damage_mode = 0;
    NativeHudInput in;
    in.power_state = 1;
    in.weapons[0] = {0, 1, 1, 12};  // Instrument 3, start tick 543.
    in.weapons[1] = {23, 0, 0, -1}; // Instrument 8, start tick 814.
    in.now = 543;
    Recorder early;
    draw_native_hud(state, layout, in, {}, early);
    check(!early.find("LRM20") && !early.find("MLASER"), "FUN_1001ec70 waits until +0x08 < DAT_1017ef94");
    in.now = 600;
    Recorder mid;
    draw_native_hud(state, layout, in, {}, mid);
    const auto* lrm = mid.find("LRM20");
    check(lrm && lrm->x == 218 && lrm->y == 16 && lrm->color == 0x0e && !mid.find("LRM20 12") && !mid.find("MLASER"),
          "instrument 3 shows its name alone in 0x0e; instrument 8 is not yet due");
    in.now = 815;
    Recorder late;
    draw_native_hud(state, layout, in, {}, late);
    check(late.find("LRM20") && late.find("MLASER"), "every row is up after 814 ticks");
    std::cout << "[PASS] FUN_1001ec70 power-up weapon names and DAT_10181068 start ticks\n";
}

void animations() {
    // MW2PIT.BWD layout: REV, DTBL, then ANM2 {flags 0, period 18, kind 1, SHP 181}.
    std::vector<std::uint8_t> bwd{'B', 'W', 'D', 0, 36, 0, 0, 0, 20, 0, 0, 0,
        'R', 'E', 'V', 0, 12, 0, 0, 0, '1', '.', '2', '2',
        'A', 'N', 'M', '2', 20, 0, 0, 0, 0, 0, 18, 0, 1, 0, 181, 0, 0, 0, 0, 0};
    bwd[4] = static_cast<std::uint8_t>(bwd.size());
    const auto records = native_hud_animation_records(bwd);
    check(records.size() == 1 && records[0].flags == 0 && records[0].period == 18 && records[0].kind == 1 &&
          records[0].shape == 181, "ANM2 payload words");
    NativeHudState s;
    check(native_hud_add_animation(s, records[0]) == 0, "first FUN_10002120 record is index 0");
    check(native_hud_add_animation(s, {0, 18, 2, 181}) == -1 && native_hud_add_animation(s, {0, 18, 1, 0}) == -1,
          "kind other than 1 and shape below 1 are rejected");
    // Looping: the first draw stamps the start; later frames are (now - start) / 18 mod 4.
    check(native_hud_animation_frame(s.animations[0], 100, 4) == 0 && s.animations[0]->start == 100 &&
          s.animations[0]->state == 2, "first draw starts at frame 0");
    check(native_hud_animation_frame(s.animations[0], 190, 4) == 1, "(190 - 100) / 18 = 5 -> frame 1");
    check(native_hud_animation_frame(s.animations[0], 50, 4) == 0, "negative elapsed clamps to 0");
    std::optional<NativeHudAnimation> once = NativeHudAnimation{0, 0, 10, 0, 1, 5};
    check(native_hud_animation_frame(once, 1, 3) == 0 && native_hud_animation_frame(once, 31, 3) == std::nullopt &&
          once->state == 1 && native_hud_animation_frame(once, 2, 3) == std::nullopt, "flag 1 plays once");
    std::optional<NativeHudAnimation> hold = NativeHudAnimation{0, 0, 10, 0, 3, 5};
    check(native_hud_animation_frame(hold, 1, 3) == 0 && native_hud_animation_frame(hold, 100, 3) == 2 &&
          hold->state == 3, "flag 2 holds the last frame");
    std::optional<NativeHudAnimation> freed = NativeHudAnimation{0, 0, 10, 0, 9, 5};
    (void)native_hud_animation_frame(freed, 1, 3);
    check(native_hud_animation_frame(freed, 100, 3) == std::nullopt && !freed, "flag 8 frees a finished record");
    std::optional<NativeHudAnimation> missing = NativeHudAnimation{};
    check(native_hud_animation_frame(missing, 1, 0) == std::nullopt && !missing, "a missing shape frees the record");
    for (int i = 1; i < 7; ++i) (void)native_hud_add_animation(s, records[0]);
    check(s.animation_count == 7 && native_hud_add_animation(s, records[0]) == -1, "at most 7 records");
    std::cout << "[PASS] FUN_10002120/FUN_10002240 ANM2 animation records\n";
}

void instrument_damage() {
    NativeHudState s;
    native_hud_damage_instrument(s, 2);
    native_hud_damage_instrument(s, 2);
    native_hud_damage_instrument(s, 26);
    native_hud_damage_instrument(s, -1);
    check(s.instrument_damage[2] == 2 && s.instrument_damage[0] == 0, "FUN_1001e940 increments one level");
    native_hud_reset_damage(s);
    check(s.instrument_damage[2] == 0, "FUN_1001e5a0 clears levels");

    const auto layout = native_hud_layout(nullptr, 320, 200);
    const auto& pane = layout.panes[kInstrumentDamage]; // {258, 145, 309, 175}
    s.damage_mode = 3;
    s.target_view_mode = 0;
    (void)native_hud_add_animation(s, {0, 18, 1, 181});
    s.instrument_damage[kInstrumentDamage] = 1;
    NativeHudInput in;
    in.jump_fuel = -1;
    NativeRandomSequence random;
    // Seed 0 RNG(10): 8 9 8 7 5 7 5 5 0 2 3 0. The flag turns on at the 0 (frame 9),
    // the static shows on frame 10 and the 2 (< 7) turns it off again.
    std::vector<int> static_frames;
    for (int frame = 1; frame <= 12; ++frame) {
        Recorder r;
        in.now = 1000 + frame;
        draw_native_hud(s, layout, in, {}, r, false, &random);
        if (!r.frames.empty()) {
            check(r.frames[0].id == 181 && r.frames[0].x == pane.x0 && r.frames[0].y == pane.y0,
                  "SNOWCLR at the pane origin");
            static_frames.push_back(frame);
        }
    }
    check(static_frames == std::vector<int>{10}, "level-1 flicker follows FUN_1003b6f0");
    check(s.damage_flicker && random.next(32768) == 1142, "12 draws consumed (13th CRT value 1142); flag left on by the last 0");
    // Level 2 draws normally and level 3 is static, neither drawing from the RNG.
    s.damage_flicker = false;
    s.instrument_damage[kInstrumentDamage] = 2;
    NativeRandomSequence untouched;
    Recorder level2;
    draw_native_hud(s, layout, in, {}, level2, false, &untouched);
    s.instrument_damage[kInstrumentDamage] = 3;
    Recorder level3;
    in.now = 1010 + 18 * 2; // The static started at frame 10 (now 1010).
    draw_native_hud(s, layout, in, {}, level3, false, &untouched);
    check(level2.frames.empty() && level3.frames.size() == 1 && level3.frames[0].frame == 2 &&
          untouched.next(32768) == 38, "level 2 normal, level 3 static at (now - start) / 18");
    s.damage_mode = 1;
    Recorder paperdoll;
    draw_native_hud(s, layout, in, {}, paperdoll, false, &untouched);
    check(paperdoll.frames.empty(), "the paperdoll ignores the damage level");
    s.target_view_mode = 1;
    s.instrument_damage[kInstrumentTargetView] = 5;
    Recorder target;
    draw_native_hud(s, native_hud_layout(nullptr, 320, 200, true), in, {}, target, false, &untouched);
    check(target.frames.size() == 1 && target.frames[0].x == 10 && target.frames[0].y == 145,
          "FUN_100219e0 static on the target camera");
    std::cout << "[PASS] FUN_1001e940 levels, FUN_10011c80/FUN_100215d0 flicker and static\n";
}

void target_placeholders() {
    // FUN_100215d0 with an object target: no record (FUN_1001daf0 null) draws the absolute SHP
    // 0x5e NULLSEG at (1, 1); a record without +0x6c geometry draws 0x5b NULLOBJ.
    NativeHudState s;
    s.target_view_mode = 1;
    NativeHudInput in;
    in.jump_fuel = -1;
    in.power_state = 2;
    in.target = 0x400;
    const auto layout = native_hud_layout(nullptr, 320, 200, true);
    NativeRandomSequence random;
    const auto placed = [](const Recorder& r, std::int32_t id) {
        return std::any_of(r.shapes.begin(), r.shapes.end(),
            [&](const auto& sh) { return sh.id == id && sh.x == 11 && sh.y == 146; });
    };
    Recorder none;
    in.target_has_record = false;
    draw_native_hud(s, layout, in, {}, none, false, &random);
    check(placed(none, 0x5e) && !placed(none, 0x5b), "no object record: NULLSEG");
    Recorder bare;
    in.target_has_record = true;
    in.target_has_model = false;
    draw_native_hud(s, layout, in, {}, bare, false, &random);
    check(placed(bare, 0x5b) && !placed(bare, 0x5e), "record without geometry: NULLOBJ");
    std::cout << "[PASS] FUN_100215d0 NULLSEG / NULLOBJ placeholders\n";
}

// FUN_100229d0: the reticle is 0x6a unless the selected weapon record is ready (+0x08 == 1).
// FUN_1003efc0 leaves the records past the MEK's weapons dead, so a 'Mech without weapons
// (the training Firemoth) shows 0x6a, the gold broken circle.
void reticle() {
    NativeHudState s;
    NativeHudInput in;
    in.jump_fuel = -1;
    in.power_state = 2;
    in.reticle = math::Vec3{100.0f, 60.0f, 10.0f};
    in.selected = 0;
    const auto layout = native_hud_layout(nullptr, 320, 200, true);
    NativeRandomSequence random;
    const auto at_reticle = [](const Recorder& r) {
        std::int32_t id = -1;
        for (const auto& sh : r.shapes) if (sh.x == 100 && sh.y == 60) id = sh.id;
        return id;
    };
    Recorder bare;
    draw_native_hud(s, layout, in, {}, bare, false, &random);
    const auto none = at_reticle(bare);
    check(none >= 0x6a && none < 0x6d, "no weapons: reticle 0x6a");
    in.weapons[0] = {23, 1, 0, -1}; // A ready medium laser.
    in.selected_kind = 0;
    Recorder armed;
    draw_native_hud(s, layout, in, {}, armed, false, &random);
    check(at_reticle(armed) - none == 0x79 - 0x6a, "a ready weapon: reticle 0x79");
    in.weapons[0].state = 0;
    Recorder cooling;
    draw_native_hud(s, layout, in, {}, cooling, false, &random);
    check(at_reticle(cooling) == none, "a cooling weapon: 0x6a again");
    std::cout << "[PASS] FUN_100229d0 reticle without a ready weapon\n";
}

// FUN_100215d0 and FUN_10011c80's views. The target display's mode 1 is the image enhancement
// (DAT_1018251c = 1), mode 2 the plain model; instrument 2's mode 5 draws the tracked shot's
// camera with its pitch cleared, or clears the pane without one.
void instrument_views() {
    NativeHudState s;
    NativeHudInput in;
    in.jump_fuel = -1;
    in.power_state = 2;
    in.target = 0x201;
    in.target_radius = 100.0f;
    const auto layout = native_hud_layout(nullptr, 320, 200, true);
    NativeRandomSequence random;
    const auto view_of = [](const Recorder& r, NativeHudView::Kind kind) -> const Recorder::View* {
        for (const auto& v : r.views) if (v.kind == kind) return &v;
        return nullptr;
    };
    s.target_view_mode = 1;
    Recorder first;
    draw_native_hud(s, layout, in, {}, first, false, &random);
    check(view_of(first, NativeHudView::Kind::Target) && view_of(first, NativeHudView::Kind::Target)->enhanced,
        "target display 1 is the enhanced view");
    s.target_view_mode = 2;
    Recorder second;
    draw_native_hud(s, layout, in, {}, second, false, &random);
    check(view_of(second, NativeHudView::Kind::Target) && !view_of(second, NativeHudView::Kind::Target)->enhanced,
        "target display 2 is the plain view");
    s.target_view_mode = 0;
    s.damage_mode = 5;
    Recorder empty;
    draw_native_hud(s, layout, in, {}, empty, false, &random);
    check(!view_of(empty, NativeHudView::Kind::Ordnance) && !empty.fills.empty(), "no tracked shot: the pane is cleared");
    in.ordnance = NativeCameraRecord{{10.0f, 20.0f, 30.0f}, 45.0f, 12.0f, 3.0f, 1.0f};
    Recorder shot;
    draw_native_hud(s, layout, in, {}, shot, false, &random);
    const auto* ordnance = view_of(shot, NativeHudView::Kind::Ordnance);
    check(ordnance && ordnance->eye_y == 20.0f && ordnance->yaw == 45.0f && ordnance->pitch == 0.0f && ordnance->roll == 3.0f,
        "a tracked shot: its camera with the pitch cleared");
    std::cout << "[PASS] FUN_100215d0 / FUN_10011c80 instrument views\n";
}

void objectives() {
    check(native_objective_clock(651600 + 10860 * 2 + 181 * 3 + 90) == "01:02:03.50", "FUN_10017960 clock");
    check(native_objective_time(3723) == "01:02:03", "FUN_100179f0 time");
    NativeHudState s;
    s.damage_mode = 0;
    check(native_hud_command(s, CommandId::DisplayObjectives) && s.objectives, "DISPLAY_OBJECTIVES toggles on");
    check(!native_hud_command(s, CommandId::StarmateMenu) && !s.objectives, "STARMATE_MENU hides them");
    native_hud_command(s, CommandId::DisplayObjectives);
    const auto layout = native_hud_layout(nullptr, 320, 200); // Instrument 15: {30, 70, 300, 170}.
    NativeHudInput in;
    in.jump_fuel = -1;
    in.objectives = {{0, 1, true, "Destroy First Mech Star"}, {5, 2, true, "Secondary"},
        {0, 1, false, "Hidden"}, {6, 8, true, "0123456789012345678901234567890123456789"}};
    in.mission_time_limit = 1500;
    in.now = 181 * 65 + 90;
    Recorder r;
    draw_native_hud(s, layout, in, {}, r);
    const auto at = [&](const char* text, std::int32_t x, std::int32_t y, std::uint8_t color) {
        const auto* t = r.find(text);
        return t && t->x == x && t->y == y && t->color == color;
    };
    // Font height 7 (half 3), glyphs 6 wide: "Secondary: " indents 66, the status is right-aligned in 270.
    check(at("MISSION OBJECTIVES", 30, 70, 6), "title at the instrument origin");
    bool underline = false;
    for (const auto& l : r.lines) underline |= l.x0 == 30 && l.y0 == 77 && l.x1 == 137 && l.y1 == 77 && l.color == 6;
    check(underline, "FUN_10006ea0 underline");
    check(at("Primary: ", 30, 80, 6) && at("Destroy First Mech Star", 96, 80, 0x0e) && at("In progress", 234, 80, 0x0e),
          "primary row after h + h/2");
    check(at("Secondary: ", 30, 90, 6) && at("Secondary", 96, 90, 0x0e) && at("Successful", 240, 90, 7),
          "secondary row after a half line");
    check(!r.find("Hidden"), "hidden objectives are skipped");
    check(at("Return: ", 30, 103, 6) && at("01234567890123456789012345678901", 96, 103, 0x0e) &&
          at("23456789", 96, 110, 0x0e) && at("Failed", 264, 103, 0x0b), "32-byte split on two lines");
    // (0 + 1500) * 181 - 11855 = 259645 ticks: 23 minutes and 9865 / 181 = 54.50 seconds.
    check(at("Time Remaining: 00:23:54.50", 30, 127, 6), "time line below the rows");
    in.mission_status = 2;
    in.mission_end = 250;
    s.network = true;
    in.objectives = {{0, 2, true, "Only"}};
    Recorder done;
    draw_native_hud(s, layout, in, {}, done);
    check(done.find("Successful at 00:04:10") && done.find("Primary: ") && !done.find("Secondary: "),
          "mission result; a lone networked secondary is labelled primary");
    std::cout << "[PASS] LAB_10017f40/FUN_10017a90 mission objectives\n";
}

void radar_math() {
    // FUN_1002f010 table: sin(i * 0.003067961572265625) for i < 512, 1.0 at 512.
    const auto entry = [](int i) { return static_cast<float>(std::sin(0.003067961572265625L * i)); };
    check(native_table_sin(0.0f) == 0.0f && native_table_sin(5.0e-8f) == 0.0f, "|a| < 1e-7 returns 0");
    check(native_table_sin(90.0f) == 1.0f && native_table_sin(-90.0f) == -1.0f, "90 degrees is entry 512");
    check(native_table_sin(30.0f) == entry(171), "ftol(30 * 5.688889 + 0.5) = 171");
    check(native_table_sin(-200.0f) == entry(114), "-200: 200 - 180 = 20 with the sign flipped twice -> +entry 114");
    check(native_table_sin(450.0f) == 1.0f && native_table_sin(180.0f) == 0.0f, "450 - 360 = 90; 180 folds to 0");

    // FUN_100073e0/FUN_100075a0 on (0,0)-(99,49): center (50,25), r = 25/50.
    const NativeHudRect rect{0, 0, 99, 49};
    using P = std::array<std::int32_t, 2>;
    check(native_rect_edge(rect, {150, 25}) == P{100, 25}, "case 2, slope -0: the right edge at 2 * cx");
    check(native_rect_edge(rect, {50, -100}) == P{50, 0}, "dx 0 above: case 7 (the slope is never read)");
    check(native_rect_edge(rect, {50, 200}) == P{50, 50}, "dx 0 below: case 5");
    check(native_rect_edge(rect, {200, 100}) == P{100, 50}, "case 0, slope 0.5 = r: the right edge, y 25 + 25");
    check(native_rect_edge(rect, {0, 100}) == P{34, 50}, "case 1, slope -1.5: bottom, 50 + ftol(25 / -1.5)");
    check(native_hud_edge_point(700, 240, 640, 480) == P{640, 240}, "forward HUD: FUN_100073e0 on the window");

    // FUN_100078f0/FUN_10007b20 on the 320x200 layout-1 pane (78 x 65): center (39,32),
    // rx 38, ry ftol(38 * 0.8333334) = 31, radii 37 and 30.
    const NativeHudRect panel{0, 0, 77, 64};
    const float vs = 0.8333334f;
    check(native_ellipse_edge(panel, {39, -100}, vs) == P{39, 2}, "dx 0 above: case 7, cy - 30");
    check(native_ellipse_edge(panel, {139, 32}, vs) == P{76, 32}, "theta 180: cx - ftol(sin(270) * 37)");
    check(native_ellipse_edge(panel, {38, 40000}, vs) == P{39, 62}, "dy/dx below -0x8000 with dx >= 0: case 5");
    check(native_ellipse_edge(panel, {40, 40000}, vs) == P{0, 0}, "the same ratio with dx < 0 is case 4: (0, 0)");
    // FUN_100079f0 cone end points.
    check(native_ellipse_cone(panel, 90.0f, vs) == P{39, 2}, "90: sin(180) is 0 -> case 7");
    check(native_ellipse_cone(panel, 0.0f, vs) == P{76, 32}, "0: theta FUN_1002f180(0, -1) = 180");
    check(native_ellipse_cone(panel, 270.0f, vs) == P{39, 62}, "270: case 5");
    check(native_ellipse_cone(panel, 89.95f, vs) == P{0, 0}, "89.95: the table cosine is 0 below 90 -> case 6");
    // FUN_10007490 on the 320x200 map pane: center (160,100), r 0.625.
    const NativeHudRect window{0, 0, 319, 199};
    check(native_rect_cone(window, 90.0f, 1.0f) == P{160, 0}, "map cone 90: case 7");
    check(native_rect_cone(window, 0.0f, 1.0f) == P{320, 100}, "map cone 0: the right edge");
    check(native_rect_cone(window, 45.0f, 1.0f) == P{260, 0}, "map cone 45: slope -1 hits the top at 160 + 100");
    check(native_rect_cone(window, 180.0f, 1.0f) == P{0, 100}, "map cone 180: case 3, the left edge");
    check(native_rect_cone(window, 225.0f, 1.0f) == P{60, 200}, "map cone 225: case 1, the bottom at 160 - 100");
    check(native_rect_cone(window, 89.95f, 1.0f) == P{0, 0}, "map cone 89.95: case 6");
    std::cout << "[PASS] FUN_1002f090 sine table, FUN_100075a0/FUN_10007b20 edges and cones\n";
}

void ortho_camera() {
    // FUN_10001000 for the 320x200 layout-1 pane: scale 200000 / 78, near 1 * 39 * 0.5 + 1,
    // far range + 1000 for the default DAT_1017d758 of -1000.
    const auto c = native_ortho_camera({1000.0f, 0.0f, 2000.0f}, 200000, 0.0f, 78, 65, 0.8333334f, 1.0f, -1000);
    check(c.eye.y == 200000.0f && c.scale == static_cast<float>(200000.0L / 78) && c.near_z == 20.5f &&
          c.far_z == 201000.0f, "FUN_10001000 extents");
    check(native_ortho_camera({}, 200000, 0.0f, 78, 65, 1.0f, 1.0f, 500).far_z == 200000.0f,
          "a positive ramp start keeps the far plane at range");
    bool visible = false;
    using P = std::array<std::int32_t, 2>;
    // 20000 north: up 20000 * 0.8333334 / 2564.1 = 6.5 -> 64 - 32 - 6.
    check(c.project({1000.0f, 0.0f, 22000.0f}, visible) == P{39, 26} && visible, "LAB_100013a0 row (h-1) - (h>>1)");
    check(c.project({51000.0f, 0.0f, 2000.0f}, visible) == P{58, 32} && visible, "50000 east: 39 + ftol(19.5)");
    (void)c.project({1000.0f, 300000.0f, 2000.0f}, visible);
    check(!visible, "above the camera the depth sign bit hides it");
    (void)c.project({1000.0f, 0.0f, 202000.0f}, visible);
    check(!visible, "off the pane");
    const auto east = native_ortho_camera({1000.0f, 0.0f, 2000.0f}, 200000, 90.0f, 78, 65, 0.8333334f, 1.0f, -1000);
    check(east.project({21000.0f, 0.0f, 2000.0f}, visible) == P{39, 26}, "heading 90: +x is up");
    const auto map = native_ortho_camera({0.0f, 0.0f, 0.0f}, 100000, 0.0f, 320, 200, 1.0f, 1.0f, -1000);
    check(map.project({0.0f, 0.0f, 0.0f}, visible) == P{160, 99}, "the map's center row is 199 - 100");
    std::cout << "[PASS] FUN_10001000/LAB_100013a0/FUN_100014b0 orthographic radar camera\n";

    // FUN_10001220 on the map camera: depth 100000 - y, near 1 * 160 * 0.5 + 1 = 81, far
    // 101000, x extent 100000 / 2 and y extent 200 * 312.5 / 2 = 31250 (up row unscaled).
    float depth = 0.0f;
    check(map.cull_sphere({0.0f, 0.0f, 0.0f}, 10.0f, depth) == 0 && depth == 100000.0f, "inside: depth DAT_100e4ea4");
    check(map.cull_sphere({60000.0f, 0.0f, 0.0f}, 9999.0f, depth) == 6 &&
          map.cull_sphere({60000.0f, 0.0f, 0.0f}, 10000.0f, depth) == 0, "x: 60000 - 50000 must exceed the radius");
    check(map.cull_sphere({0.0f, 0.0f, 31260.0f}, 9.0f, depth) == 7 &&
          map.cull_sphere({0.0f, 0.0f, -31260.0f}, 9.0f, depth) == 7 &&
          map.cull_sphere({0.0f, 0.0f, -31260.0f}, 10.0f, depth) == 0, "y: -31250 - (-31260) = 10");
    check(map.cull_sphere({0.0f, 99990.0f, 0.0f}, 5.0f, depth) == 4, "depth 10 + 5 below near 81");
    check(map.cull_sphere({0.0f, -1500.0f, 0.0f}, 400.0f, depth) == 5 &&
          map.cull_sphere({0.0f, -1500.0f, 0.0f}, 500.0f, depth) == 0, "101500 - r beyond far 101000");
    std::cout << "[PASS] FUN_10001220 node sphere cull\n";
}

void vfx_ellipse() {
    using P = std::array<std::int32_t, 2>;
    // FUN_1006003a, a 3 x 2: a2 9, b2 4, d0 = (9 >> 2) + 4 - 18 = -12. Region 1 plots (0,2),
    // (1,2) and (2,1) (d -12 -> 0 -> -18 + 20 = 2 -> 2 - 0 + 28 = 30); region 2 starts at d
    // 30 + ((5 >> 1) + 5 - 24 - 0 >> 1) = 21 and plots (3,0).
    const auto e = native_vfx_ellipse({0, 0, 20, 20}, 10, 10, 3, 2, 639, 479);
    const std::vector<P> expected{{10, 12}, {10, 8}, {10, 12}, {10, 8}, {11, 12}, {11, 8}, {9, 12}, {9, 8},
        {12, 11}, {12, 9}, {8, 11}, {8, 9}, {13, 10}, {13, 10}, {7, 10}, {7, 10}};
    check(!e.line && e.points == expected, "midpoint ellipse points in plotting order");
    const auto clipped = native_vfx_ellipse({100, 50, 111, 70}, 10, 10, 3, 2, 639, 479);
    const std::vector<P> kept{{110, 62}, {110, 58}, {110, 62}, {110, 58}, {111, 62}, {111, 58}, {109, 62},
        {109, 58}, {108, 61}, {108, 59}, {107, 60}, {107, 60}};
    check(clipped.points == kept, "pane origin added, x clipped to the pane's x1");
    check(native_vfx_ellipse({0, 0, 20, 20}, 10, 10, 3, 2, 11, 479).points.size() == 12, "buffer limit clips too");
    check(native_vfx_ellipse({30, 0, 20, 20}, 10, 10, 3, 2, 639, 479).points.empty(), "x1 < x0 returns -2");
    const auto flat = native_vfx_ellipse({0, 0, 20, 20}, 10, 10, 3, 0, 639, 479);
    check(flat.points.empty() && flat.line == std::array<std::int32_t, 4>{7, 10, 13, 10},
          "a zero radius is the FUN_1005ee13 line (cx - a, cy - b) .. (cx + a, cy + b)");
    std::cout << "[PASS] FUN_1006003a VFX ellipse\n";
}

void draw_queue() {
    // FUN_1002b370 keys: max from 0, bit 2 the float average, bit 4 the minimum, bit 1 + 2^28.
    const std::vector<float> d{10.0f, 30.0f, 20.0f};
    check(native_sort_key(0x8000, d) == 30.0f && native_sort_key(0x8002, d) == 20.0f &&
          native_sort_key(0x8004, d) == 10.0f && native_sort_key(0x8006, d) == 20.0f, "deepest, average, minimum");
    check(native_sort_key(0x8001, d) == 268435488.0f, "2^28 + 30 rounds to the float step of 32");
    check(native_sort_key(0x8000, {}) == 0.0f && native_sort_key(0x8004, {}) == 3.4e38f, "empty keys");

    // FUN_10029c20 on keys [5 9 5 7 5]: first pass swaps 2/4 and puts the pivot at 3, the left
    // part [7 9 5] swaps 0/1. The equal keys end as items 4, 0, 2 (stable would be 0, 2, 4).
    std::vector<NativeQueueEntry> q{{0, 5.0f}, {1, 9.0f}, {2, 5.0f}, {3, 7.0f}, {4, 5.0f}};
    native_queue_sort(q);
    std::vector<std::int32_t> items;
    for (const auto& e : q) items.push_back(e.item);
    check(items == std::vector<std::int32_t>{1, 3, 4, 0, 2}, "unstable quicksort tie order");
    // A minimum pivot scans past the end; the pass still ends there: [1 5 3] -> items 1 2 0.
    std::vector<NativeQueueEntry> m{{0, 1.0f}, {1, 5.0f}, {2, 3.0f}};
    native_queue_sort(m);
    check(m[0].item == 1 && m[1].item == 2 && m[2].item == 0, "minimum pivot");

    // FUN_10029cb0 + FUN_10029da0: node 1 (0x100) is queued whole at its depth 25 and walked
    // in place after sorting, with node 2's word (the last walked, 0x8004: minimum keys).
    const std::vector<std::uint16_t> words{0x8000, 0x8100, 0x8004};
    const std::array<float, 3> depths{50.0f, 25.0f, 70.0f};
    std::int32_t next = 0;
    const auto cull = [&](std::size_t n, float& depth) { depth = depths[n]; return false; };
    const auto walk = [&](std::size_t n, float, NativeDrawQueue& queue) {
        const auto push = [&](std::vector<float> v) { (void)queue.polygon(next++, v); };
        if (n == 0) { push({10.0f, 40.0f}); push({60.0f}); }    // A 40, B 60
        if (n == 1) { push({5.0f, 100.0f}); push({30.0f, 31.0f}); } // C 5, D 30 (0x8004)
        if (n == 2) push({80.0f, 20.0f});                       // E 20
    };
    const auto order = native_draw_order(words, cull, walk);
    // Items: A 0, B 1, E 2, then C 3, D 4. B 60, A 40, node 25 -> D 30, C 5, then E 20.
    items.clear();
    for (const auto& e : order) items.push_back(e.item);
    check(items == std::vector<std::int32_t>{1, 0, 4, 3, 2}, "whole-node entries expand in place");

    // DAT_10181eb4: the 3001st polygon is dropped and stops the walk.
    const std::vector<std::uint16_t> one{0x8000, 0x8000};
    std::size_t walked = 0;
    const auto flood = [&](std::size_t, float, NativeDrawQueue& queue) {
        ++walked;
        const std::vector<float> v{1.0f};
        for (int k = 0; k < 3001 && queue.go; ++k) (void)queue.polygon(k, v);
    };
    check(native_draw_order(one, cull, flood).size() == kNativeQueueCapacity && walked == 1, "3000 entries");
    // DAT_1018271c: 1400 two-vertex polygons per node stop the list after the second node.
    // FUN_10029da0 tests the same (unreset) count after every entry it copies, so only the
    // first sorted entry is drawn (0x10029e61).
    walked = 0;
    const std::vector<std::uint16_t> three{0x8000, 0x8000, 0x8000};
    const auto pairs = [&](std::size_t, float, NativeDrawQueue& queue) {
        ++walked;
        const std::vector<float> v{1.0f, 2.0f};
        for (int k = 0; k < 1400; ++k) (void)queue.polygon(k, v);
    };
    check(native_draw_order(three, cull, pairs).size() == 1 && walked == 2, "multi-vertex limit 0xaf0");
    // FUN_10025bb0: the arena top starts at 0x50000 - 0x30 = 327632 and drops 0x3c a vertex;
    // call m stops once 327632 - 60 (m - 1) - 0x104 <= 0, i.e. m = 5458.
    NativeDrawQueue arena;
    for (int k = 0; k < 5457; ++k) arena.vertex();
    check(arena.go, "5457 screen vertices fit");
    arena.vertex();
    check(!arena.go, "the 5458th exhausts the arena");
    // FUN_10025be0: the record whose end + 0xc8 reaches the top stops the walk but queues.
    NativeDrawQueue tight;
    tight.high = 0x100;
    const std::vector<float> v{1.0f};
    check(tight.polygon(0, v) && tight.go && tight.polygon(1, v) && tight.go, "records at 16 and 36");
    check(tight.polygon(2, v) && !tight.go && tight.entries.size() == 3, "56 + 200 reaches 256");
    std::cout << "[PASS] FUN_1002b370 keys, FUN_10029c20 quicksort, FUN_10029da0 node entries and limits\n";
}

void map_glitch() {
    // FUN_10002ee0 layout-4 transition data at 640x480, camera +0x44 1.0 (k 1.2f):
    // A x 112..207, y ftol(70 * 1.2) 84..ftol(129 * 1.2) 154 -> 95 x 70 centered.
    const auto rects = native_map_transition_rects(640, 480, 1.0f);
    check(rects[0] == NativeHudRect{271, 203, 366, 273} && rects[1] == NativeHudRect{159, 119, 478, 357},
          "A (0.35..0.65) and B (0..1) in 320x200 units, centered");
    const auto small = native_map_transition_rects(320, 200, 0.8333334f);
    check(small[0] == NativeHudRect{111, 69, 206, 128} && small[1] == NativeHudRect{-1, -1, 318, 198},
          "at 320x200 B starts at (319 - 319 - 2) / 2 = -1");

    const auto layout = native_hud_layout(nullptr, 640, 480);
    NativeHudState s;
    s.radar_layout = s.radar_request = 4;
    s.radar_previous = 1;
    s.map_view = s.map_saved = true;
    s.radar_power = 4; // DAT_10178afc from the previous frame's FUN_10003070.
    s.instrument_damage[kInstrumentPanel] = 1;
    NativeHudInput in;
    in.now = 1000;
    in.elapsed_ticks = 10;
    in.target = 0x1000;
    NativeRandomSequence random, oracle;
    const auto wait = static_cast<std::int64_t>(oracle.next(543));
    check(wait > 0, "seed 0 waits");
    Recorder a;
    draw_native_hud(s, layout, in, {}, a, true, &random);
    check(s.map_glitch == 1 && s.map_glitch_start == 1000 + wait && s.hud && !s.present_rect,
          "FUN_10004280 state 1 waits RNG(543) ticks");
    check(!a.fills.empty() && a.fills[0].pane == NativeHudRect{0, 0, 639, 479} && a.find("Heat") &&
          a.find("Range: 500.0m"), "the map draws normally until then");
    in.now = 1000 + wait;
    const auto end = in.now + static_cast<std::int64_t>(oracle.next(543));
    (void)oracle.next(543 - 10 - 1);
    Recorder b;
    draw_native_hud(s, layout, in, {}, b, true, &random);
    check(s.map_glitch == 2 && s.map_glitch_end == end, "state 2 ends RNG(543) ticks later");
    check(!b.fills.empty() && b.fills[0].pane == rects[1] && b.views[0].pane == rects[1] && s.present_rect == rects[1],
          "FUN_10001700 first returns B (reverse) and FUN_10004140 moves the view pane");
    check(!b.find("Heat") && !b.find("Range: 500.0m") && s.hud && !s.view_shrunk,
          "the HUD is off for the frame, no labels in state 2; FUN_10004a20 restores DAT_101814a0");
    in.now += 10;
    const auto elapsed = static_cast<std::int32_t>(oracle.next(543 - 10 - 1)) + 10;
    Recorder c;
    draw_native_hud(s, layout, in, {}, c, true, &random);
    const auto t = static_cast<std::int32_t>((static_cast<std::int64_t>(elapsed) << 16) / 543);
    check(c.fills[0].pane == native_rect_lerp(rects[1], rects[0], rects[1], t, 0), "a random elapsed time each frame");
    in.now = end + 1;
    Recorder d;
    draw_native_hud(s, layout, in, {}, d, true, &random);
    (void)oracle.next(543 - 10 - 1);
    check(s.map_glitch == 0 && d.fills[0].pane != NativeHudRect{0, 0, 639, 479},
          "the frame past the end time still shrinks, then the glitch waits again");
    check(random.next(32768) == oracle.next(32768), "the draws follow FUN_1003b6f0's order");

    NativeHudState menu = s;
    menu.map_glitch = 0;
    in.main_menu_open = true;
    NativeRandomSequence quiet, reference;
    Recorder e;
    draw_native_hud(menu, layout, in, {}, e, true, &quiet);
    check(menu.map_glitch == 0 && quiet.next(32768) == reference.next(32768) && e.find("Heat"),
          "FUN_10063960(4): the in-game menu suppresses the glitch without drawing");
    std::cout << "[PASS] FUN_10004280/FUN_10004140/FUN_10004a20 damaged-map glitch\n";
}

void death_view() {
    NativeHudState d;
    native_hud_player_power(d, 4, 100);
    check(d.death_view && d.death_latch && d.camera.mode == 1, "power 4: DAT_101808e8 and FUN_1002d070(1)");
    d.camera.mode = 0;
    native_hud_player_power(d, 4, 101);
    check(d.camera.mode == 0, "DAT_101808fc latches it once");
    NativeHudState e;
    native_hud_player_power(e, 5, 100);
    check(!e.death_view && e.disable_until == 100 + 0x389 && e.camera.mode == 0, "power 5 arms +0x8c first");
    native_hud_player_power(e, 5, 1004);
    check(!e.death_view && e.camera.mode == 4, "camera 4 until +0x8c");
    native_hud_player_power(e, 5, 1005);
    check(e.death_view && e.camera.mode == 4, "then DAT_101808e8; the camera stays 4");
    d.instrument_damage[3] = 2;
    native_hud_restart_player(d);
    check(!d.death_view && !d.death_latch && d.camera.mode == 0 && d.instrument_damage[3] == 0,
          "FUN_100238a0 clears DAT_101808e8/DAT_101808fc and the levels");

    // On the map, DAT_101808e8 forces case 5; camera 1 adds voice 0x11.
    const auto layout = native_hud_layout(nullptr, 320, 200);
    NativeHudState s;
    s.radar_layout = s.radar_request = 4;
    s.radar_previous = 2;
    s.map_view = true;
    native_hud_player_power(s, 4, 100);
    s.camera.frame_mode = s.camera.mode; // FUN_1002cde0 ran the requested mode 1 (DAT_10182970).
    NativeHudInput in;
    in.power_state = 4;
    in.target = 0x1000;
    Recorder r;
    draw_native_hud(s, layout, in, {}, r, true);
    check(!s.map_view && s.radar_request == 2 && !s.events.empty() && s.events.back().id == 0x11,
          "the death view leaves the map with FUN_10030660(0x11)");
    std::cout << "[PASS] FUN_1001b1a0 DAT_101808e8 and the DAT_10182970 leave-voice gate\n";
}


void resolution_variants() {
    // FUN_100023b0: |x + 1 - w| + |y + 1 - h| < 7, else the .bss 0; DAT_101791e8 is 1 at 512x384.
    check(native_hud_resolution(646, 480) == 1 && native_hud_resolution(647, 480) == 0, "distance 6 matches, 7 does not");
    check(native_hud_resolution(1030, 768) == 2 && native_hud_resolution(1024, 775) == 0, "1024x768 window of 7");
    check(native_hud_resolution(800, 600) == 0 && native_hud_resolution(512, 384) == 0, "unmatched sizes keep 0");
    { // Modern displays (a port extension): the HUD laid out for a native mode, drawn scaled.
        for (const auto& [w, h] : {std::pair{320, 200}, {640, 480}, {1024, 768}, {512, 384}, {1920, 1080}})
            check(native_display_hud_mapping(w, h, false).identity, "without modern displays the HUD maps one to one");
        for (const auto& [w, h] : {std::pair{320, 200}, {640, 480}, {1024, 768}, {1026, 770}, {600, 400}})
            check(native_display_hud_mapping(w, h, true).identity, "native sizes and small frames map one to one");
        const auto hd = native_display_hud_mapping(1920, 1080, true);
        check(!hd.identity && hd.width == 1024 && hd.height == 768 && std::abs(hd.scale_x - 1.40625f) < 1e-6f &&
              hd.offset_x == 240 && hd.offset_y == 0, "1920x1080 draws the 1024x768 HUD in its centred 4:3 part");
        const auto uhd = native_display_hud_mapping(3840, 2160, true);
        check(uhd.width == 1024 && std::abs(uhd.scale_y - 2.8125f) < 1e-6f && uhd.offset_x == 480,
              "3840x2160 scales it 2.8125 times");
        const auto wide = native_display_hud_mapping(1280, 720, true);
        check(wide.width == 640 && wide.height == 480 && std::abs(wide.scale_x - 1.5f) < 1e-6f && wide.offset_x == 160,
              "a frame under 768 rows takes the 640x480 HUD");
        const auto block = hd.block(1023, 767);
        check(block[0] == 240 + 1438 && block[2] == 1680 && block[3] == 1080, "the last HUD pixel ends at the 4:3 part's corner");
        check(native_display_hud_mapping(640, 480, true).block(5, 7) == std::array<int, 4>{5, 7, 6, 8},
              "an identity block is one pixel");
    }
    check(native_hud_variant(512, 384) == 1 && native_hud_variant(640, 480) == 1 && native_hud_variant(1024, 768) == 2 &&
          native_hud_variant(800, 600) == 0 && native_hud_variant(513, 384) == 0, "DAT_101791e8 variants");
    const auto layout = native_hud_layout(nullptr, 512, 384);
    check(layout.resolution == 0 && layout.variant == 1, "512x384 layout indices");
    NativeHudState s;
    NativeHudInput in;
    NativeHudPaperdoll doll;
    doll.shape_id = 100;
    Recorder r;
    draw_native_hud(s, layout, in, doll, r);
    bool variant = false, base = false;
    for (const auto& sh : r.shapes) {
        variant |= sh.id == 101;
        base |= sh.id == 100;
    }
    check(variant && !base, "the paperdoll draws base + DAT_101791e8");
    // Instrument 2 level 3 shows the static: SHP 181 + DAT_101791e8.
    s.damage_mode = 3;
    s.instrument_damage[kInstrumentDamage] = 3;
    check(native_hud_add_animation(s, {0, 18, 1, 181}) == 0, "static record");
    Recorder st;
    draw_native_hud(s, layout, in, doll, st);
    check(!st.frames.empty() && st.frames[0].id == 182, "the static draws SHP 181 + DAT_101791e8");
    std::cout << "[PASS] FUN_100023b0 DAT_101791e4/DAT_101791e8 variants\n";
}

void multiplayer_text() {
    // Instrument 16 at (30,70)-(300,170) with text origin {0,0}; font 7 high (h + h/2 = 10), glyphs 6 wide.
    const auto layout = native_hud_layout(nullptr, 320, 200);
    NativeHudState s;
    NativeHudInput in;
    in.net_view = 1;
    s.communication = -1;
    in.tracked = 2;
    in.mechs[2] = {true, 1, 4, 1, "Star1-Mech1"};
    Recorder single;
    draw_native_hud(s, layout, in, {}, single);
    check(!single.find("Tracking: Star1-Mech1 (dead)") && !single.find("Communication"),
          "single player (DAT_101842dc clear) draws no network text");
    s.network = true;
    s.message = "hi";
    Recorder r;
    draw_native_hud(s, layout, in, {}, r);
    const auto at = [](const Recorder& rec, const char* text, std::int32_t x, std::int32_t y, std::uint8_t color) {
        const auto* t = rec.find(text);
        return t && t->x == x && t->y == y && t->color == color;
    };
    const auto has_line = [](const Recorder& rec, std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1,
                              std::uint8_t color) {
        for (const auto& l : rec.lines)
            if (l.x0 == x0 && l.y0 == y0 && l.x1 == x1 && l.y1 == y1 && l.color == color) return true;
        return false;
    };
    check(at(r, "Tracking: Star1-Mech1 (dead)", 30, 70, 0x0b), "tracking line in 0xb for a nonzero alliance");
    check(at(r, "Communication", 30, 80, 0x0e) && has_line(r, 30, 87, 107, 87, 2), "communication title underlined in 2");
    check(at(r, " [Enter] Send to all,    [Esc] to abort", 30, 90, 0x0e), "config +10 clear prompt");
    check(at(r, "hi", 30, 100, 0x0e), "message buffer");
    check(has_line(r, 30, 99, 270, 99, 6) && has_line(r, 30, 108, 270, 108, 6) && has_line(r, 30, 99, 30, 108, 6) &&
          has_line(r, 270, 99, 270, 108, 6), "FUN_10006f40 box 40 'M' wide");
    check(has_line(r, 42, 107, 47, 107, 0x0e), "cursor under the next character");
    in.config_10 = true;
    in.mechs[2].flags = 0;
    in.mechs[2].alliance = 0;
    Recorder team;
    draw_native_hud(s, layout, in, {}, team);
    check(at(team, "Tracking: Star1-Mech1 ", 30, 70, 0x0e), "a living friendly is tracked in 0xe");
    check(at(team, " [Enter] Send to all", 30, 90, 0x0e) && at(team, " CTRL-F  Send to friendly mechs", 30, 97, 0x0e) &&
          at(team, " CTRL-E  Send to enemy mechs", 30, 104, 0x0e) && at(team, " [Esc] to abort", 30, 111, 0x0e) &&
          at(team, "hi", 30, 121, 0x0e), "team prompts one line apart");
    // Player number DAT_1017f0a8 reads slot 0; +0x15 & 0x48 drops the whole prompt.
    in.net_view = 3;
    in.power_state = 4;
    s.hud = false;
    s.communication = 3;
    in.player_slot = 3;
    in.mechs[0] = {true, 1, 0, 0, "Player"};
    Recorder to;
    draw_native_hud(s, layout, in, {}, to);
    check(at(to, "         Waiting for remote players...", 30, 70, 0x0e), "power state 4 with the HUD off still draws it");
    check(at(to, "Communication to Player", 30, 80, 0x0e) && has_line(to, 30, 87, 167, 87, 2) &&
          at(to, " [Enter] to send,    [ESC] to abort", 30, 90, 0x0e) && at(to, "hi", 30, 100, 0x0e),
          "communication to one player");
    in.mechs[0].flags = 0x4000;
    Recorder blocked;
    draw_native_hud(s, layout, in, {}, blocked);
    check(blocked.find("         Waiting for remote players...") && !blocked.find("hi"), "+0x15 & 0x48 returns early");
    in.net_view = 2;
    s.communication = 0;
    in.power_state = 2;
    s.hud = true;
    Recorder regen;
    draw_native_hud(s, layout, in, {}, regen);
    check(at(regen, "Press SPACEBAR to regenerate, or CTRL-Q to exit.", 30, 70, 6) && !regen.find("hi") &&
          regen.lines.size() == r.lines.size() - 6, "regenerate prompt without a message box");
    // Commands 0x42..0x49 only open the prompt when networked.
    NativeHudState cmd;
    check(!native_hud_command(cmd, CommandId::StarmateOneMenu) && cmd.communication == 0, "single-player STARMATE menu");
    cmd.network = true;
    cmd.objectives = true;
    check(native_hud_command(cmd, CommandId::StarmateMenu) && cmd.communication == -1 && !cmd.objectives, "send to all");
    check(native_hud_command(cmd, CommandId::StarmateSevenMenu) && cmd.communication == 7, "send to player 7");
    check(native_hud_command(cmd, CommandId::DisplayObjectives) && cmd.communication == 0 && cmd.objectives,
          "DISPLAY_OBJECTIVES clears DAT_10180388");
    std::cout << "[PASS] FUN_100181d0 instrument 16 network text\n";
}

void kills() {
    // FUN_100186f0 at instrument 25's origin (10,136): networked, no net view, not destroyed.
    const auto layout = native_hud_layout(nullptr, 320, 200);
    NativeHudState s;
    NativeHudInput in;
    in.kills = 3;
    Recorder single;
    draw_native_hud(s, layout, in, {}, single);
    check(!single.find("Kills: 3"), "single player draws no kills");
    s.network = true;
    Recorder r;
    draw_native_hud(s, layout, in, {}, r);
    const auto* t = r.find("Kills: 3");
    check(t && t->x == 10 && t->y == 136, "Kills: %i of DAT_1018034c");
    s.death_view = true; // DAT_101808e8 (FUN_1001b1a0)
    Recorder dead;
    draw_native_hud(s, layout, in, {}, dead);
    s.death_view = false;
    in.net_view = 1;
    Recorder tracking;
    draw_native_hud(s, layout, in, {}, tracking);
    check(!dead.find("Kills: 3") && !tracking.find("Kills: 3"), "DAT_101808e8 and DAT_1018484c hide the count");
    std::cout << "[PASS] FUN_100186f0 kills\n";
}
} // namespace

int main() {
    layout_scaling();
    commands();
    instruments();
    radar();
    map_state();
    transitions();
    map_hooks();
    map_draw();
    power_transitions();
    power_up_weapon_names();
    animations();
    instrument_damage();
    target_placeholders();
    reticle();
    instrument_views();
    objectives();
    radar_math();
    ortho_camera();
    vfx_ellipse();
    draw_queue();
    map_glitch();
    death_view();
    resolution_variants();
    multiplayer_text();
    kills();
    return 0;
}
