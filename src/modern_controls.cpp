#include "mech2/modern_controls.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <sstream>

namespace mech2 {
namespace {

namespace mi = modern_input;
namespace c = native_control;

bool iequal(std::string_view a, std::string_view b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
        return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
    });
}

// Inputs by USB HID usage (SDL_Scancode), then the mouse.
struct InputName { ModernInput input; std::string_view name; };
constexpr InputName kNamed[] = {
    {40, "Enter"}, {41, "Esc"}, {42, "Backspace"}, {43, "Tab"}, {44, "Space"}, {45, "Minus"}, {46, "Equals"},
    {47, "LeftBracket"}, {48, "RightBracket"}, {49, "Backslash"}, {51, "Semicolon"}, {52, "Quote"},
    {53, "Grave"}, {54, "Comma"}, {55, "Period"}, {56, "Slash"}, {57, "CapsLock"}, {70, "PrintScreen"},
    {71, "ScrollLock"}, {72, "Pause"}, {73, "Insert"}, {74, "Home"}, {75, "PageUp"}, {76, "Delete"},
    {77, "End"}, {78, "PageDown"}, {79, "Right"}, {80, "Left"}, {81, "Down"}, {82, "Up"}, {83, "NumLock"},
    {84, "Keypad/"}, {85, "Keypad*"}, {86, "Keypad-"}, {87, "Keypad+"}, {88, "KeypadEnter"}, {98, "Keypad0"},
    {99, "Keypad."}, {100, "NonUSBackslash"},
    {mi::kLeftCtrl, "LeftCtrl"}, {mi::kLeftShift, "LeftShift"}, {mi::kLeftAlt, "LeftAlt"},
    {mi::kRightCtrl, "RightCtrl"}, {mi::kRightShift, "RightShift"}, {mi::kRightAlt, "RightAlt"},
    {mi::kMouseLeft, "MouseLeft"}, {mi::kMouseMiddle, "MouseMiddle"}, {mi::kMouseRight, "MouseRight"},
    {mi::kMouse4, "Mouse4"}, {mi::kMouse5, "Mouse5"}, {mi::kWheelUp, "WheelUp"}, {mi::kWheelDown, "WheelDown"},
};

struct ActionName { std::string_view name; ModernAction action; std::uint8_t value; };
constexpr ActionName kActionNames[] = {
    {"THROTTLE_UP", ModernAction::ThrottleUp, 0}, {"THROTTLE_DOWN", ModernAction::ThrottleDown, 0},
    {"FULL_STOP", ModernAction::FullStop, 0}, {"THROTTLE_DECAY", ModernAction::ThrottleDecay, 0},
    {"FREE_LOOK", ModernAction::FreeLook, 0}, {"FIRE_GROUP_1", ModernAction::FireGroup, 1},
    {"FIRE_GROUP_2", ModernAction::FireGroup, 2}, {"FIRE_GROUP_3", ModernAction::FireGroup, 3},
    {"ZOOM_IN", ModernAction::ZoomIn, 0}, {"ZOOM_OUT", ModernAction::ZoomOut, 0},
    {"CYCLE_ZOOM", ModernAction::CycleZoom, 0}, {"TOGGLE_POWER", ModernAction::TogglePower, 0},
    {"DEFAULT_WEAPON_GROUPS", ModernAction::DefaultGroups, 0},
};

constexpr float kThrottlePerSecond = 0.75f; // W / S: zero to full in 1.33 s.
constexpr float kDecayPerSecond = 1.5f;     // THROTTLE_DECAY's return to zero.
constexpr float kMaxLegTurn = 180.0f;       // Degrees of leg turn the mouse can run ahead.
constexpr float kLegDeadband = 0.5f;

