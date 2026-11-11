# MechWarrior 2 ATI reconstruction

Binary-driven reverse engineering and modern C++20 reconstruction of the
supplied MechWarrior 2 ATI 3D Rage edition.

**See [MILESTONES.md](MILESTONES.md)** for completed and remaining milestones, and
[docs/established-findings.md](docs/established-findings.md) for verified findings, evidence
manifests, and architecture documentation.

## Current status

- **Validation results are recorded in [the validation ledger](evidence/validation-status.json)** in both standard build and ASan/UBSan sanitizer build (`-Wall -Wextra -Wpedantic`).
- **Complete 21 / 21 `MW2.PRJ` Archive Coverage (`10,896` resources)**:
  - Decodes and validates every category in `extracted/MW2.PRJ`: `POLY` (6,574 WTBO meshes), `BWD` (1,672 world containers), `CEL` (1,404 `.555` textures), `SNDS` (411 `SFLX`/`RIFF` WAVE audio clips), `SHP` (297 VFX `"1.10"` RLE sprite tables / 385 shapes), `PAL` (161 `.COL` 6-bit palettes), `MEK` (97 mech loadouts), `MGEO` (55 mech physics definitions), `NTXT` (51 `.TXT` lists), `ANIM` (38 `.3DI` skeletal tracks), `TEXT` (34 ciphered `.XXT` strings), `MUS` (26 CD-DA cues), `HUD` (20 15-zone paperdoll diagrams), `XYC` (20 HUD bitmaps & RLE monitor frames), `TABL` (17 resource lookup directories), `AIT` (9 AI decision tables), `FONT` (3 VFX `"1.\0\0"` proportional bitmap fonts), `LUMA` (3 `16x256` shade tables), `DISP` (2 embedded `MZ` DLLs), `CPIT` (1 cockpit layout), and `MTAB` (`MECH.MTB` 17-chassis table).
- **Scene Hierarchy & Bitmap Animation**:
  - Assembles parent-child transform graphs, LOD representations, and scales across mechs and aircraft (`TIMBRWLF`, `AIRCRF1A`).
  - 512-group / 512-binding state machine with tick wrapping, frame advance, and mode-2 loop stopping.
  - Cycle-detected recursive BWD inclusion across 1,682 corpus roots with loose-file fallback.
