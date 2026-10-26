# Collision fidelity review

Target: ATI `extracted/MW2.DLL`, SHA-256
`c0509cefd31887301bd86ef8cca748211af224d9cce1a40cf87d2da6e942a739`.
REA/Ghidra 12.1.2 pseudocode query `0x1000c5d0`, evidence
`ev_ec850ce74fe5b1776c0d14635e6e1972b008b0eaf592d93ebf27f6d417352843`.
Raw export is ignored: `scratch/rea-physics-session.json`.

`FUN_1000c5d0` scans active type-6 objects. Its ordinary branch tests the
approximate three-dimensional distance from candidate position to obstacle `+0x34/+0x38/+0x3c`
against obstacle `+0x40` plus mover `+0xe8` (the decoded MGDF collision radius).
It pushes the candidate onto the summed-radius sphere. Near-zero separation
uses a positive-Z normal; otherwise separation divides by the approximate distance.

The resulting mover velocity is normal times one eighth of the length of the
proposed velocity at mover `+0x100/+0x104/+0x108`. Its sign is positive when
one quarter of that speed is at most 8 native units/tick, negative above 8.
This is not a general reflection of the incoming normal component. A separate
`0x50` object-flag branch transfers an impulse and returns without this push-out;
its damage/object semantics remain to be followed. These are static decompiler
observations, not runtime collision comparisons.

The legacy `BuildingCollider` API uses expanded XZ AABBs and half-speed normal
reflection. Earlier comments incorrectly attributed that proxy to `0x1000c5db`.
The continuation below replaces the supported simulation movement branches;
projectile/GT handling and unsupported object kinds retain their prior proxies.

## Dispatch and bounds continuation

`FUN_1000bd50` initializes outputs to original position plus displacement. Only
mover power/lifecycle states2 and4 enter collision dispatch. Priority is mover
contacts (`FUN_1000c190`), endpoint type6 spheres, then an extended movement ray
(`FUN_10010a90`). Zero displacement skips the ray, but not endpoint contacts.

`FUN_1000e270` inserts objects into lists, newest first; it is not the previously
inferred type0/1/6/7 whitelist. `FUN_10040ac0` copies the low16 bits of BWD OBJ
flags into native object+2. Native byte+3 bit0 therefore maps to BWD flag0x100.
`FUN_10010530` assigns object collision kind.

`FUN_10028d20` uses the first linked WTB representation at object+0x1c. Its local
sphere center is the vertex AABB midpoint; radius is the largest **Euclidean**
vertex distance from that midpoint. OBJ scale is already baked into those
vertices. `FUN_10029840` transforms the midpoint without recomputing radius.
`FUN_1000e010` computes a world AABB from that same representation's world vertices.
Alternate representations must not enlarge these bounds. The reconstruction
preserves reverse registration order, hidden-object exclusions and GPS hierarchy
exclusions in `build_native_static_obstacles`.

## Correction: native approximate length

`FUN_1002f390` returns the largest absolute vector component plus one quarter
of the other two. For example, `(3,4,0)` has native length4.75, not5. Earlier
collision and airborne notes assumed Euclidean length; this continuation
corrects that interpretation. `native_approximate_length` retains its component
ordering and wider arithmetic before float storage.

Sphere overlap, separation normalization, collision response magnitudes and
ray normalization (`FUN_1000b720`) all use this approximation. Geometry radius
generation and terrain face normalization (`FUN_1002f470`) use square roots
instead and remain Euclidean. Directional jet drag in `FUN_100196a0` also uses
the approximation; `src/airborne.cpp` now has a diagonal regression for that case.

Sphere overlap is strict; equality does not collide. Candidate position becomes
center plus summed radius times the approximate normal. The response described
above uses approximate proposed speed, including the sign change strictly above32
native units/tick. Tangential and outward velocities still produce that response.
Large steps can cross a sphere because this branch examines the endpoint only.
The separate flag category `(flags&0xf0)==0x50` aborts the sphere scan without an
ordinary contact. Its fragment impulse and sound effects remain unimplemented.

## Type0/1 boxes and recheck

Dispatch table bytes at0x1017f728 select `FUN_1000da80` for type0/1 ray collision.
These are actual world AABBs; the earlier perpendicular expansion was the proxy.
`FUN_100299e0` supplies a conservative candidate hint, including the unusual
constant10 when the origin is inside its bounding sphere. `FUN_1000da80` uses
three slab intervals and records the entering axis normal.

The hint is range-blind (re-read 2026-10-22 for the AI fire line test). It projects
the centre offset onto the ray record's raw delta (`+0x18..+0x20`) and divides by the
record's length `+0x30`, which `FUN_1000b720` (the lazy setup behind `FUN_1000b700`)
computes with the approximate magnitude `FUN_1002f390` and also uses to normalise
`+0x24..+0x2c`. The projection is thus scaled by `k` = true length / approximate
length (0.96..1.15 by direction). For the object at the ray's end the perpendicular
test `p^2 - (|o|^2 - r^2) >= 0` becomes `(k^2 - 1) L^2 + r^2 - d^2 >= 0`, failing for
near-axis rays (`k < 1`) beyond `r / sqrt(1 - k^2)`, and the final `hint < length`
test becomes `(k^2 - 1) L < k r`, failing for diagonal rays (`k > 1`) beyond about
`7 r`. Mover part spheres (100..500 units) are therefore hit only from a few thousand
units; the port's `broadphase_distance` takes `native_approximate_length` and
reproduces this (a one-part harness misses the Mad Dog's 469-unit torso sphere from
8600 units and finds it from 3400). Consequence: `FUN_100154a0`'s fire line test and
`FUN_10020360`'s hidden target test rarely see anything at range. Kept as native behaviour.

