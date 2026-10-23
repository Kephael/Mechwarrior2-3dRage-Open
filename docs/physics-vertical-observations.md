# Native vertical movement, terrain contact and landing

Target: `extracted/MW2.DLL`, SHA-256
`c0509cefd31887301bd86ef8cca748211af224d9cce1a40cf87d2da6e942a739`.
Ghidra 12.1.2 / REA 6.5.0 static analysis. These findings describe observed
instructions and their reconstruction; no original-game runtime comparison has
been performed.

## Implemented subset and units

`include/mech2/vertical.hpp` and `src/vertical.cpp` reconstruct bounded parts of
`FUN_100196a0`. Inputs use native world coordinate units and whole native ticks,
at 181 ticks/second. Velocity is world units/tick, acceleration world
units/tick squared, displacement world units. The existing simulation's
world-units/second velocity must be divided by 181 at this boundary. The native
gravity conversion from PLNT is `gravity_multiplier * 0.0296`; it is not 9.8 in
these units.

`native_vertical_axis` integrates a supplied acceleration:

```
velocity_change = acceleration * elapsed_ticks
displacement = (old_velocity + velocity_change / 2) * elapsed_ticks
new_velocity = old_velocity + velocity_change
```

In the ordinary non-jumping branch the acceleration starts at negative native
gravity. When the previous object ground-contact field `+0x78` is nonzero and
`abs(old_vertical_velocity) < 1e-7`, the native code zeroes vertical velocity
and acceleration. This support selection belongs to the caller. The helper
also supports externally supplied thrust, but that does not establish a
complete jump simulation.

## Ground contact is not unconditional height clamping

After position integration, collision resolution and terrain sampling, native
code computes `gap = (proposed_y - mover_clearance) - terrain_height`.
MGDF payload word 0 becomes mover `+0xcc` and supplies this model clearance.
Object `+0x78` is reset before the following tests:

| Condition | Native result |
| --- | --- |
| `gap > clearance` | Clear object flag 1 and set airborne flag 4; ground-contact field remains zero. |
| `gap <= clearance` | Clear airborne flag 4. This alone does not imply ground support. |
| Also `gap < bit_cast<float>(0x33d6bf95)` (approximately `1e-7`) | Set ground-contact field to 1. |
| Also `gap < 0` | Run landing effects/damage tests, zero vertical velocity and restore `y = terrain_height + clearance`. |

`native_ground_contact` returns these distinct flags and preserves position and
velocity at exact nonpenetrating contact. Its `landed` field identifies entry
to the negative-gap snap branch; it is not an independently recovered
transition event. Positive sub-epsilon gaps can set ground support without
snapping. Zero clearance makes the airborne threshold and support threshold
interact differently: any positive gap is airborne, even below the epsilon.

This is the terrain branch after native collisions. It does not implement
swept collision handling, stair climbing or collision-driven velocity changes.

## Landing damage

Assembly `0x1001a235` through `0x1001a283` proves a strict impact-speed threshold
and two calls to damage dispatcher `FUN_100175d0`, first native location 8 then
location 7. The amount passed independently to each location is:

```
if native_vertical_velocity < -16.153839111328125:
    damage_per_leg = (native_vertical_velocity + 16.153839111328125)
                     * -1.5476197004318237
```

Exact float bit patterns are `0x41813b10` and `0xbfc61867`. A velocity of
`-20` native world units/tick requests approximately `5.952381` damage at each
location. Upward velocity does not cause fall damage. Damage is evaluated
before the impact velocity is reset. A separate lower impact-effect threshold
has bit pattern `0xc0ac4ec0` (`-5.384613037109375`) and invokes
`FUN_1001c3d0`; that routine requests sound/camera effects rather than armor
damage and is not reconstructed here.

The caller gates fall damage on byte `*(DAT_1017f0a4 + 3) != 0`.
`native_landing_damage` and `native_ground_contact` expose this gate explicitly.
`FUN_100175d0` additionally enforces player invulnerability, simulation-start
and multiplayer-authority gates; the helper reports the requested amount,
not proof that the original would apply it under every global state. Native
location numbering is 1-based and must be mapped deliberately to this
project's armor-zone enum, whose rear armor slots change its numeric layout.
`FUN_100175d0` indexes the runtime zone array as
`base + (native_location - 1) * 40`. `FUN_1003efc0` copies all 320 bytes of
the eight MEK records starting at file offset 24 into that array without
reordering. Native location 7 is therefore MEK zone 6 (left leg), and native
location 8 is MEK zone 7 (right leg). The modern mapping is
`ArmorZone::LeftLeg` (9) and `ArmorZone::RightLeg` (10), respectively.

