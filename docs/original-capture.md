# Original-game capture through a replacement ATI provider

The original `MW2.DLL` now runs the `AMY_SCN1` mission under Wine using the
clean-room `tools/ati3dcif_shim` library. This removes the missing-library launch
blocker. It does not reproduce the original ATI hardware renderer: the shim's
colors, texture coverage and clipping remain visibly incomplete.

The recovered prefix is preserved at `scratch/original-runtime`. The successful
20-second run is retained at `scratch/m6-recovery/original-mission/` (seven desktop
screenshots), `original-mission.log` and `original-mission-cif.log` alongside it.
`original-capture-manifest.json` pins the host, original DLL, replacement DLL,
draw log and screenshots. The DLL matches the supplied target SHA-256
`c0509cefd31887301bd86ef8cca748211af224d9cce1a40cf87d2da6e942a739`.
These files contain supplied game content and remain ignored.

Reproduce with the existing prefix:

```sh
bash tools/ati3dcif_shim/build.sh scratch/original-runtime/shim-build
MW2_SCRATCH="$PWD/scratch/original-runtime" \
  bash tools/ati3dcif_shim/run_original.sh --seconds 20 --interval 3 \
  --shots "$PWD/scratch/original-comparison" -- amy_scn1 -s
```

Give the mission in lower case. `FUN_10027460` matches SKYGND.PAR's lower-case
`mission=` keys with a case-sensitive `strncmp`. With `AMY_SCN1` no line matches, the
sky quad keeps zero UVs, and the sky is drawn as one flat texel
([terrain-observations.md](terrain-observations.md)).

For a new prefix, set `MW2_SCRATCH` to a new scratch directory and run
`bash tools/ati3dcif_shim/setup_prefix.sh`, then the build and launch commands
with that directory. Setup copies the supplied disc and the uncompressed PE
`MECH2.EX_` to `MECH2.EXE`; it never writes to `extracted/`. Wine, Xvfb,
ImageMagick's `import`, clang, lld-link and llvm-dlltool must already be installed.
The launcher waits for the prefix's Wine server because Explorer can return
before its child game, and terminates only that prefix at the time limit.

The native parser (`FUN_100373e0`) accepts `AMY_SCN1` as an archive identifier.
`AMY_SCN1.BWD` instead selects a loose DOS file and fails to load. Its `-s` option
disables sound. Without it this host hit Wine's mmdevapi assertion during legacy
audio initialization. The successful run reached the actual mission loop and
issued more than a thousand frames of texture registration and primitive calls.

The shim implements the eleven imports inventoried in
[binary inventory](binary-inventory.md). Its ABI follows the MW2 call sites,
including the 40-byte vertex and 0x44-byte texture descriptor. `compat.cpp`
provides an optional process-memory timer callback wrapper for WAIL32; no game
binary on disk is patched. The successful audio-disabled run does not validate
that wrapper or the original audio runtime.

The captured cockpit contains the radar ring, weapon rows, compass, gauges and
damage diagram, establishing that original mission/HUD code executes. A matching
mission-start layout comparison and recorded combat replay are still outstanding:
these captures have neither synchronized input/time nor a faithful graphics
provider. They must not be labeled pixel parity or used to close M6's exit item.
The next capture task is to fix the shim's surface/color/viewport contracts,
select matching chassis/resolution, capture before advancing the simulation, and
compare named CPIT panes and combat state against the reconstruction.

## Mission-start layout comparison (milestone 7 review, 2026-10-20)

A manual side-by-side of original frame `shot001` (640x480 game area inside the
1024x768 Wine desktop) and `mech2 play ... --ticks 0` at 640x480 (both images are
local scratch files, not committed) shows the same instrument placement: radar ring
position and radius, compass tape, the two weapon-row columns with the selection box
on slot 0, the altitude tape x position, the target-view box at about (20,349)-(123,428),
the heat and dH/dT bars at about x 220-410, y 428-436, the speed text near (550,459)
and the paperdoll pane.

Differences, none of which are resolved by this comparison:
- the original starts with the mission's default chassis (LPLAS/MPLAS/LRM20), the
  port run used `TBR00STD.MEK`;
