# Packaging

The port is packaged as an engine without game data: a zip for Windows and a disk image for
macOS, each holding the program and the libraries it loads. The player supplies their own
copy of the ATI 3D Rage edition. None of this is the original's; MECH2.EXE was installed by
InstallShield into one folder and started from it.

## The packaged start

A double-clicked program gets no arguments, so `mech2 run [game directory]` is the start a
package uses (`src/launcher.cpp`, `include/mech2/launcher.hpp`):

- **Game folder.** A folder holds the game when it has `MW2.PRJ`, `DATABASE.MW2` and
  `MW2SHELL.DLL`, the three files the shell opens first. The folders tried, in order: the
  one named on the command line (then remembered in `gamedir.txt`), `MECH2_GAME_DIR`, the
  remembered one, `game` beside the program, the program's folder, and `game` in the
  per-user folder. One level inside each is tried too, for a copied `MECH2` folder.
- **Per-user folder.** `%APPDATA%\mech2` on Windows, `~/Library/Application Support/mech2`
  on macOS, `$XDG_DATA_HOME/mech2` (or `~/.local/share/mech2`) on Linux. It holds `save`
  (what `--save` takes: pilots, settings, the mission hand-over files), `game`, and
  `mech2.log`. A SoundFont or `sserife.fon` dropped there is found as well.
- **Nothing found.** The player is told which folder to copy the game into, and that folder
  already exists. The windowed program shows this as a dialog with a button that opens the
  folder; the command-line tool prints it. The exit code is 2.

With the folders found, `run` is `mech2 shell <game> --save <per-user>/save`: MECH2.EXE's
loop of shell, mission and shell again.

`src/entry.cpp` is `main()` for two programs built from the same library (`mech2_app`):

- `mech2`, the command-line tool, unchanged.
- The windowed program, built with `MECH2_GUI_ENTRY`: `mech2w.exe` on Windows (no console
  window) and the executable of `Mech2.app` on macOS. Started bare it is `mech2 run` with its
  output in `mech2.log` and its errors in a dialog; with arguments it is the command-line
  tool.

## Windows

- **Toolchain: MinGW-w64, not MSVC.** The port reproduces the original's x87 arithmetic with
  `long double` in about a hundred places (collision heights, the metric tables, the camera,
  the HUD). MinGW's `long double` is the x87's 80 bits; MSVC's is 64, so an MSVC build would
  round those steps differently. The CMake files accept MSVC's flags but nothing has been
  built with it.
- **Manifest** (`packaging/windows/mech2.manifest`, in both programs): UTF-8 as the process
  code page, so `argv`, the environment and `std::filesystem` agree on non-ASCII paths, and
  per-monitor DPI awareness, so a 3840x2160 window is that many pixels.
- **SDL's `main`.** `sdl2.pc` asks for `-Dmain=SDL_main`, `SDL2main` and `-mwindows`. The
  build removes the three: `src/entry.cpp` is `main()` and each program picks its subsystem.
- **DLLs.** `packaging/windows/bundle_dlls.cmake` runs at install time. It reads each
  program's imports with `objdump`, copies every DLL found in the toolchain's folders
  (`MECH2_DLL_DIRS`) beside the programs, and repeats for the copies. A DLL found in none of
  those folders is Windows' own. The Vulkan loader (`vulkan-1.dll`) is shipped too: the
  programs import it, so without it they would not start on a machine with no Vulkan driver,
  where they should fall back to software drawing.
- **Licences.** Under MSYS2 the script asks `pacman` which package owns each DLL and copies
  that package's `share/licenses` folder into `licenses/`.

```
# In an MSYS2 UCRT64 shell
pacman -S mingw-w64-ucrt-x86_64-{gcc,cmake,ninja,pkgconf,SDL2,fluidsynth,vulkan-headers,vulkan-loader,shaderc}
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
(cd build && cpack)        # build/mech2-<version>-windows-x86_64.zip
```

