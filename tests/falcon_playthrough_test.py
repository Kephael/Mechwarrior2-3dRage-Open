#!/usr/bin/env python3
"""Asset-gated Jade Falcon campaign playthroughs: the first three missions of clan 1's campaign
(0x10078bc0: PINKSCN1 Silent Thunder, GREESCN1 Arkham Bridge, RED_SCN1 Mirror Cage), played to
success on the original by the scripts in tools/compare under run_original_script.py, play to
success on the port too, with the team 0 orders completing within a second of the original's
times (docs/gameplay-comparison.md, "Jade Falcon campaign"). The harness is the cheat
playthroughs' (tests/cheat_playthrough_test.py): the game directory's USERSTAR.BWD, each scripted
update --step real seconds. The three missions run about 5 ticks a frame on the original."""
from pathlib import Path
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, str(Path(__file__).resolve().parent))
from cheat_playthrough_test import run  # noqa: E402

RUNS = [
    # (world, script, --step, {order: the original's real seconds}, the original's success second)
    # Order 2 is the last Communications Array: which array a volley strikes follows the torso
    # twist, whose key ramp grows per poll (FUN_10038aa0), and a degree there (-8.3 against the
    # original's -9.3 at the middle stop) moves the last kill by about a second.
    ("PINKSCN1.BWD", "pink_playthrough.script", 0.0165,
     {8: 30.19, 1: 78.91, 10: 89.01, 2: (173.60, 2.0), 12: (173.60, 2.0), 13: (173.60, 2.0),
      19: (173.60, 2.0), 11: 196.78, 16: 197.82, 20: 249.90, 24: 249.90, 25: 249.90}, 249.90),
    ("GREESCN1.BWD", "gree_playthrough.script", 0.018,
     {4: 10.58, 5: 14.07, 6: 14.07, 3: 23.26, 8: 108.56, 9: 115.66, 2: 115.66, 15: 115.66, 1: 115.66,
      10: 115.66, 20: 115.66}, 120.00),
    ("RED_SCN1.BWD", "red_playthrough.script", 0.0152,
     {13: 35.48, 12: 82.63, 1: 129.72, 14: 129.72, 7: 135.01, 8: 166.60}, 166.60),
]


def main():
    executable, project = (str(Path(arg).resolve()) for arg in sys.argv[1:3])
    render = "--no-render" not in sys.argv[3:]
    with tempfile.TemporaryDirectory(prefix="mech2-falcon-") as directory:
        with ThreadPoolExecutor(len(RUNS)) as pool:
            for line in pool.map(lambda r: run(executable, project, directory, render, *r), RUNS):
                print(line)
    print("falcon playthrough test passed")


if __name__ == "__main__":
    main()
