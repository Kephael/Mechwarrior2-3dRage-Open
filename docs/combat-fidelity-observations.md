# Combat reconstruction audit

This audit supersedes the earlier claim that Milestone 5 achieved complete
parity. It compares the reconstruction with the supplied ATI `extracted/MW2.DLL`,
SHA-256 `c0509cefd31887301bd86ef8cca748211af224d9cce1a40cf87d2da6e942a739`.
The evidence is static Ghidra analysis and original bytes. No original full-game
combat recording or projectile machine-code replay has been validated.

Compact provenance: `evidence/combat-ledger.json`. Complete untracked exports:
`scratch/rea-combat-audit-session.json` and, for the lock and NPC audits,
`scratch/rea-lock-audit-session.json` and `scratch/rea-npc-combat-session.json`. Evidence IDs below identify retained
records; original decompiler text is not committed.

## Catalog and unit corrections

The table at VA `0x1018e9b8`, raw file offset `0x81db8`, has 31 records of
88 bytes. Its 2728-byte read is
`ev_991a9fd6272340334cf96546eb27a1cf803965d973a447fa4ac89ae0d88df74d`.

| Offset | Observed use |
| --- | --- |
| +0x00 | Projectile pool kind, distinct from visual identifier |
| +0x04 | Visual identifier |
| +0x10 | Held-fire continuation gate; not gravity |
| +0x18 | Permits attaching the currently locked target |
| +0x1c | Number of separately scheduled projectiles |
| +0x20 | Ammunition trigger counts per bin/ton |
| +0x28 | Multiplier of initial downward planetary acceleration |
| +0x2c | Nominal speed in world units per native tick |
| +0x30 | Projectile damage |
| +0x34 | Heat added to shooter per emitted projectile |
| +0x38 | Heat delivered to victim; not recycle time |
| +0x3c, +0x40 | Range endpoints in world units |
| +0x44 | Weapon cooldown threshold in native ticks |
| +0x48 | Interval between projectiles in native ticks |
| +0x4c | Projectile lifetime in native ticks |
| +0x50 | Eight-byte weapon tag |

One meter is 100 world units; there are 181 native ticks per second, as
corroborated by the movement clock evidence. Simulation positions retain
original world units. Table speed 100 becomes 18100 world units/second.
The public catalog ranges remain truncated meters for existing display/AI
callers and require conversion at a simulation boundary.

Earlier documentation reversed cooldown and lifetime, treated +0x10 as gravity,
+0x28 as mandatory lock, and +0x48 as sustained beam duration. Those claims have
been removed. LRM20 has an 11-tick interval, 2534-tick cooldown and 905-tick
projectile lifetime in this binary. These are observed values, including where
they differ from familiar gameplay expectations. Streak has an initial gravity
flag; ordinary autocannons have zero at +0x28. No invented ballistic drop is
substituted.

## Player firing and mounts

`FUN_10040ff0`,
`ev_d20b9166d05e908974db91bbb4bea1a89d2a991175e3b0ca0f4e0b8b24005032`,
arms streaming state. The first shot waits +0x48 ticks. Each interval emits one
projectile and adds +0x34 heat. Large updates can emit multiple shots. The update
after the final shot starts cooldown, which uses +0x44. `NativeWeaponCycle`
reconstructs this transition and the player simulation now uses it. The catalog +0x24
shot sample plays once per volley: the flag at `0x100412ae` is armed only while +0x24
equals the catalog count and is cleared by the first round (`0x10041362`), so the second
pulse-laser round is silent (verified against the original with the trigger held).

`FUN_10041510`,
`ev_2924e6802fecdfbdf7afbaf4b96b1092301855156e7cc861709e3f882bf63453`,
consumes individual projectile rounds and sets initial acceleration to
`-table[+0x28] * planet_gravity * 0.0296` world units/tick².
`native_consume_weapon_round` updates actual native bins and aggregate rounds,
including the empty-bin handoff quirk. Public whole-trigger counts are a display
adapter. Heat is applied per shot rather than once per whole salvo. The last
available ammo round is a native quirk: it still emits a projectile but the
dispatcher returns zero, so its caller skips heat/sound and terminates the burst.

Assembly `ev_e90aea2a1de2487e5a6a7bd47860f1c9a523887f272f4a81e3186c203868acff`
shows float velocity stores at `0x10041704..0x10041729`. Untyped pseudocode
integer pointers do not imply integer truncation. Assembly
`ev_89ebe80802eaed27acec170cb6ae8d5df26a5dba356d41d0ff2dc7a34f14b384`
confirms float heat addition at `0x10041307..0x10041321`.

`FUN_100422a0`,
`ev_b776e67823a020f34a7740d8ed20367c9d93486d9c9d6393be94b63fe2379d1a`,
gets the selected mount object's position. Bound player models resolve actual
POFO joints, replacing invented per-zone offsets. Synthetic unbound simulations
use mover origin.

### Firing geometry and projectile age

Shots do not fly along the torso axis. `FUN_10042130` aims each projectile from the
mount at a convergence point: `FUN_100421a0` starts the aim ray at the aim node (object
`+0x44`, world position `+0x60..+0x68` through `FUN_1000fe80`) with direction `FUN_10042220`
((0,0,1) through the node yaw and torso elevation `+0x1c`, positive down), and `FUN_10042120`
cuts it at the
convergence distance `+0xa0`. The direction is approximate-normalized (`FUN_1002f560`).
`FUN_10042060` maintains that distance with two `FUN_1003a1e0` integer interpolators
that `FUN_10018de0` starts at 50000 units: `+0xa8` (20 s, 3620 ticks) and `+0x98`
(0.2 s, 36 ticks). It casts the aim ray 150000 units through `FUN_10010940`. `FUN_1000b670`
built the ray from its unit direction and length, so the sphere hints are exact, not scaled
by the approximate magnitude (`docs/physics-collision-observations.md`). A hit
object with flags `& 0x300` (mech part or GT) sets `+0xb0` to max(distance, 2000), and
`+0xa0` then eases toward it. Integer steps truncate toward zero, so a slow change can
stall while the tick is still stamped. `FUN_100196a0` runs this for the player every
physics update, and the hit object becomes `DAT_1018e95c`, the reticle pick used by
`FUN_1001db40` (cleared by `FUN_10016690` when that mech dies). `FUN_10041510` runs it
for other movers once per emitted shot.

