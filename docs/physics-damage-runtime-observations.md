# Component criticals, ammo explosions and destruction

Static target: ATI `extracted/MW2.DLL`, SHA-256
`c0509cefd31887301bd86ef8cca748211af224d9cce1a40cf87d2da6e942a739`.
REA/Ghidra 12.1.2, analysis profile
`17fae9135c0f647ce7271e2b74936949ebe245320c1606a223c86bce0b2b7bed`.
These are static observations and a clean-room implementation; the original
executable was not run and no frame-for-frame equivalence is claimed.

## Evidence locations

Ignored raw bundle: `scratch/rea-damage-runtime-completion.json`, 12 records,
11,445,097 bytes, SHA-256
`e523641d417f979d867bc9e15539332177d7748aae77578eb3e19c0d4c1eb0ed`.
Open the target with provider `ghidra` and repeat the queries below. The bundle
also contains a `0x100181f0` query resolving to an unrelated cockpit function;
that record is not used for the conclusions below.

| Operation/query | Evidence ID | Used observations |
| --- | --- | --- |
| `analyze_function`, `0x10016220` | `ev_148771b342febf3c9aca43a7c9f898987ee9702a714ecf195d76250030b27969` | Heat ammo scan and destruction fallback |
| `analyze_function`, `0x10016690` | `ev_0054bcf5c83c96b1eb0a2b6891c5d3102d59dafaf9c1e4cd9b58b2a365801d14` | Accepted destruction, attribution, flags, phase and bookkeeping |
| `analyze_function`, `0x10016bc0` | `ev_fddf44033bf3bc90cb7624a867b94bab3e144f99a347474eab83a6461c89e7ea` | Component removal, ammo and subsystem effects |
| `analyze_function`, `0x10016a50` | `ev_584324d0cef09f0e6478e18d5f5de6967aa623d0b97181371b27c43101666a81` | Zone removal and destruction cascades |
| `analyze_function`, `0x10016a10` | `ev_5d11b6a80a9e102d38fe07603bd34da531ab9602832eec67dd4c20daf98feec4` | Remove every slot silently during zone loss |
| `analyze_function`, `0x100175d0` | `ev_63c362380cae531f1b99d72360a0d29dc1d67ade303ae8accac22936ef6022a4` | Armor/internal overflow, critical RNG and hit distribution |
| `analyze_function`, `0x1001e940` | `ev_b4742fc73f94732d5ce1170cd633e37b87154c7a00ed25706cf0ef6ec6e0a26b` | 26 cockpit instrument RNG calls |
| `analyze_function`, `0x1003efc0` | `ev_845aaa5f1831ec6381432c6ec041000b422c10cbf288748ad0a421748b52468e` | Native loadout, per-bin rounds, damage and item binding |
| `analyze_function`, `0x1003f830` | `ev_724d18a2a941598b630ec0eb2d052b7a684b6d81f0074bbbfdfb4c0707c0cdfe` | Original zone slot count is used by validation |
| `analyze_function`, `0x10041510` | `ev_689f97e7720b14911319a6ff20113f4016e89db6b3f2003f08014443952789ac` | Per-projectile ammo decrement and bin cursor handoff |
| `read_bytes`, `0x1018e9b8`, length 2728 | `ev_991a9fd6272340334cf96546eb27a1cf803965d973a447fa4ac89ae0d88df74d` | Complete 31-entry volley/ammo/damage constants |

## Preserved native state

`MechLoadout` now retains the exact 8 by 12 unsigned critical-slot arrays,
per-zone live slot counts and flags, equipped weapon instance IDs, and ammo-bin
to weapon-instance bindings. Native zone order is HD, LT, CT, RT, LA, RA, LL,
RL. Runtime critical removals compact the selected zone's list; repeated slots
for the same component remain distinct removals. Decode rejects negative counts
or counts above the physical 12-slot capacity.

`NativeDamageState` owns mutable armor/internal values, compact slot lists,
individual bin rounds, aggregate weapon rounds and enabled state, cooling,
movement multiplier, jet state, destruction flags and attacker/timer/phase state.
`native_component_critical` changes these values, rather than returning only a
suggested damage decision. It accepts the shared `NativeRandomSequence` so
critical, cockpit and material-slot draws consume the caller's actual sequence.

