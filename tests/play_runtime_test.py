#!/usr/bin/env python3
"""Asset-gated headless `mech2 play` runtime: native mix and INPUT.MAP poller (milestone 7)."""
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile


def play(executable, project, directory, name, *options, mek="TBR00STD.MEK", world="AMY_SCN1.BWD", timeout=60):
    env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
    shot = Path(directory) / f"{name}.bmp"
    result = subprocess.run([executable, "play", project, world, mek,
                             "--screenshot", str(shot), *options],
                            check=True, env=env, timeout=timeout, capture_output=True, text=True)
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
    # Effects only: the order voices (Amy's TRIAWCBS at tick 0) go through the message queue.
    # Each start line carries the WAIL32 arguments ("vol= pan= rate= pri=") after the name;
    # a voice is marked " voice" before them.
    names = re.findall(r"tick (\d+): channel \d+ sound 0x[0-9a-f]+ (\w+)(?! voice) vol=", out, re.M)
    played = {name for _, name in names}
    # The mission power-up (MECTURX2 at once, MECBSYRX when online), the gait transition
    # and footsteps (TABL:11 names). The opening --fire pulse falls in the power-up, when
    # FUN_1001a530 gates the weapons as it does the legs.
    for expected in ("MECTURX2", "MECBSYRX", "STOP2WLK", "MECFSMED"):
        assert expected in played, f"{expected} never played: {sorted(played)}"
    assert names[0] == ("0", "MECTURX2"), f"the power-up is not the first sound: {names[:3]}"
    assert "MECBLASR" not in played, "a weapon fired during the power-up"


def check_jets(executable, project, directory):
    # FUN_1001c2c0: every thrusting update plays MECJJRXX (0xdf) at the jets.
    out, _ = play(executable, project, directory, "jets", "--ticks", "200", "--jumpjets",
                  "--audio-wav", str(Path(directory) / "jets.wav"), mek="JNR01STD.MEK")
    assert "MECJJRXX" in out, "the jump jets were silent"


def check_input(executable, project, directory):
    # An unbound control selects the native poller with neutral input; Period is torso_pan_plus.
    # The torso answers only once the power-up (about 125 ticks) is over.
    _, still = play(executable, project, directory, "still", "--ticks", "200", "--hold", "Y")
    _, panned = play(executable, project, directory, "panned", "--ticks", "200", "--hold", "Period")
    assert still != panned, "holding torso_pan_plus did not change the view"
    try:
        play(executable, project, directory, "bad", "--ticks", "1", "--hold", "NoSuchKey")
    except subprocess.CalledProcessError:
        return
    raise AssertionError("an unknown keyboard control was accepted")


def check_exit(executable, project, directory):
    # SELF_DESTRUCT (CTRL+ALT+X) once the Kit Fox is powered: power state 7 for 0x16a ticks,
    # then FUN_100178f0 destroys it (0x1001a5e4, 0x1001b0cf). FUN_100360a0's single-player
    # path then exits 0x71c native ticks (about 10 s) later and the run stops early.
    script = Path(directory) / "self_destruct.script"
    script.write_text("10 down Left_Ctrl\n10 down Left_Alt\n10.2 tap X\n10.5 up Left_Alt\n10.5 up Left_Ctrl\n")
    out, _ = play(executable, project, directory, "death", "--ticks", "9000", "--input-script", str(script),
                  mek="KTF00STD.MEK")
    destroyed = re.search(r"tick (\d+): player destroyed", out)
    assert destroyed and 240 <= int(destroyed.group(1)) <= 250, "self-destruct is 0x16a ticks after the key"
    match = re.search(r"exit at tick (\d+)", out)
    assert match, "the single-player death exit never fired"
    assert "(mission over)" not in out, "a death exit is not a mission result"
    # The wreck burns: the 0x0d explosion through FUN_10043e30 at 1/256 a tick, doubled in power
    # state 4, plus the effects 3 FUN_1001c1d0 adds on RNG(100) < 0x15 draws within a few hundred
    # units, whose 566-unit model spheres (FUN_10043bc0 passes object +0x6c +0x40) take in the
    # wreck too (0x100437e6 caps how many of a type stand within 500 units of each other). Every
    # zone loses about 6 points a second, so against the Kit Fox's FUN_1003efc0 player armor (x4:
    # 32 on the side torsos) the first zone goes about 4.5 s after the death; with x1 (8) it would
    # go within about 1.5 s. Zone destruction and FUN_100104d0's debris are covered by the native
    # damage and effect tests.
    detached = [int(t) for t in re.findall(r"tick (\d+): part detached", out)]
    assert all(t > int(destroyed.group(1)) + 60 for t in detached), \
        f"a zone was destroyed within 3 s of the death (steps {detached}): the x4 player armor is missing"
    assert 200 < int(match.group(1)) < 9000, f"unexpected exit tick {match.group(1)}"


