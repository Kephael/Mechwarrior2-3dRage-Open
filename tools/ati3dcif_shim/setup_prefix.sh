#!/usr/bin/env bash
# Prepare a new, isolated prefix from the caller's extracted disc. Never writes to it.
set -euo pipefail
SHIM_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SHIM_DIR/../.." && pwd)"
SCRATCH="${MW2_SCRATCH:-$REPO_ROOT/scratch}"
SOURCE="${1:-$REPO_ROOT/extracted}"
PREFIX="$SCRATCH/wineprefix"
[[ ! -e "$PREFIX" ]] || { echo "prefix already exists: $PREFIX" >&2; exit 2; }
python3 - "$SOURCE" "$SCRATCH" <<'PY'
import hashlib, pathlib, shutil, sys
source, scratch = map(lambda s: pathlib.Path(s).resolve(), sys.argv[1:])
expected = 'c0509cefd31887301bd86ef8cca748211af224d9cce1a40cf87d2da6e942a739'
if hashlib.sha256((source/'MW2.DLL').read_bytes()).hexdigest() != expected:
    raise SystemExit('MW2.DLL differs from the reviewed ATI target')
if (source/'MECH2.EX_').read_bytes()[:2] != b'MZ':
    raise SystemExit('Expected the supplied uncompressed PE host MECH2.EX_')
shutil.copytree(source, scratch/'cdroot', dirs_exist_ok=True)
game = scratch/'wineprefix/drive_c/MW2'
shutil.copytree(source, game)
shutil.copy2(game/'MECH2.EX_', game/'MECH2.EXE')
print('Prepared game and CD copies at', scratch)
PY
WINEPREFIX="$PREFIX" WINEDLLOVERRIDES='mscoree,mshtml=' wineboot -u
ln -s ../../cdroot "$PREFIX/dosdevices/d:"
echo "Ready: build.sh, then run_original.sh -- AMY_SCN1 -s"
