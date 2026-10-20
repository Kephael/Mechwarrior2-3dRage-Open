# MechWarrior 2 Mission Objectives & Trigger Architecture

## 1. Executive Summary

Mission gameplay in MechWarrior 2 ATI 3D Rage Edition is driven by four primary chunk types stored inside BWD world containers:
- `OBJL` (478 chunks): Mission objective assignments binding target entities to victory/defeat conditions.
- `INIT` (55 chunks): Mission-level initialization parameters (countdown timers, trigger anchors, spawn modes).
- `SDSC` (52 chunks): Starmate/enemy lance configuration (lance count, morale, assigned mech loadout names).
- `PDSC` (10 chunks): Mission planet and environmental briefing descriptions.

In `MW2.DLL`, objective state tracking and world placement are handled by `FUN_1000a1c0` (`DoFirstObjtv`), `FUN_10019190` (entity placement in 3D coordinate space), and `FUN_10026470` (objective flag assignment).

---

## 2. Objective Types (`OBJL`)

Each `OBJL` chunk is 12 bytes (8-byte tag/size header + 4-byte payload):
- `target_id` (`uint16`, offset 0): Entity instance index within the scene/world.
- `objective_type` (`uint16`, offset 2): Objective category.

### Recovered Objective Types

| Value | Category | Description | Corpus Count |
| --- | --- | --- | --- |
| `1` | **Primary** | Essential primary mission objective. Must be destroyed / completed to win. | 35 |
| `3` | **Secondary** | Optional secondary target. Grants additional honor / salvage upon destruction. | 173 |
| `5` | **Defend** | Friendly asset or structure that must be protected. Destruction causes mission failure. | 59 |
| `6` | **Escort** | Mobile ally unit or convoy that must be guided safely to destination. | 58 |
| `7` | **Inspect** | Target object requiring sensor scan at close proximity. | 83 |
| `8` | **Navpoint** | Waypoint that player must navigate within trigger radius of. | 91 |

Total corpus coverage: **478 chunks** across all mission worlds.

---

## 3. Mission Initialization (`INIT`)

Each `INIT` chunk is 28 bytes (8-byte header + 20-byte payload):

| Offset | Type | Field | Description |
| --- | --- | --- | --- |
| `0x00` | `int32` | `player_spawn_flags` | Player start flags (0 in corpus) |
| `0x04` | `int32` | `initial_mode` | Initial cockpit / camera mode (0 in corpus) |
| `0x08` | `int32` | `time_limit_seconds` | Mission countdown timer in seconds (0 = unlimited; up to 17,000s) |
| `0x0c` | `int32` | `trigger_id` | Initial navpoint or trigger anchor ID |
| `0x10` | `int32` | `reserved` | Reserved field (0 in corpus) |

Total corpus coverage: **55 chunks** (one per mission world).

---

## 4. Starmate & Enemy Lance Descriptors (`SDSC`)

Each `SDSC` chunk defines a combat star or enemy patrol group:
- `group_id` (`uint32`): Lance/star index.
- `skill_level` (`uint32`): AI gunnery/piloting proficiency (e.g. 80..100).
- `active_count` (`uint32`): Number of active units spawned at mission start.
- `max_count` (`uint32`): Maximum units in group.
- `mech_loadouts` (`char[16][]`): Up to 3 null-terminated loadout filenames (e.g. `mrd00std`, `grg01std`, `tbr00std`).

Total corpus coverage: **52 chunks**.

---

## 5. Planet & Briefing Descriptions (`PDSC`)

Each `PDSC` chunk supplies ASCII briefing metadata displayed on the pre-mission overview screen:
- Offset 0: Formatting/length header.
- Offset 4: Plain ASCII text containing mission title, planet name, and climate classification (e.g. `"Trial of Grievance\nPlanet: Mannedorf\nEnvironment: Canyon\n"`).

Total corpus coverage: **10 chunks**.

---

## 6. Mission Manager State Machine

