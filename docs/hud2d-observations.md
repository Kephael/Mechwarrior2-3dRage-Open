# 2D HUD, VFX Shapes, Fonts, and Resource Table Observations

Reverse-engineered from `extracted/MW2.DLL` (SHA-256 `c0509cefd31887301bd86ef8cca748211af224d9cce1a40cf87d2da6e942a739`) and verified against 100% of the asset corpus in `extracted/MW2.PRJ`.

---

## 1. VFX `"1.10"` Shape Tables (`SHP` Category — 297 Files, 385 Shapes)

The `SHP` directory in `MW2.PRJ` stores 297 Miles Design / RAD Game Tools VFX `"1.10"` shape tables (`.SHP`, `.VFX`, `.Mouse`), containing a total of 385 RLE-compressed 8-bit paletted sprites used for cockpit reticles, MFD overlays, mouse cursors, weapon indicators, and shell UI elements.

### Engine Functions in `MW2.DLL`

| Address | Symbol / Role | Description |
|---|---|---|
| `0x1005e297` | `VFX_shape_count` (`FUN_1005e297`) | Reads `uint32_t shape_count` at `table + 0x04`. |
| `0x1005e1a0` | `VFX_shape_bounds` (`FUN_1005e1a0`) | Dereferences `shape_offset` at `table + 8 + index * 8` and returns `bounds` (`+0x00`). |
| `0x1005e1ca` | `VFX_shape_origin` (`FUN_1005e1ca`) | Dereferences `shape_offset` and returns packed `origin` (`+0x04`). |
| `0x1005f8f1` | `VFX_shape_draw` (`FUN_1005f8f1`) | Clips and decodes scanline RLE packets onto the destination `VFX_WINDOW`pane. |
| `0x1005fe13` | `VFX_shape_transform` (`FUN_1005fe13`) | Decodes scanline RLE packets with scaling/rotation/mirroring and optional color remap LUT. |

### Binary Layout

1. **Shape Table Header (`0x00..0x08 + shape_count * 8`):**
   - `0x00..0x03`: 4-byte ASCII version signature `"1.10"` (`31 2E 31 30`).
   - `0x04..0x07`: `uint32_t shape_count`.
   - `0x08..`: Array of `shape_count` 8-byte directory entries:
     - `+0x00`: `uint32_t shape_offset` (byte offset from table start to the 24-byte `VFX_SHAPE` header).
     - `+0x04`: `uint32_t colors_offset` (byte offset to optional embedded palette, or `0`).

2. **Individual Shape Header at `table + shape_offset` (24 bytes):**
   - `+0x00`: `uint32_t bounds` (`(width << 16) | (height & 0xFFFF)`).
   - `+0x04`: `uint32_t origin` (`origin_x = int16_t(origin >> 16)`, `origin_y = int16_t(origin & 0xFFFF)`).
   - `+0x08`: `int32_t xmin`
   - `+0x0C`: `int32_t ymin`
   - `+0x10`: `int32_t xmax`
   - `+0x14`: `int32_t ymax`
   - Active bounding dimensions computed by `FUN_1005f8f1`:
     - `width = xmax - xmin + 1`
     - `height = ymax - ymin + 1`
     - If `xmax < xmin` or `ymax < ymin`, the shape is empty (`0 x 0`).

3. **Scanline RLE Pixel Stream at `table + shape_offset + 0x18`:**
   - Decodes `height` scanlines (`y = 0 .. height - 1`), starting at `x = 0` on each scanline:
   - Read control byte `token`:
     - `token == 0x00`: **End of Scanline** — advance `y++`, reset `x = 0`.
     - `token == 0x01`: **Transparent Skip** — read next byte `skip`, advance `x += skip`.
     - `(token & 1) == 0` (`token >= 2`, even): **Run Packet** — `count = token >> 1`, read next byte `color`, fill `count` pixels with `color`, advance `x += count`.
     - `(token & 1) == 1` (`token >= 3`, odd): **Literal String Packet** — `count = token >> 1`, copy next `count` bytes as literal 8-bit palette indices, advance `x += count`.

---

## 2. VFX `"1.\0\0"` Bitmap Fonts (`FONT` Category — 3 Files)

The `FONT` directory in `MW2.PRJ` contains 3 proportional bitmap fonts:

| Entry Name | Filename | Glyphs | Point Height | Background Index | Payload Size |
|---|---|---:|---:|---:|---:|
| `BASE6X7` | `BASE6X7.FNT` | 128 | 7 px | 255 (`0xFF`) | 4,197 bytes |
| `BASE6X76` | `BASE6X76.FNT` | 128 | 14 px | 255 (`0xFF`) | 10,168 bytes |
| `BASE6X7K` | `BASE6X7K.FNT` | 128 | 14 px | 255 (`0xFF`) | 10,168 bytes |

### Engine Functions in `MW2.DLL`

