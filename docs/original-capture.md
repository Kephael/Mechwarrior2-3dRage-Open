# Original-game capture through a replacement ATI provider

The original `MW2.DLL` now runs the `AMY_SCN1` mission under Wine using the
clean-room `tools/ati3dcif_shim` library. This removes the missing-library launch
blocker. It does not reproduce the original ATI hardware renderer: the shim's
colors, texture coverage and clipping remain visibly incomplete.

The recovered prefix is preserved at `scratch/original-runtime`. The successful
20-second run is retained at `scratch/m6-recovery/original-mission/` (seven desktop
screenshots), `original-mission.log` and `original-mission-cif.log` alongside it.
`original-capture-manifest.json` pins the host, original DLL, replacement DLL,
draw log and screenshots. The DLL matches the supplied target SHA-256
`c0509cefd31887301bd86ef8cca748211af224d9cce1a40cf87d2da6e942a739`.
These files contain supplied game content and remain ignored.

Reproduce with the existing prefix:

```sh
bash tools/ati3dcif_shim/build.sh scratch/original-runtime/shim-build
MW2_SCRATCH="$PWD/scratch/original-runtime" \
  bash tools/ati3dcif_shim/run_original.sh --seconds 20 --interval 3 \
  --shots "$PWD/scratch/original-comparison" -- AMY_SCN1 -s
```

For a new prefix, set `MW2_SCRATCH` to a new scratch directory and run
`bash tools/ati3dcif_shim/setup_prefix.sh`, then the build and launch commands
with that directory. Setup copies the supplied disc and the uncompressed PE
`MECH2.EX_` to `MECH2.EXE`; it never writes to `extracted/`. Wine, Xvfb,
ImageMagick's `import`, clang, lld-link and llvm-dlltool must already be installed.
The launcher waits for the prefix's Wine server because Explorer can return
before its child game, and terminates only that prefix at the time limit.

The native parser (`FUN_100373e0`) accepts `AMY_SCN1` as an archive identifier.
`AMY_SCN1.BWD` instead selects a loose DOS file and fails to load. Its `-s` option
disables sound. Without it this host hit Wine's mmdevapi assertion during legacy
audio initialization. The successful run reached the actual mission loop and
issued more than a thousand frames of texture registration and primitive calls.

The shim implements the eleven imports inventoried in
[binary inventory](binary-inventory.md). Its ABI follows the MW2 call sites,
including the 40-byte vertex and 0x44-byte texture descriptor. `compat.cpp`
provides an optional process-memory timer callback wrapper for WAIL32; no game
binary on disk is patched. The successful audio-disabled run does not validate
that wrapper or the original audio runtime.

The captured cockpit contains the radar ring, weapon rows, compass, gauges and
damage diagram, establishing that original mission/HUD code executes. A matching
mission-start layout comparison and recorded combat replay are still outstanding:
these captures have neither synchronized input/time nor a faithful graphics
provider. They must not be labeled pixel parity or used to close M6's exit item.
The next capture task is to fix the shim's surface/color/viewport contracts,
select matching chassis/resolution, capture before advancing the simulation, and
compare named CPIT panes and combat state against the reconstruction.

## Mission-start layout comparison (milestone 7 review, 2026-10-20)

A manual side-by-side of original frame `shot001` (640x480 game area inside the
1024x768 Wine desktop) and `mech2 play ... --ticks 0` at 640x480 (both images are
local scratch files, not committed) shows the same instrument placement: radar ring
position and radius, compass tape, the two weapon-row columns with the selection box
on slot 0, the altitude tape x position, the target-view box at about (20,349)-(123,428),
the heat and dH/dT bars at about x 220-410, y 428-436, the speed text near (550,459)
and the paperdoll pane.

Differences, none of which are resolved by this comparison:
- the original starts with the mission's default chassis (LPLAS/MPLAS/LRM20), the
  port run used `TBR00STD.MEK`;
- the original view starts inside a dropship/corridor structure, ours on open terrain,
  and the altitude tape reads 35..20 in the original, 65..50 in ours. Resolved: the port
  had a non-native AABB push-out ejecting the spawn from `S_1WCRNA`; without it the mech
  lands on `S_1PLTFR` and after 60 ticks matches `shot004`'s heading, altitude tape and
  view (see `physics-terrain-contact-observations.md`); an overhead band and two
  diagonal frame stripes in the original remain unattributed;
- the radar cone draws differently, the original `0kph` lacks the space ours has, and
  the "Heat" label is not visible in the original (the shim's palette/colours are wrong).

This is a layout check by eye, not pixel parity. Milestone 6 is recorded as complete
in `MILESTONES.md` only because its hardware exit criterion was replaced by binary
evidence plus headless rendering. Hardware pixel equivalence and synchronized combat
comparison stay open, as the paragraph above says.

## Sound-enabled original run (milestone 7, 2026-10-20)

`-s` only clears the sound flag (`FUN_100373e0` case `S`: `param_2[1] = 0`). To record
the original's mix without an audio device, Wine was pointed at its ALSA driver
(`HKCU\Software\Wine\Drivers` `Audio=alsa`, reverted afterwards) with
`ALSA_CONFIG_PATH` naming a self-contained config whose only `pcm.default` is a
`file` plugin over a `null` slave. Including the system `alsa.conf` does not work:
its `conf.d` hooks (PipeWire/Pulse) override `default` afterwards.

Result with `AMY_SCN1` and sound enabled (`+winmm,+mmtime,+alsa` traces): WAIL32 calls
`waveOutOpen` once (`CALLBACK_FUNCTION`, format at `0x10071b28`), Wine opens the ALSA
`default` stream (110-frame period) and `timeSetEvent(5, ...)` registers through the
shim's compat thunk, but no `waveOutPrepareHeader`/`waveOutWrite` ever follows. The game
holds the "DROP PROCEDURE INITIATED" screen and exits after about 40 s without an
error. No original audio was captured; why WAIL32 never services its buffers under
Wine is open. The port's own mix is checked by `tests/play_runtime_test.py`.