**The aim node is the eye (2026-10-26).** `FUN_1003bb70` sets object `+0x44` to the mover's
own object when it reads the GP chunk (`0x1003c5dc`) and to the EYEO node when an EYEO chunk
follows (`0x1003c85d`, tag `0x1018e83c`); THNG is never stored there. Every 'Mech therefore
aims from its cockpit eye, the camera's node: a Summoner's EYEO is 428 above its hip, a Mad
Dog's 413, the Nova's 9 (and 265 forward). The port aimed from THNG `[0]`, the torso joint at
hip height. `FUN_1001d380` measures a 'Mech target from the shooter's position to the target's
(`+0x50..+0x58`), so the torso elevation points hip to hip, and from the eye the ray passes
over a distant target by the eye's height. On Plum Wine the original's mover 4 (a Summoner)
crossed the player about 210 above its centre and hit 4 of 49 laser shots at 30 to 40k; the
port's crossed it at the centre and hit 28 of 29. With the eye as the origin the port hits 5 of
29, and Mirror Cage's hits on the player match the original's eleven runs (medians 26.5
against 26 by 130 s, p = 0.89; 42.5 against 38 by 160 s, p = 0.56). A mover without EYEO
(turrets, vehicles) aims from its own object. The shim's shot line logs the original's
`+0xa0` (`conv=`) and the `+0x44` node (`eye=`).

