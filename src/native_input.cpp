#include "mech2/native_input.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace mech2 {
namespace {

// Table 0x1018a850.
constexpr NativeInputAction kActions[] = {
    {"torso_tilt", 0x50, 0, 0, -60, 60, 4, 0},
    {"torso_tilt_plus", 0x66, 1, 0, 0, 0, 0, 0},
    {"torso_tilt_minus", 0x67, 1, 0, 0, 0, 0, 0},
    {"torso_tilt_reset", 0x68, 1, 0, 0, 0, 0, 0},
    {"torso_pan", 0x54, 0, 0, -90, 90, 3, 0},
    {"torso_pan_plus", 0x69, 1, 0, 0, 0, 0, 0},
    {"torso_pan_minus", 0x6a, 1, 0, 0, 0, 0, 0},
    {"torso_pan_set", 0x6b, 1, 0, 0, 0, 0, 0},
    {"torso_pan_reset", 0x6c, 1, 0, 0, 0, 0, 0},
    {"throttle", 0x58, 0, 0, 0, 1024, 6, 16},
    {"legs_pan_delta", 0x60, 0, 0, -1024, 1024, 7, 0},
    {"jumpjet_enabled", 0x6d, 1, 0, 0, 0, 0, 0},
    {"jumpjet_fire_left", 0x6e, 1, 0, 0, 0, 0, 0},
    {"jumpjet_fire_right", 0x6f, 1, 0, 0, 0, 0, 0},
    {"jumpjet_fire_forward", 0x70, 1, 0, 0, 0, 0, 0},
    {"jumpjet_fire_backward", 0x71, 1, 0, 0, 0, 0, 0},
    {"throttle_plus", 0x72, 1, 0, 0, 0, 0, 0},
    {"throttle_minus", 0x73, 1, 0, 0, 0, 0, 0},
    {"throttle_set", 0x74, 1, 0, 0, 0, 0, 0},
    {"weapon_fire", 0x75, 1, 0, 0, 0, 0, 0},
    {"weapon_cycle", 0x76, 2, 0, 0, 0, 0, 0},
    {"weapon_fire_group", 0x77, 1, 0, 0, 0, 0, 0},
    {"weapon_fire_group_1", 0x78, 1, 0, 0, 0, 0, 0},
    {"weapon_fire_group_2", 0x79, 1, 0, 0, 0, 0, 0},
    {"weapon_fire_group_3", 0x7a, 1, 0, 0, 0, 0, 0},
    {"weapon_cycle_group", 0x7b, 2, 0, 0, 0, 0, 0},
    {"toggle_group_fire", 0x7c, 2, 0, 0, 0, 0, 0},
    {"legs_pan_minus", 0x7d, 1, 0, 0, 0, 0, 0},
    {"legs_pan_plus", 0x7e, 1, 0, 0, 0, 0, 0},
    {"advance_nav", 0x80, 2, 0, 0, 0, 0, 0},
    {"previous_nav", 0x81, 2, 0, 0, 0, 0, 0},
    {"reset_nav", 0x82, 2, 0, 0, 0, 0, 0},
    {"advance_target", 0x83, 2, 0, 0, 0, 0, 0},
    {"previous_target", 0x84, 2, 0, 0, 0, 0, 0},
    {"reset_target", 0x85, 2, 0, 0, 0, 0, 0},
    {"target_reticle", 0x86, 2, 0, 0, 0, 0, 0},
    {"target_friendly", 0x87, 2, 0, 0, 0, 0, 0},
    {"nearest_enemy", 0x88, 2, 0, 0, 0, 0, 0},
    {"target_last_shot", 0x89, 2, 0, 0, 0, 0, 0},
    {"inspect_target", 0x8a, 2, 0, 0, 0, 0, 0},
    {"advance_gamepiece", 0x8f, 2, 0, 0, 0, 0, 0},
    {"previous_gamepiece", 0x90, 2, 0, 0, 0, 0, 0},
    {"reset_gamepiece", 0x91, 2, 0, 0, 0, 0, 0},
    {"advance_gamething", 0x8c, 2, 0, 0, 0, 0, 0},
    {"previous_gamething", 0x8d, 2, 0, 0, 0, 0, 0},
    {"reset_gamething", 0x8e, 2, 0, 0, 0, 0, 0},
    {"self_destruct", 0x93, 2, 0, 0, 0, 0, 0},
    {"autopilot", 0x92, 2, 0, 0, 0, 0, 0},
    {"pilot_tilt", 0x10, 0, 0, -60, 60, 5, 0},
    {"pilot_tilt_plus", 0x30, 1, 0, 0, 0, 0, 0},
    {"pilot_tilt_minus", 0x31, 1, 0, 0, 0, 0, 0},
    {"pilot_tilt_reset", 0x32, 1, 0, 0, 0, 0, 0},
    {"pilot_pan", 0x14, 0, 0, -70, 70, 5, 0},
    {"pilot_pan_plus", 0x33, 1, 0, 0, 0, 0, 0},
    {"pilot_pan_minus", 0x34, 1, 0, 0, 0, 0, 0},
    {"pilot_pan_reset", 0x35, 1, 0, 0, 0, 0, 0},
    {"glance_left", 0x36, 1, 0, 0, 0, 0, 0},
    {"glance_right", 0x37, 1, 0, 0, 0, 0, 0},
    {"glance_up", 0x38, 1, 0, 0, 0, 0, 0},
    {"glance_down", 0x39, 1, 0, 0, 0, 0, 0},
    {"eyepoint_tilt", 0x18, 0, 0, -16, 16, 4, 0},
    {"eyepoint_tilt_plus", 0x3a, 1, 0, 0, 0, 0, 0},
    {"eyepoint_tilt_minus", 0x3b, 1, 0, 0, 0, 0, 0},
    {"eyepoint_tilt_reset", 0x3c, 1, 0, 0, 0, 0, 0},
    {"eyepoint_pan_delta", 0x1c, 0, 0, -72, 72, 4, 0},
    {"eyepoint_pan_plus", 0x3d, 1, 0, 0, 0, 0, 0},
    {"eyepoint_pan_minus", 0x3e, 1, 0, 0, 0, 0, 0},
    {"eyepoint_pan_reset", 0x3f, 1, 0, 0, 0, 0, 0},
    {"eyepoint_slide_delta", 0x20, 0, 0, -3600, 3600, 6, 0},
    {"eyepoint_slide_plus", 0x40, 1, 0, 0, 0, 0, 0},
    {"eyepoint_slide_minus", 0x41, 1, 0, 0, 0, 0, 0},
    {"track_distance_delta", 0x24, 0, 0, -3600, 3600, 6, 0},
    {"track_distance_plus", 0x42, 1, 0, 0, 0, 0, 0},
    {"track_distance_minus", 0x43, 1, 0, 0, 0, 0, 0},
    {"track_height_delta", 0x28, 0, 0, -3600, 3600, 6, 0},
    {"track_height_plus", 0x44, 1, 0, 0, 0, 0, 0},
    {"track_height_minus", 0x45, 1, 0, 0, 0, 0, 0},
    {"zoom_factor", 0x2c, 0, 1, 1, 4, 6, 0},
    {"zoom_factor_plus", 0x46, 1, 0, 0, 0, 0, 0},
    {"zoom_factor_minus", 0x47, 1, 0, 0, 0, 0, 0},
    {"zoom_factor_reset", 0x48, 1, 0, 0, 0, 0, 0},
    {"menu_item", 0x00, 0, 0, -1, 1, 4, 0},
    {"menu_item_reset", 0x0a, 1, 0, 0, 0, 0, 0},
    {"menu_value", 0x04, 0, 0, -1, 1, 4, 0},
    {"menu_value_reset", 0x0d, 1, 0, 0, 0, 0, 0},
    {"menu_enter", 0x0e, 2, 0, 0, 0, 0, 0},
    {"menu_abort", 0x0f, 2, 0, 0, 0, 0, 0},
};

// Keyboard button names 0x10184cb8 ('*' marks keys INPUT.MAP cannot name).
constexpr std::string_view kKeyboard[] = {
    "*Esc", "*One", "*Two", "*Three", "*Four", "*Five", "*Six", "*Seven",
    "*Eight", "*Nine", "*Zero", "Minus", "Equal", "*Backspace", "Tab", "*Q",
    "*W", "*E", "*R", "*T", "Y", "*U", "*I", "*O",
    "*P", "LeftBracket", "RightBracket", "Enter", "LeftControl", "*A", "*S", "D",
    "*F", "G", "H", "J", "*K", "*L", "*Semicolon", "*Quote",
    "*BackQuote", "LeftShift", "*BackSlash", "Z", "*X", "*C", "*V", "*B",
    "*N", "*M", "Comma", "Period", "*Slash", "RightShift", "GreyStar", "",
    "Space", "CAPSLock", "*F1", "*F2", "*F3", "*F4", "*F5", "*F6",
    "*F7", "*F8", "*F9", "*F10", "NUMLock", "ScrollLock", "Home", "UpArrow",
    "PageUp", "GreyMinus", "LeftArrow", "Keypad5", "RightArrow", "GreyPlus", "End", "DownArrow",
    "PageDown", "Insert", "Delete", "SYSREQ", "KeypadEnter", "LeftBackSlash", "*F11", "F12",
    "GreySlash", "PA1", "F13", "F14", "F15", "GreyHome", "GreyUpArrow", "GreyPageUp",
    "GreyLeftArrow", "GreyRightArrow", "GreyEnd", "GreyDownArrow", "GreyPageDown", "GreyInsert", "GreyDelete", "F21",
    "F22", "F23", "F24", "UNNAMED_1", "EraseEOF", "", "CopyPlay", "RightCtrl",
    "", "CRSel", "", "EXSel", "UNAMED_2", "Clear", "Shift", "Control",
    "",
};

// Extended scancode remap 0x10185288 (index = scancode).
constexpr std::uint8_t kExtended[0x59] = {
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0x55, 0x70, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0x59, 0, 0, 0x71, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x45, 0,
    0x5e, 0x5f, 0x60, 0, 0x61, 0, 0x62, 0, 0x63, 0x64, 0x65, 0x66, 0x67, 0, 0, 0, 0x57, 0x58};

// Virtual key words 0x10185088 (index = VK); zero entries use MapVirtualKey(vk, 2).
constexpr std::pair<std::uint8_t, std::uint16_t> kVirtualKeys[] = {
    {0x08, 0x08}, {0x09, 0x09}, {0x0d, 0x0d}, {0x13, 0x1ff}, {0x1b, 0x1b}, {0x20, 0x20},
    {0x21, 0xc4}, {0x22, 0xc5}, {0x23, 0xc3}, {0x24, 0xc2}, {0x25, 0xc9}, {0x26, 0xc6},
    {0x27, 0xc8}, {0x28, 0xc7}, {0x2d, 0xc0}, {0x2e, 0xc1}, {0x60, 0xc0}, {0x61, 0xc3},
    {0x62, 0xc7}, {0x63, 0xc5}, {0x64, 0xc9}, {0x66, 0xc8}, {0x67, 0xc2}, {0x68, 0xc6},
    {0x69, 0xc4}, {0x6a, 0xcb}, {0x6b, 0xcd}, {0x6d, 0xcc}, {0x6e, 0x2e}, {0x6f, 0xca},
    {0x70, 0xb1}, {0x71, 0xb2}, {0x72, 0xb3}, {0x73, 0xb4}, {0x74, 0xb5}, {0x75, 0xb6},
    {0x76, 0xb7}, {0x77, 0xb8}, {0x78, 0xb9}, {0x79, 0xba}, {0x7a, 0xbb}, {0x7b, 0xbc}};
// Digits 0x30..0x39 and letters 0x41..0x5a map to '0'..'9' and 'a'..'z', as their characters do.

constexpr std::string_view kMouseAxes[] = {"Down/Up", "Left/Right"};
constexpr std::string_view kMouseButtons[] = {"LeftBtn", "MiddleBtn", "RightBtn"};
constexpr std::string_view kJoystickAxes[] = {"Down/Up", "Left/Right", "Throttle", "Rudder", "5thAxis", "6thAxis"};
constexpr int kJoystickButtons = 32; // joyGetPosEx dwButtons.
constexpr std::size_t kMaxDevices = 4, kMaxSlots = 50, kMaxDescriptors = 50, kMaxConditions = 8;
constexpr std::size_t kMaxHeld = 100;
constexpr int kKeyboardSuppress = 120; // Bit 0x1000000 of 0x1008decc: an Alt key is down.

bool iequal(std::string_view a, std::string_view b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
        return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
    });
}

