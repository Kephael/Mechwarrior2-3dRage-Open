# Animation commands, gait timing and MASC equipment

Inspected 2026-10-18 with REA/Ghidra 12.1.2. Target `extracted/MW2.DLL`,
SHA-256 `c0509cefd31887301bd86ef8cca748211af224d9cce1a40cf87d2da6e942a739`,
analysis profile `17fae9135c0f647ce7271e2b74936949ebe245320c1606a223c86bce0b2b7bed`.
These observations are static; the executable was not run for this investigation.

## Resource binding

`FUN_1003df20` reads the .3DI track/frame counts and all track samples, then
assigns every track the same command footer. It contains `frame_count` records
of eight bytes each: a little-endian unsigned 32-bit flag word followed by four
signed selector bytes. Rotation samples are converted from fixed16 before use;
translation samples become floats without scaling. `Animation::commands` and
`parse_3di` now preserve this footer. Pose-only synthetic fixtures can omit the
footer; a partial footer is rejected and cannot bind a runtime.

Task handler `FUN_1000e5b0` parses the TSK:3 descriptor `object;rate,flags,track`.
Nonzero task flags enable the track; flags greater than127 identify the master
track which writes world-object animation state. `TIMBRWLF.BWD` uses
`1;70,129,0` for its master, followed by nine enabled tracks with flags1 and
the same base interval70 ticks. The runtime binds that actual master track and
its resource commands, rather than inferring its speed gate from throttle.

## Requested gait and command timing

`FUN_1000bb10` reads the **smoothed** throttle, not the newly requested throttle
target. In the normalized API (native neutral bias removed and multiplied64),
values at or below0.03125 request neutral (`-1`) and tier0. Above that threshold,
values below0.25 request walk/tier1, below0.75 walk/tier2, and otherwise run/tier3.
The reverse input byte requests gait2. The tier cap checks **current** gait2,
so an initial reverse request can briefly retain tier3 before its actual
animation transition. Neutral selection preserves the current gait until the
animation finishes its stop sequence.

`FUN_1000ecf0` computes the per-command interval from its base: tier1 adds the
arithmetic half, tier2 uses the base, and tier3 subtracts the arithmetic quarter.
For base70 the intervals are105,70,53 ticks. The interval is refreshed only at a
command transition, and applies to the following carry. An inactive task first
sets running and returns. Its next update processes command0 metadata and
schedules command1/sample1; it does not schedule sample0.

While a command is active, its remaining float delta is multiplied by elapsed
ticks divided by remaining ticks, bounded by the signed remaining delta. The
delta and ticks are then removed. This is float arithmetic: Ghidra misleadingly
renders several of these float loads/stores as integer casts; the assembly
contains `FLD`, `FMUL`, `FSUB`, and `FSTP` with no integer conversion.
Only one command transition occurs in a scheduler call. Overrun carries forward,
bounded below by minus the previous interval; it does not loop through an
arbitrary number of missed commands.

The command state machine implements the observed flags:

| Flag | Meaning at an outgoing command |
| --- | --- |
| `0x1` | Gait header identified by selector0 during transition search |
| `0x2` | Loop-start marker |
| `0x4` | Loop if requested gait matches one of four selectors, stopping at−1 |
| `0x8` | Unconditional loop when not combined with the conditional selector branch |
| `0x40` | Transition search when requested gait equals selector1 |
| `0x80` | Transition search when a nonneutral request differs from current gait |
| `0x100` | Transition search on neutral request, using selector2 |
| `0x200` | Transition entry marker matching old gait in selector3; resume after it |
| `0x400` | End the sequence unless an explicit transition succeeded |

On each command change, the master clears world-object flag bits2 and8, then
sets bit2 if the **new** command has `0x10`, and bit8 for `0x800`. The former is
the movement speed-response/MASC gate. The latter reports a footstep effect
request. The runtime exposes that event; effect rendering/audio are separate.
Bit2 therefore remains set throughout the command interval, including frames
which do not change commands. `native_ground_speed_command` uses this actual
gate to request a retained90.5-tick speed-response duration. The response duration
must not be restored automatically when the animation gate clears.

`NativeGaitRuntime` models every enabled TSK:3 task. Each `FUN_1000e5b0` task has
its own record: command index `+0x24`, remaining ticks `+0x14`, remaining delta
`+0x18` and last tick `+0x1c`. All tasks share the world-object state: flags
`+0x80` (bit0 running, bit4 reset), current gait `+0x84`, request `+0x88`, tier
`+0x8c` and command interval `+0x94`.

Only the master (task flags & 1) writes that shared state:
- it starts the running bit;
- it sets the current gait on a transition;
- it refreshes `+0x94`;
- it sets the speed-gate/footstep bits.

The other enabled tasks (`TIMBRWLF` has nine with flags 1):
- return while the shared running bit is clear;
- otherwise run the same carry, transition-search and loop logic on their own
  track samples, using the master's interval and gait;