## End-of-step slope adjustment

`FUN_10010550` reads the chosen face normal fields at `+0x14/+0x18/+0x1c`
while solving its plane height. `FUN_100105e0` copies those values into
globals `0x1017f794/798/79c` for its selected surface. In `FUN_100196a0`,
after landing handling, the scalar movement speed at mover `+0x2c` receives:

```
projection = cached_heading_sine * selected_face_normal_x
             + cached_heading_cosine * selected_face_normal_z
if grounded and abs(projection) > DAT_101808c4:
    scalar_native_speed += native_gravity * projection * elapsed_ticks / 65536
```

`DAT_101808c4` starts at 0.125 and `FUN_1003bb70` replaces it with PLNT payload +44 as
16.16 when that value is positive: 1.0 on YELL, 0.6 on AMY, 0.3 on the Proving Grounds
(`PlanetEnvironment::slope_threshold`, passed to both the player's and the NPCs' step
since 2026-10-22; the fixed 0.125 had let a lance mate standing on a 37-degree face creep).

The native code additionally ignores a surface with both horizontal normal
components below `1e-7`. `native_terrain_slope_speed_adjustment` preserves these
tests. It returns a scalar speed delta for the next update, not a projection
of the velocity vector onto a slope, a position change, or an immediate force
on horizontal velocity. Assembly confirms the small `1/65536` factor; do not
silently replace it with a larger physical-model correction. The face normals
are **unit floats**, not 16.16 integers requiring an extra 65536 factor:
`FUN_1003fce0` stores negated WTB double components as floats in those face
fields, then calls finalizer `FUN_100294f0`, which invokes `FUN_10028ed0`.
That routine recomputes those same fields using `FUN_1002f470`, which divides
each cross-product component by the vector length before storing float
components. `TerrainCollider` similarly derives unit normals from transformed
mesh vertices, so no extra scale belongs at the helper boundary. Equality of
winding choices, transformed normals and quantization has not been established;
formula fidelity does not establish complete terrain movement parity.

## Jump observations and remaining work

Retained control and MEK loader evidence supports these next investigation
targets, now integrated for the ordinary active-player path in
[jump controls](physics-jump-controls-observations.md) and
[airborne motion](physics-airborne-observations.md):

- Mover `+0xc0` is a signed fuel-like tick counter: initialized to 1810
  (`0x712`, ten seconds at 181 Hz) for positive jump-jet count; negative
  sentinels represent other configurations. MEK loader sets `+0xc4` to jump-jet
  count and `+0xec` to `jump_jets / movement_rating * 0.1184`.
- Held input byte `+0x1d`, state 2 and a positive counter select thrust.
  Controller consumption subtracts elapsed ticks, clamps negative fuel to zero,
  and has a player-only global bypass. The unheld branch adds integer
  `elapsed_ticks / 4`; it can overshoot 1810 for one update before the next
  clamp. Replacing this with continuous recharge would change frame-dependent
  behavior.
- Physics includes upward velocity damping, horizontal airborne drag,
  directional jet controls, yaw targets while jets are held, and collision
  branches. The ordinary branch ordering is now reconstructed; special equipment,
  inactive/remote-object gates and native collision branches remain separate.
- Landing audiovisual effects, native collision resolution, jump heat, damage
  authority, terrain normal equivalence and original-runtime traces remain
  outstanding. This subset does not complete milestone 4.

## Evidence and validation

Original movement bundle: ignored `scratch/rea-movement-session.json`, SHA-256
`5192af18f31ec199f0f90bb4d6ad9a7d73210bfcaecb4abfa94750ec76607faa`.
Additional local evidence: ignored `scratch/rea-vertical-session.json`, 12
records, SHA-256
`6a7ba969b0bab4b34dcabc2fc2dbf2d58d8233e146c3e93fbb1b6eb0180750bf`.
Normal-scale follow-up: ignored `scratch/rea-vertical-normals-session.json`,
9 records, SHA-256
`d31bb2f0973eb3f8f724873a0f89dbf8e10dcf44d4a93830bd85b26995185e01`.
Both owned native sessions were closed after export. Raw dumps are not committed.

