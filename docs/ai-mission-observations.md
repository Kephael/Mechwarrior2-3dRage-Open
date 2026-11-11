# Native AI and MTBL lance orders

Target: `extracted/MW2.DLL`, SHA-256
`c0509cefd31887301bd86ef8cca748211af224d9cce1a40cf87d2da6e942a739`. Static REA /
Ghidra 12.1.2 analysis; evidence IDs are listed in `evidence/combat-ledger.json`
(exports `scratch/rea-mission-ai-session.json`, `scratch/rea-maneuver-session.json` and
`scratch/rea-evasion-session.json`,
not committed). Implementation:
`mission_orders.{hpp,cpp}` and `native_ai.{hpp,cpp}`; tests `mission_orders_test`
and `native_ai_test` (synthetic and original `AMY_SCN1`).

NPC behaviour is not driven by AIT tables alone. Each team's `MTBL` orders select
lance activity and AIT tables; the AIT interpreter then chooses states, and state
handlers produce the control record. Without orders the original's
`FUN_10013290` returns at once, so condition 7 can never detect enemies.

## MTBL orders

`FUN_1003d660` (`ev_49508dae2ed2390bad1f5083bb0e26d63633b12c731098dd9922ed4a1f1fc817`)
loads one team per chunk: payload `+0` team, `+4` mission time limit (seconds),
names at `+0x0a`/`+0x15`, then `0x97`-byte orders into a `0x13f`-stride runtime
table. The first order must be type `0x10`. Order record fields:

| Record | Runtime | Meaning |
| --- | --- | --- |
| `+0x00` | `+0x3c` | Type: 1/2 destroy, 4 defend, 8/0x20 designate, 0x10 drop, 0x100 reach, 0x200/0x400/0x800 navigate/hold, 0x2000 leave; `0x10000+` script |
| `+0x04` | `+0xae` | `'V'` visible objective |
| `+0x06` | `+0x40` | Conditions: nonzero AND, zero OR |
| `+0x0a` | `+0x41` | Eight `{code, order, team}`: `C` done, `S` succeeded, `F` failed; other codes end the list |
| `+0x2a` | `+0xa9` | Time limit (seconds) |
| `+0x2f` | `+0xaf` | `'M'` mandatory |
| `+0x30` | `+0xb3` | Lance member limit |
| `+0x31` | `+0xb7` | Aggression (`FUN_10014b70`: 1 -> 2, 2 -> 1) |
| `+0x4a` | (raw) | Target group: a BWD resource name |
| `+0x53`/`+0x55` | `+0xe3`/`+0xe5` | Script team/order |
| `+0x57` | `+0xe7` | Objective text |

Targets bind by resource name at load (`FUN_1003bb70`): each document start and
each MTBL load call `FUN_1003dbd0`, marking matching orders status 7; GPS mechs,
NAVP navpoints and GT objects in that document then call `FUN_1003dcc0`
(`ev_f91e7d7b50f2bde93206b6407c0f2ebed869606c9bbfff51d5b2094385ad5fec`), appending
`index | category << 8` (1 nav, 2 mech, 4 object) when the order type intersects
`FUN_1003bb50` of GPS `+0x18`, NAVP `+0x1a` or GT `+0x12`. In `AMY_SCN1` the
player's "Destroy First Mech Star" binds both star-1 mechs from `AMY_ENS1`.

`FUN_1000b1e0` (`ev_976c947aecc798d39099a1984853bf437843e3c6db2e505155f99002134b6bec`)
runs every frame: `FUN_1000aa00` evaluates each order whose conditions pass
(`FUN_1000a940`, `FUN_1000a8b0`); mandatory orders decide mission success,
failure or time-out; and each team's current order becomes the first order whose
conditions pass and whose type has no script bits. A change calls `FUN_100149a0`.
Order results: destroy succeeds when all targets are inactive (`FUN_1000a280`);
defend fails when any target dies before its time limit and succeeds after it;
navigate/hold types succeed on time-out; reach/leave use the leader's distance
(`FUN_1000a3b0`, nav radius or 20000 units); designate uses the team's designation
bits (`FUN_1000a2e0`). With no targets a defend order fails at once.

## AIT interpreter

`FUN_100121b0` runs per mover: the team leader runs `FUN_10014ff0`; AI movers
(`+0x10 == 2`) run `FUN_10012280`, else the state handler
`PTR_LAB_1017ffb8[state]` with the state target `+0x14c`, then validate `+0x14e`.
AI movers start in state 12 (`FUN_10012a00`) until `FUN_10012520` activates
teams at mission start.

Rules are 12 bytes: condition `+0`, target set `+2`, parameter `+4`, action `+6`,
next state `+7`, next target `+9` (the repository previously mislabelled these).
`FUN_100123a0` merges slots 2, 1, 0 for the current state, dropping duplicate
(condition, set) pairs and stopping at condition 0. Slots are AIT resource IDs:
slot 0 from `FUN_10012560` (`DEFLT`), slot 2 from the current order through the
`FUN_10014b90` (leader, follower) table `1/1, 7/3, 7/3, 6/2, 9/5, …, 8/4` indexed by
the order type's lowest bit + 1. Resolved values: `0x40` current target, `0x25`
condition result, `0x2a` state target. Sets (`FUN_10013ee0`): `0x2100` team order
navpoint, `0x2101` own navpoint, `0x2200` player, `0x2201` leader, `0x2202` self,
`0x4200` player's lance, `0x4201` hostile mechs (different alliance, not 2).

