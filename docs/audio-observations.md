# MechWarrior 2 Audio Subsystem Observations

## 1. Executive Summary

MechWarrior 2 ATI 3D Rage Edition implements its audio subsystem via two primary channels:
1. **Interactive Sound Effects (`SNDS` / `.SFL`)**: 411 digital audio assets stored within `MW2.PRJ`.
2. **Dynamic CD-DA Red Book Audio (`MUS` / `.MUS`)**: 26 CD-DA soundtrack cues referencing data/audio tracks on the game CD (and extracted WAV tracks under `audio/`).

Digital sound playback in the original game was implemented through the 32-bit Miles Sound System (`WAIL32.DLL`), mapped via the initialization sequence `SimMain -> FUN_10030bf0 (FirstAudio)`.

---

## 2. Digital Sound Format (`SFLX`)

All 411 `SNDS` entries in `MW2.PRJ` use the `SFLX` container format:

### Header Specification (14 bytes)

| Offset | Type | Description |
| --- | --- | --- |
| `0x00` | `char[4]` | Container signature: `"SFLX"` (`0x53, 0x46, 0x4c, 0x58`) |
| `0x04` | `uint32` | Total container length minus 4 |
| `0x08` | `uint32` | Sample block descriptor count / chunk size |
| `0x0c` | `uint16` | Block alignment size (typically 128 / `0x0080`) |
| `0x0e+`| `uint8[]` | Raw 8-bit unsigned mono PCM audio samples |

### Audio Characteristics
- **Channels**: 1 (Mono)
- **Sample Rate**: 11,025 Hz (governed by global `DAT_10183a5c` initialized to `0x2b11` = 11,025 Hz)
- **Sample Format**: 8-bit unsigned PCM (`0x80` = 128 midpoint / silence)
- **Duration**: Ranging from short 0.1s mechanical clicks to multi-second "Bitching Betty" cockpit voice warnings and mission briefing dialog (e.g. `MECMGUN4` = 1.17s, `AQUA00BS` = 6.38s).

---

## 3. Master Audio Dictionaries (`TABL`)

Symbolic lookup for sound effects and music cues is resolved through two master tables in `MW2.PRJ`:
- `TABL:11` (`SNDTABLE.TBL`): 4,956 bytes
- `TABL:12` (`MUSTABLE.TBL`): 336 bytes

### Two's Complement Negation Cipher
Each entry in `SNDTABLE.TBL` and `MUSTABLE.TBL` is exactly 12 bytes:
- Bytes `0..9`: 10-byte name string encoded using two's complement byte negation:
  $$\text{ASCII\_char} = (-c) \bmod 256 = (256 - c) \bmod 256$$
- Bytes `10..11`: 16-bit little-endian asset resource ID.

### Coverage
- **`SNDTABLE.TBL`**: Decodes all 411 sound effects mapping names like `ALLPOINT`, `MECMGUN4`, `BET1`..`BET14` to their `SNDS` resource ID.
- **`MUSTABLE.TBL`**: Decodes all 26 music cues (`TRACK0`..`TRACK26`) mapping to `MUS` IDs 1..26.

---

## 4. CD-DA Music Descriptors (`MUS`)

All 26 `MUS` resources in `MW2.PRJ` are plain ASCII text descriptors formatted as:
```text
<track_number> <loop_flag>\r\n
```
For example:
- `TRACK0.MUS` (`MUS:1`): `0 0`
- `TRACK10.MUS` (`MUS:2`): `10 0`
- `TRACK2.MUS` (`MUS:12`): `2 0`

These track indices directly map to tracks 2 through 26 on the physical mixed-mode CD (and the 26 pre-extracted WAV tracks in `extracted/audio/`).

---

## 5. Software Mixer Architecture

The reconstruction implements `SoundManager`:
- Configurable multichannel mixing (default 16 virtual channels).
- 8-bit unsigned PCM accumulation into floating-point audio mixing buffers.
- Independent per-channel volume attenuation ($[0.0, 1.0]$), stereo panning ($[0.0, 1.0]$), looping, and playback cursors.
- Exporter utility `sound_to_wav()` generating standard RIFF WAVE files for debugging and asset extraction.

## 6. Original against port mix (AMY_SCN1)

