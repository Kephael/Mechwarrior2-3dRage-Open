# Cockpit and rendering evidence audit

Target: original ATI `MW2.DLL` SHA-256
`c0509cefd31887301bd86ef8cca748211af224d9cce1a40cf87d2da6e942a739` and caller-owned
`MW2.PRJ`. Static observations use REA / Ghidra 12.1.2.
[rendering-ledger.json](../evidence/rendering-ledger.json) lists addresses,
Evidence IDs, export hash and limitations. Raw decompilation remains in ignored
`scratch/rea-rendering-audit.json`.

## Corrections to the incoming handoff

The handoff's statement that every formula was verified was incorrect. This
audit found reversed camera pitch signs, orthographic routines described as
perspective projection, invented CPIT instrument coordinates and damage colors,
and target readout routines described as radar. Passing portable tests would
not have established fidelity for those claims.

## Camera and polygon visibility

`FUN_1002e150` constructs native degree-based Euler transforms. Mode 0 is
implemented by `math::make_transform`. Positive native pitch points forward
downward: with no roll, forward is `(sin(yaw)*cos(pitch), -sin(pitch),
cos(yaw)*cos(pitch))`. `FUN_1002ea00` uses camera pitch, heading and roll,
then transposes the rotation using `FUN_1002e0d0`.

`FUN_10002370` sets vertical pixel scale to
`(resolution_height / resolution_width) * 1.3333334`. `FUN_1002e820` uses inclusive
viewport bounds, integer centers and integer half extents. Horizontal focal
length is `clamp(normalized_focal, 0.5, 16) * half_width`; vertical focal length
is horizontal focal times that pixel scale. Near distance is
`horizontal_focal * 0.5 + 1`. Original camera data at `0x10182438` initializes
normalized focal to 1 and far distance to 150000; its initial near value 64 is
overwritten by viewport projection setup.

`FUN_1002b270` divides prepared camera-space scaled X and Y by Z and
adds/subtracts the viewport center. `FUN_1002ec00` is the perspective sphere
culler installed by `FUN_10004620`. By contrast `FUN_10001000`, `FUN_10001220`
and `FUN_100014b0` belong to an auxiliary orthographic camera and cannot
establish the perspective pipeline.

`FUN_1002b370` rejects polygons with three or more vertices unless the sign bit
of `dot(world_vertex0 - camera_position, world_face_normal)` is set. It rejects
polygons whose vertices are all before the near plane or all beyond the far
plane and clips crossing edges. This prevents nearby unseen backfaces from
covering the world. The reconstruction depth buffer and AABB acceleration
are modern implementation choices.

The controlled replay `scratch/native-physics-rendering-replay.json` passes
875 original/modern comparisons: 564 existing physics cases, 281 Euler matrix
cases and 30 projection cases covering odd viewports and zoom clamps. Reviewed
original routines are executed with supplied arguments; the DLL entry point,
imports and original game renderer are not executed. The report pins the DLL,
harness and modern reference identities. This is original-routine validation,
not an original-game frame capture.

## CPIT, HUD and sprite placement

`FUN_1003e250` decodes five viewport rectangles and 15 instrument rectangles as
signed 16-bit X, Y, width, height and converts to inclusive runtime edges. It
then reads a final signed coordinate pair. Shipped CPIT viewport and reticle
values are zero; host viewport setup needs an explicit fallback. Instrument
positions must come from `CPIT:1`, not the handoff's fabricated list.

`FUN_1003e100` decodes five anchor pairs, three resource integers and 15 damage
rectangles. Its range check is 0..100, but these are not percent coordinates.
`FUN_1001b5c0` establishes that they contain raw X, Y, width, height relative to
the original paperdoll sprite. It divides by original sprite dimensions,
converts to 16.16 fractions (rounded half up) and maps them through
`FUN_10006980` into the displayed sprite pane. The sprite is centered in
instrument 2 (`DAT_101124c8`, CPIT `(258,145,52,34)`), not instrument 0, which has
no draw callback. HUD integer 0 at payload +40 is the paperdoll SHP ID: Timber
Wolf selects SHP 250 (40x43). The drawn variant adds `DAT_101791e8` (the
resolution index, except 1 at 512x384).

