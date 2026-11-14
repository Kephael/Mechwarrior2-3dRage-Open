# Scripted gameplay comparison against the original

`tools/compare/compare_gameplay.sh` replays one timed key script on both games and puts their
screens side by side:

- **Port:** headless `mech2 play` with `--input-script` and `--shot-dir` / `--shot-interval`.
  Keys go through the native keyboard path (scancode down, then key up with its key word), so
  both INPUT.MAP controls and GAMEKEY.MAP commands work. Time is real time as the original's
  clock counts it (0.05 s per update, 9.1 game ticks at the Miles timer's 181.998 Hz; `--step S`
  sets another, such as 1/35 s, the original's average frame under Wine, where `--ticks` still
  counts updates), and each shot also prints a telemetry line.
- **Original:** `tools/compare/run_original_script.py` runs `MECH2.EXE amy_scn1 -s` under Wine
  through `tools/ati3dcif_shim/run_original.sh`. Time zero is the shim's `frame 0` (the
  mission loop's first frame). Keys go in through XTest, with the pointer parked at the
  centre of the game area so the mouse device reads zero. The 640x480 game area is captured
  at the same moments, within 0.13 s.

```sh
tools/compare/compare_gameplay.sh                      # amy_60s.script, 60 s, a pair every 5 s
tools/compare/compare_gameplay.sh my.script out 30 1   # any script, length and interval
```

Scripts are lines of `<seconds> <down|up|tap> <SDL key name>` (`tools/compare/amy_60s.script`).
Names with spaces take underscores (`Left_Ctrl`, `Left_Alt`, `Left_Shift`). Held modifiers go
into the port's key words, so cheat codes can be typed. `amy_60s_blorb.script` types BLORB
(invulnerability) first, which takes damage out of a movement comparison.
A tap is held for 0.1 s, on the port too. Results go to `scratch/gameplay-compare/`
(ignored), with `pairs/t<seconds>.png` showing the original on the left and the port on the
right. The original runs without sound (`-s`; Wine's mmdevapi assertion, see
[original-capture.md](original-capture.md)), so audio isn't compared. Both games use their
own random numbers, so enemy fire and damage are only comparable as tendencies.

**Cached original runs.** `run_original_script.py` keeps each finished run in
`scratch/original-cache/<key>/` (ignored), and a repeated comparison copies the captures,
logs and exit files from there instead of starting Wine: a 10 s run takes about 58 s under
Wine and 0.2 s from the cache. The key covers the script's bytes, the options (seconds,
interval, mission, sound, until-exit and its limit), the `MW2_CIF_*`, `MW2_DESKTOP` and
`MW2_DLL_OVERRIDES` environment, the shim DLL `run_original.sh` installs, the contents of
`C:\MW2` (without the logs, `SYMLOG.TXT`, `dump/`, the installed shim copy and the exit files
`MW2CAR.CFG` / `MW2MSN.CFG`, which SimMain writes and no mission start reads) and of the CD
root, the Wine version, and the two launcher scripts. Rebuilding the shim or changing a
script therefore runs the original again. The original runs in real time, so frames after
time zero vary slightly between real runs and a cached run is one sample of them:

```sh
python3 tools/compare/run_original_script.py SCRIPT OUT --print-key   # the key and its inputs
python3 tools/compare/run_original_script.py SCRIPT OUT --refresh     # run again, replace the entry
MW2_ORIGINAL_REFRESH=1 tools/compare/compare_gameplay.sh            # the same through the comparison
MW2_ORIGINAL_CACHE=0 tools/compare/compare_gameplay.sh              # bypass the cache
```

## First run (AMY_SCN1, Mad Dog, 2026-10-21)

The canned minute:
- full throttle at 3 s;
- a 4 s left turn, then target nearest enemy and fire;
- a 2 s torso twist;
- throttle 5 at 28 s and a 3 s right turn;
- radar zoom-in, stop, reverse at throttle 4, stop;
- next target, then fire again.

### Fixed by this comparison

- **Harness: GAMEKEY.MAP commands were dropped.** The headless loop called
  `native_frame(0, Unknown)` instead of passing the polled key word through GAMEKEY.MAP
  (which the interactive loop does). Throttle presets, targeting, radar zoom and reverse
  never reached the port.
- **Throttle given during power-up.** Outside power state 2, `FUN_1001a530` (`0x1001aea3`)
  clears the 'Mech's control record on every update. For the player that is the input
  record at +0x50:
  - throttle +0x08 is zeroed;
  - jets +0x1d..+0x21, trigger +0x25 / +0x26, +0x2d..+0x30 and +0x42 are cleared;
  - +0x24 is set to 1.

  The original therefore ignores a throttle preset pressed before the 'Mech is up. The port
  kept it and walked out of the dropship at 80 kph by 10 s, while the original sat still
  until the next preset (confirmed with a second press at 12 s, after which both move).
  `Simulation::step` now applies the clear (test: `test_power_up_clears_controls`).
- **Damage flash stuck on red.** `FUN_1002a970` fades to the flash slot (DAT_10182774)
  without changing the base slot DAT_10182764, and fades back to the base. The viewer
  overwrote its base slot with 0x11, so a second flash during the first left the screen
  red for the rest of the mission. The flash no longer changes the base slot.

- **Power-up screen.** Three differences:
  - The port drew its whole HUD on the first frame. Its power state only left "powered"
    on the first update, and the headless shot at 0 s was taken before any update.
    The original's first frame follows its first update: a probe of `DAT_10112528` and
    `DAT_10178afc` shows its HUD first runs in power state 1. The power state now starts
    at 0 (`FUN_10019460`, `0x1001954c`), and shot t is the frame drawn after update t.
  - The power-state-1 weapon names were missing. The weapon rows' `+0x78` is
    `FUN_1001ec70`.
  - The names come up one row at a time at the instrument start ticks `DAT_10181068`
    (543..814, 3.0 to 4.5 s), as in the original's 4 s frame.

  See [cockpit-rendering-observations.md](cockpit-rendering-observations.md).

- **Drawbridge in front of the start position.** An idle run (`door` in `scratch/`, empty
  script, 0.5 s shots) showed the original's view blocked by a black panel until 4.5 s. The
  port looked out over a lowered ramp from 2 s. The shim probe shows both 'Mechs drop from
  6300 to 3383 at the same rate and land at about 2.5 s, so the difference was the panel.
  It is AMY_ARE2's drawbridge (object 0x90002, `S_1DBRDG`), driven by the TSK task
  `2;oneshot,norotate,bridge`. Two port bugs:
  - The viewer loaded TSK chunks only from the top-level world file, so tasks in included
    documents never ran. `Scene::task_records` now collects them from the whole walk, with
    each document's object base.
  - The path follower interpolated angles across a segment. `FUN_1000f863` aims each angle
    at the segment's start point and follows through 0.3 s ramps. The bridge therefore stays
    up for 728 ticks and lowers between 4.0 and 5.0 s.

  Now both open the view between 4.0 and 4.5 s. See
  [ai-observations.md](ai-observations.md) section 2.3.
- **Harness: an empty input script walked the 'Mech.** Without keyboard events, the headless
  screenshot loop kept its demo controls (throttle 0.6, rudder 0.1), so the port walked off
  at 48 kph once powered. Any `--input-script` now means the keyboard drives.

- **Texture filtering.** The port bilinear-filtered only modes 3 and 8–11, reading
  FUN_1002bd20's last argument as a filter flag. It is the texel-alpha flag (ATI3DCIF state
  10 = 3). Filtering is state 9, set once from the Filter option, so the original filters
  every textured mode. The port's mode 5 sky, for one, was point-sampled into visible facets.

### Matching after the fixes

- Instrument layout, weapon list (LPLAS / MPLAS / LRM20 120), compass, radar, paperdoll,
  heat and speed readouts.
- Stationary through power-up and until the throttle-5 press. Then 34 / 25 / 18 kph in
  the original at 30 / 35 / 40 s, against 30 / 13 / 3 kph in the port.
- Target nearest enemy at 16 s locks the same 'Mech in both: Star1-Mech2, 419 m and 397 m.
  Next target at 52 s gives Star2-Mech1, 1.46 km and 1.45 km.
- Radar zoom: R: 500 m after the 36 s press in both.

### Open differences

- **Turn rate: no bug.** `tools/compare/compass_track.py` reads the heading change from the
  compass tape (2 px per degree, consecutive frames matched by cross-correlation). With Right
  held on open ground both games turn at the same rate:

  | Speed | Original | Port |
  | --- | --- | --- |
  | 80 kph (full throttle) | about 52°/s, 124° in 3 s | 52.5°/s, 117° |
  | 26 kph (throttle 4) | about 80–90°/s | 82–87°/s |

  This is the shared formula. `FUN_1001a530` sets the yaw target (mover +0x38) to
  cos(+0x2c x 6.516) x rudder / 1024 x 90, or 0 while object +0x80 & 4 (airborne) is set.
  The 0.3 s ramp at +0x34 (`FUN_10019460` / `FUN_100196a0`) smooths it, and heading +0x60
  grows by elapsed / 181 x the ramp's current value (`0x1001a364`).

  The scripted run's difference (about 110° against 245° from 30 to 33 s) happened on the
  dropship ramp, where ground contact decides whether yaw is allowed at all. A few units of
  divergence between the two 'Mechs is enough to change it: the port stayed grounded, while
  the original was evidently airborne for about half the turn.
- **Frame-driven state.** The headless port used to render only when taking a shot, and a run
  that never renders follows a different path on the ramp. The likely link is the per-frame
  representation choice for the player model, whose gait gates speed. The original draws
  every update, so comparison runs (`--shot-dir`) now render every update too.
- **Radar during power-up: the port is right; the Wine capture is not.** The port grows the
  radar from the pane centre to full size over the 181-tick transition (`FUN_100041f0` ->
  `FUN_10004140` draws `FUN_100032b0` into the `FUN_10001700` rect). A recording of the
  original on real hardware (a YouTube video, per the user) shows the same growth. Under
  Wine with our shim, the original runs the transition but shows nothing until it ends,
  then the whole radar at once. A probe build of the shim logged `DAT_10178afc` = 1 and the
  accumulator at `0x1017e2c0` climbing to 181 ticks by frame 38, with the rect at
  `0x1017e2a0` growing from (0x5a,0x57) to (0xd,0xa)-(0xa6,0xa3). So the game state is
  right, and the missing frames are a capture-path artefact (the shim or Wine), not the
  game's behaviour. Don't use the Wine capture as the reference for the radar during power-up.
- **Reverse: no bug.** Backspace then throttle 4 shows -12 kph in the original at 50 s,
  and 0 kph in the port. On its own, after power-up on open ground, the port backs up at
  -13 kph (HUD and telemetry). In the scripted run the port's 'Mech was already losing
  parts (one detached at tick 965) and covered about 82 units/s against about 247
  undamaged. This is the same damage difference as under Survival.
- **The turn on the bridge (invulnerable run).** With BLORB in both games
  (`amy_60s_blorb.script`), a probe of the original's player position shows that the two
  follow the same path within about 100 units:
  - down the deck (y 3219 in the original, 3199 in the port);
  - through the right turn;
  - into the first contact with the `S_1WCRNA` wall at about 32 s (type 7, normal
    (-0.71, 0, 0.71));
  - back south-west at about 35 kph.

  After the bounce the paths are 100–170 units apart. At 35 s the port catches another
  `S_1WCRNA` face (normal (0.70, -0.08, 0.71)) at (79990, -82150) and stands there. The
  original passes further east at (80094, -82481), walks off the side of the bridge at
  35.7 s and falls to the ground. That is within the original's own spread: two probed
  runs with the same inputs were 35-60 units apart at tick 5600 and about 100 apart at the
  wall. Its frame timing under Wine varies and it integrates per frame. Which `S_1WCRNA`
  face catches the 'Mech after the bounce is chaotic, so no port bug is shown. The
  original's bounce is jumpier: it stops, then moves about 200 units along the wall twice. The bridge's ground box follows its pose in
  both (`0x1002989b` clears the cached-box bit 0x200 whenever the world matrix changes).
  In the plain run, the port lost its left leg to fire at 27–30 s and could not walk at all.
- **Sky shade after the bridge opens: frame rate, not a bug.** The original's sky lightens
  from about 5 s, the port's later. FUN_10027760 scrolls the cloud layer by
  tile_sky x anim_rate (amy_: 5 x 0.000275) per rendered frame, not per tick. Under Wine the
  original draws about 33 frames a second (5.4 ticks each), and comparison runs draw 20. At
  15 s the port's sky is (80, 49, 119), the original's at 9 s (86, 59, 121): the same
  scroll distance. The faceted look of the port's sky was a real difference, fixed above.
- **Hit splashes on the player: fixed.** Shots struck a copy of each 'Mech a clearance
  (550 units for the Mad Dog) above the drawn model.
  - **Cause.** `rebuild_native_mover_parts`, `pofo_muzzle` and `aim_node` placed the model at
    the mover position. The renderer draws it at `pos_y - clearance`. In the original all
    three are world objects of the drawn pose (`FUN_10010940` parts, `FUN_100422a0` mount
    `+0x48`, `FUN_100421a0` THNG `+0x44`, each read through `FUN_1000fe80`, object
    `+0x60..+0x68`). They now use `Simulation::player_model_origin` / `npc_model_origin`.
  - **Evidence.** A probe of the original's effect records (`DAT_1008ac60` + i x 0x28: type
    `+0x20`, active `+0x14`, position `+0x04..+0x0c`) put player-hit splashes (types 14, 16,
    17) at −61..+148 units from the mover's y and 265–490 below the eye. Before the fix the
    port's were +550..+790 and at eye height, 430–680 units from the eye, which filled the
    view. Now they are −112..+211 from the mover and 400–650 below the eye. In the 0.25 s
    frames from 16 to 33 s they sit at the bottom edge or out of view, as in the original.
  - **Lifetimes and pooling match.** The original's records live 270 ticks (type 0) and
    70 ticks (type 14). Its detail level `DAT_101829b4` is 1, so up to two same-type
    effects may sit within 500 units (`0x100437e6`). The port uses the same rule.
  - **Hits taken are chaotic.** The original counted 38 (`DAT_10177e80` + 0x1b) by about
    35 s. After the fix the port counted 23 at 35 s and 57 at 60 s; before it, 36 and 40.
    The NPCs fire from 50000–65000 units, uphill. Their lower muzzles now clip the slope
    more often for one shooter and less often for the other.
  - **Diagnosis.** The original's frames do show large blue splashes, low in the centre
    of the view (17, 20 and 21.75 s). A dump of the original's ray list (`DAT_1017f6a0`,
    linked through `+0x10`; flags `+0x02 & 0x100`, owner `+0x14`, location `+0x16`, local
    centre `+0x28..+0x30`, world centre `+0x34..+0x3c`, radius `+0x40` as `FUN_100299e0`
    reads them) found seven spheres for the player's Mad Dog. The port had built 15
    smaller ones from the visual meshes:

    | Location | Original centre (fwd, side, up), radius | Port before |
    |---|---|---|
    | 3 torso (flags 0x1a0) | (−270, −1, 361), 1023 | (−34, −16, 429), 469 and (36, −11, 149), 202 |
    | 5, 6 arms | (−47, ±920, −128), 539 | (−34, ±350, 399), 260 |
    | 7, 8 legs | four spheres, radii 176–239 | eight spheres, radii 117–349 |

  - **Fixed: the hit spheres and the model's height.** Three causes, all now ported:
    - **Representation.** `FUN_10026160` loads each part's POLY for the representation
      `FUN_10026490` selects (`+0x08 + 4 x variant`), and `FUN_10028d20` bounds that node's
      lowest-threshold vertices, unscaled (`FUN_1003fc50(1,1,1)`). In the cockpit the
      player is variant 4, the coarse `MD5_*` meshes. Representation 4 of MADDOG.BWD gives
      exactly the original's seven spheres (torso centre (−0.5, 257.5, −262.5) with
      radius 1022.7; arms 538.9; legs 176.1–238.6). Every other variant-4 object is a 0x70
      dummy. The port built spheres from representation 0's visual meshes.
    - **Location 0.** `FUN_100260a0` takes every location-0 part off the ray list
      (`FUN_1000e390`) on each representation change, so decals never take hits. The Jenner
      (owners 1, 2 and 4 in the dump, JENNER.BWD representation 3) shows 13 spheres
      without its two DECL parts.
    - **Placement.** The OBJ before the first REPR (raw 0) is the mover's own object and is
      not registered as a part. Its children are root parts, which `FUN_10026160` hangs from
      the mover object without `FUN_1000fec0`, so they sit exactly at the mover position. The
      port placed the model root at `pos − clearance`, which left the Mad Dog 121 units too
      high (hip local y 671 against clearance 550) and the Jenner 23 too high (598 against
      575). The probe shows the original's eye 413 above the mover at rest, EYEO 1084 minus
      the hip's 671. The original's mover y equals its object's world y (object `+0x64`).
    - **Result.** At tick 2500 the port's player spheres are within 9 units of the
      original's. The eye is 517 above the mover, against the original's 513–527 during
      power-up.
  - **Fixed: splash frequency was NPC fire rate.** In the original nearly every hit makes
    a splash (24 hits, 18 effect records from tick 2793 to 6176), so the gap was hits.
    A probe of the projectile slots (`0x100875b4 + i x 0x50`, free when -1 per
    `FUN_10042620`, shooter at +0x3c) showed the original's mover 2 firing weapon pairs at
    irregular gaps of 180–580 ticks, plus one five-round missile salvo 44 ticks apart.
    The port's fired one weapon every 172 ticks and never its missiles. A probe of mover 2
    at each attempt (`+0x15a` next attempt, `+0x158` skill 3, `+0x14e`, control `+0x25`)
    showed the original's trigger set for one attempt only. `FUN_10023460` writes
    control +0x25 = 1 into the record each think clears (`FUN_10013720`). The port copied
    a persistent `NativeNpcCombatState::trigger` back into the controls, so after the
    first shot the trigger stayed held and the weapon re-fired on every reload. With the
    trigger taken from the cleared controls, the port fires pairs at irregular gaps and
    a 45-tick missile salvo. From 16 to 25 s, 10 of the port's 0.25 s frames show a
    splash, against 9 of the original's.
  - **Not this:** both use the same per-face near rejection, focal x 0.5 + 1. The black
    original frames at 26–32 s are just the hangar's inside wall after the torso twist.
- **Survival.** The port's 'Mech loses weapons (shown red) and is destroyed at 55.8 s; the
  original is alive at 60 s. The random numbers differ, so this needs repeated runs before
  it counts. One cause has since been found: the port never applied `FUN_1003efc0`'s armor
  multipliers (player x4, enemies x3 at the shipped MW2DIF), so every 'Mech in the port
  had a quarter or a third of the original's armor. See
  [physics-damage-runtime-observations.md](physics-damage-runtime-observations.md).

## State probe comparison (2026-10-22)

The shim now logs the original's mover state from `MW2.DLL`'s memory (`MW2_CIF_PROBE`, every
`MW2_CIF_PROBE_EVERY` frames; `run_original_script.py` sets both and keeps `probe.log` next to
the shots): per mover the team, kind, `+0x14` flags, AI state `+0x14a`, target `+0x14e`,
maneuver `+0x170`, power state (object `+0xa0`), heat, position and heading, the player's
hits taken (`DAT_10177e80 + 0x1b`) and the player's weapon records (object `+0x54`, selection
`+0xac`). The port prints the same fields with every shot (`movers t=...` lines in
`port-telemetry.txt`), and `tools/compare/compare_probe.py` lines the two up by mission time.
Four runs of the canned minute (three with the probe) gave:

