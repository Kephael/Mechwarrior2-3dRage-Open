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
| 91 | `0x5B` | `DUMP_GIF` | Screenshot (`mw2NNNN.888`) |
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

### 2.6 Input Poller: `FUN_10038c60` (traced for milestone 7)

The earlier summary of this function (mouse deltas, min/max clamping) was approximate. The
decompiled poller (called once per SimMain pass at `0x1000982e`) does, in order:

1. **Analog slots, pre-pass.** For each analog slot (`0x10185498`, 0x80 bytes, at most 50) take
   its descriptor (slot `+0x14`). If the descriptor's `_reset` byte (`+0x2a`) is set: recentre the
   slot's device axis (driver vtable `+0x10`, only for an enabled device), position = initial,
   slot `+0x0c` (last axis value) = 0, velocity = 0. Otherwise, if its `_set` byte (`+0x2e`) is set,
   convert the target float back into a position (below). Then clear the descriptor's active flag
   `+0x15`. The bytes seen here are those left by the previous poll and by `FUN_10036440`.
2. **Clear.** Every action of type 1 or 2 (`0x1018a858` loop) gets `*target = 0`.
3. **Device poll.** Driver vtable `+0x14` with the device's 0x50-byte state at
   `0x10072280 + device * 0x50` (16 axis ints, then a 128-bit button field at `+0x40`). The
   keyboard is skipped while `DAT_10180388` (the network message prompt) is set.
4. **Discrete bindings** (`0x10187760`, 0x6e bytes each: target `+0`, pulse `+4`, previous result
   `+5`, count `+6`, `menu_` flag `+0xa`, conditions `+0xe`). They run when `DAT_1018548c` (input
   enabled) is set or the action is a `menu_` action. `r = FUN_100382a0(conditions)`; a held binding
   ORs `r` into its byte every poll, a pulse binding only when the previous result was 0 (rising
   edge); then previous = `r`.
5. **Analog slots.** With the same gate, `FUN_10038aa0(slot)` integrates key acceleration and
   returns whether keys (or reset/set) drove the descriptor. If not, and the slot has an axis and
   its conditions hold, `v = sign * axis`; the position becomes `v` when `v` differs from the last
   value or the descriptor is a `_delta` one; last = `v`. The position is clamped to a copy in
   `-0x10000..0x10000` and written as the target float:
   `(float)(((range * (p + 0x10000)) / 2 + (min << 16)) >> output_shift) * 2^-16`.
6. **Key word.** Keyboard vtable `+0x18` (`FUN_10036fc0`) pops one word from the 64-entry ring at
   `0x1008ded0` into `DAT_1008de64`, which `FUN_100360a0` hands to the menu and to
   `FUN_10038fa0` (`0x1018c1f8` lookup) -> `FUN_10036440`.

