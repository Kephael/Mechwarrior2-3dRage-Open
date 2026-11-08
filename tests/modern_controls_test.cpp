#include "mech2/modern_controls.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iostream>

using namespace mech2;
namespace c = native_control;
namespace mi = modern_input;

namespace {
void check(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}

bool near(double a, double b, double tolerance = 1e-3) { return std::abs(a - b) <= tolerance; }

constexpr ModernInput key(char ch) {
    return ch >= '1' && ch <= '9' ? static_cast<ModernInput>(30 + (ch - '1'))
        : ch == '0' ? ModernInput{39} : static_cast<ModernInput>(4 + (ch - 'A'));
}

// The shipped INPUT.MAP's torso and throttle lines: the mouse axes stay at zero (the modern
// controls never feed the cursor), so they must not overwrite the moved positions.
constexpr std::string_view kMap =
    "throttle_plus {\n\t+ keyboard\tEqual\n}\n"
    "torso_pan {\n\t+ mouse\tLeft/Right\n}\n"
    "torso_tilt {\n\t- mouse\tDown/Up\n}\n"
    "torso_pan_reset {\n\t+ keyboard\tKeypad5\n}\n";

struct Rig {
    NativeInput input;
    ModernControls modern;
    std::vector<NativeNpcWeaponSlot> weapons;
    ModernFrameContext context;
    explicit Rig(ControlSettings settings = {}) : modern(std::move(settings)) {
        check(input.parse(kMap), "the cut-down INPUT.MAP parses");
    }
    // One frame: the held actions, FUN_10038c60, then the analog positions.
    void frame(double seconds = 1.0 / 60.0) {
        context.weapons = weapons;
        modern.before_poll(input, context);
        input.poll(3, true);
        modern.after_poll(input, seconds);
    }
    float f(std::uint16_t offset) const { return input.record().f(offset); }
    double throttle() const { return (input.record().b(c::kReverse) ? -64.0 : 64.0) * f(c::kThrottle); }
};

void test_names() {
    check(parse_modern_input("w") == key('W') && modern_input_name(key('W')) == "W", "letters");
    check(parse_modern_input("0") == ModernInput{39} && modern_input_name(30) == "1", "digits");
    check(parse_modern_input("F12") == ModernInput{69} && parse_modern_input("keypad7") == ModernInput{95}, "F keys and keypad");
    check(parse_modern_input("Keypad+") == ModernInput{87} && parse_modern_input("MouseLeft") == mi::kMouseLeft &&
          parse_modern_input("WheelDown") == mi::kWheelDown && !parse_modern_input("Button9"), "named inputs");
    for (ModernInput i = 0; i < 0x220; ++i)
        if (const auto name = modern_input_name(i); !name.empty())
            check(parse_modern_input(name) == i, "every name reads back");
    const auto b = parse_modern_binding("PREV_TARGET", "Shift+T");
    check(b && b->action == ModernAction::Command && b->command == CommandId::PrevTarget && b->modifiers == kModernShift &&
          b->input == key('T'), "a GAMEKEY.MAP command with SHIFT");
    const auto plus = parse_modern_binding("THROTTLE_DECAY", "Ctrl+Keypad+");
    check(plus && plus->input == 87 && plus->modifiers == kModernCtrl, "Keypad+ keeps its own '+'");
    const auto hold = parse_modern_binding("legs_pan_minus", "A");
    check(hold && hold->action == ModernAction::Hold && native_input_actions()[static_cast<std::size_t>(hold->hold)].name == "legs_pan_minus",
          "an INPUT.MAP action");
    const auto preset = parse_modern_binding("THROTTLE_70", "Keypad7");
    check(preset && preset->action == ModernAction::ThrottlePreset && preset->value == 7 &&
          modern_action_name(*preset) == "THROTTLE_70", "throttle presets in tenths");
    check(!parse_modern_binding("THROTTLE_75", "Q") && !parse_modern_binding("NO_SUCH", "Q") &&
          !parse_modern_binding("torso_pan", "Q") && !parse_modern_binding("FULL_STOP", "Nope"),
          "unknown actions, analog actions and unknown inputs are refused");
    check(modern_chord_name(key('K'), kModernShift) == "Shift+K", "chord names");
}

void test_settings() {
    const auto& defaults = default_modern_bindings();
    const auto bound = [&](std::string_view action, std::string_view chord) {
        const auto b = parse_modern_binding(action, chord);
        return b && std::find(defaults.begin(), defaults.end(), *b) != defaults.end();
    };
    check(bound("THROTTLE_UP", "W") && bound("THROTTLE_DOWN", "S") && bound("legs_pan_minus", "A") &&
          bound("legs_pan_plus", "D") && bound("FULL_STOP", "X") && bound("jumpjet_enabled", "Space") &&
          bound("torso_pan_reset", "C") && bound("FEET_TO_TORSO", "F") && bound("FREE_LOOK", "LeftCtrl") &&
          bound("FIRE_GROUP_1", "MouseLeft") && bound("FIRE_GROUP_2", "MouseRight") && bound("FIRE_GROUP_3", "Mouse4") &&
          bound("TARGET_AT_RETICLE", "R") && bound("NEXT_TARGET", "T") && bound("TARGET_FRIENDLY", "Q") &&
          bound("ZOOM_IN", "WheelUp") && bound("COCKPIT_VIEW", "V") && bound("THROTTLE_100", "Keypad0"),
          "the MechWarrior 5: Clans layout");
    for (std::size_t i = 0; i < defaults.size(); ++i)
        for (std::size_t j = i + 1; j < defaults.size(); ++j)
            check(defaults[i].input != defaults[j].input || defaults[i].modifiers != defaults[j].modifiers,
                  "no chord is bound twice");
    check(parse_control_settings("") == ControlSettings{}, "an empty file gives the defaults");
    ControlSettings s;
    s.scheme = ControlScheme::Classic;
    s.mouse_sensitivity = 1.75f;
    s.invert_mouse = true;
    s.throttle_decay = true;
    s.weapon_groups_by_type = false;
    s.mouse_turns_legs = false;
    check(parse_control_settings(format_control_settings(s)) == s, "the settings read back");
    std::vector<std::string> rejected;
    const auto custom = parse_control_settings("scheme=modern\nbind THROTTLE_UP Up\nbind NOPE X\nmouse_sensitivity=-1\n", &rejected);
    check(custom.bindings.size() == 1 && custom.bindings[0].input == 82 && rejected.size() == 2,
          "bind lines replace the defaults; bad lines are reported");
    const auto path = std::filesystem::temp_directory_path() / "mech2_modern_controls_test.cfg";
    save_control_settings(path, s);
    check(load_control_settings(path) == s, "the file round-trips");
    ControlSettings cleared;
    cleared.bindings.clear();
    check(parse_control_settings(format_control_settings(cleared)).bindings.empty(), "a table cleared on purpose stays cleared");
    check(parse_control_settings("bindings=none\nbind THROTTLE_UP Up\n").bindings.size() == 1, "and bind lines still count");
    std::filesystem::remove(path);
    check(load_control_settings(path) == ControlSettings{}, "a missing file gives the defaults");
}

void test_native_extensions() {
    NativeInput input; // No INPUT.MAP: the slots are registered on demand.
    check(input.move_analog("torso_pan", 10.0) && near(input.record().f(c::kTorsoPan), 10.0, 0.01), "a move in degrees");
    for (int i = 0; i < 100; ++i) input.move_analog("torso_pan", 0.004);
    check(near(input.record().f(c::kTorsoPan), 10.4, 0.01), "small moves keep their fractions");
    input.poll(3, true);
    check(near(input.record().f(c::kTorsoPan), 10.4, 0.01), "the poll keeps the position");
    input.move_analog("torso_pan", 500.0);
    check(near(input.record().f(c::kTorsoPan), 90.0, 0.01), "the action's range clamps a move");
    check(input.set_analog("throttle", 0.5 / 64.0) && near(input.record().f(c::kThrottle) * 64.0, 0.5),
          "a set in record units");
    check(input.set_analog("zoom_factor", 2.0) && near(input.record().f(c::kZoomFactor), 2.0), "the zoom factor");
    check(!input.move_analog("weapon_fire", 1.0) && !input.hold_action("torso_pan", true), "the wrong kind is refused");
    check(input.hold_action("legs_pan_plus", true), "a held action");
    input.poll(3, true);
    check(input.record().b(0x7e) == 1 && input.record().f(c::kLegsPan) > 0.0f, "it integrates its analog slot");
    input.hold_action("legs_pan_plus", false);
    input.poll(3, true);
    check(input.record().b(0x7e) == 0 && input.record().f(c::kLegsPan) == 0.0f, "and lets go");
    input.hold_action("inspect_target", true);
    input.poll(3, true);
    check(input.record().b(c::kInspectTarget) == 1, "a pulse action fires once");
    input.poll(3, true);
    check(input.record().b(c::kInspectTarget) == 0, "and not again while held");
    input.poll(3, false);
    input.hold_action("inspect_target", false);
    input.hold_action("jumpjet_enabled", true);
    input.poll(3, false);
    check(input.record().b(c::kJumpjet) == 0, "held actions wait while INPUT.MAP input is off (the menu)");
}

void test_throttle() {
    Rig rig;
    rig.modern.press(key('W'), 'w');
    for (int i = 0; i < 60; ++i) rig.frame();
    check(near(rig.throttle(), 0.75, 0.01), "W raises the throttle 0.75 a second");
    for (int i = 0; i < 60; ++i) rig.frame();
    check(near(rig.throttle(), 1.0), "to full");
    rig.modern.release(key('W'));
    rig.modern.press(key('S'), 's');
    for (int i = 0; i < 200; ++i) rig.frame();
    check(rig.throttle() == 0.0, "S stops at zero");
    rig.modern.release(key('S'));
    rig.modern.press(key('S'), 's');
    for (int i = 0; i < 30; ++i) rig.frame();
    check(near(rig.throttle(), -0.375, 0.01) && rig.input.record().b(c::kReverse) == 1, "pressed again it reverses");
    rig.modern.release(key('S'));
    rig.modern.press(key('X'), 'x');
    rig.frame();
    check(rig.throttle() == 0.0 && rig.input.record().b(c::kReverse) == 0, "X stops");
    rig.modern.release(key('X'));
    rig.modern.press(93, 0); // Keypad5
    rig.frame();
    check(near(rig.throttle(), 0.5), "Keypad5 is 50%");
    rig.modern.release(93);
    rig.modern.press(87, 0); // Keypad+: throttle decay
    rig.modern.release(87);
    check(rig.modern.throttle_decay(), "Keypad+ toggles the decay");
    for (int i = 0; i < 30; ++i) rig.frame();
    check(rig.throttle() == 0.0, "with the decay a released throttle returns to zero");
    // Classic throttle keys keep working: the lever starts from whatever the record holds.
    rig.input.set_analog("throttle", 0.25 / 64.0);
    rig.modern.press(87, 0);
    rig.modern.release(87);
    rig.modern.press(key('W'), 'w');
    rig.frame(0.1);
    check(near(rig.throttle(), 0.325, 0.002), "the lever resumes from the record");
    // High frame rates: 1/1024 record steps must not eat the per-frame moves.
    Rig fast;
    fast.modern.press(key('W'), 'w');
    for (int i = 0; i < 300; ++i) fast.frame(1.0 / 300.0);
    check(near(fast.throttle(), 0.75, 0.002), "300 frames a second ramp as fast");
}

void test_mouse() {
    Rig rig;
    rig.context.twist_limit_deg = 90.0f;
    rig.modern.motion(100.0f, -60.0f);
    rig.frame();
    check(near(rig.f(c::kTorsoPan), 5.0, 0.01) && near(rig.f(c::kTorsoTilt), 3.0, 0.01),
          "the mouse moves the torso 0.05 degree a count, up is up");
    rig.frame();
    check(near(rig.f(c::kTorsoPan), 5.0, 0.01), "the zero mouse axes leave it there");
    rig.modern.press(key('C'), 'c');
    rig.frame();
    rig.frame();
    check(rig.f(c::kTorsoPan) == 0.0f, "C centres the torso (torso_pan_reset)");
    rig.modern.release(key('C'));
    ControlSettings inverted;
    inverted.invert_mouse = true;
    inverted.mouse_sensitivity = 2.0f;
    Rig inv(inverted);
    inv.modern.motion(0.0f, -10.0f);
    inv.frame();
    check(near(inv.f(c::kTorsoTilt), -1.0, 0.01), "invert and sensitivity");
    // FREE_LOOK: the head instead of the torso, reset as it is released.
    rig.modern.press(mi::kLeftCtrl);
    check(rig.modern.free_look() && rig.modern.modifiers() == 0, "Left Ctrl is the free look, not CTRL");
    rig.modern.motion(200.0f, 0.0f);
    rig.frame();
    check(near(rig.f(c::kPilotPan), 10.0, 0.01) && rig.f(c::kTorsoPan) == 0.0f, "the free look turns the head");
    rig.modern.release(mi::kLeftCtrl);
    rig.frame();
    check(rig.input.record().b(c::kPilotPanReset) == 1 && rig.input.record().b(c::kPilotTiltReset) == 1,
          "releasing it resets the look");
    rig.frame();
    check(rig.f(c::kPilotPan) == 0.0f, "on the next poll");
    rig.modern.press(mi::kRightCtrl);
    check(rig.modern.modifiers() == kModernCtrl, "Right Ctrl is CTRL");
    rig.modern.release(mi::kRightCtrl);
}

void test_leg_turns() {
    Rig rig;
    rig.context.twist_limit_deg = 10.0f;
    rig.context.heading_deg = 100.0f;
    rig.frame();
    rig.modern.motion(400.0f, 0.0f); // 20 degrees: 10 to the limit, 10 for the legs.
    rig.frame();
    check(near(rig.f(c::kTorsoPan), 10.0, 0.01), "the torso stops at the twist limit");
    rig.frame();
    check(rig.input.record().b(0x7e) == 1, "the rest turns the legs (legs_pan_plus)");
    rig.context.heading_deg = 106.0f;
    rig.frame();
    check(rig.input.record().b(0x7e) == 1, "until they have turned it");
    rig.context.heading_deg = 110.5f;
    rig.frame();
    check(rig.input.record().b(0x7e) == 0, "then they stop");
    rig.modern.motion(-600.0f, 0.0f); // From +10 to the -10 limit, then 10 more for the legs.
    rig.frame();
    rig.frame();
    check(rig.input.record().b(0x7d) == 1 && near(rig.f(c::kTorsoPan), -10.0, 0.01), "and the other way");
    rig.modern.press(key('D'), 'd');
    rig.frame();
    check(rig.input.record().b(0x7d) == 0 && rig.input.record().b(0x7e) == 1, "the turn keys take over");
    rig.modern.release(key('D'));
    ControlSettings off;
    off.mouse_turns_legs = false;
    Rig plain(off);
    plain.context.twist_limit_deg = 10.0f;
    plain.modern.motion(400.0f, 0.0f);
    plain.frame();
    plain.frame();
    check(plain.input.record().b(0x7e) == 0 && near(plain.f(c::kTorsoPan), 20.0, 0.01),
          "without the option the twist limit is the simulation's (it writes the pan back)");
}

void test_keys() {
    Rig rig;
    check(!rig.modern.press(key('R'), 'r', CommandId::PrevTarget), "R is consumed");
    auto k = rig.modern.next_key();
    check(k && k->first == 'r' && k->second == CommandId::TargetAtReticle, "R targets at the reticle (with its word)");
    check(!rig.modern.press(key('W'), 'w', CommandId::EnhancedVision), "W is consumed");
    k = rig.modern.next_key();
    check(k && k->first == 'w' && k->second == CommandId::Unknown, "its word goes on without ENHANCED_VISION");
    check(rig.modern.press(key('Y'), 'y', CommandId::Unknown) && rig.modern.release(key('Y')), "an unbound key is forwarded");
    check(rig.modern.press(0x29 /* Esc */, 0x1b, CommandId::MainMenu), "Esc stays the original's");
    k = rig.modern.next_key();
    k = rig.modern.next_key();
    check(k && k->first == 0x1b && k->second == CommandId::MainMenu, "with its command");
    rig.modern.release(0x29);
    rig.modern.press(mi::kLeftShift);
    check(rig.modern.modifiers() == kModernShift, "SHIFT");
    check(rig.modern.press(key('1'), 0x231, CommandId::AddWeaponToGroup1), "SHIFT+1 keeps ADD_WEAPON_TO_GROUP_1");
    rig.modern.release(key('1'));
    check(!rig.modern.press(key('T'), 0x274, CommandId::Unknown), "SHIFT+T is bound");
    while ((k = rig.modern.next_key()) && k->second != CommandId::PrevTarget) {}
    check(k.has_value(), "to PREV_TARGET");
    rig.modern.release(key('T'));
    check(!rig.modern.press(key('W'), 0x277, CommandId::Unknown), "SHIFT+W still drives");
    rig.modern.release(key('W'));
    rig.modern.release(mi::kLeftShift);
    rig.context.powered_down = true;
    rig.frame();
    while (rig.modern.next_key()) {}
    rig.modern.press(key('P'), 'p');
    k = rig.modern.next_key();
    check(k && k->second == CommandId::StartupMech, "P starts a shut-down 'Mech");
    rig.modern.release(key('P'));
    rig.context.powered_down = false;
    rig.frame();
    rig.modern.press(key('P'), 'p');
    k = rig.modern.next_key();
    check(k && k->second == CommandId::ShutdownMech, "and shuts down a running one");
    rig.modern.release(key('P'));
    // An open menu takes its keys (a digit with the starmate menu up), and passthrough
    // forwards everything.
    check(rig.modern.press(key('1'), '1', CommandId::ThrottleStop, true), "a menu's digit is forwarded");
    rig.modern.release(key('1'));
    rig.modern.press(key('W'), 'w');
    rig.modern.set_passthrough(true);
    rig.frame();
    check(rig.modern.release(key('W')), "passthrough lets the held keys go");
    check(rig.modern.press(key('A'), 'a', CommandId::ToggleAutopilot), "and forwards new ones");
    rig.modern.release(key('A'));
    rig.modern.set_passthrough(false);
    rig.modern.press(mi::kLeftCtrl);
    check(rig.modern.free_look() && rig.modern.modifiers() == 0 && rig.modern.held_modifiers() == kModernCtrl,
          "Left Ctrl is the free look, still held for CTRL-Q");
    rig.modern.release(mi::kLeftCtrl);
    rig.modern.set_passthrough(true);
    rig.modern.press(mi::kLeftCtrl);
    check(rig.modern.modifiers() == kModernCtrl && !rig.modern.free_look(), "Left Ctrl is CTRL again (CTRL-Q at the prompts)");
    rig.modern.release(mi::kLeftCtrl);
    rig.modern.set_passthrough(false);
    // The wheel and the zoom.
    rig.modern.wheel(2);
    rig.frame();
    check(near(rig.f(c::kZoomFactor), 2.0), "two notches double the zoom");
    rig.modern.wheel(-5);
    rig.frame();
    check(near(rig.f(c::kZoomFactor), 1.0), "down to 1");
    for (const double expected : {2.0, 4.0, 1.0}) {
        rig.modern.press(mi::kMouseMiddle);
        rig.modern.release(mi::kMouseMiddle);
        rig.frame();
        check(near(rig.f(c::kZoomFactor), expected), "the middle button cycles 2, 4, 1");
    }
    rig.modern.press(key('M'), 'm');
    check(rig.modern.take_default_groups() && !rig.modern.take_default_groups(), "M asks for the default groups once");
}

void test_fire_groups() {
    WeaponDef laser, cannon, missile;
    laser.type = WeaponType::Energy;
    cannon.type = WeaponType::Ballistic;
    missile.type = WeaponType::Missile;
    std::vector<NativeNpcWeaponSlot> slots(kNativeWeaponSlots);
    slots[0].weapon = &missile;
    slots[1].weapon = &laser;
    slots[2].weapon = &laser;
    slots[3].weapon = &cannon;
    auto groups = modern_default_weapon_groups(slots);
    check(groups[0] == 2 && groups[1] == 0 && groups[2] == 0 && groups[3] == 1 && groups[4] == 0,
          "energy, ballistic and missile groups");
    slots[3].weapon = nullptr;
    groups = modern_default_weapon_groups(slots);
    check(groups[0] == 1 && groups[1] == 0, "a missing kind gives its group to the next");

    Rig rig;
    rig.weapons.resize(2);
    rig.weapons[0].weapon = &laser;
    rig.weapons[0].group = 0;
    rig.weapons[1].weapon = &cannon;
    rig.weapons[1].group = 1;
    rig.frame();
    check(rig.input.record().b(c::kFireGroup1) == 0, "no trigger without a button");
    rig.modern.press(mi::kMouseLeft);
    rig.frame();
    check(rig.input.record().b(c::kFireGroup1) == 1, "the left button fires group 1");
    rig.weapons[0].cycle.phase = NativeWeaponCycle::Phase::Streaming; // It fired.
    rig.frame();
    check(rig.input.record().b(c::kFireGroup1) == 1, "the trigger stays held while it recycles");
    rig.weapons[0].cycle.phase = NativeWeaponCycle::Phase::Ready;
    rig.frame();
    check(rig.input.record().b(c::kFireGroup1) == 0, "a ready weapon lets the latch go for a frame");
    rig.frame();
    check(rig.input.record().b(c::kFireGroup1) == 1, "and fires again");
    rig.weapons[0].cycle.phase = NativeWeaponCycle::Phase::Cooling;
    rig.modern.press(mi::kMouseRight);
    rig.frame();
    check(rig.input.record().b(c::kFireGroup1) == 0, "both held: the ready group 2 needs a release");
    rig.frame();
    check(rig.input.record().b(c::kFireGroup1 + 1) == 1 && rig.input.record().b(c::kFireGroup1) == 0, "then fires");
    rig.modern.release(mi::kMouseLeft);
    rig.modern.release(mi::kMouseRight);
    rig.frame();
    check(rig.input.record().b(c::kFireGroup1 + 1) == 0, "released");
    rig.weapons[1].ammo_rounds = 0;
    rig.weapons[1].cycle.phase = NativeWeaponCycle::Phase::Ready;
    rig.modern.press(mi::kMouseRight);
    rig.frame();
    check(rig.input.record().b(c::kFireGroup1 + 1) == 0, "an empty weapon is not ready");
}

} // namespace