- write only `+0x84 = 0` on their first command, as the master does.

Tasks do **not** run in TSK order. `FUN_10008ac0` pushes every registered task at
the head of its list, and `FUN_10008c10` walks the list from the head. The later
TSK:3 records therefore run first, before the master. They see the shared state
(current gait `+0x84`, interval `+0x94`) that the master saw. At a command boundary,
they carry the interval that the master is about to replace, not the new one.
An earlier version ran the master first; this desynchronized the joints at every
tier change. `NativeGaitRuntime::advance` now runs the other tracks in reverse
binding order, then the master. Each task's elapsed time is the scheduler clock
`DAT_1017ef94` minus its own `+0x1c`, which it rewrites on every call
(`0x1000e7f9`). The tasks of one mover therefore receive equal elapsed ticks. All 253
TSK:3 records in `MW2.PRJ` have zero TSK period words, so they run every frame.

Each task moves its own object incrementally: `FUN_1000fef0` translation
for track types 0..2, `FUN_10010020` rotation for 3..5. A joint's pose is
therefore its base pose plus its track's accumulated delta.
`apply_track_deltas_pose` reconstructs this posing. The aim node (EYEO, object `+0x44`) and POFO
muzzles of every mover with a bound runtime use these deltas instead of the
walk-cycle phase-0 pose. Only a model without a master TSK:3 task keeps phase 0.

## Mover runtimes and frame order

`FUN_1000bb10` has one caller, the class-1 controller `FUN_1001a530` (`0x1001a935`).
It runs for the player and for NPCs alike, with no player test on the path.
It reads the mover's smoothed throttle (mover `+0x4c`) and the control-record
reverse byte `+0x2f`. The AI writes `+0x2f` as `NativeAiControls::hold` in
maneuvers 8 and 10. The same byte reverses `FUN_1001c8e0` speed bars and
gates `FUN_10020240`/`FUN_100210d0`. In the speed target (`0x1001ac89`), the throttle
times `+0x88` is multiplied by the reverse factor when world object `+0x84` (the
**current** animated gait) equals2 (`0x1001acba`). The reverse control itself is not
used there. Without a jump command, gate bit2 then stores `0x42b50000` (90.5 ticks) in
the speed-response duration `+0x30` for every mover (`0x1001adb1`). MASC applies only
to the player.

`bind_model_gait` binds the master TSK:3 record and the other enabled records of each
model in the same way. The player and each NPC (`NpcModel::gait`) receive one runtime.
`Simulation::step` now advances them. Previously, the player's runtime was bound but
never advanced, so its joints stayed at the base pose. The controller requests the gait
from the smoothed throttle and reverse byte. It derives speed reversal from the current
gait and the retained 0.5s response duration from the gate. The NPC physics uses that
`NpcMechUnit::speed_response_seconds`. Unbound models keep the earlier adapters:
the player uses its reverse control, and NPCs have no reverse and no gate.

### Task list membership (traced)

`SimMain` (`0x10009040`) runs, per frame, `FUN_100360a0`, then
`FUN_10008c10(&DAT_1017f0a0)`, then physics `FUN_10018bc0`, `FUN_1002cde0`,
projectiles `FUN_10042700`, effects `FUN_10043bc0`, `FUN_10018c40`, and the
controllers `FUN_10018c00` (`FUN_1001a530` for movers). Geometry-chunk lists run
afterwards, from `FUN_10024be0`, once the mission is running.

`FUN_1003bb70` handles TSK chunks at `0x1003cefe`. It resolves the object
(`FUN_10040aa0`, `DAT_1018e910 + id`) and looks it up in the chunk table with
`FUN_10024c10`. On a hit, `FUN_10025230` puts the task on the chunk's own list. On
-1 it goes to `FUN_10008ac0(&DAT_1017f0a0, handler, period)`. Entries enter the chunk
table `DAT_10181e2c`/`DAT_10181e28` only through `FUN_10024c50`, which has two callers:
- the GT chunk handler (`0x1003c96a`/`0x1003c991`);
- `FUN_10024cc0`, which `FUN_10040ac0` calls for an OBJ when the BLK nesting depth
  `DAT_10181e4c` is nonzero (BLK `FUN_10024dc0` increments it, ENDB `FUN_10025080`
  decrements it).

An OBJ inside REPR..ENDR (`DAT_10181e20`, the GPS model mode) instead goes to the
part registry `DAT_10181e1c` (`FUN_10025ef0`, looked up by `FUN_10024ba0`), not the
chunk table. GPS is loaded immediately (`FUN_100409b0(chunk, FUN_1003bb70)`).

A scan of all 1672 BWD resources in `MW2.PRJ` found:
- BLK/ENDB are balanced in every file;
- no file that reaches a GPS chunk is INCL'd inside a BLK;
- mech BWDs contain no BLK;
- 764 TSK chunks lie inside BLKs (world animations) and 259 outside.

Every mover TSK:3 task is therefore on the global list, and runs before physics with
the previous controller's request.

