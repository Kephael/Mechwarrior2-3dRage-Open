# Reactor commands, startup and excess heat

Static source: ATI `extracted/MW2.DLL`, SHA-256
`c0509cefd31887301bd86ef8cca748211af224d9cce1a40cf87d2da6e942a739`.
Addresses are PE virtual addresses. REA/Ghidra 12.1.2 observations below are
decompiler/instruction evidence, not recorded execution of the original game.

## Evidence locations

Raw evidence is deliberately ignored at `scratch/rea-power-continuation.json`:
12 records, 12,240,744 bytes, SHA-256
`571974334d8a950dd3881850e60e6ec5b72eaa23b66768e319325c0b504aa3de`.
Reproduce with `open_binary` for the DLL using provider `ghidra`, then
`analyze_function` with the selectors below. Two interior selectors resolve to
the same manual-command function; this is not evidence for two implementations.

| Query selector | Canonical function | Evidence ID | Coverage used |
| --- | --- | --- | --- |
| `0x100368af` | `0x10036440` | `ev_ff4f47ca64d7823692cccff27f077822d0be5c0eca8d344eecf27c5f1888e28e` | Discrete power command cases |
| `0x1001b41d` | `0x1001b1a0` | `ev_0bc7c8a5e872d97e3c415e13cbc362feb3718b34231d6d4293857a6efc9f1729` | Manual shutdown/startup latch |
| `0x1001b478` | `0x1001b1a0` | `ev_f9ad9c313ffbeac8aa0eeef66ed0e371981d403ddf371d19843ce0fa5425d923` | Same containing function, second selector |
| `0x1001a530` | `0x1001a530` | `ev_49d1e688e1eafbae5287fe0a48f771db96a486abcf7914ad4d1c996ea53d13d8` | Startup switch after thermal processing |
| `0x1001e7e9` | `0x1001e610` | `ev_fa45f268022b591006753cc82a29480ad5151ccff63722291aed21f87d8dd02e` | Cockpit override consumption |
| `0x10016360` | `0x10016360` | `ev_a711d46406a27ed2b0eed15c88e12aa3e4d65bd53cb37f2765b1cc3ebfd2981f` | Shared timer and excess heat gates |
| `0x10016220` | `0x10016220` | `ev_148771b342febf3c9aca43a7c9f898987ee9702a714ecf195d76250030b27969` | Ammo selection and destruction fallback |
| `0x10016690` | `0x10016690` | `ev_0054bcf5c83c96b1eb0a2b6891c5d3102d59dafaf9c1e4cd9b58b2a365801d14` | Inactive/destruction outcome and immunity |
| `0x1003b6f0` | `0x1003b6f0` | `ev_bc94ba689adb9992fc85a85ebc654f58c70fd404734e12298531bdb6ca13bfaf` | Bounded table RNG |

Additional records: string search `STARTUP_MECH`
`ev_b96f392a3ca7639d454670dd19513c74abaac480e73d3af887693ef4f7b64713`;
`xrefs` to `0x101808ec`
`ev_2fd2b2b05e48fe5ffb3f3c7390ab7d23cbbd52e7a69d94dd750ad8e50fb72b35`;
`xrefs` to `0x10184824`
`ev_f6c887cd7f778808d535deda847da302a7e8f996f0afa2b2dd8551cb951185bc`.
The latter references led directly from the manual-control globals to command
cases `0x3d`, `0x3e` and `0x40`.

## Observed state transitions

Mover `+0xa0` has startup-requested state 0, starting state 1, operational state
2 and reactor shutdown state 3. Terminal states 4/5 and self-destruction state 7
also exist; the helpers in this change do not model those states.

Both `STARTUP_MECH` (`0x3d`) and `SHUTDOWN_MECH` (`0x3e`) perform exactly the
same toggle: command global `0x101808ec` becomes +1 when the mover is in state
3, and -1 otherwise. Their names do not mean forced startup versus forced
shutdown. Command processing in `FUN_1001b1a0` consumes these requests:

- A -1 request changes any supported non-3 state to 3 and clears the request.
  It does not rewrite the shared timer at mover `+0x8c`.
- A +1 request is accepted only in state 3, with thermal pending flag `0x4`
  clear or override flag `0x8` set. It changes state 3 to 0 and clears the request.
- A blocked request remains latched; it is not discarded each update.

The switch at the end of `FUN_1001a530`, **after** `FUN_10016360`, converts state
0 to state 1 and writes `now + 1086 + RNG(362)` to `+0x8c`. It also starts sound
and changes an object flag. State 1 changes to 2 only when this deadline is
strictly less than the current tick. The comparison is a signed absolute clock
comparison; it is not the elapsed-time subtraction used in thermal shutdown.
At 181 ticks/second startup takes 6 seconds plus 0 through 361 ticks, followed
by the strict deadline crossing.

