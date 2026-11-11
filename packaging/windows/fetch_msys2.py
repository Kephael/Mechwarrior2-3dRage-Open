#!/usr/bin/env python3
"""Fetch MSYS2 UCRT64 packages and their dependencies into a folder, without pacman.

For cross-building the Windows package from Linux (docs/packaging.md):

    fetch_msys2.py <folder> SDL2 fluidsynth vulkan-loader vulkan-headers

leaves the packages' files under <folder>/ucrt64. Needs bsdtar (libarchive).
"""
import io, re, sys, tarfile, subprocess, urllib.request, pathlib
REPO = "https://repo.msys2.org/mingw/ucrt64/"
out = pathlib.Path(sys.argv[1]); wanted = sys.argv[2:]
(out / "pkgs").mkdir(parents=True, exist_ok=True)
db_path = out / "ucrt64.db"
if not db_path.exists():
    urllib.request.urlretrieve(REPO + "ucrt64.db", db_path)
raw = subprocess.run(["bsdtar", "-xOf", str(db_path), "--include=*/desc"], capture_output=True, check=True).stdout.decode()
pkgs, provides = {}, {}
for block in raw.split("%FILENAME%")[1:]:
    fields = {}
    key = "FILENAME"
    for line in block.splitlines():
        if line.startswith("%") and line.endswith("%"): key = line.strip("%"); continue
        if line.strip(): fields.setdefault(key, []).append(line.strip())
    name = fields["NAME"][0]
    pkgs[name] = fields
    for p in fields.get("PROVIDES", []): provides.setdefault(re.split(r"[<>=]", p)[0], name)
def resolve(name):
    name = re.split(r"[<>=]", name)[0]
    return name if name in pkgs else provides.get(name)
todo, done = [f"mingw-w64-ucrt-x86_64-{w}" for w in wanted], []
while todo:
    n = resolve(todo.pop())
    if not n or n in done: continue
    done.append(n)
    todo += pkgs[n].get("DEPENDS", [])
for n in sorted(done):
    f = pkgs[n]["FILENAME"][0]
    dest = out / "pkgs" / f
    if not dest.exists():
        urllib.request.urlretrieve(REPO + f, dest)
    subprocess.run(["bsdtar", "-xf", str(dest), "-C", str(out), "--exclude=.*"], check=True)
    print(n, pkgs[n]["VERSION"][0])