| Query | REA evidence ID |
| --- | --- |
| Mover physics `0x100196a0` pseudocode, retained movement bundle | `ev_b03cc127fb39de53ed4ace18483afef2516dc9bffa759c41be520f7c03432842` |
| Mover control `0x1001a530` pseudocode, retained movement bundle | `ev_bd00d885efce12d838c384c13c9c8f0cf228b3450f34494c824fbfdedb12f9ab` |
| MEK loader `0x1003efc0` pseudocode, retained movement bundle | `ev_6fa37335f0ca913766c384aa81c31013229c7f006e97cdb2a9ed374f9c3d7703` |
| Mover physics `0x100196a0` assembly | `ev_9c9ee293381ff55ea3f05f2eb23a68b66b6805291a906ce7619a3493aceb2433` |
| Landing constants `0x1017b3b8`, 8 bytes | `ev_66008253e7efbbde63bc80c224aae83fe47570c5f68ed024d8d95ec5a5cdfc29` |
| Slope deadband `0x101808c4` via read from `0x101808c0`, 8 bytes | `ev_2bc03e3f95ccba55e6a7d3dda91b1de994a83099887773683ccf2fa613fca273` |
| Slope multiplier `0x1017b3c0`, 4 bytes | `ev_eff4bab5cd8ffcac7aa3a71ea7fa723ffc9295f9c28c7e851045c1cf878e1737` |
| Damage dispatcher `0x100175d0` | `ev_3b7493a9f23b0fc9589eaf12b55fd13d143105305fb561c153576d0a7fa6ec62` |
| Landing effects `0x1001c3d0` | `ev_3763c9caa22a37ceefc09fdc42e9cdf21feb4b080b90bb88b6c14a524acf41c1` |
| Terrain height selector `0x100105e0` | `ev_1cadd6a87180b461be132fe614ec498be4efb657a479f12779f33e867e84a63d` |
| Plane height and normal reader `0x10010550` | `ev_152ebdde487c597ef55d9ce53a4d2293b42d5a1ec75bfc79699075c5f13ff2f7` |
| Geometry loader `0x1003fce0`, normal follow-up | `ev_88cbfb26f77c58658aca2d023ee49eafc73d410f082965c8fa482de9b459642e` |
| Geometry finalizer `0x100294f0`, normal follow-up | `ev_a04b01ba5f6fc8637a4d3be74331486ea51e9b2f45187aacf42fc19d4dbb1ed6` |
| Face normal constructor `0x10028ed0`, normal follow-up | `ev_44454fd6d284057c6c07fba28060f3df7d46ac63a0f19227018c59c9f310566f` |
| Cross-product normalization `0x1002f470`, normal follow-up | `ev_a375cc54f5b3b763a299d0b09b04b324da3d59512fabb05624446515ee3faf98` |

Standalone `g++ -std=c++20 -Wall -Wextra -Wpedantic -Iinclude src/vertical.cpp
tests/vertical_test.cpp -o scratch/vertical_test` and the resulting executable
pass without warnings. Release (`-DNDEBUG -O2`) and ASan/UBSan
(`-fsanitize=address,undefined`, `ASAN_OPTIONS=detect_leaks=0`) also pass.
Tests use throwing checks that remain active in Release and cover quadratic
fall/rise, zero time, impact threshold boundaries, disabled damage, positive
gap/support separation, clearance snapping and slope sign/deadband. These are
formula regressions against recovered static evidence; whole-project
integration and original runtime parity are separate validation steps.

## Simulation integration

`Simulation` converts its public world/second vertical velocity at the helper
boundary, applies native gravity with the support gate, and preserves positive
height gaps until contact. It starts the model origin at MGDF clearance. Landing
maps native locations 8/7 to modern right/left leg armor, applies the requested
damage once, and respects an explicit falling-damage toggle. The default toggle
is a reconstruction setting; original configuration defaults are not established.
The supported-ground scalar slope correction is applied after contact using
unit normals and heading cached before this frame's yaw change.

The current terrain sampler/collision proxies and a flat Y=0 plane when no
terrain sample exists remain reconstruction choices; native missing-surface
behavior is not established. Horizontal airborne motion and directional jet
drag now use the recovered airborne branch, and jump input is enabled for
configured equipment. See the linked jump/airborne observations for that subset.
`physics_integration_test` adds safe and damaging falls, half gravity, exact leg
mapping, damage gating, support/airborne flags and slope feedback. Whole-project
validation is recorded in `evidence/validation-status.json`; original-game
runtime parity is still untested.
