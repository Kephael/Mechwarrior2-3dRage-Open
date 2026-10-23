# Geometry and material inspector

`src/viewer.cpp` is a C++20 / SDL2 software rendering inspection frontend for recovered
WTBO geometry, scenes, and material attributes. It supports both multi-colored wireframe mode
and shaded surface rendering with directional lighting and BattleTech material color tints.

## Render modes

The inspector supports three distinct render modes:
- **Mode 1 (Shaded, default)**: Triangulates convex polygons and performs camera-space depth sorting (Painter's algorithm) with screen-space back-face culling. Computes directional lighting using rotated vertex and face normals modulated by the face render mode (`render_mode()`: flat lit, flat unlit, textured, or canopy reflection).
- **Mode 2 (Shaded + Wireframe overlay)**: Renders shaded surfaces overlaid with structural wireframe edges in a darker tone, providing the classic 1990s CAD/simulation look.
- **Mode 0 / `--wireframe`**: Draws every polygon's indexed perimeter using the distinct multi-colored mesh part palette.

### Controls

| Input | Action |
|---|---|
| `1` | Switch to Mode 1 (shaded surfaces) |
| `2` | Switch to Mode 2 (shaded + structural wireframe overlay) |
| `3` / `W` | Switch to Mode 0 (pure wireframe) |
| `L` | Toggle directional sun lighting on/off |
| Left-click drag | Orbit camera (yaw and pitch) |
| Mouse wheel | Zoom in / zoom out |
| Left / Right arrows | Browse previous / next resource (mesh viewer only) |
| `R` | Reset camera to default view |
| `Esc` | Exit viewer |

## Command-line options

```sh
# View single mesh with default shaded rendering
./build/mech2 view extracted/MW2.PRJ MD1_HEAD.WTB

# Save headless screenshot of static assembled scene in shaded mode
./build/mech2 view-scene extracted/MW2.PRJ TIMBRWLF.BWD --screenshot docs/images/timbrwlf_shaded.bmp --mode 1

# Save headless screenshot of scene with shaded + wireframe overlay
./build/mech2 view-scene extracted/MW2.PRJ TIMBRWLF.BWD --screenshot docs/images/timbrwlf_shaded_wire.bmp --mode 2

# Save headless screenshot in classic pure wireframe mode
./build/mech2 view-scene extracted/MW2.PRJ TIMBRWLF.BWD --screenshot docs/images/timbrwlf_wire.bmp --wireframe
```

`options.screenshot` renders directly to a headless software surface without initializing SDL video
or requiring an active X11/Wayland display server.

## Visual outputs

![Timber Wolf shaded preview](images/timbrwlf-shaded.png)

![Timber Wolf shaded with wireframe overlay](images/timbrwlf-shaded-wire.png)

![Timber Wolf static wireframe](images/timberwolf-static.png)

![Aircraft static wireframe](images/aircraft-static.png)

## First-person mission view

`mech2 play` now loads the mission's included environment and PALG palette, binds
actual GPS placements and NPC chassis, and renders world coordinates from the
selected chassis `EYEO` node. The inspection camera's normalization/orbit is not
used in this path. The player's scene subtree is excluded from the world pass.
The default 960x600 framebuffer scales the 320x200 HUD coordinates by three.

```sh
./build/mech2 play extracted/MW2.PRJ AMY_SCN1.BWD TBR00STD.MEK --ticks 0 --screenshot scratch/cockpit-start.bmp
```

`--ticks 0` captures the initial placement without movement or firing. Screenshot
mode needs no display or audio device. Interactive F1 selects the cockpit border;
F2 selects the unobstructed HUD. These are frontend bindings pending milestone 7.
The framebuffer and SDL streaming texture are reused between frames.

Recovered camera, lighting and HUD details and remaining fidelity gaps are in
[cockpit observations](cockpit-rendering-observations.md). A headless screenshot of
the reconstruction is not an original-game reference capture.

## GPU renderer

Interactive `mech2 play` (and missions the shell starts) draw the play frame with Vulkan
when a GPU offers Vulkan 1.2 with descriptor indexing (`src/vulkan_renderer.cpp`). The
software rasteriser stays the reference: screenshots use it unless `--renderer vulkan` is
given, and `--renderer software` forces it for the window as well.

- **Deferred frames.** `SoftwareFramebuffer::begin_deferred` sends each triangle, with the
  ATI3DCIF state the software path applies, to a `FramebufferBackend`. CPU 2D drawing (sky,
  HUD, canopy, text) is collected as layers and composited in order before the next
  triangle. A read of a pixel no layer wrote, or of the whole frame or z-buffer, reads the
  GPU's work back once and the rest of that frame rasterises in software.
- **Same pixels.** Conservative rasterisation brings every touched pixel to the fragment
  shader, which re-evaluates the software rasteriser's edge functions, its inclusive -1e-5
  coverage test, interpolation, depth, shading and `sample_texture` rules with `precise`
  arithmetic and correctly rounded divisions. Frames match the software reference exactly;
  alpha blending may differ by one level because the blend unit rounds where the software
  truncates.
- **Depth.** D32 stores camera depth scaled by 2^-32, so read-back depths equal the software
  z-buffer bit for bit.
- **Textures.** All textures sit in one descriptor array indexed per triangle. Fetches index
  the `texture2D` array directly with `nonuniformEXT` (samplerless functions): wrapping the
  element in a `sampler2D(...)` constructor leaves the image operand without the NonUniform
  decoration, and drivers then use one lane's descriptor for a whole subgroup.
- **Vertex buffer growth.** The fragment shader reads its triangle from the vertex buffer
  bound as a storage buffer. When the buffer grows, the descriptor is rewritten because the
  helper reports the reallocation: a new buffer can reuse the destroyed buffer's handle
  value, and comparing handles missed it (VK_ERROR_DEVICE_LOST on the first AMY_SCN1 frame).
- **Read-back memory.** The buffer frames are read back through takes host-cached memory.
  The first host-visible coherent type is write-combined (on NVIDIA 0x6 comes before the
  cached 0xe), and the CPU's uncached reads of a 640x480 frame from it cost 80 ms. Headless
  runs read every frame back, since comparison runs draw a frame per update: an AI-pilot
  Amy playthrough with shots took 172 s on Vulkan before, 6.7 s after, and 37 s in software.

Frame cost on the AMY_SCN1 opening view, from `--run-seconds 10` (the `busy` time of
the report: simulation and frame without the 60 Hz pacing sleep, per pass):

| Build | Renderer | ms per pass |
|---|---|---|
| Release | Vulkan, RTX 5080 | 3.2 |
| Release | Vulkan, RTX 4080 | 4.0 |
| Release | software | 29.4 |
| Debug | Vulkan, RTX 4080 | 18.4 |
| Debug | software | 132 |

Settings:

```sh
MW2_VULKAN_DEVICE=1            # a GPU by index or by part of its name
MW2_VULKAN_VALIDATION=1        # enable VK_LAYER_KHRONOS_validation when installed
MW2_VULKAN_STATS=1             # every 120 frames: ms per frame, triangles, draws, layers,
                               # read-backs, submissions and texture uploads per frame
MW2_RENDER_TRACE=1             # with --renderer replay: report each read-back
MW2_RENDER_PROFILE=1           # mean ms per cockpit render phase, every 120 frames
./build-release/mech2 play extracted/MW2.PRJ AMY_SCN1.BWD MDG00STD.MEK --renderer vulkan \
    --ticks 900 --shot-interval 3 --shot-dir scratch/gpu --screenshot scratch/gpu/final.bmp
```

`vulkan_renderer_test` draws synthetic scenes through the software rasteriser, the software
replay backend and Vulkan, and requires identical frames (alpha blending within one level)
and identical depths; its textured-cell scenes grow the vertex buffer three times within
single draws. `original_gpu_frames` (`tests/gpu_frames_test.py`) plays the AMY_SCN1 combat
and map runs, the TNJ1SCN1 training course and the scripted mission suite's four AI-pilot
playthroughs (Amy and the Proving Grounds to the mission's success, a frame every 10 s) both
ways. Each run's output must be identical with either renderer, and a pixel may differ only
by one level upwards, the blend unit's rounding over the canopy glass (mode 7, alpha 210).
Both exit 77 (skipped) without a usable GPU.

Building the renderer needs the Vulkan headers and loader and `glslc` (shaderc); without
them, or with `-DMECH2_VULKAN=OFF`, CMake builds the software renderer only.
