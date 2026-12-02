# MechWarrior 2 ATI reconstruction

A C++20 reconstruction of MechWarrior 2: 31st Century Combat, ATI 3D Rage edition, rebuilt
from the shipped binaries (`MW2.DLL`, `MW2SHELL.DLL`, `MECH2.EXE`) with REA and Ghidra.
Ported routines cite the addresses of the original functions they come from, and the
[docs](#documentation) record the evidence.

The repository holds no game data. To play or to run the asset tests you need your own copy of
the ATI 3D Rage edition.

## Status

- **Single player works end to end.** That covers the menus, the mech lab, both clan
  campaigns, training and the Trials of Grievance. All 54 single-player missions load and play.
- **Checked against the original.** Scripted playthroughs of 42 missions are held to the
  original's order times and sound counts. Frames of all 54 missions were compared with the
  original's at 5, 10 and 15 seconds. [Comparing with the original under
  Wine](#comparing-with-the-original-under-wine) explains how;
  [gameplay-comparison.md](docs/gameplay-comparison.md) records what each comparison found.
- **Multiplayer is not done.** NetMech runs only as an in-process loopback. There is no
  network transport and no lobby, and the 14 NetMech arenas do not load (the original's don't
  either when started as single-player missions).
- **Known differences:**
  - Fights do not repeat exactly from run to run, in either game, so they are compared
    statistically. Sounds that follow the fights vary with them, such as Cold Crescent's
    footsteps, which fewer free sound channels cut short when more 'Mechs walk nearby.
  - Nobody has compared the pictures pixel for pixel with real ATI Rage hardware.
- **Windows and macOS packages exist but are only partly tested.** The Windows zip has run
  under Wine but not on Windows. The macOS app has been built and tested on GitHub's runners,
  but the latest fixes have not yet run on a Mac. See [packaging.md](docs/packaging.md).

[MILESTONES.md](MILESTONES.md) has the full list of what is done and what is open.
[validation-status.json](evidence/validation-status.json) records each test run.

## What you need

- **The game files.** You need the game's folder (the one with `MW2.PRJ`, `DATABASE.MW2` and
  `MW2SHELL.DLL`), for example the CD's contents. The CD's music tracks go in that folder as
  `audio/trackNN.wav`. Inside this repository the game folder is `extracted/`, which git
  ignores. The program builds and its unit tests run without the game files.
