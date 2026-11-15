#!/usr/bin/env bash
# Scripted gameplay comparison: the same timed key script on the port (headless, simulation
# time) and on the original under Wine (wall clock from the shim's first frame).
#
# usage: compare_gameplay.sh [SCRIPT] [OUT_DIR] [SECONDS] [INTERVAL]
# Defaults: tools/compare/amy_60s.script, scratch/gameplay-compare, 60, 5. Writes port/,
# orig/ and pairs/t<seconds>.png (original left, port right) plus port-telemetry.txt.
# Needs the port binary, the Wine prefix from tools/ati3dcif_shim/setup_prefix.sh (MW2_SCRATCH,
# default scratch/original-runtime), Xvfb and ImageMagick. Nothing is written to extracted/.
# Environment: MW2_WORLD / MW2_MEK / MW2_MISSION pick the mission (AMY_SCN1.BWD, MDG00STD.MEK,
# amy_scn1); MW2_SOUND=1 runs the original with sound and its WAIL32 call log (the port
# always writes its audio log); MW2_UNTIL_EXIT=1 lets both run past the script until the
# mission ends (SECONDS is then the port's cap and the original's --max-seconds); the exit
# files mw2msn.cfg / mw2car.cfg land in port/ and orig/; MW2_PORT_ARGS adds port options;
# MW2_MECH2 picks the port binary (default build/mech2).
# The original's run comes from scratch/original-cache when the same script, options, shim
# and game files ran before (run_original_script.py); MW2_ORIGINAL_REFRESH=1 runs it again,
# MW2_ORIGINAL_CACHE=0 bypasses the cache.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SCRIPT="${1:-$ROOT/tools/compare/amy_60s.script}"
OUT="$(mkdir -p "${2:-$ROOT/scratch/gameplay-compare}" && cd "${2:-$ROOT/scratch/gameplay-compare}" && pwd)"
SECONDS_TOTAL="${3:-60}"
INTERVAL="${4:-5}"
WORLD="${MW2_WORLD:-AMY_SCN1.BWD}"
MEK="${MW2_MEK:-MDG00STD.MEK}"
MISSION="${MW2_MISSION:-amy_scn1}"
rm -rf "$OUT/port" "$OUT/orig" "$OUT/pairs"
mkdir -p "$OUT/pairs"
ticks=$(python3 -c "print(int(round($SECONDS_TOTAL / 0.05)) + 1)")
# shellcheck disable=SC2086
SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy "${MW2_MECH2:-$ROOT/build/mech2}" play "$ROOT/extracted/MW2.PRJ" "$WORLD" "$MEK" \
    --ticks "$ticks" --input-script "$SCRIPT" --shot-dir "$OUT/port" --shot-interval "$INTERVAL" \
    --screenshot "$OUT/port/final.bmp" --audio-wav "$OUT/port/audio.wav" \
    --mission-results "$OUT/port/mw2msn.cfg" --mission-stats "$OUT/port/mw2car.cfg" ${MW2_PORT_ARGS:-} \
    > "$OUT/port-telemetry.txt" 2>&1
orig_args=()
[[ "${MW2_SOUND:-0}" == 1 ]] && orig_args+=(--sound)
[[ "${MW2_UNTIL_EXIT:-0}" == 1 ]] && orig_args+=(--until-exit --max-seconds "$SECONDS_TOTAL")
[[ "${MW2_ORIGINAL_REFRESH:-0}" == 1 ]] && orig_args+=(--refresh)
python3 "$ROOT/tools/compare/run_original_script.py" "$SCRIPT" "$OUT/orig" --seconds "$SECONDS_TOTAL" \
    --interval "$INTERVAL" --mission "$MISSION" "${orig_args[@]}" > "$OUT/original-driver.txt" 2>&1
n=0
while [[ -f "$OUT/orig/$(printf 'orig%03d.png' $n)" ]]; do
    port="$OUT/port/$(printf 'port%03d.bmp' $n)"
    [[ -f "$port" ]] || port="$OUT/port/final.bmp"
    t=$(python3 -c "print(f'{$n * $INTERVAL:g}')")
    magick "$OUT/orig/$(printf 'orig%03d.png' $n)" "$port" +append "$OUT/pairs/t$t.png"
    n=$((n + 1))
done
grep -E "^telemetry|destroyed|exit at tick|mission" "$OUT/port-telemetry.txt" || true
grep -E "mission ended|exit file" "$OUT/original-driver.txt" || true
echo "pairs: $OUT/pairs ($n)"