The reconstruction includes `MissionManager`:
- Tracks countdown timer decrements via delta time.
- Manages dynamic completion and failure of primary, defend, and secondary objectives.
- Computes overall mission victory (`is_success()`) and failure (`is_failed()`).

## BWD chunks `MW2.DLL` handles outside the order runtime

`FUN_1003bb70` compares each chunk tag with the table at `0x1018e7a0`. Mission BWDs
also carry `ORDR`, `PDSC`, `SDSC` and `SUPS`, which it never tests: they are shell
(`MW2SHELL.DLL`) data. Two more chunks matter to the simulation.

**`SCRG` (`0x1003c3dc`, twelve TNJ/TNW training missions).** The payload's object ID
(mapped through `FUN_10040aa0`) names a ground object that follows the viewer.
- **Setup (`FUN_10011950`).** It takes the larger x/z extent of the node's mesh,
  using the raw vertex floats at `+0x1c`/`+0x18`, stride 0x50.
  - With children (node `+4`), the cell (`DAT_1017f7ac`) is
    `((extent >> 14) + 1) * 0x4000`.
  - Without children it uses a third of the extent.
  - The threshold (`DAT_100712f8`) is `(size / 8 + size) / 2`.
- **Per frame (`FUN_10011ad0`, end of `FUN_1002cde0`).** It truncates the camera's x
  and z.
  - A childless node snaps to the camera's cell (`x / size`, `z / size`).
  - A node with children recentres only when the camera is more than the threshold
    from the current origin (`DAT_10071308`/`0c`), rounding half away from zero.
  - On a change, `FUN_1000fec0(node, cell x * size, 0, cell z * size)` moves it.
- **Training missions.** `TNJ1SCRI.BWD` (or `TNW1SCRI`) holds a 3 x 3 grid of
  `TNJ1SCR1.WTB` tiles at 16384 spacing. The mesh extent is 16070, so the cell is
  16384 and the threshold 9216.
- **Port.** `update_scrolling_ground`, called after the camera update.

**`HTXT` (`0x1003bcde`, ten missions' `*PLT1.BWD`).** A C string copied to
`0x10112460`. `FUN_10021110` labels an unidentified installation with it (object
flags `0x100` set, `0x20` clear), copying "Unknown" in first when it is empty. The
shipped texts are "Empty" and "Nothing". Unidentified mechs and navs keep their own
fixed "Unknown" (`0x10181434`, `0x10181410`).

## Shell-written stars (`userstar.bwd`)

34 missions `INCL` the external (-2) document `UserStar`. `MW2SHELL.DLL`'s
`FUN_10001d73` writes it, and `en01star..en05star.bwd`, before each mission.
- **Header (`FUN_10001a14`).** `BWD` (length, largest chunk), `REV` "1.22", and a
  zeroed `0x1c` `DTBL`.
- **Records (`FUN_10001b41`).** One `GPS` per pilot, 0x5a bytes padded to 0x5c by
  `FUN_1000198f`:
  - MEK ID: `FUN_1002acc0(6, name)` when name[5..7] is "std", else -2 (a mech-lab file).
  - Model BWD ID from the 3-letter prefix table at `0x10086484` (frm firemoth ...
    btm btllmstr).
  - Star, leader (first pilot), AI (0 only for the player).
  - AI words from the skill rows at `0x10076130`; row 0 for the user star. Enemy stars
    use `DAT_1007618c - 2` adjusted by MW2DIF.CFG and clamped to 1..8.
  - Nav slot 6, object flags 0x400, and the model, MEK and pilot names.
- **Game directory.** External references read loose files from the game directory.
  The disc ships `USERSTAR.BWD` and `EN00..07STAR.BWD` there, which Proving Grounds
  (`PROVSCN1`) needs. `mech2 play` registers the directory's loose BWDs before writing
  the player's star.
- **Port.** The shipped `EN0xSTAR.BWD` files on the disc are an older 0x64-byte layout.
  `native_shell_star` builds the shell's format, and `mech2 play` writes a
  player-only `userstar.bwd` into the project's loose documents
  (`Project::add_loose_document`), where both BWD walkers find it.

