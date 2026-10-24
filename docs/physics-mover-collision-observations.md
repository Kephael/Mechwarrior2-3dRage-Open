# Ordinary mover contact and native vector metric

Inspected 2026-10-18 with REA/Ghidra 12.1.2. Target `extracted/MW2.DLL`,
SHA-256 `c0509cefd31887301bd86ef8cca748211af224d9cce1a40cf87d2da6e942a739`,
analysis profile `17fae9135c0f647ce7271e2b74936949ebe245320c1606a223c86bce0b2b7bed`.
Static evidence only: no execution of the original game or runtime comparison.

`include/mech2/native_metric.hpp` and `src/native_metric.cpp` recover the vector
magnitude helper. `include/mech2/mover_collision.hpp` and `src/mover_collision.cpp`
recover ordinary mover contact and expose a separate lifecycle-effect request.
The caller supplies explicit model radii and registry ordering; no geometry is
inferred from a default chassis.

## Approximate magnitude, not Euclidean distance

`FUN_1002f390` takes absolute values, swaps the largest component into its first
slot, then computes:

```
length = ((largest * 4 + other_z_slot) + other_y_slot) * 0.25
```

Mathematically this is the largest absolute component plus one quarter of the
other two. `(3,4,5)` gives 6.75, and `(1,1,1)` gives 1.5. Both pseudocode and
assembly prove this formula; it is not a square-root routine. Its callers can
therefore produce a normalized vector whose Euclidean length differs from one.
The C++ helper retains the native ordering with double intermediates and stores
a float result; exhaustive equivalence with the original x87 extended precision
is not claimed.

`FUN_1000c190` uses this magnitude for overlap, normalization, and response speed.
`FUN_100196a0` also uses it for directional-jet horizontal drag magnitude. The
static collision dispatcher and ray helpers require the same distinction; see
the static collision observations for their integration. It must not replace a
separate square-root routine merely because both are called a length operation.

## Candidate scan and persistent-peer guard

The outer `FUN_1000bd50` dispatches collision only for mover lifecycle/power
states 2 and 4. `FUN_1000c190` scans the world object registry in ascending index
order. It skips null world entries, the current object's ID, null mover pointers,
candidate mover byte `+0x10d & 1`, and candidate world byte `+0x15 & 0x40`.
The helper represents those exact gates. This query does not independently prove
the complete lifecycle/network meaning of both flag bits; the filtering itself
is established by assembly.

Each candidate supplies world position `+0x50..58`, proposed velocity from its
mover `+0x100..108`, and actual collision radius mover `+0xe8` decoded from MGDF.
Normally contact requires:

```
native_approximate_length(proposed_position - peer_position)
    < mover_radius + peer_radius
```

Exact tangency is excluded. A persistent-peer guard overrides that geometry
test: if candidate world `+0x7c` equals the current mover object ID and the
candidate's registry index is strictly less than that ID, the function handles
contact even when the spheres no longer overlap. Do not compare registry index
to the candidate's object ID instead. `FUN_1000bd50` stores the other object ID
into current world `+0x7c` after an ordinary mover contact; the primitive returns
that ID and leaves persistence to its caller. The first accepted registry entry
wins, including a lifecycle effect that stops the scan.

## Ordinary response and asymmetric Z assignment

The separation vector is divided by its approximate magnitude; for magnitude
at or below native `1e-7`, the normal is `(0,0,1)`. The proposed world position is
replaced with `peer_position + normal * (self_radius + peer_radius)`.

The response has an unusual, instruction-proven Z operand. In both geometry
branches, the function copies candidate proposed Z velocity directly into the
current mover proposed Z field, then passes these operands to `FUN_1002f390`:

```
response_speed = max(1, 0.5 * native_approximate_length({
    self_proposed_velocity.x - peer_proposed_velocity.x,
    self_proposed_velocity.y - peer_proposed_velocity.y,
    peer_proposed_velocity.z
}))
current_velocity = normal * response_speed
self_proposed_velocity.z = peer_proposed_velocity.z
```

Self proposed X and Y remain unchanged. The current response is written to mover
`+0xf4..fc`, a separate vector from proposed `+0x100..108`. Replacing the third
operand with a Z difference would change the executable's behavior. Assembly
`0x1000c53c` loads `[peer+0x108]`, `0x1000c552` pushes that word as the third
argument, and `0x1000c553` stores it to `[self+0x108]`; the forced-peer branch has
the same sequence at `0x1000c3ec..403`. The primitive returns both vectors so its
caller can preserve this distinction.

