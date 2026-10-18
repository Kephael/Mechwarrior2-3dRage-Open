# MechWarrior 2 Input System Reverse Engineering & Architecture Observations

This document details the reverse engineering of the input handling subsystem in the MechWarrior 2 ATI 3D Rage Edition (`extracted/MW2.DLL`), the structure and semantics of the mapping files (`extracted/GAMEKEY.MAP` and `extracted/INPUT.MAP`), and the reconstructed C++ implementation in `include/mech2/input.hpp` and `src/input.cpp`.

---

## 1. Subsystem Architecture Overview

MechWarrior 2 separates input handling into two distinct, complementary configuration layers:

1. **`GAMEKEY.MAP` (Discrete Command Mapping)**
   - Maps symbolic keyboard combinations (e.g. `CTRL+z`, `Esc`, `SHIFT+n`) directly to engine command IDs (`CommandId`).
   - Loaded by `FUN_10038850` in `MW2.DLL`.
   - Populates a 2048-entry direct-lookup byte array at virtual address `0x1018c1f8`.
   - Commands are defined by a master table of 161 entries located at `0x1018bed0`.

2. **`INPUT.MAP` (Cockpit Hardware Device Binding)**
   - Maps physical hardware device axes and buttons (`keyboard`, `mouse`, `joystick`) to 87 internal cockpit action channels.
   - Loaded by `FUN_10038680` via block parser `0x100382f0` in `MW2.DLL`.
   - Action specifications are stored in an 87-entry struct table at `0x1018a850`.
   - Distinguishes **analog axes** (e.g. `torso_pan`, `torso_tilt`, `throttle`, `legs_pan_delta`) and **discrete actions** (e.g. `throttle_plus`, `legs_pan_minus`, `jumpjet_enabled`, `weapon_fire`).
   - Supports boolean condition logic per binding, including **required press (`+`)** and **inhibition / require release (`-`)**, enabling contextual modifier chords without hardware conflicts.

---

## 2. Reverse-Engineering `MW2.DLL`

### 2.1 Initialization: `FUN_10038c40` (`FirstInputs`)
```assembly
10038c40: push   ebx
10038c41: call   0x10038680   ; Load INPUT.MAP
10038c46: call   0x10038850   ; Load GAMEKEY.MAP
10038c4b: mov    eax, ds:0x10185490
10038c50: mov    ebx, [eax*4+0x10071d88]
10038c57: call   [ebx+0x1c]   ; Driver post-init callback
10038c5a: pop    ebx
10038c5b: ret
```
`FirstInputs` initializes device drivers, parses `INPUT.MAP` first, then parses `GAMEKEY.MAP`, and finally executes driver-specific initialization routines.

---

### 2.2 GAMEKEY.MAP Loader: `FUN_10038850`

`FUN_10038850` performs the following steps:
1. Hardcodes default bindings:
   - `0x1018c218` (Space, code `0x0020`) = `0x4f` (or default targeting/fire).
   - `0x1018c369` (CTRL+q, code `0x0171`) = `0x59` (`EXIT_SIM`).
2. Opens file `"gamekey.map"` in mode `"r"`.
3. Reads line by line, parsing with `sscanf(line, "%s %s", cmd_name, key_sequence)`.
4. Tokenizes `key_sequence` using `strtok(seq, "+")`.
5. Accumulates a 16-bit keycode in a register:
   - Compares each token case-insensitively (`stricmp`) against the modifier/special key table at `0x1018caa8`.
   - If matched, adds the entry's 16-bit value to the keycode.
   - If not matched, converts the character to lowercase (`tolower`) and adds its ASCII byte value to the keycode.
6. Resolves the command string against the command table at `0x1018bed0`.
7. Checks for duplicate conflicting definitions in the 2048-entry table at `0x1018c1f8`:
   - If `table[keycode] != 0` and `table[keycode] != cmd`: emits error `"gamekey mapping error: line %d, multiple defines '%s'"`.
   - Otherwise, sets `table[keycode] = cmd`.

#### Special Key & Modifier Table (`0x1018caa8`):
| Name | Code (Hex) | Decimal | Role |
|------|------------|---------|------|
| `ALT` | `0x0400` | 1024 | Modifier bit |
| `CTRL` | `0x0100` | 256 | Modifier bit |
| `SHIFT` | `0x0200` | 512 | Modifier bit |
| `F1` | `0x00b1` | 177 | Function key F1 |
| `F2` | `0x00b2` | 178 | Function key F2 |
| `F3` | `0x00b3` | 179 | Function key F3 |
| `F4` | `0x00b4` | 180 | Function key F4 |
| `F5` | `0x00b5` | 181 | Function key F5 |
| `F6` | `0x00b6` | 182 | Function key F6 |
| `F7` | `0x00b7` | 183 | Function key F7 |
| `F8` | `0x00b8` | 184 | Function key F8 |
| `F9` | `0x00b9` | 185 | Function key F9 |
| `F10` | `0x00ba` | 186 | Function key F10 |
| `F11` | `0x00bb` | 187 | Function key F11 |
| `F12` | `0x00bc` | 188 | Function key F12 |
| `TAB` | `0x0009` | 9 | Tab key |
| `INSERT` | `0x00c0` | 192 | Insert key |
| `ESC` | `0x001b` | 27 | Escape key |
| `BSP` | `0x0008` | 8 | Backspace key |
| `ENTER` | `0x000d` | 13 | Return key |
| `PAUSE` | `0x01ff` | 511 | Pause key |
| `POUND` | `0x0023` | 35 | `#` key |
| `PLUS` | `0x002b` | 43 | `+` key |
| `GREY SLASH` | `0x00ca` | 202 | Keypad `/` |
| `GREY ASTERICK` | `0x00cb` | 203 | Keypad `*` |
| `GREY MINUS` | `0x00cc` | 204 | Keypad `-` |
| `GREY PLUS` | `0x00cd` | 205 | Keypad `+` |

