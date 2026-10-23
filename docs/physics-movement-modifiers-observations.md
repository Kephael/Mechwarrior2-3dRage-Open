# Movement modifiers and feet-to-torso control

Inspected 2026-10-18 with REA/Ghidra 12.1.2. Target `extracted/MW2.DLL`,
SHA-256 `c0509cefd31887301bd86ef8cca748211af224d9cce1a40cf87d2da6e942a739`,
analysis profile `17fae9135c0f647ce7271e2b74936949ebe245320c1606a223c86bce0b2b7bed`.
These are static observations. No original-game execution or runtime parity is claimed.

`include/mech2/movement_modifiers.hpp` and `src/movement_modifiers.cpp` implement
the verified scalar/controller subset. This document distinguishes the helpers
from the simulation integration, which is tracked in `MILESTONES.md`.

## Throttle, damage and animation phase

The controller `FUN_1001a530` builds the next throttle target from input `+8`
times mover `+0xb0`, then adds the native neutral bias `0.015625`.
The helper exposes normalized magnitude with the bias removed and multiplied by 64.
Direction remains a separate gait, with reverse multiplying the speed target
by `-0.5` after the throttle response.

An exactly zero requested throttle has a special branch. Unless world object
type `+0x10` equals 2 (an AI mover, which keeps the neutral value whatever its rudder;
the port passes `type2_object` for every NPC since 2026-10-22), a nonzero rudder (absolute native input at least `1e-7`)
or active feet-to-torso centering sets target `0.017578125`. That becomes normalized
throttle `0.125`. This bypasses the damage multiplier; all other zero-throttle
cases use neutral `0.015625`. This is observed native turn creep, not a stationary
turn assumption. Native rudder input spans roughly ±1024, so its epsilon applies
before the helper's normalized API conversion.

Speed target is zero below normalized smoothed throttle `0.03125`; the exact
boundary is accepted. Otherwise it is smoothed throttle times the native maximum
speed, optionally multiplied by reverse `-0.5`.

When no jump command branch is selected and world object `+0x80` bit 2 is set,
the controller writes speed response duration `90.5` native ticks, or 0.5 seconds.
It does not restore 0.2 seconds when that branch becomes inactive. The caller must
retain the changed duration until a later explicit reset.

The bit 2 gate is set by `FUN_1000e5b0`, the animation task handler, when the
current animation command's flags include `0x10`; command changes clear it.
**It is not justified to replace this gate with a throttle threshold.** The
reconstruction needs the actual ANIM command progression to reproduce this gate
in every movement state. `FUN_1000bb10` selects requested gait and speed tiers:
neutral when biased throttle ≤`0.01611328125`, tier 1 below normalized 0.25,
tier 2 below 0.75 and tier 3 otherwise; reverse caps tier at 2. That requested gait
does not alone establish the current animation gate or its timing.

`FUN_10016bc0` rounds component instance IDs down to a tens group. Critical
removals in groups 5500 (hip), 5550 (upper leg), 5600 (lower leg), 5650 (foot), 5800 (engine)
and 5850 (gyro) subtract exactly `0.100006103515625` from mover `+0xb0`.
The stored float at `0x1017b2dc` is little-endian bytes `00 d0 cc 3d`.
Negative results clamp to zero; nonzero values≥`1e-7` below 0.4 become 0.4.
Thus repeated ordinary decrements from 1 reach 0.4 and stay there. Calling this
helper when armor merely takes damage would be incorrect: it represents one
specific component critical removal. The full critical dispatcher also updates
other systems, including disabling jets after engine damage; those effects are
outside this helper.

## MASC

In that same animation-gated non-jump branch, player MASC multiplies the speed
target by 1.5. The controller checks for a malfunction only while MASC is enabled
and the signed tick difference from its last check is strictly greater than 181.
It records the new timestamp and calls `FUN_1003b6f0(60)`. A result 12 causes a
malfunction if difficulty byte `DAT_1017f0a4+1` is zero and power state is 2.
MASC then disables before the target-speed bonus is applied, and persistent
heat field mover `+0x98` becomes `heat*0.25+heat`. This field is separate from
pending incoming heat `+0x94`.

`NativeMascState` retains enabled/check-time state. The helper accepts an
explicit retained random draw and an explicit difficulty predicate; it does not
invent an RNG or assign a name to the unverified difficulty byte. Callers should
consult `native_masc_check_due` before drawing so unrelated RNG state is not
consumed. Native toggle `FUN_1001b1a0` requires operational power and equipment
bit mover `+0x10c &0x10`; it does not reset the malfunction timestamp. UI equipment
binding and full malfunction audio are outside the helper.

