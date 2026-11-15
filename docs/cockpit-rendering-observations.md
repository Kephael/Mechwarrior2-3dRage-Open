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
overwritten by viewport projection setup. The world's `VIEW` chunk then replaces the far
distance (30000 to 260000, `0x1003bd10`; see [terrain](terrain-observations.md)).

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

**Resolution variants.** `FUN_100045a0` calls `FUN_100023b0` once per `SimMain`
with the display size `DAT_10178af4` `{w, h}`.
- It scans `0x1017d2a0` `{319,199}, {639,479}, {1023,767}` for
  `|x + 1 - w| + |y + 1 - h| < 7`. The threshold starts at 7 and drops to each match,
  so the closest entry wins and ties keep the first.
- A match writes the index to both `DAT_101791e4` and `DAT_101791e8`. Without a match
  both keep their previous values. Both are `.bss` (initially 0) with no other
  writer, so an unmatched size gets 0.
- Exactly 512x384 then forces `DAT_101791e8 = 1`. That size is 376 from 320x200 and
  224 from 640x480, so `DAT_101791e4` stays 0 there.
- `DAT_101791e8` offsets only the static (`FUN_10002240`, `0x10002284`) and the
  paperdoll (`FUN_1001b5c0` `0x1001b624`/`0x1001b669`, `FUN_1001b9b0`
  `0x1001b9c5`/`0x1001bbff`). Every other HUD shape and font uses `DAT_101791e4`.
- `FUN_10061df0`, `FUN_10062b60`, `FUN_10062da0` and the code at `0x10062edb` also
  read `DAT_101791e8`. They are not HUD instruments and are not traced here.
