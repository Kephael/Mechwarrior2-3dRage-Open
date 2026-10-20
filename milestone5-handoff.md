# Milestone 5 handoff — corrected after original-binary audit

Status: reconstruction complete (see the end). The incoming “100% complete / authentic parity” handoff was not
supported by native evidence. Its local original is preserved at
`scratch/incoming-milestone5-handoff.md`.

The current source corrects catalog +0x28 gravity, +0x44 recycle, +0x48 shot
interval and +0x4c lifetime; world-unit/native-tick conversion; one correlated
spread draw; guidance acceleration/order; POFO mount geometry; and native leg
damage consequences. Player volleys are streamed instead of spawned instantly,
with per-projectile ammo/heat and the native final-round accounting quirk.
The 31 catalog entries are checked independently against the caller's DLL bytes.

See [combat observations](docs/combat-fidelity-observations.md) for routines,
formulas, exact query IDs, validation and remaining uncertainty. The compact
[evidence ledger](evidence/combat-ledger.json) pins the ignored raw REA export.

The player lock now follows `FUN_10041db0`, and bound NPCs use the native
attack state, fire cadence and weapon choice (combat observations, “Native lock”
and “NPC attack state”). MTBL orders, the AIT interpreter, all state handlers and the
state 3 maneuver machine with obstacle avoidance are reconstructed. See
[AI and mission observations](docs/ai-mission-observations.md); `original_native_ai`
runs them on `AMY_SCN1`.

Evasion, the MEK lancemate rating, designation, NPC POFO muzzles and order-driven
mission status are also reconstructed.

This continuation also connects lance reports and visible MTBL order/mission
results to the message queue. It verifies the records against the DLL, preserves
native queue allocation/timing quirks, and fixes negative-self world rays.
See [message observations](docs/cockpit-messages-observations.md).

This completion pass ports the remaining reconstructable items:
- Native player targeting: `FUN_1001a530` target bytes, `FUN_1001cfd0` cycling, the
  sensor/mask/range/power-down/affiliation gates (GPS `+0x1a`, GT `+0x14`, `AFFL`
  teams, `DAT_10180c30`), nearest-enemy, friendly, reticle pick and objective cycling.
  It also fixes two AI-validator gaps (alliance/objective filters, object hits).
- Firing geometry: aim node, `FUN_10042060` convergence interpolators, mount-to-aim
  direction, BTHG projectile pools (catalog `+0x00`/`+0x14`; the Flamer emits nothing),
  the 2r spawn step and emission age.
- Wreck variants (`FUN_100260a0`): destroyed movers keep their OBJL-located parts in
  variant-1 geometry. Type `0x0b` "scorch" is actually `FUN_10044470` debris, already
  ported in `native_effects`.

Validation: 65/65 tests pass in clean default and ASan/UBSan builds with zero warnings
(sanitizer run with `detect_leaks=0` in the sandbox). The controlled original-code
harness still passes 920 cases; it is not a full original-game combat replay. Reports,
logs and source hashes are in [evidence/validation-status.json](evidence/validation-status.json);
new query evidence is `scratch/rea-m5-targeting-firing-session.json` (ledger entry in
[evidence/combat-ledger.json](evidence/combat-ledger.json)).

Status: the Milestone 5 reconstruction is complete. Carried forward, as listed in
[MILESTONES.md](MILESTONES.md): gait-clock joint posing, the target MFD and HUD text slots
(milestone 6); voice and effect sound playback (milestone 7). The original-game combat comparison remains blocked by the absent
ATI3DCIF runtime, so no parity claim is made. Mission NPCs use the reconstructed native
interpreter; prototype fallback logic remains only for synthetic units without mission data.

The recovered M6/M7 camera, menu and sound ports are now integrated. The original
AMY mission runs through the replacement ATI shim; see [capture status](docs/original-capture.md).
This supersedes the earlier missing-library launch blocker without claiming combat parity.
