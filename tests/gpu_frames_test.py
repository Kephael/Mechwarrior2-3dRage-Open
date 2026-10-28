#!/usr/bin/env python3
"""Asset-gated mission frames: Vulkan against the software rasteriser.

Each mission runs headless twice with the same input script, once drawn by the software
rasteriser (the reference) and once by the Vulkan renderer (`--renderer vulkan`, each frame
read back for the screenshot). The frames must be the same: the shaders reproduce the software
rasteriser per pixel. Only alpha blending (the canopy glass, alpha 210) may differ, and only
upwards by one level: the blend unit rounds where the software truncates, and rounding never
lands below truncation. A shading or sampling error would show either sign.

Real missions reach states the synthetic scenes in vulkan_renderer_test do not: hundreds of
textures, thousands of triangles a frame, the map view, weapon effects and wrecks. The first
AMY_SCN1 frame lost the device once its vertex buffer grew (a stale storage-buffer
descriptor). Besides scripted runs, the scripted mission suite's AI-pilot playthroughs
(scripted_mission_test.RUNS: Amy and the Proving Grounds, for up to 600 s each) run both
ways, with a frame every 10 s.

Drawing must not touch the simulation: each run's output (telemetry, mission end) must be the
same with either renderer.

Exits 77 (skipped) when this build or machine has no usable Vulkan device.
"""
import concurrent.futures
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

from scripted_mission_test import RUNS as PILOT_RUNS

SKIP = 77
SOURCE = Path(__file__).resolve().parent.parent

MISSIONS = [
    # (name, arguments, input script)
    ("combat", ["AMY_SCN1.BWD", "MDG00STD.MEK", "--ticks", "900", "--shot-interval", "3"],
     (SOURCE / "tools/compare/amy_death.script").read_text()),
    # The map view (F3) in and out, over the cockpit frame.
    ("map", ["AMY_SCN1.BWD", "MDG00STD.MEK", "--ticks", "400", "--shot-interval", "1"],
     "3.0 tap 0\n8.0 tap F3\n14.0 tap F3\n16.0 tap F3\n"),
    ("training", ["TNJ1SCN1.BWD", "FRM00TRN.MEK", "--ticks", "600", "--shot-interval", "3"],
     "10.0 tap 0\n"),
] + [
    # The AI pilot plays the mission, for at most 600 s (a stuck pilot would otherwise run to
    # the time limit, drawing every update); no input script.
    (f"pilot-{world.split('.')[0]}-{mek.split('.')[0]}" + (f"-vs-{star}" if star else ""),
     [world, mek, "--ticks", "12000", "--ai-pilot", "--shot-interval", "10"] + (["--enemy-star", star] if star else []),
     None)
    for world, mek, star, *_ in PILOT_RUNS
]


def load_bmp(path):
    """Width, height, bytes per pixel and the rows' pixels (B, G, R first in each)."""
    data = path.read_bytes()
    offset = struct.unpack_from("<I", data, 10)[0]
    width, height = struct.unpack_from("<ii", data, 18)
    bits = struct.unpack_from("<H", data, 28)[0]
    assert bits in (24, 32), f"{path}: {bits}-bit BMP"
    step = bits // 8
    stride = (width * step + 3) & ~3
    rows = [data[offset + y * stride: offset + y * stride + width * step] for y in range(abs(height))]
    return width, abs(height), step, b"".join(rows)


def play(executable, project, directory, name, renderer, arguments, script):
    shots = Path(directory) / f"{name}-{renderer}"
    shots.mkdir()
    env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
    command = [executable, "play", project, *arguments,
               "--shot-dir", str(shots), "--screenshot", str(shots / "final.bmp"), "--renderer", renderer]
    if script is not None:
        script_path = Path(directory) / f"{name}.script"
        script_path.write_text(script)
        command += ["--input-script", str(script_path)]
    return subprocess.run(command, env=env, timeout=1800, capture_output=True, text=True), shots


