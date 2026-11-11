# Native cockpit and lance report queue

Target: caller-owned ATI `MW2.DLL`, SHA-256
`c0509cefd31887301bd86ef8cca748211af224d9cce1a40cf87d2da6e942a739`.
Static REA/Ghidra observations and independent DLL-data comparisons underpin this
translation. Raw evidence is ignored at `scratch/rea-m5-radio-rays-session.json`;
query IDs and its hash are in [combat-ledger.json](../evidence/combat-ledger.json).

## Calls and records

`FUN_10030600(report, speaker)` selects one of 11 radio records at `0x10182f68`
and an optional speaker at `0x10182e50`, then calls `FUN_1002ff40`. The stock
speaker table contains three entries; out-of-range speaker indices omit the prefix in the host
adapter, avoiding the original out-of-bounds read. `NativeAiWorld::radio` now connects the
native AI's task-completion callback to `Simulation::cockpit_messages()`.

`FUN_10030660(message, channel)` uses 34 cockpit records at `0x10183450` and
suffix records at `0x101830c8`. Channel 0 suppresses the message, -1 omits the
suffix. A record is three words: sound selector, text pointer and an optional
voice-data pointer. All stock records used here have the last word zero.

`FUN_1002f5f0` initializes 1200 sound-priority records, then copies 140 rows
from `0x101829b8`; later rows replace earlier ones. Priorities and duplicate
limits come from that data, including repeated sound 64. Message concatenation
adds a space between text fragments and a final period within a 51-character
limit. Pending messages are ordered by priority; the active message continues.

## Two observed queue quirks

`FUN_1002ff40` reserves one of eight 83-byte pool records before checking pending
duplicates. Its rejection paths do not clear that reservation. The port models
this occupied capacity without leaking host allocations. Active messages are
excluded from pending-duplicate counting.

`FUN_100301c0` has an inverted comparison on the text-only queue deadline:
assembly at `0x100301da` compares current native tick against deadline, and the
`JGE` at `0x100301dc` skips retirement. A record before its deadline is retired;
an overdue record remains. The tests preserve this observed branch.

Queue retirement is separate from the HUD text installed by `FUN_10002c00`.
`FUN_10030230`'s voice-disabled path installs text for `0x712` ticks and sets the
queue deadline to native tick + `0x712`. The host retains the latest displayed
text separately from the queue, so retiring a queue entry does not remove that
text. This latest-text telemetry does not reconstruct the original HUD's two
priority slots or its separate display-clock adapter. Original voice playback,
voice-file references and audio completion remain milestone 7 work.

Key pseudocode evidence:

- `10030600`: `ev_e46af48e81f4976263f6d2c8616a70691283007cef9f2ac60a7353b476ccd6bc`
- `1002ff40`: `ev_e7b91b257e15ca48d91b764852c3af635d497c8fdf63c71d8199bb70451f83e0`
- `100301c0`: `ev_d665b1854da3de2b78b70bf84d613dd08beb002090c31c0b93f743e0bae32aca`
- `10030230`: `ev_a20acfc0fa6d90c98e94b161b2ad4a50c5383f4ee7f352ffe59e8e9b0831da69`

## Text only without the voice system (2026-11-10)

`FUN_10030230` with the voice system on (`DAT_10183a70` and `DAT_101839f8 & 2`), read from
`0x10030257`:
- a lone second sound (`+8`) is promoted to the first;
- with no sound at all, a record with voice data (`+0xc`) plays the data, and one without
  returns 0 at `0x10030275`: nothing is played and nothing is shown;
- a record with a sound starts the sample (`FUN_100316e0`) and shows nothing either.

Ghidra's output has a `FUN_10002c00` call in this branch, for a zero sound that no path
brings there. The text (`FUN_10002c00(text, 0, 0x712, 0x32)` at `0x1003039e`) belongs to the
other branch alone, without the voice system. `-s` does not take that branch: it clears the
sound flag, and WAIL32 is still opened.

The port showed a soundless record's text with voices on: an order without an MTBL sound put
"... successful." across the frame where the original shows nothing (the CHED Trial at 5 s,
Trial 3 at 30 s). `NativeMessageQueue::start` now fails such a record without showing it.
`FUN_1002a970` likewise refuses a flash (modes 1 and 2) while a palette fade is running.

## Order and mission results

`FUN_1000a590` reports player-team orders once per index. Visible text becomes
`<objective> successful` or `<objective> failed`; an initial space or hidden
objective suppresses the text. `FUN_1000a120` compresses whitespace.
`FUN_1000a780` reports mission success, failure or time exceeded.
`FUN_100306b0` queues these reports at explicit priority `0x50`.

The record handed to `FUN_100306b0` is {sound ID, text, voice data}. The sound is the
MTBL name resolved at load (`FUN_1003d660`: `FUN_10025c20(0xb, name)`; orders +0x81 / +0x85,
the team's mission sounds at 0x1013bde0 / 0x1013bde4), time exceeded uses `BET68`. The data
comes from `FUN_10008ec0(name)`: when `<name>.sfl` is in the loose-file table that
`FUN_10008dc0` fills from `keating\*.sfl` (else `<CD>:\keating\*.sfl`, `FUN_10008450`;
`FUN_10008cd0`, 101 buckets, 200 names, error 0x23 beyond), the file is read whole. The
queue (`FUN_1002ff40`) zeroes the sound of a record with data, and `FUN_10030230` plays the
data (`FUN_100316e0(0, 0, -1, data, 100)`). Hidden orders push an empty text and still play.
The training missions' instructor lines (`TRN1_01S` …, `GENETR2S` …) exist only as these
loose files.

Port: `NativeSoundRuntime::load_loose_voices` / `loose_voice` (each read registered under a
fresh ID from 0x10000, standing in for the data pointer), and the simulation's report path
pushes the resolved sound. The queue's voice port is kept across the player reset, which had
dropped it, sending every voiced message (camera, warnings, orders) down the text path.
Radio and objective telemetry are exposed for the renderer; the native HUD text
slot compositor remains milestone 6 acceptance work.

## Validation

`cockpit_messages_test` checks concatenation, explicit/default priority, active
versus pending behavior, capacity consumed by rejected duplicates, the native
inverted timer and separate display lifetime. With the supplied DLL,
`original_cockpit_messages` independently checks all stock text/sound records
and all 140 priority rows, including overrides. `native_ai_test` checks an actual
AIT task-completion transition and the simulation callback; its Amy case kills
the first enemy star and verifies exactly one objective report reaches the queue.
These checks do not execute original voice or HUD routines.
