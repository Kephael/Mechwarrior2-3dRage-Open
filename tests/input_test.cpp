#include "mech2/input.hpp"

#include <cassert>
#include <cmath>
#include <fstream>
#include <iostream>
#include <string>

namespace {

void test_key_combo_parsing() {
    // Esc
    auto esc = mech2::KeyCombo::parse("Esc");
    assert(esc.modifiers == mech2::KeyModifier::None);
    assert(esc.full_code() == 0x001b);

    // F1
    auto f1 = mech2::KeyCombo::parse("F1");
    assert(f1.modifiers == mech2::KeyModifier::None);
    assert(f1.full_code() == 0x00b1);

    // Single char
    auto c = mech2::KeyCombo::parse("c");
    assert(c.modifiers == mech2::KeyModifier::None);
    assert(c.full_code() == 'c');

    // CTRL+z
    auto ctrl_z = mech2::KeyCombo::parse("CTRL+z");
    assert((ctrl_z.modifiers & mech2::KeyModifier::Ctrl) != mech2::KeyModifier::None);
    assert(ctrl_z.full_code() == (0x0100 + 'z'));

    // Case insensitive modifiers: Ctrl+Alt+x
    auto ca_x = mech2::KeyCombo::parse("Ctrl+Alt+x");
    assert((ca_x.modifiers & mech2::KeyModifier::Ctrl) != mech2::KeyModifier::None);
    assert((ca_x.modifiers & mech2::KeyModifier::Alt) != mech2::KeyModifier::None);
    assert(ca_x.full_code() == (0x0100 + 0x0400 + 'x'));

    // Modifier order variation: Alt+Ctrl+X
    auto ac_x = mech2::KeyCombo::parse("Alt+Ctrl+X");
    assert(ac_x.full_code() == ca_x.full_code());

    // SHIFT+n
    auto shift_n = mech2::KeyCombo::parse("SHIFT+n");
    assert((shift_n.modifiers & mech2::KeyModifier::Shift) != mech2::KeyModifier::None);
    assert(shift_n.full_code() == (0x0200 + 'n'));

    // CTRL+F1
    auto ctrl_f1 = mech2::KeyCombo::parse("CTRL+F1");
    assert(ctrl_f1.full_code() == (0x0100 + 0x00b1));

    // Special keys
    auto pause_key = mech2::KeyCombo::parse("PAUSE");
    assert(pause_key.full_code() == 0x01ff);

    auto bsp_key = mech2::KeyCombo::parse("BSP");
    assert(bsp_key.full_code() == 0x0008);

    std::cout << "test_key_combo_parsing passed.\n";
}

void test_synthetic_gamekey_map() {
    const std::string sample =
        "# Sample MechWarrior II Keyboard Mapping\n"
        "MAIN_MENU       Esc\n"
        "MFD_CYCLE       F1\n"
        "COCKPIT_VIEW    c\n"
        "THROTTLE_FULL   0\n"
        "COCKPIT_RESET_ZOOM CTRL+z\n"
        "EJECT           CTRL+ALT+e\n"
        "REVERSE_DIRECTION BSP\n"
        "REVERSE_DIRECTION `\n"
        "PAUSE_GAME      Alt+p\n"
        "PAUSE_GAME      PAUSE\n";

    const auto map = mech2::InputMap::parse_gamekey_map(sample);
    assert(map.lookup("Esc") == mech2::CommandId::MainMenu);
    assert(map.lookup("esc") == mech2::CommandId::MainMenu);
    assert(map.lookup("F1") == mech2::CommandId::MfdCycle);
    assert(map.lookup("c") == mech2::CommandId::CockpitView);
    assert(map.lookup("0") == mech2::CommandId::ThrottleFull);
    assert(map.lookup("CTRL+z") == mech2::CommandId::CockpitResetZoom);
    assert(map.lookup("ctrl+z") == mech2::CommandId::CockpitResetZoom);
    assert(map.lookup("CTRL+ALT+e") == mech2::CommandId::Eject);
    assert(map.lookup("alt+ctrl+e") == mech2::CommandId::Eject);
    assert(map.lookup("BSP") == mech2::CommandId::ReverseDirection);
    assert(map.lookup("`") == mech2::CommandId::ReverseDirection);
    assert(map.lookup("Alt+p") == mech2::CommandId::PauseGame);
    assert(map.lookup("PAUSE") == mech2::CommandId::PauseGame);
    assert(map.lookup("UnknownKey") == mech2::CommandId::Unknown);

    // Direct keycode table verification (matching MW2.DLL 0x1018c1f8)
    assert(map.lookup_keycode(0x001b) == mech2::CommandId::MainMenu);
    assert(map.lookup_keycode(0x00b1) == mech2::CommandId::MfdCycle);
    assert(map.lookup_keycode(0x017a) == mech2::CommandId::CockpitResetZoom);
    assert(map.lookup_keycode(0x0565) == mech2::CommandId::Eject);

    std::cout << "test_synthetic_gamekey_map passed.\n";
}

void test_synthetic_input_map() {
    const std::string sample =
        "# mw2shell CockPit Config generated map file\n"
        "throttle_plus {\n"
        "    + keyboard Equal\n"
        "}\n"
        "throttle_plus {\n"
        "    + keyboard GreyPlus\n"
        "}\n"
        "throttle_minus {\n"
        "    + keyboard Minus\n"
        "}\n"
        "legs_pan_minus {\n"
        "    + keyboard LeftArrow\n"
        "}\n"
        "legs_pan_minus {\n"
        "    + keyboard GreyLeftArrow\n"
        "    - keyboard Control\n"
        "}\n"
        "pilot_pan_minus {\n"
        "    + keyboard GreyLeftArrow\n"
        "    + keyboard Control\n"
        "}\n"
        "zoom_factor_plus {\n"
        "    + keyboard Z\n"
        "    - keyboard Shift\n"
        "}\n"
        "zoom_factor_minus {\n"
        "    + keyboard Z\n"
        "    + keyboard Shift\n"
        "}\n"
        "weapon_fire {\n"
        "    + keyboard Space\n"
        "}\n"
        "weapon_fire {\n"
        "    + mouse LeftBtn\n"
        "}\n"
        "target_reticle {\n"
        "    + mouse MiddleBtn\n"
        "}\n"
        "torso_pan {\n"
        "    + mouse Left/Right\n"
        "}\n"
        "torso_tilt {\n"
        "    - mouse Down/Up\n"
        "}\n"
        "# analog count = 2\n"
        "# discrete count = 11\n";

    const auto map = mech2::InputMap::parse_input_map(sample);
    assert(map.analog_count() == 2);
    assert(map.discrete_count() == 11);

    // Verify axis bindings
    auto pan_axis = map.get_axis_binding("torso_pan");
    assert(pan_axis.has_value());
    assert(pan_axis->device == "mouse");
    assert(pan_axis->control == "Left/Right");
    assert(pan_axis->scale == 1.0f);

    auto tilt_axis = map.get_axis_binding("torso_tilt");
    assert(tilt_axis.has_value());
    assert(tilt_axis->device == "mouse");
    assert(tilt_axis->control == "Down/Up");
    assert(tilt_axis->scale == -1.0f); // Inverted mouse Y

    // Verify discrete action bindings
    assert(map.has_action_binding("throttle_plus"));
    assert(map.get_action_bindings("throttle_plus").size() == 2);
    assert(map.has_action_binding("legs_pan_minus"));
    assert(map.get_action_bindings("legs_pan_minus").size() == 2);
    assert(map.has_action_binding("pilot_pan_minus"));

    // Verify command lookups mapped from actions
    assert(map.lookup("MiddleBtn") == mech2::CommandId::TargetAtReticle);

    std::cout << "test_synthetic_input_map passed.\n";
}

void test_dispatcher_analog_and_discrete() {
    const std::string sample =
        "throttle_plus {\n"
        "    + keyboard Equal\n"
        "}\n"
        "throttle_minus {\n"
        "    + keyboard Minus\n"
        "}\n"
        "legs_pan_minus {\n"
        "    + keyboard LeftArrow\n"
        "}\n"
        "legs_pan_plus {\n"
        "    + keyboard RightArrow\n"
        "}\n"
        "legs_pan_minus {\n"
        "    + keyboard GreyLeftArrow\n"
        "    - keyboard Control\n"
        "}\n"
        "pilot_pan_minus {\n"
        "    + keyboard GreyLeftArrow\n"
        "    + keyboard Control\n"
        "}\n"
        "zoom_factor_plus {\n"
        "    + keyboard Z\n"
        "    - keyboard Shift\n"
        "}\n"
        "zoom_factor_minus {\n"
        "    + keyboard Z\n"
        "    + keyboard Shift\n"
        "}\n"
        "torso_pan_reset {\n"
        "    + keyboard Keypad5\n"
        "}\n"
        "torso_tilt_reset {\n"
        "    + keyboard Keypad5\n"
        "}\n"
        "weapon_fire {\n"
        "    + keyboard Space\n"
        "}\n"
        "weapon_fire_group_1 {\n"
        "    + keyboard NUMLock\n"
        "}\n"
        "jumpjet_enabled {\n"
        "    + keyboard J\n"
        "}\n"
        "torso_pan {\n"
        "    + mouse Left/Right\n"
        "}\n"
        "torso_tilt {\n"
        "    - mouse Down/Up\n"
        "}\n";

    auto map = mech2::InputMap::parse_input_map(sample);
    mech2::InputDispatcher dispatcher(map);
    dispatcher.set_throttle_rate(2.0f);

    // 1. Test throttle acceleration
    assert(dispatcher.state().throttle == 0.0f);
    dispatcher.set_key_down("Equal", true);
    dispatcher.update(0.25f);
    assert(std::abs(dispatcher.state().throttle - 0.5f) < 0.001f);
    dispatcher.update(0.5f);
    assert(dispatcher.state().throttle == 1.0f); // Clamped at 1.0f
    dispatcher.set_key_down("Equal", false);

    // Throttle deceleration
    dispatcher.set_key_down("Minus", true);
    dispatcher.update(0.25f);
    assert(std::abs(dispatcher.state().throttle - 0.5f) < 0.001f);
    dispatcher.set_key_down("Minus", false);

    // 2. Test rudder (legs pan)
    dispatcher.set_key_down("LeftArrow", true);
    dispatcher.update(0.1f);
    assert(dispatcher.state().rudder == -1.0f);
    dispatcher.set_key_down("LeftArrow", false);
    dispatcher.update(0.1f);
    assert(dispatcher.state().rudder == 0.0f); // Centers on release

    dispatcher.set_key_down("RightArrow", true);
    dispatcher.update(0.1f);
    assert(dispatcher.state().rudder == 1.0f);
    dispatcher.set_key_down("RightArrow", false);
    dispatcher.update(0.1f);
    assert(dispatcher.state().rudder == 0.0f);

    // 3. Test modifier condition with inhibition
    // GreyLeftArrow pressed alone -> legs_pan_minus active, pilot_pan_minus inactive
    dispatcher.set_key_down("GreyLeftArrow", true);
    dispatcher.set_key_down("Control", false);
    dispatcher.update(0.1f);
    assert(dispatcher.is_action_active("legs_pan_minus") == true);
    assert(dispatcher.is_action_active("pilot_pan_minus") == false);

    // GreyLeftArrow + Control pressed together -> pilot_pan_minus active, legs_pan_minus inhibited
    dispatcher.set_key_down("Control", true);
    dispatcher.update(0.1f);
    assert(dispatcher.is_action_active("legs_pan_minus") == false);
    assert(dispatcher.is_action_active("pilot_pan_minus") == true);
    dispatcher.set_key_down("GreyLeftArrow", false);
    dispatcher.set_key_down("Control", false);

    // 4. Test zoom modifier condition with Shift
    dispatcher.set_key_down("Z", true);
    dispatcher.set_key_down("Shift", false);
    dispatcher.update(0.1f);
    assert(dispatcher.is_action_active("zoom_factor_plus") == true);
    assert(dispatcher.is_action_active("zoom_factor_minus") == false);

    dispatcher.set_key_down("Shift", true);
    dispatcher.update(0.1f);
    assert(dispatcher.is_action_active("zoom_factor_plus") == false);
    assert(dispatcher.is_action_active("zoom_factor_minus") == true);
    dispatcher.set_key_down("Z", false);
    dispatcher.set_key_down("Shift", false);

    // 5. Test mouse axis motion and inversion
    dispatcher.set_analog_sensitivity(0.01f);
    dispatcher.set_mouse_delta(10.0f, 5.0f);
    dispatcher.update(0.1f);
    // Left/Right (+): 10.0 * 0.01 = +0.1
    assert(std::abs(dispatcher.state().torso_yaw - 0.1f) < 0.001f);
    // Down/Up (-): 5.0 * 0.01 * (-1.0) = -0.05
    assert(std::abs(dispatcher.state().torso_pitch - (-0.05f)) < 0.001f);

    // Keypad5 reset
    dispatcher.set_key_down("Keypad5", true);
    dispatcher.update(0.1f);
    assert(dispatcher.state().torso_yaw == 0.0f);
    assert(dispatcher.state().torso_pitch == 0.0f);
    dispatcher.set_key_down("Keypad5", false);

    // 6. Test weapons and jumpjets
    assert(!dispatcher.state().fire_primary);
    dispatcher.set_key_down("Space", true);
    dispatcher.update(0.1f);
    assert(dispatcher.state().fire_primary);
    dispatcher.set_key_down("Space", false);
    dispatcher.update(0.1f);
    assert(!dispatcher.state().fire_primary);

    dispatcher.set_key_down("NUMLock", true);
    dispatcher.update(0.1f);
    assert(dispatcher.state().fire_group[0]);
    dispatcher.set_key_down("NUMLock", false);

    dispatcher.set_key_down("J", true);
    dispatcher.update(0.1f);
    assert(dispatcher.state().jumpjets);
    dispatcher.set_key_down("J", false);

    // 7. Test direct command dispatching
    dispatcher.dispatch_command(mech2::CommandId::ThrottleFull);
    assert(dispatcher.state().throttle == 1.0f);
    dispatcher.dispatch_command(mech2::CommandId::ReverseDirection);
    assert(dispatcher.state().throttle == -1.0f);
    dispatcher.dispatch_command(mech2::CommandId::ThrottleStop);
    assert(dispatcher.state().throttle == 0.0f);
    // FUN_10036440: THROTTLE_5 is command 0x1e, (0x1e - 0x1a) / 576 with 1/64 full.
    dispatcher.dispatch_command(mech2::CommandId::Throttle5);
    assert(std::abs(dispatcher.state().throttle - 4.0f / 9.0f) < 1e-6f);
    dispatcher.dispatch_command(mech2::CommandId::ThrottleStop);

    // GAMEKEY control-byte commands pulse for exactly one update.
    dispatcher.dispatch_command(mech2::CommandId::InspectTarget);   // 0x12 -> +0x3a
    dispatcher.dispatch_command(mech2::CommandId::FireWeaponGroup); // 0x9b -> +0x27
    dispatcher.dispatch_command(mech2::CommandId::AddWeaponToGroup3);
    dispatcher.update(0.01f);
    assert(dispatcher.state().designate && dispatcher.state().fire_weapon_group);
    assert(dispatcher.state().add_to_group == 2);
    dispatcher.update(0.01f);
    assert(!dispatcher.state().designate && !dispatcher.state().fire_weapon_group);
    assert(dispatcher.state().add_to_group == -1);

    std::cout << "test_dispatcher_analog_and_discrete passed.\n";
}

void test_corpus_gamekey_map(const std::string& path) {
    std::ifstream file(path);
    if (!file) {
        std::cerr << "Warning: could not open " << path << '\n';
        return;
    }
    std::string content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    const auto map = mech2::InputMap::parse_gamekey_map(content);

    assert(!map.bindings().empty() && "Parsed gamekey.map should have bindings");
    assert(map.bindings().size() >= 50);

    // AI & Views
    assert(map.lookup("Esc") == mech2::CommandId::MainMenu);
    assert(map.lookup("u") == mech2::CommandId::UserMenu);
    assert(map.lookup("F1") == mech2::CommandId::MfdCycle);
    assert(map.lookup("c") == mech2::CommandId::CockpitView);
    assert(map.lookup("CTRL+z") == mech2::CommandId::CockpitResetZoom);
    assert(map.lookup("F10") == mech2::CommandId::OrdinanceView);
    assert(map.lookup("F11") == mech2::CommandId::ToggleHud);
    assert(map.lookup("F12") == mech2::CommandId::DisplayObjectives);

    // Driving
    assert(map.lookup("/") == mech2::CommandId::ResetInputs);
    assert(map.lookup("m") == mech2::CommandId::FeetToTorso);
    assert(map.lookup("1") == mech2::CommandId::ThrottleStop);
    assert(map.lookup("2") == mech2::CommandId::Throttle2);
    assert(map.lookup("9") == mech2::CommandId::Throttle9);
    assert(map.lookup("0") == mech2::CommandId::ThrottleFull);
    assert(map.lookup("`") == mech2::CommandId::ReverseDirection);
    assert(map.lookup("BSP") == mech2::CommandId::ReverseDirection);

    // Targeting & Nav
    assert(map.lookup("t") == mech2::CommandId::NextTarget);
    assert(map.lookup("r") == mech2::CommandId::PrevTarget);
    assert(map.lookup("CTRL+t") == mech2::CommandId::ResetTargetting);
    assert(map.lookup("e") == mech2::CommandId::TargetNearestEnemy);
    assert(map.lookup("f") == mech2::CommandId::TargetFriendly);
    assert(map.lookup("q") == mech2::CommandId::TargetAtReticle);
    assert(map.lookup("i") == mech2::CommandId::InspectTarget);
    assert(map.lookup("n") == mech2::CommandId::NextNavpoint);
    assert(map.lookup("SHIFT+n") == mech2::CommandId::PrevNavpoint);

    // Operations
    assert(map.lookup("CTRL+ALT+e") == mech2::CommandId::Eject);
    assert(map.lookup("CTRL+e") == mech2::CommandId::ToggleAutoeject);
    assert(map.lookup("CTRL+s") == mech2::CommandId::StartupMech);
    assert(map.lookup("s") == mech2::CommandId::ShutdownMech);
    assert(map.lookup("o") == mech2::CommandId::OverrideShutdown);
    assert(map.lookup("a") == mech2::CommandId::ToggleAutopilot);
    assert(map.lookup("v") == mech2::CommandId::ToggleMasc);
    assert(map.lookup("l") == mech2::CommandId::Infrared);
    assert(map.lookup("w") == mech2::CommandId::EnhancedVision);
    assert(map.lookup("Ctrl+Alt+x") == mech2::CommandId::SelfDestruct);

    // Weapons
    assert(map.lookup("SHIFT+1") == mech2::CommandId::AddWeaponToGroup1);
    assert(map.lookup("SHIFT+2") == mech2::CommandId::AddWeaponToGroup2);
    assert(map.lookup("SHIFT+3") == mech2::CommandId::AddWeaponToGroup3);
    assert(map.lookup("\\") == mech2::CommandId::ToggleGroupFire);
    assert(map.lookup("'") == mech2::CommandId::NextWeaponGroup);
    assert(map.lookup(";") == mech2::CommandId::FireWeaponGroup);
    assert(map.lookup("k") == mech2::CommandId::JettisonAmmo);

    // Miscellaneous
    assert(map.lookup("CTRL+ALT+f") == mech2::CommandId::CrackMode);
    assert(map.lookup("Ctrl+p") == mech2::CommandId::DumpGif);
    assert(map.lookup("Alt+p") == mech2::CommandId::PauseGame);
    assert(map.lookup("PAUSE") == mech2::CommandId::PauseGame);
    assert(map.lookup("CTRL+F1") == mech2::CommandId::StarmateMenu);
    assert(map.lookup("Ctrl+Q") == mech2::CommandId::ExitSim);
    assert(map.lookup("ALT+f") == mech2::CommandId::ToggleFramerateMain);

    std::cout << "Successfully verified " << map.bindings().size() << " gamekey.map bindings.\n";
}

void test_corpus_input_map(const std::string& path) {
    std::ifstream file(path);
    if (!file) {
        std::cerr << "Warning: could not open " << path << '\n';
        return;
    }
    std::string content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    const auto map = mech2::InputMap::parse_input_map(content);

    // Verify metadata counts matching INPUT.MAP
    assert(map.analog_count() == 2 && "INPUT.MAP should have 2 analog axes");
    assert(map.discrete_count() == 59 && "INPUT.MAP should have 59 discrete bindings");

    // Verify analog axes
    auto pan_axis = map.get_axis_binding("torso_pan");
    assert(pan_axis.has_value());
    assert(pan_axis->device == "mouse");
    assert(pan_axis->control == "Left/Right");
    assert(pan_axis->scale == 1.0f);

    auto tilt_axis = map.get_axis_binding("torso_tilt");
    assert(tilt_axis.has_value());
    assert(tilt_axis->device == "mouse");
    assert(tilt_axis->control == "Down/Up");
    assert(tilt_axis->scale == -1.0f);

    // Verify discrete bindings presence
    assert(map.has_action_binding("throttle_plus"));
    assert(map.has_action_binding("throttle_minus"));
    assert(map.has_action_binding("legs_pan_minus"));
    assert(map.has_action_binding("legs_pan_plus"));
    assert(map.has_action_binding("torso_pan_minus"));
    assert(map.has_action_binding("torso_pan_plus"));
    assert(map.has_action_binding("torso_tilt_plus"));
    assert(map.has_action_binding("torso_tilt_minus"));
    assert(map.has_action_binding("glance_left"));
    assert(map.has_action_binding("glance_right"));
    assert(map.has_action_binding("jumpjet_enabled"));
    assert(map.has_action_binding("jumpjet_fire_forward"));
    assert(map.has_action_binding("jumpjet_fire_backward"));
    assert(map.has_action_binding("jumpjet_fire_left"));
    assert(map.has_action_binding("jumpjet_fire_right"));
    assert(map.has_action_binding("weapon_fire"));
    assert(map.has_action_binding("weapon_cycle"));
    assert(map.has_action_binding("weapon_fire_group_1"));
    assert(map.has_action_binding("weapon_fire_group_2"));
    assert(map.has_action_binding("weapon_fire_group_3"));
    assert(map.has_action_binding("target_reticle"));
    assert(map.has_action_binding("zoom_factor_plus"));
    assert(map.has_action_binding("zoom_factor_minus"));

    // Verify dispatcher updates driven by real INPUT.MAP
    mech2::InputDispatcher dispatcher(map);

    // 1. Equal / GreyPlus -> throttle_plus
    dispatcher.set_key_down("Equal", true);
    dispatcher.update(0.1f);
    assert(dispatcher.state().throttle > 0.0f);
    dispatcher.set_key_down("Equal", false);

    // 2. Space / LeftBtn -> weapon_fire
    dispatcher.set_key_down("Space", true);
    dispatcher.update(0.1f);
    assert(dispatcher.state().fire_primary);
    dispatcher.set_key_down("Space", false);

    dispatcher.set_mouse_button(0, true);
    dispatcher.update(0.1f);
    assert(dispatcher.state().fire_primary);
    dispatcher.set_mouse_button(0, false);

    // 3. MiddleBtn -> target_reticle
    dispatcher.set_mouse_button(1, true);
    dispatcher.update(0.1f);
    assert(dispatcher.is_action_active("target_reticle"));
    dispatcher.set_mouse_button(1, false);

    // 4. NUMLock -> weapon_fire_group_1
    dispatcher.set_key_down("NUMLock", true);
    dispatcher.update(0.1f);
    assert(dispatcher.state().fire_group[0]);
    dispatcher.set_key_down("NUMLock", false);

    // 5. J -> jumpjet_enabled
    dispatcher.set_key_down("J", true);
    dispatcher.update(0.1f);
    assert(dispatcher.state().jumpjets);
    dispatcher.set_key_down("J", false);

    // 6. LeftArrow -> legs_pan_minus
    dispatcher.set_key_down("LeftArrow", true);
    dispatcher.update(0.1f);
    assert(dispatcher.state().rudder == -1.0f);
    dispatcher.set_key_down("LeftArrow", false);
    dispatcher.update(0.1f);
    assert(dispatcher.state().rudder == 0.0f);

    // 7. Mouse movement
    dispatcher.set_mouse_delta(20.0f, -10.0f);
    dispatcher.update(0.1f);
    assert(dispatcher.state().torso_yaw > 0.0f);
    assert(dispatcher.state().torso_pitch > 0.0f); // Inverted: negative dy -> positive pitch

    // 8. weapon_cycle (type 2, +0x26) pulses on Enter; weapon_fire (type 1) is held.
    dispatcher.set_key_down("Enter", true);
    dispatcher.set_key_down("Space", true);
    dispatcher.update(0.01f);
    assert(dispatcher.state().weapon_cycle && dispatcher.state().fire_primary);
    dispatcher.update(0.01f);
    assert(!dispatcher.state().weapon_cycle && dispatcher.state().fire_primary);
    dispatcher.set_key_down("Enter", false);
    dispatcher.set_key_down("Space", false);
    dispatcher.update(0.01f);
    assert(!dispatcher.state().fire_primary);
    // NUMLock is weapon_fire_group_1 (+0x28), not ADD_WEAPON_TO_GROUP_1.
    dispatcher.set_key_down("NUMLock", true);
    dispatcher.update(0.01f);
    assert(dispatcher.state().fire_group[0] && dispatcher.state().add_to_group == -1);
    dispatcher.set_key_down("NUMLock", false);
    dispatcher.update(0.01f);

    std::cout << "Successfully verified extracted/INPUT.MAP with 2 axes and 59 discrete bindings.\n";
}

} // namespace

int main(int argc, char* argv[]) {
    try {
        test_key_combo_parsing();
        test_synthetic_gamekey_map();
        test_synthetic_input_map();
        test_dispatcher_analog_and_discrete();

        std::string gamekey_path;
        std::string inputmap_path;

        if (argc > 1) {
            gamekey_path = argv[1];
            size_t slash = gamekey_path.find_last_of("/\\");
            std::string dir = (slash != std::string::npos) ? gamekey_path.substr(0, slash + 1) : "";
            inputmap_path = dir + "INPUT.MAP";
        } else {
            gamekey_path = "extracted/GAMEKEY.MAP";
            inputmap_path = "extracted/INPUT.MAP";
        }

        test_corpus_gamekey_map(gamekey_path);
        test_corpus_input_map(inputmap_path);

        std::cout << "All input tests passed successfully.\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Input test failed: " << e.what() << '\n';
        return 1;
    }
}