def check_quit(executable, project, directory):
    # CTRL-Q leaves a mission at any time (FUN_10036440 case 0x59, 0x10036b43), not only at the
    # "Press CTRL-Q to exit" prompts. Under the modern controls either Ctrl does, the free look's
    # Left Ctrl too. The run stops on the tap, 3.2 s in at 20 updates a second.
    for scheme, ctrl in (("classic", "Left_Ctrl"), ("modern", "Left_Ctrl"), ("modern", "Right_Ctrl")):
        script = Path(directory) / f"quit_{scheme}_{ctrl}.script"
        script.write_text(f"3.0 down {ctrl}\n3.2 tap Q\n3.5 up {ctrl}\n")
        out, _ = play(executable, project, directory, f"quit_{scheme}", "--ticks", "200", "--input-script", str(script),
                      "--controls", scheme)
        match = re.search(r"^exit at tick (\d+)(.*)$", out, re.M)
        assert match and 62 <= int(match[1]) <= 68 and not match[2], \
            f"{scheme} controls, {ctrl}+Q mid-mission: {match[0] if match else 'no exit'}"


def check_image_dump(executable, project, directory):
    # DUMP_GIF (CTRL+P, FUN_10036440 case 0x5b at 0x10036b59): FUN_1003e680 writes the frame to
    # mw2NNNN.888 in the current directory (two words, then red, green and blue bytes of 5 bits
    # shifted left by 3) and the bar says "Image saved". The original leaves the two words unset;
    # the port puts the frame's width and height there.
    work = Path(directory) / "dump"
    work.mkdir()
    script = work / "dump.script"
    script.write_text("2.0 down Left_Ctrl\n2.2 tap P\n2.5 up Left_Ctrl\n4.0 down Left_Ctrl\n4.2 tap P\n4.5 up Left_Ctrl\n")
    env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
    out = subprocess.run([str(Path(executable).resolve()), "play", str(Path(project).resolve()), "AMY_SCN1.BWD",
                          "TBR00STD.MEK", "--ticks", "120", "--input-script", str(script), "--controls", "classic",
                          "--shot-dir", str(work / "shots"), "--shot-interval", "1000",
                          "--screenshot", str(work / "final.bmp")],
                         check=True, env=env, cwd=work, timeout=120, capture_output=True, text=True).stdout
    assert len(re.findall(r"^image dump mw2000[01]\.888$", out, re.M)) == 2, "two image dumps were not reported"
    for name in ("mw20000.888", "mw20001.888"):
        data = (work / name).read_bytes()
        width, height = struct.unpack_from("<HH", data)
        assert (width, height) == (640, 480) and len(data) == 4 + width * height * 3, f"{name}: bad size"
        assert all(byte & 7 == 0 for byte in data[4:]), f"{name}: a channel has more than 5 bits"
        assert any(data[4:]), f"{name}: a black frame"
    assert not (work / "mw20002.888").exists(), "a third dump was written"


def check_view_distance(executable, project, directory):
    # FUN_1003bb70's VIEW case (0x1003bd10) gives the camera each world's far distance: Rust
    # Heart draws 350 m, the Trial of Position 2 km, the training grounds the initial 1.5 km.
    for world, far in (("WHITSCN1.BWD", 35000), ("AMY_SCN1.BWD", 200000), ("tnw1SCN1.BWD", 150000)):
        out, _ = play(executable, project, directory, f"view_{far}", "--ticks", "1", world=world)
        assert f"view distance {far}\n" in out, f"{world}: not drawn to {far}"


def check_trainer(executable, project, directory):
    # tnw1SCN1's order 8 (trn1_01S) succeeds at once: keating\TRN1_01S.SFL plays as a voice
    # (FUN_1000a590 / FUN_10008ec0), so the message queue still has its voice port.
    env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
    shot = Path(directory) / "trainer.bmp"
    out = subprocess.run([executable, "play", project, "tnw1SCN1.BWD", "TBR00STD.MEK", "--ticks", "100",
                          "--screenshot", str(shot), "--audio-wav", str(Path(directory) / "trainer.wav")],
                         check=True, env=env, timeout=60, capture_output=True, text=True).stdout
    assert re.search(r"sound 0x10000 .* voice", out), "the trainer's first line did not play"


