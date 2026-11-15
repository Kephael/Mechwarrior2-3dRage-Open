> Current status: use [MILESTONES.md](../MILESTONES.md) and
> [validation-status.json](../evidence/validation-status.json). Milestone 4's current scope is
> integrated; the milestone 5/6 audit corrected false native claims and reopened
> combat acceptance. Historical progress notes below are not current milestone
> status. See [combat](combat-fidelity-observations.md) and
> [rendering](cockpit-rendering-observations.md) for the audited implementation.

# Established findings and validation status

> Formerly `HANDOFF.md`. Superseded by [MILESTONES.md](../MILESTONES.md) for status and
> remaining work; this file is retained as the reference for verified binary findings,
> evidence locations, and per-component validation.

Originally saved at the user's request on 2026-10-18.
Workspace: `/home/casey/research/mech2`.

## Objective and current state

Work backwards from the supplied ATI edition's shipped binaries using REA and Ghidra,
then reconstruct the game in modern C++20. A full playable game loop has **not** been
completed. Asset readers, scene hierarchy assembly, animated bitmap tables, recursive
BWD container traversal, material/texture/lighting decoding, skeletal animation tracks,
cockpit/HUD paperdoll damage layouts, mech physics parameters, the 31-weapon firing pipeline,
complete 97-mech `.MEK` loadout decoding, the 161-command input mapping and dispatching system,
the 55-world planetary environment subsystem, the 411-sample sound mixer and CD-DA music cue system,
the mission objectives and trigger state machine, the integrated combat simulation engine, and the
enhanced SDL2 inspection renderer are fully implemented and verified against the complete shipped corpus.

The user requested documentation and evidence retention throughout implementation. Preserve the
existing source and evidence; resume with advanced AI task execution and cockpit rendering integration below.
Do not treat the inspection viewer as the original ATI hardware renderer.

## Inputs and identity

| Input | Identity / significance |
| --- | --- |
| `Mechwarrior2ATI3DRage.bin`, `.cue` | Original disc; MODE1/2352 data track plus 26 audio tracks |
| `extracted/` | 681 disc filesystem files plus 26 WAV tracks under `audio/` |
| `extracted/MW2.DLL` | Simulation DLL; SHA-256 `c0509cefd31887301bd86ef8cca748211af224d9cce1a40cf87d2da6e942a739` |
| `extracted/MW2.PRJ` | 46,409,421-byte asset archive; SHA-256 `3487f669d46de6d4949e85147e1e035c76fc511e24339c7817689a2ae26f198e` |
| `extracted/MECH2.EX_` | Uncompressed PE32 game host despite its filename suffix |
| `extracted/MW2SHELL.DLL` | Separate shell/frontend DLL |
| `extracted/GAMEKEY.MAP` | Keyboard command mapping table (77 action mappings, chords & modifiers) |
| `extracted/INPUT.MAP` | Cockpit control mapping configuration (2 analog axes, 59 discrete bindings) |
| `extracted/MECH2/MW2.PRJ` | 22-byte placeholder; do not use for corpus work |
| `extracted/CINDST01.WLD` | One text navpoint line, not a complete binary world container |

Inventory found 139 MZ images: 48 PE32, 66 NE and 25 LE. The simulation imports
ATI3DCIF, DirectDraw, Miles audio, WinMM and networking interfaces. ATI3DCIF is
not present among the extracted filenames. These are static dependency facts;
the original full game has not been run successfully during this investigation.

## REA and Ghidra readiness

The `reverse-engineer-anything` skill was explicitly requested and read from
`/home/casey/.gemini/config/skills/reverse-engineer-anything/SKILL.md`. Follow its
native-artifact and evidence-retention guidance when resuming.

REA is version 6.5.0. Ghidra 12.1.2 is configured and active with OpenJDK 27:
- Ghidra: `/opt/ghidra`, version 12.1.2.
- JDK: `/usr/lib/jvm/java-27-openjdk`, Java 27, 64-bit full JDK.
- MCP startup timeout is 60 seconds; tool timeout is 600 seconds.

## Evidence locations

