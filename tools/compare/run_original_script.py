#!/usr/bin/env python3
"""Replay a gameplay script against the original MW2 under Wine and capture the game area.

usage: run_original_script.py SCRIPT OUT_DIR [--seconds 60] [--interval 5] [--mission amy_scn1]
                              [--sound] [--until-exit] [--max-seconds 600]
                              [--video] [--video-fps 60]
                              [--refresh] [--no-cache] [--print-key]

Launches the original through tools/ati3dcif_shim/run_original.sh (sound off with -s unless
--sound, which also logs every WAIL32 sample call through the shim's MW2_CIF_SOUND), waits for
the shim's "frame 0" line in cif.log (the mission loop's first frame) and treats that as
t = 0. Script lines are "<seconds> <down|up|tap> <SDL key name>" (tools/compare/*.script); the
keys go to the Wine desktop through XTest with the pointer parked at the centre of the
640x480 game area, so the mouse device reads zero. The game area is captured as
orig%03d.png every --interval seconds of mission time. With --until-exit the capture goes
on past the script until SimMain tears the renderer down (ATI3DCIF_Term in cif.log) or the
process exits, at most --max-seconds, and the exit files MW2CAR.CFG / MW2MSN.CFG are copied
to OUT_DIR when the game rewrote them. --video also records the game area continuously
(ffmpeg x11grab at --video-fps, from before frame 0 with wall-clock frame times) and cuts it
to orig-video.mkv, which starts at t = 0 and ends with the capture.

Runs are cached in scratch/original-cache (MW2_ORIGINAL_CACHE_DIR), keyed by everything that
decides what the original does and what is captured: the script's bytes, the options, the
MW2_CIF_* / MW2_DESKTOP / MW2_DLL_OVERRIDES environment, the shim DLL the launcher installs,
the content of the game directory (C:\\MW2, without the logs and exit files runs write) and of
the CD root (D:), the Wine version, and this script and run_original.sh. A repeated run copies
the cached captures into OUT_DIR and prints the original run's log instead of starting Wine.
The original runs in real time, so a cached run is one sample of it: --refresh runs it again
and replaces the cache entry; --no-cache (or MW2_ORIGINAL_CACHE=0) neither reads nor writes
the cache; --print-key prints the key and its inputs without running.
"""
import argparse
import ctypes
import datetime
import hashlib
import json
import os
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SCRATCH = Path(os.environ.get("MW2_SCRATCH", ROOT / "scratch" / "original-runtime"))
DISPLAY = os.environ.get("MW2_DISPLAY", ":87")
CACHE = Path(os.environ.get("MW2_ORIGINAL_CACHE_DIR", ROOT / "scratch" / "original-cache"))
# Files in C:\MW2 that runs write and no mission start reads: the shim's and the game's logs,
# the exit files (SimMain writes MW2CAR.CFG and MW2MSN.CFG as it returns; only the shell reads
# them) and the shim's dumps. ATI3DCIF.DLL is the launcher's copy of the shim build.
RUN_OUTPUTS = {"mw2car.cfg", "mw2msn.cfg", "symlog.txt", "ati3dcif.dll"}

