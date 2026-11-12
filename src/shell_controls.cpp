#include "mech2/shell_controls.hpp"

#include "mech2/native_input.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <optional>
#include <stdexcept>

namespace mech2 {

namespace {

constexpr std::size_t kNameSize = 0x40, kDeviceSize = 0x10, kBindingSize = 0x18, kConfigSize = 0xf20;

std::uint32_t le32(std::span<const std::uint8_t> b, std::size_t at) {
    return static_cast<std::uint32_t>(b[at]) | static_cast<std::uint32_t>(b[at + 1]) << 8 |
        static_cast<std::uint32_t>(b[at + 2]) << 16 | static_cast<std::uint32_t>(b[at + 3]) << 24;
}

void put32(std::vector<std::uint8_t>& out, std::size_t at, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) out[at + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(v >> (8 * i));
}

bool iequal(const std::string& a, const std::string& b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
        return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
    });
}

// FUN_1000b7e9: the modifier conditions.
void conditions(std::string& out, std::uint32_t m) {
    if (m & 1) out += "\t+ keyboard\tControl\n";
    else if (m & 0x10) out += "\t- keyboard\tControl\n";
    if (m & 2) out += "\t+ keyboard\tAlt\n";
    else if (m & 0x20) out += "\t- keyboard\tAlt\n";
    if (m & 4) out += "\t+ keyboard\tShift\n";
    else if (m & 0x40) out += "\t- keyboard\tShift\n";
}

struct Writer {
    const std::vector<GiddiDevice>& devices;
    CockpitMap map;

    [[nodiscard]] const GiddiDevice* device(std::int32_t index) const { // FUN_1001fb34
        return index >= 0 && static_cast<std::size_t>(index) < devices.size() ? &devices[static_cast<std::size_t>(index)] : nullptr;
    }
    static std::string name_of(const std::vector<std::string>& names, std::int32_t i) {
        return i >= 0 && static_cast<std::size_t>(i) < names.size() ? names[static_cast<std::size_t>(i)] : std::string();
    }

    void axis(const std::string& name, const CockpitBinding& b) { // FUN_1000b8bc
        const auto* d = device(b.device);
        if (b.control < 0 || !d) return;
        ++map.analog;
        map.text += name + " {\n";
        map.text += std::string("\t") + ((b.modifiers & 0x80000000u) ? '-' : '+') + " " + d->name + "\t" +
            name_of(d->axes, b.control) + "\n";
        conditions(map.text, b.modifiers);
        map.text += "}\n";
    }

    void button(const std::string& name, const CockpitBinding& b) { // FUN_1000b974
        const auto* d = device(b.device);
        if (b.control < 0 || !d) return;
        ++map.discrete;
        map.text += name + " {\n";
        map.text += "\t+ " + d->name + "\t" + name_of(d->buttons, b.control) + "\n";
        conditions(map.text, b.modifiers);
        map.text += "}\n";
        if (name.compare(0, 13, "jumpjet_fire_") == 0) button("jumpjet_enabled", b);
    }

    void pair(const std::string& name, CockpitBinding b) { // FUN_1000ba42
        auto base = name;
        if (const auto at = base.find("_delta"); at != std::string::npos) base.resize(at);
        const bool inverted = (b.modifiers & 0x80000000u) != 0;
        button(base + (inverted ? "_plus" : "_minus"), b);
        b.control = b.second_control;
        b.modifiers = b.second_modifiers;
        button(base + (inverted ? "_minus" : "_plus"), b);
    }

    void block(const std::string& name, CockpitBinding b) { // FUN_1000bbc8
        if (b.control < 0) return;
        if (b.type == 0) axis(name, b);
        else if (b.type == 1) button(name, b);
        else if (b.type == 2) pair(name, b);
        // The camera's twins of the pilot's controls.
        if (name == "pilot_tilt") block("track_height_delta", b);
        else if (name == "pilot_pan") block("eyepoint_pan_delta", b);
        else if (name == "zoom_factor") {
            b.modifiers ^= 0x80000000u;
            block("track_distance_delta", b);
        } else if (name == "torso_tilt_reset") {
            block("pilot_tilt_reset", b);
            block("torso_pan_reset", b);
            block("pilot_pan_reset", b);
        } else if (name == "glance_up") block("track_height_minus", b);
        else if (name == "glance_down") block("track_height_plus", b);
        else if (name == "glance_right") block("eyepoint_pan_plus", b);
        else if (name == "glance_left") block("eyepoint_pan_minus", b);
    }
};

} // namespace

