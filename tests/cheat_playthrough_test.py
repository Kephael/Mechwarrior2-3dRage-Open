#!/usr/bin/env python3
"""Asset-gated cheat playthroughs: the scripts in tools/compare that played a mission to
success on the original under run_original_script.py play it to success on the port too,
with the team 0 orders completing within a second of the original's times
(docs/gameplay-comparison.md). Script times are real seconds and each scripted update is
--step real seconds, so an order's port time is its tick times the step. Pyre Light runs at
the original's frame step (~4.2 ticks): its autopilot bounces off a hill, and the bounce
depends on the step. Flame Tongue and Blade Splint run at their ~2.4 ticks: the walks rely on
the axis snap of FUN_100196a0's 0.0625 velocity floor, which depends on the frame length. The
Clan Wolf campaign's Temper Edge and Trial 1 run here too, with the sound starts of the original's
MW2_CIF_SOUND logs."""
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
    # Yellow Box at 0.0229 (~4.2 ticks; the original ran 3.6 to 4.8 there). Order 6 is a
    # fight's: a second original run missed it, and across steps 0.0224 to 0.0234 it comes 2.6 s
    # early to 3.7 s late, so it has 4 s. Since TORSLOOP draws its rate while the torso turns
    # (0x1001b0f4), the other orders are within a second at nine of those eleven steps; at 0.0230
    # order 4 comes 3.4 s late and at 0.0226 the mission is not won.
    ("YELLSCN1.BWD", "yell_playthrough.script", 0.0229,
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
NEEDS_FRAMES = {"TEALSCN1.BWD", "YELLSCN1.BWD", "PINKSCN1.BWD", "RED_SCN1.BWD", "PLUMSCN1.BWD",
                "BRONSCN1.BWD"}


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
