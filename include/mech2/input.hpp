#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace mech2 {

/// MechWarrior 2 command identifiers extracted from MW2.DLL table at 0x1018bed0.
enum class CommandId : std::uint8_t {
    Unknown = 0x00,
    ResetInputs = 0x01,
    MfdCycle = 0x02,
    ToggleHtal = 0x03,
    ToggleRearView = 0x04,
    ToggleDownView = 0x05,
    ToggleWeaponDisplay = 0x06,
    ToggleDamageDisplay = 0x07,
    ToggleTargetDisplay = 0x08,
    CockpitView = 0x09,
    FreeeyeView = 0x0a,
    FreeEyeView = 0x0a, // Alias
    TrackView = 0x0b,
    TrackNext = 0x0c,
    TrackPrev = 0x0d,
    OrdinanceView = 0x0e,
    JumpDebugger = 0x0f,
    RequestOrdinance = 0x10,
    FeetToTorso = 0x11,
    InspectTarget = 0x12,
    ToggleHud = 0x13,
    JettisonAmmo = 0x14,
    CockpitZoomIn = 0x15,
    CockpitZoomOut = 0x16,
    CockpitResetZoom = 0x17,
    DecreaseThrottle = 0x18,
    IncreaseThrottle = 0x19,
    ThrottleStop = 0x1a,
    Throttle2 = 0x1b,
    Throttle3 = 0x1c,
    Throttle4 = 0x1d,
    Throttle5 = 0x1e,
    Throttle6 = 0x1f,
    Throttle7 = 0x20,
    Throttle8 = 0x21,
    Throttle9 = 0x22,
    ThrottleFull = 0x23,
    NextGamething = 0x24,
    PrevGamething = 0x25,
    ResetGamething = 0x26,
    ResetTargetting = 0x27,
    ResetTargeting = 0x27, // Alias
    NextNavpoint = 0x28,
    PrevNavpoint = 0x29,
    ResetNavpoint = 0x2a,
    NextGamepiece = 0x2b,
    PrevGamepiece = 0x2c,
    ResetGamepiece = 0x2d,
    NextRadarMode = 0x2e,
    RadarZoomIn = 0x2f,
    RadarZoomOut = 0x30,
    RadarResetZoom = 0x31,
    RadarMapToggle = 0x32,
    MainMenu = 0x33,
    UserMenu = 0x34,
    AllPtMenu = 0x35,
    Pt2Menu = 0x36,
    Pt3Menu = 0x37,
    HelpMenu = 0x3a,
    Eject = 0x3b,
    ToggleAutoeject = 0x3c,
    StartupMech = 0x3d,
    ShutdownMech = 0x3e,
    ReverseDirection = 0x3f,
    OverrideShutdown = 0x40,
    DisplayObjectives = 0x41,
    StarmateMenu = 0x42,
    StarmateOneMenu = 0x43,
    StarmateTwoMenu = 0x44,
    StarmateThreeMenu = 0x45,
    StarmateFourMenu = 0x46,
    StarmateFiveMenu = 0x47,
    StarmateSixMenu = 0x48,
    StarmateSevenMenu = 0x49,
    ToggleAutopilot = 0x4a,
    ToggleGroupFire = 0x4b,
    NextTarget = 0x4c,
    PrevTarget = 0x4d,
    ResetTarget = 0x4e,
    // FUN_10038850 binds SPACE (0x20) to 0x4f, which has no GAMEKEY.MAP name; FUN_100360a0
    // reads it as regenerate / advance viewpoint.
    Spacebar = 0x4f,
    TargetNearestEnemy = 0x50,
    TargetFriendly = 0x51,
    TargetAtReticle = 0x52,
    TargetLastShot = 0x53,
    NextObjective = 0x54,
    PunchInAutoHdg = 0x55,
    ToggleMasc = 0x56,
    SelfDestruct = 0x57,
    PauseGame = 0x58,
    ExitSim = 0x59,
    AboutBanner = 0x5a,
    DumpGif = 0x5b,
    DebugCriticalHits1 = 0x5c,
    DebugCriticalHits2 = 0x5d,
    DebugCriticalHits3 = 0x5e,
    DebugCriticalHits4 = 0x5f,
    DebugCriticalHits5 = 0x60,
    DebugCriticalHits6 = 0x61,
    DebugCriticalHits7 = 0x62,
    DebugCriticalHits8 = 0x63,
    DebugCriticalHits9 = 0x64,
    DebugCriticalHits0 = 0x65,
    SelectHead = 0x66,
    SelectRightTorso = 0x67,
    SelectCenterTorso = 0x68,
    SelectLeftTorso = 0x69,
    SelectRightArm = 0x6a,
    SelectLeftArm = 0x6b,
    SelectRightLeg = 0x6c,
    SelectLeftLeg = 0x6d,
    Ai0MonoObjectives = 0x6e,
    Ai1MonoObjectives = 0x6f,
    Ai2MonoObjectives = 0x70,
    Ai3MonoObjectives = 0x71,
    Ai4MonoObjectives = 0x72,
    Ai5MonoObjectives = 0x73,
    Ai6MonoObjectives = 0x74,
    Ai7MonoObjectives = 0x75,
    Ai8MonoObjectives = 0x76,
    Ai9MonoObjectives = 0x77,
    ObjectivesOff = 0x78,
    NextMonoObjective = 0x79,
    PrevMonoObjective = 0x7a,
    FailMonoObjective = 0x7b,
    SucceedMonoObjective = 0x7c,
    ToggleGpTextMaps = 0x7d,
    ToggleGtTextMaps = 0x7e,
    ToggleGsTextMaps = 0x7f,
    ToggleTerrainTextMaps = 0x80,
    GoTurboControl = 0x81,
    ToggleMemInfo = 0x82,
    ToggleCacheInfo = 0x83,
    CollisionWireframe = 0x84,
    ToggleFramerateMain = 0x85,
    ToggleRadarDamage = 0x86,
    ToggleSceneInfoMain = 0x87,
    ToggleEyePositionMain = 0x88,
    ToggleVulnerability = 0x89,
    ToggleAmmoLimit = 0x8a,
    ToggleSplashDamage = 0x8b,
    ToggleCollisionDamage = 0x8c,
    ToggleHeatTracking = 0x8d,
    ToggleLodQuality = 0x8e,
    DumpCacheOnce = 0x8f,
    DumpCacheRepeat = 0x90,
    ToggleFramerate = 0x91,
    CrackMode = 0x92,
    ToggleEyePosition = 0x93,
    ToggleSceneInfo = 0x94,
    ToggleWireframe = 0x95,
    TogglePalette = 0x96,
    AddWeaponToGroup1 = 0x97,
    AddWeaponToGroup2 = 0x98,
    AddWeaponToGroup3 = 0x99,
    NextWeaponGroup = 0x9a,
    FireWeaponGroup = 0x9b,
    CreateNavpointTest = 0x9f,
    DeleteNavpointTest = 0xa0,
    ToggleSaveFrames = 0xa1,
    PlayCurrentMidi = 0xa2,
    PlayNextMidi = 0xa3,
    HackJets = 0xa4,
    KillTargettedMech = 0xa5,
    Infrared = 0xa6,
    EnhancedVision = 0xa7
};