**Analog descriptor** (`FUN_10037d00`, `0x10186d98`, 0x32 bytes, one per target, at most 50). From
an action entry `{name, target, type, initial, min, max, accel_shift, output_shift}`:
`+0x00` target; `+0x04` velocity pointer, which points at the position `+0x1a` when the name holds
`_delta` (so a delta descriptor's velocity *is* its position) and at `+0x16` otherwise; `+0x08`
range `max - min`; `+0x0c` `min << 16`; `+0x10` initial position
`((initial << 16) - (min << 16)) * 2 / range - 0x10000`; `+0x14` output shift; `+0x1e` accel shift;
`+0x22/+0x26/+0x2a/+0x2e` the targets of `<base>_plus`, `_minus`, `_reset`, `_set` (base = name
without `_delta`), or 0.

**Key acceleration** (`FUN_10038aa0`, skipped when the descriptor is already active this poll):
`_plus` held: velocity := max(velocity, 0) + ((3 * DAT_1017ef9c) << accel_shift), capped at
0x8000, position += velocity, capped at 0x10000; `_minus` mirrors it. With neither held the
velocity is cleared, so a `_delta` descriptor (legs_pan_delta) self-centres on release. Because the
velocity pointer aliases the position for `_delta` descriptors, each step there doubles the
position after adding the step. Return value = active flag.

**`_set` conversion** (`0x10038b02`): `t = ftol(target * 65536.0 + 0.5) << output_shift`;
position = `ftol((t - (min << 16)) * 2.0 / range - 65536.0)` in x87 precision. `THROTTLE_STOP..FULL`
write `throttle = (cmd - 0x1a) * 0.0017361111` and `throttle_set`, so the analog position follows.

### 2.7 INPUT.MAP parsing: `FUN_100382f0`

- Lines come from `FUN_10037c50`: the next line with a non-space character, cut at `#` or a
  newline. `}` must be the first character of a line.
- `"%s {"` names an action (`FUN_10037c10`, case-insensitive; unknown is an error).
- Type 0 (analog): the next line is `" %1[+-] %s %s"` = sign, device, axis. An unknown axis or absent
  device skips the block. Otherwise `FUN_10038000` reuses a slot with the same target that has no
  axis yet, or creates one; sign is +1/-1; the remaining lines are its conditions (`FUN_10038150`).
- Types 1/2: `FUN_10038150` reads up to 8 conditions `{state word pointer, 1 << (bit & 31), '-'}`.
  An unknown control is skipped, but the block is dropped when the *last* control is unknown.
  Held bindings are limited to 100. A held `<base>_plus` / `<base>_minus` also registers an analog
  slot (no axis) for `<base>`, or `<base>_delta` when `<base>` is not an action.
- Devices open on first reference (`FUN_100379a0` -> `FUN_100377c0`, drivers keyboard
  `0x101853f0`, mouse `0x10184678`, joystick `0x1018d530`); an absent device stays registered as
  disabled. A leading digit in a control name is a raw index.
- `FUN_10038680` then loads `giddi\<device name without trailing digits>.std` for every opened
  device: shipped `GIDDI\MOUSE.STD` adds `menu_item`/`menu_value` (mouse axes) and
  `menu_enter`/`menu_abort` (Left/Right button); `JOYSTICK.STD` the same for `joystick1`.

### 2.8 Device drivers

- **Keyboard** (`FUN_10036f00`): 121 buttons named at `0x10184cb8` (`'*'`-prefixed names cannot be
  matched by INPUT.MAP), no axes. `FUN_10037050` handles `WM_(SYS)KEYDOWN` by setting bit
  `scancode - 1` in the live field `0x1008dec0` (`FUN_100371d0`), and `WM_(SYS)KEYUP` by queueing
  the key word (`FUN_10037120`) and clearing the bit. **GAMEKEY commands therefore fire on key
  release**, with the modifiers held at that moment. An extended scancode below 0x59 is remapped
  through `0x10185288` (grey arrows/Home/End/Insert/Delete/PageUp/PageDown, KeypadEnter, GreySlash,
  RightCtrl, right Alt). Left/right Control set bit 119 (`Control`), either Shift bit 118
  (`Shift`), either Alt bit 120. The last (`0x1008decc & 0x1000000`) stops the poll (`FUN_10036f90`)
  copying the live field, so key state freezes while Alt is held. Names follow scancodes, so
  `UpArrow`/`LeftArrow`/`Home`/`End`/`PageUp`/`PageDown` are the *keypad* keys (NumLock off) and
  the dedicated keys are `Grey*`.
- **Key words** (`FUN_10037120`): `0x10185088[vk]` (Backspace 8, Tab 9, Enter 0x0d, Pause 0x1ff,
  Esc 0x1b, Space 0x20, navigation 0xc0..0xc9, keypad 0xc0..0xcd, F1..F12 0xb1..0xbc, digits and
  lowercase letters), else the lowercased `MapVirtualKey(vk, 2)` character; plus CTRL 0x100,
  ALT 0x400, SHIFT 0x200 from `GetKeyState`.
- **Mouse** (`FUN_10034c30`, poll `FUN_10034d50`): axes `Down/Up`, `Left/Right`; buttons `LeftBtn`,
  `MiddleBtn`, `RightBtn` (bits 0..2 from `GetAsyncKeyState`). While the window is active the cursor
  is clipped to it; the first active poll recentres both axes. A cursor inside the client area gives
  `Down/Up = (2y - h) * 0x10000 / h` and `Left/Right = (2x - w) * 0x10000 / w`: an **absolute**
  position, not a delta, so the shipped `torso_pan`/`torso_tilt` mouse bindings point the torso at
  the cursor. Recentre (vtable `+0x10`, `FUN_10034cd0`) moves the cursor to the centre of that axis.
  Inactive: buttons 0.
- **Joystick** (`FUN_10039250`, poll `FUN_10039a40`): devices `joystick1..`; axes `Down/Up`,
  `Left/Right`, then `Throttle` (or `HeadRoll` on a tracker), `Rudder`, `5thAxis`, `6thAxis` as the
  caps allow; buttons `Button1..N`, then `HatUp`, `HatRight`, `HatDown`, `HatLeft` (an exact POV
  cardinal only). Axes use `FUN_10039c10`: a calibrated centre and dead zone, `(v -+ dead) * scale`
  clamped to `+-0x10000`. `FUN_10039dd0` names the device class (`tracker`, `sidewind`, `fltstick`,
  `tmaster`, `joystick`) for the shell's `.CPC` configurations.

### 2.9 GAMEKEY commands that write the control record (`FUN_10036440`)

`RESET_INPUTS` sets the torso, pilot and eyepoint `_reset` bytes (`0x68, 0x6c, 0x32, 0x35, 0x3c,
0x3f`); `COCKPIT_VIEW` (back to the cockpit) sets `0x32, 0x35, 0x48`; `COCKPIT_RESET_ZOOM` sets
`0x48`; `INSPECT_TARGET` `0x8a`; throttle presets as above; `REVERSE_DIRECTION` toggles `0x7f`, which
no action clears; target/nav/gamething/gamepiece commands set `0x80..0x91`; `TOGGLE_AUTOPILOT`
`0x92`; `SELF_DESTRUCT` `0x93`; `TOGGLE_GROUP_FIRE` `0x7c`; `NEXT_WEAPON_GROUP` `0x7b`;
`FIRE_WEAPON_GROUP` `0x77` and `_1.._3` `0x78..0x7a`; `ADD_WEAPON_TO_GROUP_n` call
`FUN_10041ba0(n - 1)`. `DECREASE/INCREASE_THROTTLE` (0x18/0x19) only reach the debug handler.

### 2.10 Sign conventions

`torso_tilt_plus` is keypad 8 (`UpArrow`) and grey Up. NPC fire control writes the same record field
as `-target_elevation` (`npc_combat.cpp`, factor `-3840 * 0.00026041668`), so a positive tilt
lowers the torso: the arrow keys pitch like a flight stick, and `- mouse Down/Up` raises the torso
when the cursor moves down. The port passes the record's degrees through unchanged.

---


### Typed codes (FUN_10035940)

In single player, `0x1003628c` hands every key word to `FUN_10035940`. `FUN_100358d0`
accepts only words whose high byte is 7 (CTRL, ALT and SHIFT held) and shifts the low byte
into the 15-character buffer at `0x1008df50`. `FUN_10035900` then compares each code
against the end of that buffer, in the order below, and the first match wins. Each code is
stored XORed with `0x1a` at `0x10184850..0x10184b8c`. Messages go through `FUN_10002c00`
in font 1 for 0x16a ticks unless noted. `FUN_1001dac0` reads the player mech's target
(`+0xdc`, class 2). Port: `NativeCheatMatcher` (`src/native_cheats.cpp`) and
`Simulation::apply_cheat`.

| Code | Effect |
| --- | --- |
| blorb | MW2DIF +1 invulnerability toggle |
| lemmy | +1 = 1, +0 = 1, +4 = 0, infinite jump fuel (`DAT_101808c8`) and `DAT_1008de94` = 1: a mech without jets gets a jump pack (`FUN_1001a530`, [jump controls](physics-jump-controls-observations.md)) |
| cia | +0 unlimited ammo toggle |
| coldmiser | +4 heat tracking toggle |
| dei | "F E I F" |
| enolagay | `FUN_10044750` nukes the target: effect 0x16, a palette flash (`FUN_1002a970(0x12, ticks, 2)`), and `FUN_10044860` grows a sphere 200 per tick that burns 0.0625 per tick |
| flygirl | "Jumpjets"; sets `DAT_1008de94` (the player's control +0x44, below) |
| front | `DAT_1011cad0`: the rear view looks forward |
| fuck, shit | "Freebirth vulgarity will not be tolerated!" |
| gankem | `FUN_10016690` destroys the target |
| hangaround | debug toggle `DAT_10184838` (0xb5 ticks) |
| icanthackit | `DAT_1017f5ac` mission success, read by `FUN_1000b1e0` |
| idkfa | "This ain't DOOM, Bub." (priority 0x50) and EJECT (0x3b) |
| lairdo | `DAT_1017ffa4`: target set 0x4200 also accepts alliance-0 movers |
| meepmeep | `DAT_1018483c` enables CRACK_MODE (0x92), which toggles ×8 time compression |
| michelin | bounding spheres (`DAT_10180b80`, `DAT_1017d78c`); the port outlines paperdoll zones in colour 0xe |
| mightymouse | infinite jump fuel toggle (`DAT_101808c8`) |
| tinkerbell | free-eye camera (`FUN_1002d070(2)`) |
| xray | `DAT_1018251c = 2`: faces gain attribute 0x2000 |
| zmak | time expansion `DAT_1017efb0`: elapsed ticks >> 2 |

Neither time scaling applies in network play. Tests: `test_cheats` in `tests/sim_test.cpp`.


### Display commands and their click

`FUN_10036440`'s jump table (`0x10036d08`, case index byte at `0x10036e3c + command`) sends these
eight commands to cases that change a display, then click with `FUN_10031960(0xdc, 100, 0x40, k,
0x32)` (MECARWX2) when the player's mover has `+0x14 & 0x2000` (`0x100364c1`): the player has
powered up since its last startup (`FUN_1001a530`, [AI and missions](ai-mission-observations.md)).
The rate index k is never read (`FUN_100316e0`).

| Command | Case | Display | k |
| --- | --- | --- | --- |
| MFD_CYCLE (0x02) | `0x100364b0` | `FUN_10011c60` | 0 |
| TOGGLE_HTAL (0x03) | `0x100364e5` | `DAT_10184830` 2 or 0 | 1 |
| TOGGLE_REAR_VIEW (0x04) | `0x10036524` | `DAT_10184830` 3 or 0 | 2 |
| TOGGLE_DOWN_VIEW (0x05) | `0x10036563` | `DAT_10184830` 4 or 0 | 3 |
| TOGGLE_WEAPON_DISPLAY (0x06) | `0x100365a2` | `DAT_10184830` 5 or 0 | 4 |
| TOGGLE_DAMAGE_DISPLAY (0x07) | `0x100365e1` | `DAT_10184830` 1 or 0 | 6 |
| TOGGLE_TARGET_DISPLAY (0x08) | `0x10036618` | `DAT_101813cc` 0, 1, 2 | 7 |
| TOGGLE_HUD (0x13) | `0x100366e9` | `DAT_101814a0` toggled | 8 |

The port toggled the displays without the click until 2026-10-27 (`Simulation::display_click`).
The original, pressing F1 and F4 to F11 (the shipped GAMEKEY.MAP) on Iron Piston, clicked within
0.02 s of the port each time a cockpit channel was free; a priority-0x32 click is dropped when
the channels are busy at that priority, as during the lancemates' first fire at 13 to 15 s.

### Commands the controller consumes

`FUN_10036440` only sets flags for these; `FUN_1001a530` (the player controller) or
`FUN_10009f10` acts on them. Port: `Simulation::dispatch_command`, `autopilot_controls`,
`update_pause`.

| Command | Flag | Effect |
| --- | --- | --- |
| TOGGLE_AUTOPILOT (0x4a) | control byte 0x92 | `0x1001a861`: mover +0xbc flips, message 0x1d with channel 1 (engaged) or 2 (disengaged). `FUN_10016010` then keeps +0xdc on the next unreached nav of the player's team (`FUN_1001dd90`), marks an arrival inside the nav radius (flag 0x20, the team bit, sound 0xe7 at 100) and moves on; after the last nav the autopilot turns off and the throttle goes to 0. `FUN_10020490` avoids obstacles (its throttle replaces the pilot's, +0x180/+0x184) and otherwise `FUN_10013a90` steers the rudder at +0xd4. Off autopilot, `FUN_1001d840` does the arrival and advance itself. |
| PUNCH_IN_AUTO_HDG (0x55) | `DAT_1018105c` | `FUN_100161e0` (power state 2, not on nav autopilot): +0xd4 = the torso heading. |
| TOGGLE_MASC (0x56) | `DAT_101808d0` | `0x1001b291`: with MASC (+0x10c & 0x10) MASC flips with sound 0xcb (on) or 0xca (off) and message 0x1f; otherwise "Not equipped with MASC.". While on, every check more than 181 ticks apart draws RNG(60); 12 is "MASC malfunction." with sound 0xc9 and heat × 1.25 (difficulty +1 clear, power state 2). MASC multiplies the speed target by 1.5. |
| JETTISON_AMMO (0x14) | `DAT_101808cc` | `FUN_10041a70`: the selected weapon's rounds (+0x20) go to 0 when it uses ammo and has some, with sound 0xb3 twice and "Ammo for current weapon jettisoned". The bins stay. |
| PAUSE_GAME (0x58) | `DAT_1017f10c` | `FUN_10009f10`: pauses the timer (`DAT_1017f108`, sound 0xc6), as the main menu does; with the request pending any key unpauses (sound 0xf1 at 0x32). `FUN_10034f70` draws shape 0x61 centred in the band y 0.2..0.4 while paused. Network play drops the request. |

### Commands that act at once

`FUN_10036440` carries these out itself. Port: `Simulation::dispatch_command`.

| Command | Case | Effect |
| --- | --- | --- |
| TOGGLE_AUTOEJECT (0x3c) | `0x10036823` | Nothing unless the player's mover has `+0x14 & 0x2000` (powered up since its last startup). Otherwise `DAT_1018033c` flips and the bar shows "Automatic ejection ON" or "Automatic ejection OFF" (`FUN_10002c00(text, 1, 0x16a, 0x32)`). |
| ENHANCED_VISION (0xa7) | `0x10036ca0` | When `DAT_1018251c` is not 1 and the mover has `+0x14 & 0x2000`: it becomes 1, `DAT_10182520` is cleared and `FUN_10030660(0x1b, 1)` announces it. Otherwise it becomes 0, so the key also ends the xray code's 2, and without power it can only switch the enhancement off. |
| DUMP_GIF (0x5b, CTRL+P) | `0x10036b59` | No debug gate. `FUN_1003e680` saves the frame buffer, then the bar shows "Image saved - MW2000?.888" (a fixed text). The file is `mw2%04d.888` in the current directory, numbered from 0 in each run and no further than 999: two 16-bit words, then every pixel as red, green and blue bytes, each 5-bit channel shifted left by 3. The two words come from locals the routine never sets ([original bugs](original-bugs.md)). |

Until 2026-11-09 the port toggled the first two whatever the power state, showed no ejection
text and had no DUMP_GIF. The port's file goes beside mw2prm.cfg under `sim-main` (the current
directory under `play`), holds the frame at its own resolution with its width and height in the
two words, and is the frame drawn before the bar appears. Tests: `test_commands` in
`tests/sim_test.cpp`, `test_image_dump` in `tests/rasterizer_test.cpp`, `check_image_dump` in
`tests/play_runtime_test.py`.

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
  - Steering: keypad `LeftArrow` / `RightArrow`, `GreyLeftArrow -Control` / `GreyRightArrow -Control`, `GreyDelete` / `GreyPageDown`.
  - Head / Eye look: `GreyLeftArrow +Control` / `GreyRightArrow +Control`, `GreyUpArrow +Control` / `GreyDownArrow +Control`.
  - Zoom factor: `Z -Shift` (Zoom In), `Z +Shift` (Zoom Out).
  - Jumpjets: `J`, `GreyHome` (forward), `GreyEnd` (backward), `GreyInsert` (left), `GreyPageUp` (right), `GreyDelete`, `GreyPageDown`.
  - Weapons: `Space`, `KeypadEnter`, `mouse LeftBtn` (primary fire); `Enter`, `Delete`, `mouse RightBtn` (weapon cycle); `NUMLock`, `GreySlash`, `GreyStar` (weapon groups 1–3); `mouse MiddleBtn` (target reticle).

