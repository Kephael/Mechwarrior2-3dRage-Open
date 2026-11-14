#!/usr/bin/env python3
"""Line up the original's WAIL32 call log (shim MW2_CIF_SOUND) with the port's audio log.

usage: compare_sound.py ORIG_SOUND_LOG PORT_TELEMETRY [--window SECONDS] [--step SECONDS]
                        [--sounds MECH2_LIST_OUTPUT]

The original's log has one line per AIL call ("snd frame=F tick=T start h=.. ch=.. id=0x..
pri=0x.. vol=V pan=P ..."); its time is (tick - the tick at the shim's frame 0) / 181.998, real seconds (FUN_10008740's
Miles timer, 1193180 / 6556 ticks a second), taken at the sample's start tick (st=) when a
distance delay puts it after the init. The
port's telemetry (mech2 play --audio-wav) prints "tick N: channel C sound 0xID NAME [voice]
vol=V pan=P rate=R pri=0xP" for every sample start; its time is N times the run's --step
(default 0.05). The report lists
the sample starts of both sides in time order, matches each original start with the nearest
unmatched port start of the same sound within --window seconds, and sums the counts per
sound, then prints the MCI (CD audio) commands beside the port's track.
"""
import argparse
import re
import sys
from collections import Counter, OrderedDict

# The original's tick clock: a Miles timer on PIT divisor 6556 (FUN_10008740).
TIMER_TICKS_PER_SECOND = 1193180 / 6556
# The id both sides' file samples are compared under (the port's priority word 0x1000).
FILE_SAMPLE = -1

ORIG = re.compile(r"snd frame=(\d+) tick=(-?\d+) (\w[\w-]*) h=0x([0-9a-f]+)(.*)")
# AIL_allocate_file_sample (FUN_10031ac0): the RIFF header's length names the WAVE resource.
FILE = re.compile(r"snd frame=\d+ file h=0x([0-9a-f]+) bytes=\S+ head=52494646([0-9a-f]{8})")
PORT = re.compile(r"tick (\d+): channel (\d+) sound 0x([0-9a-f]+) (\S*)( voice)? vol=(-?\d+) pan=(-?\d+) rate=(\d+) pri=0x([0-9a-f]+)")


def field(rest, name, base=10, default=None):
    m = re.search(r"\b%s=(0x)?(-?[0-9a-f]+)" % re.escape(name), rest)
    if not m:
        return default
    return int(m.group(2), 16 if m.group(1) else base)


def read_sizes(path):
    """`mech2 list MW2.PRJ` lines (SNDS:id NAME size offset): resource size -> (id, name)."""
    sizes = {}
    for line in open(path):
        m = re.match(r"SNDS:(\d+)\s+(\S+)\s+(\d+)", line)
        if m:
            sizes.setdefault(int(m.group(3)), (int(m.group(1)), m.group(2).split(".")[0]))
    return sizes