## State 4 is a separate lifecycle effect

If an accepted candidate has mover state `+0xa0 == 4`, the native code calls
`FUN_1000cc40` and immediately returns false. It does not perform the ordinary
position/velocity response or continue looking for another peer. The outer
dispatcher can consequently continue to static collision handling.

The state check is mover lifecycle state (the wreck), not world object type 4. This
primitive does not replace projectile collision handling. It returns `State4Effect`
with the peer ID and the caller runs `FUN_1000cc40` (2026-10-23): outside network play,
or for the local player's own wreck, `FUN_10015940(object +0x40, 0x10026660, 999)` turns
the whole model into flying chunks (unlocated nodes vanish), mover `+0x10d` bit 0 is set,
and sound `0xb5` plays at the wreck. That bit is what the candidate gate above tests, so
the wreck is met once; `FUN_100196a0` also returns at once for it (`0x100196d1`). The
other callers are the wreck's own contact (`0x10019ea4`) and a landing faster than 5.38
units a tick (`0x1001a21c`). See `Simulation::shatter_wreck` and the gameplay comparison.

## Evidence and validation

Ignored raw bundle: `scratch/rea-mover-contacts-continuation.json`, 9 records,
SHA-256 `4f4c12f29bbe5456bb28a30cfa07bfc91aab2173d739735a14f3d138eafc9d15`.

| Query | Evidence ID |
| --- | --- |
| Mover contact `0x1000c190` pseudocode | `ev_63449ee448816d57e5302a57909f00c97b0ef2f82b698a50787be2f16f430521` |
| Mover contact `0x1000c190` assembly | `ev_397c15d2b39daa41abacc0fb4c125dc05115aed8416ba8e5f23f2152eeea10e4` |
| Approximate magnitude `0x1002f390` pseudocode | `ev_0117dcc8270318a482c58e4249b236264ed545e3dc47215273d6af361aebe7c1` |
| Approximate magnitude `0x1002f390` assembly | `ev_504afd866314ac1ee187909e02d4a329c657954a3572f41c0df10aee6031331e` |
| Outer collision dispatch `0x1000bd50` | `ev_8c4fe6c1ff52bbe9b1c68edf2d03b0973deb85df372eaf0a424ff0f55ceecdf5` |
| Lifecycle effect `0x1000cc40` | `ev_b8c2a38a6abb2614714cf893958b12af421c86fbc5a1ad0bb0ecfdcb66a6fe00` |
| Epsilon bytes `0x1017b0fc`: `95 bf d6 33` | `ev_eb973e5280035f19d528f87514c7f35cf41208b15dacfc4539e49e491f83a76e` |
| Half multiplier `0x1017b100`: `00 00 00 3f` | `ev_c41e9b62f4492761728411333df523b6f8fb57c5cd53fd1f6a03ffae94e1d9c7` |
| Minimum response `0x1017b0ec`: `00 00 80 3f` | `ev_7c73ca11dc5bb9afc1959a32668e4ef833fe8efaf046f6d60553a4b3bc4b93fb` |

`tests/mover_collision_test.cpp` passes standalone Debug, Release with
`-DNDEBUG -O2`, and ASan/UBSan with `ASAN_OPTIONS=detect_leaks=0`. All builds use
C++20 and `-Wall -Wextra -Wpedantic`, without warnings. Leak checking is excluded
because of this host's ptrace limitation. Throwing checks remain active in Release.

Tests distinguish the approximate metric from Euclidean length, actual-radius
projection, Z-copy response, minimum speed, tangency, coincident fallback,
persistent-peer/index conditions, all candidate gates, shutdown peers, exact
flag masks, registry precedence, state-4 effect dispatch, and eligible self states.
`Simulation::set_mover_collision_peers` accepts an explicit self object ID and
caller-supplied peer snapshot, preserving native registry order and actual radii.
The simulation evaluates this mover stage before type-6 static objects and the
type-0/1 sweep. The collision recheck preserves the first response, doubles it
when the second pass hits, and cancels displacement when the two passes report
different obstacles (below: a mover contact reports none). Cross-kind integration
validation is tracked in the project tests.
An automatic producer from the prototype AI manager to that snapshot remains
open; NPC radii are not guessed to populate it. The state-4 lifecycle effect is
handled (above); remote movers follow the network "DA" records.

