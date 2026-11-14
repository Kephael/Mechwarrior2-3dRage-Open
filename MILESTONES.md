# Milestones

Workspace: `/home/casey/research/mech2`. Goal: reconstruct MechWarrior 2 (ATI 3D Rage
edition) in modern C++20 from the shipped binaries (`MW2.DLL`, `MW2.PRJ`) using REA/Ghidra.
Verified binary findings, evidence locations and per-component validation live in
[docs/established-findings.md](docs/established-findings.md) (formerly `HANDOFF.md`).

**Status:** Milestones 0–9 are complete within their reconstruction scope; 10 and 11 remain.
Completion rests on binary evidence and automated tests. Manual, hands-on verification
and side-by-side comparison with the original game are not completion requirements.
M6 includes the native world queue, LOD/model selection, cockpit/MFD integration,
projectile/effect geometry, cameras, overlays and live menu callbacks. Validation is
recorded in [validation-status.json](evidence/validation-status.json). Original ATI hardware is
unavailable; hardware pixel equivalence and synchronized original combat comparison
remain unverified and are not milestone completion gates.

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
| 4 | Fidelity pass on mech physics | MEK-derived speed, 181 Hz timing, grounded/slope motion, jump jets/fuel/heat, terrain/stair dispatch, polygon collision kinds (0, 1, 2, 3, 5, 6, 7), non-AABB footprints, 3DI gait master tracks, 8-zone critical damage runtime, equipment degradation, ammo explosions, NPC mover peer collision snapshots, collision damage scaling, camera impulses, landing effects (51/51 tests pass). |
| 5 | Combat fidelity | Complete native combat, AIT/maneuvers, mission orders, targeting, weapons and damage reconstruction; original combat comparison unverified. |
| 6 | Cockpit and rendering integration | Complete native world queue, model/mesh LOD, cockpit/MFDs, effects, camera/menu integration and sound delivery; ATI hardware pixel equivalence unverified. |
| 7 | Input and audio runtime | INPUT.MAP/GAMEKEY.MAP through the native poller (keyboard, mouse, SDL gamepads), native SFX/voice/emitters, CD music, WAIL capture comparison. |
| 8 | Mission flow | Mission end and CTRL-Q exit, HUD message bars, drop-point spawning, mission results, every single-player mission loading; Amy and Proving Grounds played to success by the scripted pilot. |
| 9 | Shell, mech lab and campaign | MW2SHELL.DLL screens, career, mech lab, Trials, training, archive, sound and music, options and Cockpit Controls; MECH2.EXE's shell → SimMain → shell loop in `mech2 shell`. |

## Completed milestone details

### 5. Combat fidelity — complete
Every combat routine identified for this milestone is reconstructed from the original DLL
and recorded in [combat observations](docs/combat-fidelity-observations.md), [AI and
mission observations](docs/ai-mission-observations.md) and
[message observations](docs/cockpit-messages-observations.md):
- Catalog (all 31 records, plus `+0x10`, `+0x14`, `+0x38` against DLL bytes), 181 Hz
  scheduling, per-shot heat/ammo, held-fire repeat, guidance and correlated spread.
- Player triggers (`FUN_10040ff0`, chain/group fire, groups, cycling), the GAMEKEY
  dispatcher's control bytes (`FUN_10036440`) and INPUT.MAP control bytes.
- Lock (`FUN_10041db0`), native player targeting (`FUN_1001a530`, `FUN_1001cfd0`) with
  sensor, mask, range, power-down and affiliation gates (GPS/GT/AFFL data).
- Firing geometry: aim node, convergence (`FUN_10042060`), mount-to-aim direction,
  BTHG projectile pools, 2r spawn step and emission age; the Flamer creates no projectile.
- World rays (`FUN_10010940`, point queries), posed mech-part spheres with OBJL damage
  locations, wreck variants, hit dispatch (`FUN_100427b0`), victim heat, GT damage,
  effect pools, debris, lights and splash damage.
- NPC attack state, MTBL orders, the AIT interpreter, all state handlers and maneuvers,
  evasion, rating, designation, lance radio and order/mission messages.

Carried forward, not M5 reconstruction gaps:
- Milestone 6: per-joint gait clocks for the player's and NPCs' muzzle/aim joints and
  NPC skeletal animation in `mech2 play` — done.