---

### 2.3 Command Table at `0x1018bed0`

MW2.DLL defines 161 commands at `0x1018bed0`. Each entry consists of a 4-byte pointer to the command name string and a 1-byte command ID (5 bytes per entry).

| Command ID | Hex | Name | Functional Category |
|------------|-----|------|---------------------|
| 1 | `0x01` | `RESET_INPUTS` | Driving & Controls |
| 2 | `0x02` | `MFD_CYCLE` | Displays & MFD |
| 3 | `0x03` | `TOGGLE_HTAL` | Displays & MFD |
| 4 | `0x04` | `TOGGLE_REAR_VIEW` | Camera & Views |
| 5 | `0x05` | `TOGGLE_DOWN_VIEW` | Camera & Views |
| 6 | `0x06` | `TOGGLE_WEAPON_DISPLAY` | Displays & MFD |
| 7 | `0x07` | `TOGGLE_DAMAGE_DISPLAY` | Displays & MFD |
| 8 | `0x08` | `TOGGLE_TARGET_DISPLAY` | Displays & MFD |
| 9 | `0x09` | `COCKPIT_VIEW` | Camera & Views |
| 10 | `0x0A` | `FREEEYE_VIEW` | Camera & Views |
| 11 | `0x0B` | `TRACK_VIEW` | Camera & Views |
| 12 | `0x0C` | `TRACK_NEXT` | Camera & Views |
| 13 | `0x0D` | `TRACK_PREV` | Camera & Views |
| 14 | `0x0E` | `ORDINANCE_VIEW` | Camera & Views |
| 15 | `0x0F` | `JUMP_DEBUGGER` | Cheats & Debug |
| 16 | `0x10` | `REQUEST_ORDINANCE` | Gameplay |
| 17 | `0x11` | `FEET_TO_TORSO` | Driving & Steering |
| 18 | `0x12` | `INSPECT_TARGET` | Targeting |
| 19 | `0x13` | `TOGGLE_HUD` | Displays & MFD |
| 20 | `0x14` | `JETTISON_AMMO` | Weapons & Ammo |
| 21 | `0x15` | `COCKPIT_ZOOM_IN` | Camera & Views |
| 22 | `0x16` | `COCKPIT_ZOOM_OUT` | Camera & Views |
| 23 | `0x17` | `COCKPIT_RESET_ZOOM` | Camera & Views |
| 24 | `0x18` | `DECREASE_THROTTLE` | Driving & Throttle |
| 25 | `0x19` | `INCREASE_THROTTLE` | Driving & Throttle |
| 26 | `0x1A` | `THROTTLE_STOP` | Driving & Throttle (1) |
| 27 | `0x1B` | `THROTTLE_2` | Driving & Throttle (2) |
| 28 | `0x1C` | `THROTTLE_3` | Driving & Throttle (3) |
| 29 | `0x1D` | `THROTTLE_4` | Driving & Throttle (4) |
| 30 | `0x1E` | `THROTTLE_5` | Driving & Throttle (5) |
| 31 | `0x1F` | `THROTTLE_6` | Driving & Throttle (6) |
| 32 | `0x20` | `THROTTLE_7` | Driving & Throttle (7) |
| 33 | `0x21` | `THROTTLE_8` | Driving & Throttle (8) |
| 34 | `0x22` | `THROTTLE_9` | Driving & Throttle (9) |
| 35 | `0x23` | `THROTTLE_FULL` | Driving & Throttle (0) |
| 36 | `0x24` | `NEXT_GAMETHING` | Debug Navigation |
| 37 | `0x25` | `PREV_GAMETHING` | Debug Navigation |
| 38 | `0x26` | `RESET_GAMETHING` | Debug Navigation |
| 39 | `0x27` | `RESET_TARGETTING` | Targeting |
| 40 | `0x28` | `NEXT_NAVPOINT` | Navigation |
| 41 | `0x29` | `PREV_NAVPOINT` | Navigation |
| 42 | `0x2A` | `RESET_NAVPOINT` | Navigation |
| 43 | `0x2B` | `NEXT_GAMEPIECE` | Debug Navigation |
| 44 | `0x2C` | `PREV_GAMEPIECE` | Debug Navigation |
| 45 | `0x2D` | `RESET_GAMEPIECE` | Debug Navigation |
| 46 | `0x2E` | `NEXT_RADAR_MODE` | Radar & Sensors |
| 47 | `0x2F` | `RADAR_ZOOM_IN` | Radar & Sensors |
| 48 | `0x30` | `RADAR_ZOOM_OUT` | Radar & Sensors |
| 49 | `0x31` | `RADAR_RESET_ZOOM` | Radar & Sensors |
| 50 | `0x32` | `RADAR_MAP_TOGGLE` | Radar & Sensors |
| 51 | `0x33` | `MAIN_MENU` | Menus & UI (Esc) |
| 52 | `0x34` | `USER_MENU` | Menus & UI (u) |
| 53 | `0x35` | `ALL_PT_MENU` | Point Commander Menu |
| 54 | `0x36` | `PT_2_MENU` | Point Member 2 Menu |
| 55 | `0x37` | `PT_3_MENU` | Point Member 3 Menu |
| 58 | `0x3A` | `HELP_MENU` | Menus & UI |
| 59 | `0x3B` | `EJECT` | Mech Operations |
| 60 | `0x3C` | `TOGGLE_AUTOEJECT` | Mech Operations |
| 61 | `0x3D` | `STARTUP_MECH` | Mech Operations |
| 62 | `0x3E` | `SHUTDOWN_MECH` | Mech Operations |
| 63 | `0x3F` | `REVERSE_DIRECTION` | Driving & Throttle |
| 64 | `0x40` | `OVERRIDE_SHUTDOWN` | Mech Operations |
| 65 | `0x41` | `DISPLAY_OBJECTIVES` | Mission Objectives |
| 66 | `0x42` | `STARMATE_MENU` | Starmate Commands |
| 67 | `0x43` | `STARMATE_ONE_MENU` | Starmate 1 Menu |
| 68 | `0x44` | `STARMATE_TWO_MENU` | Starmate 2 Menu |
| 69 | `0x45` | `STARMATE_THREE_MENU` | Starmate 3 Menu |
| 70 | `0x46` | `STARMATE_FOUR_MENU` | Starmate 4 Menu |
| 71 | `0x47` | `STARMATE_FIVE_MENU` | Starmate 5 Menu |
| 72 | `0x48` | `STARMATE_SIX_MENU` | Starmate 6 Menu |
| 73 | `0x49` | `STARMATE_SEVEN_MENU` | Starmate 7 Menu |
| 74 | `0x4A` | `TOGGLE_AUTOPILOT` | Navigation & Mech |
| 75 | `0x4B` | `TOGGLE_GROUP_FIRE` | Weapons |
| 76 | `0x4C` | `NEXT_TARGET` | Targeting |
| 77 | `0x4D` | `PREV_TARGET` | Targeting |
| 78 | `0x4E` | `RESET_TARGET` | Targeting |
| 80 | `0x50` | `TARGET_NEAREST_ENEMY` | Targeting |
| 81 | `0x51` | `TARGET_FRIENDLY` | Targeting |
| 82 | `0x52` | `TARGET_AT_RETICLE` | Targeting |
| 83 | `0x53` | `TARGET_LAST_SHOT` | Targeting |
| 84 | `0x54` | `NEXT_OBJECTIVE` | Mission Objectives |
| 85 | `0x55` | `PUNCH_IN_AUTO_HDG` | Navigation |
| 86 | `0x56` | `TOGGLE_MASC` | Mech Operations |
| 87 | `0x57` | `SELF_DESTRUCT` | Mech Operations |
| 88 | `0x58` | `PAUSE_GAME` | Simulation State |
| 89 | `0x59` | `EXIT_SIM` | Simulation State |
| 90 | `0x5A` | `ABOUT_BANNER` | UI & About |
| 91 | `0x5B` | `DUMP_GIF` | Debug Screenshot |
| 92 | `0x5C` | `DEBUG_CRITICAL_HITS_1` | Cheats & Debug |
| 93 | `0x5D` | `DEBUG_CRITICAL_HITS_2` | Cheats & Debug |
| 94 | `0x5E` | `DEBUG_CRITICAL_HITS_3` | Cheats & Debug |
| 95 | `0x5F` | `DEBUG_CRITICAL_HITS_4` | Cheats & Debug |
| 96 | `0x60` | `DEBUG_CRITICAL_HITS_5` | Cheats & Debug |
| 97 | `0x61` | `DEBUG_CRITICAL_HITS_6` | Cheats & Debug |
| 98 | `0x62` | `DEBUG_CRITICAL_HITS_7` | Cheats & Debug |
| 99 | `0x63` | `DEBUG_CRITICAL_HITS_8` | Cheats & Debug |
| 100 | `0x64` | `DEBUG_CRITICAL_HITS_9` | Cheats & Debug |
| 101 | `0x65` | `DEBUG_CRITICAL_HITS_0` | Cheats & Debug |
| 102 | `0x66` | `SELECT_HEAD` | Damage Target Selector |
| 103 | `0x67` | `SELECT_RIGHT_TORSO` | Damage Target Selector |
| 104 | `0x68` | `SELECT_CENTER_TORSO` | Damage Target Selector |
| 105 | `0x69` | `SELECT_LEFT_TORSO` | Damage Target Selector |
| 106 | `0x6A` | `SELECT_RIGHT_ARM` | Damage Target Selector |
| 107 | `0x6B` | `SELECT_LEFT_ARM` | Damage Target Selector |
| 108 | `0x6C` | `SELECT_RIGHT_LEG` | Damage Target Selector |
| 109 | `0x6D` | `SELECT_LEFT_LEG` | Damage Target Selector |
| 110 | `0x6E` | `AI_0_MONO_OBJECTIVES` | Objectives Debug |
| 111 | `0x6F` | `AI_1_MONO_OBJECTIVES` | Objectives Debug |
| 112 | `0x70` | `AI_2_MONO_OBJECTIVES` | Objectives Debug |
| 113 | `0x71` | `AI_3_MONO_OBJECTIVES` | Objectives Debug |
| 114 | `0x72` | `AI_4_MONO_OBJECTIVES` | Objectives Debug |
| 115 | `0x73` | `AI_5_MONO_OBJECTIVES` | Objectives Debug |
| 116 | `0x74` | `AI_6_MONO_OBJECTIVES` | Objectives Debug |
| 117 | `0x75` | `AI_7_MONO_OBJECTIVES` | Objectives Debug |
| 118 | `0x76` | `AI_8_MONO_OBJECTIVES` | Objectives Debug |
| 119 | `0x77` | `AI_9_MONO_OBJECTIVES` | Objectives Debug |
| 120 | `0x78` | `OBJECTIVES_OFF` | Objectives Debug |
| 121 | `0x79` | `NEXT_MONO_OBJECTIVE` | Objectives Debug |
| 122 | `0x7A` | `PREV_MONO_OBJECTIVE` | Objectives Debug |
| 123 | `0x7B` | `FAIL_MONO_OBJECTIVE` | Objectives Debug |
| 124 | `0x7C` | `SUCCEED_MONO_OBJECTIVE`| Objectives Debug |
| 125 | `0x7D` | `TOGGLE_GP_TEXT_MAPS` | Render Debug |
| 126 | `0x7E` | `TOGGLE_GT_TEXT_MAPS` | Render Debug |
| 127 | `0x7F` | `TOGGLE_GS_TEXT_MAPS` | Render Debug |
| 128 | `0x80` | `TOGGLE_TERRAIN_TEXT_MAPS`| Render Debug |
| 129 | `0x81` | `GO_TURBO_CONTROL` | Engine Cheats |
| 130 | `0x82` | `TOGGLE_MEM_INFO` | Diagnostics |
| 131 | `0x83` | `TOGGLE_CACHE_INFO` | Diagnostics |
| 132 | `0x84` | `COLLISION_WIREFRAME` | Render Debug |
| 133 | `0x85` | `TOGGLE_FRAMERATE_MAIN`| Diagnostics (ALT+f) |
| 134 | `0x86` | `TOGGLE_RADAR_DAMAGE` | Diagnostics & Damage |
| 135 | `0x87` | `TOGGLE_SCENE_INFO_MAIN`| Diagnostics |
| 136 | `0x88` | `TOGGLE_EYE_POSITION_MAIN`| Diagnostics |
| 137 | `0x89` | `TOGGLE_VULNERABILITY` | Invulnerability Cheat |
| 138 | `0x8A` | `TOGGLE_AMMO_LIMIT` | Unlimited Ammo Cheat |
| 139 | `0x8B` | `TOGGLE_SPLASH_DAMAGE` | Combat Config |
| 140 | `0x8C` | `TOGGLE_COLLISION_DAMAGE`| Combat Config |
| 141 | `0x8D` | `TOGGLE_HEAT_TRACKING` | Heat Cheats |
| 142 | `0x8E` | `TOGGLE_LOD_QUALITY` | Render Settings |
| 143 | `0x8F` | `DUMP_CACHE_ONCE` | Memory Diagnostics |
| 144 | `0x90` | `DUMP_CACHE_REPEAT` | Memory Diagnostics |
| 145 | `0x91` | `TOGGLE_FRAMERATE` | Diagnostics |
| 146 | `0x92` | `CRACK_MODE` | Cheats (CTRL+ALT+f) |
| 147 | `0x93` | `TOGGLE_EYE_POSITION` | Diagnostics |
| 148 | `0x94` | `TOGGLE_SCENE_INFO` | Diagnostics |
| 149 | `0x95` | `TOGGLE_WIREFRAME` | Render Debug |
| 150 | `0x96` | `TOGGLE_PALETTE` | Render Debug |
| 151 | `0x97` | `ADD_WEAPON_TO_GROUP_1`| Weapon Grouping |
| 152 | `0x98` | `ADD_WEAPON_TO_GROUP_2`| Weapon Grouping |
| 153 | `0x99` | `ADD_WEAPON_TO_GROUP_3`| Weapon Grouping |
| 154 | `0x9A` | `NEXT_WEAPON_GROUP` | Weapon Grouping |
| 155 | `0x9B` | `FIRE_WEAPON_GROUP` | Weapon Firing |
| 159 | `0x9F` | `CREATE_NAVPOINT_TEST`| Navpoint Debug |
| 160 | `0xA0` | `DELETE_NAVPOINT_TEST`| Navpoint Debug |
| 161 | `0xA1` | `TOGGLE_SAVE_FRAMES` | Debug Output |
| 162 | `0xA2` | `PLAY_CURRENT_MIDI` | Audio Controls |
| 163 | `0xA3` | `PLAY_NEXT_MIDI` | Audio Controls |
| 164 | `0xA4` | `HACK_JETS` | Jumpjets Cheat |
| 165 | `0xA5` | `KILL_TARGETTED_MECH` | Combat Cheats |
| 166 | `0xA6` | `INFRARED` | Sensors & Vision |
| 167 | `0xA7` | `ENHANCED_VISION` | Sensors & Vision |