# SDL key names (as in the scripts) -> X keysym names.
KEYSYMS = {"Space": "space", "Left": "Left", "Right": "Right", "Up": "Up", "Down": "Down",
           ".": "period", ",": "comma", "Backspace": "BackSpace", "Return": "Return",
           "Escape": "Escape", "=": "equal", "-": "minus", "`": "grave", "\\": "backslash",
           ";": "semicolon", "'": "apostrophe", "/": "slash",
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


def tree_digest(root, skip=lambda relative: False):
    """SHA-256 over the relative paths and contents of the files under root."""
    digest = hashlib.sha256()
    root = Path(root).resolve()
    for path in sorted(p for p in root.rglob("*") if p.is_file()):
        relative = path.relative_to(root).as_posix()
        if skip(relative):
            continue
        with path.open("rb") as stream:
            digest.update(relative.encode() + b"\0" + hashlib.file_digest(stream, "sha256").digest())
    return digest.hexdigest()


def file_digest(path):
    with Path(path).open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def run_output(relative):
    name = relative.lower()
    return name.endswith(".log") or name in RUN_OUTPUTS or name.startswith("dump/")


def cache_inputs(args):
    """Everything that decides the original's run and its captures."""
    game = SCRATCH / "wineprefix" / "drive_c" / "MW2"
    shim = SCRATCH / "shim-build" / "ATI3DCIF.DLL"  # run_original.sh installs it when built
    if not shim.exists():
        shim = game / "ATI3DCIF.DLL"
    wine = subprocess.run(["wine", "--version"], capture_output=True, text=True, check=False).stdout.strip()
    return {
        "script": file_digest(args.script),
        "options": {"seconds": args.seconds, "interval": args.interval, "mission": args.mission,
                    "sound": args.sound, "until_exit": args.until_exit,
                    "max_seconds": args.max_seconds if args.until_exit else None,
                    "video_fps": args.video_fps if args.video else None},
        "environment": {name: value for name, value in sorted(os.environ.items())
                        if name.startswith("MW2_CIF_") or name in ("MW2_DESKTOP", "MW2_DLL_OVERRIDES")},
        "probe_every": os.environ.get("MW2_CIF_PROBE_EVERY", "5"),
        "shim": file_digest(shim) if shim.exists() else None,
        "game": tree_digest(game, run_output),
        "cd": tree_digest(SCRATCH / "cdroot") if (SCRATCH / "cdroot").is_dir() else None,
        "wine": wine,
        "tools": {"run_original_script.py": file_digest(__file__),
                  "run_original.sh": file_digest(ROOT / "tools/ati3dcif_shim/run_original.sh")},
    }


def cache_key(inputs):
    return hashlib.sha256(json.dumps(inputs, sort_keys=True).encode()).hexdigest()[:20]


def restore(entry, out):
    manifest = json.loads((entry / "manifest.json").read_text())
    for name in manifest["files"]:
        shutil.copy2(entry / "files" / name, out / name)
    sys.stdout.write((entry / "driver.txt").read_text())
    print(f"original: cached run {entry.name} from {manifest['created']} ({len(manifest['files'])} files; "
          "--refresh runs the original again)", flush=True)


def store(key, inputs, out, produced, log):
    CACHE.mkdir(parents=True, exist_ok=True)
    staging = Path(tempfile.mkdtemp(prefix=f".{key}-", dir=CACHE))
    (staging / "files").mkdir()
    for name in produced:
        shutil.copy2(out / name, staging / "files" / name)
    (staging / "driver.txt").write_text("".join(line + "\n" for line in log))
    created = datetime.datetime.now().astimezone().isoformat(timespec="seconds")
    (staging / "manifest.json").write_text(json.dumps(
        {"key": key, "created": created, "files": sorted(produced), "inputs": inputs}, indent=2, sort_keys=True))
    entry = CACHE / key
    if entry.exists():
        shutil.rmtree(entry)
    staging.rename(entry)
    print(f"original: cached as {entry}", flush=True)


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
    ap.add_argument("--video", action="store_true", help="also record the game area into orig-video.mkv")
    ap.add_argument("--video-fps", type=int, default=60)
    ap.add_argument("--refresh", action="store_true", help="run the original even when cached; replace the entry")
    ap.add_argument("--no-cache", action="store_true", help="neither read nor write the run cache")
    ap.add_argument("--print-key", action="store_true", help="print the cache key and its inputs, then stop")
    args = ap.parse_args()
    events = read_script(args.script)
    use_cache = not args.no_cache and os.environ.get("MW2_ORIGINAL_CACHE", "1") != "0"
    inputs = cache_inputs(args) if use_cache or args.print_key else None
    key = cache_key(inputs) if inputs else None
    if args.print_key:
        print(key)
        print(json.dumps(inputs, indent=2, sort_keys=True))
        return 0
    out = Path(args.out).resolve()
    out.mkdir(parents=True, exist_ok=True)
    if use_cache and not args.refresh and (CACHE / key / "manifest.json").exists():
        restore(CACHE / key, out)
        return 0
    log, produced = [], []

    def say(text):
        print(text, flush=True)
        log.append(text)

    complete = record(args, events, out, say, produced)
    if use_cache and complete:
        store(key, inputs, out, produced, log)
    elif use_cache:
        print("original: the game exited before the script's end; the run is not cached", flush=True)
    return 0


def display_up():
    return subprocess.run(["xdpyinfo", "-display", DISPLAY], stdout=subprocess.DEVNULL,
                          stderr=subprocess.DEVNULL, check=False).returncode == 0


def start_grab(path, fps):
    """Grabs the 640x480 game area losslessly; frame times are the wall clock (-copyts keeps
    them), so the cut can be placed at frame 0 afterwards."""
    path.unlink(missing_ok=True)
    return subprocess.Popen(["ffmpeg", "-nostdin", "-loglevel", "error", "-y", "-f", "x11grab",
                             "-use_wallclock_as_timestamps", "1", "-framerate", str(fps), "-video_size", "640x480",
                             "-i", f"{DISPLAY}+0,0", "-copyts", "-c:v", "libx264rgb", "-qp", "0",
                             "-preset", "ultrafast", str(path)])


def stop_grab(grabber):
    if grabber and grabber.poll() is None:
        grabber.send_signal(signal.SIGINT)  # ffmpeg finishes the file on SIGINT
        try:
            grabber.wait(timeout=30)
        except subprocess.TimeoutExpired:
            grabber.kill()


def cut_video(raw, path, t0_wall, seconds, fps):
    """Cuts the grab to [frame 0, frame 0 + seconds] at a constant fps."""
    probe = subprocess.run(["ffprobe", "-v", "error", "-show_entries", "format=start_time", "-of", "csv=p=0", str(raw)],
                           capture_output=True, text=True, check=False).stdout.strip()
    if not probe:
        return
    offset = t0_wall - float(probe)
    if offset < 0:
        raise SystemExit(f"the video grab started {-offset:.2f} s after frame 0")
    path.unlink(missing_ok=True)
    subprocess.run(["ffmpeg", "-nostdin", "-loglevel", "error", "-y", "-ss", f"{offset:.3f}", "-i", str(raw),
                    "-t", f"{seconds:.3f}", "-vf", f"fps={fps}", "-c:v", "libx264", "-crf", "10", "-preset", "fast",
                    "-pix_fmt", "yuv444p", str(path)], check=False)


def record(args, events, out, say, produced):
    """Runs the original under Wine; `produced` collects the files written to out. Returns
    False when the game went away before the script's end (without --until-exit), a run not
    worth keeping as the original's behaviour."""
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
    # Wait for the mission loop's first frame. The video grab starts as soon as the display
    # answers, so it is running by then; frame 0's wall-clock time places the cut.
    raw_video = out / "orig-video-raw.mkv"
    grabber = None
    start = time.monotonic()
    while True:
        if runner.poll() is not None:
            stop_grab(grabber)
            raise SystemExit("the original exited before its first frame:\n" + (runner.stdout.read() or ""))
        if args.video and grabber is None and display_up():
            grabber = start_grab(raw_video, args.video_fps)
        if cif.exists() and re.search(r"^frame 0 ", cif.read_text(errors="replace"), re.M):
            break
        if time.monotonic() - start > args.load_timeout:
            # A crash while loading leaves Wine's debugger holding the prefix; a later launch
            # would then queue behind it, so take the whole prefix down.
            runner.terminate()
            subprocess.run(["wineserver", "-k"], env=dict(os.environ, WINEPREFIX=str(SCRATCH / "wineprefix")), check=False)
            stop_grab(grabber)
            raise SystemExit("no frame 0 within the load timeout")
        time.sleep(0.02)
    t0 = time.monotonic()
    t0_wall = time.time()
    say(f"original: frame 0 after {t0 - start:.1f} s of loading")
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
            say(f"t={time.monotonic() - t0:.2f} mission ended ({ended})")
            break
        if kind == "shot":
            path = out / f"orig{payload:03d}.png"
            path.unlink(missing_ok=True)  # A failed capture must not leave an older run's frame.
            subprocess.run(["import", "-display", DISPLAY, "-window", "root", "-crop", "640x480+0+0", "+repage", str(path)],
                           check=False, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            if path.exists():
                produced.append(path.name)
            say(f"t={at:.2f} shot {path.name} (late {time.monotonic() - t0 - at:.3f} s)")
        else:
            _, action, key = payload
            if action in ("down", "tap"):
                x.key(key, True)
            if action == "up":
                x.key(key, False)
            if action == "tap":
                releases.append((at + 0.1, key))  # Held 0.1 s; the port holds a tap as long.
            say(f"t={at:.2f} {action} {key}")
    if grabber:
        end_wall = time.time()
        stop_grab(grabber)
        cut_video(raw_video, out / "orig-video.mkv", t0_wall, end_wall - t0_wall, args.video_fps)
        raw_video.unlink(missing_ok=True)
        if (out / "orig-video.mkv").exists():
            produced.append("orig-video.mkv")
        say(f"video orig-video.mkv: {end_wall - t0_wall:.2f} s from frame 0 at {args.video_fps} fps")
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
    complete = args.until_exit or runner.poll() is None
    env_kill = dict(os.environ, WINEPREFIX=str(SCRATCH / "wineprefix"))
    subprocess.run(["wineserver", "-k"], env=env_kill, check=False)
    runner.wait(timeout=60)
    say(runner.stdout.read().strip())
    if (out / "original-run.log").exists():
        produced.append("original-run.log")
    for name in ("cif.log", "probe.log", "sound.log"):
        if (game / name).exists():
            (out / name).write_bytes((game / name).read_bytes())
            produced.append(name)
    for name, before in exit_files.items():
        after = (game / name).stat().st_mtime if (game / name).exists() else None
        if after is not None and after != before:
            (out / name.lower()).write_bytes((game / name).read_bytes())
            produced.append(name.lower())
            say(f"exit file {name} rewritten by the game, copied to {out / name.lower()}")
        else:
            say(f"exit file {name} not rewritten")
    return complete


if __name__ == "__main__":
    sys.exit(main())
