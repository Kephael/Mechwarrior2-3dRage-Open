#!/usr/bin/env python3
"""Compare reviewed original i386 physics, Euler and perspective code with C++.

This optional test executes five original machine-code functions from a verified,
caller-owned ATI MW2.DLL. It does not call its entry point, initializer, imports,
renderer, sound, or game loop. The Linux/i386 probe requires a host permitting
32-bit ELF execution. It is deliberately separate from ordinary portable tests.

Build probe (no multilib libc needed):
  g++ -m32 -std=c++20 -O2 -nostdlib -static -no-pie -fno-pic -fno-pie \
    -fno-stack-protector -ffreestanding -fno-builtin -fno-exceptions -fno-rtti \
    -fno-strict-aliasing tools/native_physics_probe.cpp -o build/native_physics_probe
Build reference by linking tests/native_physics_reference.cpp to mech2_core.
"""
import argparse
import hashlib
import json
import math
import random
import struct
import subprocess
from pathlib import Path

DLL_SHA256 = "c0509cefd31887301bd86ef8cca748211af224d9cce1a40cf87d2da6e942a739"
REQUEST = struct.Struct("<I11fI")
RESPONSE = struct.Struct("<I10f")


def cases(random_count):
    result = []

    def add(name, operation, candidate, velocity=(0, 0, 0), center=(0, 0, 0),
            mover_radius=10, obstacle_radius=5, flags=0):
        result.append((name, REQUEST.pack(operation, *candidate, *velocity, *center,
                                        mover_radius, obstacle_radius, flags)))

    for name, vector in [("zero", (0, 0, 0)), ("axis", (7, 0, 0)), ("axis_y", (0, -7, 0)),
                         ("axis_z", (0, 0, 7)), ("diagonal", (4, 4, 4)),
                         ("ordered", (1, -2, 3)), ("ties", (-8, 8, -2)),
                         ("tiny", (1e-9, -2e-9, 3e-9)), ("large", (1e6, 2e6, -3e6))]:
        add("norm_" + name, 0, vector)
    for pitch in (-90, -30, 0, 30, 90):
        for yaw in (-180, -90, 0, 90, 180):
            add(f"camera_pitch{pitch}_yaw{yaw}", 2, (pitch, yaw, 0))
    for x in (-1, -1e-7, -1e-8, -0.0, 0, 1e-8, 1e-7, 1):
        for z in (-1, -1e-7, -1e-8, -0.0, 0, 1e-8, 1e-7, 1):
            add(f"heading_x{x}_z{z}",5,(x,0,z))
    for index in range(513):
        # All bins, half-bin boundaries and quadrants; inputs are float32.
        for offset in (-.5, 0, .5):
            for sx,sz in ((1,1),(-1,1),(1,-1),(-1,-1)):
                add(f"heading_bin{index}_offset{offset}_{sx}_{sz}",5,
                    (sx*(index+offset)/512,0,sz))
    matrix_rng = random.Random(0xE150)
    for i in range(random_count):
        add(f"euler_random{i}", 2, tuple(matrix_rng.uniform(-360, 360) for _ in range(3)))
    for width, height in ((320, 200), (640, 480), (960, 600), (321, 201), (3, 3)):
        for zoom in (0, .5, 1, 2, 16, 32):
            vertical_scale = height / width * 1.3333334
            add(f"perspective_{width}x{height}_zoom{zoom}", 3, (width, height, zoom),
                (vertical_scale, 0, 0))
    for self_id in (-1, 2, 3):
        for flags in (0, 0x100, 0x800):
            for name, start, end, center in (
                    ("axis", (0, 0, 0), (0, 0, 200), (0, 0, 100)),
                    ("miss", (0, 0, 0), (0, 0, 200), (80, 0, 100)),
                    ("inside", (0, 0, 0), (0, 0, 200), (3, 2, 1)),
                    ("diagonal", (1, 2, 3), (101, 202, 303), (41, 82, 123)),
                    ("behind", (0, 0, 0), (0, 0, 200), (0, 0, -100)),
                    ("point_center", (0, 0, 0), (0, 0, 0), (0, 0, 0)),
                    ("point_inside", (0, 0, 0), (0, 0, 0), (3, 2, 1)),
                    ("point_surface", (0, 0, 0), (0, 0, 0), (20, 0, 0)),
                    ("point_outside", (0, 0, 0), (0, 0, 0), (21, 0, 0))):
                add(f"world_ray_{name}_self{self_id}_flags{flags}", 4, start, end, center,
                    mover_radius=self_id, obstacle_radius=20, flags=flags)
    for name, position in [("center", (0, 0, 0)), ("axis_inside", (5, 0, 0)),
                           ("diagonal_inside", (3, 4, 5)), ("outside", (20, 0, 0)),
                           ("tangent", (15, 0, 0)), ("negative", (-5, -2, -4)),
                           ("tiny_below", (9.999999e-8, 0, 0)),
                           ("tiny_above", (1.000001e-7, 0, 0))]:
        for speed in (0, 16, 32, 32.001, 80):
            add(f"sphere_{name}_speed{speed}", 1, position, (speed, 0, 0))
    add("sphere_disabled", 1, (1, 1, 1), (5, 10, 20), flags=0x100)
    add("sphere_translated", 1, (1004, -499, 202), (5, -10, 20), (1000, -500, 200))
    add("sphere_zero_radius", 1, (0, 0, 0), mover_radius=0, obstacle_radius=0)
    rng = random.Random(0x4D573241)
    for index in range(random_count):
        vector = tuple(rng.uniform(-1000, 1000) for _ in range(3))
        add(f"norm_random{index}", 0, vector)
        center = tuple(rng.uniform(-20000, 20000) for _ in range(3))
        radii = (rng.uniform(0, 1000), rng.uniform(0, 1000))
        separation = tuple(rng.uniform(-1, 1) * sum(radii) for _ in range(3))
        candidate = tuple(a + b for a, b in zip(center, separation))
        velocity = tuple(rng.uniform(-100, 100) for _ in range(3))
        add(f"sphere_random{index}", 1, candidate, velocity, center, *radii,
            flags=0x100 if index % 17 == 0 else 0)
    return result