| Address | Symbol / Role | Description |
|---|---|---|
| `0x1005d834` | `VFX_font_height` (`FUN_1005d834`) | Returns `*(uint32_t*)(font + 0x08)` (`point_height`). |
| `0x1005d847` | `VFX_character_width` (`FUN_1005d847`) | Returns `*(uint32_t*)(font + *(uint32_t*)(font + 0x10 + ch * 4))`. |
| `0x1006137f` | `VFX_character_draw` (`FUN_1006137f`) | Renders a single glyph onto a `VFX_WINDOW` pane with optional color translation LUT. |
| `0x100614f9` | `VFX_string_draw` (`FUN_100614f9`) | Iterates over a NUL-terminated string, advancing `x` by `VFX_character_draw` return width. |

### Binary Layout

- **Header (`0x00..0x0F`, 16 bytes):**
  - `0x00..0x03`: Magic `"1.\0\0"` (`31 2E 00 00`).
  - `0x04..0x07`: `uint32_t char_count` (`128`).
  - `0x08..0x0B`: `uint32_t point_height` (`7` or `14`).
  - `0x0C..0x0F`: `uint32_t font_background` (`255` in `MW2.PRJ` fonts).
- **Glyph Offset Table (`0x10 .. 0x10 + char_count * 4`):**
  - `uint32_t glyph_offsets[char_count]` relative to `font` buffer start (`0x00`).
- **Glyph Record at `font + glyph_offsets[ch]`:**
  - `+0x00..+0x03`: `uint32_t glyph_width`.
  - `+0x04 .. +0x04 + glyph_width * point_height`: Row-major 8-bit pixel indices (`glyph_width` bytes per scanline, `point_height` rows). Pixels equal to `font_background` are transparent; foreground pixels use index `14` (`0x0E`) by default.

---

## 3. Remaining 7 Archive Categories in `MW2.PRJ` (21 / 21 Categories = 100%)

### 3.1 `TABL` — Negated-ASCII Resource Lookup Tables (17 Files, `FUN_10025c20` at `0x10025c20`)
- 16 `.TBL` files (`GEOTABLE.TBL`, `ANIMTABL.TBL`, `CPTTABLE.TBL`, `HUDTABLE.TBL`, `MGDTABLE.TBL`, `MEKTABLE.TBL`, `PALTABLE.TBL`, `MAPTABLE.TBL`, `XYCTABLE.TBL`, `SHPTABLE.TBL`, `SNDTABLE.TBL`, `MUSTABLE.TBL`, `LUMTABLE.TBL`, `BWDTABLE.TBL`, `NTXTABLE.TBL`, `MTBTABLE.TBL`) map resource names to 16-bit `MW2.PRJ` entry IDs:
  - `0x00..0x03`: `"TABL"` (`54 41 42 4C`)
  - `0x04..0x07`: `uint32_t reserved` (`0`)
  - `0x08..0x0B`: `uint32_t entry_count`
  - `0x0C..`: `entry_count` 12-byte records (followed by a 12-byte sentinel footer):
    - `+0x00..+0x09`: `uint8_t negated_name[10]` — two's-complement negated ASCII (`decoded = (256 - raw) & 0xFF` for non-zero bytes).
    - `+0x0A..+0x0B`: `uint16_t resource_id`.
- 1 additional entry (`PIC_HDR.PIC`, 32 bytes) is an Animator Pro `.PIC` 320x200x8bpp file header template (`magic = 0x9119`, `width = 320`, `height = 200`, `bpp = 8`, `size = 64000`).

### 3.2 `LUMA` — 16x256 Luminance & Fog Shading Tables (3 Files)
- `FOG.TBL`, `STANDARD.TBL`, `TRAINING.TBL` (4,096 bytes each).
- Organized as `uint8_t shade_index[16][256]`, mapping 16 depth/illumination levels (`0..15`) and 256 palette indices (`0..255`) to shaded palette indices for Gouraud polygon lighting and distance fog.

### 3.3 `XYC` — Positioned 2D Cockpit/HUD Bitmaps & RLE Monitor Frames (20 Files)
- **5 `.XYC` Uncompressed Positioned Bitmaps** (`BOTMLINE.XYC`, `EGO.XYC`, `PAUSED.XYC`, `PCM_VOL.XYC`, `TOPLINE.XYC`):
  - 8-byte header: `int16_t width`, `int16_t height`, `int16_t x`, `int16_t y`.
  - Followed by `width * height` raw 8-bit palette indices (`8 + width * height == payload_size`).
- **15 `.RLE` Compressed Monitor Frames** (`MON_01.RLE` .. `MON_15.RLE`, `111x91` at `(209, 1)`):
  - 12-byte header: `"RLE "` (`52 4C 45 20`), `int16_t width` (`111`), `int16_t height` (`91`), `int16_t x` (`209`), `int16_t y` (`1`).
  - Followed by a stream of 16-bit little-endian command words `uint16_t cmd` decoding to `111 * 91 = 10,101` pixels:
    - `(cmd & 0x8000) != 0`: Skip `cmd & 0x7FFF` transparent pixels.
    - `(cmd & 0x8000) == 0`: Copy next `cmd` literal 8-bit pixels.

### 3.4 `TEXT` — Negated-ASCII `.XXT` Mission & String Tables (34 Files)
- Stores mission briefings, designations (`DESIG.XXT`), weapon/chassis descriptions, and shell strings with two's-complement negated ASCII bytes (`decoded = (256 - raw) & 0xFF` for non-zero bytes), delimited by CR/LF or NUL.

