# Material, texture and lighting observations

Reverse-engineered from `MW2.DLL` (SHA-256 `c0509cefd31887301bd86ef8cca748211af224d9cce1a40cf87d2da6e942a739`)
using Ghidra 12.1.2 through REA. Corroborated against the complete `extracted/MW2.PRJ` asset corpus.

## Pipeline and entry point

Face material selection and rasterization are dispatched by `FUN_10026b30`, called for each polygon
of an active WTBO mesh during rendering. The dispatch input is the 16-bit `attr` word stored at
offset 0 of every face header.

The high nibble (`attr >> 12`) selects the rasterization path and shader model:

| High nibble | Mode | Renderer procedure | Description |
|---|---|---|---|
| `0x0` | 0 | `FUN_10026f90` | Flat unlit solid color from active palette; color index is `attr & 0xff` |
| `0x1` | 1 | `FUN_10026f90` | Flat lit solid color; base index `(attr & 0xff) \| 0x0f`, modulated with vertex/face light dot product |
| `0x2` | 2 | `FUN_10027140` | Wireframe / line loop outline |
| `0x3` | 3 | `FUN_1002a530` | Billboard particle / camera-facing quad |
| `0x4` | 4 | `FUN_10027070` | Gouraud vertex-colored shaded polygon |
| `0x5` | 5 | `FUN_1002bd20` | Standard textured polygon; texture binding `(attr & 0xff) + 256`; lighting in `(attr >> 8) & 0x0f` |
| `0x6` | 6 | `FUN_1002bd20` | Textured polygon with 1-bit alpha punch-through / color-key test (`DAT_10182534 = 1`) |
| `0x7` | 7 | `FUN_1002bd20` | Affine textured polygon, opaque (no texel alpha, no blend state in `FUN_100649e0`); binding `0x8c` is the canopy glass, which maps the scrolling sky turned with the camera as a reflection |
| `0x8` | 8 | `FUN_1002bd20` | Fullbright / unlit textured polygon (`0x0f` ambient lighting) |
| `0x9` | 9 | `FUN_1002bd20` | Textured polygon with per-vertex lighting calculation |
| `0xa` | 10 | `FUN_1002bd20` | Textured polygon with per-vertex lighting and alpha test |
| `0xb` | 11 | `FUN_1002bd20` | Textured unlit polygon with constant lighting override (`-0x80000000`) |
| `0xf` | 15 | `FUN_1002c5e0` | Solid color extracted from texture table color palette slot `(attr & 0xff) + 256` |

In the full corpus of 150,046 faces, `0x5000` (mode 5, standard texturing) accounts for 110,359 faces (73.5%),
and `0x7000` (mode 7, affine texturing; most of the Timber Wolf and the canopy glass) accounts for 19,851 faces (13.2%). Flat shading (modes 0, 1, 4)
accounts for 17,239 faces (11.5%).

## Texture binding architecture

Textures are referenced indirectly through the `TextureTable` state machine:
- The table holds 512 total bindings (`TextureBinding` records 0..511).
- Bindings `0..255`: dynamic bindings, effects, particles and billboards populated at runtime.
- Bindings `256..511`: static model texture bindings assigned by `*MAP1` BWD libraries.
- Textured faces in WTBO use low-byte index `b = attr & 0xff`. Dispatcher `FUN_10026b30` adds `0x100` (256),
  mapping `b` directly to global binding `256 + b`.

Corpus corroboration:
- In `TIMBRWLF.BWD`, faces reference low-byte indices 0, 15, 20, 37, 38, 39, 56, 140.
  Adding 256 yields bindings 256, 271, 276, 293, 294, 295, 312, 396.
