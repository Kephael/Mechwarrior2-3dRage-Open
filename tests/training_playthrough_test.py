#!/usr/bin/env python3
"""Asset-gated training course playthroughs: the scripts in tools/compare that played a cadet
training course (CADET TRAINING, tnwNSCN1 for Clan Wolf and tnjNSCN1 for Jade Falcon) to success
on the original under run_original_script.py play it to success on the port too, with the team 0
orders completing within a second of the original's times (docs/gameplay-comparison.md). Each
course flies its own trainer (the mission's player record, as SimMain loads it), so the port is
given that MEK. The original runs about 2.4 ticks a frame on every course: --step 0.01326."""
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
STEP = 0.01326
RUNS = [
    # (world, the trainer, script, {order: the original's real seconds}, the original's success second)
    ("TNW1SCN1.BWD", "FRM00TRN.MEK", "tnw1_playthrough.script",
     {2: 42.10, 1: 47.40, 4: 60.88, 3: 66.12, 5: 82.26, 6: 97.51, 12: 97.51, 7: 104.96, 13: 104.96,
      14: 104.96}, 104.96),
    ("TNJ1SCN1.BWD", "FRM00TRN.MEK", "tnw1_playthrough.script",
     {2: 42.09, 1: 47.35, 4: 60.84, 3: 66.07, 5: 82.23, 6: 97.52, 12: 97.52, 7: 104.97, 13: 104.97,
      14: 104.97}, 104.97),
    ("TNW4SCN1.BWD", "FRM02TRN.MEK", "tnw4_playthrough.script",
     {17: 40.82, 1: 57.75, 18: 61.73, 5: 67.63, 6: 77.63, 2: 90.35, 8: 94.69, 9: 94.69, 10: 123.09,
      3: 129.00, 11: 138.31, 4: 174.44, 19: 174.44, 20: 174.44, 16: 174.53}, 174.44),
    ("TNJ4SCN1.BWD", "FRM02TRN.MEK", "tnw4_playthrough.script",
     {17: 40.81, 1: 57.61, 18: 61.69, 5: 67.48, 6: 77.62, 2: 90.15, 8: 94.72, 9: 94.72, 10: 123.31,
      3: 129.22, 11: 138.27, 4: 174.70, 19: 174.70, 20: 174.70, 16: 174.79}, 174.70),
    ("TNW5SCN1.BWD", "TBR00TRN.MEK", "tnw5_playthrough.script",
     {9: 5.98, 1: 45.32, 14: 60.70, 2: 76.45, 4: 115.11, 8: 115.11, 5: 120.37, 6: 131.36, 13: 131.36,
      3: 207.35, 16: 207.35, 17: 207.35}, 207.35),
    ("TNJ5SCN1.BWD", "MDG01TRN.MEK", "tnw5_playthrough.script",
     {9: 6.03, 1: 45.36, 14: 60.70, 2: 76.42, 4: 115.05, 8: 115.05, 5: 120.39, 6: 131.33, 13: 131.33,
      3: 207.75, 16: 207.75, 17: 207.75}, 207.75),
    ("TNW6SCN1.BWD", "TBR01TRN.MEK", "tnw6_playthrough.script",
     {3: 110.86, 4: 143.71, 11: 154.19, 5: 165.16, 10: 165.16, 2: 280.64, 12: 280.64, 13: 280.64}, 280.64),
    ("TNJ6SCN1.BWD", "MDG02TRN.MEK", "tnw6_playthrough.script",
     {3: 110.84, 4: 143.70, 11: 154.17, 5: 165.15, 10: 165.15, 2: 280.63, 12: 280.63, 13: 280.63}, 280.63),
]


def run(executable, project, directory, render, world, mek, script, orders, success):
    out_dir = Path(directory) / world
    out_dir.mkdir()
    env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
    command = [executable, "play", project, world, mek, "--ticks", str(int((success + 40) / STEP)),
               "--step", str(STEP), "--input-script", str(COMPARE / script), "--screenshot", str(out_dir / "shot.bmp"),
               "--mission-results", str(out_dir / "mw2msn.cfg"), "--mission-stats", str(out_dir / "mw2car.cfg")]
    if render:
        # --shot-dir renders every update, as comparison runs do: frame-driven state
        # (representations, displays) feeds back into the simulation. One shot, at 0.
        command += ["--shot-dir", str(out_dir), "--shot-interval", "100000"]
    out = subprocess.run(command, check=True, env=env, timeout=3000, capture_output=True, text=True).stdout
    match = re.search(r"exit at tick (\d+) \(mission over\) (\w+)", out)
    assert match and match.group(2) == "success", f"{world}: no successful exit\n{out[-3000:]}"
    done = {}
    for tick, order in re.findall(r"^tick (\d+): team 0 order succeeded order (\d+)$", out, re.M):
        done.setdefault(int(order), int(tick) * STEP)
    won = re.search(r"^tick (\d+): team 0 mission succeeded$", out, re.M)
    assert won, f"{world}: no team 0 success"
    for order, seconds in orders.items():
        assert order in done, f"{world}: order {order} never succeeded"
        assert abs(done[order] - seconds) <= TOLERANCE, f"{world}: order {order} at {done[order]:.2f} s, original {seconds} s"
    won_at = int(won.group(1)) * STEP
    assert abs(won_at - success) <= TOLERANCE, f"{world}: success at {won_at:.2f} s, original {success} s"
    data = (out_dir / "mw2msn.cfg").read_bytes()
    assert len(data) == 0x9d4 and data[:4] == b"MW2M", f"{world}: bad mw2msn.cfg"
    assert struct.unpack_from("<i", data, 16)[0] == 2, f"{world}: mw2msn.cfg result is not success"
    return f"{world} {script}: success at {won_at:.2f} s, {len(orders)} order times within {TOLERANCE} s"


def main():
    # --no-render (Debug builds) skips the per-update frames.
    executable, project = (str(Path(arg).resolve()) for arg in sys.argv[1:3])
    render = "--no-render" not in sys.argv[3:]
    only = [arg for arg in sys.argv[3:] if arg and not arg.startswith("--")]  # CMake passes "" outside Debug.
    runs = [r for r in RUNS if not only or r[0] in only]
    with tempfile.TemporaryDirectory(prefix="mech2-training-") as directory:
        with ThreadPoolExecutor(len(runs)) as pool:
            for line in pool.map(lambda r: run(executable, project, directory, render, *r), runs):
                print(line)
    print("training playthrough test passed")


if __name__ == "__main__":
    main()