Conditions (`DAT_1017fff0`): 1 nearest within `param*100`; 2 farthest beyond a
threshold (`-4`/`-2` GPS ranges, 0 engagement range); 3 nearest within range,
advancing navpoint circuits; 4 always; 5 never; 6 target destroyed; 7 nearest
unengaged hostile (`FUN_10013290`, requires a current order). Distances are
truncated horizontal distances. Actions (`PTR_LAB_10180010`): 0 continue, 1 clear
the one-deep stack, 2 push, 3 pop (transition to the saved state), 4 post an
event to the leader. A matching leader event short-circuits conditions; enemy
reports (code 7) assign a free lancemate to attack (`FUN_10014d70`).

`FUN_10014290` checks the state exists in the mover's AIT headers, exits the old
state (`FUN_10013b10`), resolves sets (`FUN_10012f60`), enters the new state
(`FUN_10013c20`: fire cadence `RNG(10)*22`, formation or defend navpoints, idle
throttle) and rebuilds rules.

Handlers (`FUN_10013580`): 0/11 idle; 2 attack (throttle from the previous
rudder, steer, `FUN_10023460`); 4 leave (bearing + 180, full throttle); 5 follow
(torso sweep, formation navpoint); 6–8 approach; others throttle 0.0125. State 3
(`FUN_10013720`) runs the maneuver machine described below.

Lance execution (`FUN_10014ff0`) assigns one free member per frame to the first
live target not already covered by `member_limit` members, setting AIT slot 2 and
the order's state. Activation (`FUN_100149b0`) sends members to state 5 (10 for
0x400, 11 for 0x800/0x10), the leader to 0. Formations come from the FTBL named
by the team's STAR record, re-centred on the GPS leader (`FUN_100190c0`) and
renumbered at mission start (`FUN_10019370`). AI navpoints (`FUN_1001cde0`,
radius 3000, claimed by their owner) are released by `FUN_1001ce70`, which
renumbers later references.

## Maneuvers (state 3)

`FUN_10013720` clears the trigger and calls `FUN_1001ed10`. With no maneuver
(`+0x170 == -1`) it selects (`FUN_1001f300`) and starts (`FUN_1001f560`) one; otherwise
it runs the mode and ends it (`FUN_1001f7d0`) when the mode reports done, the
`+0x178` limit expires, a request (`+0x17a`) is pending, or a kind-1 mover is
blocked (`+0xa4`) while not holding, not jet-locked and not in mode 10.
Exhausted weapons (`FUN_10020b50`) request mode 6 or leave (state 4, `-2`), or a
mode-4 jump followed by mode 5.

`FUN_1001f100` initialises the behaviour bits (`+0x19e`) from skill 2 (`+0x159`, GPS
word 4, 1..4, 0 means 1): bits 0/1 below 4, bit 2 below 3, bit 3 for mechs, bit 4
(fire LOS test) below 5, bit 5 (may retreat) for skill-1 mechs, and bit 6.

Selection: a request wins (`-2` transitions to state 4 and sets `+0x152`); blocked
mechs pick 10; non-mech targets pick 0; a jump-capable climb (target above, line
blocked) picks 9, 8 or 0. Otherwise the first pick is `RNG(13-7)` rows into the
13-row table at `0x10181170` (jump-capable movers, `+0xe4 == 1`, use `0x101812a8`).
Later picks come from the previous mode's successor list. After 4 with `+0x184 == 1`
the pick is 5. Mode 4 needs jets (`FUN_10020d00`: fuel at least 6, thrust, heat under
20) and bit 1, and falls back to 0 beyond the torso limit. Mode 3 becomes 2 under a
10-degree torso limit, and 5 becomes 0 while airborne. Kinds 5 and 8 use modes 12
and 1.

| Mode | Routine | Behaviour |
| --- | --- | --- |
| 0 | `FUN_1001fc20` | Close to 15000, keep turning (`FUN_1001fbe0`), request 10 inside 4500 |
| 1 | `FUN_1001fca0` | Orbit a free octant (`FUN_10020fd0`, per-target counters `+0x1a2`) at 15000, re-picked every `0x21f` ticks |
| 2/3 | `FUN_1001fdc0` | Charge to 5500 until within `max(rate*0.12987,1)*8000`; 3 weaves the rudder by ±450 |
| 4 | `FUN_100200a0` | Jets straight up until 2000 above the target |
| 5 | `FUN_10020100` | Jump forward or back against closing rate (`FUN_10020bc0`) until landing |
| 6 | `FUN_1001fe60` | Run to the target until within 2000, then set `+0x43` |
| 7 | `FUN_1001ff10` | Waypoint 10000 to one side of itself (side table `0x101810f0`) |
| 8 | `FUN_1001fed0` | Creep at 1/64 while firing until blocked |
| 9 | `FUN_1001ff90` | Short jump sequence; may request 5 |
| 10 | `FUN_10020240` | Hold and creep while blocked |
| 11 | `FUN_100200e0` | Sideways jet hop, firing |
| 12 | `FUN_100202a0` | Defend circuit, refreshed every `0x5a8` ticks beyond 15000 |

Hover regulation (`FUN_100203c0`) holds jets between vertical speeds -13.73 and
-12.12 below 20000 units. Turn-jumps (`FUN_10020c20`, bit 0) fire jets when the target
is beyond the torso limit.

