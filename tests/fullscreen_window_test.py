#!/usr/bin/env python3
"""Asset-gated fullscreen under a real window manager: a private KWin on virtual screens.

A bare Xvfb has no window manager to honour fullscreen (settings_window_test.py checks that row to
its setting and saved file), so this test starts `kwin_wayland --virtual` with a runtime directory
and D-Bus session of its own, where nothing reaches the desktop. KWin's scripting reports what the
window manager did with the game's window (fullscreen, geometry, screen), ScreenShot2 returns the
composited pixels, and keys and the mouse go in through KWin's EIS socket (tests/eis_input.cpp).

The screens are the development machine's: 3840x2160 at scale 1.45, where the window's pixels
round to 3840x2161, and in the second session another beside it at scale 1. KWin composites on
the GPU with a screen plugged in, as the desktop does. Covered: a mission started fullscreen on
either renderer, the Resolution row, minimising and aiming while fullscreen, the shell kept
fullscreen through its mission and back, and the menu's Fullscreen row with the window moved
between screens of different scales.
Skipped (77) without kwin_wayland, kscreen-doctor, python-dbus or the EIS helper, or when KWin
cannot start.
"""
import contextlib
import math
import os
from pathlib import Path
import queue
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import threading
import time
from types import SimpleNamespace

from settings_window_test import finish, read, shell_params

SIZE = (3840, 2160)
SCALE = 1.45
SOCKET = "mech2fs"
# evdev codes (linux/input-event-codes.h).
KEYS = {"Escape": 1, "1": 2, "2": 3, "4": 5, "5": 6, "0": 11, "space": 57}
BUTTON_LEFT = 0x110


class Unavailable(Exception):
    pass


def screen_render_node():
    """The render node of a GPU with a screen plugged in, where a desktop's compositor runs."""
    drm = Path("/sys/class/drm")
    for status in sorted(drm.glob("card*-*/status")):
        if status.read_text().strip() == "connected":
            nodes = sorted((drm / status.parent.name.split("-", 1)[0] / "device" / "drm").glob("renderD*"))
            if nodes:
                return f"/dev/dri/{nodes[0].name}"
    return None