bool menu_action(std::string_view name) { return name.substr(0, 5) == "menu_"; }

// FUN_10037c50: the next line holding a non-space character, cut at '#' or a newline.
struct Lines {
    std::string_view text;
    bool next(std::string& line) {
        while (!text.empty()) {
            const auto end = text.find('\n');
            line.assign(text.substr(0, end));
            text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
            if (const auto hash = line.find('#'); hash != std::string::npos) line.resize(hash);
            if (std::any_of(line.begin(), line.end(), [](unsigned char c) { return !std::isspace(c); }))
                return true;
        }
        return false;
    }
};

// sscanf(" %1[+-] %s %s").
bool control_line(std::string_view line, char& sign, std::string& device, std::string& control) {
    std::size_t i = 0;
    auto skip = [&] { while (i < line.size() && std::isspace(static_cast<unsigned char>(line[i]))) ++i; };
    auto word = [&](std::string& out) {
        skip();
        const auto start = i;
        while (i < line.size() && !std::isspace(static_cast<unsigned char>(line[i]))) ++i;
        out.assign(line.substr(start, i - start));
        return !out.empty();
    };
    skip();
    if (i >= line.size() || (line[i] != '+' && line[i] != '-')) return false;
    sign = line[i++];
    return word(device) && word(control);
}