**Method.** Every SNDS sound was rendered alone through the port's WAIL32 mixer as a
template (a probe outside the repository). Each template's highest-energy 0.25 s was
matched against a recording by FFT normalised cross-correlation (threshold 0.6, peaks
one window apart).

The two recordings:
- **Original:** `scratch/original-audio/amy-sound-enabled.wav`, the ALSA file sink of
  an unattended `-s` run. Its clockless sink stretches about 46 s of play into 117 s
  of samples.
- **Port:** `mech2 play AMY_SCN1.BWD MDG00STD.MEK --hold Y --ticks 920 --audio-wav`.

**Levels match.** Impacts on the player (MECWIMP2) match the template with
correlation 1.00 in the original, at gains 0.67–0.80 against the port's 0.64–0.73.
Footsteps (NONFOOT) and lasers (PULSEBIG) scale with enemy distance in both.

**Missing sounds the comparison found, now ported:**
- **Mission power-up** ([physics-power-observations.md](physics-power-observations.md)).
  MECTURX2 at the start and MECBSYRX (`FUN_1001e990`) when the player is online.
  `FUN_1001e990` also plays MECTRDXX (0xf6, pan 0x40) on a change to 0 or 4;
  MECBSYRX's pan is 0x2f, and both use priority 0x32.
- **Missile-track warning.** `FUN_10030c20` runs after `FUN_10031500` in the audio
  service. Every 0x389 ticks (first armed by `FUN_10030bf0`), it plays MISLTRCK
  (`FUN_10031960(0x100, 100)`) if another mover targets the player (`+0x14e`) in AI
  state 2 or 3 within `+0xc4 <= 150000`. This is an integer compare of the float
  bits. It is skipped when the player has `+0x14 & 0x16`.
- **ENEMYFIR lock warning.** `0x100236e1`: an enemy choosing a guided weapon against
  the player calls `FUN_10031960(0x6f, 100, 0x40, 5, 0x32)`. The port set
  `lock_warning` but never played it.

With these, the port's opening follows the original's order:
1. MECTURX2
2. MECMTNSF
3. MISLTRCK
4. MECBSYRX
5. MISLTRCK
6. ENEMYFIR

The spacing is consistent with the original recording's stretched time base.

Detections over the whole recordings:

| Sound | Original | Port | Sound | Original | Port |
|---|---|---|---|---|---|
| MECTURX2 | 2 | 2 | NONFOOT | 34 | 33 |
| MECBSYRX | 1 | 1 | MECWIMP2 | 22 | 9 |
| MISLTRCK | 6 | 8 | ENEMYFIR | 6 | 5 |
| MECJJRXX | 30 | 0 | MIS2HEAD | 8 | 0 |
| SMLEXPL1 | 4 | 0 | MECBLASR/PULSEBIG | 6 | 1 |
| MECRICX2 | 0 | 5 | MECRDWA1 | 0 | 3 |

- **Jump jets.** The thrust branch of `FUN_1001a530` calls `FUN_1001c2c0` every
  update. The player's fuel (`+0xc0`) crossing below 450 ticks plays the cockpit
  warning 0xde. Otherwise it plays MECJJRXX (0xdf) positionally at the jet attachment,
  halved with `DAT_10182988`. The port had no jet audio for any mech.

**Remaining differences come from combat behaviour, not the mixer:**
- The original's enemies use their jump jets (MECJJRXX) and land missile hits
  (MIS2HEAD, SMLEXPL1).
  - The original's jets are one jump sequence about 26–30 s into the run (the
    detections fall at 66–76 s of the stretched recording).
  - The port's maneuver selection (`FUN_1001f300`) and climb test
    (`FUN_10020360`/`FUN_10020a80`) match the binary. In a 1500-tick port run the
    enemies drew six maneuvers, none of them a jump (4/9/11), so this difference is
    the random draw, not a missing path.
- The port's enemies mostly fire lasers that ricochet (MECRICX2).
- A few weak matches (correlation 0.6–0.75: FUCH001F, RUST002S, MECLIGHT, SPLAT)
  are probably false positives from overlapping sounds.