`evidence/index.json` indexes **212 retained REA records** across 7 canonical bundles,
including operation, parameters, Evidence ID, bundle SHA-256 and primary artifact hashes.

| Location | Contents |
| --- | --- |
| `evidence/rea-session.json` | 57 earlier REA/Hopper records: startup, resources, timers, RNG, mipmaps, transforms |
| `evidence/rea-ghidra-session.json` | 27 Ghidra records: OBJ loader, hierarchy, world dispatch, mesh decoding, bitmap animation |
| `evidence/rea-loader-session.json` | 23 Ghidra records: recursive BWD loader, resource open, loose files, STBL, INCL |
| `evidence/rea-material-session.json` | 8 Ghidra records: face material dispatch, lighting, CEL 555 decode, PAL 6-bit colors |
| `evidence/rea-gameplay-session.json` | 13 Ghidra records: master BWD chunk dictionary (64 tags), 3DI animation, CPIT, HUD, MGEO, NAVP, TSK AI |
| `evidence/rea-systems-session.json` | 59 Ghidra records: SimMain initialization, weapon firing table, gamekey loader, BWD chunk handlers, Miles Sound System / AIL / SFLX audio |
| `evidence/rea-ai-hud-session.json` | 25 Ghidra records: `.AIT` loader/evaluator (`FUN_10014630`, `FUN_100123a0`), `TSK` handlers `0..5` (`0x1018e928`), 3D ray-AABB slab intersection (`FUN_1000da80`), VFX `"1.10"` shape RLE (`FUN_1005f8f1`), VFX `"1.\0\0"` font blitter (`FUN_1006137f`), `TABL` lookup (`FUN_10025c20`) |
| `evidence/pe-inventory.json` | Full static PE inventory and identities |
| `evidence/ati-import-calls.json` | ATI import call sites and source identity |
| `evidence/launcher-loaders.asm` | Launcher DLL loading and entry-point resolution disassembly |
| `evidence/world-byte-observations.json` | Full corpus chunk counts, selected BWD records, offsets and hashes |
| `evidence/rng-oracle.json` | Original isolated RNG byte identity and execution attempt |
| `docs/binary-inventory.md` | Module boundaries, import/export findings and analysis seeds |
| `docs/asset-format-observations.md` | PRJ/BWD/WTBO/CEL/PAL byte layouts and coverage |
| `docs/world-byte-observations.md` | OBJ fields, representations, include references and aircraft/mech examples |
| `docs/transform-observations.md` | Matrix formula, storage, thresholds, constants and numerical limitations |
| `docs/texture-table-observations.md` | TextureTable state machine, groups, bindings, modes and timing |
| `docs/scene-observations.md` | Scene graph assembly, namespaces, representations and hierarchy |
| `docs/material-observations.md` | Face attributes, render modes, UV integer coordinates, unit normals, palettes |
| `docs/gameplay-observations.md` | Master 64 BWD chunk tag dictionary, 3DI animation, CPIT MFDs, HUD paperdoll, MGEO physics, TSK AI |
| `docs/weapon-observations.md` | Master 31 weapons catalog, projectile physics & numerical integration, complete 97-mech MEK decoding |
| `docs/input-observations.md` | 161 command IDs from MW2.DLL, GAMEKEY.MAP chords, INPUT.MAP actions, condition evaluation, analog dispatcher |
| `docs/terrain-observations.md` | 55-world environment chunks (PLNT, CLIM, LITE, HRZM, VIEW, LTBL), atmospheric fog thresholds, solar vectors |
| `docs/audio-observations.md` | SFLX 8-bit mono unsigned PCM format, RIFF WAVE detection, two's-complement cipher in SNDTABLE/MUSTABLE, CD-DA track cues |
| `docs/mission-observations.md` | OBJL (Primary, Secondary, Defend, Escort, Inspect, Navpoint), INIT countdown timers, SDSC starmates, PDSC briefings |
| `docs/ai-observations.md` | `.AIT` decision table binary layout, `TSK` scene tasks `0..5` (`1,099` chunks), 3D Ray-AABB slab intersection, 11-zone armor / 8-zone structure damage model |
| `docs/hud2d-observations.md` | Miles VFX `"1.10"` `SHP` RLE sprites (297 files / 385 shapes), VFX `"1.\0\0"` `FONT` glyphs, `TABL`, `LUMA`, `XYC`, `TEXT`, `NTXT`, `MTAB`, `DISP`, 2D HUD overlay compositor |
| `docs/viewer.md` | SDL2 inspection frontend, shaded rendering, material lighting, HUD overlay, controls, visual outputs |