## Feet-to-torso centering

Discrete command 0x11 sets global `DAT_1018482c=1`; it does not initialize the
previous-heading global `DAT_101808f4`. This global is only updated by the active
centering controller, and persists between activations. `NativeLegCenterState`
retains that behavior rather than silently resetting its heading on activation.

In controller phase after physics, centering normalizes current/previous leg
headings to the signed180-degree interval and compensates crossings between
headings above+90 and below−90. It computes the leg heading delta. If current
torso twist is strictly between −1 and +1 degrees, it clears centering, zeroes torso
target/current and yaw target/current, and feeds zero into the torso input record.
At either exact 1-degree boundary, centering continues.

Otherwise yaw target is +55 degrees/second for positive current torso twist and −55
for negative twist. This passes through the ordinary yaw response. If heading
delta is nonzero, both torso target and current become `torso_current-delta`,
preserving the torso world orientation against leg rotation. If heading delta is
zero, the existing torso target is preserved. Direction is selected before this
compensation. Afterwards the normal controller clamps the torso target to MGDF
twist limits and feeds back a clamped input; the helper leaves this clamp to its
caller. Completion additionally requires the caller to zero its current yaw
response, not only its target.

## Evidence and validation

Ignored raw bundle: `scratch/rea-modifiers-continuation.json`, 25 records, SHA-256
`0f87e7d2edaa52fbfb3f1e21acbaac54b5be81c151b6fec288c86681082e2f8e`.
Selectors inside a function resolve to its canonical procedure, as noted below.

| Query | Evidence ID |
| --- | --- |
| Controller 0x1001a530 pseudocode | `ev_bd00d885efce12d838c384c13c9c8f0cf228b3450f34494c824fbfdedb12f9ab` |
| Controller 0x1001a530 assembly | `ev_079baaa975a342204d483ddfdf4f7f24e350321cae853da0a82ed10103dc88dc` |
| Critical dispatcher 0x10016bc0 pseudocode | `ev_087e8adef3492279e37d924aa8722281375bddb2792f54d412b648d4f9e93546` |
| Critical dispatcher 0x10016bc0 assembly | `ev_d2ca344efe6f4b91d885ba12743a92e6a77d45471b6f802c58e0b52e8762ef12` |
| Exact decrement bytes 0x1017b2dc | `ev_a615400c7a2bec286b4d74a643a42de933f66229d02099dc161e00f4bae37222` |
| Animation handler 0x1000e5b0, selector 0x1000ec65 | `ev_9363723e19dd5d87d4f4a54fc0e22f5e82d4a196b444fc5a1d73b4a686344e89` |
| Requested gait 0x1000bb10 pseudocode | `ev_759c42bbb53b21c9aee78a1216ece1cf5d29ac0ad3855bfc33160036f657cefe` |
| Requested gait 0x1000bb10 assembly | `ev_62e4af85cf9a060ff28b641e2089e5232c4a0af5f8f5a67f73a25a975aa3ce1b` |
| Discrete command 0x10036440 | `ev_a6a7406d12921ba37befe067bc1ca8d078f5dfa3c58d784439ab396cc7ef1981` |
| Centering previous-heading xrefs 0x101808f4 | `ev_7ee535859a68d4cd7c1172658e7c989052aac9719bdeabf6bafe6958a54914d8` |
| MASC enabled xrefs 0x101808d4 | `ev_cc458594a88d541042ee3a77de9952efbf3be1a0e592d67bf363d47c73d73353` |
| MASC toggle 0x1001b1a0, selector 0x1001b2af | `ev_54bd2dd5f45f07f1dedeb9ffc0d0a780f7d49123049e3e190d8a8d478880a72e` |

`tests/movement_modifiers_test.cpp` passes standalone Debug, Release with
`-DNDEBUG -O2`, and ASan/UBSan. All builds use C++20 and
`-Wall -Wextra -Wpedantic`, with no warnings. Checks throw on failure and remain
enabled in Release. Sanitizers use `ASAN_OPTIONS=detect_leaks=0` because this
host does not support LeakSanitizer under ptrace; no leak coverage is claimed.
Cases cover throttle-damage ordering and bypass, exact deadband boundary,
player-only MASC/animation/jump predicates, critical decrement/floor, strict
malfunction cadence and wrap, successful and suppressed draws, centering wrap,
one-degree completion boundaries and target/current compensation.

Remaining work: integrate ANIM progression and its real bit 2 timing; connect
native component-critical removal to the loadout/health system; retain RNG
sequence and bind MASC equipment/difficulty semantics; compare original-game
recorded controls and outputs. These helpers do not close those parity gaps.