- TRIAWCBS appears once, 0.5 s into the original. Corrected 2026-10-22: the shim's WAIL32
  call log (`MW2_CIF_SOUND`, below) shows `MW2.DLL`'s own `AIL_init_sample` import taking
  channel 1 with sound 0x141 and priority 0x150 (the voice flag) on the mission's first
  frame, so it is the mission's opening voice (the first order's message); the port plays
  it at tick 0 on its voice channel with the same priority.
  - The `TRIA`, `TEAL`, `WHIT`, `YELL`, `TAN_`, `TAUP`, `UMBE`, `RUST`, `FUCH`, `AQUA`
    families (`…001S`, `…00BS`, `…JFBS`/`…WCBS`) appear to be per-mission voice sets.
    The Trial set has Jade Falcon and Wolf Clan briefing variants.
  - Milestone 9 (shell) owns them.


## Pool size (2026-10-22, night)

`FUN_10030bf0` (FirstAudio) calls `FUN_10031330` with `ecx = 8`; the routine caps the
request at 16, allocates that many `AIL_allocate_sample_handle` channels with 0x4000-byte
double buffers and stores the count at `DAT_10183a70 +0x44`. `FUN_10030df0`'s channel
scan (free channel, instance and exclusive flags, lowest-priority victim) runs over that
count, so the sample pool is eight channels; every original log of this session uses
`ch=0..7` only. The TSK type 4 emitters (`FUN_10031ac0`) take the records 8..15 of the
same table for their `AIL_allocate_file_sample` handles, and `FUN_10031d00` zeroes a
record's handle, active flag and sound on release; the pool scan never reaches them.
The port had scanned all sixteen of its channel records (eight pool plus the eight it
keeps for emitters), which let twice as many positional samples play at once: in the
death run its enemies' jets started MECJJRXX 173 times in 141 s against the original's 74,
spread over channels 0..15 where the original cycles 0..7. `allocate` now scans
`kNativeSoundPoolChannels` = 8.

**A full pool refuses equal priorities (2026-10-29).** `FUN_100316e0` marks the chosen
channel active (`+0x48 = 1`) at the request, so a positional sample with a distance delay
holds its channel from the request through the delay to its end; the shim logs `active=0` at
`AIL_init_sample` only because that call comes from inside `FUN_10030df0`'s scan, before the
store. A new sample takes a channel only when one is free or holds a lower signed low-byte
priority, so with all eight at 0x32 a 0x32 request is refused (`kBusy`). On Scorching Sand the
port's gait asked for RUN2WLK and WLK2STOP where the original played them and lost both to
pools full of enemy pulse lasers or lancemate footsteps; on Burning Chrome five to seven 3 s
MECBBAAT samples open each torso sweep on both sides and refuse most machine-gun and pulse
laser starts. `MW2_SOUND_TRACE` dumps the pool on each refusal.

## One shot sample per volley (2026-10-22, night)

A recycle probe (`tools/compare/amy_fire.script`: the Mad Dog holds its trigger for ten
seconds) logs one PULSEBIG every 0.92 s in the original (6.55, 7.47, 8.39 ... 14.91 s) while
its heat climbs by two large pulse rounds per cycle (16 at 10 s, 38 at 15 s on both sides).
`FUN_10040ff0` sets its sound flag only while the record's remaining count `+0x24` still
equals the catalog volley (`0x100412ae`) and clears it after the first round it emits
(`0x10041362`: `FUN_1001bfc0` in the player's cockpit view, else `FUN_100319f0` at the
shooter), so a two-round pulse laser volley sounds once. The port played catalog `+0x24`
for every projectile (pairs 0.35 s apart, 20 starts for the original's 10, and 79 enemy
PULSEBIG starts against 30 in the death run); `emit_weapon_shot` and `emit_npc_shot` now
take the volley-start flag their callers already compute.

## The rate draw belongs to the request (2026-10-23)

`FUN_10031a50` draws `RNG(10)` and returns a rate from `DAT_10183a48` that `FUN_100316e0`
never reads. Its callers draw before anything checks for a sound system, so the draw happens
with sound off (`-s`) and changes the game's random sequence:
- `FUN_10031890`, reached from every `FUN_100319f0` request whose `FUN_10031d60` volume is
  positive (`FUN_100318d0` -> `FUN_100319a0`, whose `FUN_10032050` gate always returns 0) and
  from the player's cockpit weapon sound (`FUN_1001bfc0`, any positive id);