`FUN_10041510` emits a projectile only when catalog `+0x14` is set (zero only for the
Flamer, which therefore never creates a projectile) and a free `BTHG` pool slot of
catalog kind `+0x00` exists. `FUN_1003bb70` reads `BTHG` records `{template object,
kind}`, at most `0xaf`; AMY_SCN1 provides 11/11/11/32/48/32/8/6 slots for kinds 0..7.
Ammunition and heat are spent even when no slot is free. `FUN_10042310` adds the
missile spread, then steps the projectile `2 * radius` forward along its direction
(`FUN_1000fef0`), using the template's first-mesh radius (`FUN_10028d20`). The new
projectile's age `+0x20` is the weapon record clock `+0x10` as it stands before the shot
(the previous update's remainder for the first shot of an update), and its remaining life
`+0x24` is the catalog lifetime minus that age.

The sim uses these routines whenever the scene has BTHG pools; synthetic scenes without
them keep the torso-axis adapter. The aim-ray origin also rises by `*DAT_1018299c`, which
cockpit setup `FUN_1001e3c0` points at the player's mover `+0xd0` (MGDF `+4`); every
mover's aim ray uses the player's value, and the sim reproduces that. The player's
muzzle and aim joints follow the per-joint TSK:3 gait clocks (see the gait runtime
observations). Each NPC model now binds its own runtime. Its muzzles, aim node (EYEO) and
part spheres follow its gait deltas instead of gait phase 0. Evidence: `scratch/rea-m5-targeting-firing-session.json`.

No mandatory Streak launch prohibition was found in these firing routines.
Guided entries receive a target only when the native lock flag is set; otherwise
they launch without guidance. The reconstruction no longer infers a launch
prohibition from the unrelated gravity field. Exact held-button/edge behavior
and all native firing modes remain outside the recovered cycle adapter.

## Spread and guidance

`FUN_10042310`,
`ev_4a17c938dedef6fe70f999758d231b1b24c916eec77dd6474546be6c25be32ee`,
uses one RNG(200)-100 draw per kind-3/4 projectile: [-100,99] world units.
Displacements on different axes are correlated. The code preserves that
algebra and shared RNG, replacing two independent meter offsets. No unsupported
velocity divergence angle is added.

`FUN_100427b0`,
`ev_e04d26c29add80346ffcc23a986dd1e01175271920f14dcab3a40ef2aa77a187`,
integrates using the previous acceleration. Then `FUN_10043090`,
`ev_fe8bc353ce1baa15e47ab734f49047755628a329986caf9f63bb542dfedc10a6`,
computes next acceleration as approximate-normalized target displacement minus
approximate-normalized old velocity. Converting to seconds multiplies by 181².
Both normalizations use native approximate length, not Euclidean length.

At approximate distance <=100 world units (1m), guidance sets bit 0x8000.
The next native collision update forces impact against the target object.
This is not a 100-meter switch to stronger steering. Finite guards avoid native undefined
zero-distance division.

The target is the projectile's `+0x30` index in category `+0x34`: a mover's world position
`+0x50..+0x58` (0x200), or a GT record's chunk centre through `FUN_10025970` (0x400). A
destroyed target (mover `+0x14 & 6`, GT record `+0x00 & 4`) zeroes the accelerations and the
category, so the missile flies on straight. With 0x8000 set, `FUN_100427b0` hits the target
without a ray at the projectile's old position: a mover's root node (`FUN_1000fe30`) or, for a
GT (`0x100429e6`), the record's chunk ray node (`FUN_10025950`), whose damage then follows the
ground-target path. The port had steered a missile locked on a GT toward
`tasks_.object_states()[GT index]`, an unrelated task object's state, and forced impact only on
mechs. Since 2026-10-27 it steers to the GT record's chunk centre, stops guiding at its
destruction and forces the impact on its obstacle. Bronze Anvil's LRM strikes on the staff
vehicles hit with 25 of each 40 missiles (`docs/gameplay-comparison.md`).

## Targeting, damage and AI boundaries

### Player targeting (`FUN_1001a530`, `FUN_1001cfd0`, `FUN_1001d380`)

Mover object `+0xdc` holds the target: low byte index, `0x100` navpoint, `0x200` mech,
`0x400` object, `0x1000` none. In power state 2, `FUN_1001a530` consumes the player's
control bytes in order: `+0x30..+0x32` navpoint next/previous/reset
(`FUN_1001dd90`, filter 1), `+0x33..+0x35` target next/previous/reset (`FUN_1001cfd0`
with step 1/-1/0, filter 8), `+0x38` nearest enemy (`FUN_1001de30`), `+0x37` friendly
(`FUN_1001ddf0`, filter `0x20008`), `+0x39` target-last-shot (cleared, no effect),
`+0x3b` NEXT_OBJECTIVE (filter `0x10008`), debug gamething/gamepiece cycles (filters 4
and 2), `+0x36` target-at-reticle (`FUN_1001db40`), then `FUN_1001d840` and the lock.
RESET_TARGETTING is `FUN_1001d1b0` (set `0x1000`).

`FUN_1001cfd0` walks mechs, objects and navpoints and stops at the first valid entry; a
reset starts at mech 0. Validator filters: navpoints reject `0xe`, mechs `0x15`, objects
`0x23`; `0x100` skips unclaimed navpoints; `0x10000` needs objective bit `0x40`;
`0x20000`/`0x40000` require alliance 0/1 (`FUN_10019400` for mechs, the STAR team
alliance; `FUN_10019420` for objects, `DAT_10113e30[AFFL]` or 2 when none: the GT's
`AFFL` value is an affiliation, not a team, and `FUN_100408e0` maps each STAR record's
affiliation word (`+0`) to its alliance (`+4`), so a Jade Falcon mission's Falcon objects
are friendly; see "Object affiliations" below). Only the
player's own queries see the sensor gates (`FUN_1001d380`, `FUN_1001d600`): a target
needs `+0x14 & 0x1400` unless `DAT_10180c30` is set, is rejected with `0x800`, and lies
within 175000 units unless `0x1000` is set; powered-down mechs (`+0x14 & 0x10`) are
hidden while `DAT_10180c30` is clear. The bits come from GPS payload `+0x1a` (object
`+0x14`, `0x1003d147`) and GT payload `+0x14`; every AMY_SCN1 mech carries `0x400`, its
structures 0 and its engagement spheres `0x400`. `FUN_1001cfd0` clears `DAT_10180c30` and
`FUN_1001db40` sets it after validating the pick, so the first reticle pick of a
sensor-invisible object fails and a second one succeeds. `FUN_1001de30` cycles enemies
(`0x40008`) and keeps the nearest within 175000 units, confirmed by `FUN_1001d840`.

AI state 10/11 entry and power state 3 set `+0x14 & 0x10`; in power state 2
`FUN_1001a530` clears it after the think, sets `0x2000` and, for an alliance-1 mover once the
player's own object has `+0x14 & 0x2000`, queues message `0x1a` "Enemy power-up detected"
(`0x1001b026..0x1001b072`). Starting-up mechs therefore cannot be cycled to. The turret
controller (`0x10021d20`, class 3: turrets and dropships) has no such step, so a turret the AI
holds in state 10 keeps `0x10` in power state 2 and t and e pass over it; Sable Flame's
dropships stay that way until the player comes near (2026-10-28). The
previous AI-only validators missed the alliance/objective filters, and `cycle_target`
never accepted an object hit; both are fixed. With native AI bound, the
`TargetingSystem` only mirrors `+0xdc` and its `FUN_1001dc40` metrics (computed here with
Euclidean trigonometry rather than the quantized tables) for the lock and HUD.
Canon explanations are not implementation evidence.

### Native lock (`FUN_10041db0`)

Evidence: pseudocode
`ev_f4b38a62dc8cb98ffcd8c25b02f5353da3bfe9927ade65e5f05904b0e179b524`,
assembly `ev_a7568c0f90ac1e37264dba9730026dcdd8f8bd852b9e8754b91fafc6ef9e97cb`,
constants `ev_28c388120c6f6244fe450ffc3df1dc56c5fca55bb25c7b9215feed5ce8320510`.
`FUN_1001a530` calls it every mover update, after firing (`FUN_10040ff0`) and
target validation (`FUN_1001d840`). Lock state belongs to the weapon system
(the mover), not the target: word `+0x10c` and countdown `+0x8c`.

1. Bit `0x80` (locked) is cleared on entry and recomputed.
2. Without a selected slot (`+0xac == -1`), a target, a `0x1000`/`0x100` target, or
   catalog `+0x18` on the *selected* weapon, clear `0x8000` and `0x40` and
   return. The countdown is left unchanged. Navpoints cannot be locked.
3. Range uses squared distance to the validated target position:
   `min^2 < d^2 <= max^2`, with catalog `+0x3c`/`+0x40` in untruncated world units.
   Out of range substitutes 17 degrees for both errors.
4. `yaw = wrap(wrap(bearing - fmod(fmod(heading,360)+360,360)) - fmod(torso_azimuth,360))`,
   where heading is object `+0x60`, torso azimuth object `+0x6c`, bearing `+0xd4`.
   `pitch = fmod(target_elevation + torso_elevation, 360)`, with elevation `+0xd8` and
   mover torso elevation `+0x1c`, positive downward. `wrap` subtracts or adds 360
   once outside [-180, 180]. `FUN_10065f1a` dispatches `__cintrindisp2`, the MSVC
   two-operand x87 intrinsic, with 360.0 constants. That is `fmod`.
5. If `|yaw| < 16` and `|pitch| < 16`: set `0x8000`. The first such update sets
   `0x40` and countdown 362 ticks (2 s). Later updates subtract elapsed ticks while it
   is positive; once it is `<= 0` it is clamped to 0 and `0x80` is set. Lock appears
   on the update after the countdown reaches zero.
6. Outside the box: clear `0x8000`; while `0x40` is set add elapsed ticks, and clear
   `0x40` at 362. Lock therefore drops immediately, but progress decays gradually.

There is no optical LOS term and no target-change reset. Firing copies `+0xdc`
into the projectile only when the fired weapon has `+0x18` and the lock bit is set
(`FUN_10040ff0`, `FUN_10041c90`, `FUN_10041bf0`). `FUN_100229d0` selects reticle
art 100 when locked, `0x70` when `0x8000` only, `0x73` otherwise.
`FUN_10019460` initializes the selected slot to 0
(`ev_ac624b5152d73e6055aa4becd2eeac578e844809bf642139df323577b9eed5a8`).
`advance_native_lock` and `TargetingSystem::advance_lock` reconstruct this; the
simulation feeds the selected slot, integer ticks, heading, torso twist and pitch.
Angles use `std::atan2`, not the quantized `FUN_1002f180` table.

NPCs run the same routine. `FUN_10023570` also sets `0x80` when
`RNG(skill + 1) == 0` for skill `+0x158 < 5`, but `FUN_1001a530` runs the AI
(`FUN_100121b0`) after firing and before `FUN_10041db0`, which clears and
recomputes the bit. That write is therefore never read by a 'Mech's trigger. The turret
controller (`0x10021d20`) thinks first (`0x10021d28`), then fires (`0x10021d3e`) and runs
`FUN_10041db0` (`0x10021d7f`), so a turret that chooses a guided weapon arms it in the
same frame with the bit set and copies its target as if locked. The port carries the
write in `NativeNpcCombatState::think_lock`: the simulation clears it after a 'Mech's
think and lets a turret's next arming read it. The shipped turrets with guided weapons
are the `TUR00DRP` loadout (two LRM 20s) in SABLEND1/2, CYANBOOM, TAN_BOOM, TEALENS3 and
SIOUBOM1/2. The `FUN_1001d840` designation request (`+0x4c+0x3a`, target
`+0x14 |= 0x20`, team bit in `+0x16`, horizontal range below target radius + 20000,
result codes in `DAT_10180c2c`) is ported; see
[AI and mission observations](ai-mission-observations.md). The key bindings for
designation and weapon selection are not.

### NPC attack state and trigger (`FUN_10013580` state 2)

Evidence: `ev_2875111736402dac3ae364138b5986bc74b86942f1c6b7a3051c8225cdc07fd2`
(`FUN_100121b0`, `FUN_10014920`), `ev_2ff45bfd308889dd34086a1a1a143731310eca970943f7b42dc9644e231bf5f1`
(`FUN_10023460`), `ev_30ef5bdbd0b61012daa4021986ed006659b6fa62f18ab7d34a688dbbd316fa29`
(`FUN_10023570`), `ev_0600d1d40edda988c72cc1944c40b2e7bba52e5bd60ea2edcdaa2313a6947eca`
(`FUN_10013950`, `FUN_10013a90`, `FUN_10014070`, `FUN_10012280`),
`ev_76fa1001992301bd85190aabfa25553c9cf43d0648cdb059a7dead62ec43c33f` (assembly),
constants `ev_66da874e8ea2310131274486b50dd9a0da2cd2449c3d8ea7201a75496849a668`,
skill `ev_b738f7da187294c388475bb2f0406fc1bf2e47ebc4950ee7a4d8cd4023352d30`.

`FUN_100121b0` dispatches AI movers (`+0x10 == 2`) through `FUN_10012280`, the
AIT rule engine, then the state-handler table `PTR_LAB_1017ffb8[+0x14a]`.
`FUN_10013580` is a table entry. In state 2 it clears trigger `+0x25`, steers and
calls `FUN_10023460`. Control record (`+0x4c`) units: throttle `+8` with 1/64
full; rudder `+0xc` with ±1024 full; torso azimuth `+4`; elevation `+0`.

- Relative bearing (`FUN_10014070`) = `+0xd4 - heading`, wrapped once. Rudder
  (`FUN_10013a90`) is `relative * 18.204445`, saturating at ±819.2 beyond ±45°.
- Engagement range (`FUN_100138e0`): mechs/objects 10000 world units, navpoints
  their radius, minimum 100. Throttle (`FUN_10013950`): 1/64 beyond 2R, 0.0125
  in [R, 2R], 0 inside R. If nonzero and |rudder| > 45 it becomes
  `1/64 - |rudder| * 1.0172526e-05`, floor 0.0015625. Heat above 65 halves it;
  anything below 0.0015625 is 0. `FUN_1001a530`'s throttle law then walks at 1/8
  whenever rudder is nonzero, so an attacker inside R still closes slowly.
- Fire attempt (`FUN_10023460`), when `now >= +0x15a`: `draw = RNG(skill)`,
  `+0x15a = now + draw * 22`. Trigger only if `-10 < relative - torso_azimuth < 10`,
  the target is the player or `RNG(3) == 0`, `draw == 0`, and `FUN_10023570`
  chooses a weapon. `FUN_100138c0` only refreshes target metrics; its result is
  discarded by a comma operator. Mover `+0x19e & 0x10` would add an LOS test
  (`FUN_100154a0`); that flag's source is untraced. Torso commands are written
  every call: azimuth `clamp(relative, ±180)`, elevation `-clamp(elevation, ±60)`.
- Weapon choice (`FUN_10023570`), at most once per slot: the selected weapon must
  satisfy `min <= horizontal <= max` (`FUN_100155b0`), `heat + catalog +0x34 < 65`,
  ready state, nonzero ammo and `RNG(+0x44 / 90 + 1) == 0`, tested in that order.
  Otherwise `FUN_100417d0(ws, 1)` advances within the group, then to the next
  group (`FUN_10041910`). The +1.875/+3.75 elevation offsets for catalog 0 and 4
  are overwritten by the elevation command. Guided weapons aimed at the player
  request sound `0x6f`.
- Skill (`FUN_10012560`) = `max(byte +0x130, 1) + 1`. `FUN_1003bb70` copies GPS
  payload bytes `+0x08..+0x17` to object `+0x130`; shipped missions use 0..6.
- `FUN_10040ff0`: a rising trigger arms the selected ready slot and copies the
  target when locked; releasing the trigger advances the selection within its group.

`npc_combat` reconstructs these. Bound GPS NPCs in `Simulation` now run native
physics (`advance_native_npc_physics`, previously never called by the simulation),
then this controller, heat (`cool_heat`) and `FUN_10041db0` against the player.
Their scene roots follow the simulated pose. With mission orders bound, the native
AI (MTBL/AIT, maneuvers, avoidance and evasion) chooses targets and states. Shots
leave from each NPC model's POFO joints and strike posed part spheres (below).

## Player trigger tree (`FUN_10040ff0`, `FUN_1001b1a0`)

The player's control record is `0x1008de50`. INPUT.MAP actions (table `0x1018a850`)
write its bytes directly; GAMEKEY commands are dispatched by `FUN_10036440`. Neither
path maps an action to a command, so the former `weapon_fire_group_1 ->
ADD_WEAPON_TO_GROUP_1` and `jumpjet_enabled -> HACK_JETS` mappings were invented
and are removed. Weapon bytes: `+0x25` weapon_fire, `+0x26` weapon_cycle, `+0x27`
weapon_fire_group / FIRE_WEAPON_GROUP (`;`), `+0x28..+0x2a` weapon_fire_group_1..3
(NumLock, keypad `/`, `*`; commands `0x9c..0x9e`), `+0x2b` weapon_cycle_group /
NEXT_WEAPON_GROUP (`'`), `+0x2c` toggle_group_fire / TOGGLE_GROUP_FIRE (`\`).
ADD_WEAPON_TO_GROUP_1..3 (Shift+1..3) call `FUN_10041ba0`, which sets the selected
record's group `+0x0c` to 0..2. `THROTTLE_STOP..THROTTLE_FULL` (`0x1a..0x23`) set
throttle to `(cmd - 0x1a) / 576` where 1/64 is full, i.e. 0/9..9/9 (the old
0.2/0.33/... presets were invented).

`FUN_1003efc0` initializes every weapon record with `+0x00 = 1`, `+0x08 = 1` (ready),
group `+0x0c = 0`; MEK files have no group field. `DAT_1018e960` starts at 1 (single
fire). `FUN_10040ff0`, for power state 2:
- `+0x2c` toggles `DAT_1018e960` and calls `FUN_10030660(6 or 7, 1)`.
- In group mode (`DAT_1018e960 == 0`) the player's `+0x25` replaces `+0x27` and is
  cleared.
- Exactly one branch, edge-latched by `+0x10c` bit 0: `+0x27` fires the group
  (`FUN_10041c90`: every ready record of the selected record's group, starting after
  the selection and ending with it, selection restored); `+0x28..+0x2a` select group
  0..2 (`FUN_100419b0`: keep the selection if already in the group, else the first
  valid record) then fire it; `+0x25` arms the selected record if ready, else sound
  `0x149`. Each arm calls `FUN_10020d90` and copies `+0xdc` when locked and guided.
- Releasing every trigger clears the latch and advances within the group
  (`FUN_100417d0(ws, 0)`), which produces chain fire.
- Flag `0x4000` (`FUN_10041d70`, a group-reassignment toggle) has no combat source
  and is treated as clear.

`FUN_1001b1a0` handles `+0x26` (sound `0xfd`, then `FUN_10041880` with `DAT_101808dc`:
the next slot whose weapon id is valid, even if destroyed) and `+0x2b`
(`FUN_10041910`: the next group, modulo 10, holding a valid record). Its call order
relative to `FUN_10040ff0` is untraced; the reconstruction runs it first.

Catalog `+0x10` is the held-fire repeat: MGun, autocannons, lasers, pulse lasers,
AMS and NUKE. When such a burst's last round leaves `+0x25` or `+0x27..+0x2a` held,
the record enters state 3 with its count refilled and clock reset; after `+0x44`
ticks it streams again if it is the selection or a group byte is held (the selected
record therefore re-fires once after release), otherwise it becomes ready. A failed
`FUN_10041510` (empty ammo) ends the burst without that repeat and clears latch bit 0 of
`+0x10c`, so a trigger still held on the next update counts as a new press
(`FUN_10031960(0x149)` when the selection is no longer ready). The round that empties a
weapon also writes record `+0x08 = -1`, the destroyed-component value: the record is
skipped by cycling (`FUN_100417d0`, `FUN_100419b0`, `FUN_10041910`), drawn as destroyed by
the weapon instruments and never becomes ready again. `native_consume_weapon_round`
clears `enabled`; `emit_weapon_shot` / `emit_npc_shot` clear the latch.

### Weapon display order (`FUN_1001df90`)

`FUN_1001e3c0` calls `FUN_1001df90` on the player's weapon block before the
cockpit instruments are built. It assigns each record (location `+0x28`, written by
`FUN_1003efc0` from the decoder zone permutation `{0,2,1,3,4,5,6,7}`) to one of the
two weapon-instrument columns: locations 5/3/7 fill instruments 3..7, locations
4/1/6 fill instruments 8..12, and locations 2/0 alternate between the columns. It
then rewrites the record array so instruments 3..7 occupy slots 0,2,..,8 and
instruments 8..12 slots 1,3,..,9; a catalog-0 record with no ammunition is emptied.
Selection, cycling (`FUN_10041880`), groups and the lock therefore index the
rewritten order, not MEK order. `native_weapon_display_order` ports the rewrite and
`Sim::player_slot_hardpoint` maps native slots back to hardpoints. The muzzle node
uses `native_weapon_location`, so leg locations 6/7 fire from torso mounts 1/3.

## Hit dispatch (`FUN_100427b0`) and effects (`FUN_10043430`)

`FUN_10042700` advances the 175 projectile records; `FUN_100427b0` integrates, then
casts `FUN_10010940` from the old to the new position excluding the shooter's
parts. Mech parts are on that list: `FUN_10026160` registers every object of a GPS
mech model as kind 6 (a sphere from its first WTB, `FUN_10028d20`) with flags
`(part & 0xf0) | 0x100`, owner `+0x14` and damage location `+0x16`. Flag-0x70
objects, including every model's DUMMY root, are removed by `FUN_1000e390`. The
location comes from 4-byte `OBJL` chunks in the mech BWD (`FUN_1003bb70` ->
`FUN_10026470`): `{part raw id, native location 1..8}`. DIREWOLF.BWD has 13; its two
decals keep location 0. The earlier milestone-0 reading of OBJL as "mission
objectives" is incorrect for these chunks.

On a hit object with flag `0x100`:
- the victim's `+0x94` gains projectile `+0x48`, copied from catalog `+0x38` by
  `FUN_10041510` (3.5 for the PPC; zero for every other entry);
- `FUN_100175d0(shooter, victim, damage, location | 0x8000)`, with `0x8000` (rear)
  when the victim's heading minus the projectile heading is within ±90°. Locations
  outside 1..8 do nothing, so location-0 parts only absorb the shot;
- a player victim adds projectile flags `0x4000`, and `0x2000` for locations 1..4,
  and requests `FUN_1001c450`'s camera impulse with the projectile velocity
  (exposed as `Simulation::hit_camera_impulse()`; the renderer applies it in milestone 6);
- `FUN_100145a0`: when the shooter is the player, the player's own AI record takes
  state 3 and target `victim | 0x200`.

GT objects (`0x200`) call `FUN_10044350`: integer hit points `+8` lose
`ftol(damage)`; below 1 the GT is destroyed with effects `0x0d` (a `0xbx` object) or
`3` and `0x20b`. `0x5x` objects (detached parts, below) call `FUN_10015ad0` with the
projectile damage; flag-0x400 objects add `0x200`, other objects `0x400`. With no ray hit,
`FUN_100105e0` is tested only when the new y is below 0. A projectile with the
guidance `0x8000` bit skips the ray and strikes the target's root-node object
(`FUN_1000fe30`) at its old position; for stock mechs that is the DUMMY root, whose
location is 0. Lifetime expiry ends a projectile without an effect.

`FUN_10043310` passes the projectile flags (low byte: catalog `+0x04` visual) to
`FUN_10043430`. It remaps the type by hit bits (visuals 0..2: `0x2000 -> 0x0e+v`,
`0x400 -> 9`; 3/4: `0x400 -> 0x0c`, `0x2000 -> 0x11`, `0x200 -> 0x13/0x14`, then the
`0x10b` debris; 5: mech `-> 8` at the backed-off point, `0x400 -> 9`, `0x2000 -> 0x12`;
6: `0x400 -> 0x15`; `0x0b` is the `FUN_10044470` debris burst of 16/4/8). Rows at
`DAT_1018f460` (32 x 7 ints, compared to DLL bytes in `combat_test`) give lifetime
ticks, flash, sound, sound chance, light and pooled flags. A pooled type is skipped
(with its sound) when two live effects of that type below `0x17` already lie within
500 units (`DAT_101829b4 = 1`). The sound plays when its chance is -1 or
`RNG(100) < chance` on the shared native RNG.

**Damage areas (`FUN_10043bc0`, 2026-10-28).** Each live effect whose row has `+0x18` set
(types 3, 4, 6, 7, 0x0c, 0x0d, 0x11, 0x13..0x16) burns at 1/256 a tick through `FUN_10043e30`
(movers, every zone, the head half, wrecks double), `FUN_10043fe0` (GT records) and
`FUN_10015ee0` (detached parts). The area's radius is the effect model's own sphere, the
effect object's `+0x6c -> +0x40`. The effect templates are untyped (-1) hidden objects, so the
port's obstacle builder, which takes types 0..7 and skips hidden ones, gave every slot radius
0, and an area reached only what stood at its very centre: a wreck burned under its own 0x0d
explosion but not under the smoke (type 3, radius 566) `FUN_1001c1d0` scatters a few hundred
units around it. The slots now take `native_object_bound_sphere`'s radius (282.8 for the
explosion sprites 0..2, 566 for 3 and 4, 1414 for 6, 0x0c and 0x13..0x16, 1906 for 0x0d, 2121
for 0x11; the nuke's growth limit, `0x16` radius x 100, is 141420). Clan Wolf Trial 2 showed it:
after the first kill the original drew RNG(3) in `FUN_100175d0` (location 3 hits on the wreck)
146 times in 200 ticks against the port's 42; the port now draws 167.

**GT objects carry 0x200 at runtime (2026-10-29).** The `0x200` that sends a hit to
`FUN_10044350` is the loaded object's word `+2`, not the OBJ's own flags: `FUN_10024cc0` keeps
the OBJ flags (record `+0x34`, payload `+0x2c`) in the hierarchy record `+0x10` and the
selector and collision kind in `+0xc`; `FUN_100252e0`, once per GT, ORs `0x200` into the intact
object's `+0x10` and `0x400` into its `+0xc` (and `0x800`, unloaded, into the rubble's `+0xc`);
`FUN_10025620` loads the object and writes `+0x10` to its word `+2` (`FUN_10029490`). The same
bit makes `FUN_100196a0` play the player's bump as 0xc8 (MECBLDC1) and `FUN_1000cb30` damage
the touched GT. The port had put `0x400` there; the scene's intact GT objects now take `0x200`.
A rubble may be a GT of its own (Burning Chrome's array: 4-point rubble under each 25-point
piece); `FUN_10025350` loads it when its intact piece falls and it then takes damage like any
GT. The port's building collider had registered only visible objects, so such rubble never
lost a point; it now holds hidden GT objects too and opens them when their intact piece falls.

**Object kills (`FUN_100441c0`).** Called by `FUN_10044350`, `FUN_1000cb30` and `FUN_100342d0`,
it counts a kill for `DAT_1018e9a4` (the shooter) unless the GT descriptor has flag 4, which
`FUN_10025350` sets on every GT it destroys, so pieces that fall with their parent
(`FUN_100254e0`) are not credited. Burning Chrome's 18 are nine pivots and nine of their
rubble pieces.

**The attacker kept for a wreck.** `FUN_10016690(attacker, victim)` stores the attacker's
mover id at `+0x114` and clears `+0x8c`. `FUN_1001c1d0`'s explosion and smoke, and their damage
areas, credit that attacker. The port carries it as a shooter (-1 the player, else a unit
index); the GANKEM cheat passed the player's mover id (0), so a kill by a wreck's area went to
unit 0, the first lancemate. The cheat and the self-inflicted destructions now pass -1 or the
unit's own index.

**Turrets and doors do not explode.** Their controllers' case 4 (turret `0x10021efb`, door
`FUN_100221f0` at `0x10022404`) set `+0x8c` to now + 0x712 when it is 0 (after the empty
`FUN_1000b570`) and call `FUN_1001c1d0` only while it lies ahead. `FUN_1001c1d0`'s 0x0d
explosion (with its MECTRDXX) needs `+0x8c == 0`, so they only smoke.

## Detached parts (`FUN_100104d0`, `FUN_10015820`, the chunk table `DAT_1011a8f0`)

A destroyed zone (`FUN_10016a50`) flings its part off the mech: an arm (5, 6) simply,
the first leg (7, 8) with the mobility loss, and the rest before the mech is destroyed.
- **Finding the part.** `FUN_100104d0(mover root, zone)` finds the node whose part
  location (+0x6c +0x16) is the zone. `FUN_10015940` then registers its subtree (children
  first) and `FUN_10015820` the node itself.
- **Registration (`FUN_10015820`).** A class-0x70 node, or a child whose own location is
  0, is reclassified 0x50 and unlinked (`FUN_10010310`), then hidden (`FUN_10015990`).
  Otherwise it takes a free record of the 128 at 0x1011a8f0 (0x14 bytes: in use, node,
  tick, hit points 16.0, callback 0x10026660) and a physical slot (`FUN_10015640`, the
  128-slot table it shares with the effect debris). The slot unlinks the node into the
  world with its world transform. Flags 0x300 are cleared, the flag word is set to 0x50
  (`FUN_10010170`), and +0x14 takes the record index. `FUN_100156f0` launches it.
  Without a record or slot, the node is hidden.
- **Each update (`FUN_100159c0`).** `FUN_10015b00` steps all 128 slots (fall, bounce,
  settle). A record 0xe24 ticks old is removed unless DAT_101808e8 (the death view) is
  set.
- **Damage.** A shot at a 0x5x object (0x10042e65) or an effect area (`FUN_10015ee0`:
  exact squared distance to the node's sphere, elapsed / 256 per area) subtracts from
  its hit points. Below zero, `FUN_10015a30` plays effect 7 at the part and removes it.
  The callback (0x10026660) clears the node's representation record (0x100e5410) so
  level-of-detail switching never brings it back.
- **Start.** ZeroChunx (`FUN_10015e10`) clears the table.

Port: `Simulation::detach_zones` (on each damage result's `ModelPartDetached`),
`advance_chunks`, `damage_chunk` and `remove_chunk`. Detached objects are reparented to
the world root as class 0x50, so wreck and representation swaps leave them alone. They
follow their debris slot (`launch_object_debris`, `step_debris`) and answer rays as
spheres in the mover-part list, while the mover's own parts leave them out by raw id.
The debris launch and bounce draw on the shared native RNG, as in the original, so
outcomes after the first detachment depend on them.

Type `0x0b` is not a scorch decal: `FUN_10044470` launches up to 16/4/8 type-`0x0b`
pool entries (256 when 0) as debris through `FUN_10015640`/`FUN_100156f0`, each living
`DAT_1018f594` (1810 ticks); `native_effects` ports it with the XPLO-bound pools.

A destroyed mover is not dropped from the ray list. `FUN_10016690` sets `+0x14 |= 6` and
calls `FUN_100260a0(mover, 1)`: parts with an OBJL location reload their variant-1 model
(the GPS model's second `REPR`, where the `REPR` chunk counter is the variant index) and
stay as kind-6 spheres; location-0 parts leave the list (`FUN_1000e390`). The sim loads
that representation for every mover.

Adapters that remain: effect sound IDs are reported (`native_effect_sounds()`) but their
SNDS mapping is unverified, so they are not played; renderer sizes are presentation
values; the projectile heading uses `atan2`, not the quantized `FUN_1002f180` table.

Native critical/destruction work is documented in
`docs/physics-damage-runtime-observations.md`. First-leg removal zeros the
native movement multiplier. The extra invented 50-percent multiplier was
removed from player movement; the legacy NPC health adapter returns zero
rather than claiming a native half-speed rule.

`FUN_100123a0` merges state-matching rules and does not itself establish
predicate meanings. The external Claude work has since reconstructed the actual
AIT predicate/action dispatch, all maneuver handlers, MTBL orders and native
part rays; see [AI and mission observations](ai-mission-observations.md). The old
invented conditions and 25-percent flee rule are not used by mission-bound NPCs.
Only synthetic units without mission bindings retain the prototype AI fallback.
Effect types, lifetimes, suppression and sound draws follow `FUN_10043430`;
renderer sizes remain presentation adapters.

## Radio, objective reports and ray correction

The native lance callback now reaches `NativeMessageQueue`. Visible order results
from `FUN_1000a590` and mission outcomes from `FUN_1000a780` enqueue once at priority
80 (`FUN_100306b0`). Queue formatting, priorities, duplicate suppression, fixed pool
capacity and text-only retirement follow the original routines; details and
remaining voice/HUD adapters are in [message observations](cockpit-messages-observations.md).

`FUN_10010940` excludes all flag-0x100 mover parts when the signed self selector is
negative. The old adapter instead included them. This is fixed and backed by 45
controlled original kind-6 ray cases, including own/foreign/negative selectors,
misses, diagonals and starts inside bounds. Combined with the earlier matrix,
projection and physics cases, `scratch/native-world-ray-replay.json` passes 920
comparisons. It does not validate full combat, other ray kinds or zero-length point
queries against original execution.

## Validation and remaining work

`combat_test` checks native scheduling boundaries, catch-up, cooldown start,
individual ammo/heat consumption, disabled mounts, gravity units, deferred
guidance, fractional muzzle velocity and correlated spread. With supplied DLL
beside the PRJ it independently checks all 31 entries against original bytes:
kind, visual, guide/count/gravity flags, velocity, damage, heat, ranges and all
three scheduling fields. `weapons_test` and `sim_test` cover decoding and
integration. Seven focused default and ASan/UBSan tests pass, including original
weapons/combat/simulation asset cases. Sanitizer runs use
`ASAN_OPTIONS=detect_leaks=0` because this ptrace environment prevents
LeakSanitizer; leak detection is not verified. These are regression and asset
comparisons, not original execution.

`combat_test` also compares catalog `+0x10`/`+0x38` and the 32 effect rows to DLL
bytes and covers the repeat state and effect remaps; `npc_combat_test` covers the
trigger tree; `collision_test` checks the Direwolf part spheres and OBJL locations;
`native_ai_test` (AMY_SCN1) checks that NPC shots damage the player and player
shots damage an NPC through the part rays. Later additions: `combat_test` checks catalog
`+0x14`, the `FUN_1003a1e0` interpolator (including its zero-step stall), convergence,
the aim direction and native emission (2r step, age-reduced life); `native_ai_test`
checks player cycling through the sensor, mask, range, power-down and affiliation gates,
the two-press reticle quirk, and NEXT/RESET target commands on AMY_SCN1;
`collision_test` checks the Direwolf's 13 variant-1 wreck parts.

Remaining before complete combat fidelity can be claimed: gait-phase joint posing (milestone 6 animation runtime), unverified effect
sound IDs and quantized-angle tables in a few metrics, and controlled original combat
runtime comparisons, which are blocked because the target imports the absent ATI3DCIF.
Passing tests does not close these gaps.

Current continuation validation: all 63 default tests pass; the same ASan/UBSan
suite runs on the host with leak checking enabled (the sandbox blocks
LeakSanitizer). See `evidence/validation-status.json` for final results and source
identities. `original_cockpit_messages` independently checks all 34 cockpit
records, 11 radio reports, three speakers/channels and 140 priority rows against
the supplied DLL, rather than asserting only copied constants.

The discrete target-at-reticle command also now uses mode-0's positive-down pitch
sign. Its two-target regression selects the lower target at +30 degrees and the
upper target at -30 degrees; this validates the command adapter's direction,
not the still-partial native sensor selection policy.

## Object affiliations (2026-10-25)

A GT object's team (`+0x0c`) is the raw `AFFL` value in force when its chunk loads
(`FUN_1003bb70`, its `AFFL` local stored into the GT record). `AFFL` names a clan: 0 Clan Wolf, 1
Jade Falcon (the disc's documents hold only those two). The object's alliance is not the
alliance of the team with that number: `FUN_10019420` reads `DAT_10113e30[team]`, and
`FUN_100408e0` fills that table from the STAR records, `DAT_10113e30[record +0] = record +4`,
the last record with an affiliation winning. The table follows the 16-team table at
`0x10113ab0` in uninitialised data, eight entries before `0x10113e50`, and a mission never
clears it.

In a Clan Wolf mission the player's team is record `{0, 0}` and the others `{1, 1}`, so the
table matches the team alliances and nothing changes. A Jade Falcon mission reverses the
records (`{1, 0}` for the player, `{0, 1}` for the enemy): Falcon objects (`AFFL` 1) are
friendly and Wolf ones enemy. The port took `teams[AFFL].alliance`, which put every Falcon
object on the enemy side. FUCHSCN1 (Bone Machine) showed it in the mission-start census
(`FUN_1003d450`): the original counted the 34 firebase objects as friendly (`+0x3e`) and
the Wolf dropship's two as enemy (`+0x42`); the port the reverse. The same lookup feeds the
validators' `0x20000`/`0x40000` filters (`FUN_1001d600`), the HUD target colour and the
object-kill statistics.