**Missions start powered down.** The mech class init (`0x1001b4d0`, from
`FUN_10018d30` through the class table `0x101806b0`) never writes `+0xa0`. The restart
reset `FUN_10019460` writes `+0xa0 = 0` (`0x1001954c`). Every mech therefore starts a
mission in state 0 and powers up through state 1 before moving or firing.

The recorded original audio confirms this:
- The player's own MECTURX2 (0xf7) plays at once.
- MECBSYRX (0xce) plays only when the player reaches state 2. `FUN_1001e990` would
  play it on its first pass if the mission started at 2.

In case 0 (`0x1001af76`), a mover whose team alliance (`FUN_10019400`) is 1 (hostile)
plays NONPSTRT (0x104) only while the player is online (`+0x15 & 0x20`). Any other
mover, the player included, plays MECTURX2 (0xf7) at its position, halved outside the
cockpit view.

`Simulation::set_mission_power_up` enables this for the play path (player and NPCs).
Component tests keep their already-operational fixtures. Automatic thermal restart changes 3 to **0**,
so it follows the same startup sequence. Cooling remains doubled only in state
3, not in states 0/1.

Override command `0x40` sets global `0x10184824`. `FUN_1001e610` consumes it for
the player cockpit when its outer cockpit/object gates allow processing. It
sets thermal bit `0x8` only when state is not 3, thermal pending bit `0x4` is
already set, and bit `0x8` is clear. A second press does not toggle it off.
The request is cleared after this check. It cannot rescue a reactor that has
already reached state 3. Existing `heat <= 65` cleanup clears the override and
pending flags together. Warning sounds and the cockpit's broader draw gates
are separate from the pure power helper.

## Heat above 100

The `heat > 100` branch does not schedule a new shutdown by itself and does
not reset `+0x8c`. Pending shutdown processing still runs before this branch.
Player damage immunity (`config +1 != 0`) bypasses the excess-heat outcome;
NPCs do not inherit this player-only immunity.

Without override, elapsed time strictly greater than `0x11ad` (4525 ticks,
25 seconds) from the current shared timer calls `FUN_10016690`. Because this
timer also holds warning/shutdown times and startup deadlines, it is not a
separate timer started on first crossing of heat 100. These thermal comparisons
use signed 32-bit subtraction: a future startup deadline yields a negative
elapsed time and must not be interpreted as an enormous unsigned duration.

With override, a nonzero frame tick count asks `FUN_1003b6f0` for
`RNG(4000 / elapsed_ticks)`, using integer division. Results below 3 call
`FUN_10016220`; other results do nothing. A zero tick count skips the draw.
For elapsed ticks above 4000 the bound becomes zero and the original RNG's
integer modulo is invalid; the reconstruction explicitly reports that unsupported
clock step rather than inventing a clamp.

`FUN_10016220` scans native zones in ascending order (8 zones, one-based damage
zone numbers), skips zone flag `0x20`, then scans equipment slots in order. A
slot ID greater than 10000 is matched against the mech's 22-byte ammo records.
The matching weapon's current ammo count (`weapon +0x20`) must be positive.
The first eligible entry calls `FUN_10016bc0` with its zone/slot and returns.
If no eligible ammo is found, it calls `FUN_10016690`. The global
`0x101808f0` gates this whole ammo selection/fallback path. Therefore an
`AmmoExplosion` decision is a request to perform this selection, not damage
to a random zone or every ammo bin.

`FUN_10016bc0` walks every ammo record whose ID matches the slot, not just the first. When a
bin's explosion takes the zone's internal structure below zero, it zeroes the slot in the
zone's fixed 12-entry list and destroys the zone (`FUN_10016a50`), whose cascade removes every
critical slot. A second bin of the same ammo then explodes into that emptied list. Its zeroing
lands past the count in the fixed array, and the closing shift leaves the count at -1. The
port's critical list is a vector, so the zeroing now checks the slot against its size. The
Debug Marauder playthrough indexed slot 8 of an empty list there (2026-10-26).

`FUN_10016690` rechecks player immunity and inactive/dead flags, sets object
flags `0x6`, normally sets native state 4, and updates scoring, groups, sound,
targeting and multiplayer bookkeeping. Full destruction and ammo critical
effects are outside the pure thermal helper.

The native RNG increments a global index modulo 127 and returns a table value
modulo its bound. A focused follow-up recovered its generated table and seed,
described below. Its shared global draw order across all game systems has not
been reconstructed. The thermal helpers expose RNG inputs and bounds explicitly.

## Recovered shared RNG

Supplemental ignored evidence `scratch/rea-power-rng-continuation.json` has 8
records, 4,335,690 bytes, SHA-256
`9d076d6304312994373f1c26f44926d86dc6a19b6048d6e1c0a6d95842c6c9ee`.

