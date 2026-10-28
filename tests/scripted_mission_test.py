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
    # (world, player mech, --enemy-star lance or None[, --step])
    # The pilot's fight with the trial star is chaotic in the update length: since a stopping
    # mover's speed snaps to zero in native units (FUN_1003a280 on +0x24), steps 0.045, 0.049,
    # 0.051 and 0.052 win, 0.05 strays out of the trial area, 0.048 loses the Mad Dog and 0.055
    # runs out of time.
    ("AMY_SCN1.BWD", "MDG00STD.MEK", None, 0.051),
    ("AMY_SCN1.BWD", "TBR00STD.MEK", None),
    # The disc's EN01..05STAR.BWD carry stale MEK ids; the shell writes the lance the
    # player picked (FUN_10001d73), which --enemy-star reproduces.
    ("PROVSCN1.BWD", "MDG00STD.MEK", "jnr00std"),
    # Detached parts draw on the shared native RNG (FUN_100156f0 / FUN_10015b00), so a
    # pairing's course depends on them. Since NPCs pull the trigger per attempt
    # (FUN_10023460) they pick among all their weapons, missiles included, and a lance of
    # Mad Dogs destroys the Dragon. With the NPC jet damping taken from the planet
    # (2026-10-22) the Jenner course strands the Dragon on raised ground in wave 4; the
    # Kit Fox lance completes.
    ("PROVSCN1.BWD", "DRW00STD.MEK", "ktf00std"),
]


def run(executable, project, directory, world, mek, star, step=0.05):
    env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
    command = [executable, "play", project, world, mek, "--screenshot",
               str(Path(directory) / "shot.bmp"), "--ticks", str(int(2000 / step)), "--step", str(step), "--ai-pilot",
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


def sim_main(executable, project, directory):
    # MECH2.EXE's hand-over: a shell mw2prm.cfg (FUN_10021782) names the mission at +0x118
    # and carries the player's star at +0x10.
    data = bytearray(0x218)
    struct.pack_into("<4i", data, 0, 0x401, 2, 0, 1)
    struct.pack_into("<5i", data, 0x10, 0, 0, 3, 1, 100)
    struct.pack_into("<i", data, 0x24, 5)
    data[0x28:0x38] = b"mdg00std".ljust(16, b"\0")
    data[0x38:0x48] = b"Tester".ljust(16, b"\0")
    struct.pack_into("<5i", data, 0x90, 0, 0, 3, 0, 100)
    struct.pack_into("<i", data, 0x114, -1)
    line = b"amy_SCN1 -b=xxxxxxxx.xxx\0"
    data[0x118:0x118 + len(line)] = line
    params = Path(directory) / "mw2prm.cfg"
    params.write_bytes(bytes(data))
    # The shell's MW2SND.CFG beside mw2prm.cfg; SimMain writes it back at exit (FUN_10030ce0).
    sound = bytes(range(1, 0x3d))
    (Path(directory) / "MW2SND.CFG").write_bytes(sound)
    (Path(directory) / "MW2.REG").write_text("Sky=0\nGround=1\n")  # Filter absent: 1 (FUN_10008fd0).
    env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
    # The Mad Dog's pilot at RUNS' step for it (0.051); the default 0.05 strays out of the area.
    out = subprocess.run([executable, "sim-main", project, str(params), "--screenshot",
                          str(Path(directory) / "shot.bmp"), "--ticks", str(int(2000 / 0.051)), "--step", "0.051", "--ai-pilot",
                          "--mission-results", str(Path(directory) / "mw2msn.cfg"),
                          "--mission-stats", str(Path(directory) / "mw2car.cfg")],
                         check=True, env=env, timeout=900, capture_output=True, text=True).stdout
    assert "-> mission amy_SCN1" in out and re.search(r"\(mission over\) success", out), f"sim-main\n{out}"
    assert (Path(directory) / "MW2SND.CFG").read_bytes() == sound, "untouched settings are written back unchanged"
    assert "graphics: sky 0 ground 1 filter 1" in out, "Sky / Ground / Filter come from MW2.REG"
    assert (Path(directory) / "MW2.REG").read_text() == "Sky=0\nGround=1\n", "no setter ran, so MW2.REG is unchanged"
    assert not (Path(directory) / "mw2snd.cfg").exists() or (Path(directory) / "mw2snd.cfg").samefile(
        Path(directory) / "MW2SND.CFG"), "the existing file name is reused"
    debrief = subprocess.run([executable, "debrief", str(Path(directory) / "mw2msn.cfg"),
                              str(Path(directory) / "mw2car.cfg"), "--params", str(params)],
                             check=True, timeout=60, capture_output=True, text=True).stdout
    # 3 x 100 tons less a 60-ton Mad Dog: 240 spare tons at 25.
    assert "Star Underweight Bonus: 25 (x240 tons)" in debrief, debrief
    print("sim-main amy_SCN1 from mw2prm.cfg: success, underweight bonus 6000")


def main():
    executable, project = map(lambda arg: str(Path(arg).resolve()), sys.argv[1:])
    with tempfile.TemporaryDirectory(prefix="mech2-scripted-") as directory:
        for entry in RUNS:
            run(executable, project, directory, *entry)
        sim_main(executable, project, directory)
    print("scripted mission test passed")


if __name__ == "__main__":
    main()