---

### 2.4 INPUT.MAP Loader: `FUN_10038680` and `0x100382f0`

`INPUT.MAP` configures cockpit device drivers (`keyboard`, `mouse`, `joystick`). The syntax is:
```text
action_name {
    [+|-] device control
    ...
}
```

- Each block binds physical inputs to one of the 87 action channels in the table at `0x1018a850`.
- If an action corresponds to an analog channel (e.g. `torso_pan`, `torso_tilt`) and the control represents a relative or absolute axis (e.g. `mouse Left/Right`, `mouse Down/Up`), it is bound as an **Analog Axis**.
- The sign prefix determines scale/direction:
  - `+ mouse Left/Right`: scale = `+1.0` (standard rightward/leftward pan).
  - `- mouse Down/Up`: scale = `-1.0` (inverted pitch: mouse pull back pitches up).
- If an action is discrete, all lines inside `{ ... }` represent conditions:
  - `+ device control`: control MUST be currently pressed.
  - `- device control`: control MUST NOT be pressed (inhibitor).

---

### 2.5 Cockpit Action Table at `0x1018a850` (87 Actions)

Each entry is 32 bytes (`8 x uint32_t`):
- `+0x00`: Pointer to action name string
- `+0x04`: Target BSS address
- `+0x08`: Action type (`0` = Analog Axis, `1` = Discrete Hold / State, `2` = Discrete Pulse / Edge)
- `+0x0c`: Unused / zero
- `+0x10`: Min value (signed 32-bit)
- `+0x14`: Max value (signed 32-bit)
- `+0x18`: Scale / shift factor
- `+0x1c`: Flags

