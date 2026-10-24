#!/usr/bin/env python3
"""Asset-gated interactive `mech2 play` loop: the game clock keeps pace with the wall clock.

SimMain steps by the elapsed ticks its clock reports (DAT_1017ef9c), so game time follows real
time however long a frame takes to draw. The loop used to step a fixed 1/30 s per pass and then
sleep 33 ms, which lost every millisecond of rendering and ran the game in slow motion.

`--run-seconds S` leaves the interactive loop after S seconds and prints
  realtime: wall=W game_ticks=G passes=P clamped=C lost=L busy=B
where W is the wall-clock time from the loop's start to its last pass, G the ticks the
simulation stepped by then (the Miles timer's 1193180 / 6556 = 181.998 a second, FUN_10008740), L the time the 0.5 s per-pass clamp dropped and B the passes' own
time without the pacing sleep. Real-time stepping means G == floor((W - L) * 181.998) up to the
step's fractional carry.
`--frame-stall-ms N` sleeps N ms after each frame, standing in for a slow renderer.
"""
import os
from pathlib import Path
import re
import subprocess
import sys
import time

TICKS_PER_SECOND = 1193180 / 6556
MAX_PASS_SECONDS = 0.5


def run(executable, project, seconds, stall_ms=0):
    env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
    command = [executable, "play", project, "AMY_SCN1.BWD", "MDG00STD.MEK", "--run-seconds", str(seconds)]
    if stall_ms:
        command += ["--frame-stall-ms", str(stall_ms)]
    start = time.monotonic()
    result = subprocess.run(command, env=env, timeout=300, capture_output=True, text=True)
    elapsed = time.monotonic() - start
    assert result.returncode == 0, f"interactive run failed\n{result.stdout}\n{result.stderr}"
    match = re.search(r"^realtime: wall=([0-9.]+) game_ticks=(\d+) passes=(\d+) clamped=(\d+) lost=([0-9.]+) "
                      r"busy=([0-9.]+)$", result.stdout, re.M)
    assert match, f"no realtime report\n{result.stdout}"
    wall, ticks, passes, clamped, lost, busy = (float(match[1]), int(match[2]), int(match[3]),
                                                int(match[4]), float(match[5]), float(match[6]))
    # The passes' own time fits in the loop (wall ends where the last pass starts), and a stall
    # is part of it.
    assert busy <= wall + stall_ms / 1000.0 + MAX_PASS_SECONDS, f"busy {busy:.3f} s exceeds the loop's {wall:.3f} s"
    assert busy >= (passes - 1) * stall_ms / 1000.0, f"busy {busy:.3f} s misses the {stall_ms} ms stalls"
    # The report's own clock against an outside one: the loop cannot have run longer than the
    # process, nor much shorter than asked (it leaves on the first pass past S).
    assert wall <= elapsed, f"loop wall {wall:.3f} s exceeds the process's {elapsed:.3f} s"
    assert wall >= seconds - MAX_PASS_SECONDS - stall_ms / 1000.0 - 0.2, f"loop ran only {wall:.3f} s of {seconds}"
    return wall, ticks, passes, clamped, lost


def expect_real_time(wall, ticks, lost, label):
    expected = (wall - lost) * TICKS_PER_SECOND
    # The step carries the fractional tick, so the count trails the exact value by under one.
    assert expected - 1.5 <= ticks <= expected + 0.5, \
        f"{label}: {ticks} game ticks in {wall:.3f} s ({lost:.3f} s clamped), expected {expected:.1f}"


def main():
    executable, project = map(lambda arg: str(Path(arg).resolve()), sys.argv[1:])

    # The invariant in every run: the game steps exactly the wall-clock time the clamp kept.
    # Clamping itself depends on the machine (a Debug frame on a saturated host can pass
    # 0.5 s), so the runs below only bound how much of the time it may take.

    # A free-running loop: game time equals wall time, and the pacing never exceeds 60 passes
    # a second (it only sleeps what is left of the 1/60 s budget).
    wall, ticks, passes, clamped, lost = run(executable, project, 4.0)
    expect_real_time(wall, ticks, lost, "free-running")
    assert lost <= 0.1 * wall, f"free-running: {lost:.3f} s of {wall:.3f} s clamped; frames are too slow to judge"
    assert passes <= 60 * wall + 2, f"{passes} passes in {wall:.2f} s: the 1/60 s pacing is not applied"
    print(f"free-running: {ticks} ticks in {wall:.3f} s ({ticks / wall:.1f}/s), {passes} passes, {clamped} clamped")

    # A slow renderer (80 ms more per frame): the game still keeps real time. The old loop gave
    # 1/30 s of game time per pass here, under a third of real time.
    wall, ticks, passes, clamped, lost = run(executable, project, 4.0, stall_ms=80)
    expect_real_time(wall, ticks, lost, "80 ms stall")
    assert lost <= 0.25 * wall, f"80 ms stall: {lost:.3f} s of {wall:.3f} s clamped; frames are too slow to judge"
    assert passes <= wall / 0.08 + 1, f"{passes} passes in {wall:.2f} s: the stall was not applied"
    old_loop_ticks = passes * TICKS_PER_SECOND / 30
    assert ticks > 1.5 * old_loop_ticks, "no faster than the fixed 1/30 s step"
    print(f"80 ms stall: {ticks} ticks in {wall:.3f} s ({ticks / wall:.1f}/s), {passes} passes, {clamped} clamped; "
          f"a fixed 1/30 s step would have given {old_loop_ticks:.0f}")

    # A pass longer than the clamp: each one advances only 0.5 s and the rest is reported lost.
    wall, ticks, passes, clamped, lost = run(executable, project, 4.0, stall_ms=700)
    assert clamped >= 1 and lost > 0.0, "a 700 ms stall was not clamped"
    expect_real_time(wall, ticks, lost, "700 ms stall")
    assert ticks <= (passes - 1) * MAX_PASS_SECONDS * TICKS_PER_SECOND + 1, "a pass advanced past the clamp"
    print(f"700 ms stall: {ticks} ticks in {wall:.3f} s, {clamped} of {passes} passes clamped, {lost:.3f} s lost")

    print("interactive clock test passed")


if __name__ == "__main__":
    main()
