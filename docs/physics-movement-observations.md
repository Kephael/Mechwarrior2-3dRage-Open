# Ground movement and control response

Inspected 2026-10-18 with REA/Ghidra 12.1.2, default analysis profile
`17fae9135c0f647ce7271e2b74936949ebe245320c1606a223c86bce0b2b7bed`.
Target: `extracted/MW2.DLL`, SHA-256
`c0509cefd31887301bd86ef8cca748211af224d9cce1a40cf87d2da6e942a739`.
This is static binary evidence; the original game has not been executed for comparison.

## Reconstructed subset

`include/mech2/movement.hpp` and `src/movement.cpp` implement the scalar response,
grounded horizontal velocity integration, and ordinary grounded yaw command.
`tests/movement_test.cpp` checks numerical examples, direction changes, overshoot,
the velocity deadband, long steps and invalid inputs. The executable's float state
is often misrepresented as `int`/`uint` in the untyped decompilation; float bit
comparisons must not be interpreted as numeric integer conversions.

### Time and scalar response

`FUN_1003a240` (`0x1003a240`) stores a duration as `seconds * 181.0` native ticks.

**The clock itself runs at 181.998 Hz.** `FUN_10008740` (mission start) calls `AIL_startup`,
`AIL_register_timer(LAB_1003b84c)`, `AIL_set_timer_divisor(timer, 0x199c)` and `AIL_start_timer`
(imports at `0x1019c5e4`, `0x1019c5a0`, `0x1019c5e0`, `0x1019c5a8`). The callback increments
`DAT_1018de88`/`DAT_1018de8c` (`0x1003b84c`), which `FUN_1003b8e3` reads for `FUN_10008810`'s
`DAT_1017ef94` and elapsed `DAT_1017ef9c`. A divisor of 6556 on the 1193180 Hz PIT clock is
181.998 ticks a real second, and the shim's frame timestamps (GetTickCount) against the probe's
ticks measure 182.00 over 300 s and 1500 s runs. So the game's seconds (181 ticks, as here, in
the order timers and the HUD clock) are 0.55% shorter than real ones: a 1500 s mission limit
expires after 1491.8 real seconds. The port's `Simulation::step` keeps game seconds; the viewer's
loops convert real time with `kRealToGameSeconds` (`kNativeTimerTicksPerSecond / 181`), so the
interactive game keeps the original's pace and the headless scripts' times are real seconds,
as the launcher's are for the original.
`FUN_1003a280` (`0x1003a280`) updates a four-word response state: last update tick,
target, current, response duration. For a positive duration and elapsed time:

```
gap = target - current
increment = elapsed_ticks * gap / duration_ticks
current = current + increment, clamped against crossing target
```

If `abs(gap) < 1e-7`, current snaps to target, in the state's own units: the scalar speed's
`+0x2c` holds world units a tick, so a stopping mover reaches exactly zero once its speed is
under 1e-7 units a tick. The port keeps speeds in units a second and applies that snap through
`speed_response` (2026-10-28); with the snap taken in units a second a parked mover crept on
about 2.6 s and, since `FUN_1001a530` turns a mover only while `+0x2c` is non-zero, kept
turning on its last rudder (`docs/gameplay-comparison.md`, "Trial 4, Temper Edge and Trial 1").
Each update uses the remaining gap;
this is a discrete approach toward the target, not a fixed acceleration. For a
20-unit target and 0.2-second response, two 0.05-second updates produce 5 then
8.75, not 5 then 10. Updates as long as the response snap to target.

`FUN_10019460` (`0x10019460`), confirmed with assembly, initializes these mover
states. Offsets here are relative to the mover, whose first word points to its
world object:

| Mover state base | Target/current offsets | Response duration | Use confirmed by consumers |
| --- | --- | --- | --- |
| `+0x04` | `+0x08` / `+0x0c` | 0.2 seconds player; 0.6 for nonplayer in the non-network branch | Torso azimuth |
| `+0x14` | `+0x18` / `+0x1c` | 0.2 seconds | Torso elevation |
| `+0x24` | `+0x28` / `+0x2c` | 0.2 seconds | Scalar movement speed |
| `+0x34` | `+0x38` / `+0x3c` | 0.3 seconds | Leg yaw rate |
| `+0x44` | `+0x48` / `+0x4c` | 0.2 seconds | Throttle state, initialized to 0.015625 |

`FUN_1001a530` (`0x1001a530`) can replace speed response duration with 90.5 native
ticks (0.5 seconds) when the object's movement flag `+0x80 & 2` applies and it is
neither jumping nor paused. That branch also handles MASC. The default 0.2-second
response is therefore not a claim about every gait or state.

