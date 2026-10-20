# ATI edition binary inventory

This inventory covers the supplied `extracted/` tree. It is static evidence: no
original executable or driver was run. It supplements the REA investigation with
independent PE-header parsing and GNU objdump disassembly. Addresses below are
preferred image virtual addresses, not runtime addresses after relocation.

## Reproducible evidence

Run from the repository root:

```sh
python3 tools/inventory_pe.py extracted evidence/pe-inventory.json
objdump -p extracted/MW2.DLL
objdump -d -Mintel --start-address=0x40137b --stop-address=0x401567 extracted/MECH2.EX_
```

`evidence/pe-inventory.json` contains SHA-256 identities, all parsed PE32 sections,
imports with IAT locations, exports, and entry points. The parser scans every file
for `MZ`, not only `.exe` and `.dll` names. It found **139 MZ images: 48 PE32, 66 NE,
and 25 LE**, with no parse errors on this media. NE/LE images have identity and
format records only; their symbols are not parsed. This scan does not unpack
compressed installer members or establish the absence of embedded executables.

`evidence/launcher-loaders.asm` retains the two dynamic module-loading routines.
`evidence/ati-import-calls.json` records the MW2.DLL SHA-256, import thunks, and
direct `call` instructions targeting those thunks. This direct-call search does
not recover indirect calls or establish that a particular branch runs.

## Observed modules and likely responsibilities

| File | Bytes | PE entry VA | Relevant observed interface | Interpretation |
| --- | ---: | --- | --- | --- |
| `MECH2.EX_` | 53,248 | `0x00402eb5` | Dynamically loads `MW2.DLL`/`MW2SHELL.DLL` and resolves their exported main/window procedures | Main game host; the `.EX_` suffix does **not** mean this file is compressed |
| `MW2.DLL` | 638,976 | `0x100679de` | `SimMain` at `0x10009040`, `SimWindowProc` at `0x10009bd0`; ATI, DirectDraw, Miles, WinMM and DirectPlay imports | Simulation and ATI rendering implementation |
| `MW2SHELL.DLL` | 520,192 | `0x1004afe5` | `ShellMain` at `0x1001c23d`, `ShellWindowProc` at `0x1001b550`; DirectDraw, Miles and Smacker imports | Front end/campaign shell and video presentation |
| `NETMECHW.DLL` | 433,152 | `0x100159f6` | `Launcher` at `0x10003684`, `_DllMain@12` at `0x10001000`; DirectPlay and GUI imports | Multiplayer launcher/setup boundary |
| `NETLAYER.DLL` | 20,992 | `0x1000166f` | `NumNetworkTransportLayers` at `0x10001005` | Registry-based transport discovery helper |
| `DETLAYER.DLL` | 19,968 | `0x10001180` | `NumNetworkLayers` at `0x10001000`; DirectPlay import | Network discovery helper |
| `DETLAYE1.DLL` | 19,968 | `0x10001194` | Same named export and DirectPlay import | Second discovery helper; equivalence is unproven |
| `WAIL32.DLL` | 114,688 | `0x2001137d` | `AIL_*`/Miles interface | Audio middleware |
| `SMACKW32.DLL` | 55,296 | `0x00406396` | Smacker API exports | Video middleware |
| `START.EXE` | 62,464 | `0x00406674` | Imports `MIDIDLL`; strings reference installer, registration and installed-game registry key | Disc front door, distinct from the actual game host |

Export names and import tables are observations. The responsibility descriptions
are inferences from those interfaces, corroborating strings and the small loader
disassembly; they are not complete subsystem reverse engineering.

The launcher routine at `0x0040137b` passes `MW2.DLL` to `LoadLibraryA` at
`0x00401389`, looks up `SimMain` and `SimWindowProc`, stores the window callback at
`0x0040d004`, and makes the resolved main call at `0x0040141a`. Its shell analog
starts at `0x00401448`. The window procedure at `0x004010e0` routes messages to
stored callbacks based on a state variable. This establishes a useful host/module
boundary without assuming the semantics of every parameter or return value.

## Rendering boundary

`MW2.DLL` imports `DirectDrawCreate` plus these 11 ATI3DCIF symbols:

| Import | Import thunk VA | Example direct call VA |
| --- | --- | --- |
| `_ATI3DCIF_ContextSetState@12` | `0x10065078` | `0x10063b67` (35 direct sites total) |
| `_ATI3DCIF_ContextCreate@0` | `0x1006507e` | `0x10063b2c` |
| `_ATI3DCIF_Init@0` | `0x10065084` | `0x10063b0c` |
| `_ATI3DCIF_RenderBegin@4` | `0x1006508a` | `0x10063d16` |
| `_ATI3DCIF_RenderEnd@0` | `0x10065090` | `0x10063d30`, `0x10064d05` |
| `_ATI3DCIF_TextureReg@8` | `0x10065096` | `0x1006416f` |
| `_ATI3DCIF_TextureUnreg@4` | `0x1006509c` | `0x100641cf` |
| `_ATI3DCIF_RenderPrimList@8` | `0x100650a2` | `0x100649c3`, `0x10064b41`, `0x10064ce0` |
| `_ATI3DCIF_Term@0` | `0x100650a8` | No direct `call` found by this bounded search |
| `_ATI3DCIF_ContextDestroy@4` | `0x100650ae` | `0x10064d14` |
| `_ATI3DCIF_RenderPrimStrip@8` | `0x100650b4` | `0x10064e46` |

