#!/usr/bin/env python3
"""Asset-gated `mech2 sim-main` hand-over: which 'Mech the player flies.

MECH2.EXE hands SimMain only the command line at mw2prm.cfg +0x118; the shell's stars reach
the mission through the files it writes (userstar.bwd, en01..05star.bwd). SimMain loads the
player from the mission's first non-AI GPS record, so:
  - a campaign mission includes userstar.bwd and flies the shell's choice;
  - a user variant (a non-"std" name, written as MEK -2) is the shell's choice as well;
  - a trial or training course carries its own star and flies that 'Mech, whatever the shell
    star holds.
The training check also drives the 'Mech: the original's Firemoth trainer reaches 16.48 world
units a tick (2984 units a second) at full throttle on the course (shim probe, object +0x2c),
and the port must match.
The instructor check leaves the course idle. The original's RNG trace (shim MW2_CIF_RNG) draws
power-up jitter 38 for the player, RNG(10) for its MECTURX2 (FUN_10031890), jitter 242 for the
instructor's Mad Dog and RNG(10) for its sound, so the Mad Dog comes online at tick 1329 (7.34 s),
turns toward the player and stops without firing. Before the sound draws were taken without an
attached sound runtime the Mad Dog took jitter 117, came online at 6.6 s and fired at the gantry.
"""
import math
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile

# Original probe on TNJ1SCN1 (frm00trn): object +0x2c = 0x4183de2f = 16.4834 units a tick at full
# throttle, and the tick clock runs 1193180 / 6556 = 181.998 ticks a real second (FUN_10008740's
# Miles timer). Telemetry positions are whole units over 2 s windows, so the port is held to 0.2%.
FULL_THROTTLE_UNITS_PER_SECOND = 16.4834 * 1193180 / 6556


def shell_params(command_line, mek):
    """A mw2prm.cfg (0x218 bytes) with one player-star member and no enemy star."""
    data = bytearray(0x218)
    struct.pack_into("<i", data, 0x000, 0x414)            # message to resume
    struct.pack_into("<iiiii", data, 0x010, 0, 0, 3, 1, 100)  # star 0: slots 3, count 1
    struct.pack_into("<i", data, 0x024, 12)               # member 0 chassis index (>= 0)
    data[0x028:0x028 + len(mek)] = mek.encode()           # member 0 MEK name
    data[0x038:0x038 + 6] = b"Tester"                     # member 0 pilot
    data[0x118:0x118 + len(command_line)] = command_line.encode()
    return bytes(data)


def sim_main(executable, project, directory, name, command_line, mek, *options, timeout=600):
    params = Path(directory) / f"{name}.cfg"
    params.write_bytes(shell_params(command_line, mek))
    env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
    result = subprocess.run([executable, "sim-main", project, str(params),
                             "--screenshot", str(Path(directory) / f"{name}.bmp"), *options],
                            env=env, timeout=timeout, capture_output=True, text=True)
    assert result.returncode == 0, f"{name}: sim-main failed\n{result.stdout}\n{result.stderr}"
    return result.stdout


def loaded_mech(out, name):
    handed = re.findall(r"^sim-main: player (\S+)$", out, re.M)
    loaded = re.findall(r"^player mech: (\S+)$", out, re.M)
    assert len(handed) == 1 and len(loaded) == 1, f"{name}: no hand-over report\n{out}"
    assert handed[0].upper() == loaded[0].upper(), f"{name}: handed {handed[0]}, loaded {loaded[0]}"
    return loaded[0].upper()


def check_choices(executable, project, directory):
    cases = [
        # (name, command line, shell star member, expected player 'Mech, why)
        ("training", "tnj1SCN1 -b=ljftrai", "tbr00std", "FRM00TRN.MEK", "TNW1USS1.BWD's own trainer"),
        ("campaign", "yellscn1 -b=xxxxxxxx.xxx", "nva00std", "NVA00STD.MEK", "userstar.bwd: the shell's choice"),
        ("campaign-other", "yellscn1 -b=xxxxxxxx.xxx", "tbr00std", "TBR00STD.MEK", "userstar.bwd: the shell's choice"),
        ("campaign-variant", "yellscn1 -b=xxxxxxxx.xxx", "frm00trn", "FRM00TRN.MEK", "userstar.bwd MEK -2: kept"),
        ("trial", "amy_scn1 -b=xxxxxxxx.xxx", "tbr00std", "MDG00STD.MEK", "AMY_STAR.BWD's own Mad Dog"),
    ]
    for name, command_line, mek, expected, why in cases:
        got = loaded_mech(sim_main(executable, project, directory, name, command_line, mek, "--ticks", "1"), name)
        assert got == expected, f"{name}: flew {got}, expected {expected} ({why})"
        print(f"{name}: {got} ({why})")