Native one-based zone mapping at `0x10180940` is
`[1,3,3,2,2,4,4,5,5,6,6,7,7,8,8]`: head, then pairs for center torso,
left torso, right torso, left arm, right arm, left leg, right leg. The handoff's
first-region center-torso mapping was wrong.

XYC bitmap headers contain signed width, height, X, Y. EGO is 265x49 at (32,38).
Monitor resources are `MON_01.RLE` through `MON_15.RLE`, all 111x91 at (209,1).
`MW2.DLL` never uses them: the XYC category entry `0x1018d9b8` (and its name
string `0x1018d9b4`) has no code reference, unlike CEL `0x1018d9b0`. The ATI
mission runtime composites no EGO, TOPLINE, BOTMLINE or MON artwork, so the
renderer no longer blits TOPLINE/BOTMLINE. Only `MW2SHELL.DLL` names the XYC
category.

## Damage display and logical colors

`FUN_1001b9b0` computes front/rear levels from packed maximum-capacity nibbles:

`level = clamp(15 - trunc(3 * (armor / armor_scale + internal) / capacity), 0, 15)`.

Zero capacity skips that channel. The worse channel remaps logical VFX color
6 to 3 for levels 1..11, to 11 for levels 12..15, or to 0 for a destroyed
zone (`flags & 0x2000`). `native_paperdoll_palette()` reconstructs this
calculation. Fixed RGB thresholds at 75% or 33% do not exist here.
`FUN_1002a860` initializes the VFX logical color map from the selected PAL's
indexed colors converted to RGB555. Palette selection therefore matters.

`FUN_10021110` renders selected-target identity and range; it is not radar.
The radar is the panel subsystem described below.

## Native cockpit instruments (`FUN_1001e3c0`, `FUN_1001e610`)

`native_hud.hpp/.cpp` reconstructs the instruments; `cockpit.cpp` supplies the
SHP/FONT resources, palette and 3D views through `NativeHudCanvas`.

**Layout.** `FUN_1001e3c0` creates 26 instruments (0x88 bytes, `FUN_10023700`)
from `PTR_DAT_10180c38`: `{surface 0x10178ab0, x0, y0, x1, y1}` at 320x200.
`FUN_1003e250` overwrites entries 0..14 from CPIT. `FUN_1001e330` turns each rect
into 16.16 fractions of 319/199 (`FUN_10006ac0`), multiplies by the window
extent with bit-15 rounding (`FUN_10006790`, an identity at 320x200) and scales
the per-instrument text origins `DAT_10180e40` by the pane (`FUN_10006980`).
Instrument +0x5c binds `+0x40 x0, +0x42 y0, +0x44 width, +0x46 height`.
Visibility `DAT_10112530` is 1 except instrument 1, and instrument 13 unless
config byte `+9`. `FUN_100023b0` picks the resolution index `DAT_101791e4`
(320x200, 640x480, 1024x768 within distance 7). HUD SHP and FONT IDs are base +
that index: FONT 1..3 are BASE6X7 variants and, for example, SHP 28/29/30 are
COMPASS, COMPASS6, COMPASSK.

