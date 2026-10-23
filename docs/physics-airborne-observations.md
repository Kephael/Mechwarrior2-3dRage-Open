# Airborne motion and directional jump jets

Target: `extracted/MW2.DLL`, SHA-256
`c0509cefd31887301bd86ef8cca748211af224d9cce1a40cf87d2da6e942a739`.
REA 6.5.0, Ghidra 12.1.2, static analysis. Original-game runtime trajectories
have not been observed. This is a reconstruction of the pre-collision movement
phase, not a claim of complete jump or collision parity.

`native_airborne_motion` in `include/mech2/airborne.hpp` / `src/airborne.cpp`
accepts native world units/tick, native world units/tick squared, and whole
ticks at 181 ticks/second. It returns acceleration, updated velocity, and
displacement before terrain/collision resolution. The input heading is the
cached sine/cosine from the preceding yaw phase. The caller supplies the fuel
counter visible to this physics phase; this helper does not consume/recharge
fuel or impose controller/physics dispatch ordering.

## Observed branch order

`FUN_100196a0` assembly `0x10019782` through `0x100199ce` selects ordinary
ground response only when object `+0x78` is nonzero and the conjunction of held
jump byte `+0x1d` and positive mover counter `+0xc0` is false. The operational
state gate is absent from this initial branch. `native_uses_airborne_motion`
preserves this selection; callers continue using `native_ground_axis` for the
ordinary ground branch.

In the airborne branch, horizontal target accelerations start at zero and a
drag candidate is computed separately. Actual jet firing requires held byte
`+0x1d`, positive counter `+0xc0`, and mover state `+0xa0 == 2`
(`0x100199e3` through `0x10019a05`). This is separate from the initial branch
selection. Without actual firing, gravity applies, except supported motion
with `abs(vertical_velocity) < epsilon`, where both vertical velocity and
acceleration become zero. Here epsilon is float bits `0x33d6bf95`, about
`1e-7`.

During actual firing:

1. Base vertical acceleration is `jet_thrust - gravity`.
2. Strictly positive vertical velocity above epsilon adds damping
   `(gravity - jet_thrust) / damping_denominator * vertical_velocity * 3620`.
   Descending motion receives no such damping.
3. Nonzero rudder, meaning `abs(rudder) >= epsilon`, replaces vertical
   acceleration with zero below epsilon, or `-gravity` at/above epsilon. It
   supplies no directional horizontal thrust or drag in this branch.
4. With near-zero rudder, directional bytes are selected by strict priority:
   left `+0x1e`, right `+0x1f`, forward `+0x20`, backward `+0x21`.
   A selected direction applies the same vertical override as rudder and adds
   horizontal jet thrust and the computed drag candidate.
5. With near-zero rudder and no direction, the base/damped vertical thrust
   remains; the drag candidate is unused.

Thus free fall and undirected vertical jets retain horizontal momentum apart
from the final component deadband. Applying drag continuously would disagree
with the observed jumps into integration at `0x10019c3b`. Directional steering
can preserve an existing falling velocity while setting its acceleration to
zero; it does not immediately halt a fall. At zero heading, left accelerates
negative X, right positive X, forward positive Z, backward negative Z. For
other headings these vectors rotate using the cached heading sine/cosine.
Input names are independently documented by the native binding table at
`0x1008de6e` through `0x1008de71` in `docs/input-observations.md`.

## Recovered coefficients

MEK loader `FUN_1003efc0` sets mover `+0xec` to
`jump_jet_count / movement_rating * bit_cast<float>(0x3df27bb3)` (approximately
`0.1184`). Mover `+0x88` starts as MEK walk MP times float bits `0x42d2fd30`
(`105.4945068359375`), then initializer `FUN_10019460` divides that value by
the environment's native gravity divisor. This is the same coefficient used
by grounded movement; full forward scalar speed is this coefficient / 64.

The upward damping denominator is global `DAT_101808c0`, initialized to
100000.0 (`0x47c35000`). `FUN_1003bb70` replaces it with the integer value at
PLNT payload offset 32 (chunk offset 40) when that value is positive.
`PlanetEnvironment::horizon_distance` already exposes this field. Its use for
jet damping is observed regardless of the earlier horizon-oriented name. It is one global
for every mover: the player's step and `advance_native_npc_physics` both take it (the NPC
step had used the 100000 default until 2026-10-22, which let NPC jumps climb to 5000 units
on AMY where the original's stop near 1100; see gameplay-comparison.md).

The drag candidate is a fitted curve, with
`s = max(abs(vx),abs(vz)) + min(abs(vx),abs(vz))*0.25`,
`m = speed_coefficient * 0.0390625`, and `t = jet_thrust`:

```
q = (t / m * -0.33333334f + t) / (m*m - m*0.75)
l = (t - m*m*q) / m
drag_x = -(l + s*q) * s * (vx / s)
drag_z = -(l + s*q) * s * (vz / s)
```