- Milestone 7: native voice/SFX/TSK emitters, CD-track playback and the native
  INPUT.MAP/GAMEKEY.MAP poller are integrated (complete).
- Outstanding: original-game combat comparison. The replacement ATI shim now runs
  the mission, with incomplete graphics and no synchronized combat recording.
  A 920-case controlled replay of selected original routines exists, but it is not a
  combat capture.

### 6. Cockpit and rendering integration — complete
- [x] First-person world view from the selected chassis `EYEO`, actual GPS spawn,
  original world/NPC geometry, original-unit positions and recursive mission materials.
- [x] Native Euler sign/order, viewport focal/aspect/near plane, face culling,
  polygon lighting, texture-derived sky/ground colors and actual chassis paperdoll.
- [x] CPIT placement and font integration; reused framebuffer/SDL texture,
  conservative bounds culling, sorted translucent pass and headless mission test.
- [x] Native cockpit instruments (`FUN_1001e3c0`/`FUN_1001e610`): CPIT/default panes scaled
  like `FUN_1001e330`, power-state callback sets, weapon rows in `FUN_1001df90` order,
  speed/heat/dH/dT/jets gauges, damage MFD modes (paperdoll, HTAL, rear/down views),
  target camera and text, compass/bearing/altitude/reticle/target brackets, and the
  config `+9` radar panels (layouts, zoom, blips). EGO/MON/TOPLINE/BOTMLINE XYC art is
  never used by `MW2.DLL` and is no longer drawn.
- [x] Native sky path (`FUN_10027930`): textured ground/sky/backdrop quads with
  `SKYGND.PAR` tiling and per-frame cloud scroll, plus the PALG day clock and
  Bresenham palette fade (`FUN_10008260`, `FUN_1002a970`, `FUN_1005eb30`).
- [x] Per-joint TSK:3 gait clocks (`FUN_1000e5b0`) for the player's aim/muzzle joints.
- [x] Radar map layout 4 and RADAR_MAP_TOGGLE (`FUN_10003c90`, `FUN_100030b0`):
  the layout state machine, map camera, `0x10003d40`/`0x10003d90`/`0x10003f70` hooks with
  the `FUN_100040d0` height ramp, and range/bearing labels. Power-state panel transitions
  (`FUN_10001700`/`FUN_100017e0`/`FUN_10001620`) for the radar and instruments 2/13.
  Mech node codes follow `FUN_10026160`; radar sounds use the native sound runtime.
- [x] Instrument damage levels (`FUN_1001e940`/`FUN_1001e5a0`) with flicker and static
  (`FUN_10011c80`, `FUN_100215d0`, `FUN_10002240`, MW2PIT `ANM2`). The shipped radar
  layouts disable the radar's static (animation index -1).
- [x] Damaged-map glitch `FUN_10004280`: the RNG(543) wait and duration and the
  random-elapsed reverse transition into layout 4's 543-tick rects (`FUN_10002ee0`,
  `FUN_100069f0`/`FUN_10006bc0`). The HUD is off for the glitch frame until
  `FUN_10004a20`, and `FUN_10063960(4)` (in-game menu overlay) suppresses the glitch.
  Overlay 4 is now ported and gates this path; the partial present is recorded but
  the host presents whole frames.