- the original view starts inside a dropship/corridor structure, ours on open terrain,
  and the altitude tape reads 35..20 in the original, 65..50 in ours. Resolved: the port
  had a non-native AABB push-out ejecting the spawn from `S_1WCRNA`; without it the mech
  lands on `S_1PLTFR` and after 60 ticks matches `shot004`'s heading, altitude tape and
  view (see `physics-terrain-contact-observations.md`); grey 3D struts and an overhead
  band in the original are not drawn by the port;
- the radar cone draws differently, the original `0kph` lacks the space ours has, and
  the "Heat" label is not visible in the original. The colours were wrong because Wine
  presents MW2's 5:5:5 pixels as 5:6:5; the shim now converts locked surfaces (see
  [ATI3DCIF reference](ati3dcif-reference.md)), after which the colours match.

This is a layout check by eye, not pixel parity. Milestone 6 is recorded as complete
in `MILESTONES.md` only because its hardware exit criterion was replaced by binary
evidence plus headless rendering. Hardware pixel equivalence and synchronized combat
comparison stay open, as the paragraph above says.

## Sound-enabled original run (milestone 7, 2026-10-20)

`-s` only clears the sound flag (`FUN_100373e0` case `S`: `param_2[1] = 0`). To record
the original's mix without an audio device, Wine was pointed at its ALSA driver
(`HKCU\Software\Wine\Drivers` `Audio=alsa`, reverted afterwards) with
`ALSA_CONFIG_PATH` naming a self-contained config whose only `pcm.default` is a
`file` plugin over a `null` slave. Including the system `alsa.conf` does not work:
its `conf.d` hooks (PipeWire/Pulse) override `default` afterwards.

Result with `AMY_SCN1` and sound enabled: WAIL32 calls `waveOutOpen` once
(`CALLBACK_FUNCTION`, format at `0x10071b28`) and the game then held the "DROP PROCEDURE
INITIATED" screen. `-s` does not avoid this: WAIL32 still opens `waveOut`. Thread
backtraces (`winedbg bt all`) showed a deadlock, not a missing device:

- WAIL32 duplicates its starting thread's handle at startup (`0x20001ad8`:
  `DuplicateHandle(GetCurrentThread())` into `0x2001c598`).
- Its `waveOut` callback (`0x20008e6d`) begins with `SuspendThread` on that handle and
  resumes it when done. Windows 95 delivered these callbacks on another context.
- Wine's winmm delivers `WOM_OPEN` synchronously inside `waveOutOpen`, on the main
  thread, so the main thread suspended itself inside the game's sound start-up
  (`MW2.DLL` `0x10030d9f`). MW2's own timer kept animating the drop screen
  (`0x100080e4` -> `0x10059d14`).

The M6 capture only got past this because `waveOutOpen` failed in that environment. The
shim's compat layer now also hooks WAIL32's `waveOutOpen` import: `CALLBACK_FUNCTION`
messages are queued to a dedicated delivery thread, and the original callback is called
through a register-restoring thunk. With it the original reaches the mission with `-s`
and with sound. Reproduce the sound capture with a fresh prefix:

```sh
export MW2_SCRATCH="$PWD/scratch/original-fresh"
bash tools/ati3dcif_shim/setup_prefix.sh
bash tools/ati3dcif_shim/build.sh "$MW2_SCRATCH/shim-build"
WINEPREFIX="$MW2_SCRATCH/wineprefix" wine reg add 'HKCU\Software\Wine\Drivers' /v Audio /d alsa /f
ALSA_CONFIG_PATH=/path/to/file-sink.conf \
  bash tools/ati3dcif_shim/run_original.sh --seconds 45 -- amy_scn1
```

where the ALSA configuration defines only `pcm.!default` as a `file` plugin (`format
"wav"`) over a `null` slave, so nothing reaches real audio devices. A 46 s run produced
an 11025 Hz, 8-bit, stereo stream (the WAIL32 format `FUN_10030d50` requests) with about
1.8 MB of non-silent samples. The `null` slave has no clock, so buffers complete at once
and the file holds more silence than real time (117 s of samples); sample content, not
timing, is comparable. `MW2_DLL_OVERRIDES` (for example `winepulse.drv,winealsa.drv=d`)
adds Wine DLL overrides to the launcher for silent runs. The captured stream is a local,
ignored artifact (`scratch/original-audio/`); it has not yet been compared with the
port's mix.