bool parse_float(std::string_view text, float& out) {
    // from_chars for float is not in every library this builds with.
    try {
        std::size_t used = 0;
        const float v = std::stof(std::string(text), &used);
        if (used != text.size() || !std::isfinite(v)) return false;
        out = v;
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace

std::string modern_input_name(ModernInput input) {
    if (input >= 4 && input <= 29) return std::string(1, static_cast<char>('A' + (input - 4)));
    if (input >= 30 && input <= 39) return std::string(1, input == 39 ? '0' : static_cast<char>('1' + (input - 30)));
    if (input >= 58 && input <= 69) return "F" + std::to_string(input - 57);
    if (input >= 89 && input <= 97) return "Keypad" + std::to_string(input - 88);
    for (const auto& n : kNamed)
        if (n.input == input) return std::string(n.name);
    return {};
}

std::optional<ModernInput> parse_modern_input(std::string_view name) {
    if (name.size() == 1) {
        const auto ch = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
        if (ch >= 'A' && ch <= 'Z') return static_cast<ModernInput>(4 + (ch - 'A'));
        if (ch >= '1' && ch <= '9') return static_cast<ModernInput>(30 + (ch - '1'));
        if (ch == '0') return ModernInput{39};
    }
    for (ModernInput f = 58; f <= 69; ++f)
        if (iequal(name, modern_input_name(f))) return f;
    for (ModernInput k = 89; k <= 97; ++k)
        if (iequal(name, modern_input_name(k))) return k;
    for (const auto& n : kNamed)
        if (iequal(name, n.name)) return n.input;
    return std::nullopt;
}

std::string modern_chord_name(ModernInput input, std::uint8_t modifiers) {
    std::string out;
    if (modifiers & kModernCtrl) out += "Ctrl+";
    if (modifiers & kModernShift) out += "Shift+";
    if (modifiers & kModernAlt) out += "Alt+";
    return out + modern_input_name(input);
}

std::optional<ModernBinding> parse_modern_binding(std::string_view action, std::string_view chord) {
    ModernBinding b;
    // Modifier prefixes, then the input ("Keypad+" ends in its own '+').
    for (;;) {
        const auto plus = chord.find('+');
        if (plus == std::string_view::npos || plus + 1 == chord.size()) break;
        const auto prefix = chord.substr(0, plus);
        if (iequal(prefix, "Ctrl")) b.modifiers |= kModernCtrl;
        else if (iequal(prefix, "Shift")) b.modifiers |= kModernShift;
        else if (iequal(prefix, "Alt")) b.modifiers |= kModernAlt;
        else break;
        chord.remove_prefix(plus + 1);
    }
    const auto input = parse_modern_input(chord);
    if (!input) return std::nullopt;
    b.input = *input;
    for (const auto& a : kActionNames)
        if (action == a.name) {
            b.action = a.action;
            b.value = a.value;
            return b;
        }
    if (action.starts_with("THROTTLE_") && action.size() > 9) {
        int percent = 0;
        const auto digits = action.substr(9);
        const auto r = std::from_chars(digits.data(), digits.data() + digits.size(), percent);
        if (r.ec == std::errc{} && r.ptr == digits.data() + digits.size() && percent >= 10 && percent <= 100 &&
            percent % 10 == 0) {
            b.action = ModernAction::ThrottlePreset;
            b.value = static_cast<std::uint8_t>(percent / 10);
            return b;
        }
    }
    // GAMEKEY.MAP commands are written in capitals, INPUT.MAP actions in lower case.
    if (std::none_of(action.begin(), action.end(), [](unsigned char ch) { return std::islower(ch); })) {
        const auto command = string_to_command(action);
        if (command == CommandId::Unknown) return std::nullopt;
        b.action = ModernAction::Command;
        b.command = command;
        return b;
    }
    const int hold = native_input_action(action);
    if (hold >= 0 && native_input_actions()[static_cast<std::size_t>(hold)].name == action &&
        native_input_actions()[static_cast<std::size_t>(hold)].type != 0) {
        b.action = ModernAction::Hold;
        b.hold = hold;
        return b;
    }
    return std::nullopt;
}

std::string modern_action_name(const ModernBinding& b) {
    switch (b.action) {
    case ModernAction::Command: return std::string(command_to_string(b.command));
    case ModernAction::Hold: return std::string(native_input_actions()[static_cast<std::size_t>(b.hold)].name);
    case ModernAction::ThrottlePreset: return "THROTTLE_" + std::to_string(b.value * 10);
    default: break;
    }
    for (const auto& a : kActionNames)
        if (a.action == b.action && a.value == b.value) return std::string(a.name);
    return {};
}

const std::vector<ModernBinding>& default_modern_bindings() {
    static const std::vector<ModernBinding> bindings = [] {
        static constexpr std::pair<std::string_view, std::string_view> kDefaults[] = {
            // Driving.
            {"THROTTLE_UP", "W"}, {"THROTTLE_DOWN", "S"}, {"legs_pan_minus", "A"}, {"legs_pan_plus", "D"},
            {"FULL_STOP", "X"}, {"jumpjet_enabled", "Space"}, {"torso_pan_reset", "C"}, {"FEET_TO_TORSO", "F"},
            {"FREE_LOOK", "LeftCtrl"}, {"THROTTLE_10", "Keypad1"}, {"THROTTLE_20", "Keypad2"},
            {"THROTTLE_30", "Keypad3"}, {"THROTTLE_40", "Keypad4"}, {"THROTTLE_50", "Keypad5"},
            {"THROTTLE_60", "Keypad6"}, {"THROTTLE_70", "Keypad7"}, {"THROTTLE_80", "Keypad8"},
            {"THROTTLE_90", "Keypad9"}, {"THROTTLE_100", "Keypad0"}, {"THROTTLE_DECAY", "Keypad+"},
            {"TOGGLE_MASC", "K"}, {"JETTISON_AMMO", "Shift+K"}, {"TOGGLE_POWER", "P"},
            {"TOGGLE_AUTOPILOT", "G"}, {"NEXT_NAVPOINT", "Tab"}, {"PREV_NAVPOINT", "Shift+Tab"},
            // Weapons and targets.
            {"FIRE_GROUP_1", "MouseLeft"}, {"FIRE_GROUP_1", "1"}, {"FIRE_GROUP_2", "MouseRight"},
            {"FIRE_GROUP_2", "2"}, {"FIRE_GROUP_3", "Mouse4"}, {"FIRE_GROUP_3", "3"},
            {"weapon_fire", "Mouse5"}, {"weapon_fire", "4"}, {"TOGGLE_GROUP_FIRE", "Backspace"},
            {"DEFAULT_WEAPON_GROUPS", "M"}, {"TARGET_AT_RETICLE", "R"}, {"NEXT_TARGET", "T"},
            {"PREV_TARGET", "Shift+T"}, {"TARGET_NEAREST_ENEMY", "E"}, {"TARGET_FRIENDLY", "Q"},
            // Views.
            {"ZOOM_IN", "WheelUp"}, {"ZOOM_OUT", "WheelDown"}, {"CYCLE_ZOOM", "MouseMiddle"},
            {"CYCLE_ZOOM", "Z"}, {"COCKPIT_VIEW", "V"}, {"ENHANCED_VISION", "N"}, {"INFRARED", "H"},
            {"RADAR_ZOOM_IN", "RightBracket"}, {"RADAR_ZOOM_OUT", "LeftBracket"},
        };
        std::vector<ModernBinding> out;
        for (const auto& [action, chord] : kDefaults) out.push_back(*parse_modern_binding(action, chord));
        return out;
    }();
    return bindings;
}

ControlSettings parse_control_settings(std::string_view text, std::vector<std::string>* rejected) {
    ControlSettings settings;
    std::vector<ModernBinding> bindings;
    bool any_binding = false;
    std::istringstream in{std::string(text)};
    for (std::string line; std::getline(in, line);) {
        if (const auto hash = line.find('#'); hash != std::string::npos) line.resize(hash);
        while (!line.empty() && std::isspace(static_cast<unsigned char>(line.back()))) line.pop_back();
        const auto start = line.find_first_not_of(" \t");
        if (start == std::string::npos) continue;
        const std::string_view l = std::string_view(line).substr(start);
        bool ok = false;
        if (l.starts_with("bind ") || l.starts_with("bind\t")) {
            std::istringstream fields{std::string(l.substr(5))};
            std::string action, chord, extra;
            if (fields >> action >> chord && !(fields >> extra))
                if (const auto b = parse_modern_binding(action, chord)) {
                    bindings.push_back(*b);
                    ok = true;
                }
            any_binding = true;
        } else if (const auto equals = l.find('='); equals != std::string_view::npos) {
            const auto key = l.substr(0, equals);
            const auto value = l.substr(equals + 1);
            const auto flag = [&](bool& out) {
                if (value != "0" && value != "1") return false;
                out = value == "1";
                return true;
            };
            if (key == "scheme") {
                ok = value == "modern" || value == "classic";
                if (ok) settings.scheme = value == "modern" ? ControlScheme::Modern : ControlScheme::Classic;
            } else if (key == "mouse_sensitivity") {
                float v{};
                ok = parse_float(value, v) && v > 0.0f && v <= 100.0f;
                if (ok) settings.mouse_sensitivity = v;
            } else if (key == "invert_mouse") {
                ok = flag(settings.invert_mouse);
            } else if (key == "throttle_decay") {
                ok = flag(settings.throttle_decay);
            } else if (key == "weapon_groups_by_type") {
                ok = flag(settings.weapon_groups_by_type);
            } else if (key == "mouse_turns_legs") {
                ok = flag(settings.mouse_turns_legs);
            } else if (key == "bindings") { // A table cleared on purpose: no lines alone means the defaults.
                ok = value == "none";
                any_binding = any_binding || ok;
            }
        }
        if (!ok && rejected) rejected->emplace_back(l);
    }
    if (any_binding) settings.bindings = std::move(bindings);
    return settings;
}

std::string format_control_settings(const ControlSettings& s) {
    std::ostringstream out;
    out << "# MechWarrior 2 port: control settings (Options > Modern Controls in the shell edits them).\n"
        << "scheme=" << (s.scheme == ControlScheme::Modern ? "modern" : "classic") << '\n'
        << "mouse_sensitivity=" << s.mouse_sensitivity << '\n'
        << "invert_mouse=" << (s.invert_mouse ? 1 : 0) << '\n'
        << "throttle_decay=" << (s.throttle_decay ? 1 : 0) << '\n'
        << "weapon_groups_by_type=" << (s.weapon_groups_by_type ? 1 : 0) << '\n'
        << "mouse_turns_legs=" << (s.mouse_turns_legs ? 1 : 0) << '\n'
        << "# The modern scheme's bindings: \"bind ACTION INPUT\". ACTION is a modern action, a GAMEKEY.MAP\n"
        << "# command or an INPUT.MAP action; INPUT is a key or mouse name, Ctrl+ / Shift+ / Alt+ in front.\n"
        << "# Keys bound here lose their original meaning; every other key keeps it.\n";
    if (s.bindings.empty()) out << "bindings=none\n";
    for (const auto& b : s.bindings) out << "bind " << modern_action_name(b) << ' ' << modern_chord_name(b.input, b.modifiers) << '\n';
    return out.str();
}

ControlSettings load_control_settings(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) return {};
    const std::string text((std::istreambuf_iterator<char>(in)), {});
    return parse_control_settings(text);
}

void save_control_settings(const std::filesystem::path& file, const ControlSettings& settings) {
    std::ofstream(file, std::ios::binary) << format_control_settings(settings);
}

std::vector<float> modern_mouse_sensitivities(float current) {
    std::vector<float> values{0.25f, 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f, 3.0f, 4.0f};
    if (std::find(values.begin(), values.end(), current) == values.end())
        values.insert(std::lower_bound(values.begin(), values.end(), current), current);
    return values;
}

std::string format_mouse_sensitivity(float value) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(2) << value;
    return out.str();
}

