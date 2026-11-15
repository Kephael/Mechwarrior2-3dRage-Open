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
come from `DAT_1017edb8..1017edd7` and `FUN_10008330`.

`NativeDayClock` reconstructs the clock and `NativePaletteFade` the fade.

**Start.** The `INIT` chunk's payload `+8` is the start phase (`DAT_1017edd8`), and
its `+12` int16 the day counter. `FUN_100081d0` sets the epoch to that phase's
boundary, then sets `DAT_1017edd8 = -1`. PALG holds 20 int16 PAL IDs: slots 0..15
(`FUN_1002aba0`), then 16..19. Slot 0 is the initial palette.

**Clock.** `FUN_10008260` skips two frames, evaluates on the third and then
every 0x712 ticks. Time of day is `(now / 181 + epoch) % period`. The day counter
advances modulo `days_per_year` when the time wraps.

**Fade trigger.** `FUN_10008330` fades only while `DAT_1017edd8 == -1`, and then
records the phase. Only mission start and night-vision off (`FUN_100083b0(0)`)
reset it. So a mission performs one day-phase fade, 362 ticks on that third
frame, and never cycles again even when the phase boundary passes.

**Two palettes.** A fade steps only the display palette (`FUN_1002a910` ->
`FUN_1005eb30`, then the display driver's set-palette call), which a 16-bit display
never shows. The 2D fills take their colour from the 16-bit table `FUN_1005f8d6` indexes
(`0x1019461c`), and the flat faces from the float table `DAT_10086880` (`FUN_10026f90`);
both are written only by `FUN_1002a860` (the table's 256 `FUN_1005f8b8` calls at
`0x1002a8d8`), which loads a PALG slot's resource whole. So HUD colours and flat faces
hold through a fade and change at once when it ends. `FUN_1002a820` (main loop,
after `FUN_1002a910`) calls it when a fade has ended with no fade back pending
(`DAT_10182768`), for the slot in `DAT_10182770`; only `FUN_1002abe0` (the day clock and
night vision) and `FUN_1002ac00` write that slot, so a damage flash (`FUN_1002a970`
directly) never reaches the flat faces, and night vision's reach them when its fade ends.
`FUN_1002ac00` runs at mission start: it puts PAL 1 (ALLBLK) on the display and sets slots
16/16 without `FUN_1002a860`, so the float table is still zero (uninitialised data) and
every flat face draws black until the first day-phase fade ends. The shim's `probe pal`
line on MAROSCN1: slot 16 at frame 0, the fade to slot 0 from frame 5 (57 frames), slot 0
with index 4 = (0, 0, 60) at frame 65. `FUN_1001c170` (after the main loop) loads slot
16 or 17 for the mission's end. The viewer now starts black on slot 16 and loads the float
table only at those points.

**Fade.** `FUN_1002a970` converts ticks to frames as `ftol(ticks / elapsed +
0.5)`: at least 1, 20 when elapsed is 0. `FUN_1005ea70`/`FUN_1005eb30` step the
raw 6-bit PAL bytes with a Bresenham accumulator: channel `+=
(delta + acc) / frames`, remainder kept. The fade lands exactly on the target.

**Night vision.** `INFRARED` (command 0xa6, default key `l`) is case 74 of
`FUN_10036440`'s jump table (`0x10036d08`, index byte `0x10036e3c + 0xa6`). It
calls `FUN_100083b0(DAT_10178064 != 1)`, a toggle. `FUN_100083b0` does nothing
when the requested state equals `DAT_10178064`. Otherwise:
- **On** is refused while instrument 0 is damaged (`DAT_101124c0` word `+6` ≥ 1).
  Else it sets `DAT_10178064 = 1`, clears the day-fade gate `DAT_10070060` and
  calls `FUN_1002abe0(12, 181)`. It also plays sound 0xb2 (`FUN_10031960`) and
  queues `FUN_10030660(0x1c, 1)`; neither is reconstructed.
- **Off** calls `FUN_1002abe0(0, 181)`, sets `DAT_10070060 = 1`,
  `DAT_1017edd8 = -1` and `DAT_10178060 = 0`. It leaves `DAT_10178064` set.

On the next frame `FUN_10008260` evaluates at once, and `FUN_10008330` replaces
the slot-0 fade with the day-phase fade. Because `DAT_10178064` is still 1, that
fade lasts 181 ticks instead of the phase transition, and `FUN_10008330` clears
the flag. The third-frame 0x16a override still wins if no fade has happened yet.
While night vision is on the clock keeps advancing, but `DAT_10070060 = 0`
suppresses the phase fades. `FUN_10008260` also forces night vision off
(`FUN_100083b0(0)`, then `DAT_10178064 = 0`) whenever instrument 0 is damaged.
Two other callers (`0x1003613b`, `0x1003633a`) switch it off unconditionally.

`FUN_1002abe0` is `FUN_1002a970(slot, ticks, 0)`. When `FUN_1002a970` begins a
fade it also sets the polygon light color:
- Slot 12 sets `DAT_101827a8 = 1` and `DAT_10094ce0..e8` = (0,255,8).
- Slot 16 sets it to (0,0,0) and slot 17 to (255,8,8).
- Any other slot clears `DAT_101827a8`.

When the flag is set, `FUN_1002bd20` (textured world polygons) and
`FUN_1002c630`/`FUN_1002c740` (sky, backdrop and ground quads) write the light
color into every vertex, in place of white or the `+0x38` vertex light, and
enable `TMAP_LIGHT`. Night vision therefore shows textures modulated green and
unshaded. Palette polygons and HUD colours take the slot-12 palette when its fade ends
(`FUN_1002a860`, above), not step by step.

`NativeDayClock::set_night_vision/toggle_night_vision/update(now, damaged)` and
`native_light_color()` reconstruct this. `Simulation::dispatch_command(Infrared)`
queues a toggle that the play loop applies to its day clock. The fade also sets
`SceneMaterialContext::light_color`, and the rasterizer's textured path uses that
color. The damage input is instrument 0's level from
`NativeHudState::instrument_damage` (incremented by `FUN_1001e940`). `mech2 play --night-vision`
presses INFRARED before the first tick.

The play loop runs the clock and fade every frame. Textured (RGB555) surfaces
are unaffected by the palette, but are tinted by the light color above. HUD
colors and palette-indexed polygons follow the fade.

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
near/far planes. `FUN_1002e820` derives near distance from focal length; the far
distance is the world's `VIEW` chunk's (below). +32 is additionally used by native jump
damping; the earlier claimed fog cutoff meaning was unsupported.

## View distance (`VIEW`)

`VIEW` has an 8-byte payload of two ints. `FUN_1003bb70`'s case at `0x1003bd10` stores them as
floats in the one camera record `0x10182438`: the first at `+0x3c` (`0x10182474`, near) and the
second at `+0x40` (`0x10182478`, far). The record starts at near 64 and far 150000.

- **Near** is 64 in every world but TAUP's 0, and has no effect: `FUN_1002e820` overwrites
  `+0x3c` with focal × 0.5 + 1 before a frame is drawn.
- **Far** is the distance the world is drawn to. `FUN_1002e640` copies it to `DAT_10092f40`
  (`0x1002e7bf`). `FUN_1002ec00` culls a node whose centre is farther than far + radius, or whose
  depth − radius exceeds it, and `FUN_1002b370` rejects a face whose vertices all lie beyond it
  (`0x1002b4f8`). The backdrop pass saves it, draws with 2^31 and restores it
  (`0x1000492a`..`0x10004967`). Every view uses the same record, the instrument views too.

| Far (units; 100 a metre) | Worlds |
| ---: | --- |
| 30000 | SILV |
| 32000 | DOBE |
| 35000 | AQUA OSAG SHEP WHIT |
| 40000 | BLON COLB GOLD MARO PUCE |
| 45000 | PERS |
| 50000 | APAC FUCH GOUD ORAN PLUM RED_ SIOU TABB WHIZ YELL |
| 55000 | CALI RUST |
| 60000 | IROQ |
| 70000 | CHED TEAL |
| 75000 | CYAN NAVA |
| 80000 | EDAM TAN_ |
| 90000 | GOAT SABL |
| 100000 | CIND PINK RICO TAUP |
| 122000 | COLL |
| 130000 | GREE PROV TERR |
| 150000 | TRNJ TRNW |
| 170000 | BRON |
| 200000 | AMY_ BROW IREN JENN KIM_ SWIS UMBE |
| 250000 | HUSK JACK SIAM |
| 260000 | GREY |

Until 2026-11-09 the port read the chunk as a camera object id, a viewport index and an unused
distance, and drew every world to 150000: 41 worlds too far (Silver Staff five times) and 12
not far enough. Original frames of Rust Heart, Blade Splint and Silent Thunder show nothing
past the world's distance ([gameplay comparison](gameplay-comparison.md)). Port:
`decode_view`, `Simulation::init_environment`, `NativeCameraState::far_distance`,
`CockpitCamera::set_far_clip`. Since kind-2/7 meshes collide at their drawn level, the distance
also decides which of them a shot or a 'Mech can meet.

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

The light vector is not fixed for the mission. A planet's `LITO` chunk names an object whose
position the frame routine writes into it every frame (`0x100048db`; CHEDPLT1 and TEALPLT1),
and the object shading modifier is the damage level of a mover part, by PLNT `+0x34`
(`DAT_10182738`). PLNT `+0x38` == 0 (`DAT_1018e9a0`) would let an effect take the light over
as a point light; every shipped planet stores 1. See
[cockpit rendering](cockpit-rendering-observations.md) ("The cockpit pass, the light object and
damage shading").

## Sky, ground, horizon and tables

`FUN_10027930` obtains sky color from texture binding `0x18c` and ground color
from `0x108`, through `FUN_1002c500`. That helper sums RGB555 channels and divides
each sum by `(pixel_count >> 3)`, producing integer channels with a 248 maximum
for uniform white textures. The compositor writes logical palette entries
224 and 239 for sky and ground. Without an image `FUN_1002c500` returns 0 and leaves
its outputs (`DAT_100e4ed0..DAT_100e4eec`, uninitialised data) at zero, so a world with
no 0x18c or 0x108 binding clears black; `PLNT` +4/+16 are not read.

`FUN_10028ba0` classifies each viewport corner by the world Y component of its
camera ray, producing a rotated horizon when the camera rolls. `HRZM` is loaded
by `FUN_10040510`: it copies a 32-bit word at payload +0 and a 32-bit value at +4.
The +4 value is a **screen-space horizon band size** in `FUN_10027930`; no mesh
loading is established by the first word. The caller passes null for the rest
of the payload. Old `rotation_scale` remains a legacy parsed value, not a proven
native rendering parameter.

`FUN_10027930` draws textured quads before the world. Each is emitted by
`FUN_1002c630`/`FUN_1002c740` with normalized repeating UVs and a white vertex
color, or the night-vision light color when `DAT_101827a8` is set.
- **Ground** (`FUN_10027860`): binding 0x108, corners ±16,000,000 at y=0. UVs run
  0..`tile_ground`.
- **Backdrop** (`FUN_10027560`, table `0x10182558`): four sky skirts from
  (±64,000,000, 2,200,000) down to (±76,800,000, -400,000). U is 0 or `tile_sky`;
  V is 0 or `0.2·tile_sky`.
- **Sky** (`FUN_10027760`): binding 0x18c, ±64,000,000 at y=2,000,000. UVs are
  (u0, u1) = (0, `tile_sky`), both increased by `tile_sky·anim_rate` every frame,
  so the scroll is frame-rate dependent.

**Parameters.** `FUN_10027460` reads loose `SKYGND.PAR` lines
(`mission=%4s tile_sky=%f tile_ground=%f anim_rate=%f`). The first line whose
4-byte `strncmp` matches the mission name is used, e.g. `amy_` gives 5 / 30000 /
0.000275. The defaults are 12 / 50 / scroll 0.0012.
- The defaults apply only when the file is missing.
- The comparison (`FUN_10066fa8`) is case-sensitive, and every key is lower case.
- With no matching line, the loop ends at EOF (`0x1002750e`).
  - `sscanf` has already written each line's tiles into `DAT_10182428`/`DAT_10182430`,
    so the last line's values stay (2.0 / 40000 for `dobe`).
  - `DAT_1018242c` keeps its image value 2.4.
  - `DAT_10182434`, `DAT_100e4edc` and `DAT_100e5170` keep their zero initial values.
  - The sky quad's four UVs are therefore all 0. It samples texel (0, 0) of binding
    0x18c, which gives a flat sky; the skirts are still textured.
- This is why the original launched with `AMY_SCN1` drew a flat sky (74, 52, 106)
  where `amy_scn1` draws the cloud texture. The shim logged the submitted sky
  vertices as s = t = 0.
- `parse_skygnd_par` reproduces the unmatched case. The port matches the lower-cased
  world name, as a lower-case launch does.

**Settings.** The "Sky" and "Ground" settings (`FUN_1003ba10`, default 1) enable
the textured sky and ground. When disabled, `FUN_10027930` instead fills the
viewport by horizon classification with palette 0xe0 (sky average) and 0xef
(ground average). PLNT payload `+0x3c..+0x44` set those fill flags, but they are
overwritten every frame. GNDM/SKYM set fill indices that `FUN_10027930` also
overwrites.

**HRZM band.** The band is unreachable code. Its flag `DAT_10182504` is set by
`FUN_1003bb70` from PLNT chunk `+0x4c` (payload `+0x44`) == 0; 54 of the 55
shipped PLNT chunks have it set. Every band store, and the
`FUN_10064930(0x10178ad0, 4, 0x100e4ef0)` call (gated by `local_58` and
`DAT_101824e4`), needs both `DAT_10182504` and `DAT_101824fc`. Before its
horizon switch, `FUN_10027930` writes the flags (`0x100279b3..0x100279e2`):
- **Textured sky** (`DAT_10182508`) sets `DAT_101824fc = 0`.
- **Untextured sky** sets `DAT_10182504 = 0` and `DAT_101824fc = 1`.

Only `FUN_1003bb70` restores `DAT_10182504`, at mission load. The other
`DAT_101824fc` writer (`0x1002194c`) runs outside this function. So in the
shipped binary the band is never drawn, in any mission or settings history.

The dead code shows what was intended:
- **Draw call.** `FUN_10064930` takes at most 255 vertices. It sets the viewport
  scissor (ATI state 16) and disables texturing (state 5, `TMAP_EN` = 0). It sets
  shade mode 3 (state 4, gouraud) and draws a fan through `RenderPrimList`.
- **Blending.** `FUN_10063af0` sets alpha source 1 and destination 0 once, and
  vertex type 3 (the 40-byte C3D_VTCF). So the band is opaque.
- **Vertices.** Vertices 0 and 1 take the sky average (`DAT_10086880`
  palette-float entry 0xe0) with alpha 255.0. Vertices 2 and 3 keep the colors
  left in `0x100e4ef0` by the last clipped quad: the sky's white, or the light
  color.
- **Geometry.** In the level case 3, vertices 2 and 3 lie on the horizon at the
  right and left edges, from `FUN_10028c40`. Vertices 0 and 1 lie above them,
  offset by `ftol` of the roll-rotated HRZM `+4` height (`DAT_10182550`, rotated by
  `FUN_1002dca0` with the `FUN_1002f090` roll). `FUN_10028cb0` gives the
  intersections at the top or bottom edges for the steep cases 5/10.

`native_sky_fill_flags()` and `NativeSkyFillFlags::band_drawn()` reconstruct the
gate. `render_sky_and_horizon` updates them every frame, so the band is
correctly never drawn.

**Reconstruction.** `render_sky_and_horizon` draws the textured quads through
the rasterizer (mode 5, unlit) after the flat clear, and then clears depth.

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
directional vectors, approximate length and ambient /256. The terrain test also
covers:
- the night-vision state machine: on/off, refusal while damaged, forced off,
  and the 181-tick and 0x16a fades;
- the slot light colors;
- every Sky/Ground setting history of the band gate;
- the 54 PLNT band flags.

The rasterizer test checks the (0,255,8) tint of a textured polygon. These compare modern
outputs with recovered static formulas; they do not observe an original mission.
Complete fog, weather and sky texture parity remains a rendering validation task.