From Linux the same package cross-builds with [llvm-mingw](https://github.com/mstorsjo/llvm-mingw)
(the `ucrt` release for x86_64 Linux) and MSYS2's libraries, and Wine runs it:

```
packaging/windows/fetch_msys2.py <msys2 folder> SDL2 fluidsynth vulkan-loader vulkan-headers
cmake -B build-win -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE=packaging/windows/toolchain-llvm-mingw.cmake \
    -DLLVM_MINGW_ROOT=<llvm-mingw folder> -DMSYS2_ROOT=<msys2 folder>
cmake --build build-win && (cd build-win && cpack)
```

That build is clang with libc++ where MSYS2's is GCC with libstdc++. With no `pacman` to
ask, the licence texts come from `fetch_msys2.py`'s list of which package each DLL came from
(`dll-owners.txt` in its folder) and, for the DLLs from llvm-mingw (`libc++`, `libunwind`),
from llvm-mingw's own licence files. `fetch_msys2.py` checks each package against the
SHA-256 in MSYS2's package database and refuses a file name that is not a plain package
name; it does not check the database's own signature, as pacman would.

## macOS

- **Two architectures.** On Apple Silicon `long double` is 64 bits, so the arm64 build's
  extended-precision steps round differently from the original's and from the other
  platforms'. The x86_64 build keeps the 80 bits and runs on Apple Silicon under Rosetta.
  How far an arm64 mission drifts from an x86_64 one has not been measured.
- **Bundle.** `Mech2.app` (`packaging/macos/Info.plist.in`). `packaging/macos/bundle_dylibs.cmake`
  runs at install time: `dylibbundler` copies the Homebrew libraries into
  `Contents/Frameworks` and repoints the executable at them, and the app is signed ad hoc,
  which Apple Silicon needs to run anything.
- **Vulkan.** macOS has no Vulkan driver; MoltenVK translates to Metal. The bundle carries
  the Vulkan loader and `libMoltenVK.dylib`, with an ICD file in
  `Contents/Resources/vulkan/icd.d` that names it. The renderer asks for
  `VK_KHR_portability_enumeration` and enables `VK_KHR_portability_subset` when a device
  offers it, as the loader requires for a layered driver. Without a usable device the game
  draws in software, as everywhere.
- **Not pixel-exact.** The Vulkan renderer equals the software one because the fragment
  shader repeats its coverage test, and that needs `VK_EXT_conservative_rasterization` to
  bring every pixel a triangle touches to the shader. Metal has no such mode, so on a Mac
  the device's own coverage rule decides first and pixels whose centre lies on a triangle's
  edge can be lost. Forced on an RTX 4080 (`MW2_VULKAN_NO_CONSERVATIVE=1`) that is 6 to 110
  of a 320x240 scene's 76,800 pixels. The first run on GitHub's Apple GPU showed the same
  coverage and also small arithmetic differences (texels up to 9 levels off, 6% of depths
  not bit-equal), which suggests Metal does not keep the shader's `precise` arithmetic.
  `VulkanRenderer::pixel_exact` reports this, play says so when it starts, and
  `--renderer software` draws the reference picture. `vulkan_renderer_test` prints its
  differences and skips on such a device.
- **Not notarized.** The app is not signed with a Developer ID, so Gatekeeper refuses the
  first double-click; the player opens it from the context menu or allows it in System
  Settings.
- **Minimum system.** The bundled libraries are Homebrew's for the build machine, so the app
  needs that macOS version or later (macOS 15 from the workflow's runners).

```
brew install ninja pkg-config sdl2 fluid-synth vulkan-headers vulkan-loader molten-vk shaderc dylibbundler
export PKG_CONFIG_PATH="$(brew --prefix readline)/lib/pkgconfig"   # fluidsynth.pc requires readline, which is keg-only
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
(cd build && cpack)        # build/mech2-<version>-macos-<arch>.dmg
```

## Continuous integration

`.github/workflows/ci.yml` runs for every push to `main`, every pull request, a pushed `v*`
tag, and by hand (Actions > ci > Run workflow). Its jobs build in Release, run the tests that
need no game files, and package:

- **Linux x86_64** (`ubuntu-24.04`, its GCC 13): build and tests, no package. GCC 13 is older
  than the GCC 16 the port is developed with, so it finds code that only newer libraries
  accept.
- **Windows x86_64** (`windows-2025`, MSYS2's UCRT64 GCC): the zip.
- **macOS arm64** (`macos-15`) and **macOS x86_64** (`macos-15-intel`): the disk images, which
  therefore need macOS 15 or later.

Each package is a workflow artifact for 30 days. All jobs run on GitHub's own runners, which
cost nothing on a public repository. None may run on a self-hosted runner: on a public
repository a pull request from a fork can bring its own workflow, so a runner registered to
the repository could run a stranger's code. (While the repository was private and out of
minutes, in November 2026, the workflow was set up for self-hosted runners: a Linux machine
cross-building the Windows zip and a Mac. Commit 18892f8 has that version and
`tools/ci/setup_runner.sh`, which installed the Linux runner.)

A failing build or test step repeats its error lines and its output's last 60 lines as
annotations (`tools/ci/annotate.sh`). They show on the run's page and on a pull request, and
GitHub's API gives them to anyone (`/repos/<owner>/<repo>/check-runs/<job id>/annotations`),
where a job's log needs a sign-in.

### What the jobs check

Each packaging job checks its package away from the toolchain: the Windows programs run with
only Windows' own folder on the path, no library in the macOS bundle loads from Homebrew's
folders, the bundle's signature verifies, and `run` with no game files returns 2 and creates
the per-user folder. The Windows package must hold SDL's licence texts (MSYS2's SDL2 is
`sdl2-compat` over SDL3, so they are in `licenses/sdl2-compat` and `licenses/SDL3`).

### Releases

A pushed tag `v<version>` whose jobs all pass becomes a GitHub release named
`mech2 <version>`, with the three packages and `packaging/release-notes.md` as its text. The
tag must name `CMakeLists.txt`'s version: the release job refuses packages whose names carry
another one, so for a new version raise `project(... VERSION ...)` first. A tag with a suffix
(`v0.2.0-rc1`) is a pre-release of the version before the hyphen. Run again on the same tag,
the job replaces the release's packages and keeps its text.

```
git tag -a v0.1.0 -m "mech2 0.1.0" && git push origin v0.1.0
```

The workflow is checked with [zizmor](https://docs.zizmor.sh) (`uvx zizmor --offline
--persona pedantic .github/workflows/`, no findings on 2026-11-11): its actions are pinned to
commits, with the release named beside each, checkout leaves no token behind, and scripts
read the matrix and the tag through the environment. Only the release job may write to the
repository. It has not been run since the move to GitHub's runners and the release job
(2026-12-02).

## What has and has not been run

On Linux (2026-11-11):

- GCC 16 and clang 23 build the tree with no warnings; clang's three (`heading_`,
  `kWindowPane`, `kNone`, all unused) and its reading of `-Wno-missing-field-initializers`
  before `-Wextra` are fixed. The Release suite passes on the restructured build, the
  playthroughs included (`evidence/validation-status.json`,
  `packaging_2026_11_11_default_build`).
- `launcher_test` covers the folder choice; `mech2 run` starts the shell on the game files
  under a private X server and prints the copy-here message without them.

The Windows package, cross-built on Linux and run under Wine 11.21 (not on Windows):

- llvm-mingw's clang 23 builds it with no warnings. Building for Windows found three
  things, now fixed: POSIX `random()` in four tests; a `path::c_str()` (wide on Windows)
  passed as `const char*` in `debrief`; and `bwd_test` expecting two files whose names
  differ only in case, which a Windows or macOS volume cannot hold.
- `mech2.exe` is a console program and `mech2w.exe` a windowed one, both with the manifest.
  The zip is 10 MB: the two programs and 22 DLLs.
- From the unpacked zip: all 79 C++ tests pass, those that read the game files included,
  and `vulkan_renderer_test` ran on a real device through Wine's Vulkan.
  `play_cockpit_test`, `play_runtime_test` and `sim_main_handover_test` pass.
- `mech2w.exe` started bare shows the dialog with both buttons and writes `mech2.log`; with
  `MECH2_GAME_DIR` set it opens the shell, loads FluidSynth and plays the intro.
- **The simulation is not bit-identical with Linux's.** Of the 16 cheat playthroughs, 15 end
  at the same hundredth of a second as on Linux with every count in tolerance. Cold
  Crescent (804 s, the longest fight) starts WLK2STOP 7 times where the test allows 9 +- 1.
  `long double` arithmetic and the exact functions (`sqrt`, `floor`, `fmod`) give the same
  bits as on Linux; the transcendental ones (`sin`, `cos`, `atan`, `pow`) differ in the last
  bit between glibc and the Windows C library, and a long fight amplifies that. GCC and
  clang on Linux agree on all 16, so it is the library and not the compiler. Wine's C
  library is not Microsoft's, so Windows itself may differ again.

Again on 2026-11-12, from main at 28d58fe, with the MSYS2 libraries fetched afresh by
`fetch_msys2.py` (every package matched its SHA-256), in a new Wine prefix:

- Every DLL the programs import is in the zip or is Windows' own (13 `api-ms-win-crt-*`
  forwarders of the Universal CRT, and advapi32, cfgmgr32, dsound, gdi32, imm32, kernel32,
  ole32, oleaut32, setupapi, shell32, shlwapi, user32, version, winmm, ws2_32).
- A player's first start works: `mech2w.exe` started bare shows the dialog; with the game
  copied to `%APPDATA%\mech2\game` it opens the shell and plays the intro, with the saves
  beside it.
- 80 C++ tests pass, and so do the cockpit, runtime, hand-over and GPU frame tests and the
  training (10), Jade Falcon (16) and AI-pilot playthroughs. The cheat playthroughs differ
  only in Cold Crescent's WLK2STOP count, as above.
- **The frame pacing ran fast**, 249 passes in 3.99 s: the loop slept the rest of each 1/60 s
  rounded down to whole milliseconds, so wherever sleeping is exact a pass took 16 ms. It
  now sleeps to a deadline 1/60 s after the last one's, rounded up, and gives 240 passes in
  3.98 s under Wine; the Linux play, window, fullscreen, clock and GPU frame tests still pass.
- **The mouse tests fail under Wine on a bare Xvfb**: relative motion never arrives (0°
  where 10° is expected), while the keys do. SDL takes relative motion from raw input on
  Windows, and Wine delivers none from Xvfb's XTEST pointer here. With
  `SDL_MOUSE_RELATIVE_MODE_WARP=1` SDL warps the cursor instead and the torso turns 9.5°, so
  the game's mouse handling works; whether raw input works needs Windows itself.

Not yet run anywhere:

- **Windows itself**: the package has only run under Wine. Unchecked there: the DPI
  manifest on a scaled screen, Vulkan presentation, real audio, the "Open the folder" button.
- **The workflow's Windows build** (GCC, libstdc++, MSYS2's own environment) and its licence
  copying through `pacman`.
- **The macOS package**: the bundle, `dylibbundler`, the MoltenVK driver file, the
  signature, the disk image. The build and the tests have run on GitHub's macOS runners
  (see below); nothing has run on a Mac with a screen.
- **The workflow beyond its first failure.** The first macOS runs (Xcode 16.4) stopped at
  `std::from_chars` for a float, which Apple's libc++ does not have; `src/scene.cpp` now reads
  a level-of-detail mesh's distance with its own `parse_float_prefix`, which agrees with
  `from_chars` on 20 million random strings and on `scene_test`'s table. The build step now
  keeps going (`-k 0`) so one run lists every such error. With that fixed both macOS jobs
  built and passed 49 of 50 tests; `vulkan_renderer_test` failed on arm64 for the reason
  above and aborted without output on x86_64, where it now reports the stage it was in.
  The tests now run after the package and its checks. The next run built both disk
  images and signed them, but the self-contained check found MoltenVK naming itself by
  Homebrew's path: dylibbundler gives a bundle-relative id to the libraries it copies, and
  MoltenVK goes in as an input. `bundle_dylibs.cmake` now renames any library in
  `Contents/Frameworks` whose id is a path (checked with stand-in tools on Linux), the check
  names the file at fault, and the upload and the tests run even when a check fails.
- **SDL3 in the app (2026-11-11).** The next run hung for hours right after mounting the
  disk image, at the first command that started the app. Homebrew's `sdl2` is sdl2-compat,
  the SDL2 API over SDL3: its library constructor opens `libSDL3.dylib` (first next to
  itself, `@loader_path`) and, failing, shows an alert and aborts. Nothing links to SDL3, so
  dylibbundler had left it out, and on the arm64 runner dyld's fallback search does not
  reach `/opt/homebrew/lib`; the alert waited for a click nobody could give. A player's Mac
  without Homebrew's SDL3 would have shown it and aborted. The install step now copies SDL3
  into `Contents/Frameworks` as `libSDL3.dylib`, the check verifies it is there before
  starting anything and starts the app with `DYLD_FALLBACK_LIBRARY_PATH=/usr/lib`, and every
  job and step now has a time limit (60 or 90 minutes a job, 5 minutes a test), with the
  package checks traced command by command.
- **The Intel runner's Vulkan abort (2026-12-02).** `vulkan_renderer_test` aborted on
  `macos-15-intel` while creating the renderer. Under lldb the abort is in Metal itself:
  `vkCreateInstance` reaches MoltenVK's `MVKPhysicalDevice::initMetalFeatures`, whose
  `newArgumentEncoderWithArguments:` call ends in `-[MTLIOAccelDevice
  newIndirectArgumentEncoderWithLayout:]`, which calls `abort()`. The runner is a virtual
  machine and its paravirtual GPU does not implement argument encoders; a real Mac's GPU
  driver does. Any Vulkan program aborts there, the game included (it cannot fall back to
  software from an abort inside `vkCreateInstance`), so the job skips that test. Whether a
  player can get the software renderer from the packaged start on such a machine has not
  been checked.

## Open

- **Music out of the box.** No package carries a SoundFont, so the menu music is silent
  until the player adds one.
- **readline.** MSYS2's FluidSynth loads GNU readline (`libreadline8.dll`, GPL-3), which the
  zip therefore carries. Whoever publishes the zip should either accept that or build
  FluidSynth without readline.
- **The repository has no licence file**, so the packages state none for the port itself.
- **The Linux archive is not portable.** It is `bin/mech2` alone, linked against the system's
  SDL2, FluidSynth, Vulkan loader and audio libraries, and it needs glibc 2.43 or newer
  (built on Arch Linux with 2.44). A Linux package for other distributions would need an
  older build base, or an AppImage or Flatpak.
- No installer, no icon, no Linux package beyond a plain `.tar.gz` of the binary, no
  Windows-on-ARM build.
