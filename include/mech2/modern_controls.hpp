#pragma once
// Modern keyboard and mouse controls (a port extension; MW2.DLL drives the cockpit only through
// INPUT.MAP and GAMEKEY.MAP). The layout follows MechWarrior 5: Clans: W/S move the throttle
// through zero into reverse, A/D turn, a captured mouse aims the torso, the mouse buttons fire
// weapon groups. Everything is translated into the original's inputs: INPUT.MAP actions and
// analog positions through NativeInput, and GAMEKEY.MAP commands with their key words, so the
// simulation sees nothing a keyboard and joystick could not have done.
#include "mech2/input.hpp"
#include "mech2/native_input.hpp"
#include "mech2/npc_combat.hpp"

#include <array>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace mech2 {

enum class ControlScheme : std::uint8_t { Classic, Modern };

// An input: a keyboard key as its USB HID usage (the SDL_Scancode value), or a mouse button
// (0x200 + SDL_BUTTON_LEFT..X2) or wheel direction.
using ModernInput = std::uint16_t;
namespace modern_input {
inline constexpr ModernInput kMouseLeft = 0x201, kMouseMiddle = 0x202, kMouseRight = 0x203, kMouse4 = 0x204,
    kMouse5 = 0x205, kWheelUp = 0x210, kWheelDown = 0x211;
inline constexpr ModernInput kLeftCtrl = 0xe0, kLeftShift = 0xe1, kLeftAlt = 0xe2, kRightCtrl = 0xe4,
    kRightShift = 0xe5, kRightAlt = 0xe6;
} // namespace modern_input
// Modifier bits of a chord.
inline constexpr std::uint8_t kModernCtrl = 1, kModernShift = 2, kModernAlt = 4;

// "W", "Space", "Keypad5", "LeftCtrl", "MouseLeft", "WheelUp", ...; empty when unnamed.
[[nodiscard]] std::string modern_input_name(ModernInput input);
// Case-insensitive.
[[nodiscard]] std::optional<ModernInput> parse_modern_input(std::string_view name);

enum class ModernAction : std::uint8_t {
    Command,        // A GAMEKEY.MAP command, on the press.
    Hold,           // An INPUT.MAP held or pulse action (legs_pan_minus, jumpjet_enabled, ...).
    ThrottleUp,     // The throttle as one signed lever: up through zero out of reverse,
    ThrottleDown,   // down through zero into it, stopping at zero until pressed again.
    FullStop,
    ThrottlePreset, // `value` tenths of full forward throttle.
    ThrottleDecay,  // Toggles the throttle returning to zero when no throttle key is held.
    FreeLook,       // While held the mouse turns the pilot's head; releasing looks ahead again.
    FireGroup,      // Weapon group `value` (1..3), pressed again whenever one of its weapons is ready.
    ZoomIn, ZoomOut, CycleZoom,
    TogglePower,    // STARTUP_MECH when shut down, else SHUTDOWN_MECH.
    DefaultGroups,  // modern_default_weapon_groups().
};
struct ModernBinding {
    ModernInput input{};
    std::uint8_t modifiers{};
    ModernAction action{};
    CommandId command{CommandId::Unknown}; // Command.
    int hold{-1};                          // Hold: the INPUT.MAP action (native_input_action).
    std::uint8_t value{};                  // ThrottlePreset, FireGroup.
    friend bool operator==(const ModernBinding&, const ModernBinding&) = default;
};
// "THROTTLE_UP W", "PREV_TARGET Shift+T", "legs_pan_minus A": the action is a modern name
// (THROTTLE_UP, THROTTLE_DOWN, FULL_STOP, THROTTLE_10..THROTTLE_100, THROTTLE_DECAY, FREE_LOOK,
// FIRE_GROUP_1..3, ZOOM_IN, ZOOM_OUT, CYCLE_ZOOM, TOGGLE_POWER, DEFAULT_WEAPON_GROUPS), else a
// GAMEKEY.MAP command, else an INPUT.MAP held or pulse action.
[[nodiscard]] std::optional<ModernBinding> parse_modern_binding(std::string_view action, std::string_view chord);
[[nodiscard]] std::string modern_action_name(const ModernBinding& binding);
[[nodiscard]] std::string modern_chord_name(ModernInput input, std::uint8_t modifiers);
// The MechWarrior 5: Clans layout over the original's functions (docs/viewer.md lists it).
[[nodiscard]] const std::vector<ModernBinding>& default_modern_bindings();

// MECH2CTL.CFG beside the shell's MW2REG.CFG.
struct ControlSettings {
    ControlScheme scheme{ControlScheme::Modern};
    float mouse_sensitivity{1.0f}; // Times kModernDegreesPerCount.
    bool invert_mouse{false};
    bool throttle_decay{false};
    bool weapon_groups_by_type{true}; // modern_default_weapon_groups() as a mission starts.
    bool mouse_turns_legs{true};      // The mouse pushed past the twist limit turns the legs.
    std::vector<ModernBinding> bindings = default_modern_bindings();
    friend bool operator==(const ControlSettings&, const ControlSettings&) = default;
};
inline constexpr std::string_view kControlSettingsFile = "MECH2CTL.CFG";
inline constexpr float kModernDegreesPerCount = 0.05f;
// "key=value" lines and "bind ACTION INPUT" lines; any bind line replaces the default bindings.
// Unknown lines are skipped and reported in `rejected`.
[[nodiscard]] ControlSettings parse_control_settings(std::string_view text, std::vector<std::string>* rejected = nullptr);
[[nodiscard]] std::string format_control_settings(const ControlSettings& settings);
// A missing or unreadable file gives the defaults.
[[nodiscard]] ControlSettings load_control_settings(const std::filesystem::path& file);
void save_control_settings(const std::filesystem::path& file, const ControlSettings& settings);
// The sensitivities the game's menus step through, with `current` in its place when it is
// another value (a hand-edited file or --mouse-sensitivity).
[[nodiscard]] std::vector<float> modern_mouse_sensitivities(float current);
[[nodiscard]] std::string format_mouse_sensitivity(float value);