def run(command, payload, expected_count):
    process = subprocess.run(command, input=payload, stdout=subprocess.PIPE,
                             stderr=subprocess.PIPE, check=False, timeout=30)
    if process.returncode:
        error = process.stderr.decode("utf-8", errors="replace").strip()
        raise RuntimeError(f"{' '.join(map(str, command))}: exit {process.returncode}; {error}")
    if len(process.stdout) != RESPONSE.size * expected_count:
        raise RuntimeError("Probe returned a truncated or oversized response stream")
    return list(RESPONSE.iter_unpack(process.stdout))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("dll", type=Path)
    parser.add_argument("--probe", type=Path, default=Path("build/native_physics_probe"))
    parser.add_argument("--reference", type=Path, default=Path("build/native_physics_reference"))
    parser.add_argument("--random-cases", type=int, default=256)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    if not 0 <= args.random_cases <= 100000:
        parser.error("--random-cases must be between 0 and 100000")
    digest = hashlib.sha256(args.dll.read_bytes()).hexdigest()
    if digest != DLL_SHA256:
        raise ValueError("DLL differs from the reviewed ATI binary; no original code executed")
    fixtures = cases(args.random_cases)
    payload = b"".join(record for _, record in fixtures)
    original = run([str(args.probe.resolve()), str(args.dll.resolve())], payload, len(fixtures))
    modern = run([str(args.reference.resolve())], payload, len(fixtures))
    failures = []
    maximum_absolute_error = 0.0
    for (name, _), observed, reconstructed in zip(fixtures, original, modern):
        if observed[0] != reconstructed[0]:
            failures.append({"case": name, "field": "hit", "original": observed[0], "modern": reconstructed[0]})
        for field, (a, b) in enumerate(zip(observed[1:], reconstructed[1:])):
            maximum_absolute_error = max(maximum_absolute_error, abs(a - b))
            if not math.isfinite(a) or not math.isfinite(b) or not math.isclose(a, b, rel_tol=3e-6, abs_tol=1e-4):
                failures.append({"case": name, "field": field, "original": a, "modern": b})
    manifest = {
        "dll_sha256": digest,
        "probe_sha256": hashlib.sha256(args.probe.read_bytes()).hexdigest(),
        "reference_sha256": hashlib.sha256(args.reference.read_bytes()).hexdigest(),
        "fixture_sha256": hashlib.sha256(payload).hexdigest(),
        "functions": ["0x1002f390", "0x1000c5d0", "0x1002e150", "0x1002e820", "0x10010940", "0x10010840", "0x1002f180", "0x1002f010"],
        "authority": "controlled-original-machine-code-replay",
        "cases": len(fixtures), "random_cases_per_operation": args.random_cases,
        "relative_tolerance": 3e-6, "absolute_tolerance": 1e-4,
        "maximum_absolute_error": maximum_absolute_error,
        "passed": not failures, "failures": failures,
        "limitations": ["No original game loop or original game input recording",
                        "Only approximate length, ordinary/disabled type6 sphere, mode0 Euler, perspective coefficients, kind6 world rays/points and quantized heading",
                        "Only the reviewed trig-table initializer executes; no native imports, game initialization, dynamic-object impulse, terrain or mover branches"],
    }
    if args.output:
        args.output.write_text(json.dumps(manifest, indent=2) + "\n")
    print(json.dumps(manifest, indent=2))
    return 1 if failures else 0


if __name__ == "__main__":
    raise SystemExit(main())