- [x] Exact radar geometry: the `FUN_10001000`/`LAB_100013a0` orthographic render for
  layouts 1/2 and the map. It has no clear and no depth test (painter's order), near/far
  planes and the `FUN_100014b0` blip projection. Also the
  integer edge and cone points (`FUN_100073e0`/`FUN_100075a0`, `FUN_100078f0`/
  `FUN_10007b20`, `FUN_100079f0`, `FUN_10007490`) with the `FUN_1002f090` table sine,
  the forward-HUD off-screen clamp, `DAT_101808e8` from `FUN_1001b1a0` and the
  `DAT_10182970 == 1` leave-voice gate. The external camera command is integrated with the native mode machine.
- [x] Radar/map draw queue. Geometry node words come from OBJ `+0x32`
  (`FUN_1003fcd0`/`FUN_100295f0`) into `SceneObject::node_word`, and the
  `FUN_1002b370` keys (deepest, average, minimum, +2^28) apply. Other ported pieces:
  - the `FUN_10001220` sphere cull and the hidden (0x1000) list;
  - whole-node entries expanded in place by `FUN_10029da0`;
  - the 3000-entry, 0xaf0 multi-vertex and 320 KiB arena limits (`FUN_10025af0`,
    `FUN_10025bb0`, `FUN_10025be0`);
  - the unstable `FUN_10029c20` quicksort.

  Textures under the orthographic camera follow `FUN_1002bd20`: w = +0x8c / depth for
  classes 5/9/0xb, and affine 6/0xa on radar/map calls. The main view keeps its previous
  texture behavior by request; its keyed-mode fidelity correction is deferred. The range ring is the pixel-exact
  `FUN_1006003a` midpoint ellipse. The main view now shares the native queue and
  painter ordering, including whole-node entries, unstable ties and allocation limits.
  Runtime GT, mover and effect activations retain list order. WTBO LOD follows
  `FUN_10029b30` and camera `+0xa0` (`FUN_1002e820`); mover REPR 0..4 follows
  `FUN_10026490` with native distance thresholds and destruction/cockpit overrides.
- [x] HRZM gouraud horizon band (`FUN_10064930`) and night vision (`FUN_100083b0`,
  PALG slots 12/16/17, polygon light color). The band is gated off by
  `FUN_10027930`'s own flag writes, so it is never drawn, and that gate is what is
  reproduced. Night vision is wired as INFRARED → day clock → palette fade and
  textured-polygon tint. The sound/queue side effects use the native runtime.
- [x] Mission objectives (instrument 15, `LAB_10017f40`, DISPLAY_OBJECTIVES) and target
  MFD strings (GPS/NAVP/GT names and designation contents, `FUN_10021110`).
- [x] Instrument 16 network text (`FUN_100181d0`), kills (`FUN_100186f0`), config `+10`
  and the `DAT_101791e8` paperdoll/static variant (`FUN_100023b0`). All three
  instruments/labels need `DAT_101842dc` (network session), so single player draws
  none of them.
- [x] Network game side behind `NativeNetSession` ([network audit](docs/network-observations.md)):
  - the `FUN_10035ed0` message editor (40-byte buffer, SHIFT row, CTRL-E/F, Enter/Esc,
    targets -3..7) with `FUN_100330e0` sends;
  - the `FUN_100360a0` death flow (tracking camera, regenerate prompt, SPACEBAR respawn
    through `FUN_100238a0`) and the SimMain "Waiting for remote players" gate;
  - ElectMaster/GO start (`FUN_10034b40`, `FUN_10034150`) and `FUN_10032700` dispatch;
  - the DA/WE/CO/GO/SN/SU/SS/CH packet layouts;
  - `FUN_10016690` kill counting and the `FUN_1000a6a0` free-for-all ranking.

  `mech2 play --network-loopback` runs it against a scripted loopback peer. Remote
  mech rendering and the WE/CO/SN effects are not ported.
- [x] NPC gait runtimes (`FUN_1000bb10` request, current-gait reverse, gate response)
  and skeletal animation of NPC world joints in `mech2 play`; tasks run head-first
  (`FUN_10008c10`) on the global list before physics, which is traced: GPS/REPR objects
  never enter the `FUN_10024c10` chunk table. Other traced pieces:
  - the request reads the physics-stage `+0x4c`;
  - airborne and jet thrust clear the running bit;
  - destroyed movers keep their tasks and request neutral;
  - footstep (0x103/ASND) and `FUN_1000bc50` transition sound requests are exposed;
  - map node codes come from `FUN_10026160`.
  - NPC controllers also run on zero-tick frames (`FUN_10018c00`).
  - Destroyed NPCs follow case 4: explosion 0x0d, `FUN_1001c1d0` smoke, and the
    `+0x10d & 2` stop at `+0x8c = now + 0x712`.
  - Class-4 movers (TANKA/TANKB/VEHICLEG GP class) copy the request into the current
    gait.
  - ASND -1 words resolve through SNDTABLE (`FUN_10025c20`).
  - Destroyed movers' world and collision parts swap to the variant-1 wreck
    (`FUN_100260a0`/`FUN_10026160`) on their variant-0 objects.
  Player case 4 shares the native explosion/smoke/deadline controller, including
  zero-tick frames. NPC AI also runs outside power state 2 before controls are
  neutralized; startup and arrival/self-destruction deadlines are connected.
  Sound playback is now integrated through the native runtime (M7).
- [x] Scripted camera keyframes and hit/landing impulses; all six registered overlays
  and 29 pages, lance formation/order callbacks, live systems and graphics settings,
  native abort/eject bookkeeping and native sound runtime. See
  [runtime integration](docs/runtime-integration-observations.md) and the
  [completion evidence](docs/m6-completion-observations.md).
- [x] Execute the original AMY mission through the replacement ATI3DCIF provider
  and retain frames plus target/shim identities; see [capture status](docs/original-capture.md).
- Hardware comparison: the requested ATI hardware is unavailable. Acceptance uses
  binary evidence, controlled component tests and the actual mission assets with
  headless rendering. This replaces the hardware-only exit criterion; hardware
  pixel equivalence and synchronized combat comparison are explicitly unverified.
- Validation: current clean normal and ASan/UBSan suites pass 71/71 with zero
  warnings and leak checking enabled. The historical 875-case replay covers
  matrix/projection and selected physics; it is not full-game parity.
- Evidence: [rendering audit](docs/cockpit-rendering-observations.md),
  [query ledger](evidence/rendering-ledger.json). The original mission runs with the
  replacement ATI shim; synchronized comparison and faithful rendering remain open.

## Milestones 7–9 details

### 7. Input and audio runtime — complete
- [x] `GAMEKEY.MAP` and `INPUT.MAP` drive `mech2 play` through the native poller
  (`NativeInput`, `FUN_10038c60`): INPUT.MAP plus the opened devices' `GIDDI\*.std`,
  scancode key bits with the extended remap, held/pulse bindings with `+`/`-` chords,
  analog descriptors with key acceleration, `_reset`/`_set`, absolute mouse axes,
  joystick devices fed from SDL game controllers, and the 64-entry key-word ring
  (commands fire on key release, one per poll) into the menu, the message prompt and
  `FUN_10036440`. The control record feeds throttle/reverse, rudder, absolute torso
  angles, weapons, jumpjets, inspect and the camera's look, zoom, glance, eyepoint and
  track values. See [input observations](docs/input-observations.md) sections 2.6-2.10.
- [x] Native runtime audio is integrated through `NativeSoundRuntime`: SFX, queued
  voice and positional TSK type 4 emitters. MUSI/MUS chooses user-supplied CD track
  WAVs through `NativeCdAudio`; assets are never committed. Headless
  `mech2 play --audio-wav` records the play loop's mix (one SimMain audio pass and
  0.05 s per tick) and names every sample started; on AMY_SCN1 the power-up (`MECTURX2`,
  `MECBSYRX`), the gait transition (`STOP2WLK`), footsteps (`MECFSMED`), jump jets
  (`MECJJRXX`) and NPC impacts (`MECWIMP2/4`) play (`tests/play_runtime_test.py`).