- `FUN_10031830` (the effects preview 0xd2), `FUN_10034ff0` (pause, 0xc6) and `FUN_10035010`
  (unpause, 0xf1);
- `FUN_10031ac0`, the TSK emitter update, only while `DAT_10183a70` exists.
`FUN_10031960` (cockpit sounds by rate index) draws nothing. The port takes the draw in
`Simulation::queue_sound` (`native_sound_draws_rate`), in request order and whether or not a
runtime is attached; the emitter draw stays in the runtime. The training course's instructor
fired a shot the original never fires because two of these draws were missing.

## One emitter update per frame (2026-10-25)

`FUN_10031ac0` runs from the TSK type 4 task handler (`0x1000f4a4`), once per emitter per frame,
and draws `FUN_10031a50` after the distance and volume checks. The port updated its emitters in
`Simulation::dispatch_native_sounds`, which also runs whenever the host presents audio: the
step, the rendered frame and the headless audio record each called it, so an emitter in range
drew three times an update. On Umber Wall one emitter (sound 350 on scene object 1310757) is
in range from the start, and by the aircraft's deploy at 30.9 s the port had made 8015 draws
against the original's 2635. `Simulation::update_sound_emitters` now runs once, from the step.
The remaining drift (4167 draws to the original's 4075 by tick 17200) follows the frame
lengths: 2.95 ticks a frame in the original's first 500 frames against the port's fixed 2.6.

The handler sits on its chunk's task list (`FUN_1003bb70` at `0x1003cefe`, `FUN_10025230`), so
two scheduler gates apply as well:
- `FUN_10025260` runs a chunk's list only while the chunk is not hidden (`+0x0c & 0x800`);
- `FUN_10008c10` runs a task once its due tick (`+0x10`) comes round and sets it the period
  (`+0x08`, the TSK's first word after the type) ahead; `FUN_10008ac0` makes it due at once.
Most type 4 records have period 0, but Silent Thunder's sound on object 1376258 has 20, and the
port drew for it every update: 2841 draws by tick 10000 against the original's 1612. With both
gates the counts follow the original's window by window (1368 against 1321 at ticks 12000 to
14000). The handler's two other checks are in the next section.

## Which tasks get an emitter (2026-10-26)

`FUN_10008ac0` runs a new task's handler at once, in mode 0 (`ecx`), and frees the task when it
returns 0. In mode 0, `FUN_1000f370` resolves the descriptor's object (`atoi`, then
`FUN_10040aa0`) with `FUN_10024c10` and returns 0 on -1, so that task has no emitter. The
lookup runs while the TSK chunk is read, against the load's chunk id table
(`DAT_10181e2c`/`DAT_10181e28`, `docs/scene-observations.md`):
- An OBJ with a representation inside a BLK (`FUN_10040ac0` -> `FUN_10024cc0`) enters the table,
  as do both OBJs of a GT (`0x1003c95a`).
- A BLK at nesting depth 0 empties it (`FUN_10024dc0`), and `FUN_10024ac0` frees it after the
  load.

The loader's own lookup at `0x1003cefe` is the same one. A hit puts the task on the chunk's list
(`FUN_10025230`); a miss puts it on the global list `DAT_1017f0a0`, which hiding never pauses.

A scan of every `*SCN1` scene in `MW2.PRJ` (training included) resolved every TSK chunk this
way:

| Task type | On a GT chunk | On another chunk | Off the table |
|---|---|---|---|
| 0, 1, 2, 5 (world) | 863 | 903 | 0 |
| 3 (unit models, GPS) | 0 | 0 | 5691 |
| 4 (sound) | 96 | 71 | 4 |

The four sound tasks off the table are BRONSCN1's helicopter units (AIRCRFTD/AIRCRFTE): each
unit model gives its root a `helicptr` emitter, and a unit model is never a chunk. The original
plays no rotor sound for them; the port gave them emitters, which drew `FUN_10031a50` in range
(150000). `Scene::TaskRecord::chunk` now records the load-time lookup. `SceneTask::chunk` carries
it, so an unlisted sound task gets no emitter and an unlisted task never pauses. `MW2_SOUND_TRACE`
prints each emitter as it is made: BRONSCN1 now has 18 emitters, not 22.

