#!/usr/bin/env python3
"""Asset-gated cheat playthroughs: the scripts in tools/compare that played a mission to
success on the original under run_original_script.py play it to success on the port too,
with the team 0 orders completing within a second of the original's times
(docs/gameplay-comparison.md). Script times are real seconds and each scripted update is
--step real seconds, so an order's port time is its tick times the step. Pyre Light runs at
the original's frame step (~4.2 ticks): its autopilot bounces off a hill, and the bounce
depends on the step. Flame Tongue and Blade Splint run at their ~2.4 ticks: the walks rely on
the axis snap of FUN_100196a0's 0.0625 velocity floor, which depends on the frame length. The
Clan Wolf campaign's other missions (Temper Edge, Sable Flame, Trials 1 to 4, Burning Chrome,
Scorching Sand, Silver Staff, Aquiline Fire, Cold Crescent, Velvet Hammer and Golden Spade) run
here too, with the sound starts of the original's MW2_CIF_SOUND logs."""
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
    # Order 18 is a kill of maroens7 by the lance, whose mates already stray thousands of units
    # from the original's; the limo's obstacle walk (FUN_10020490's probe length) moves it about 2 s.
    ("MAROSCN1.BWD", "maro_playthrough.script", 0.05,
     {15: 41.85, 1: 43.73, 17: 47.30, 2: 120.70, 3: 122.66, 18: (204.74, 2.5), 4: 270.65, 5: 276.66,
      12: 278.55, 6: 304.91, 10: 304.91}, 304.91),
    # Yellow Box at 0.0231 (~4.2 ticks; the original ran 3.6 to 4.8 there). Order 6 is a
    # fight's: a second original run missed it, and across steps 0.0224 to 0.0234 it comes 2.6 s
    # early to 3.7 s late, so it has 4 s. Since the effects' damage areas take their model's
    # radius (FUN_10043bc0), the other orders are within a second at 0.0224, 0.0228 and 0.0230
    # to 0.0233; at 0.0225, 0.0227, 0.0229 and 0.0234 the autopilot's walks (orders 4, 9 and 10)
    # come 2 to 4 s late and at 0.0226 the mission is not won.
    ("YELLSCN1.BWD", "yell_playthrough.script", 0.0231,
     {19: 27.91, 5: 49.34, 8: 73.29, 6: (113.68, 4.0), 4: 205.07, 7: 218.18, 14: 218.18, 9: 224.94,
      10: 281.61, 21: 281.61, 22: 281.61}, 281.61),
    # Flame Tongue at 0.0135 (~2.46 ticks): at 0.01326 the autopilot's turn past the HQ
    # turrets (175 s) falls the other way and the dustoff comes 7 s late.
    ("ORANSCN1.BWD", "oran_playthrough.script", 0.0135,
     {5: 29.24, 8: 48.40, 1: 77.90, 15: 130.92, 2: 161.66, 4: 161.66, 9: 175.55, 14: 225.91,
      10: 254.37}, 254.37),
    # After the converter the autopilot turns north past the team-4 Summoner (mover 12), whose
    # route follows the fights from 140 s. With the AI aiming from the EYEO eye (FUN_100421a0's
    # object +0x44) the last orders come within 0.25 s at 0.0135 (~2.46 ticks); 0.0132 and
    # 0.0134 meet the Summoner and arrive 20 to 30 s late.
    ("TEALSCN1.BWD", "teal_playthrough.script", 0.0135,
     {1: 40.37, 10: 104.12, 13: 146.14, 2: 194.65, 19: 194.65, 20: 194.65, 23: 194.65, 24: 194.65,
      3: 197.50, 8: 197.50, 22: 197.50, 11: 285.35, 15: 367.83, 25: 367.83, 26: 367.83}, 367.83),
    # Trial 1: the first star's two 'Mechs fall to t and GANKEM at 22 and 26 s, and the 30 s
    # defence of the trial area ends the mission. The original ran 4.15 ticks a frame.
    ("JENNSCN1.BWD", "jenn_playthrough.script", 0.0228,
     {1: 26.34, 9: 26.34, 10: 26.34, 7: 56.75, 8: 56.75}, 56.75,
     {0x141: 1, 0xf7: 1, 0xe6: 1, 0x100: 5, 0xce: 1, 0x46: 2, 0x13d: 1, 0x77: 1}),
    # Temper Edge: the player holds the drop while the T5 and the repair vehicle wait out their
    # timers, and the eight attackers fall to E and GANKEM. At 0.0127 (the original's 2.3 ticks
    # a frame) the T5's walk to Nav Sigma meets the hill object 196612 with one of the obstacle
    # probes it casts every 181 ticks (FUN_10020490) and goes round it as the original's did (51
    # footsteps); at 0.0135 the probes clear the hill's saddle and the T5 walks over it, 5 s early. The repair vehicle parks facing the original's
    # way only since a stopping mover's speed snaps to zero in native units (FUN_1003a280).
    ("TAUPSCN1.BWD", "taup_playthrough.script", 0.0127,
     {5: 13.25, 6: 16.74, 7: 23.27, 8: 38.75, 9: 353.25, 10: 354.08, 12: 539.11, 22: 539.11,
      21: 540.08, 23: 543.07, 24: 544.02, 3: 548.06, 16: 548.06, 25: 573.89, 11: 597.75,
      13: 598.77, 2: 598.77, 4: 598.77, 14: 598.77, 15: 598.77, 17: 598.77, 26: 598.77}, 598.77,
     {0xf7: 6, 0x137: 1, 0xce: 1, 0x46: 8, 0x81: 1, 0x9e: 1, 0xe7: 1, 0x103: (51, 3), 0x136: 1,
      0x85: 1, 0x63: 1, 0x64: 1, 0xe6: 1, 0x134: 1, 0x77: 1}),
    # Sable Flame: the player waits east of the Sensor Array dome (a kind-7 mesh an autopilot walk
    # bounces along) while Enemy Star 2 comes into sensor range, then walks north past it. The
    # orders are within 0.1 s; the far stars power up after RNG(362) delays whose ring positions
    # follow the per-frame draws, so movers 3, 7 and 8 start up to 2 s apart. At the dustoff stop,
    # after the mission has succeeded, the original's gait was mid-stride (a footstep) where the
    # port's plays RUN2WLK, and without frames the port's last WLK2STOP falls after the stop too.
    ("SABLSCN1.BWD", "sabl_playthrough.script", 0.0130,
     {8: 31.39, 7: 46.34, 2: 60.56, 3: 86.28, 4: 94.26, 1: 94.26, 17: 94.26, 18: 94.26, 11: 137.03},
     137.03,
     {0x122: 1, 0xf7: 3, 0xe6: 5, 0xce: 1, 0x12e: 2, 0xd6: (102, 3), 0x103: (370, 6), 0x148: 2, 0x41: 7,
      0x50: 4, 0x93: 1, 0xe7: 2, 0x54: 3, 0x46: 7, 0x11a: (1, 1), 0x14f: (3, 1), 0x100: 1, 0x121: 1, 0x84: 1,
      0x95: 1, 0x77: 1}),
    # Trials 2 to 4 play as Trial 1. Trial 2's star shoots at the player from 12 s, and that fight
    # (lock warnings, hits, a jumping 'Mech) differs between two original runs too, so only the
    # sounds both runs share are counted.
    ("AMY_SCN1.BWD", "amy_playthrough.script", 0.0246,
     {1: 26.35, 9: 26.35, 10: 26.35, 7: 56.76, 8: 56.76}, 56.76,
     {0x141: 1, 0xf7: 1, 0xe6: (1, 1), 0x100: (5, 1), 0xce: 1, 0x46: 2, 0x13d: 1, 0x77: 1}),
    ("KIM_SCN1.BWD", "kim_playthrough.script", 0.0224,
     {1: 26.35, 9: 26.35, 10: 26.35, 7: 56.78, 8: 56.78}, 56.78,
     {0x141: 1, 0xf7: 1, 0xe6: 1, 0x100: 5, 0xce: 1, 0x46: 2, 0x13d: 1, 0x77: 1}),
    ("IRENSCN1.BWD", "iren_playthrough.script", 0.0226,
     {1: 26.34, 9: 26.34, 10: 26.34, 7: 56.79, 8: 56.79}, 56.79,
     {0x141: 1, 0xf7: 1, 0xe6: 1, 0x100: 5, 0xce: 1, 0x46: 2, 0x13d: 1, 0x77: 1}),
    # Burning Chrome at 0.0240 (the original ran 4.4 ticks a frame through the sweeps): t rounds
    # and GANKEM take the guards and the five turrets, then three passes of torso sweeps from the
    # mesa bring the Solar Array down and the autopilot walks to the dustoff. Order 1 (and 14) falls
    # with the last upper panel, which one original run (the times below) took on the second pass
    # at 221.63 s and another on the third at 254.76 s; the port takes it on the second pass. Each
    # array unit's pivot falls to the volleys and its panels follow it (FUN_100254e0); the pivot's
    # rubble is a 4-point GT that the sweep then destroys too, so the player's object kills are 17
    # or 18 on both sides. The lancemates' paths, the hits on the player and the shared pool's
    # weapon and impact starts differ between the two original runs and are left out. MECBLASR
    # (0xc7) is the player's large lasers and everyone else's: at five steps from 0.0238 to 0.0242
    # the port starts 92 to 108 of them (84 to 108 before the torso nodes stopped taking rotation
    # tracks, FUN_100196a0), 34 to 55 the player's own, so it has 24.
    ("GREYSCN1.BWD", "grey_playthrough.script", 0.0240,
     {5: 24.43, 8: 52.15, 6: 86.54, 9: 112.66, 2: 141.95, 3: 145.89, 4: 163.86, 10: 180.47,
      1: (221.63, 2.0), 14: (221.63, 2.0), 13: 420.72, 15: 420.72, 16: 420.72, 17: 420.72, 18: 420.72},
     420.72,
     {0xb1: 1, 0x158: 3, 0xf7: 3, 0x16d: (24, 2), 0xce: 1, 0x12e: (2, 1), 0xd6: (341, 40), 0x103: (931, 90),
      0x41: 3, 0x50: 3, 0xc7: (84, 24), 0x9d: 1, 0xe7: 4, 0xbd: 60, 0x9e: 1, 0x54: 1, 0x46: 3, 0xf6: 3,
      0x49: 5, 0x14f: (6, 1), 0x13: 1, 0xe4: (63, 3), 0xf3: (26, 3), 0xfb: (33, 5), 0x9f: 1, 0xaf: 1,
      0x84: 1, 0xa0: 1, 0x77: 1}),
    # Silver Staff at 0.0134 (the original ran 2.38 ticks a frame): the swept volleys bring down the
    # Chemical Plant through its parent building (order 4) within a second of the original, as the
    # sweep's phase decides; the hangar falls to fire from 24000 units past the pump station (order
    # 5), from 120.1 to 122.2 s across steps 0.0128 to 0.0134. TORSLOOP is left out: a TORSLOOP whose
    # channel is taken before it starts never ends, so the instance limit stops it for the rest of
    # the mission, on the original too, at a moment the pool decides (docs/original-bugs.md).
    # The world is drawn to 300 m (VIEW, 0x1003bd10) and the plant's kind-7 buildings collide only
    # once drawn, which decides the guards' lines of fire at 40 to 50 s: drawn to that distance the
    # plant falls 0.14 s from the original's time (0.96 s when the port drew 1500 m), with two
    # distant autocannon shots (MECACAN1, 0xbb) for the original's three and 19 building blasts
    # (MECBBAAT, 0xbd) for its 16, so those two follow the fight with 1 and 3.
    ("SILVSCN1.BWD", "silv_playthrough.script", 0.0134,
     {1: 36.69, 24: 45.84, 9: 53.26, 4: (57.49, 1.5), 10: 113.22, 5: (122.19, 2.5), 6: (122.19, 2.5),
      2: 134.54, 3: 177.13}, 177.13,
     {0x14e: 1, 0xf7: 3, 0xe6: (3, 1), 0xce: 1, 0x12e: (5, 1), 0xd6: (131, 8), 0x148: 3, 0x103: (457, 20),
      0x41: 5, 0x50: 4, 0x15a: 1, 0xa1: 1, 0xe7: 3, 0xbb: (3, 1), 0xe4: (27, 3), 0x115: (4, 1), 0x54: 2,
      0x46: 4, 0xf6: (6, 1), 0xd2: (20, 3), 0x13: 1, 0xbd: (16, 3), 0x124: 1, 0x164: 1, 0x125: 1,
      0x84: 1, 0xa2: 1, 0x8d: 1, 0x77: 1}),
    # Aquiline Fire at 0.0147 (the original ran 2.26 ticks a frame; at 0.0124 the 0.16 s twist that
    # aims at the wreck lands nearer the edge of its 5-degree window and order 8 comes 4 s late):
    # the orders are within 0.15 s. Team 2's second 'Mech hits its mate 37 times on the port, which then
    # chases the player at 40% speed, so the late footsteps and pulse lasers are left out. Drawn to
    # the world's 350 m (VIEW, 0x1003bd10) that chase ends in a fifth kill at 274 s at this step and
    # at 0.0145, and in none at 0.0146, 0.0148 and 0.0149 (26 to 119 hits on the player), so the
    # kill voice (BET75, 0x46) and the wreck's MECTRDXX (0xf6) have 1. The same five steps start
    # 12 to 49 autocannon shots (MECACAN1, 0xbb; the original 37) and 15 to 32 MECMISNR (0xe3; 15),
    # whichever way the torso nodes are posed, so those two are left out; MISLTRCK (0x100) spans 37
    # to 53, MECMGUN1 (0xe2) 19 to 25 and RUN2WLK (0x11a) 1 to 4, and have 9, 6 and 3.
    ("AQUASCN1.BWD", "aqua_playthrough.script", 0.0147,
     {23: 86.53, 3: 88.24, 9: 96.24, 14: 107.50, 11: 150.25, 5: 169.15, 6: 184.03, 7: 192.96,
      15: 192.96, 16: 192.96, 8: 196.30, 22: 196.30, 1: 295.01, 17: 325.27}, 325.27,
     {0x14e: 1, 0xf7: 3, 0x100: (46, 9), 0xce: 1, 0x12e: (3, 1), 0xd6: (277, 10), 0x148: (3, 2), 0x41: 4,
      0x50: 3, 0xe7: 3, 0x94: 1, 0x11a: (4, 3), 0x14f: (5, 1), 0x54: 2,
      0x46: (4, 1), 0xf6: (4, 1), 0xef: 1, 0x3: 1, 0xdc: 1, 0x4: 1, 0x5: 1, 0xe2: (19, 6), 0x13: 1, 0x6: 1,
      0xc7: 1, 0x84: 1, 0x92: 1, 0x96: 1, 0x77: 1}),
    # Cold Crescent at 0.0147 (the original ran 2.3 to 4.6 ticks a frame, 2.77 overall). The route
    # slides along the fences, so it does not hang on the turns' exact angles: the original's
    # 'Mech, which an enemy 'Mech (mover 7) knocked back at 155 s, reaches the gate 4 s earlier,
    # so the gate's orders (9, 14, 15, 27, 28) have 2.5 to 5.5 s, and the leave order 35 follows
    # the slides home (6 s). The LRM strike on the core (order 7) and the dustoff land within
    # 0.5 s. The weapons, impacts and bumps (MECBLDC1 along the fences) follow the fights and the
    # slides and are left out, and MECBYHLX (the lock's seek tone) too: the port's pool refused
    # it (eight 0x32 channels of footsteps and autocannon fire) where the original's had room.
    # The player's footsteps (MECFSMED) share that pool, so their count follows the fights too.
    # Three runs of the original started 627, 682 and 632 (2026-10-29, 11-09, 11-13; the second
    # with 97 MISLTRCK for 81 and 2 BET75 for 3), the last of 876 requests, as many as the port
    # makes; up to 400 s both refuse about as many (157 and, in a fourth run, 148 against 165).
    # After that the count depends on whether lancemate 2 follows the player through the gate at
    # 220 s: in two originals it stays outside and wanders off, in the fourth and in the port at
    # 0.0146 and 0.0147 it comes in, and it and two enemies walk within earshot from 440 to
    # 600 s. Here the port starts 586; at 0.0148 and 0.0149, where it stays outside, 713 and 615
    # (docs/gameplay-comparison.md, "Cold Crescent's footsteps"). At five steps from 0.0145 to
    # 0.0149 the port's gate order 27 comes 0.9 to 4.9 s early (5.0), with 67 to 79 MISLTRCK, 1 to
    # 6 RUN2WLK (0x11a), 1 or 2 STOP2WLK (0x12e) and 1 to 4 BET75, so those have 16, 3, 1 and 1.
    ("CYANSCN1.BWD", "cyan_playthrough.script", 0.0147,
     {18: 13.79, 2: 31.81, 8: 98.87, 3: 100.46, 4: 102.50, 12: 135.31, 13: 135.31, 34: 141.79,
      9: (177.06, 4.0), 28: (181.63, 5.0), 14: (189.13, 4.5), 27: (191.30, 5.0), 15: (213.27, 5.5),
      7: 419.70, 32: 419.70, 19: 585.81, 35: (652.42, 6.0), 17: 803.56}, 803.56,
     {0x6d: 1, 0xf7: 3, 0xce: 1, 0xe7: 3, 0x12e: (1, 1), 0xd6: (627, 60), 0x148: (4, 1), 0x103: (1264, 70),
      0x41: 3, 0x50: 3, 0xfd: 8, 0x97: 1, 0x100: (81, 16), 0x98: 1, 0x11a: (4, 3), 0x14f: (9, 1),
      0x68: 1, 0x69: 1, 0x54: 1, 0x15f: 4, 0x6b: 1, 0x6c: 1, 0x13: 1, 0xfe: 1, 0x66: 1, 0x84: 1,
      0x131: 1, 0x46: (3, 1), 0x109: 1, 0x23: 2, 0x108: 1, 0x130: 1, 0x99: 1}),
    # Golden Spade at 0.0147 (the original's 2.71 ticks): the roadblock falls to a torso sweep, the
    # shield generator to volleys stepping the torso down (which takes the shield dome with it),
    # and the palace, seen from the north between its wings, to an inspection off the reticle's
    # sticky pick and a second sweep; the autopilot reaches Nav Omicron and the dustoff by a route
    # east of the compound. The orders are within 1.2 s. The fights' weapons and impacts, the
    # gait transitions, NONFOOT (the lancemates' footsteps; 809 against 1030), TORSLOOP (the
    # instance leak, docs/original-bugs.md) and the lock's seek tone (the selection a volley
    # leaves decides whether a guided weapon is selected) are left out. WLK2STOP (0x14f) has 2: the
    # stop at 166.8 s finds every channel busy once the world is drawn to its 400 m (the request is
    # refused, -8), as an earlier one does at either distance. MISLTRCK (0x100) is 7 to 16 at five
    # steps from 0.0145 to 0.0149 (8); the palace volleys' MECMTNHD (0xe5) 4 to 7 and the one
    # NONPSTRT (0x104) 0 or 1 in the steps that finish, so they have 1.
    ("GOLDSCN1.BWD", "gold_playthrough.script", 0.0147,
     {8: 17.49, 33: 30.90, 9: 36.75, 3: 45.81, 5: 49.25, 4: 52.76, 6: 56.24, 41: 56.73, 2: 61.06,
      26: 61.06, 27: 61.06, 11: 69.02, 22: 169.49, 40: 182.84, 7: 198.76, 34: 198.76, 15: 198.76,
      10: (250.71, 1.5), 28: 288.67, 29: 288.67, 30: 288.67, 32: 288.67, 36: 288.67, 37: 288.67,
      1: 298.20, 14: 298.20, 12: (406.58, 1.5), 13: 414.80, 38: 414.80, 39: 414.80}, 414.80,
     {0x158: 1, 0xaa: 1, 0xf7: 3, 0x100: (15, 8), 0xce: 1, 0x12e: (3, 1), 0x14f: (8, 2), 0xd6: (337, 15),
      0xe7: 6, 0xa9: 2, 0x49: 2, 0x46: 7, 0xf6: (4, 1), 0x108: 1, 0x22: 1, 0xa6: 1, 0x13: 1, 0x50: 3,
      0xe5: (6, 1), 0x104: (1, 1), 0x155: 1, 0xe6: (3, 1), 0x78: 1, 0x41: 3, 0x54: 1, 0xa8: 1, 0xdc: 1, 0xa5: 1,
      0x12d: 1, 0x119: 1, 0x9b: 1, 0x9c: 1, 0x77: 1}),
    # Scorching Sand at 0.0147 (the original's 2.67 ticks): the autopilot crosses to Nav Gamma
    # under fire from the team-4 Jenners, the t and E rounds take the defenders and the walk
    # north and west reaches the hidden dustoff (order 33). The orders are within 0.4 s. The
    # Jenners' maneuver draws follow the RNG, which drifts from 7 s with the per-mover fire
    # attempts, so the hits taken (37 against the port's 70), the weapon impacts and the
    # original's one jump (MECJJRXX) are left out; a full pool (eight 0x32 channels) refuses a
    # gait sound on either side when those differ, so the gait transitions have one start's slack.
    # After the dustoff the 'Mech walks into the Mobile HQ, a kind-7 mesh: without frames it walks
    # on and plays ten more footsteps (MECFSMED).
    ("BROWSCN1.BWD", "brow_playthrough.script", 0.0147,
     {13: 97.65, 8: 105.08, 9: 117.88, 2: 124.31, 22: 125.36, 5: 130.26, 7: 152.25, 6: 155.46,
      17: 156.21, 23: 184.03, 18: 199.34, 24: 213.84, 1: 243.73, 25: 243.73, 26: 243.73, 28: 243.73,
      10: 255.67, 3: 262.48, 33: 265.56, 29: 265.66, 30: 265.66, 31: 265.66, 32: 265.66}, 265.66,
     {0x65: 1, 0xf7: 3, 0x100: 22, 0xe5: 3, 0xce: 1, 0x12e: 2, 0xd6: (207, 10), 0x148: 4, 0x103: (677, 10),
      0x41: 4, 0x50: 2, 0x16c: 3, 0x8f: 1, 0xe7: 2, 0x11a: (3, 1), 0x14f: (5, 1), 0x54: 2, 0x46: 5,
      0xf6: 2, 0x49: 4, 0x47: 2, 0x62: 1, 0x78: 1, 0x63: 1, 0x64: 1, 0x8b: 1, 0x61: 1, 0x84: 1, 0x77: 1}),
]


