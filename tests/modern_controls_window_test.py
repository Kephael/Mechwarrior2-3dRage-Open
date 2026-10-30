#!/usr/bin/env python3
"""Asset-gated interactive `mech2 play --controls modern` window driven through XTEST on Xvfb.

The modern controls (ModernControls) are unit-tested; this drives the interactive loop's SDL
side: key events, the captured mouse's relative motion, the buttons and the wheel. The window
runs on a private Xvfb display and `--run-seconds` ends it with
  modern t=... throttle=... pan=... tilt=... heading=... zoom=... shots=...
Times are wall-clock seconds from the launch; the 'Mech powers up for about 6.5 s first.
Skipped (77) without Xvfb or libXtst.
"""
import ctypes
import ctypes.util
import os
import re
import shutil
import subprocess
import sys
import time


def main(executable, project):
    if not shutil.which("Xvfb") or not ctypes.util.find_library("Xtst") or not ctypes.util.find_library("X11"):
        print("modern controls window test skipped: no Xvfb or libXtst")
        return 77
    read, write = os.pipe()
    xvfb = subprocess.Popen(["Xvfb", "-displayfd", str(write), "-screen", "0", "1280x1024x24", "-nolisten", "tcp"],
                            pass_fds=(write,), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    os.close(write)
    with os.fdopen(read) as f:
        display = ":" + f.readline().strip()
    try:
        return drive(executable, project, display)
    finally:
        xvfb.terminate()
        xvfb.wait()


def drive(executable, project, display):
    x11 = ctypes.CDLL(ctypes.util.find_library("X11"))
    xtst = ctypes.CDLL(ctypes.util.find_library("Xtst"))
    x11.XOpenDisplay.restype = ctypes.c_void_p
    x11.XOpenDisplay.argtypes = [ctypes.c_char_p]
    x11.XStringToKeysym.restype = ctypes.c_ulong
    x11.XStringToKeysym.argtypes = [ctypes.c_char_p]
    x11.XKeysymToKeycode.restype = ctypes.c_ubyte
    x11.XKeysymToKeycode.argtypes = [ctypes.c_void_p, ctypes.c_ulong]
    x11.XFlush.argtypes = [ctypes.c_void_p]
    x11.XCloseDisplay.argtypes = [ctypes.c_void_p]
    xtst.XTestFakeKeyEvent.argtypes = [ctypes.c_void_p, ctypes.c_uint, ctypes.c_int, ctypes.c_ulong]
    xtst.XTestFakeButtonEvent.argtypes = [ctypes.c_void_p, ctypes.c_uint, ctypes.c_int, ctypes.c_ulong]
    xtst.XTestFakeRelativeMotionEvent.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_int, ctypes.c_ulong]
    xtst.XTestFakeMotionEvent.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_ulong]
    d = x11.XOpenDisplay(display.encode())
    assert d, f"cannot open {display}"
    # The pointer over the centred 960 x 720 window before it opens: with no window manager the
    # keyboard focus follows it, and the capture starts without a jump.
    xtst.XTestFakeMotionEvent(d, -1, 640, 512, 0)
    x11.XFlush(d)
    env = dict(os.environ, DISPLAY=display, SDL_VIDEODRIVER="x11", SDL_AUDIODRIVER="dummy")
    env.pop("WAYLAND_DISPLAY", None)
    start = time.monotonic()
    game = subprocess.Popen([executable, "play", project, "AMY_SCN1.BWD", "TBR00STD.MEK", "--controls", "modern",
                             "--renderer", "software", "--run-seconds", "15"],
                            env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)

    def at(seconds):
        time.sleep(max(0.0, start + seconds - time.monotonic()))

    def key(name, down):
        xtst.XTestFakeKeyEvent(d, x11.XKeysymToKeycode(d, x11.XStringToKeysym(name.encode())), down, 0)
        x11.XFlush(d)

    def button(number, down):
        xtst.XTestFakeButtonEvent(d, number, down, 0)
        x11.XFlush(d)

    at(9.0); key("w", 1)          # THROTTLE_UP: full in 1.33 s.
    at(9.5); key("d", 1)          # legs_pan_plus while walking on flat ground.
    at(10.5); key("d", 0)
    at(11.0); key("w", 0)
    for i in range(20):           # 200 counts right: 10 degrees of torso pan.
        at(11.5 + i * 0.02)
        xtst.XTestFakeRelativeMotionEvent(d, 10, 0, 0)
        x11.XFlush(d)
    at(12.0)
    for _ in range(2):            # Two wheel notches up: zoom 2.
        button(4, 1)
        button(4, 0)
    at(12.5); button(1, 1)        # FIRE_GROUP_1 held.
    at(13.5); button(1, 0)
    out, _ = game.communicate(timeout=120)
    x11.XCloseDisplay(d)
    assert game.returncode == 0, f"the interactive run failed\n{out}"
    m = re.search(r"^modern t=\S+ throttle=(\S+) reverse=(\d) pan=(\S+) tilt=(\S+) twist=\S+ pitch=\S+ heading=(\S+) "
                  r"pos=\S+ look=(\S+),(\S+) zoom=(\S+) shots=(\d+)", out, re.M)
    assert m, f"no modern report\n{out}"
    throttle, reverse, pan, tilt, heading = float(m[1]), int(m[2]), float(m[3]), float(m[4]), float(m[5])
    zoom, shots = float(m[8]), int(m[9])
    print(m[0])
    assert throttle == 1.0 and reverse == 0, "W held 2 s takes the throttle to full"
    assert heading != 315.0, "D turned the legs"
    assert abs(pan - 10.0) < 0.5 and tilt == 0.0, "200 counts of relative motion turn the torso 10 degrees"
    assert zoom == 2.0, "two wheel notches double the zoom"
    assert shots > 0, "the left button fired group 1"
    print("modern controls window test passed")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1], sys.argv[2]))