### Ground velocity integration

The grounded, non-jumping branch of `FUN_100196a0` (`0x100196a0`) projects the
smoothed scalar speed onto the heading: X uses sine and Z uses cosine. Each
horizontal velocity component then follows:

```
acceleration = (target_velocity - velocity) / max(elapsed_ticks, 45)
displacement = (velocity + acceleration * elapsed_ticks / 2) * elapsed_ticks
velocity += acceleration * elapsed_ticks
```

After integration, an axis whose absolute velocity is below `0.0625` has both
velocity and displacement zeroed. Current velocity is at mover `+0xf4/+0xfc`,
with the proposed velocity at `+0x100/+0x108`. `native_ground_axis` exposes the
same native units: world coordinate units per tick for velocity, world coordinate
units for displacement. It must not be passed metres-per-second values without a
separately justified conversion. The 45-tick velocity response is about 0.248619
seconds. The binary's vector integration is an additional stage after scalar
speed smoothing.

### Yaw and torso/leg relationships

`FUN_1001a530` computes the ordinary ground leg yaw target from the smoothed
scalar speed at mover `+0x2c`:

```
angle = min(native_speed * 6.516, 80 degrees)
yaw_target = cos(angle) * raw_rudder / 1024 * 90 degrees/second
```

The sine lookup helper `FUN_1002f090` is called with `angle + 90`, giving cosine.
The C++ helper uses `std::cos`; it does not duplicate the original table's
quantization, so bit-for-bit angular results are not claimed.
The upper cap is applied to the signed angle, not its absolute value. At rest,
full rudder commands 90 degrees/second for the player (`0x1001aab3`: the branch runs when
the speed is non-zero or, for the player, when the movement multiplier `+0xb0` exceeds
1e-7); an AI mover whose `+0x2c` is exactly zero takes a yaw target of 0 and cannot turn
standing. At the cap it commands about 15.6283.
This target passes through the 0.3-second response. `FUN_100196a0` integrates
heading as `current_yaw_rate * elapsed_ticks / 181` and wraps the angle.

Torso azimuth is an absolute relative target in the original control record,
clamped to the loaded mover `+0xe0` limit by `FUN_1001a530`, then smoothed by the
response at `+0x04`. `FUN_100196a0` applies its current value to the torso child
transform relative to the leg/world orientation. The reconstruction's current
`AnalogControlState::torso_yaw` is a rate input; converting that UI contract into
the original absolute control record requires explicit integration. The special
leg-to-torso centering branch in `FUN_1001a530` compensates torso target/current
when legs change heading and commands a fixed signed 55-degree/second leg yaw
until within one degree. This branch is documented but not implemented here.

## MGDF interpretation corrections and remaining uncertainties

The old `docs/gameplay-observations.md` labels were inferred from a loader that
only converts seven words into floats. Do not treat all of those labels as
verified movement semantics.

`FUN_1003de10` (`0x1003de10`) and world chunk dispatcher `FUN_1003bb70`
(`0x1003bb70`) map the MGDF payload to mover offsets:

| Payload | Mover | Loader observation / consumer evidence |
| --- | --- | --- |
| `+0` | `+0xcc` | Standing model/ground clearance: reset translates model up by this amount; physics tests `object.y - field - terrain_height` and restores `y = terrain_height + field`. Legacy source calls this `mass`; mass semantics have not been established. |
| `+4` | `+0xd0` | Aim-ray height offset: `FUN_100421a0` adds the player's value (via `DAT_1018299c`, set in `FUN_1001e3c0`) to every mover's aim origin. The legacy `max_forward_speed` name is wrong. |
| `+8` | `+0xd4` | Integer-to-float only; legacy `max_reverse_speed` label is unverified. |
| `+12` | `+0xd8` | Integer-to-float only; legacy `turn_rate` label is unverified. |
| `+16` | `+0xdc` | Integer-to-float only; legacy `torso_twist_rate` label is unverified. |
| `+20` | `+0xe0` | Integer multiplied by `1/65536`; torso azimuth limit consumed in controller. |
| `+24` | `+0xe8` | Integer-to-float collision radius consumed by `FUN_1000c5d0`. |

### Maximum speed and throttle normalization

The ordinary speed target in `FUN_1001a530` uses mover `+0x88`, not either raw
MGDF speed-labelled word. MEK loader `FUN_1003efc0` initializes this coefficient
as `walk_mp * 105.49451` (assembly at `0x1003f63c` through `0x1003f675`
confirms the load at MEK `+4`, float multiplication and store at mover `+0x88`).
`FUN_10019460` subsequently divides it by `DAT_1017ede4`.