- **Mission start.** At the original's frame 0 every AI mover is in AI state 11 with the
  reactor in state 3 and `+0x14 & 0x10` set: the drop order (`0x10`) is current and
  `FUN_100149b0` has shut the lance down. By 0.12 s the order evaluation has moved on, the
  movers are in states 2 / 2 / 0 / 5 and their reactors restart from 0. Power state 2 comes
  at 6.3 to 7.5 s in both games (1086 + RNG(362) ticks). The port's own trace shows the same
  states and the same power-up window (the port evaluates the orders before its first shot,
  so its t = 0 line already shows the second order's states).
- **Weapon selection.** The original's selection (`+0xac`) goes 0 -> 1 at 19.15 s and
  1 -> 2 at 55.5 s, on each trigger release after a shot (`FUN_100417d0`); its record states
  run 1 -> 2 -> 3 -> 0 -> 1 around each shot. The port's go 0 -> 1 by 20 s and 1 -> 2 by
  55 s with the same record states. The screenshot difference at 55 s (box on the second
  'Mech-side LPLAS in the original, on MPLAS in the port) is the original's trigger release
  landing half a second later under Wine, not a selection rule.
- **Hits taken.** The player's counter reached 76 and 92 in two original runs against 79
  in the port at 60 s; the per-5-second rates overlap (original 9 / 23 / 50 / 57 / 76 at
  20 / 30 / 40 / 50 / 60 s in one run, port 10 / 27 / 32 / 49 / 79).
- **Chaotic.** The NPC positions separate by 3000 to 36000 units after 20 s and the
  maneuver choices differ (both random-driven), as before. In the original one enemy
  ('Mech 1) never heats up during the minute while 'Mech 2 fires throughout; in the port both
  fire.

Nothing in these runs showed a port rule that differs from the original.

## Final validation of the canned minute (2026-10-22, after the AI and shim changes)

Both scripts (`amy_60s.script` and the invulnerable `amy_60s_blorb.script`) were run again on
the final builds, with the state probe on both sides:

- **Through the right turn (to 33 s) the two 'Mechs are within 50 units**, with the same
  heading, power-up timing, weapon selection and lance states as in the earlier runs.
- **At the `S_1WCRNA` corner wall the outcome depends on the original's frame rate.** In
  the plain run (the original drew about 64 frames a second) the original slid along the
  wall and walked off the deck at 38.5 s, landing at y 830; in two invulnerable runs at 77
  and 78 frames a second it stayed against the wall, like the port, and was still on the
  deck (y 3214) at 55 s. A per-frame probe of the original's contact counter (`+0xa4`) and
  velocities shows the same mechanism the port's per-tick contact trace
  (`MW2_COLLISION_TRACE=1`, `contact tick=... obj= n= v=` on stderr) shows: alternating
  hits on the two faces with normals (0.70, -0.08, 0.71) and (-0.71, 0.03, 0.71), each
  setting the velocity to minus a quarter of the reflected speed, a 10 to 40 unit sawtooth
  and no net drift. With fewer, larger frames the same response lands the 'Mech 95 units
  back and lets it walk 200 units before the next hit, which carries it past the wall's
  end. The contact routines (`FUN_1000bd50`, `FUN_10010a90`, `FUN_10010bb0`, `FUN_10010d90`,
  the recheck in `FUN_100196a0`) were re-read against `native_static_collision` and the
  step's second pass and match, so this is the original's own frame-rate sensitivity, not
  a port rule.
- **Hits taken** reached 53 and 48 in the two original runs against 79 and 59 in the
  port's; the original varies between 48 and 92 across the day's runs.
- **Correction.** Object `+0x7c` is not constant: `FUN_1000bd50` writes the peer's index
  there on a mover contact (`0x1000be38`). The AI's mode-10 start (`FUN_1001f560`) takes
  its short retry only when `+0x7c` is -1 (blocked by terrain or an object, not by a
  'Mech); the port now carries the peer as `NativeAiMover::contact_mover`.

## Whole missions and sound (2026-10-22, evening)

Five runs were taken to the mission end on both sides with the original's sound on and the
shim's WAIL32 call log (`docs/original-capture.md`: `MW2_CIF_SOUND`, `--until-exit`), each
ending with SimMain's own exit files: `tools/compare/win_gankem.script` (E, then the GANKEM
cheat, four rounds at 5, 11, 17 and 23 s) on AMY_SCN1 (Mad Dog), JENNSCN1 (Storm Crow
`stm01std`) and KIM_SCN1 (Summoner `smn04std`), the same script on the campaign mission
YELLSCN1 with the game directory's `USERSTAR.BWD` (`--keep-userstar`; the port then flew the
named Nova loadout, the original the record's Timber Wolf loadout, see 2026-10-23), and
`amy_death.script` (full throttle into the star, weapons silent) on AMY_SCN1.
`tools/compare/compare_results.py` decodes both `mw2msn.cfg` / `MW2CAR.CFG` pairs and runs the
debrief on each; `compare_sound.py` matches the sample starts.

- **The three trials end identically on both sides once the kills are the same.** The
  original's first cheat round killed nothing: its `E` at 4.0 s came while the reactor was
  still in power state 1 (online at 6.2 s), and `FUN_1001a530` consumes the target pulses
  only in state 2 while `FUN_10038c60` clears them every poll, so the key was lost (the
  per-frame probe of `+0xdc` shows no target until the 10 s round). The port acted on the
  queued command at 4 s and killed a 'Mech 6 s early. From there both follow the mission
  table alike: the original's three kills end "Destroy First Mech Star" at 18 s, the second
  star's order stays hidden (its visibility is toggled by script order 12 when the defend
  order 3 fails, which needs the second star dead), the 30 s defend order 7 succeeds and
  script order 8 ends the mission at 49 s; the port's four kills end both stars' orders at
  12 and 24 s and the mandatory zero-length hold 14 ends it at 25 s. Both write a 214-byte
  MW2CAR.CFG with the same census (1 / 0 / 4 'Mechs, 26 objects), state 1 and matching kill
  cells, and the debriefs differ only by the extra kill (5750 against 6000 honor). The port
  now drops targeting pulses while offline (`Simulation::update_native_player_target`); with
  that and the dead-state reset below, the AMY trial was run again on both sides: the port
  targets at 10 s, kills 'Mechs 2, 1 and 3 in the original's order, succeeds at 49 s and
  writes the same `mw2msn.cfg` record (success at 18 s) and the same MW2CAR.CFG counters
  and kill cells as the original; the debriefs are identical (5750 honor) and all 14
  original sample starts match a port start.
- **Mission end timing.** The original sets `DAT_10184848` 1.5 s after the team result
  (49.1 -> 50.6 s, once the result voice has finished) and tears the renderer down 10 s later
  (`ATI3DCIF_Term` at 60.7 s, 0x71c ticks after the "Press CTRL-Q" prompt); the port's exit
  follows the same 0x71c-tick countdown.
- **Sound.** Every sample the port starts matches an original start of the same id within a
  frame, with the same priority word, volume and pan (TRIAWCBS 0x141 at 0 s with priority
  0x150, MECTURX2, MECMTNSF at 2.5 s, MISLTRCK every 5 s, MECBSYRX at 6.2 s with pan 47,
  the order voices TRIA001S / TRIA002S / GENE001S at the order times). The original also voices
  BET75 (0x46, message 0x15 "Enemy mech destroyed") after every enemy 'Mech kill, from
  `FUN_10016690` itself, whoever the killer; the port never queued it and now does
  (`Simulation::record_mover_destroyed`, with the lance radio 6 for a dead teammate).
- **Dead movers.** The original's `FUN_10016690` runs `FUN_10012a00` on the victim: AI
  state 12, no target, cleared orders, nav and controls (the probe shows `s12` for every
  destroyed 'Mech). The port's dead NPCs kept state 2 and their target, which kept
  `FUN_10030c20`'s missile-track warning going every 0x389 ticks after the last enemy died
  (MISLTRCK 8 against the original's 3 in the AMY trial); `native_ai_deactivate` now runs
  from `record_mover_destroyed`.
- **YELLSCN1** ran 300 s on both sides with identical start states (seven movers, the
  campaign star from `USERSTAR.BWD`) and no mission end on either; the cheat rounds destroyed
  the same three neutral 'Mechs. Its sound log showed the port's two lance mates walking
  (478 footstep starts, none in the original): a lance member standing on its formation nav
  steers toward `FUN_1002f180(0, 0)` = 45 degrees, a full rudder, with throttle 0, and the
  original keeps it still through three rules the port lacked. `FUN_1001a530` turns an AI
  mover from its rudder only while its scalar speed `+0x2c` is non-zero (`0x1001aab3`; the
  player turns standing through its movement multiplier `+0xb0`); at zero request an AI
  mover (`+0x10 == 2`) keeps the neutral throttle instead of the player's 0.125 turn creep
  (`0x1001a8ca`); and the slope term's projection threshold `DAT_101808c4` is the planet's
  PLNT +44 as 16.16 (1.0 on YELL, 0.6 on AMY, 0.3 on PROV; `FUN_1003bb70`), not 0.125, so a
  lance mate landing on a 37-degree face picks up no speed. The per-frame probe of the
  original's friendlies shows `+0x78` = 1, rudder -819, `+0x2c` exactly 0 and heading 0 for
  the whole run. The port now applies all three.
- **The death run is the open item.** Neither 'Mech moves (full throttle at 3 s falls in the
  power-up window on both sides). The original's star circles at ground level (y 575..1163,
  maneuvers 0/1/3/7/8), fires throughout (40 PULSEBIG, 74 MECWIMP2 hits) and destroys the
  player at 220 s (97 hits; MW2CAR.CFG: team losses 1, kill cell killer 2 / victim 0; status
  0 with end -1 in `mw2msn.cfg` on both sides as the mission never resolved). The port's
  enemies walk to the foot of the player's platform, jet 430 times against 131, end up
  inside the platform volume (mover 1 at y 2600..3900 under the 3383 deck from 110 s on,
  sinking 7.4 units a second) in maneuver 10 and never fire again: 36 hits by 60 s and none
  afterwards. Cause: the NPC airborne step left `NativeAirborneInput`'s rising-jet damping
  denominator at its 100000 default while the player's uses the planet's `DAT_101808c0`
  (PLNT +32, 3000 on AMY; `FUN_100196a0` reads the global for every mover, `FUN_1003bb70`
  sets it), so an NPC's jump climbed about thirty times less damped than the original's
  (the original's jumps top out 600..1100 units above the ground at 145 units a second;
  the port's reached 5000). `advance_native_npc_physics` now takes the denominator.

### Later the same night: the YELL turbines and the death run's silent stretch

- **MECTURX2 on YELL.** The original starts three power-up turbines at frame 1 (the player
  and both lance mates); the port started none. Its positional requests at the first update
  were culled for distance because the sound listener still sat at the BWD's GPS placement,
  (319119, 509, 248001): `place_teams_at_drop_navs` moved the player's state to the drop nav
  (360067, 3175, 347177) but the bound scene's player root, which `player_eye` reads, was
  only seated by the first `sync_npc_scene_transforms` at the end of update 1. SimMain
  places the teams before the first frame, so the first frame's eye (`DAT_101824dc`) is
  already in the placed cockpit; `bind_world_scene` now seats the placed movers. YELL's
  sound comparison matches 11 of 11 original starts (MECTURX2 x3 at 0 s, MECMTNSF x3,
  MECBSYRX, BET75 x3); the one port-only start is the JETTAXI emitter noted earlier.
  `NativeSoundRuntime::request` now returns the channel or the rejection code and
  `MW2_SOUND_TRACE` prints it with the listener eye.
- **The death run after the damping fix.** The port's player now dies (130 hits at 391 s
  against the original's 101 at 141 s) but the hit rate is uneven: 36 hits by 40 s, none
  from 40 s to 200 s although the star fired 70 large pulses and 25 LRM volleys (MECBBAAT
  0xbd is the LRM launch; the original fired 3), then 36..130 from 200 s. A new
  `MW2_FIRE_TRACE` (one line per NPC shot with the torso aim against the player's box
  centre, one per projectile end with the struck object, one per fire attempt with the
  `FUN_100154a0` verdict) shows every shot aimed within a degree of the player and, for the
  silent stretch, ending on object 589837: a type 7 polygon spire 1400 units west of the
  player's deck, 550 units wide at the player's height and 23550 tall, whose fan of
  coplanar slivers (normal (-0.71, 0.03, 0.71)) stands between the player and an attacker
  due west. The port's star spent those 160 s due west (x 46000..69000 at the player's z);
  the original's circled north-west (dx 9000..18000, dz 8000..17000) where the line is open,
  and from there it also lands hits from 15000 units. The positions are maneuver picks
  (`RNG(13-7)` rows, re-picked from successor lists), so the two runs cannot be expected to
  agree; the spire explains why the port's shots did nothing while they did diverge, and the
  LRM volleys follow from the port's star sitting outside the LRM minimum range.
- **The fire line test does not see the spire, in either game.** `FUN_100154a0(1)` refuses
  a shot when a ray from the mover to its target strikes anything but the target. The port
  reported the line clear for all 55 triggered shots of a traced run, including rays through
  the spire and rays ending inside the player's own part spheres. The reason is the sphere
  hint `FUN_100299e0`: it projects the centre offset onto the ray record's raw delta
  (`+0x18`) and divides by the record's length `+0x30`, which `FUN_1000b720` fills with the
  approximate magnitude `FUN_1002f390` (largest component plus a quarter of the other two).
  With `k` the true length over that approximation (0.96 for a near-axis ray, up to 1.15
  for a diagonal), the perpendicular test for the object at the ray's end becomes
  `(k^2 - 1) L^2 + r^2 - d^2 >= 0` and the length test `k L - r < L / k`, i.e.
  `(k^2 - 1) L < k r`: a diagonal ray fails the length test beyond about `7 r` (k = 1.07),
  a near-axis ray fails the perpendicular test beyond `r / sqrt(1 - k^2)` (4.5 r at
  k = 0.975). A 500-unit part sphere is therefore found only inside a few thousand units
  and the 12000-unit spire only inside about 50000..80000. The port's `broadphase_distance` takes the same
  `native_approximate_length` and reproduces it (a one-part harness misses the player's
  469-unit torso sphere from 8600 units and finds it from 3400). This is native behaviour,
  kept; the projectile steps are short segments and unaffected, which is why the shots hit
  the spire that the line test never saw. Per 20 s windows, original then port
  (PULSEBIG / PULSESML / LRM / MECWIMP2 / hits taken):

  | window | original | port |
  | --- | --- | --- |
  | 0-20 s | 2 / 0 / 0 / 6 / 6 | 0 / 0 / 0 / 5 / 0 |
  | 20-40 s | 8 / 3 / 0 / 16 / 22 | 20 / 4 / 5 / 21 / 25 |
  | 40-60 s | 1 / 1 / 0 / 6 / 28 | 8 / 4 / 5 / 0 / 36 |
  | 60-80 s | 7 / 1 / 2 / 19 / 53 | 12 / 0 / 5 / 0 / 36 |
  | 80-100 s | 3 / 0 / 0 / 1 / 54 | 2 / 0 / 0 / 0 / 36 |
  | 100-120 s | 3 / 6 / 0 / 18 / 72 | 8 / 0 / 0 / 0 / 36 |
  | 120-140 s | 6 / 7 / 1 / 23 / 101 | 29 / 0 / 10 / 0 / 36 |
- **Eight sample channels, not sixteen.** Every original log of the session uses `ch=0..7`:
  `FUN_10030bf0` calls `FUN_10031330` with 8 and `FUN_10030df0` scans that count
  (`DAT_10183a70 +0x44`); the TSK emitters hold records 8..15 for their file samples. The
  port's allocator scanned all sixteen records, so twice as many positional samples could
  sound at once (the death run's jets started 173 times against 74). `allocate` now scans
  the eight pool channels; the emitter channels stay reserved for `update_emitter`.
- **One shot sample per volley.** The recycle probe (`amy_fire.script`, trigger held ten
  seconds) gives the original one PULSEBIG per 0.92 s cycle with two rounds of heat per
  cycle; the port played the sample for both rounds (pairs 0.35 s apart). `FUN_10040ff0`
  arms its sound flag only while `+0x24` equals the catalog volley and clears it after the
  first round. Fixed for the player and NPCs; the probe now matches (ten starts each, heat
  16 / 35 at 10 / 20 s on both sides).
- **The opening turn is random on both sides.** Per-second traces of the AMY star's first
  twelve seconds (`--shot-interval 1` against the probe) show both 'Mechs powering up at
  7..8 s (`0x43e + RNG(0x16a)` ticks) and turning toward the player at about 50 degrees a
  second. In the port's run the second 'Mech's first obstacle probe (`MW2_AI_TRACE`, new)
  fell while its heading still pointed at its lance mate 3900 units away, the probe
  reported mover 0x201 (the hint accepts a part sphere a thousand units off a diagonal
  ray, see the collision notes) and `FUN_10020490`'s 204.8 / 409.6 rudder biases held its
  turn back for two seconds; the original's 'Mech had powered up a second earlier and was
  already past that heading when its probe ran. Everything after that depends on the
  maneuver draws, so the mission-long enemy paths are not expected to agree run for run.
- **Target camera placeholders.** `FUN_100215d0` shows NULLSEG (0x5e) when `FUN_1001daf0`
  finds no object record (a destroyed GT, whose record `+4` is -1 after `FUN_10025350`, or
  a removed piece) and NULLOBJ (0x5b) when the record's `+0x6c` geometry is unloaded; the
  port drew NULLSEG for neither case. `native_hud_input` now derives both flags for object
  targets.

### Player speed and the training course (2026-10-22, late)

- **The hand-over loaded the wrong 'Mech for a training course.** `mech2 sim-main` passed
  the shell star's first member as the play chassis, so the navigation course ran with the
  career's Timber Wolf. SimMain takes the player from the mission's first non-AI GPS record:
  a campaign or trial mission includes `userstar.bwd` (the shell's choice), but `TNJ1SCN1`
  includes `TNW1USS1.BWD`, whose record names the 20-ton Firemoth trainer `frm00trn`
  (walk 10). Full throttle on the course, original then port after the fix:

  | | `+0x2c` units/tick | units/s | HUD |
  | --- | --- | --- | --- |
  | original (probe) | 16.48 | 2984 | 161 kph |
  | port, before (Timber Wolf, walk 5) | 8.24 | 1492 | 80 kph |
  | port, after | 16.48 | 2984 | 161 kph |

  The speed law itself (`walk_mp * 105.49451 / divisor * 1/64`, HUD `* 6.516 * 1.5`) was
  already exact. The hand-over now reads the mission's player record with `walk_bwd` and
  keeps the shell's mech only for a user variant (`-2`) or an unreadable tree.
- **The interactive loop ran slower than real time.** Each pass stepped a fixed 1/30 s,
  rendered and then slept 33 ms, so rendering time was lost and the whole game ran in slow
  motion. SimMain's elapsed ticks (`DAT_1017ef9c`) come from the clock; the loop now steps
  by the measured wall-clock time since the previous pass (clamped at 0.5 s; the native code
  faults at 542 ticks) and sleeps only what is left of a 1/60 s budget. Scripted runs keep
  their fixed 0.05 s steps. A Debug build draws about 8 frames a second, so the old loop ran
  the game at about a fifth of real time (150 game ticks in 4 s of wall time).
- **Why the headless runs missed both.** Every comparison launched missions directly with a
  matching chassis, never through the hand-over, and no training course had been compared.
  The scripted loop steps a fixed 0.05 s per update with no wall clock, and the interactive
  loop could not run headlessly. Two tests now cover these paths:
  - `original_sim_main_handover` (`tests/sim_main_handover_test.py`) launches five missions
    through `sim-main`: the training course and the AMY trial fly their own star, a campaign
    mission flies the shell's choice (two stock 'Mechs and a `-2` variant record), and direct
    `play` keeps its named chassis. It also drives the training Firemoth at full throttle and
    holds its speed to the original's 16.4834 units a tick within 0.2%.
  - `original_interactive_clock` (`tests/interactive_clock_test.py`) runs the interactive
    loop with `--run-seconds`, free and with `--frame-stall-ms` 80 and 700, and requires the
    game ticks to equal the unclamped wall time (`realtime: wall= game_ticks= passes=
    clamped= lost=`). Clamping depends on the host, so it is bounded, not forbidden.
  Each check was confirmed to fail against a reintroduced bug: the old fixed-step loop (150
  ticks for 723), the shell star always winning (the course flew TBR00STD), and a player
  half a percent slow (2968 units/s for 2983). The clock test also passes with all 32 cores
  saturated.
- **The instructor's opening shot is a draw-order difference.** With the right 'Mech the
  course's Mad Dog still fires once at about 8 s in the port and never in the original
  (four original runs, no weapon samples, no hits). The native RNG is a seed-0 ring of 127
  values, so every draw's position is fixed. The probe now logs the ring cursor
  (`rng=`, `DAT_1018dc14`); the original's cursor is 2 after the first frame and 4 after the
  second, and its Mad Dog's power-up jitter is draw 3 (242 ticks: online at 7.35 s, attack
  over at 7.96 s, no shot). The port makes one draw fewer before it, so the Mad Dog takes
  draw 2 (117 ticks), comes online at 6.9 s and gets a shot off at the gantry beside the
  player. `MW2_RNG_TRACE` prints each port draw with its bound. The missing draw was found
  on 2026-10-23 (next section).

## Speed readout on a diagonal heading (2026-10-23)

A 30 s AMY_SCN1 run in the Mad Dog (full throttle at 8 s on the start heading of 315°,
throttle 5 at 23 s) read 71 kph on the original's HUD where the port read 80, and 31 kph
against 35 at throttle 5. Both 'Mechs moved 8.24 units a tick (the original's probe
positions and `v=`), so the motion matched and the readout did not.

`FUN_10018830` (`0x10018867`) measures the velocity at mover `+0xf4..+0xfc` with
`FUN_1002f390`, the largest absolute component plus a quarter of the other two, and multiplies
that unrounded x87 result by 6.516f and 1.5 before `__ftol`. The port took the Euclidean
length. The two agree along an axis, which is why the training-course check above matched at
161 kph (the Firemoth heads 0°, `v=0,0,16483`). On a level heading the native readout runs
from 11.6% low at 45° to 3.1% high about 14° off an axis.

`native_speed_readout` now does the same, and the telemetry `kph=` prints that value (it
printed the horizontal Euclidean length before). A rerun reads 71 kph at full throttle and
31 at throttle 5, the original's steady values. While the speed changes, the two differ by
1–3 kph, because the original takes its keys on the wall clock. Test: `native_hud`
(`tests/native_hud_test.cpp`: 80 kph along an axis, 71 on the diagonal, -80 in reverse, and
the drawn text).

The same run showed two effects on the original's side that are not port bugs:
- **A stall at the ramp.** The original froze for 3.84 s at 13.6 s as the 'Mech fell off the
  ramp (probe ticks 2473 to 3172 within five frames). It then simulated the gap, so its game
  clock stayed at 182 ticks per wall second. The catch-up applied about 700 ticks of gravity
  in one step. The landing came at about 31.7 units a tick instead of about 12.6, past the
  16.15 threshold, and cost each leg 24 (92 to 68). The port steps normally and takes no
  landing damage there.
- **A black target camera.** The target camera pane stayed black in the Wine capture for the
  whole run, although `FUN_100215d0` draws the target in power state 2; the port draws it.
  The shim's handling of that pane has not been checked. (Checked on 2026-11-09: the shim
  ignored the viewport's origin. See "The instrument views" below.)

## The training instructor's draws and the wreck break-up (2026-10-23)

**The missing draw.** The shim's new RNG trace (`MW2_CIF_RNG`, see the capture notes) lists
every original draw with its caller. On the idle training course the first seven are:

| Ring index | Caller | Bound | Value | What |
| --- | --- | --- | --- | --- |
| 1 | `0x1001af2a` | 362 | 38 | the player's power-up jitter (`FUN_1001a530` case 0) |
| 2 | `0x10031a5a` | 10 | 9 | `FUN_10031a50` for its MECTURX2 (0xf7) |
| 3 | `0x1001af2a` | 362 | 242 | the Mad Dog's power-up jitter |
| 4 | `0x10031a5a` | 10 | 7 | its MECTURX2 |
| 5 | `0x10013c8b` | 10 | 5 | |
| 6 | `0x1001f3bb` | 6 | 1 | |
| 7 | `0x10021082` | 2 | 1 | |

The port took 38, 117, … : it had no draws 2 and 4. `FUN_100319f0` → `FUN_100318d0` →
`FUN_100319a0` → `FUN_10031890` calls `FUN_10031a50` (`RNG(10)`, a playback rate from
`DAT_10183a48` that `FUN_100316e0` ignores) before `FUN_100316e0` looks for a sound system,
so the draw happens with sound off (`-s`) too. The port drew it only inside the attached
sound runtime, and its `direct` path (the player's cockpit weapon sound, `FUN_1001bfc0`) not
at all. `Simulation::queue_sound` now takes the draw in request order whether or not a runtime
is attached, for every `FUN_100319f0` request within hearing (`FUN_10031d60` of the distance
positive), every cockpit weapon sound, and the three cockpit calls that draw first
(`FUN_10031830`, `FUN_10034ff0`, `FUN_10035010`); `FUN_10031960` draws nothing
(`native_sound_draws_rate`). The TSK emitters (`FUN_10031ac0`) draw only with a sound system,
as before.

With that, the first seven draws match value for value. The Mad Dog comes online at tick 1329
(7.34 s) on both sides, turns toward the player and stops without firing; 30 s idle runs on
both sides show the same states: attack until tick 1453 (the port within one 9-tick step), state
8 at tick 4528 (25.0 s) and the same walk away (65–315 units apart at 26–29 s). Later draws
diverge by frame rate: `0x10023489` draws `RNG(2)` every frame until it rolls a 1, and the
original runs about 2.5 ticks a frame against the scripted port's 9.
Test: `original_sim_main_handover` (the cursor is 4 after the first update, the Mad Dog online
at 7.34–7.64 s, no heat), and `native_sound_runtime` (the draw rules and the sim's draw without
a runtime). The change moves every later draw, so `original_play_runtime`'s self-destruct check
was restated: the wreck's burning (the 0x0d explosion plus `FUN_1001c1d0`'s `RNG(100) < 0x15`
effects) takes the Kit Fox's side torsos from 32 armor to about 0 in the 10 s exit window, so
whether the last zone goes depends on the draws; the check now requires that nothing detaches
within 8 s of the death, which ×1 armor fails (a zone went 2.25 s after the death).

**The wreck break-up (`FUN_1000cc40`).** The port reported this function's requests and dropped
them. A destroyed mover's wreck (power state 4) breaks up:
- when a mover walks into it (`FUN_1000c190`, `0x1000c2ab` / `0x1000c449`, on the candidate);
- when it touches something itself (`0x10019ea4`), or lands faster than 5.38 units a tick
  (`0x1001a204..0x1001a221`, the unsigned compare with `0xc0ac4ec0`). Both return before the
  position is committed (`0x1001a350`), the snap and the falling damage. A slower landing only
  settles it; the port had requested the break-up on every landing.

`FUN_1000cc40` (outside network play, or for the local player's own wreck) runs `FUN_10015940`
on the model with `LAB_10026660` and 999, so every located part flies as a chunk and the
unlocated nodes vanish; sets mover `+0x10d` bit 0; and plays 0xb5 at the wreck. Bit 0 has two
readers: `FUN_1000c190` skips the mover as a candidate and `FUN_100196a0` returns at once
(`0x100196d1`). `Simulation::shatter_wreck` does this for NPCs (through the NPC physics callback,
at the native point) and the player. The player's physics now also follows `FUN_100196a0`'s
entry: a grounded wreck (power state 4 with `+0x78`) and a broken one have no physics, and
collision runs in power state 4 as well as 2. A network respawn puts the player's broken model
back (`FUN_100238a0` builds a new one). Tests: `npc_physics` (hard and soft landings, contact,
refused break-up) and `original_native_ai` (an AMY wreck landing hard, and the player walking
into one).

## Velvet Hammer: escorting the hover limousine (MAROSCN1, 2026-10-23)

The campaign mission MAROSCN1 (Morges, "Velvet Hammer") has the player meet a hover limousine
carrying Aide-de-Camp Josel Fetladral at the HQ bunker (nav XI) and escort it to the Opera-Plex.
Two hands-off scripts run it on both sides (`run_original_script.py --mission maroscn1 --sound
--until-exit`, the port with `--keep-userstar`):
- `tools/compare/maro_limo_idle.script`: no input at all.
- `tools/compare/maro_limo_autopilot.script`: full throttle and TOGGLE_AUTOPILOT once the reactor
  is online; the autopilot does the walking.

The MTBL orders explain the idle run. The limo (team 5) holds at its start (order 17) until the
player's team completes order 15, reaching `marogou3`; then it holds 10 s (order 16) and drives
its fifteen-nav route `marogl00`..`marogl14` backwards. The enemy teams likewise wait for the
limo's progress or the player's arrival at `marogou1`/`marogou4`. The player's team has a 1500 s
limit, and orders 1 (rendezvous), 6 (escort) and 10 (return to nav Pi) are mandatory.

**Idle (600 s).** Nothing moves on either side: the limo stays at (-24500, -39500), the enemies
stay shut down, and at 300 and 600 s all twelve movers have the same AI state, power state,
position and heading in both games. The mission can only end at its 1500 s limit.

**The player's 'Mech was wrong.** The original's weapon records were the Timber Wolf's
(22, 22, 23, 23, 24, 10, 26, 0, 0, 10), not the Nova's. The disc's `USERSTAR.BWD` names
"nova"/"nva00std" but its record holds MEK id 76 (TBR00STD) and model 31 (NOVA.BWD); its two
lance mates likewise carry WHK00STD and WHM00STD on Summoner and Stormcrow bodies. SimMain loads
the player as `FUN_1003bb70` loads every mover, by the numbers, so the original flies a Nova with
the Timber Wolf's loadout and walk 5 (the Nova's 675 clearance, against the Timber Wolf model's
550). `mech2 play` took the MEK named on its command line, which also skewed the earlier YELLSCN1
comparisons. With `--keep-userstar` (and in `sim-main`) the port now takes the record's MEK id and
model; the weapon records match in order.

**Autopilot.** With that fixed, both sides complete order 15 at 42 s (port 41.9), the rendezvous
at 44 s, and the limo sets off at 52 s; its route and the order table (new `ord=` probe and
telemetry field: each team's current order and status digits) agree to the second through 210 s.
Three port faults showed up on the way, each fixed:
- **Order statuses at mission start.** The port reset every order to 3 (`FUN_1000b500`); that
  function is the network respawn's (`FUN_100238a0`). An order keeps its load status (7 bound,
  else 0) until `FUN_1000aa00` first finds its conditions met. Results were unaffected; the
  tables now match digit for digit.
- **The autopilot's probe length.** `FUN_10020490` sizes its obstacle probe from mover `+0xf4`
  (`|v| * 0.12987`, at least 0.3). The player's AI record never received its velocity, so the
  walk probed 1500 units ahead instead of about 5350 and met the first corner 2.5 s late.
- **The avoidance side.** `FUN_10020940` picks the side from the hit node's world sphere centre
  (`+0x34..+0x3c`); the port used the hit mover's or GT's record position, and for a building the
  mover's own position, so the side followed the heading alone. At the 72 s corner the original
  turned right and the port left.

After these the player's track stays within about 1.7k units of the original's through 120 s and
orders 8 and 16 complete within a second of the original's (89.8/91.1 s, 128.5/129.1 s). Both
players end up stranded on a rooftop (y 11046 in the port at 185 s, y 13572 in the original at
274 s). In that first original run the team-7 'Mech (mover 11) closes to 4400 units at 228 s
without firing, shoots first at 252 s, and the limo finishes its route at 309 s (order 6 succeeds;
the mission stays open because order 10, the return to nav Pi, is never reached). The port's mover
11 instead destroyed the limo at 217 s (order 6 fails, mission failed).

### The open items, closed (2026-10-23)

**The limo's fate follows frame cadence, on both sides.** Two more original runs of the same
script ended differently from the first: the player stays on the ground, is hit from 214.7 and
212.6 s (19 and 17 hits) and destroyed at 233.1 and 240.5 s, and SimMain exits with the escort
unsettled (`mw2msn.cfg` status 0, end -1; MW2CAR.CFG team losses 1). The port is
deterministic at a given step, so `mech2 play --step S` (simulated seconds per update; 0.05 by
default) was added to sample it. With the same script every step size gives the original's
order times within a second (order 15 at 41.6..41.9 s, the rendezvous at 43.6..43.9 s, order 8
at 89.6..90.0 s, order 16 at 127.9..128.6 s), and then:

| Update step | Limo | Mission |
|---|---|---|
| 1/20 s (default) | destroyed at 217.4 s | failed |
| 1/30 s | destroyed at 153.9 s | failed |
| 1/35 s | completes its route at 307.3 s | open; player stranded on a rooftop (y 11046) |
| 1/40 s | destroyed at 296.7 s | failed |

At 1/35 s, the original's average frame under Wine (8800 frames in 248 s), the port ends as the
first original run did (309 s, player on a rooftop). The mechanics agree where they can be
checked: with `MW2_CIF_RNG` the shim now also hooks `FUN_100154a0`, the line of sight that
`FUN_10023460` tests after the skill draw (`0x10023489`), `RNG(3)` (`0x100234e2`), the metrics
(`FUN_100138c0`) and the weapon choice (`FUN_10023570`: range from `FUN_100155b0`, heat plus the
weapon's under 65, `FUN_10041a40` state 1, the cooldown draw at `0x1002362e`). In the third
original run mover 11 reached the line test 11 times and was blocked 9 times; in the port's
default run it reached it 40 times, 38 blocked, and the two clear shots killed the limo. Where an NPC stands when its
line clears decides the escort; no logic difference was found.

**Lance mate 1 is cadence too.** The obstacle side `FUN_10020940` now logs as `side` lines on
both sides (shim call hook at `0x100205bf`, `MW2_AI_TRACE` in the port), and the decisions
match: the same hit nodes and sides for the player at ticks 2764/2769 and 8185/8181, mover 2 at
3918/3891, mover 10 at 9893/9801 and mover 0 at 13031/13104. Mover 1 picks the same node
(40966, 3802, -36507) and side +1 at tick 3128 in the original but 3294 in the port: its
`FUN_10020490` probe runs every 181 ticks from a phase set at activation, 15 ticks later in the
port, so it meets the building one probe later. `FUN_10020490` and its bearing test
`FUN_10014070` match the port line for line. The original's own lance mate 1 differs by 40k
units between runs by 90 s: in the first and third runs it lingers near its start (in the third,
the one with the side hook, it holds avoidance side +1 from 47 s to 110 s); in the second it walks
the port's track to within 0.8k units through 90 s. The
port's default run has the same kind of episode later, side -1 held from 106 s to 217 s along a
wall west of the player; at 1/35 s it follows the second original run within 1..3k units
through 105 s.

**YELLSCN1 with the corrected loadout.** Rerun on the port against the original's `win_gankem`
probe: the player carries the record's Timber Wolf weapons in the original's order (22, 22, 23,
23, 24, 10, 26, 0, 0, 10), and at every 30 s mark through 300 s all seven movers have the same AI
state, power state, position and heading as the original's, with no hits taken and no mission
end on either side.

**The time-out.** `maro_limo_idle.script` run to the end on both sides (`--until-exit
--max-seconds 1660`, the port for 33201 updates): the player team's 1500 s limit ends the mission
on both. The original sets the team result to 4 at 1500.08 s, `DAT_10184848` at 1503.11 s once
the cockpit message has finished, and `ATI3DCIF_Term` comes at game tick 273879 (1513.15 s; the
launcher's 1505 s is wall clock). The port reports "mission time exceeded" at 1499.95 s and
exits at 1513.1 s. (These are game seconds of 181 ticks. Since the viewer runs real time at the
timer's 181.998 Hz, below, the port's time-out comes at 1491.75 real seconds and its exit at
1504.85 s, and the original's teardown tick is 1504.85 real seconds too.) Both `mw2msn.cfg` files read `(3, 0, 1500, 4)` with every objective unfinished,
the two MW2CAR.CFG files agree field for field, and the debriefs are identical (0 honor).

**The hangar interior.** In the first original frame the 'Mech hangar the player starts in
(`TL1MKHGR.WTB`) is black, and the port drew it dark blue (0, 0, 60), MARO_NI's index 4. The
original rewrites every queued polygon's word through `LAB_1002a0c0` before drawing it, and for a
mode-0 face that word's palette index is `(light << 4) | (colour >> 4)`: attr `0x0004` is palette
0 (rasterizer-observations.md has the whole table). A one-frame primitive log from the shim
(`MW2_CIF_PRIMS`) shows the hangar faces submitted with colour (0, 0, 0) and its three `0x0030`
faces with palette 3, while the new `probe pal` line shows index 4 of the float table at (0, 0,
60). `native_texture_face_attr` now follows the hook for every mode, and the hangar interior in the
port's 60 s frame is black like the original's (109618 black pixels against 138348; before the
fix 101k pixels were (0, 0, 60)). Separately, `render_sky_and_horizon` clears to black when binding 0x18c or
0x108 has no image: `FUN_1002c500` returns 0 and leaves its outputs, which start zeroed
(`DAT_100e4ed0..`, uninitialised data), where the port used `palette[PLNT +4]`.

**The fire, the smoke and the mission-start palette (closed the same day).** A second
primitive log, now with each texture's hash (`A9FIR202`, `A9SMO308`, `A9SMO605`, `SPCOP001`
and so on, matched against every CEL), placed the three remaining differences:
- The fire beside the hangar door is `fir1_3`, a single quad (class 0x10, 4x scale) that
  faces +z. The original turns every class 0x10 and 0x60 node toward the camera at the end
  of each camera update (`FUN_1002dbd0`; rasterizer-observations.md), so it never shows its
  back; the port's back-face test dropped it. `face_scene_sprites` now does the same, and the
  10 s frames show the fire and the yellow strip beside the strut on both sides.
- The black-against-green area above the street is the textured sky. Both games draw
  `SPSKY014` there (the original's first primitive is the full-width sky quad, unlit), and it
  scrolls once per rendered frame (`FUN_10027760`), so by 60 s the original's 35 fps have
  moved it further than the port's 20 updates a second (see "Sky shade after the bridge
  opens"). At 10 s both show the same green patch, and the port's 60 s frame at `--step
  0.0285714` is dark there like the original's.
- The mission-start palette: the original shows ALLBLK on slot 16 and leaves the flat-face
  float table zero until the first day-phase fade ends (frame 65 on MAROSCN1); the port
  started on slot 0 with the table filled, and rebuilt the table on every fade step, which
  the original never does (terrain-observations.md, "Two palettes"). The viewer now follows
  the original.

The original's very first frame also lacks the floor and the far geometry; that is not
investigated here.

**Cockpit art.** `FUN_1003bb70` reads CPTF / PITF / VPTF / HUDF only from the model of the mover
whose `+0x10` is 0 (`0x1003c625..0x1003c790`), so the cockpit and paperdoll follow the record's
model (NOVA.BWD), not its MEK (TBR00STD). The port took them from the MEK's chassis; it now
passes the player's model to `load_cockpit_resources`, and the Nova paperdoll and struts match
the original's frame.

Probe and telemetry additions for this comparison: `ord=` (order runtime), `tnav=` (the
position of the player's nav target) and a one-time nav table line (`probe navs` / `navs`).


### Played to success with cheats (2026-10-23)

`tools/compare/maro_playthrough.script` plays Velvet Hammer to its win on both sides with the
cheats instead of combat:
1. BLORB (invulnerability) at 1 s; full throttle and the autopilot at 9 s.
2. At the rendezvous (orders 15 and 1 at ~42/44 s) the autopilot goes off and three `E` + GANKEM
   rounds kill mover 10, the only enemy awake by then (order 17).
3. `n` selects Nav Pi (the autopilot skips navs already reached, and the player starts inside
   Pi, but it keeps a nav chosen by hand), the autopilot walks the street back, and at 85 s it
   goes off on the straight: the walk ends against a wall 7 km from Pi, inside its 10 km radius.
4. From 109 s, `E` + GANKEM every 2 s kills each enemy as its MTBL orders wake it. Shut-down
   movers (power state 3, `+0x14 & 0x10`) are off the sensors and cannot be targeted, and the
   vehicles that wake at ~267 s must die before they power up and close on the limo.
5. The limo reaches the Opera-Plex and orders 6, 9, 13 and 10 (the hangar) complete together.

| Order | Original (real s) | Port (s) |
|---|---|---|
| 15 marogou3 (starts the limo) | 41.85 | 41.70 |
| 1 rendezvous at Nav Xi | 43.73 | 43.60 |
| 17 mover 10 destroyed | 47.30 | 47.10 |
| 11 (nav) | 103.54 | 103.40 |
| 2, 3 movers 3 and 4 destroyed | 120.70, 122.66 | 120.60, 122.60 |
| 18 mover 11 destroyed | 204.74 | 204.60 |
| 4, 5 the four vehicles destroyed | 270.65, 276.66 | 270.60, 276.60 |
| 12 "Destroy All Enemy Units" | 278.55 | 278.45 |
| 6 escort, 9, 13, 10 Nav Pi; mission succeeded | 304.91 | 304.50 |

Both write `mw2msn.cfg` `(4, 0, 306, 2)` with all four objectives successful, the two MW2CAR.CFG
files agree field for field (4 enemy 'Mechs, 4 vehicles, no hits taken), and the debriefs are
identical (8000 honor).

**The clock.** The first original run of the script drifted: every kill landed 0.5 to 1.7 s
later in game time than the keys, and a vehicle that survived its round long enough to drive at
the limo blew up 4.6 km from it; the limo died 1.8 s later, credited to the player as a friendly
kill, and the escort failed at 278 s. The launcher types on the wall clock, and the original's
tick clock is a Miles timer at 181.998 Hz (physics-movement-observations.md), not the 181 ticks a
second the game's own conversions assume, so a script's key at 270 s arrives 1.5 game seconds
later than the port's did. The viewer now converts real time at the timer's rate, and the
comparers divide the original's ticks by 181.998; with that and 2 s kill rounds the order times
above agree within 0.4 s.

## Pyre Light: the chemical plant and the firebase (YELLSCN1, 2026-10-23)

The first Clan Wolf mission has three mandatory orders for team 0: destroy the Chemical Plant at
Nav Epsilon (order 6, MTBL group yellare6: seven GT chunks of 15 to 50 hit points), inspect the
Firebase Wreckage at Nav Zeta (order 7, group yellare5, a GT with 0 hit points) and reach the
dustoff at Nav Eta (order 10, once script order 14 sees 6 and 7 done).
`tools/compare/yell_playthrough.script` plays it to success on both sides with LEMMY
(invulnerable, unlimited ammunition, no heat) and keys only, no lance orders (this is the first
version; its plant attack was replaced by a sweep on 2026-10-24, see "Pyre Light, revised"
below):
1. Full throttle and the autopilot at 9 s; autopilot off on arrival at Epsilon (order 8, 73 s),
   standing at (321599, 255146) facing 201 degrees.
2. `\` turns group fire on (DAT_1018e960 starts at 1, single fire). The trigger latches, so
   every volley is a Space tap. With the torso at its -15 degree twist limit the aim ray lies on
   the Processor; its explosion destroys the Exhaust-Transferal, Exhaust-Piping and
   Coolant-Piping with it. At the +15 limit the volleys go through the near Coolant into a
   second one. A 0.23 s Right hold turns the legs ~16 degrees onto the last Coolant; holds of
   0.15 to 0.31 s all hit it (order 6 at 89 s). The twist limits make the aim independent of
   key timing; FEET_TO_TORSO is no help, because its first press compensates the torso by
   the heading change since DAT_101808f4, which only the active centring path writes
   (0x1001ac7b), and so swings the twist past the limit.
3. Autopilot to Zeta; at 178 s it goes off on the straight, a 0.25 s Left hold puts the
   reticle on the wreckage, and `q`, `q`, `i` inspect it (order 7). `t` and `e` never select
   an object without `+0x14 & 0x1400` unless DAT_10180c30 is set, and FUN_1001db40 runs the
   validators before it sets that flag, so only the second `q` targets the wreckage.
   INSPECT_TARGET then designates it inside its radius + 20000.
4. `n` three times selects Nav Eta (the cycle runs 0x400 -> 8 -> 9 -> 10) and the autopilot
   walks there: orders 10, 21 and 22 and the mission succeed together.

| Order | Original (real s) | Port (s) |
|---|---|---|
| 19 leave yellst01 | 27.97 | 27.78 |
| 5 yellgou2 | 49.46 | 49.10 |
| 8 Nav Epsilon | 73.42 | 73.07 |
| 6 Chemical Plant destroyed | 89.26 | 89.19 |
| 4 yellgou1 | 169.48 | 169.53 |
| 7 firebase inspected, 14 | 183.19 | 183.06 |
| 9 Nav Zeta | 189.77 | 189.73 |
| 10 Nav Eta, 21, 22; mission succeeded | 246.52 | 246.65 |

The `mw2msn.cfg` files agree record for record except the dustoff's status second (247 vs
248: the two times straddle a whole game second), and the debriefs give 5000 honor on both.
MW2CAR.CFG differs in shots (170 vs 175) and hits taken (45 vs 43). The shots part a few per
burst (85 vs 88 after the first, 49 vs 48 in the second, 36 vs 39 in the third): a weapon
whose recycle ends near a 0.5 s tap is ready or not depending on the frame boundary.

**Fixed: terrain on the world ray.** The first run on the original failed: at 27.41 s its
autopilot steered right (rudder 204.8 for each of FUN_10020490's four probes that hit, throttle
1/256), stopped against a hill at (348800, 7130, 317560) and went round it, while the port walked
straight over and was at Epsilon 4.6 s sooner, so every later key of the script, written on the
port, came at the wrong place. The hill is a type-5 terrain object (917513)
with OBJ flag 0x800, and the port's `native_world_ray` skipped every `+2 & 0x800` obstacle.
`FUN_10010940` has no such test: it walks the object list at `DAT_1017f6a0 + 0x10`, skips only
`+3 & 1` parts by the self selector, takes the sphere hint (`FUN_100299e0`) and dispatches on
`+0x24` (`FUN_10010bb0`, tables `0x1017f728`/`0x1017f72c`). The 0x800 that marks type-4 nodes is
in node word `+0`, and type 4's callbacks (`0x1000dcf0`, `0x1000dd00`) return 0. With the test
removed, AI probes, the aim ray and shots hit hills; the port's first non-passable probe hit is
at 27.35 s.

**Frame step.** The hill contact then decides the route. At the scripted 0.05 s step (9.1
ticks) the port's bounce off the slope differs, and it leaves the hill ~3000 units off the
original's track. The original ran 4.19 ticks a frame there (3.6 to 4.8; 3.03 over the whole
run), and with `--step 0.023` the port tracks it within 15 to 220 units from the hill to the
stop at Epsilon. The script is meant for that step; `tests/cheat_playthrough_test.py` runs it
so, and Velvet Hammer at 0.05 s (still won at 304.50 s with terrain on the ray). Optimized builds
of the test render every update, as `--shot-dir` comparison runs do: the frame sets the movers'
representations, whose parts the collision tests, and without frames Pyre Light ends at
246.86 s instead of 246.65 s; Debug builds skip the frames (`--no-render`).

**Diagnostics.** The viewer's telemetry line now ends with the torso pitch, the aim ray's
origin height, the reticle pick of the latest update (`pick=`, 0 when the ray hit nothing a
target can be) and the destructible structures that have lost hit points (`gt=[id:hp ...]`).

## Flame Tongue and Blade Splint (ORANSCN1, TEALSCN1, 2026-10-24)

The second and third Clan Wolf missions, played to success on both sides with LEMMY and keys
only, as Pyre Light was. Run the port at `--step 0.01326`, the original's ~2.4 ticks a frame
in both missions, and the original with `--until-exit`. Since 2026-10-25 Flame Tongue runs at
`--step 0.0135`: with the HQ turrets' ten weapon records (below, "Jade Falcon campaign") the
autopilot's turn past them at 175 s falls the other way at 0.01326, and the dustoff comes 7 s
late, while 0.0128, 0.0130 and 0.0135 all keep every order within 1 s of the original (0.0135
within 0.08 s, the pumping station included).

**Flame Tongue** (`tools/compare/oran_playthrough.script`): destroy the Pumping Station at Nav
Alpha (order 1, GTs 17 to 20), the Hardened HQ at Nav Beta (order 2, GTs 0 to 6), then the
dustoff at Nav Gamma (order 10, once 1 and 2 are done).
- The autopilot runs towards Alpha. At 47 s the player stops and turns about 29 degrees
  right. Within 5.6 degrees of an axis a walk keeps the other coordinate exactly:
  `FUN_100196a0` zeroes a velocity component under 0.0625 units a tick, and at ~2.4 ticks a
  frame a component under 1.17 a tick never gets past that. The player walks west, stops
  ~3k east of the station and fires with group fire at torso twist 0, -15 and +15.
- The torso keeps +15 for the rest of the mission. A twist held past its limit winds up,
  and a short opposite tap then does nothing (port behaviour; the script avoids it).
- The autopilot heads for Beta. At 141 s the player stops, turns to ~181 and walks
  south, stopping ~18k north of the HQ. A 0.23 s Left puts heading + 15 on the Hardened
  HQ. Every HQ section is a chunk under it, and its destruction flags them all destroyed
  in the same frame, whatever their hit points (the original's GT log). The autopilot by
  Beta reaches the dustoff.

| Order | Original (real s) | Port (s) |
|---|---|---|
| 5 oranGOU1 | 29.24 | 29.21 |
| 8 Nav Alpha | 48.40 | 48.36 |
| 1 Pumping Station | 77.90 | 78.83 |
| 15 orangou3 | 130.92 | 130.86 |
| 2, 4 Hardened HQ | 161.66 | 161.61 |
| 9 Nav Beta | 175.55 | 175.54 |
| 14 orangou2 | 225.91 | 225.94 |
| 10 Nav Gamma; mission succeeded | 254.37 | 254.37 |

The results files agree except the station's status second (78 against 79). Both debriefs
give 5000 + 250: the lance killed one enemy 'Mech on each side, though not the same one (the
original's optional order 11 at 234.71 s). Player shots were 590 and 594.
- **Pumping station.** At twist 0 the original's two laser pairs hit Pump-E 18 and Pump-F 19,
  13 a volley each. The port's second pair passes between them: the port stands 170 units
  south and faces 1 degree further north.
- **HQ.** An earlier sweep of all seven sections ended between 168.9 and 173.7 s in four
  original runs and at 178.9 s in the port. A destroyed section's ruin (`SAAHDHQC`, a type-7
  heap up to y 837) joins the ray list the frame it dies, in the original
  (`MW2_CIF_PROBE_NODES`) as in the port. The original's `0x1000df20` takes the first polygon
  hit, as the port does.

**Blade Splint** (`tools/compare/teal_playthrough.script`): inspect the Power Converter in
Zoetermeer (order 2, GT 217), then destroy it (order 22). Order 20 fails the recon if the
converter dies undesignated. Then the dustoff at Nav Delta (order 15, which order 8
reveals); order 25 defends the dropship just west of the converter.
- `n` twice selects Beta and the autopilot crosses the city. The player stops at 146 s and
  waits for the ambulance (GT 13 drives a ~120 s loop and comes down the x = -600 street at
  155 s). Then it walks north to z ~ -3000, turns to ~90 and walks east between the blocks
  until a building stops it at (31850, -2965), north of the converter.
- A ~1.1 s Right faces the converter. `q`, `q` and `i` inspect it, group fire destroys it,
  four `n` reach Nav Delta and the autopilot walks the 270k there.
- With the first script the ambulance met the player on both sides, about 700 units
  apart, so the routes differed by 3.3k and the dustoff by 1.8 s. Hence the wait.

| Order | Original (real s) | Port (s) |
|---|---|---|
| 1 tealgou4 | 40.37 | 40.38 |
| 10 tealst21 | 104.12 | 104.05 |
| 13 Nav Beta | 146.14 | 146.03 |
| 2, 19, 20, 23, 24 converter inspected | 194.65 | 194.60 |
| 3, 8, 22 converter destroyed | 197.50 | 197.39 |
| 11 tealst41 | 285.35 | 285.61 |
| 15, 25, 26 Nav Delta; mission succeeded | 367.83 | 368.08 |

The results files agree except the dustoff's second (369 against 370). The original's lance
destroyed two team-4 'Mechs late (335.7 and 365.1 s), so its debrief gives 5500 against
the port's 5000.
- **Open: enemy missiles.** The player took 123 hits in the original and 424 in the port,
  nearly all of the difference from team 4's LRM 15 salvos during the walk north.
- The two sides launch about as many missiles: 246 kind-3/4 spread draws (`0x1004237d`) in
  the original against 274 missiles in the port by 300 s. They also run about as many fire
  line tests: 480 against 471, with the same clear/blocked split per 50 s.
- But the port's missiles hit far more often: 44 of 60 between 200 and 250 s, where the
  original took at most 5 hits. NPC lock and guidance (`npc_slot_locked_`, `FUN_10043090`)
  are the suspects; this is not resolved.

**Fixed: two movers met in one update.** At the ORANSCN1 drop all three 'Mechs land on one
point. In the port the second lance mate broke up at 9.6 s from collision head damage; in the
original all three walk off. `FUN_100196a0` keeps the first contact's position unless its two
`FUN_1000bd50` calls report different obstacles, and a mover contact reports none. The port
compared object ids, so a 'Mech that met two movers went back to its start and kept the
doubled response. It never landed below clearance, so its vertical speed never zeroed and
grew by gravity each update (`docs/physics-mover-collision-observations.md`).

**Fixed: the player's `+0x7c` and the second call.**
- The persistent-peer guard lets an NPC meet the player at the exact tangency the player's
  own contact left. The NPC pass never received the player's `+0x7c`.
- After the second call the port put back the first call's peer, normal and effect target.
  The original keeps the last mover met (`+0x7c`, `local_60`) and the last contact's normal
  (`DAT_1017f7a0`).
- `FUN_1000c190` compares the unrounded x87 distance with the radius sum, and rounds the
  contact position to float once.

With these fixes the drop's push-off matches the original's frame 662 to within about 50
units: mate 1 stays and mate 2 is pushed 794. Before, the player was thrown 1.1k back and
550 up and spent 1.6 s in the air. The autopilot track to Gamma closed from 0.9 to 1.4k
units to 215 to 680.

**Fixed: script taps.** The port held a scripted tap for two updates (0.027 s at this step,
0.046 s at Pyre Light's), while `run_original_script.py` holds it 0.1 s. GAMEKEY commands fire
on key release (`FUN_10037050` queues the key word on WM_KEYUP), so every command came early on
the port, and continuous controls (twist, tilt, legs) moved differently. Taps are now held 0.1 s
of script time. This was the Pyre Light shot difference: the rerun below fires 620 shots on both
sides, against 170 and 175 before.

**Pyre Light, revised.** With the corrected taps the port reached Nav Epsilon 0.8 s later and
stopped ~800 units off. Enemy mover 5 then charged and shoved the player, so the last Coolant
survived. In the original mover 5 keeps ~15k away; the two diverge from ~60 s, when the port's
mover 5 jumps (y 5569). An original rerun of the old script also failed: it stopped facing 206
instead of 201 degrees and missed the Processor. The stop heading varies by a few degrees from
run to run on both sides (the hill bounce).

The script now sweeps the plant: torso at -15, 0.2 s Left, ten short Right taps with volleys,
the torso to +15, six Left taps back. It succeeds on the port at steps 0.0215, 0.023 and
0.025; the rest of the script moves 35 s later.

| Order | Original (real s) | Port (s) |
|---|---|---|
| 19 | 27.91 | 27.83 |
| 5 | 49.34 | 49.86 |
| 8 Nav Epsilon | 73.29 | 73.83 |
| 6 Chemical Plant | 113.68 | 113.60 |
| 4 | 205.07 | 204.70 |
| 7, 14 firebase inspected | 218.18 | 218.11 |
| 9 Nav Zeta | 224.94 | 224.76 |
| 10, 21, 22; mission succeeded | 281.61 | 281.70 |

The results files agree record for record, every status second included. Shots are 620 on
both sides; hits taken are 62 and 45.

**Diagnostics.**
- The shim's probe takes `MW2_CIF_PROBE_GT` (GT hit points and flags) and
  `MW2_CIF_PROBE_NODES` (ray-list nodes near a point) (`docs/original-capture.md`).
- The port prints a one-time `targets` line (the player team's order targets) and, with
  `MW2_TRACE_OBJECTS=id,...`, task-driven object positions.
- `MW2_COLLISION_TRACE` adds NPC contacts and collision damage. `MW2_FIRE_TRACE` now
  covers the player's shots.
- `tests/cheat_playthrough_test.py` replays all four scripts. Debug builds run without frames
  and skip Blade Splint: without the per-frame representations its autopilot reaches Nav Beta
  1.4 s late, before the script's stop.

## Jade Falcon campaign: Silent Thunder, Arkham Bridge, Mirror Cage (2026-10-25)

The first three missions of clan 1's campaign (`0x10078bc0`: PINKSCN1, GREESCN1, RED_SCN1)
played to success on both sides with the game directory's USERSTAR.BWD. Launch the original as
`--mission pinkscn1` (likewise for the others) with `--sound --until-exit`. Each mission runs at
its own cadence on the original; the port's `--step` follows it (the probe's ticks per frame):
3.0 on Silent Thunder, 3.3 on Arkham Bridge, 2.8 on Mirror Cage.

| Mission | Script | Step | Original success (real s) | Port (s) | Worst order |
|---|---|---|---|---|---|
| PINKSCN1 Silent Thunder | `tools/compare/pink_playthrough.script` | 0.0165 | 249.90 | 250.11 | 0.21 |
| GREESCN1 Arkham Bridge | `tools/compare/gree_playthrough.script` | 0.018 | 120.00 | 119.86 | 0.21 |
| RED_SCN1 Mirror Cage | `tools/compare/red_playthrough.script` | 0.0152 | 166.60 | 166.36 | 0.23 |

Test: `original_falcon_playthroughs` (`tests/falcon_playthrough_test.py`, the cheat
playthroughs' harness) replays them against these order times (±1 s; Silent Thunder's
Communications Array order ±2 s, below).

- **Silent Thunder.** The autopilot runs east towards Nav Alpha. The script:
  - stops 11k short of Alpha, since a stop on its 10k radius decides order 10 either way;
  - turns onto the HPG Uplink and destroys it from 31k (order 1; its three HPG children go
    with it);
  - lets the autopilot walk south to Nav Beta, stops 30k short, and sweeps the torso from -15
    in five 0.15 s `.` taps with volleys between, destroying the four Communications Arrays
    (order 2);
  - lets the autopilot reach the dustoff at Nav Gamma.

  A 0.15 s twist tap turns further at a higher frame rate. `FUN_10038aa0` adds
  `3 * elapsed << 3` to the key's velocity at every poll, so the same hold turns the torso
  twice as far at 2.9 ticks a frame as at 5.2. At the middle stop that leaves a degree
  between the sides (-8.3 against -9.3). Which array a volley strikes follows it, so the last
  kill moves by about a second.
- **Arkham Bridge.** Destroy all five enemy 'Mechs and defend the Industrial Plant.
  - **Targeting.** NEXT_TARGET (`t`) cycles 'Mechs by index. A mover's sensor flag 0x1000
    lifts the 175k gate, and after a kill the invalid target restarts the cycle at 'Mech 0. So
    three presses pass the two lancemates and select the lowest live enemy, and GANKEM
    destroys it.
  - **Order of play.** Enemies 3 and 4 die at the start. The autopilot crosses the western
    mountains towards Nav Kappa while the other lances burn the farms. Enemies 5, 6 and 7 die
    at 104 s, before enemy 5 reaches the plant.
  - **Ending.** On both sides the autopilot circles in a basin when sent to Nav Theta or the
    dustoff, so ICANTHACKIT ends the mission.

  E (TARGET_NEAREST_ENEMY) takes alliance-1 objects too: here the Falcon-Dropship GT.
- **Mirror Cage.** The autopilot runs towards Nav Zeta and stops 14k short of the enemy
  Dropship (mover 10). A 0.15 s Right puts the reticle on it, `q` `q` targets it and GANKEM
  destroys it (order 1). The autopilot then walks by Zeta to the dustoff at Nav Eta.

  Shooting the Dropship down instead took 139 to 147 s on the port at the original's cadence:
  enemies walk into the line of fire. Near Zeta the original's autopilot stops dead against
  the static `v-1mined` object (262147, type 7) for 22 s, where the port's slides off it. The
  script avoids that spot.

**Port bugs found and fixed by these runs:**
1. **Ground target positions** (`docs/ai-mission-observations.md`).
   - The AI aimed at a GT chunk's foot; `FUN_10025970` gives the ray node's centre, read live.
     On Arkham Bridge the enemy lances' shots met the ground short of the church and the
     attackers stalled; on the original they destroy the church, the suburbs and the farms in
     turn.
   - A chunk under hidden rubble is no target (`FUN_1001d600`, -8). A task-moved object
     follows its live translation, so the attacker of the flame object `0x41f` takes maneuver
     10 as on the original.
2. **Weapon records of legless movers.** Class 3 (turrets, dropships) has ten records
   (`FUN_10021b80`), class 7 none (`FUN_10021ff0`).
   - The weaponless Mirror Cage Dropship was never "exhausted" (`FUN_10020b50`). It answered
     its own enemy-sighted event, entered combat and steered at the player; the original's
     keeps state 0 with the event left posted.
   - Turrets now try ten records per fire attempt.
3. **Kind-2/7 collision follows the drawn level** (`docs/physics-terrain-contact-observations.md`).
   - `0x1000df20` tests the node's current WTB at its `+0x0c` positions. Those are local until
     a draw transforms them, and the node starts on its last level.
   - On Arkham Bridge enemy 5's shots crossed the undrawn plant box (GT 0x2f) and destroyed the
     20-point section behind it, so the plant fell at 170.2 s; in the port the box absorbed
     them.
   - The renderer now reports each drawn object's level and the obstacles switch to it.
4. **The LOD pick was one level coarse.** `FUN_10029b30` keeps the last level whose threshold
   (times camera `+0xa0` = 2.0) is at most the depth. A threshold is where its level starts,
   and `native_mesh_level` drew and collided the next one. After the fix the probe's level
   switches on Blade Splint and Silent Thunder match the original's to a second.
5. **The player's think.** `FUN_100121b0` runs for the player (controller 0): as team 0's
   leader it consumes the lancemates' leader events, and a contact with an enemy mover gives
   the player's record state 3 against it (`FUN_100145a0`). The port skipped the player
   entirely.

**Effect on the Clan Wolf playthroughs.** Flame Tongue now runs at `--step 0.0135` (above). On
Blade Splint everything through the converter (197.5 s) still matches within 0.11 s, and the
last four orders and the success have a 4 s tolerance:
- The autopilot's turn north passes the team-4 Summoner (mover 12). That mover's route
  follows its RNG-driven maneuvers from 140 s.
- With the turrets drawing for ten records the RNG sequence moved. The Summoner now stands
  20k nearer the turn in the port, and its contact slows the turn (dustoff 371.0 against
  367.8 s).
- Superseded on 2026-10-27: with the AI aiming from its eye (below, "Plum Wine, Rust Heart,
  Trial 3") Blade Splint runs at 0.0135 with every order within 0.25 s and no wider tolerance.

**Probes added** (`docs/original-capture.md`): `gtpos=` with each chunk's ray node and current
level (`L<index>/<levels>`) and its first vertex; `ai=` (controller, AI flags, hostile, leader
event, AIT state counts) and `wn=` (weapon records) per mover; `lods=` (the camera's LOD
scale); `L`/`w`/`l` on the kind-2/7 entries of `nodes=`; `MW2_CIF_PROBE_OWNER`. Port:
`MW2_TRACE_AI_OBJECTS=1` (GT records with levels, NPC MEKs) and `MW2_TRACE_LEVELS=x,z,r`; the
`movers` lines carry the probe's `f` (with the sensor bits), `ai=` and `wn=`.

## Jade Falcon campaign: Bone Machine, Trial 1, Bouk Obelisk (2026-10-25)

Missions 4 to 6 of clan 1's campaign (`0x10078bc0[1][3..5]`: FUCHSCN1, CINDSCN1, RUSTSCN1)
played to success on both sides, launched like the first three (`--mission fuchscn1` and so on,
the game directory's USERSTAR.BWD). Each runs at its own cadence on the original: 2.8 ticks a
frame on Bone Machine, 4.6 on Trial 1, 2.3 on Bouk Obelisk.

| Mission | Script | Step | Original success (real s) | Port (s) | Worst order |
|---|---|---|---|---|---|
| FUCHSCN1 Bone Machine | `tools/compare/fuch_playthrough.script` | 0.01557 | 133.12 | 133.01 | 0.11 |
| CINDSCN1 Trial 1 | `tools/compare/cind_playthrough.script` | 0.0253 | 52.84 | 52.70 | 0.14 |
| RUSTSCN1 Bouk Obelisk | `tools/compare/rust_playthrough.script` | 0.0134 | 188.03 | 187.96 | 0.09 |

`original_falcon_playthroughs` replays them with the first three. The results files and
debriefs agree (Bone Machine 8250 honor, Trial 1 5250, Bouk Obelisk 2750 with the lancemate's
-4000); only Bouk Obelisk's one hit on the player differs (1 against 0).

- **Bone Machine.** Defend the firebase at Nav Gamma against four groups that deploy on their
  own timers (orders on every team matched the original to the second in an autopilot-only
  run). NEXT_TARGET reaches only deployed movers (object `+0x14` without 0x10) within 175k, and
  the allied turrets 8 to 11 are in the cycle. Killing team 2 releases team 5 (its order 4
  waits on team 0's order 3), and team 5 then attacks the turrets: in one original run it
  destroyed turret 9 at 163.9 s and the cycle landed one 'Mech further on. The script kills it
  as it deploys, and team 3 once it walks into range (it deploys 176k away). The fourth group's
  death fires order 6, which marks the 500 s defend order succeeded.
- **Trial 1.** The trial Hellbringer (HLB01STD) dies to GANKEM at 22 s; the 30 s defend order
  and its script end the mission. Left to fight, the Hellbringer's LRM 20 fired once in one
  original run and in none of 200 s in another, nor in the port's: its pick draws RNG(29)
  (`FUN_10023570`, a 14 s recycle). The autocannon and machine guns fired about as often on
  both sides (7 autocannon rounds in 200 s on the original, 7 to 9 in the port's two runs).
- **Bouk Obelisk.** The start puts the player on lancemate 2's back: both GPS positions are
  (20000, -8000). A mover contact is ground only in network play, so on both sides the player
  stays there, unable to walk or turn; jumping turns it but does not lift it free (below). The
  script destroys lancemate 2, runs the autopilot through the navs, kills groups 1 and 2 when
  they deploy at Nav group 5 (91 s) and group 4 at 162 s with the autopilot off (its nav is
  what NEXT_TARGET steps from), and the escort and the player reach Nav Phi. The escort's walk
  starts where its fight with enemy 7 left it. That had been 6.9k further back in the port,
  so its arrival (orders 15 and 9) came 0.9 s later. Since the AI's aim ray took
  `FUN_1000b670`'s exact setup (2026-10-26), it arrives at 172.05 s against 172.08 at steps
  0.0130 to 0.0135, except 0.0133 (176.4 s). The test runs 0.0134.

  In an earlier run without the kills the escort died at 205 s on the original and 299 s on the
  port: the attackers' routes are combat chaos (in the port enemy 3 lost a leg at 110 s and
  stood still for the rest of the run).

**Port bugs found and fixed by these runs:**
1. **Object alliances in Jade Falcon missions** (`docs/combat-fidelity-observations.md`,
   "Object affiliations"). A GT object's team is its `AFFL` clan, and `FUN_10019420` maps it
   through `DAT_10113e30`, filled from the STAR records' affiliation words (`FUN_100408e0`). The
   port took the alliance of the team with that number, right only when the player is Clan
   Wolf. Bone Machine's census showed it: 34 firebase objects friendly on the original,
   enemy in the port. The same lookup feeds the AI validators' alliance filters, the HUD
   target colour and the object kill statistics.
2. **LEMMY's jets** (`docs/physics-jump-controls-observations.md`). LEMMY and FLYGIRL set the
   player's control `+0x44` (`DAT_1008de94`), and `FUN_1001a530` then gives a mech without
   jets a three-jet pack. The disc's USERSTAR.BWD player carries the jetless TBR00STD loadout:
   on Bouk Obelisk the original's player turned on its jets on lancemate 2's back, the
   port's did nothing.
3. **Airborne yaw under the autopilot.** Airborne, `FUN_1001a530` clears the yaw target only
   with the autopilot off. After that jump the original's player kept turning at -14
   degrees/s for half a minute; the port's stopped. The port's jump starts 0.1 s earlier than
   the launcher's keystroke reaches the original, so it ends a few degrees further round and
   its leftover rate differs, and in the port the player later slid off the lancemate.

## Jade Falcon campaign: Umber Wall, Rogue Chariot, Trial 2 (2026-10-25)

Missions 7 to 9 of clan 1's campaign (`0x10078bc0[1][6..8]`: UMBESCN1, TAN_SCN1, HEIDSCN1)
played to success on both sides, launched like the first six. The original runs 2.6 ticks a
frame on Umber Wall, 2.97 on Rogue Chariot and 4.3 on Trial 2.

| Mission | Script | Step | Original success (real s) | Port (s) | Worst order |
|---|---|---|---|---|---|
| UMBESCN1 Umber Wall | `tools/compare/umbe_playthrough.script` | 0.0143 | 484.37 | 484.33 | 0.28 (order 14) |
| TAN_SCN1 Rogue Chariot | `tools/compare/tan_playthrough.script` | 0.01634 | 182.90 | 182.86 | 0.72 (order 12) |
| HEIDSCN1 Trial 2 | `tools/compare/heid_playthrough.script` | 0.0236 | 52.85 | 52.70 | 0.15 |

`original_falcon_playthroughs` replays them with the first six. The results files and debriefs
are identical (Umber Wall 8250 honor, Rogue Chariot 6750, Trial 2 5250).

- **Umber Wall.** Escort the hovertrain (object 0x42d, orders 1 and 10) to its 484 s arrival
  against six aircraft pairs and three 'Mechs. With the autopilot alone the aircraft destroyed
  it at 451.5 s on the original and at 416.5 s in the port (424.6 s after the fixes below):
  their fights follow the RNG, whose cursor drifts with the frame lengths. The script destroys
  each enemy as it comes within the 175k sensor range, with e (nearest enemy) rather than t,
  which steps through the lancemates and, after the last valid mover, into the objects, the
  train among them. The autopilot has to be off for each kill, since it puts its nav back as
  the target.
  - The walk east after Nav 1 runs at 93 degrees, where the z target (0.43 a tick) moves a
    stopped axis by 0.025 a frame, under the 0.0625 floor, so z stays at 20875 on both sides.
    The original's unlocked at 28.5 s on a 7-tick frame after a 0-tick one (frames 2113 and
    2114): a host stall the fixed step never has. The port walked 10k further north and reached
    Nav 2 (order 14) 5.8 s later at every step from 0.0138 to 0.0146. Half a second of right
    rudder at 26 s now gives both a z speed, and order 14 comes 0.28 s apart.
- **Rogue Chariot.** Kills at the navs with the autopilot off, then the reactor: destroying GT
  0x38 (object 1245185) destroys the five CoreHeatSinkArray objects (orders 1 and 4). The
  player's contact bounces off the terrain riser tl1tanf at 18 to 20 s depend on the step,
  and the lancemates' fights on the bridge set the walk back: the dustoff (order 3) came at
  378.4 s on the original and 396.9 s in the port, so ICANTHACKIT at 180 s ends the mission.
- **Trial 2.** As Trial 1: one t press, GANKEM at 22 s (order 1), then the 30 s defend order.
- **The launcher.** `run_original_script.py --until-exit` watches for the exit only while
  events remain: a `--interval` longer than the mission leaves none after the last keystroke,
  and the launcher stops the game 40 s later. The first Trial 2 run ended at 65 s, just before
  SimMain wrote its results files; keep a shot interval inside the mission.

**Port bugs found and fixed by these runs:**
1. **Condition 3's navpoint range** (`docs/ai-mission-observations.md`). The rule's limit is
   `ftol(range * 0.01f)` on the x87 stack, 219 for a 22000 radius; the port's float product
   gave 220. Umber Wall's first aircraft pair reach Nav 7 at 46 s, where the follower (mover
   9) cycles between follow and the order's approach every update. Its throttle is whatever
   the approach handler last left: 0 on the original, where it hovers at its formation point,
   0.0125 in the port, where it flew on. It now stops within 5 units of the original's.
2. **Emitter draws** (`docs/audio-observations.md`). The TSK emitter update drew
   `FUN_10031a50` on every audio present as well as in the step, three times an update in
   headless runs (Umber Wall: 8015 draws by 30.9 s against 2635). It now runs once from the
   step. With fixes 1 and 2, Rogue Chariot's orders 18 and 13, 2.8 and 2.5 s late in the earlier
   draft runs, come within 0.54 s.
3. **Emitter scheduling** (`docs/audio-observations.md`). After fix 2, Yellow Box's draw count
   matched the original's (5818 against 5843 by tick 20000), but Silent Thunder's still ran
   ahead (2841 against 1612 by tick 10000), and Yellow Box, Flame Tongue and Silent Thunder each
   had an order 1.1 to 4 s off (Flame Tongue's: enemy 6 walked into the volleys at the HQ). A
   sound task runs every TSK period word, not every frame (Silent Thunder's sound on object
   1376258 every 20 ticks), and not while its chunk is hidden. With both gates Silent Thunder's
   draws follow the original's window by window (1368 against 1321 at ticks 12000 to 14000),
   and the three missions are back within 0.54 s.

Mirror Cage's dustoff (order 8) comes 1.0 s early, from fix 1. A second original run had it at
165.13 s (the first 166.60), and its player took 26 hits by 130 s against the first run's 3, so
`original_falcon_playthroughs` allows 1.5 s there.

## Open issues: emitter lookups and Mirror Cage's fight (2026-10-26)

**Sound tasks off the chunk table.** The original makes an emitter only for a TSK whose object
was in the load's chunk table when the TSK was read (`docs/audio-observations.md`, "Which
tasks get an emitter"). A scan of every scene found four tasks that miss it: BRONSCN1's
helicopter units, where each unit model puts a 150000-range `helicptr` emitter on its root. The
port gave them emitters (22 on Bronze, now 18). No shipped sound task sits on a chunk whose
geometry is ever null while visible, so the handler's other stop never fires.

**Mirror Cage's hits.** Six original runs of the current script (one probing every frame) put
18 hits on the player by 130 s at the median (3 to 40) and 25.5 by 160 s. Nineteen port steps
from 0.0144 to 0.0158 gave 42 and 54. The original kept its orders steady:
- 1 and 14 at 129.64 to 129.72 s;
- 7 at 134.97 to 135.07 s;
- 8 at 164.75 to 166.60 s, mean 165.43.

Across the port steps:
- 4 of 18 missed the Dropship. In the miss examined (step 0.0148, with the fix below), the
  autopilot's avoidance turned the walk and the reticle shot met nothing.
- Two dustoffs came 1.6 and 3.0 s after the original's mean, and three had not come by 175 s.

The cause found is the AI's target metrics (`docs/ai-mission-observations.md`, "Target metrics
through the heading table"). The original's horizontal distance steps as the bearing crosses
the heading table. Its maneuvers 2 and 3 read those steps as closing speed and end at 20k to
30k, where the port's smooth distance kept mover 4 charging to 8k for 25 to 46 s. With the
table metrics, mover 4's time within 20k of the player matches (median 40 s against 34), but
its hits there do not (0.79 a second against 0.29), and the player still takes about twice the
hits by 130 s. That is left open: no single stage of the fire path differs significantly on
these samples. The probe's new `ct=` field showed that contacts (`FUN_100210d0`) end almost no
maneuvers in the original (one frame for mover 4 in 175 s).

The fix moves two steps, each still at the original's measured cadence:
- **Mirror Cage, 0.0152 to 0.0154** (2.8 ticks a frame). At 0.0152, mover 6 closed on the
  player at Nav Zeta. The player's record turned to attack it, and order 7 came at 142.5 s.
  The dustoff is now checked against the six runs' mean, 165.43 s (±1.5).
- **Yellow Box, 0.023 to 0.0228** (4.15 ticks; the original ran 3.6 to 4.8 there). At 0.023,
  order 4 came at 209.83 s against 205.07. Order 6 moves between 112.6 and 115.1 s across
  steps 0.0225 to 0.0235, and an earlier second original run missed it.

**Mirror Cage's hits, continued (2026-10-26).** The shim's `MW2_CIF_SHOTS` log
(`docs/original-capture.md`) pairs every projectile with its end. Five more original runs
with it put the player's hits at 23 to 47 by 130 s, so over eleven runs the original
ranges 3 to 47 (median 26) by 130 s and 13 to 58 (median 38) by 160 s. The six earlier runs
had been the low end. Per shot, with the port's `MW2_FIRE_TRACE` lines beside it:
- **Aim convergence.** When mover 4 fires inside 30k, the original's aim-ray hit `+0xb0` is
  fresh (390 to 810 units short of the player's centre) on 77 to 95% of shots. The port's
  was on 16 to 78%, because its aim ray took the approximate two-point setup.
  `FUN_100421a0` builds that ray with `FUN_1000b670` and never rescales it
  (`docs/physics-collision-observations.md`). Fixed: 64 to 98% after.
- **Maneuver 2.** It ends the same way on both sides. The table distance's sawtooth jumps up
  while the bearing to the target grows and down while it falls, and only a downward jump
  reads as a closing burst. Long episodes happen in both: five over 20 s in the original's
  22 episodes (orig-5: 42.5 s, 30.6k to 10.5k, 36 hits), seven in the port's 35.
- **Frame lengths.** The original's frames run 0 to 5 ticks (2.6, 2.2, 27, 52, 15.5 and
  0.3%). The port's fixed step gives only 2 and 3. `MW2_STEP_JITTER=0.7` moves each update by
  the change of a uniform offset in [-0.7, 0.7] ticks, which reproduces that spread with the
  clock held to the script. It did not change the hits.
- Mover 4's time within 20k and 12k, its shots a second within 20k and its hits per shot
  spread as widely in the original as in the port.

Before the fix, 17 port runs (nine steps and eight jittered) had medians of 40 by 130 s and
53 by 160 s, with p = 0.05 and 0.02 against the eleven. After it, eight jittered runs at 0.0152
gave 12 to 60 by 130 s (median 38) and 19 to 73 by 160 s (median 49.5), with p = 0.28 and
0.12. The medians barely moved: most of the earlier gap was the six runs' small sample. What
remains is inside the fight's spread.

The fix moves three playthrough steps, each within the original's measured cadence:
- **Yellow Box, back to 0.023.** Every order is within 0.54 s, and the success lands at the
  original's 281.61 s. Order 6 is a fight's: 111.1 to 116.1 s across steps 0.0224 to 0.0234.
- **Bouk Obelisk, 0.0133 to 0.0134** (above). Orders 9 and 15 are back at the 1 s tolerance.
- **Training course 3 (Jade Falcon), 0.01326 to 0.0133.** The stationary spheres (y 1000,
  radius 301) sit above the level aim ray (690 to 734 high with the gait), which grazes their
  bottoms over a chord of about 160 units, 0.16 s at throttle 4. Three hits per sphere are
  therefore marginal on the original too:
  - An original run on 2026-10-26 killed nine (27 hits from 420 shots), missed order 4 and
    failed order 21 at 125 s.
  - At 0.01326 the port now does the same (25 hits from 422 shots, order 21 failed at
    127.7 s).
  - At 0.0132 and 0.0133 it takes the successful run's branch: at 0.0133 every order is
    within 0.12 s.
  - The old port had passed only because its aim ray never converged, so the shots flew
    toward the 50000 default.

The changed fight also reached a damage bug. Marauder's Debug playthrough had a second bin of
one ammo explode into a critical list that the first bin's zone destruction had emptied, and
the port indexed slot 8 of it (`docs/physics-power-observations.md`). Release had written past
the vector's end without visible effect.

## Jade Falcon campaign: Plum Wine, Rust Heart, Trial 3 (2026-10-27)

Missions 10 to 12 of clan 1's campaign (`0x10078bc0[1][9..11]`: PLUMSCN1, WHITSCN1, JILLSCN1)
played to success on both sides, launched like the first nine. The original runs 2.39 ticks a
frame on Plum Wine, 2.3 to 2.4 on Rust Heart and 4.2 to 4.5 on Trial 3.

| Mission | Script | Step | Original success (real s) | Port (s) | Worst order |
|---|---|---|---|---|---|
| PLUMSCN1 Plum Wine | `tools/compare/plum_playthrough.script` | 0.0131 | 463.61 | 465.06 | 1.45 (dustoff), order 12 in a 2.5 s band |
| WHITSCN1 Rust Heart | `tools/compare/whit_playthrough.script` | 0.0133 | 203.90, 203.87 | 203.89 | 0.07 |
| JILLSCN1 Trial 3 | `tools/compare/jill_playthrough.script` | 0.0244 | 52.82 | 52.70 | 0.12 |

`original_falcon_playthroughs` replays them with the first nine. Plum Wine's results files agree
but for the dustoff second (466 against 467), one object kill (7 against 8) and one hit taken (1
against 0). Rust Heart's and Trial 3's
results files are identical but for Rust Heart's dustoff status time (204 against 205: the
original's success falls between probe frames at ticks 37098 and 37110, across 205 × 181 =
37105; the port's is 37108).

- **Plum Wine.** Destroy the High Command vehicles: two convoys of task-moved GT objects (orders
  11 and 12, 310 and 345 s limits) that leave the city for the Wolf Dropships at 100 and 150 s.
  - **Targeting.** Their GT flags are 0, so neither E nor t selects them (the player's object
    validator needs `+0x14 & 0x1400` unless the reticle set `DAT_10180c30`), and GANKEM kills
    only 'Mechs (`FUN_10016690`): on both sides E picked movers 9 and 8, then the Wolf
    Dropship, which GANKEM left standing. The script destroys the vehicles with group-fire
    volleys along the reticle, pitched down one Up tap.
  - **Route.** Axis-locked legs from a stop keep the positions exact: west along z 85000, stop
    on convoy 2's east column (x 23900), south at throttle 4 firing every 2.5 s, a sidestep to
    the west column, then south to z −86800 and east to x 158800. There convoy 1's two High
    Command vehicles park on one east-west line at 290 s and one volley destroys both. Nav
    Zeta, the dustoff, is 241k west along the same line.
  - **The original's input jitter.** A 0.1 s Up tap gives 2.9° to 3.8° of pitch on the
    original (the key ramp counts polls), and a held turn ends a few degrees either way. The
    new probe fields (`hd=`, `yr=`) show the yaw dynamics match: the start heading is 174.97°
    against the port's 175.0, and once the release rates agree the coast after a turn agrees
    to 0.01°. The differences are keystroke timing: on a 2 s turn the original's key-down came
    about 50 ms late, 4.5° less turn. The script shoots each vehicle from where the pitch range
    still hits it (8.7 to 10.1k for the 263-unit cnvya, under 9.7k for the others) and adds
    one volley turned +2.5° by a twist tap. An axis lock also breaks on the original's longer
    frames, as on Umber Wall, unless the heading is within about a degree of the axis.
  - LEMMY already gives "lots of ammo" and no heat; CIA and COLDMISER toggle them back off.
  - With the AI aiming from its eye (below) the team-2 Summoner's chase reaches the player on
    the south leg and blocks it, so the script kills it with E and GANKEM at 144 s.
  - Two of four original runs of the last two script versions succeeded. One failure had an
    east-leg heading of 87° and convoy 1's volley passed north of vehicle 0x36; a second
    volley turned +2.5° by a twist tap now covers headings from 85° to 91°. The other left a
    convoy 2 vehicle standing. In the successful runs order 12 came at 136.95 and 141.14 s,
    so the test allows 2.5 s there. On the walk to the dustoff the port's player bumps
    lancemate 2 at 317 s, where the original's passes 2.5k away, and arrives 1.45 s later.
- **Rust Heart.** Escort the convoy from Nav Delta to the firebase. The enemy 'Mechs carry
  sensor flag 0x1000 and deploy when their hold orders end (team 1 at 65.7 s, team 2 at 150.2
  s): three t presses pass the lancemates and GANKEM kills the lowest live enemy, twice per
  team. Killing both completes orders 4 and 5, and script order 6 marks the escort succeeded.
  - The dustoff is 203.9 s in both original runs. The port gives 203.9 s at four steps
    (0.0130, 0.0133, 0.0135, 0.0136) and 211 s at nine, among them the original's mean
    cadence. At the firebase the autopilot's obstacle walk (`FUN_10020490`) steers round
    FireBase 0x8d, then its probe clears or clips 0x86 by a fraction of a degree. Per-frame
    probes show the same rules on both sides: one quarter-throttle frame per 10-tick probe
    period, the pilot's full throttle on the others. The original runs about 3 ticks a frame
    there rather than its 2.3 mean, so each quarter frame lasts longer and the 'Mech slows a
    little more (speed 6.89 against 7.07 at tick 33166). Its speed-scaled probe clears 0x8d
    17 ticks earlier and its heading stays clear of 0x86. The test runs 0.0133.
- **Trial 3.** As Trials 1 and 2: one t press, GANKEM at 22 s (order 1), then the 30 s defend
  order.

**Port bug found and fixed: the AI's aim origin.** `FUN_100421a0` starts every mover's aim
ray at object `+0x44`, which `FUN_1003bb70` points at the EYEO node, the pilot's eye
(`0x1003c85d`; the GP chunk's default is the mover's own object, `0x1003c5dc`). The port aimed
from THNG `[0]`, the torso joint at hip height: 9 units low for the player's Nova but 428 for
a Summoner and 413 for a Mad Dog (`docs/combat-fidelity-observations.md`). The validators
measure position to position (`FUN_1001d380`), so from the eye the aim ray passes over a
distant target and the convergence drifts long:
- On Plum Wine the original's mover 4 (a Summoner) crossed the player about 210 above its
  centre and hit 4 of 49 laser shots at 30 to 40k. The port's crossed it at the centre and hit
  28 of 29; now 5 of 29. The shim's new `eye=` field logged the original's aim origin 370 to
  435 above that Summoner and 265 ahead of the player at the Nova's hip height, where the
  port's now is.
- Mirror Cage's hits on the player, the excess the last two sessions measured, now match the
  original's eleven runs: eight jittered port runs give medians of 26.5 by 130 s (original 26,
  exact rank test p = 0.89) and 42.5 by 160 s (38, p = 0.56). Before the fix the medians were
  38 and 49.5.
- Blade Splint's last four orders, which needed 4 s after the turret fix, come within 0.25 s
  at 0.0135. Mirror Cage runs at 0.0153: at 0.0150, 0.0152 and 0.0154 mover 6 now stands
  in the autopilot's path at Nav Zeta, and the obstacle walk turns the player off the Dropship.

**Tooling.** The shim probe adds `hd` (heading in hundredths) and `yr` (the leg yaw response's
target and current) to every mover; the shot line adds `conv=` (`+0xa0`) and `eye=` (the
`+0x44` node). The port's `MW2_TRACE_YAW=1` prints the player's heading, yaw response, speed
and throttle every update (`docs/original-capture.md`).

## Jade Falcon campaign: Armor Veil, Iron Piston, Bronze Anvil (2026-10-27)

Missions 13 to 15 of clan 1's campaign (`0x10078bc0[1][12..14]`: PUCESCN1, BLONSCN1, BRONSCN1)
played to success on both sides, launched like the others. The original ran 2.07 ticks a frame
on Armor Veil, 2.15 during Iron Piston's kills and 2.2 to 3.5 on Bronze Anvil.

| Mission | Script | Step | Original success (real s) | Port (s) | Worst order |
|---|---|---|---|---|---|
| PUCESCN1 Armor Veil | `tools/compare/puce_playthrough.script` | 0.0114 | 339.21 | 339.14 | 0.12 |
| BLONSCN1 Iron Piston | `tools/compare/blon_playthrough.script` | 0.0118 | 40.81 | 40.77 | 0.12 |
| BRONSCN1 Bronze Anvil | `tools/compare/bron_playthrough.script` | 0.0187 | 428.89 | 428.90 | 0.11 |

`original_falcon_playthroughs` replays them with the first twelve. Armor Veil's and Iron
Piston's results files are identical on both sides. Bronze Anvil's differ only in the player's hits
taken (13 against 6): six from the tanks and gunships before 27 s (4 in the port), and seven
from Radick at 65 to 68 s (2), whose attack manoeuvre differs (below).

- **Armor Veil.** Defend the airport (order 1) against five Wolf stars. Stars 3, 4 and 5 hold
  until the star they defend loses a 'Mech (team 3 on team 1, team 4 on team 2, team 5 on team
  3; or 400, 700 and 1000 s), and t selects only deployed 'Mechs within 175k. The player stands at
  the drop, inside Nav Upsilon's 30000 radius (order 8), and kills each star with t three times
  and GANKEM inside its window. A window opens when t can reach the star and closes when its
  fire reaches an airport building. Killing team 1 at 80 s released team 3, and an airport
  building fell to its fire 136 s later. Team 5's Summoner reaches the airport by 355 s if it is
  left alive. With every star down, order 15 succeeds order 14, which marks order 1 succeeded and
  reveals order 8. Every order is within 0.12 s of the original at steps 0.011 to 0.014.
- **Iron Piston.** Destroy the nine enemy 'Mechs (one a team) and stand in Nav Kappa (the drop
  site). They are deployed from the start, so nine rounds of t three times and GANKEM from 8 s
  end the mission at 40.8 s. A draft's round at 4 s, before the player powers up (6.3 s), selected
  nothing in the port: `FUN_1001a530` consumes the target bytes only in power state 2.
- **Bronze Anvil.** Inspect and destroy Radick's Dire Wolf (orders 9, 10) and the four Staff
  vehicles of the High Command convoy (orders 11, 12, 33, 34), destroy mover 12 (order 1), and
  reach Nav Rho with the dropship intact (orders 14, 19, 20). Killing every 'Mech star before
  inspecting Radick (orders 23, 30, 37), or the Staff vehicles before inspecting all four
  (orders 25, 27, 28, 36), fails the mission.

  - **The convoy.** Twelve vehicles follow the root of `BRONCNV1.BWD` along `route1` in a
    formation 32k long; each carries two TSK type 2 tasks, a wobble of up to 300 units about
    its slot. The port had stacked all twelve on the root (port bug, below), so order 2 (every
    vehicle within 20000) came at 95 s against the original's 123.6 s.
  - **Script.** The autopilot walks east and pauses (A) for every targeting round, since it
    retargets a nav each frame. Eight t/GANKEM rounds kill the tanks and gunships. Radick is
    inspected at 67.6 s, 16k away, and killed at once. Left alive, his attack took manoeuvre 0
    on the original (he halted 6.8k south) and manoeuvre 1 in the port (he crossed the player's
    path at Nav Pi), and the autopilot's swerve put the port 900 units behind. Two passes of
    t/i pairs inspect the Staff vehicles as the player walks up the convoy. The player stops at
    124.4 s, after order 2, and the convoy pulls ahead until each Staff vehicle is within the
    LRM lock's 16 degrees (`advance_native_lock`, 7.5k to 100k). Both LRM 20s go into group 2
    (SHIFT+2), so each strike is CTRL+t, t to the vehicle and `;`: 40 guided missiles, of
    which the 25th hit (2 points each) destroys the vehicle. GT 0x14 goes before GT 4, which lies behind it on the line of fire and had
    taken the missiles meant for it. Four more rounds from 250 s kill the turrets and team 11
    before their attack from 305 s (order 18) can cross the player's path, and before the
    dropship (mover 15, order 19) comes within t's 175k at about 322 s.
  - **Selection.** Space fires the selected slot and its release moves the selection to the
    group's next slot (`FUN_100417d0`), Return steps one slot (22, 22, 23, 23, 24, 10, 26, LRM,
    LRM, 10). A first version of the script fired the two LRMs with two Spaces; the original
    lost the second Space at 150.00 s to the launcher's screenshot
    (`docs/original-capture.md`), and its selection then ran one slot behind the port's.

**Port bugs found and fixed.**
- *Nav arrival marking.* `FUN_1000a3b0` marks a reached nav and chimes 0xe7 once the player has
  powered up (`docs/ai-mission-observations.md`); the port only measured the distance. On Plum
  Wine the original chimed at orders 4 and 3 (144.66 and 189.44 s), and now the port does
  (144.56 and 189.44).
- *TSK type 2.* `FUN_1000f130` moves its object incrementally, so it circles through its OBJ
  position; the port replaced the object's translation and rotation (`docs/ai-observations.md`).
  The original's `MW2_CIF_PROBE_GT` positions of the convoy match the port's within 10 units at
  30 and 60 s and within 60 units along the route since the fix. Blade Splint (TEALARE3,
  TEALPLT1) also carries type 2 tasks and still succeeds within its tolerances.
- *Guided missiles at a GT.* The port steered them toward an unrelated task object's state and
  forced impact only on mechs; they now steer to the GT record's chunk centre and force the hit
  on it, as `FUN_10043090` and `FUN_100427b0` do (`docs/combat-fidelity-observations.md`).

- *Display clicks.* `FUN_10036440` clicks (0xdc) after eight display commands once the player
  has powered up (`docs/input-observations.md`, "Display commands and their click"); the port
  played none. Fixed the same day.

## Jade Falcon 10 to 15: the sound of the playthroughs (2026-10-27, night)

The six playthrough scripts above were compared sample start by sample start: the original's
`MW2_CIF_SOUND` logs from the runs the order times came from (a third Plum Wine run, with the
new effect log, for that mission), against the port at the test steps with `--audio-wav`
(`tools/compare/compare_sound.py --step S --sounds <mech2 list>`). The comparer's and the
port log's own errors are described in `docs/audio-observations.md` ("Jade Falcon 10 to 15,
sound against sound"); the port's were seven:

| Port bug | Original | Where it showed |
|---|---|---|
| No inspection click or "beyond inspection radius" voice | `FUN_10021110` | Bronze Anvil: 14 clicks, 4 BET74 |
| No weapon-selection click | `FUN_1001b1a0`, `0x1001b236` | Bronze Anvil: 8 MECWPTG1 |
| No missile-lock tones | `FUN_1001e990` | Bronze Anvil: 5 MECBYHLX, 4 MECXLOCK |
| "Group fire engaged" computed and dropped; no WEPNBUSY | `FUN_10040ff0`, `0x10041053`, `0x10041207` | Plum Wine: BET14_2 + BETENGAG |
| No TORSLOOP while the torso turns | `FUN_1001a530`, `0x1001b0f4` | Plum Wine's twist taps |
| Shot sounds flagged per record, records walked in hardpoint order | `FUN_10040ff0`'s one flag (`0x100412ae`, `0x10041347`) | Plum Wine: 5 LRM sounds a volley against 2 |
| A destroyed GT's looping sample kept its channel | `FUN_10025350` -> `FUN_100252a0` -> handler mode 2 | Plum Wine: no truck loop restarted until 144 s |
| An ammunition explosion's effect 7 never spawned | `FUN_10016bc0`, `0x10016fd9` | Bronze Anvil: MECBACXX 4 against 0 |

After the fixes, the share of the original's starts that have a port start of the same sound
within 1.5 s:

| Mission | Matched | Left over |
|---|---|---|
| WHITSCN1 Rust Heart | 775 of 777 | a PNEUMATC restart 0.08 s after a start; one footstep |
| JILLSCN1 Trial 3 | 33 of 34 | MECBACXX after the kill, in one of two original runs |
| BLONSCN1 Iron Piston | 45 of 47 | one footstep |
| PUCESCN1 Armor Veil | 44 of 45 | |
| BRONSCN1 Bronze Anvil | 1435 of 1475 | Radick's fight; voice queue drift; WLK2STOP at 127 s |
| PLUMSCN1 Plum Wine | 2052 of 2090 | the fight from 108 to 145 s, within three original runs' spread |

Plum Wine's fight sounds were judged against three original runs: from 95 to 155 s every count
the port gives lies within the originals' spread, or one outside it (MECBLASR 8 against 4 to 6).
`original_falcon_playthroughs` now checks Trial 3's, Iron Piston's and Rust Heart's sound counts
as well as their order times.

Three of the fixes change the random sequence: TORSLOOP and the shot sounds draw
`FUN_10031a50`'s rate as the original's requests do, and an ammunition explosion's effect 7
spawns. The original draws the same way: in Plum Wine's RNG log a 0.1 s twist tap adds one rate
draw a frame for six frames, beside TORSLOOP's start. Three fights that the tests had pinned to
one step moved, so each mission was swept over eleven steps and its test step taken from the
band where every order holds, at the original's measured cadence:

| Mission | Changed by | Steps that keep every order | Test step |
|---|---|---|---|
| YELLSCN1 Pyre Light | TORSLOOP | 9 of 11 from 0.0224 to 0.0234, once order 6 has 4 s | 0.023 -> 0.0229 |
| RED_SCN1 Mirror Cage | the shot sound flag | 0.0148 to 0.0150, 0.0154 to 0.0156 | 0.0153 -> 0.0155 |
| RUSTSCN1 Bouk Obelisk | effect 7 | 0.0128 to 0.0130, 0.0133, 0.0135 | 0.0134 -> 0.0129 |

Pyre Light's order 6 is a fight's (a second original run missed it) and now comes 2.6 s early to
3.7 s late across the steps. Bouk Obelisk's escort stops within 500 units of its order's edge,
so a different stop fails the mission; the ammunition that exploded there was a wreck's own,
40000 units from the escort.

## Trial 4, Temper Edge and Trial 1 (2026-10-28)

The last mission of clan 1's campaign (`0x10078bc0[1][15]`, MARYSCN1 Trial 4) and the next two
of clan 0's not yet played (`0x10078bc0[0][3..4]`, TAUPSCN1 Temper Edge and JENNSCN1 Trial 1)
play to success on both sides, launched like the others. Trial 4 joins
`original_falcon_playthroughs`; Temper Edge and Trial 1 join `original_cheat_playthroughs`, which
holds the other Clan Wolf missions. Each entry also checks the sound starts per sound id against
the original's `MW2_CIF_SOUND` log.

| Mission | Script | Step | Original success (real s) | Port (s) | Worst order | Sound starts matched |
|---|---|---|---|---|---|---|
| MARYSCN1 Trial 4 | `tools/compare/mary_playthrough.script` | 0.0252 | 52.76 | 52.69 | 0.09 | 28 of 28 |
| JENNSCN1 Trial 1 | `tools/compare/jenn_playthrough.script` | 0.0228 | 56.75 | 56.68 | 0.12 | 13 of 13 |
| TAUPSCN1 Temper Edge | `tools/compare/taup_playthrough.script` | 0.0127 | 598.77 | 598.69 | 0.08 | 77 of 77 |

The results files (`mw2msn.cfg`, `MW2CAR.CFG`) are identical on both sides for all three. The
original ran 4.6 ticks a frame on Trial 4, 4.15 on Trial 1 and 2.3 on Temper Edge.

- **Trial 4** is Trial 1's layout (cindscn1's drop sites, defence area and spectator platforms)
  with its second trial 'Mech in team 4. Trial 1's script wins it unchanged: t, GANKEM at 22 s,
  and the 30 s defend order 3 ends the mission.
- **Clan Wolf's Trial 1** sends its first star, two 'Mechs (movers 1 and 2), at the player from
  the start. After a kill t restarts from the first live 'Mech, so two rounds of t and GANKEM
  (22 and 26 s) take both, and the 30 s defend order 7 ends it.
- **Temper Edge** defends the T5 Recon Unit (mover 3) and the repair vehicle (mover 4) for 600 s,
  then the T5 walks to Nav Sigma and the repair vehicle drives to the dustoff, which is the
  player's drop (order 12). Three lone 'Mechs (teams 4 to 6) set out for the T5 at once; team 7
  defends team 4's 'Mech and sets out when it falls; team 8 deploys at 340 s (team 1's 340 s
  order). The player holds the drop and kills each attacker with E (nearest enemy within 175k)
  and GANKEM. t was unusable: the dropship (mover 5) leaves t's 175k at about 36 s, the cycle
  shortens by one, and a six-press round wrapped to lancemate 1. Every kill round keeps 0.35 s
  off the launcher's 10 s capture grid.

**Port bug found and fixed: the speed snap.** `FUN_1003a280` snaps a response state to its
target once the gap is under 1e-7, in the state's own units. The scalar speed (`+0x24..+0x30`,
current `+0x2c`) is in world units a tick, while the port kept it in units a second, so its
snap waited for a gap 181 times smaller, ln 181 = 5.2 time constants of the decaying speed
later: Temper Edge's vehicles crept on for about 2.6 s more. `FUN_1001a530` turns a mover from its rudder while `+0x2c` is non-zero, so the creep kept
a parked mover turning on its last rudder. Temper Edge's repair vehicle parks at 48.5 s with a
rudder of -204 (18 degrees a second); the original's stopped turning at 57.0 s facing 60
degrees, the port's at 60 s facing 12. The dropship's last rudder after its flight out (about
-3) turned it until 66.98 s on the original. The port now applies the snap in native units
(`speed_response`, player and NPCs): the repair vehicle parks within 2 degrees of the original's
heading, and the dropship stops turning at 67.1 s.

The fix moved one outcome: the port-only AI pilot (`original_scripted_missions`) lost Amy with the
Mad Dog at the default 0.05 step, its fight carrying the player out of the trial area. Its outcome
flips with the step (0.045, 0.049, 0.051, 0.052 win; 0.05 leaves the area; 0.048 loses the Mad
Dog; 0.055 runs out of time), so that pairing and the sim-main hand-over run at 0.051.

**Checked and not port bugs.**
- *The T5's walk.* At 0.0135 the port's T5 reached Nav Sigma 5 s before the original's and its
  footsteps stopped 5 s early (43 against 51). Both T5s first bump the parked repair vehicle; the
  port's broke free a second sooner, and its obstacle probes (`FUN_10020490`, every 181 ticks
  while clear) from the further positions passed over the saddle (497 high) of hill object
  196612, a kind-5 terrain object at (8656, 27510) radius 2270, where the original's probe at
  tick 99017 hit it and turned the T5 east (the shim's side line). At the original's measured
  0.0127 the port's T5 goes round the hill too, stops at 563.5 s, and all 51 footsteps match.
- *The dropship's lag.* On its return at 543 s the port's dropship trailed the original's by 4k
  units and landed 0.5 s later (MECMTNSF). It had parked at the far corner 4 degrees off the
  original's heading: both fly the leg with near-zero rudder and end 14 units apart across track
  after 300k units, and so close to the nav that offset gives the last correction the opposite
  sign (+1.7 against about -3), which the creep then turns for 10 s.
- *Team 7's lead.* Movers 9 and 10 finish powering up 0.4 s sooner on the port: their delays are
  `FUN_1001af2a`'s RNG(362) draws at 0x43e + value, and the port reaches them one draw earlier in
  the ring (index 86/87 against 87/88), the per-frame AI draws (`0x10023489`/`0x100234e2`)
  differing by one with the frame cadence.
- *Voice timing.* See `docs/audio-observations.md`, "Voice ends on the original".

New port traces: `MW2_TRACE_OBSTACLES=x,z,r` (every static obstacle near a point: kind, shape,
centre, radius, box, flags, polygon and terrain-node counts), `MW2_TRACE_RAY=x0,y0,z0,x1,y1,z1`
with `MW2_TRACE_POLYS=id` (a ray against the static obstacles; one obstacle's polygons and
terrain nodes) and `MW2_TRACE_NPC_YAW=unit` (an NPC's heading, yaw target and rate, speed in
units a tick, throttle and rudder each update, as the shim probe's `hd=`, `yr=`, `csb=`, `th=`,
`rd=`).

## Clan Wolf: Sable Flame and Trials 2 to 4 (2026-10-28)

Clan 0's next mission (`0x10078bc0[0][5]`, SABLSCN1 Sable Flame) and its three remaining Trials
(`[0][8]` AMY_SCN1, `[0][11]` KIM_SCN1, `[0][15]` IRENSCN1) play to success on both sides and
join `original_cheat_playthroughs` with their sound starts.

| Mission | Script | Step | Original success (real s) | Port (s) | Worst order | Sound starts matched |
|---|---|---|---|---|---|---|
| AMY_SCN1 Trial 2 | `tools/compare/amy_playthrough.script` | 0.0246 | 56.76 | 56.68 | 0.13 | see below |
| KIM_SCN1 Trial 3 | `tools/compare/kim_playthrough.script` | 0.0224 | 56.78 | 56.67 | 0.14 | 13 of 13 |
| IRENSCN1 Trial 4 | `tools/compare/iren_playthrough.script` | 0.0226 | 56.79 | 56.68 | 0.12 | 13 of 13 |
| SABLSCN1 Sable Flame | `tools/compare/sabl_playthrough.script` | 0.0130 | 137.03 | 137.11 | 0.08 | 513 of 519 |

The results files are identical on both sides except Trial 2's hits taken (fight noise, below).
The original ran 4.47 ticks a frame on Trial 2, 4.07 on Trial 3, 4.11 on Trial 4 and 2.3 on
Sable Flame.

- **Trials 2 to 4** have Trial 1's orders (first star of two 'Mechs, 30 s defend order 7, script
  order 8 ends it) with the Mad Dog, Summoner and Timber Wolf, and Trial 1's script wins them
  unchanged. Trial 2's star opens fire at 12 s, and two original runs differ in that fight:
  hits taken 22 and 17 (port 18), ENEMYFIR lock warnings 3 and 0 (port 1), MECWIMP2 15 and 11
  (port 15). The test counts only the sounds both runs share.
- **Sable Flame.** Taking Nav Eta and the dome colony (order 7) deploys the dome's guards;
  their losses send Enemy Star 2 from 170k away for 60 s, and Star 2's losses send Star 3 for
  the dome itself (team 0 order 1 fails with it). The Sensor Array dome (object 262155) is a
  kind-7 mesh, whose collision follows the drawn level, and it lies between Nav Theta and
  Dustoff Site Iota: an autopilot walk from Theta bounced along its rim for 15 s on both sides
  and reached Iota 0.9 s late at 0.013, 8 s late at 0.0125. The script avoids it: the player
  stops east of the dome after the guards (1), kills Stars 2 and 3 with e and GANKEM as they
  come within the sensors' 175k (e only, since t's cycle changed with every kill and range),
  turns north in place (Right for 0.7 s), walks past the dome, and selects Iota with three n
  presses (the visible navs cycle Eta, Theta, Iota) for the autopilot.

**Port bugs found and fixed.**
- *A powered-down mover's rudder.* Outside power state 2 `FUN_1001a530` clears the control
  record's throttle, jet bytes, trigger and hold (`0x1001aeb1..0x1001aeef`) but keeps the rudder
  its think set, and the AI's state 2 derives the throttle from the rudder already there. Trial
  2's 'Mechs steer hard (rudder 819) while still powered down; the port cleared the record, so
  their first powered update walked at full throttle (1/64) instead of the turning 0.0072. They
  started 45 to 85 units ahead, the first 'Mech's obstacle probe (`FUN_10020490`) stopped
  clipping the second at 13 s, and by 17 s it was 2000 units off the original's track. It now
  stays within about 100 units until the kills.
- *Effect damage areas had radius 0.* `FUN_10043bc0` gives each burning effect the radius of its
  model's sphere (object `+0x6c -> +0x40`); the port's slots had none (see
  `docs/combat-fidelity-observations.md`, "Damage areas"), so a wreck burned only under its own
  explosion and not under the smoke scattered around it. After Trial 2's first kill the original
  drew 146 RNG(3) for location-3 hits on the wreck in 200 ticks against the port's 42 (now 167).
  It moved two older playthroughs, whose walks are cadence-chaotic: Pyre Light passes at 0.0224,
  0.0228 and 0.0230 to 0.0233 (now 0.0231) and Bouk Obelisk at 0.0127, 0.0130, 0.0131 and 0.0133
  to 0.0135 (now 0.0130), see the comments in the tests. The rudder fix also moved Velvet
  Hammer without frames (Debug's `--no-render`): its hover limousine, whose route passes 14
  kind-7 meshes, reaches marogl02 at 105.4 s against 103.4 s with frames, so it joins the
  frame-dependent missions the Debug run skips; with frames its orders are unchanged. The self-destruct wreck in
  `original_play_runtime` now loses its first zone after about 4.4 s (the x4 player armor; x1
  would go in about 1.5 s).
- *Turret-class movers took the 'Mech power-up step.* The turret controller (`0x10021d20`, class
  3: turrets and Sable Flame's dropships) leaves object `+0x14 & 0x10` as AI state 10 set it and
  queues no "Enemy power-up detected". The port cleared 0x10, set 0x2000 and queued message 0x1a,
  so it spoke BET79 at 6.2 s (pushing the autopilot's "engaged" 2.7 s late) and let t and e pick
  the dropships, which the original's skip. The message also waits for the player's own `+0x14 &
  0x2000` now.

**Checked and not port bugs.**
- *Power-up delays.* Sable Flame's movers 7, 8 and 3 power up 2 s apart from the original's: each
  delay is `0x43e + RNG(362)` drawn when it deploys, and the ring position there follows the
  per-frame AI draws. Bouk Obelisk's groups 1 and 2 do the same at 97 s, which is why its fight and
  escort differ at every step.
- *Trial 2's second 'Mech.* After the first kill it chooses maneuver 0 on the original and 4 (a
  jump) on the port: RNG(6) at `0x1001f3bb`, with the ring drifted by the wreck's draws.
- *The stop at Iota.* The original's gait was mid-stride (MECFSMED) when the autopilot stopped the
  'Mech; the port's played RUN2WLK first. Both play WLK2STOP at 137.79 s.

New port trace: `MW2_MESSAGE_TRACE=1` prints every `FUN_10030660` request (message id, channel,
sound, queued); `MW2_EFFECT_TRACE` also lists the effect slots with their radii.

## Clan Wolf: Burning Chrome, Scorching Sand, Silver Staff and Aquiline Fire (2026-10-29)

Clan 0's seventh, eighth, tenth and eleventh missions (GREYSCN1 Burning Chrome, BROWSCN1
Scorching Sand, SILVSCN1 Silver Staff, AQUASCN1 Aquiline Fire) play to success on both sides and
join `original_cheat_playthroughs` with their sound starts.

| Mission | Script | Step | Original success (real s) | Port (s) | Worst order | Sound starts matched |
|---|---|---|---|---|---|---|
| GREYSCN1 Burning Chrome | `tools/compare/grey_playthrough.script` | 0.0240 | 420.72 (422.15) | 420.84 | 0.20 (order 1: 1.33) | 29 counts |
| BROWSCN1 Scorching Sand | `tools/compare/brow_playthrough.script` | 0.0147 | 265.66 | 265.22 | 0.44 | 29 counts |
| SILVSCN1 Silver Staff | `tools/compare/silv_playthrough.script` | 0.0134 | 177.13 | 177.20 | 0.07 (plant 0.96) | 29 counts |
| AQUASCN1 Aquiline Fire | `tools/compare/aqua_playthrough.script` | 0.0147 | 325.27 | 325.34 | 0.14 | 31 counts |

- **Burning Chrome.** The Solar Array is nine units of three GTs on a mesa 7600 units up: a pivot
  (S_BSPIVA, 25 points), its panel and the panel's upper part, each with a 4-point rubble GT, and
  order 1 counts the upper parts. A pivot that falls to the volleys takes its panel and upper part
  with it (`FUN_100254e0`, descriptor flag 4, no kill credit). The script kills the guards and the
  five turrets with t rounds and GANKEM (the turrets' stray fire had killed different units on each
  side), stops on the mesa and sweeps the torso across the array in three passes while firing every
  0.25 s, then walks east off the edge for the autopilot to Rho and Upsilon. Two original runs took
  the last upper part on the second pass (221.63 s) and on the third (254.76 s); the port takes it on
  the second at both 0.0220 and 0.0240. At 0.0220 the walk to Upsilon ends 7 s late, so the test
  runs at 0.0240 (the original's 4.4 ticks a frame during the sweeps; 3.18 overall). Earlier
  attempts showed how sensitive the walks are: the original's 0.1 s turn taps turned 2.3 to 3.4
  degrees against the port's 4.6 (the keyboard ramp runs per poll, `FUN_10038aa0`, and the original
  drops to about 4.3 ticks a frame while the array burns), its 1 s holds 73 to 88 degrees, and its
  ramp walk ended between z 52680 and 53356 (port 52650). Shot convergence and spread match (the
  shot log's conv 7098). Lancemate m2 climbs the ramp on the port where both original runs saw it
  drop off its south edge at 220 s; its route already spreads by 2000 units between the two
  originals at 90 to 150 s, and on the port it ends up in the sweep's line of fire (31 hits on a
  friendly). The pool's weapon starts (MECMGUN1 266 against 311 to 348, MECPLASR 164 against 220
  to 233) are refusals of a full pool (`kBusy`): the sweeps open with five to seven 3 s MECBBAAT
  samples on both sides, and the pool rule matches (`FUN_100316e0` marks the channel active at the
  request, the delayed start included).
- **Silver Staff.** The autopilot passes east of the Chemical Plant; the guards fall to e and
  GANKEM, and swept volleys from 9500 units bring down S_BCHEME, under which the plant's other six
  buildings hang (one kill, seven GTs). The autopilot towards Nav Chi passes 500 units from the
  airbase's control tower; a sweep takes it with its four glass pieces, e and GANKEM take team 3,
  and the hangar falls to fire from the same spot, 24000 units away past the pump station. A first
  version walked to the hangar: the original's turn came out 2 degrees off the port's, its path ran
  300 units further west and bounced off pump C (a type-0 box) for 2 s, and its autopilot to the
  dustoff then steered round the pumps and arrived 8 s late. The plant's time follows the sweep's
  phase (57.49 against 58.45); the hangar's varies by 2 s across steps. The chem plant buildings
  are kind 7, so the test needs frames. TORSLOOP: 26 starts on the original, 2 on the port, an
  instance leak the original shares (`docs/original-bugs.md`, Audio).
- **Aquiline Fire.** The Dropship wreck to inspect (order 5) and then destroy (order 8) lies at the
  east end of the furrow it ploughed, T_BFRRWA, a type-5 terrain mesh with ridges up to 2230 high
  round it. The reticle ray (`FUN_10010940`, type 5 through `0x1000ddf0`) stops on the furrow from
  every side at eye level; a raised torso clears it from the north, but the same 0.22 s Down hold
  gave the original -11.3 degrees against the port's -14.1 and missed the window there. From the
  furrow's floor west of the wreck the line is clear, and the pick (`DAT_1018e95c`) keeps the last
  object with `+2 & 0x300` it met, so a torso sweep across the wreck to the twist limit leaves it
  picked and q, q and i inspect it. Team 3 wakes as the player nears and shoots the wreck: the first
  original run, which never inspected it, failed when the wreck died with order 15 (defend) still
  open, so the script kills team 3 first. Team 2's second 'Mech hits its mate 37 times on the port
  (none on the original), which then chases at 40% of its speed.
- **Without frames** (Debug's `--no-render`) the test skips Burning Chrome: the rubble GTs are
  kind-7 meshes, which collide only once drawn, so the sweeps pass through them and the kills and
  weapon sounds change (the orders do not). Scorching Sand's 'Mech walks into the Mobile HQ (kind
  7 too) after the dustoff; undrawn it walks on for ten more footsteps.
- **Scorching Sand.** Three n presses take the autopilot to Nav Gamma under the team-4 Jenners'
  fire; t rounds and GANKEM take the Jenners, the HQ turrets and the tanks (order 2 starts the
  120 s countdown), e rounds take teams 1 to 3 as they come within the sensors, and the walk north
  and west into the HQ valley reaches the hidden dustoff (order 33, not offered to n).

**Port bugs found and fixed.**
- *Kill credit through a wreck.* `FUN_10016690` keeps the attacker at the victim's `+0x114`,
  which the wreck's effects pass to their damage areas. The port keeps it as a shooter (-1 the
  player, else a unit index), but GANKEM stored the player's mover id 0, which the areas read as
  unit 0, the first lancemate: Scorching Sand's m4 wreck killed m3 13 ticks later and credited
  m1. The player's own destruction (abort, self-destruct, heat) and an NPC's self-destruct had
  the same mismatch. The kills table now matches (player m3 to m7).
- *GT objects lacked the runtime 0x200.* `FUN_100252e0` sets the intact object's hierarchy
  record `+0x10 |= 0x200`, which `FUN_10025620` writes to the loaded object's word `+2`
  (`FUN_10029490`); the port had put 0x400 there instead (that bit belongs to record `+0xc`).
  Without it a 'Mech bumping a structure played MECMTNHD instead of MECBLDC1 and never damaged it
  (`FUN_1000cb30`). Scorching Sand's player ends against the Mobile HQ: 13 MECBLDC1 now (original
  30; the bounce depends on the step: 1 at 0.011, 0 at 0.022).
- *Rubble GTs were indestructible.* The port's building collider registered visible objects
  only, so a rubble that is itself a GT (Burning Chrome's 4-point pieces) never took damage when
  `FUN_10025350` loaded it. The original's sweep destroys about nine of them, so its player had
  17 or 18 object kills to the port's 9; the port now has 17 or 18.
- *Destroyed turrets exploded like 'Mechs.* The turret's and the door's case 4 (`0x10021efb`,
  `0x10022404`) arm `+0x8c` themselves and call `FUN_1001c1d0` only while it lies ahead, so they
  smoke without the 0x0d wreck explosion and its MECTRDXX. The port ran the 'Mech's case for
  them: 8 MECTRDXX on Burning Chrome against the original's 3, now 3.

**Checked and not port bugs.**
- *Hits taken on Scorching Sand (37 against 70).* From 63 s the original's m7 weaves in maneuver
  3 and fires with 3 to 5 degree yaw errors; the port's picks maneuver 2 and holds within 0.05
  degrees. The picks follow the RNG, which drifts with the per-mover fire attempts from 7 s. The
  original's one jump (15 MECJJRXX, m7's maneuver 8 at 94 s) and the extra impacts follow it.
- *The autopilot's frozen z.* `FUN_100196a0` zeroes a horizontal velocity below 0.0625 a tick
  and accelerates by 1/45 of the gap per tick, so at a heading near 86 degrees the z step stays
  below the floor until a frame of four or more ticks. The original's frame jitter breaks it at
  29 s; the port's steady 2.67 ticks keep z frozen to 41 s, and the player's path runs 1000 to
  2000 units south of the original's to Gamma.
- *m7's descent from its drop.* At the same x the port's m7 was up to 9000 units below the run
  above, which had landed on a ledge at 10.6 s. A second original run (`MW2_CIF_GROUND`) did not
  land there and matches the port within a few hundred units all the way down.
- *Missing gait sounds.* The port's gait requests RUN2WLK at 98.47 s and WLK2STOP at 249.93 s as
  the original does; a full pool (eight 0x32 channels: enemy pulse lasers or the lancemates'
  footsteps) refuses them. The gait's run/walk flicker at 306.7 s on Burning Chrome is the
  autopilot's throttle near 0.75 on a slightly different path.

New port traces: `MW2_KILL_TRACE` (each mover destroyed, with its killer), `MW2_GT_TRACE` (the GT
table and each GT destroyed), `MW2_GAIT_TRACE` (the player's gait states and transition sounds),
`MW2_SOUND_TRACE` now dumps the pool on a `kBusy` refusal, and `MW2_COLLISION_TRACE` names the
touched obstacle's flags; `MW2_CHOOSE_TRACE` prints the NPC weapon choices and fire attempts.

## Clan Wolf: Cold Crescent and Golden Spade (2026-10-29)

Clan 0's thirteenth and fifteenth missions (`0x10078bc0[0][12]` CYANSCN1 Cold Crescent,
`[0][14]` GOLDSCN1 Golden Spade) play to success on both sides and join
`original_cheat_playthroughs` with their sound starts. With them every Clan Wolf mission is
covered.

| Mission | Script | Step | Original success (real s) | Port (s) | Worst order | Sound starts matched |
|---|---|---|---|---|---|---|
| CYANSCN1 Cold Crescent | `tools/compare/cyan_playthrough.script` | 0.0147 | 803.56 | 804.05 | 0.49 (gate orders 2.5 to 5.5) | 33 counts |
| GOLDSCN1 Golden Spade | `tools/compare/gold_playthrough.script` | 0.0147 | 414.80 | 415.55 | 1.12 (Nav Omicron) | 33 counts |

Both missions took several original runs: their targets sit behind walls with narrow lines of
fire, and the original's turns came out a few degrees off the port's and off each other's (a
0.51 s hold at Golden Spade's start: 317.4 to 319.0 degrees on four runs against the port's
319.5). The scripts now rely on what holds whatever the angle: slides along fences, the
autopilot's exact headings, sweeps of the torso and its pitch, and the reticle's sticky pick.

- **Cold Crescent.** The Terraformer core (S_1CCORE, order 7) stands on a pedestal in the middle
  of the pyramid S_BTFPNT, whose octagonal base is walled to 11630 units on every side but the
  south-west, where the boom S_1BOOMA (45 points) fills it; a fence with one gate rings the
  complex. The first script walked timed legs inside and shot the core with a pitch sweep. Two
  original runs showed why that fails: the 1.13 s turn at 170.00 s fell on the launcher's 10 s
  screenshot (the delayed key-down shortened it to 91 degrees against the port's 97.5), and the
  south leg's heading then came out 4 degrees off south, where `FUN_100196a0`'s 0.0625 velocity
  floor lets x move on the original's 3-tick frames but not on the port's 2.67, so the 'Mech slid
  down the fence and reached the pyramid 15000 units off the port's spot, 27 degrees off the
  core's bearing. On a second run a door died to the fight at the gate 1.7 s before the 'Mech
  entered Nav 2's radius, and script order 33 (either door destroyed) failed order 9; the timed
  north leg then stopped against the gate post. The route now slides along the fences, which hold
  it whatever the turns' angles: north along the outside of the east fence until the fence ends at
  the gate and the 'Mech walks in, down the inside into the south-east corner, and west-north-west
  south of the vents to 87000 units from the core with the opening on the line. The boom falls to
  volleys and the core to an LRM strike: CTRL+t (RESET_TARGETTING, `FUN_1001d1b0`) only sets the
  target's `0x1000`, r from there steps forward to the first live 'Mech and r again back past the
  navs to the last valid object, which within the sensors' 175000 is the core (flags 0x400; the
  monorail and the Dropships lie beyond); the lock (`FUN_10041db0`, 16 degrees for 0x16a ticks)
  builds in 2 s and both LRM 20s kill it. In group-fire mode `FUN_10040ff0` replaces
  the fire-group byte with Space's, so `;` does nothing and Space fires the selected (LRM) group.
  The way out slides along the south fence into the corner and up the east fence through the
  gate (re-entering Nav 2's radius reopens the doors). On the original an enemy 'Mech (mover 7)
  walked into the player at 155 s and knocked it back; the slides absorbed it. The seek tone
  MECBYHLX (0xcf) starts once on the original and never on the port: `MW2_SOUND_TRACE` shows the
  port's request refused, eight 0x32 channels holding footsteps and autocannon fire.
- **Golden Spade.** The palace to inspect (order 28) and destroy (order 1) stands inside a fence
  and under a shield dome, TL1SHIEL: a type-6 object 16100 units round whose rays and shots stop
  on its bounding sphere (`FUN_10010940` takes type 6 through `FUN_10010d10`'s sphere hint), so
  from outside it neither the reticle nor a volley reaches the palace. The dome hangs under the
  shield generator S_1ABASE (order 22), a slab in a pit 100000 units north-west, and goes when
  the generator's intact chunk is swapped for its rubble (`FUN_100254e0` unloads the children,
  `FUN_10025900`); the port does the same. The script fires at the slab with the torso stepping
  down from level to its limit, which hits it from the slab or from the rim, then walks north of
  the palace and lets the autopilot head for Nav Omicron, due south through it, stopping 17500
  units short: its obstacle walk would otherwise turn it along the fence. The palace's wings
  stand either side, so the main building is only clear from the north. An upward pitch sweep
  leaves the reticle's pick on the palace (the last object the ray met before it passed over the
  roof), and q, q, i inspect it; a second sweep with the volleys brings it down. Original runs
  showed the other hazards: the roadblock's spikes need the torso swept across them (the start's
  heading varies), a temple on the walk north-west holds a 'Mech up unless stray shots or a burst
  take it, and a volley that opens the palace's fence lets the autopilot walk into the gap and
  stall, so the way to the dustoff backs off north and walks east before the autopilot takes over.
- **Port bug: the torso's 30-degree limit.** Up held for 0.8 s at the generator tilted the
  original's torso to 59.9 degrees (the shim's `el` 599, tenths) against the port's 30.0.
  `FUN_1001a530` copies the record's tilt to the elevation target at `0x1001ae74` with no clamp;
  only the poller's torso_tilt descriptor bounds it, to -60..60. The port's ±30 was a prototype
  limit (`docs/physics-movement-observations.md`).

**Checked and not port bugs.**
- *The original's turns.* The same hold turns the original's 'Mech by a few degrees more or less
  than the port's, and differently from run to run (Golden Spade's 0.51 s start: 317.4 to 319.0
  degrees against 319.5); a key-down on the launcher's 10 s screenshot is delayed and shortens
  the hold (Cold Crescent's first 1.13 s turn: 91 against 97.5 degrees).
- *Collisions with the fights.* An enemy 'Mech walked into Cold Crescent's player on one
  original run; a gate door died to the fight before the player entered Nav 2's radius on
  another, which fails order 9 through script order 33 (the original's doors are shot too).
- *Cold Crescent's lock seek tone* (MECBYHLX, `FUN_1001e990`): the port's request found eight
  busy 0x32 channels (`MW2_SOUND_TRACE`).

**Not examined further** (the test leaves both out).
- Golden Spade's gait sounds differ (WALK2RUN 6 against the original's 11, RUN2WLK 5 against 9,
  NONFOOT 1030 against 809): the original's first WALK2RUN comes at 70.23 s, the port's at
  11.60 s, although the first walks match within 300 units.
- Golden Spade's seek tone plays on the port only (289.63 s, as q targets the palace). A lock
  builds only with a guided weapon selected (`FUN_10041db0`), and each volley's release steps
  the selection to the group's next valid slot (`FUN_100417d0`), so the slot selected then
  decides it; which slot each side had is not traced.

## Cadet training (TNW/TNJ 1 to 6, 2026-10-24)

The six cadet training courses played to success on both sides: all six for Jade Falcon
(`tnjNSCN1`), and 1, 4, 5 and 6 for Clan Wolf (`tnwNSCN1`; course 2, below). The original launches a course as `--mission "tnw1SCN1 -b=lwotrai"`
(Jade Falcon `-b=ljftrai`, the loading picture). Each course flies its own trainer from the
mission's player record, so the port is given that MEK. Every course runs about 2.4 ticks a
frame on the original, so the port uses `--step 0.01326`; course 3 runs at 0.0133 ("Mirror Cage's
hits, continued").

| Course | Wolf trainer | Jade Falcon trainer | Script |
|---|---|---|---|
| 1 NAV COMPUTER | FRM00TRN | FRM00TRN | `tools/compare/tnw1_playthrough.script` |
| 2 MECH HANDLING | FRM00TRN | FRM00TRN | `tools/compare/tnj2_playthrough.script` (Jade Falcon) |
| 3 WEAPONS USAGE | FRM01TRN | FRM01TRN | `tools/compare/tnw3_playthrough.script` |
| 4 HUNTING | FRM02TRN | FRM02TRN | `tools/compare/tnw4_playthrough.script` |
| 5 INSPECTION | TBR00TRN | MDG01TRN | `tools/compare/tnw5_playthrough.script` |
| 6 TRIAL | TBR01TRN | MDG02TRN | `tools/compare/tnw6_playthrough.script` |

One script serves both clans: the courses share their orders and navs, and differ only in
the 'Mechs and a few order details.

| Course | Clan | Original success (real s) | Port (s) | Worst order |
|---|---|---|---|---|
| 1 | Wolf | 104.96 | 104.95 | 0.06 |
| 1 | Jade Falcon | 104.97 | 104.95 | 0.06 |
| 2 | Jade Falcon | 178.67 | 178.53 | 0.14 |
| 3 | Jade Falcon | 278.83 | 278.84 | 0.13 (order 6 left out: 3.8) |
| 4 | Wolf | 174.44 | 174.78 | 0.92 (a 15 s timer) |
| 4 | Jade Falcon | 174.70 | 175.05 | 0.96 |
| 5 | Wolf | 207.35 | 207.25 | 0.12 |
| 5 | Jade Falcon | 207.75 | 207.25 | 0.50 |
| 6 | Wolf | 280.64 | 280.42 | 0.22 |
| 6 | Jade Falcon | 280.63 | 280.48 | 0.15 |

Test: `original_training_playthroughs` (`tests/training_playthrough_test.py`) replays them on
the port against these order times (±1 s); Debug builds run it without frames.

- **1 Nav computer.** Throttle 5 and the autopilot, nothing else. At full throttle the trainer
  turns on a radius of about 11,000 (the yaw rate caps at 15.6 degrees/s above 80 kph), wider
  than the 3,000 nav radius, so the autopilot orbits Nav Beta. On that orbit it met the
  parked instructor (below), and from Gamma it ran into the bays beside Nav Delta. At
  throttle 5 the radius is about 2,700, and the autopilot reaches Delta's bay from Gamma.
- **2 Mech handling (Jade Falcon).** The autopilot takes Nav Alpha for the start. After GO,
  three axis legs (north, west along z=-35200, south along x=-89600) pass outside every slalom
  post to the Final Stretch area. A 34 s wait makes the arrival land after the 45 s good time
  and inside the 60 s O.K. time; Jade Falcon's O.K. time needs nothing else. The autopilot then
  takes Nav Beta - Bay 7 at throttle 5 (at full throttle it circled the bay).
  - Clan Wolf's O.K. time also needs all five turns, so the 'Mech has to weave through the
    gates on timed turns and diagonals. Three original runs of such scripts each went off the
    port's line somewhere (below). The port matched the start, GO and the first gate within
    0.1 s.
- **3 Weapons usage.** LEMMY (no heat), then `\` for group fire once the 'Mech is powered.
  The autopilot runs to Nav Beta.
  - Stationary spheres: a north leg, then east along z=31400 at throttle 4 with the torso at
    its -90 limit, firing. The pass crosses under every sphere.
  - Moving spheres: south into Nav Gamma, then east along z=5500. Stops on the two columns'
    lines (x=131714 and x=135100) fire up and down each column at either twist limit.
  - Gauntlet: south to the Delta-Epsilon line (z=-7787) and the autopilot to Delta. At order
    10 the autopilot heads for Epsilon, due west, which holds the heading at 270. The torso
    swings between its limits 1.6 s ahead of each sphere's pass (throttle 5, then 6 after the
    third sphere), and the swings and windows come from a rig run of the port. Then the
    autopilot takes Mech Bay 1.
  - The moving spheres' last kill came 3.8 s apart: it hangs on single grazing hits (a sphere
    on a 637-tick loop that misses one volley dies a lap later). Their paths match the
    original's within 40 units over the whole run (shim `gtpos`, port `MW2_TRACE_OBJECTS`).
- **4 Hunting.** The autopilot runs to Nav Beta. At 90.5 s the player stops; `e` targets the
  drone and GANKEM destroys it. A 2 s Left turn to ~165 and 2.6 s at full throttle lead
  between the rocks south of Beta (objects 393226, 393232 and 393235). The autopilot then
  takes Gamma and the Mech Bay 6 nav. Taking the autopilot straight to Gamma grazes rock
  393235's corner: one original run walked into it.
- **5 Inspection.** LEMMY (the warehouse turrets fire). The autopilot reaches Nav Alpha. The
  player then walks the warehouse grid on legs that stay in the middle of its alleys:
  - east along the row north of the boxes;
  - south down the column between box columns A and B;
  - east along the row north of the "Hip Actuators" box (GT 47).

  A ~60-degree turn puts the reticle on that box, and `q`, `q`, `i` identify it (order 4).
  The player walks back the same way, and the autopilot reaches Mech Bay 11.
  - A team 2 turret stands in the middle of the alley crossing at (90800, -76580). Walking
    past it held the Jade Falcon trainer up long enough to inspect the next box instead.
  - A leg run 600 units from a box was caught by it on the original, whose turn had come out
    2 degrees different (below).
- **6 Trial.** The autopilot runs towards Nav Alpha. At 139 s the player stops; `e` and GANKEM
  destroy the veteran. Two `n` select the Mech Bay 8 nav (the first lands on Alpha). The
  autopilot reaches it.
  - The veteran's AI diverges from the original's about 140 s in: its maneuvers differ, and
    it dies 5,000 units away from where the original's does.
  - Going on to Alpha first, the port's route home met the wreck where the original's did not.
    Alpha is optional, so the script skips it.

**Fixed: the autopilot's saved throttle (`FUN_10016010`, `FUN_10020490`).** On the
diagonal out of the course 1 bay, the original's trainer held about 82% speed for 5 s while
its obstacle walk ran. The port's went to full speed.
- `FUN_10016010` saves the record's throttle in mover `+0x180` only on a frame without the
  walk (`0x100161c8`). The first clear frame after a walk puts it back (`0x100161ab`).
- For the player, `FUN_10020490`'s edge-only branch (no forward hit, an edge hit) writes
  `+0x180`, not 1/64. When the walk starts with the autopilot, `+0x180` is still 0.
- So every probe frame (every 10 ticks) set the throttle to 0 while the keyboard restored it
  on the others (the probe's `th=0` samples).
- The port kept the pilot's throttle there. Course 1's first orders moved from 1.1 s early
  to within 0.06 s.
- Test: `native_ai` (the edge walk takes the saved throttle, 0 or 1/64; an NPC's takes 1/64).

**Fixed: an unpowered 'Mech's torso turns back to the front (`FUN_1001a530`).** Outside power
state 2, `0x1001aeb1` and `0x1001aec1` zero the torso azimuth and elevation targets (`+0x08`,
`+0x18`), and `FUN_100196a0` keeps running their responses.
- The port froze a shut-down NPC's torso where its search sweep had left it. Course 1's
  instructor parked at Nav Beta with its torso at -15 degrees.
- Its arm spheres sat about 100 units from the original's (`MW2_CIF_PROBE_NODES`; the port
  side is `MW2_TRACE_NODES=x,z,r`).
- Now the 13 part spheres match to within a few units.

**Fixed: the obstacle probe's length (`FUN_10020490`).**
- The probe ahead is `FUN_1002f390`'s approximate length of the velocity (largest component
  plus a quarter of the others) times 0.12987 times 5000. The port took the Euclidean
  length, between 3% longer and 12% shorter depending on the heading.
- In course 6 the original's probe reached the rock north of Nav Alpha (object 393238) as
  the autopilot turned for home, and the port's fell about 200 short.
- The original's side log (`MW2_CIF_RNG`) gives the same rock nodes for the first three
  avoidance decisions.
- Velvet Hammer's order 18, a lance kill whose time hangs on the limo's and lance's walks,
  moved from 204.6 to 206.6 s (original 204.74). The cheat test allows 2.5 s for that order.

**Fixed: the torso pan goes back to the control record (`FUN_1001a530`).** Course 3's probes
compared the torso ramp on both sides (shim `tw cur/target/pan`, port telemetry `twist=`).
Swings, convergence ranges, muzzle positions and shot paths all matched. FEET_TO_TORSO (`m`)
did not.
- The original's controller zeroes the record's pan and raises its reset byte when the
  centring finishes (`0x1001ac1b`), and the torso stays at the front.
- The port only zeroed its own target. On the next update it took the held pan again, and the
  torso swung back to the limit within a second.
- A target past the twist limit is also written back with the pan's set byte (`0x1001ae5e`).
  The port let the pan wind up past a sub-90 limit instead, so a later short opposite tap did
  nothing (the twist pitfall the Flame Tongue scripts worked around).
- Now the 104-degree centring turn and everything after it match the original within a degree.
  Test: `sim_test` (both write-backs).

**Findings that are not port bugs.**
- **Axis lock.** A walk within about 4 degrees of an axis keeps the other coordinate exactly,
  at full speed too: each update starts the cross component from zero, and at 2.4 ticks a
  frame it never passes `FUN_100196a0`'s 0.0625 floor.
  - The scripts use axis legs for exact lines, and keep diagonal legs more than 5 degrees off
    an axis (a 267-degree leg slid west into a slalom post).
- **Turn noise.** A held turn key moves the heading about 1.2 degrees a frame, and the original
  takes keys on frame boundaries, so most of its in-place turns land within a frame or two of
  the port's (outliers below).
  - The heading also keeps moving for about 0.8 s after the key is released (the yaw
    response tail): wait before throttling up.
  - Legs between walls therefore need about 500 units of margin over 10,000 units of travel.
- **Reticle picks beside the ray.** `FUN_100299e0` divides the ray's dot product by
  `FUN_1002f390`'s approximate length, which is up to 12% short on a diagonal. The inflated
  projection makes a sphere (type 6, accepted on the hint alone) answer a ray passing up to
  ~800 units beside it: course 3's reticle picked a target sphere 10 degrees off. The port
  does the same.
- **Keys.** The Up arrow (`torso_tilt_plus`) pitches the torso down.
- **Original runs must not overlap.** Two launcher runs share the Wine prefix and its log
  paths; a run started during another recorded the other mission's probe. Delete such a cache
  entry.
- **Keep captures off key events.** A slalom run with `--interval 40` captured the screen at
  40.0 s, exactly when a turn key went down. The key was delayed by about 0.2 s, and the turn
  came out 39 degrees instead of 57. Pick an interval whose multiples miss every scripted
  event by a second or more.
- **Group fire pressed during startup is ignored** (both sides): `\` at 3 s left the trainer on
  single fire. Press it once the 'Mech is powered (about 6.2 s).
- **Single fire and 0.1 s taps.** Single fire moves to the next weapon when the trigger is
  released. The launcher holds a tap 0.1 s, so with taps 0.1 s apart a release and the next
  press land together, and whether a frame sees the release is frame timing. One long
  column dwell flipped the arm on one side and not the other. Then the original fired its
  left arm on the gauntlet's north passes, about 500 units from the port's right arm, and
  missed every north sphere. Use group fire.
- **Turns and frames on the original.** One 1.11 s hold turned 92 and 99 degrees in two
  original runs (94 on the port), and a key once arrived about 0.25 s late (a 62-degree turn
  instead of 77). Slow stretches of frames (3.6 to 4 ticks a frame) shorten turns and narrow
  the axis lock: a 273-degree leg locked to the axis, and a 176-degree leg did not. A busy host
  (a model server, or the shim's `nodes` probe walking the ray list) drops the original to 4 to
  5 ticks a frame, and such runs do not compare. Timed weaving such as Clan Wolf's slalom
  does not reproduce; axis legs well inside the lock and the autopilot do.
- **The launcher stops the game at the end of its timeline:** 0.2 s after the last event, or
  up to 40 s later with `--until-exit`. Keep a capture (`--interval`) past the expected end of
  a mission, or a probe log that just ends reads as a frozen state.
- **Marginal passes vary.** Course 3's stationary pass on single fire gave each sphere about
  three hits for its three hit points, and two of seven original runs left one alive. Group
  fire doubles the hits.

## Clan Wolf course 2 and the instructor, seen (2026-11-07)

Playing the Clan Wolf slalom (`TNW2SCN1`), the user found nothing marking the course and the
instructor's Timber Wolf see-through from behind. Frames from the cached original runs and one
new run (`tnw2_playthrough.script`, captures at 0, 5 and 10 s) against the port at `--step
0.01326` showed two rendering bugs; the orders were already right.
- **The course.** The turns are reach orders on type-0 navs (`TNW2GOU1..5`, radius 1500,
  between each pair of posts), so neither game chimes or marks them (`FUN_1000a3b0` marks only
  navs that exist); the original's sound log has no sound at any turn. What marks the course
  is five `T_1LINE` stripes on the ground (`TNW1MAP1` objects 18..22), which the original draws
  (its 63 s frame) and the port did not: the stripe's stored face normal points down and its
  winding up, and the original takes the winding (`FUN_10028ed0`,
  [cockpit rendering](cockpit-rendering-observations.md)). The port draws them since.
- **The instructor.** From behind at 10 s, the original's Timber Wolf torso is solid and the
  port's showed the sky through it. 603 of the model's 616 faces are mode 7, which the port drew
  at 210/255 opacity as if every one were canopy glass; `FUN_10026b30` draws mode 7 through
  `FUN_1002bd20` like mode 5 with affine UVs, and `FUN_100649e0` sets no blend state. Mode 7 is
  opaque now, and the two frames match. Test: `rasterizer_test`.
- **CTRL-Q.** The user's CTRL-Q at the end of a mission did nothing under the modern controls.
  At the "Press CTRL-Q to exit..." prompt it worked in every setup tried, a private
  `kwin_wayland` at 3840x2160 and scale 1.45, fullscreen on Vulkan with the user's control table
  included. Before the prompt it did nothing in either scheme, and the original exits there too:
  `FUN_10036440` case 0x59 sets `DAT_1017f098` whenever no prompt is up
  ([network observations](network-observations.md)). The port now exits on EXIT_SIM at any time,
  and the modern controls take CTRL-Q with the free look's Left Ctrl as well as Right Ctrl.
  Tests: `sim_test`, `modern_controls_test`, `play_runtime_test` (`check_quit`).

## Audit against cached original frames (2026-11-09)

The port was rendered at the moments of 84 cached original frames (`scratch/original-cache`,
each run's script matched by hash against `tools/compare` and its git history) in twelve
missions: Amy, Bronze Anvil, Arkham Bridge, Trial 3, Flame Tongue, Silent Thunder, Plum Wine,
Mirror Cage, Blade Splint, Jade Falcon course 2, Rust Heart and Pyre Light. The pairs showed
three port faults, which the function map and the playthrough tests could not see (a function
counts as ported once the code cites it, and the tests compare order times and sound counts).

- **Draw distance.** Rust Heart at 50 s, Blade Splint at 29 s and Silent Thunder at 20 s: the
  port drew buildings, pillars and a fire on the horizon that the original's frames do not have,
  with the same nav distance and speed on the HUD. The world's `VIEW` chunk gives the camera its
  far distance (`0x1003bd10`, 35000, 70000 and 100000 here) and the port drew every world to
  150000 ([terrain](terrain-observations.md)). With the chunk's distance the three frames match.
- **A hill missing under the 'Mech.** Silent Thunder from 29 to 35 s: the original shows the
  slope beside Nav Alpha that the 'Mech is climbing, the port showed the flat ground through it.
  Mover positions matched the original's probe (18909, 1754, 8525 at 29.96 s against the port's
  19083, 1818, 8489 at 30.01 s). The mountain (TLAMTNWA) stands at scale (2, 1, 2) and the port's
  face normals were the unscaled mesh's, so the back-face test ran against a plane twice as
  steep, which the eye was under ([cockpit rendering](cockpit-rendering-observations.md)).
  `FUN_1003fce0` scales the vertices before `FUN_100294f0` takes the normals; with that the
  frame at 30 s matches.
- **Reticle of the training Firemoth.** Jade Falcon course 2 at 40, 80 and 120 s: the original
  shows the gold broken circle (RCLINOP, 0x6a), the port showed the green RETICLE. The trainer
  has no weapons, its weapon records are dead, and the port's empty HUD records defaulted to
  ready.

Two differences are not faults:

- **Blade Splint's sky** is far brighter or darker than the original's at 29 and 145 s and
  close at 58 and 87 s. `FUN_10027760` scrolls the sky per frame (0.00096 of a texture here), and
  the original had drawn 1970 frames by 29 s and 10360 by 145 s against the port's 2148 and
  10740: 0.17 and 0.37 of a texture apart, 0.04 and 0.07 at the other two.
- **Trial 3 at 30 s** shows "Destroy First Trial Mech successful." in the port alone. This was
  first put down to timing. It is a fault, found in the sweep below: with voices on, the
  original shows no message text at all.

### The instrument views

The target camera pane was black in every original capture. The game does draw it: the view is
a render pass of its own (`FUN_1001bfe0` ends it with `ATI3DCIF_RenderEnd`), which is why a
one-frame primitive log of the main view held nothing for the pane. Its vertices are relative
to the pane (x 21 to 81, y 20 to 79 for a 102 x 79 pane), the draw pointer stays at the frame
and the viewport state holds the pane's rectangle (349, 20, 428, 122). The shim clipped to the
viewport without moving the vertices to it, so everything fell outside. It now adds the
viewport's corner (`tools/ati3dcif_shim/ati3dcif.cpp`; the main view's viewport starts at 0, 0,
so its frames are unchanged), and the primitive log shows each pass's surface, viewport and
state changes.

With the pane visible, `tools/compare/amy_views.script` (target display 1, 2 and off, then
the rear view, the down view and the HTAL) showed four port faults:

- **Target display 1** is the image enhancement, blue edges on black; the port drew a lit
  textured model. `FUN_100215d0` sets `DAT_1018251c` to `DAT_101813cc == 1`, which the port
  had read as "lit".
- **The target's model** is its representation 0 in the pane (`FUN_100260a0(mover, 0)`): at
  660 m the original shows the full model, the port showed the main view's coarse one.
- **No textures** in any instrument view (`FUN_10011f50` sets `DAT_10182538` to 0xb00): target
  display 2 is a dark flat-shaded model, where the port's was textured and unlit.
- **The player's own 'Mech** is hidden for the rear and down views (`FUN_10010080`); the port
  drew it, so the down view was the cockpit's light grey and the rear view had its struts.

Read from the same routines and fixed with them: the ordnance view (instrument 2's mode 5) draws
the tracked shot's camera, where the port only cleared the pane. And once the cockpit no
longer covered it, the down view was the sky's colour: at exactly 90 degrees of pitch the float
tangent is negative and the port's horizon fill took the wrong half. After the fixes the
target pane matches at 10 and 18 s (display 1; by 26 s the two fights have turned the target
differently) and at 13 s (display 2), the down view is the ground's colour (62, 45, 57 against
the original's 58, 40, 58 in its 15-bit frame) and the rear view matches apart from a fire the
original's fight had behind it. Tests: `native_hud_test` (`instrument_views`), `cockpit_test`, `scene_test`,
`play_cockpit_test.py` (`check_instrument_views`).

The shim's change gives every cached original run a new key, so earlier cache entries are no
longer found by `run_original_script.py`; their files remain.

A read of `FUN_10036440`'s jump table (`0x10036d08`, 77 cases for commands 0 to 0xa7) against
`Simulation::dispatch_command` found three more differences, besides CTRL-Q (2026-11-08):
DUMP_GIF (CTRL+P) was not handled, TOGGLE_AUTOEJECT showed no text and both it and
ENHANCED_VISION ignored the power-up flag ([input](input-observations.md)). Every other case
the original handles has a handler in the port.

## Every single-player mission against the original (2026-11-10)

Each of the 68 `*SCN1` worlds was launched on both sides for 16 seconds and the frames at 5, 10
and 15 s paired: the 42 missions that have a playthrough script with its first 15.5 s, the
rest with full throttle at 8 s (`--keep-userstar` and the disc's star files on the port's side,
as a command-line launch of the original has them).

- **The 14 NetMech arenas** load on neither side. `MECH2.EXE apacscn1` takes a page fault at
  `0x1003f44e` ([scenes](scene-observations.md)); the port stops with the missing MEK.
- **The 54 others** load and show the same world, HUD and cockpit at all three times, apart
  from the faults below and from what follows the frame count (the sky's scroll, moving
  debris and the gait's phase).

Faults the pairs showed, all in the port and all fixed:

- **The light of Blade Splint and of the CHED Trial.** Their planets carry a `LITO` chunk: an
  object three `TSK` orbits carry round the origin, whose position the frame routine stores in
  the camera's light vector every frame (`0x100048db`). The port lit both worlds from the
  `LITE` chunk, straight down, so the cockpit struts were lit below and dark above on both
  sides where the original's are lit on the left and dark on the right, and every building
  was lit wrongly with them ([cockpit rendering](cockpit-rendering-observations.md)).
- **The top of the cockpit struts.** The port cut the upper left strut off about 30 pixels
  under the top of the frame. The window frames are a class-0xa0 part, which the original
  draws after the world in a pass of its own with the near plane at 8.
- **The cockpit sinking at speed.** In the training courses the top bar of the Firemoth's
  cockpit sat 24 pixels low at 10 s and about 50 at 15 s. The 'Mech controller sets the two
  torso nodes' rotations outright every frame, so the gait's rotation tracks on them never
  show; the port kept them and pitched the head, the eye's parent, 3.2 degrees at a walk and
  8.5 at a run ([gait](physics-gait-runtime-observations.md)). With them dropped the bar is
  within 6 pixels at every time.
- **Message bars the original does not show.** The CHED Trial at 5 s had "Destroy Enemy Mech
  Star 5 successful." across the top of the port's frame and another bar at the bottom. With
  voices on, a message without a sound is dropped and one with a sound only plays
  ([cockpit messages](cockpit-messages-observations.md)).
- **The ten Trials of Grievance with the disc's enemy star.** `EN01STAR.BWD` as shipped leads
  its star with a second human slot (a Mad Dog whose GPS `+0x0e` is 0) and follows it with a
  mover whose byte is 1. In the original the Mad Dog's star becomes the player team and its
  paperdoll the cockpit's, neither mover thinks, and five of the Trials (COLB, EDAM, GOAT,
  RICO, WHIZ) are over at once and exit after 11.6 to 12.0 s. The port gave both movers AI,
  kept its own team and paperdoll and played on ([AI and missions](ai-mission-observations.md)).
  After the fix the order states, team, mission state and exit (11.8 s) agree in all ten. The
  shell rewrites the file when a Trial is launched with an enemy star, so this is the state of
  a fresh install and of a Trial launched without one.

Found by reading the same routines, with no frame to show it: `FUN_1002b370` shades a mover
part by its damage level (`1 - level / 15`, or `1 + level / 15` on 16 planets), which the port
did not apply.

Two things the pairs do not settle. Cold Crescent's footsteps (the playthrough test's
`MECFSMED` count) were 627 and 682 in two runs of the original and 589 to 609 in the port,
settled on 2026-11-13 as the fight's course (next section). And the planet flag for
`FUN_10043430`'s effect light is off in every shipped world, so that light is not ported beyond
its state.

## Cold Crescent's footsteps (2026-11-13)

The port started fewer of the player's footsteps (`MECFSMED`, 0xd6) on Cold Crescent than the
original: 586 at the test's step 0.0147 against 627 and 682. The original's sound log holds
only the samples that got a channel, so the shim now also logs every request with its result
(`MW2_CIF_SOUND_REQUESTS`, [original-capture.md](original-capture.md)), and a third original
run was made with it (cached as `c2f517ddcb30c45a64be`), a fourth to 408 s with the movers'
contacts as well (`MW2_CIF_STATIC`). Logs and scripts are in `scratch/footsteps-2026-11-13/`.

What agrees:
- **The requests.** The third original asked for 876 footsteps and started 632; the port asks
  for the same 876 and starts 586. The gait is the original's.
- **The pool.** Every early end in the original's log is a takeover by a higher priority, as
  `FUN_10030df0` does and the port models; channels come free at the sample's end (within a few
  ticks of the mixer's latency); bump sounds (`MECBLDC1`) are requested as often on both sides
  (40 to 211 per 40 s against 48 to 219 from 160 to 360 s).
- **The first 400 s.** Between 160 and 400 s eight channels are about 95% busy on both sides,
  mostly with NPC footsteps (`NONFOOT`, 0x103) waiting out their distance delay, and both
  refuse about as many footsteps: 157 and 148 in two originals against 165.

What differs is 400 to 640 s: the original refused 34 footsteps, the port 122, with 648 NPC
footstep requests against 1336. In the original two NPCs are within earshot (50000 units) then,
in the port five: lancemate 2 and enemies 3 and 4. They are there because of the gate. The
player enters the walled complex at 187 s; lancemate 2 (state 5, follow) reaches the gate
behind it at about 220 s, its formation offsets agreeing with the original's within 2000 units
up to then. In two original runs it passed outside, walked south along the east fence and then
west, and was 100000 to 250000 units away after 440 s; in the fourth it went through the gate,
as the port's does at 0.0147. Whether it goes in turns on the fight there (in the fourth run it
had bumped enemy 7 at 209.8 s), and the port takes both courses too: outside at steps 0.0145,
0.0148 and 0.0149, inside at 0.0146 and 0.0147. Run outside, the port's NPCs near the player
after 440 s match the original's (2.0, 2.0, 2.0 and 2.0 from 440 to 600 s at 0.0148 against
2.0, 2.0, 1.9 and 1.0), and the port starts 713 footsteps at 0.0148 and 615 at 0.0149. So the
count follows the fight, like the weapons' sounds, and is not a port bug. The 0.0148 run also
ends without success, like the third original's.

The comparison script had a fault of its own: `compare_sound.py` took a start's tick from the
rate setter after the init, which still shows the previous sample's, and counted samples taken
over during their own distance delay as heard (1209 NPC footsteps in the 2026-11-09 log for
1170). It now skips that line.

**The playthrough tests after it.** Dropping the torso tracks moves every 'Mech's aim node a
little, and four fights took another course: Burning Chrome, Aquiline Fire, Cold Crescent and
Golden Spade each left a sound count's tolerance (large lasers 103 for 84, autocannon 12 for
37, missile tracks 74 for 81 and 11 for 15). Run at five steps round the test's own, with the
tracks and without, those counts cover the same ranges either way (Burning Chrome's lasers 92
to 108 against 84 to 108, Aquiline Fire's autocannon 12 to 49 against 9 to 60), so the old
agreement was the step's, not the model's. The tolerances now cover the five-step range, two
counts are left out, and each change is noted at its mission in
`tests/cheat_playthrough_test.py`. The orders are unaffected except Cold Crescent's gate order
27 (0.9 to 4.9 s early over the five steps).

Tests: `sim_test` (`test_light_object`, against the light vector read from the original's
memory), `cockpit_test` (the cockpit pass, the damage shade), `scene_test` (torso nodes),
`native_ai_test` (`controllers`, `gps_controllers`), `cockpit_messages_test`,
`play_cockpit_test.py` (`check_cockpit_light_and_pass`, five pixels of the original's frame).
