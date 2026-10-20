> Current focus: Milestone 6. The native cockpit passes are reconstructed: instruments,
> gauges, damage/target MFDs with damage static, mission objectives, forward HUD, the
> config `+9` radar with its map layout and panel transitions, textured sky/ground,
> the day-clock palette fade with night vision, and player/NPC gait clocks. Open:
> instrument 16 (multiplayer), the damaged-map glitch and the original-game comparison. Current
> validation is 66/66 in the default and sanitizer suites. The original-game frame
> comparison remains blocked.

# Milestone 6 handoff — native evidence audit, 2026-10-19

Milestone 6 remains in progress. The incoming handoff's “all findings verified”
and Milestone 5's “100% complete” statements were incorrect. The archived input
is retained locally at `scratch/incoming-milestone-handoff.md`; do not treat its
formulas, function labels or proposed tests as native evidence.

## Implemented and independently checked

- First-person `mech2 play` renders actual mission/world meshes from the chosen
  chassis EYEO node. Recursive BWD loading supplies environment, GPS placements,
  materials and PALG. The player mesh subtree is excluded, while bound NPC meshes
  retain their original geometry. Framebuffer and SDL streaming texture are reused.
- `CockpitCamera` follows native mode-0 pitch sign, inverse Euler basis, integer
  viewport centers, normalized focal clamp, vertical pixel scale and near-plane
  construction. Original sign-bit backface rejection fixed the black world view.
- Native directional/positional vertex lighting and RGB555 texture-average
  sky/ground colors replace invented lighting and PLNT color interpretations.
- Original CPIT/XYC/font resources and actual chassis damage SHP are loaded.
  Paperdoll damage uses native zone mapping and palette quantization.
- Milestone 5 was audited and corrected: full original-byte catalog comparison,
  native tick cadence, units, gravity/lifetime fields, correlated missile spread,
  delayed guidance acceleration, POFO mounts and native leg damage consequences.

## Evidence and validation

- [Rendering observations](docs/cockpit-rendering-observations.md) and
  [rendering ledger](evidence/rendering-ledger.json).
- [Combat observations](docs/combat-fidelity-observations.md) and
  [combat ledger](evidence/combat-ledger.json).
- Raw REA/Ghidra exports remain ignored at `scratch/rea-rendering-audit.json`
  and `scratch/rea-combat-audit-session.json`; committed ledgers pin their hashes
  and individual query IDs. No original assets or decompiler text are committed.
- Controlled original machine-code replay: 875 passing cases against
  `1002f390`, `1000c5d0`, `1002e150` and `1002e820`. Includes 281 Euler and
  30 perspective cases (odd viewport sizes and zoom clamps). Manifest:
  `scratch/native-physics-rendering-replay.json`. This does not run the DLL
  initializer, imports, game loop or original renderer.
- Full default and ASan/UBSan suites pass 66/66; current results and source hashes are in
  [validation-status.json](evidence/validation-status.json).
- ASan with leak checking must run outside the sandbox: LeakSanitizer fails
  under sandbox ptrace restrictions. An earlier escalated host run passed all 56 tests then registered.
- Reconstruction screenshot: `scratch/milestone6-reviewed.bmp` and PNG preview.
  It is a reconstruction artifact, not an original-game reference frame.

## Milestone 6 cockpit pass (2026-10-19)

- `native_hud.hpp/.cpp` (instruments, gauges, MFDs, forward HUD, radar) is drawn by
  `cockpit.cpp` through `NativeHudCanvas` with the original SHP/FONT resources and
  the world palette. The XYC canopy blit was removed: `MW2.DLL` never uses XYC.
- `render_sky_and_horizon` draws the native ground/sky/backdrop quads from
  `SKYGND.PAR`. `NativeDayClock`/`NativePaletteFade` run the PALG fade in `mech2 play`.
- `NativeGaitRuntime` schedules every enabled TSK:3 track; the player's aim and
  muzzle joints use those deltas.
- Evidence: [cockpit observations](docs/cockpit-rendering-observations.md),
  [terrain observations](docs/terrain-observations.md), [gait
  observations](docs/physics-gait-runtime-observations.md) and the M6 export pinned in
  [rendering-ledger.json](evidence/rendering-ledger.json).

## Acceptance work remaining

1. Original-game mission-start layout comparison. The extracted target imports
   ATI3DCIF, which is absent in the supplied files and current Wine libraries.
   No successful original-game mission capture exists in this workspace.
2. Known reconstruction gaps, listed in the observations: the radar map layout
   and panel animation, instrument damage static, the HRZM gouraud band, night
   vision, mission objectives/multiplayer instruments, and untraced mech name and
   designation strings. The radar terrain uses a perspective approximation of
   the orthographic camera.
3. NPC gait runtimes are not bound; NPC joints keep the phase-0 pose.

Use `MILESTONES.md` as the acceptance checklist. Do not mark completion solely
because a compilation, synthetic test or reconstruction screenshot succeeds.

## Reproduction

```sh
cmake --build build -j4
ctest --test-dir build --output-on-failure -j4
cmake --build build-sanitize -j4
ctest --test-dir build-sanitize --output-on-failure -j4
./build/mech2 play extracted/MW2.PRJ AMY_SCN1.BWD TBR00STD.MEK --ticks 0 --screenshot scratch/cockpit-next.bmp
python3 tools/compare_native_physics.py extracted/MW2.DLL --output scratch/native-world-ray-replay.json
```

The native probe requires a host permitting 32-bit ELF execution. Build commands,
identity checks and execution boundaries are in `tools/compare_native_physics.py`.
Interactive F1/F2 select cockpit border/full-screen HUD; existing torso keys remain
unchanged. Full original GAMEKEY/INPUT runtime binding belongs to milestone 7.