`FUN_10008ac0` allocates a 0x18-byte record `{handler, data, period, last, due, next}`.
It pushes the record at the list head (`DAT_1017f018` = current) and calls the
handler with message 0 (ECX), the descriptor (EDX) and `(now, period)`. That init
call happens at load time.
- If the init returns 0, the record is removed through `FUN_10008b40`, which calls
  the handler again and frees `data`.
- `FUN_10008c10` reads `now = DAT_1017ef94` once, then walks from the head. It runs
  every handler whose due tick is at or before `now`, with message 1 and
  `(now, period)`, and sets `due = now + period`.
- All TSK:3 periods are zero, so every task runs in every frame. There is no
  elapsed-tick gate, and frames without ticks still run the tasks.

In `FUN_1000e5b0` the task's elapsed time is `now - data[+0x1c]`. It stores `now` in
`+0x1c` on every message-1 call before testing any flag (`0x1000e7f9`), including
while not running. Every task of a mover therefore sees the same elapsed ticks.

The port now advances every gait on every step, including zero-tick steps, before
physics. The player and NPCs use the same pass.

### Request timing

`FUN_100196a0` begins with `FUN_1003a280` response updates of mover `+0x4`, `+0x14`,
`+0x34`, `+0x24` and the throttle response `+0x44` (`0x10019704..0x1001972f`).
It skips them when the mover is in power state 4 and grounded, when `+0x10d & 1` is
set, or when object `+0x14 & 1` is set. The first two return from `FUN_100196a0` at once
(`0x100196c4..0x100196d8` -> `0x1001a51b`); the third only refreshes the heading sine and
cosine (`0x1001a4e9`). The controller then:
1. writes the new throttle target `+0x48`;
2. calls `FUN_1000bb10`, which reads `+0x4c` as smoothed by that frame's physics.

The NPC adapter now matches this order. `NpcMechUnit::throttle_target` (`+0x48`) is
set by `apply_npc_controls`. `advance_native_npc_physics` smooths
`NpcMechUnit::smoothed_throttle` (`+0x4c`) with the other responses. The gait request
and the speed target read the physics-stage value. Previously the controller smoothed
toward its own new target first.

Outside power state 2, `FUN_1001a530` still calls `FUN_1000bb10` with control `+0x2f`.
It then runs `FUN_1000bac0` (request -1, tier 0, `0x1001ae9a`), sets `+0x48 = 1/64` and
clears the control bytes, `+0x2f` included. The player and NPC paths request neutral
while unpowered. NPCs also set a neutral throttle target, pass the AI's `hold` byte to
the request and then clear it.

`FUN_10018c00` calls the controller in every frame. It has no elapsed-tick gate, so a
frame with `DAT_1017ef9c == 0` still runs `FUN_1001a530`. `advance_npc_combat` used to
return on zero-tick steps; it now runs the whole NPC controller with zero elapsed ticks.
That covers the AI think, triggers, the gait request, footstep consumption and the
case-4 timer below. Zero-tick work that depends on elapsed time (weapon cycles, cooling,
responses, the `FUN_10020bc0` closing rate) changes nothing, as in native.

#### Destroyed controller stop (`+0x10d & 2`)

`FUN_10016690` sets mover `+0x8c = 0` (`NativeDamageState::transition_tick`) and power
state 4. Switch case 4 at the end of `FUN_1001a530` then works as follows:
1. It clears object `+0x15 & 0x20`.
2. When `+0x8c` is 0, it calls `FUN_1001c1d0`. With `+0x8c == 0`, that is
   `FUN_100433b0(+0x114, 0x0d, pos, pos)`: the destruction explosion, owned by the
   killer. The case then sets `+0x8c = now + 0x712` and calls the empty `FUN_1000b570`.
3. While `DAT_1017ef94 < +0x8c` (a signed comparison), it calls `FUN_1001c1d0` again.
   This includes the first call. It draws `RNG(100) < 0x15`. On a hit, x and z each add
   `FUN_1003b720() * 0.5`, and a second `RNG(100) < 0x3c` selects effect 3, otherwise
   0x10b.
4. Otherwise it sets `+0x10d |= 2`. From the next frame, the controller returns at its
   first instruction. It then makes no request, consumes no footstep and spawns no effect.

`native_wreck_controller` implements this. The NPC path runs it for power state 4
(`controller_stopped` is `+0x10d & 2`). It spawns the effects through
`spawn_native_hit_effects`, with `last_attacker` as the owner.

#### Class-4 movers

`FUN_1000bb10` also has a branch at `0x1000bbd2`: for object `+0 == 4`, after a
nonneutral request it copies `+0x88` into `+0x84`. Object `+0` is the GP chunk's class
word, payload `+2`. `FUN_1003bb70` (`0x1003c4a5`..`0x1003c578`) looks the class up in
the 0x20-byte rows at `0x101806b0` and copies them to `+0x00/+0x28/+0x2c/+0x30/+0x3c`.
Classes 1, 2, 4, 5, 6 and 8 use controller `FUN_1001a530`. Class 3 uses
`FUN_10021d20` and class 7 uses `FUN_100221f0`.

