#!/usr/bin/env python3
"""Asset-gated scripted playthroughs: `mech2 play --ai-pilot` finishes Amy and the
Proving Grounds with the mission's own success result (milestone 8).

The pilot is a test harness, not an original feature: the player's mover runs the
native AI (FUN_100121b0) and its control record drives the player's controls."""
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile

RUNS = [
    # (world, player mech, --enemy-star lance or None)
    ("AMY_SCN1.BWD", "MDG00STD.MEK", None),
    ("AMY_SCN1.BWD", "TBR00STD.MEK", None),
    # The disc's EN01..05STAR.BWD carry stale MEK ids; the shell writes the lance the
    # player picked (FUN_10001d73), which --enemy-star reproduces.
    ("PROVSCN1.BWD", "MDG00STD.MEK", "jnr00std"),
    ("PROVSCN1.BWD", "DRW00STD.MEK", "ktf00std"),
]


def run(executable, project, directory, world, mek, star):
    env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
    command = [executable, "play", project, world, mek, "--screenshot",
               str(Path(directory) / "shot.bmp"), "--ticks", "40000", "--ai-pilot",
               "--mission-results", str(Path(directory) / "mw2msn.cfg"),
               "--mission-stats", str(Path(directory) / "mw2car.cfg")]
    if star:
        command += ["--enemy-star", star]
    result = subprocess.run(command, check=True, env=env, timeout=900, capture_output=True, text=True)
    out = result.stdout
    label = f"{world} {mek} vs {star or 'mission stars'}"
    assert "player destroyed" not in out, f"{label}: the pilot was destroyed\n{out}"
    match = re.search(r"exit at tick (\d+) \(mission over\) (\w+)", out)
    assert match, f"{label}: the mission never ended\n{out}"
    assert match.group(2) == "success", f"{label}: mission {match.group(2)}\n{out}"
    assert re.search(r"team 0 mission succeeded", out), f"{label}: no team 0 success\n{out}"
    # FUN_1000b3d0's mw2msn.cfg: "MW2M", count, start, end, result 2, visible orders.
    data = (Path(directory) / "mw2msn.cfg").read_bytes()
    assert len(data) == 0x9d4 and data[:4] == b"MW2M", f"{label}: bad mw2msn.cfg"
    count, start, end, status = struct.unpack_from("<iiii", data, 4)
    assert status == 2 and 0 <= start < end, f"{label}: mw2msn.cfg result {status} {start}..{end}"
    assert count > 0, f"{label}: mw2msn.cfg has no visible orders"
    # MW2SHELL FUN_1000dd8d over both files: a successful mission earns honor.
    debrief = subprocess.run([executable, "debrief", str(Path(directory) / "mw2msn.cfg"),
                              str(Path(directory) / "mw2car.cfg")],
                             check=True, timeout=60, capture_output=True, text=True).stdout
    honor = re.search(r"^honor (-?\d+)", debrief, re.M)
    assert honor and int(honor.group(1)) >= 5000, f"{label}: debrief\n{debrief}"
    print(f"{label}: success at tick {match.group(1)}, {count} orders, {end - start} s, honor {honor.group(1)}")


def main():
    executable, project = map(lambda arg: str(Path(arg).resolve()), sys.argv[1:])
    with tempfile.TemporaryDirectory(prefix="mech2-scripted-") as directory:
        for world, mek, star in RUNS:
            run(executable, project, directory, world, mek, star)
    print("scripted mission test passed")


if __name__ == "__main__":
    main()