**Callbacks and power state.** `FUN_1001e610` runs every frame for the player.
`DAT_101814a0` (TOGGLE_HUD) gates everything. Mover `+0xa0` is the power state:
2 runs every `+0x7c` callback and then `FUN_10022500`; 1 runs `+0x78`; 0 and 3 run
`+0x80`; 4 and 5 draw nothing. Only instruments 2 and 13 have `+0x78/+0x80`
callbacks. Instrument callbacks: 2 `FUN_10011c80`, 3..12 `FUN_1001eaf0`, 13
`FUN_100215d0`, 14 `FUN_10021110`, 15 `LAB_10017f40` (mission objectives), 16
`FUN_100181d0` (multiplayer messages), 17 `LAB_10018790` (AUTOPILOT when `+0xbc`
is 1 or 2), 18 `FUN_10018830`, 19 `FUN_10018930` (MASC, `DAT_101808d4`), 20
`LAB_100189a0`, 21 `FUN_10018a80`, 22 `LAB_10018af0`, 25 `FUN_100186f0` (kills).

**Colors and text.** `FUN_1005f8d6(i)` reads `0x1019461c`. `FUN_1002a860` fills it
from the mission PAL as RGB555, so every HUD color is a world-palette index.
`0x10179520` is the identity map, with glyph index 14 replaced by the text color
`0x1017953c`. BASE6X7 glyphs use only 255 (transparent) and 14.
`FUN_100614f9` advances by the glyph width. `FUN_1005f8f1` draws a shape at the
pane origin + (x, y) + (xmin, ymin), clipped to the pane.

**Weapons (`FUN_1001eaf0`).** After `FUN_1001df90`, instruments 3..7 show slots
0,2,..,8 and 8..12 show slots 1,3,..,9. The label is catalog `+0x50`, `"%s"` or
`"%s %d"` with the ammo `+0x20`. Record `+0x08` selects the color: 0 cooling 0xb,
1 ready 0xe/0xfe/3 for group 0/1/2, 2 streaming 0xe, 3 repeat 0xb, -1 destroyed
8. The selected record (`+0xac`) is outlined (`FUN_10006dd0`) in the same color.

**Gauges.** `FUN_1001c580` computes bar geometry from 16.16 pane fractions:
- Speed: frame color 10. The vertical bar `FUN_1001cb40` takes control `+0x08`:
  1/64 maps to the full 0.5538-height bar. Reverse (`+0x2f`) is half height,
  downward, in color 7. The text is `"%d kph"` = |`+0xf4..`| * 6.516 * 1.5, in
  color 6 and negated when `+0x2c` is negative.
- Heat: `+0x98` percent of the bar. Caps are color 3 around a color-7 (below half)
  or color-0xb middle. The label is "Shutdown..." or "Overridden" in 0xb when
  `+0x10c & 4`.
- dH/dT: (`+0x94` - ticks * `+0x9c`) << 10, filter shift 4. It is two-stage at
  0x300.
- Jets: `+0xc0` / 0x712.

`FUN_1003a500` filters `{value, target, shift}` with shifts 1/1/4/1.
`FUN_1001cc90`/`FUN_1001cb40` shade bars by quarter: color-1, color, color-1,
color-2.

**Damage MFD (instrument 2, `DAT_10184830`).** Modes:
- 0 off.
- 1 paperdoll: `FUN_1001b9b0` redraws the shape inside each zone pane, remapping
  only color 6.
- 2 HTAL: `FUN_1001bc20`. H/T/A/L labels; per-zone columns hang below 1/3 height
  at x fractions `0x2323,0x7373,0x5a5a,0x4141,0xaaab,0x9192,0xe1e2,0xc8c9` (HD, LT,
  CT, RT, LA, RA, LL, RL). Torso zones are split front/rear. Remaining armor is
  drawn in 0xf. Lost armor is color 3, or 0xb at or below 25%, or 0xf3 when
  destroyed. The scale is the largest initial front armor (`DAT_101809a0`, never
  reset; rear armor is ignored by a duplicated comparison).
- 3 rear view: heading + 180.
- 4 down view: pitch 90 from the object position.
- 5 ordnance camera.

