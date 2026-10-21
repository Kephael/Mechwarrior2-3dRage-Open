# Recovered bitmap animation table

`include/mech2/textures.hpp` and `src/textures.cpp` reconstruct the bitmap-group
state machine from the retained Ghidra pseudocode in
`evidence/rea-ghidra-session.json`. They do not reproduce ATI texture uploading,
CEL pixel decoding, caching or complete world loading.

## Evidence ledger

The source is the supplied MW2.DLL, SHA-256
`c0509cefd31887301bd86ef8cca748211af224d9cce1a40cf87d2da6e942a739`.
These are static decompiler observations, not original execution results.

| Procedure | Recovered behavior | Retained evidence ID |
| --- | --- | --- |
| `0x1002c350` | Initialization | `ev_b9e6cc87830af91c48960e27a207524a6b1da1d6ce768868ee05e25b06b7f52f` |
| `0x1002c210` | Append CEL frame and defer group increment | `ev_e72a6e982e67a34d9ebcccc9d38d4de3befd67d3a10649593fbac1f4eb4210fe` |
| `0x1002c2d0` | Bind material/bitmap index to group | `ev_361f82eb80cf6500b0ef458c72629f19a124fbb437092c0546f329eac0ecbe12` |
| `0x1002c450` | Assign uint16 period | `ev_1bc56ffcb8f1e65526509f87f7a75f2fe4ad1dedd36b4af4bdf7bdaad8bf5d80` |
| `0x1002c3c0` | Assign mode and default zero period | `ev_0162bd17c1bfb80d91694d84dbc0948693e10bf9307d1f2192178f0ea853c3db` |
| `0x1002c150` | Tick/frame advancement | `ev_1ac68255032adefbf8db7424e541cdab64a763bf97519778f45ee0ed1583b296` |
| `0x1002c480` | Resolve current CEL frame | `ev_87611ddeb09992515361af5d86ccbfd0107ba224674f55535a4f74151e43f967` |
| `0x1003bb70` | BMPJ/BMID/BSEC/BMEN dispatch | `ev_14bf0a29badaab74a004b6235c825c0809c3d859ddc40d2c1f46c61cd3508680` |

## Public API

`mech2::TextureTable` provides `add_frame(image, group=-1)`,
`bind(binding, group=-1)`, `set_period(binding, uint16)`,
`set_mode(binding, uint16)`, and `advance(uint32_tick)`.
`image_id(binding)` returns `optional<uint16_t>`. Read-only `binding(id)` and
`group(id)` expose reconstructed state; `binding_count()`/`group_count()` count
populated records. `load_texture_table(project, entry)` builds a table directly
from one archive BWD resource.

There are 512 groups of 32 signed 16-bit CEL IDs, initialized to -1. There are
512 bindings initialized to group -1, frame/period/mode 0, state -2 and
last_tick `0xffffffff`. The port initializes its class eagerly instead of
recreating the original global lazy-initialization sentinel.

Default frame appends use current group 0 initially. A default bind sets a
pending-increment flag; the next default append increments the group exactly
once. Repeated binds therefore share a group. Explicit group operations neither
change current group nor consume the pending increment. A global flag records
whether the latest append was beyond frame zero. A bind consults this global
flag, even when binding a different explicit group: animated appends cause
period 45; static appends leave the binding's previous period unchanged.

A bind resets frame to zero, state to 1 and mode to 1, but retains timestamp.
The mode setter changes mode only if state is not -2; independently it changes
a zero period to 45, even for an unbound record or mode zero.

## Timing details retained deliberately

Advance ignores bindings with negative state, mode zero or period zero.
Only a timestamp equal to **zero** initializes to the current tick; the initial
`0xffffffff` is not treated as uninitialized. Elapsed time is a wrapping uint32
subtraction interpreted as signed int32. Signed division by the positive
uint16 period truncates toward zero. Only positive whole-period counts advance,
and fractional remainder remains in the timestamp.

The original increments a frame, masks by 31 and resets to zero on a nonpositive
CEL slot. Public mutations in the port create only contiguous positive frames,
so a modulo by the populated length gives the same result without iterating
billions of steps after a large tick jump. Empty groups resolve to no image.

Mode 2 stops only when the **final** frame after all steps is less than the old
frame. It resets frame and mode to zero. Completing one or more cycles is not
enough to stop: equal or greater final frame preserves mode 2. The tests retain
this unusual behavior rather than replacing it with conventional one-shot
animation semantics.

## BWD loader boundary

The implemented dispatch follows the retained loader:

- BMPJ: signed CEL ID at chunk+8; -1 resolves a case-insensitive name at +10;
  append with default group. Positive IDs are checked against archive CEL IDs.
- BMID: signed binding ID at +8; the stored word at +10 is ignored, and the
  original dispatch binds the default group.
- BSEC: binding at +8, uint16 period at +10; set period, then mode 1. Thus a
  stored period zero becomes 45 through the mode setter.
- BMEN: binding at +8, uint16 mode at +10.

Other chunks are ignored when extracting this specific table. INCL is rejected
explicitly: include expansion and table scopes are not yet implemented by this
API. The returned table is for one standalone BWD stream, not a full mission.

Modern validation throws `std::runtime_error` for out-of-range indices,
nonpositive/out-of-signed-range image IDs, missing CEL resources, truncated
fields, a 33rd frame, or unsupported inclusion. The original sometimes returned
error codes or accessed arrays without validation. Equivalence claims apply to
valid supported inputs; behavior following a rejected mutation is not an
original-engine contract.

## Validation

`tests/textures_test.cpp` checks initialization, bounds, 32-frame capacity,
deferred increments, explicit-group behavior, global animation-flag effects,
period retention, remainder rounding, zero-period/mode handling, zero timestamp
initialization, signed tick differences, uint32 wrap, mode-2 multiple-cycle
behavior and rebinding timestamps.

With `extracted/MW2.PRJ` as its optional argument it also verifies the real
MW2_XPL1.BWD stream: **30 groups and 179 bindings**, including shared bindings
70–79 to group 0 and its CEL IDs 5–19. It checks all populated bindings resolve
an image, rejects a truncated BWD entry, and rejects MW2_SHT1's unsupported
INCL. Direct C++20 compilation and this corpus test pass. AddressSanitizer and
UndefinedBehaviorSanitizer also pass with `ASAN_OPTIONS=detect_leaks=0`;
LeakSanitizer itself cannot run under this host's tracing environment. This is static
reconstruction plus port testing; original-runtime differential validation has
not been performed.

Next steps are to integrate include expansion with explicit scope rules, decode
CEL RGB555 using binary-backed format evidence, and connect WTBO material slots
to binding IDs in the renderer. Those are separate from this state machine.

## In play

SimMain advances the table every frame (`FUN_1002c150` at `0x1000992f`) with the
simulation tick, and `FUN_1002c880` recomputes the mode-15 average colour of each animated
binding's current frame. `load_scene_materials` keeps the world BWD's table whole (groups,
periods, modes), decodes every frame of each bound group, and fills bindings still empty
from the fallback libraries as one-frame groups taken from the top; the viewer advances it
with `Simulation::simulation_ticks()` before each frame. 114 BWDs have animated bindings
(AMY_SCN1 389, MW2_XPL1 179).