bool fail(std::string* error, std::string message) {
    if (error) *error = std::move(message);
    return false; // FUN_1003ac80(0x11)
}

} // namespace

float NativeControlRecord::f(std::uint16_t offset) const noexcept {
    float v{};
    std::memcpy(&v, bytes.data() + offset, sizeof v);
    return v;
}

void NativeControlRecord::set_f(std::uint16_t offset, float value) noexcept {
    std::memcpy(bytes.data() + offset, &value, sizeof value);
}

std::span<const NativeInputAction> native_input_actions() noexcept { return kActions; }

int native_input_action(std::string_view name) noexcept {
    for (std::size_t i = 0; i < std::size(kActions); ++i)
        if (iequal(kActions[i].name, name)) return static_cast<int>(i);
    return -1;
}

std::span<const std::string_view> native_keyboard_controls() noexcept { return kKeyboard; }

std::uint8_t native_keyboard_scancode(std::uint8_t scancode, bool extended) noexcept {
    if (extended && scancode < 0x59) return kExtended[scancode];
    return scancode;
}

std::uint16_t native_virtual_key_word(std::uint8_t vk, char character) noexcept {
    for (const auto& [key, word] : kVirtualKeys)
        if (key == vk) return word;
    return static_cast<std::uint16_t>(static_cast<unsigned char>(
        std::tolower(static_cast<unsigned char>(character)))); // FUN_100671ac
}

std::int32_t native_joystick_axis(std::int32_t position, std::int32_t dead, std::int32_t centre,
                                  double scale) noexcept {
    const std::int32_t v = position - centre;
    if (v < 0) {
        if (-dead <= v) return 0;
        return std::max(-0x10000, static_cast<std::int32_t>((v + dead) * scale));
    }
    if (dead >= v) return 0;
    return std::min(0x10000, static_cast<std::int32_t>((v - dead) * scale));
}

NativeInput::NativeInput(int joysticks) : joysticks_(std::max(0, joysticks)) {}

std::span<const std::string_view> native_keyboard_names() noexcept { return kKeyboard; }