Corrections to earlier equipment labels: the native 5000-series enables MASC;
7000-series removals reduce installed jet count and acceleration. The labels
calling 5001-series items jump jets in earlier weapon notes should not be used
to bind this runtime. Engine group 5800 disables all jets, as well as reducing
the movement multiplier. Hip/upper-leg/lower-leg/foot groups 5500/5550/5600/5650
and gyro group 5850 apply the established exact movement decrement and floor.
Sink group 6000 subtracts the fixed native `0.000762939453125` from the stored
per-tick dissipation, independent of the original initialization coefficient.
A positive value can become negative on this subtraction; the next removal
clamps a nonpositive stored value to zero, matching the branch order.

Weapon criticals disable the matching instance. Cockpit group 5750 requests
destruction for the player or host-owned object. Life-support group 5900 does
so only with the explicit native `DAT_1017ee04` gate. Arm components invoke
the cockpit instrument helper with threshold 2; sensor group 5700 uses threshold
5. Each player call draws `RNG(10)` for all 26 instruments. Material groups
8000/9000 reroll one slot with `RNG(current_slot_count)` and execute that removal
silently; they do not recursively reroll indefinitely.

## Ammo selection and damage

Heat selection scans zones then slots, skips zone flag `0x2000`, and selects
the first ID greater than 10000 whose linked weapon's aggregate rounds remain
positive. A selected bin need not itself retain rounds: eligibility checks the
weapon aggregate. No candidate falls back to destruction. `DAT_101808f0 == 0`
suppresses the complete scan/fallback.

The critical dispatcher has a stricter boundary than that selector: its ammo
branch requires `component_id / 100 > 100`. Therefore IDs 10001 through 10099
can be selected by heat but fall through the component branch and simply lose
one critical slot. The reimplementation preserves this observed LRM20-bin
boundary quirk instead of normalizing it to a generic ammo explosion.

For an actual ammo critical, native aggregate weapon rounds decrease by all
remaining rounds in that bin, and the bin becomes empty. If aggregate rounds
become exactly zero the weapon disables. Unless removal is silent, internal
structure in the selected zone loses `remaining_bin_rounds * base_damage`;
armor is untouched. A negative internal value invokes zone destruction, while
an exactly zero result does not. The optional `DAT_1018033c` gate additionally
enters phase 5 and calls destruction for a locally owned object.

Native bins store projectile rounds: an LRM20 bin contains `20 * 6 = 120`,
not six rounds. The prototype public weapon API retains trigger counts.
`native_set_weapon_ammo_triggers` and `native_weapon_ammo_triggers` bridge this
representation with catalog volley factors. The setter reproduces the native
empty-bin handoff from `FUN_10041510`: when the current bin is already empty,
that shot decrements aggregate ammo and advances the bin cursor without taking
a round from the new bin. Consequently per-bin and aggregate totals can differ
at a boundary; the implementation does not silently repair this native quirk.
Explicit replenishment updates the aggregate without inventing physical bins.
Full projectile volley scheduling remains outside this adapter.

## Zone and terminal consequences

`native_destroy_zone` sets the native zone flag, zeros structure and silently
removes every remaining critical. Side-torso loss destroys its arm, then clears
the torso's native destruction flag again. Center-torso loss cascades to arms,
side torsos and head. The first leg loss zeros the movement multiplier and sets
equipment flag `0x20`; the second leg loss cascades to head/center torso and
destruction. Arm loss alone is nonterminal.

`native_apply_damage` handles native front/rear armor, structure overflow and
critical RNG. Native damage zone 3 first draws `RNG(3)` to distribute a torso
hit among zones 2, 3 and 4. Structure exposure redraws `RNG(5)` for each loop
condition; it is not a single sampled number of critical attempts. Each attempt
draws `RNG(100)`, accepts values below 20, treats value 12 as zone destruction,
and otherwise selects one current slot. Armor carries the loader's difficulty and
ownership multiplier (below), and the damage level divides it out again
(`0x10017810`: `15 - trunc(3 x (armor / divisor + structure) / capacity)`, the player's
branch multiplying by 3 before the capacity division and the other branch after it;
the divisor is `DAT_10180344` for the player and `DAT_10180340` for every other mover).