The shipped GP classes are:

| Class | Models |
| --- | --- |
| 1 | Mechs and elementals (22) |
| 2 | VEHICLEA..F, H |
| 3 | Turrets |
| 4 | TANKA, TANKB, VEHICLEG |
| 5, 8 | Aircraft |
| 7 | Doors |

All three class-4 models have a master TSK:3 task: `1;75,129,0` for the tanks and
`1;60,129,0` for VEHICLEG. The port reads this class into `Scene::mover_class` and the
AI's `NativeAiMover::kind`. `NativeGaitRuntime::adopt_request` performs the copy for
class-4 NPCs and a class-4 player model. Because the copy happens immediately, the tier
cap sees the adopted reverse gait on the next request.

### Running bit cleared by physics and jets

`FUN_100196a0` at `0x1001a1a2` handles `gap > clearance`. It clears object `+0x80`
bit 0 (running) and sets bit 2 (airborne). The controller's thrust branch at
`0x1001aa29` clears bits 2 and 0. A cleared running bit does not reset the task
state. The next scheduler pass:
- the other tasks return;
- the master sets running again when the request or the current gait is not
  neutral, refreshes `+0x94` and returns.

The pose therefore holds for every update while the mover is airborne or thrusting.
Each task still rewrites `+0x1c`, so no ticks accumulate.
`NativeGaitRuntime::pause` reproduces this. The sim calls it from player contact,
from `NpcMechUnit::running_cleared` (set by NPC contact), and from player and NPC
jump thrust.

### Destroyed movers

`FUN_10016690` sets object `+0x14 |= 6`, sets power state 4 and calls
`FUN_100260a0(mover, 1)`. That function re-runs `FUN_10026160` for each part:
- it frees the part's geometry node and loads the variant-1 node;
- it attaches the node to the **same** part object (`DAT_100e5438`, created only when
  zero);
- location-0 parts leave the ray list (`FUN_1000e390`).

For part `i`, `FUN_100260a0` checks two things. If mover `+0x14 & 2` is clear or
location `+0x20` (`DAT_100e5430`) is nonzero, it runs `FUN_10026160(i, 1)`; otherwise
`FUN_1000e3e0` hides the node (bit 0x1000). Location-0 parts also leave the ray list.
`FUN_10026160` works as follows:
- It returns early for a part flagged `+0x42` or whose current node has subtype 0x50.
- It frees the old node and loads the variant's POLY from `+0x08 + 4 * variant`.
- It keeps the old node's `0x7ef0` bits (`FUN_10029480`/`FUN_10029460`).
- It writes code `(+0x38[variant] & 0xf0) | 0x100`, owner and location.
- A 0x70 subtype is hidden (`FUN_1000e3e0`/`FUN_1000e390`). Any other subtype is shown
  (`FUN_1000e420`, `FUN_10010530(node, 6)`).

The part object `DAT_100e5438` already exists, and `FUN_1000fec0` places only a new
one, so the wreck keeps the variant-0 transforms. Registration `FUN_10025ef0` stores
slot `variant` and copies it into the later slots that are still -1 (`FUN_10025ff0`
initializes them to -1). A part without a REPR-1 OBJ therefore keeps its variant-0
POLY. A REPR-1 OBJ without a variant-0 entry is dropped (`param_7 < 0`).

A scan of all 52 GP models found the same OBJ IDs in REPR 0 and REPR 1, with identical
subtypes per ID. Transforms differ by small offsets: TIMBRWLF translations and TANKA
byte 38.

`native_wreck_scene(intact, variant1)` builds this wreck model. The collision parts
(`rebuild_native_mover_parts`) use it, and so does the world scene.
`Simulation::show_scene_wrecks` applies `apply_wreck_subtree` once to the GPS subtree
of each destroyed NPC, and of the player (`player_scene_root_`). The swap matches parts
by raw OBJ ID and changes only geometry and subtype bits, so the map codes become the
variant-1 codes. Earlier, the world kept variant-0 nodes, and the collision wreck used
the variant-1 transforms.

Nothing removes or resets the TSK records, and their object pointers stay valid.
The tasks therefore keep running, now under the neutral request: the animation plays
its stop sequence (command `0x400`) and clears running.

The `+0x80 |= 0x10` reset `FUN_1000bd10` has one caller,
`FUN_100238a0` (`0x10023b17`). That function is the multiplayer reincarnation reached
from `FUN_100360a0` key `0x4f` and `FUN_10033330`. It is not a destruction path.

The sim now advances every physics-bound NPC's gait, dead or alive. Dead or
unpowered NPCs request neutral through `Simulation::npc_gait_controller`.

### Footstep and transition sounds

