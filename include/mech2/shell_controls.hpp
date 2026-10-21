#pragma once

#include <array>
#include <cstring>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace mech2 {

// A GIDDI input device as the shell's drivers describe it (0x78-byte records from
// FUN_1001f9f0): +0x04 the name INPUT.MAP uses ("keyboard", "mouse", "joystick1"), +0x50 the
// class a .CPC file names it by ("keyboard", "mouse", or a joystick class such as
// "sidewind"), +0x68 the axis names and +0x70 the button names.
struct GiddiDevice {
    std::string name;
    std::string kind;
    std::vector<std::string> axes, buttons;
    std::string display;                                   // +0x10: "Keyboard", "Mouse", "Joystick 1"
    std::vector<std::string> axis_descriptions, button_descriptions; // +0x64, +0x6c
};
// A joystick as joyGetDevCapsA reports it: the registry's OEM name (empty: none), wCaps
// (JOYCAPS_HASZ 1, HASR 2, HASU 4, HASV 8, HASPOV 0x10, POV4DIR 0x20) and wNumButtons.
struct GiddiJoystick {
    std::string oem_name;
    std::uint32_t caps{};
    int buttons{};
};
// FUN_10047ab1: the class a joystick's .CPC file is named by. The OEM name holding
// "Tracker" (case-sensitively) gives "tracker"; "SideWinder", or Z, R and a four-way hat with
// 8 buttons, "sidewind"; "Flightstick Pro", or Z and a four-way hat with 4 buttons,
// "fltstick"; "Thrustmaster", or R and a four-way hat with 4 buttons, "tmaster"; else
// "joystick".
[[nodiscard]] std::string giddi_joystick_class(const GiddiJoystick& joystick);
// The keyboard (121 buttons, the table at 0x1008f5a0, the same as MW2.DLL's), the mouse
// (Down/Up, Left/Right; LeftBtn, MiddleBtn, RightBtn), then joystick1.. (FUN_10046a66):
// Down/Up and Left/Right, then for its caps Throttle (HeadRoll for a tracker), Rudder,
// 5thAxis and 6thAxis; Button1..N; HatUp, HatRight, HatDown, HatLeft with a hat. Its display
// name is the OEM name, else "Joystick N".
// The descriptions ("Escape Key", "Mouse Down/Up Movement") come from MW2SHELL.DLL's tables
// at 0x1008f788 and 0x1008f530 when `shell_dll` is given, else they repeat the names.
[[nodiscard]] std::vector<GiddiDevice> giddi_devices(std::span<const GiddiJoystick> joysticks = {},
    std::span<const std::uint8_t> shell_dll = {});

// One of a .CPC file's 148 bindings (4 sets of the 37 actions at 0x1007a8a8), 0x18 bytes.
struct CockpitBinding {
    std::int32_t type{};           // 0 an axis, 1 a button, 2 a pair (_minus / _plus)
    std::int32_t device{-1};       // The device table slot (-1: unbound)
    std::uint32_t modifiers{};     // Bits 0..2 Control/Alt/Shift held, 4..6 not held; bit 31 inverts
    std::uint32_t second_modifiers{}; // The pair's second half
    std::int32_t control{-1};
    std::int32_t second_control{-1};
};

// giddi\configNN.cpc (FUN_1000d033 / FUN_1000d147): a 0x40-byte name, 16 devices {index,
// 12-byte class name}, then the bindings: 0xf20 bytes.
struct ControlConfig {
    // The fields keep their bytes past the terminator, as strcpy over them leaves them.
    std::array<char, 0x40> name_bytes{};
    struct Device {
        std::int32_t index{-1};
        std::array<char, 12> kind_bytes{};
        [[nodiscard]] std::string kind() const { return {kind_bytes.data(), strnlen(kind_bytes.data(), kind_bytes.size())}; }
    };
    [[nodiscard]] std::string name() const { return {name_bytes.data(), strnlen(name_bytes.data(), name_bytes.size())}; }
    std::array<Device, 16> devices{};
    std::array<CockpitBinding, 148> bindings{};
};
[[nodiscard]] ControlConfig decode_control_config(std::span<const std::uint8_t> bytes);
[[nodiscard]] std::vector<std::uint8_t> encode_control_config(const ControlConfig& config);
// FUN_1000cade: an unbound binding; the first seven actions are axes, the rest buttons.
[[nodiscard]] CockpitBinding unbound_binding(std::size_t action) noexcept;
// The 37 action names (0x1007a8a8); the last six are null.
[[nodiscard]] const std::array<const char*, 37>& cockpit_actions() noexcept;

// FUN_1000c6de: the configuration's device slots matched to `devices` by class
// (case-insensitively); bindings then name a live device, and lose controls it lacks. A
// slot naming a joystick class no live device has takes the first unclaimed joystick.
void attach_cockpit_devices(ControlConfig& config, const std::vector<GiddiDevice>& devices);

// FUN_1000bfab: INPUT.MAP for the bindings (`config` attached to `devices`). Held modifiers
// become "not held" conditions on the other bindings of the same control; pairs split into
// _minus / _plus; pilot_tilt, pilot_pan, zoom_factor, torso_tilt_reset and the glances also
// write their camera twins; every jumpjet_fire_ binding adds a jumpjet_enabled one; and
// GreyDelete / GreyPageDown always turn the legs with the jump jets enabled. `ok` is false
// past 40 analog or 90 discrete blocks ("Error: Sim can not handle that many controls").
// The bindings keep what it does to them (their exclusion bits, then each written binding's
// modifiers masked with 0x80000007), as the configuration saved after it does.
struct CockpitMap { std::string text; int analog{}, discrete{}; bool ok{}; };
[[nodiscard]] CockpitMap cockpit_input_map(ControlConfig& config, const std::vector<GiddiDevice>& devices);

} // namespace mech2