In mode 1 the handler stops the emitter and returns 0 when the chunk's geometry (`+0x1c`, which
`FUN_10024cb0` points at) is null or the enabled word is 0:
- `FUN_10025620` leaves the geometry null for a chunk without a representation (one only a GT
  allocated) and for a flag 0x8000 GT piece it cannot load. No shipped sound task sits on
  either, so that stop never fires.
- A destroyed GT chunk is marked 0xa00 (`FUN_10025350`: destroyed and hidden), but first
  `FUN_100252a0` frees its list (`FUN_10008ba0`), and `FUN_10008b40` runs each handler in mode 2
  (`ecx = 2` at `0x10008b80`), which stops the sample (`FUN_10031d00`). Corrected on 2026-10-27
  (below): this paragraph had said the sample plays on.
- A piece detached into flying parts frees its chunk (`FUN_10025170`), which drops the task list
  without calling the handlers.

## Jade Falcon 10 to 15, sound against sound (2026-10-27)

The six missions' playthrough scripts (Plum Wine, Rust Heart, Trial 3, Armor Veil, Iron Piston,
Bronze Anvil) were compared sample start by sample start with `tools/compare/compare_sound.py`,
the original's `MW2_CIF_SOUND` log against the port's `--audio-wav` telemetry at the test steps.
Four of the first round's differences were the tools'. The comparer and the port's log now
handle them:
- **Chained samples.** A two-part message (`FUN_10030660(0x1d, 1)`: BET70 "Autopilot", then
  BETENGAG "engaged") plays its second sample on the same channel, re-initialised by the EOS
  callback (`FUN_10031210`) with the first sample's start tick. The port's log keyed starts on
  channel and start tick and dropped the second; it now counts the samples started on each
  channel (`Channel::starts`). The port played the voices all along, within 0.2 s.
- **Delayed starts.** `FUN_100319a0` delays a positional sound by its distance. The shim logs
  the `init` when it is requested and the start tick (`st=`) only with the next setter, so death
  explosions looked 1.1 s late on the port. The comparer now times a start at its start tick
  and drops a sample that is ended or replaced before it (a priority-0 jet sample stolen by a
  footstep).
- **File samples.** The emitters' `AIL_allocate_file_sample` handles log `start` lines with no
  sound id. The comparer names them by the RIFF length in the `file` line's header
  (`--sounds`, a `mech2 list MW2.PRJ` listing). The trucks that seemed to play only on the
  port play on both sides within 0.02 s.
- **`--step`.** Port ticks are the run's `--step`, not 0.05.