std::array<std::int32_t, kNativeWeaponSlots> modern_default_weapon_groups(std::span<const NativeNpcWeaponSlot> slots) {
    std::array<std::int32_t, kNativeWeaponSlots> groups{};
    std::array<std::int32_t, 3> kind_group{-1, -1, -1};
    std::int32_t next = 0;
    for (const auto kind : {WeaponType::Energy, WeaponType::Ballistic, WeaponType::Missile})
        if (std::any_of(slots.begin(), slots.end(), [&](const auto& s) { return s.weapon && s.weapon->type == kind; }))
            kind_group[static_cast<std::size_t>(kind)] = next++;
    for (std::size_t i = 0; i < groups.size() && i < slots.size(); ++i)
        groups[i] = slots[i].weapon ? kind_group[static_cast<std::size_t>(slots[i].weapon->type)] : slots[i].group;
    return groups;
}

ModernControls::ModernControls(ControlSettings settings) : settings_(std::move(settings)) {
    decay_ = settings_.throttle_decay;
    for (const auto& b : settings_.bindings) {
        if (b.input >= mi::kLeftCtrl && b.input <= mi::kRightAlt) modifier_bound_[b.input - mi::kLeftCtrl] = true;
        if (b.action == ModernAction::Hold) holds_[b.hold];
    }
    holds_[native_input_action("legs_pan_minus")];
    holds_[native_input_action("legs_pan_plus")];
}