namespace {

// A table of `count` string pointers at `va` in a PE32 image (empty strings for null ones).
std::vector<std::string> pe_strings(std::span<const std::uint8_t> pe, std::uint32_t va, std::size_t count) {
    std::vector<std::string> out;
    if (pe.size() < 0x40) return out;
    const auto read_va = [&](std::uint32_t at) -> std::optional<std::size_t> {
        const std::size_t nt = le32(pe, 0x3c); // Widened: e_lfanew near 2^32 must not wrap the check.
        if (nt + 0x78 > pe.size()) return std::nullopt;
        const auto sections = static_cast<std::size_t>(pe[nt + 6] | pe[nt + 7] << 8);
        const auto optional = nt + 0x18;
        const auto base = le32(pe, optional + 0x1c);
        const auto table = optional + static_cast<std::size_t>(pe[nt + 0x14] | pe[nt + 0x15] << 8);
        for (std::size_t i = 0; i < sections; ++i) {
            const auto s = table + i * 40;
            if (s + 40 > pe.size()) break;
            const auto rva = at - base, start = le32(pe, s + 12), size = le32(pe, s + 16);
            if (rva >= start && rva - start < size) return std::size_t{le32(pe, s + 20)} + (rva - start);
        }
        return std::nullopt;
    };
    const auto table = read_va(va);
    if (!table) return out;
    for (std::size_t i = 0; i < count && *table + i * 4 + 4 <= pe.size(); ++i) {
        const auto pointer = le32(pe, *table + i * 4);
        std::string text;
        if (const auto at = pointer ? read_va(pointer) : std::nullopt)
            for (auto c = *at; c < pe.size() && pe[c]; ++c) text += static_cast<char>(pe[c]);
        out.push_back(std::move(text));
    }
    return out;
}

} // namespace

std::string giddi_joystick_class(const GiddiJoystick& j) {
    const auto has = [&](const char* s) { return j.oem_name.find(s) != std::string::npos; };
    const bool z = j.caps & 1, r = j.caps & 2, hat = (j.caps & 0x30) == 0x30;
    if (has("Tracker")) return "tracker";
    if (has("SideWinder") || (z && r && hat && j.buttons == 8)) return "sidewind";
    if (has("Flightstick Pro") || (z && hat && j.buttons == 4)) return "fltstick";
    if (has("Thrustmaster") || (r && hat && j.buttons == 4)) return "tmaster";
    return "joystick";
}

std::vector<GiddiDevice> giddi_devices(std::span<const GiddiJoystick> joysticks, std::span<const std::uint8_t> shell_dll) {
    std::vector<GiddiDevice> out;
    // FUN_10048085: the keyboard, 121 buttons and no axes.
    GiddiDevice keyboard{"keyboard", "keyboard", {}, {}, "Keyboard", {}, {}};
    for (const auto n : native_keyboard_names()) keyboard.buttons.emplace_back(n);
    keyboard.button_descriptions = pe_strings(shell_dll, 0x1008f788, keyboard.buttons.size());
    if (keyboard.button_descriptions.size() != keyboard.buttons.size()) keyboard.button_descriptions = keyboard.buttons;
    out.push_back(std::move(keyboard));
    // FUN_10047c75: the mouse.
    out.push_back({"mouse", "mouse", {"Down/Up", "Left/Right"}, {"LeftBtn", "MiddleBtn", "RightBtn"}, "Mouse",
        {"Mouse Down/Up Movement", "Mouse Left/Right Movement"}, {"Left button", "Middle button", "Right button"}});
    for (std::size_t j = 0; j < joysticks.size(); ++j) {
        const auto& caps = joysticks[j];
        const auto number = std::to_string(j + 1);
        GiddiDevice stick{"joystick" + number, giddi_joystick_class(caps), {"Down/Up", "Left/Right"}, {},
            caps.oem_name.empty() ? "Joystick " + number : caps.oem_name.substr(0, 63),
            {"Down/Up Movement", "Left/Right Movement"}, {}};
        auto axis = [&](const char* name, const char* description) {
            stick.axes.emplace_back(name);
            stick.axis_descriptions.emplace_back(description);
        };
        if (caps.caps & 1) {
            if (stick.kind == "tracker") axis("HeadRoll", "Left/Right Head Roll");
            else axis("Throttle", "Throttle Control");
        }
        if (caps.caps & 2) axis("Rudder", "Rudder Movement");
        if (caps.caps & 4) axis("5thAxis", "5th axis Movement");
        if (caps.caps & 8) axis("6thAxis", "6th axis Movement");
        // 0x20 slots of 12 bytes hold the button names.
        for (int b = 1; b <= std::min(caps.buttons, 32); ++b) {
            stick.buttons.push_back("Button" + std::to_string(b));
            stick.button_descriptions.push_back("Button " + std::to_string(b));
        }
        if (caps.caps & 0x10) {
            for (const auto* n : {"HatUp", "HatRight", "HatDown", "HatLeft"}) stick.buttons.emplace_back(n);
            for (const auto* n : {"Hat Up", "Hat Right", "Hat Down", "Hat Left"}) stick.button_descriptions.emplace_back(n);
        }
        out.push_back(std::move(stick));
    }
    return out;
}