Modes 3..5 render through `FUN_1001bfe0` at normalized focal 2.0, then add an
outline in color 6 and the VP_RER/VP_DWN/VP_WPN label shape. MFD_CYCLE wraps 1..5.
TOGGLE_HTAL, TOGGLE_REAR_VIEW, TOGGLE_DOWN_VIEW and TOGGLE_WEAPON_DISPLAY toggle
their mode with 0. TOGGLE_DAMAGE_DISPLAY toggles 1. TOGGLE_TARGET_DISPLAY cycles
`DAT_101813cc` 0..2. TOGGLE_HUD flips `DAT_101814a0`.

**Target camera (13) and text (14).**
- `FUN_100215d0` with no target fills the pane black and outlines it in 8.
- For a nav it draws VTGT_NP/VTGT_NR (`+0x24 & 0x20`).
- For a mech or object it renders the target alone (`FUN_10029eb0`) from 3 x
  radius along its bearing (power state 2 only). Without a scene object it shows
  NULLSEG (absolute SHP 0x5e).
- `FUN_10021110` labels the target: "Unknown" when `flags & 0x20` is clear and
  `0x100` is set, else the name or "Nav Point"/"Mech"/"Installation". The color
  is 0xe/10/6 by alliance, or 1/2 for navs. A designation shows "Out of range"
  or the contents text ("Contents unknown") for 362 ticks; `DAT_10180c2c` is
  zeroed by every `FUN_1001d840` validation.
- The range `"%3ldm"` (whole meters) or `"%2.2fk"` above 1000 m is a word-wrapped
  `FUN_10007040` paragraph starting at 1% of the pane. Its leading newline puts
  it on line two.

**Forward HUD (`FUN_10022500`).** All four parts are on by default
(`DAT_101814a4..b4`).
- Compass in instrument 24 (`FUN_10022dd0`): COMPASS at heading * (width/360),
  repeated one tape width away. The torso twist is a 1-pixel-per-degree bar
  (`FUN_1001cc90`, color 0xf). CMPMKR3 is the center.
- Bearing cues (`FUN_10022c20`): CMPMKR1 at the target bearing (heading-relative
  for navs, torso-relative otherwise), or CMPMKR2+CMPMKR4 when centered. CRTUP and
  CRTDOWN mark elevation within ±3. CRTRGHT/CRTLFT mark the turn, doubled beyond
  90. No cue is drawn without a target unless autopilot is 2.
- Reticle (`FUN_100229d0`, cockpit camera `DAT_10182984` only): drawn at the aim
  ray cut at convergence `+0xa0` (`FUN_10022f00`). RETICLE/RCLTGT for direct-fire
  weapons and RCLNOLK/RCLLOCK for projectile kind 3, switching to the lock shape
  inside min/max range with bearing and pitch within ±3. Guided weapons use
  RCLGLOC (`+0x10c & 0x80`), RCLPLOC (`0x8000`) or RCLNOLK. A weapon that is not
  ready uses RCLINOP.
- Target bracket (`FUN_10022af0`): four TGTGP corners at ±radius * focal / depth.
  Objects use half the radius, capped at half the viewport. Alliance 1 uses the
  E variants and 2 the N variants. Off-screen targets use TGTOFF* at the window
  edge (`FUN_100075a0`). Navs use TGTNP/TGTOFFF.
- Altitude in instrument 23 (`FUN_100225b0`): ALTTAPE offset by (y - clearance -
  20100) * height/232 * 0.01. ALTMKR2 marks the ground (object `+0x74`,
  `FUN_100105e0`). The target marker is CRTLFT, or CRTUP/CRTDOWN when clamped.

## Instrument damage, flicker and static (`FUN_1001e940`, `FUN_10002240`)

Instruments are self-dispatching 0x88-byte records (`FUN_10023700` stores its
own address at `+0x00`). The `+0x6c` method (`LAB_10023870`) stores `dx` in the
damage level word `+0x06`.

