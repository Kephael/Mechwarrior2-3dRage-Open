#!/usr/bin/env python3
"""Asset-gated in-game settings, driven through XTEST on a private Xvfb display.

SimMain's hand-over: the mission's Esc menu changes the resolution, display and controls live and
saves them beside mw2prm.cfg (MECH2DSP.CFG, MECH2CTL.CFG), where the next mission reads them. A
scheme change under the open menu must leave the keyboard working: the modern controls act on a
key's press and the original's on its release, so a key down across the change is heard once.
`--run-seconds` ends each mission with its "settings ..." line and, under modern controls, its
"modern ..." line and the game clock (a stuck menu pauses it).

The shell: Options > Modern Controls rebinds through the window's raw keys, buttons and wheel.
Skipped (77) without Xvfb or libXtst.
"""
import ctypes
import ctypes.util
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import time

SCREEN = (1600, 1200)
RUN_SECONDS = 30
# The XTEST buttons (4 and 5 are SDL's wheel).
BUTTON_LEFT, BUTTON_RIGHT, WHEEL_UP = 1, 3, 4
TICKS_PER_SECOND = 181.998


class Display:
    def __init__(self, display):
        self.name = display
        self.x11 = ctypes.CDLL(ctypes.util.find_library("X11"))
        self.xtst = ctypes.CDLL(ctypes.util.find_library("Xtst"))
        self.x11.XOpenDisplay.restype = ctypes.c_void_p
        self.x11.XOpenDisplay.argtypes = [ctypes.c_char_p]
        self.x11.XStringToKeysym.restype = ctypes.c_ulong
        self.x11.XStringToKeysym.argtypes = [ctypes.c_char_p]
        self.x11.XKeysymToKeycode.restype = ctypes.c_ubyte
        self.x11.XKeysymToKeycode.argtypes = [ctypes.c_void_p, ctypes.c_ulong]
        self.x11.XFlush.argtypes = [ctypes.c_void_p]
        self.x11.XCloseDisplay.argtypes = [ctypes.c_void_p]
        self.xtst.XTestFakeKeyEvent.argtypes = [ctypes.c_void_p, ctypes.c_uint, ctypes.c_int, ctypes.c_ulong]
        self.xtst.XTestFakeButtonEvent.argtypes = [ctypes.c_void_p, ctypes.c_uint, ctypes.c_int, ctypes.c_ulong]
        self.xtst.XTestFakeRelativeMotionEvent.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_int, ctypes.c_ulong]
        self.xtst.XTestFakeMotionEvent.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_ulong]
        self.d = self.x11.XOpenDisplay(display.encode())
        assert self.d, f"cannot open {display}"

    def key(self, name, down):
        code = self.x11.XKeysymToKeycode(self.d, self.x11.XStringToKeysym(name.encode()))
        self.xtst.XTestFakeKeyEvent(self.d, code, down, 0)
        self.x11.XFlush(self.d)

    def tap(self, name, hold=0.4):
        # The menu reads one key a frame and ignores a key on a page's first frame, as the
        # original does: at a Debug build's software frame rate (why these windows are small),
        # a tap must leave the page a few frames.
        self.key(name, 1)
        time.sleep(hold)
        self.key(name, 0)
        time.sleep(hold)

    def button(self, number, down):
        self.xtst.XTestFakeButtonEvent(self.d, number, down, 0)
        self.x11.XFlush(self.d)

    def press(self, number):
        self.button(number, 1)
        time.sleep(0.1)
        self.button(number, 0)
        time.sleep(0.1)

    def move_to(self, x, y):
        self.xtst.XTestFakeMotionEvent(self.d, -1, x, y, 0)
        self.x11.XFlush(self.d)
        time.sleep(0.05)

    def move_by(self, dx, dy):
        self.xtst.XTestFakeRelativeMotionEvent(self.d, dx, dy, 0)
        self.x11.XFlush(self.d)

    def click(self, x, y):
        self.move_to(x, y)
        self.press(BUTTON_LEFT)

    def env(self):
        env = dict(os.environ, DISPLAY=self.name, SDL_VIDEODRIVER="x11", SDL_AUDIODRIVER="dummy")
        env.pop("WAYLAND_DISPLAY", None)
        return env