CockpitBinding unbound_binding(std::size_t action) noexcept {
    return {action % 37 < 7 ? 0 : 1, -1, 0, 0, -1, -1};
}

const std::array<const char*, 37>& cockpit_actions() noexcept {
    static const std::array<const char*, 37> names{"throttle", "legs_pan_delta", "torso_pan", "torso_tilt", "pilot_pan",
        "pilot_tilt", "zoom_factor", "torso_tilt_reset", "glance_left", "glance_right", "glance_up", "glance_down",
        "jumpjet_enabled", "jumpjet_fire_forward", "jumpjet_fire_backward", "jumpjet_fire_left", "jumpjet_fire_right",
        "weapon_fire", "weapon_cycle", "weapon_cycle_group", "weapon_fire_group_1", "weapon_fire_group_2",
        "weapon_fire_group_3", "toggle_group_fire", "advance_target", "previous_target", "target_reticle",
        "target_friendly", "nearest_enemy", "inspect_target", "advance_nav", nullptr, nullptr, nullptr, nullptr, nullptr,
        nullptr};
    return names;
}

ControlConfig decode_control_config(std::span<const std::uint8_t> bytes) {
    if (bytes.size() < kConfigSize) throw std::runtime_error("a .CPC file is 0xf20 bytes");
    ControlConfig c;
    std::memcpy(c.name_bytes.data(), bytes.data(), kNameSize);
    for (std::size_t i = 0; i < c.devices.size(); ++i) {
        const auto at = kNameSize + i * kDeviceSize;
        c.devices[i].index = static_cast<std::int32_t>(le32(bytes, at));
        std::memcpy(c.devices[i].kind_bytes.data(), bytes.data() + at + 4, kDeviceSize - 4);
    }
    for (std::size_t i = 0; i < c.bindings.size(); ++i) {
        const auto at = kNameSize + c.devices.size() * kDeviceSize + i * kBindingSize;
        auto& b = c.bindings[i];
        b.type = static_cast<std::int32_t>(le32(bytes, at));
        b.device = static_cast<std::int32_t>(le32(bytes, at + 4));
        b.modifiers = le32(bytes, at + 8);
        b.second_modifiers = le32(bytes, at + 12);
        b.control = static_cast<std::int32_t>(le32(bytes, at + 16));
        b.second_control = static_cast<std::int32_t>(le32(bytes, at + 20));
    }
    return c;
}

std::vector<std::uint8_t> encode_control_config(const ControlConfig& c) {
    std::vector<std::uint8_t> out(kConfigSize, 0);
    std::memcpy(out.data(), c.name_bytes.data(), kNameSize);
    for (std::size_t i = 0; i < c.devices.size(); ++i) {
        const auto at = kNameSize + i * kDeviceSize;
        put32(out, at, static_cast<std::uint32_t>(c.devices[i].index));
        std::memcpy(out.data() + at + 4, c.devices[i].kind_bytes.data(), kDeviceSize - 4);
    }
    for (std::size_t i = 0; i < c.bindings.size(); ++i) {
        const auto at = kNameSize + c.devices.size() * kDeviceSize + i * kBindingSize;
        const auto& b = c.bindings[i];
        put32(out, at, static_cast<std::uint32_t>(b.type));
        put32(out, at + 4, static_cast<std::uint32_t>(b.device));
        put32(out, at + 8, b.modifiers);
        put32(out, at + 12, b.second_modifiers);
        put32(out, at + 16, static_cast<std::uint32_t>(b.control));
        put32(out, at + 20, static_cast<std::uint32_t>(b.second_control));
    }
    return out;
}

