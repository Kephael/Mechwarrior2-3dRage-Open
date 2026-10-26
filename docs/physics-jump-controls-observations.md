# Jump fuel and controller subset

Inspected 2026-10-18 using retained REA/Ghidra 12.1.2 evidence. Target:
`extracted/MW2.DLL`, SHA-256
`c0509cefd31887301bd86ef8cca748211af224d9cce1a40cf87d2da6e942a739`.
Analysis profile:
`17fae9135c0f647ce7271e2b74936949ebe245320c1606a223c86bce0b2b7bed`.
These are static reconstruction findings; the original executable was not run.

## Evidence and field interpretation

The complete retained pseudocode is in ignored
`scratch/rea-movement-session.json` (SHA-256
`5192af18f31ec199f0f90bb4d6ad9a7d73210bfcaecb4abfa94750ec76607faa`). Reused records:

| Address | Evidence ID | Supported findings |
| --- | --- | --- |
| `0x1003efc0` | `ev_6fa37335f0ca913766c384aa81c31013229c7f006e97cdb2a9ed374f9c3d7703` | MEK jet count, fuel sentinel/capacity, thrust coefficient initialization |
| `0x1001a530` | `ev_bd00d885efce12d838c384c13c9c8f0cf228b3450f34494c824fbfdedb12f9ab` | Input and power gates, consumption, recharge order, jump heat and yaw target |

Additional focused Ghidra evidence is retained in ignored
`scratch/rea-jump-controls-session.json` (SHA-256
`5412a5d16cd4cecf91f9fc07f777355148974174c723f2a3b27242fdb9ab43ed`):

| Address | Evidence ID | Supported finding |
| --- | --- | --- |
| `0x1001c2c0` | `ev_fb54d80e938bcb9e9a2cb8f0ec385f484c1b2a715dad40e455312049988ad28f` | Jet attachment effects and fuel-warning audio; no direct mover impulse |
| `0x100433f0` | `ev_98dfd44179a3cca6482fbc69413adc2cfe76a1029e26eb080208f369c976361b` | Wrapper dispatches effect type with attachment context |
| `0x1000fe80` | `ev_207a8da00575a85f174d1dab2d0025cbd515770139af88800c54c9069e313a2e` | Read-only position extraction from attachment fields `+0x60..+0x68` |
| `0x10043430` | `ev_94fba15cdac21aeed54c021e61f7f6e0cc004ac2c3e3248aa13be5b8d4318f0f` | Effect-slot pool, rendering-instance reset/copy and optional audio |

The mover is `param_1`/`local_d8`, not the world object to which its first
word points. Mover `+0xc0` is signed integer fuel; `+0xc4` is integer installed
jet count; `+0xec` is the float vertical jet acceleration coefficient;
`+0xa0` is native power state. As elsewhere in this untyped binary, pseudocode
casts float bit patterns to `int` when storing a float field. This must not
be reconstructed as a C++ numeric integer conversion.

`FUN_1003efc0` reads MEK header jump rating at byte offset 8 and movement rating at byte
offset 4. Positive jet count initializes fuel to `0x712` (1810), retains the
count, and computes `count / movement_rating * 0.1184` world units/tick². Zero count
initializes fuel to -2, count to 0 and coefficient to 0. A negative count
initializes fuel to -1, count to 0 and coefficient to 0. The semantic meaning
of the negative-MEK sentinel is unresolved; it is not treated as infinite fuel.
At the established 181 native ticks/second, a positive tank holds ten seconds
of fuel consumption, but consumption ordering affects the final update.

## Cheat jump pack (2026-10-25)

Before the fuel logic, `FUN_1001a530` (`0x1001a93a..0x1001a971`) checks a mech whose fuel
is -2 (no jets installed, or every jet destroyed): if its control record's byte `+0x44` is
set, the controller installs fuel `0x712`, three jets and a thrust coefficient of
`DAT_1017ede0 * 3.0` (`DAT_1017b3e0`), three native gravities. The player's control record
is `0x1008de50` (jump demand `+0x1d` is `0x1008de6d`), so the byte is `DAT_1008de94`, which
the LEMMY (`0x100359cf`) and FLYGIRL (`0x10035ae3`) cheats set to 1 and nothing clears. So
LEMMY's "& Jets" is literal: on RUSTSCN1 the disc's USERSTAR.BWD player (the TBR00STD
loadout, no jets) turns on its jets in the original but did nothing in the port.

## Airborne yaw under the autopilot

Outside the jump branch, an airborne mech (object `+0x80 & 4`, or object `+0x14` bit 0)
clears its yaw target `+0x38` only when the autopilot flag `+0xbc` is 0
(`0x1001aafb..0x1001ab05`). Under the autopilot the target keeps its last value: a player
standing on another mover's back after a jump keeps turning at the jump's last rate. On
RUSTSCN1, where the start puts the player on lancemate 2, the original's player turns at
-14 degrees/s for half a minute after a 1.5 s jump. The port cleared the target.

## Controller ordering

`FUN_1001a530` uses input byte `+0x1d` as held jump demand. For nonnegative
fuel, jump demand and power state 2 select the jump-controller branch. That
branch first subtracts elapsed integer ticks unless the local-player
`DAT_101808c8` bypass applies, then clamps fuel below 1 to zero. Only **remaining
positive fuel** permits thrust-side effects. A frame that exactly empties the
tank therefore produces neither jump heat nor a nonzero jump yaw target.
Holding jump with zero fuel continues selecting the jump branch and does not
recharge the tank. The local consumption bypass preserves fuel already held;
it does not restore an empty tank.