## Mover state probe

Set `MW2_CIF_PROBE` to a Windows path (and `MW2_CIF_PROBE_EVERY` to a frame count, default
10) and the shim writes one line per sampled frame from `MW2.DLL`'s memory, relocated from
the Ghidra image base: the tick, the player index, the hits-taken statistic, every mover's
team / kind / flags / AI state / target / maneuver / power state / heat / position / heading
and the player's weapon records. `tools/compare/run_original_script.py` enables it and
`tools/compare/compare_probe.py` lines the log up with the port's `movers` telemetry. The
probe only reads memory; the game's bytes are never written.

Since 2026-10-23 the line also carries `ord=`, `FUN_1000b1e0`'s order runtime: for each team
(`DAT_1013bdc0`, records 0x3c0a apart from `0x1013bdd0`) the current order `DAT_1013bcc0[team]`,
then each order's status byte (`+0x3a`, 0x13f apart) as a hex digit (5 succeeded, 6 failed, 7
bound, 3 active); `tnav=x,z`, the position of the player's nav target; and the first sampled
frame writes a `probe navs` line with the whole nav table (`DAT_10117ef0`, index:x,z/flags/
radius). The port's `movers` telemetry and its one-time `navs` line carry the same fields.

Since 2026-10-22 the line also carries the player's shots, `DAT_10184848` (mission over),
`DAT_1017f5ac` (the icanthackit override), `DAT_1017f098` (SimMain's exit), whether a cockpit
message is playing (`DAT_101839cc`), the player team index and that team's `+0x38` result,
and `ATI3DCIF_Term` appends `probe term ... stats=` with the 0xd6-byte statistics block
(`DAT_10177e80`) as the mission tears down.

Two opt-in fields (2026-10-24). `MW2_CIF_PROBE_GT=<i,j,...>` appends `gt=i:hp/flags,...`, the
ground target records at `DAT_10113f40` (0x40 apart; integer hit points `+0x08`, flags `+0x00`,
bit 4 destroyed; `FUN_1000a280`, `FUN_10044350`); the GT index is the one the port's `targets`
line and the order targets (`0x4xx`) use. `MW2_CIF_PROBE_NODES=x,z,r` appends `nodes=` with every
node of the ray list (`DAT_1017f6a0`'s sentinel `+0x10`, chained through `+0x10`) centred within r of
(x, z): type `+0x24`, flags `+0x02`, world centre `+0x34..+0x3c` and radius `+0x40`. The launcher
installs the shim from `scratch/original-runtime/shim-build` (`build.sh`'s argument above); a build
left in the default `scratch/shim-build` is not the one that runs.

With `MW2_CIF_PROBE_GT`, `gtpos=` (2026-10-25) gives each probed record's chunk node position and,
after `@`, its ray-list node (chunk `+0x1c`, `FUN_10025950`): world centre `+0x34..+0x3c` and `t` type
`+0x24`, or `@-` when the chunk has none. That centre is the position `FUN_10025970` hands the AI.
Then `L<index>/<levels>`: the ray node's current WTB (`+0x20`) in its level chain (`+0x1c`, next
`+0x0c`), and `v` with the level's first vertex (`+0x00..` local, `+0x0c..` the position the
polygon ray tests) and `n` its first face's normal (`+0x14`, x100). The kind-2/7 entries of
`nodes=` likewise end with `L<index>` and `w` (transformed by a draw) or `l` (still local), and the
line carries `lods=`, the camera's LOD scale (`PTR_DAT_101824dc + 0xa0`, x1000).
`MW2_CIF_PROBE_OWNER=<mover>` makes `proj=` list that mover's projectiles instead of the player's.
Each mover record also ends with `ai=controller:flags/hostile/event/n0.n1.n2` (mover `+0x10`, 0 for
the player and 2 for AI, `+0x152`, `+0x154`, the leader event `+0x144`, and the state counts of the
three AIT tables at `+0x11c..+0x124`) and
`wn=count:state/rounds,...` (the physics record's weapon count `+0xa8` and each record's `+0x08`
and `+0x20`, what `FUN_10020b50` reads). The port's `movers` lines carry the same two fields.
The port's `MW2_TRACE_AI_OBJECTS=1` prints one `aiobject` line per GT record at the start: index,
name, intact object, hit points, AI position, census radius, flags, team, `ray=` (whether the chunk
has nodes) and the object's type, mesh count, hidden flag and parent.

Heading (2026-10-26, always on). After `h`, each mover gets `hd`, the heading `+0x60` in
hundredths of a degree, and `yr target/current`, the leg yaw response on the physics record
(`+0x38` / `+0x3c`, degrees a second, in hundredths), which `FUN_100196a0` integrates. The
port's `MW2_TRACE_YAW=1` prints `yaw tick= h= yr=target/current speed= throttle=cur/target
rudder=` for the player every update.

Weapons and torso (2026-10-24, always on). Each mover gets `tw cur/target/pan/tick/duration`
and `el`: the torso azimuth ramp on the physics record (`FUN_1003a280` on `+0x04`: current
`+0x0c`, target `+0x08`, last tick `+0x04`, duration `+0x10`) with the control record's pan
`+0x04`, and the elevation `+0x1c`, in tenths of a degree (the tick and duration raw). The
player's block adds `conv=range/hit`, from `FUN_10042060`'s ramps (`+0xa0` current range, `+0xb0`
last reticle hit), and `pick=` (the reticle node `DAT_1018e95c`, its `+0x00` word and flags
`+0x02`). Also `shotnode=x,y,z` (mover `+0x48`, the node `FUN_10042130` aims shots from) and
`proj=x,y,z@vx,vy,vz;...`, the player's live projectiles from the pool `DAT_100875b0`
(0x50 a record: active `+0x38`, owner `+0x40`, velocity `+0x08`, object `+0x2c`, whose node
position `+0x60` `FUN_1000fe80` reads). The port's `MW2_TRACE_SHOTS=1` prints each player shot
(location, position, heading, twist, muzzle, convergence point, range).

A `probe pal` line is written whenever the palette state changes: the current slot
`DAT_10182764`, the fade flag `DAT_10182768`, its target slot `DAT_10182770` and frames left
`DAT_10182780`, the twenty PALG ids `DAT_100e4d10`, and `FUN_10063d50`'s float table
`DAT_10086880` at indices 0, 4, 32, 48, 0xe0 (sky) and 0xef (ground) as `f<index>=r,g,b`: the
colours `FUN_10026f90` gives flat faces.

The viewport state (16) is the origin of the vertex coordinates as well as their clip: an
instrument view (the target camera, the rear and down views) is submitted relative to its
pane, with the pane's rectangle as the viewport. The shim adds the viewport's corner to every
vertex (since 2026-11-09; before, those panes stayed black). A frame for the shim is one
RenderBegin / RenderEnd pass, and each instrument view is a pass of its own, so with a target
displayed the frame numbers alternate between the main view and the pane.

`MW2_CIF_PRIMS=<path>` with `MW2_CIF_PRIMS_FRAME=<n>` logs every primitive call of frame n
in submission order: the primitive type, list or strip, the vertex count, texture enable and
select, shade mode, the texture as `t=WxH#hash` (FNV-1a over its level-0 texels as 5:5:5 RGB
without the alpha bit, so a level converted to 5:6:5 hashes the same; hashing each CEL's
pixels the same way names it), and up to eight vertices as `x,y:r,g,b`. It shows what the game submits
(the colour a flat face was drawn with, whether a face was drawn at all) independently of the
shim's rasteriser. A `begin` line gives the pass's draw pointer, pitch and viewport, and `state`
lines its state changes, in order among the primitives. Like the RNG log it stays in the prefix; run with `--no-cache`.

