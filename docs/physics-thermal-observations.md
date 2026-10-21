# Mech thermal balance observations

Source: ATI edition `extracted/MW2.DLL`, SHA-256
`c0509cefd31887301bd86ef8cca748211af224d9cce1a40cf87d2da6e942a739`.
Addresses below are PE virtual addresses, image base `0x10000000`.
The executable text mapping is `file_offset = VA - 0x10000c00`.

## Evidence and coverage

The investigation first inspected shipped x86 instructions with GNU objdump
2.47. REA/Ghidra 12.1.2 subsequently corroborated the thermal core at
`0x10016360`, evidence
`ev_b666bd26181fee4bcb715b33f83fa910bae83408063925a442d18a9337fabd37`,
retained in ignored `scratch/rea-physics-session.json`. The MEK initializer
`0x1003efc0` is also covered by movement evidence
`ev_6fa37335f0ca913766c384aa81c31013229c7f006e97cdb2a9ed374f9c3d7703`
and assembly `ev_690ad8a21c36a4a93065aa2cdea098dd45f7341457ba8c49362878601e4f9160`
in ignored `scratch/rea-movement-session.json`.
Existing REA evidence provides the containing simulation and firing context:

- `evidence/rea-systems-session.json`,
  `ev_cbabf2a9e17ae479c6bbd9b6db5a322e0edfcb6b64ea781b7178bd812bf260db`:
  `SimMain`, `0x10009040`, calls class update dispatch functions.
- The same file,
  `ev_64e843ba600521d52fa71e208f560c9dc530a91649cd0b5f6422af8e4675b74e`:
  weapon dispatcher `FUN_10041510` (queried through interior selector
  `0x1004169b`), called immediately before the heat accumulator write below.

Raw objdump output is local-only `scratch/thermal-disassembly.txt`. It must not
be committed. Reproduction:

```sh
objdump -d -Mintel extracted/MW2.DLL > scratch/thermal-disassembly.txt
```

Byte-range hashes permit independent checking without retaining raw dumps.
End addresses in this table are exclusive.

| VA start | VA end | File offset | SHA-256 |
| --- | --- | --- | --- |
| `0x1003efc0` | `0x1003f7c7` | `0x3e3c0` | `99ef0f6895283b13cd412926a4a12fe7757695328e98ae02d8c7010a0b9b037e` |
| `0x10016360` | `0x1001668e` | `0x15760` | `87ef6b3d24218fbb81e1781a80fb4f1d5453674234e4821f23d86749053c1d37` |
| `0x100412d8` | `0x10041327` | `0x406d8` | `ef77b349d0fa21afb93920cb632fe71886c96947b5e6d234bf1a57ce681f93df` |
| `0x100196d1` | `0x100196ec` | `0x18ad1` | `7587db276aca79134779ec6cbf82edf4480515c540f24c6a0a916acf6d9d40a1` |

## Cooling initialization

`FUN_1003efc0`, instructions `0x1003f634..0x1003f72e`, initialize mech
`+0x9c` as the integer `.MEK` field at `+12` multiplied by a float coefficient.
This `.MEK` field is dissipation capacity; e.g. Timber Wolf Prime has 32, which
represents 16 double sinks. Dividing it by two before applying these coefficients
would halve the recovered cooling rate.

The player uses difficulty byte `config +5`; NPCs always use the normal branch.
The temperature global is `0x1017ee00` (loaded from `PLNT`/configuration).
The cold comparison is strictly `< -30`, the hot comparison strictly `> 50`.

| Difficulty byte | Cold (`< -30`) | Temperate (`-30..50`) | Hot (`> 50`) |
| --- | --- | --- | --- |
| 0 (easy) | `0x3b0c0000` = 0.00213623046875 | `0x3a8c0000` = 0.001068115234375 | same as temperate |
| 1 (normal), all NPCs | `0x3ac80000` = 0.00152587890625 | `0x3a480000` = 0.000762939453125 | `0x3a340000` = 0.0006866455078125 |
| 2 (hard) | `0x3a870000` = 0.00102996826171875 | `0x3a340000` = 0.0006866455078125 | `0x3a100000` = 0.00054931640625 |

