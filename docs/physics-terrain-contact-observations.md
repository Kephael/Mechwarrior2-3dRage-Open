# Native terrain and polygon contact continuation

Target: ATI `extracted/MW2.DLL`, SHA-256
`c0509cefd31887301bd86ef8cca748211af224d9cce1a40cf87d2da6e942a739`.
These findings are static REA/Ghidra 12.1.2 observations. They do not establish
original-game runtime parity.

## Ray dispatch and actual polygon footprints

The three-pointer rows at `0x1017f728` dispatch collision kinds. Types0/1 use
world AABB rays; types2/7 use `0x1000df20` polygon rays; type5 uses the tiny
`0x1000ddf0` wrapper. Type4's point and ray callbacks explicitly return0.
Type6 retains the separate endpoint sphere stage before these rays.
Type3's null callbacks select `FUN_10010d10`: it accepts the conservative
bounding-sphere hint as its ray distance, normalizing center-to-hit separation
with the approximate metric. The constant10 inside-sphere hint instead uses
center-to-start separation; a zero normal falls back to center-to-ray-hit in
the outer dispatcher. This is `BoundSphereRay`, not a type6 endpoint sphere.

Ghidra's default analysis does not register `0x1000ddf0` or `0x1000df20` as
procedures. Their absence from procedure queries is not absence of code.
The retained byte reads establish the wrappers: `0x1000ddf0` calls
`FUN_1000d460` with the object's terrain root at+0x44 and first linked WTB at+0x1c;
`0x1000df20` scans current WTB faces at+0x20 in record order and returns on
the first successful `FUN_10010d90` test. The current WTB and its positions follow the
renderer (2026-10-25; below, "Kinds 2/7 collide with the drawn level").

`FUN_10010d90` is a one-sided ray/polygon test. The dot product of ray direction
and face normal must have its sign bit set. Signed separation from the plane
must be at least1e-7; the forward ray parameter must also be at least1e-7 and
no greater than the ray length. Rays starting on a plane and back-face rays
therefore miss. `FUN_10010f40` chooses XZ, YZ or XY projection according to
the dominant absolute normal component. A vertical riser is a valid collider;
it must not be discarded because its XZ footprint has zero area.

`NativeCollisionPolygon` and `native_static_collision` preserve this footprint,
face order and one-sidedness. The native ray normalization still uses
`native_approximate_length`; replacing it with a Euclidean unit direction
changes diagonal contacts. The existing native extension, reflection, signed
backing distance and collision recheck apply to polygon hits too.

### Kinds 2/7 collide with the drawn level (2026-10-25)

`0x1000df20` reads the node's `+0x20` WTB (no hit when it is null). `FUN_10010d90` reads the
face normal at face `+0x14` and the position at vertex `+0x0c`. Both depend on the renderer:
- **At creation.** `FUN_10029120` creates each level of the chain at `+0x1c`, sorted by
  threshold, and `FUN_10029110` makes each one current. A node therefore starts on its last
  level in file order.
