#include "mech2/native_input.hpp"

#include <array>
#include <cmath>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

using namespace mech2;
namespace c = native_control;

void check(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(what);
}

bool near(float a, float b) { return std::fabs(a - b) <= 1e-6f * std::max(1.0f, std::fabs(b)); }

// A cut-down INPUT.MAP in the shipped format.
constexpr std::string_view kMap =
    "# comment line\n"
    "throttle_plus {\n\t+ keyboard\tEqual\n}\n"
    "throttle_minus {\n\t+ keyboard\tMinus\n}\n"
    "legs_pan_minus {\n\t+ keyboard\tGreyLeftArrow\n\t- keyboard\tControl\n}\n"
    "torso_pan_reset {\n\t+ keyboard\tKeypad5\n}\n"
    "torso_tilt_reset {\n\t+ keyboard\tKeypad5\n}\n"
    "zoom_factor_minus {\n\t+ keyboard\tZ\n\t+ keyboard\tShift\n}\n"
    "zoom_factor_plus {\n\t+ keyboard\tZ\n\t- keyboard\tShift\n}\n"
    "weapon_fire {\n\t+ keyboard\tSpace\n}\n"
    "weapon_cycle {\n\t+ keyboard\tEnter\n}\n"
    "target_reticle {\n\t+ mouse\tMiddleBtn\n}\n"
    "torso_pan {\n\t+ mouse\tLeft/Right\n}\n"
    "torso_tilt {\n\t- mouse\tDown/Up\n}\n"
    "weapon_fire {\n\t+ joystick1\tButton1\n}\n";

void test_tables() {
    const auto actions = native_input_actions();
    check(actions.size() == 87, "87 actions in 0x1018a850");
    const int throttle = native_input_action("THROTTLE");
    check(throttle == 9, "case-insensitive throttle lookup");
    const auto& t = actions[static_cast<std::size_t>(throttle)];
    check(t.offset == 0x58 && t.type == 0 && t.maximum == 1024 && t.accel_shift == 6 && t.output_shift == 16,
          "throttle {0x1008de58, 0..1024, 6, 16}");
    check(actions[86].name == "menu_abort" && actions[86].offset == 0x0f, "last entry menu_abort");
    check(native_keyboard_controls().size() == 121, "0x79 keyboard controls");
    check(native_keyboard_controls()[12] == "Equal" && native_keyboard_controls()[75] == "Keypad5", "scancode names");
    // Extended remap 0x10185288: grey up arrow and right control.
    check(native_keyboard_scancode(0x48, true) == 0x5f && native_keyboard_controls()[0x5e] == "GreyUpArrow",
          "extended up arrow");
    check(native_keyboard_scancode(0x1d, true) == 0x70 && native_keyboard_controls()[0x6f] == "RightCtrl",
          "extended right control");
    check(native_keyboard_scancode(0x48, false) == 0x48, "keypad 8 is UpArrow");
    // 0x10185088 words; others are the lowercased MapVirtualKey character.
    check(native_virtual_key_word(0x70, 0) == 0xb1, "F1");
    check(native_virtual_key_word(0x41, 'A') == 'a', "letters lowercase");
    check(native_virtual_key_word(0x26, 0) == 0xc6 && native_virtual_key_word(0x68, 0) == 0xc6, "up and keypad 8");
    check(native_virtual_key_word(0xba, ';') == ';', "OEM characters");
    check(native_virtual_key_word(0x10, 0) == 0, "shift alone queues nothing");
    // FUN_10039c10.
    check(native_joystick_axis(1000, 100, 0, 2.0) == 1800, "joystick positive");
    check(native_joystick_axis(-50, 100, 0, 2.0) == 0, "joystick dead zone");
    check(native_joystick_axis(-1000, 100, 0, 100.0) == -0x10000, "joystick clamp");
}

NativeInput loaded(int joysticks = 0) {
    NativeInput input(joysticks);
    std::string error;
    check(input.parse(kMap, &error), "parse");
    return input;
}

void test_parse() {
    const auto input = loaded();
    // Keyboard and mouse open; joystick1 is absent and its block drops (last control unknown).
    check(input.devices().size() == 3 && input.devices()[2].name == "joystick1" && !input.devices()[2].enabled,
          "joystick1 registered as absent");
    check(input.bindings().size() == 10, "ten discrete blocks");
    // Analog slots: throttle, legs_pan_delta, zoom_factor (registered by their held _plus/_minus
    // blocks) then the torso_pan / torso_tilt mouse axes; _reset blocks register none.
    check(input.slots().size() == 5 && input.descriptors().size() == 5, "five analog slots");
    check(input.has_analog(c::kThrottle) && input.has_analog(c::kLegsPan) && input.has_analog(c::kTorsoPan),
          "analog targets");
    const auto& throttle = input.descriptors()[0];
    check(throttle.initial == -0x10000 && throttle.plus == 0x72 && throttle.minus == 0x73 && throttle.set == 0x74 &&
              throttle.reset == -1, "throttle descriptor");
    const auto& legs = input.descriptors()[1];
    check(legs.delta && legs.initial == 0 && legs.plus == 0x7e && legs.minus == 0x7d, "legs_pan_delta descriptor");
    NativeInput joy = loaded(1);
    check(joy.bindings().size() == 11 && joy.devices()[2].enabled, "joystick1 present");
}

