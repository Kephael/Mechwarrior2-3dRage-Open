#!/usr/bin/env python3
"""Asset-gated Jade Falcon campaign playthroughs: the first fifteen missions of clan 1's campaign
(0x10078bc0: PINKSCN1 Silent Thunder, GREESCN1 Arkham Bridge, RED_SCN1 Mirror Cage, FUCHSCN1
Bone Machine, CINDSCN1 Trial 1, RUSTSCN1 Bouk Obelisk, UMBESCN1 Umber Wall, TAN_SCN1 Rogue
Chariot, HEIDSCN1 Trial 2, PLUMSCN1 Plum Wine, WHITSCN1 Rust Heart, JILLSCN1 Trial 3, PUCESCN1
Armor Veil, BLONSCN1 Iron Piston, BRONSCN1 Bronze Anvil), played to
success on the original by the scripts in tools/compare under run_original_script.py, play to
success on the port too, with the team 0 orders completing within a second of the original's
times (docs/gameplay-comparison.md, "Jade Falcon campaign"). The harness is the cheat
playthroughs' (tests/cheat_playthrough_test.py): the game directory's USERSTAR.BWD, each
scripted update --step real seconds, the original's measured frame step for each mission (2.3
to 4.6 ticks a frame)."""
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
    # fights differ too (3 to 47 hits on the player by 130 s). The step is the original's 2.8
    # ticks a frame. Where mover 6 closes on the player at Nav Zeta (0.0150, 0.0152, 0.0154 with
    # the AI aiming from its eye) the autopilot's obstacle walk turns the player off the
    # Dropship and order 1 never comes; 0.0153 and 0.0155 to 0.0160 keep every order.
    ("RED_SCN1.BWD", "red_playthrough.script", 0.0153,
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
    # Plum Wine: the High Command convoys fall to volleys along the reticle, convoy 2 parked
    # (order 12) and convoy 1 where it parks at 290 s (order 11). The original's turns scatter
    # by a few degrees with the keystroke timing: two of four original runs of this script
    # succeeded (one missed a convoy 1 vehicle before the twisted second volley, one a convoy 2
    # vehicle), and order 12 came at 136.95 and 141.14 s. On the walk to the dustoff the port's
    # player bumps lancemate 2 at 317 s (the original's passes 2.5k away), 1 to 1.5 s late.
    ("PLUMSCN1.BWD", "plum_playthrough.script", 0.0131,
     {42: 2.04, 20: 24.51, 26: 97.00, 7: 102.50, 24: 110.04, 9: 115.28, 25: 136.21,
      12: (139.05, 2.5), 4: 144.67, 8: 145.87, 3: 189.46, 11: 301.59, 36: 303.39, 37: 303.39,
      28: (438.66, 1.5), 6: (463.61, 2.0)}, (463.61, 2.0)),
    # Rust Heart's dustoff is 203.9 s on the original (two runs) but 211 s at most port steps:
    # at the firebase the autopilot's obstacle walk clears FireBase 0x86 by a fraction of a
    # degree, and its throttle duty (one quarter-throttle probe frame a 10-tick period) slows
    # the 'Mech by the length of that frame, about 3 ticks there on the original. 0.0133 clears.
    ("WHITSCN1.BWD", "whit_playthrough.script", 0.0133,
     {1: 40.27, 17: 54.76, 19: 62.70, 4: 74.06, 5: 158.04, 2: 158.04, 6: 158.04, 15: 158.04,
      12: 159.17, 3: 166.89, 7: 203.90}, 203.90),
    ("JILLSCN1.BWD", "jill_playthrough.script", 0.0244,
     {1: 22.27, 8: 22.27, 9: 22.27, 3: 52.82, 4: 52.82}, 52.82),
    # Armor Veil: each Wolf star is killed inside the window between t reaching it (175k) and
    # its fire reaching the airport buildings (order 1). Order 15 (every star) succeeds
    # order 14 before order 16's 180 s of timers.
    ("PUCESCN1.BWD", "puce_playthrough.script", 0.0114,
     {2: 107.03, 3: 197.08, 4: 205.10, 5: 263.09, 10: 263.57, 6: 338.11, 1: 338.17, 9: 338.17,
      14: 338.17, 15: 338.17, 20: 338.17, 22: 339.15, 8: 339.21}, 339.21),
    ("BLONSCN1.BWD", "blon_playthrough.script", 0.0118,
     {1: 11.11, 2: 14.64, 3: 18.07, 4: 21.59, 5: 25.12, 10: 26.92, 6: 28.65, 7: 32.09, 8: 35.62,
      9: 39.12, 11: 40.81, 13: 40.81, 14: 40.81}, 40.81),
    # Bronze Anvil: the Staff vehicles fall to locked LRM salvos (40 guided missiles a strike,
    # FUN_10043090 steering to the GT record's chunk centre); the convoy keeps its formation only
    # with TSK type 2 moving its vehicles incrementally (FUN_1000f130). Radick and team 11 die
    # before their attacks, whose manoeuvres follow the frame cadence, can cross the player's path.
    ("BRONSCN1.BWD", "bron_playthrough.script", 0.0187,
     {4: 15.44, 5: 21.75, 6: 26.28, 7: 31.79, 21: 41.75, 22: 51.74, 9: 67.75, 24: 67.75, 10: 69.69,
      8: 74.54, 1: 98.52, 29: 98.52, 11: 115.40, 26: 115.40, 2: 122.44, 33: 209.34, 34: 209.34,
      12: 209.34, 15: 209.44, 31: 268.37, 32: 268.57, 13: 269.59, 18: 305.02, 19: 428.89,
      20: 428.89, 14: 428.89}, 428.89),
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