# Missions that need the per-frame state (Debug runs, --no-render, skip them):
# - Blade Splint's walk through Zoetermeer: without the per-frame representations the
#   autopilot meets Nav Beta 1.4 s late and the script's stop comes before it.
# - Pyre Light's chemical plant and Silent Thunder's arrays (tests/falcon_playthrough_test.py)
#   are kind-7 meshes, which collide only once a draw has made a level current with world
#   positions (0x1000df20, FUN_10029b30), so without frames the volleys pass through them;
#   on Mirror Cage the 'Mech walks through the kind-7 object it brushes beside Nav Zeta.
# - Plum Wine's and Bronze Anvil's convoy vehicles are kind-7 meshes too: undrawn, the volleys
#   pass through them.
# - Velvet Hammer's hover limousine drives through a city with 14 kind-7 meshes. Since a
#   powered-down mover keeps its rudder (0x1001aeb1), it reaches marogl02 (team 5 order 13) at
#   105.4 s without frames against 103.4 s with them, and the kill rounds then each take the
#   next enemy (order 2 1.9 s late).
# - Burning Chrome's array rubble (the 4-point SAA* GTs) is kind 7 too: undrawn, the sweeps pass
#   through it, so its kills and the weapon and impact sounds change (the orders do not).
# - Silver Staff's Chemical Plant buildings and Aquiline Fire's Dropship wreck are kind 7:
#   undrawn, they are never hit (nor picked by the reticle for the inspection).
# - Cold Crescent's Terraformer pyramid, boom, vents and gate frame are kind 7, and its route
#   relies on them (the boom stands in the core's line of fire until the volleys bring it down).
# - Golden Spade's palace fence and the temples beside its routes are kind 7: its pitch sweeps
#   and the autopilot's obstacle walk depend on them.
NEEDS_FRAMES = {"TEALSCN1.BWD", "YELLSCN1.BWD", "PINKSCN1.BWD", "RED_SCN1.BWD", "PLUMSCN1.BWD",
                "BRONSCN1.BWD", "MAROSCN1.BWD", "GREYSCN1.BWD", "SILVSCN1.BWD", "AQUASCN1.BWD",
                "CYANSCN1.BWD", "GOLDSCN1.BWD"}


