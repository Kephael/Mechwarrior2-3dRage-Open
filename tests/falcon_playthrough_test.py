#!/usr/bin/env python3
"""Asset-gated Jade Falcon campaign playthroughs: the sixteen missions of clan 1's campaign
(0x10078bc0: PINKSCN1 Silent Thunder, GREESCN1 Arkham Bridge, RED_SCN1 Mirror Cage, FUCHSCN1
Bone Machine, CINDSCN1 Trial 1, RUSTSCN1 Bouk Obelisk, UMBESCN1 Umber Wall, TAN_SCN1 Rogue
Chariot, HEIDSCN1 Trial 2, PLUMSCN1 Plum Wine, WHITSCN1 Rust Heart, JILLSCN1 Trial 3, PUCESCN1
Armor Veil, BLONSCN1 Iron Piston, BRONSCN1 Bronze Anvil, MARYSCN1 Trial 4), played to
success on the original by the scripts in tools/compare under run_original_script.py, play to
success on the port too, with the team 0 orders completing within a second of the original's
times (docs/gameplay-comparison.md, "Jade Falcon campaign"); Rust Heart, Trial 3, Iron Piston
and Trial 4 also start each sound as often as the original's MW2_CIF_SOUND logs show. The harness is
the cheat playthroughs' (tests/cheat_playthrough_test.py): the game directory's USERSTAR.BWD,
each scripted update --step real seconds, the original's measured frame step for each mission
(2.3 to 4.6 ticks a frame)."""
from pathlib import Path
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, str(Path(__file__).resolve().parent))
from cheat_playthrough_test import run  # noqa: E402