### 3.5 `NTXT` — Plaintext `.TXT` String Lists (51 Files)
- Standard CRLF-delimited ASCII text tables (`CREDITS.TXT`, `MECHNAME.TXT`, `MECHABBR.TXT`, etc.).

### 3.6 `MTAB` — Master Mech Chassis Table (`MECH.MTB`, 1 File, 769 Bytes)
- `0x00..0x03`: `uint32_t count = 17`.
- `0x04..0x300`: 17 fixed 45-byte records (`4 + 17 * 45 = 769` bytes):
  - `+0x00..+0x02`: `char code2[3]` — 2-letter Inner Sphere / short code (e.g. `"ds"`, `"mc"`, `"da"`).
  - `+0x03..+0x06`: `char code3[4]` — 3-letter Clan chassis prefix (e.g. `"frm"`, `"tbr"`, `"drw"`).
  - `+0x07..+0x0F`: `char internal_name[9]` — internal archive stem (e.g. `"firemoth"`, `"timbrwlf"`, `"direwolf"`).
  - `+0x10..+0x28`: `char display_name[25]` — UI display name (e.g. `"Firemoth"`, `"Timber Wolf"`, `"Dire Wolf"`).
  - `+0x29..+0x2C`: `uint32_t tonnage` (`20, 30, 35, 50, 55, 60, 65, 65, 70, 75, 80, 80, 85, 85, 100, 100, 100`).

### 3.7 `DISP` — Embedded Win32 PE Display/Dialog Modules (2 Files)
- `BWCC32.DLL` (218,144 bytes, `e_lfanew = 0x100`, `"PE\0\0"`) and `3DM.DLL` (92,160 bytes, `e_lfanew = 0x80`, `"PE\0\0"`).

## Shell pictures and video (`MW2SHELL.DLL`)

**`LAUNCH\` and `SMK\` shape tables.** These loose files (184 of them) are the same VFX
"1.10" tables. All of them parse.
- **Colours.** A shape's directory `colors_offset`, when nonzero, points at Miles VFX's
  `VFX_shape_colors` block: a U32 count, then `{U8 index, U8 r, U8 g, U8 b}` entries with
  6-bit channels. The port scales them `<< 2`, as `FUN_10063d50` does for the
  simulation's palettes; the shell's DirectDraw path is not traced.
- **Launch pictures.** `LAUNCH\LIA*6.SHP` / `LJF*6.SHP` / `LWO*6.SHP` are single 640 x 480
  mission launch pictures with 250 colours each. The versions without the `6` are
  320 x 200.
- **Shapes without colours.** The `SMK\` shapes (for example `AJFMP*.SHP`, mech pictures)
  have none and are drawn over a video's palette.
- **Port.** `VfxShape::colors` and `apply_vfx_shape_colors`; `mech2 shp <file.SHP> <shape>
  <out.ppm> [palette.PAL]`.

**Smacker videos (`SMK\*.SMK`, played through `SMACKW32.DLL`).** There are 140 files, all
"SMK2" with no header flags.
- **Frame times.** Most run at 67 ms per frame (header rate -6700, in 10 µs units, or
  67 ms); some at 100 ms.
- **Audio.** 24 files carry audio track 0:
  - 8-bit mono at 22050 Hz (`0xc0005622`): the briefing, holo projector, table and
    trainer clips;
  - 16-bit stereo at 11025 Hz (`0xf0002b11`): `MEND`, `MEND2`, `MJFLAND` and `MWOLAND`;
  - 8-bit mono at 11025 Hz: `MINTRO`.

`smacker.{hpp,cpp}` is a clean-room decoder of the published format:
- **Header and frame tables.** The 104-byte header, then per-frame sizes (bit 0 marks a
  keyframe) and types (bit 0 palette, bits 1..7 audio tracks).
- **Trees.** The four 16-bit Huffman trees (mono map, mono colours, full, type). Each is
  built from two 8-bit trees and three escape values, which become a three-entry recent-value
  cache that is reset every frame.
- **Palettes.** Delta records: keep, copy from the old palette, or a new 6-bit colour.
  Colours expand as `(c * 255 + 31) / 63`.
- **Blocks.** 4 x 4 blocks of four kinds: two-colour mono, full, unchanged and solid. Run
  lengths are 1..59, 128, 256, 512, 1024 and 2048. SMK4's doubled "full" modes are
  implemented but unexercised.
- **Audio.** DPCM through per-channel byte trees.

`mech2 smk <file.SMK> <frame> <out.ppm> [--wav out.wav]` exports a frame and the audio.
`smacker_test` decodes every video; the five full-screen movies are sampled to their first
120 frames. Checks:
- every frame decodes;
- no video is a single colour;
- the audio is a waveform, not noise: its mean sample step is below its RMS. A wrong DPCM
  decode gives noise, whose mean step exceeds its RMS.

Frames inspected by eye were correct (briefing hologram, mech-lab table, armour diagram).
No comparison against `SMACKW32.DLL` output was made.