Obstacle avoidance (`FUN_10020490`) probes up to four rays (`FUN_100207b0`) of
`max(speed*0.12987, 0.3)*5000` (halved for non-mechs) along the side table. The speed is
`FUN_1002f390(+0xf4, 0, +0xfc)`, the approximate length (largest component plus a quarter of
the others), not the Euclidean one (2026-10-24). Each
impassable hit (`FUN_10020780` rejects walkable/type `0x5x` hits) adds `±204.8`
rudder, and a clear first probe checks the opposite hull edge (`±409.6`). The
rudder is clamped to 819.2, and throttle drops to 1/256 after any hit (1/64 for
edge-only bias). Probes repeat after 90 ticks while an obstacle is held and after
181 otherwise.

`FUN_10023460` calls `FUN_100154a0(1)` after the weapon pick when bit 4 is set. The
shot is refused when `fmod(torso + heading - bearing + 360, 360)` (constants
`0x1017b278`, `0x1017b280` are 360) lies in the rear arc 90–270, or when a ray to
the target strikes anything but the target.

## Ground target positions (`FUN_10025970`, 2026-10-25)

Every reader of a GT record's position goes through its chunk (GT `+0x04`, records at
`DAT_100f2340`, 0x7c apart), and reads it live:
- **`FUN_10025970`**: the chunk's ray-list node (`+0x1c`, `FUN_10025950`) world centre
  `+0x34..+0x3c` when the chunk has one, else its geometry node's position (`+0x20`,
  `FUN_1000fe80`: `+0x60..+0x68`), else zero.
- **`FUN_1001d600`** (the object validator) returns -8 unless the chunk has both nodes
  (`FUN_10025930`, `FUN_10025950`), and only then records the metrics. So a chunk unloaded
  under a hidden one (`FUN_10025900` clears `+0x1c`) is never a target, and a failed
  validation leaves the last metrics standing.

The ray node's centre is the bounding-box centre of the chunk's first mesh, the port's
`NativeStaticObstacle::center`. For a building that is its middle, well above the foot:
- the GREESCN1 church: (-64795, 3477, 69328) against the translation (-64950, 0, 69258);
- a node that answers no ray (type 4; OBJ type -1 in the port) is centred on its translation.

The shim's `gtpos=` reads both nodes for all 64 probed GREESCN1 records, and the port's
records now match them:
- the 24 chunks under hidden rubble have neither node;
- type 0 and 7 chunks carry their mesh centres;
- the type-4 ones carry their translations.

**Fixed.** The port gave each AI object the intact chunk's translation once at bind and
validated every object. In GREESCN1 the enemy lances aim their torsos at their structures
along that line:
- **Church.** From 13.7 k units, mover 4's shots reached the ground about 1.8 k short of the
  church's wall. The church stopped at 1 of 25 hit points, and the attacker stood there for
  the rest of the run.
- **Original.** Its projectiles (`MW2_CIF_PROBE_OWNER=4`) climb 13 degrees to the church's
  middle at y 3400, and the church falls at 47 s.
- **Flame object.** Mover 3's target `0x41f` is a task-moved object without geometry. Its stale
  record put it 4.97 k away, so the port's attacker stood in maneuver 0. The original's
  attacker took maneuver 10 and moved, because its record follows the object.

Now `Simulation::index_ground_target_obstacles` sets each record on every obstacle rebuild:
- the record takes the obstacle centre, or the live translation when the chunk has no
  obstacle;
- `NativeAiObject::ray_node` is set only for loaded chunks;
- `validate_object` returns -8 without it.

With this, the GREESCN1 attackers destroy the church, the suburbs and the farm buildings in
sequence, as on the original, and mover 3 takes maneuver 10.

## Weapon records of legless movers (`FUN_10021b80`, 2026-10-25)

`FUN_1003efc0` fills the MEK's weapon pairs into a table of ten records at physics `+0x54`. The
records past them stay dead: `+0x08` = -1, `+0x20` = -1. The count `+0xa8` is the MEK header's
`+0x10`, capped at 10 (`0x1003f65e`).

The mover class table at `0x10180718` holds each class's init. Two of them then overwrite the
count:
- **Class 3** (turrets, dropships), `FUN_10021b80`: `+0xa8` = 10 (`0x10021c14`).
- **Class 7**, `FUN_10021ff0`: `+0xa8` = 0 (`0x10022018`).

The shim's `wn=` field shows it. In PINKSCN1 each `TUR00MPL` turret has 10 records, 4 live
and 6 dead. The RED_SCN1 dropship (`DRP00RED.MEK`, no weapon pairs) has ten dead ones.

Two consequences:
- **Exhausted weapons.** `FUN_10020b50` calls a mover exhausted when it has records and none
  is live, so the dropship is exhausted. `FUN_10014d70` never sends an exhausted mover after
  the enemy its own rules sighted. On the original the dropship's leader event 7 stays posted
  and it keeps state 0.
- **Fire attempts.** `FUN_10023570` tries a weapon `+0xa8` times per attempt.
  `FUN_100417d0` walks only live records of the selected group.

**Fixed.** The port gave both classes the MEK's count:
- The Mirror Cage dropship had no records, so it was never exhausted. It entered state 2/3
  when the player came within about 24 k and steered at the player with throttle and rudder.
- The turrets tried four times per attempt instead of ten.

`Simulation::reset_npc_combat` now pads class-3 movers to ten slots with dead ones and gives
class 7 none. The port's `wn=` telemetry matches the probe.

## The player's think (`FUN_100121b0`, 2026-10-25)