// The in-game menu's rows: applied under a running ModernControls, pressed inputs intact.
void test_menu_options() {
    check(modern_mouse_sensitivities(1.0f).size() == 9 && modern_mouse_sensitivities(1.0f)[3] == 1.0f, "the menus' sensitivities");
    const auto custom = modern_mouse_sensitivities(1.1f);
    check(custom.size() == 10 && custom[4] == 1.1f, "another sensitivity takes its place among them");
    check(format_mouse_sensitivity(1.25f) == "1.25" && format_mouse_sensitivity(0.5f) == "0.50", "two decimals");

    Rig rig;
    auto& controls = rig.modern;
    const auto bound = controls.settings().bindings;
    check(controls.press(key('W')) == false, "W drives");
    auto next = controls.settings();
    next.mouse_sensitivity = 2.0f;
    next.invert_mouse = true;
    next.throttle_decay = true;
    next.mouse_turns_legs = false;
    next.weapon_groups_by_type = false;
    next.bindings.clear();
    next.scheme = ControlScheme::Classic;
    controls.set_options(next);
    check(controls.settings().mouse_sensitivity == 2.0f && controls.settings().invert_mouse && controls.throttle_decay() &&
          !controls.settings().mouse_turns_legs && !controls.settings().weapon_groups_by_type, "the options apply");
    check(controls.settings().bindings == bound && controls.settings().scheme == ControlScheme::Modern,
          "the bindings and scheme stay for the pressed inputs");
    check(controls.release(key('W')) == false, "W lets go of its binding");
    next.throttle_decay = false;
    controls.set_options(next);
    check(!controls.throttle_decay(), "the decay turns off");
    rig.frame();
    const float pan = rig.f(c::kTorsoPan), tilt = rig.f(c::kTorsoTilt);
    controls.motion(100.0f, 100.0f);
    rig.frame();
    check(near(rig.f(c::kTorsoPan) - pan, 100.0 * kModernDegreesPerCount * 2.0, 0.01), "the new sensitivity moves the torso");
    check(near(rig.f(c::kTorsoTilt) - tilt, 100.0 * kModernDegreesPerCount * 2.0, 0.01), "and inverted, down pitches up");
}

int main() {
    test_names();
    test_settings();
    test_native_extensions();
    test_throttle();
    test_mouse();
    test_leg_turns();
    test_keys();
    test_fire_groups();
    test_menu_options();
    std::cout << "modern controls tests passed\n";
    return 0;
}