void test_throttle_keys() {
    auto input = loaded();
    input.poll(6, true);
    check(input.record().f(c::kThrottle) == 0.0f, "throttle at rest");
    check(input.hold("Equal"), "hold Equal");
    // Velocity 18 << 6 = 1152; position -65536 + 1152; (1024 * 1152 / 2) >> 16 = 9.
    input.poll(6, true);
    check(near(input.controls().throttle, 9.0f * 64.0f / 65536.0f), "first accelerated step");
    // Velocity 2304; position -62080; (1024 * 3456 / 2) >> 16 = 27.
    input.poll(6, true);
    check(near(input.controls().throttle, 27.0f * 64.0f / 65536.0f), "second accelerated step");
    input.hold("Equal", false);
    input.poll(6, true);
    check(near(input.controls().throttle, 27.0f * 64.0f / 65536.0f), "position holds on release");
    check(input.descriptors()[0].velocity == 0, "velocity cleared");
    // THROTTLE_5: 4 * 0.0017361111 now, then the _set byte converts it to a position:
    // trunc(f * 65536 + 0.5) = 455, 455 << 16 -> position -7296, output 455.
    check(input.command(CommandId::Throttle5), "throttle preset");
    check(near(input.controls().throttle, 4.0f * 0.0017361111f * 64.0f), "preset float");
    input.poll(6, true);
    check(input.descriptors()[0].position == -7296, "preset position");
    check(input.record().f(c::kThrottle) == 455.0f / 65536.0f, "preset output");
    check(input.record().b(c::kThrottleSet) == 0, "set byte cleared");
    input.command(CommandId::ReverseDirection);
    check(input.controls().throttle < 0.0f, "reverse toggles the sign");
    input.command(CommandId::ReverseDirection);
    check(input.controls().throttle > 0.0f, "reverse toggles back");
}

void test_legs_delta() {
    auto input = loaded();
    // GreyLeftArrow (extended 0x4b -> bit 0x60) without Control: legs_pan_minus.
    input.key_down(0x4b, true);
    input.poll(6, true);
    // The delta descriptor's velocity is its position: -2304, then -2304 + -2304.
    // (2048 * (-4608 + 65536)) / 2 - 1024 * 65536 = -72 * 65536.
    check(near(input.controls().rudder, -72.0f / 1024.0f), "first rudder step");
    input.poll(6, true);
    check(near(input.controls().rudder, -216.0f / 1024.0f), "second rudder step");
    input.key_down(0x1d, false); // LeftControl blocks the binding ('- keyboard Control').
    input.poll(6, true);
    check(input.controls().rudder == 0.0f, "control releases the rudder (delta self-centres)");
    input.key_up(0x1d, false, 0);
    input.key_up(0x4b, true, 0);
}

void test_conditions_and_pulses() {
    auto input = loaded();
    input.poll(6, true);
    input.hold("Z");
    input.poll(6, true); // zoom_factor_plus: Z and not Shift.
    check(input.record().b(0x46) == 1 && input.record().b(0x47) == 0, "zoom plus");
    input.hold("LeftShift"); // Sets bit 41 and the Shift bit 118.
    input.poll(6, true);
    check(input.key_bit(118) && input.record().b(0x46) == 0 && input.record().b(0x47) == 1, "zoom minus");
    input.hold("LeftShift", false);
    input.hold("Z", false);
    input.hold("Enter");
    input.poll(6, true);
    check(input.controls().weapon_cycle, "pulse on the first poll");
    input.poll(6, true);
    check(!input.controls().weapon_cycle, "pulse once while held");
    input.hold("Space");
    input.poll(6, true);
    input.poll(6, true);
    check(input.controls().fire_primary, "held while down");
    input.poll(6, false); // DAT_1018548c clear: only menu_ bindings run.
    check(!input.controls().fire_primary, "disabled input");
    // An Alt key stops the keyboard poll copying (bit 120), so Space stays down.
    input.key_down(0x38, false);
    input.hold("Space", false);
    input.poll(6, true);
    check(input.controls().fire_primary, "alt freezes keyboard state");
    input.key_up(0x38, false, 0);
    input.poll(6, true);
    check(!input.controls().fire_primary, "released after alt");
}