`FUN_1000bb10` consumes world flag 8 at `0x1000bbee`, when object `+0x90` (the
footstep sound) is not -1:
- it clears the flag;
- `FUN_1000bae0` subtracts the object position (`+0x50..+0x58`) from the eyepoint
  `PTR_DAT_101824dc`;
- `FUN_100319f0` → `FUN_100318d0` plays `+0x90` at that offset with `DAT_10182988`.

When `+0x90` is -1, the flag stays set until the master's next command change clears
it.

Where `+0x90` comes from:
- `FUN_10018de0` creates objects with `+0x90 = -1` and `+0x10 = 0`.
- The model's ASND chunk sets it at `0x1003bdd2`, but only when the current object
  exists and its `+0x10` is 0. The value is word 0. When that word is -1, the handler
  calls `FUN_10025c20(0xb, payload + 2)` (`0x1003bdf8`) instead. Here 0xb is the TABL
  resource ID (category pointer `0x1018da04` → `"TABL"`), and the name is the whole C
  string. Earlier notes called it an "11-character name", which misread ECX.
  - `FUN_10025c20` reads SNDTABLE (TABL 11): a count at `+8`, then 12-byte entries from
    `+12`. Each entry holds a 10-byte negated name and the ID at `+10`.
  - It compares names with `_strcmpi`. It decodes one entry past the count before its
    final compare; in the shipped table that is entry 411, `TAUPDBFS` = 1123.
  - It returns -1 when nothing matches.
  - `native_sound_table_id` implements the lookup, and both scene loaders resolve -1
    words with it.
  - Examples: TIMBRWLF.BWD 214 "mecfsmed" (SNDTABLE also gives MECFSMED = 214). All 25
    shipped ASND words are numeric.
- At mission start, the class-1 init `FUN_10019460` (pointer at .data
  `0x101806d8`, run by `FUN_10018b80` through object `+0x28`) calls `FUN_1000ba90`.
  That sets `+0x90 = 0x103` for every object except the player, then sets request
  -1 and tier 0.

For the player only, `FUN_1000bb10` then calls `FUN_1000bc50(obj, 0x1017f638, offset)`.
`DAT_1013bbc0[id]` holds the previous gait (-2 at load from `FUN_1000ba70`).
1. With current equal to request and previous -2, nothing plays.
2. With current different from request and previous equal to current, nothing plays.
3. Otherwise it plays word `5 + request + 4 * current` of the 16-word table
   (`.data` raw `0x72a38`: `-1,0x12e,0x12e,-1,0x14f,-1,-1,0x14f,0x11a,0x11a,0x148,0x11a,0x119,0x119,0x119,0x12d`).
   It uses word 1 for current 0 after previous 2. Then previous becomes -2 if the
   gait is settled, or the current gait otherwise.

`Simulation::mover_sound_requests()` exposes both requests for the step
(`NativeMoverSoundRequest`: unit, sound ID, object position, footstep or transition).
NPC footsteps use `kNativeNpcFootstepSound` (0x103), and the player's use
`Scene::footstep_sound` (ASND). `native_gait_transition_sound` implements
`FUN_1000bc50`. Playback and the listener offset belong to milestone 7.

The world scene keeps each GPS mech's TSK:3 bindings and THNG nodes with world
object IDs. `apply_subtree_track_deltas` applies a unit's track deltas and torso
twist/elevation pivots to the bindings below its GPS root. `sync_npc_scene_transforms`
calls it after placing the root. The root itself is owned by the mover transform.
No geometry is created; only existing OBJ nodes move.

Completion update (2026-10-20): player case 4 now uses the same native wreck
controller as NPCs. Its shared `+0x8c` deadline is mirrored into thermal power state,
so synchronization no longer resets the 1810-tick timer. Zero-tick frames arm it;
the stop bit suppresses later requests, footsteps and wreck effects. NPC AI thinks
before the power gate in nonpowered phases, then controls are neutralized. NPC
startup and arrival/self-destruction deadlines are connected. Subtype-0x50 parts
retain their native skip, and representation selection preserves runtime relinks.
Sounds now play through the native sound runtime. Regression tests cover player
stop timing, abort bookkeeping, NPC shutdown AI and startup, and the AMY wreck path.

The older prototype `MechHealth`-only destruction path is not the native controller
entry; mission combat uses `NativeDamageState`. Native detached-part `+0x42`
registry mutation and graphics cache eviction remain outside these controller
checks. See [M6 completion](m6-completion-observations.md) for evidence and limits.

## The torso nodes are set, not turned (2026-11-10)

