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
converts to 16.16 fractions and maps into the displayed sprite rectangle. It
centers that sprite within its instrument bounds. HUD integer 0 at payload +40
is the paperdoll SHP ID: Timber Wolf selects SHP 250, whose 40x43 sprite is
centered at (26,13) in the (13,10,67,50) instrument. Resolution-specific sprites
are selected by adding a runtime resource offset.

Native one-based zone mapping at `0x10180940` is
`[1,3,3,2,2,4,4,5,5,6,6,7,7,8,8]`: head, then pairs for center torso,
left torso, right torso, left arm, right arm, left leg, right leg. The handoff's
first-region center-torso mapping was wrong.

XYC bitmap headers contain signed width, height, X, Y. EGO is 265x49 at (32,38).
Monitor resources are `MON_01.RLE` through `MON_15.RLE`, all 111x91 at (209,1),
not 15 separately positioned `.XYC` frames. Their default visibility and roles
as display states or animation frames need runtime call-site evidence. Their
filenames and decoded dimensions alone do not establish composition behavior.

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
`FUN_10003560` projects a world marker and blits a sprite; it does not establish
radar rotation, shape or team colors. Reconstruction radar projection and
convenience text remain host presentation pending recovery of the actual radar.

## Environment and parity limits

See [terrain-observations.md](terrain-observations.md) for corrected day/night
palette cycling, native vertex lighting and texture-derived sky/ground colors.
The old alleged fog thresholds are clock phase boundaries. `HRZM` controls a
horizon screen band, not a proven mountain mesh resource.

Asset dimensions and decoded placement validate layout contracts and prevent
regressions. A reconstruction screenshot is useful for review but is not an
original-game reference. Whole-frame visual parity, full sky/backdrop texturing,
native fog and weather, resolution-specific HUD resource selection and complete
radar behavior require further original runtime or call-site evidence. They
must not be marked complete from camera and framebuffer tests alone.