`ati3dcif.dll` is absent as a named file in the supplied extracted tree. The media
includes DirectX drivers but those do not establish the availability of this
separate ATI runtime. Do not treat a failure to run the original on a modern host
as evidence of recovered game behavior.

The `A3D_*` error strings in MW2.DLL appear beside texture-surface lock/unlock and
registration diagnostics (file offsets `0x8ce44`–`0x8d00c`). Together with the
imports and direct callers, these give focused entry points for decompilation of
the ATI backend. State IDs, texture formats, vertex layout, clipping, blending,
depth and perspective rules remain to be recovered from callers and compared
against rendering output. Calling conventions are not portable C++ interfaces.

## Other platform boundaries

- Window/event/input: `USER32` message processing, key state, cursor functions;
  `WINMM` joystick queries. A modern host needs equivalent event translation.
- Timing: `QueryPerformanceCounter`, `timeGetTime`, `Sleep`, and Miles timer
  imports. Import presence alone does not identify simulation tick semantics.
- Audio: MW2.DLL has 38 `wail32.dll` imports for samples, buffers, playback rate,
  volume/pan, timers and MIDI sequencing. WinMM MCI imports suggest a separate
  media-control path; exact CD-track behavior still needs call tracing.
- Front-end movies: MW2SHELL.DLL has nine `smackw32.dll` imports. Preserve decoder
  output and timing semantics when replacing the middleware.
- Persistence: registry functions plus file APIs are imported. Config and save
  semantics require tracing their callers rather than mapping each API blindly.
- Networking: MW2.DLL and NETMECHW.DLL each import DirectPlay ordinals 1 and 2.
  Protocol/session/data serialization is not established by these ordinal imports.

## Installer and historical system payloads

`ADSET.DLL` exports `SetupDirectX` and imports `DSETUP.dll`; `DSET.EXE` imports
that helper. `REGISTER.EXE` imports `EREGREG2.DLL`, which imports `EREGLIB.DLL`.
`MIDIDLL.DLL` exposes Open/Play/Stop/CloseMIDI and is used by `START.EXE`.
`_MINST.EXE`, `_ISDEL.EXE`, and `_SETUP.DLL` are NE images. `_INST32I.EX_` is
not an MZ image and has not been decoded in this inventory. The `_SETUP.*`,
`SETUP.INS` and `SETUP.PKG` payload formats remain outside this parser.

The `DIRECTX/` subtree contains shipped historical runtime and display/audio
driver binaries, including NE and LE files. A modern game port should implement
the game-facing platform contracts using modern libraries; shipping those legacy
OS drivers is not a portability strategy.

## Port work implied by this evidence

1. Recover asset containers and deterministic decoding, using original assets
   as fixtures. Decode structured byte fields explicitly; never cast them to
   host-dependent C++ structs.
2. Recover the host/shell/simulation transition contract from the two exported
   entry points and caller state, including messages and arguments.
3. Isolate and reconstruct the ATI renderer behind a modern graphics interface.
   The direct-call sites above are stronger seeds than a string-only search.
4. Recover mission state, object layouts, AI, movement, combat and timing from
   simulation routines; validate individual algorithms before connecting them.
5. Replace platform services and middleware, then compare complete scenes,
   mission outcomes, audio/video timing and save/load behavior against a suitable
   original runtime. Multiplayer requires a separately recovered contract.

This inventory establishes executable identity and useful boundaries, not a
playable source port. Static PE inspection cannot recover original source,
prove behavioral equivalence or validate a full game reconstruction.

## Isolated RNG oracle attempt

`tools/check_rng_oracle.py` constructs an optional Linux i386 harness containing
the unchanged 40 bytes at MW2.DLL VA `0x1006784d` through `0x10067874`, file offset
`0x66c4d`. The first ten bytes seed a four-byte global at `0x1019a068`; the next
30 bytes update that global by multiplying by `0x343fd`, adding `0x269ec3`, then
returning `(state & 0x7fff0000) >> 16`. GNU objdump confirms these instructions.
The harness maps the code and global at their original addresses and contains
no other Windows code, entry point or imports. It can compare sequences for
four seeds against `mech2 rng SEED COUNT`:

```sh
python3 tools/check_rng_oracle.py --port build/mech2
```

On this host GNU `as --32` and `ld -m elf_i386` succeeded, but executing the
isolated harness terminated with `SIGSYS` (31). This can occur when host policy
rejects i386 syscalls. The cause was not bypassed or conclusively diagnosed.
`evidence/rng-oracle.json` records source/code/harness hashes and the blocker.
**No original output sequence was obtained and no binary-vs-port differential
validation was completed here.** A compatible host can rerun the optional tool.


## Replacement-provider runtime continuation

The original ATI library is still absent. The original AMY mission now executes
under Wine with the locally built clean-room ATI shim and native `-s` option.
Frames and original/shim hashes are retained; this is not original ATI hardware
output. See [capture evidence and reproduction](original-capture.md).
