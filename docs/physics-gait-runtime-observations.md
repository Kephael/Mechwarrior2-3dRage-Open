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
`apply_track_deltas_pose` reconstructs this posing. The aim node (THNG) and POFO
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

`SimMain` (`0x10009040`) runs `FUN_10008c10(&DAT_1017f0a0)` before `FUN_10018bc0`.
A TSK record is placed in a geometry-chunk list (`FUN_10025230`, run late by
`FUN_10024be0`) only when `FUN_10024c10` finds its object in the chunk table
`DAT_10181e2c`. Otherwise it is placed in that global list. **Inference:** mover
objects are not chunk members, so their tasks run at the start of the frame. They
use the previous controller's request, and that frame's controller then reads the
new gate. The sim advances every gait before physics. The chunk table's contents for
GPS movers were not traced.

The world scene keeps each GPS mech's TSK:3 bindings and THNG nodes with world
object IDs. `apply_subtree_track_deltas` applies a unit's track deltas and torso
twist/elevation pivots to the bindings below its GPS root. `sync_npc_scene_transforms`
calls it after placing the root. The root itself is owned by the mover transform.
No geometry is created; only existing OBJ nodes move.

Approximations and open items:
- The NPC adapter smooths throttle inside its controller step. The request therefore
  reads the value after this update's response, rather than the physics-stage value.
- Dead NPCs stop advancing and keep their last deltas; the native task behavior
  after destruction (wreck swap) is not traced.
- Zero-tick sim steps do not call the scheduler.
- Footstep events (`+0x80` bit8) are exposed but not rendered or played.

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