- **At draw.** `FUN_10029b30` runs for each node the draw queue draws. It picks the level by
  camera distance and stores it at `+0x20`. When the level's `+0x10` stamp differs from the
  node's `+0x48`, `FUN_10010060` transforms the level's vertices into `+0x0c` (`FUN_100296e0`
  with the node's matrix).
- **Never drawn.** A level that has never been drawn keeps its local positions in `+0x0c`.

The shim's `gtpos=` shows both states in GREESCN1:
- The far chunks are on level 2 of 3 from the first frame. Their `+0x0c` equals the local
  `+0x00`: the church (155, 5480, -790), the plant box (569, 1985, 573).
- The dropship beside the player is on level 0 with world positions.

The sphere hint (`FUN_100299e0`) and the world bounds stay where the node stands. So an
undrawn type-7 chunk stops nothing: its local faces lie near the world origin. In GREESCN1
enemy 5's shots crossed the plant box (GT 0x2f) untouched and destroyed the 20-point section
behind it (GT 0x23, a type-0 box), and the defend order failed at 170.2 s. The port tested the
head level at world positions, stopped the shots on the 205-point box, and the plant held.

`build_native_static_obstacles` now keeps every level's faces of a kind-2/7 object, in world
and in local positions, and starts on the last level's local faces. The renderer reports each
drawn object's level (`CockpitRenderOptions::drawn_levels`). `Simulation::record_drawn_levels`
then makes that level current, with its world faces, through `native_select_obstacle_level`.

The level pick itself was off by one in the port (`native_mesh_level`). `FUN_10029b30`
keeps the last level whose threshold times the scale (camera `+0xa0`: 2.0 at 640 pixels) is
at most the depth, and the head when the head's threshold is already farther. So a level's
threshold is the depth where that level starts. The port returned the first level past the
depth, one level coarser. With the fix, the probe's levels for the TEALSCN1 town objects
match the original's from 100 s on (L1 at 100 s, L0 from 120 s).

The port's Debug runs (`--no-render`) never draw, so every kind-2/7 object stays undrawn
there. The same holds for a moved level: the port uses its current world positions, while the
original keeps those of the level's last draw.

## Native normals and terrain subdivision

The loader finalizer `FUN_100294f0` invokes `FUN_10028ed0`. Triangles use their
three vertex indices in order. `FUN_1002f470` computes the **negative** of the
conventional `(b-a) cross (c-a)` and divides by its Euclidean length. There is
no rule that flips a negative-Y normal upward. Larger polygons choose the
longest edge using the approximate metric, then scan other vertices in reverse
order, retain the largest integer cross-product length, and stop at17 or more.
`FUN_100296e0` transforms normals by the object's rotation without translation.
`native_polygon_normal` and obstacle construction reproduce these choices.

`FUN_1000ccc0` makes a per-object root and four children. `FUN_1000cdb0` places
the low half through the midpoint and starts the high half at **midpoint+1**,
in quadrant order low-X/low-Z, high-X/low-Z, low-X/high-Z, high-X/high-Z.
Each leaf retains overlapping polygons in their original record order.
More than25 candidates cause another subdivision. The one-unit central gaps
are observable in static control flow and are preserved rather than filled.

`FUN_1000d460` returns the first accepted polygon ray in a leaf, not the closest
polygon in that leaf. `FUN_1000d640` selects the shortest successful child ray
but leaves the shared normal from the last successful child. The new primitive
preserves that distinction too. The reconstruction caps subdivision depth at64
to bound malformed extreme-float inputs; ordinary archive coordinates do not
reach that guard. It rejects invalid face indices and ignores faces with fewer
than three vertices instead of reproducing native invalid-memory access.

## Support height, steps and missing surfaces

`FUN_1000d6f0` first checks a node's XZ bounds. In a leaf it returns the first
containing polygon whose original normal has positive Y, solving its plane for
height through `FUN_10010550`. It does not choose the highest or closest
overlapping face inside that leaf. If a query lies in a node but no leaf face
contains it, the routine returns success with height0. It also returns success
with height0 when no child contains a query inside the parent bounds. Outside
the object's root it returns failure. A missing face leaves the shared face
normal unchanged.

`FUN_100105e0` scans registered objects newest first, considering only kinds0
and5. Type0 contributes the top of its world AABB when the query is inside its
inclusive XZ bounds (`FUN_1000d960`/`FUN_1000d9c0`). Kind1 boxes do not provide
height support through this selector. The selector chooses the highest returned
height strictly within1000 units of the reference Y. If none qualifies, it uses
the highest returned height strictly below the reference. If neither exists,
it returns0 and preserves the previously selected normal. A returned terrain
height0 is a real candidate for these comparisons. The height selector does
not apply the disabled flag test used by the ray scan.

`native_ground_sample` provides these rules with the caller's previous normal
as explicit state. Its `hit` is false when no height candidate was selected,
but its returned ground height remains0, matching the native float return.
The caller must use that native0 rather than replace it with a guessed flat
plane at mech clearance. Stair treads and risers now use their actual geometry;
the acceptance rule comes from `FUN_100196a0`, not a guessed step height.
After collision recheck and height sampling, a collision normal Y at least
`bitfloat(0x3f350482)` (0.7071000337600708) and clearance gap between
`bitfloat(0xc61c3fff)` (-9999.9990234375) and `bitfloat(0x4479ffff)`
(999.9999389648438), inclusive, clear the native contact counter and replace
the gap with-1. That forces the existing vertical snap branch. A separate
branch precedes this when native global `DAT_101842dc` is enabled, a mover
contact exists and normal Y is at least `bitfloat(0x3f5db22e)`
(0.8660000562667847). `native_ground_contact_kind` exposes these three outcomes;
the optional global is kept explicit rather than assigned an invented setting.
The NPC physics loop applied this from the start; the player's `Simulation::step`
did not until milestone 7 (2026-10-20). In `mech2 play` on AMY_SCN1 the player
spawns at the GPS height (y 6300), falls to the terrain, and the mover collision
against the up-facing terrain leaf (object `0x9000b`) held it 0.4 units above
ground + clearance with zero response velocity every update. Without step support
the vertical contact never grounded it, so it stayed on the airborne path, which
has no throttle drive, and the HUD correctly showed `0 kph`. The player now uses
`native_ground_sample` over the native obstacles (selected normal cleared) and the
step-support rule, as the NPC loop does. Scenes without native obstacles keep the
terrain collider. With an up-facing terrain polygon, the mover collision response
damps a fall before the vertical contact (a -20 units/tick synthetic fall reaches
contact at about -5, below the damage threshold).

### Landing damage and static collision checked against the original (2026-10-20)

Static re-reading of `FUN_100196a0` and `FUN_1000bd50` confirms that ordering:
- `FUN_1000bd50` runs the mover contact (`FUN_1000c190`), the type-6 endpoint sphere
  (`FUN_1000c5d0`), then one swept ray (`FUN_10010a90`) over every registered kind,
  terrain type 5 included. The ray length is extended by `(1 - |dy|) * radius +
  |dy| * clearance`. A hit sets the mover velocity (`+0xf4..+0xfc`) to the reflected
  direction times `-0.25 * |proposed velocity|` (`+0x100..+0x108`); a straight-down
  fall keeps a downward quarter of its speed.
- `FUN_100196a0` rechecks and doubles that response on a second hit, applies step
  support (gap := -1), then `local_70` (the post-response vertical velocity) feeds the
  landing sound/camera (`FUN_1001c3d0`, below -5.3846) and the leg damage
  `(v + 16.15384) * -1.5476197` to locations 8 and 7 (below -16.15384).

So a fall that the swept ray catches lands with at most a quarter of its speed (half
with a second hit), and fall damage needs an impact faster than about 64.6 units/tick
(32.3 with the doubled response) or a fall the ray misses. The port matches this; no
runtime capture of a damaging fall exists.

`FUN_1000bd50` is the whole static response. The prototype `BuildingCollider` AABB
push-out that `Simulation::step` applied afterwards (to type-7 objects and ground targets)
has no native counterpart and is removed from movement; the class still serves
projectile and ground-target damage. On AMY_SCN1 it had pushed the spawn
(80858, 6300, -83068) out of `S_1WCRNA.WTB` (type 7, x 78748..83706) to x = 78748 - 545.
Without it the mech falls onto `S_1PLTFR.WTB` (type 5, y 2833) and stands at y 3383
inside the structure. After 60 ticks the port's frame matches the original capture
`shot004` in compass heading, altitude tape (35..20), the ramp shape under the cockpit
and the view through the opening. The original frame also shows grey struts from the
lower corners and an overhead band. With the shim's display colors fixed
([ATI3DCIF reference](ati3dcif-reference.md)) they are Gouraud-shaded geometry drawn
through ATI3DCIF, not 2D cockpit art. They are the player's own REPR-4 cockpit model
(the window frames); see [cockpit-rendering-observations.md](cockpit-rendering-observations.md),
"Cockpit window frames".

The original has separate global scratch and cached selected-normal fields.
The helper accepts an optional mutable scratch-normal pointer to preserve this
distinction. Without it, scratch state initializes from the previous selected
normal. `FUN_100196a0` explicitly clears the selected normal before height
sampling, so its caller passes a zero previous normal, while preserving separate
scratch state from ray/point queries. No selected surface preserves the supplied
selected normal.

### The shared face normal (2026-10-25)

The scratch is one global, `DAT_1017f788..f790`, shared by every world query; the port's
is `native_shared_face_normal()`, which the player's and the NPCs' ground samples pass.
Its writers:
- `FUN_1000da80`, the box ray (types 0 and 1): an accepted hit stores the entry face's axis,
  +1 or -1 against the ray's direction on that axis (`0x1000dc05..0x1000dc73`);
- `FUN_10010d90`, the polygon ray (kinds 2 and 7, and every terrain leaf through
  `FUN_1000d460`): an accepted face stores its normal (`0x10010f01`);
- `FUN_1000d960`, the type-0 box height: (0, 1, 0) inside the box (`0x1000d99a`);
- `FUN_10010550`, the plane solve behind the terrain height (`FUN_1000d6f0`), the terrain
  point test (`FUN_1000d280`) and the polygon point test (`FUN_1000dd10`);
- `FUN_1000de20`, the kind-2 point test (`0x1000de9e`).

`FUN_100105e0` and `FUN_10010750` copy it to the selected normal (`DAT_1017f794`) for the
surface they choose, even when that surface wrote nothing. A terrain leaf without a
containing face is such a surface (height 0), so a mech standing there takes the normal of
whatever query ran last, and the slope term (`0x1001a2a5..0x1001a337`: gravity times the
heading projection times ticks / 65536, past `DAT_101808c4`) feeds it into the scalar speed.
A speed of a few 1e-7 is below the 0.0625 velocity floor, so the mech does not move, but
`FUN_1001a530` turns a mech only with a non-zero speed: AI mechs then turn in place under a
zero throttle.

On TAN_SCN1 the whole drop zone is such a leaf. Within each frame the player's ground query
comes first, then the player's reticle ray (`FUN_10042060`) hits the terrain ahead, then
lancemate 1's ground query takes that face. A `gnd` log of the original (`MW2_CIF_GROUND`)
shows the sequence (-0.007, 0.998, 0.055) from frame 0 and (-0.143, 0.973, -0.175) from 10.7 s,
when the player's turn brings a steeper face under the reticle; the lancemate's speed turns
non-zero five frames later and it turns in place from 270 to 41 degrees before it walks at
13.6 s. The port kept a scratch per NPC loop, zero at the start, and the lancemates stood until
their throttle came at 13 s. With the shared normal the port gives the lancemate the same
sequence of normals, update for update, and its route stays within 70 units of the original's
for 22 s; the autopilot's arrivals on Rogue Chariot moved from 3.5, 10.6 and 3.4 s off to within
0.8 s.

Two port-side changes came with it. `native_static_collision` tested each candidate against
the full swept ray and took any hit as the new best; the callbacks test the ray as earlier
hits shortened it (`FUN_1000b860` / `FUN_1000b700`), so a farther face is no hit and leaves no
normal. And the turret fire line (`FUN_100154a0` from `FUN_10023460`) is cast only when the
attempt reaches it; the port cast it every update, so the TAN dropship turrets' rays into their
own hull overwrote the shared normal each frame.

## Validation and limits

`tests/collision_test.cpp` exercises front/back polygon rays, a triangular
footprint that differs from its AABB, transformed XY projection, Euclidean
diagonal normals, a vertical stair riser, separate tread heights, an overlapping
first-face layer, native quadrant gaps, terrain holes, recursive subdivision,
type0/type1 support selection, cached normals and the strict1000-unit window.
Real-asset registration covers PROVWLD1.BWD and AMY_SCN1.BWD:99 supported
registrations comprising23 boxes,1 polygon mesh and75 terrain objects; no
type6 spheres occur in this bounded sample. Passing these checks establishes
the port's tested rules and asset compatibility, not an original executable
comparison.

Unimplemented boundaries include the type6 flag0x50 impulse/effects branch, malformed or degenerate geometry
behavior, active alternate-representation switching, full per-query global
scratch-normal side effects from callers that omit state, collision audio/animation and original-game traces.
The legacy `TerrainCollider` inspection/rendering ray API is separate; its
upward-oriented height geometry is not evidence for the native mover path.

## Evidence locations

Ignored raw export: `scratch/rea-terrain-contact-completion.json`,40 records,
SHA-256 `e42ff4c5ddb91d84dde5fb47452272e0443b38e7a8c8b699a5ee1cb16c232562`.
Native session closed after export. Successful retained selectors include:

| Query | Evidence ID |
| --- | --- |
| Dispatch table bytes0x1017f728/96 | `ev_3b9f85f989a859d60f8e636d0b94f04ace7e1cf223ef23ba1cdd8ccede895e7d` |
| Terrain wrapper bytes0x1000ddb0/112 | `ev_116e46b38795508d1429cbea3c0788d0151bbe5c160d559fe4283b795d9df233` |
| Polygon wrapper bytes0x1000df20/112 | `ev_351128b02e190830344a88b87fa4df711395e093f11da805134bb561076d920a` |
| Type4 callback bytes0x1000dcf0/48 | `ev_99e69179c78d66927cc47359bede950a4c33fe5dd5533083f873e49d5e22720f` |
| Polygon ray0x10010d90 | `ev_62cec849ac3c7088e3395cd0a2cb88904f6348c3a2adf874b0e3b8f90f9084dc` |
| Projection0x10010f40 | `ev_831d4d613d54af171c22f1842c83cb6f2d99e411513142aef77d44a13584f3c8` |
| Point containment0x10010ff0 | `ev_68ed4daff543ac0d3cf6aed1282510711aa60dad030d57434b91a6b71ff685fb` |
| Normal selection0x10028ed0 | `ev_44454fd6d284057c6c07fba28060f3df7d46ac63a0f19227018c59c9f310566f` |
| Normal constructor0x1002f470 | `ev_a375cc54f5b3b763a299d0b09b04b324da3d59512fabb05624446515ee3faf98` |
| Normal transformation0x100296e0 | `ev_047892c4bf4f824fdfd7dbca5bb30b17cec9fb8290697a362853d562283f4378` |
| Terrain root0x1000ccc0 | `ev_74e5a2c9fff6e5af5e310293ef9eaa9882566c6a1740cd0276ab92c925c0cfc6` |
| Subdivision0x1000cdb0 | `ev_3a5d78ce5b3afe90a1dac97c4eca207d497ee34b5f01f96187a4f25591286bec` |
| Terrain leaf ray0x1000d460 | `ev_21423de0ad0f8fd767b65a79ecfe86d4f8206e1c6bf332b0c401e5e622ce0fcd` |
| Child ray selection0x1000d640 | `ev_0f1f1f0ce279aa672cd5bd2bbd07b38beadb6d8b9c3ea4d7e74a97985b9c2233` |
| Terrain height0x1000d6f0 | `ev_ce0013a9229e83d70f8527d475e8e65594962d631e00c1746a4b3e3b7dd837e8` |
| Height selector0x100105e0 dossier | `ev_f2fa4c604fa49a3434e117bab7a9dcaacd7c6011c5d33a0e00f96eed9e520038` |
| Box height0x1000d960 | `ev_7d9a39c03e40f7047c203c32f2210b36db0be298e0a5644191e1a0af4536fdf0` |
| Box footprint/top0x1000d9c0 | `ev_bb3f5b84e4afac6f0f14af7de413bd6eb606dbca9d13f75bbf8a4eb5cfeccdca` |
| Generic sphere hint0x10010d10 | `ev_dbeafd1baba8777f4f256ed1357eff057aa1a0aa86ae6671b65014f9324ed546` |

The step acceptance caller is retained in the earlier ignored
`scratch/rea-movement-session.json`, query0x100196a0,
`ev_b03cc127fb39de53ed4ace18483afef2516dc9bffa759c41be520f7c03432842`.
Approximate normal normalization0x1002f560 is retained in
`scratch/rea-static-collision-continuation.json` and the existing physics ledger.