- `FUN_1001e940` (player only, `*ecx +4 == DAT_1017f0a8`) draws `FUN_1003b6f0(10)`
  for each of the 26 instruments and, below the threshold (2 for `edx` 0, 5
  otherwise), calls `+0x6c` with the level + 1. Its callers are the
  `FUN_10016bc0` critical cases at `0x100170b8`/`0x10017105` (`edx` 0) and
  `0x10017237` (`edx` 1). `native_damage.cpp` already makes those draws from the
  shared stream and emits `CockpitInstrumentDisabled`. `Simulation` now applies
  each event with `native_hud_damage_instrument`.
- `FUN_1001e5a0` (from the restart `FUN_100238a0`) calls `+0x6c` with 0 for
  every instrument. `init_mech` mirrors it. The flicker flags are not reset.
- Instrument 2 (`FUN_10011c80`, also reached from `FUN_10012000` in power state 1):
  - Modes 3..5 only, so the paperdoll and HTAL ignore the level.
  - Level 1: if `DAT_1017f7c4` is set, `RNG(10) < 7` clears it and the static is
    drawn. Otherwise `RNG(10) < 3` sets it and the mode draws normally.
  - Level 2 draws normally. Levels above 2 always show the static
    (`FUN_10011fa0`).
- Instrument 13 (`FUN_100215d0`, `FUN_10021a00`/`FUN_10021ac0`) does the same with
  `DAT_101813dc` and `FUN_100219e0`, in every target-view mode.
- The static is `FUN_1001ead0` -> `FUN_10002240(pane, 0, 0, 0)`. It plays animation
  record 0 of `DAT_101791f0`, whose records are
  `{state, frames, period, start, flags, shape, ptr}`.
  - On first use it loads SHP `+0x14 + DAT_101791e8` and takes `FUN_1005e417`
    (shape count) as the frame count.
  - The first draw stamps `start = DAT_1017ef94`. Each frame is
    `(now - start) / period`, clamped at 0.
  - Flag 1 plays once (state 1 then draws nothing), flag 2 holds the last frame
    (state 3) and flag 8 frees a finished record. Without flag 1 the frame wraps
    modulo the frame count.
  - A missing shape frees the record (`FUN_100021d0`).
- `FUN_10002120` creates the records from `ANM2` chunks: payload
  `{flags, period, kind == 1, shape >= 1}`, at most 7 records (`DAT_1017d290`).
  The tag at `0x1018e884` is `ANM2`. The `0x1018e880 + n` rows of
  [gameplay-observations](gameplay-observations.md) are off by one entry: `0x1018e880`
  is `GOFF`. The only `ANM2` in `MW2.PRJ` is in `MW2PIT.BWD` (BWD:2), the `PITF`
  document of every mech BWD: `{0, 18, 1, 181}`, a looping SNOWCLR static at 18
  ticks per frame.
- Radar (`FUN_10003290`): a nonzero instrument 0 level routes through `FUN_100043a0`.
  It reads the layout `+0x78 -> +0x08` animation index, which is -1 in both shipped
  layouts (`0x1017e228`, `0x1017e240`) and is never written. It therefore calls
  `FUN_100032b0` with no RNG draw and no static.
  - The reconstruction keeps that path: level 1 sets `DAT_1017d768` to
    `RNG(10) < (on ? 7 : 3)` and level 2 sets it.

The flicker draws use the simulation's `NativeRandomSequence`
(`CockpitRenderOptions::hud_random`). The original's HUD and damage share the
`DAT_1018dc14` ring, so render frequency affects the stream, as it does natively.

## Mission objectives (instrument 15, `LAB_10017f40`)

`DISPLAY_OBJECTIVES` (command 0x41, `FUN_10036440` case `0x1003691a` through the
index bytes at `0x10036e3c`) toggles `DAT_1018038c` and clears `DAT_10180388`.
`DAT_1018038c` starts at 0. Commands 0x42..0x49 (STARMATE menus) clear it.
`LAB_10017f40` draws, with FONT `DAT_101791e4 + 1`, from the instrument's text
origin (`+0x34`, `DAT_10180e40` entry 15 is `{0,0}`). It reads the player's team
`DAT_1013bdd0 + DAT_101807f8 * 0x3c0a` (the MTBL runtime of `NativeOrderSystem`):
- `"MISSION OBJECTIVES"` in color 6, underlined one font height below
  (`FUN_10006ea0` -> `FUN_1005ee13`).