`FUN_100081d0` sets that divisor to native gravity times `33.783783`.
`FUN_1003bb70` loads native gravity as PLNT's decoded 16.16 gravity multiplier
times `0.0296`. For the default gravity multiplier 1, the divisor is effectively
1 at float precision. This gravity dependency is an observed executable rule;
it should not be replaced by an assumed real-world movement model.

`FUN_10036440`'s discrete throttle-set commands use indices 0 through 9 and write
`index * 0.0017361111` into the input record at `0x1008de58`. Index 9 is full
throttle, `0.015625`. `FUN_1001a530` adds another `0.015625` neutral offset before
the throttle response; it subtracts the offset when forming speed target.
An undamaged mover's input multiplier at `+0xb0` is initialized to 1. Thus:

```
native_forward_max = (walk_mp * 105.49451)
                     / (planet_gravity_multiplier * 0.0296 * 33.783783)
                     * 0.015625
world_units_per_second = native_forward_max * 181
```

Reverse gait (`object +0x84 == 2`) multiplies speed target by `-0.5`.
`native_maximum_ground_speed` implements the undamaged, full-throttle forward
formula. For 5 MP at default gravity it yields about 8.241758 world units/tick;
8 MP yields about 13.186813 world units/tick, or 2386.813 world units/second.
The native-to-km/h factor `6.516` corresponds to `181 * 3.6 / 100` (100 world
units per metre); 8 MP gives about 85.9253 km/h. The same factor appears in the
controller's speed-dependent yaw calculation, which caps at 80 km/h.

Gait selection, damage multipliers beyond the default, MASC and environmental
state interactions remain to be integrated. Legacy raw MGDF movement labels and
the prototype's old `walk_mp * 5` speed conversion do not match this derivation.

Next work: finish gait/input-state normalization and compare recorded inputs
and outputs against the original. Vertical, slope and landing formulas are now
covered separately in [physics-vertical-observations.md](physics-vertical-observations.md);
jumping, airborne drag and native collisions remain incomplete.

## Evidence and validation ledger

Raw evidence is local and ignored: `scratch/rea-movement-session.json`, 83 records,
SHA-256 `5192af18f31ec199f0f90bb4d6ad9a7d73210bfcaecb4abfa94750ec76607faa`.
No raw decompiler output is part of the commit-ready files.

| Query | REA evidence ID |
| --- | --- |
| Response initializer `0x1003a240` pseudocode | `ev_5609fd544f86d04e8dfa71e3f357cea333d4381615f09b8a519146fc3e1c69dc` |
| Response update `0x1003a280` pseudocode | `ev_639991ee3e3f05a37cb5f0006245057ddb988183319f47ced2d3ea8983faba3c` |
| Mover reset `0x10019460` pseudocode | `ev_d36ee2e844216d9211e7f65f7ffea31133ddf6414550659d449591c3a2e7f83a` |
| Mover reset `0x10019460` assembly | `ev_e078d8f22703a89485e73b6c301901891ed448a32d1ed1a16c090750a7b4a8bc` |
| Mover physics `0x100196a0` pseudocode | `ev_b03cc127fb39de53ed4ace18483afef2516dc9bffa759c41be520f7c03432842` |
| Mover control `0x1001a530` pseudocode | `ev_bd00d885efce12d838c384c13c9c8f0cf228b3450f34494c824fbfdedb12f9ab` |
| MEK loader `0x1003efc0` pseudocode | `ev_6fa37335f0ca913766c384aa81c31013229c7f006e97cdb2a9ed374f9c3d7703` |
| MEK loader `0x1003efc0` assembly | `ev_690ad8a21c36a4a93065aa2cdea098dd45f7341457ba8c49362878601e4f9160` |
| Gravity divisor initializer `0x100081d0` (interior selector `0x10008210`) | `ev_1788bcab5c1507bb9cb57ce361a022c3c8f27d4655e67d4491a9777fed520e0f` |
| Discrete throttle setter `0x10036440` | `ev_a6a7406d12921ba37befe067bc1ca8d078f5dfa3c58d784439ab396cc7ef1981` |
| Sine lookup helper `0x1002f090` | `ev_b741006a933b9703838645232531324cda173ec9d0072ad221764320a90db239` |
| Original MGDF loader (retained gameplay bundle) | `ev_b21ec3951c8d293cf55436db7ad6d8a2ff67e3a7b3f4876508b5030613336d7c` |
| Original world dispatcher (retained gameplay bundle) | `ev_14bf0a29badaab74a004b6235c825c0809c3d859ddc40d2c1f46c61cd3508680` |

