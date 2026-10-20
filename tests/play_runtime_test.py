#!/usr/bin/env python3
"""Asset-gated headless `mech2 play` runtime: native mix and INPUT.MAP poller (milestone 7)."""
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile


def play(executable, project, directory, name, *options):
    env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
    shot = Path(directory) / f"{name}.bmp"
    result = subprocess.run([executable, "play", project, "AMY_SCN1.BWD", "TBR00STD.MEK",
                             "--screenshot", str(shot), *options],
                            check=True, env=env, timeout=60, capture_output=True, text=True)
    return result.stdout, shot.read_bytes()


def check_audio(executable, project, directory):
    wav = Path(directory) / "mix.wav"
    out, _ = play(executable, project, directory, "audio", "--ticks", "200", "--audio-wav", str(wav))
    data = wav.read_bytes()
    assert data[:4] == b"RIFF" and data[8:16] == b"WAVEfmt ", "not a WAV file"
    fmt, channels, rate, _, _, bits = struct.unpack_from("<HHIIHH", data, 20)
    assert (fmt, channels, rate, bits) == (1, 2, 11025, 8), "not the WAIL32 waveOut format"
    frames = struct.unpack_from("<I", data, 40)[0] // 2
    assert frames == 200 * 11025 // 20, f"expected 0.05 s per tick, got {frames} frames"
    pcm = data[44:]
    assert sum(1 for b in pcm if b != 128) > len(pcm) // 20, "the play loop mix is silent"
    names = set(re.findall(r"channel \d+ sound 0x[0-9a-f]+ (\w+)", out))
    # Gait transition, the opening --fire pulse and footsteps (TABL:11 names).
    for expected in ("STOP2WLK", "MECBLASR", "MECFSMED"):
        assert expected in names, f"{expected} never played: {sorted(names)}"


def check_input(executable, project, directory):
    # An unbound control selects the native poller with neutral input; Period is torso_pan_plus.
    _, still = play(executable, project, directory, "still", "--ticks", "40", "--hold", "Y")
    _, panned = play(executable, project, directory, "panned", "--ticks", "40", "--hold", "Period")
    assert still != panned, "holding torso_pan_plus did not change the view"
    try:
        play(executable, project, directory, "bad", "--ticks", "1", "--hold", "NoSuchKey")
    except subprocess.CalledProcessError:
        return
    raise AssertionError("an unknown keyboard control was accepted")


def check_exit(executable, project, directory):
    # A stationary player is destroyed by the first star; FUN_100360a0's single-player
    # path then exits 0x71c native ticks (about 10 s) later and the run stops early.
    out, _ = play(executable, project, directory, "death", "--ticks", "3000", "--hold", "Y")
    match = re.search(r"exit at tick (\d+)", out)
    assert match, "the single-player death exit never fired"
    assert "(mission over)" not in out, "a death exit is not a mission result"
    assert 200 < int(match.group(1)) < 3000, f"unexpected exit tick {match.group(1)}"


def main():
    executable, project = map(lambda arg: str(Path(arg).resolve()), sys.argv[1:])
    with tempfile.TemporaryDirectory(prefix="mech2-runtime-") as directory:
        check_audio(executable, project, directory)
        check_input(executable, project, directory)
        check_exit(executable, project, directory)
    print("play runtime test passed")


if __name__ == "__main__":
    main()
