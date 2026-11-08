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
    print("Headless mission cockpit, native dimensions, moving frame, network prompt and window frames at 1280x960 passed")


if __name__ == "__main__":
    main()