When demand is absent, or native power state is not 2, a nonnegative tank
recharges. If the tank is initially below 1810, the controller adds signed
integer `elapsed_ticks / 4`. Otherwise it assigns 1810. The addition is not
followed by a cap, so 1809 fuel and an inactive eight-tick update produce 1811;
the next inactive update caps that to 1810. The remainder of each division is
discarded per controller update. Four separate one-tick inactive frames refill
zero fuel, whereas one four-tick frame refills one. The reconstruction preserves
this frame-dependent behavior rather than accumulating fractional recharge.
The simulation's conversion of wall time to whole native ticks is separate.

With positive remaining fuel, incoming heat increases by:

```
elapsed_ticks * installed_jet_count * 0.005859375
```

This is an update accumulator, not a heat/second rate. The yaw target is
`input_float_at_+0x0c / 1024 * 90 * 2`, or 180 degrees/second times normalized
rudder. Jump yaw therefore differs from ordinary ground yaw and is zero in
the selected-but-empty branch. Other controller work, including scalar speed
and torso commands, continues after this branch. A later nonpowered cleanup
zeros command targets and clears the jump input byte.

## Reimplementation and validation

`include/mech2/jump_controls.hpp` and `src/jump_controls.cpp` expose initialization
and one integer-tick controller update. `commanded` distinguishes the selected
branch from `thrusting`, which reports the post-consumption positive-fuel gate.
Callers must use the distinction when choosing airborne/ground integration and
yaw targets. `vertical_acceleration` supplies the coefficient to the separate
vertical integrator. `incoming_heat` must reach the thermal accumulator exactly
once per update. Power state is supplied by the caller; the helper does not
change thermal power state.

Modern boundary choices are explicit: positive finite movement rating is required when
jets exist; negative intervals and nonfinite rudder are rejected; normalized
rudder is bounded to [-1, 1]. The HUD fuel adapter caps transient overshoot and
maps both negative sentinels to zero percent. Those validation and presentation
choices are not claims that the native executable performs these checks.

`tests/jump_controls_test.cpp` uses checks that remain enabled in Release. It
checks initialization, coefficient units, a numerical 181-tick burn, jump heat
and yaw, exact depletion, held-empty behavior, shutdown recharge, per-frame
integer truncation, delayed cap, local consumption bypass and invalid inputs.
Standalone C++20 compilation with `-Wall -Wextra -Wpedantic` passes without
warnings, including an optimized `-DNDEBUG` build. ASan/UBSan standalone checks
also pass with `ASAN_OPTIONS=detect_leaks=0`; the host's ptrace environment makes
LeakSanitizer terminate before reporting leaks, so this pass does not validate
leak detection. Full simulation validation is recorded by the integrating
milestone pass.

## Limits and next steps

This helper does not reconstruct all of `FUN_1001a530`. The native controller
returns early when mover byte `+0x10d & 2` is set; the caller must avoid updates
for disabled/deleted movers. It also has an explicit special input byte `+0x44`
that upgrades the -2 sentinel to fuel 1810/count 3/coefficient `gravity * 3`.
The meaning and input dispatch of this override are unresolved, so normal
configured equipment never invokes it here.

The thrust branch calls `FUN_1001c2c0` and clears world-object `+0x80` bits 0
and 2. `FUN_1001c2c0` uses mover `+0x80`/`+0x84` attachment handles to emit
effect type `0x19`, then plays audio ID `0xde` for the local player when fuel
crosses below 450 ticks, or positional audio `0xdf` otherwise. This path does
not directly write mover velocity or acceleration; the followed effect dispatcher
operates on effect slots and render instances. The world-object flag effects
still need integration with the mover's airborne state; this control helper
intentionally owns no world object.
Horizontal airborne drag, vertical integration, collision and landing damage
are separate physics work. Live original-game fuel, jump height, yaw and heat
comparisons remain outstanding; passing helper regressions establishes only
the reconstructed static subset.

## Integration order and correction

The denominator is the MEK **movement rating**, not tonnage. The retained loader
sets `iVar8 = *(int *)(local_dc + 2)` (the pointer is to 16-bit words) and later
divides by this value. Assembly `0x1003f63c` loads MEK `+4`, stores it as a float
at `0x1003f652`, and `0x1003f7af` divides by that same temporary after a `pushf`
changes its stack-relative offset. Nova's actual header has tonnage 50, movement
rating 6 and jump rating 5, giving acceleration `5 / 6 * 0.1184`, approximately
0.098666667. A tonnage denominator would prevent this ordinary chassis lifting
at standard gravity. Earlier vertical notes and the initial helper draft used
the wrong label; the helper, documentation and corpus regression now use MP.

`Simulation` runs physics before this controller, matching the class dispatch
order. Thus consuming the last fuel tick suppresses controller heat and its
nonzero yaw target, but does **not** erase thrust already produced by that
frame's physics. `jump_jets_firing` reports that physics predicate; the HUD
reports post-controller fuel. Active controller thrust also clears native
airborne flag 4 while leaving the independent ground-support state untouched.
On release, terrain sampling can set the airborne flag again.

`jump_sim_test` covers lift, release/landing, integer recharge, the last-tick
ordering, directional steering, free-fall momentum, shutdown/no-jet cases and
input/HUD wiring. `original_jump` checks actual Nova and Timber Wolf loadouts.
Jet effects/audio, disabled-object gates, the special equipment override and
original-runtime comparisons remain outside the ordinary active-player path.
