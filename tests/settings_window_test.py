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
import contextlib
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
        self.x11.XSetInputFocus.argtypes = [ctypes.c_void_p, ctypes.c_ulong, ctypes.c_int, ctypes.c_ulong]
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

    def set_focus(self, on):
        # Off is what a window manager's Alt+Tab does to the window; on is back to following the pointer.
        self.x11.XSetInputFocus(self.d, 1 if on else 0, 0, 0)   # PointerRoot / None, RevertToNone, CurrentTime
        self.x11.XFlush(self.d)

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


def decay_row(x, executable, project, save):
    # Keypad + moves the decay for the run and the row shows it; putting the row back to the saved
    # value has to take, although it equals what the file says.
    assert "throttle_decay=0" in read(save, "MECH2CTL.CFG")
    game, at = mission(x, executable, project, save, "--resolution", "800x600", "--windowed", "--run-seconds", "20")
    at(9.0)
    x.tap("KP_Add")     # On for this run.
    x.tap("Escape")
    x.tap("6")
    x.tap("4")          # The row shows On: Off.
    x.tap("0")
    x.tap("Escape")
    s, clock, modern, out = finish(game)
    assert s[8] == "0", f"the row turned the decay back off\n{s[0]}"
    assert "throttle_decay=0" in read(save, "MECH2CTL.CFG")
    print("throttle decay row: takes back what Keypad + did")


def command_line_controls(x, executable, project, save):
    # Control options on the command line are for the run: the rows apply, the shell's file stays.
    before = read(save, "MECH2CTL.CFG")
    assert "mouse_sensitivity=1.25" in before and "invert_mouse=1" in before, before
    game, at = mission(x, executable, project, save, "--resolution", "800x600", "--windowed", "--run-seconds", "20",
                       "--mouse-sensitivity", "3")
    at(9.0)
    x.tap("Escape")
    x.tap("6")
    x.tap("3")          # Invert off.
    x.tap("0")
    x.tap("Escape")
    s, clock, modern, out = finish(game)
    assert float(s[6]) == 3.0 and s[7] == "0", f"the run takes the option and the row\n{s[0]}"
    assert read(save, "MECH2CTL.CFG") == before, "MECH2CTL.CFG took a command line's options"
    print("command-line controls: last for the run")


class ControlsPage:
    """Where Modern Controls' rows are: 640 x 499 in the middle of the screen, rows the shell's (the window's 19 lower)."""
    left, top = (SCREEN[0] - 640) // 2, (SCREEN[1] - 499) // 2
    input_1, input_2 = left + 305, left + 455

    def row(self, n):
        return self.top + 166 + 19 + 6 + n * 13     # 6: to the row's centre.

    def accept(self, x):
        x.click(self.left + 225, self.top + 166 + 22 * 13 + 3 + 6 + 19)     # ACCEPT AND EXIT
        time.sleep(0.5)