`FUN_1001a530` runs `FUN_100121b0` for every mover in index order, the player (mover 0)
first. It returns at once only for controller `+0x10` == 1. The shim's `ai=` shows 0 for the
player and 2 for AI movers. For the player it does three things:
- **Autopilot.** It runs the autopilot step when `DAT_1008dd9c` is set (`FUN_10013230`).
- **Leader events.** As the team leader it runs `FUN_10014ff0`, which consumes the leader
  event its lancemates' rules post (action 4, `FUN_10014670`). Event 7 (enemy sighted) sends
  the closest-rated free mate after the enemy (`FUN_10014d70`).
- **Contact attack.** Instead of the AI rules, `0x10012214..0x10012243` checks for a contact
  this update (physics `+0xa4`) with an enemy mover (`+0x7c`, alliance 1). Then
  `FUN_100145a0` gives the player's record state 3 against that mover, as a hit by the
  player's own projectile does (`0x10042e18`). The assist rule (`FUN_10012a80`) then makes
  that mover answer.

The original shows these effects:
- the event 7 on the player is consumed within seconds (RED_SCN1, 93.9 to 98.8 s);
- the player's record goes to state 3 against a mover it met (TEALSCN1 216 s, RED_SCN1 139 s).

**Fixed.** `native_ai_think` returned at once for the player, so team 0's leader events
stayed posted and the contact rule never ran. The player's think now runs before the NPC
loop (`Simulation::advance_npc_combat`), with its contact fields synced each update.

## Evasion, rating and designation

`FUN_10020d90` runs as each weapon arms (NPC trigger `FUN_10040ff0`, player group fire
`FUN_10041c90`). The *shooter* needs behaviour bit 2 and `RNG(3) != 0`, and the weapon
must be guided (catalog `+0x18`) or catalog entry `0x15`. The victim is the shooter's
`+0xdc` target, or for the player `+0x14e` when it is a mech. It must be a mech other
than registry slot 0, with no pending mode-4 request. A player shot also needs the
aim point and the target on screen (`FUN_10022f00`, `FUN_1002ea50`; adapted as a
bearing within 15 degrees). The victim then needs `FUN_10020d00(0x41)`.
With `RNG(3) != 0` it probes 5000 units toward side
`((trunc(angle/90)+1) & 3) * 4`, where `angle` is the shooter's bearing from the
victim (`FUN_100209e0`, constants `0x1017b560` = 360 and `0x1017b578` = 1/90). The
direction starts at `RNG(2) ? -1 : 1` and flips once. A clear probe requests mode 11
and stores the side in `+0x180`. `FUN_1001f560` clears that field before mode 11
runs, so the hop always uses the left jet. Otherwise bit 1 requests mode 4.
`FUN_1001f100` runs for every mover from `FUN_10012560`. Non-AI movers keep skill 2 at
0, which clamps to 1, so player shots can trigger evasion.

`FUN_1003f830` (called by the MEK loader `FUN_1003efc0`, stored at `+0x150`) starts
from the MEK's first word (tonnage). It sorts each critical ID into 23 bands by
`threshold < id`, from 5000 (×1) to 9000. Bands 5100/5150 are −60, 5200 is −50,
5700/5800/5900 are ×2, 5850 is ×3, and 5750/8000/9000 are 0. After each of the eight
zones it re-adds every cumulative band count: negative multipliers add
`|m|*count`, positive ones `m*count*tonnage`. It also adds the classified total,
doubled when band 8000 is non-empty. The armor and structure words are integers read
with `FLD float`, so they truncate to zero. Then it adds `DAT_1018e258[weapon ID / 100]`
for up to ten weapon records; that table holds 31 shorts (the Flamer's, index 20, is 4; an
earlier transcription had 260). All arithmetic is 16-bit; `combat_test` compares the port's
values with the DLL bytes.

`FUN_1001d840` (called from target validation `FUN_100138c0` and the control consumer
`FUN_1001a530`) handles navpoint arrival. A player whose navpoint target is within its
radius sets nav `+0x24 & 0x20` and the team bit `+0x26`, then plays sound `0xe7`.
When control `+0x3a` is set (and cleared here), a mech within its `+0xe8` radius +
20000 gets `+0x14 |= 0x20` and team bit `+0x16`. A GT object within its `+0x10`
radius + 20000 gets the same marks. The HUD code `DAT_10180c2c` is 1 designated,
2 too far, 3 already. `FUN_1000a2e0` tests these bits for designate orders.

`FUN_1000a3b0`, the reach and leave orders' distance test, marks a nav the same way. Inside a nav
target's radius (20000 when the radius is under 1), when the team's leader is the player, the
player's mover has `+0x14 & 0x2000` (`0x1000a487`), the nav exists (`+0x00`) and is not yet
marked, it sets `+0x24 |= 0x20` and the team bit in `+0x26` and plays `FUN_10031960(0xe7, 100)`.
`FUN_1001a530` keeps `+0x14 & 0x2000` for the player as for every mover: power case 0 clears it
(`0x1001af42`), case 1 sets it as `+0xa0` becomes 2 (`0x1001b00b`) and case 4 clears it
(`0x1001b089`). A marked nav is one the autopilot passes over (`FUN_10016010`). Like the
autopilot's arrival, then, a reach order's arrival chimes: on Plum Wine at orders 4 and 3 (144.66
and 189.44 s in the original). The port's query had only measured the distance (fixed
2026-10-27). Leave orders' navs have no `+0x00` (type 0), so standing inside one marks nothing.

## Mission end

