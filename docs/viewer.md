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