void ModernControls::set_options(const ControlSettings& settings) noexcept {
    settings_.mouse_sensitivity = settings.mouse_sensitivity;
    settings_.invert_mouse = settings.invert_mouse;
    settings_.throttle_decay = settings.throttle_decay;
    settings_.weapon_groups_by_type = settings.weapon_groups_by_type;
    settings_.mouse_turns_legs = settings.mouse_turns_legs;
    decay_ = settings.throttle_decay;
}

std::uint8_t ModernControls::modifiers() const noexcept {
    // In passthrough every modifier key is the original's again (CTRL-Q at the exit prompt).
    return modifier_state(passthrough_);
}

std::uint8_t ModernControls::held_modifiers() const noexcept { return modifier_state(true); }

std::uint8_t ModernControls::modifier_state(bool bound_too) const noexcept {
    const auto down = [&](ModernInput key) {
        const auto i = static_cast<std::size_t>(key - mi::kLeftCtrl);
        return modifier_down_[i] && (bound_too || !modifier_bound_[i]);
    };
    std::uint8_t m = 0;
    if (down(mi::kLeftCtrl) || down(mi::kRightCtrl)) m |= kModernCtrl;
    if (down(mi::kLeftShift) || down(mi::kRightShift)) m |= kModernShift;
    if (down(mi::kLeftAlt) || down(mi::kRightAlt)) m |= kModernAlt;
    return m;
}