After the per-team result branch, `FUN_1000b1e0` (`0x1000b2f5..0x1000b338`) handles a team
whose `+0x38` is already nonzero: for the player team (`DAT_101807f8`), with debug mode
`DAT_10184838` clear, no message playing (`DAT_101839cc`) and `DAT_10184848` still clear,
it clears `DAT_10184834` and `DAT_1018481c` and sets `DAT_10184848`. `FUN_100360a0` then
shows "Press CTRL-Q to exit..." and exits (`DAT_1017f098`) 0x71c ticks later or on
CTRL-Q (`ev_f937e69d8709462e98ec713f7d4f807ccefe5344d10e0f87215dcc8c51ef4337`), which also
exits before the prompt ([network observations](network-observations.md)). The
`DAT_1017f5ac` success override is only set by the cheat matcher `FUN_10035940`
(`0x10035bf6`, the `icanthackit` code), ported as
`NativeOrderSystem::set_success_override` (see the cheat table in
`docs/input-observations.md`). `Simulation` applies this after
`NativeOrderSystem::update`, and `mech2 play` runs `Simulation::native_frame` every
frame, so missions now end in the port. What follows the exit (debrief and the shell)
belongs to `MECH2.EXE`/`MW2SHELL.DLL`.

## Adapters and remaining work