- **3D Polygon Rasterization & ATI3DCIF Pipeline**:
  - Reconstructs the 40-byte `C3D_VTCF` vertex layout (`0x100e5180`), 2D Sutherland-Hodgman viewport clipper (`FUN_100266f0` / `FUN_10064eb0`), 2x2 RGB555 hardware mipmap generator (`FUN_100643b0`), canopy UV rotation (`FUN_1002bcd0`), and per-polygon material dispatcher (`FUN_10026b30` / `FUN_1002bd20`).
  - Deterministic Z-buffered software triangle rasterizer (`SoftwareFramebuffer`) with perspective-correct $1/z, u/z, v/z$ interpolation, `.555` `CEL` texture sampling (`SPCAMO39.555`, `L1WOLFCL.555`, `V1DGNHOL.555`, `SPSKY004.555`, etc.), Mode 6/10 1-bit color-key transparency, opaque Mode 7 (the canopy's sky reflection), and Gouraud lighting.
- **AI Decision Tables, BWD Scene Tasks, & 3D Combat Hit Detection**:
  - Decodes all 9 `.AIT` tables and runs mission-bound native predicate/action dispatch, lance orders, formations, maneuvers and obstacle avoidance; see [AI observations](docs/ai-mission-observations.md). Synthetic unbound units retain a prototype fallback.
  - Parses and executes all 1,099 `TSK` scene task chunks across all 6 task types (`EulerRotation`, `RepresentationCycling`, `CircularOrbitSweep`, `KeyframeAnimation`, `PositionalSound`, `SplinePathFollower` from `0x1018e928`).
  - 3D Ray-AABB slab intersection (`FUN_1000da80`), 11-zone armor / 8-zone internal structure damage overflow (`MechHealthState`), and autonomous NPC combat (`AiManager`).
- **2D Cockpit, HUD Overlay, VFX Shapes, & Fonts**:
  - Decodes Miles VFX `"1.10"` RLE sprites (`FUN_1005f8f1`) and `"1.\0\0"` proportional bitmap fonts (`FUN_1006137f`).
  - Software 2D HUD overlay compositor (`render_hud_overlay`) drawing the reticle, compass/torso-twist bar, speed/throttle/heat/jump-jet gauges, 15-zone color-coded BattleTech paperdoll damage diagram, weapon status list, and mission banner.
- **Weapons, Input, Terrain, Audio, Mission, & Simulation**:
  - Master 31-weapon catalog (`0x1018e9b8`), 97 `.MEK` loadouts, 161 input commands (`0x1018bed0`), `GAMEKEY.MAP` & `INPUT.MAP`, 55-world terrain environment (`PLNT`, `CLIM`, `LITE`, `HRZM`, `VIEW`, `LTBL`), 411 `SNDS` mixer & WAV exporter, BWD `OBJL` part damage locations, and integrated `Simulation` loop.
- **Inspection & Playable Frontend**: SDL2 software renderer supporting Z-buffered perspective-correct `.555` `CEL` texture mapping, camera-space directional lighting, wireframe overlay, live 2D HUD overlay, and SDL2 audio callback (`--mode 1`, `--mode 2`, `--wireframe`, `--hud`, `--screenshot`, `mech2 play`).
  - Vulkan play renderer: interactive `mech2 play` draws on the GPU with shaders that reproduce the software rasteriser per pixel (`--renderer`, [GPU renderer](docs/viewer.md#gpu-renderer)).
  - Modern keyboard and mouse controls after MechWarrior 5: Clans (WASD throttle and turning, a captured mouse on the torso, mouse-button weapon groups), translated into the original's inputs ([modern controls](docs/viewer.md#modern-controls)).

Milestone 4's reconstructed physics is integrated. The milestone 5/6 audit found
incorrect field meanings and unsupported fidelity claims in the earlier handoffs.
Combat now uses recovered world units, native tick scheduling, catalog fields and
guidance equations. First-person play uses the chassis eye node, world geometry,
original HUD resources and recovered camera projection. Mission-bound native AI, lock and order/radio report queues are integrated.
Scripted playthroughs of 42 missions are held to the original's order times, and port frames
have been compared with the original's in twelve
([gameplay comparison](docs/gameplay-comparison.md)); the other worlds, multiplayer and real ATI
hardware have not been compared, and passing unit tests does not establish full-game parity. See the [combat audit](docs/combat-fidelity-observations.md)
and [rendering audit](docs/cockpit-rendering-observations.md).

## Build and run

```sh
# Configure and build
cmake -B build -G Ninja
cmake --build build

# Run all test suites (asset checks are gated on user-supplied files)
ctest --test-dir build --output-on-failure

# Release build for playing. The play window draws through Vulkan when a GPU supports it:
# a frame costs about 4 ms in Release (18 ms in Debug) and play paces itself to 60 frames a
# second. --renderer software draws on the CPU at 30-45 frames a second in Release and 8-10
# in Debug. Test programs keep assert() live in either build.
cmake -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-release
ctest --test-dir build-release --output-on-failure
./build-release/mech2 shell extracted --save scratch/save
# Modern resolutions: Options > Combat Variables > RESOLUTION and DISPLAY in the shell, Esc >
# Graphics in a mission, or --resolution 1920x1080 / 3840x2160 and --fullscreen on play and
# sim-main (docs/viewer.md).
# Modern keyboard and mouse controls: Options > Combat Variables > CONTROLS (MODERN by default)
# or Esc > Controls in a mission, or --controls modern on play; Options > Modern Controls edits
# the mouse options and the bindings, kept in the save directory's MECH2CTL.CFG.

# A start that finds the game files itself (what the Windows and macOS packages use): the
# folder named once, MECH2_GAME_DIR, or ~/.local/share/mech2/game; saves in ~/.local/share/mech2/save.
./build-release/mech2 run extracted

# Build and test with AddressSanitizer and UndefinedBehaviorSanitizer
cmake -B build-sanitize -G Ninja -DMECH2_SANITIZERS=ON
cmake --build build-sanitize
ASAN_OPTIONS=detect_leaks=0 ctest --test-dir build-sanitize --output-on-failure
```

## Tools CLI

```sh
# Archive inventory and full 21-category validation
./build/mech2 info extracted/MW2.PRJ
./build/mech2 validate extracted/MW2.PRJ

# Combat simulation harness with optional 2D HUD PPM snapshot
./build/mech2 sim extracted/MW2.PRJ PROVPLT1.BWD TBR00STD.MEK --ticks 60 --fire --hud-ppm hud.ppm

# Textured 3D scene viewer with 2D HUD overlay and screenshot export
./build/mech2 view-scene extracted/MW2.PRJ TIMBRWLF.BWD --hud --screenshot timbrwlf_hud.bmp --mode 1
./build/mech2 play extracted/MW2.PRJ AMY_SCN1.BWD TBR00STD.MEK --ticks 0 --screenshot play_hud.bmp

# Export Wavefront OBJ with normals and UVs
./build/mech2 scene-obj extracted/MW2.PRJ TIMBRWLF.BWD timberwolf.obj

# Trace recursive BWD inclusion
./build/mech2 trace-bwd extracted/MW2.PRJ TIMBRWLF.BWD --summary
```

## Documentation and evidence

- [Milestones](MILESTONES.md)
- [Packaging for Windows and macOS](docs/packaging.md)
- [Established Findings & Architecture Summary](docs/established-findings.md)
- [Evidence Index](evidence/index.json) (212 retained REA/Ghidra records across 7 bundles)
- [3D Polygon Rasterization and ATI3DCIF Pipeline Observations](docs/rasterizer-observations.md)
- [AI, Scene Tasks, and 3D Combat Observations](docs/ai-observations.md)
- [2D HUD, VFX Shapes, Fonts, and Resource Table Observations](docs/hud2d-observations.md)
- [Sound and Audio Observations](docs/audio-observations.md)
- [Mission Objectives and Triggers](docs/mission-observations.md)
- [Weapon and Firing Observations](docs/weapon-observations.md)
- [Input and Control Observations](docs/input-observations.md)
- [Terrain and Environment Observations](docs/terrain-observations.md)
- [Gameplay, Animation, Cockpit and Mission Observations](docs/gameplay-observations.md)
- [Material, Texture and Lighting Observations](docs/material-observations.md)
- [Scene Assembly Observations](docs/scene-observations.md)
- [Texture Table Observations](docs/texture-table-observations.md)
- [Viewer Guide and Controls](docs/viewer.md)
- [Asset Formats](docs/asset-format-observations.md)
- [Binary Inventory](docs/binary-inventory.md)
- [Transforms and Matrix Math](docs/transform-observations.md)
- [World Byte Observations](docs/world-byte-observations.md)


Jump harness example: `./build/mech2 sim extracted/MW2.PRJ PROVPLT1.BWD
NVA00STD.MEK --ticks 60 --jumpjets`. Interactive play uses J for vertical jets
and the original Insert/PageUp/Home/End directional jet keys. Weapon and inspect
controls use the original defaults: Space fires the selected weapon, Enter cycles
it, NumLock and keypad `/` and `*` fire groups 1–3, `;` fires the current group,
`'` selects the next group, `\` toggles group fire, Shift+1–3 assigns the selected
weapon to a group, and `i` (INSPECT_TARGET) designates. Under the classic controls every key
comes from GAMEKEY.MAP and INPUT.MAP through the native poller
([input](docs/input-observations.md)); the modern controls are described in the
[viewer guide](docs/viewer.md#modern-controls).