const ModernBinding* ModernControls::find(ModernInput input, std::uint8_t modifiers) const {
    for (const auto& b : settings_.bindings)
        if (b.input == input && b.modifiers == modifiers) return &b;
    return nullptr;
}

void ModernControls::set_passthrough(bool passthrough) {
    if (passthrough && !passthrough_) release_all();
    passthrough_ = passthrough;
}

void ModernControls::release_all() {
    for (auto& [action, count] : holds_) count = 0;
    group_held_ = {};
    throttle_up_ = throttle_down_ = 0;
    up_blocked_ = down_blocked_ = false;
    if (free_look_ > 0) look_reset_ = true;
    free_look_ = 0;
    leg_turn_ = 0.0f;
    dx_ = dy_ = 0.0f;
    // Held keys now belong to the original; their releases are forwarded.
    for (auto it = pressed_.begin(); it != pressed_.end();)
        it = it->second ? pressed_.erase(it) : std::next(it);
}

bool ModernControls::press(ModernInput input, std::uint16_t word, CommandId classic, bool menu) {
    if (input >= mi::kLeftCtrl && input <= mi::kRightAlt) modifier_down_[input - mi::kLeftCtrl] = true;
    if (const auto it = pressed_.find(input); it != pressed_.end()) return it->second == nullptr;
    const auto forward = [&] {
        pressed_[input] = nullptr;
        if (word != 0) keys_.emplace_back(word, classic);
        return true;
    };
    if (passthrough_ || menu) return forward();
    const auto mods = modifiers();
    const auto* b = find(input, mods);
    // A modified key the original binds (SHIFT+1, CTRL+t, Alt+p) keeps its meaning; otherwise
    // the modifiers are let go, so SHIFT+W still drives.
    if (!b && mods != 0) {
        if (classic != CommandId::Unknown) return forward();
        b = find(input, 0);
    }
    if (!b) return forward();
    pressed_[input] = b;
    activate(*b, word);
    return false;
}

