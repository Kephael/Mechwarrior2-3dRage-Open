#!/usr/bin/env python3
"""Fetch MSYS2 UCRT64 packages and their dependencies into a folder, without pacman.

For cross-building the Windows package from Linux (docs/packaging.md):

    fetch_msys2.py <folder> SDL2 fluidsynth vulkan-loader vulkan-headers

leaves the packages' files under <folder>/ucrt64 and, in <folder>/dll-owners.txt, which
package each DLL came from (a name and a package per line, tab-separated), which
packaging/windows/bundle_dlls.cmake reads for the licence texts where there is no pacman to
ask. Needs bsdtar (libarchive).

Each package is checked against the SHA-256 the package database lists for it, and its file
name must be a plain name. The database itself comes over HTTPS from MSYS2's server; its
signature (ucrt64.db.sig) is not checked, which pacman would do with MSYS2's keyring.
"""
import hashlib, re, sys, subprocess, urllib.request, pathlib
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
def sha256(path):
    digest = hashlib.sha256()
    with open(path, "rb") as file:
        for block in iter(lambda: file.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()
owners = []
for n in sorted(done):
    f = pkgs[n]["FILENAME"][0]
    if not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9._+~-]*\.pkg\.tar\.(zst|xz)", f):
        sys.exit(f"{n}: unexpected package file name {f!r}")
    expected = pkgs[n].get("SHA256SUM", [None])[0]
    if not expected:
        sys.exit(f"{n}: the database lists no SHA-256")
    dest = out / "pkgs" / f
    if not dest.exists():
        part = dest.with_name(dest.name + ".part")
        urllib.request.urlretrieve(REPO + f, part)
        part.replace(dest)
    if sha256(dest) != expected:
        dest.unlink()
        sys.exit(f"{n}: {f} does not match the database's SHA-256")
    subprocess.run(["bsdtar", "-xf", str(dest), "-C", str(out), "--exclude=.*"], check=True)
    members = subprocess.run(["bsdtar", "-tf", str(dest)], capture_output=True, check=True).stdout.decode().splitlines()
    owners += [f"{m.rsplit('/', 1)[1]}\t{n}\n" for m in members if re.fullmatch(r"ucrt64/bin/[^/]+\.dll", m, re.IGNORECASE)]
    print(n, pkgs[n]["VERSION"][0])
(out / "dll-owners.txt").write_text("".join(owners))
