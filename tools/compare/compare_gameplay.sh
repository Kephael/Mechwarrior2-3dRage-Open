#!/usr/bin/env bash
# Scripted gameplay comparison: the same timed key script on the port (headless, simulation
# time) and on the original under Wine (wall clock from the shim's first frame).
#
# usage: compare_gameplay.sh [SCRIPT] [OUT_DIR] [SECONDS] [INTERVAL]
# Defaults: tools/compare/amy_60s.script, scratch/gameplay-compare, 60, 5. Writes port/,
# orig/ and pairs/t<seconds>.png (original left, port right) plus port-telemetry.txt.
# Needs build/mech2, the Wine prefix from tools/ati3dcif_shim/setup_prefix.sh (MW2_SCRATCH,
# default scratch/original-runtime), Xvfb and ImageMagick. Nothing is written to extracted/.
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
SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy "$ROOT/build/mech2" play "$ROOT/extracted/MW2.PRJ" "$WORLD" "$MEK" \
    --ticks "$ticks" --input-script "$SCRIPT" --shot-dir "$OUT/port" --shot-interval "$INTERVAL" \
    --screenshot "$OUT/port/final.bmp" > "$OUT/port-telemetry.txt" 2>&1
python3 "$ROOT/tools/compare/run_original_script.py" "$SCRIPT" "$OUT/orig" --seconds "$SECONDS_TOTAL" \
    --interval "$INTERVAL" --mission "$MISSION" > "$OUT/original-driver.txt" 2>&1
n=0
while [[ -f "$OUT/orig/$(printf 'orig%03d.png' $n)" ]]; do
    port="$OUT/port/$(printf 'port%03d.bmp' $n)"
    [[ -f "$port" ]] || port="$OUT/port/final.bmp"
    t=$(python3 -c "print(f'{$n * $INTERVAL:g}')")
    magick "$OUT/orig/$(printf 'orig%03d.png' $n)" "$port" +append "$OUT/pairs/t$t.png"
    n=$((n + 1))
done
grep -E "^telemetry|destroyed" "$OUT/port-telemetry.txt" || true
echo "pairs: $OUT/pairs ($n)"