int NativeInput::open_device(std::string_view name) {
    // FUN_100379a0: an already requested name answers with its index (or -1 if absent).
    for (std::size_t i = 0; i < devices_.size(); ++i)
        if (iequal(devices_[i].name, name)) return devices_[i].enabled ? static_cast<int>(i) : -1;
    if (devices_.size() > kMaxDevices) return -1;
    // FUN_100377c0: drivers in 0x1018a260 order: keyboard, mouse, joystick1..N.
    NativeInputDevice device;
    device.name = std::string(name);
    if (iequal(name, "keyboard")) {
        device.kind = NativeInputDeviceKind::Keyboard;
        device.enabled = true;
        for (const auto n : kKeyboard) device.button_names.emplace_back(n);
    } else if (iequal(name, "mouse")) {
        device.kind = NativeInputDeviceKind::Mouse;
        device.enabled = true;
        for (const auto n : kMouseAxes) device.axis_names.emplace_back(n);
        for (const auto n : kMouseButtons) device.button_names.emplace_back(n);
    } else {
        device.kind = NativeInputDeviceKind::Joystick;
        for (int j = 1; j <= joysticks_; ++j)
            if (iequal(name, "joystick" + std::to_string(j))) device.enabled = true;
        for (const auto n : kJoystickAxes) device.axis_names.emplace_back(n);
        for (int b = 1; b <= kJoystickButtons; ++b) device.button_names.push_back("Button" + std::to_string(b));
        for (const auto n : {"HatUp", "HatRight", "HatDown", "HatLeft"}) device.button_names.emplace_back(n);
    }
    const bool enabled = device.enabled;
    devices_.push_back(std::move(device));
    const int index = static_cast<int>(devices_.size()) - 1;
    if (!enabled) return -1; // Message 0x6e; the name stays registered as absent.
    if (iequal(name, "keyboard")) keyboard_ = index;
    return index;
}

int NativeInput::axis_index(int device, std::string_view name) const {
    // FUN_10037a30: a leading digit is a raw index.
    if (!name.empty() && std::isdigit(static_cast<unsigned char>(name[0])))
        return std::atoi(std::string(name).c_str());
    if (device < 0) return -1;
    const auto& names = devices_[static_cast<std::size_t>(device)].axis_names;
    for (std::size_t i = 0; i < names.size(); ++i)
        if (iequal(names[i], name)) return static_cast<int>(i);
    return -1; // Message 0x6f.
}

int NativeInput::control_index(int device, std::string_view name) const {
    // FUN_10037b20.
    if (!name.empty() && std::isdigit(static_cast<unsigned char>(name[0])))
        return std::atoi(std::string(name).c_str());
    if (device < 0) return -1;
    const auto& names = devices_[static_cast<std::size_t>(device)].button_names;
    for (std::size_t i = 0; i < names.size(); ++i)
        if (!names[i].empty() && iequal(names[i], name)) return static_cast<int>(i);
    return -1;
}

int NativeInput::descriptor_for(int action) {
    // FUN_10037d00: one descriptor per target.
    const auto& a = kActions[action];
    for (std::size_t i = 0; i < descriptors_.size(); ++i)
        if (descriptors_[i].target == a.offset) return static_cast<int>(i);
    if (descriptors_.size() + 1 > kMaxDescriptors) return -1;
    NativeAnalogDescriptor d;
    d.target = a.offset;
    d.delta = a.name.find("_delta") != std::string_view::npos;
    d.range = a.maximum - a.minimum;
    d.min16 = a.minimum * 0x10000;
    d.output_shift = a.output_shift;
    d.initial = (a.initial * 0x10000 - d.min16) * 2 / d.range - 0x10000;
    d.position = d.initial;
    d.accel_shift = a.accel_shift;
    std::string base(a.name);
    if (const auto p = base.find("_delta"); p != std::string::npos) base.resize(p);
    auto target = [&](std::string_view suffix) {
        const int i = native_input_action(base + std::string(suffix));
        return i < 0 ? -1 : static_cast<int>(kActions[i].offset);
    };
    d.plus = target("_plus");
    d.minus = target("_minus");
    d.set = target("_set");
    d.reset = target("_reset");
    descriptors_.push_back(d);
    return static_cast<int>(descriptors_.size()) - 1;
}

int NativeInput::slot_for(int action, std::string_view device, int axis) {
    // FUN_10038000.
    const auto target = kActions[action].offset;
    for (std::size_t i = 0; i < slots_.size(); ++i) {
        auto& s = slots_[i];
        if (descriptors_[static_cast<std::size_t>(s.descriptor)].target != target) continue;
        if (device.empty()) return static_cast<int>(i);
        if (!s.has_axis) {
            s.device = open_device(device);
            s.axis = axis;
            s.has_axis = true;
            return static_cast<int>(i);
        }
    }
    if (slots_.size() + 1 > kMaxSlots) return -1;
    NativeAnalogSlot s;
    s.device = device.empty() ? -1 : open_device(device);
    s.axis = axis;
    s.has_axis = s.device >= 0;
    s.descriptor = descriptor_for(action);
    if (s.descriptor < 0) return -1;
    s.menu = menu_action(kActions[action].name);
    slots_.push_back(std::move(s));
    return static_cast<int>(slots_.size()) - 1;
}