def check_modern_controls(executable, project, directory):
    # ModernControls (a port extension) through the headless script: W / S as one lever that
    # stops at zero before reversing, X, the keypad presets, A / D, the mouse on the torso and,
    # past the twist limit, on the legs, the free look, the wheel and auto-repeating fire. The
    # 'Mech powers up for about 6.5 s first. "modern t=..." reports the effect every 0.5 s.
    script = Path(directory) / "modern.script"
    script.write_text("7.0 down W\n9.0 up W\n9.0 down D\n10.0 up D\n10.0 down MouseLeft\n11.0 up MouseLeft\n"
                      "11.0 down S\n13.0 up S\n13.2 down S\n13.5 up S\n14.0 tap X\n14.5 tap Keypad7\n"
                      "15.0 down Left_Ctrl\n15.1 move 200 0\n15.7 up Left_Ctrl\n16.0 move 0 -100\n16.2 move 2000 0\n"
                      "16.5 wheel 2\n")
    out, _ = play(executable, project, directory, "modern", "--ticks", "360", "--input-script", str(script),
                  "--controls", "modern")
    report = {}
    for line in re.findall(r"^modern (.*)$", out, re.M):
        fields = dict(field.split("=", 1) for field in line.split())
        report[float(fields["t"])] = fields
    at = lambda t, name: report[t][name]
    num = lambda t, name: float(at(t, name))
    assert at(6.0, "throttle") == "0.000" and at(6.0, "groups") == "1111121332", \
        "the power-up holds the throttle; the groups go by weapon kind (energy 1, ballistic 2, missile 3)"
    assert num(9.0, "throttle") == 1.0, "W raises the lever to full"
    assert num(10.0, "heading") != 315.0, "D turns the legs"
    assert int(at(11.0, "shots")) > 3, "the held left button fires group 1 again as it recycles"
    assert at(13.0, "throttle") == "0.000" and at(13.0, "reverse") == "0", "S stops at zero"
    assert at(13.5, "reverse") == "1" and 0.1 < num(13.5, "throttle") < 0.35, "pressed again it reverses"
    assert at(14.0, "throttle") == "0.000", "X stops"
    assert num(14.5, "throttle") == 0.699, "Keypad7 is 70% (the record's 1/1024 steps)"
    assert at(15.5, "look") == "10.00,0.00" and at(15.5, "pan") == "0.00", "Left Ctrl's free look turns the head"
    assert at(16.0, "look") == "0.00,0.00", "and looks ahead again when released"
    assert num(16.0, "tilt") == 5.0, "the mouse pitches the torso up"
    assert num(16.5, "pan") == 90.0 and num(17.5, "heading") != num(16.5, "heading"), \
        "past the twist limit the mouse turns the legs"
    assert num(17.0, "zoom") == 2.0, "two wheel notches double the zoom"
    bad = Path(directory) / "mouse.script"
    bad.write_text("1 move 10 0\n")
    try:
        play(executable, project, directory, "bad_mouse", "--ticks", "1", "--input-script", str(bad))
    except subprocess.CalledProcessError:
        return
    raise AssertionError("a mouse line was accepted without --controls modern")


def check_autopilot(executable, project, directory):
    # FUN_1001a530 / FUN_10016010: TOGGLE_AUTOPILOT steers along the player's navs and the
    # first arrival (about tick 770) plays sound 0xe7.
    out, _ = play(executable, project, directory, "autopilot", "--ticks", "800", "--command", "TOGGLE_AUTOPILOT",
                  "--hold", "Equal", "--audio-wav", str(Path(directory) / "autopilot.wav"),
                  world="TNW3SCN1.BWD", timeout=300)
    assert "tick 0: autopilot on" in out, f"the autopilot never engaged\n{out[:2000]}"
    assert re.search(r"sound 0xe7 ", out), "the autopilot never reached a nav"


def check_launch(executable, project, directory):
    # FUN_10007d10: LAUNCH\SUPANM6.SHP (no -B=) or the briefing's picture, 640 x 480.
    shots = {}
    for picture in ("", "liabjar"):
        path = Path(directory) / f"launch-{picture or 'default'}.bmp"
        extra = ("--launch-picture", picture) if picture else ()
        play(executable, project, directory, "launch", "--ticks", "1", "--launch-screenshot", str(path), *extra)
        data = path.read_bytes()
        width, height = struct.unpack_from("<ii", data, 18)
        assert (width, abs(height)) == (640, 480), (width, height)
        pixels = data[struct.unpack_from("<I", data, 10)[0]:]
        lit = sum(1 for i in range(0, len(pixels) - 2, 3) if pixels[i] or pixels[i + 1] or pixels[i + 2])
        assert lit > 640 * 480 // 2, f"{picture}: mostly black loading screen ({lit} lit pixels)"
        shots[picture] = pixels
    assert shots[""] != shots["liabjar"], "the briefing picture replaces SUPANM6"
    print("loading screen: SUPANM6 and LIABJAR6 pictures")


def main():
    executable, project = map(lambda arg: str(Path(arg).resolve()), sys.argv[1:])
    with tempfile.TemporaryDirectory(prefix="mech2-runtime-") as directory:
        check_audio(executable, project, directory)
        check_jets(executable, project, directory)
        check_input(executable, project, directory)
        check_modern_controls(executable, project, directory)
        check_autopilot(executable, project, directory)
        check_exit(executable, project, directory)
        check_quit(executable, project, directory)
        check_image_dump(executable, project, directory)
        check_view_distance(executable, project, directory)
        check_trainer(executable, project, directory)
        check_launch(executable, project, directory)
    print("play runtime test passed")


if __name__ == "__main__":
    main()