def shell_params(command_line, mek):
    """A mw2prm.cfg (0x218 bytes) as sim_main_handover_test.py builds it."""
    data = bytearray(0x218)
    struct.pack_into("<i", data, 0x000, 0x414)
    struct.pack_into("<iiiii", data, 0x010, 0, 0, 3, 1, 100)
    struct.pack_into("<i", data, 0x024, 12)
    data[0x028:0x028 + len(mek)] = mek.encode()
    data[0x038:0x038 + 6] = b"Tester"
    data[0x118:0x118 + len(command_line)] = command_line.encode()
    return bytes(data)


def mission(x, executable, project, save, *options):
    """Starts one hand-over mission; the second result waits for a wall-clock time into it."""
    start = time.monotonic()
    x.move_to(SCREEN[0] // 2, SCREEN[1] // 2)  # With no window manager the focus follows the pointer.
    game = subprocess.Popen([executable, "sim-main", project, str(save / "mw2prm.cfg"), "--renderer", "software",
                             "--run-seconds", str(RUN_SECONDS), *options], env=x.env(), stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, text=True)
    return game, lambda seconds: time.sleep(max(0.0, start + seconds - time.monotonic()))


def finish(game):
    out, _ = game.communicate(timeout=180)
    assert game.returncode == 0, f"the mission failed\n{out}"
    s = re.search(r"^settings window=(\d+)x(\d+) fullscreen=(\d) relative=(\d) scheme=(\w+) sensitivity=(\S+) invert=(\d) "
                  r"decay=(\d) groups=(\d) legs=(\d)", out, re.M)
    assert s, f"no settings line\n{out}"
    print(s[0])
    clock = re.search(r"^realtime: wall=(\S+) game_ticks=(\d+)", out, re.M)
    assert clock, f"no clock line\n{out}"
    modern = re.search(r"^modern t=\S+ throttle=(\S+) reverse=\d pan=(\S+) tilt=(\S+) twist=\S+ pitch=\S+ heading=\S+ "
                       r"pos=\S+ look=\S+ zoom=(\S+) shots=\d+", out, re.M)
    if modern:
        print(modern[0])
    return s, clock, modern, out


def read(save, name):
    return (save / name).read_text()


def in_menu_changes(x, executable, project, save):
    # Modern by default, as a save directory without MECH2CTL.CFG starts. Esc cancels; Accept
    # takes the new size at once and the options under the running controls.
    game, at = mission(x, executable, project, save, "--resolution", "640x480", "--windowed")
    at(9.0)
    x.tap("Escape")
    x.tap("2")          # GRAPHICS
    x.tap("4")          # 1024x768, cancelled:
    x.tap("Escape")
    x.tap("2")
    x.tap("4")          # 1024x768
    x.tap("4")          # 800x600
    x.tap("0")          # Accept
    x.tap("6")          # CONTROLS
    x.tap("2")          # Sensitivity 1.25
    x.tap("3")          # Invert
    x.tap("0")
    x.tap("Escape")     # The menu closes and the mouse is captured again.
    at(22.0)
    for _ in range(20):  # 200 counts right and 80 down: 12.5 and 5 degrees at 1.25.
        x.move_by(10, 4)
        time.sleep(0.02)
    s, clock, modern, out = finish(game)
    assert (int(s[1]), int(s[2])) == (800, 600), "Accept resized the window to 800x600"
    assert s[3] == "0" and s[4] == "1" and s[5] == "modern", "still a captured window on the modern controls"
    assert float(s[6]) == 1.25 and s[7] == "1", "the sensitivity and inversion were taken"
    assert modern and abs(float(modern[2]) - 12.5) < 0.5, f"200 counts at 1.25 turn 12.5 degrees\n{out}"
    assert abs(float(modern[3]) - 5.0) < 0.5, f"inverted, 80 counts down pitch up 5 degrees\n{out}"
    display = read(save, "MECH2DSP.CFG")
    assert "resolution=800x600" in display and "fullscreen=0" in display, display
    controls = read(save, "MECH2CTL.CFG")
    assert "scheme=modern" in controls and "mouse_sensitivity=1.25" in controls and "invert_mouse=1" in controls, controls
    assert "bind THROTTLE_UP W" in controls, "the bindings are kept with the options"
    print("in-mission resolution and options: taken live and saved")


def to_classic(x, executable, project, save):
    # The next mission reads the file. Modern hears '0' as it goes down; the scheme changes before
    # its release, which the original's controls must not hear as a second '0' (it would accept
    # MAIN MENU and leave the next Esc to open it again, pausing the rest of the run).
    game, at = mission(x, executable, project, save, "--resolution", "800x600", "--windowed")
    at(9.0)
    x.tap("Escape")
    x.tap("6")
    x.tap("1")          # Classic
    x.tap("0")
    x.tap("Escape")
    s, clock, modern, out = finish(game)
    assert float(s[6]) == 1.25 and s[7] == "1", "the mission read MECH2CTL.CFG's options"
    assert s[5] == "classic" and s[4] == "0" and modern is None, "the modern controls are gone"
    ticks, wall = int(clock[2]), float(clock[1])
    # The taps keep the menu up about 4 s; stuck open, the clock would stop 9 s in.
    assert ticks > (wall - 10.0) * TICKS_PER_SECOND, f"the menu stayed open: {ticks} ticks in {wall} s"
    assert "scheme=classic" in read(save, "MECH2CTL.CFG")
    print("modern to classic under the menu: one key press heard, saved")


def to_modern_fullscreen(x, executable, project, save):
    # The way back, with the fullscreen row: the weapons get the modern groups, W drives, and the
    # mouse aims although the cursor had left the original's mouse axes off centre.
    game, at = mission(x, executable, project, save, "--resolution", "800x600", "--windowed")
    at(8.0)
    for _ in range(10):
        x.move_by(10, 6)
        time.sleep(0.02)
    at(9.0)
    x.tap("Escape")
    x.tap("2")
    x.tap("5")          # Fullscreen
    x.tap("0")
    x.tap("6")
    x.tap("1")          # Modern
    x.tap("0")
    x.tap("Escape")
    at(17.0)
    x.tap("c", 0.6)     # Centres the torso the cursor had turned, held across a slow frame.
    at(19.0)
    for _ in range(20):  # 200 counts: 12.5 degrees at the saved 1.25.
        x.move_by(10, 0)
        time.sleep(0.02)
    at(21.0)
    x.key("w", 1)
    at(24.0)
    x.key("w", 0)
    s, clock, modern, out = finish(game)
    # Filling the screen takes a window manager; a bare Xvfb leaves the window as it was.
    assert s[3] == "1", f"the display row was taken\n{s[0]}"
    assert s[5] == "modern" and s[4] == "1", "the modern controls capture the mouse"
    assert modern and float(modern[1]) == 1.0, f"W drives after the change\n{out}"
    assert abs(float(modern[2]) - 12.5) < 0.5, f"the mouse aims after the change\n{out}"
    groups = re.search(r"groups=(\d+)$", modern[0] + out[modern.end():].split("\n", 1)[0])
    assert groups and len(set(groups[1])) > 1, f"the weapons took the modern groups\n{out}"
    assert "fullscreen=1" in read(save, "MECH2DSP.CFG")
    print("classic to modern and fullscreen under the menu: taken live and saved")


def shell_bindings(x, executable, project, save):
    # 640 x 499 in the middle of the screen; rows are the shell's (the window's 19 lower).
    left, top = (SCREEN[0] - 640) // 2, (SCREEN[1] - 499) // 2
    (save / "MECH2DSP.CFG").write_text("resolution=640x480\nfullscreen=0\n")
    (save / "MECH2CTL.CFG").unlink()
    game = subprocess.Popen([executable, "shell", str(Path(project).parent), "--save", str(save)], env=x.env(),
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        table = 166 + 19 + 6            # The first table row's centre.
        row = lambda n: top + table + n * 13
        input_1, input_2 = left + 305, left + 455
        time.sleep(3.0)
        x.click(left + 320, top + 300)  # Skips the movie.
        time.sleep(1.5)
        x.click(left + 60, top + 9)     # Options
        x.click(left + 90, top + 82)    # Modern Controls
        time.sleep(0.5)
        x.click(input_1, row(0))        # THROTTLE_UP: a key.
        x.tap("i")
        x.click(input_2, row(0))        # A mouse button, which goes no further than the binding.
        x.move_to(input_2, row(1))
        x.press(BUTTON_RIGHT)
        x.click(input_1, row(1))        # THROTTLE_DOWN: a chord.
        x.key("Shift_L", 1)
        x.tap("g")
        x.key("Shift_L", 0)
        time.sleep(0.1)
        x.click(input_2, row(2))        # Turn Left's second input: the wheel.
        x.press(WHEEL_UP)
        x.click(input_1, row(3))        # Turn Right: Esc cancels, the screen stays.
        x.tap("Escape")
        x.click(left + 225, top + 166 + 22 * 13 + 3 + 6 + 19)  # ACCEPT AND EXIT
        time.sleep(0.5)
    finally:
        game.kill()  # A polite end is "Flee to Windows", with its question.
        game.wait()
    controls = read(save, "MECH2CTL.CFG")
    for line in ("bind THROTTLE_UP I", "bind THROTTLE_UP MouseRight", "bind THROTTLE_DOWN Shift+G",
                 "bind legs_pan_minus WheelUp", "bind legs_pan_plus D"):
        assert line + "\n" in controls, f"no '{line}'\n{controls}"
    for line in ("bind THROTTLE_UP W", "bind FIRE_GROUP_2 MouseRight", "bind THROTTLE_DOWN S", "bind ZOOM_IN WheelUp"):
        assert line + "\n" not in controls, f"'{line}' stayed\n{controls}"
    print("shell Modern Controls: keys, buttons, chords and the wheel rebind through the window")


def main(executable, project):
    if not shutil.which("Xvfb") or not ctypes.util.find_library("Xtst") or not ctypes.util.find_library("X11"):
        print("settings window test skipped: no Xvfb or libXtst")
        return 77
    read_end, write_end = os.pipe()
    xvfb = subprocess.Popen(["Xvfb", "-displayfd", str(write_end), "-screen", "0", f"{SCREEN[0]}x{SCREEN[1]}x24",
                             "-nolisten", "tcp"], pass_fds=(write_end,), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    os.close(write_end)
    with os.fdopen(read_end) as f:
        display = ":" + f.readline().strip()
    try:
        x = Display(display)
        with tempfile.TemporaryDirectory() as directory:
            save = Path(directory)
            (save / "mw2prm.cfg").write_bytes(shell_params("amy_scn1 -b=xxxxxxxx.xxx", "tbr00std"))
            in_menu_changes(x, executable, project, save)
            to_classic(x, executable, project, save)
            to_modern_fullscreen(x, executable, project, save)
            shell_bindings(x, executable, project, save)
        print("settings window test passed")
        return 0
    finally:
        xvfb.terminate()
        xvfb.wait()


if __name__ == "__main__":
    sys.exit(main(sys.argv[1], sys.argv[2]))