With those, Rust Heart, Trial 3 and Iron Piston matched start for start: every original start
had a port start of the same sound within 1.5 s. The exceptions were one footstep, and
MECBACXX after a kill in one of two original runs of each Trial (a second Trial 3 run with
the new effect log spawned no effect 7 and logged no MECBACXX; its first wreck explosions
use the same random offsets as the port's). The port's own gaps, fixed:
- **Inspection.** `FUN_10021110`, instrument 14's draw in power state 2 with `TOGGLE_HUD` on,
  reads `DAT_10180c2c`: 2 queues message 0x14 "Target is beyond inspection radius" (BET74),
  any other code clicks `FUN_10031960(0xdc, 100, 0x40, 5, 0x32)` (`0x10021223`). Bronze Anvil's
  inspection passes clicked 14 times and spoke BET74 4 times on the original, never on the
  port. (The routine's other message path, `DAT_101813d0`, is never set.)
- **Weapon selection.** `FUN_1001b1a0` in power state 2: control `+0x26` (Return) steps the
  selection with MECWPTG1 at half volume, `FUN_10031960(0xfd, 0x32)` (`0x1001b236`), while
  `+0xb4` (only ever zeroed) is clear. Bronze Anvil's eight Returns click 7 times on the port:
  at the fifth every pool channel held a sample of priority 0x32 or more, which the click's
  word cannot take.
- **Lock tones.** `FUN_1001e990`, called by the HUD frame `FUN_1001e610` outside power states
  4 and 5 with `TOGGLE_HUD` on, in the cockpit view: `+0x10c & 0x80` (locked) plays MECXLOCK,
  `FUN_10031960(0xfe, 100, 0x5f)`, once while the selected record is ready (`+8 == 1`) in power
  state 2 (latch `DAT_101810d4`); otherwise that latch clears and `+0x10c & 0x40` (acquiring)
  plays MECBYHLX, `(0xcf, 100, 0x1f)`, once per acquisition (`DAT_101810d8`). 5 and 4 of each
  on Bronze Anvil's LRM strikes.
- **Fire mode.** `FUN_10040ff0`'s `TOGGLE_GROUP_FIRE` (control `+0x2c`) says "Group fire
  engaged" or "Chain fire engaged", `FUN_10030660(7 or 6, 1)` (`0x10041053`; BET14_2 then
  BETENGAG on Plum Wine). The port computed the message and dropped it. A single shot at a record
  that is not ready plays WEPNBUSY, `FUN_10031960(0x149, 100)` (`0x10041207`).
- **Torso.** `FUN_1001a530`'s tail, in every power state: for the player in the cockpit view,
  while the torso target (`+8`) is more than 2 (`0x1017b384`) from the twist (`+0xc`), TORSLOOP,
  `FUN_100319f0(0x13c, DAT_10182988, object - eye)` (`0x1001b0f4`). Its priority row is 0, so it
  plays only on a free channel.
- **Shot sounds.** `FUN_10040ff0` keeps its sound flag (`[esp+0x14]`) for the whole walk over the
  records: cleared on entry (`0x10041004`), set by any streaming record whose `+0x24` still
  equals the catalog count (`0x100412ae`), taken by the next round fired, by that record or a
  later one (`0x10041347`; a round `FUN_10041510` refuses leaves it). On Plum Wine's group
  volleys the lasers' first rounds wait 48 ticks, and the LRM 20 rounds fired in those frames
  sound: five MECBBAAT in 0.5 s on the original (the shot log's frames 8622, 8631, 8634, 8639),
  two on the port, which flagged each record's own first round only and walked the player's
  records in hardpoint order rather than slot order. Both walks share the flag now; three
  original runs and the port give the same MECBBAAT counts from 95 to 155 s.
- **Destroyed GT emitters.** The paragraph corrected above: Plum Wine's convoy vehicles kept
  their file samples on the port after they were destroyed. The eight emitter channels stayed
  full, so no truck loop restarted until 144 s, against the originals' starts at 136 to 145 and
  151 s.
- **Ammo explosions.** `FUN_10016bc0`'s ammunition branch spawns effect 7 for every mover at its
  zone's node, `FUN_10010420` (pre-order from the model root, the child list newest first),
  else zone 3's, with `FUN_10016bc0`'s first argument as the shooter (`0x10016f73..0x10016fd9`).
  The port emitted the request and nothing delivered it. Effect 7 carries MECBACXX (188) and
  its explosion; `NativeDamageEvent::source` carries the shooter.

The new tools: the shim's `MW2_CIF_EFFECTS=1` (with `MW2_CIF_RNG`) logs every `FUN_100433b0`
call from its twelve sites (`fx f= tick= site= flags= shooter= at=`), the port's
`MW2_EFFECT_TRACE=1` the same requests, `MW2_CHUNK_TRACE=1` detached parts, their area hits
and damage events, and `MW2_SOUND_TRACE=1` each emitter's channel changes with its distance.

Left open: the voice queue's messages end about 0.15 s sooner each on the port than on the
original (the EOS callback's latency under Wine), so a long run of autopilot toggles drifts
by a second and duplicate rejections differ (Bronze Anvil: BET70 24 against 28). Bronze
Anvil's player plays WLK2STOP at 127.1 s after its stop, where the original's gait stays at
1 and plays none.

### Voice ends on the original (2026-10-28)

The decoded sample lengths (SFLX: block count at +8 times block size at +0xc, 11025 Hz) were set
against 495 back-to-back voice starts in 28 original logs (a message started on the same handle
within 200 ticks of the previous one's end-of-stream mark). The next message starts a median 15
ticks (0.08 s) after the previous sample's data runs out: BET70 13 over 114 messages, BETENGAG
20 over 70, BETOFF 15 over 51. That is the EOS callback's latency (`FUN_10031210`); the port starts the next
message when its mixer reaches the end of the data, 0.08 s sooner, which is the open item above.
Two kinds of exception come from Wine, not the game:
- **Mission-start briefings** end 30 to 60 ticks early in every run (PLUM00BS, WHIT00BS,
  TAUP00BS): the tick clock starts after the briefing's sample (`init` at tick 0).
- **Stretches of early ends.** A streamed sample's zero-length `AIL_load_sample_buffer` (the
  shim's `eos-mark`, `FUN_10031500` once all its 8192-byte buffers are queued) comes when
  Miles reports a buffer done. For BET75 (21760 samples, three buffers) that is about 265 ticks
  in most runs, but about 206 in Trial 1, Armor Veil and most of Temper Edge, whose first two
  BET75s were normal and every later one early: Miles' mixer then runs about 60 ticks ahead of
  the samples' playback, and the next message starts 48 ticks before BET75's data runs out.
  Trial 1's TRIA001S came 0.27 s before the port's that way, and Temper Edge's GENE011S 0.25 s.

## mw2snd.cfg write-back and the slider previews

- **Write-back.** At exit, SimMain's sound shutdown (`FUN_10030ce0`) writes the 0x3c-byte
  buffer DAT_10183a24 back to mw2snd.cfg (`FUN_1003e630`, `O_WRONLY | O_CREAT | O_TRUNC |
  O_BINARY`). The buffer is the file SimMain read, changed only by the setters.
  `FUN_10030830` index 0 writes +4 (effects) and index 1 writes +8 (voice; it changes only
  the live flag DAT_101839f8, never +0x10). Index 2 writes +0xc (music) and sets or clears
  bits 0xc of +0x10. Index 3 writes +0, and index 4 writes +0x10 bit 2. `FUN_10062960`,
  `0x100629b0`, `0x10062a00`, `0x10062a30` and `FUN_10025ac0` write +0x14 to +0x24
  (object textmaps, terrain textmaps, display detail, object density, explosion chunks),
  and the gamma setter `0x100618e1` writes +0x28. Port: `native_sound_config_after`; the
  read side (SimMain 0x10009112, then `FUN_100628b0` running those setters) is
  `native_apply_sound_config`, so the shell's Combat Variables switches reach the sim. The
  `sim-main` hand-over writes MW2SND.CFG beside mw2prm.cfg (reusing an existing file's
  name), never into the game directory.
- **Previews.** The live slider callback `FUN_10030750` stores the live volume. When the
  value changes, effects play `FUN_10031830` (sound 0xd2) and voice plays `FUN_100303e0`
  (0x36 with the voice flag, else 0x54), both through `FUN_100316e0` at volume 100. Music
  sets the CD volume (`FUN_1002ff30`) and restarts the music when it was 0
  (`FUN_10030a20`). Every channel except music first pauses the music (`FUN_10030af0`), and
  music resumes it (`FUN_10030b40`).
  - `FUN_10061df0` runs the setter on every draw while the slider is selected, changed or
    not. Selecting the music slider therefore resumes the music, and selecting effects or
    voice pauses it again.
  - Both go through one latch, `DAT_10183a28`, which the game pause (`FUN_10030d20` /
    `FUN_10030d40`) uses too. `FUN_10030af0` stops the playing XMIDI sequences
    (`FUN_10031e10`) and toggles the CD (`FUN_1002fad0`). `FUN_10030b40` restarts the sequences
    (`FUN_10031e60`) and toggles the CD back.
  - The port plays the two samples, applies the music volume each frame and keeps the latch
    in `NativeMusicPause` (`NativeOverlayState::live_calls`).

## Pausing the samples

`FUN_10030d20` (pausing, `0x1000a04a`) ends every effect sample with `FUN_10031a70(0)`,
which keeps the voice. It then calls `FUN_10030550`, which frees the voice messages queued
behind the playing one (`FUN_100304f0` along the +0x4f chain) and stops the voice sample
in place (`AIL_stop_sample` on DAT_101839d0). It also pauses the music (`FUN_10030af0`),
and `FUN_10032180` silences the unused MIDI channel. `FUN_10030d40` resumes the music and
calls `FUN_10030580`, which sets the voice to `(voice master * 100) >> 16` (rounded, stored
at +0x468) and resumes it. Port: `NativeSoundRuntime::pause_voice` / `resume_voice`,
`NativeMessageQueue::drop_pending`, called on the viewer's paused transitions.
