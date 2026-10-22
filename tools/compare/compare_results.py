#!/usr/bin/env python3
"""Compare the exit files both games write: mw2msn.cfg (FUN_1000b3d0) and MW2CAR.CFG
(FUN_10044580).

usage: compare_results.py ORIG_DIR PORT_DIR [--mech2 build/mech2]

Each directory holds mw2msn.cfg / MW2MSN.CFG and mw2car.cfg / MW2CAR.CFG. The results header
("MW2M", record count, start, end, status) and every visible order record are printed side
by side, then the statistics counters (docs/mission-observations.md), and the debrief
scores when --mech2 is given.
"""
import argparse
import struct
import subprocess
from pathlib import Path

STATS = [  # (offset, name, count)
    (0x07, "player mech kills (enemy, neutral, friendly)", 3), (0x0d, "player object kills", 3), (0x13, "player shots", 1),
    (0x15, "player mech hits", 3), (0x1b, "player hits taken", 1), (0x1e, "visible mechs destroyed", 3),
    (0x24, "team object kills", 3), (0x2a, "team shots", 1), (0x2c, "team mech hits", 3), (0x32, "team hits taken", 1),
    (0x34, "team losses", 1), (0x36, "team aborts", 1), (0x38, "mechs at start", 3), (0x3e, "objects at start", 3),
    (0x44, "player other kills", 3), (0x4a, "visible others destroyed", 3), (0x50, "net movers", 1),
]


def find(directory, *names):
    for p in Path(directory).iterdir():
        if p.name.lower() in [n.lower() for n in names]:
            return p
    return None


def results(path):
    d = path.read_bytes()
    if len(d) < 0x14 or d[:4] != b"MW2M":
        return None, []
    count, start, end, status = struct.unpack_from("<iiii", d, 4)
    recs = []
    for i in range(min(count, 48)):
        base = 0x14 + i * 0x34
        ok, pri, t0, t1, mand = struct.unpack_from("<iiiii", d, base)
        text = d[base + 0x14:base + 0x34].split(b"\0", 1)[0].decode("latin-1")
        recs.append((ok, pri, t0, t1, chr(mand & 0xff) if mand else "-", text))
    return (count, start, end, status), recs


def stats(path):
    d = path.read_bytes()
    out = {}
    for off, name, n in STATS:
        out[name] = [struct.unpack_from("<H", d, off + 2 * k)[0] for k in range(n)] if off + 2 * n <= len(d) else None
    out["player state (+0x1d)"] = [d[0x1d]] if len(d) > 0x1d else None
    kills = [struct.unpack_from("<H", d, 0x52 + 2 * k)[0] for k in range(64)] if len(d) >= 0xd2 else []
    out["kills [killer*8+victim] nonzero"] = [(k, v) for k, v in enumerate(kills) if v]
    if len(d) >= 0xd6:
        out["net winner"] = [struct.unpack_from("<i", d, 0xd2)[0]]
    return out, len(d)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("orig")
    ap.add_argument("port")
    ap.add_argument("--mech2")
    args = ap.parse_args()
    om, pm = find(args.orig, "mw2msn.cfg"), find(args.port, "mw2msn.cfg")
    oc, pc = find(args.orig, "mw2car.cfg"), find(args.port, "mw2car.cfg")
    print("files: original %s %s | port %s %s" % (om, oc, pm, pc))
    if om and pm:
        (oh, orecs), (ph, precs) = results(om), results(pm)
        print("\nmw2msn.cfg header (count, start s, end s, status): original %s | port %s" % (oh, ph))
        print("records (succeeded, priority, start, status time, mandatory, text):")
        for i in range(max(len(orecs), len(precs))):
            a = orecs[i] if i < len(orecs) else None
            b = precs[i] if i < len(precs) else None
            print("  %2d | %-52s | %s%s" % (i, a, b, "" if a == b else "   <-- differs"))
    if oc and pc:
        (os_, olen), (ps, plen) = stats(oc), stats(pc)
        print("\nMW2CAR.CFG (%d / %d bytes):" % (olen, plen))
        for k in os_:
            flag = "" if os_[k] == ps.get(k) else "   <-- differs"
            print("  %-42s original %-24s port %-24s%s" % (k, os_[k], ps.get(k), flag))
    if args.mech2 and om and pm and oc and pc:
        for label, m, c in (("original", om, oc), ("port", pm, pc)):
            out = subprocess.run([args.mech2, "debrief", str(m), str(c)], capture_output=True, text=True).stdout
            print("\ndebrief (%s):\n%s" % (label, "\n".join("  " + l for l in out.strip().splitlines()[:12])))


if __name__ == "__main__":
    main()