bool ModernControls::release(ModernInput input) {
    if (input >= mi::kLeftCtrl && input <= mi::kRightAlt) modifier_down_[input - mi::kLeftCtrl] = false;
    const auto it = pressed_.find(input);
    if (it == pressed_.end()) return true;
    const auto* b = it->second;
    pressed_.erase(it);
    if (!b) return true;
    deactivate(*b);
    return false;
}

void ModernControls::activate(const ModernBinding& b, std::uint16_t word) {
    auto command = CommandId::Unknown;
    switch (b.action) {
    case ModernAction::Command: command = b.command; break;
    case ModernAction::TogglePower: command = powered_down_ ? CommandId::StartupMech : CommandId::ShutdownMech; break;
    case ModernAction::Hold: ++holds_[b.hold]; break;
    case ModernAction::ThrottleUp: ++throttle_up_; break;
    case ModernAction::ThrottleDown: ++throttle_down_; break;
    case ModernAction::FullStop: preset_ = 0.0; break;
    case ModernAction::ThrottlePreset: preset_ = b.value / 10.0; break;
    case ModernAction::ThrottleDecay: decay_ = !decay_; break;
    case ModernAction::FreeLook:
        ++free_look_;
        leg_turn_ = 0.0f;
        break;
    case ModernAction::FireGroup: ++group_held_[static_cast<std::size_t>(b.value - 1)]; break;
    case ModernAction::ZoomIn: ++zoom_steps_; break;
    case ModernAction::ZoomOut: --zoom_steps_; break;
    case ModernAction::CycleZoom: cycle_zoom_ = true; break;
    case ModernAction::DefaultGroups: default_groups_ = true; break;
    }
    // The word still goes to FUN_100360a0 (cheat codes, a pending pause) without its command.
    if (word != 0 || command != CommandId::Unknown) keys_.emplace_back(word, command);
}

void ModernControls::deactivate(const ModernBinding& b) {
    const auto down = [](int& count) { count = std::max(0, count - 1); };
    switch (b.action) {
    case ModernAction::Hold: down(holds_[b.hold]); break;
    case ModernAction::ThrottleUp:
        down(throttle_up_);
        if (throttle_up_ == 0) up_blocked_ = false;
        break;
    case ModernAction::ThrottleDown:
        down(throttle_down_);
        if (throttle_down_ == 0) down_blocked_ = false;
        break;
    case ModernAction::FreeLook:
        down(free_look_);
        if (free_look_ == 0) look_reset_ = true;
        break;
    case ModernAction::FireGroup: down(group_held_[static_cast<std::size_t>(b.value - 1)]); break;
    default: break;
    }
}

void ModernControls::motion(float dx, float dy) {
    if (passthrough_) return;
    dx_ += dx;
    dy_ += dy;
}