`MW2_CIF_FACES=1` (with the two above, and `MW2_CIF_RNG` set, since the hooks are installed
with its trace) adds two kinds of line to that frame. `remap attr=0x.. header=0x..,0x.. kind=..
depth=..` is each face the main view's material map `LAB_1002a0c0` is given: the face's
attribute word as it stands in memory, the first two words of its mesh header (`+0x20` of
the face record) and the header's `+0x24`. `face attr=0x.. n=.. mask=0x..` is each polygon the
dispatcher `FUN_10026b30` is handed, before its primitives: the mapped word, the vertex count
and the clip mask. Both functions are reached through the pointers `0x10182548` and
`0x1018254c`; the shim redirects the immediates of the two `MOV`s at `0x100046c6` that load
them. It tells what a face's attribute is when it is drawn, which the file does not: Golden
Spade's shield dome is stored as `0x2070` (mode 2, outlines) and drawn as `0x0210` / `0x0220`
(mode 0), because the TSK type 1 task rewrites its faces (ai-observations.md, section 2.2.1).

## WAIL32 call log

Set `MW2_CIF_SOUND` to a Windows path and the shim redirects `MW2.DLL`'s import-table entries
for the wail32 sample calls (`AIL_init_sample`, `AIL_start_sample`, the volume / pan / rate /
loop setters, `AIL_end_sample`, `AIL_stop_sample`, `AIL_resume_sample`, zero-length
`AIL_load_sample_buffer` end marks and `AIL_allocate_file_sample`) and `WINMM!mciSendCommandA`
to wrappers that call the real function and append one line: the frame, the game tick,
the handle and, from the `DAT_10183a70` channel block, the channel, sound id, priority word,
volume, pan and start tick. A streamed sample (`FUN_100316e0`, serviced by `FUN_10031500`)
starts with `AIL_init_sample` and its first buffer load, so the `init` line is the start
event; `AIL_start_sample` is only used for file samples (`FUN_10031ac0`). Volume, pan and
rate are re-set every service, so a change is logged at most every 36 ticks per handle. MCI
status polls are logged when their item / return pair changes. `run_original_script.py
--sound` enables it (and drops `-s`); `tools/compare/compare_sound.py` matches the starts with
the port's `--audio-wav` log, which prints the same arguments per start. The Wine prefix
reaches PulseAudio, so the samples play in real time and the voice messages end when they
would on hardware, which the mission-end timing depends on.