/// String conversions for CommandId.
std::string_view command_to_string(CommandId id);
CommandId string_to_command(std::string_view name);

/// Bitflags for keyboard modifier keys matching MW2.DLL table at 0x1018caa8.
enum class KeyModifier : std::uint16_t {
    None  = 0x0000,
    Ctrl  = 0x0100,
    Shift = 0x0200,
    Alt   = 0x0400
};

inline constexpr KeyModifier operator|(KeyModifier a, KeyModifier b) {
    return static_cast<KeyModifier>(static_cast<std::uint16_t>(a) | static_cast<std::uint16_t>(b));
}
inline constexpr KeyModifier operator&(KeyModifier a, KeyModifier b) {
    return static_cast<KeyModifier>(static_cast<std::uint16_t>(a) & static_cast<std::uint16_t>(b));
}
inline constexpr KeyModifier& operator|=(KeyModifier& a, KeyModifier b) {
    a = a | b;
    return a;
}

/// Represents a parsed keyboard combination with modifiers and keycode.
struct KeyCombo {
    KeyModifier modifiers{KeyModifier::None};
    std::uint16_t key_code{0}; // Base code (e.g. 'c', 0x001B for Esc, 0x00B1 for F1)
    std::string key_name;       // e.g. "c", "Esc", "F1"

    /// 16-bit keycode matching MW2.DLL 0x1018c1f8 indexing: modifiers + key_code
    std::uint16_t full_code() const {
        return static_cast<std::uint16_t>(modifiers) + key_code;
    }

