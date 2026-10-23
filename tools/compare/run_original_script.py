#!/usr/bin/env python3
"""Replay a gameplay script against the original MW2 under Wine and capture the game area.

usage: run_original_script.py SCRIPT OUT_DIR [--seconds 60] [--interval 5] [--mission amy_scn1]
                              [--sound] [--until-exit] [--max-seconds 600]

Launches the original through tools/ati3dcif_shim/run_original.sh (sound off with -s unless
--sound, which also logs every WAIL32 sample call through the shim's MW2_CIF_SOUND), waits for
the shim's "frame 0" line in cif.log (the mission loop's first frame) and treats that as
t = 0. Script lines are "<seconds> <down|up|tap> <SDL key name>" (tools/compare/*.script); the
keys go to the Wine desktop through XTest with the pointer parked at the centre of the
640x480 game area, so the mouse device reads zero. The game area is captured as
orig%03d.png every --interval seconds of mission time. With --until-exit the capture goes
on past the script until SimMain tears the renderer down (ATI3DCIF_Term in cif.log) or the
process exits, at most --max-seconds, and the exit files MW2CAR.CFG / MW2MSN.CFG are copied
to OUT_DIR when the game rewrote them.
"""
import argparse
import ctypes
import os
import re
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SCRATCH = Path(os.environ.get("MW2_SCRATCH", ROOT / "scratch" / "original-runtime"))
DISPLAY = os.environ.get("MW2_DISPLAY", ":87")

# SDL key names (as in the scripts) -> X keysym names.
KEYSYMS = {"Space": "space", "Left": "Left", "Right": "Right", "Up": "Up", "Down": "Down",
           ".": "period", ",": "comma", "Backspace": "BackSpace", "Return": "Return",
           "Escape": "Escape", "=": "equal", "-": "minus", "`": "grave",
           "Left_Ctrl": "Control_L", "Left_Alt": "Alt_L", "Left_Shift": "Shift_L"}


def keysym(name):
    if name in KEYSYMS:
        return KEYSYMS[name]
    if len(name) == 1:
        return name.lower()
    return name  # F1.. and the like share their names


def read_script(path):
    events = []
    for line in Path(path).read_text().splitlines():
        line = line.split("#", 1)[0].split()
        if len(line) != 3:
            continue
        seconds, action, key = float(line[0]), line[1], line[2]
        if action not in ("down", "up", "tap"):
            raise SystemExit(f"bad action {action}")
        events.append((seconds, action, key))
    return sorted(events, key=lambda e: e[0])