def read_original(path, sizes=None):
    """A streamed sample (FUN_100316e0 / FUN_10031500) starts with AIL_init_sample followed
    by the volume, pan and rate setters and the first buffer load; AIL_start_sample is
    only used for file samples (FUN_10031ac0). Each init event is a start, completed with
    the first volume / pan / rate / start-tick values set on the handle afterwards."""
    tick0 = None
    events, mci = [], []
    riff = {}  # handle -> the RIFF length of its last AIL_allocate_file_sample
    for line in open(path, errors="replace"):
        m = FILE.match(line)
        if m:
            riff[m.group(1)] = int.from_bytes(bytes.fromhex(m.group(2)), "little") + 8
            continue
        m = re.match(r"snd frame0 tick=(-?\d+)", line)
        if m:
            tick0 = int(m.group(1))
            continue
        m = ORIG.match(line)
        if not m:
            continue
        frame, tick, what, handle, rest = int(m.group(1)), int(m.group(2)), m.group(3), m.group(4), m.group(5)
        rec = dict(frame=frame, tick=tick, what=what, handle=handle, riff=riff.get(handle), ch=field(rest, "ch"), id=field(rest, "id", 16),
                   pri=field(rest, "pri", 16), vol=field(rest, "vol"), pan=field(rest, "pan"), rate=field(rest, "rate"),
                   st=field(rest, "st"), v=field(rest, "v"), rest=rest.strip())
        (mci if what == "mci" else events).append(rec)
    # A handle whose first logged event is a setter was started before the hooks were in
    # place (MECTURX2 on the first frame); that event stands in for its init.
    seen = set()
    for e in events:
        if e["handle"] in seen:
            continue
        seen.add(e["handle"])
        if e["what"] not in ("init", "start") and e["id"] is not None:
            e["what"] = "init"
            e["synthetic"] = True
    starts, others = [], []
    by_handle = {}
    for i, e in enumerate(events):
        by_handle.setdefault(e["handle"], []).append(i)
    position = {i: n for indices in by_handle.values() for n, i in enumerate(indices)}
    for i, e in enumerate(events):
        if e["what"] not in ("init", "start"):
            others.append(e)
            continue
        # The init line still shows the handle's previous start tick; the new one comes with
        # the first setter after the sample starts. The rate setter right after the init does
        # not count: FUN_10030df0 calls it before FUN_100316e0 stores the start tick, so it
        # still shows the previous sample's, a future one when that sample was taken over
        # during its distance delay.
        start = dict(e, vol=None, pan=None, rate=None, st=None)
        later = by_handle[e["handle"]]
        for j in later[position[i] + 1:]:
            f = events[j]
            if f["what"] == "rate" and f["tick"] == e["tick"]:
                if start["rate"] is None:
                    start["rate"] = f["v"]
                continue
            if f["what"] in ("init", "start", "end") and start["st"] is None and f["st"] is not None \
                    and f["st"] > f["tick"]:
                # Stolen or replaced before its delayed start tick: never heard.
                start["unheard"] = True
            if f["what"] in ("init", "start"):
                break
            near = f["tick"] - e["tick"] <= 40
            if near and f["what"] == "volume" and start["vol"] is None:
                start["vol"] = f["v"]
            if near and f["what"] == "pan" and start["pan"] is None:
                start["pan"] = f["v"]
            if near and f["what"] == "rate" and start["rate"] is None:
                start["rate"] = f["v"]
            if f["st"] is not None and f["st"] >= e["tick"] and start["st"] is None:
                start["st"] = f["st"]
            if not near and start["st"] is not None:
                break
        if start.get("unheard"):
            continue
        if start["id"] is None:
            if e["what"] != "start":
                continue  # A handle outside the DAT_10183a70 block (no channel): nothing to match.
            # FUN_10031ac0's file samples (TSK emitters, AIL_allocate_file_sample) carry no
            # sound id in the log: --sounds names them by the RIFF length, else they are
            # matched as one kind against the port's 0x1000 loops.
            start["id"] = sizes[start["riff"]][0] if sizes and start["riff"] in sizes else FILE_SAMPLE
        starts.append(start)
    # FUN_100319a0 delays a positional sound by its distance: the start tick (+0x3a8, st=)
    # lies after the init, and the port logs a start when it begins playing. A chained
    # sample keeps the first sample's start tick, which lies before its own init.
    for e in starts:
        e["init_tick"] = e["tick"]
        if e["st"] is not None:
            e["tick"] = e["st"]
    starts.sort(key=lambda e: e["tick"])
    if tick0 is None and starts:
        tick0 = starts[0]["tick"]
    for r in starts + others + mci:
        r["t"] = (r["tick"] - (tick0 or 0)) / TIMER_TICKS_PER_SECOND
    return starts, others, mci, tick0