| Query | Evidence ID | Result |
| --- | --- | --- |
| `xrefs`, address `0x1018dc14` | `ev_e33f495e4c0ef6c6c32c30a984cbf2510166920c40b23b2fc65b37854533eb81` | Shared ring cursor references |
| `xrefs`, address `0x1008da4c` | `ev_4a695d198fd2118bfcd9d3ccc996fc81595c08a88202f09ed31f017e7edc7c65` | Table initializer and bounded draw |
| `analyze_function`, `0x1003b6db` | `ev_684f33accd037d44eef2d5b8d0984abec93873d4b73794271c225cb2a2eee5de` | Canonical `0x1003b660`, fills 127 entries from CRT RNG |
| `analyze_function`, `0x1003b719` | `ev_cfe2cdb24584ac993488c4543d0d0bdb42010f50fde510d34943fbee2ce30aac` | Canonical `0x1003b6f0`, bounded draw and cross-system callers |
| `analyze_function`, `0x1006784d` | `ev_767c6505a263c5d7fd97e13c63e4277bbe4ad03010ec8a1b52f6d2de11634725` | CRT seed setter |
| `analyze_function`, `0x10067857` | `ev_558eab88fbce1f88f7cbd1cd2d91a80b9a33e4e47e4cb9a6033d3d16ec4ee6e2` | CRT recurrence and 15-bit result |
| `analyze_function`, `0x10009040` | `ev_681a37701db97c3bbf7d9864426a897db955401a56ff06071013e8ed88ddf182` | `SimMain` passes seed 0 to initializer |
| `read_bytes`, address `0x1018dc14`, length 4 | `ev_87692b8410c6ee54663ca2bdaf1fb00e32aefa176da3662e4342f1079b7753b8` | Initial ring cursor bytes are zero |

The table itself starts at `0x1008da50` and ends at `0x1008dc48`, inclusive.
Each entry is generated by 32-bit unsigned recurrence
`seed = seed * 214013 + 2531011`, with result `(seed >> 16) & 32767`.
Seed 0 yields first entries 38, 7719, 21238, 2437, 8855 and last entry 26530.
The native cursor starts at zero; its increment-before-index addressing uses
the previous four-byte address `0x1008da4c` as a base, so its first result is
the actual table's first entry. After 127 draws the ring repeats; the CRT
recurrence does not continue generating more values during normal bounded draws.

`NativeRandomSequence` in `native_random.hpp` / `native_random.cpp` reconstructs
this algorithm and ring from seed 0 by default, without copying binary table
bytes or using the host C library's `rand`. Nonzero seeds and explicit reset
support controlled replay. Invalid bounds are rejected without advancing the
cursor. The native initializer additionally builds a separate table from further
CRT calls; that separate random-function family is outside this class.

`native_random_test` passed both strict-warning Debug-style and `NDEBUG` builds.
Independent fixed CRT values for seeds 0/1, all-127-entry checksum 1974426,
last-entry/cycle boundaries, bounded draws and invalid calls are covered.
Reconstructing the ring does not establish parity when modern code makes a
different number of calls or omits other native random consumers.

## Implementation and validation

`thermal.hpp` / `thermal.cpp` add supported states 0/1/2/3, queued toggle
dispatch, startup deadlines, override acceptance, and a side-effect-free
excess-heat decision. Existing automatic thermal restart now records state 0
instead of implying immediate operation. The default state remains operational
for the existing mission initialization path. Callers must gate movement,
weapons and jump thrust on `native_power_is_active`, and advance the startup
switch after thermal processing. A caller supplies a bounded startup RNG sample
only when the current phase is `StartupRequested`.

The standalone strict-warning C++20 build of `thermal_test` passed. Checks cover
the pre-existing coefficients and thermal boundaries plus command latching,
blocked startup, cancellation of startup, override timing, both ends of startup
jitter, strict deadlines, destruction delay, immunity, zero-tick RNG suppression,
variable random bounds, and invalid samples. These checks remain active under
`NDEBUG`. Whole-project integration and runtime parity are separate validation
steps; no original-game execution was performed in this investigation.

`Simulation` now dispatches queued manual commands after physics and before
controller targets/fuel/heat. It gates control targets, weapons and jet thrust
on active phase, retains movement inertia, advances startup after thermal checks,
and consumes the native RNG ring only when startup requests a draw. The public
discrete command adapter is tested separately from milestone7 hardware binding.
Integration regressions verify automatic restart enters startup, both native
toggle names work, movement stays inactive during startup and resumes afterwards.

Next: recover the shared RNG draw order across all runtime consumers, port
first-eligible ammo critical effects and
destruction bookkeeping, and compare captured original frames. Audio, cockpit
warning latches, remote/disabled object gates and terminal states remain explicit
coverage gaps.
