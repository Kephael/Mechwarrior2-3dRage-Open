#!/usr/bin/env bash
# Side-by-side video of one key script: the original under Wine on the left, the port on the
# right, both from mission time 0.
#
# usage: make_comparison_video.sh [SCRIPT] [OUT_DIR] [SECONDS]
# Defaults: tools/compare/amy_video_30s.script, scratch/comparison-video, 30. Writes
# OUT_DIR/side-by-side.mp4: 60 fps H.264, each game's 640x480 doubled (nearest neighbour) to
# 1280x960 under a label bar with the mission time. The port side is headless `mech2 play`
# with a shot after every 0.05 s update (20 frames a second of simulation time, each shown
# three times); the original side is run_original_script.py --video, the Wine game area
# grabbed at 60 fps from the shim's frame 0 (cached like the other original runs).
# Environment: MW2_WORLD / MW2_MEK / MW2_MISSION as compare_gameplay.sh; MW2_MECH2 picks the
# port binary (default build/mech2); MW2_PORT_ARGS adds port options (the screenshots use the
# software renderer unless --renderer says otherwise); MW2_ORIGINAL_REFRESH=1 runs the
# original again instead of taking a cached run.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SCRIPT="${1:-$ROOT/tools/compare/amy_video_30s.script}"
OUT="$(mkdir -p "${2:-$ROOT/scratch/comparison-video}" && cd "${2:-$ROOT/scratch/comparison-video}" && pwd)"
SECONDS_TOTAL="${3:-30}"
WORLD="${MW2_WORLD:-AMY_SCN1.BWD}"
MEK="${MW2_MEK:-MDG00STD.MEK}"
MISSION="${MW2_MISSION:-amy_scn1}"
MECH2="${MW2_MECH2:-$ROOT/build/mech2}"
rm -rf "$OUT/port" "$OUT/orig"
mkdir -p "$OUT/port"
ticks=$(python3 -c "print(int(round($SECONDS_TOTAL / 0.05)) + 1)")
# shellcheck disable=SC2086
SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy "$MECH2" play "$ROOT/extracted/MW2.PRJ" "$WORLD" "$MEK" \
    --ticks "$ticks" --input-script "$SCRIPT" --shot-dir "$OUT/port" --shot-interval 0.05 \
    --screenshot "$OUT/port/final.bmp" ${MW2_PORT_ARGS:-} > "$OUT/port-telemetry.txt" 2>&1
orig_args=()
[[ "${MW2_ORIGINAL_REFRESH:-0}" == 1 ]] && orig_args+=(--refresh)
python3 "$ROOT/tools/compare/run_original_script.py" "$SCRIPT" "$OUT/orig" --seconds "$SECONDS_TOTAL" \
    --interval 5 --mission "$MISSION" --video "${orig_args[@]}" > "$OUT/original-driver.txt" 2>&1
[[ -f "$OUT/orig/orig-video.mkv" ]] || { echo "no original video; see $OUT/original-driver.txt" >&2; exit 1; }
# drawtext reads the labels from files, which keeps commas and colons out of the filtergraph.
printf 'Original: MECH2.EXE under Wine (ATI3DCIF shim)' > "$OUT/label-orig.txt"
printf 'Port: mech2 play (software renderer)' > "$OUT/label-port.txt"
font="$(fc-match -f '%{file}' 'Noto Sans')"
mono="$(fc-match -f '%{file}' 'Noto Sans Mono')"
cat > "$OUT/filter.txt" <<GRAPH
[0:v]fps=60,trim=duration=$SECONDS_TOTAL,setpts=PTS-STARTPTS,scale=1280:960:flags=neighbor[o];
[1:v]fps=60,trim=duration=$SECONDS_TOTAL,setpts=PTS-STARTPTS,scale=1280:960:flags=neighbor[p];
[o][p]hstack=inputs=2,pad=2560:1024:0:64:color=0x101014,
drawtext=fontfile=$font:textfile=$OUT/label-orig.txt:fontsize=30:fontcolor=white:x=24:y=17,
drawtext=fontfile=$font:textfile=$OUT/label-port.txt:fontsize=30:fontcolor=white:x=1280+24:y=17,
drawtext=fontfile=$mono:text='t = %{eif\:t\:d}.%{eif\:mod(t*10\,10)\:d} s':fontsize=30:fontcolor=0xa0ffa0:x=w-tw-24:y=17
GRAPH
ffmpeg -nostdin -loglevel error -y -i "$OUT/orig/orig-video.mkv" -framerate 20 -i "$OUT/port/port%03d.bmp" \
    -/filter_complex "$OUT/filter.txt" -c:v libx264 -crf 18 -preset slow -pix_fmt yuv420p \
    -movflags +faststart "$OUT/side-by-side.mp4"
grep -E "video orig-video|frame 0 after|cached run" "$OUT/original-driver.txt" || true
echo "video: $OUT/side-by-side.mp4"