bool NativeInput::conditions(std::string_view& rest, std::vector<NativeInputCondition>& out) {
    // FUN_10038150: control lines up to '}'; the block counts unless its last control is unknown.
    out.clear();
    Lines lines{rest};
    std::string line;
    int last = 0;
    bool ok = true;
    while (lines.next(line) && line[0] != '}') {
        char sign{};
        std::string device, control;
        if (!control_line(line, sign, device, control) || out.size() >= kMaxConditions) {
            ok = false;
            break;
        }
        const int d = open_device(device);
        last = control_index(d, control);
        if (last != -1)
            out.push_back({d, last >> 5, 1u << (last & 31), sign == '-'});
    }
    rest = lines.text;
    return ok && last != -1;
}

bool NativeInput::parse(std::string_view text, std::string* error) {
    // FUN_100382f0.
    Lines lines{text};
    std::string line;
    while (lines.next(line)) {
        std::string name;
        {
            std::size_t i = 0;
            while (i < line.size() && std::isspace(static_cast<unsigned char>(line[i]))) ++i;
            const auto start = i;
            while (i < line.size() && !std::isspace(static_cast<unsigned char>(line[i]))) ++i;
            name = line.substr(start, i - start);
        }
        const int action = native_input_action(name);
        if (action < 0) return fail(error, "INPUT.MAP: unknown action " + name);
        const auto& info = kActions[action];
        if (info.type == 0) {
            if (!lines.next(line)) return fail(error, "INPUT.MAP: missing axis for " + name);
            char sign{};
            std::string device, axis_name;
            if (!control_line(line, sign, device, axis_name))
                return fail(error, "INPUT.MAP: bad axis line for " + name);
            const int axis = axis_index(open_device(device), axis_name);
            if (axis == -1) {
                while (lines.next(line) && line[0] != '}') {}
                continue;
            }
            const int slot = slot_for(action, device, axis);
            if (slot < 0) return fail(error, "INPUT.MAP: too many analog slots");
            auto& s = slots_[static_cast<std::size_t>(slot)];
            s.sign = sign == '-' ? -1 : 1;
            if (!conditions(lines.text, s.conditions)) return fail(error, "INPUT.MAP: bad conditions for " + name);
            continue;
        }
        NativeDiscreteBinding b;
        if (!conditions(lines.text, b.conditions)) continue;
        b.target = info.offset;
        b.pulse = info.type != 1;
        b.menu = menu_action(info.name);
        bindings_.push_back(std::move(b));
        if (info.type != 1) continue;
        if (bindings_.size() > kMaxHeld) return fail(error, "INPUT.MAP: too many bindings");
        // A held _plus/_minus action registers its analog base (or base_delta) slot.
        auto cut = name.find("_plus");
        if (cut == std::string::npos) cut = name.find("_minus");
        if (cut == std::string::npos) continue;
        std::string base = name.substr(0, cut);
        int analog = native_input_action(base);
        if (analog < 0) analog = native_input_action(base + "_delta");
        if (analog < 0) continue;
        if (slot_for(analog, {}, 0) < 0) return fail(error, "INPUT.MAP: too many analog slots");
    }
    return true;
}

bool NativeInput::load(std::string_view input_map,
                       const std::function<std::optional<std::string>(std::string_view)>& standard,
                       std::string* error) {
    if (!parse(input_map, error)) return false;
    // FUN_10038680: "giddi\" + the device name without trailing digits + ".std".
    for (std::size_t i = 0; i < devices_.size(); ++i) {
        if (!devices_[i].enabled || !standard) continue;
        std::string name = devices_[i].name;
        while (!name.empty() && std::isdigit(static_cast<unsigned char>(name.back()))) name.pop_back();
        if (const auto text = standard(name))
            if (!parse(*text, error)) return false;
    }
    return true;
}

void NativeInput::key_down(std::uint8_t scancode, bool extended) {
    // FUN_100371d0(lParam, 1).
    const int mapped = native_keyboard_scancode(scancode, extended);
    if (mapped == 0) return;
    const int bit = mapped - 1;
    live_keys_[static_cast<std::size_t>(bit >> 5)] |= 1u << (bit & 31);
    switch (bit - 0x1c) {
    case 0x00: case 0x53: live_keys_[3] |= 0x800000; break;  // Control
    case 0x0d: case 0x19: live_keys_[3] |= 0x400000; break;  // Shift
    case 0x1b: case 0x54: live_keys_[3] |= 0x1000000; break; // Alt: the poll keeps old bits
    default: break;
    }
}

void NativeInput::key_up(std::uint8_t scancode, bool extended, std::uint16_t word) {
    // WM_KEYUP queues the key word (FUN_10037120) before clearing the bit.
    if (word != 0) queue_key(word);
    const int mapped = native_keyboard_scancode(scancode, extended);
    if (mapped == 0) return;
    const int bit = mapped - 1;
    live_keys_[static_cast<std::size_t>(bit >> 5)] &= ~(1u << (bit & 31));
    switch (bit - 0x1c) {
    case 0x00: case 0x53: live_keys_[3] &= ~0x800000u; break;
    case 0x0d: case 0x19: live_keys_[3] &= ~0x400000u; break;
    case 0x1b: case 0x54: live_keys_[3] &= ~0x1000000u; break;
    default: break;
    }
}

bool NativeInput::hold(std::string_view control, bool down) {
    for (std::size_t bit = 0; bit < std::size(kKeyboard); ++bit) {
        if (kKeyboard[bit].empty() || !iequal(kKeyboard[bit], control)) continue;
        const auto scancode = static_cast<std::uint8_t>(bit + 1);
        if (down) key_down(scancode, false);
        else key_up(scancode, false, 0);
        return true;
    }
    return false;
}