def read_port(path, step, named_files=False):
    starts, track = [], None
    for line in open(path, errors="replace"):
        m = re.match(r"cd track (-?\d+)", line)
        if m:
            track = int(m.group(1))
        m = PORT.match(line)
        if not m:
            continue
        sound, priority = int(m.group(3), 16), int(m.group(9), 16)
        starts.append(dict(t=int(m.group(1)) * step, ch=int(m.group(2)),
                           id=FILE_SAMPLE if priority & 0x1000 and not named_files else sound, sound=sound,
                           name=m.group(4),
                           voice=bool(m.group(5)), vol=int(m.group(6)), pan=int(m.group(7)), rate=int(m.group(8)),
                           pri=int(m.group(9), 16)))
    return starts, track


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("orig")
    ap.add_argument("port")
    ap.add_argument("--window", type=float, default=3.0)
    ap.add_argument("--step", type=float, default=0.05, help="the port run's --step")
    ap.add_argument("--sounds", help="`mech2 list MW2.PRJ` output, to name the original's file samples")
    ap.add_argument("--list", action="store_true", help="print every start of both sides in time order")
    args = ap.parse_args()
    sizes = read_sizes(args.sounds) if args.sounds else None
    o_starts, o_others, o_mci, tick0 = read_original(args.orig, sizes)
    p_starts, p_track = read_port(args.port, args.step, sizes is not None)
    if not o_starts and not p_starts:
        sys.exit("no sample starts on either side")
    names = {s["id"]: s["name"] for s in p_starts if s["name"] and s["id"] != FILE_SAMPLE}
    names[FILE_SAMPLE] = "file"
    for i, n in (sizes or {}).values():
        names.setdefault(i, n)
    name = lambda i: names.get(i, "?")
    print("original: %d sample starts (%d other AIL events, %d MCI lines, frame-0 tick %s); port: %d starts, cd track %s"
          % (len(o_starts), len(o_others), len(o_mci), tick0, len(p_starts), p_track))
    # Match starts of the same sound within the window.
    unmatched = list(range(len(p_starts)))
    pairs = []
    for o in o_starts:
        best = None
        for j in unmatched:
            p = p_starts[j]
            if p["id"] != o["id"] or abs(p["t"] - o["t"]) > args.window:
                continue
            if best is None or abs(p["t"] - o["t"]) < abs(p_starts[best]["t"] - o["t"]):
                best = j
        if best is not None:
            unmatched.remove(best)
        pairs.append((o, p_starts[best] if best is not None else None))
    matched = sum(1 for _, p in pairs if p)
    print("matched %d of %d original starts to a port start of the same sound within %.1f s; %d port starts unmatched"
          % (matched, len(o_starts), args.window, len(unmatched)))
    print("\nper sound (id name: original count / port count, first start original / port):")
    o_count, p_count = Counter(o["id"] for o in o_starts), Counter(p["id"] for p in p_starts)
    o_first = {}
    for o in o_starts:
        o_first.setdefault(o["id"], o["t"])
    p_first = {}
    for p in p_starts:
        p_first.setdefault(p["id"], p["t"])
    for i in sorted(set(o_count) | set(p_count), key=lambda k: min(o_first.get(k, 1e9), p_first.get(k, 1e9))):
        print("  0x%-4x %-9s %3d / %-3d   %7s / %-7s" % (i, name(i), o_count[i], p_count[i],
              "%.2f" % o_first[i] if i in o_first else "-", "%.2f" % p_first[i] if i in p_first else "-"))
    # Volume, pan and priority agreement over the matched pairs.
    diffs = Counter()
    for o, p in pairs:
        if not p:
            continue
        for k in ("vol", "pan", "pri", "rate"):
            if o.get(k) is not None and o[k] != p[k]:
                diffs[k] += 1
                if k == "vol" and abs(o[k] - p[k]) <= 2:
                    diffs[k] -= 1  # Distance rounding; counted as agreement.
    print("\nmatched pairs with a differing argument: " + ", ".join("%s %d" % kv for kv in diffs.items()) if diffs
          else "\nmatched pairs agree on volume, pan, rate and priority")
    if args.list:
        print("\n   time  side  id    name      ch  vol pan  rate   pri")
        for s, side in sorted([(o, "orig") for o in o_starts] + [(p, "port") for p in p_starts], key=lambda x: x[0]["t"]):
            print("  %6.2f  %s  0x%-3x %-9s %2s %4s %3s %6s  0x%x" % (s["t"], side, s["id"], name(s["id"]), s.get("ch"),
                  s.get("vol"), s.get("pan"), s.get("rate"), s.get("pri") or 0))
    else:
        print("\nfirst 40 pairs (original start -> nearest port start of the same sound):")
        for o, p in pairs[:40]:
            print("  %6.2f 0x%-3x %-9s vol %-4s pan %-3s pri 0x%-4x | %s" % (o["t"], o["id"], name(o["id"]), o["vol"], o["pan"], o["pri"] or 0,
                  "%6.2f vol %-4d pan %-3d pri 0x%x" % (p["t"], p["vol"], p["pan"], p["pri"]) if p else "-"))
    if o_mci:
        print("\noriginal MCI commands (port cd track %s):" % p_track)
        for m in o_mci[:30]:
            print("  %7.2f %s" % (m["t"], m["rest"]))


if __name__ == "__main__":
    main()
