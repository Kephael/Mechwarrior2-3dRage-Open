#pragma once

#include "mech2/input.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace mech2 {

// The player's control record, 0x1008de00..0x1008de93. INPUT.MAP actions write it (analog
// targets are floats, the rest bytes); FUN_10018d6b points the player's controller at
// 0x1008de50 (+0x00 torso_tilt, +0x04 torso_pan, +0x08 throttle, +0x10 legs_pan_delta).
inline constexpr std::size_t kNativeControlRecordSize = 0x95;
struct NativeControlRecord {
    std::array<std::uint8_t, kNativeControlRecordSize> bytes{};
    [[nodiscard]] float f(std::uint16_t offset) const noexcept;
    void set_f(std::uint16_t offset, float value) noexcept;
    [[nodiscard]] std::uint8_t b(std::uint16_t offset) const noexcept { return bytes[offset]; }
    void set_b(std::uint16_t offset, std::uint8_t value) noexcept { bytes[offset] = value; }
};
// Record offsets (address - 0x1008de00) used outside the poller.
namespace native_control {
inline constexpr std::uint16_t kMenuItem = 0x00, kMenuValue = 0x04, kMenuEnter = 0x0e, kMenuAbort = 0x0f;
inline constexpr std::uint16_t kPilotTilt = 0x10, kPilotPan = 0x14, kEyepointTilt = 0x18, kEyepointPan = 0x1c;
inline constexpr std::uint16_t kEyepointSlide = 0x20, kTrackDistance = 0x24, kTrackHeight = 0x28, kZoomFactor = 0x2c;
inline constexpr std::uint16_t kPilotTiltReset = 0x32, kPilotPanReset = 0x35, kGlanceLeft = 0x36;
inline constexpr std::uint16_t kEyepointTiltReset = 0x3c, kEyepointPanReset = 0x3f, kZoomFactorReset = 0x48;
inline constexpr std::uint16_t kTorsoTilt = 0x50, kTorsoPan = 0x54, kThrottle = 0x58, kLegsPan = 0x60;
inline constexpr std::uint16_t kTorsoTiltReset = 0x68, kTorsoPanSet = 0x6b, kTorsoPanReset = 0x6c, kJumpjet = 0x6d, kJetLeft = 0x6e;
inline constexpr std::uint16_t kJetRight = 0x6f, kJetForward = 0x70, kJetBackward = 0x71, kThrottleSet = 0x74;
inline constexpr std::uint16_t kWeaponFire = 0x75, kWeaponCycle = 0x76, kFireGroup = 0x77, kFireGroup1 = 0x78;
inline constexpr std::uint16_t kCycleGroup = 0x7b, kToggleGroupFire = 0x7c, kReverse = 0x7f;
inline constexpr std::uint16_t kAdvanceNav = 0x80, kInspectTarget = 0x8a, kSelfDestruct = 0x93;
// DAT_1008de94, the player's control +0x44: LEMMY and FLYGIRL set it, and FUN_1001a530 then
// gives a mech without jets (fuel -2) a three-jet pack.
inline constexpr std::uint16_t kJetPack = 0x94;
} // namespace native_control

// FUN_10036440's writes to the control record (throttle presets, reverse, weapon, inspect,
// autopilot, self-destruct bytes and RESET_INPUTS). Returns true when that is the whole
// effect; ADD_WEAPON_TO_GROUP_n (FUN_10041ba0) and the rest are not record writes.
bool native_control_command(NativeControlRecord& record, CommandId command);

// INPUT.MAP action table 0x1018a850 (87 entries of 32 bytes): {name, target, type (0 analog,
// 1 held, 2 pulse), default, min, max, key acceleration shift, output shift}.
struct NativeInputAction {
    std::string_view name;
    std::uint16_t offset{}; // Target - 0x1008de00.
    std::uint8_t type{};
    std::int32_t initial{}, minimum{}, maximum{};
    std::uint8_t accel_shift{}, output_shift{};
};
[[nodiscard]] std::span<const NativeInputAction> native_input_actions() noexcept;
// FUN_10037c10: case-insensitive lookup; -1 when absent.
[[nodiscard]] int native_input_action(std::string_view name) noexcept;

// Driver control names: keyboard 0x10184cb8 (121 scancode bits; bit = mapped scancode - 1),
// mouse 0x10184648/0x10184660, joystick FUN_10039250 (axes Down/Up, Left/Right, Throttle,
// Rudder, 5thAxis, 6thAxis; buttons Button1..N then HatUp, HatRight, HatDown, HatLeft).
enum class NativeInputDeviceKind : std::uint8_t { Keyboard, Mouse, Joystick };
[[nodiscard]] std::span<const std::string_view> native_keyboard_controls() noexcept;
// FUN_100371d0: an extended scancode below 0x59 is remapped through 0x10185288 (0 drops it).
[[nodiscard]] std::uint8_t native_keyboard_scancode(std::uint8_t scancode, bool extended) noexcept;
// FUN_10037120: virtual key -> key word through 0x10185088; other keys use the lowercased
// MapVirtualKey(vk, 2) character `character` (0 drops the key).
[[nodiscard]] std::uint16_t native_virtual_key_word(std::uint8_t vk, char character) noexcept;