- [x] Original WAIL output is captured (the shim moves WAIL32's `waveOut` callbacks to
  their own thread; ALSA file sink, see [capture status](docs/original-capture.md)) and
  compared by matched filtering ([audio observations](docs/audio-observations.md) §6).
  Levels match. The comparison found and ported the mission power-up, the MISLTRCK
  and ENEMYFIR warnings and the jump-jet audio. The remaining differences are enemy
  combat choices, and the shell's briefing voice (`MW2SHELL.DLL`, milestone 9).
- [x] Exit: full control scheme works in `mech2 play` with sound (`play_runtime_test.py`).

### 8. Mission flow — complete
- [x] Mission end inside the simulation: `FUN_1000b1e0` raises `DAT_10184848` on the
  update after the player team's result (outside debug mode, once no message plays),
  and `FUN_100360a0` now runs every frame in single-player `mech2 play` and the headless
  harness: "Press CTRL-Q to exit..." after death or a mission result, CTRL-Q, and the
  0x71c-tick exit timer end the run. GAMEKEY commands reach the control record through
  `Simulation::dispatch_command` (`FUN_10036440`). AMY_SCN1 succeeds and exits once both
  stars are destroyed (`native_ai_test`); a stationary player's death exits headless
  (`play_runtime_test.py`).
