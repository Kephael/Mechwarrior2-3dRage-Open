#!/usr/bin/env python3
"""Heading change over a run of HUD frames, read from the compass tape.

usage: compass_track.py FRAME_GLOB [--times FILE] [--interval S]

The tape (x 215..435, y 28..62 of the 640x480 game area) carries a tick every 5 degrees
and a label every 30, at 2 px per degree. Consecutive frames are matched by the
cross-correlation of their green pixels over shifts of +-40 px; the summed shift gives the
heading change. Frame times come from --times (a run_original_script.py log: "t=.. shot
NAME (late ..)", taking the scheduled time plus half the reported lateness) or from
--interval. Prints time, heading change since the first frame and rate per frame.
"""
import argparse
import glob
import re
import subprocess
import sys

PX_PER_DEG = 2.0


def strip(path):
    # 220x34 RGB strip through ImageMagick, so BMP and PNG both work without extra modules.
    raw = subprocess.run(["magick", path, "-crop", "220x34+215+28", "+repage", "-depth", "8", "rgb:-"],
                         check=True, capture_output=True).stdout
    w, h = 220, 34
    rows = []
    for y in range(h):
        row = []
        for x in range(w):
            r, g, b = raw[(y * w + x) * 3:(y * w + x) * 3 + 3]
            row.append(1 if g > 150 and r < 120 and b < 120 else 0)
        rows.append(row)
    return rows


def shift(a, b, span=40):
    best, best_score = 0, -1
    w = len(a[0])
    for s in range(-span, span + 1):
        score = 0
        for ra, rb in zip(a, b):
            for x in range(max(0, -s), min(w, w - s)):
                score += ra[x] & rb[x + s]
        if score > best_score:
            best, best_score = s, score
    return best


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("frames")
    ap.add_argument("--times")
    ap.add_argument("--interval", type=float, default=0.1)
    args = ap.parse_args()
    files = sorted(glob.glob(args.frames))
    times = {}
    if args.times:
        for line in open(args.times):
            m = re.match(r"t=([\d.]+) shot (\S+) \(late ([\d.]+) s\)", line)
            if m:
                times[m.group(2)] = float(m.group(1)) + float(m.group(3)) / 2
    prev = None
    total = 0.0
    last_t = None
    for i, f in enumerate(files):
        name = f.rsplit("/", 1)[-1]
        t = times.get(name, i * args.interval)
        s = strip(f)
        if prev is not None:
            d = shift(prev, s) / PX_PER_DEG
            total += d
            rate = d / (t - last_t) if t > last_t else 0.0
            print(f"{t:6.2f} {total:8.1f} {rate:7.1f}")
        prev, last_t = s, t
    return 0


if __name__ == "__main__":
    sys.exit(main())