- Rows by priority, with `h` the font height: y advances by `h + h/2`, rows 1,
  `h/2`, rows 2, `h/2`, rows 4, rows 0, `h/2`, rows 8.
- `FUN_10017a90` draws each visible order (`+0xae`, a 0/1 byte from `sete`) of that
  priority (`+0x3b`, MTBL `+0x2e`) on its own row:
  - The label is "Primary: ", "Secondary: ", "Tertiary: " (4 and others) or
    "Return: ", in color 6. With `DAT_101842dc` set and config `+10` clear, a lone
    visible secondary is labelled "Primary: ".
  - The text (`+0xe7`) starts at width("Secondary: ") in 0xe. Text of 32 bytes or
    more prints `+0xe7` truncated to 32, then `+0x107` on the next line.
  - The status (`+0x3a`) is right-aligned at `x1 - x0 - width`: "Successful" (5)
    in color 7, "Failed" (6) in 0xb, else "In progress" in 0xe.
- After `h + h/2`, a time line (team `+0x38`, jump table `0x100181b0`) in color 6:
  - 0: "Time Remaining: %s" of `(start + limit) * 181 - now` when `+0x0c > 0`, else
    "Elapsed Time: %s" of `now - start * 181`. The clock is `FUN_10017960`:
    `"%2.2d:%2.2d:%05.2f"` of hours, minutes and ticks * `1/181` (`0x1017b2f0`).
  - 2/3/4: "Successful at %s", "Failed at %s", "Out of time at %s" of `+0x08`, using
    `FUN_100179f0` `"%2.2d:%2.2d:%2.2d"`.
  - 1 and above 4 print an uninitialized stack buffer. The reconstruction draws
    nothing.

The repository's `MissionManager` is a prototype; the overlay reads `NativeOrderSystem`,
which mirrors the native table.

## Target MFD strings (`FUN_10021110`)

The label method `+0x58` (`LAB_100237d0`) copies 0x20 bytes to `+0x10`.

| Kind | Name | Contents | Loader |
| --- | --- | --- | --- |
| Mech | `DAT_10113e50[i] +0xe8` | `+0xfe` | `FUN_1003bb70` GPS (`0x1003d15f`, `0x1003d17a`): payload `+0x2e`, `+0x44` |
| Nav | `0x10117f14 + i*0x54 +0x04` | `+0x1a` | NAVP (`0x1003cc8c`): payload `+0x1c` |
| Object | `0x10113f40 + i*0x40 +0x14` | `+0x2a` | GT (`0x1003c921`, `0x1003c937`): payload `+0x18`, `+0x2e` |

- Every copy is `strncpy(0x16)` with byte 21 zeroed, so strings keep at most 21
  characters (`0x15` for the nav name).
- No loader writes the nav contents, so designating a nav shows "Contents unknown".
- In `AMY_SCN1` the enemy mechs are "Star1-Mech1".. with contents such as
  "Nv.Cpt.Franzen". The repository field `GpsUnitPlacement::pilot_name` is that
  designation text.
- Most GT records are "Structure"/"Structure".
- `Simulation` keeps these per mover/nav/object index and fills
  `NativeHudInput::target_name`/`target_contents`.

## Radar panels (config `+9`, `FUN_10003010`, `FUN_100032b0`)

The radar is not an instrument. With config byte `+9`, `FUN_1001e3c0` calls
`FUN_10003010`, which binds the layouts at `DAT_1017e5a8`:
- 1: small radar, window fractions `(1311,1311)-(17039,22282)`, copied into
  instrument 0's pane.
- 2: large radar, `(8520,0)-(57016,65536)`.
- 4: full-screen map.

