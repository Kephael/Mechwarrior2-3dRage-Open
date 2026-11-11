#!/usr/bin/env python3
"""Asset-gated SDL headless mission/cockpit integration (no display or audio device)."""
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile


def bitmap(path):
    data = path.read_bytes()
    assert data[:2] == b"BM", "SDL did not produce a BMP"
    offset = struct.unpack_from("<I", data, 10)[0]
    width, height = struct.unpack_from("<ii", data, 18)
    bits = struct.unpack_from("<H", data, 28)[0]
    assert (width, height, bits) == (640, 480, 32), "Unexpected cockpit dimensions"
    assert len(data) >= offset + width * height * 4, "Truncated screenshot"
    pixels = data[offset:offset + width * height * 4]
    # The native 640x480 mode (FUN_100023b0 entry 1). Exclude borders and HUD
    # when checking that world geometry reaches the viewport.
    center_colors = set()
    for y in range(160, 320):
        for x in range(100, 400):
            center_colors.add(pixels[(y * width + x) * 4:(y * width + x) * 4 + 3])
    assert len(center_colors) > 8, "Mission world is missing from the pilot view"
    return pixels


def pixels(path):
    """Width, height and the 32-bit rows of an SDL screenshot of any size."""
    data = path.read_bytes()
    offset = struct.unpack_from("<I", data, 10)[0]
    width, height = struct.unpack_from("<ii", data, 18)
    assert struct.unpack_from("<H", data, 28)[0] == 32, "Unexpected screenshot format"
    return width, abs(height), data[offset:offset + width * abs(height) * 4]


def region(path, x0, y0, x1, y1):
    """The (r, g, b) pixels of a screenshot's inclusive rectangle, rows counted from the top."""
    data = path.read_bytes()
    offset = struct.unpack_from("<I", data, 10)[0]
    width, height = struct.unpack_from("<ii", data, 18)
    step = struct.unpack_from("<H", data, 28)[0] // 8
    stride = (width * step + 3) & ~3
    out = []
    for y in range(y0, y1 + 1):
        row = offset + (abs(height) - 1 - y if height > 0 else y) * stride
        for x in range(x0, x1 + 1):
            b, g, r = data[row + x * step:row + x * step + 3]
            out.append((r, g, b))
    return out


def check_instrument_views(executable, project, directory, env):
    # The instrument views (FUN_100215d0, FUN_10011c80; original frames of this script are in
    # docs/gameplay-comparison.md). Target display 1 is the image enhancement: the target's full
    # model as blue edges on black, nothing else. Display 2 (F4) is the plain model, without
    # textures (FUN_10011f50's mask 0xb00) and dark under Amy's light. The down view (F8) hides
    # the player's own 'Mech (FUN_10010080), whose cockpit would fill the pane light grey.
    script = Path(directory) / "views.script"
    script.write_text("8.0 tap 0\n8.5 tap E\n11.0 tap F4\n14.0 tap F8\n")
    shots = Path(directory) / "views"
    subprocess.run([executable, "play", project, "AMY_SCN1.BWD", "MDG00STD.MEK", "--ticks", "330",
                    "--input-script", str(script), "--controls", "classic", "--shot-dir", str(shots),
                    "--shot-interval", "1", "--screenshot", str(Path(directory) / "views.bmp")],
                   check=True, env=env, timeout=300, stdout=subprocess.DEVNULL)
    blue = lambda p: p[2] > 150 and p[0] < 60 and p[1] < 110
    dark = lambda p: max(p) < 40
    target = region(shots / "port010.bmp", 22, 351, 120, 426)
    edges = sum(map(blue, target))
    assert edges > 300, f"target display 1 has {edges} blue edge pixels"
    assert all(blue(p) or dark(p) for p in target), "target display 1 shows more than edges on black"
    plain = region(shots / "port013.bmp", 22, 351, 120, 426)
    assert not any(map(blue, plain)), "target display 2 still shows the enhancement's edges"
    assert sum(not dark(p) for p in plain) > 100, "target display 2 shows no model"
    assert max(max(p) for p in plain) < 150, "target display 2 is textured or unlit"
    down = region(shots / "port016.bmp", 520, 372, 616, 424)
    assert all(min(p) < 90 for p in down), "the down view shows the player's own cockpit"