@contextlib.contextmanager
def controls_page(x, executable, project, save):
    """A fresh shell on the default bindings with Options > Modern Controls open."""
    page = ControlsPage()
    (save / "MECH2DSP.CFG").write_text("resolution=640x480\nfullscreen=0\n")
    (save / "MECH2CTL.CFG").unlink(missing_ok=True)
    game = subprocess.Popen([executable, "shell", str(Path(project).parent), "--save", str(save)], env=x.env(),
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        time.sleep(3.0)
        x.click(page.left + 320, page.top + 300)    # Skips the movie.
        time.sleep(1.5)
        x.click(page.left + 60, page.top + 9)       # Options
        x.click(page.left + 90, page.top + 82)      # Modern Controls
        time.sleep(0.5)
        yield page
    finally:
        game.kill()  # A polite end is "Flee to Windows", with its question.
        game.wait()


def shell_bindings(x, executable, project, save):
    with controls_page(x, executable, project, save) as page:
        row, input_1, input_2 = page.row, page.input_1, page.input_2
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
        page.accept(x)
    controls = read(save, "MECH2CTL.CFG")
    for line in ("bind THROTTLE_UP I", "bind THROTTLE_UP MouseRight", "bind THROTTLE_DOWN Shift+G",
                 "bind legs_pan_minus WheelUp", "bind legs_pan_plus D"):
        assert line + "\n" in controls, f"no '{line}'\n{controls}"
    for line in ("bind THROTTLE_UP W", "bind FIRE_GROUP_2 MouseRight", "bind THROTTLE_DOWN S", "bind ZOOM_IN WheelUp"):
        assert line + "\n" not in controls, f"'{line}' stayed\n{controls}"
    print("shell Modern Controls: keys, buttons, chords and the wheel rebind through the window")


def shell_bound_key_goes_no_further(x, executable, project, save):
    # A key the wait takes is not also the screen's: bound, Page Down must not scroll the table.
    with controls_page(x, executable, project, save) as page:
        x.click(page.input_1, page.row(4))      # FULL_STOP.
        x.tap("Next")
        x.click(page.input_2, page.row(5))      # The row under it, if the table stayed put: jump jets.
        x.tap("j")
        page.accept(x)
    controls = read(save, "MECH2CTL.CFG")
    for line in ("bind FULL_STOP PageDown", "bind jumpjet_enabled J"):
        assert line + "\n" in controls, f"no '{line}': the table moved\n{controls}"
    print("shell Modern Controls: a bound key does nothing else")


def shell_held_escape(x, executable, project, save):
    # Esc cancels a wait; held, its repeats must not go on to close the screen and lose the edits.
    with controls_page(x, executable, project, save) as page:
        x.click(page.input_1, page.row(0))      # THROTTLE_UP, kept below.
        x.tap("i")
        x.click(page.input_1, page.row(3))      # Turn Right: cancelled.
        x.tap("Escape", 1.5)                    # Past the keyboard's repeat delay.
        page.accept(x)
    controls = read(save, "MECH2CTL.CFG") if (save / "MECH2CTL.CFG").exists() else ""
    for line in ("bind THROTTLE_UP I", "bind legs_pan_plus D"):
        assert line + "\n" in controls, f"no '{line}': a held Esc closed the screen\n{controls}"
    print("shell Modern Controls: a held Esc cancels the wait and no more")


def shell_focus_lost_in_wait(x, executable, project, save):
    # Alt+Tab during a wait: the focus leaves with Alt down, and the release SDL reports then binds
    # nothing. A lone modifier let go with the focus kept still binds.
    with controls_page(x, executable, project, save) as page:
        x.click(page.input_1, page.row(4))      # FULL_STOP
        x.key("Shift_L", 1)
        time.sleep(0.2)
        x.key("Shift_L", 0)
        time.sleep(0.2)
        x.click(page.input_1, page.row(3))      # Turn Right
        x.key("Alt_L", 1)
        time.sleep(0.2)
        x.set_focus(False)
        time.sleep(0.5)
        x.key("Alt_L", 0)
        time.sleep(0.2)
        x.set_focus(True)
        time.sleep(0.5)
        page.accept(x)
    controls = read(save, "MECH2CTL.CFG")
    assert "bind FULL_STOP LeftShift\n" in controls, f"a lone modifier binds\n{controls}"
    assert "bind legs_pan_plus D\n" in controls and "LeftAlt" not in controls, f"losing the focus bound Left Alt\n{controls}"
    print("shell Modern Controls: losing the focus in a wait binds nothing")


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
            decay_row(x, executable, project, save)
            command_line_controls(x, executable, project, save)
            shell_bindings(x, executable, project, save)
            shell_bound_key_goes_no_further(x, executable, project, save)
            shell_held_escape(x, executable, project, save)
            shell_focus_lost_in_wait(x, executable, project, save)
        print("settings window test passed")
        return 0
    finally:
        xvfb.terminate()
        xvfb.wait()


if __name__ == "__main__":
    sys.exit(main(sys.argv[1], sys.argv[2]))