Units are heat points per original simulation tick per capacity point. They are
not heat points per second. For normal temperate settings, 32 capacity removes
exactly 6.25 heat in 256 ticks. Cooling is computed during initialization; a
changing temperature effect during play is not established by this routine.

## Per-frame heat balance

`FUN_10016360`, instructions `0x100163c8..0x10016427`:

- `+0xa0 == 3` selects a cooling multiplier of 2; other power states use 1.
- `+0x98` is accumulated heat, `+0x94` is heat contributed this frame, and
  `+0x9c` is the initialized cooling per tick.
- Delta is `frame_heat - cooling_per_tick * multiplier * elapsed_ticks`;
  the result adds to accumulated heat and clamps at zero.
- Elapsed ticks come from `DAT_1017ef9c`.

`FUN_10040ff0`, instructions `0x10041307..0x10041321`, add catalog weapon
`+0x34` heat into the frame accumulator after successful firing. There is no
additional heat-unit conversion at that write. `FUN_100196a0` resets the frame
accumulator at `0x100196e2`. Other contributors include jump jet usage
(`0x1001aa13..0x1001aa55`), movement (`0x1001ae77..0x1001ae92`) and flamer
impacts; their complete formulas remain outside this helper.

Early returns skip heat processing for inactive/dead object flags and remote
network objects. With player heat tracking disabled (`config +4 == 0`), the
routine zeroes current and frame heat. These object/config gates belong in
simulation integration, rather than the arithmetic helper.

## Automatic shutdown and restart subset

The same `FUN_10016360` compares the heat to these exact floats:

- Strictly `> 65` is the critical warning region (`0x1001659b`).
- In the `80 < heat <= 100` branch, heat sets thermal flag `0x4` and saves the current tick in `+0x8c`
  on first entry (`0x10016526..0x1001654d`). This schedules a shutdown.
- If flag `0x4` is set and override flag `0x8` is clear, power state becomes 3
  when `now - saved_tick > 1086` (`0x10016440..0x1001646b`). The saved tick
  is rewritten when this happens.
- At `heat <= 65`, state 3 returns to state 0 when
  `now - saved_tick > 724`; thermal flag `0x4` is cleared
  (`0x100165ee..0x10016622`). Override cleanup is separate.
- Strictly `> 100` enters explosion/damage handling
  (`0x100164a8..0x10016525`), with different paths for an override and a
  non-overridden reactor. This invokes `FUN_10016220` / `FUN_10016690` and
  includes RNG; it is not a single deterministic shutdown threshold.

The binary therefore does not support immediate 30-point shutdown and 10-point
restart. `update_thermal_power` now reconstructs these automatic transitions,
including their order: pending shutdown is tested before classifying current
heat. Cooling below 65 while still active does not cancel a pending shutdown;
reaching the delay shuts down the reactor and starts a fresh restart delay.
The helper also models flag-8 suppression and cleanup below/equal 65.

**Announcements (player only, `FUN_10016360`).**
- **Shutdown due.** When the pending shutdown fires, `FUN_10030660(0xd)` says "Shutting
  down".
- **65 < heat <= 80.** With the frame's balance positive (`(int)fVar4 > 0`) and the latch
  DAT_10180350 clear, the latch is set, DAT_10071310 takes the tick, and
  `FUN_10030660(0)` says "Heat level critical".
- **80 < heat <= 100.** On first entry (flag 4 clear), flag `0x1000` latches
  `FUN_10030660(3)` "Shutdown sequence initiated" and `FUN_10031960(0xe9, 100)`.
- **heat <= 65, no shutdown pending.** The latch clears 724 (`0x2d4`) ticks after its
  warning, and flag `0x1000` clears.

