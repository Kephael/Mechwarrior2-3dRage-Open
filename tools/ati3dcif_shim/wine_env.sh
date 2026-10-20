#!/usr/bin/env bash
# Shared environment for running the original ATI MechWarrior 2 under Wine.
# Source this file; nothing here touches extracted/ (the CD root is a copy).
set -euo pipefail
SHIM_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SHIM_DIR/../.." && pwd)"
SCRATCH="${MW2_SCRATCH:-$REPO_ROOT/scratch}"
export WINEPREFIX="${WINEPREFIX:-$SCRATCH/wineprefix}"
export WINEDLLOVERRIDES="${WINEDLLOVERRIDES:-mscoree,mshtml=}"
export WINEDEBUG="${WINEDEBUG:--all}"
CDROOT="$SCRATCH/cdroot"
GAMEDIR="$SCRATCH/game"
