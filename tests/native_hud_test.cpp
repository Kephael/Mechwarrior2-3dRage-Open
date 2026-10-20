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
    struct Frame { std::int32_t id, frame, x, y; };
    std::vector<Text> texts;
    std::vector<Frame> frames;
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
    in.kills = 0;
    in.objectives = {{0, 2, true, "Only"}};
    Recorder done;
    draw_native_hud(s, layout, in, {}, done);
    check(done.find("Successful at 00:04:10") && done.find("Primary: ") && !done.find("Secondary: "),
          "mission result; a lone networked secondary is labelled primary");
    std::cout << "[PASS] LAB_10017f40/FUN_10017a90 mission objectives\n";
}

} // namespace

int main() {
    layout_scaling();
    commands();
    instruments();
    radar();
    animations();
    instrument_damage();
    objectives();
    return 0;
}