Standalone validation: `g++ -std=c++20 -Wall -Wextra -Wpedantic -Iinclude
src/movement.cpp tests/movement_test.cpp -o scratch/movement_test` and the
resulting executable pass without warnings. Checks throw on failure and stay
enabled in release builds. Whole-project and sanitizer integration is tracked
in the milestone/validation records.

Standalone ASan/UBSan validation also passes with `ASAN_OPTIONS=detect_leaks=0`;
this host's LeakSanitizer exits with a ptrace limitation when enabled. This does
not establish leak-check coverage or original-runtime parity.

## Simulation integration (2026-10-18)

`Simulation` now derives the ordinary forward coefficient from MEK and planet
gravity, maps signed prototype throttle to forward or half-speed reverse, and
uses the recovered throttle/speed, yaw and torso response stages. Its fractional
time adapter supplies whole 181 Hz ticks; state exposes scalar speed and
horizontal velocity in world units/second, converting to native units at the
ground-stage boundary. Position uses the recovered quadratic displacement, and
the ground projection uses heading from before this frame's yaw update, matching
the native cached sine/cosine ordering. HUD speed uses native speed times 6.516.

The prototype's signed-throttle/gait mapping is an adapter, not a complete native
gait-state machine. Keyboard torso rate controls are integrated into absolute
targets, then smoothed; 45-degree yaw and 30-degree pitch rates remain explicit
UI choices. Leg/torso centering, MASC/damage gait modifiers and lookup-table
quantization remain incomplete. Ground-clearance decoding and terrain-origin
offset are implemented. CLI/play now bind the selected model and MGDF through
MECH.MTB; see [chassis-observations.md](chassis-observations.md).

Debug and ASan/UBSan whole-project suites pass 41/41. The eight physics/chassis suites
pass in Release with checks enabled. `physics_integration_test` verifies the
combined native tick/response/position and HUD contracts using synthetic inputs.
The real-asset `mech2 sim ... PROVPLT1.BWD TBR00STD.MEK --ticks 60 --fire` smoke
test completes with finite movement/heat telemetry. This validates reconstruction
behavior and asset integration; no original-game runtime parity is claimed.

The jump integration also corrected response phase ordering: physics now consumes
previous controller targets before current controls set the next targets.
See [phase evidence](physics-jump-integration-observations.md). The earlier
same-frame integration examples remain standalone helper equations, not a claim
that fresh input bypasses controller latency in the combined simulation.

## Contact effects (`FUN_100196a0`, 0x10019eba..0x1001a186)

After a contact and the ground sample (`FUN_100105e0`), `FUN_100196a0` branches as follows.
`ebx` is "this mover is the player" (0x100196f7) and `DAT_10182988` the cockpit view.
`DAT_10071338` latches one collision sound per player contact; a player update without
contact clears it (0x1001a13f).

1. **Network game, a mover contact, normal.y <= 0.866 (0x10019eea).**
   - Send "CO" to that mover's slot (0x10019f3d).
   - For the player in the cockpit, the latch clear and speed |+0x100| above 3.0694:
     sound 0xf0 at ftol(min(speed, 23.02) x 0.2046), pan 0x40, priority 0x32.
   - Stop: the receiver works out the damage.
2. **Walkable contact.** normal.y above 0.707 and the clearance gap in [-10000, 1000) is
   step support (0x10019fe0) with no effects.