void attach_cockpit_devices(ControlConfig& c, const std::vector<GiddiDevice>& devices) {
    std::array<bool, 16> named{};
    for (std::size_t i = 0; i < 16; ++i) {
        named[i] = c.devices[i].index != -1;
        c.devices[i].index = -1;
    }
    // Each live device claims the first unclaimed slot of its class.
    for (std::size_t live = 0; live < std::min<std::size_t>(devices.size(), 16); ++live)
        for (std::size_t k = 0; k < 16 && !devices[live].kind.empty(); ++k)
            if (iequal(c.devices[k].kind(), devices[live].kind) && c.devices[k].index == -1) {
                c.devices[k].index = static_cast<std::int32_t>(live);
                break;
            }
    // A joystick class nobody has takes the first joystick no slot holds (message 0x65).
    for (std::size_t i = 0; i < 16; ++i) {
        if (!named[i] || c.devices[i].index != -1 || c.devices[i].kind_bytes[0] == 0) continue;
        for (std::size_t live = 0; live < std::min<std::size_t>(devices.size(), 16); ++live) {
            if (devices[live].name.empty() || devices[live].name[0] != 'j') continue;
            const bool held = std::any_of(c.devices.begin(), c.devices.end(),
                [&](const auto& d) { return d.index == static_cast<std::int32_t>(live); });
            if (!held) {
                c.devices[i].index = static_cast<std::int32_t>(live);
                break;
            }
        }
    }
    for (auto& b : c.bindings) {
        if (b.device < 0 || b.device >= 16) continue;
        const auto live = c.devices[static_cast<std::size_t>(b.device)].index;
        if (live < 0 || static_cast<std::size_t>(live) >= devices.size()) continue; // Left as it was
        const auto& d = devices[static_cast<std::size_t>(live)];
        const auto count = b.type == 0 && b.second_control == -1 ? d.axes.size() : d.buttons.size();
        if (b.control < 0 || static_cast<std::size_t>(b.control) >= count) b.device = -1;
        else b.device = live;
    }
    // The table then lists the live devices: strncpy of 16 into the 12-byte class (its tail
    // lands on the next index, set next), or a cleared first byte.
    for (std::size_t i = 0; i < 16; ++i) {
        if (i < devices.size()) {
            c.devices[i].index = static_cast<std::int32_t>(i);
            c.devices[i].kind_bytes.fill(0);
            std::memcpy(c.devices[i].kind_bytes.data(), devices[i].kind.data(), std::min<std::size_t>(devices[i].kind.size(), 12));
        } else {
            c.devices[i].index = -1;
            c.devices[i].kind_bytes[0] = 0;
        }
    }
}

CockpitMap cockpit_input_map(ControlConfig& config, const std::vector<GiddiDevice>& devices) {
    auto& bs = config.bindings;
    // The second half of a pair takes its own modifiers, or the first's when it is the same control.
    for (auto& b : bs) {
        if (b.type < 0) continue;
        if (b.type < 2) b.second_modifiers = 0;
        else if (b.type == 2)
            b.second_modifiers = b.second_control == b.control ? (b.modifiers & 7) << 4 : b.modifiers;
    }
    // A binding with a held modifier makes the others on the same control require it up.
    for (std::size_t i = 0; i < bs.size(); ++i) {
        const auto held = (bs[i].modifiers & 7) << 4;
        if (bs[i].device < 0 || (bs[i].modifiers & 7) == 0) continue;
        for (std::size_t j = 0; j < bs.size(); ++j) {
            if (j == i || bs[j].device < 0) continue;
            if (bs[i].type == 0) {
                if (bs[j].type == 0 && bs[j].control == bs[i].control) bs[j].modifiers |= held;
                continue;
            }
            if (bs[i].type > 2 || bs[j].type == 0) continue;
            if (bs[j].control == bs[i].control) bs[j].modifiers |= held;
            if (bs[j].type == 2 && bs[j].second_control == bs[i].control) bs[j].second_modifiers |= held;
            if (bs[j].type == 2 && bs[i].second_control == bs[j].control) bs[j].modifiers |= (bs[i].second_modifiers & 7) << 4;
            if (bs[j].type == 2 && bs[j].second_control == bs[i].second_control)
                bs[j].second_modifiers |= (bs[i].second_modifiers & 7) << 4;
        }
    }
    Writer w{devices, {}};
    w.map.text = "# mw2shell CockPit Config generated map file\n";
    const auto& actions = cockpit_actions();
    for (std::size_t i = 0; i < bs.size(); ++i) {
        if (bs[i].device < 0) continue;
        if (const auto* name = actions[i % actions.size()]) w.block(name, bs[i]);
        bs[i].modifiers &= 0x80000007u;
        bs[i].second_modifiers = 0;
    }
    // The legs turn with GreyDelete / GreyPageDown while the jump jets are lit.
    std::int32_t keyboard = -1;
    for (std::size_t d = 0; d < devices.size() && keyboard < 0; ++d)
        if (devices[d].kind == "keyboard") keyboard = static_cast<std::int32_t>(d);
    CockpitBinding legs{1, keyboard, 0, 0xffffffffu, 0x66, -1};
    w.block("legs_pan_minus", legs);
    w.block("jumpjet_enabled", legs);
    legs.control = 100;
    w.block("legs_pan_plus", legs);
    w.block("jumpjet_enabled", legs);
    w.map.text += "# analog count = " + std::to_string(w.map.analog) + "\n";
    w.map.text += "# discrete count = " + std::to_string(w.map.discrete) + "\n";
    w.map.ok = w.map.analog < 0x29 && w.map.discrete < 0x5b;
    return w.map;
}

} // namespace mech2