### Record build: capacity nibbles and armor multipliers (`FUN_1003efc0`)

`FUN_1003efc0` copies the MEK's eight 40-byte zone records to the mover (`+0x58`) and
converts armor, rear armor and structure to floats (`0x1003f2ec`). Each zone's flags word
`+0x26` keeps only the MEK's high byte; the low byte becomes two capacity nibbles,
`trunc((armor + structure) x 0.2)` (`0x1017c4c0`), clamped to 0 below 1 and to 15, front
in bits 0..3 and rear in bits 4..7 (`0x1003f305..0x1003f36b`). The shipped MEKs carry
`0x0001` there, so the nibbles are never the file's. `initialize_native_damage` computes
them.

At `0x1003eff4` MW2DIF `+5` selects three multipliers: byte 0 sets `DAT_10180344`
(player) 4, the friendly factor (`[esp+0x20]`) 3 and `DAT_10180340` (others) 1; byte 1
sets 4 / 3 / 3; byte 2 sets 4 / 4 / 4. Any other byte leaves the globals as they were.
After the nibbles (`0x1003f374..0x1003f3ba`) every zone's front and rear armor is
multiplied: the player's by `DAT_10180344`, a mover whose `FUN_10019400` alliance is 0
by the friendly factor, every other mover by `DAT_10180340`. Structure is not scaled.
`native_armor_scales` / `native_scale_armor` port this; the simulation applies them when
the mission binds (`bind_native_ai`), when a record is rebuilt (`restart_player`,
`respawn`) and again if the difficulty config arrives afterwards. Unbound harness
simulations keep MEK armor. The HUD paperdoll (`native_paperdoll_palette`) and the
network DA levels divide by `DAT_10180344` as before.

`native_destroy_mech` rechecks player immunity and object flags `0x6`, records
attacker, zeros the shared timer and sets both inactive flags. It normally sets
phase 4, preserving native player phase 5 under the documented gate. Only the
first accepted destruction emits its bookkeeping events. Group, target and
network delivery use returned events so the caller can update its real registry.
This does not claim the original scoring matrix, group-leader election, all
radio messages or multiplayer protocol are implemented by this pure module.

Audio events retain the native sound/message ID and dispatcher virtual address.
Ammo explosions request native visual effect 7 (`FUN_100433b0`) with the damage
zone. The consumer must resolve that zone's model joint, fall back to joint 3,
and suppress delivery if neither exists. Events describe requests, not observed
audio playback, model rendering, instrument UI changes or network messages.

## Integration and validation

Initialize this state once from the decoded loadout with the selected thermal
cooling rate. Before a damage operation, synchronize the live health, power
phase/timer, jet state, movement multiplier and weapon trigger counts. Use
`native_heat_ammo_explosion` for the existing thermal ammo decision and
`native_destroy_mech` for the thermal destruction decision. Copy the changed
native zone values, jets, movement/cooling, enabled weapons and ammo back to
their runtime owners after the operation. Route every emitted `Destroyed`
event through the mission/group/target adapter once; do not add a second generic
damage packet, which would apply the explosion twice. Persistent slot and bin
state must survive each update rather than being recreated from the loadout.

Standalone `native_damage_test` passed strict C++20 Debug, `-DNDEBUG -O2`
Release, and ASan/UBSan builds, with `-Wall -Wextra -Wpedantic` and no warnings.
Checks remain enabled under `NDEBUG`. LeakSanitizer is disabled for this host's
ptrace restriction; no leak coverage is claimed. Cases cover exact slot metadata,
native ammo factors and handoff, selected component removal, jets/sinks/mobility,
material rerolls, 26 cockpit draws, first-eligible selection, bin exhaustion,
internal-only explosions, exact-zero and ID-boundary quirks, torso/arm/leg
cascades, immunity/inactive gates, terminal attribution/timer/phase, rear armor,
torso hit distribution and repeated critical-loop draws. Project integration
and real-asset corpus checks are reported separately by the parent validation.

Remaining evidence gaps: original-game runtime recordings, every native RNG
consumer's global ordering, projectile volley scheduling, visual/audio/UI delivery, scoring/group-leader
election, salvage/ejection and remote object/network lifecycle. Static coverage
of these functions does not by itself close milestone 4.