void NativeInput::queue_key(std::uint16_t word) {
    ring_[static_cast<std::size_t>(ring_write_)] = word;
    if (++ring_write_ == 64) ring_write_ = 0;
}

void NativeInput::mouse(int x, int y, int width, int height, bool left, bool middle, bool right, bool active) {
    for (std::size_t i = 0; i < devices_.size(); ++i) {
        auto& d = devices_[i];
        if (!d.enabled || d.kind != NativeInputDeviceKind::Mouse) continue;
        if (!active) { // ClipCursor(NULL), buttons cleared.
            mouse_centred_ = false;
            d.buttons[0] = 0;
            continue;
        }
        if (!mouse_centred_) { // ClipCursor and FUN_10034cd0 for both axes.
            recentres_.push_back({static_cast<int>(i), 0});
            recentres_.push_back({static_cast<int>(i), 1});
            x = width / 2;
            y = height / 2;
            mouse_centred_ = true;
        }
        d.buttons[0] = (left ? 1u : 0u) | (middle ? 2u : 0u) | (right ? 4u : 0u);
        if (x >= 0 && x < width && y >= 0 && y < height) {
            d.axes[0] = (y * 2 - height) * 0x10000 / height;
            d.axes[1] = (x * 2 - width) * 0x10000 / width;
        }
    }
}

void NativeInput::joystick(int index, std::span<const std::int32_t> axes, std::uint32_t buttons, int hat) {
    const auto name = "joystick" + std::to_string(index + 1);
    for (auto& d : devices_) {
        if (!d.enabled || !iequal(d.name, name)) continue;
        d.axes.fill(0);
        d.buttons.fill(0);
        for (std::size_t a = 0; a < axes.size() && a < std::size(kJoystickAxes); ++a)
            d.axes[a] = std::clamp(axes[a], -0x10000, 0x10000);
        d.buttons[0] = buttons;
        if (hat >= 0 && hat < 4) d.buttons[1] |= 1u << hat; // Button33.. = HatUp, HatRight, HatDown, HatLeft
    }
}

void NativeInput::reset_descriptor(NativeAnalogSlot& slot, NativeAnalogDescriptor& d) {
    if (slot.has_axis && slot.device >= 0 && devices_[static_cast<std::size_t>(slot.device)].enabled)
        recentres_.push_back({slot.device, slot.axis});
    d.position = d.initial;
    (d.delta ? d.position : d.velocity) = 0;
}

void NativeInput::set_descriptor(NativeAnalogDescriptor& d) {
    // 0x10038b02: the target float back into a position (x87 extended precision).
    (d.delta ? d.position : d.velocity) = 0;
    auto t = static_cast<std::int32_t>(static_cast<long double>(record_.f(d.target)) * 65536.0L + 0.5L);
    t = static_cast<std::int32_t>(static_cast<std::uint32_t>(t) << d.output_shift);
    d.position = static_cast<std::int32_t>(
        (static_cast<long double>(t) - d.min16) * 2.0L / d.range - 65536.0L);
}

bool NativeInput::integrate(NativeAnalogSlot& slot, std::int32_t elapsed) {
    // FUN_10038aa0.
    auto& d = descriptors_[static_cast<std::size_t>(slot.descriptor)];
    bool c = d.active;
    if (d.reset >= 0 && record_.b(static_cast<std::uint16_t>(d.reset))) {
        if (slot.has_axis && slot.device >= 0) recentres_.push_back({slot.device, slot.axis});
        d.position = d.initial;
        (d.delta ? d.position : d.velocity) = 0;
        c = true;
    } else if (d.set >= 0 && record_.b(static_cast<std::uint16_t>(d.set))) {
        set_descriptor(d);
        c = true;
    }
    if (!d.active) {
        auto& v = d.delta ? d.position : d.velocity;
        const std::int32_t step = static_cast<std::int32_t>(static_cast<std::uint32_t>(elapsed * 3) << d.accel_shift);
        if (d.plus >= 0 && record_.b(static_cast<std::uint16_t>(d.plus))) {
            if (v < 0) v = 0;
            v += step;
            if (v > 0x8000) v = 0x8000;
            d.position = v + d.position;
            if (d.position > 0x10000) d.position = 0x10000;
            c = true;
        }
        if (d.minus >= 0 && record_.b(static_cast<std::uint16_t>(d.minus))) {
            if (v > 0) v = 0;
            v -= step;
            if (v < -0x8000) v = -0x8000;
            d.position = v + d.position;
            if (d.position < -0x10000) d.position = -0x10000;
            c = true;
        }
        if (!c) v = 0;
    }
    d.active = c;
    return c;
}

bool NativeInput::condition_true(std::span<const NativeInputCondition> c) const {
    // FUN_100382a0.
    for (const auto& k : c) {
        const std::uint32_t word = k.device < 0 ? 0u :
            devices_[static_cast<std::size_t>(k.device)].buttons[static_cast<std::size_t>(k.word & 3)];
        if (k.negate ? (word & k.mask) != 0 : (word & k.mask) == 0) return false;
    }
    return true;
}