- The port evaluates both indices from the framebuffer size each frame:
  `native_hud_resolution`/`native_hud_variant`, `NativeHudLayout::resolution`/`variant`.
  This matches a single native call for a fixed window. A host size other than
  320x200, 640x480, 1024x768 (within 7) or 512x384 gets the 320x200 shapes and font,
  as natively. Modern displays (a port extension, [viewer](viewer.md#modern-displays)) lay
  the HUD out for 1024x768 or 640x480 instead and draw it scaled into the frame's 4:3 part.

**Callbacks and power state.** `FUN_1001e610` runs every frame for the player.
`DAT_101814a0` (TOGGLE_HUD) gates everything. Mover `+0xa0` is the power state:
2 runs every `+0x7c` callback and then `FUN_10022500`; 1 runs `+0x78`; 0 and 3 run
`+0x80`; 4 and 5 draw nothing. Instruments 2 and 13 have `+0x78/+0x80` callbacks;
the weapon rows 3..12 have a `+0x78` too (`FUN_1001ec70`, installed beside
`FUN_1001eaf0` at `0x1001e02d`). While powering up it draws the weapon's name alone
(`+0x10`, no ammunition, no selection box) in colour 0x0e, and only once the
instrument's `+0x08` is below the mission clock `DAT_1017ef94`. `+0x08` comes from
`DAT_10181068[i]` through `+0x50` (`0x1001e436`): 362 for the radar, 181 for most
instruments, and 543, 573, 603, 633, 663, 814, 784, 754, 724 and 693 for rows 3..12,
so the rows come up one at a time 3.0 to 4.5 s after the mission starts (later
power-ups show them at once). Only `FUN_1001ec70` reads `+0x08`. Instrument callbacks: 2 `FUN_10011c80`, 3..12 `FUN_1001eaf0`, 13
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
  downward, in color 7. The text is `"%d kph"`: `FUN_10018830` measures the velocity
  `+0xf4..+0xfc` with `FUN_1002f390` (`0x10018867`), the largest absolute component plus a
  quarter of the other two rather than the Euclidean length, multiplies the unrounded x87
  result by 6.516f (`0x1017b2f8`) and 1.5 (`0x1017b300`) and truncates (`__ftol`). It is in
  color 6 and negated when `+0x2c` is negative. Along an axis this is the true speed; on a
  45° heading it reads 11.6% low (71 kph for 8.24 units a tick), and about 14° off an axis
  3.1% high. See
  [gameplay-comparison.md](gameplay-comparison.md), "Speed readout on a diagonal heading".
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
- 5 ordnance camera: the tracked shot's record (`FUN_100440e0`, after `FUN_10044130` picks
  the latest shot when none is tracked) with its pitch cleared; without one the pane is
  filled black.

Modes 3..5 render through `FUN_1001bfe0` at normalized focal 2.0, then add an
outline in color 6 and the VP_RER/VP_DWN/VP_WPN label shape. Modes 3 and 4 hide the player's
own node for the view (`FUN_10010080` before, `FUN_100100b0` after; mover `+0x40`); mode 5
does not.

**Instrument views (`FUN_1001bfe0`).** Every such view, the target camera included, first
saves the 0x1c-word render block at `DAT_101824e0` and sets it up with `FUN_10011f50`:
`DAT_10182534` = 1 (affine texture coordinates) and `DAT_10182538` = 0xb00, the mask that draws
objects (0x300) and terrain (0x800) without their textures. `FUN_1001bfe0(pane, record, focal,
node)` selects the pane (`FUN_1002a7a0` sets the camera's viewport to 0, 0, width, height),
installs the record and focal, draws the whole world (`FUN_10029cb0`) or one node
(`FUN_10029eb0`), ends the ATI pass (`ATI3DCIF_RenderEnd`, so the view is a render pass of its
own) and restores the camera. The vertices it submits are relative to the pane; the viewport
state (16) holds the pane's rectangle and places them. MFD_CYCLE wraps 1..5.
TOGGLE_HTAL, TOGGLE_REAR_VIEW, TOGGLE_DOWN_VIEW and TOGGLE_WEAPON_DISPLAY toggle
their mode with 0. TOGGLE_DAMAGE_DISPLAY toggles 1. TOGGLE_TARGET_DISPLAY cycles
`DAT_101813cc` 0..2. TOGGLE_HUD flips `DAT_101814a0`.

**Target camera (13) and text (14).**
- `FUN_100215d0` with no target fills the pane black and outlines it in 8.
- For a nav it draws VTGT_NP/VTGT_NR (`+0x24 & 0x20`).
- For a mech or object it renders the target alone (`FUN_10029eb0`) from 3 x
  radius along its bearing (power state 2 only). A 'Mech is first put in representation 0
  (`FUN_100260a0(mover, 0)`), its full model, whatever its distance gave the main view. The
  view's `DAT_1018251c` is `DAT_101813cc == 1`: target display 1 is the image enhancement
  (black faces, coloured edges) and display 2 the plain model, untextured like every
  instrument view. Until 2026-11-09 the port took that flag for "lit", so display 1 drew a lit
  textured model and display 2 an unlit one, both at the main view's level of detail. When `FUN_1001daf0` finds no object
  record (a destroyed GT, whose record `+4` went to -1 in `FUN_10025350`, or a removed
  piece) it shows NULLSEG (absolute SHP 0x5e); a record without loaded geometry
  (`+0x6c` null, freed while hidden) shows NULLOBJ (0x5b).
- `FUN_10021110` labels the target: "Unknown" when `flags & 0x20` is clear and
  `0x100` is set (for an installation, the mission's `HTXT` text when there is one),
  else the name or "Nav Point"/"Mech"/"Installation". The color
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
  ready uses RCLINOP (0x6a, the gold broken circle). So does a 'Mech without weapons:
  `FUN_1003efc0` leaves the records past the MEK's weapons dead (`+0x08` = -1), and the
  original's training Firemoth shows RCLINOP throughout course 2. The port's empty HUD weapon
  records defaulted to ready and drew RETICLE until 2026-11-09.
- Target bracket (`FUN_10022af0`): four TGTGP corners at ±radius * focal / depth.
  Objects use half the radius, capped at half the viewport. Alliance 1 uses the
  E variants and 2 the N variants. Off-screen targets use TGTOFF* at the edge of
  the main view pane `0x10178ad0` (`FUN_100073e0`, below). Navs use TGTNP/TGTOFFF.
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

## Network state (instruments 16 and 25, config `+10`)

**`DAT_101842dc` is the network-session flag, not a kill switch.**
- Its only writer is `SimMain` `0x1000928d`: it is set to 1 when the session argument
  `[ebp+0x14]` is non-null. `DAT_10184320` becomes 1, or 2 when the session's `+4` is
  not 1.
- The config is then loaded from `MW2NET.CFG` (`0x1017f194`) instead of `mw2dif.cfg`
  (`0x1017f1b0`).
- `FUN_1003e510` copies the file into a 0x17-byte block. In single player it forces
  `+9 = 1` and zeroes `+0xb..+0x16`; in a network session it sets `+5 = 2` and `+1 = 0`.
- **Single player never sets it, so instruments 16 and 25 and the objectives
  relabel are network-only.**

**`DAT_1018484c` (network view).**
- `SimMain` `0x10009815` sets 3 (waiting for remote players). That needs a network
  session, bit 31 of `DAT_1017f118` clear, and `DAT_1017ef98` past the `DAT_1017f0ac`
  deadline, which the first pass arms at now + 0xb5. `0x100097e1` clears it when
  `DAT_1017f118` reaches 7.
- `FUN_100360a0` is the per-frame death/exit handler. When the player is destroyed
  (`DAT_101808e8`) and `DAT_10184320` is clear, it shows "Press CTRL-Q to exit..." and
  sets `DAT_1017f098` 0x71c ticks later. That is the single-player path, and it never
  touches `DAT_1018484c`.
- With `DAT_10184320` set, the deadline (0x43e ticks) sets one of two values:
  - Config `+8` (MW2NET.CFG byte 8 = 1) set: 2, "Press SPACEBAR to regenerate".
    Key 0x4f then restarts through `FUN_100238a0` and clears it.
  - Otherwise: 1, the tracking camera ("Press SPACEBAR to advance viewpoint", with
    `DAT_10182990` set). Key 0x4f there is `FUN_1002d1c0(1,0)`.
- `DAT_10182998` is the tracked mech slot. `FUN_1002ccc0` resets it to the player's
  slot `DAT_1017f0a8`, and `FUN_1002d1c0` cycles it.

**`DAT_101808e8`** is the player-destroyed latch. `FUN_1001b1a0` sets it at once for
power state 4, or 0x389 ticks after power state 5 begins. The restart
`FUN_100238a0` (`0x10023b39`) clears it.

**`DAT_10180388` (message target).**
- `FUN_10036440` cases 0x42..0x49 (`0x10036939`..`0x10036a6b`; index bytes
  `0x10036e3c`, table `0x10036d08`) clear `DAT_1018038c`.
- Networked, they set `DAT_10180388` to -1 (0x42) or 1..7.
- Otherwise 0x42/0x43/0x44 call `FUN_10062ae0(1/7/8)` and 0x45..0x49 do nothing more.
- DISPLAY_OBJECTIVES (0x41) clears it.
- While it is nonzero, `FUN_100360a0` routes keys to `FUN_10035ed0`, which edits
  `DAT_10117ec0` (cursor `DAT_10184844`):
  - Backspace deletes; Esc clears; printable characters append while the cursor is
    below 0x28.
  - CTRL-E/F (flag 0x100 with -1) pick enemy/friendly targets -3/-2.
  - Enter sends with `FUN_100330e0` and echoes `"%s: %s"` through `FUN_10002c00`.
  - Ported as `native_message_key`; see [network-observations.md](network-observations.md).

**Instrument 16 (`FUN_100181d0`).** It returns unless `+4` is set and either
`DAT_1018484c` or `DAT_10180388` is nonzero.
- `FUN_1001e610` calls it through `DAT_10112500 +0x7c` in every power state but 2,
  before the TOGGLE_HUD and state 4/5 tests. In state 2 it runs as one of the `+0x7c`
  callbacks.
- It uses FONT `DAT_101791e4 + 1` from the text origin (`{0,0}`), with `h` the font
  height.
- `DAT_1018484c` 1: `"Tracking: %s %s"` of mech `DAT_10182998` `+0xe8`. The second
  string is `"(dead)"` (`0x101804b8`) when mech `+0x14 & 6`, else `""` (`0x101804b4`),
  which leaves a trailing space. The color is 0xb when `FUN_10019400` (alliance
  `DAT_10113ac0[mech+8 * 0xe]`) is nonzero, else 0xe.
- 2: "Press SPACEBAR to regenerate, or CTRL-Q to exit." in 6.
- 3: "         Waiting for remote players..." (nine leading spaces) in 0xe.
- y then advances by `h + h/2` in every case.
- `DAT_10180388` -1:
  - "Communication" in 0xe, underlined in color 2 (`FUN_10006ea0`), then `h + h/2`.
  - With config `+10`: " [Enter] Send to all", " CTRL-F  Send to friendly mechs",
    " CTRL-E  Send to enemy mechs" and " [Esc] to abort", one `h` apart.
  - Otherwise: " [Enter] Send to all,    [Esc] to abort".
  - Then `h + h/2`.
- `DAT_10180388` 1..7:
  - The slot is `(n == DAT_1017f0a8) ? 0 : n`.
  - It returns, drawing nothing more, unless the slot is non-null with `+0 == 1` and
    `+0x15 & 0x48` clear.
  - "Communication to %s" (`+0xe8`), underlined in 2, then `h + h/2`.
  - " [Enter] to send,    [ESC] to abort", then `h + h/2`.
- Other nonzero values skip straight to the buffer.
- The buffer `DAT_10117ec0` is drawn in 0xe.
- `FUN_10006f40` boxes it in color 6 at the width of 40 'M's (`0x10180614`). It draws
  the lines y-1 and y+h+1 from x to x+W, and the columns x and x+W.
- `FUN_10006ea0` underlines a " " cursor (`0x10180640`) in 0xe at
  x = `FUN_10017a60(buffer)`. That x is the bare text width, without the origin.

**Instrument 25 (`FUN_100186f0`).** It draws `"Kills: %i"` of `DAT_1018034c` at the
text origin, in the current text color (0xe after the other instruments), when
`DAT_101842dc` is set, `DAT_1018484c == 0` and `DAT_101808e8 == 0`.

**Config byte `+10`.** It is read at three places:
- `FUN_1000a6a0` `0x1000a6d9`.
- `FUN_10017a90` `0x10017aea`, the objectives "Primary:" relabel.
- `FUN_100181d0` `0x100183e7`.

Each read is behind `DAT_101842dc`. Set, it offers friendly/enemy messages. Clear, a
lone visible secondary objective is labelled "Primary:", and `FUN_1000a6a0` ranks
players by the kill matrix `0x10177ed2`. That makes it the team-play switch
(inferred from these uses). Both shipped `MW2DIF.CFG` and `MW2NET.CFG` have byte 10 = 0;
`MW2NET.CFG` has byte 8 (regenerate) = 1.

Port:
- `NativeHudState::network`, `communication` and `message`.
- `NativeHudInput::net_view`, `tracked`, `player_slot`, `mechs`, `kills` and
  `config_10`.
- `Simulation::set_network` fills these from the network flow, score and config. Single
  player leaves them at their defaults.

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

Layouts 1 and 2 (`0x1017e3c8`, `0x1017e470`) hold range 200000 (min 50000, max
400000), the prefix "R: " and the shape table `0x1017e0e8`. Layout 4 (`0x1017e518`)
holds range 100000 (min 6250, max 100000), "Range: " (`0x1017e0c8`), sound 232 at
`+0x0c`/`+0x10`, the same shapes at `0x1017e198`, no ellipse or ellipse test
(`[0x1f]`/`[0x20]` 0) and the rectangle clamps `FUN_100073e0`/`FUN_10007490`
(`[0x21]`/`[0x22]`). Its labels sit at fractions (655,655) and (655,3277).
`FUN_10003010` starts with layout 0 current, layout 1 requested, previous 0.

**Layout state machine.** Commands only write the request `DAT_10178b88`:
NEXT_RADAR_MODE (`FUN_10003c40`) requests `(current + 1) % 3` while neither value
is above 2. RADAR_MAP_TOGGLE (`FUN_10003c90`, command 0x32) requests 3 from a panel
or 5 from the map. Zoom (`FUN_10003cd0`) acts on the current layout, including the
map, halving or doubling and wrapping at the limits. `FUN_100030b0` applies the
request to `DAT_10178b7c`:
- It first restores `DAT_101814a4/a8` from `DAT_1017d748/750` once a panel is
  current again after the map (`DAT_10178b04 == 4`, `DAT_1017d754` set).
- On the map, `DAT_101808e8` or player `+0x14 & 6` forces request 5. Only
  `FUN_1001b1a0` sets `DAT_101808e8`: power state 4 sets it once (latch
  `DAT_101808fc`, then `FUN_1001c110` and `FUN_1002d070(1)`); power state 5 first
  stores mover `+0x8c` = now + 0x389 (latch `DAT_10180900`), selects camera 4 until
  then and sets it from that tick on. `FUN_100238a0` (player restart) clears
  `DAT_101808e8`/`DAT_101808fc` but not `DAT_10180900`.
- 0..2 switch layouts, recording the previous one in `DAT_10178b04`.
- 3 installs `FUN_10003290` as the main view callback `DAT_1018253c` (saving the
  old one in `PTR_LAB_1017d744`), requests 4, plays sound 232 at volume 100
  (`FUN_10031960`) and calls `FUN_10030660(0x12, -1)`.
- 4 makes the map current and, once, saves the reticle and target-box flags and
  clears them; `DAT_101814a0` goes to `DAT_1017d74c`.
- 5 restores the main view callback, requests the previous layout, plays sound 232
  and calls `FUN_10030660(0x11, -1)` when `DAT_10182970 == 1` (`0x10003259`).
  `FUN_1002cde0` stores the frame's camera mode there (`FUN_1002d0a0`, i.e.
  `DAT_1018297c`; 2 without a player; `-1` from `FUN_1002d1c0`). `FUN_1002d070`
  replaces any requested mode with `DAT_1018298c` (initially -1, then 1) while
  `DAT_101808e8` is set. Mode 0 is the cockpit and 1 the external camera, selected by
  the camera command at `0x10036656` (which also leaves the map). The port has no
  camera commands, so `NativeHudState::camera_mode` follows only `FUN_1001b1a0` and
  the restart's `FUN_1002d070(0)`.

Each step takes one call, so entering costs two frames and leaving two more before
the flags return. `FUN_10003070` (power state 2) sets `DAT_10178afc` to 4 and
runs `FUN_10003290` for a panel, or only `FUN_100030b0` when the map has a pending
panel request. On the map the main view runs `FUN_10003290` every frame, so the
map replaces the 3D view whatever the power state.

**Map (`FUN_100032b0` with layout 4).** The camera record is the aim node at height
`range` (absolute y), heading 0 and pitch 90. `FUN_10001000` gets `range -
DAT_1017d758` as its fourth value when that is negative. The map then:
1. Installs `0x10003d40`/`0x10003d90`/`0x10003f70` in `DAT_10182540/548/54c`.
2. Runs `FUN_10026490` (per-object LOD) in camera mode 6, which keeps the player's
   own mech.
3. Fills the pane with `DAT_10182728` = 0xef (set only by `FUN_10027b60`) and
   renders without clearing (`FUN_10001180(0)`, below).
4. Draws the view cone at heading + torso twist with `FUN_10007490`, unless player
   `+0x14 & 0x16`.
5. Draws nav markers and the target clamped to the rectangle. `FUN_100034c0`
   skips the center marker and `FUN_100035f0` contacts on the map.
6. Draws `"%s%3.1lf%s"` "Range: " and, from `FUN_10003ae0`, `"%s%3.1lf"`
   "Bearing: " with the heading wrapped to 0..360. Both need `DAT_10178afc == 4`
   and `DAT_1017d740 < 2`.

The hooks act on the geometry node code at `+2`, which `FUN_10040ac0` copies from
OBJ `+0x34` (`SceneObject::flags` low word; AMY_SCN1 terrain is 0x0800, targets
0x04b0/0x04c0, dummies 0x0070, mech parts 0):
- `0x10003d40` skips kind 0x100 (mechs, `+0x14` indexes `DAT_10113e50`) when the
  mech has `+0x14 & 0x16`, and other nodes with subtype 0x30 or 0x70.
- `0x10003d90` recolors faces from table `0x1017e1f0`
  `{14,10,6,15,11,245,2,3,249,255,240,1,2,0}`:
  - 0x100: `[alliance]` (`FUN_10019400`); 0x200: `[3 + alliance]` (`FUN_10019420`).
  - 0x400: `[6]`. Subtypes 0x40/0x50/0x80: `[7]/[8]/[9]`. Each is ORed with 0xf0
    when `DAT_10182528` is set.
  - Subtypes 0x10/0x20/0x60 keep the face.
  - 0x800 and everything else become `0x4000 | ((attr & 0xf00) >> 4)`, or `[10]`
    for 0x3000 sprite faces.
- `0x10003f70` draws class 0 as a color-0 fill plus a `0x2000` outline in the
  face color, class 0x3000 through `FUN_1002a530(..., -1, 1, clip)`, class 0x4000
  through `FUN_10004020` and everything else through `FUN_10026b30`.
- `FUN_10004020` is a Gouraud polygon (`FUN_10064930`) whose vertex color is
  palette `shade | (attr & 0xf0)`. `FUN_100040d0` computes the shade as
  `ftol((range - ftol(depth) - DAT_1017d758) / DAT_1017d760 * 16)`, clamped to
  0..15. `FUN_1003bb70` stores PLNT +36/+40 in `DAT_1017d75c/758` unless both are
  zero (defaults 6400/0), and `FUN_10003010` subtracts 1000 from the start and
  stores the span in `DAT_1017d760`.

**Panel transitions.** A transition is a state `{active, previous, elapsed}` with
data `{duration, A, B, out}`. `FUN_10001610` arms it. `FUN_10001700` returns A on
the first call, then lerps both axes with `t = (elapsed << 16) / duration`
(`FUN_10001620`, rounded on bit 15) and returns B once when `t` reaches 0x10000.
`FUN_100017e0` is staged:
- Forward, it moves x with `2t` while `t < 0x8001`, then y with `2(t - 0x8000)`.
- In reverse, it moves y then x.

Users:
- Layouts 1/2 share state `0x1017e2b8` with 181 ticks, A the pane center and B the
  whole pane (`FUN_10006840`).
  - `FUN_100041f0` (power state 1) sets `DAT_10178afc` 1. On a change it arms the
    transition and draws the radar into the moving rect (`FUN_10004140`), then
    normally.
  - `FUN_10004460` (power states 0/3) sets 3, collapses B to A and then draws
    nothing.
- Instruments 2 and 13 use the staged form through `DAT_10180ff0` (181 ticks,
  center to whole pane), keyed on `+0x3c`, the power state of their last call.
  - `FUN_10012000`/`FUN_10021a00` (`+0x78`) open on power-up and then draw normally.
  - `LAB_100120d0`/`FUN_10021ac0` (`+0x80`) close on power-down and then draw
    nothing.
  - Instrument 2 animates only in camera modes 3..5; instrument 13 only when
    `DAT_101813cc` is nonzero.
- Layout 4's own data `0x1017e398` (543 ticks) is used only by the damaged-map
  glitch `FUN_10004280` below. `FUN_10002ee0` converts A `0x1017e340` (0x599a..0xa666)
  and B `0x1017e358` (0..0x10000) in place, once: `FUN_100069f0` scales x by 319 and
  y by 199 (rounded on bit 15), then multiplies y by camera `+0x44` * 1.2
  (`DAT_1017b048`, truncated). `FUN_10006bc0` centres the result at
  `((DAT_10178aac - width - 2) / 2, (DAT_10178aec - height - 2) / 2)`. The rects stay
  in 320x200 units: at 640x480 A is (271,203)-(366,273) and B (159,119)-(478,357).

`FUN_100032b0` draws the radar:
1. `FUN_10001000` sets the orthographic camera from the record {aim x, `range`, aim z,
   yaw, 90, 0}. The yaw is `+0x60` for layouts 1/2 and 0 for the map. The fourth
   value (camera `+0x40`, far) is `range`, or `range - DAT_1017d758` when that start is
   negative (-1000 by default).
2. Only on the map (layout 4) does it render the world, without clearing the pane
   (`FUN_10001180(0)`; `0x100033de` skips it for layouts 1/2).
3. `FUN_100039d0` draws the view cone: torso twist `t` wrapped to 0..360, half angle
   `FUN_1002f180(1, camera +0x18)`, end points `[0x22](90 - t ∓ half)`, color 1, from
   ((x1-x0+1)>>1, (y1-y0+1)>>1) of the pane.
4. Nav markers RNP/RRNP (`FUN_100038a0`), the center marker SHP 178, and
   sensor-visible mechs and objects (`FUN_100035f0`: `+0x14 & 0x1400` and none
   of `0x4816`/`0x1e`) as RGPF/RGPE/RGPN by alliance. Each is drawn only when
   `FUN_100014b0` reports it visible and `[0x20]` (`FUN_10007870`) accepts it.
5. The target (`FUN_100036f0`) as RTGTGP*/RTGTGT*/RTGTNP, or RTGTOFF* at `[0x21]`.
6. The ellipse `[0x1f]` `FUN_10007800`: `FUN_1006003a` at (w>>1, h>>1) with radii
   w/2-1 and ftol((w/2-1) * camera `+0x44`), color 2.
7. The label `"%s%3.1lf%s"` ("R: ", half the range, "km"; `"m"` and x0.01 below
   100000 units) from `FUN_10003ae0`, only while `DAT_10178afc == 4` (and, on the
   map, `DAT_1017d740 < 2`).

Layouts 1/2 bind `[0x1f..0x22]` = `FUN_10007800`, `FUN_10007870`, `FUN_100078f0`,
`FUN_100079f0`; the map binds 0, 0, `FUN_100073e0`, `FUN_10007490` (`.data` `+0x7c..+0x88`).
The shipped `MW2DIF.CFG` has byte 9 set, and its bytes 3..5 match the documented
fall damage/heat/difficulty uses of config `+3..+5`. The renderer therefore enables
the panels by default.

**Orthographic render (`FUN_10001000`, `LAB_100013a0`, `FUN_10001220`).**
`FUN_10001000` copies the pane `DAT_100e4d60[index]` and sets:
- `DAT_10179844` = range / (x1 - x0 + 1) world units per pixel.
- `DAT_10179850/54` = ∓range/2 and `DAT_10179858/5c` = ±(y1 - y0 + 1) * scale / 2.
- `FUN_1002a7a0` the viewport (0, 0, w-1, h-1) and `FUN_1002e820` the centre
  (w>>1, h>>1) and near `+0x3c` = `+0x18` * max(1, w>>1) * 0.5 + 1.
- Camera `+0x8c` = 1 and `+0x90` = `+0x44`; `FUN_1002e640` builds the rows: right
  `DAT_10092f58..60` (x `+0x8c`), up `DAT_10092f64..6c` (x `+0x90`), forward
  `DAT_10092f70..78`.
- It installs `FUN_10001220` (node cull) and `LAB_100013a0` (projection) in
  `DAT_10182540/44`; `FUN_100011b0` restores them and the camera afterwards.

`FUN_10001220` culls a node whose `+1 & 0x10` is set (1), then tests its bounding
sphere (`+0x34..+0x40`; see below) and stores its forward depth in `DAT_100e4ea4`:
4 when depth + r < `+0x3c`, 5 when depth - r > `+0x40`, 6 when |right . d| - range/2
exceeds r and 7 when |up . d| - h * scale / 2 does (the up row unscaled by `+0x44`). The
rows are `FUN_1002e640`'s copies of camera `+0x4c..+0x6c`: right `DAT_10092f0c..14`,
up `DAT_10092f18..20`, forward `DAT_10092f24/2c/30` (= `DAT_10092f70..78`). `FUN_1002ac80` gives each
vertex x = right . d and y = (up . d) * `+0x44`; `LAB_100013a0` maps it to integer
pane coordinates (ftol truncates):
- sx = (w>>1) + ftol(x / scale).
- sy = `DAT_10092efc` - ftol(y / scale) - `DAT_10092f34` - `DAT_10092f28`, i.e.
  (h - 1) - (h>>1) - ftol(y / scale). The perspective callback `FUN_1002b270` uses
  (h>>1) instead, so for even h the map centre row is one higher.
- Outcodes: 1 left of 0, 2 right of w-1, 4 above 0, 8 below h-1.

`FUN_100014b0` projects blips the same way. It returns visible only when the depth
sign bit is clear and the point is inside the viewport.

**Geometry node words.** `FUN_10040ac0` passes OBJ `+0x32` (`SceneObject::selector`)
to `FUN_1003fcd0`, which stores it in `DAT_1018e8e4`. `FUN_10029250` creates each node
with `+0 = DAT_10182710 | 0x8000` (`DAT_10182710` is never written: 0), and
`FUN_10040460` applies `FUN_100295f0`: `+0 = (+0 & ~0x10f) | (sel & 0x10f) | 0x8000`.
The port carries this as `SceneObject::node_word` (`native_node_word`). Shipped OBJ
`+0x32` values are 0 (13331 records), 1 (199), 2 (365), 3 (4) and 4 (436); none sets
0x100. Runtime bits:
- 0x1000 (`+1 & 0x10`) is the hidden flag. `FUN_1000e3e0` sets it and relinks the node
  from the visible list `0x100712c8` into `0x100712b0`; `FUN_1000e420` clears it and
  relinks at the head. Callers include `FUN_10010080` (recursive object hide),
  `FUN_10026160` (subtype-0x70 parts of GPS models) and `FUN_100260a0`.
- 0x800 marks type-4 nodes (`FUN_1000e390`, `FUN_1000e270`), and `FUN_10029840` clears
  0x200. Neither affects drawing.

**Draw queue (`FUN_10029cb0`, `FUN_10029da0`).** `FUN_10029cb0` resets the arena
(`FUN_10025b90`) and walks `DAT_1017f6a0` (= `0x100712c8`). `FUN_1000e520` links
nodes at the head, so the walk sees the newest node first. For each node that the hook
`DAT_10182540` passes, `DAT_100e4ebc` takes its word. A node without 0x100 runs
`FUN_10029b30`, and the walk stops when `DAT_100e4ea8` is clear or `DAT_10182718`
reaches `DAT_1018271c`. A node with 0x100 is queued whole at `DAT_100e4ea4`, without
a capacity check. `FUN_10029b30` picks a LOD and clears its vertex `+0x24/+0x28 & 4`
caches, then runs `FUN_1002b370` on each face until `DAT_100e4ea8` clears.

`FUN_1002b370`:
- It back-face tests against the camera point: the polygon is drawn when (vertex 0 − eye) · face
  normal is negative. That normal is not the one stored in the WTBO face record. `FUN_1003fce0`
  copies the negated record normal (+6) into the face, but as the load finishes `FUN_100294f0`
  runs `FUN_10028ed0` on every face and replaces it from the vertices (`native_face_normal`):
  - a triangle takes `FUN_1002f470(v0, v1, v2)`, the unit (C − B) × (B − A);
  - a larger polygon takes its longest edge A → B by `FUN_1002f390` (the first one, walking
    v0 → v[n−1] → … → v1 → v0), then each other vertex C from the last back, keeping the normal
    of the largest truncated cross product (`__ftol`) and stopping at one of 17 or more;
  - fewer than 3 vertices, or no edge with length, keep (1, 0, 0).

  The vertices are the object's scaled ones: `FUN_1003fce0` stores each through `FUN_10029300` as
  scale × record + offset (`DAT_1018e8d8`..`e0`, `DAT_1018e8cc`..`d4`) before `FUN_100294f0`
  runs. So an unevenly scaled object's faces have the normals of the placed faces
  (`native_face_normal`'s `scale`, applied by `load_scene` and `load_world_scene`). Silent
  Thunder's TLAMTNWA mountains stand at (2, 1, 2): until 2026-11-09 the port tested them against
  the unscaled planes, twice as steep, and dropped the slope a 'Mech was climbing. The vertex
  normals are stored negated and unscaled.

  Of the 149,945 shipped faces of 3+ vertices, 148,447 store a normal that agrees with their
  winding and 1,402 one against it (298 meshes: the scrolling-ground tiles, many weapon and
  explosion effects, `T_1LINE`); 82 are zero-area triangles, whose 0/0 normal draws nothing. Until 2026-11-07 the port tested the stored normal, so those faces were culled from the
  side the original draws them. `T_1LINE` is the course stripe of the Clan Wolf slalom (training
  course 2): its stored normal points down and its winding up, so the port drew no stripes on
  the course. Test: `assets_test` (the rule, and the counts over `MW2.PRJ`).
- It rejects polygons whose vertices are all nearer than `+0x3c` or all beyond `+0x40`.
  It clips the near plane with `FUN_1002ad40`, interpolating from the nearer vertex.
- It drops polygons that lie wholly outside one edge.
- It keeps more than two clipped vertices, or any for faces of fewer than 3.
- The projection callback accumulates every vertex's outcode. A 21st vertex is not
  kept and clears `DAT_100e4ea8`.
- The key comes from the clipped depths (`+8`; intersections are at `+0x3c`) under
  `DAT_100e4ebc`:
  - bit 2: the float sum divided by the count;
  - else bit 4: the minimum from 3.4e38 (`0x7f7fc99e`);
  - else the maximum from 0;
  - bit 1 then adds 2^28 (`0x1017b6e0`).
- The polygon is queued while `DAT_10182714 < DAT_10181eb4`; otherwise
  `DAT_100e4ea8` clears. A queued polygon with 2+ vertices increments `DAT_10182718`.

`FUN_10004620` calls `FUN_10025af0(320, 3000)` and sets `DAT_1018271c` = 0xaf0 (2800).
This gives 3000 entries (`DAT_10181eb4`) and a 320 KiB arena `DAT_10181ea8`
(`DAT_10181eb8`):
- Polygon records (`FUN_10025be0`: 0x10 bytes, then 4 bytes a vertex) grow from the bottom.
  A record whose end + 0xc8 reaches the top clears `DAT_100e4ea8` but is still queued.
- Screen vertices (`FUN_10025bb0`: 0x3c bytes) grow down from the top, which starts
  0x30 below the end. A vertex clears the flag when the old top - 0x104 is at or below
  the bottom.
- `FUN_1002ac80` takes one vertex per node vertex on first use in a `FUN_10029b30` call.
  `FUN_1002ad40` takes both end points and one new vertex per crossing.

`FUN_10029da0` quicksorts the queue with `FUN_10029c20`. The pivot is the first entry.
The left scan runs while key > pivot, and may read past the range when the pivot is the
minimum; the pass still ends there. The right scan runs while key < pivot. It swaps
while j > i, then puts the pivot at j, recurses left and loops right. The sort is
descending and unstable.

`FUN_10029da0` then copies the entries into `DAT_10181ea0`:
- It expands each node entry in place while `DAT_100e4ea8` holds, with the
  `DAT_100e4ebc` left by the last node walked, not the node's own word. It stops if
  the flag clears, and otherwise sorts only the expanded part.
- It stops after any entry once `DAT_10182718 >= DAT_1018271c`. The count is not reset,
  so a walk that hit the limit draws only the first sorted entry (`0x10029e61`).

`FUN_10029fa0` draws the result through `DAT_1018254c`. Nothing is depth tested:
`ATI3DCIF_ContextSetState` is only called with states 1..0x10 (no Z compare or Z
mode). Layouts 1/2 keep the default `DAT_10182548/4c` (normal face lighting and
materials); the map replaces them as above.

The port implements this in `native_sort_key`, `native_queue_sort`,
`NativeDrawQueue` and `native_draw_order`, which `render_ortho` drives. Its node list
is `Scene::objects` in reverse, with the head-LOD sphere and the hooks above. Hidden
objects, hidden subtrees and subtype-0x70 GPS parts are never walked (the 0x1000
list). The map culls through `native_map_culled` and then `cull_sphere`.

The node sphere comes from `FUN_10028d20` over the head LOD's local (scaled) vertices.
The centre is the AABB midpoint and the radius the largest distance from it.
`FUN_10029840` moves the centre to world space. The port uses the first WTBO and the
following ones without 0x1000, since `FUN_1003fce0` merges those into the same LOD.

**Main view.** `FUN_1001bfe0` and `FUN_10001180` both call `FUN_10029cb0(DAT_1017f6a0)`.
The perspective view therefore uses the same queue, keys, limits and painter's order,
with `FUN_1002ec00` as the hook. `FUN_1002ec00` also rejects nodes beyond far +
radius by squared distance, and `0xa0` parts while `DAT_10182988` is set. The port's
main view keeps its depth buffer and deferred translucent sort. That renderer resolves
overlap by depth rather than queue order, so changing it to painter's order would
change every frame without separate per-frame evidence. It is left unchanged.

**Textures under the orthographic projection.** Neither `LAB_100013a0` nor
`FUN_1002b270` writes a 1/w; both write only `+0xc/+0x10` (screen) and `+0x1c/+0x1d`.
`FUN_1002bd20` derives w itself from the screen vertex:
- With `param_6` set and `DAT_10182534` clear, w = camera `+0x8c` / depth (`+8`),
  s = u * w / width and t = v * w / height.
- Otherwise w = 1, s = u / width and t = v / height.

`FUN_10001000` sets `+0x8c` = 1, and the depth is the true forward distance. Native
therefore does not map affinely under the orthographic camera: classes 5, 9 and 0xb
weight their UVs by 1/depth across a polygon whose corners lie at orthographic points.
Classes 6 and 0xa set `DAT_10182534` = 1 around the call (`0x10026d0e`, `0x10026e4a`)
and are affine, as are 7 and 8 (`param_6` 0). `DAT_10182534` is otherwise the texture
perspective option (`0x10062a00` stores `value == 0`). `FUN_10011f50` forces it to 1
for some instrument views; the radar path does not call it. The port takes the option
as on.

`render_ortho` passes the integer pane points with each vertex's depth to
`SoftwareFramebuffer::rasterize_screen_polygon`, which applies the `FUN_1002bd20`
rules. The radar/map dispatcher treats classes 6 and 0xa as affine. The main view
retains its prior perspective behavior by request; its fidelity correction is deferred.

**Range ring (`FUN_10007800` -> `FUN_1006003a`).** `FUN_1006003a(pane, cx, cy, a, b,
color)` with a or b zero draws the `FUN_1005ee13` line (cx - a, cy - b)..(cx + a,
cy + b). Otherwise it clips to the pane's edges clamped to 0..buffer max, and the
centre is (cx + pane x0, cy + pane y0). The algorithm uses unsigned 32-bit `mul`
products and signed tests:
- Set a2 = a², b2 = b², px = 0, py = 2a2 * b and d = (a2 >> 2) + b2 - a2 * b.
- While px - py < 0: plot the four points (±x, ±y). If d >= 0, decrement y, subtract
  2a2 from py and subtract py from d. Then increment x, add 2b2 to px and add px + b2
  to d.
- Then add ((t >> 1) + t - px - py) >> 1 to d, with t = a2 - b2 and arithmetic shifts.
- Repeat until y < 0: plot the four points. If d < 0, increment x, add 2b2 to px and
  add px to d. Then decrement y, subtract 2a2 from py and subtract py - a2 from d.

`native_vfx_ellipse` returns the points in this order, including duplicates on the
axes. The radar plots them through `NativeHudCanvas::pixel`.

**Edge and cone points.**
- `FUN_100073a0` divides b / a into a float slope unless |a| < 1e-7 (`DAT_1017b04c`);
  eax is then 1 and the slope local is left uninitialized.
- `FUN_100073e0` (map `[0x21]`, and the forward HUD on `0x10178ad0`) measures
  dx = hx - x, dy = hy - y from hx = (x1-x0+1)>>1, hy = (y1-y0+1)>>1. Its flags are
  bit 0 for dx >= 0, bit 1 for dy >= 0 and bit 2 for the `FUN_100073a0` return
  (dx = 0), and it calls `FUN_100075a0` with the slope dy/dx.
- `FUN_100075a0` compares the slope with r = hy/hx (cases 0/3) or -r (cases 1/2) and
  returns (2hx, hy + ftol(hx*m)), (hx ± ftol(hy/m), 0 or 2hy), and so on. Case 5
  returns (hx, 2hy), case 7 (hx, 0), and cases 4/6 (0, 0). Only cases 5/7 can follow
  an uninitialized slope from `FUN_100073e0`, and they do not read it. The far edges
  are 2hx/2hy, one past the last pixel for even extents.
- `FUN_10007490` (map cone) wraps the angle to A in 0..360 with flags bit 0 for
  90 <= A <= 270 and bit 1 for A <= 180. It sets bit 2 when the table cosine
  `FUN_1002f090(A + 90)` is below 1e-7, and the slope is
  -(`FUN_1002f090(A)` * `+0x44`) / cos.
- `FUN_100079f0` (layouts 1/2 cone) uses the same flags and calls `FUN_10007b20` with
  theta = `FUN_1002f180(sin(A) * +0x44, -cos(A))`.
- `FUN_100078f0` (layouts 1/2 `[0x21]`) sets bit 2 when dx = 0 or the integer dy/dx
  is outside -0x8000..0x7fff. It uses theta = `FUN_1002f180(ftol(dy / +0x44), dx)`.
- `FUN_10007b20` maps flags through the byte table `0x10007c14`. Cases 0..3 return
  (hx - ftol(cos(theta) * (rx-1)), hy - ftol(sin(theta) * (ry-1))) with
  rx = w/2 - 1 and ry = ftol(rx * `+0x44`). Case 5 is (hx, hy + ry - 1), case 7
  (hx, hy - ry + 1) and cases 4/6 (0, 0).
- Because the table cosine is exactly 0 for A in about 89.91..90 (and the mirror
  near 270), cone angles there just below 90 or just above 270 end at the pane origin.
- `FUN_1002f090` is the table sine: `FUN_1002f010` fills `DAT_10091ed0[0..511]` with
  sin(i * 0.003067961572265625) (x87 `fsin`) and sets [512] to 1.0. The function
  folds the angle to 0..90 (subtract 360 while above 360, subtract 180 and flip the
  sign above 180, then 180 - x above 90) and indexes ftol(x * 5.688889 + 0.5). An
  angle with |a| < 1e-7 returns 0.

**Damaged map (`FUN_100043a0` -> `FUN_10004280`).** With instrument 0 damaged, the
map runs a state machine in `DAT_1017d740`:
- If `FUN_10063960(4)` (overlay record 4 in `DAT_100874dc` is active: the in-game
  menu opened by MAIN_MENU 0x33 through `FUN_10062ab0`, made active by
  `FUN_100631d0`) or `DAT_10178b78` is set, it draws the map normally.
  `DAT_10178b78` is only ever written 0.
- State 0 sets `DAT_10070008` = now + RNG(543) and moves to state 1, which draws
  normally until then.
- It then moves to state 2, sets `DAT_1007000c` = now + RNG(543) and arms the
  transition (`FUN_10001610`).
- Each frame in state 2:
  - It clears `DAT_101814a0` (HUD) and sets the transition elapsed time to
    RNG(543 - `DAT_1017ef9c` - 1).
  - It calls `FUN_10004140(1, layout 4, 0x1017e3a8, 1)`. That runs `FUN_10001700`
    in reverse (B -> A; its first call returns B and zeroes elapsed), draws
    `FUN_100032b0` into the rect, and copies the rect into the main view pane
    `DAT_10178ad0` with `DAT_10178af0` = 1.
  - It returns to state 0 once now > `DAT_1007000c`.
- `FUN_10004a20` runs after the frame. When `DAT_10178af0` is set, it presents only
  that rect (`DAT_1017d2e4` `+0x20` with x0+1, y0+1, x1, y1), restores `DAT_10178ad0`
  from `DAT_10070010` and `DAT_101814a0` from `DAT_1017d74c`. So the instruments
  disappear only for the glitch frames.

Completion update (2026-10-20): the shared queue now also renders the main
view without depth rejection. Runtime activation stamps retain GT/mover/effect
relinks. `FUN_1002e820` writes camera `+0xa0`; `FUN_10029b30` selects a WTBO level,
and `FUN_10026490` selects mover REPR 0..4. Auxiliary instrument views use native
affine texture projection. Main modes 6/10 retain prior perspective behavior at
the user's request. Details, sources and validation limits are recorded in
[M6 completion](m6-completion-observations.md).

Remaining validation limits:
- Sphere centres use host world transforms rather than reproducing every x87
  intermediate; side-plane rejection remains conservative.
- Hardware texture sampling, rasterization and synchronized original frames are
  unverified. Controlled component tests do not establish hardware pixel parity.
- Only the full-screen map draws world geometry. `FUN_100032b0` calls `FUN_10001000`
  for every layout, but calls `FUN_10001180(0)` only when `DAT_10178b7c == 4`
  (`0x100033de`). Radar layouts 1/2 show only the cone, the blips and the labels.
  - The port used to draw the top-down world in the radar too, which showed the AMY
    platforms that the original's radar lacks. `draw_native_radar` now calls
    `canvas.view` only for the map.
  - `FUN_10026490`'s per-object LOD has no port counterpart.
- x87 80-bit intermediates are reproduced with `long double` and float stores.
  Truncation matches, but a sum rounded differently by the original
  `fmod`/`fsin` helpers could still move a point by one pixel at an exact boundary.
- Mech node codes are traced. `FUN_10026160` gives every part of a GPS model
  (`DAT_100e5410` table, registered by `FUN_10040ac0` in REPR mode) the code
  `(variant OBJ +0x34 & 0xf0) | 0x100` through `FUN_10029490`, plus owner `+0x14` and
  OBJL location `+0x16`. `FUN_100260a0` re-runs it with the variant-1 codes when the
  mover is destroyed.
  - `FUN_10010170` (`obj, code`) writes the code recursively into object `+0x6c`
    nodes and their children. It is called only for subtype-0xa0 parts (`0x1a0`),
    debris (`FUN_10015820`, 0x50), chunk objects flagged 0x400 (`FUN_10025620`),
    BTHG models (0x400) and XPLO models with subtype 0 (0x20).
  - Shipped REPR OBJs have subtypes 0, 0x70 and 0xa0. No 0xa0 part comes after any
    of its descendants, so the 0x1a0 pass equals the per-part code.
  - The map uses `native_mover_part_code(object.flags)` for each node of a GPS
    subtree. The subtree walk only finds the owner: the alliance from
    `native_ai_alliance` and the culling bits from mover hidden, destroyed and
    `flag10`.
  - A destroyed mech's GPS subtree takes its variant-1 parts (`Simulation::show_scene_wrecks`,
    `apply_wreck_subtree`). The parts keep their variant-0 objects. Located parts get the
    REPR-1 geometry and subtype code. Location-0 and 0x70 nodes are hidden. See
    [physics-gait-runtime-observations.md](physics-gait-runtime-observations.md).
    Mech codes are culled on the map once the mover is destroyed (`mech_flags & 4`).
  - Evidence: `ev_6aba4b11e2971c4b6e0a0f49300cb2f4346989a7b27f60a9f38046fc493d0bdd`
    (`FUN_10010170`), `ev_009a1beb7b260a85e62503413ea4780605dc7cef03468ae53d6e907bc2fae9ee`
    (its callers), `ev_4a0f3a8b337d511b9ee1c81fd9102ea013127b9af991c8a31ec2b22e56871c56`
    (`FUN_10040ac0`), `ev_e189fa86f904fe4b0a4cfd51bf8c15d4e3b3f191581337a56f4350b1730cd11d`
    (`FUN_10029490`, node helpers).
- Map 0x3000 sprites (`FUN_1002a530`) are skipped; no static world face uses them.
  `DAT_10182528` (color bank) is taken as 0.
- The sound/voice requests are recorded in `NativeHudState::events` but not played.
- `FUN_10004a20`'s partial present is recorded as `NativeHudState::present_rect`.
  The host presents the whole frame, so outside the glitch rect it shows this
  frame's world view instead of the previously presented frame.
- `FUN_10063960(4)` is the input `main_menu_open`; the overlay manager
  (`FUN_10062a50`..`FUN_100631d0`) is not ported, so nothing sets it. A glitch frame
  whose `DAT_1017ef9c` is 542 or more (a native divide fault) uses elapsed 0, and
  without the shared RNG stream the map draws normally.
- `DAT_10182970` follows only `FUN_1001b1a0` and the restart: the external camera
  command (`0x10036656`) and `FUN_1002d1c0`'s -1 are not ported.
- The `ANM2` records are replayed into the HUD state on the first cockpit frame
  rather than at `PITF` load.
- Network play runs only over the in-process loopback transport
  (`mech2 play --network-loopback`). The `FUN_10035ed0` editor, the `FUN_100360a0`
  flow and the session logic are ported; see
  [network-observations.md](network-observations.md). The DirectPlay transport is
  milestone 10.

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
original-game reference. Whole-frame hardware visual equivalence remains unverified. Sky/backdrop and
damaged-instrument paths are grounded by the static evidence above; host tests
validate the reconstruction without establishing hardware equivalence. No new
fog/weather behavior is inferred from the old mislabeled clock fields.


The later camera/menu/sound recovery and original mission execution supersede the
missing-provider and unported-overlay notes above. See
[runtime integration](runtime-integration-observations.md) and
[original capture](original-capture.md) for the current tested scope and limitations.

## Cockpit window frames

The grey struts and bands around the original's cockpit window are 3D geometry: the
player's REPR-4 model. They are not 2D art.

- `FUN_10026490` never drops the player's own mover. In camera mode 0
  (`FUN_1002d0a0() == 0`) it calls `FUN_100260a0(obj, 4)`. For MADDOG.BWD, REPR 4 holds
  `MD5_HEAD.WTB` (56 faces, all attr `0x44f0`: mode 4, Gouraud), `MD5_LARM`/`MD5_RARM`
  (24 faces each) and leg fragments. The port used to skip the player's subtree in
  mode 0; it now draws it (`render_options.ignored_scene_root = -1`).
- `FUN_10025ef0` registers a part's offset (`DAT_100e543c..44`) only for variant 0.
  Later REPRs only add a mesh ID, and `FUN_10026160` swaps the mesh under the existing
  transform. REPR-4 meshes therefore sit on REPR-0 transforms. The port's
  `bind_mover_representations` already swaps only meshes.
- Mode-4 colour comes from the face record, not the palette. `FUN_1003fce0` writes
  record bytes 3, 4, 5 into vertex `+0x2c/+0x30/+0x34` (R, G, B, 0..255) for each vertex
  of every mode-4 face; a later face overwrites. `FUN_1002ac80` copies them to screen
  vertex `+0x20..+0x28` and `FUN_1002ad40` interpolates them at the near plane.
  `FUN_10027070` (from `FUN_10026b30`) outputs rgb × light (`+0x38`) and ignores the
  face's colour index. It skips the light multiply when the vertex u (`+0x14`) is in
  (0, 48). MADDOG's head faces are all (77, 94, 107), and the original's strut pixels
  are (66, 81, 99).
  - Before this fix the port took the palette entry for 0xf0, which is black in the
    play palette (0xf0..0xff is a grey ramp starting at 0). The port now carries
    `Vertex::r/g/b` (`parse_wtb`), `RasterVertex3D::vertex_color` and the u test in
    `SoftwareFramebuffer::rasterize_polygon`.
- The eye is the EYEO node's animated world position. `FUN_1002d240` takes the
  position from `FUN_1002dca0(FUN_10010300(+0x44))`, where `+0x44` is the EYEO object
  set at `0x1003c85d`. `FUN_1000fe40`/`FUN_1002e490` return the node's Euler angles,
  not a position. While the player is alive (`DAT_101808e8 == 0`) the angles are mover
  `+0x5c + +0x68`, `+0x60 + +0x6c` and roll × 0.5 (`DAT_1017b770`).
  - `FUN_10019460` translates the model root up by the MGDF clearance (`0x100195b9`),
    so the mover's y is the model origin. The port draws the subtree at
    `pos_y - clearance`, but it used to place the eye at `pos_y + EYEO`. That put the
    camera 550 units (the MADDOG clearance) too high, above the frames. The port now
    reads the node (`Simulation::player_node_position`).
  - Correction: the clearance lift is not the model's placement. The original's mover y is
    its object's world y (object `+0x64`), and that object is the OBJ before the first
    REPR, which is not a registered part. Its children are root parts that `FUN_10026160`
    hangs from the mover object without `FUN_1000fec0`. The MADDOG hip therefore sits at
    the mover, and the eye 413 above it at rest (EYEO 1084 − hip 671). The port draws the
    root at the mover with its root parts seated (`seat_mover_root_parts`), where it used
    to use `pos_y - clearance`, 121 units too high for the Mad Dog.
- The world scene loads the chosen chassis model for the player's GPS unit
  (`BwdWalkOptions::player_model`), so `--mek` gets its own cockpit and eye.
- Verified against `shot002` of the original AMY_SCN1 capture, with MDG00STD and
  60 ticks held still. The overhead band, the diagonal arm struts and the lower V frame
  match in place and colour. The window's top edge is about 15 px lower in the port.
  Hardware Gouraud interpolation is not reproduced bit for bit.
- The frames lie about 160 to 320 in front of the eye, just past 640x480's near plane (161;
  `FUN_1002e820` takes half the focal length in pixels). Larger native frames move it out
  and cut them (1024x768 keeps only the lower ring), so modern displays keep 640x480's near
  plane ([viewer](viewer.md#modern-displays)).


## The cockpit pass, the light object and damage shading (2026-11-10)

Found by pairing frames of every mission with the original's
([gameplay comparison](gameplay-comparison.md)).

**The cockpit pass (`0x1000498d`).** Every 'Mech model's REPR 4 has one class-0xa0 part, its
head: the window frames.
- `FUN_10004720` (SimMain, once) keeps the object of the first class-0xa0 node of the world
  list in `DAT_1017d7b4`. The mission starts in the cockpit view, so that is the player's.
- In the cockpit view (`DAT_10182988`) `FUN_1002ec00` returns 1 for every class-0xa0 node:
  the world pass leaves the frames out.
- The frame routine then saves the near plane, sets it to 8.0 (`FUN_1002e9e0`), installs the
  cull `0x1002efd0` (it rejects only a node whose byte `+1` has 0x10) and draws that object
  alone (`FUN_10029eb0`), last. The near plane and the cull `FUN_1002ec00` are put back.
- So the frames cover the world whatever its distance, and the camera's own near plane (161
  at 640x480) does not cut the struts: in the original's primitives the Nova's upper left
  strut runs to y = 0 through vertices 141 and 153 units from the eye.
- The port drew the frames in the world pass and cut them at 161, a notch at about y = 30.
  It now does the same three things (`CockpitRenderOptions::hide_detail_objects`,
  `near_plane`, `cull_hidden_only`).

**The light object (`LITO`, `0x1003ce52`, `0x100048db`).**
- The loader maps the chunk's object ID and stores its chunk in `DAT_1017d7ac`, with
  `DAT_1017d7a4` and `DAT_1017d7a8` set.
- Each frame, after `FUN_1002e640` has copied the camera's light (`+0x1c..+0x24`) to the
  globals `FUN_1002b370` lights with, the frame routine writes that object's position
  (`FUN_10025970`) into the camera's light vector. A frame is lit from where the object stood
  a frame earlier, and the first frame from the `LITE` chunk.
- The position is in world units; `LITE`'s own vector is scaled by 1/65536. A directional
  light only uses the direction, so the scale does not matter.
- CHEDPLT1 and TEALPLT1 have one: object 0, with three type-2 `TSK` orbits (15000 in 55 s,
  10000 in 30 s, 1000 in -55 s), at 2000 up. The vector read from the original's memory in
  the CHED Trial: (0, 2000, 18000) at tick 0, (9745.5, 2000, 15638.7) at tick 496,
  (18145.6, 2000, 7905.8) at tick 1063. The port's object is within 60 units of each.
- The port lit both worlds from `LITE`'s (0, 2000, 0), straight down. Port:
  `Scene::light_object_id`, `Simulation::light_object_position`.
- `FUN_10043430` clears `DAT_1017d7a8` while an effect's light is up (below), which stops the
  update.

**Vertex light, as read again for this.** `FUN_100296e0` (from `FUN_10010060`, when the node's
stamp `+0x48` differs from the level's `+0x10`) writes each vertex's world position (`+0x0c`)
and its normal turned by the node matrix (`+0x44`, from `+0x38`); `FUN_1002ac80` copies the
turned normal to the screen vertex (`+0x2c`), and `FUN_1002b370` dots it with the light,
divides by the light's approximate length, multiplies by 5, takes the ambient floor, the
object multiplier below, and clamps to 1. The port's `native_vertex_light` matched vertex for
vertex once the light was right (the Firemoth's top bar at heading 270: 0.576, 1.0 and 0.078
against the original's 46/80, 80/80 and 6/80).

**Damage shading (`0x1002b8ee`).** For a face whose node code has 0x100 (a mover part) or
class 0x50 (debris), the multiplier is the node word's damage level over 15, taken as
`1 - level / 15`, or `1 + level / 15` when `DAT_10182738` is set. That flag is PLNT `+0x34`
(`0x1003bc38`), set on 16 of the 55 planets. A damaged part darkens, to black at level 15.
The port passed 1. Port: `native_damage_shade`, `PlanetEnvironment::damage_brightens`.

**The effect light (`FUN_10043430`, `FUN_10043bc0`).** An effect whose row has `+0x10` turns
the light into a point light 100 units back along the shot from the hit (ambient less 10, the old
vector, flags and ambient saved) and starts a palette fade (`FUN_1002ab80`: the row's `+0x04`
past the base slot `DAT_1018276c`); a nearer effect takes it over; the owner's end restores it,
once no fade is running (`FUN_1002ac70`). All of this needs `DAT_1018e9a0`, which is PLNT
`+0x38` == 0 (`0x1003bc51`), and every shipped planet stores 1. No shipped mission shows it;
the port keeps the state (`NativeEffectCamera`) disabled.

**Cockpit art of the last human slot.** `FUN_1003bb70` reads CPTF, PITF, VPTF and HUDF from
the model of every mover whose `+0x10` is 0, so with two such movers the second one's
paperdoll and cockpit art stand: the Mad Dog's in a Trial of Grievance with the disc's
`EN01STAR.BWD`, over the player's own window frames. The port now does the same
(`cockpit art` in the launch output).

Evidence: `evidence/rendering-ledger.json` (`light_object`, `cockpit_pass`, `damage_shade`,
`effect_light_off_in_shipped_worlds`, `cockpit_art_last_human_slot`).

## Backdrop, damage levels and the damage flash

- **Backdrop.** `FUN_10004720` at load finds the first class-0x90 object in the world list
  (`DAT_1017d7b0`), moves it to the third render list (`FUN_10010140` -> `FUN_1000e320`;
  its collision links stay) and `0x100047c0` draws it first each frame with the far plane
  at 2^31 (`FUN_1002e9f0(0x4f000000)`) and cull `0x1002ee20`, which has no distance test.
  The shipped class-0x90 objects are the Trial arena domes (TL1MARDM in BLON/MARO, TL1SIDWK
  and TL1PDSTL in GOLD). Port: `render_first_person_cockpit`'s backdrop pass (`unlimited_far`,
  `excluded_scene_root`). The class-0xa0 pass (near 8, internal view) draws the cockpit
  window frames: see "The cockpit pass" below. An earlier note here said it had no shipped
  objects, which looked only at the world documents.
- **Damage levels.** After every hit that keeps the zone, `FUN_100175d0` (`0x10017804`)
  computes `15 - trunc(3 * (armor / scale + structure) / capacity)` for the hit side and
  `FUN_10010460` raises the node word's bits 0xf0 (`FUN_10029460`, keeping the maximum)
  of the mover's nodes whose location is the caller's zone. Image enhancement
  (`LAB_1002a210..0x1002a27b`) colours mover parts by that level: 0 white (7), 1..11
  colour 3, 12..15 colour 11. Port: `NativeDamageResult::level`, `SceneObject::damage_level`.
- **Damage flash.** `DAT_10181060` is set by the player's ammo explosion (`0x10016f1f`) and
  by a player hit over 2.0 that breaches the head or centre-torso armour outside power
  state 4 (`0x10017783`). `FUN_1001e990` then counts it (`DAT_101810dc`) and
  `FUN_1001c130(3n)` fades to palette 0x11 with `FUN_1002a970(0x11, ticks, 1)`, ticks
  `trunc(3n / 15 * 362)` (362 from the sixth). Mode 1 fades there over ticks / 2 and back
  over ticks / 2; mode 2 (the enolagay blast) sets up the same ramp, runs one step of it
  (`DAT_10182780 = 1`) and fades back over ticks from the slot's palette (`FUN_1002a910`
  -> `FUN_1002a970(DAT_10182778, DAT_1018277c, 0)`). None of this reaches the screen
  through the palette: a 16-bit display never shows the display palette, and the HUD's
  colour table and the flat faces' float table are rewritten only by `FUN_1002a860`, which
  a flash never calls (terrain-observations.md, "Two palettes"). What a flash shows is its
  slot's polygon light colour (`DAT_101827a8`: red for 0x11, none for 0x12). Cold
  Crescent's Terraformer blast (the type-0x16 effect on mover 13 at 604.7 s of the cheat
  playthrough, PALG slot 18 = ALLWHT.COL) therefore leaves the HUD green: in the original
  the 523 HUD pixels sampled stay 2,210,2 from 603 to 630 s, and the blast shows nothing of
  its own from 766 m away. The port had stepped the HUD's colours with the display palette
  and showed a white HUD for some twenty seconds.
- **The view lurch beside it is a hit.** In that recording the cockpit frame drops against the
  screen at 601.0, 605.0 and 608.5 s, each as the player's hit counter steps (254 to 255
  between ticks 110087 and 110103): `FUN_1001c450`'s camera impulse for a projectile that
  hits the player (combat-fidelity-observations.md). The horizon moves 18 pixels of 480 in
  0.2 s, is back after 0.57 s and sits one pixel the other way until 0.9 s, the three keys'
  36, 90 and 36 ticks. The port's impulse (`native_physics_camera_impulse`) moves its cockpit
  the same way: a strut 19 pixels of 640 at 0.17 s after a hit from the side, back by 0.67 s.
  The sky that greys through the same seconds is the cloud texture's per-frame scroll.