// FUN_10039c10: a joystick position about `centre` with dead zone `dead`, scaled into
// -0x10000..0x10000 (x87 truncation).
[[nodiscard]] std::int32_t native_joystick_axis(std::int32_t position, std::int32_t dead, std::int32_t centre,
                                                double scale) noexcept;

// The keyboard's button names (0x10184cb8; '*' marks keys INPUT.MAP cannot name), by
// scancode - 1.
[[nodiscard]] std::span<const std::string_view> native_keyboard_names() noexcept;

struct NativeInputDevice {
    std::string name; // The INPUT.MAP name that opened it (0x10071da0), e.g. "joystick1".
    NativeInputDeviceKind kind{};
    bool enabled{};   // 0x10071e68: FUN_100377c0 found and opened the device.
    std::vector<std::string> axis_names, button_names;
    std::array<std::int32_t, 16> axes{};      // 0x10072280 + device * 0x50
    std::array<std::uint32_t, 4> buttons{};   // 0x100722c0 + device * 0x50 (bitfield)
};

// FUN_10038150 condition {state word, mask, '-' flag}.
struct NativeInputCondition {
    int device{};
    int word{};
    std::uint32_t mask{};
    bool negate{};
};
// FUN_10037d00 analog descriptor (0x10186d98, 0x32 bytes), one per target.
struct NativeAnalogDescriptor {
    std::uint16_t target{};
    std::int32_t range{}, min16{}, initial{}; // +0x08, +0x0c, +0x10 (initial in -0x10000..0x10000)
    std::uint8_t output_shift{};              // +0x14
    bool active{};                            // +0x15
    std::int32_t velocity{}, position{};      // +0x16, +0x1a
    std::uint8_t accel_shift{};               // +0x1e
    bool delta{};                             // +0x04 points at +0x1a (the name has "_delta")
    int plus{-1}, minus{-1}, reset{-1}, set{-1}; // +0x22/+0x26/+0x2a/+0x2e target offsets
    double carry{};                           // Port extension: move_analog's fraction of a step.
};
// FUN_10038000 analog slot (0x10185498, 0x80 bytes).
struct NativeAnalogSlot {
    int device{-1};          // +0x00
    int axis{};              // +0x04
    bool has_axis{};         // +0x08 axis pointer
    std::int32_t last{};     // +0x0c
    std::int32_t sign{1};    // +0x10
    int descriptor{};        // +0x14
    std::vector<NativeInputCondition> conditions; // +0x18 count, +0x1c entries (8 at most)
    bool menu{};             // +0x7c
};
// FUN_100382f0 discrete binding (0x10187760, 0x6e bytes).
struct NativeDiscreteBinding {
    std::uint16_t target{};
    bool pulse{};    // +4: type 2
    bool previous{}; // +5
    std::vector<NativeInputCondition> conditions;
    bool menu{};     // +0x0a
};

class NativeInput {
public:
    // Devices FUN_100377c0 can open: the keyboard and mouse always, joystick1..N if present.
    explicit NativeInput(int joysticks = 0);

    // FUN_10038680: INPUT.MAP (FUN_100382f0), then GIDDI\<name without trailing digits>.std
    // for every opened device. `standard` returns that file's text, if any.
    bool load(std::string_view input_map,
              const std::function<std::optional<std::string>(std::string_view)>& standard,
              std::string* error = nullptr);
    // FUN_100382f0 for one file.
    bool parse(std::string_view text, std::string* error = nullptr);

    // FUN_10037050 keyboard messages: WM_(SYS)KEYDOWN sets the scancode bit, WM_(SYS)KEYUP
    // clears it and queues `word` (FUN_10037120, with the modifiers held at release).
    void key_down(std::uint8_t scancode, bool extended);
    void key_up(std::uint8_t scancode, bool extended, std::uint16_t word);
    void queue_key(std::uint16_t word);
    // Holds a keyboard control by its 0x10184cb8 name (bit + 1 as an unextended scancode).
    bool hold(std::string_view control, bool down = true);
    // FUN_10034d50: the cursor inside the client area sets Down/Up and Left/Right in
    // -0x10000..0x10000; buttons Left, Middle, Right. `active` is DAT_1017f0f4.
    void mouse(int x, int y, int width, int height, bool left, bool middle, bool right, bool active);
    // FUN_10039a40 for joystick `index` (0-based): axes already in -0x10000..0x10000, buttons as
    // dwButtons, `hat` 0 up, 1 right, 2 down, 3 left, -1 centred.
    void joystick(int index, std::span<const std::int32_t> axes, std::uint32_t buttons, int hat);

