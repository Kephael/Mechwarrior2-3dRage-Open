# Milestones

Workspace: `/home/casey/research/mech2`. Goal: reconstruct MechWarrior 2 (ATI 3D Rage
edition) in modern C++20 from the shipped binaries (`MW2.DLL`, `MW2.PRJ`) using REA/Ghidra.
Verified binary findings, evidence locations and per-component validation live in
[docs/established-findings.md](docs/established-findings.md) (formerly `HANDOFF.md`).

**Status:** 46/46 tests pass in the default and ASan/UBSan builds. A complete playable game
loop does **not** exist yet. `mech2 play` is a prototype: one mech, a world, and basic combat.

**Ground rules (apply to every milestone)**
- Strict C++20, `-Wall -Wextra -Wpedantic`, zero warnings, sanitizer-clean.
- Never commit `.bin`/`.cue`, `extracted/`, `scratch/`, `docs/images/`, or raw
  disassembly/decompiler dumps. Commit only clean-room source, headers, tests, tools, docs
  and hash ledgers. Tests that need game assets must skip or be gated when `extracted/` is absent.
- Record Ghidra addresses for every reconstructed routine in the matching `docs/*-observations.md`.
- Prefer decompiled constants over invented ones.

## Completed

| # | Milestone | Outcome |
| --- | --- | --- |
| 0 | Archive and asset decoding | All 21 `MW2.PRJ` categories (10,896 resources), WTB/CEL/PAL, BWD containers, textures |
| 0 | Gameplay data | `.MEK` loadouts (97), 31-weapon catalog, input maps (161 commands), environment chunks, audio (411 SNDS, 26 MUS), mission chunks, AI tables and `TSK` parsing, 2D HUD resources |
| 0 | Combat simulation prototype | Physics, heat, ballistics, objectives, AI units, HUD state |
| 1 | Software rasterizer | Z-buffered perspective-correct textured polygons, all polygon modes, clipper, mipmaps |
| 1 | World scene assembly and animation | Recursive `INCL/GPS/BLK/BLKX/...` assembly, `.3DI` pose evaluator, walk cycle |
| 2 | Terrain and buildings | Quadtree terrain height clamp and raycast (`type == 5`), `GT` destructible structures with rubble swap, building push-out, `PTBL`/`FTBL` decoding |
| 3 | Scene tasks and path following | Driven `TSK` types 0-5 in live scene, `PTBL` path follower (`oneshot`/`loop`/`repeat`, `rotate`/`norotate`), live scene object world transform propagation |

## Remaining

Ordered roughly by dependency. Each milestone should finish with tests, docs, and a commit.

### 4. Fidelity pass on mech physics

**In progress (2026-10-18):** MEK-derived speed, 181 Hz time conversion,
control responses, grounded motion, temperature/difficulty cooling and delayed
automatic power transitions are integrated. Selected-chassis MGDF binding now
supplies clearance/radius/twist to CLI and play; the viewer uses the same model
selection. Falling, support/airborne states, leg landing damage, slope correction and
ordinary jump jets/fuel/heat/directional flight are integrated with regressions.
Physics now precedes fuel/control/heat updates, matching native dispatch.
Jet thrust uses jump rating divided by movement rating, not tonnage. All 76 table-listed
loadouts resolve; 21 unlisted archive loadouts report explicit errors. Timber
Wolf clearance is 550 (the earlier 750 example was synthetic). Debug and
ASan/UBSan: 46/46; Release results are tracked in the validation ledger. Original-game runtime parity is
untested. Evidence, equations and limitations:
[chassis](docs/chassis-observations.md),
[movement](docs/physics-movement-observations.md),
[thermal](docs/physics-thermal-observations.md),
[vertical/slope/landing](docs/physics-vertical-observations.md),
[collision](docs/physics-collision-observations.md), and
[evidence ledger](evidence/physics-ledger.json).

Continuation: native type6 endpoint spheres and type0/1 extended box rays now
replace those movement proxies. Mover contact is integrated through explicit
registry snapshots; the prototype AI does not yet generate them. The native
approximate vector metric corrects diagonal collision and directional jet drag.
Manual power toggles, timed startup, native RNG, turn creep and feet-to-torso
centering are integrated. Gait/MASC/critical-damage modifiers and excess-heat
decisions have tested helpers; their remaining runtime bindings are not complete.
See [mover contacts](docs/physics-mover-collision-observations.md),
[movement modifiers](docs/physics-movement-modifiers-observations.md), and
[power/startup](docs/physics-power-observations.md).