- **Gamma.** mw2snd.cfg +0x28 (shipped 9) picks one of 16 curves (`FUN_10007c20`)
  applied by `0x10007ce0` to the 8-bit display drivers' palette uploads. The ATI edition
  sets a 16-bit display mode, so the curve never reaches the screen; the menu record that
  would set it ("Unused", `0x10199780`) is referenced by no menu item.
- **SCRG and terrain textmaps.** `FUN_10011c30` (from the terrain textmaps setter
  `FUN_100629b0`) hides the scrolling ground node (`FUN_10010080`) and stops it following
  (`DAT_1017f7b8`), or shows it again. Port: `set_scrolling_ground_visible`.

## Decompile review of the instrument drivers (2026-10-22)

The instrument routines `src/native_hud.cpp` cites were decompiled again over the shipped
`MW2.DLL` (`evidence/cockpit-ledger.json`, export `scratch/rea-cockpit-review-2026-10-22.json`)
and read against the port: the dispatcher `FUN_1001e610` (instrument 16 first outside power
state 2; power 1 runs the `+0x78` callbacks after `FUN_100041f0`, power 2 the `+0x7c`
callbacks after `FUN_10003070` and then `FUN_10022500`, the rest the `+0x80` callbacks after
`FUN_10004460`), the flicker draws `FUN_1001e940`, the weapon rows `FUN_1001eaf0`, instrument
2 (`FUN_10011c80`, `FUN_1001b9b0`, `FUN_1001b5c0`, `FUN_1001bc20`), the target camera
`FUN_100215d0`, the target text `FUN_10021110`, the animation frames `FUN_10002240`, the
outline `FUN_10006dd0`, the radar entry points `FUN_10003290` / `FUN_100032b0` /
`FUN_10004280` / `FUN_10004140`, the compass group `FUN_10022500` / `FUN_10022dd0`, the
target box `FUN_10022f80` / `FUN_10023160`, the gauges `FUN_10018830`, `FUN_1001c8e0`,
`FUN_1001c580`, `FUN_1001c680`, `FUN_1001c7d0`, `FUN_1001ca80`, the objectives
`FUN_10017a90`, the kill count `FUN_100186f0` and the network state `FUN_100181d0`. The
drawing order, colours, thresholds, pane fractions and strings match the port; no port change
came out of this pass. Noted:

- `FUN_100215d0` draws the absolute SHP 0x5b (NULLOBJ) when the target's object record has no
  model (`+0x6c` null) and 0x5e (NULLSEG) when `FUN_1001daf0` finds no record. The port drew
  NULLSEG in both cases and nothing cleared its `target_has_model` input. Fixed the same
  night: `native_hud_input` derives `target_has_record` (the GT neither destroyed nor
  removed; `FUN_10025930` of a -1 or cleared record is null) and `target_has_model` (its
  intact object present, shown and meshed) for object targets; mech targets keep both.
- `FUN_1001eaf0` leaves the row colour uninitialised for a ready weapon (state 1) whose group
  is not 0..2 (`local_40[0]`); the port uses group 0's 0x0e
  ([original-bugs.md](original-bugs.md)).
- `DAT_101813d0`, the flag that would make `FUN_10021110` voice the target's alliance
  (messages 0xe/0xf/0x10), is zero-initialised and only read and cleared inside that routine,
  so the branch never runs.
- The dispatcher's override message (`DAT_10184824`: sound 0xcd and message 2 when the player's
  `+0x10c` has bit 4 and not bit 8) is the port's `request_shutdown_override`; the per-state
  `FUN_10032060` / `FUN_10032070` / `FUN_10032130` calls drive the MIDI channel that is never
  allocated.