3. **Otherwise.**
   - For the player in the cockpit, with the latch clear and speed above 3.0694:
     - the sound is 0xf0 against a mover (in a network game also "CO", 0x1001a09c), 0xc8
       against an obstacle with descriptor +3 bit 2 (`flags & 0x200`), else 0xe5. That bit is
       the runtime one an intact GT object gets from `FUN_100252e0` (hierarchy record `+0x10`,
       written to the object's word `+2` by `FUN_10025620`); no stock OBJ sets it, so before
       2026-10-29 the port never played 0xc8 and never damaged a bumped GT;
     - its volume is min(speed / 23.02, 1) x 200;
     - then `FUN_1001c450` with the contact normal.
   - Damage always follows: `FUN_1000c8d0` (relative speed against the other mover) or
     `FUN_1000cb30` (own speed, the obstacle's descriptor), both scaled from 3.0694.

**Port.**
- `Simulation::contact_effects` runs this branch for the player after its ground sample.
  It runs for each NPC from the contact `advance_native_npc_physics` records
  (`NpcMechUnit::contact`), after the physics pass rather than inside it.
- Damage goes through `native_mover_collision_effects` / `native_static_collision_effects`
  and the native damage path. The obstacle effects (`FUN_10044350` damage, and the network
  removal of 0xbx objects with effect 0x0d) use the ground-target collider.

**Two port bugs fixed with this.**
- The player's mover contacts read a peer list only tests ever filled, so the player
  walked through NPC 'Mechs. They now use `npc_collision_peers()`.
- `set_mover_collision_peers` never set its manual flag.

**Self-destruct (0x1001a5e4).**
- In power state 2, control `+0x43` (SELF_DESTRUCT, CTRL+ALT+X) enters state 7 with
  `+0x8c` = now + 0x16a, plays voice 4 for the player, and clears the byte.
- Outside state 2 the byte stays set until the mover reaches state 2.
- State 7 is not state 2, so the control record is cleared each update (0x1001aea3).
- At the deadline case 7 runs `FUN_100178f0(mover, 0)` (0x1001b0cf).
- The player's path was missing: the command set the byte but nothing read it.

## Outside power state 2 (2026-10-24)

`FUN_1001a530` (`0x1001ae98`): when mover `+0xa0` is not 2, `FUN_1000bac0` runs and the
controller clears:
- the speed (`+0x28`), torso azimuth (`+0x08`), yaw (`+0x38`) and torso elevation (`+0x18`)
  targets, with `0x1001aeb1` and `0x1001aec1` for the torso pair;
- the throttle target `+0x48`, set to 1/64;
- the control record's throttle (`+0x08`) and bytes `+0x1d..+0x21`, `+0x25`, `+0x26`,
  `+0x2d..+0x30` and `+0x42`, setting `+0x24` (`0x1001aec4..0x1001aeef`). The rudder (`+0x0c`)
  and the torso aim (`+0x00`, `+0x04`) keep what the think wrote.

The kept rudder matters at power-up: the AI's state 2 derives the throttle from the rudder
already in the record (`FUN_10013580` runs before the steer), so a 'Mech that powers up already
steering hard walks off at the turning throttle. The port had cleared the whole record, and
Clan Wolf Trial 2's 'Mechs took one update of full throttle and started 45 to 85 units ahead of
the original's (2026-10-28).

`FUN_100196a0` keeps running the responses, so a 'Mech starting up or shut down turns its
torso back to the front in about 0.6 s (0.2 s for the player and for elevation). The port's
NPC path now does the same; before, a shut-down NPC kept the twist its search sweep had left.

## The torso pan written back to the control record (2026-10-24)

`FUN_1001a530` reads the player's torso azimuth target (`+0x08`) from the control record's pan
(`0x1008de54`, the INPUT.MAP `torso_pan` axis) and writes it back in two places
(`0x1001ade8`..`0x1001ae62`, `0x1001ac0d`..`0x1001ac2d`):
- A target past the twist limit (`+0xe0`) is clamped. The clamped value goes back to
  `0x1008de54`, and the pan's set byte `0x1008de6b` is raised (`0x1001ae5e`), so `FUN_10038aa0`
  resumes from the limit.
- When FEET_TO_TORSO's centring finishes (`|+0x0c| < 1`), it zeroes `+0x38`, `+0x3c`, the torso
  target and current, `DAT_1018482c` and `0x1008de54`, and raises the pan's reset byte
  `0x1008de6c` (`0x1001ac1b`). The torso stays at the centre.

The ramp is `FUN_1003a280` on `+0x04`: last tick `+0x04`, target `+0x08`, current `+0x0c`, and
duration `+0x10` (36.2 ticks for the player). `FUN_100196a0` runs it every update.

The port wrote neither back. After `m` it took the held pan again on the next update, and the
torso swung back to the limit within a second (the shim probe's `tw` cur/target/pan: the
original stays at 0). With a twist limit under 90 the pan also wound up past the limit, so
a later short opposite tap did nothing. `sim_test` covers both write-backs.

## The torso elevation target has no 30-degree clamp (2026-10-29)

`FUN_1001a530` copies the control record's torso tilt (`+0x00`, the INPUT.MAP `torso_tilt`
descriptor) to the elevation target `+0x18` at `0x1001ae74`, with no clamp of its own. Only the
poller bounds the tilt, to the descriptor's -60..60 degrees. The port clamped the target to
+-30 degrees, a prototype limit. Golden Spade showed the difference: Up held for 0.8 s tilted
the original's torso to 59.9 degrees (the shim's `el` 599, tenths) against the port's 30.0. The
port now clamps to -60..60; `sim_test` checks both limits.
