#!/usr/bin/env bash
# Run the original ATI MechWarrior 2 under Wine on a virtual X display.
#
# usage: run_original.sh [--seconds N] [--debug CHANNELS] [--shots DIR] [--interval S]
#                        [--log FILE] [--desktop WxH|none] [--] [game arguments...]
#
# Expects the prefix prepared by setup_prefix.sh (scratch/wineprefix with the
# game copied to C:\MW2 and D: mapped to the scratch CD-root copy). The shim
# ATI3DCIF.DLL is copied next to MECH2.EXE when it has been built.
set -euo pipefail
SHIM_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SHIM_DIR/../.." && pwd)"
SCRATCH="${MW2_SCRATCH:-$REPO_ROOT/scratch}"
PREFIX="$SCRATCH/wineprefix"
GAME="$PREFIX/drive_c/MW2"
SECONDS_TO_RUN=60
DEBUG="err"
SHOTS=""
INTERVAL=5
LOG="$SCRATCH/original-run.log"
DISPLAY_NUM="${MW2_DISPLAY:-:87}"
DESKTOP="${MW2_DESKTOP:-640x480}"
while [[ $# -gt 0 ]]; do
    case "$1" in
        --seconds) SECONDS_TO_RUN="$2"; shift 2 ;;
        --debug) DEBUG="$2"; shift 2 ;;
        --shots) SHOTS="$2"; shift 2 ;;
        --interval) INTERVAL="$2"; shift 2 ;;
        --log) LOG="$2"; shift 2 ;;
        --desktop) DESKTOP="$2"; shift 2 ;;
        --) shift; break ;;
        *) break ;;
    esac
done
[[ -d "$GAME" ]] || { echo "missing $GAME; run setup_prefix.sh first" >&2; exit 2; }
if ! pgrep -f "Xvfb $DISPLAY_NUM " >/dev/null; then
    Xvfb "$DISPLAY_NUM" -screen 0 1024x768x24 -nolisten tcp >/dev/null 2>&1 &
    sleep 2
fi
if [[ -f "$SCRATCH/shim-build/ATI3DCIF.DLL" ]]; then
    cp "$SCRATCH/shim-build/ATI3DCIF.DLL" "$GAME/ATI3DCIF.DLL"
fi
export DISPLAY="$DISPLAY_NUM" WINEPREFIX="$PREFIX" WINEDEBUG="$DEBUG"
export WINEDLLOVERRIDES="mscoree,mshtml=;ati3dcif=n${MW2_DLL_OVERRIDES:+;$MW2_DLL_OVERRIDES}"
export MW2_CIF_LOG="${MW2_CIF_LOG:-C:\\MW2\\cif.log}"
export WINEDEBUG="$DEBUG"
[[ -n "$SHOTS" ]] && mkdir -p "$SHOTS"
cd "$GAME"
start=$(date +%s)
# explorer may exit while the game keeps running. Wait for this prefix's Wine
# server as well, and bound the whole run, rather than just the launcher process.
(
    if [[ -n "$DESKTOP" && "$DESKTOP" != none ]]; then
        wine explorer "/desktop=mw2,$DESKTOP" 'C:\MW2\MECH2.EXE' "$@"
    else
        wine MECH2.EXE "$@"
    fi
    wineserver -w
) >"$LOG" 2>&1 &
pid=$!
n=0
while kill -0 "$pid" 2>/dev/null; do
    if (( $(date +%s) - start >= SECONDS_TO_RUN )); then break; fi
    sleep "$INTERVAL"
    if [[ -n "$SHOTS" ]] && kill -0 "$pid" 2>/dev/null; then
        n=$((n + 1))
        import -display "$DISPLAY_NUM" -window root "$SHOTS/$(printf 'shot%03d' "$n").png" 2>/dev/null || true
    fi
done
wineserver -k 2>/dev/null || true
rc=0
wait "$pid" || rc=$?
echo "exit=$rc elapsed=$(( $(date +%s) - start ))s log=$LOG"
exit "$rc"