void NativeInput::poll(std::int32_t elapsed, bool enabled, bool keyboard_blocked) {
    // FUN_10038c60.
    for (auto& s : slots_) {
        auto& d = descriptors_[static_cast<std::size_t>(s.descriptor)];
        if (d.reset >= 0 && record_.b(static_cast<std::uint16_t>(d.reset))) {
            reset_descriptor(s, d);
            s.last = 0;
        } else if (d.set >= 0 && record_.b(static_cast<std::uint16_t>(d.set))) {
            set_descriptor(d);
        }
        d.active = false;
    }
    for (const auto& a : kActions)
        if (a.type != 0) record_.set_b(a.offset, 0);
    for (std::size_t i = 0; i < devices_.size(); ++i) {
        auto& d = devices_[i];
        if (!d.enabled || d.kind != NativeInputDeviceKind::Keyboard) continue;
        if (keyboard_blocked && static_cast<int>(i) == keyboard_) continue;
        if ((live_keys_[3] & (1u << (kKeyboardSuppress & 31))) == 0) d.buttons = live_keys_; // FUN_10036f90
    }
    for (auto& b : bindings_) {
        if (!enabled && !b.menu) continue;
        const bool r = condition_true(b.conditions);
        if (!b.pulse || !b.previous) record_.set_b(b.target, static_cast<std::uint8_t>(record_.b(b.target) | r));
        b.previous = r;
    }
    for (auto& h : held_actions_) { // Port extension: hold_action(), as a binding would be.
        const auto& a = kActions[h.action];
        if (!enabled && !menu_action(a.name)) continue;
        if (a.type == 1 || !h.previous) record_.set_b(a.offset, static_cast<std::uint8_t>(record_.b(a.offset) | h.held));
        h.previous = h.held;
    }
    for (auto& s : slots_) {
        if (!enabled && !s.menu) continue;
        auto& d = descriptors_[static_cast<std::size_t>(s.descriptor)];
        if (!integrate(s, elapsed) && s.has_axis && condition_true(s.conditions)) {
            const std::int32_t axis = s.device < 0 ? 0 :
                devices_[static_cast<std::size_t>(s.device)].axes[static_cast<std::size_t>(s.axis & 15)];
            const std::int32_t v = s.sign * axis;
            if (s.last != v || d.delta) d.position = v;
            s.last = v;
        }
        write_analog(d);
    }
    // Keyboard vtable +0x18 (FUN_10036fc0): one queued key word per poll.
    key_word_ = 0;
    if (keyboard_ >= 0 && ring_read_ != ring_write_) {
        key_word_ = ring_[static_cast<std::size_t>(ring_read_)];
        if (++ring_read_ == 64) ring_read_ = 0;
    }
}

bool native_control_command(NativeControlRecord& record, CommandId command) {
    // FUN_10036440's control-record writes.
    namespace c = native_control;
    const auto id = static_cast<int>(command);
    switch (command) {
    case CommandId::ResetInputs:
        for (const auto o : {c::kTorsoTiltReset, c::kTorsoPanReset, c::kPilotTiltReset, c::kPilotPanReset,
                             c::kEyepointTiltReset, c::kEyepointPanReset})
            record.set_b(o, 1);
        return true;
    case CommandId::InspectTarget: record.set_b(c::kInspectTarget, 1); return true;
    case CommandId::ReverseDirection: record.set_b(c::kReverse, record.b(c::kReverse) == 0); return true;
    case CommandId::ToggleAutopilot: record.set_b(0x92, 1); return true;
    case CommandId::ToggleGroupFire: record.set_b(c::kToggleGroupFire, 1); return true;
    case CommandId::SelfDestruct: record.set_b(c::kSelfDestruct, 1); return true;
    case CommandId::NextWeaponGroup: record.set_b(c::kCycleGroup, 1); return true;
    case CommandId::FireWeaponGroup: record.set_b(c::kFireGroup, 1); return true;
    default: break;
    }
    if (id >= 0x1a && id <= 0x23) { // THROTTLE_STOP..THROTTLE_FULL
        record.set_b(c::kThrottleSet, 1);
        record.set_f(c::kThrottle, static_cast<float>(id - 0x1a) * 0.0017361111f);
        return true;
    }
    if (id >= 0x9c && id <= 0x9e) { // FIRE_WEAPON_GROUP_1..3
        record.set_b(static_cast<std::uint16_t>(c::kFireGroup1 + (id - 0x9c)), 1);
        return true;
    }
    return false;
}

bool NativeInput::command(CommandId command) {
    const auto id = static_cast<int>(command);
    if (id >= 0x97 && id <= 0x99) { // ADD_WEAPON_TO_GROUP_1..3 -> FUN_10041ba0
        add_to_group_ = static_cast<std::int8_t>(id - 0x97);
        return true;
    }
    return native_control_command(record_, command);
}

AnalogControlState NativeInput::controls() {
    namespace c = native_control;
    AnalogControlState s;
    const float throttle = record_.f(c::kThrottle) * 64.0f; // 1/64 is full.
    s.throttle = record_.b(c::kReverse) ? -throttle : throttle;
    s.rudder = record_.f(c::kLegsPan) / 1024.0f;
    s.torso_pan_deg = record_.f(c::kTorsoPan);
    s.torso_tilt_deg = record_.f(c::kTorsoTilt);
    s.fire_primary = record_.b(c::kWeaponFire) != 0;
    s.weapon_cycle = record_.b(c::kWeaponCycle) != 0;
    s.fire_weapon_group = record_.b(c::kFireGroup) != 0;
    for (std::uint16_t g = 0; g < 3; ++g) s.fire_group[g] = record_.b(static_cast<std::uint16_t>(c::kFireGroup1 + g)) != 0;
    s.cycle_group = record_.b(c::kCycleGroup) != 0;
    s.toggle_group_fire = record_.b(c::kToggleGroupFire) != 0;
    s.add_to_group = add_to_group_;
    add_to_group_ = -1;
    s.jumpjets = record_.b(c::kJumpjet) != 0;
    s.jet_left = record_.b(c::kJetLeft) != 0;
    s.jet_right = record_.b(c::kJetRight) != 0;
    s.jet_forward = record_.b(c::kJetForward) != 0;
    s.jet_backward = record_.b(c::kJetBackward) != 0;
    s.designate = record_.b(c::kInspectTarget) != 0;
    return s;
}