Next steps, in order:
1. Complete terrain/stair dispatch, other collision kinds/non-AABB footprints,
   collision counters/damage/effects and the 0x50 impulse branch. Populate native
   mover snapshots from actual NPC chassis/movement state. Type0/1 box and type6
   sphere responses are reconstructed; native missing-surface behavior is open.
2. Bind ANIM phase timing to gait/MASC response gates and actual component-critical
   events to damage modifiers. Wire first-eligible ammo explosion/destruction
   side effects (`FUN_10016220`, `FUN_10016690`); excess-heat decisions, manual
   startup/override and leg/torso centering are already implemented. Complete
   warning/audio/terminal lifecycle and shared RNG consumer ordering.
3. Complete jet/landing effects/audio and special-equipment/disabled/remote
   mover gates; the ordinary active-player jump path is integrated. Phase and
   jump evidence: [integration](docs/physics-jump-integration-observations.md),
   [fuel/control](docs/physics-jump-controls-observations.md),
   [airborne motion](docs/physics-airborne-observations.md).
4. Extend chassis selection beyond MECH.MTB and validate terrain-normal
   equivalence; compare original-game input/output recordings. Slope and jump
   regressions now exist, but milestone 4 remains open for the above fidelity work.

Original milestone scope:
- Replace remaining placeholder constants with decompiled values: acceleration, turn and twist rates, heat-sink rates, bounce damping. (Mover collision radius already completed: real `MGDF` `collision_radius` via `FUN_1003de10` / `FUN_1000c5d0` e.g. 545 for Timber Wolf).
- Slope handling from ground normals, falling damage, jump jets and fuel, leg/torso interaction.
- Mech-vs-mech and mech-vs-object collision (the `FUN_1000c5d0` family beyond buildings); non-AABB footprints.
- Exit: documented constants with Ghidra addresses; regression tests on slopes and jumps.

### 5. Combat fidelity
- Weapon behavior beyond the catalog: missile guidance and spread, ballistic burst, beam duration, projectile visuals.
- Line-of-sight and targeting using `TerrainCollider::raycast`; target lock and range logic.
- Location-based damage, ammo explosions, heat damage, limb loss affecting movement and weapons, `BTHG`/`XPLO` effect spawning.
- AI execution of `.AIT` state tables (conditions and transitions) using terrain, LOS and `PTBL` paths.
- Exit: scripted engagements in a corpus mission behave per decompiled rules.

### 6. Cockpit and rendering integration
- First-person camera, canopy and cockpit overlay (`CPIT`), HUD, radar and MFDs positioned from `XYC` tables.
- Sky and horizon (`HRZM`), fog from `PLNT`/`CLIM`, lighting from `LITE`/`LTBL`, weather particles.
- Performance work on the software rasterizer (culling, spans, multithreading); optional modern GPU backend.
- Exit: a cockpit-view screenshot of a mission start matches the reference layout.

### 7. Input and audio runtime
- Wire `GAMEKEY.MAP` chords and `INPUT.MAP` analog axes into the play loop (keyboard, mouse, gamepad).
- Runtime audio: SFX through `SoundManager`, positional `TSK` type 4 emitters, music from the 26 CD-DA tracks (user-supplied audio, never committed).
- Exit: full control scheme works in `mech2 play` with sound.

### 8. Mission flow
- `OBJL`/`INIT`/`SDSC`/`PDSC` end-to-end: briefing, spawn groups, triggers, timers, success/failure and debrief.
- Navpoint progression and mission scripting hooks in `BWD` chunks not yet interpreted.
- Exit: Amy and Proving Grounds missions playable start to finish.

### 9. Shell, mech lab and campaign
- Reverse `MW2SHELL.DLL` and `MECH2.EX_`: menus, mission selection, campaign structure, pilot/lance data.
- Mech lab: chassis, armor and weapon selection from `.MEK`/`MTAB` data.
- Save/load and settings.
- Exit: boot-to-mission flow without developer CLI commands.

### 10. Multiplayer (stretch)
- Reverse the DirectPlay (`DPLAY`) session and state-sync logic; reimplement over a modern transport.

### 11. Packaging and quality
- Cross-platform builds (Linux/macOS/Windows), CI with ASan/UBSan, asset-optional test gating.
- User-supplied-asset loader flow so no licensed content ships in the repo.
- Release docs and a reproducible evidence ledger.

## Known gaps carried forward
- `FTBL` formations are decoded but not yet consumed by AI lance group placement.
- Mech-vs-mech and dynamic mover-vs-mover collision (beyond static building push-out).
- The `GT` hit-point offset (+16) was confirmed from corpus dumps. The other `GT` fields (offsets +18..+23, name strings at +24) are undecoded.
- NPC mechs are not skeletally animated in `mech2 play`.
- The inspection viewer is not the original ATI3DCIF hardware renderer.