def run(executable, project, directory, render, world, script, step, orders, success, sounds=None):
    """`sounds`, when given, maps a sound id to the sample starts the original's MW2_CIF_SOUND log
    holds over the run (an int, or (count, tolerance)); the port's --audio-wav telemetry must
    match (tools/compare/compare_sound.py lines the two up start by start)."""
    if not render and world in NEEDS_FRAMES:
        return f"{world} {script}: skipped without frames"
    out_dir = Path(directory) / world
    out_dir.mkdir()
    env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
    end = success[0] if isinstance(success, tuple) else success
    command = [executable, "play", project, world, "NVA00STD.MEK", "--keep-userstar",
               "--ticks", str(int((end + 40) / step)), "--step", str(step),
               "--input-script", str(COMPARE / script), "--screenshot", str(out_dir / "shot.bmp"),
               "--mission-results", str(out_dir / "mw2msn.cfg"), "--mission-stats", str(out_dir / "mw2car.cfg")]
    if render:
        # --shot-dir renders every update, as comparison runs do: frame-driven state
        # (representations, displays) feeds back into the simulation. One shot, at 0.
        command += ["--shot-dir", str(out_dir), "--shot-interval", "100000"]
    if sounds:
        command += ["--audio-wav", str(out_dir / "audio.wav")]
    out = subprocess.run(command, check=True, env=env, timeout=3000, capture_output=True, text=True).stdout
    match = re.search(r"exit at tick (\d+) \(mission over\) (\w+)", out)
    assert match and match.group(2) == "success", f"{world}: no successful exit\n{out[-3000:]}"
    done = {int(order): int(tick) * step for tick, order in
            re.findall(r"^tick (\d+): team 0 order succeeded order (\d+)$", out, re.M)}
    won = re.search(r"^tick (\d+): team 0 mission succeeded$", out, re.M)
    assert won, f"{world}: no team 0 success"
    for order, expected in orders.items():
        seconds, tolerance = expected if isinstance(expected, tuple) else (expected, TOLERANCE)
        assert order in done, f"{world}: order {order} never succeeded"
        assert abs(done[order] - seconds) <= tolerance, f"{world}: order {order} at {done[order]} s, original {seconds} s"
    won_at = int(won.group(1)) * step
    success, success_tolerance = success if isinstance(success, tuple) else (success, TOLERANCE)
    assert abs(won_at - success) <= success_tolerance, f"{world}: success at {won_at:.2f} s, original {success} s"
    data = (out_dir / "mw2msn.cfg").read_bytes()
    assert len(data) == 0x9d4 and data[:4] == b"MW2M", f"{world}: bad mw2msn.cfg"
    assert struct.unpack_from("<i", data, 16)[0] == 2, f"{world}: mw2msn.cfg result is not success"
    line = f"{world} {script}: success at {won_at:.2f} s, {len(orders)} order times within {TOLERANCE} s"
    if sounds:
        started = {}
        for sound in re.findall(r"^tick \d+: channel \d+ sound 0x([0-9a-f]+) ", out, re.M):
            started[int(sound, 16)] = started.get(int(sound, 16), 0) + 1
        for sound, expected in sounds.items():
            count, tolerance = expected if isinstance(expected, tuple) else (expected, 0)
            got = started.get(sound, 0)
            assert abs(got - count) <= tolerance, f"{world}: sound 0x{sound:x} started {got} times, original {count}"
        line += f", {len(sounds)} sound counts"
    return line


def main():
    # --no-render (Debug builds) skips the per-update frames; the orders still land within
    # the tolerance (Pyre Light succeeds at 281.75 s instead of 281.70 s) except in
    # NEEDS_FRAMES.
    executable, project = (str(Path(arg).resolve()) for arg in sys.argv[1:3])
    render = "--no-render" not in sys.argv[3:]
    with tempfile.TemporaryDirectory(prefix="mech2-cheats-") as directory:
        with ThreadPoolExecutor(len(RUNS)) as pool:
            for line in pool.map(lambda r: run(executable, project, directory, render, *r), RUNS):
                print(line)
    print("cheat playthrough test passed")


if __name__ == "__main__":
    main()
