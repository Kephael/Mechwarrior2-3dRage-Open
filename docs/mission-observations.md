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
