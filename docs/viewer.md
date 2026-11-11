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

## Modern displays

The original draws at 320x200, 640x480 or 1024x768 (`FUN_100023b0` picks the HUD's shapes
and fonts by size) and maps its 4:3 view onto whatever frame it has. The port adds modern
resolutions and widescreen as an extension; native and comparison frames are untouched.

- **Choosing a resolution.** `mech2 play` and `mech2 sim-main` take `--resolution WxH` (320x200
  to 7680x4320), `--fullscreen` (a borderless window over the whole screen) and `--windowed`.
  In the shell, Options > Combat Variables has two rows the original's picture left empty under
  CHUNKY EXPLOSIONS: RESOLUTION (a click steps through 640x480, 1024x768, 800x600, 1280x720,
  1280x960, 1600x900, 1600x1200, 1920x1080, 2560x1440, 3440x1440 and 3840x2160) and DISPLAY
  (WINDOW / FULLSCREEN). They are saved in `MECH2DSP.CFG` beside `MW2REG.CFG` in the save
  directory (`resolution=WxH`, `fullscreen=0|1`), not in the original's files, and every
  mission the shell starts gets them. The shell's own window grows to the largest whole
  multiple of its 640x499 that fits the resolution, or fills the screen, scaled in whole steps.
- **Changing it in a mission.** The in-game menu's GRAPHICS page gains Resolution and Display
  rows under the original's three (Esc, 2). They step with the digit, space or the arrows like
  the other rows; Accept applies them at once and Esc leaves them. A size that came from
  elsewhere (`--resolution`, an edited file) stays offered, ahead of the presets. A mission the
  shell started saves the change to `MECH2DSP.CFG`, where the shell and the next mission read
  it; a bare `play` keeps it for the run. The Resolution row holds the last chosen size, not the
  frame's: a window resized by hand keeps its row, and `--fullscreen` with no `--resolution` draws
  at the screen's size, while the row shows the default, until a row is changed.
- **Window and frame.** A window opens at the chosen size and the frame follows the window's
  drawable size (high-density displays get their own pixels). In fullscreen the frame renders
  at the chosen resolution and is scaled to the screen with its aspect kept (black bars when the
  shapes differ), in software and on Vulkan.
- **Widescreen view** (`CockpitCamera::set_modern_display`). The native mapping stretches the 4:3
  view over the frame (vertical scale `(h / w) * 4/3`, 0x10002370). With modern displays a frame
  that is not 4:3 gets square pixels: the focal length comes from its 4:3 part (the height's 4:3
  width, or the width when the frame is narrower), so 16:9 shows more to the sides with the
  same vertical view, and 5:4 more above and below. Culling uses the frame's own extents.
- **Near plane.** Natively the near distance is half the focal length plus one (`FUN_1002e820`),
  a focal length in pixels: 161 at 640x480, 257 at 1024x768, 961 at 3840x2160. The cockpit
  window frames are the player's REPR-4 model about 160 to 320 in front of the eye, so from
  1280x960 up that near plane cuts them away, as it still does with `--native-display`. The ATI
  edition draws only at 640x480 (its shell blanks the resolution row), so modern displays keep
  that frame's near distance at every size, scaled by the cockpit zoom like the focal length.
- **HUD** (`native_display_hud_mapping`). A frame that is not a native size lays the HUD,
  messages and in-game menus out for 1024x768 (640x480 when the frame has fewer than 768 rows)
  and draws each HUD pixel as a block of the frame's centred 4:3 part, nearest-neighbour:
  1920x1080 scales the 1024x768 HUD by 1.40625, 3840x2160 by 2.8125. Projected markers are
  mapped back into the HUD's coordinates, the target view renders at the frame's resolution,
  and the radar map at the HUD's.
