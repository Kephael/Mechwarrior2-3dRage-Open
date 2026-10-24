#!/usr/bin/env python3
"""Line up the original's mover probe (shim MW2_CIF_PROBE) with the port's "movers" lines.

usage: compare_probe.py ORIG_PROBE_LOG PORT_TELEMETRY [--every SECONDS]

Both traces carry one record per mover: team t, kind k, +0x14 flags f, AI state s, target tg,
maneuver mv, power state pw, heat ht, position p and heading h, and the MTBL order runtime
(`ord=`: each team's current order and its orders' status digits). The original's time is its
tick / 181.998 from the probe's first frame (the Miles timer's 1193180 / 6556 ticks a real second,
FUN_10008740); the port's is the shot time, also real seconds. For each port shot the
nearest original record is shown beside it, with the distance between the two positions.
"""
import argparse
import re
import sys

# The original's tick clock: a Miles timer on PIT divisor 6556 (FUN_10008740).
TIMER_TICKS_PER_SECOND = 1193180 / 6556

REC = re.compile(r"\|(\d+):t(-?\d+) k(-?\d+) f([0-9a-f]+) s(-?\d+) tg([0-9a-f]+) mv(-?\d+) pw(-?\d+) ht(-?\d+) p(-?\d+),(-?\d+),(-?\d+) h(-?\d+)")


def parse_movers(text):
    out = {}
    for m in REC.finditer(text):
        i = int(m.group(1))
        out[i] = dict(team=int(m.group(2)), kind=int(m.group(3)), flags=int(m.group(4), 16), state=int(m.group(5)),
                      target=int(m.group(6), 16), maneuver=int(m.group(7)), power=int(m.group(8)), heat=int(m.group(9)),
                      pos=(int(m.group(10)), int(m.group(11)), int(m.group(12))), heading=int(m.group(13)))
    return out


def weapons(line):
    m = re.search(r" wp (sel=.*)$", re.sub(r" ord=\S+", "", line.rstrip()))
    return m.group(1) if m else ""


def orders(line):
    """FUN_1000b1e0's runtime: per team "current:statuses" (5 succeeded, 6 failed, 7 bound)."""
    m = re.search(r" ord=(\S+)", line)
    return m.group(1) if m else ""


def read_original(path):
    records = []
    first_tick = None
    for line in open(path, errors="replace"):
        if not line.startswith("probe "):
            continue
        hits_match = re.search(r"hits_taken=(\d+)", line)
        if not hits_match:
            continue  # "probe term ..." carries the statistics block only.
        tick = int(re.search(r"tick=(-?\d+)", line).group(1))
        if first_tick is None:
            first_tick = tick
        hits = int(hits_match.group(1))
        records.append(((tick - first_tick) / TIMER_TICKS_PER_SECOND, hits, parse_movers(line), weapons(line), orders(line)))
    return records


def read_port(path):
    records = []
    for line in open(path, errors="replace"):
        if line.startswith("movers t="):
            hits = re.search(r"hits_taken=(\d+)", line)
            records.append((float(line.split()[1][2:]), parse_movers(line), int(hits.group(1)) if hits else -1, weapons(line),
                            orders(line)))
    return records


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("orig")
    ap.add_argument("port")
    ap.add_argument("--every", type=float, default=0.0, help="only port shots on this multiple of seconds")
    args = ap.parse_args()
    orig = read_original(args.orig)
    port = read_port(args.port)
    if not orig or not port:
        sys.exit("no records: original %d, port %d" % (len(orig), len(port)))
    print("original probe: %d records over %.1f s; port: %d shots" % (len(orig), orig[-1][0], len(port)))
    for t, movers, port_hits, port_wp, port_ord in port:
        if args.every and abs(t / args.every - round(t / args.every)) > 1e-6:
            continue
        ot, hits, om, orig_wp, orig_ord = min(orig, key=lambda r: abs(r[0] - t))
        print("\n== t=%.2f (original %.2f, hits taken: original %d, port %d)" % (t, ot, hits, port_hits))
        if orig_wp or port_wp:
            print("  weapons (catalog/state/group/ammo): original %s | port %s" % (orig_wp or "-", port_wp or "-"))
        if orig_ord or port_ord:
            print("  orders (current:statuses per team): original %s | port %s%s" % (
                orig_ord or "-", port_ord or "-", "" if orig_ord == port_ord else "  <-- differ"))
        print("  id | orig s/mv/pw ht f   pos            h | port s/mv/pw ht f   pos            h | dist")
        for i in sorted(set(movers) | set(om)):
            a, b = om.get(i), movers.get(i)
            def cell(m):
                if not m:
                    return "%-40s" % "-"
                return "%2d/%3d/%2d %3d %2x (%7d,%6d,%7d) %4d" % (m["state"], m["maneuver"], m["power"], m["heat"], m["flags"],
                                                               m["pos"][0], m["pos"][1], m["pos"][2], m["heading"])
            dist = ""
            if a and b:
                dist = "%d" % round(sum((x - y) ** 2 for x, y in zip(a["pos"], b["pos"])) ** 0.5)
            print("  %2d | %s | %s | %s" % (i, cell(a), cell(b), dist))


if __name__ == "__main__":
    main()
