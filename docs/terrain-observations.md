# Environment observations: corrected native interpretation

This replaces the earlier environment report. Its byte offsets and corpus counts
were useful, but several assigned field names were incorrect. `FUN_100081d0`
does **not** calculate fog distances. The target is the original ATI `MW2.DLL`,
SHA-256 `c0509cefd31887301bd86ef8cca748211af224d9cce1a40cf87d2da6e942a739`.
REA / Ghidra 12.1.2 query identities and retained export hash are recorded in
[rendering-ledger.json](../evidence/rendering-ledger.json).

## Planet and day/night clock

`FUN_1003bb70` reads `PLNT` payload +0 as 16.16 gravity, +8 as days per year,
+12 into `DAT_1017edec`, +28 as temperature, +32 into `DAT_101808c0`,
and +36/+40 into `DAT_1017d75c/1017d758`.

`FUN_10008260` establishes that +12 is the **day period in seconds**: it
computes `(native_tick / 181 + epoch) % period`, updates the year/day counter
when that clock wraps, and calls `FUN_10008330` for day/night palette changes.
`FUN_100081d0` computes phase boundaries `(period / 24) * [5, 7, 17, 19]`.
These are dawn/day/dusk/night times, not spatial fog distances.

`native_day_phase()` implements that integer phase selection. Logical PALG
slots `[4, 0, 4, 8]` and transition times `[2715, 2715, 3620, 2715]` native ticks
come from `DAT_1017edb8..1017edd7` and `FUN_10008330`. Startup can override a fade
to 362 ticks; night-vision transitions use 181 ticks. Full palette interpolation
and startup `DTBL` clock selection require separate runtime wiring.

The old `atmospheric_density` and `fog_distances` C++ fields remain compatibility
aliases for the day period and phase boundaries. New code uses
`day_period_seconds` and `day_phase_boundaries`.

The dispatcher does not read `PLNT` +4/+16; their old `sky_color_index` and
`ground_color_index` names are unproven. +20's old `day_length_ticks` meaning is
also unproven. +48 controls `DAT_1017ee04` (a cockpit critical damage gate), not
a sky enable flag. +52 controls the direction of an object shading modifier in
`FUN_1002b370`. The old sky/sun/cloud/shadow names must not establish behavior.

The +36/+40 distance values are used by the auxiliary map renderer:
`FUN_10003010` subtracts 1000 from its start and computes an end-minus-start span;
`FUN_100040d0` maps a vertex's +24 integer minus a supplied distance and that
start into a clamped 0..15 palette ramp. They are **not** the perspective camera's
near/far planes. `FUN_1002e820` derives near distance from focal length; the
initial camera far distance is 150000. +32 is additionally used by native jump
damping; the earlier claimed fog cutoff meaning was unsupported.

## Lighting

`LITE` has a 32-byte payload: +8/+12/+16 are signed 16.16 light components,
+20 is signed ambient, and +22 selects positional (zero) or directional
(nonzero) lighting. +24 is copied into `DAT_1018252c`; positive values enable
another lighting path. The old fixed-point **diffuse multiplier** interpretation
and the old +28 enable interpretation are not established by this code.

`FUN_1002e640` converts raw ambient to a floor using `/256`, not `/100`.
`FUN_1002b370` computes the normal dot light divided by the native approximate
length, multiplies by 5, applies ambient floor and object shading modifier,
then caps the result at 1. For positional lighting it subtracts world vertex
position from the configured light vector. `native_vertex_light()` implements
these branches. It does not use Euclidean light normalization or negate the dot.

## Sky, ground, horizon and tables

`FUN_10027930` obtains sky color from texture binding `0x18c` and ground color
from `0x108`, through `FUN_1002c500`. That helper sums RGB555 channels and divides
each sum by `(pixel_count >> 3)`, producing integer channels with a 248 maximum
for uniform white textures. The compositor writes logical palette entries
224 and 239 for sky and ground.

`FUN_10028ba0` classifies each viewport corner by the world Y component of its
camera ray, producing a rotated horizon when the camera rolls. `HRZM` is loaded
by `FUN_10040510`: it copies a 32-bit word at payload +0 and a 32-bit value at +4.
The +4 value is a **screen-space horizon band size** in `FUN_10027930`; no mesh
loading is established by the first word. The caller passes null for the rest
of the payload. Old `rotation_scale` remains a legacy parsed value, not a proven
native rendering parameter.

Large textured ground and sky quads are emitted by `FUN_10027860` and
`FUN_10027760`; `FUN_10027560` emits additional textured backdrop quads.
Flat clear colors are therefore only one part of the original sky path.

`LTBL` resolves a resource ID in the `LUMA` bank. Its optional name lookup
`FUN_10025c20(13, name)` uses TABL resource 13 as the symbol directory; 13 is
not a bank selector. This alone does not prove runtime use as fog. Three `LUMA` files each contain
16 rows of 256 palette mappings. Dimensions alone do not establish a distance
fog equation.

The native `CLIM` dispatcher reads only signed temperature at payload +4.
All 55 shipped mission payloads are zero. Public dust/snow/rain bits are legacy
prototype extensions; native weather particles have not been recovered from them.

## Validation boundaries

The corpus test checks 55 `PLNT`, 55 `CLIM`, 55 `LITE`, 43 `HRZM`, 55 `VIEW`
and 55 `LTBL` chunks (53 standard, two training references). New tests check
integer day phase transitions and native lighting, including positional versus
directional vectors, approximate length and ambient /256. These compare modern
outputs with recovered static formulas; they do not observe an original mission.
Complete fog, weather and sky texture parity remains a rendering validation task.