class Session:
    """A kwin_wayland --virtual of its own: its windows, screens, pixels and input."""

    def __init__(self, dbus, outputs, eis_input):
        self.dbus = dbus
        self.dir = Path(tempfile.mkdtemp(prefix="mech2kwin"))
        self.run = self.dir / "run"
        self.run.mkdir(mode=0o700)
        self.log_path = self.dir / "kwin.log"
        self.input = None
        bus_file = self.dir / "bus"
        env = dict(os.environ, XDG_RUNTIME_DIR=str(self.run), XDG_CONFIG_HOME=str(self.dir / "config"),
                   KWIN_SCREENSHOT_NO_PERMISSION_CHECKS="1", KWIN_WAYLAND_NO_PERMISSION_CHECKS="1",
                   QT_LOGGING_RULES="kwin_scripting=true", QT_FORCE_STDERR_LOGGING="1")
        for name in ("WAYLAND_DISPLAY", "DISPLAY", "SESSION_MANAGER", "DBUS_SESSION_BUS_ADDRESS"):
            env.pop(name, None)
        node = screen_render_node()
        if node:
            env["KWIN_RENDER_NODES"] = node
        command = (f'echo "$DBUS_SESSION_BUS_ADDRESS" > "{bus_file}"; exec kwin_wayland --virtual --socket {SOCKET} '
                   f'--no-lockscreen --no-global-shortcuts --width {SIZE[0]} --height {SIZE[1]} --output-count {outputs}')
        self.log = open(self.log_path, "w")
        self.proc = subprocess.Popen(["dbus-run-session", "--", "sh", "-c", command], env=env, stdout=self.log,
                                     stderr=subprocess.STDOUT, start_new_session=True)
        try:
            self.address = None
            for _ in range(150):
                if (self.run / SOCKET).exists() and bus_file.exists() and bus_file.read_text().strip():
                    self.address = bus_file.read_text().strip()
                    break
                if self.proc.poll() is not None:
                    break
                time.sleep(0.1)
            if not self.address:
                raise Unavailable(f"KWin did not start\n{self.log_tail()}")
            self.bus = dbus.bus.BusConnection(self.address)
            for _ in range(100):
                if self.bus.name_has_owner("org.kde.KWin"):
                    break
                time.sleep(0.1)
            else:
                raise Unavailable(f"KWin took no D-Bus name\n{self.log_tail()}")
            self.start_input(eis_input)
        except BaseException:
            self.close()
            raise

    def __enter__(self):
        return self

    def __exit__(self, kind, value, traceback):
        if kind is not None and kind is not Unavailable:
            print(f"KWin's log ends:\n{self.log_tail()}", file=sys.stderr)
        self.close()

    def log_tail(self, lines=30):
        return "\n".join(self.log_path.read_text(errors="replace").splitlines()[-lines:])

    def env(self):
        env = dict(os.environ, XDG_RUNTIME_DIR=str(self.run), WAYLAND_DISPLAY=SOCKET, XDG_SESSION_TYPE="wayland",
                   XDG_CURRENT_DESKTOP="KDE", DBUS_SESSION_BUS_ADDRESS=self.address, SDL_AUDIODRIVER="dummy")
        for name in ("DISPLAY", "SESSION_MANAGER", "SDL_VIDEODRIVER"):
            env.pop(name, None)
        return env

    def layout(self, *settings):
        out = subprocess.run(["kscreen-doctor", *settings], env=self.env(), capture_output=True, text=True, timeout=30)
        assert out.returncode == 0, f"kscreen-doctor {' '.join(settings)}\n{out.stdout}{out.stderr}"
        time.sleep(1.0)

    # Input
    def start_input(self, eis_input):
        remote = self.bus.get_object("org.kde.KWin", "/org/kde/KWin/EIS/RemoteDesktop")
        reply = remote.connectToEIS(self.dbus.Int32(63), dbus_interface="org.kde.KWin.EIS.RemoteDesktop")
        fd = (reply[0] if isinstance(reply, (tuple, list, self.dbus.Struct)) else reply).take()
        self.input = subprocess.Popen([eis_input, str(fd)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True,
                                      pass_fds=(fd,), bufsize=1)
        os.close(fd)
        self.replies = queue.Queue()

        def drain():
            for line in self.input.stdout:
                self.replies.put(line.strip())

        threading.Thread(target=drain, daemon=True).start()
        wanted, deadline = {"keyboard", "rel", "abs", "button"}, time.monotonic() + 10
        while wanted and time.monotonic() < deadline:
            with contextlib.suppress(queue.Empty):
                line = self.replies.get(timeout=0.2)
                if line.startswith("device "):
                    wanted -= set(line.rsplit(" ", 1)[-1].split(","))
        if wanted:
            raise Unavailable(f"KWin's EIS offered no {', '.join(sorted(wanted))}")

    def send(self, line):
        self.input.stdin.write(line + "\n")
        self.input.stdin.flush()
        while True:
            reply = self.replies.get(timeout=5)
            if reply == "ok":
                return
            assert reply.startswith("device "), f"input '{line}': {reply}"

    def key(self, name, down):
        self.send(f"key {KEYS[name]} {int(down)}")

    def tap(self, name, hold=0.4):
        # The in-game menu reads one key a frame and ignores a page's first frame; a Debug build
        # needs the long taps settings_window_test.py uses.
        self.key(name, True)
        time.sleep(hold)
        self.key(name, False)
        time.sleep(hold)

    def move_by(self, dx, dy):
        self.send(f"rel {dx} {dy}")

    def click(self, x, y):
        self.send(f"abs {round(x)} {round(y)}")
        time.sleep(0.05)
        self.send(f"btn {BUTTON_LEFT} 1")
        time.sleep(0.1)
        self.send(f"btn {BUTTON_LEFT} 0")
        time.sleep(0.1)

    # What the window manager did
    def script(self, body):
        """Runs a KWin script; the lines it gives to out()."""
        marker = f"m{time.monotonic_ns()}"
        path = self.run / f"{marker}.js"
        path.write_text(f'function out(line) {{ print("{marker}|" + line); }}\n{body}\nout("end");\n')
        number = self.bus.call_blocking("org.kde.KWin", "/Scripting", "org.kde.kwin.Scripting", "loadScript", "ss",
                                        (str(path), marker))
        self.dbus.Interface(self.bus.get_object("org.kde.KWin", f"/Scripting/Script{int(number)}"),
                            "org.kde.kwin.Script").run()
        lines, deadline = [], time.monotonic() + 5
        while time.monotonic() < deadline:
            lines = [line.split(marker + "|", 1)[1].rstrip('"')
                     for line in self.log_path.read_text(errors="replace").splitlines() if marker + "|" in line]
            if lines and lines[-1] == "end":
                break
            time.sleep(0.05)
        self.bus.call_blocking("org.kde.KWin", "/Scripting", "org.kde.kwin.Scripting", "unloadScript", "s", (marker,))
        path.unlink()
        assert lines and lines[-1] == "end", f"KWin ran no script\n{body}\n{self.log_tail()}"
        return lines[:-1]

    def screens(self):
        found = {}
        for line in self.script('workspace.screens.forEach(function (s) {\n'
                                '    var g = s.geometry;\n'
                                '    out([s.name, g.x, g.y, g.width, g.height, s.devicePixelRatio].join("|"));\n'
                                '});'):
            name, *geometry, scale = line.split("|")
            found[name] = SimpleNamespace(name=name, geometry=tuple(round(float(v)) for v in geometry), scale=float(scale))
        return found

    def game_window(self):
        for line in self.script('workspace.windowList().forEach(function (w) {\n'
                                '    var f = w.frameGeometry, c = w.clientGeometry;\n'
                                '    out([w.fullScreen, w.active, w.minimized, w.output.name, f.x, f.y, f.width, f.height,\n'
                                '         c.width, c.height, w.caption].join("|"));\n'
                                '});'):
            fullscreen, active, minimized, output, *numbers, caption = line.split("|", 10)
            if "MechWarrior" in caption:
                x, y, width, height, client_width, client_height = (float(v) for v in numbers)
                return SimpleNamespace(fullscreen=fullscreen == "true", active=active == "true",
                                       minimized=minimized == "true", output=output,
                                       frame=(x, y, width, height), client=(client_width, client_height),
                                       caption=caption)
        return None

    def wait_window(self, test, seconds):
        deadline = time.monotonic() + seconds
        while True:
            window = self.game_window()
            if (window and test(window)) or time.monotonic() > deadline:
                return window
            time.sleep(0.5)

    def to_game_window(self, statement):
        self.script('workspace.windowList().forEach(function (w) {\n'
                    f'    if (w.caption.indexOf("MechWarrior") >= 0) {{ {statement} }}\n'
                    '});')

    def send_to_screen(self, screen):
        self.to_game_window('workspace.sendClientToScreen(w, workspace.screens.filter(function (s) '
                            f'{{ return s.name == "{screen.name}"; }})[0]);')

    # What the compositor shows
    def screenshot(self, screen):
        """The screen as composited, at its native resolution."""
        shot = self.dbus.Interface(self.bus.get_object("org.kde.KWin", "/org/kde/KWin/ScreenShot2"),
                                   "org.kde.KWin.ScreenShot2")
        read_end, write_end = os.pipe()
        x, y, width, height = screen.geometry
        meta = shot.CaptureArea(x, y, self.dbus.UInt32(width), self.dbus.UInt32(height),
                                {"native-resolution": True, "include-cursor": False},
                                self.dbus.types.UnixFd(write_end), timeout=20)
        os.close(write_end)
        with os.fdopen(read_end, "rb") as f:
            data = f.read()
        return SimpleNamespace(width=int(meta["width"]), height=int(meta["height"]), stride=int(meta["stride"]),
                               format=int(meta["format"]), data=data)

    def close(self):
        if self.input:
            self.input.kill()
            self.input.wait()
        if getattr(self, "bus", None):
            self.bus.close()
        with contextlib.suppress(ProcessLookupError):
            os.killpg(self.proc.pid, signal.SIGTERM)
        try:
            self.proc.wait(timeout=10)
        except subprocess.TimeoutExpired:
            with contextlib.suppress(ProcessLookupError):
                os.killpg(self.proc.pid, signal.SIGKILL)
            self.proc.wait()
        for _ in range(50):     # The bus daemon and portals of the session.
            try:
                os.killpg(self.proc.pid, 0)
            except ProcessLookupError:
                break
            time.sleep(0.1)
        self.log.close()
        if os.path.ismount(self.run / "doc"):
            subprocess.run(["fusermount3", "-u", str(self.run / "doc")], check=False)
        shutil.rmtree(self.dir, ignore_errors=True)


def content_box(shot, threshold=12):
    """(left, top, right, bottom) around every pixel brighter than near black."""
    # QImage's RGB32/ARGB32 and RGBA8888 formats: four bytes a pixel, the alpha or padding last.
    assert shot.format in (4, 5, 6, 16, 17, 18), f"screenshot format {shot.format}"
    bright = re.compile(b"[" + re.escape(bytes([threshold + 1])) + b"-\xff]")
    padding = bytes(shot.width)
    left, top, right, bottom = shot.width, None, 0, None
    for y in range(shot.height):
        row = bytearray(shot.data[y * shot.stride:y * shot.stride + shot.width * 4])
        row[3::4] = padding
        first = bright.search(row)
        if not first:
            continue
        last = bright.search(row[::-1])
        left = min(left, first.start() // 4)
        right = max(right, (len(row) - 1 - last.start()) // 4 + 1)
        top = y if top is None else top
        bottom = y + 1
    return None if top is None else (left, top, right, bottom)


def check_fullscreen(window, screen, what):
    assert window, f"{what}: no game window"
    assert window.fullscreen and not window.minimized, f"{what}: not fullscreen: {window}"
    assert window.output == screen.name and all(abs(a - b) <= 1 for a, b in zip(window.frame, screen.geometry)), \
        f"{what}: the window {window.frame} on {window.output} does not cover {screen.name} {screen.geometry}"


def check_picture(shot, what, frame):
    """The frame scaled to fit the screen, centred, with black beside or above and below it."""
    width = min(shot.width, shot.height * frame[0] / frame[1])
    height = min(shot.height, shot.width * frame[1] / frame[0])
    want = ((shot.width - width) / 2, (shot.height - height) / 2, (shot.width + width) / 2, (shot.height + height) / 2)
    box = content_box(shot)
    assert box and all(abs(a - b) <= 3 for a, b in zip(box, want)), \
        f"{what}: the picture covers {box} of {shot.width}x{shot.height}, not {tuple(round(v) for v in want)}"


def wait_picture(session, screen, what, frame, seconds=30):
    """The first picture, whenever a slow build draws it."""
    deadline = time.monotonic() + seconds
    while True:
        shot = session.screenshot(screen)
        try:
            check_picture(shot, what, frame)
            return shot
        except AssertionError:
            if time.monotonic() > deadline:
                raise
        time.sleep(1.0)


@contextlib.contextmanager
def mission(session, executable, project, save, *options, seconds):
    game = subprocess.Popen([executable, "sim-main", project, str(save / "mw2prm.cfg"), "--run-seconds", str(seconds),
                             *options], env=session.env(), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    try:
        yield game
    finally:
        if game.poll() is None:
            game.kill()
            game.communicate()


def menu_row(session, row):
    # Esc, GRAPHICS, the row (4 the next resolution, 5 window or fullscreen), Accept, Esc.
    for key in ("Escape", "2", row, "0", "Escape"):
        session.tap(key)
    time.sleep(1.0)


def check_settings(s, shot, fullscreen, what):
    assert s[3] == str(int(fullscreen)), f"{what}: {s[0]}"
    if shot:    # The window's pixels are the screen's, rounding and all.
        assert abs(int(s[1]) - shot.width) <= 1 and abs(int(s[2]) - shot.height) <= 1, \
            f"{what}: a {s[1]}x{s[2]} window on a {shot.width}x{shot.height} screen"


def started_fullscreen(session, executable, project, save):
    # The play window at the screen's own pixels, both renderers. On the default one: the
    # Resolution row changes the frame and not the window, and minimised and back the window is
    # still fullscreen and the mouse aims (200 counts: 10 degrees at sensitivity 1).
    screen = session.screens()["Virtual-0"]
    with mission(session, executable, project, save, "--fullscreen", "--resolution", "1280x720", seconds=35) as game:
        window = session.wait_window(lambda w: w.fullscreen, 30)
        check_fullscreen(window, screen, "started fullscreen")
        shot = wait_picture(session, screen, "started fullscreen", (1280, 720))
        frame = (1280, 720)
        for _ in range(2):
            menu_row(session, "4")
            size = re.search(r"^resolution=(\d+)x(\d+)$", read(save, "MECH2DSP.CFG"), re.M)
            assert size and (int(size[1]), int(size[2])) != frame, f"the row took\n{read(save, 'MECH2DSP.CFG')}"
            frame = (int(size[1]), int(size[2]))
            check_fullscreen(session.game_window(), screen, f"resolution row {size[0]}")
            check_picture(session.screenshot(screen), f"resolution row {size[0]}", frame)
        session.to_game_window("w.minimized = true;")
        assert session.wait_window(lambda w: w.minimized, 5).minimized, "the window minimises"
        session.to_game_window("w.minimized = false; workspace.activeWindow = w;")
        window = session.wait_window(lambda w: w.active and not w.minimized, 5)
        check_fullscreen(window, screen, "minimised and back")
        assert window.active, "the window has the focus back"
        check_picture(session.screenshot(screen), "minimised and back", frame)
        time.sleep(1.0)
        for _ in range(20):
            session.move_by(10, 0)
            time.sleep(0.02)
        s, clock, modern, out = finish(game)
    check_settings(s, shot, True, "started fullscreen")
    assert s[4] == "1", f"the mouse is captured again\n{s[0]}"
    assert modern and abs(float(modern[2]) - 10.0) < 0.5, f"the mouse aims after minimising\n{out}"
    assert "fullscreen=1" in read(save, "MECH2DSP.CFG")
    print(f"started fullscreen on {screen.name} at {shot.width}x{shot.height}: resolution row, minimise, aim")

    with mission(session, executable, project, save, "--renderer", "software", "--fullscreen", "--resolution", "1280x720",
                 seconds=15) as game:
        check_fullscreen(session.wait_window(lambda w: w.fullscreen, 30), screen, "software, started fullscreen")
        shot = wait_picture(session, screen, "software, started fullscreen", (1280, 720))
        s, clock, modern, out = finish(game)
    assert "renderer: Vulkan" not in out, out
    check_settings(s, shot, True, "software, started fullscreen")
    print("software renderer started fullscreen: the screen's pixels")


def shell_canvas(shot, what):
    """The shell's 640x499 window picture, scaled by a whole number and centred: (left, top, step)."""
    step = min(shot.width // 640, shot.height // 499)
    left, top = (shot.width - 640 * step) // 2, (shot.height - 499 * step) // 2
    box = content_box(shot)
    # Its last rows are black.
    assert box and abs(box[0] - left) <= 2 and abs(box[1] - top) <= 2 and abs(box[2] - left - 640 * step) <= 2 \
        and top + 0.9 * 499 * step <= box[3] <= top + 499 * step + 2, \
        f"{what}: the picture covers {box} of {shot.width}x{shot.height}, not 640x499 at {step}x from ({left}, {top})"
    return left, top, step


def shell_round_trip(session, executable, project, save):
    # The shell fullscreen from MECH2DSP.CFG; a click through the scale launches the Trials of
    # Grievance, which is fullscreen too, and fleeing comes back to the shell, still fullscreen.
    screen = session.screens()["Virtual-0"]
    (save / "MECH2DSP.CFG").write_text("resolution=1920x1080\nfullscreen=1\n")
    shell = subprocess.Popen([executable, "shell", str(Path(project).parent), "--save", str(save)], env=session.env(),
                             stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        check_fullscreen(session.wait_window(lambda w: w.fullscreen, 30), screen, "the shell")
        time.sleep(3.0)
        session.tap("space")    # Skips the movie.
        time.sleep(2.0)
        shot = session.screenshot(screen)
        left, top, step = shell_canvas(shot, "the shell")
        ratio = shot.width / screen.geometry[2]

        def at(x, y):
            return (screen.geometry[0] + (left + x * step) / ratio, screen.geometry[1] + (top + y * step) / ratio)

        session.click(*at(317, 339))    # The centre mech: the Trials of Grievance.
        time.sleep(2.0)
        session.click(*at(317, 339))    # Its tip's OK, shown once.
        time.sleep(1.0)
        session.click(*at(300, 400 + 19))   # LAUNCH
        window = session.wait_window(lambda w: "Simulation" in w.caption, 40)
        assert window and "Simulation" in window.caption, f"no mission started: {window}"
        check_fullscreen(window, screen, "the shell's mission")
        wait_picture(session, screen, "the shell's mission", (1920, 1080))
        session.tap("Escape")
        session.tap("1")    # MAIN MENU
        session.tap("1")    # Accept
        window = session.wait_window(lambda w: "Simulation" not in w.caption, 40)
        assert window and "Simulation" not in window.caption, f"the mission did not end: {window}"
        time.sleep(2.0)
        check_fullscreen(session.game_window(), screen, "back in the shell")
        shell_canvas(session.screenshot(screen), "back in the shell")
        assert shell.poll() is None, "the shell is still running"
    finally:
        shell.kill()    # A polite end is "Flee to Windows", with its question.
        shell.wait()
    assert read(save, "MECH2DSP.CFG") == "resolution=1920x1080\nfullscreen=1\n", read(save, "MECH2DSP.CFG")
    print("the shell fullscreen, through its mission and back")


def screens_and_menu_row(session, executable, project, save):
    # A 1280x720 window, in pixels on whichever screen KWin puts it, moved to the scale 1 screen
    # (where it keeps its logical size, as any window does); the menu's Fullscreen row fills that
    # screen, the window moved to the 1.45 screen and back stays fullscreen and fills each, and
    # the row again gives back the 1280x720 window.
    screens = session.screens()
    big, plain = screens["Virtual-0"], screens["Virtual-1"]
    (save / "MECH2DSP.CFG").unlink(missing_ok=True)
    with mission(session, executable, project, save, "--resolution", "1280x720", "--windowed", seconds=40) as game:
        window = session.wait_window(lambda w: True, 30)
        assert window and not window.fullscreen, f"a window: {window}"
        scale = screens[window.output].scale
        assert all(abs(a * scale - b) <= 1.5 for a, b in zip(window.client, (1280, 720))), \
            f"1280x720 pixels on {window.output} at scale {scale}: {window}"
        time.sleep(5.0)
        session.send_to_screen(plain)
        window = session.wait_window(lambda w: w.output == plain.name, 5)
        assert window.output == plain.name and not window.fullscreen, f"a window on {plain.name}: {window}"
        menu_row(session, "5")
        check_fullscreen(session.wait_window(lambda w: w.fullscreen, 5), plain, "the Fullscreen row")
        check_picture(session.screenshot(plain), "the Fullscreen row", (1280, 720))
        assert "fullscreen=1" in read(save, "MECH2DSP.CFG")
        for screen in (big, plain):
            session.send_to_screen(screen)
            window = session.wait_window(lambda w: w.output == screen.name, 5)
            time.sleep(1.0)
            check_fullscreen(session.game_window(), screen, f"moved to {screen.name}")
            check_picture(session.screenshot(screen), f"moved to {screen.name}", (1280, 720))
        menu_row(session, "5")
        window = session.wait_window(lambda w: not w.fullscreen, 5)
        assert not window.fullscreen and window.output == plain.name and window.client == (1280, 720), \
            f"the Window row gives back the 1280x720 window: {window}"
        assert "fullscreen=0" in read(save, "MECH2DSP.CFG")
        s, clock, modern, out = finish(game)
    check_settings(s, None, False, "the Window row")
    assert (s[1], s[2]) == ("1280", "720"), s[0]
    print(f"the Fullscreen row on {plain.name}, moved to {big.name} at scale {big.scale} and back, then a window again")


def main(executable, project, eis_input=None):
    missing = [tool for tool in ("kwin_wayland", "dbus-run-session", "kscreen-doctor") if not shutil.which(tool)]
    if not eis_input or not os.access(eis_input, os.X_OK):
        missing.append("eis_input (libei)")
    try:
        import dbus
    except ImportError:
        dbus = None
        missing.append("python-dbus")
    if missing:
        print(f"fullscreen window test skipped: no {', '.join(missing)}")
        return 77
    try:
        with tempfile.TemporaryDirectory() as directory:
            save = Path(directory)
            (save / "mw2prm.cfg").write_bytes(shell_params("amy_scn1 -b=xxxxxxxx.xxx", "tbr00std"))
            with Session(dbus, 1, eis_input) as session:
                session.layout(f"output.Virtual-0.scale.{SCALE}")
                assert session.screens()["Virtual-0"].scale == SCALE, session.screens()
                started_fullscreen(session, executable, project, save)
                shell_round_trip(session, executable, project, save)
            with Session(dbus, 2, eis_input) as session:
                session.layout(f"output.Virtual-0.scale.{SCALE}", "output.Virtual-0.position.0,0",
                               "output.Virtual-1.scale.1", f"output.Virtual-1.position.{math.ceil(SIZE[0] / SCALE)},0")
                screens = session.screens()
                assert screens["Virtual-0"].scale == SCALE and screens["Virtual-1"].scale == 1.0, screens
                screens_and_menu_row(session, executable, project, save)
    except Unavailable as error:
        print(f"fullscreen window test skipped: {error}")
        return 77
    print("fullscreen window test passed")
    return 0


if __name__ == "__main__":
    sys.exit(main(*sys.argv[1:4]))