- [x] HUD message bars (`FUN_10002b20`/`FUN_10002cf0`): the two `FUN_10002c00` slots draw
  at the top and bottom edges over shape `0x4f`, carrying the CTRL-Q prompts, chat and
  every text-only radio, order and mission report (`FUN_10030230`).
- [x] Spawning: units start at their team's drop navpoint in formation (`FUN_1000a1c0`,
  `FUN_10019190`, `FUN_10019280`), replacing the NAVP-slot heuristic. The shell's
  `userstar.bwd` (`MW2SHELL.DLL` `FUN_10001d73`) is generated for the player, so the
  34 UserStar missions load. Loose game-directory BWDs (the disc's `EN0xSTAR.BWD`)
  are read too, so Proving Grounds (`PROVSCN1`) loads and plays. Every single-player
  mission now loads (54 of 68; the rest are NetMech arenas needing session stars), after
  accepting WARHAWK's self-parented root and TURRETB's repeated REPR group.
- [x] Triggers are the MTBL order conditions (done above). `OBJL` is not an objective
  list (it gives mech parts their damage locations), and `INIT` is the day/night start.
- [x] Mission results: SimMain's exit writes `mw2msn.cfg` (`FUN_1000b3d0`), which the
  shell's debrief reads. `mech2 play --mission-results` writes it. The host loop that
  hands `mw2prm.cfg` to SimMain is documented in
  [mission observations](docs/mission-observations.md#host-loop-mech2exe).
- Briefing and debrief screens: `MW2SHELL.DLL` (milestone 9).
- [x] `FUN_10025140`: a NAVP inside a `BLK` takes the block's world matrix on x/z. It
  is the identity for every shipped mission (68 missions with navpoints, none inside a
  block).
- [x] Remaining simulation chunks: `SCRG` scrolling ground (`FUN_10011950`/`FUN_10011ad0`)
  and the `HTXT` unidentified-installation label. `ORDR`, `PDSC`, `SDSC` and `SUPS` are
  never read by `MW2.DLL` (shell data, milestone 9).
- [x] Scripted playthroughs: `mech2 play --ai-pilot` lets the native AI (`FUN_100121b0`)
  fly the player, and `--enemy-star` writes the shell's enemy lance. Amy (`AMY_SCN1`)
  and Proving Grounds (`PROVSCN1`, five sequential waves) play from power-up to the
  mission's own success exit (`tests/scripted_mission_test.py`, see
  [AI observations](docs/ai-mission-observations.md#scripted-playthroughs-port-harness-not-an-original-feature)).
  The pilot is a test harness, not an original feature.
- [x] Exit: Amy and Proving Grounds missions playable start to finish (`scripted_mission_test.py`).

### 9. Shell, mech lab and campaign — complete
- [x] Debrief scoring: SimMain's exit statistics (`MW2CAR.CFG`, `FUN_10044580`) are
  counted by the port's combat paths, and `MW2SHELL.DLL`'s honor computation
  (`FUN_1000dd8d`) is `native_debrief` / `mech2 debrief`. See
  [mission observations](docs/mission-observations.md#debrief-mw2shelldll-fun_1000dd8d).
- [x] Career: `MW2REG.CFG` pilot records, the two 16-mission campaign tables, ranks and
  the mission return (`FUN_1000f159`: debrief table, career honor, rank gain
  `FUN_1000f075`, campaign advance) in `shell_career.{hpp,cpp}` and
  `mech2 debrief --career`. Table 0 is Wolf and 1 Jade Falcon (the main menu's hall modes).
- [x] Shell hand-over: `mw2prm.cfg` (`FUN_10021782`/`FUN_10021640`: resume message, mode,
  both stars, pilot, command line) and SimMain's command-line parser (`FUN_100373e0`).
  `mech2 sim-main` launches a mission from a shell parameter file as MECH2.EXE does, and
  the scripted test plays Amy that way through to the debrief.
- [x] Shell media: a clean-room Smacker decoder for the 140 `SMK\*.SMK` videos (video,
  delta palettes, DPCM audio) and the shapes' `VFX_shape_colors`
  ([HUD observations](docs/hud2d-observations.md#shell-pictures-and-video-mw2shelldll)).
- [x] Shell resources: the MPack databases (`DATABASE.MW2` screens, fonts, XMIDI, WAVs;
  `ARCH*.MW2` archive records) with their LZSS, PCX screens, and the main menu's hotspot
  table ([shell observations](docs/shell-observations.md)).
- [x] Main menu: `DATABASE.MW2` ID 1 with its hotspots, hover labels in the shell's font
  and the Trials / Wolf / Jade Falcon actions (`mech2 shell`).
- [x] Shell message flow: `ShellWindowProc`'s screen table, the landing, registration and
  ending movies with skip (`FUN_10007c68`/`FUN_10007b9e`), in `ShellRunner` / `mech2 shell`.
- [x] Registry (`0x412`): the Sibko roster with name entry, pilot creation (MSVC `rand`
  honor), selection, deletion, the pilot panel and LAUNCH OLD MISSION; `0x410` writes the
  hand-over `mw2prm.cfg`.
- [x] Clan halls (`0x407`): backgrounds, the animated Smacker slots (loop/hold/close
  flags from `FUN_1000832b`), hover hotspots, the holoprojector and Jade Falcon door
  clips, and the routes to training, archive, ready room and registry.
- [x] Ready room (`0x411`) and the shell's star/briefing model: `brf2` briefings
  (`SUPS`/`SDSC`/`PDSC`), the star rules (tonnage refusal, suffixes), the launch picture in
  `-b=`, and the FREEBIRTHTOAD mission list.
- [x] Mission briefing screen (`0x406`): the `brf1` ORDR text through the shell's
  typesetter (centring, tabs, column codes, links, page breaks), ABORT, LAUNCH (resuming at
  `0x409`) and FERRARI's SKIP.
- [x] Debrief screen (`0x409`) and the return from SimMain: `mw2prm.cfg` resume, the
  career update and save, the `DBFS`/`DBFF` text with `\Q`/`\H`/`\R` macros and the
  scored table, EXIT to the next mission (or the ending), and REPLAY with its career undo.
  The interactive `mech2 shell` runs MECH2.EXE's shell → SimMain → shell loop.
- [x] Message boxes (`FUN_10002c19`): the "MECHWARRIOR 2" Yes/No and OK dialogs with icon
  103, used by DELETE, REPLAY, the Trial notices, the finished campaign and "Flee to Windows".
- [x] Star configuration (`0x413`): formations, adding and removing starmates, renaming
  them, the 'Mech pictures (shape slots, now supported by `ShellSlot`), the header lines,
  and CHANGE MECH / MECH LAB hand-offs to `0x40f`.
- [x] Mech lab browsing (`0x40f`): chassis and variant stepping, stock and user variants,
  the MEK-derived masses (engine, gyro, heat sinks, armor, ammo, ...), the view panel and
  weapons list, ACCEPT MECH / STAR CONFIG with the KDMT check, and DELETE.
- [x] Mech lab design mode: CUSTOMIZE, the engine, heat sink, jump jet, internal, armor,
  weapons/ammo, equipment and criticals panels, and SAVE writing `mek\<prefix>NNusr.mek`
  (stock MEKs re-encode byte for byte).
- [x] Trials of Grievance (`0x40d`): the ten scenarios with planet and briefing, both
  stars' chassis, formations and clan pictures, their mech lab / star configuration, and
  LAUNCH with the `instmap1.bwd` camouflage.
- [x] Cadet training (`0x414`): the intro, idle and door clips, the six courses launching
  `tnwNSCN1` / `tnjNSCN1` and returning to training.
- [x] The hypertext viewer (`FUN_1002326d`): the archive (`0x40b`, ARCHWO/ARCHJF topics with
  pictures, links and child topics), the briefing's SITUATION and the debrief's AFTERMATH
  pagers with their Home / Page Up / Page Down keys, and the type-out (`FUN_100190fd`). The typesetter now follows
  `FUN_100209e3`'s width rules and records link rectangles.
- [x] The shell tick traced: ShellMain's loop is unpaced (GDI driver 5, no vsync or
  timer), so the port fixes a tick (`kShellTickMs` = 1 ms, an estimate) for the type-out
  and training's idle countdown. Double clicks follow `FUN_10001335` (200 ms, any
  position).
- [x] The cursor: the system arrow, shown and hidden as ShellMain and ShellWindowProc do
  (ID 0x19 is loaded but never drawn).
- [x] Shell samples: every screen's DATABASE WAVs as MW2SHELL starts, loops, fades and
  frees them, mixed for the window.
- [x] Shell music: FUN_1001cb3c's per-screen songs (XMIDI bank 58–65), sequenced at
  AIL's 120 Hz and played through FluidSynth with a SoundFont found at run time.
- [x] QuickTips: the registration choice (0x65 / 0x66) and the six screens' tips from
  MW2SHELL's DIALOG templates, with the settings kept in MW2SHELL.REG.
- [x] The window's menu bar (MENU 0x68): New Allegiance, QuickTips, Flee to Windows and
  Movie Playback; the movie modes (LittleMovies 320 x 200 at (160, 140), or stretched).
- [x] Options > Combat Variables: the volumes, difficulty, heat, detail and altered-reality
  switches, saved to MW2SND.CFG / MW2DIF.CFG; `sim-main` reads them back
  (`native_apply_sound_config`, `FUN_100628b0`).
- [x] Clan > Hall of Honor and Help > The Keshik (the credits, read from MW2SHELL.DLL).
- [x] Options > Cockpit Controls: the GIDDI .CPC configurations, the device and binding
  editor, and INPUT.MAP generation (the disc's CONFIG00.CPC gives the disc's INPUT.MAP),
  read by `sim-main` from the save directory. Joysticks are the SDL game controllers the
  sim reads, built as the shell's driver does (`FUN_10046a66`, class `FUN_10047ab1`).
- [x] The right-button coordinate readout (`FUN_100011f8`) needs an empty ShellMain
  command line, which MECH2.EXE never passes ("intro", then "sim"); not ported.
- [x] Exit: boot-to-mission flow without developer CLI commands (`mech2 shell <game dir>`
  runs MECH2.EXE's loop: shell, SimMain from mw2prm.cfg, and back).

## Remaining

Ordered roughly by dependency. Each milestone should finish with tests, docs, and a commit.

### 10. Multiplayer (stretch)
- Reverse the DirectPlay (`DPLAY`) session and state-sync logic; reimplement over a modern transport.
- Done in milestone 6: the game side runs behind `NativeNetSession`, with an in-process
  loopback. Packet layouts, election and the timers are in
  [network-observations.md](docs/network-observations.md).
- Remaining:
  - a real transport for `NativeNetSession` (DirectPlay over IPX, or a modern replacement
    carrying the same packets);
  - the `NETMECHW.DLL` `Launcher` lobby that builds the session record;
  - remote mech simulation and rendering from `DA`;
  - the WE/CO/SN effects.

### 11. Packaging and quality
- Cross-platform builds (Linux/macOS/Windows), CI with ASan/UBSan, asset-optional test gating.
- User-supplied-asset loader flow so no licensed content ships in the repo.
- Release docs and a reproducible evidence ledger.
- Written on 2026-11-11, see [packaging.md](docs/packaging.md): `mech2 run` finds the
  player's own game files and keeps saves in a per-user folder; the windowed program
  (`mech2w.exe`, `Mech2.app`); install and CPack rules for a Windows zip and a macOS disk
  image; `.github/workflows/packages.yml`. The Windows zip cross-builds on Linux and passes
  the C++ tests, the cockpit, runtime and hand-over tests and 15 of 16 cheat playthroughs
  under Wine (Cold Crescent differs by one sound count: the C library's last bits). Nothing
  has been built for macOS, and the workflow has not run.
- The workflow's runs since (2026-11-11) found and fixed: `std::from_chars` for floats missing
  from Apple's libc++; MoltenVK's frames, which cannot equal the reference without
  conservative rasterisation (the test reports and skips there); MoltenVK's id; and SDL3
  missing from the app, which sdl2-compat opens at load and without which it shows an alert
  and aborts (it hung the runners). Jobs, steps and tests now have time limits.
- A security review of the whole tree on 2026-11-11 (six reviewers: parsers, shell and saves,
  runtime, simulation, tools and CI, the recent commits) found no exploitable issue. Its
  crash and hang cases on crafted files are guarded, each a guard and not original behaviour:
  the mech lab's weapon and item counts (int32 sum), the FON alignment shift, a looping shell
  voice's position, a PE header offset near 2^32 in MW2SHELL.DLL, text laid out in a font
  taller than its box, a pack entry shorter than its header, `native_mek_rating`'s critical
  slots, more than 255 movers in the AI's walks, a cyclic parent chain in the part walks, a
  bad mode or chassis id in a resumed mw2prm.cfg, and more than 16 input devices.
  `tests/hardening_test.cpp` feeds each a crafted input; run against the old code, 7 of its 8
  cases fail (the pack entry was already caught by the order GCC evaluates arguments in).
- Remaining: a run on Windows itself; a Linux CI job with the sanitizers; a licence for the
  port; music without a player-supplied SoundFont; an installer and icons.

## Known gaps carried forward
- The function map ([docs/function-map.md](docs/function-map.md), regenerated by
  `tools/function_audit.py`) lists every function of MW2.DLL, MW2SHELL.DLL and MECH2.EX_
  with its port status; its Gaps section is the authoritative list of unported
  single-player code.
- Joystick calibration: `FUN_10039c10`'s centre and dead zone come from Windows; the port
  uses a fixed SDL dead zone.
- Pixel equivalence with the Rage hardware is unverified: the port draws the ATI3DCIF state
  the original sets with its software rasteriser (and Vulkan matched to it), without the card.

Closed on 2026-11-09 (an audit against cached original frames and `FUN_10036440`'s cases; see
[gameplay-comparison.md](docs/gameplay-comparison.md)):
- Each world is drawn to its `VIEW` chunk's distance (`0x1003bd10`), not to 150000.
- A scaled object's face normals are its scaled faces' (`FUN_1003fce0`), so Silent Thunder's
  mountains are no longer culled under the 'Mech.
- A 'Mech without weapons shows the RCLINOP reticle (`FUN_100229d0`).
- DUMP_GIF (CTRL+P) saves the frame; TOGGLE_AUTOEJECT and ENHANCED_VISION wait for the power-up.

- The instrument views: target display 1 is the image enhancement and shows the target's full
  model, no instrument view is textured, the rear and down views hide the player's 'Mech and
  the ordnance view is drawn (`FUN_100215d0`, `FUN_10011c80`, `FUN_10011f50`). The capture shim
  now places a pane's vertices at its viewport, so these panes can be compared.

Closed on 2026-11-10 (frames of every single-player mission paired with the original's; the
14 NetMech arenas load in neither game):
- Blade Splint and the CHED Trial are lit from their `LITO` object's position (`0x100048db`).
- The cockpit window frames are drawn in their own last pass with the near plane at 8
  (`0x1000498d`), so the struts are whole and always in front.
- The 'Mech controller's torso nodes ignore the gait's rotation tracks (`FUN_100196a0`), so
  the cockpit no longer sinks in the view at speed.
- With voices on no cockpit message shows text (`FUN_10030230`).
- The GPS controller byte (`+0x0e`): a mover at 1 never thinks, only 2 is AI, and the last
  human slot's star is the player team and its model the cockpit art. The ten Trials of
  Grievance with the disc's `EN01STAR.BWD` now start and end as the original's do.
- Mover parts are shaded by their damage level (`FUN_1002b370`).

Closed on 2026-11-13: Cold Crescent's footstep count, at the low edge of the original's two runs
(586 against 627 and 682), follows the fight. Both sides request the same 876 footsteps and
refuse as many until 400 s; after that it depends on whether lancemate 2 follows the player
through the compound's gate at 220 s, which both the original and the port do in some runs and
not in others (the port starts 713 and 615 at steps where it stays outside). See
[gameplay-comparison.md](docs/gameplay-comparison.md).

Closed on 2026-10-23 (see [gameplay-comparison.md](docs/gameplay-comparison.md)):
- MW2SND.CFG's detail flags: `sim-main` already read them (`FUN_100628b0`); the parse is now
  `native_apply_sound_config`, with a test.
- The wreck lifecycle: `FUN_1000cc40` breaks a wreck up on contact or a hard landing, and its
  mover stops colliding and moving (`+0x10d` bit 0).
- The GT designation radius is the mission-start census's truncated sphere radius
  (`FUN_1003d450`); the GT payload's remaining bytes are never read.
- The training instructor's shot: `FUN_10031a50`'s `RNG(10)` draws now happen without a sound
  runtime, so the Mad Dog takes the original's power-up jitter.