| Index | Action Name | Target VA | Type | Min | Max | Shift | Category |
|-------|-------------|-----------|------|-----|-----|-------|----------|
| 0 | `torso_tilt` | `0x1008de50` | 0 | -60 | 60 | 4 | Torso Pitch (Analog) |
| 1 | `torso_tilt_plus` | `0x1008de66` | 1 | 0 | 0 | 0 | Torso Pitch Up |
| 2 | `torso_tilt_minus` | `0x1008de67` | 1 | 0 | 0 | 0 | Torso Pitch Down |
| 3 | `torso_tilt_reset` | `0x1008de68` | 1 | 0 | 0 | 0 | Torso Pitch Center |
| 4 | `torso_pan` | `0x1008de54` | 0 | -90 | 90 | 3 | Torso Yaw (Analog) |
| 5 | `torso_pan_plus` | `0x1008de69` | 1 | 0 | 0 | 0 | Torso Pan Right |
| 6 | `torso_pan_minus` | `0x1008de6a` | 1 | 0 | 0 | 0 | Torso Pan Left |
| 7 | `torso_pan_set` | `0x1008de6b` | 1 | 0 | 0 | 0 | Torso Pan Set |
| 8 | `torso_pan_reset` | `0x1008de6c` | 1 | 0 | 0 | 0 | Torso Pan Center |
| 9 | `throttle` | `0x1008de58` | 0 | 0 | 1024 | 6 | Throttle (Analog) |
| 10 | `legs_pan_delta` | `0x1008de60` | 0 | -1024 | 1024 | 7 | Rudder Steering (Analog) |
| 11 | `jumpjet_enabled` | `0x1008de6d` | 1 | 0 | 0 | 0 | Jumpjet Trigger |
| 12 | `jumpjet_fire_left` | `0x1008de6e` | 1 | 0 | 0 | 0 | Jumpjet Vector Left |
| 13 | `jumpjet_fire_right`| `0x1008de6f` | 1 | 0 | 0 | 0 | Jumpjet Vector Right |
| 14 | `jumpjet_fire_forward`| `0x1008de70` | 1 | 0 | 0 | 0 | Jumpjet Vector Fwd |
| 15 | `jumpjet_fire_backward`| `0x1008de71` | 1 | 0 | 0 | 0 | Jumpjet Vector Back |
| 16 | `throttle_plus` | `0x1008de72` | 1 | 0 | 0 | 0 | Throttle Increase |
| 17 | `throttle_minus` | `0x1008de73` | 1 | 0 | 0 | 0 | Throttle Decrease |
| 18 | `throttle_set` | `0x1008de74` | 1 | 0 | 0 | 0 | Throttle Set |
| 19 | `weapon_fire` | `0x1008de75` | 1 | 0 | 0 | 0 | Primary Weapon Fire |
| 20 | `weapon_cycle` | `0x1008de76` | 2 | 0 | 0 | 0 | Cycle Weapon |
| 21 | `weapon_fire_group` | `0x1008de77` | 1 | 0 | 0 | 0 | Group Fire |
| 22 | `weapon_fire_group_1`| `0x1008de78` | 1 | 0 | 0 | 0 | Fire Group 1 |
| 23 | `weapon_fire_group_2`| `0x1008de79` | 1 | 0 | 0 | 0 | Fire Group 2 |
| 24 | `weapon_fire_group_3`| `0x1008de7a` | 1 | 0 | 0 | 0 | Fire Group 3 |
| 25 | `weapon_cycle_group` | `0x1008de7b` | 2 | 0 | 0 | 0 | Cycle Group |
| 26 | `toggle_group_fire` | `0x1008de7c` | 2 | 0 | 0 | 0 | Toggle Group Fire |
| 27 | `legs_pan_minus` | `0x1008de7d` | 1 | 0 | 0 | 0 | Steer Left (Rudder -) |
| 28 | `legs_pan_plus` | `0x1008de7e` | 1 | 0 | 0 | 0 | Steer Right (Rudder +) |
| 29 | `advance_nav` | `0x1008de80` | 2 | 0 | 0 | 0 | Next Navpoint |
| 30 | `previous_nav` | `0x1008de81` | 2 | 0 | 0 | 0 | Previous Navpoint |
| 31 | `reset_nav` | `0x1008de82` | 2 | 0 | 0 | 0 | Reset Navpoint |
| 32 | `advance_target` | `0x1008de83` | 2 | 0 | 0 | 0 | Next Target |
| 33 | `previous_target` | `0x1008de84` | 2 | 0 | 0 | 0 | Previous Target |
| 34 | `reset_target` | `0x1008de85` | 2 | 0 | 0 | 0 | Reset Target |
| 35 | `target_reticle` | `0x1008de86` | 2 | 0 | 0 | 0 | Target at Reticle |
| 36 | `target_friendly` | `0x1008de87` | 2 | 0 | 0 | 0 | Target Friendly |
| 37 | `nearest_enemy` | `0x1008de88` | 2 | 0 | 0 | 0 | Target Nearest Enemy |
| 38 | `target_last_shot` | `0x1008de89` | 2 | 0 | 0 | 0 | Target Last Shot |
| 39 | `inspect_target` | `0x1008de8a` | 2 | 0 | 0 | 0 | Inspect Target |
| 40 | `advance_gamepiece` | `0x1008de8f` | 2 | 0 | 0 | 0 | Debug Gamepiece + |
| 41 | `previous_gamepiece`| `0x1008de90` | 2 | 0 | 0 | 0 | Debug Gamepiece - |
| 42 | `reset_gamepiece` | `0x1008de91` | 2 | 0 | 0 | 0 | Debug Gamepiece Reset |
| 43 | `advance_gamething` | `0x1008de8c` | 2 | 0 | 0 | 0 | Debug Gamething + |
| 44 | `previous_gamething`| `0x1008de8d` | 2 | 0 | 0 | 0 | Debug Gamething - |
| 45 | `reset_gamething` | `0x1008de8e` | 2 | 0 | 0 | 0 | Debug Gamething Reset |
| 46 | `self_destruct` | `0x1008de93` | 2 | 0 | 0 | 0 | Self Destruct |
| 47 | `autopilot` | `0x1008de92` | 2 | 0 | 0 | 0 | Toggle Autopilot |
| 48 | `pilot_tilt` | `0x1008de10` | 0 | -60 | 60 | 5 | Pilot Look Pitch |
| 49 | `pilot_tilt_plus` | `0x1008de30` | 1 | 0 | 0 | 0 | Look Pitch Up |
| 50 | `pilot_tilt_minus` | `0x1008de31` | 1 | 0 | 0 | 0 | Look Pitch Down |
| 51 | `pilot_tilt_reset` | `0x1008de32` | 1 | 0 | 0 | 0 | Look Pitch Center |
| 52 | `pilot_pan` | `0x1008de14` | 0 | -70 | 70 | 5 | Pilot Look Yaw |
| 53 | `pilot_pan_plus` | `0x1008de33` | 1 | 0 | 0 | 0 | Look Yaw Right |
| 54 | `pilot_pan_minus` | `0x1008de34` | 1 | 0 | 0 | 0 | Look Yaw Left |
| 55 | `pilot_pan_reset` | `0x1008de35` | 1 | 0 | 0 | 0 | Look Yaw Center |
| 56 | `glance_left` | `0x1008de36` | 1 | 0 | 0 | 0 | Glance Left |
| 57 | `glance_right` | `0x1008de37` | 1 | 0 | 0 | 0 | Glance Right |
| 58 | `glance_up` | `0x1008de38` | 1 | 0 | 0 | 0 | Glance Up |
| 59 | `glance_down` | `0x1008de39` | 1 | 0 | 0 | 0 | Glance Down |
| 60 | `eyepoint_tilt` | `0x1008de18` | 0 | -16 | 16 | 4 | Camera Tilt |
| 61 | `eyepoint_tilt_plus`| `0x1008de3a` | 1 | 0 | 0 | 0 | Camera Tilt Up |
| 62 | `eyepoint_tilt_minus`| `0x1008de3b`| 1 | 0 | 0 | 0 | Camera Tilt Down |
| 63 | `eyepoint_tilt_reset`| `0x1008de3c`| 1 | 0 | 0 | 0 | Camera Tilt Reset |
| 64 | `eyepoint_pan_delta`| `0x1008de1c` | 0 | -72 | 72 | 4 | Camera Pan |
| 65 | `eyepoint_pan_plus` | `0x1008de3d` | 1 | 0 | 0 | 0 | Camera Pan Right |
| 66 | `eyepoint_pan_minus`| `0x1008de3e` | 1 | 0 | 0 | 0 | Camera Pan Left |
| 67 | `eyepoint_pan_reset`| `0x1008de3f` | 1 | 0 | 0 | 0 | Camera Pan Reset |
| 68 | `eyepoint_slide_delta`| `0x1008de20`| 0 | -3600 | 3600 | 6 | Camera Slide |
| 69 | `eyepoint_slide_plus`| `0x1008de40` | 1 | 0 | 0 | 0 | Camera Slide Right |
| 70 | `eyepoint_slide_minus`| `0x1008de41`| 1 | 0 | 0 | 0 | Camera Slide Left |
| 71 | `track_distance_delta`| `0x1008de24`| 0 | -3600 | 3600 | 6 | External Cam Dist |
| 72 | `track_distance_plus`| `0x1008de42` | 1 | 0 | 0 | 0 | External Cam Dist + |
| 73 | `track_distance_minus`| `0x1008de43`| 1 | 0 | 0 | 0 | External Cam Dist - |
| 74 | `track_height_delta`| `0x1008de28` | 0 | -3600 | 3600 | 6 | External Cam Height |
| 75 | `track_height_plus`| `0x1008de44`  | 1 | 0 | 0 | 0 | External Cam Height + |
| 76 | `track_height_minus`| `0x1008de45` | 1 | 0 | 0 | 0 | External Cam Height - |
| 77 | `zoom_factor` | `0x1008de2c` | 0 | 1 | 4 | 6 | Optical Zoom Factor |
| 78 | `zoom_factor_plus` | `0x1008de46` | 1 | 0 | 0 | 0 | Zoom In |
| 79 | `zoom_factor_minus`| `0x1008de47` | 1 | 0 | 0 | 0 | Zoom Out |
| 80 | `zoom_factor_reset`| `0x1008de48` | 1 | 0 | 0 | 0 | Zoom Reset |
| 81 | `menu_item` | `0x1008de00` | 0 | -1 | 1 | 4 | Menu Item Selection |
| 82 | `menu_item_reset` | `0x1008de0a` | 1 | 0 | 0 | 0 | Menu Item Reset |
| 83 | `menu_value` | `0x1008de04` | 0 | -1 | 1 | 4 | Menu Value Adjust |
| 84 | `menu_value_reset` | `0x1008de0d` | 1 | 0 | 0 | 0 | Menu Value Reset |
| 85 | `menu_enter` | `0x1008de0e` | 2 | 0 | 0 | 0 | Menu Enter / Select |
| 86 | `menu_abort` | `0x1008de0f` | 2 | 0 | 0 | 0 | Menu Cancel / Abort |