- In `TNWFMAP1.BWD` (the Timberwolf texture library), these exact bindings map to:
  - 256: `SPCAMO39.555` (camo armor)
  - 271: `V1DGNHOL.555` (dragon decal)
  - 276: `L1WOLFCL.555` (Wolf Clan insignia)
  - 293: `V1MISTWL.555` (left arm decal)
  - 294: `V1MISTWR.555` (right arm decal)
  - 295: `CHECKER.555` (checker test pattern)
  - 312: `V1_PLAIN.555` (plain armor)
  - 396: `SPSKY004.555` (cockpit glass reflection map)

## Vertex normals and UV texture coordinates

Standard 40-byte WTBO vertices contain:
- `x, y, z` at offsets 0, 4, 8: signed 32-bit integer positions.
- `normal_x, normal_y, normal_z` at offsets 12, 20, 28: little-endian IEEE 754 64-bit float (double).
  Length is unit 1.0. **Important:** in `FUN_1003fce0`, vertex transformation negates all three
  components (`-normal_x, -normal_y, -normal_z`).
- `u, v` at offsets 36, 38: signed 16-bit integers.
  These values represent integer pixel coordinates on the assigned texture image.
  In `FUN_1002bd20`, normalized texture coordinates are computed by dividing by the texture image dimensions:
  `U = u / (double)texture_width`, `V = v / (double)texture_height`.

Compact 16-byte WTBO vertices (`flags == 3`, e.g. `TH1_FULL.WTB`):
- `x, y, z` at offsets 0, 4, 8: signed 32-bit integer positions.
- Trailing 4 bytes at offset 12: packed vertex variant. Normals and UVs default to 0.

## Face headers

Standard 32-byte WTBO face headers contain:
- `attr` at offset 0: 16-bit attribute word.
- `reserved` at offset 2: uint16, always zero.
- `normal_x, normal_y, normal_z` at offsets 6, 14, 22: little-endian IEEE 754 64-bit float face normal.
  Length is unit 1.0. Negated during rendering.
- `corner_count` at offset 30: uint16 vertex count (typically 3 or 4).
- `indices` starting at offset 32: uint16 array of vertex indices, padded to a multiple of 3+1 (minimum 4 slots).

Compact 4-byte WTBO face headers (`flags == 3`):
- `attr` at offset 0: 16-bit attribute word.
- `corner_count` at offset 2: uint16 vertex count.
- `indices` starting at offset 4: uint16 array of vertex indices.

## Palettes (`.COL`) and mission lighting (`PALG`)

All 161 `.COL` files contain 768 bytes (256 RGB entries, 3 bytes each):
- Channel values are stored in 6 bits (0..63).
- `FUN_10063d50` loads the palette by shifting each channel left by 2 (`c << 2`), expanding 0..63 to
  8-bit float values in `[0.0, 252.0]`.
- Channel order is strictly Red (byte 0), Green (byte 1), Blue (byte 2).

`PALG` chunks in BWD containers provide 20 signed 16-bit PAL resource IDs (40-byte payload):
- Slots `0..15`: mission lighting and time-of-day progression. Slot 0 is the default mission lighting palette.
- Slot `16`: night-vision HUD mode. Fixed tint: Red = 0, Green = 255, Blue = 8.
- Slot `17`: emergency / heat warning HUD mode. Fixed tint: Red = 255, Green = 8, Blue = 8.
- Slots `18..19`: reserved / transition slots.

## Textures (`.555`)

All 1,404 `.555` files contain a 4-byte header (`uint16 width`, `uint16 height`) followed by `width * height * 2` bytes:
- 15-bit RGB 555 format:
  - Bits 14..10: Red (5 bits, 0..31)
  - Bits 9..5: Green (5 bits, 0..31)
  - Bits 4..0: Blue (5 bits, 0..31)
  - Bit 15: forced high in downsampling and ATI texture conversion.
- 24-bit RGB expansion:
  `R8 = (R5 << 3) | (R5 >> 2)`
  `G8 = (G5 << 3) | (G5 >> 2)`
  `B8 = (B5 << 3) | (B5 >> 2)`