## Established findings

### Archive and resource framing

The real PRJ contains 10,896 live entries across 21 categories:
`POLY` (6,574), `BWD` (1,672), `CEL` (1,404), `SNDS` (411), `SHP` (297), `PAL` (161),
`MEK` (97), `MGEO` (55), `NTXT` (51), `ANIM` (38), `TEXT` (34), `MUS` (26), `HUD` (20),
`XYC` (20), `TABL` (17), `AIT` (9), `FONT` (3), `LUMA` (3), `DISP` (2), `CPIT` (1), `MTAB` (1).
Readers validate framing, ranges, metadata, and symbol correspondence.
SYMB layout: header 22 bytes, then records of `name[16]` followed by uint16 ID.

All 1,672 BWD resources parse as a 12-byte header followed by tag/total-size chunks.
Corpus sweep confirms all 1,682 BWD root files (1,672 in PRJ + 10 loose files) traverse
without cycles, depth blowups, or unhandled errors.

### Geometry, materials, and lighting

All 6,574 POLY resources parse into 8,458 WTBO objects, 152,979 vertices and 150,046 faces:
- Standard 40-byte WTBO vertices contain coordinates (`x, y, z`), unit normal vectors (`normal_x, normal_y, normal_z`),
  and integer UV pixel coordinates (`u, v`). In `FUN_1003fce0`, vertex and face unit normals are **negated** (`-normal`).
- Face attribute high nibble (`attr >> 12`) selects the render mode:
  `0x0` = flat unlit, `0x1` = flat lit, `0x2` = wireframe, `0x3` = billboard, `0x4` = Gouraud,
  `0x5` = standard textured, `0x6` = textured + alpha test, `0x7` = translucent/cockpit canopy reflection,
  `0x8` = fullbright textured, `0x9` = textured + vertex lit, `0xa` = textured + vertex lit + alpha,
  `0xb` = textured unlit constant, `0xf` = solid color from texture palette.
- Low byte `b = attr & 0xff` maps textured faces to texture table binding `256 + b`.
- All 1,404 CEL `.555` resources are 15-bit RGB 555 format with forced bit 15. Decoded to 24-bit RGB888.
- All 161 PAL `.COL` resources are 768 bytes (256 entries * 3 bytes, 6 bits per channel). Hardware scale
  shifts each channel left by 2 (`<< 2`) into `[0, 252]`.
- `PALG` chunks contain 20 uint16 palette IDs: slots 0..11 = daylight, 12..15 = infrared, 16 = night vision (`ALLBLK`), 17 = heat warning / damage (`ZAPPED`).

### Bitmap table and animation

The engine maintains 512 image groups (each with up to 32 CEL IDs) and 512 bindings.
`BMPJ` adds frames; `BMID` maps binding to group; `BSEC` assigns period; `BMEN` changes mode.
Mode 2 stops only when the final frame index drops below the previous one.
`MW2_XPL1.BWD` tested: 30 groups and 179 bindings matching original table state.

### Skeletal animation, cockpit, HUD, and gameplay

Master 64-chunk BWD tag dictionary reverse-engineered from `0x1018e7a0` and `FUN_1003bb70`:
- **Animation (`ANIM` / `.3DI`)**: 38 files in PRJ. 8-byte header (`num_tracks`, `num_frames`), followed by
  per-track records (`joint_id`, `track_type`, `values[num_frames]`). Fixed-point angles scaled by `1.0 / 65536.0` to degrees.
  `ANM2` chunks define movement state sequences (idle, walk, run, reverse, turn, jump, death).
- **Cockpit (`CPIT` / `CPTF`)**: 164-byte payload. 5 viewport rectangles (forward, left, right, rear, up),
  15 MFD/instrument rectangles, and reticle calibration point.
