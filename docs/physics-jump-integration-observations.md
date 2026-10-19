# Physics, jump controller and heat update order

Target: ATI `MW2.DLL`, SHA-256
`c0509cefd31887301bd86ef8cca748211af224d9cce1a40cf87d2da6e942a739`.
This is static REA/Ghidra 12.1.2 evidence, not an original-game runtime trace.

## Native dispatch evidence

`SimMain` (`0x10009040`, retained systems evidence
`ev_cbabf2a9e17ae479c6bbd9b6db5a322e0edfcb6b64ea781b7178bd812bf260db`)
calls `FUN_10018bc0`, then the player callback `FUN_10018c40`, then
`FUN_10018c00` each simulation update. The two all-object dispatchers invoke
callbacks at world-object offsets `+0x2c` and `+0x30`, respectively.

The world loader `FUN_1003bb70` (retained gameplay evidence
`ev_14bf0a29badaab74a004b6235c825c0809c3d859ddc40d2c1f46c61cd3508680`)
copies class-table offsets `+0x0c` and `+0x10` into those callback slots.
Class-1 table row at `0x101806d0` contains `0x100196a0` and `0x1001a530` in
these positions. Therefore ordinary mech physics precedes its controller.

Additional evidence in ignored `scratch/rea-jump-integration-session.json`:

| Query | Evidence ID |
| --- | --- |
| Physics dispatcher `0x10018bc0` | `ev_f1d6c0f9abfc2cb0bfd49e050d4350bee407655624f876adff047d5236568708` |
| Controller dispatcher `0x10018c00` | `ev_ad270a6632539f7d374ca748c8373800af4a2e342aab07d8427b74568a235a1c` |
| Player callback dispatcher `0x10018c40` | `ev_8aeace5ac757b111ac865cf23024cbddaff57520c04fa6d63d8b18304d1b4125` |
| Class-table bytes from `0x101806c0`, 80 bytes | `ev_391af16cdd5d8e3a20d784547b27aef0ce45703f8f25796a36e0fd47223dd3ab` |

The retained native queries were exported and the owned session closed. The
physics ledger records the export hash; raw decompiler output stays ignored.

## Reconstructed frame

`Simulation::step` now follows the relevant sequence:

1. Advance response states toward the previous controller targets.
2. Integrate ground or airborne motion, using fuel visible before this frame's
   burn and heading cached before yaw integration.
3. Resolve the existing building proxy, terrain support, landing and slope.
4. Run jump fuel/control rules, set the next response targets, fire weapons,
   accumulate jump/movement heat, cool and evaluate automatic power transitions.

This corrects the earlier reconstruction's same-frame target consumption and
cooling-before-control order. Tests explicitly exercise the throttle-to-speed
latency and yaw/torso response phases. Movement heat from `FUN_1001a530` is
`native_throttle_delta * cooling_per_tick * 6.4`, per controller update; it is
not multiplied by elapsed ticks. The modern signed-throttle adapter uses the
absolute magnitude for this native positive-throttle quantity.

On a frame that empties a tank, physics can still generate thrust from its
pre-burn positive counter. The controller then reports zero fuel and no jump
heat/nonzero yaw target. With fuel remaining, the controller clears native
airborne flag 4 without changing the independent ground-support field. These
distinctions are covered by `jump_sim_test`.

## Runtime access and limits

`sim --jumpjets` and `play --jumpjets` hold vertical jets in the harness.
Interactive play adds J for vertical jets and U/O/I/K for left/right/forward/
backward jets; these are prototype key choices, not the complete original map.
`InputDispatcher` preserves the four directional action booleans for future
full input-map integration. HUD fuel reports the live native counter.

The ordinary configured, active local-player path is integrated. Special debug
equipment overrides, jet/landing effects and sounds, disabled/remote mover
gates, full gait/leg-torso centering, native collisions and full startup/override
power states remain incomplete. The modern seconds-to-ticks bridge and keyboard
rate adapters remain explicit reconstruction choices. No original-game runtime
parity is claimed, and milestone 4 stays open.