## Detached parts in the sphere scan

`FUN_1000c5d0` scans the type-6 list for the endpoint sphere test. A hit on a class-0x50
object (a detached part, registered at the head of the list) goes to `0x1000c67c`. If the
mover's +0xf4 velocity has a nonzero `FUN_1002f390` length, `FUN_10015640(part, 1)`
re-registers the part's physical slot. `FUN_10015d30(slot, 2v)` then relaunches it with
`FUN_100156f0`'s random velocity and spin. A push shorter than that velocity first scales
it to `2 * |push| / |velocity|` of itself, and then the push is added. Sound 0xb5 plays at
the part's position minus the eye (`FUN_100319f0` with `DAT_10182988`). In every case the
function returns 0: no push-out, and the scan ends. `FUN_100196a0` calls `FUN_1000bd50`
twice, so the recheck can kick again. Port: `native_detached_part_contact`,
`Simulation::kick_detached_part`, `kick_debris`.

## The two contact calls (2026-10-24)

`FUN_100196a0` calls `FUN_1000bd50` twice: at the proposed position (`0x10019d95`) and, after a
contact, at the contact's position (`0x10019e11`). What carries over between them:
- **Position.** `0x10019e1a..0x10019e24` compares the two calls' obstacle outputs (`local_50`,
  `local_44`). `FUN_1000bd50` writes 0 there for a mover contact (`FUN_1000c190`) and the node for a
  static one, so the first contact's position stays whenever both calls met movers, whichever
  movers; only a mover against an obstacle, or two different obstacles, restores the start. The
  port compared object ids, so a 'Mech that met two movers went back to its start, kept the
  doubled response, never landed below clearance (which zeroes the vertical speed) and gathered
  gravity each update. In ORANSCN1, where the lance drops on one point, the head damage this fed
  `FUN_1000c8d0` broke a lance mate up at 9.6 s; in the original all three walk off
  (`native_contact_obstacle_differs`, `tests/npc_physics_test.cpp` `stacked_movers`).
- **Object `+0x7c`.** It is set to -1 before the first call (`0x10019d6b`) and written on every
  `FUN_1000c190` contact in either call (`0x1000be38`). Nothing restores it, so it names the last
  mover met; the port had put the first call's peer back. The player's own `+0x7c` is what an NPC's
  scan tests in the persistent-peer guard (the player is registry 0 and updates first). The port
  never passed it to the NPC pass, so after the player's contact had left an NPC at exact tangency,
  the NPC fell through to the next mover instead of meeting the player. In the original's frame 662
  at the ORANSCN1 drop, lance mate 1 moved one unit and mate 2 was pushed 794; the port's mate 1 was
  pushed back 793 into mate 2 and threw the player 550 units up (`player_contact_guard` in
  `tests/native_ai_test.cpp`).
- **Effects.** `local_60` (the mover record) is shared by both calls, so `FUN_1000c8d0`'s damage,
  the 0xf0 sound and the network "CO" go to the last mover met; `FUN_1000cb30` takes the first
  call's obstacle.
- **Normal.** `DAT_1017f7a0..a8` hold the latest contact's normal: `FUN_1000c190` writes it on
  either path (`0x1000c332..`, `0x1000c48b..`), `FUN_1000c5d0` at `0x1000c79c`, `0x1000c7fd` and
  `0x1000c806`, and `FUN_10010a90` at `0x10010b61` (`FUN_1000bd50`'s own fallback only when all
  three are zero). The step-support test (`DAT_1017f7a4`), `FUN_1000c960`'s zone and the camera kick
  `FUN_1001c450` read it after both calls; the velocity stays the first call's, doubled.
- **Tangency.** `0x1000c26a..0x1000c282` compares `FUN_1002f390`'s x87 result with the float radius
  sum before the distance is stored; the port had rounded the distance first. The contact position
  is radius times normal plus the peer, rounded to float once (`0x1000c4f1..0x1000c528`). A contact
  leaves the mover exactly at the radius sum, so the next pass sits on this edge.

FUN_10018bc0 runs the movers' physics in ascending registry order (`+0x2c` callbacks).