`FUN_100196a0` ends each 'Mech's update by writing its two torso nodes with `FUN_1000ffe0`,
which builds a rotation from three angles and sets it:
- the pitch node (mover `+0x64`, the model's THNG 1) to (minus the elevation, 0, 0) at
  `0x1001a498`;
- the twist node (`+0x60`, THNG 0) to (object `+0x68`, the twist, 0) at `0x1001a4da`.

A TSK:3 rotation track only multiplies each frame's turn into its node (`FUN_10010020`), so
whatever such a track has turned either node is gone when the node is drawn. Translation
tracks (`FUN_1000fef0`) are untouched.

The Firemoth binds tracks 12 to 14, all rotations, to its twist node: object 18, the head,
whose child is the EYEO node. The port added them to the pose, pitching the head 3.2 degrees
at a walk and 8.5 at a run. The eye went with it, but the camera's angles are the mover's, so
the cockpit frames sank in the view: the top bar by 24 pixels at 10 s of
`tnj2_playthrough.script` and about 50 at 15 s, where the original's stay put at a walk and
move 27 pixels at a run, the hip's own 4 degrees. The four pose functions now drop rotation
tracks bound to THNG 0 and 1 (`torso_rotation_track`), and the bar is within 6 pixels of the
original's in five frames of three courses. It applies to every 'Mech, seen from outside too.

## MASC binding and ordering

The loadout initializer `FUN_1003efc0` scans all96 critical-slot IDs in the eight
native body records, independently of the recorded number of occupied slots.
An ID in the inclusive5000/exclusive5050 interval sets equipment bit`0x10`.
`native_masc_equipped` retains that exact range. Toggle handler `FUN_1001b1a0`
requires both this equipment bit and operational power; toggling preserves the
last malfunction-check timestamp.

The existing MASC controller helpers must be called with the real animation
gate and jump-command predicate. A due check consumes native RNG(60); draw12
with the permitted difficulty byte and operational power disables MASC and
increases **persistent** heat by25 percent. Speed target is computed afterwards,
so that same controller phase loses the1.5x bonus. This is not a new pending-heat
event and does not synthesize critical leg damage.

## Evidence and validation

Ignored export `scratch/rea-gait-runtime-completion.json`,10 records, SHA-256
`f69099799113488f9e4c55601c6f914b5244fc6c0d1ff8e4d9caa864bde6fbb0`.

| Query | Evidence ID |
| --- | --- |
| Animation handler/requested gait/loadout initializer pseudocode batch | `ev_a040849037e5b3666268aec743209ddc6e6a49ef13e5db45067213d7004b69dc` |
| Handler `0x1000e5b0` assembly, including float corrections | `ev_7f6bb808064db72da61d937c812765329f04ef5a6bd67407bfeee447841d03bd` |
| Gait selection `0x1000bb10` assembly | `ev_62e4af85cf9a060ff28b641e2089e5232c4a0af5f8f5a67f73a25a975aa3ce1b` |
| Interval `0x1000ecf0` and loader `0x1003df20` pseudocode batch | `ev_bcc86e844d17dc938109435e0e414a68ddc2443fa0a3167ac3b13c7d35ffb24c` |
| Neutral helper `0x1000bac0` | `ev_9142b19bf87cd8b7f4e56c8dfa33d597d4603e5f12fd1291d9057e81d5b54030` |
| Loadout initializer `0x1003efc0` assembly | `ev_690ad8a21c36a4a93065aa2cdea098dd45f7341457ba8c49362878601e4f9160` |
| Controller `0x1001a530` | `ev_bd00d885efce12d838c384c13c9c8f0cf228b3450f34494c824fbfdedb12f9ab` |
| `0x1000bb10` callers (only `0x1001a530`) | `ev_6266ef17bcd07a9f3b104e5f8e92eb4807cfe058c7c0af8963a09f80c2907833` |
| `0x1000bb10` pseudocode (control `+0x2f`) | `ev_759c42bbb53b21c9aee78a1216ece1cf5d29ac0ad3855bfc33160036f657cefe` |
| Other `+0x2f` readers `0x1001c8e0`/`0x10020240`/`0x100210d0` | `ev_db4e9249c0b56e6dec5cbf9dc8e1c0209bc964d7c6f02aad6f6192858a607fb0` |
| `0x1000e5b0` table reference `0x1018e934` | `ev_4de2a6d067f68c270b765ebfeb7848d3628a38cf5ea14764a8e9caae9005ada5` |
| Task lists `0x10008ac0`/`0x10008c10`, chunk lookup `0x10024c10` | `ev_a331d2c0ebaf02abb805c2c47b0667292b83747c17162d243c3413e4dd32f25a` |
| `0x10040aa0`, chunk update `0x100254e0` | `ev_21193faf64da9cf7d8e551f9defe90ecacaaff72bce08f4833e026ee6c000cc3` |
| `SimMain` frame order | `ev_cbabf2a9e17ae479c6bbd9b6db5a322e0edfcb6b64ea781b7178bd812bf260db` |
| Task list `0x10008ab0/ac0/c00/c10`, `FUN_10010170`, chunk lookup/list `0x10024c10/0x10025230/0x10024be0` | `ev_6aba4b11e2971c4b6e0a0f49300cb2f4346989a7b27f60a9f38046fc493d0bdd` |
| Loader `FUN_1003bb70` (TSK/BTHG/XPLO), `FUN_10015820`, `FUN_10025620`, `FUN_10026160` | `ev_009a1beb7b260a85e62503413ea4780605dc7cef03468ae53d6e907bc2fae9ee` |
| Chunk add `0x10024c50`, part lookup `0x10024ba0`, `0x10024a90`, `0x10040aa0`, removal `0x10008b40` | `ev_16cf81d2c0d9487ec534541a2490e7dfa3c19b784fdfc43a14ad74c377c44eb0` |
| Chunk OBJ `0x10024cc0` and OBJ loader `FUN_10040ac0` | `ev_4a0f3a8b337d511b9ee1c81fd9102ea013127b9af991c8a31ec2b22e56871c56` |
| Task handler `0x1000e5b0` pseudocode | `ev_080f8892d85ad35bb7b615c6018af7e3c2d60f226e2a4a186cd856d723007389` |
| `0x1001a1a5` lies in `FUN_100196a0` | `ev_184e114069a6fe9436804f515f56f7ccb5f4fdc5b695af340a8ce057b63a1445` |
| `FUN_1000bb10`, `FUN_1000bae0`, reset `FUN_1000bd10`, `FUN_1000bac0` | `ev_1360e382323dee6418ad4044bc0c5aeaccf04fb23be1313e74ade8740431cfec` |
| `FUN_1000bc50`, `FUN_100319f0`, class init `FUN_10019460` | `ev_eee97371cd5a4e4c45396ff5c0daa4114de598617b0778832d022c3fb330e64f` |
| `0x10023b17` lies in `FUN_100238a0` | `ev_653df1ac7bf3f47478916fe660e5edca5c30d1281cf44e769a01038f2ab7ffe6` |
| Reincarnation `FUN_100238a0`, wreck swap `FUN_100260a0`, destruction `FUN_10016690` | `ev_1fe75285d9d2c25b25cd6ef9270162c764e367a460c979342fb848f9bf9f78f2` |
| Class dispatch `FUN_10018bc0`/`FUN_10018c00` and `SimMain` | `ev_b5b150c3630037b8b3d5737cb30fb325498588856c0a9f78eba2b19254a70345` |
| Node helpers `0x1000e3e0/0x1000e420/0x1000e390/0x10029490/0x10010530` | `ev_e189fa86f904fe4b0a4cfd51bf8c15d4e3b3f191581337a56f4350b1730cd11d` |
| `FUN_100238a0` callers: `FUN_100360a0` and `FUN_10033330` | `ev_817d5275c0a31dde557dd59d8ee372ba15ff60139cba21d778db2b96ab8367bc`, `ev_010877a149f6544d7549e5ddc08c09b3e6066f9110e401ed355251d691c4e6a2` |
| `FUN_100360a0` (key `0x4f` reincarnation) | `ev_f193c50a92e74c301fb9bb2b4375a381298d0ecbf0694a4acc7797118447b25c` |
| Class init dispatch `FUN_10018b80` (object `+0x28`) | `ev_f705eb34efabca2464cf91e52bfe828009a279df809e2187fb996a85675fdc9e` |
| `FUN_10016690`, `FUN_100260a0`, `FUN_10026160`, `FUN_10025c20`, `FUN_1000bb10`, smoke `FUN_1001c1d0`, `FUN_1000b570` | `ev_80811f365e6f2dfc8f08531a46c008efab415a91665976dd0e9075abafb4966a` |
| Controller dispatch `FUN_10018c00`, `FUN_10018b80`, `FUN_10018de0`, `FUN_1000bac0`, `FUN_1000ba90` | `ev_b7a32b0ece16a793e7ae3369e422f05b6708052ba9cbc436d34581dd93952443` |
| `FUN_10018de0` caller `FUN_10018d30` (xref, containing procedure, pseudocode) | `ev_1087a516bb0bdd22ac5e7591ee3361318885bdf07d49bd0211a8560f826f2e9d`, `ev_d0bcc1536470101b6a7452d4ceaad5156b9944da0142376bda4ebdd39b53b09a`, `ev_56a1ca47263a98a484e87aaed79cb92d2bf9649529e60c6ebdb392455959684c` |
| Category pointers `0x1018da04` → TABL, `0x1018da10` → POLY | `ev_40b14fadd9f3879576af929103b680803470e8c68c9fa25956d80e6ec296c2b3`, `ev_df7ec46d4c51abed6998f04949d54067344aac1d9e04936bbc981c3da6d7487c` |
| Part registry `FUN_10025ef0`/`FUN_10025ff0`, node helpers `0x1000e3e0/0x1000e420/0x1000e390/0x10029480/0x10029460/0x10010530`, `FUN_10024ba0` | `ev_02db34f95b51347975fa38c472ebdbff1d55dba9e72bc845f9a69a137ea2912f`, `ev_fcfac5281b7fe8ca401ef29c0179ece96c9896baeb3e6550489fb03eb089ff32` |
| AI think `FUN_100121b0` | `ev_6fa79f650450e7835569d6f6ee1e0eff1dd566fe93326cad0dd6f8512415ece2` |

The NPC timing and wreck pass is in ignored export `scratch/rea-npc-timing-wreck.json`
(223 records, SHA-256 `ec5da0e302a7ab2d1c834557892bbf51fa4de81b3b6294235e2c39297e1d8d0c`).
The following were read from the disassembly and the binary:
- the GP class handler (`0x1003c485..0x1003c5af`), its scan of the row table, the
  class-4 compare (`0x1000bbd0..0x1000bbdd`) and the ASND call (`0x1003bdf0..0x1003bdfd`);
- the `.data` row table (`0x101806b0..0x101807cf`, file `0x73ab0`).

The MW2.PRJ scans used the `tools/inspect_world.py` helpers; their scripts are not
retained. They covered the GP classes, the REPR-0/REPR-1 OBJ IDs and subtypes, and the
SNDTABLE entries (no 10-character names, no duplicates).

Further instruction-level facts come from the objdump disassembly:
- the `FUN_10008ac0`/`FUN_10008c10` calling convention (message in ECX);
- BLK/ENDB depth (`0x10024dc0`, `0x10025080`);
- the `FUN_100196a0` prologue and its airborne branch (`0x100196bb..0x1001972f`,
  `0x1001a19a..0x1001a1df`);
- the thrust branch (`0x1001aa23..0x1001aa3b`);
- the footstep consumer (`0x1000bbe3..0x1000bc42`) and ASND (`0x1003bdbe..0x1003be03`);
- object initialization (`0x10018de0`).

Data comes from MW2.DLL bytes: table `0x1017f638` and the `FUN_10019460` pointers at
file offsets `0x73ad8..0x73bb8`. The BWD scans (BLK balance, TSK placement, REPR OBJ
codes and ASND words) read `MW2.PRJ` with `tools/inspect_world.py` helpers; their
scripts are not retained.

The speed-target and `+0x30` stores (`0x1001ac89`..`0x1001adb1`) and the task
elapsed-time update (`0x1000e7f9`) were read from the objdump disassembly.

Reading the runtime track-pointer table at`0x10139dc0` returned zero initialized
bytes, explicitly incomplete (`ev_b4035f24121626c4de3dc82b8073dd303cbe346c75089a6e2e04901f63c1f345`).
This table is runtime-allocated; it supplies no shipped command bytes. Resource
binding follows the loader and archive payload instead.

`tests/native_gait_test.cpp` uses throwing checks active in Release. Standalone
Debug, `-O2 -DNDEBUG`, and ASan/UBSan builds passed with
`-Wall -Wextra -Wpedantic`. All38 shipped .3DI resources decode complete command
footers and run bounded finite command progressions across speed/direction/stop
changes. Timber Wolf checks establish command-driven walk/run/reverse/neutral
transitions. Synthetic checks cover interval persistence, signed partial deltas,
bounded overrun, one transition per call, exact gate boundaries, footstep events,
MASC equipment boundaries and equipment/power gating. A coupled check confirms
that an actual command gate enables MASC, then a retained draw12 disables its
bonus and updates persistent heat before the next speed-target calculation.
Sanitizer runs disable LeakSanitizer for host ptrace compatibility; leak coverage
and original-runtime behavioral parity are not claimed.

Frame-order checks with hand-derived expectations:
- `consumers()` covers pause and restart without a delta or lost ticks, footstep
  consumption once and expiry at the next command, and the `FUN_1000bc50` table
  walk.
- The corpus check reads TIMBRWLF ASND 214.
- `npc_physics_test` checks physics-stage throttle smoothing (0.5 × (18/181)/0.2)
  and the airborne running clear.
- `original_native_ai` checks NPC footsteps of 0x103 at the unit position, and
  checks that destroyed movers request neutral tier 0 and finish the stop sequence.
- `native_damage_test` checks the case-4 sequence against a mirrored RNG stream:
  explosion 0x0d, `+0x8c = now + 1810`, the 21%/60% smoke draws with half-offsets, and
  the stop at `now == +0x8c` with no draw.
- `native_gait_test` checks the class-4 copy and the tier cap that follows.
- `scene_test` checks:
  - the synthetic wreck rules (location 0, 0x70, variant-0 fallback, variant-0
    transform, subtree-only swap);
  - GP/ASND parsing;
  - SNDTABLE IDs: MECFSMED 214, ALLPOINT 2, TAUPDBFS 1123 one past the count, absent -1;
  - the GP classes of TANKA, VEHICLEG and VEHICLEA;
  - the TIMBRWLF wreck: 13 shown parts, TW2_HIPS at the variant-0 hips position.
- `original_native_ai` destroys a powered AMY NPC and runs a zero-tick step. That step
  arms `+0x8c = now + 0x712`, spawns the explosion, requests neutral and swaps the world
  subtree to the wreck parts. The stop then comes at the first frame with
  `now >= +0x8c`, and no footsteps follow.
These are static reconstructions. They are not observations of the original game
running.