- **When it applies.** The interactive window always uses it, as does any `--resolution`;
  `--native-display` turns it off (the original's stretched mapping and size-matched HUD).
  640x480 comes out the same either way, a 4:3 frame differs only by its near plane, and
  screenshots and comparison runs at 640x480 are unchanged.
- **Level of detail.** Models pick their level from the frame's focal length, as natively, so a
  larger frame shows finer levels further out. The level drawn is also the one kind-2 and
  kind-7 collisions use, as in the original at 1024x768.
- **Cost.** The frame's clear and the flat ground below the horizon go to the GPU as fills
  (`FramebufferBackend::fill`, below) rather than as a CPU layer the size of the frame, which
  at 3840x2160 had cost 13 ms of CPU and a 25 MB upload a frame. On an RTX 4080 a play pass
  (simulation and frame, `--run-seconds`) takes 1.7 ms at 640x480, 3.8 ms at 1920x1080 and
  4.4 ms at 2560x1440; the CPU's part of a 3840x2160 frame is 1.4 ms (`MW2_RENDER_PROFILE`).

## Modern controls

The original drives the cockpit through `INPUT.MAP` (held keys and the mouse cursor's position
as absolute torso angles) and `GAMEKEY.MAP` (commands, queued as keys are released). The port
adds a keyboard and mouse layout after MechWarrior 5: Clans as an extension
(`ModernControls`, `include/mech2/modern_controls.hpp`). It produces only the original's
inputs: INPUT.MAP actions held by name and analog positions moved in the control record
(`NativeInput::hold_action`, `move_analog`, `set_analog`), and GAMEKEY.MAP commands with their
key words, so the simulation sees nothing a keyboard could not have done.

- **Choosing it.** Options > Combat Variables has a CONTROLS row (MODERN / CLASSIC) in the gap
  under HEAT TRACKING; it is saved in `MECH2CTL.CFG` beside `MW2REG.CFG`, and every mission the
  shell starts reads it (a save directory without the file gets MODERN). `mech2 play` and
  `sim-main` take `--controls modern|classic`, `--controls-file MECH2CTL.CFG` and
  `--mouse-sensitivity X`. A bare `play` run and every headless run keep the original's
  controls unless `--controls modern` is given.
- **Changing it in the shell.** Options > Modern Controls edits the rest of `MECH2CTL.CFG`: the
  scheme, mouse sensitivity, invert mouse, throttle decay, weapon groups by kind and mouse turns
  legs step on a click, and a table lists every action with two inputs. A click on an input waits
  for the next key, chord, mouse button or wheel notch; a modifier alone binds as it is let go.
  The key goes no further than the wait, a held key is heard once, and losing the window's focus
  ends the wait. A chord made with a
  modifier key that has its own action is kept, and the line above the table says it will not
  fire with that key (Left Ctrl is the free look, so Ctrl+K takes Right Ctrl).
  An input bound elsewhere moves to the new action, and the line above the table says what it
  left. A right click clears an input and Escape cancels the wait (Escape stays the original's
  menu key). RESET DEFAULTS restores the table, ACCEPT AND EXIT saves, ABORT and Escape do not.
- **Changing it in a mission.** The in-game menu's MAIN MENU gains Controls, numbered after the
  original's rows (Esc, 6): Control Scheme, Mouse Sensitivity, Invert Mouse, Throttle Decay,
  Weapons by Kind and Mouse Turns Legs, kept by Accept and saved to `MECH2CTL.CFG` as the display
  rows are. They apply at once: the scheme changes under the open menu, and turning on the modern
  scheme or Weapons by Kind groups the weapons as a mission start would. Throttle Decay shows what
  Keypad + last left. The bindings are edited in the shell only. With the modern controls a key
  acts on its press and with the original's on its release, so a key down across a change to
  classic queues no second word. Control options on the command line last for the run, and the
  file stays as the shell saved it. Native frames and headless runs keep the recovered menu.
- **The mouse** is captured while the controls drive (relative motion, cursor hidden) and freed
  in the original's menu, a chat line, the death and mission-over prompts, and when the window
  loses focus. It moves the torso's twist and pitch targets 0.05 degree a count times
  `mouse_sensitivity`; the torso follows at its own response, as with any input. Pushed past
  the 'Mech's twist limit, the rest of a sideways move turns the legs (held `legs_pan_plus` /
  `legs_pan_minus` until the heading has turned that far; `mouse_turns_legs=0` turns it off),
  so 'Mechs with small or no twist can still aim by mouse.
- **The throttle** is one lever: W raises it and S lowers it 0.75 a second, through zero into
  reverse (the record's throttle with its reverse byte). It stops at zero until the key is
  pressed again. With THROTTLE_DECAY (Keypad +) it returns to zero when neither key is held.
- **Weapon groups.** The original puts every weapon in group 1 and fires a group once per press
  (`FUN_10040ff0`'s trigger latch). A held fire button presses its group again whenever one of
  its weapons is ready, with a frame's release in between; two held groups take turns. As a
  mission starts, and with M, weapons are grouped by kind: energy, then ballistic, then missiles,
  each kind present taking the next group (`weapon_groups_by_type=0` keeps the original's).
  SHIFT+1..3 still add the selected weapon to a group, and Enter still selects the next weapon.

| Keys | Action | Original function |
| --- | --- | --- |
| W / S | Throttle up / down (reverse below zero) | Record throttle and reverse byte |
| A / D | Turn left / right | `legs_pan_minus` / `legs_pan_plus` |
| X, Keypad 1..9, 0 | Full stop, 10%..90%, 100% | Record throttle |
| Keypad + | Throttle decay on / off | — |
| Space | Jump jets | `jumpjet_enabled` |
| C / F | Centre torso over legs / legs under torso | `torso_pan_reset` / FEET_TO_TORSO |
| Left Ctrl (held) | Free look with the mouse; released, look ahead | `pilot_pan`, `pilot_tilt`, their resets |
| Mouse left, 1 | Fire group 1 | `weapon_fire_group_1` |
| Mouse right, 2 | Fire group 2 | `weapon_fire_group_2` |
| Mouse button 4, 3 | Fire group 3 | `weapon_fire_group_3` |
| Mouse button 5, 4 | Fire the selected weapon | `weapon_fire` |
| Backspace | Group / chain fire | TOGGLE_GROUP_FIRE |
| M | Weapon groups by kind | — |
| R, T, Shift+T | Target at reticle, next, previous | TARGET_AT_RETICLE, NEXT_TARGET, PREV_TARGET |
| E, Q | Nearest enemy, friendly | TARGET_NEAREST_ENEMY, TARGET_FRIENDLY |
| Wheel, Mouse middle, Z | Zoom in / out, cycle 1x / 2x / 4x | `zoom_factor` |
| V | First / third person | COCKPIT_VIEW |
| N, H | Night vision, heat vision | ENHANCED_VISION, INFRARED |
| K, Shift+K | MASC, jettison ammunition | TOGGLE_MASC, JETTISON_AMMO |
| P | Power up / shut down | STARTUP_MECH / SHUTDOWN_MECH |
| G | Autopilot | TOGGLE_AUTOPILOT |
| Tab, Shift+Tab | Next / previous nav point | NEXT_NAVPOINT, PREV_NAVPOINT |
| ], [ | Radar zoom in / out | RADAR_ZOOM_IN, RADAR_ZOOM_OUT |

Every other key keeps its original meaning: Esc and the menus, F1..F12, I, O, U, B (the starmate
menu), the arrows, `,` `.`, `=` `-`, `` ` ``, `/`, `\`, `'`, `;`, Enter and the classic modifier
combinations. A modified key the original binds (SHIFT+1, Alt+P, CTRL+T) keeps that meaning;
otherwise modifiers are ignored, so SHIFT+W still drives. Left Ctrl is the free look rather than
CTRL, so CTRL combinations (CTRL+S, CTRL+F1..F8) take Right Ctrl; any modifier key bound to an
action of its own stops being a modifier the same way. CTRL+Q is the exception: it leaves the
mission with either Ctrl at any time, as the original's does (`FUN_10036440` case 0x59). CTRL+P
(Right Ctrl here) is the original's DUMP_GIF: it saves the frame as `mw2NNNN.888` beside the
save's mw2prm.cfg and the bar says "Image saved" ([input](input-observations.md)). An open
menu takes its own keys (a digit with the starmate menu up), and while the original's menu,
a chat line or a prompt owns the keyboard every key goes to it unchanged. Commands fire as
keys are pressed rather than released, and their key words still reach `FUN_100360a0`, so
cheat codes and a pending pause work.

`MECH2CTL.CFG` holds `scheme=modern|classic`, `mouse_sensitivity`, `invert_mouse`,
`throttle_decay`, `weapon_groups_by_type` and `mouse_turns_legs`, then one
`bind ACTION INPUT` line per binding; the shell writes the full table, and the file can also be
edited by hand for actions the table does not list by default. A file with no `bind` lines gets
the defaults; a table cleared in the shell is saved with `bindings=none`.
ACTION is a modern action (THROTTLE_UP, THROTTLE_DOWN, FULL_STOP, THROTTLE_10..THROTTLE_100,
THROTTLE_DECAY, FREE_LOOK, FIRE_GROUP_1..3, ZOOM_IN, ZOOM_OUT, CYCLE_ZOOM, TOGGLE_POWER,
DEFAULT_WEAPON_GROUPS), a GAMEKEY.MAP command in capitals or an INPUT.MAP action in lower case;
INPUT is a key (A..Z, 0..9, F1..F12, Keypad0..9, Keypad+, Space, Tab, LeftCtrl, ...) or
MouseLeft, MouseRight, MouseMiddle, Mouse4, Mouse5, WheelUp or WheelDown, with Ctrl+, Shift+
or Alt+ in front. Any bind line replaces the default table.

Headless scripts (`--input-script`) can drive the modern controls with `--controls modern`:
`<seconds> move DX DY` (mouse counts), `<seconds> wheel N`, and the mouse buttons by name
(`10.0 down MouseLeft`); each half second prints `modern t=... throttle=... pan=... tilt=...
heading=... look=... zoom=... shots=...`, which a timed interactive run (`--run-seconds`) also
prints as it ends. `tests/modern_controls_window_test.py` drives the interactive window on a
private Xvfb display through XTEST, and `tests/settings_window_test.py` drives the in-game menu's
rows through SimMain's hand-over and the shell's Modern Controls the same way (a bare Xvfb has no
window manager to honour fullscreen, so that row is checked to its setting and saved file).
`tests/fullscreen_window_test.py` checks fullscreen itself under a private `kwin_wayland --virtual`
with its own runtime directory and D-Bus session, so nothing reaches the desktop: KWin's scripting
reports the window's state and geometry, ScreenShot2 the composited pixels, and keys and the
mouse go in through KWin's EIS socket (`tests/eis_input.cpp`, built when libei is found). Its
screens are 3840x2160 at scale 1.45 and a second one at scale 1. It covers missions started
fullscreen on both renderers, the Resolution row, minimising and aiming while fullscreen, the shell
kept fullscreen through its mission and back, and the Fullscreen row with the window moved between
the two screens. Without KWin, kscreen-doctor, python-dbus or libei it is skipped.

## GPU renderer

Interactive `mech2 play` (and missions the shell starts) draw the play frame with Vulkan
when a GPU offers Vulkan 1.2 with descriptor indexing (`src/vulkan_renderer.cpp`). The
software rasteriser stays the reference: screenshots use it unless `--renderer vulkan` is
given, and `--renderer software` forces it for the window as well.

A discrete GPU comes first. Between equal GPUs a window goes to the one with a screen plugged
in (`VK_EXT_physical_device_drm` names the card, and its connectors' sysfs `status` says so),
because frames from any other GPU are copied across to reach the screen. Offscreen runs have
no window and take the first of the equals. `MW2_VULKAN_DEVICE` overrides all of this, and the
startup line `renderer: Vulkan on ...` names the GPU in use.

- **Deferred frames.** `SoftwareFramebuffer::begin_deferred` sends each triangle, with the
  ATI3DCIF state the software path applies, to a `FramebufferBackend`. CPU 2D drawing (sky,
  HUD, canopy, text) is collected as layers and composited in order before the next
  triangle. The frame's clear and flat rectangles of 4096 pixels or more go as fills
  (`vkCmdClearAttachments`, exact to the pixel) after the pending layer. A read of a pixel no layer wrote, or of the whole frame or z-buffer, reads the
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