void test_mouse_and_reset() {
    auto input = loaded();
    input.mouse(480, 120, 640, 480, false, false, false, true); // First active poll centres.
    check(input.take_recentres().size() == 2, "initial centring");
    input.poll(6, true);
    check(input.record().f(c::kTorsoPan) == 0.0f && input.record().f(c::kTorsoTilt) == 0.0f, "centred");
    // Left/Right (960 - 640) * 65536 / 640 = 32768 -> 45 degrees; Down/Up -32768, negated -> 30.
    input.mouse(480, 120, 640, 480, false, true, false, true);
    input.poll(6, true);
    check(input.record().f(c::kTorsoPan) == 45.0f, "mouse pan");
    check(input.record().f(c::kTorsoTilt) == 30.0f, "mouse tilt");
    const auto commands = input.record_commands();
    check(commands.size() == 1 && commands[0] == CommandId::TargetAtReticle, "middle button targets");
    check(input.controls().torso_pan_deg == 45.0f, "controls carry absolute torso degrees");
    // Keypad5 resets both torso descriptors and recentres their mouse axes.
    input.hold("Keypad5");
    input.poll(6, true);
    check(input.record().f(c::kTorsoPan) == 0.0f && input.record().f(c::kTorsoTilt) == 0.0f, "reset");
    check(input.take_recentres().size() == 2, "reset recentres both axes");
    input.hold("Keypad5", false);
    input.mouse(320, 240, 640, 480, false, false, false, true);
    input.poll(6, true);
    input.poll(6, true);
    check(input.record().f(c::kTorsoPan) == 0.0f, "stays centred");
    // Leaving the window clears buttons and the next activation centres again.
    (void)input.take_recentres();
    input.mouse(0, 0, 640, 480, true, true, true, false);
    check(input.devices()[1].buttons[0] == 0, "inactive buttons");
    input.mouse(0, 0, 640, 480, false, false, false, true);
    check(input.take_recentres().size() == 2, "recentred on activation");
}

void test_key_ring() {
    auto input = loaded();
    input.key_down(0x2c, false);
    input.key_up(0x2c, false, 'z' | 0x100);
    input.key_up(0x02, false, '1');
    input.poll(6, true);
    check(input.key_word() == ('z' | 0x100), "first word");
    input.poll(6, true);
    check(input.key_word() == '1', "one word per poll");
    input.poll(6, true);
    check(input.key_word() == 0, "empty ring");
    check(input.command(CommandId::AddWeaponToGroup2) && input.controls().add_to_group == 1, "add to group");
    check(input.controls().add_to_group == -1, "add to group is one update");
    check(!input.command(CommandId::NextTarget), "targeting stays with the simulation");
}

void test_original(const std::string& directory) {
    std::ifstream map(directory + "/INPUT.MAP", std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(map)), std::istreambuf_iterator<char>());
    std::ifstream std_file(directory + "/GIDDI/MOUSE.STD", std::ios::binary);
    const std::string mouse((std::istreambuf_iterator<char>(std_file)), std::istreambuf_iterator<char>());
    NativeInput input;
    std::string error;
    check(input.load(text, [&](std::string_view device) -> std::optional<std::string> {
        if (device == "mouse") return mouse;
        return std::nullopt;
    }, &error), "shipped INPUT.MAP");
    // 59 discrete blocks plus MOUSE.STD menu_enter / menu_abort.
    check(input.bindings().size() == 61, "61 discrete bindings");
    // throttle, legs_pan_delta, torso_pan, torso_tilt, pilot_pan, eyepoint_pan_delta, pilot_tilt,
    // track_height_delta, zoom_factor, track_distance_delta, then menu_item and menu_value.
    check(input.slots().size() == 12, "12 analog slots");
    check(input.devices().size() == 2, "keyboard and mouse");
    input.poll(6, true);
    check(input.record().f(c::kZoomFactor) == 1.0f, "zoom default 1");
    input.hold("PageDown"); // torso_pan_plus
    input.poll(6, true);
    // Velocity 18 << 3 = 144; (180 * (144 + 65536)) / 2 - 90 * 65536 = 12960 -> 12960 / 65536.
    check(input.record().f(c::kTorsoPan) == 12960.0f / 65536.0f, "keyboard torso pan");
}

} // namespace

int main(int argc, char** argv) {
    try {
        test_tables();
        test_parse();
        test_throttle_keys();
        test_legs_delta();
        test_conditions_and_pulses();
        test_mouse_and_reset();
        test_key_ring();
        if (argc > 1) test_original(argv[1]);
    } catch (const std::exception& e) {
        std::cerr << "native_input_test: " << e.what() << '\n';
        return 1;
    }
    std::cout << "native_input_test passed\n";
    return 0;
}