Only rays built from two points (`FUN_1000b600`) take that setup. Corrected 2026-10-26:
- `FUN_100421a0`'s aim ray is built by `FUN_1000b670` from the unit direction and the
  150000 length. It stores both and sets `+0x34`, so `FUN_1000b700` never calls
  `FUN_1000b720` and the hint is exact. `FUN_10042060` therefore converges on a target
  from any range. The shim's `MW2_CIF_SHOTS` log on Mirror Cage shows it: mover 4's `+0xb0`
  was a fresh hit 390 to 810 units short of the player's centre on 77 to 95% of its shots
  inside 30k, over five runs. The port had sent the aim ray through the approximate setup,
  which caught the player on 16 to 78%. It now uses `native_world_ray_along`.
- `FUN_100427b0` sets a projectile step up with `FUN_1000b720` only when `FUN_1002f390`
  puts it within 3000. A longer step takes `FUN_1000b7d0`, which divides by the square
  root (and sets `+0x34` to 2). The port passes `NativeRayLength::Exact` for those steps,
  and uses the same length for the hit point and the point 100 units back.

With native ray lengthL and directiond, extend by
`E=(1-abs(d.y))*mover_radius+abs(d.y)*ground_clearance`. This extends the ray,
not the perpendicular AABB axes. For a selected hit atH and normaln, let
`r=d-2*dot(d,n)*n`. Response velocity is
`r*(-0.25)*approximate_length(proposed_velocity)`. Back to signed length `H-E`,
then add `r*max(0,L-(H-E))*0.25`. `FUN_1000b860` retains negative backing lengths;
clamping them to zero changes initially penetrating contacts.

`FUN_100196a0` rechecks the corrected endpoint from the original start. A second
hit against another object cancels displacement. Any second hit doubles the
first response; it does not replace it with the newly computed response.
`Simulation` applies this across supplied mover snapshots and supported static
contacts, including vertical velocity and conversion to/from native ticks.
Static bounds refresh after scene tasks and GT destruction. The legacy proxy
runs only for unsupported static kinds. Mover integration and its remaining
snapshot producer are described in [mover observations](physics-mover-collision-observations.md).

## Validation and remaining scope

`tests/collision_test.cpp` checks approximate diagonal separation, coincidence,
strict tangency, vertical separation, first-hit priority, disabled flags, the
speed32 boundary, signed ray backing, box axes, first-representation bounds,
scale/transform behavior, simulation phase gates and mover snapshots.
Asset checks load AMY_SCN1 and PROVWLD1:23 supported boxes, zero type6 spheres
in those selected scenes. Type6 validation is synthetic; this bounded corpus
check does not establish absence elsewhere. Original-game parity is untested.

Remaining: native terrain/stair dispatch, other object kinds/non-AABB footprints,
zero-motion persistent contact counters, 0x50 impulse effects, collision damage,
automatic NPC snapshots, lifecycle effects and original-runtime comparison.

Ignored raw export `scratch/rea-static-collision-continuation.json`:34 records,
SHA-256 `19e2ba1561be032863c08e68a4d11b391fa5519feb10ae0094b9a80ef4dbd223`.
REA session closed. Full query selectors, IDs and provider metadata are recorded
in `evidence/physics-ledger.json`; key IDs:

| Query | Evidence ID |
| --- | --- |
| Dispatch0x1000bd50 | `ev_8c4fe6c1ff52bbe9b1c68edf2d03b0973deb85df372eaf0a424ff0f55ceecdf5` |
| Metric0x1002f390 | `ev_0117dcc8270318a482c58e4249b236264ed545e3dc47215273d6af361aebe7c1` |
| Ray normalization0x1000b720 | `ev_709a040f345930ba3521c63b6e222943a84dfa7b6e9eb219245be47d78ad9c18` |
| Registration0x1000e270 | `ev_191e995a3b454703dabdefac214089aeabe66c486b5d60ff8d45869cb63074af` |
| OBJ flags0x10040ac0 | `ev_a621b37b2417329eb81764065b7be8351e32b61cce9dd5433402c369f033f38e` |
| Local bounds0x10028d20 | `ev_48ee62b606ff9c103712a30e76d5f7275fc139b61858bcee37860f77458a1dda` |
| World bounds0x1000e010 | `ev_f6ed7b8c46220e3f4ba58cce2519f6a76391805fb6e7da9193d20c4656ac58d1` |
| Kind table0x1017f728/96 | `ev_3b9f85f989a859d60f8e636d0b94f04ace7e1cf223ef23ba1cdd8ccede895e7d` |
| Box test0x1000da80 | `ev_c36c00b5628db50292d26ec11b72f7bf31abcb48a2314e105e92034dd0009b5d` |
| Ray hint0x100299e0 | `ev_720da6d8d1659c827d34c0ede5bf3bd0f9a0725dff096f62e07c19f3713d4602` |
| Signed length0x1000b860 | `ev_96f9f2a676cbb9f709cd3a679d9886e0f14e4efce4d4bf2378820fece420d006` |