---

### 2.6 Input Poller: `FUN_10038c60`

The polling function is executed every simulation tick:
1. **Clear Discrete States**: Loops over all 87 action entries at `0x1018a858`. For every non-zero action type (`type != 0`), it writes `*target_byte = 0`.
2. **Device Polling**: Calls driver vtable method `+0x14` on active hardware devices (`keyboard`, `mouse`, `joystick`) to update low-level state buffers.
3. **Discrete Evaluation**: Loops through active discrete bindings:
   - Invokes `FUN_100382a0` to evaluate boolean conditions against device states.
   - For conditions prefixed with `-`, verifies the control bit is **cleared**.
   - For conditions prefixed with `+`, verifies the control bit is **set**.
   - When all conditions match, writes `*target_byte |= 1`.
4. **Analog Integration**: Integrates continuous axes (`torso_pan`, `torso_tilt`, `throttle`, `legs_pan_delta`):
   - Computes delta steps using `FUN_10038aa0`.
   - Incorporates relative mouse deltas multiplied by axis direction (`+1.0` or `-1.0`).
   - Clamps values within their specified min/max bounds.

---

## 3. Extracted File Analysis

### 3.1 `extracted/GAMEKEY.MAP`
Contains 77 active mapping entries covering:
- Main/User menus (`Esc`, `u`, `b`, `CTRL+F1`..`CTRL+F8`)
- Cockpit MFD displays (`F1`..`F12`)
- Throttle settings (`1`..`9` and `0` for full speed, `` ` `` and `BSP` for reverse)
- Target selection (`t`, `r`, `CTRL+t`, `e`, `f`, `q`, `i`)
- Navigation (`n`, `SHIFT+n`)
- Weapons and groups (`SHIFT+1`..`SHIFT+3`, `\`, `'`, `;`, `k`)
- System operations (`CTRL+s`, `s`, `o`, `a`, `v`, `l`, `w`, `CTRL+ALT+e`, `Ctrl+Alt+x`)
- Debug toggles (`CTRL+ALT+f`, `ALT+f`, `Ctrl+p`)

### 3.2 `extracted/INPUT.MAP`
Contains 61 configuration blocks:
- **2 Analog Bindings**:
  - `torso_pan`: `+ mouse Left/Right` (scale `+1.0`)
  - `torso_tilt`: `- mouse Down/Up` (scale `-1.0`, inverted vertical mouse look)
- **59 Discrete Bindings**:
  - Steering: `LeftArrow` / `RightArrow`, `GreyLeftArrow -Control` / `GreyRightArrow -Control`, `GreyDelete` / `GreyPageDown`.
  - Head / Eye look: `GreyLeftArrow +Control` / `GreyRightArrow +Control`, `GreyUpArrow +Control` / `GreyDownArrow +Control`.
  - Zoom factor: `Z -Shift` (Zoom In), `Z +Shift` (Zoom Out).
  - Jumpjets: `J`, `GreyHome` (forward), `GreyEnd` (backward), `GreyInsert` (left), `GreyPageUp` (right), `GreyDelete`, `GreyPageDown`.
  - Weapons: `Space`, `KeypadEnter`, `mouse LeftBtn` (primary fire); `Enter`, `Delete`, `mouse RightBtn` (weapon cycle); `NUMLock`, `GreySlash`, `GreyStar` (weapon groups 1–3); `mouse MiddleBtn` (target reticle).

---

## 4. Reconstructed Implementation

The reconstruction is implemented in:
- [`include/mech2/input.hpp`](file:///home/casey/research/mech2/include/mech2/input.hpp)
- [`src/input.cpp`](file:///home/casey/research/mech2/src/input.cpp)
- [`tests/input_test.cpp`](file:///home/casey/research/mech2/tests/input_test.cpp)

### Key Features
1. **Complete Command Table**: All 161 command IDs from `0x1018bed0` enumerated with bidirectional string/enum conversion.
2. **Key Combo & Modifier Engine**: `KeyCombo::parse` resolves single keys, function keys, keypad controls, and modifier combinations (`Ctrl`, `Alt`, `Shift`) into canonical strings and 16-bit keycodes matching the original 2048-entry table algorithm.
3. **Dual Map Parser**:
   - `InputMap::parse_gamekey_map`: Parses `GAMEKEY.MAP`, populating keycode and string tables.
   - `InputMap::parse_input_map`: Parses `INPUT.MAP`, isolating analog axes (2) and discrete conditional bindings (59).
4. **Input Dispatcher (`InputDispatcher`)**:
   - Maintains physical device states (`keyboard`, `mouse`, `joystick`).
   - Evaluates multi-condition chords with inhibitor logic (`+` and `-`).
   - Updates `AnalogControlState` (`throttle`, `rudder`, `torso_yaw`, `torso_pitch`, `fire_primary`, `fire_group`, `jumpjets`).
   - Dispatches rising-edge discrete commands and action callbacks.

---

## 5. Verification & Test Results

The test suite in [`tests/input_test.cpp`](file:///home/casey/research/mech2/tests/input_test.cpp) verifies:
- Key combo parsing and modifier bitmask evaluation.
- Synthetic `GAMEKEY.MAP` and `INPUT.MAP` parsing.
- Real `extracted/GAMEKEY.MAP` parsing (verifying all 77 bindings).
- Real `extracted/INPUT.MAP` parsing (verifying 2 analog axes and 59 discrete bindings).
- `InputDispatcher` throttle ramping, rudder steering, mouse pan/tilt inversion, Keypad5 centering, and modifier inhibition chording.

All 19 test suites pass with 100% success rate:
- Standard build: `ctest` passed with 0 failures.
- Sanitizer build (`-fsanitize=address,undefined`): zero warnings, zero leaks, zero undefined behavior reports.