std::vector<CommandId> NativeInput::record_commands() const {
    // The INPUT.MAP pulse bytes FUN_10036440 also writes, as the commands that write them.
    static constexpr std::pair<std::uint16_t, CommandId> kBytes[] = {
        {0x80, CommandId::NextNavpoint}, {0x81, CommandId::PrevNavpoint}, {0x82, CommandId::ResetNavpoint},
        {0x83, CommandId::NextTarget}, {0x84, CommandId::PrevTarget}, {0x85, CommandId::ResetTarget},
        {0x86, CommandId::TargetAtReticle}, {0x87, CommandId::TargetFriendly},
        {0x88, CommandId::TargetNearestEnemy}, {0x89, CommandId::TargetLastShot},
        {0x8b, CommandId::NextObjective}, {0x8c, CommandId::NextGamething}, {0x8d, CommandId::PrevGamething},
        {0x8e, CommandId::ResetGamething}, {0x8f, CommandId::NextGamepiece}, {0x90, CommandId::PrevGamepiece},
        {0x91, CommandId::ResetGamepiece}};
    std::vector<CommandId> out;
    for (const auto& [offset, command] : kBytes)
        if (record_.b(offset)) out.push_back(command);
    return out;
}

void NativeInput::write_analog(const NativeAnalogDescriptor& d) {
    const std::int32_t p = std::clamp(d.position, -0x10000, 0x10000);
    const std::int32_t out = (d.range * (p + 0x10000) / 2 + d.min16) >> d.output_shift;
    record_.set_f(d.target, static_cast<float>(out) * 1.5258789e-05f);
}

bool NativeInput::hold_action(std::string_view name, bool held) {
    const int action = native_input_action(name);
    if (action < 0 || kActions[action].type == 0) return false;
    auto it = std::find_if(held_actions_.begin(), held_actions_.end(), [&](const HeldAction& h) { return h.action == action; });
    if (it == held_actions_.end()) {
        if (!held) return true;
        // As parse() does for a held _plus/_minus binding: its analog base (or base_delta) slot.
        if (kActions[action].type == 1) {
            std::string base(kActions[action].name);
            auto cut = base.find("_plus");
            if (cut == std::string::npos) cut = base.find("_minus");
            if (cut != std::string::npos) {
                base.resize(cut);
                int analog = native_input_action(base);
                if (analog < 0) analog = native_input_action(base + "_delta");
                if (analog >= 0 && slot_for(analog, {}, 0) < 0) return false;
            }
        }
        held_actions_.push_back({action, false, false});
        it = held_actions_.end() - 1;
    }
    it->held = held;
    return true;
}

NativeAnalogDescriptor* NativeInput::analog(std::string_view name) {
    const int action = native_input_action(name);
    if (action < 0 || kActions[action].type != 0) return nullptr;
    const int slot = slot_for(action, {}, 0);
    if (slot < 0) return nullptr;
    return &descriptors_[static_cast<std::size_t>(slots_[static_cast<std::size_t>(slot)].descriptor)];
}

bool NativeInput::move_analog(std::string_view name, double amount) {
    auto* d = analog(name);
    if (!d) return false;
    // A record unit is 2^shift * 0x10000 * 2 / range position steps (the poll's output, inverted).
    const double steps = amount * std::ldexp(1.0, d->output_shift) * 0x20000 / d->range + d->carry;
    const double whole = std::trunc(steps);
    d->carry = steps - whole;
    d->position = static_cast<std::int32_t>(std::clamp(static_cast<double>(d->position) + whole, -65536.0, 65536.0));
    if (std::abs(d->position) == 0x10000) d->carry = 0.0;
    write_analog(*d);
    return true;
}

bool NativeInput::set_analog(std::string_view name, double value) {
    auto* d = analog(name);
    if (!d) return false;
    const double steps = (value * 65536.0 * std::ldexp(1.0, d->output_shift) - d->min16) * 2.0 / d->range - 65536.0;
    d->position = static_cast<std::int32_t>(std::clamp(std::round(steps), -65536.0, 65536.0));
    d->carry = 0.0;
    write_analog(*d);
    return true;
}

std::vector<std::pair<int, int>> NativeInput::take_recentres() {
    auto out = std::move(recentres_);
    recentres_.clear();
    return out;
}

bool NativeInput::has_analog(std::uint16_t target) const noexcept {
    return std::any_of(slots_.begin(), slots_.end(), [&](const NativeAnalogSlot& s) {
        return descriptors_[static_cast<std::size_t>(s.descriptor)].target == target;
    });
}

bool NativeInput::key_bit(int bit) const noexcept {
    return bit >= 0 && bit < 128 && (live_keys_[static_cast<std::size_t>(bit >> 5)] & (1u << (bit & 31))) != 0;
}

} // namespace mech2