def check_kept_userstar(executable, project, directory):
    # --keep-userstar: the disc's USERSTAR.BWD stands, as on a command-line launch. SimMain loads
    # the player from its record as every mover (FUN_1003bb70): the MEK by the id at +0 (76,
    # TBR00STD) and the model by +2 (NOVA.BWD), though the record's names say nova/nva00std.
    # The original's probe on MAROSCN1 shows the Timber Wolf's ten weapon records and the Nova's
    # 675 clearance.
    env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
    out = subprocess.run([executable, "play", project, "MAROSCN1.BWD", "NVA00STD.MEK", "--keep-userstar",
                          "--ticks", "1", "--screenshot", str(Path(directory) / "kept.bmp")],
                         env=env, timeout=600, capture_output=True, text=True, check=True).stdout
    assert re.search(r"^player mech: TBR00STD\.MEK$", out, re.M), f"the record's MEK 76 was not loaded\n{out}"
    assert re.search(r"^play: player model NOVA\.BWD$", out, re.M), f"the record's model was not loaded\n{out}"
    print("kept userstar: TBR00STD.MEK on NOVA.BWD (the record's MEK id and model)")


def check_direct_play(executable, project, directory):
    # Without a shell parameter file `play` keeps the named chassis (the scripted harness relies
    # on it) and has no hand-over to report.
    env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
    out = subprocess.run([executable, "play", project, "AMY_SCN1.BWD", "TBR00STD.MEK", "--ticks", "1",
                          "--screenshot", str(Path(directory) / "direct.bmp")],
                         env=env, timeout=600, capture_output=True, text=True, check=True).stdout
    assert "sim-main: player" not in out, "direct play reported a hand-over"
    assert re.search(r"^player mech: TBR00STD\.MEK$", out, re.M), f"direct play changed the chassis\n{out}"
    print("direct play: TBR00STD.MEK (the named chassis)")


def check_training_speed(executable, project, directory):
    script = Path(directory) / "throttle.script"
    script.write_text("10.0 tap 0\n")  # THROTTLE_FULL once the reactor is online (about 7 s).
    shots = Path(directory) / "speed"
    shots.mkdir()
    out = sim_main(executable, project, directory, "speed", "tnj1SCN1 -b=ljftrai", "tbr00std",
                   "--ticks", "601", "--input-script", str(script), "--shot-dir", str(shots),
                   "--shot-interval", "2")
    assert loaded_mech(out, "speed") == "FRM00TRN.MEK"
    rows = [(float(t), float(x), float(z)) for t, x, z in
            re.findall(r"^telemetry t=([0-9.]+) pos=\((-?\d+),-?\d+,(-?\d+)\)", out, re.M)]
    speeds = [math.hypot(b[1] - a[1], b[2] - a[2]) / (b[0] - a[0])
              for a, b in zip(rows, rows[1:]) if a[0] >= 20.0]
    assert len(speeds) >= 4, f"too few telemetry samples: {rows}"
    for speed in speeds:
        assert abs(speed - FULL_THROTTLE_UNITS_PER_SECOND) < FULL_THROTTLE_UNITS_PER_SECOND * 0.002, \
            f"full-throttle speed {speed:.0f} units/s, the original reaches {FULL_THROTTLE_UNITS_PER_SECOND:.0f}"
    print(f"training full throttle: {min(speeds):.0f}..{max(speeds):.0f} units/s "
          f"(original {FULL_THROTTLE_UNITS_PER_SECOND:.0f})")


def check_training_instructor(executable, project, directory):
    script = Path(directory) / "idle.script"
    script.write_text("# idle\n")
    shots = Path(directory) / "instructor"
    shots.mkdir()
    out = sim_main(executable, project, directory, "instructor", "tnj1SCN1 -b=ljftrai", "tbr00std",
                   "--ticks", "240", "--input-script", str(script), "--shot-dir", str(shots),
                   "--shot-interval", "0.25")
    rows = re.findall(r"^movers t=([0-9.]+) .*? rng=(\d+) .*?\|2:t\S+ k\S+ f\S+ s(-?\d+) \S+ \S+ pw(-?\d+) ht(-?\d+)",
                      out, re.M)
    assert len(rows) >= 40, f"too few mover samples\n{out[-2000:]}"
    # The original's cursor after its second frame: both power-ups and both MECTURX2 draws.
    assert rows[0][1] == "4", f"RNG cursor {rows[0][1]} after the first update, the original's is 4"
    online = next((float(t) for t, _, _, power, _ in rows if power == "2"), None)
    assert online is not None and 7.34 <= online <= 7.34 + 0.25 + 0.05, \
        f"the Mad Dog came online at {online} s, the original at 7.34 s (tick 1329)"
    heat = max(int(h) for *_, h in rows)
    assert heat == 0, f"the Mad Dog built heat {heat}: it fired, the original never does"
    print(f"training instructor: online at {online:.2f} s (original 7.34 s), no shot in 12 s")


def main():
    executable, project = map(lambda arg: str(Path(arg).resolve()), sys.argv[1:])
    with tempfile.TemporaryDirectory(prefix="mech2-handover-") as directory:
        check_choices(executable, project, directory)
        check_direct_play(executable, project, directory)
        check_kept_userstar(executable, project, directory)
        check_training_speed(executable, project, directory)
        check_training_instructor(executable, project, directory)
    print("sim-main hand-over test passed")


if __name__ == "__main__":
    main()