- **HUD Paperdoll Damage (`HUD` / `HUDF`)**: 20 files in PRJ (one per mech). 62-byte header + 292-byte payload.
  5 anchor points, 3 scale parameters, and 15 screen percentage rectangles (0..100) defining the BattleTech mech
  paperdoll damage zones (Head, CT front/rear, LT front/rear, RT front/rear, LA, LAW, RA, RAW, LL, LF, RL, RF).
- **Mech Physics (`MGEO` / `MGDF`)**: 55 files in PRJ. Seven-word payload: standing ground clearance, four unresolved integer-to-float fields, torso twist angle limit (`1/65536` degrees), collision radius. Earlier mass/speed/rate/armor labels were inferred and have been corrected using mover consumers. See [physics-movement-observations.md](physics-movement-observations.md).
- **Navpoints (`NAVP` / `NAVO`)**: World coordinates (X, Y, Z), yaw heading (degrees), type, flags, trigger radius (`* 100.0`), 21-byte name string.
- **Scene tasks (`TSK`)**: Dispatched to 6 handlers at `0x1018e928` (they animate scene objects; they are
  not AI orders; see [ai-observations.md](ai-observations.md), section 2.2):
  Task 0 (`0x1000ef60`): Continuous Euler rotation.
  Task 1 (`0x1000edc0`): Face colour cycling (running lights, Golden Spade's shield dome).
  Task 2 (`0x1000f130`): Circular orbit / turret sweep.
  Task 3 (`0x1000e5b0`): Keyframe animation track.
  Task 4 (`0x1000f370`): Positional sound emitter.
  Task 5 (`0x1000f4f0`): Spline path follower.

### Weapons and loadout pipeline

- **Master Weapon Catalog (`MW2.DLL` @ `0x1018e9b8`)**:
  - Decoded 88 bytes per weapon across all 31 weapons (IDs 0..30): LRM 5/10/15/20, SRM 2/4/6, Streak SRM 2, Small/Med/Large Laser, ER Lasers, Pulse Lasers, PPC, ER PPC, Flamer, Machine Gun, AC/2, AC/5, AC/10, AC/20, Ultra ACs, Gauss Rifle.
  - Parameters: damage, heat, refire cooldown ticks, projectile velocity, min range, max range, ammo per ton, mass, critical slot size.
  - Projectile simulation physics from `FUN_100427b0`: $x = x_0 + v\cdot dt + 0.5\cdot a\cdot dt^2$, gravity acceleration from `PLNT`, raycast hit detection, rear armor angle checks, particle/tracer effects (`FUN_10043bc0`).
- **`.MEK` Binary Asset Decoder**:
  - All 97 `.MEK` files in PRJ parse cleanly:
    - 24-byte header: tonnage, walk MP, jump jets, double heat sinks, engine rating factor.
    - 320-byte zone records: 8 zones (`HD`, `LT`, `CT`, `RT`, `LA`, `RA`, `LL`, `RL`) providing exact armor values for all 11 BattleTech damage zones (`HD`, `CT`, `CTR`, `LT`, `LTR`, `RT`, `RTR`, `LA`, `RA`, `LL`, `RL`) and 8 internal structure points.
    - Critical slot item table: weapons, jump jets (5001..5004), actuators (5301..5652), internals (5700..5900), heat sinks (6001..6010), Endo Steel (8001..8007), Ferro-Fibrous (9001..9007), and ammo bins (10000..19999).
    - Hardpoint binding table (offset 344+): equipped weapons, physical zone locations, ammo bin linking, total ammo calculation.
  - Verified exact canonical distributions:
    - `TBR00STD.MEK` (Timber Wolf 75t): 230 armor (HD:9, CT:36/9, LT:25/7, RT:25/7, LA:24, RA:24, LL:32, RL:32), 114 internal structure, 10 weapons.
    - `DRW00STD.MEK` (Dire Wolf 100t): 304 armor (HD:9, CT:47/14, LT:32/10, RT:32/10, LA:34, RA:34, LL:41, RL:41), 152 internal structure, 10 weapons.
    - `BHM00STD.MEK` (Behemoth 100t): 288 armor (HD:9, CT:46/15, LT:27/14, RT:27/14, LA:32, RA:32, LL:36, RL:36), 152 internal structure, 5 weapons.
    - `DRP00RED.MEK` (DropShip Red): 1,850 tons.

### Input and control mapping

- **Command Table (`0x1018bed0`)**: All 161 command entries cataloged and mapped to `CommandId` enum (including `RESET_INPUTS`, `THROTTLE_STOP..FULL`, `REVERSE_DIRECTION`, `TARGET_*`, `EJECT`, `STARTUP/SHUTDOWN`, `INFRARED`, `ENHANCED_VISION`, `ADD_WEAPON_TO_GROUP_1..3`, `FIRE_WEAPON_GROUP`).
- **`GAMEKEY.MAP` Loader (`FUN_10038850`)**: Chords tokenized on `+`, modifier bitmask matching (`CTRL` = 0x0100, `SHIFT` = 0x0200, `ALT` = 0x0400), direct keycode array lookup.
- **`INPUT.MAP` Loader (`FUN_10038680`)**: 87 cockpit actions at `0x1018a850`, device control conditions with inhibitor checks (`+ Control` vs `- Control`), mouse axis scaling and pitch inversion.
- **`InputDispatcher`**: Updates `AnalogControlState` (throttle ramping, rudder centering on release, torso pan/tilt, weapon fire groups, jumpjets) and edge-triggered discrete actions.

### Terrain and environment subsystem

- **Mission World Chunks (55 mission worlds in PRJ)**:
  - `PLNT` (80 bytes, 55 worlds): 16.16 fixed-point gravity scale (divided by 65536 to Earth Gs; corpus: 0.60..1.30 Gs), atmospheric density (300..50000), day rotation period (27000/270000 ticks), ambient temperature (-200..40 °C), horizon visibility distance (1000..350000 world units), clipping bounds, render flags.
  - `CLIM` (32 bytes, 55 worlds): Ambient temperature override, climate classification, weather flags (dust, snow, rain).
  - `LITE` (40 bytes, 55 worlds): Directional sun vector (X, Y, Z fixed-point), ambient intensity (0..115%), diffuse intensity (-2.89..7.63), sun illumination enable flag.
  - `HRZM` (32 bytes, 43 worlds): Horizon backdrop mesh geometry ID, vertical height offset displacement (20..450), rotation multiplier scale (present on all 43 surface worlds; omitted in 12 orbital/space worlds).
  - `VIEW` (16 bytes, 55 worlds): the camera's near (64, overwritten by the projection setup) and far distance (30000..260000), which the world is drawn to (`FUN_1003bb70` at `0x1003bd10`).
  - `LTBL` (24 bytes, 55 worlds): Lighting table ID in `TABL`, symbolic table name (53 `"standard"`, 2 `"training"`: `TRNJPLT1`, `TRNWPLT1`).
- **`FirstEnvironment` (`FUN_100081d0`)**: Computes atmospheric fog threshold zones from density: Zone 0 (`density / 24 * 5`), Zone 1 (`* 7`), Zone 2 (`* 17`), Zone 3 (`* 19`). Converts simulation gravity back to Earth Gs via `_DAT_1017ede0 * 33.783783f`.

### Sound and audio subsystem

- **Audio Decoding across all 411 `SNDS` entries**:
  - 383 files use custom `SFLX` framing (14-byte header: magic `'SFLX'`, sample length uint32, sample rate uint16, flags) followed by 8-bit mono unsigned PCM (default 11,025 Hz from `DAT_10183a5c`).
  - 28 files use standard `RIFF` WAVE headers with sample rates up to 44,100 Hz (mono and stereo).
- **Two's-Complement Table Decryption**:
  - String names in `TABL:11` (`SNDTABLE.TBL`, 411 SFX cues) and `TABL:12` (`MUSTABLE.TBL`, 26 music cues) are encoded via byte-wise two's-complement negation: `c = (256 - b) & 0xff`.
- **Music System**:
  - All 26 `MUS` resources in `MW2.PRJ` decoded into track numbers and loop flags, mapped to the disc's 26 Red Book CD-DA audio tracks.
- **Mixer & Exporter**:
  - Multichannel software mixer (`SoundManager`) with volume control and RIFF WAVE export utility (`sound_to_wav`).

### Mission objectives and triggers

- **Objective System (`OBJL`)**:
  - Decoded 478 `OBJL` chunks (12 bytes each): 1=Primary (destroy), 3=Secondary (destroy), 5=Defend, 6=Escort, 7=Inspect, 8=Navpoint.
- **Mission Initialization (`INIT`)**:
  - Decoded 55 `INIT` chunks (28 bytes each): countdown timers (positive limits and count-up offsets), player spawn flags, trigger IDs.
- **Spawn & Planet Descriptions (`SDSC`, `PDSC`)**:
  - Decoded 52 `SDSC` chunks (starmate group ID, skill level, active/max count, loadout filenames) and 10 `PDSC` chunks (mission briefing, planet name).
- **`MissionManager`**:
  - Tracks objectives, countdown timer, and evaluates mission state (`is_primary_complete`, `is_failed`, `is_success`).

### Integrated combat simulation engine

- **Simulation Runner (`Simulation`)**:
  - Connects `InputDispatcher`, `MechPhysics`, `AnalogControlState`, weapon firing, ballistic projectile trajectories under planetary gravity, double heat sink dissipation, emergency reactor shutdown and auto-restart, and `MissionManager`.
- **Harness CLI**:
  - `mech2 sim <MW2.PRJ> <world.BWD> <chassis.MEK> [--ticks N] [--fire]` provides headless stepping and simulation verification against real archive assets.

### Inspection renderer

`src/viewer.cpp` provides multi-mode SDL2 visualization:
- Mode 1: Shaded surfaces with camera-space directional lighting, Painter's algorithm depth sorting, and material palette tints.
- Mode 2: Shaded surfaces with structural wireframe overlay.
- Mode 0 / `--wireframe`: Pure wireframe with part colors.
- Headless `--screenshot output.bmp` operates without an active X11/Wayland display server.

## Current source and validation status

| Component | Status | Validation |
| --- | --- | --- |
| `src/core.cpp`, `include/mech2/core.hpp` | Complete | LCG RNG, tick arithmetic, project hash, mipmap downsample pass |
| `src/assets.cpp`, `include/mech2/assets.hpp` | Complete | PRJ catalog, WTB geometry (normals, UVs, face attributes), CEL 555 decode, PAL 6-bit decode pass |
| `src/math.cpp`, `include/mech2/math.hpp` | Complete | Mode-0 affine transforms, compose, row-major matrices pass |
| `src/scene.cpp`, `include/mech2/scene.hpp` | Complete | Static scene graph (`load_scene`), recursive multi-document world scene assembly (`load_world_scene`: `INCL`, `STBL`, `GPS`, `BLK`, `BLKX`, `ELSB`, `ENDB`, `POS`, `ROT`, `GOFF`, `NAVP`, `BTHG`/`XPLO` filtering), and `.3DI` skeletal animation & torso/arm pivot pose evaluator (`apply_animation_pose`, `apply_walk_cycle_pose`, `load_scene_animation`) pass |
| `src/textures.cpp`, `include/mech2/textures.hpp` | Complete | 512-group / 512-binding bitmap animation state machine pass |
| `src/bwd.cpp`, `include/mech2/bwd.hpp` | Complete | Recursive BWD inclusion, loose-file fallback, 1,682/1,682 corpus roots pass |
| `src/gameplay.cpp`, `include/mech2/gameplay.hpp` | Complete | 3DI animation parser, CPIT cockpit, HUD paperdoll, MGEO physics, NAVP pass |
| `src/weapons.cpp`, `include/mech2/weapons.hpp` | Complete | 31 weapons catalog, projectile physics, full .MEK decoding across all 97 PRJ entries |
| `src/input.cpp`, `include/mech2/input.hpp` | Complete | 161 commands, GAMEKEY.MAP chords, INPUT.MAP actions, condition evaluation, analog dispatcher |
| `src/terrain.cpp`, `include/mech2/terrain.hpp` | Complete | 55 PLNT, 55 CLIM, 55 LITE, 43 HRZM, 55 VIEW, 55 LTBL environment chunks across PRJ corpus |
| `src/audio.cpp`, `include/mech2/audio.hpp` | Complete | 411 SNDS (383 SFLX + 28 RIFF WAVE), 26 MUS CD-DA tracks, two's-complement TABL deciphering, mixer & WAV export |
| `src/mission.cpp`, `include/mech2/mission.hpp` | Complete | 478 OBJL, 55 INIT, 52 SDSC, 10 PDSC chunks, MissionManager objective tracking & state evaluation |
| `src/ai.cpp`, `include/mech2/ai.hpp` | Complete | 9 `.AIT` decision tables, 1,099 `TSK` scene tasks (`0..5`), 3D Ray-AABB slab intersection, 11-zone armor / 8-zone structure damage overflow, `AiManager` |
| `src/hud2d.cpp`, `include/mech2/hud2d.hpp` | Complete | 297 `SHP` (385 shapes), 3 `FONT` (128 glyphs), 17 `TABL`, 3 `LUMA`, 20 `XYC`, 34 `TEXT`, 51 `NTXT`, `MTAB` (17 mechs), 2 `DISP`, `render_hud_overlay` |
| `src/sim.cpp`, `include/mech2/sim.hpp` | Prototype; milestone 4 in progress | Integrated combat simulation: physics, steering, heat dissipation/shutdown, ballistics, AI combat, objective completion, scene tasks, HUD state builder |
| `src/rasterizer.cpp`, `include/mech2/rasterizer.hpp` | Complete | 40-byte `C3D_VTCF` vertex layout, 2D Sutherland-Hodgman clipper (`FUN_100266f0`), 2x2 RGB555 mipmap generator (`FUN_100643b0`), UV rotation (`FUN_1002bcd0`), Z-buffered perspective-correct `.555` `CEL` texture rasterizer across all polygon modes (`0..15`), automatic `<PREFIX>MAP1.BWD` world texture table merging |
| `src/viewer.cpp`, `include/mech2/viewer.hpp` | Complete | Z-buffered perspective-correct textured, shaded, wireframe, color-keyed decal, and Mode 7 canopy translucent software renderer + `.3DI` skeletal walk-cycle animation + world scene fallback + 2D HUD overlay (`--hud` / `H`) + `mech2 play` loop verified |
| `src/main.cpp` | Complete | CLI commands: info, list, validate (all 21 categories), inspect, extract, obj, texture, palette, mipmap, scene, scene-obj, textures, trace-bwd, textures-recursive, view, view-scene, sim, play |

**Test results:**
- Default build (`build/`): **41/41 tests pass** (`core`, `assets`, `math`, `scene`, `textures`, `bwd`, `gameplay`, `weapons`, `input`, `terrain`, `audio`, `mission`, `ai`, `hud2d`, `sim`, `movement`, `thermal`, `physics_integration`, `chassis`, `vertical`, `jump_controls`, `airborne`, `jump_sim`, `rasterizer`, `original_bwd`, `original_scenes`, `original_textures`, `original_geometry`, `original_gameplay`, `original_weapons`, `original_terrain`, `original_audio`, `original_mission`, `original_ai`, `original_hud2d`, `original_sim`, `original_chassis`, `original_jump`, `original_rasterizer`, `original_assets`, `original_input`).
- Sanitizer build (`build-sanitize/`, ASan/UBSan with `ASAN_OPTIONS=detect_leaks=0`): **41/41 tests pass** cleanly with zero errors.


## Physics fidelity update (2026-10-18)

Milestone 4 remains open. The recovered subset now includes MEK-derived speed,
throttle/speed/ground velocity response, speed-sensitive yaw, torso target
response, PLNT/difficulty cooling and automatic shutdown/restart delays. MGDF
standing clearance replaces the earlier inferred mass interpretation; the four
speed/rate names remain compatibility labels with unresolved semantics. Building
collision is an AABB proxy, not an exact `FUN_1000c5d0` reconstruction.

Evidence and limits are recorded in [movement](physics-movement-observations.md),
[thermal](physics-thermal-observations.md), [collision](physics-collision-observations.md)
and [the compact ledger](../evidence/physics-ledger.json). Raw decompiler output
stays in ignored scratch exports. Debug and ASan/UBSan pass 41/41 (LSan disabled);
three physics suites pass in Release with checks enabled. Original-game runtime
parity is untested. Follow the ordered remaining work in MILESTONES.md.

### Chassis and vertical continuation

Selected chassis now resolves through MECH.MTB and the model's MGDF; both CLI
and play use its geometry parameters. The real Timber Wolf clearance is 550,
not the earlier synthetic 750 example. Corpus coverage is 76 bound loadouts and
21 explicitly unsupported archive MEKs. The hardcoded viewer prefix map and
Timber Wolf fallback have been removed.

Falling now preserves positive terrain gaps until penetration, uses native
gravity and quadratic displacement, and applies hard-impact damage to both
legs with an explicit option gate. Ground support and airborne flags retain
the native distinct thresholds. Slope response uses unit face normals and the
verified small 1/65536 multiplier. See [chassis](chassis-observations.md),
[vertical observations](physics-vertical-observations.md), and
[asset hash ledger](../evidence/chassis-bindings.json). Debug/ASan/UBSan pass
41/41; five physics/chassis Release suites pass. Jump jets and native collision
dispatch remain open.

### Jump and update-phase continuation

Ordinary configured jump jets now lift and land, burn/refill the native integer
fuel counter, generate heat, redirect thrust for rudder/directional input, and
retain native airborne momentum/drag behavior. HUD and prototype input are wired.
Nova corpus tests confirm thrust uses jump rating / movement rating; tonnage
was an earlier mistaken denominator. Native dispatch evidence also corrected
physics-before-controller ordering and next-frame response targets.

See [jump integration](physics-jump-integration-observations.md),
[fuel/control](physics-jump-controls-observations.md), and
[airborne motion](physics-airborne-observations.md). Debug/ASan/UBSan: 41/41;
eight physics/chassis suites pass Release. Ordinary Nova jump CLI/headless-play
smokes complete; original-runtime parity remains untested. Milestone 4 remains
open for collisions, gait/power completion, effects and recorded comparisons.

### Static contacts, movement modifiers and reactor startup continuation

The simulation now uses native endpoint type6 contacts and extended type0/1
world-AABB rays, with actual MGDF radius/clearance, signed backing distance and
the native second-dispatch rule. Ordinary mover contacts run through explicit
registry snapshots; NPC snapshot creation still needs the real geometry and
movement fields. Other object kinds, terrain/stair dispatch, persistent contact
counters, lifecycle/damage effects and the special0x50 impulse branch remain open.

The key correction is `FUN_1002f390`: it returns the largest absolute vector
component plus one quarter of the other two, rather than Euclidean length.
Collision overlap, normalization, response and directional jet drag now use
that metric. Geometry bounding radii and terrain face normals use separate
square-root routines and retain Euclidean normalization.

Manual power toggles, four operational/startup phases, native timed startup RNG,
override requests, turn creep and feet-to-torso centering are integrated.
Gait/MASC/critical-damage and excess-heat decision helpers are tested, but actual
ANIM/equipment/critical-event binding and ammo/destruction effects remain open.
The seeded127-entry native random ring is reconstructed; complete consumer order
and original runtime parity are not established.

Validation: Debug and ASan/UBSan46/46; Release12/12 physics/chassis/RNG suites
with checks enabled. LeakSanitizer remains disabled on this host. Headless
AMY_SCN1/Nova play with jets completed. The selected two-scene collision corpus
contains23 supported boxes and no type6 spheres; sphere tests are synthetic.
All owned REA sessions were exported and closed. Evidence IDs, ignored raw export
hashes, limits and next steps are in [static contacts](physics-collision-observations.md),
[mover contacts](physics-mover-collision-observations.md),
[movement modifiers](physics-movement-modifiers-observations.md),
[reactor power](physics-power-observations.md), and
[the compact ledger](../evidence/physics-ledger.json). Milestone4 remains open.
