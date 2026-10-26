#!/usr/bin/env python3
"""Asset-gated Jade Falcon campaign playthroughs: the first nine missions of clan 1's campaign
(0x10078bc0: PINKSCN1 Silent Thunder, GREESCN1 Arkham Bridge, RED_SCN1 Mirror Cage, FUCHSCN1
Bone Machine, CINDSCN1 Trial 1, RUSTSCN1 Bouk Obelisk, UMBESCN1 Umber Wall, TAN_SCN1 Rogue
Chariot, HEIDSCN1 Trial 2), played to success on the original by the scripts in tools/compare
under run_original_script.py, play to success on the port too, with the team 0 orders completing
within a second of the original's times (docs/gameplay-comparison.md, "Jade Falcon campaign").
The harness is the cheat playthroughs' (tests/cheat_playthrough_test.py): the game directory's
USERSTAR.BWD, each scripted update --step real seconds, the original's measured frame step for
each mission (2.3 to 4.6 ticks a frame)."""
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
    # Order 8, the dustoff, came at 164.75 to 166.60 s in six original runs (mean 165.43), whose
    # fights differ too (3 to 40 hits on the player by 130 s). The step is the original's 2.8
    # ticks a frame; at 0.0152 mover 6 now closes on the player at Nav Zeta, the player's record
    # turns to attack it and order 7 comes at 142.5 s (134.97 to 135.07 in every original run).
    ("RED_SCN1.BWD", "red_playthrough.script", 0.0154,
     {13: 35.48, 12: 82.63, 1: 129.72, 14: 129.72, 7: 135.01, 8: (165.43, 1.5)}, (165.43, 1.5)),
    ("FUCHSCN1.BWD", "fuch_playthrough.script", 0.01557,
     {2: 11.07, 3: 102.09, 13: 114.68, 1: 133.12, 4: 133.12, 6: 133.12, 7: 133.12, 12: 133.12,
      11: 134.35}, 133.12),
    ("CINDSCN1.BWD", "cind_playthrough.script", 0.0253,
     {1: 22.36, 8: 22.36, 9: 22.36, 3: 52.84, 4: 52.84}, 52.84),
    # Orders 15 and 9 wait for the escort (team 3 order 1), which starts its walk at 109 s
    # where its fight with enemy 7 left it. With the AI's aim ray on FUN_1000b670's exact setup
    # it arrives with the original's (172.05 s against 172.08) at 0.0130 to 0.0135 except 0.0133
    # (176.4 s).
    ("RUSTSCN1.BWD", "rust_playthrough.script", 0.0134,
     {22: 18.97, 3: 40.42, 4: 44.83, 29: 44.83, 5: 78.48, 8: 91.22, 11: 92.11, 12: 92.56,
      10: 97.11, 1: 98.63, 2: 109.13, 6: 114.57, 18: 153.21, 30: 153.21, 14: 161.85, 13: 170.53,
      28: 172.08, 9: 172.08, 15: 172.08, 7: 187.27, 21: 188.03}, 188.03),
    ("UMBESCN1.BWD", "umbe_playthrough.script", 0.0143,
     {5: 18.29, 13: 19.58, 22: 55.75, 4: 104.28, 6: 124.27, 9: 175.42, 3: 188.36, 7: 212.32,
      2: 244.29, 8: 244.29, 11: 244.29, 14: 291.61, 1: 484.37, 10: 484.37, 12: 484.37, 18: 484.37,
      19: 484.37, 20: 484.37, 21: 484.37}, 484.37),
    ("TAN_SCN1.BWD", "tan_playthrough.script", 0.01634,
     {14: 13.19, 8: 28.63, 18: 84.68, 13: 87.27, 7: 93.59, 11: 123.83, 5: 134.58, 12: 135.00,
      6: 138.05, 10: 159.24, 1: 173.70, 4: 173.70}, 182.90),
    ("HEIDSCN1.BWD", "heid_playthrough.script", 0.0236,
     {1: 22.36, 8: 22.36, 9: 22.36, 3: 52.85, 4: 52.85}, 52.85),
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
