#!/usr/bin/env bash
# Build the clean-room ATI3DCIF.DLL (32-bit PE) with LLVM only:
#   clang (--target=i686-pc-windows-msvc), lld-link, llvm-dlltool.
# No Windows SDK or CRT is needed; KERNEL32 imports come from kernel32.def.
# Output: scratch/shim-build/ATI3DCIF.DLL (ignored by git).
set -euo pipefail
SHIM_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SHIM_DIR/../.." && pwd)"
OUT="${1:-$REPO_ROOT/scratch/shim-build}"
mkdir -p "$OUT"
CLANG="${CLANG:-clang}"
LLD_LINK="${LLD_LINK:-lld-link}"
DLLTOOL="${DLLTOOL:-llvm-dlltool}"
for tool in "$CLANG" "$LLD_LINK" "$DLLTOOL"; do
    command -v "$tool" >/dev/null || { echo "missing $tool (need LLVM clang, lld-link, llvm-dlltool)" >&2; exit 2; }
done
"$DLLTOOL" -m i386 -d "$SHIM_DIR/kernel32.def" -l "$OUT/kernel32.lib" -k
"$CLANG" --target=i686-pc-windows-msvc -std=c++20 -O2 -march=pentium4 -msse2 \
    -ffreestanding -fno-exceptions -fno-rtti -fno-builtin -mno-stack-arg-probe \
    -Wall -Wextra -Werror -c "$SHIM_DIR/ati3dcif.cpp" -o "$OUT/ati3dcif.obj"
"$CLANG" --target=i686-pc-windows-msvc -std=c++20 -O2 -march=pentium4 -msse2 \
    -ffreestanding -fno-exceptions -fno-rtti -fno-builtin -mno-stack-arg-probe \
    -Wall -Wextra -Werror -c "$SHIM_DIR/compat.cpp" -o "$OUT/compat.obj"
"$LLD_LINK" /nologo /dll /machine:x86 /nodefaultlib /entry:DllMain /subsystem:windows \
    /def:"$SHIM_DIR/ati3dcif.def" /out:"$OUT/ATI3DCIF.DLL" \
    "$OUT/ati3dcif.obj" "$OUT/compat.obj" "$OUT/kernel32.lib"
echo "built $OUT/ATI3DCIF.DLL"