    // FUN_10038c60. `elapsed` is DAT_1017ef9c, `enabled` DAT_1018548c and `keyboard_blocked`
    // DAT_10180388 (the network message prompt).
    void poll(std::int32_t elapsed, bool enabled, bool keyboard_blocked = false);
    // DAT_1008de64 after the poll: the next queued key word, or 0.
    [[nodiscard]] std::uint16_t key_word() const noexcept { return key_word_; }

    // FUN_10036440's writes to the control record. Returns true when that is the command's
    // whole effect here (throttle presets, reverse, weapon and target bytes, reset inputs).
    bool command(CommandId command);
    // FUN_10041ba0 requests (ADD_WEAPON_TO_GROUP_1..3) since the last controls() call.
    [[nodiscard]] AnalogControlState controls();
    // Commands equal to the target/nav bytes set this poll (FUN_10036440's inverse).
    [[nodiscard]] std::vector<CommandId> record_commands() const;

    // Device axis recentres requested by reset actions (driver vtable +0x10): {device, axis}.
    [[nodiscard]] std::vector<std::pair<int, int>> take_recentres();

    // Port extensions for the modern controls (ModernControls), which drive the record by
    // action name rather than through device conditions.
    // An INPUT.MAP held (type 1) or pulse (type 2) action held: poll() applies it after the
    // bindings, a pulse once per hold. A held _plus/_minus action registers its analog slot
    // as an INPUT.MAP binding would. False for an unknown or analog action.
    bool hold_action(std::string_view action, bool held);
    // An analog action's position moved by `amount` in its record units (degrees for the
    // torso and pilot, the zoom factor, 1/64 of full throttle) or set to `value`, written to
    // the record at once and clamped to the action's range. The slot is registered if absent.
    bool move_analog(std::string_view action, double amount);
    bool set_analog(std::string_view action, double value);

    NativeControlRecord& record() noexcept { return record_; }
    const NativeControlRecord& record() const noexcept { return record_; }
    [[nodiscard]] const std::vector<NativeInputDevice>& devices() const noexcept { return devices_; }
    [[nodiscard]] const std::vector<NativeAnalogDescriptor>& descriptors() const noexcept { return descriptors_; }
    [[nodiscard]] const std::vector<NativeAnalogSlot>& slots() const noexcept { return slots_; }
    [[nodiscard]] const std::vector<NativeDiscreteBinding>& bindings() const noexcept { return bindings_; }
    [[nodiscard]] bool has_analog(std::uint16_t target) const noexcept;
    [[nodiscard]] int keyboard_device() const noexcept { return keyboard_; }
    [[nodiscard]] bool key_bit(int bit) const noexcept;

private:
    int open_device(std::string_view name);
    int axis_index(int device, std::string_view name) const;
    int control_index(int device, std::string_view name) const;
    int descriptor_for(int action);
    int slot_for(int action, std::string_view device, int axis);
    bool conditions(std::string_view& rest, std::vector<NativeInputCondition>& out);
    bool condition_true(std::span<const NativeInputCondition> c) const;
    void reset_descriptor(NativeAnalogSlot& slot, NativeAnalogDescriptor& d);
    void set_descriptor(NativeAnalogDescriptor& d);
    bool integrate(NativeAnalogSlot& slot, std::int32_t elapsed);

    int joysticks_{};
    std::vector<NativeInputDevice> devices_;
    std::vector<NativeAnalogDescriptor> descriptors_;
    std::vector<NativeAnalogSlot> slots_;
    std::vector<NativeDiscreteBinding> bindings_;
    int keyboard_{-1};
    std::array<std::uint32_t, 4> live_keys_{}; // 0x1008dec0
    std::array<std::uint16_t, 64> ring_{};     // 0x1008ded0
    int ring_read_{}, ring_write_{};           // 0x10071b38, 0x10071b3c
    std::uint16_t key_word_{};
    bool mouse_centred_{};                     // DAT_1018466c
    NativeControlRecord record_;
    std::int8_t add_to_group_{-1};
    std::vector<std::pair<int, int>> recentres_;
    struct HeldAction { int action{}; bool held{}, previous{}; };
    std::vector<HeldAction> held_actions_; // hold_action(), in first-use order.
    NativeAnalogDescriptor* analog(std::string_view action);
    void write_analog(const NativeAnalogDescriptor& d);
};

} // namespace mech2
