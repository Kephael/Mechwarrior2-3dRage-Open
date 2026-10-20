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