---

## 4. Reconstructed Implementation

The native path (milestone 7) is `include/mech2/native_input.hpp` / `src/native_input.cpp`:

- `NativeInput::parse` / `load`: `FUN_100382f0` and `FUN_10038680` (INPUT.MAP, then the GIDDI
  `.std` file of each opened device), building the native descriptors, slots and bindings.
- `key_down` / `key_up` / `queue_key`, `mouse`, `joystick`: the driver state above.
- `poll`: `FUN_10038c60` with `FUN_10038aa0` and `FUN_100382a0`, writing `NativeControlRecord`
  (the 0x94-byte record at `0x1008de00`) and `key_word()` (`DAT_1008de64`).
- `command`: the record writes of `FUN_10036440`; other commands still go to
  `Simulation::dispatch_command`, and `record_commands()` turns INPUT.MAP target/nav bytes
  (e.g. `target_reticle`, mouse MiddleBtn) into the commands that write them.
- `controls()`: `AnalogControlState` from the record: throttle `= f(0x58) * 64` (negated while
  `0x7f` reverse is set), rudder `= f(0x60) / 1024`, absolute torso degrees `f(0x54)`/`f(0x50)`,
  weapon, jumpjet and inspect bytes.
- `Simulation::set_control_record` shares the record with the camera: look pitch/yaw and zoom
  (`0x10/0x14/0x2c`), glance bytes, eyepoint and track values, and the reset bytes of
  `COCKPIT_VIEW`/`COCKPIT_RESET_ZOOM`.