The log holds only the samples that got a channel. With `MW2_CIF_SOUND_REQUESTS=1` as well
(2026-11-13) it also gets a `req` line for every `FUN_100316e0` call from `FUN_10031890`
(`0x100318bf`: the positional and direct sounds) and `FUN_10031960` (`0x10031989`: the cockpit
sounds): `snd frame= tick= req at= id= delay= vol= pri= -> result`, the result being the
channel taken or the refusal (-8 a full pool of equal or higher priorities, -10 the sound's
instance limit, -11 no volume). The port's `MW2_SOUND_TRACE=1` prints the same requests with
their results, and also the positional ones out of earshot (-11), which `FUN_100318d0` never
passes on. With `MW2_CIF_STATIC=1` it gets a `static m= r= pos= node= nr=` line for each
contact movers 1 to 8 make in `FUN_100196a0`'s first `FUN_1000bd50` call (`0x10019d95`): the
mover, its position and the ray-list node it met (world centre and radius), or `other=` the
mover it met; the port's `MW2_COLLISION_TRACE=1` prints its NPCs' contacts.

`compare_sound.py` takes a start's tick from the first setter after its init other than the
rate: `FUN_10030df0` sets the rate before `FUN_100316e0` stores the start tick, so that line
still shows the previous sample's. Before 2026-11-13 it read it there, and a sample that took a
channel from one waiting out its distance delay, and lost the channel during its own, counted
as heard (Cold Crescent's original run: 1209 NONFOOT starts for 1170).

## RNG draw trace

Set `MW2_CIF_RNG` to a Windows path and the shim logs every `FUN_1003b6f0` draw, one line
each: the frame (`-` before `ATI3DCIF_Init`), the game tick (`DAT_1017ef94`), the caller's
return address (`at=`, relocated to the Ghidra image base), the bound (`ECX`), the ring index
and the result. Unlike the probe, this writes to `MW2.DLL`: at `DLL_PROCESS_ATTACH`, once the
eight prologue bytes (`PUSH ESI; PUSH EDI; MOV EDI,[0x1018dc14]`, with the relocated operand)
check out, they become a jump to a trampoline that saves the registers, logs, runs those
three instructions and returns to `0x1003b6f8`, so each draw takes the same value. Lines are
buffered and written at the end of each frame and at `ATI3DCIF_Term`. A draw made while `ESI`
holds one of `DAT_10113e50`'s mover records (the AI code keeps its mover there, e.g.
`FUN_10023460` at `0x10023484` / `0x100234dd`) also carries ` m=<mover index>`.