def check_cockpit_light_and_pass(executable, project, directory, env):
    # CHEDSCN1, a Trial of Grievance, five seconds in, against the original's frame (pixels of
    # scratch captures of 2026-11-09; docs/cockpit-rendering-observations.md):
    # - CHEDPLT1's LITO object carries the light round the horizon (0x100048db), so the Nova's
    #   left window struts are lit and its right ones dark; under the LITE chunk's own vector,
    #   straight down, the port lit the lower struts on both sides and no upper one.
    # - The window frames are a class-0xa0 part drawn in the cockpit's own pass with the near
    #   plane at 8 (0x1000498d), so the upper left strut runs to the top of the frame; the
    #   camera's near plane (161) cut it off at about y = 30.
    # - The disc's EN01STAR.BWD leads its star with a second human slot (GPS +0x0e == 0), a
    #   Mad Dog, whose cockpit art replaces the player's (FUN_1003bb70), and whose star becomes
    #   the player team: no "Destroy Enemy Mech Star" bars over the frame.
    if not (Path(project).parent / "EN01STAR.BWD").exists():
        return
    output = Path(directory) / "ched.bmp"
    run = subprocess.run([executable, "play", project, "CHEDSCN1.BWD", "NVA00STD.MEK", "--keep-userstar",
                          "--ticks", "343", "--step", "0.0147", "--screenshot", str(output)],
                         check=True, env=env, timeout=300, capture_output=True, text=True)
    assert "cockpit art MADDOG.BWD" in run.stdout, "the last human slot's cockpit art is not used"
    near = lambda p, want: all(abs(a - b) <= 24 for a, b in zip(p, want))
    for (x, y), want, what in (((150, 100), (49, 65, 74), "the upper left strut is not lit"),
                               ((100, 20), (41, 49, 58), "the upper left strut stops short of the top"),
                               ((196, 170), (66, 73, 90), "the left strut's knee is not lit"),
                               ((560, 410), (8, 8, 8), "the lower right strut is lit"),
                               ((450, 100), (16, 40, 33), "the sky between the struts is covered")):
        got = region(output, x, y, x, y)[0]
        assert near(got, want), f"{what}: {got} at ({x}, {y}), the original has {want}"
    amy = subprocess.run([executable, "play", project, "AMY_SCN1.BWD", "MDG00STD.MEK", "--ticks", "2",
                          "--screenshot", str(Path(directory) / "amy-art.bmp")],
                         check=True, env=env, timeout=120, capture_output=True, text=True)
    assert "cockpit art MDG00STD.MEK" in amy.stdout, "one human slot keeps the player's own cockpit art"


def main():
    executable, project = map(lambda arg: str(Path(arg).resolve()), sys.argv[1:])
    env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
    with tempfile.TemporaryDirectory(prefix="mech2-cockpit-") as directory:
        frames = []
        for ticks in (0, 4):
            output = Path(directory) / f"start-{ticks}.bmp"
            subprocess.run([executable, "play", project, "AMY_SCN1.BWD", "TBR00STD.MEK",
                            "--ticks", str(ticks), "--screenshot", str(output)],
                           check=True, env=env, timeout=30)
            frames.append(bitmap(output))
        assert frames[0] != frames[1], "Simulation steps did not update the rendered world/HUD"
        # Camera/menu ports must alter the rendered frame through the play loop.
        for name, commands in (("external", ["--command", "COCKPIT_VIEW"]),
                               ("menu", ["--command", "MAIN_MENU"])):
            output = Path(directory) / f"{name}.bmp"
            subprocess.run([executable, "play", project, "AMY_SCN1.BWD", "TBR00STD.MEK",
                            "--ticks", "4", *commands, "--screenshot", str(output)],
                           check=True, env=env, timeout=30)
            assert bitmap(output) != frames[0], f"{name} did not affect the rendered frame"
        # Network loopback: the open message prompt (instrument 16) against the sent message.
        prompts = []
        for extra in ([], ["--send"]):
            output = Path(directory) / f"net-{len(extra)}.bmp"
            subprocess.run([executable, "play", project, "AMY_SCN1.BWD", "TBR00STD.MEK", "--ticks", "4",
                            "--network-loopback", "--command", "STARMATE_MENU", "--type", "hi", *extra,
                            "--screenshot", str(output)], check=True, env=env, timeout=30)
            prompts.append(bitmap(output))
        assert prompts[0] != prompts[1], "Message prompt did not close after Enter"
        # Modern displays keep 640x480's near plane, so a 4:3 frame twice the size shows the same
        # view, cockpit window frames included: the native near plane, half the focal length in
        # pixels, cut the Timber Wolf's away at 1280x960 (9.8% of points differ, 1.9% kept). Three
        # seconds in, standing: at the start the frames sit further out. The HUD is off since it
        # is laid out per size (and a command renders every update, so the run is kept short).
        views = {}
        for size in ("640x480", "1280x960"):
            output = Path(directory) / f"window-frames-{size}.bmp"
            subprocess.run([executable, "play", project, "TNW2SCN1.BWD", "TBR00STD.MEK", "--ticks", "60",
                            "--command", "TOGGLE_HUD", "--resolution", size, "--screenshot", str(output)],
                           check=True, env=env, timeout=120, stdout=subprocess.DEVNULL)
            views[size] = pixels(output)
        (width, height, small), (_, _, large) = views["640x480"], views["1280x960"]
        differ = sum(max(abs(small[i + c] - large[j + c]) for c in range(3)) > 48
                     for y in range(height) for x in range(width)
                     for i, j in [((y * width + x) * 4, ((2 * y + 1) * 2 * width + 2 * x + 1) * 4)])
        assert differ < width * height // 25, \
            f"1280x960 differs from 640x480 at {100 * differ / (width * height):.1f}% of points (window frames cut?)"
        check_instrument_views(executable, project, directory, env)
        check_cockpit_light_and_pass(executable, project, directory, env)
    print("Headless mission cockpit, native dimensions, moving frame, network prompt, window frames at 1280x960 "
          "and instrument views passed")


if __name__ == "__main__":
    main()