- `mech2 play` (`src/viewer.cpp`) translates SDL scancodes into PC set-1 scancodes plus extended
  flag and Windows virtual keys, feeds the window-relative cursor and buttons, and maps each SDL
  game controller to `joystickN` (left stick Down/Up and Left/Right, right stick Throttle and
  Rudder, triggers 5th/6th axis, buttons 1..11, d-pad as hat). Per frame: poll, then the key word
  goes to the message prompt, the menu and GAMEKEY, then the simulation steps.
  `--input-map PATH` replaces INPUT.MAP; headless `--hold CONTROL` holds keyboard controls.

**Adaptations / unverified:** joystick calibration (`FUN_10039c10` centre, dead zone and scale
come from Windows calibration) is replaced by a 4096 dead zone on SDL's -32768..32767 range;
the shipped INPUT.MAP binds no joystick controls, so a gamepad does nothing until a map names
`joystick1` (as the original); cursor clipping uses `SDL_SetWindowGrab`. The older
`InputDispatcher` remains for its tests but is no longer used by `mech2 play`.

**Port extension: modern controls.** `ModernControls` (`include/mech2/modern_controls.hpp`,
[viewer](viewer.md#modern-controls)) is a MechWarrior 5-style keyboard and mouse layout on top
of this path, with no counterpart in MW2.DLL. It never writes the simulation directly: held
INPUT.MAP actions go through `NativeInput::hold_action` (applied by `poll` after the bindings,
with the same pulse edges and the same `DAT_1018548c` gate), the mouse moves the
`torso_pan`/`torso_tilt` (or `pilot_pan`/`pilot_tilt`) descriptor positions through
`move_analog`, the throttle lever and zoom use `set_analog`, and commands reach
`FUN_100360a0` as key words with the command the layout chose. In that mode the cursor is not
fed to the mouse device (its axes stay at zero, so the absolute torso slots keep the moved
positions) and key words are queued as keys go down. The Classic scheme, every headless run
without `--controls modern` and all comparison runs are unchanged.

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

`tests/native_input_test.cpp` (milestone 7) checks, with values derived by hand from the
formulas above: the 87-entry table, scancode and key-word tables, `FUN_10039c10`; parsing
(absent joystick, slot sharing, descriptor fields); throttle acceleration (positions -64384 and
-62080, outputs 9 and 27), the `THROTTLE_5` preset (position -7296, output 455/65536) and reverse;
legs_pan_delta aliasing (-72 then -216, self-centring); `-Shift` conditions, pulse edges, disabled
input, the Alt freeze; absolute mouse pan/tilt (45 and 30 degrees), Keypad5 resets with recentres;
the one-word-per-poll key ring; and the shipped INPUT.MAP + MOUSE.STD (61 bindings, 12 slots,
zoom 1.0, keypad PageDown torso pan 12960/65536). No original runtime trace of the poller was
captured; behaviour is from the decompiled code.