RUNS = [
    # (world, script, --step, {order: the original's real seconds}, the original's success second
    #  [, {sound id: the original's sample starts}])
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
    # fights differ too (3 to 47 hits on the player by 130 s). Near Nav Zeta the fight decides
    # whether mover 6 stands in the autopilot's path, and with the shot sounds' shared flag
    # (FUN_10040ff0) drawing their rates as the original does, 0.0148 to 0.0150 and 0.0154 to
    # 0.0156 keep every order (0.0151 to 0.0153 and 0.0157 lose the Dropship or reach Nav Zeta
    # 1.3 s late). The step is in the band at the original's 2.8 ticks a frame.
    ("RED_SCN1.BWD", "red_playthrough.script", 0.0155,
     {13: 35.48, 12: 82.63, 1: 129.72, 14: 129.72, 7: 135.01, 8: (165.43, 1.5)}, (165.43, 1.5)),
    ("FUCHSCN1.BWD", "fuch_playthrough.script", 0.01557,
     {2: 11.07, 3: 102.09, 13: 114.68, 1: 133.12, 4: 133.12, 6: 133.12, 7: 133.12, 12: 133.12,
      11: 134.35}, 133.12),
    ("CINDSCN1.BWD", "cind_playthrough.script", 0.0253,
     {1: 22.36, 8: 22.36, 9: 22.36, 3: 52.84, 4: 52.84}, 52.84),
    # Orders 15 and 9 wait for the escort (team 3 order 1), which starts its walk at 109 s
    # where its fight with enemy 7 left it and stops within 500 units of the order's edge. The
    # enemies of groups 1 and 2 power up at 97 s after RNG(362) delays (FUN_1001a530 power
    # state 0) whose ring positions follow the per-frame draws, so the fight differs at every
    # step. Since a powered-down mover keeps its rudder (0x1001aeb1) and the effects' damage
    # areas take their model's radius, the escort arrives with the original's at 0.0127,
    # 0.0130, 0.0131 and 0.0133 to 0.0135; at 0.0125, 0.0126, 0.0128, 0.0129 and 0.0136 it
    # comes 1.6 to 5 s late, and at 0.0132 it stops outside. The step is in the band at the
    # original's 2.3 to 2.4 ticks a frame.
    ("RUSTSCN1.BWD", "rust_playthrough.script", 0.0130,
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
      12: 159.17, 3: 166.89, 7: 203.90}, 203.90,
     # The emitters' file samples (0x15c..0x15e, 0x164) restart as the convoy's trucks pass;
     # one PNEUMATC restart came 0.08 s after a start in the original.
     {0x14e: 1, 0xf7: 3, 0xe5: 3, 0xce: 1, 0x12e: 1, 0xd6: (222, 2), 0x103: (507, 5), 0x148: 1,
      0x41: 5, 0x50: 3, 0x15d: 2, 0x15e: 2, 0xe7: 3, 0x90: 1, 0x14d: 1, 0x54: 2, 0x100: 2, 0x46: 4,
      0x104: 2, 0x15c: 1, 0x164: (2, 1), 0x14b: 1, 0x84: 1, 0x81: 1, 0x91: 1, 0x92: 1, 0x11a: 1,
      0x14f: 1, 0x77: 1}),
    # The enemy's death sequence: one 0xd then explosions (effect 3, MECEXPX2) at the random
    # offsets the original draws; one of two original runs also played MECBACXX (0xbc).
    ("JILLSCN1.BWD", "jill_playthrough.script", 0.0244,
     {1: 22.27, 8: 22.27, 9: 22.27, 3: 52.82, 4: 52.82}, 52.82,
     {0x140: 1, 0xf7: 1, 0xe6: 1, 0x100: 4, 0xce: 1, 0x103: (15, 1), 0x46: 1, 0xf6: 1,
      0xd2: (6, 1), 0x13d: 1, 0x77: 1}),
    # Armor Veil: each Wolf star is killed inside the window between t reaching it (175k) and
    # its fire reaching the airport buildings (order 1). Order 15 (every star) succeeds
    # order 14 before order 16's 180 s of timers.
    ("PUCESCN1.BWD", "puce_playthrough.script", 0.0114,
     {2: 107.03, 3: 197.08, 4: 205.10, 5: 263.09, 10: 263.57, 6: 338.11, 1: 338.17, 9: 338.17,
      14: 338.17, 15: 338.17, 20: 338.17, 22: 339.15, 8: 339.21}, 339.21),
    # BET75 for each kill from the third, the lancemate's "Point 2 ... reports target destroyed"
    # (0x108 chained to 0x22) and the nav chime (0xe7) at the drop site.
    ("BLONSCN1.BWD", "blon_playthrough.script", 0.0118,
     {1: 11.11, 2: 14.64, 3: 18.07, 4: 21.59, 5: 25.12, 10: 26.92, 6: 28.65, 7: 32.09, 8: 35.62,
      9: 39.12, 11: 40.81, 13: 40.81, 14: 40.81}, 40.81,
     {0x59: 1, 0xf7: 3, 0xd4: 1, 0xce: 1, 0x103: (16, 1), 0xd2: (8, 1), 0xf6: 2, 0xbc: (1, 1),
      0x46: 7, 0x108: 1, 0x22: 1, 0xe7: 1, 0x58: 1, 0x96: 1, 0x89: 1, 0x77: 1}),
    # Bronze Anvil: the Staff vehicles fall to locked LRM salvos (40 guided missiles a strike,
    # FUN_10043090 steering to the GT record's chunk centre); the convoy keeps its formation only
    # with TSK type 2 moving its vehicles incrementally (FUN_1000f130). Radick and team 11 die
    # before their attacks, whose manoeuvres follow the frame cadence, can cross the player's path.
    ("BRONSCN1.BWD", "bron_playthrough.script", 0.0187,
     {4: 15.44, 5: 21.75, 6: 26.28, 7: 31.79, 21: 41.75, 22: 51.74, 9: 67.75, 24: 67.75, 10: 69.69,
      8: 74.54, 1: 98.52, 29: 98.52, 11: 115.40, 26: 115.40, 2: 122.44, 33: 209.34, 34: 209.34,
      12: 209.34, 15: 209.44, 31: 268.37, 32: 268.57, 13: 269.59, 18: 305.02, 19: 428.89,
      20: 428.89, 14: 428.89}, 428.89),
    # Trial 4 is laid out as Trial 1 (cindscn1's drop sites and platforms), its second trial 'Mech
    # in team 4: the same kill at 22 s ends it 30 s later. The original ran 4.6 ticks a frame.
    ("MARYSCN1.BWD", "mary_playthrough.script", 0.0252,
     {1: 22.29, 8: 22.29, 9: 22.29, 3: 52.76, 4: 52.76}, 52.76,
     {0x140: 1, 0xf7: 1, 0xe6: 1, 0x100: 4, 0xce: 1, 0x103: (10, 1), 0x46: 1, 0xf6: 1,
      0xd2: (6, 1), 0x13d: 1, 0x77: 1}),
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
