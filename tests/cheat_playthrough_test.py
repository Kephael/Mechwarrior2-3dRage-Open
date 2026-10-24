#!/usr/bin/env python3
"""Asset-gated cheat playthroughs: the scripts in tools/compare that played a mission to
success on the original under run_original_script.py play it to success on the port too,
with the team 0 orders completing within a second of the original's times
(docs/gameplay-comparison.md). Script times are real seconds and each scripted update is
--step real seconds, so an order's port time is its tick times the step. Pyre Light runs at
the original's frame step (~4.2 ticks): its autopilot bounces off a hill, and the bounce
depends on the step."""
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

COMPARE = Path(__file__).resolve().parent.parent / "tools" / "compare"
TOLERANCE = 1.0  # Seconds.
RUNS = [
    # (world, script, --step, {order: the original's real seconds}, the original's success second)
    ("MAROSCN1.BWD", "maro_playthrough.script", 0.05,
     {15: 41.85, 1: 43.73, 17: 47.30, 2: 120.70, 3: 122.66, 18: 204.74, 4: 270.65, 5: 276.66,
      12: 278.55, 6: 304.91, 10: 304.91}, 304.91),
    ("YELLSCN1.BWD", "yell_playthrough.script", 0.023,
     {19: 27.97, 5: 49.46, 8: 73.42, 6: 89.26, 4: 169.48, 7: 183.19, 14: 183.19, 9: 189.77,
      10: 246.52, 21: 246.52, 22: 246.52}, 246.52),
]


def run(executable, project, directory, render, world, script, step, orders, success):
    out_dir = Path(directory) / world
    out_dir.mkdir()
    env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
    command = [executable, "play", project, world, "NVA00STD.MEK", "--keep-userstar",
               "--ticks", str(int(400 / step)), "--step", str(step),
               "--input-script", str(COMPARE / script), "--screenshot", str(out_dir / "shot.bmp"),
               "--mission-results", str(out_dir / "mw2msn.cfg"), "--mission-stats", str(out_dir / "mw2car.cfg")]
    if render:
        # --shot-dir renders every update, as comparison runs do: frame-driven state
        # (representations, displays) feeds back into the simulation. One shot, at 0.
        command += ["--shot-dir", str(out_dir), "--shot-interval", "100000"]
    out = subprocess.run(command, check=True, env=env, timeout=1200, capture_output=True, text=True).stdout
    match = re.search(r"exit at tick (\d+) \(mission over\) (\w+)", out)
    assert match and match.group(2) == "success", f"{world}: no successful exit\n{out[-3000:]}"
    done = {int(order): int(tick) * step for tick, order in
            re.findall(r"^tick (\d+): team 0 order succeeded order (\d+)$", out, re.M)}
    won = re.search(r"^tick (\d+): team 0 mission succeeded$", out, re.M)
    assert won, f"{world}: no team 0 success"
    for order, seconds in orders.items():
        assert order in done, f"{world}: order {order} never succeeded"
        assert abs(done[order] - seconds) <= TOLERANCE, f"{world}: order {order} at {done[order]} s, original {seconds} s"
    won_at = int(won.group(1)) * step
    assert abs(won_at - success) <= TOLERANCE, f"{world}: success at {won_at:.2f} s, original {success} s"
    data = (out_dir / "mw2msn.cfg").read_bytes()
    assert len(data) == 0x9d4 and data[:4] == b"MW2M", f"{world}: bad mw2msn.cfg"
    assert struct.unpack_from("<i", data, 16)[0] == 2, f"{world}: mw2msn.cfg result is not success"
    return f"{world} {script}: success at {won_at:.2f} s, {len(orders)} order times within {TOLERANCE} s"


def main():
    # --no-render (Debug builds) skips the per-update frames; the orders still land within
    # the tolerance (Pyre Light succeeds at 246.86 s instead of 246.65 s).
    executable, project = (str(Path(arg).resolve()) for arg in sys.argv[1:3])
    render = "--no-render" not in sys.argv[3:]
    with tempfile.TemporaryDirectory(prefix="mech2-cheats-") as directory:
        with ThreadPoolExecutor(len(RUNS)) as pool:
            for line in pool.map(lambda r: run(executable, project, directory, render, *r), RUNS):
                print(line)
    print("cheat playthrough test passed")


if __name__ == "__main__":
    main()