// MechWarrior 5's groups by weapon kind: energy weapons, then ballistic, then missiles, each
// kind present taking the next group (0..2) so the first two buttons always fire something.
[[nodiscard]] std::array<std::int32_t, kNativeWeaponSlots> modern_default_weapon_groups(
    std::span<const NativeNpcWeaponSlot> slots);

// What the controls read from the simulation each frame.
struct ModernFrameContext {
    bool powered_down{};       // TOGGLE_POWER.
    float twist_limit_deg{90}; // Physics +0xe0: the mouse's torso range.
    float heading_deg{};       // Legs heading, for the mouse's leg turns.
    std::span<const NativeNpcWeaponSlot> weapons; // FIRE_GROUP presses a group with a ready weapon.
};

class ModernControls {
public:
    explicit ModernControls(ControlSettings settings);

    // The original owns the keyboard (its menu, a chat line, the death and mission-over
    // prompts): every key is forwarded and the held actions let go.
    void set_passthrough(bool passthrough);
    [[nodiscard]] bool passthrough() const noexcept { return passthrough_; }
    // A key or button press. `word` is the key's native word with modifiers() applied (0 for
    // none), `classic` its GAMEKEY.MAP command and `menu` whether the key goes to the original
    // whatever its binding: an open menu takes the word, or it is CTRL-Q.
    // True when the key belongs to the original: the caller passes it to NativeInput. Either
    // way the word is queued for next_key().
    bool press(ModernInput input, std::uint16_t word = 0, CommandId classic = CommandId::Unknown, bool menu = false);
    // True when the press was forwarded.
    bool release(ModernInput input);
    void motion(float dx, float dy);
    void wheel(int steps);
    // CTRL / SHIFT / ALT from held modifier keys that are not bound to an action (with the
    // free look on Left Ctrl, CTRL combinations take Right Ctrl), or from all of them in
    // passthrough.
    [[nodiscard]] std::uint8_t modifiers() const noexcept;
    // CTRL / SHIFT / ALT from every held modifier key, bound or not (CTRL-Q with the free
    // look's Left Ctrl).
    [[nodiscard]] std::uint8_t held_modifiers() const noexcept;

    // Before NativeInput::poll: held actions and the fire-group triggers.
    void before_poll(NativeInput& input, const ModernFrameContext& context);
    // After the poll: throttle, torso, pilot and zoom positions, the look reset.
    void after_poll(NativeInput& input, double seconds);
    // Key words with their commands, in press order (the word is 0 for a mouse binding).
    [[nodiscard]] std::optional<std::pair<std::uint16_t, CommandId>> next_key();
    // DEFAULT_WEAPON_GROUPS since the last call.
    [[nodiscard]] bool take_default_groups() noexcept;

    [[nodiscard]] const ControlSettings& settings() const noexcept { return settings_; }
    // The in-game menu's changes: everything but the scheme and the bindings, which keep the
    // pressed inputs' pointers good.
    void set_options(const ControlSettings& settings) noexcept;
    [[nodiscard]] bool throttle_decay() const noexcept { return decay_; }
    [[nodiscard]] bool free_look() const noexcept { return free_look_ > 0; }

private:
    const ModernBinding* find(ModernInput input, std::uint8_t modifiers) const;
    [[nodiscard]] std::uint8_t modifier_state(bool bound_too) const noexcept;
    void activate(const ModernBinding& b, std::uint16_t word);
    void deactivate(const ModernBinding& b);
    void release_all();

    ControlSettings settings_;
    bool passthrough_{};
    bool decay_{};
    std::array<bool, 7> modifier_down_{};   // HID 0xe0..0xe6
    std::array<bool, 7> modifier_bound_{};
    // Each pressed input: the binding it started, or null when it was forwarded.
    std::map<ModernInput, const ModernBinding*> pressed_;
    std::map<int, int> holds_;              // INPUT.MAP action -> inputs holding it
    std::array<int, 3> group_held_{};
    int throttle_up_{}, throttle_down_{};
    bool up_blocked_{}, down_blocked_{};    // Stopped at zero until the key is pressed again.
    std::optional<double> preset_;
    // The lever as last written and the record value it gave: the record keeps 1/1024 steps,
    // which would eat small per-frame moves at high frame rates.
    std::optional<std::pair<double, float>> throttle_written_;
    int free_look_{};
    bool look_reset_{};
    float dx_{}, dy_{};
    int zoom_steps_{};
    bool cycle_zoom_{};
    bool default_groups_{};
    bool powered_down_{};
    float twist_limit_{90}, heading_{};
    std::optional<float> last_heading_;
    float leg_turn_{};                      // Degrees the legs still owe the mouse (+ right).
    int firing_group_{-1}, last_group_{-1};
    std::deque<std::pair<std::uint16_t, CommandId>> keys_;
};

} // namespace mech2