The same variable hooks two AI call sites into the log. Each `CALL rel32` is pointed at a
trampoline that calls the original function with the same `ECX`, `EDX` and stack arguments and
then logs its result:
- `0x100205bf`, `FUN_10020940` (the obstacle side): `side f= tick= m= node=x,y,z r= pos= h= -> side`,
  with the hit node's world sphere (`+0x34..+0x40`), the probing mover's position (the three
  stack arguments) and heading (`+0x60`);
- `0x10023514`, `FUN_100154a0` (the fire line in `FUN_10023460`): `line f= tick= m= -> clear`.

With `MW2_CIF_GROUND=1` as well, `FUN_100196a0`'s two ground selections (`FUN_100105e0` at
`0x10019ee3` and `0x1001a16f`) log `gnd f= tick= m= q=x,y,z sel=x,y,z scr=x,y,z`: the query
point, then the selected normal `DAT_1017f794` and the shared face normal `DAT_1017f788` after
the call, times 1000. The movers come in index order within a frame (`m=` stays -1 there: the
physics record is not one of `DAT_10113e50`'s). The port's `MW2_TRACE_GROUND=1` prints the same
lines for its NPCs (`gnd unit=`). The probe line itself carries `scr=` and `gsel=`, the two
normals as the frame ends.

The light (2026-11-10, always on): `lt=x,y,z` is the vector `FUN_1002b370` lit the frame with
(`DAT_10092f44..4c`), `cl=x,y,z` the camera's own (`0x10182454`), both times 1000, and
`lf=flag/ambient` the directional flag and the ambient (`DAT_100e4e48`, `DAT_100e4ea0`). On a
planet with a `LITO` object `cl` is that object's position, written after `lt` was copied, so
it is a frame ahead. The port's `MW2_LIGHT_TRACE=1` prints `light tick= dir= flags= ambient=`
for each frame it draws.

A launch that dies while loading (the NetMech arenas: `MECH2.EXE apacscn1` faults at
`0x1003f44e`) leaves Wine's debugger holding the prefix, and every later launch then queues
behind it. `run_original_script.py` kills the prefix's wineserver when no first frame arrives
within the load timeout. It also plays a script to its last event whatever `--seconds` says,
so cut a long script when only its first seconds are wanted.

With `MW2_CIF_THROTTLE=1`, the follow state's throttle pick (`FUN_10013950` at `0x1001368d`) logs
`thr f= tick= m= hz= range= dc= st= rd=`: the record's horizontal `+0xc0`, the range argument,
the targets `+0xdc` and `+0x14c` and the rudder it reads (control `+0x0c`). With
`MW2_CIF_TRANSITION=1` (or a hex mask of the sites), the nine calls of `FUN_10014290`, the AI
state transition, log `trn f= tick= m= at= req=state/target push= now=state/target th= rd=`:
the call site, the request, then the state `+0x14a` and target `+0x14e` it left and the
control throttle (times 10000) and rudder. The port's `MW2_AI_TRACE=1` prints its transitions
as `ai now= mover= state a -> b target=`. The probe's `hz=` carries `+0xc0`, `+0xdc` and
`+0x14c` per mover, and `ct=` the physics object's contact counter `+0xa4` and the record's
contact mover `+0x7c` (`FUN_100210d0`'s blocked test). With `MW2_CIF_PROBE_EVERY=1` the probe
samples every frame, which shows `+0xc0`'s steps as the bearing crosses the heading table
(`docs/ai-mission-observations.md`, "Target metrics through the heading table").

With `MW2_CIF_SHOTS=1`, every projectile's launch and end go to the same log (2026-10-26):
- `shot f= tick= m= p= k= dmg= tgt= range= conv= eye=x,y,z from=x,y,z dir=x,y,z sp= player=x,y,z [tpos=x,y,z]`
  comes after `FUN_10042310` returns to `FUN_10041510` (`0x10041763`). It gives the shooter
  (the weapon system's `+0x04`) and the projectile's slot in `DAT_100875b0`, found by its node
  `+0x2c`. Then the slot's kind `+0x00`, damage `+0x44` (float bits) and target `+0x34` /
  `+0x30`, and the shooter's aim-ray hit `+0xb0` that `FUN_10042060` left, the eased
  convergence `+0xa0` the shot aims at (`conv=`) and the aim-ray origin, the `+0x44` node's
  world position `+0x60..+0x68` (`eye=`, the EYEO node for a 'Mech). Then the node's
  start `+0x30..` after the two-radius step, the direction times 10000, the spread flag, and
  the player's and the target mover's positions.
- `pend f= tick= p= hit= k= fl= sh= v= age= at=x,y,z` comes before `FUN_10043310` clears the
  slot (`0x10042f76` an impact, `0x10042fad` an expiry). `fl=` is the slot's flags `+0x04`:
  0x100 a mech, 0x200 a target, 0x400 the ground or a world object. `v=` is the victim mover,
  which the post-call hook on `FUN_100145a0` (`0x10042e18`) captures.

The port prints `launch tick= m= wpn= k= range= from=(..) dir=(..) player=(..)`, and `end` /
`expire` lines with the shooter's and victim's movers (`sm=`, `vm=`), under
`MW2_FIRE_TRACE=1`; its `fire` line carries `hit=`, the aim-ray hit. Ticks are game ticks on
both sides.

With `MW2_CIF_EFFECTS=1` (2026-10-27) the same log gets `fx f= tick= site= flags= shooter= at=x,y,z`
before every `FUN_100433b0` call from its twelve sites: the effect type and flags (`EDX`), the
shooter (`ECX`) and the position. `0x1001c213`/`0x1001c296`/`0x1001c2ad` are a wreck's
`FUN_1001c1d0` (0xd, then 3 or 0x10b), `0x10043b36` the 0x10b chained to a type 3 or 4,
`0x10016fd9` an ammunition explosion (7) and `0x10015a8b` a detached part's (7). The port's
`MW2_EFFECT_TRACE=1` prints `fx tick= flags= shooter= at=` for each request it makes.

The port prints the matching lines under `MW2_AI_TRACE=1` (`side now= m= node= pos= h= -> side`
from `native_ai.cpp`, `line now= m= -> clear` from the simulation when an NPC's shot reaches the
line test).

The port prints the same draws with `MW2_RNG_TRACE=1` (`rng draw=<index> bound= value= ->`),
with `rng step tick=` before each update's draws and `rng sound=` before each sound request's
draw. `run_original_script.py` passes the variable through and keys its cache by it; the log
stays at `C:\MW2\rng.log` in the prefix, so run with `--no-cache` and read it from there.
The trace found the training course's missing draw (see the gameplay comparison, 2026-10-23).

## Running to the mission end

`run_original_script.py --until-exit [--max-seconds N]` keeps capturing after the last
scripted key until `ATI3DCIF_Term` appears in `cif.log` or the process exits, then waits for
SimMain to rewrite `MW2CAR.CFG` and `MW2MSN.CFG` and copies them to the output directory as
`mw2car.cfg` / `mw2msn.cfg`. `compare_gameplay.sh` passes this with `MW2_UNTIL_EXIT=1`
(and `MW2_SOUND=1`), gives the port `--mission-results` / `--mission-stats`, and
`tools/compare/compare_results.py ORIG_DIR PORT_DIR [--mech2 build/mech2]` prints both files'
headers, order records and counters side by side with the debrief each would earn.
`tools/compare/win_gankem.script` ends a mission through the orders by targeting the
nearest enemy and typing the GANKEM cheat four times; `amy_death.script` walks into the
enemy star with the weapons silent.

**Taps on the screenshot grid.** The launcher takes each `--interval` screenshot (a blocking
`import`) before a key event due at the same second, and schedules a tap's release at its
*scheduled* time plus 0.1 s. A tap that the capture delays by more than 0.1 s is released
at once, within the frame it was pressed, and the game never sees it. Bronze Anvil's first LRM
strike lost its second Space at 150.00 s this way (the shot was 0.135 s late), which left the
weapon selection one slot behind for the rest of the run. Keep taps that matter at least
0.35 s off multiples of the interval (2026-10-27).

## RNG cursor and mission lines (2026-10-22)

The probe header logs `rng=`, the native ring cursor `DAT_1018dc14` that `FUN_1003b6f0`
advances once per draw; the port's `movers` lines print the same cursor
(`Simulation::random_cursor`). `run_original_script.py --mission` splits its value into
words, so a training course launches as `--mission "tnj1SCN1 -b=ljftrai"`.