The candidate is zero unless `s`, `m`, and `t` each exceed epsilon. The native
code has no further singularity guard when `m == 0.75`; this reconstruction
does not invent one. At standard gravity, positive integer walk MP gives
`m` approximately `walk_mp * 4.12`, above that point. Other environment values
must be assessed separately. The fitted curve can produce unexpected low-speed
signs; it is preserved rather than replaced with assumed physical drag.

Position uses `old_velocity*ticks + acceleration*ticks*ticks/2`; velocity
uses `old_velocity + acceleration*ticks`. If either resulting horizontal
component has magnitude strictly below `0.0625`, both that component and its
displacement are zeroed. Equality survives. Vertical integration has no such
component deadband. The helper uses double intermediate arithmetic for the
x87-derived horizontal curve and float state outputs; bit-identical x87
extended precision is not established. Nonpositive elapsed time returns
unchanged velocity and no motion as an adapter boundary rule.

## Evidence and validation

Retained ignored bundle `scratch/rea-movement-session.json`, SHA-256
`5192af18f31ec199f0f90bb4d6ad9a7d73210bfcaecb4abfa94750ec76607faa`:

| Finding | Evidence ID |
| --- | --- |
| Physics `0x100196a0` pseudocode | `ev_b03cc127fb39de53ed4ace18483afef2516dc9bffa759c41be520f7c03432842` |
| Controller `0x1001a530` pseudocode | `ev_bd00d885efce12d838c384c13c9c8f0cf228b3450f34494c824fbfdedb12f9ab` |
| MEK loader `0x1003efc0` pseudocode | `ev_6fa37335f0ca913766c384aa81c31013229c7f006e97cdb2a9ed374f9c3d7703` |

Retained ignored bundle `scratch/rea-vertical-session.json` confirms exact
assembly in evidence
`ev_9c9ee293381ff55ea3f05f2eb23a68b66b6805291a906ce7619a3493aceb2433`
and default damping denominator bytes in
`ev_2bc03e3f95ccba55e6a7d3dda91b1de994a83099887773683ccf2fa613fca273`.
The branch-order conclusions above were checked directly against that retained
assembly, including separate drag storage and its directional-only additions.

New ignored bundle `scratch/rea-airborne-session.json`, five records, SHA-256
`6016c2c6c47a140364075eef89bc25038448d6c93b496b327ada984acd5351cf`:

| Query | Evidence ID |
| --- | --- |
| PLNT loader `0x1003bb70` | `ev_14bf0a29badaab74a004b6235c825c0809c3d859ddc40d2c1f46c61cd3508680` |
| Damping denominator xrefs `0x101808c0` | `ev_a11d9f70e5198d0e108d85d0684535e92f9bc89052bcbde8b1a0ecd66838d55a` |
| Exact physics constants `0x1017b368`, 28 bytes | `ev_123041e68cf29bc424beb2809a75f25730d9ab28bd25ef1fbc3b1ceda8889fb1` |
| MEK walk coefficient `0x1017c4c4`, 4 bytes | `ev_5abf9253252d1582ba3d6ef37063c49263892584567d1a0aedc067f49da7c86c` |
| Jet thrust coefficient `0x1017c4e8`, 4 bytes | `ev_924a77c620adac5898f6155e0eb0db952d7f739203440e2585a3621475c0141e` |

The owned native session was closed after export. Original bytes were unchanged.
`airborne_test` uses throwing checks that remain active in Release. Standalone
Debug, Release (`-O2 -DNDEBUG`), and ASan/UBSan builds pass with
`-std=c++20 -Wall -Wextra -Wpedantic` and no compiler warnings. Regressions
cover launch acceleration, rising damping and PLNT variation, falling thrust,
free-fall and vertical-only momentum, directional ordering and heading,
rudder diversion, exact thresholds, empty fuel/nonoperational gates, support,
horizontal deadbands, and zero elapsed time. Whole-project integration is
validated separately by the root agent. Native collision behavior, audiovisual
jet effects, and original-runtime comparisons remain outside this helper.

## Live integration

`Simulation` now selects this branch with the pre-controller fuel counter and
uses native-unit velocity at the boundary. Directional inputs preserve their
priority; the rudder is converted from modern normalized units to native
1024-scale units for the epsilon test. The existing PLNT horizon field supplies
the damping denominator. Grounded motion uses its separate response; free fall
and undirected jets now retain horizontal momentum, as the recovered branch
does. Native physics precedes the fuel/heat controller; previous response targets
are consumed before current input sets the next targets. See the phase evidence
in [physics-jump-integration-observations.md](physics-jump-integration-observations.md).

The thrust denominator is MEK movement rating (`+4`), not tonnage (`+0`). That
correction is covered by real Nova lift in `original_jump`. Landing/collision
proxies and missing-surface fallback remain as documented in the vertical
observations; this does not establish native collision or original-runtime parity.