class XTest:
    def __init__(self, display):
        self.x11 = ctypes.CDLL("libX11.so.6")
        self.xtst = ctypes.CDLL("libXtst.so.6")
        self.x11.XOpenDisplay.restype = ctypes.c_void_p
        self.x11.XOpenDisplay.argtypes = [ctypes.c_char_p]
        self.x11.XStringToKeysym.restype = ctypes.c_ulong
        self.x11.XStringToKeysym.argtypes = [ctypes.c_char_p]
        self.x11.XKeysymToKeycode.restype = ctypes.c_ubyte
        self.x11.XKeysymToKeycode.argtypes = [ctypes.c_void_p, ctypes.c_ulong]
        self.x11.XFlush.argtypes = [ctypes.c_void_p]
        self.xtst.XTestFakeKeyEvent.argtypes = [ctypes.c_void_p, ctypes.c_uint, ctypes.c_int, ctypes.c_ulong]
        self.xtst.XTestFakeMotionEvent.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_ulong]
        self.dpy = self.x11.XOpenDisplay(display.encode())
        if not self.dpy:
            raise SystemExit(f"cannot open display {display}")

    def code(self, name):
        sym = self.x11.XStringToKeysym(keysym(name).encode())
        code = self.x11.XKeysymToKeycode(self.dpy, sym)
        if not code:
            raise SystemExit(f"no keycode for {name}")
        return code

    def key(self, name, down):
        self.xtst.XTestFakeKeyEvent(self.dpy, self.code(name), 1 if down else 0, 0)
        self.x11.XFlush(self.dpy)

    def move(self, x, y):
        self.xtst.XTestFakeMotionEvent(self.dpy, -1, x, y, 0)
        self.x11.XFlush(self.dpy)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("script")
    ap.add_argument("out")
    ap.add_argument("--seconds", type=float, default=60.0)
    ap.add_argument("--interval", type=float, default=5.0)
    ap.add_argument("--mission", default="amy_scn1")
    ap.add_argument("--load-timeout", type=float, default=120.0)
    ap.add_argument("--sound", action="store_true", help="sound on (no -s) and the shim's WAIL32 call log")
    ap.add_argument("--until-exit", action="store_true", help="keep capturing until SimMain exits")
    ap.add_argument("--max-seconds", type=float, default=600.0)
    args = ap.parse_args()
    events = read_script(args.script)
    out = Path(args.out).resolve()
    out.mkdir(parents=True, exist_ok=True)
    game = SCRATCH / "wineprefix" / "drive_c" / "MW2"
    cif = game / "cif.log"
    probe = game / "probe.log"
    sound_log = game / "sound.log"
    for stale in (cif, probe, sound_log):
        if stale.exists():
            stale.unlink()
    exit_files = {name: ((game / name).stat().st_mtime if (game / name).exists() else None)
                  for name in ("MW2CAR.CFG", "MW2MSN.CFG")}
    end = args.max_seconds if args.until_exit else args.seconds
    budget = args.load_timeout + end + 45
    # The shim's MW2_CIF_PROBE logs every mover's AI state, power state, position and
    # heading from the original's memory every few frames (compare_probe.py reads it).
    env = dict(os.environ, MW2_SCRATCH=str(SCRATCH), MW2_DISPLAY=DISPLAY,
               MW2_CIF_PROBE="C:\\MW2\\probe.log", MW2_CIF_PROBE_EVERY=os.environ.get("MW2_CIF_PROBE_EVERY", "5"))
    if args.sound:
        env["MW2_CIF_SOUND"] = "C:\\MW2\\sound.log"
    game_args = args.mission.split() + ([] if args.sound else ["-s"])  # e.g. "tnj1SCN1 -b=ljftrai" (a training course)
    runner = subprocess.Popen(["bash", str(ROOT / "tools/ati3dcif_shim/run_original.sh"), "--seconds", str(int(budget)),
                               "--interval", "1", "--log", str(out / "original-run.log"), "--"] + game_args,
                              env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    # Wait for the mission loop's first frame.
    start = time.monotonic()
    while True:
        if runner.poll() is not None:
            raise SystemExit("the original exited before its first frame:\n" + (runner.stdout.read() or ""))
        if cif.exists() and re.search(r"^frame 0 ", cif.read_text(errors="replace"), re.M):
            break
        if time.monotonic() - start > args.load_timeout:
            runner.terminate()
            raise SystemExit("no frame 0 within the load timeout")
        time.sleep(0.02)
    t0 = time.monotonic()
    print(f"original: frame 0 after {t0 - start:.1f} s of loading", flush=True)
    x = XTest(DISPLAY)
    x.move(320, 240)
    timeline = [(e[0], "event", e) for e in events]
    n = 0
    while n * args.interval <= end + 1e-6:
        timeline.append((n * args.interval, "shot", n))
        n += 1
    timeline.sort(key=lambda item: (item[0], item[1] != "shot"))
    releases = []
    last_check = 0.0
    ended = None

    def mission_ended():
        if runner.poll() is not None:
            return "process exit"
        if cif.exists() and "ATI3DCIF_Term" in cif.read_text(errors="replace"):
            return "ATI3DCIF_Term"
        return None

    for at, kind, payload in timeline:
        while True:
            now = time.monotonic() - t0
            due = [r for r in releases if r[0] <= now]
            for r in due:
                x.key(r[1], False)
                releases.remove(r)
            if args.until_exit and now - last_check >= 0.5:
                last_check = now
                ended = mission_ended()
                if ended:
                    break
            if now >= at:
                break
            time.sleep(min(0.005, at - now))
        if ended:
            print(f"t={time.monotonic() - t0:.2f} mission ended ({ended})", flush=True)
            break
        if kind == "shot":
            path = out / f"orig{payload:03d}.png"
            subprocess.run(["import", "-display", DISPLAY, "-window", "root", "-crop", "640x480+0+0", "+repage", str(path)],
                           check=False, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            print(f"t={at:.2f} shot {path.name} (late {time.monotonic() - t0 - at:.3f} s)", flush=True)
        else:
            _, action, key = payload
            if action in ("down", "tap"):
                x.key(key, True)
            if action == "up":
                x.key(key, False)
            if action == "tap":
                releases.append((at + 0.1, key))  # Two port updates.
            print(f"t={at:.2f} {action} {key}", flush=True)
    time.sleep(0.2)
    for r in releases:
        x.key(r[1], False)
    if args.until_exit:
        # SimMain writes MW2CAR.CFG and mw2msn.cfg as it returns; give the process time to
        # finish after the renderer went away.
        waited = time.monotonic()
        while runner.poll() is None and time.monotonic() - waited < 40:
            if all(exit_files[k] != ((game / k).stat().st_mtime if (game / k).exists() else None) for k in exit_files):
                time.sleep(2)
                break
            time.sleep(0.5)
    env_kill = dict(os.environ, WINEPREFIX=str(SCRATCH / "wineprefix"))
    subprocess.run(["wineserver", "-k"], env=env_kill, check=False)
    runner.wait(timeout=60)
    print(runner.stdout.read().strip())
    for name in ("cif.log", "probe.log", "sound.log"):
        if (game / name).exists():
            (out / name).write_bytes((game / name).read_bytes())
    for name, before in exit_files.items():
        after = (game / name).stat().st_mtime if (game / name).exists() else None
        if after is not None and after != before:
            (out / name.lower()).write_bytes((game / name).read_bytes())
            print(f"exit file {name} rewritten by the game, copied to {out / name.lower()}", flush=True)
        else:
            print(f"exit file {name} not rewritten", flush=True)


if __name__ == "__main__":
    sys.exit(main())