def compare(reference_dir, gpu_dir, name):
    frames = sorted(path.name for path in reference_dir.glob("*.bmp"))
    assert len(frames) >= 3, f"{name}: only {len(frames)} reference frames"
    assert frames == sorted(path.name for path in gpu_dir.glob("*.bmp")), f"{name}: different frame sets"
    differing = total = 0
    for frame in frames:
        width, height, step, a = load_bmp(reference_dir / frame)
        gpu_width, gpu_height, gpu_step, b = load_bmp(gpu_dir / frame)
        assert (width, height, step) == (gpu_width, gpu_height, gpu_step), f"{name}/{frame}: format differs"
        total += width * height
        if a == b:
            continue
        for i in range(0, len(a), step):
            if a[i:i + 3] == b[i:i + 3]:
                continue
            differing += 1
            for c in range(3):
                assert b[i + c] - a[i + c] in (0, 1), \
                    (f"{name}/{frame}: pixel ({i // step % width}, {i // step // width}) is {tuple(b[i:i + 3])} "
                     f"on the GPU, {tuple(a[i:i + 3])} in software (only +1 from blend rounding is allowed)")
    print(f"{name}: {len(frames)} frames, {differing} of {total} pixels one level higher on the GPU (blending)")
    # Translucent pixels are a small share; a systematic error would touch most of the frame.
    assert differing <= total // 20, f"{name}: {differing} of {total} pixels differ"


def main():
    executable, project = map(lambda arg: str(Path(arg).resolve()), sys.argv[1:])
    with tempfile.TemporaryDirectory(prefix="mech2-gpu-frames-") as directory:
        # One frame first: a renderer that cannot start (no Vulkan build, driver or suitable
        # GPU) skips the test before the long runs.
        probe = Path(directory) / "probe.bmp"
        env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
        first = subprocess.run([executable, "play", project, "AMY_SCN1.BWD", "MDG00STD.MEK", "--ticks", "1",
                                "--screenshot", str(probe), "--renderer", "vulkan"],
                               env=env, timeout=600, capture_output=True, text=True)
        if "renderer: Vulkan offscreen on " not in first.stdout:
            print(f"skipped: {(first.stderr.strip().splitlines() or ['no Vulkan'])[-1]}")
            return SKIP
        assert first.returncode == 0, f"the first Vulkan frame failed\n{first.stdout[-2000:]}\n{first.stderr[-2000:]}"
        print(first.stdout.split("renderer: Vulkan offscreen on ", 1)[1].splitlines()[0])
        # Every run is its own process: run them side by side (the software references take
        # most of the time, a frame per update).
        workers = max(1, min(len(MISSIONS) * 2, (os.cpu_count() or 2) // 2))
        with concurrent.futures.ThreadPoolExecutor(max_workers=workers) as pool:
            runs = {(name, renderer): pool.submit(play, executable, project, directory, name, renderer, arguments, script)
                    for name, arguments, script in MISSIONS for renderer in ("vulkan", "software")}
            for name, arguments, script in MISSIONS:
                gpu, gpu_dir = runs[(name, "vulkan")].result()
                software, software_dir = runs[(name, "software")].result()
                assert gpu.returncode == 0, f"{name}: the Vulkan run failed\n{gpu.stdout[-2000:]}\n{gpu.stderr[-2000:]}"
                assert software.returncode == 0, f"{name}: the software run failed\n{software.stderr[-2000:]}"
                # The same simulation either way: every line but the renderer's own.
                simulation = [line for line in software.stdout.splitlines() if not line.startswith("renderer:")]
                assert simulation == [line for line in gpu.stdout.splitlines() if not line.startswith("renderer:")], \
                    f"{name}: the run's output differs between the renderers"
                if script is None:
                    # Drawn every update the pilot's battles differ from scripted_mission_test's
                    # (the frame-driven LOD feeds back), so whether it wins in 600 s is not this
                    # test's subject; scripted_mission_test holds the pilots to their successes.
                    end = [line for line in software.stdout.splitlines() if line.startswith("exit at tick")]
                    print(f"{name}: {end[0] if end else 'still playing at 600 s'}")
                compare(software_dir, gpu_dir, name)
    print("gpu frames test passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