void ModernControls::wheel(int steps) {
    for (; steps > 0; --steps) {
        press(mi::kWheelUp);
        release(mi::kWheelUp);
    }
    for (; steps < 0; ++steps) {
        press(mi::kWheelDown);
        release(mi::kWheelDown);
    }
}

void ModernControls::before_poll(NativeInput& input, const ModernFrameContext& context) {
    powered_down_ = context.powered_down;
    twist_limit_ = context.twist_limit_deg;
    // The mouse's leg turn is paid off by the heading the legs have turned since the last frame.
    if (last_heading_) {
        float turned = context.heading_deg - *last_heading_;
        turned -= 360.0f * std::round(turned / 360.0f);
        leg_turn_ -= std::copysign(std::min(std::abs(turned), std::abs(leg_turn_)), leg_turn_);
    }
    last_heading_ = context.heading_deg;
    static const int kLegsMinus = native_input_action("legs_pan_minus"), kLegsPlus = native_input_action("legs_pan_plus");
    if (holds_[kLegsMinus] > 0 || holds_[kLegsPlus] > 0 || free_look_ > 0 || !settings_.mouse_turns_legs) leg_turn_ = 0.0f;
    for (const auto& [action, count] : holds_) {
        bool held = count > 0;
        if (action == kLegsPlus) held = held || leg_turn_ > kLegDeadband;
        if (action == kLegsMinus) held = held || leg_turn_ < -kLegDeadband;
        input.hold_action(native_input_actions()[static_cast<std::size_t>(action)].name, held);
    }
    // FIRE_GROUP: the trigger (FUN_10040ff0's edge latch) is held while nothing new can fire and
    // let go for a frame when a held group has a ready weapon, so the next press fires it.
    std::array<bool, 3> trigger{};
    if (context.weapons.empty()) {
        for (std::size_t g = 0; g < 3; ++g) trigger[g] = group_held_[g] > 0;
    } else {
        const auto ready = [&](int g) {
            return std::any_of(context.weapons.begin(), context.weapons.end(), [&](const NativeNpcWeaponSlot& s) {
                return s.weapon && s.enabled && s.group == g && s.ammo_rounds != 0 &&
                    s.cycle.phase == NativeWeaponCycle::Phase::Ready;
            });
        };
        if (firing_group_ >= 0) {
            bool any_ready = false;
            for (int g = 0; g < 3; ++g) any_ready = any_ready || (group_held_[static_cast<std::size_t>(g)] > 0 && ready(g));
            if (group_held_[static_cast<std::size_t>(firing_group_)] > 0 && !any_ready) trigger[static_cast<std::size_t>(firing_group_)] = true;
            else firing_group_ = -1;
        } else {
            for (int k = 1; k <= 3; ++k) {
                const int g = (last_group_ + k + 3) % 3;
                if (group_held_[static_cast<std::size_t>(g)] > 0 && ready(g)) {
                    firing_group_ = last_group_ = g;
                    trigger[static_cast<std::size_t>(g)] = true;
                    break;
                }
            }
        }
    }
    input.hold_action("weapon_fire_group_1", trigger[0]);
    input.hold_action("weapon_fire_group_2", trigger[1]);
    input.hold_action("weapon_fire_group_3", trigger[2]);
}