- **World rays.** The nonzero-ray path follows `FUN_10010940`: nearest accepted
  hit in registration order, bounds hint, kind-specific box/polygon/terrain
  dispatch, and kind-3/6 sphere-hint fallback. `FUN_10020780` tests only ground
  kinds 0 and 5 against normal Y `bitfloat(0x3f441892)`, or a `0x5x` flag byte.
  A negative self selector excludes every owned mover part; a nonnegative one
  excludes only its own parts. The latter correction is validated against the
  original machine code in 45 bound-sphere ray cases. Zero-length rays take the
  `FUN_10010840` point query. Terrain objects (OBJ flag 0x800 in node word `+2`) are on
  the list: `FUN_10010940` filters only `+2 & 0x100`, and the 0x800 that marks type-4
  nodes is in node word `+0` (type 4's callbacks `0x1000dcf0`/`0x1000dd00` return 0).
  The port had skipped every `+2 & 0x800` object, so AI probes, aim rays and shots
  passed through hills (2026-10-23, YELLSCN1). `+0xa4` comes from collision each update. Mech bodies are
  on the list as posed kind-6 part spheres with OBJL locations (`FUN_10026160`); a
  destroyed mover keeps its located parts in variant-1 geometry (`FUN_100260a0`).
- **NPC models.** NPC weapons fire from their own model's POFO joints, posed like the
  player's. NPC jets drive native airborne motion plus `native_jump_controls` fuel
  and heat.
- **Designation.** Control `+0x3a` is `inspect_target` (`0x1008de8a`), set by
  GAMEKEY INSPECT_TARGET (`i`, command `0x12` in `FUN_10036440`) and mapped to
  `AnalogControlState::designate`. The navpoint arrival test omits
  the mover `+0x20 -> +0xbc != 1` condition. An object is designated within its GT
  record's `+0x10` plus 20000 (`FUN_1001d840`, `0x1001da47`). The only writer of `+0x10`
  is the mission-start census `FUN_1003d450` (`0x1003d506..0x1003d526`): `__ftol` of the
  intact chunk's sphere radius (`FUN_10025930` node `+0x6c` -> `+0x40`), left 0 when the
  chunk has no node or geometry, as for a piece under hidden rubble. The record table is in
  `.bss` and the allocator (`FUN_10040f70`) only counts. The port computes it as
  `native_object_bound_sphere`'s radius truncated, skipping objects under a hidden one.
- **Evasion.** The player-shot screen-projection tests are approximated by the
  15-degree bearing test.
- **Mission status.** With MTBL orders bound, the HUD mission status follows the
  player team's `+0x38` result. The OBJL `MissionManager` remains the adapter only
  for scenes without orders; note that native `OBJL` chunks are mech part-location
  records (`FUN_10026470`), not mission objectives, so that adapter's source is suspect.
- **Player targeting.** The player's `+0xdc` is native: `FUN_1001a530` target bytes,
  `FUN_1001cfd0` cycling with the full validator filters, sensor gates from GPS `+0x1a`
  and GT `+0x14`, `AFFL` object teams and `DAT_10180c30`; details are in the
  [combat observations](combat-fidelity-observations.md). The AI-side validators gained
  the alliance/objective filters, and object hits now terminate `cycle_target`.
- **Reports.** Lance completion radio callbacks now feed the simulation queue.
  Visible MTBL order results and mission results enqueue their native text once,
  at `FUN_100306b0` priority 80. See [cockpit message observations](cockpit-messages-observations.md).
  The voice-disabled path is implemented; voice asset resolution/playback and the
  original two-slot HUD text renderer remain separate work. Designation feedback
  (message `0x14` for code 2, the identification messages `0x0e..0x10`) is issued by the
  target MFD `FUN_10021110`, which belongs with the milestone 6 HUD. Enemy power-up
  (message `0x1a`) is connected. Static navpoints apply `FUN_10025140`. Inside a `BLK` it
  transforms the record's x/z by the block's world matrix (`DAT_10181e48`, set by
  `FUN_10024dc0` and restored by `FUN_10025080`). No shipped mission has a NAVP inside
  a block, so the coordinates are unchanged.
- **AMY_SCN1 behaviour.** With a stationary player, the first star closes, runs
  modes 0–3 and 7, fires and destroys the player in about a minute. The second star
  holds. This run is a reconstruction; there is no original-game capture to compare
  it with.

## Continuation validation

The source review found the earlier state-3/avoidance/rating/mount TODO list was
already implemented by the external Claude work. This continuation preserves
those systems, fixes owned-part filtering and connects radio/order reports.
`native_ai_test` exercises a real task-completion callback plus the Amy simulation:
a first-star elimination produces exactly one objective success report. This is
reconstruction integration evidence, not an original-game combat capture.

## Mission-start placement (`FUN_1000a1c0`)

GPS records carry no position, and `FUN_1003ddc0` (called after loading) is an empty
loop. `SimMain` places the units (`0x1000957c..0x100095b0`): for each team it calls
`FUN_1000a1c0(team record 0x1013bdd0 + team * 0x3c0a, team)`.
- **Drop nav.** The record's `+0x128/+0x129/+0x12a` are the drop order's (order 0,
  type 0x10) bound-target count, first index and category. With at least one target, a
  navpoint category (1) and an index below the nav count, the position is the nav's
  x/y/z (`0x10117f08..`) and heading (`+0x14`). Otherwise it is (0, 0, 0, 0).
- **`FUN_10019190(team, x, y, z, heading)`** needs a leader (`FUN_10019350`). It sets
  the leader's `+0x50..+0x60`, then walks every object of the team.
  - `FUN_10019280` gives the leader its own position.
  - It gives each other member its FTBL slot offset (`DAT_101125c0/e0`) through the
    leader's world matrix, with the slot's absolute heading (`DAT_10112600`).
  - Every member gets the nav's y. The node is moved with `FUN_1000fec0`/`FUN_1000ffe0`.

The port runs this in `Simulation::place_teams_at_drop_navs` right after the orders
load. AMY_SCN1's leaders land exactly where the former NAVP-slot heuristic put them;
the wingmen now take their formation offsets. In RED_SCN1 one team has no navpoint
drop target and starts at the origin, as in the original.


## Scripted playthroughs (port harness, not an original feature)

`mech2 play --ai-pilot` lets the native AI fly the player so a mission can be played
start to finish headless. The original has no such mode. `bind_native_ai` marks the
player's mover as AI-driven. `native_ai_think` then runs `FUN_100121b0` for it as it
would for an NPC, and `Simulation::ai_pilot_controls` translates the mover's control
record (`+0x4c`) into the player's analog controls:
- throttle ×64, negated by the `+0x2f` reverse byte;
- rudder /1024;
- jets;
- torso azimuth/elevation toward the current target.

The player's own weapon path then fires. The trigger is pulsed because
`native_player_weapon_controls` latches it. It fires only when the target bears within
6°, the ray is clear and the heat is below critical − 15.

The harness adds three things that are not in `FUN_100121b0`:
- a retarget to the nearest live enemy mech once the target is destroyed or lost
  (`0x1000`);
- a direct walk toward a lost target beyond sensor range;
- when the walk is blocked, a second and a half in reverse and then a three-second turn,
  alternating left and right between detours (a fixed right turn spun the Dragon against a
  Proving Grounds obstacle for the rest of its run once the NPCs' jet damping was corrected).

`--enemy-star MEK[,MEK]` writes the shell's enemy lance (`en01..05star.bwd`, skill 6..2)
the way `MW2SHELL.DLL` `FUN_10001d73` does. The disc's `EN0xSTAR.BWD` carry stale MEK
ids, and with them Proving Grounds has no enemies.

`tests/scripted_mission_test.py` plays four runs to a "(mission over) success" exit
within 40000 ticks, with the player alive:

| Mission | Player mech | Enemy lance | Result |
| --- | --- | --- | --- |
| AMY_SCN1 | MDG00STD | mission stars | success at tick ~1760 |
| AMY_SCN1 | TBR00STD | mission stars | success at tick ~1380 |
| PROVSCN1 | MDG00STD | `jnr00std` | five sequential waves; success at tick ~4300 |
| PROVSCN1 | DRW00STD | `ktf00std` | five sequential waves; success at tick ~5450 |

These runs are deterministic. Some fights are lost. A Mad Dog against the
`mdg00std,nva00std` lance is destroyed in wave 3, as a human pilot might be.

## Decompile review of the AI module (2026-10-22)

Every routine `native_ai.cpp` cites was decompiled again over the shipped `MW2.DLL`
(`evidence/ai-ledger.json`) and compared line by line with the port. The state machine
(`FUN_100121b0`, `FUN_10012280`, `FUN_10014290`, `FUN_10013c20`, `FUN_10013b10`, the
`0x1017ffb8` state table and the `0x1017fff0` / `PTR_LAB_10180010` condition and action
tables), the lance code (`FUN_10014ff0`, `FUN_10014d70`, `FUN_100149b0`, `FUN_10014d10`,
`FUN_10014b90`), the target searches (`FUN_100130a0`, `FUN_10013150`, `FUN_10013290`,
`FUN_10013ee0`, `FUN_100140d0`), the sensor validation (`FUN_1001d840`, `FUN_1001cfd0`,
`FUN_1001d1d0`, `FUN_1001d380`, `FUN_1001d600`), the maneuver machine (`FUN_1001ed10`,
`FUN_1001f300`, `FUN_1001f560`, `FUN_1001f7d0` and the thirteen mode handlers) and the
obstacle walk (`FUN_10020490`, `FUN_100207b0`, `FUN_10020940`) match the port except for
the items below, which are now ported:

- **The obstacle side (2026-10-23).** `FUN_10020940` takes the side from the hit node's world
  sphere centre (`+0x34..+0x3c`) relative to the mover, whatever the node is; the port had used
  the hit mover's or GT's record position, and a building's side followed the heading alone.
  `NativeAiRayHit::center` now carries the node's centre. The player's AI record also takes
  its velocity (`+0xf4`), from which `FUN_10020490` sizes the autopilot's probe.
- **Jets in every state.** `FUN_10013580` (states 2, 4..8 and 10) calls `FUN_100203c0`
  between the validation and the engagement range: a mover falling faster than 13.73
  units per tick below 20000 fires its jets, and one descending slower than 12.12
  releases them. The port only did this inside the state-3 maneuvers.
- **Jump-in and DFA selection.** `FUN_1001f300` cancels mode 4 when the *signed*
  relative bearing exceeds the torso limit (`0x1001f44d`, `fcomp` with no `fabs`), and
  cancels mode 5 (death from above) when object `+0x78` (ground contact) is set
  (`0x1001f47a`). The port used the absolute bearing and the inverted ground test, so a
  mech on the ground could pick DFA and one in the air after a jump-in could not.
- **Peek (mode 9).** Phase 0 of `FUN_1001ff90` keeps the jets on (and stays in phase 0)
  while `FUN_10020d00(0x28)` and `FUN_10020360` (target mech above and hidden) hold.
- **Reactor shutdown states.** `FUN_10013c20` writes mover `+0xa0 |= 3` on entering
  state 10 or 11, and `+0xa0 = 0` on the next state entry made with `+0x14 & 0x10` set
  (the flag states 10/11 and power state 3 set). `NativeAiWorld::power` carries both
  writes; the sim applies them to the unit's power state (`request_unit_power`). Doors are
  exempt because `FUN_100221f0`'s switch (`0x100223c7`) returns every state to 2 in the
  same frame. Lance activation with a navigate/hold order (`0x400`, `0x800`) or the drop
  order (`0x10`) therefore shuts the team down until the order changes, as the original
  does.
- **Order type 0x1000.** `FUN_10014ff0` calls `FUN_10044750` (the Enolagay effect) on the
  member it assigns, then orders state 0. `NativeAiWorld::nuke` reaches the sim's
  `nuke_mover`, shared with the cheat. No shipped MTBL uses the type.
- **Condition 6.** `FUN_10013520` reports radio message 5 through `FUN_10030600` when the
  team's leader is the player.
- **The player's walk.** `FUN_10020490` arms the player's recheck at `now + 10` (not 90 or
  181). When only the edge probe hit, it writes `+0x180` to the record's throttle.
  - `FUN_10016010` saves the record's throttle in `+0x180` only on a frame without the walk
    (`0x100161c8`), after putting `+0x180` back on the first such frame (`0x100161ab`).
  - So `+0x180` holds the last clear frame's throttle, 0 if the walk began with the
    autopilot (2026-10-24, course 1's 82% speed plateau).
  - The keyboard rewrites the record each frame, so the walk's 0 or 1/256 lasts one frame
    in four.

Verified constants and tables: `DAT_1017ffa8` = 1 (`FUN_10012f60` in state 2 returns only
an unengaged target), the six `FUN_10014b90` order tables at `0x1017fe28..0x1017ffa8` are
byte-identical, and the `FUN_1001f100` maneuver tables (`0x10181170` mech, `0x101812a8`
jump-capable, `0x10181260` / `0x10181278` / `0x10181290` for the other kinds) match the
port's rows, including the 13 - 7 = 6 rows the first draw may pick.

Left as the original has it: `FUN_10012280` indexes `0x1017fff0` with the condition type,
whose entry 0 is null (the port treats type 0 as "no condition"); `FUN_100149b0` reads
the aggression byte from the order slot before the table when a team has no current
order (the port uses 0); `FUN_100140d0` leaves its mask uninitialised for order types
other than 1, 2, 4, 8, 0x100 and 0x1000 (the port uses 0). Object `+0x7c` is -1 except on
an update in which `FUN_1000bd50` met another mover (`0x1000be38`, the peer's index), so
`FUN_1001f560`'s mode-10 test ("blocked, the last maneuver was 10 and no mover is in the
way") takes the short 0x2d4-tick retry only for terrain and objects; the port carries the
peer as `contact_mover`. `FUN_1001cfd0` sets control byte `+0x42` when the
player cycles to a non-navpoint target on autopilot; the port's autopilot reselects a
navpoint directly (`FUN_10016010`), so the byte has no separate reader.

## Condition 3's navpoint range (2026-10-25)

With parameter 0, condition 3 (`FUN_10012fe0`) passes `FUN_100130a0` the limit
`ftol(FUN_100138e0(set) * 0.01f)` (`0x10012ff8..0x10013003`): the engagement range stays on the
x87 stack, so the product is 219.999995 for a 22000 navpoint radius and truncates to 219, a
21900 limit. The port had multiplied in float, which rounds the product to 220.0. The
approach handlers' throttle (`FUN_10013950`) still drops to 0 inside the full 22000, so the
original's aircraft spend a few frames at throttle 0 before the rule fires. On Umber Wall the
team 4 follower (mover 9) then cycles between follow (5) and the order's state 8 on every
update (the rule, then `FUN_10014ff0` assigning it back), so whatever throttle the last handler
left is what it keeps: 0 in the original, where it hovers at its formation point, and 0.0125
in the port, where it flew on and climbed. The shim's `MW2_CIF_TRANSITION` log of every
`FUN_10014290` call shows the cycle from tick 8392 with throttle 0 (the port's starts at 8393).

## Target metrics through the heading table (2026-10-26)

`FUN_1001d1d0` (navs), `FUN_1001d380` (movers) and `FUN_1001d600` (objects) record the metrics
`FUN_1001dc40` returns, not the Euclidean ones:
- +0xd4 is the table bearing (`FUN_1002f180`).
- +0xc0, the horizontal distance, is the larger axis divided by the table sine (`FUN_1002f090`)
  of that quantized bearing.
- +0xd8 is the table elevation over that horizontal.
- +0xc4, the slant distance, is the horizontal over the table cosine of the elevation.

The port took `sqrt` lengths. The shim's per-frame `hz=` field on Mirror Cage shows the
difference. Between 141.5 and 141.9 s mover 4's +0xc0 to the player rose about 23 a frame while
the Euclidean distance rose about 10, and it fell back 55 to 69 units every six frames or so, as
the bearing crossed a table step. `native_bearing` reproduces +0xc0 within 2 units on 2975 of
2998 frames, where `sqrt` is 17.8 off on average.

The snaps matter to `FUN_10020bc0`, the closing rate of maneuvers 2 and 3 (`FUN_1001fdc0`).
It divides the frame's change in +0xc0 by the frame's ticks. A 69-unit fall over a 2-tick frame
reads 34.5 a tick, which puts the end distance at `34.5 * 0.12987 * 8000` = 35.8k, so mover 4's
weave ended at 28.9k after 2.3 s.

With smooth distances the port's maneuver 2 ran 25 to 46 s, all the way in to 8k, in five of
eight Mirror Cage runs. That put mover 4 within 20k of the player for longer and gave the
player about twice the original's hits (port median 54 by 160 s over 19 steps, original 25.5
over six runs). The original's maneuver 2 lasted at most 12 s, or
until the order change at 129.7 s. `set_metrics` now takes `native_bearing`.

Hits on the player in 60 to 160 s on Mirror Cage after the change, against the six original
runs of the current script:
- Time with mover 4 within 20k: median 40 s over seven port steps, 34 s in the original.
- Hits while within 20k: 0.79 a second against 0.29.

Mover 4's fire attempts and their zero draws match (about 500 and 25% in 100 s on both sides).
Fewer of the original's zero draws reach the line test (0.45 against 0.56), and fewer of those
pass it (0.54 against 0.70). Each of the original's ratios spreads widely over its runs (0.21 to
0.66 and 0.39 to 0.72), and neither difference is significant on these samples. The remaining
excess (median 40 hits by 130 s against 18) is left open.

Which way the steps go decides whether they end the maneuver (2026-10-26). In both games the
error of `+0xc0` against the Euclidean distance is a sawtooth of about ±20 at 12k to 18k. While
the bearing to the target grows it drifts down and jumps up by about 40. While the bearing
falls it does the reverse, and only then does a jump read as closing speed. Examples:
- Original run orig-1: from 82.5 s mover 4's maneuver 2 saw only upward jumps for 13.6 s. It
  ended at 96.078 s on the first downward one (-48 in a 2-tick frame, rate 24, end distance
  24.9k).
- Port run pj-5: the bearing rose from 280 to 313 degrees for 49.5 s and the maneuver
  never ended on a jump.

`MW2_CLOSE_TRACE=1` prints the port's maneuver 2/3 test each update:
`close now= m= man= el= hz= last= end= done= target= d=dx,dz`. The original's per-frame probe
gives the same numbers from `hz=` and the tick. With eleven original runs the excess above
mostly went away; most of it had been the six runs' small sample (`docs/gameplay-comparison.md`,
"Mirror Cage's hits, continued").

## The controller byte and the player team (2026-11-10)

GPS `+0x0e` goes to mover `+0x10` (`0x1003d14f`). The AI module tests it in four places:
- `FUN_100121b0` returns at once for 1. For 0 it runs the autopilot, the leader's events and
  the contact attack (and `FUN_100145a0` acts only for the local player's mover outside a
  network game); only 2 runs the rules and the state handlers.
- `FUN_10012560` gives the ranges, the skill and the first AIT table only to 2;
  `FUN_10012a00` leaves only a 2 in the inactive state 12; `FUN_100149b0` orders only 2s.

The same loader case stores the star of every record whose byte is 0 in `DAT_101807f8`
(`0x1003d0d1..0x1003d0e6`, 0 for a star past 15). The last human slot's star is therefore
the player team: the one `FUN_1000a590` and `FUN_1000a780` report for and whose `+0x38` ends
the mission. The local player's mover is still mover 0 (`FUN_10032480`: the player number
less one).

All 54 single-player missions have one 0 (the player) and 2s. The disc's `EN01STAR.BWD` has a
0 (a Mad Dog, the star's leader) and a 1 (a Nova), and the ten Trials of Grievance include it
until the shell rewrites it for a chosen enemy star. Launched with it, the original's probe
shows the player team 1, mover 3 without AI state or table, mover 4 with flags 0x40 and table
slot 2 set by its leader's events and no state, neither moving; COLB, EDAM, GOAT, RICO and
WHIZ are over at once (team 1's order 0 has succeeded and nothing else is live) and exit at
ticks 2094 to 2166.

The port read the byte as "the player or not": both movers took AI and walked at the player,
team 0 stayed the player's, and its orders' bars covered the frame. `NativeAiMover::controller`
now carries the byte, `NativeAiMover::ai` is `controller == 2`, and `bind_native_ai` takes the
player team from the last human slot. Tests: `native_ai_test` (`controllers`,
`gps_controllers`). Evidence: `evidence/ai-ledger.json`.