**Above 100.** The heat branch never schedules a shutdown. A mech that jumps straight past
100 is therefore not shut down while it stays there. Instead, unless the player is immune
(MW2DIF.CFG +1, Invulnerability, DAT_1017f0a4 + 1), it is destroyed (`FUN_10016690`) once
4525 ticks have passed on the shared timer. With an override, `FUN_10016220` runs on
RNG(4000 / elapsed) < 3.

Port: `update_thermal_power` returns the announcements, and the simulation voices them.
`thermal_damage_decision` now drives `native_destroy_mech` / `native_heat_ammo_explosion`.
SimMain reads MW2DIF.CFG into DAT_1017f0a4 (0x100092e8), and `Simulation::set_difficulty_config`
takes its bytes: +0 unlimited ammo (the player's shots in FUN_10041510), +1 invulnerability
(damage, destruction, excess heat and the MASC malfunction), +2 area damage to mechs
(FUN_10043e30), +3 collision and falling damage, +4 heat tracking (off: the player's heat and
frame heat are zeroed and FUN_10016360 returns), +5 the cooling difficulty. `sim-main` reads
the file beside mw2prm.cfg, else the game directory's; MW2SND.CFG seeds the in-game volumes
and graphics options the same way (FUN_100628b0).

## Implementation and validation

`include/mech2/thermal.hpp` / `src/thermal.cpp` reconstruct cooling initialization,
frame heat balance and the automatic power-state subset above. `Simulation`
uses PLNT temperature (`DAT_1017ee00`), not the separate CLIM field, and applies
raw MEK dissipation capacity. Its modern seconds-to-ticks adapter retains
fractional time across frames at 181 ticks/second, corroborated by the movement
response initializer. Cooling uses the power state from the start of the frame,
then automatic transitions run. The HUD's 100-point heat scale is separate from
the 80-point warning boundary. Prototype firing still applies heat directly to
current state rather than reproducing every native class-dispatch phase.

`tests/thermal_test.cpp` verifies exact coefficient bits, strict temperature
boundaries, NPC difficulty behavior, capacity scaling, shutdown cooling, frame
heat and zero clamp. It also checks the exact 65/80/100 and 724/1086 boundaries,
sticky pending shutdown, override cleanup and tick wrap. Checks remain enabled
in Release. `physics_integration_test` verifies the live seconds/ticks bridge,
PLNT selection, difficulty and delayed shutdown/restart. Whole-project Debug
and ASan/UBSan suites pass 41/41, and the eight physics/chassis suites pass in
Release. LeakSanitizer was disabled for the sanitizer run; original-game runtime
comparison has not been performed.

Next: follow manual power commands and all startup states, wire override input,
and reconstruct the over-100 damage/RNG paths at `FUN_10016220` /
`FUN_10016690`, then compare recorded original-game frames.

Jump/controller integration now processes physics before control heat and
cooling, following the native dispatch order. Jump and movement heat are added
from `FUN_1001a530`; see [phase observations](physics-jump-integration-observations.md).
The public `fire_weapons` helper still applies immediate heat when called outside
a step, rather than representing a complete native class-dispatch replay.

## Environmental heat (`FUN_100445a0`)

With heat tracking on (config +4), the effects pass (`FUN_10043bc0`) runs `FUN_100445a0`
each update. Every object of class 0x10 in the world list (eleven campaign missions have
them; GREESCN1 has 23) heats each active mover (object flags 2 and 4 clear; in a network game
only the local player). With the object's sphere radius r (+0x40, `FUN_100294c0`), the mover
gets heat when `FUN_1002f390(mover - object)` is less than its collision radius (+0xe8) plus
2r. The heat goes into +0x94, the next update's incoming heat:
elapsed x (h - h x distance / range) / 4, with h = 2r / 65536.
Port: `Simulation::apply_environment_heat`, with the spheres from `native_object_bound_sphere`.