    /// Canonical string representation, e.g. "CTRL+ALT+e"
    std::string to_string() const;

    /// Parse a key sequence string (e.g. "CTRL+z", "Ctrl+Alt+x", "Shift+n", "Esc", "F1", "0")
    static KeyCombo parse(std::string_view sequence);

    bool operator==(const KeyCombo& other) const = default;
};

struct KeyBinding {
    std::string key_sequence; // e.g. "CTRL+z", "F1", "Esc"
    CommandId command{CommandId::Unknown};
};

/// Condition inside an INPUT.MAP discrete binding block (+ keyboard Equal, - keyboard Shift, etc.)
struct ControlCondition {
    bool required_pressed{true}; // true for '+', false for '-'
    std::string device;          // "keyboard", "mouse", "joystick"
    std::string control;         // "Equal", "LeftArrow", "Control", "LeftBtn", etc.
};

/// Discrete cockpit binding block from INPUT.MAP.
struct DiscreteBinding {
    std::string action;                       // e.g. "throttle_plus", "weapon_fire"
    std::vector<ControlCondition> conditions; // all conditions must be satisfied
};

/// Analog cockpit axis binding from INPUT.MAP (+ mouse Left/Right, - mouse Down/Up).
struct AxisBinding {
    std::string action;  // e.g. "torso_pan", "torso_tilt", "throttle"
    std::string device;  // e.g. "mouse", "joystick"
    std::string control; // e.g. "Left/Right", "Down/Up"
    float scale{1.0f};   // +1.0f for '+', -1.0f for '-'
};

// Control record (+0x4c) bytes. INPUT.MAP type-1 actions are held; type-2 actions and
// GAMEKEY commands (FUN_10036440) are one-update pulses.
struct AnalogControlState {
    float throttle{0.0f};    // -1.0 (full reverse) to +1.0 (full forward)
    float rudder{0.0f};      // -1.0 (turn left) to +1.0 (turn right)
    float torso_yaw{0.0f};   // -1.0 to +1.0
    float torso_pitch{0.0f}; // -1.0 to +1.0
    // Native absolute torso commands in degrees (control record +0x04 torso_pan, +0x00
    // torso_tilt); when set they replace the torso_yaw/torso_pitch rates.
    std::optional<float> torso_pan_deg, torso_tilt_deg;
    bool fire_primary{false};       // +0x25 weapon_fire
    bool weapon_cycle{false};       // +0x26 weapon_cycle (pulse)
    bool fire_weapon_group{false};  // +0x27 weapon_fire_group, FIRE_WEAPON_GROUP
    bool fire_group[3]{false, false, false}; // +0x28..+0x2a weapon_fire_group_1..3
    bool cycle_group{false};        // +0x2b weapon_cycle_group, NEXT_WEAPON_GROUP (pulse)
    bool toggle_group_fire{false};  // +0x2c toggle_group_fire, TOGGLE_GROUP_FIRE (pulse)
    std::int8_t add_to_group{-1};   // ADD_WEAPON_TO_GROUP_1..3 -> FUN_10041ba0(0..2) (pulse)
    bool jumpjets{false};
    bool jet_left{false}, jet_right{false}, jet_forward{false}, jet_backward{false};
    bool designate{false}; // +0x3a inspect_target, INSPECT_TARGET (pulse; FUN_1001d840).
};

class InputMap {
public:
    InputMap();

    /// Parses GAMEKEY.MAP content.
    static InputMap parse_gamekey_map(std::string_view content);

    /// Parses INPUT.MAP content.
    static InputMap parse_input_map(std::string_view content);

    /// Merge bindings from another InputMap.
    void merge(const InputMap& other);

    /// Command lookup by key sequence string (e.g. "Esc", "CTRL+z", "0", "F1").
    CommandId lookup(std::string_view key_sequence) const;

    /// Direct lookup by 16-bit keycode (MW2.DLL 0x1018c1f8 table).
    CommandId lookup_keycode(std::uint16_t keycode) const;

    /// Lookup by parsed KeyCombo.
    CommandId lookup(const KeyCombo& combo) const;

    /// Action lookup: finds action name corresponding to a control name.
    std::string lookup_action(std::string_view control_name) const;

    /// GAMEKEY.MAP string-to-command map (preserves original interface).
    const std::map<std::string, CommandId>& bindings() const { return bindings_; }

    /// Full 2048-entry keycode table matching MW2.DLL 0x1018c1f8.
    const std::vector<CommandId>& keycode_table() const { return keycode_table_; }