Each layout holds range 200000 (min 50000, max 400000), a label origin and the
shape table `0x1017e0e8`. NEXT_RADAR_MODE (`FUN_10003c40`) cycles layouts 0..2,
where 0 is off. Zoom (`FUN_10003cd0`) halves or doubles the range and wraps at
the limits. RADAR_MAP_TOGGLE enters the map. `FUN_10003070`/`FUN_100041f0` draw
the radar before the instruments in power states 2/1.

`FUN_100032b0` draws the radar:
1. `FUN_10001000` sets an orthographic top-down camera at height `range` over
   the aim node, rotated by the heading for layouts 1/2, scaled to `range/width`
   units per pixel.
2. It renders the world without clearing the pane (`FUN_10001180(0)`).
3. `FUN_100039d0` draws the view cone at the torso twist (half angle
   atan2(1, normalized focal), color 1).
4. Nav markers RNP/RRNP (`FUN_100038a0`), the center marker SHP 178, and
   sensor-visible mechs and objects (`FUN_100035f0`: `+0x14 & 0x1400` and none
   of `0x4816`/`0x1e`) as RGPF/RGPE/RGPN by alliance.
5. The target (`FUN_100036f0`) as RTGTGP*/RTGTGT*/RTGTNP, or RTGTOFF* clamped to
   the edge.
6. The ellipse with radii w/2-1 and (w/2-1) * camera `+0x44` (`FUN_10007800`,
   color 2).
7. The label `"R: %3.1lfkm"` of half the range (`FUN_10003ae0`; `"m"` below
   100000 units).

Blips are drawn only inside that ellipse (`FUN_10007870`). The shipped
`MW2DIF.CFG` has byte 9 set, and its bytes 3..5 match the documented fall
damage/heat/difficulty uses of config `+3..+5`. The renderer therefore enables
the panels by default.

Approximations and gaps:
- The orthographic radar camera is rendered with a distant perspective camera
  (normalized focal 16).
- The edge clamps use the ellipse rather than `FUN_10007b20`'s integer form.
- Not reconstructed: the map layout 4 (`FUN_10004280`, `FUN_10026490`) and panel
  open/close interpolation (`FUN_100017e0`).
- Instrument 16 (multiplayer text, `FUN_100181d0`) is not drawn.
- The static uses `DAT_101791e4` as its resolution offset; the original's
  `DAT_101791e8` differs only at 512x384. The `ANM2` records are replayed into the
  HUD state on the first cockpit frame rather than at `PITF` load.
- The objectives' `DAT_101842dc` test uses `NativeHudInput::kills >= 0`. Config
  byte `+10` is an input that the play path leaves clear.

## Environment and parity limits

See [terrain-observations.md](terrain-observations.md) for corrected day/night
palette cycling, native vertex lighting and texture-derived sky/ground colors.
The old alleged fog thresholds are clock phase boundaries. `HRZM` controls a
horizon screen band, not a proven mountain mesh resource.

That band (`FUN_10064930`, an opaque gouraud fan) is unreachable in the shipped
binary. `FUN_10027930` clears `DAT_101824fc` for a textured sky, and
`DAT_10182504` for an untextured one, before the switch that needs both.

Night vision (INFRARED, `FUN_100083b0`) fades to PALG slot 12. Through
`DAT_101827a8` it gives every textured polygon (`FUN_1002bd20`,
`FUN_1002c630`/`FUN_1002c740`) the vertex color (0,255,8) in place of its
lighting. The software rasterizer does the same through
`SceneMaterialContext::light_color`.

Asset dimensions and decoded placement validate layout contracts and prevent
regressions. A reconstruction screenshot is useful for review but is not an
original-game reference. Whole-frame visual parity, full sky/backdrop texturing,
native fog and weather and the map/panel animations listed above require
further original runtime or call-site evidence. They
must not be marked complete from camera and framebuffer tests alone.