void ModernControls::after_poll(NativeInput& input, double seconds) {
    auto& record = input.record();
    // The throttle as one signed lever over the record's throttle (+0x08) and reverse byte.
    const bool up = throttle_up_ > 0 && !up_blocked_, down = throttle_down_ > 0 && !down_blocked_;
    const bool decaying = decay_ && throttle_up_ == 0 && throttle_down_ == 0;
    if (preset_ || up != down || decaying) {
        const float level = record.f(c::kThrottle);
        const bool reverse = record.b(c::kReverse) != 0;
        double t = reverse ? -level * 64.0 : level * 64.0;
        if (throttle_written_ && throttle_written_->second == level && (throttle_written_->first < 0.0) == reverse)
            t = throttle_written_->first;
        const double before = t;
        const double step = kThrottlePerSecond * seconds;
        if (preset_) {
            t = *preset_;
            preset_.reset();
        } else if (up && !down) {
            if (t < 0.0 && t + step >= 0.0) {
                t = 0.0;
                up_blocked_ = true;
            } else {
                t = std::min(1.0, t + step);
            }
        } else if (down && !up) {
            if (t > 0.0 && t - step <= 0.0) {
                t = 0.0;
                down_blocked_ = true;
            } else {
                t = std::max(-1.0, t - step);
            }
        } else if (decaying) {
            const double d = kDecayPerSecond * seconds;
            t = t > 0.0 ? std::max(0.0, t - d) : std::min(0.0, t + d);
        }
        if (t != before) {
            input.set_analog("throttle", std::abs(t) / 64.0);
            record.set_b(c::kReverse, t < 0.0 ? 1 : 0);
            throttle_written_ = {t, record.f(c::kThrottle)};
        }
    }
    // The mouse: the torso (or the pilot's head under FREE_LOOK). Past the twist limit the rest
    // of a sideways move becomes a leg turn that before_poll() steers off.
    if (dx_ != 0.0f || dy_ != 0.0f) {
        const float k = kModernDegreesPerCount * settings_.mouse_sensitivity;
        const float yaw = dx_ * k, pitch = (settings_.invert_mouse ? dy_ : -dy_) * k;
        dx_ = dy_ = 0.0f;
        if (free_look_ > 0) {
            input.move_analog("pilot_pan", yaw);
            input.move_analog("pilot_tilt", pitch);
        } else {
            input.move_analog("torso_tilt", pitch);
            const float pan = record.f(c::kTorsoPan);
            float rest = yaw;
            if (leg_turn_ != 0.0f && rest != 0.0f && (rest > 0.0f) != (leg_turn_ > 0.0f)) {
                const float back = std::min(std::abs(rest), std::abs(leg_turn_));
                leg_turn_ -= std::copysign(back, leg_turn_);
                rest -= std::copysign(back, rest);
            }
            float target = pan + rest;
            if (settings_.mouse_turns_legs) {
                const float limit = std::clamp(twist_limit_, 0.0f, 90.0f);
                const float hi = std::max(limit, pan), lo = std::min(-limit, pan);
                if (target > hi) {
                    leg_turn_ += target - hi;
                    target = hi;
                } else if (target < lo) {
                    leg_turn_ += target - lo;
                    target = lo;
                }
                leg_turn_ = std::clamp(leg_turn_, -kMaxLegTurn, kMaxLegTurn);
            }
            if (target != pan) input.move_analog("torso_pan", target - pan);
        }
    }
    if (look_reset_) { // DAT_1008de32/35, as COCKPIT_VIEW resets the look.
        record.set_b(c::kPilotTiltReset, 1);
        record.set_b(c::kPilotPanReset, 1);
        look_reset_ = false;
    }
    if (zoom_steps_ != 0 || cycle_zoom_) {
        double zoom = std::clamp(static_cast<double>(record.f(c::kZoomFactor)), 1.0, 4.0);
        if (zoom_steps_ != 0) zoom = std::clamp(zoom * std::pow(std::sqrt(2.0), zoom_steps_), 1.0, 4.0);
        if (cycle_zoom_) zoom = zoom < 1.9 ? 2.0 : zoom < 3.9 ? 4.0 : 1.0;
        input.set_analog("zoom_factor", zoom);
        zoom_steps_ = 0;
        cycle_zoom_ = false;
    }
}

std::optional<std::pair<std::uint16_t, CommandId>> ModernControls::next_key() {
    if (keys_.empty()) return std::nullopt;
    auto key = keys_.front();
    keys_.pop_front();
    return key;
}

bool ModernControls::take_default_groups() noexcept {
    return std::exchange(default_groups_, false);
}

} // namespace mech2