- **A build environment:** either Docker or Podman for the dev container, or the packages
  listed under [On Arch Linux](#on-arch-linux).

## Build

Every step below is a command that runs unattended, followed by what success looks like, so a
person or an AI agent can follow it as written. Run the commands from the repository's root.

### In the dev container

`.devcontainer/` describes the build environment: Arch Linux with the compilers and libraries
the project is built and tested with. An editor that supports Dev Containers (VS Code,
JetBrains IDEs or the `devcontainer` CLI) opens it with "Reopen in Container", and the
commands below then run without the `dev` prefix. Without an editor:

```sh
podman build -t mech2-dev .devcontainer
dev() { podman run --rm -v "$PWD":/work:Z -w /work --userns=keep-id mech2-dev "$@"; }

dev cmake -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release
dev cmake --build build-release
dev ./build-release/mech2 --help
```

With Docker, build the image with `docker build -t mech2-dev .devcontainer` and define
`dev() { docker run --rm -v "$PWD":/work -w /work -u "$(id -u):$(id -g)" mech2-dev "$@"; }`.

- **Configure succeeded** when it prints none of the "unavailable" lines listed under
  [What each library adds](#what-each-library-adds).
- **The build succeeded** when `cmake --build` exits with status 0 and prints no `warning:`
  lines. A second run prints `ninja: no work to do`.
- **`--help` succeeded** when it prints the command list, starting with
  `MechWarrior 2 ATI reconstruction`.

The container has no display, GPU or sound, so it is for building and testing. On Arch
Linux the binary it builds also runs on the host; on other systems, build on the host to play.

The container and the host cannot share a build folder: CMake records the folder's absolute
path, and the container sees the repository at `/work`, so configuring a folder made on the
other side fails with `CMakeCache.txt directory ... is different`. If you also build on the
host, give the container its own folder, for example `build-dev` in place of `build-release`.

### On Arch Linux

```sh
sudo pacman -S --needed base-devel cmake ninja git pkgconf sdl2-compat fluidsynth \
    soundfont-fluid vulkan-headers vulkan-icd-loader shaderc python xorg-server-xvfb \
    xorg-xauth libxtst
cmake -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-release
```

Success looks the same as in the dev container.

### Other Linux distributions

Install the equivalents of the packages in `.devcontainer/Dockerfile`, then run the same
`cmake` commands. Only Arch Linux has been tested. The code needs a compiler with full C++20
support; it is built with GCC 16 and clang 23, and older compilers are untested.

### What each library adds

CMake says which optional libraries it could not find. Each one costs a feature, not the
build:

| Configure message | What is missing |
|---|---|
| `SDL2 unavailable: building asset tools and core without viewer` | the window: no `run`, `shell` or interactive `play` |
| `FluidSynth unavailable: the shell's music is silent` | the menu music |
| `Vulkan SDK or glslc unavailable: play draws in software only` | the GPU renderer |

### Debug and sanitizer builds

```sh
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build
```

A Debug build is much slower to play but easier to debug. For a build with
AddressSanitizer and UndefinedBehaviorSanitizer:

```sh
cmake -B build-sanitize -G Ninja -DMECH2_SANITIZERS=ON
cmake --build build-sanitize
ctest --test-dir build-sanitize --output-on-failure -E '^original_(cockpit_play|play_runtime|scripted_missions|cheat_playthroughs|training_playthroughs|falcon_playthroughs|sim_main_handover|interactive_clock|modern_controls_window|settings_window|fullscreen_window|gpu_frames)$'
```

The sanitizer run leaves out the playthrough and window tests, which are too slow under the
sanitizers.

## Play

```sh
./build-release/mech2 run /path/to/game
```

`run` remembers the folder, so later starts need no argument. It keeps pilots, settings and key
bindings in `~/.local/share/mech2/save` and never writes to the game folder. The developer
form is `mech2 shell <game folder> --save <folder>`.

- **Display and controls.** Options > Combat Variables in the menus sets the resolution,
  fullscreen and the control scheme. Esc during a mission opens the same settings.
- **Modern controls** (the default): WASD drives and the mouse turns the torso. G is the
  autopilot, Tab picks the next nav point, and Ctrl+Q leaves the mission.
- **Classic controls** use the original's keys from `GAMEKEY.MAP` and `INPUT.MAP`.
  [viewer.md](docs/viewer.md) lists both schemes.
- **Rendering.** Missions draw with Vulkan when the GPU supports it, otherwise in software.
  `--renderer software` forces the software renderer.
- **Music.** The menu music is MIDI and needs a General MIDI SoundFont (`.sf2` or `.sf3`).
  Set `MECH2_SOUNDFONT` to its path, or put the file in the game folder, in
  `~/.local/share/mech2`, or in `/usr/share/soundfonts`. Without one the music is silent.

## Windows and macOS

The Windows zip and the macOS disk image hold the program and the libraries it loads, and no
game data: on first start each one tells the player where to copy their game files.
[packaging.md](docs/packaging.md) has the details.

**Windows, in an MSYS2 UCRT64 shell:**

```sh
pacman -S --needed mingw-w64-ucrt-x86_64-{gcc,cmake,ninja,pkgconf,SDL2,fluidsynth,vulkan-headers,vulkan-loader,shaderc}
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
cd build && cpack
```

The zip is `build/mech2-<version>-windows-x86_64.zip`. These are the commands the `ci`
workflow runs on GitHub's Windows runner. The same zip can be cross-built on Linux with
llvm-mingw and tested under Wine: see packaging.md.

**macOS, with Homebrew:**

```sh
brew install ninja pkg-config sdl2 fluid-synth vulkan-headers vulkan-loader molten-vk shaderc dylibbundler
export PKG_CONFIG_PATH="$(brew --prefix readline)/lib/pkgconfig"   # fluidsynth.pc requires readline, which is keg-only
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
cd build && cpack
```

The disk image is `build/mech2-<version>-macos-<arch>.dmg`.

The `ci` GitHub workflow builds and tests the engine on Linux, Windows and macOS for every
push to `main` and every pull request, on GitHub's own runners, and packages the Windows zip
and both disk images. A pushed `v*` tag whose jobs all pass publishes those packages as a
GitHub release ([packaging.md](docs/packaging.md#continuous-integration)). Building locally
does not need it.

## Tests

```sh
ctest --test-dir build-release --output-on-failure
```

Prefix the command with `dev` in the dev container. The run succeeded when it ends with
`100% tests passed`.

- **Without the game files** CMake registers only the 51 tests that need nothing else, and
  they take seconds.
- **With the game files** in `extracted/` when CMake configures (configure again after adding
  them), it also registers the asset tests and the playthrough tests. The playthrough tests
  replay missions and compare them with numbers recorded from the original game. The full
  suite of 92 tests takes about 45 minutes one test at a time, or about 30 with `-j 12`.
  `-E '^original_'` leaves out every test that needs the game files.
- **Tests that need hardware report themselves skipped**, not failed, when it is missing.
  In the dev container that is three: `vulkan_renderer` and `original_gpu_frames` (no GPU)
  and `original_fullscreen_window` (no KWin). ctest still ends with `100% tests passed` and
  lists them under "The following tests did not run". The window tests run under Xvfb.

The playthrough tests don't start the original game. Their scripts were first played on the
original under Wine, and the tests hold the port to what those runs recorded (see the next
section).

## Comparing with the original under Wine

The port is checked against the original game itself, run under Wine on Linux. The
side-by-side screenshots and videos, the recorded order times and sound counts the
playthrough tests use, and the findings in [gameplay-comparison.md](docs/gameplay-comparison.md)
all come from this harness.

### How the original runs

- **Your own copy of the game runs unmodified.** `MECH2.EXE` and `MW2.DLL` run under Wine at
  the original's 640x480, on a virtual X display (Xvfb) so nothing appears on your desktop.
  No game file is patched on disk.
- **One library is replaced.** The game draws through `ATI3DCIF.DLL`, ATI's driver library for
  the 3D Rage card, which can't run without that card. [tools/ati3dcif_shim](tools/ati3dcif_shim)
  is a clean-room stand-in written from `MW2.DLL`'s own calls into it, with no ATI code.
- **The stand-in draws in software.** It draws the game's triangles with its own rasteriser on
  the CPU; no GPU is used. Everything the game decides (AI, physics, random numbers, which
  faces it draws and in what colour) is the original's own code, but the final pixels are the
  stand-in's, not a Rage card's. Compare geometry, colours and layout; don't expect the exact
  texture filtering or edge pixels of the real card.

### Setting it up

You need Wine, Xvfb, ImageMagick, ffmpeg (for video) and LLVM's `clang`, `lld-link` and
`llvm-dlltool`, plus the game files in `extracted/`. The first command makes a separate Wine
prefix and copies the game into it; it checks that `MW2.DLL` is the ATI edition's and never
writes to `extracted/`. The second builds the stand-in library.

```sh
MW2_SCRATCH="$PWD/scratch/original-runtime" bash tools/ati3dcif_shim/setup_prefix.sh
bash tools/ati3dcif_shim/build.sh scratch/original-runtime/shim-build
```

Setup succeeded when it prints `Ready:`, and the build when it prints `built` and the path
of `ATI3DCIF.DLL`.

### Running the same input on both

- **A comparison is a key script.** Each line is `<seconds> <down|up|tap> <SDL key name>`;
  [tools/compare](tools/compare) has one for each mission played through, such as
  `gold_playthrough.script`.
- **Both games start the clock at the same point.** Time zero is the mission loop's first frame
  (the stand-in logs it as `frame 0`). The port plays the script headless, by default at
  0.05 s per update, the original's clock. The original gets the same keys through XTest and
  runs in real time, so its captures land within about 0.13 s of the port's.

```sh
export MW2_MECH2="$PWD/build-release/mech2"
# Amy's canned minute: screenshots of both every 5 s.
# scratch/gameplay-compare/pairs/t<seconds>.png has the original on the left.
tools/compare/compare_gameplay.sh tools/compare/amy_60s.script scratch/gameplay-compare 60 5
# A 30 s side-by-side video: scratch/comparison-video/side-by-side.mp4
tools/compare/make_comparison_video.sh tools/compare/amy_video_30s.script scratch/comparison-video 30
# The original alone, with a 60 fps recording of its screen (orig-video.mkv)
python3 tools/compare/run_original_script.py tools/compare/gold_playthrough.script \
  scratch/gold-original --mission goldscn1 --seconds 60 --video
```

For another mission, `MW2_WORLD`, `MW2_MEK` and `MW2_MISSION` pick it and `MW2_PORT_ARGS` adds
port options. Give the original's mission in lower case. The playthrough tests in `tests/`
show the mech, update length and options each mission's script is played with on the port.

### What a run of the original records

Everything goes to files in the output folder; nothing is sent anywhere. The stand-in imports
only KERNEL32's file, environment, thread and memory functions.

- **Always:**
  - screenshots;
  - the stand-in's log;
  - `probe.log`, read from `MW2.DLL`'s memory every 5 frames: each 'Mech's position,
    heading, AI state, power state and heat.
- **With `--video`:** a lossless recording of the game area, picture only.
- **With `--sound`:** the game runs with sound on, and `sound.log` gets a line for each sound
  sample it starts. The audio itself isn't recorded.
- **With `MW2_CIF_*` variables**, more:
  - random-number draws;
  - shots and hits;
  - effects;
  - AI state changes;
  - every face drawn in one frame.

  The stand-in gets these by patching a few call sites in the loaded `MW2.DLL`, in memory, to
  log their arguments. [original-capture.md](docs/original-capture.md) describes each one.

### Comparing the records

- `compare_probe.py` puts each 'Mech's position and AI state in the two games side by side.
- `compare_sound.py` matches sound starts by sound and time.
- `compare_results.py` compares the files both games write at a mission's end: the order
  times, the result and the statistics.
- `compass_track.py` reads heading changes off the HUD's compass in a run of screenshots.

### Things to know

- **Fights don't repeat exactly**, in either game, so they are compared over several runs.
  The original's real-time frames shift its inputs slightly, and the course of a fight
  follows. A difference that one run of the original also shows is not a port bug.
- **Run one original at a time.** Every run uses the same virtual display (`:87`), and the
  launcher stops the prefix's Wine server when it finishes.
- **Original runs are cached** in `scratch/original-cache`, keyed by the script, the options,
  the stand-in library, the game files and the Wine version. A cached run is one sample of the
  original: `--refresh` runs it again and `--no-cache` skips the cache.

## Notes for automated agents

- **Never commit game files.** The game files are copyrighted. `extracted/`, `scratch/`, the
  build folders and the game's file types are in `.gitignore`; keep them out of commits.
- **Follow the project's rules.** They are in [MILESTONES.md](MILESTONES.md) under "Ground
  rules": strict C++20, no compiler warnings, a clean sanitizer build, and every
  reconstructed routine's original address recorded in the docs.
- **Building and testing need no network access** once the dev container image or the
  packages are installed.
- **Run the original under Wine one instance at a time.** See [Things to
  know](#things-to-know).
- **Don't push a `v*` tag** unless you mean to publish a release: the `ci` workflow turns
  it into one.

## Tools

`mech2 --help` lists the commands. Besides `run` and `shell` they include:

- inspecting and validating `MW2.PRJ`: `info`, `list`, `validate`, `inspect`;
- exporting: `extract`, `obj`, `scene-obj`, `texture`, `palette`;
- viewing a model or scene: `view`, `view-scene`;
- starting a mission directly: `play`, `sim`, `sim-main`;
- decoding the other formats: `mpack` (DATABASE.MW2), `smk` (videos), `shp` (shapes),
  `shell-music` (the menu music).

## Documentation

- **Project:**
  - [MILESTONES.md](MILESTONES.md)
  - [established-findings.md](docs/established-findings.md)
  - [function-map.md](docs/function-map.md) (every function of the binaries and its port status)
  - [function-audit.md](docs/function-audit.md)
  - [original-bugs.md](docs/original-bugs.md)
- **Checking against the original:**
  - [gameplay-comparison.md](docs/gameplay-comparison.md)
  - [original-capture.md](docs/original-capture.md)
  - [ati3dcif-reference.md](docs/ati3dcif-reference.md)
  - [combat-fidelity-observations.md](docs/combat-fidelity-observations.md)
- **Running and packaging:**
  - [viewer.md](docs/viewer.md)
  - [packaging.md](docs/packaging.md)
- **Formats and binaries:**
  - [asset-format-observations.md](docs/asset-format-observations.md)
  - [binary-inventory.md](docs/binary-inventory.md)
  - [world-byte-observations.md](docs/world-byte-observations.md)
  - [texture-table-observations.md](docs/texture-table-observations.md)
- **Subsystems:**
  - [scene](docs/scene-observations.md), [transforms](docs/transform-observations.md),
    [rasterizer](docs/rasterizer-observations.md), [materials](docs/material-observations.md),
    [cockpit rendering](docs/cockpit-rendering-observations.md), [HUD](docs/hud2d-observations.md)
  - [cockpit messages](docs/cockpit-messages-observations.md), [terrain](docs/terrain-observations.md),
    [AI](docs/ai-observations.md), [AI in missions](docs/ai-mission-observations.md),
    [missions](docs/mission-observations.md), [gameplay](docs/gameplay-observations.md)
  - [weapons](docs/weapon-observations.md), [chassis](docs/chassis-observations.md),
    [input](docs/input-observations.md), [audio](docs/audio-observations.md),
    [shell](docs/shell-observations.md), [network](docs/network-observations.md),
    [runtime integration](docs/runtime-integration-observations.md)
  - physics: [movement](docs/physics-movement-observations.md),
    [movement modifiers](docs/physics-movement-modifiers-observations.md),
    [gait](docs/physics-gait-runtime-observations.md), [vertical](docs/physics-vertical-observations.md),
    [airborne](docs/physics-airborne-observations.md),
    [jump controls](docs/physics-jump-controls-observations.md),
    [jump integration](docs/physics-jump-integration-observations.md),
    [collision](docs/physics-collision-observations.md),
    [mover collision](docs/physics-mover-collision-observations.md),
    [terrain contact](docs/physics-terrain-contact-observations.md),
    [damage](docs/physics-damage-runtime-observations.md), [power](docs/physics-power-observations.md),
    [thermal](docs/physics-thermal-observations.md)
- **Evidence:** [evidence/](evidence/) holds the REA/Ghidra evidence ledgers and the
  validation record.