    /// INPUT.MAP discrete bindings.
    const std::vector<DiscreteBinding>& discrete_bindings() const { return discrete_bindings_; }

    /// INPUT.MAP analog axis bindings.
    const std::vector<AxisBinding>& axis_bindings() const { return axis_bindings_; }

    bool has_action_binding(std::string_view action) const;
    std::vector<DiscreteBinding> get_action_bindings(std::string_view action) const;
    std::optional<AxisBinding> get_axis_binding(std::string_view action) const;

    size_t analog_count() const { return axis_bindings_.size(); }
    size_t discrete_count() const { return discrete_bindings_.size(); }

private:
    std::map<std::string, CommandId> bindings_;
    std::vector<CommandId> keycode_table_;
    std::vector<DiscreteBinding> discrete_bindings_;
    std::vector<AxisBinding> axis_bindings_;
    std::unordered_map<std::string, std::string> control_to_action_;
};

/// High-level input dispatcher that aggregates hardware inputs, evaluates
/// bindings from InputMap, updates AnalogControlState, and dispatches discrete commands.
class InputDispatcher {
public:
    InputDispatcher();
    explicit InputDispatcher(InputMap input_map);

    void set_input_map(InputMap input_map);
    const InputMap& input_map() const { return input_map_; }

    // Input state setters
    void set_key_down(std::string_view key_name, bool down = true);
    void set_mouse_button(int button_index, bool down = true); // 0=Left, 1=Middle, 2=Right
    void set_mouse_button_name(std::string_view button_name, bool down = true);
    void set_mouse_delta(float dx, float dy);
    void set_axis_value(std::string_view device, std::string_view axis_name, float value);

    // Rates and tuning
    void set_analog_sensitivity(float sens) { mouse_sensitivity_ = sens; }
    void set_throttle_rate(float rate) { throttle_rate_ = rate; }
    void set_torso_rate(float rate) { torso_rate_ = rate; }
    void set_rudder_rate(float rate) { rudder_rate_ = rate; }

    // Callback listeners
    using CommandCallback = std::function<void(CommandId)>;
    using ActionCallback = std::function<void(std::string_view)>;

    void on_command(CommandCallback cb) { command_callbacks_.push_back(std::move(cb)); }
    void on_action(ActionCallback cb) { action_callbacks_.push_back(std::move(cb)); }

    /// Advance time by dt, poll bindings, update AnalogControlState, dispatch events.
    void update(float dt);

    /// Current analog control state.
    const AnalogControlState& state() const { return state_; }
    AnalogControlState& state() { return state_; }

    /// Reset all input states and axes to neutral defaults.
    void reset();

    /// Directly dispatch a discrete command.
    void dispatch_command(CommandId cmd);

    /// Directly simulate a key combo press (e.g. "Esc", "CTRL+z", "0", "Space").
    bool dispatch_key(std::string_view key_sequence);

    /// Check if a specific action (e.g. "weapon_fire", "throttle_plus") is active.
    bool is_action_active(std::string_view action_name) const;

    /// Check if a control is currently held down.
    bool is_control_down(std::string_view device, std::string_view control) const;
    bool is_key_down(std::string_view key_name) const;

    /// Commands and actions triggered during the latest update() or dispatch call.
    const std::vector<CommandId>& triggered_commands() const { return triggered_commands_; }
    const std::vector<std::string>& triggered_actions() const { return triggered_actions_; }
    void clear_triggered();

private:
    std::string normalize_name(std::string_view str) const;
    bool check_condition(const ControlCondition& cond) const;

    InputMap input_map_;
    AnalogControlState state_;

    std::unordered_set<std::string> active_controls_; // "device:control"
    std::unordered_map<std::string, float> axes_;     // "device:control" -> value
    float mouse_dx_{0.0f};
    float mouse_dy_{0.0f};
    float mouse_sensitivity_{0.01f};
    float throttle_rate_{1.0f};
    float torso_rate_{1.0f};
    float rudder_rate_{2.0f};

    std::unordered_set<std::string> previous_active_actions_;
    std::unordered_set<std::string> current_active_actions_;

    std::vector<CommandId> triggered_commands_;
    std::vector<std::string> triggered_actions_;
    AnalogControlState pending_; // Pulses dispatched since the last update.

    std::vector<CommandCallback> command_callbacks_;
    std::vector<ActionCallback> action_callbacks_;
};

} // namespace mech2
