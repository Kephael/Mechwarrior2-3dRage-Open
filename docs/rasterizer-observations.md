# 3D Polygon Rasterization & ATI3DCIF Hardware Pipeline Observations

Reverse-engineered from `MW2.DLL` (SHA-256 `c0509cefd31887301bd86ef8cca748211af224d9cce1a40cf87d2da6e942a739`)
using Ghidra 12.1.2 through REA, and corroborated against the `MW2.PRJ` asset corpus.

---

## 1. `C3D_VTCF` 40-Byte Vertex Format (`0x100e5180` / `0x100e4ef0`)

All polygon preparation and clipping routines in `MW2.DLL` construct vertices in two global
40-byte-stride (`10 * sizeof(float) = 0x28` bytes) vertex arrays:
- `0x100e5180` (`DAT_100e5180`): Unclipped polygon vertex buffer (populated by `FUN_10026f90`, `FUN_10027070`, `FUN_10027140`, `FUN_10026ef0`, and `FUN_1002bd20`).
- `0x100e4ef0` (`DAT_100e4ef0`): Clipped output polygon vertex buffer written by the 2D Sutherland-Hodgman clipper `FUN_100266f0` (`0x100266f0`).

Each 40-byte record matches the ATI3DCIF `C3D_VTCF` floating-point vertex structure:

| Byte Offset | Float Index | Field | Description |
|---|---|---|---|
| `+0x00` | `pf[0]` | `x` | Screen-space X coordinate (`(float)*(int*)(v + 0x0c)`) |
| `+0x04` | `pf[1]` | `y` | Screen-space Y coordinate (`(float)*(int*)(v + 0x10)`) |
| `+0x08` | `pf[2]` | `z` | Screen/eye depth Z (`1.0f` for Mode 2 wireframe) |
| `+0x0c` | `pf[3]` | `s` | Homogeneous texture U (`(u / width) * w`, or affine `u / width`) |
| `+0x10` | `pf[4]` | `t` | Homogeneous texture V (`(v / height) * w`, or affine `v / height`) |
| `+0x14` | `pf[5]` | `w` | Homogeneous reciprocal depth (`focal_scale / z_eye`, or `1.0f` for affine modes) |
| `+0x18` | `pf[6]` | `r` | Red channel (`0.0f .. 255.0f`) |
| `+0x1c` | `pf[7]` | `g` | Green channel (`0.0f .. 255.0f`) |
| `+0x20` | `pf[8]` | `b` | Blue channel (`0.0f .. 255.0f`) |
| `+0x24` | `pf[9]` | `a` | Alpha channel (`0.0f .. 255.0f`, `255.0f` for opaque modes) |

---

## 2. Per-Polygon Material Dispatcher (`FUN_10026b30` at `0x10026b30`)

Registered at `DAT_1018254c = FUN_10026b30` during engine initialization (`FUN_10004620` at `0x10004620`),
`FUN_10026b30(uint vertex_count, int* vertex_ptrs, uint face_attr, uint clip_mask)` dispatches every
polygon by inspecting the high nibble `face_attr & 0xf000`:

| `face_attr & 0xf000` | Mode | Target Procedure | Call Signature & Semantics |
|---|---|---|---|
| `0x0000` | 0 | `FUN_10026f90` (`0x10026f90`) | `FUN_10026f90(n, verts, attr & 0xff, clip, 0)` — Flat unlit solid color from `DAT_10086880` float palette |
| `0x1000` | 1 | `FUN_10026f90` (`0x10026f90`) | `FUN_10026f90(n, verts, (attr & 0xff) \| 0x0f, clip, 1)` — Flat/Gouraud lit solid color modulated by `*(float*)(v + 0x38)` |
| `0x2000` | 2 | `FUN_10027140` (`0x10027140`) | `FUN_10027140(n, verts, attr & 0xff)` — Wireframe line loop closed by copying `v[0]` to `v[n]` and calling `FUN_10064d30` (`ATI3DCIF_RenderPrimStrip`) |
| `0x3000` | 3 | `FUN_1002a530` (`0x1002a530`) | `FUN_1002a530((attr & 0xff0) >> 4, n, verts, -1, 0, clip)` — Camera-aligned billboard sprite quad |
| `0x4000` | 4 | `FUN_10027070` (`0x10027070`) | `FUN_10027070(n, verts, attr & 0xff, clip)` — Smooth Gouraud vertex-colored polygon |
| `0x5000` | 5 | `FUN_1002bd20` (`0x1002bd20`) | `FUN_1002bd20(attr & 0xff, n, verts, (attr >> 8) & 0xf, 0, 1, clip, 0)` — Perspective-correct lit textured polygon (no texel alpha) |
| `0x6000` | 6 | `FUN_1002bd20` (`0x1002bd20`) | Sets `DAT_10182534 = 1` (color-key transparency), calls `FUN_1002bd20(..., persp=1, alpha=0)`, restores `DAT_10182534` |
| `0x7000` | 7 | `FUN_1002bd20` (`0x1002bd20`) | `FUN_1002bd20(attr & 0xff, n, verts, (attr >> 8) & 0xf, 0, 0, clip, 0)` — affine textured polygon, opaque like mode 5 (`FUN_100649e0` sets no blend state). Binding `0x8c` (396, the canopy glass) passes the sky scroll (`DAT_10182434`) and the camera turn (`-(+0xc + +0x10)`) instead, and `FUN_1002bcd0` rotates its UVs; with the sky option off it is the flat colour `DAT_10182724` |
| `0x8000` | 8 | `FUN_1002bd20` (`0x1002bd20`) | `FUN_1002bd20(attr & 0xff, n, verts, 0x0f, 0, 0, clip, 1)` — Affine unlit fullbright texture (texel alpha) |
| `0x9000` | 9 | `FUN_1002bd20` (`0x1002bd20`) | `FUN_1002bd20(attr & 0xff, n, verts, (attr >> 8) & 0xf, 0, 1, clip, 1)` — Perspective-correct lit textured polygon (texel alpha) |
| `0xa000` | 10 | `FUN_1002bd20` (`0x1002bd20`) | Sets `DAT_10182534 = 1` (color-key transparency), calls `FUN_1002bd20(..., persp=1, alpha=1)`, restores `DAT_10182534` |
| `0xb000` | 11 | `FUN_1002bd20` (`0x1002bd20`) | `FUN_1002bd20(attr & 0xff, n, verts, -0x80000000, 0, 1, clip, 1)` — Perspective-correct unlit textured polygon (`r = g = b = 255.0f`) |
| `0xf000` | 15 | `FUN_1002c5e0` (`0x1002c5e0`) | Extracts precomputed RGB color from texture slot `(attr & 0xff) + 256` (`DAT_10094d14..1c`) and renders via `FUN_10026ef0` |

**The main view rewrites every queued polygon's word first.** `FUN_1002b370` stores
`(*DAT_10182548)(face attr, depth)` in the queue entry (`psVar7[1]`), and the flush at
`0x10029fa0` hands that word, not the face's, to `DAT_1018254c` with clip 0xf. `FUN_10004620`
sets `DAT_10182548` to `LAB_1002a0c0`. With `DAT_1018251c` clear (it selects the image
enhancement colouring at `0x1002a0eb`) and the colour bank `DAT_10182528` (read at
`0x10003dae`, `0x1002a312`, `0x1002a3bf`, never written) zero, its normal path returns:

| Mode | Returned word | Effect on the dispatcher above |
|---|---|---|
| 0 (`0x1002a310`) | `((attr & 0xf00) >> 4) \| ((attr & 0xf0) >> 4)` | palette row from the light nibble, column from the colour's high nibble; the low nibble is unused |
| 1, 4 (`0x1002a3b7`) | `mode \| ((attr & 0xf00) >> 4)` | mode 1 draws palette `(light << 4) \| 0xf`; mode 4 ignores the byte |
| 2 (`0x1002a347`) | `0x2000 \| ((attr & 0xff0) >> 4)` | line colour `(light << 4) \| (colour >> 4)` |
| 3 (`0x1002a358`) | unchanged, or `0xf000 \| ((attr & 0xff0) >> 4)` when `DAT_10182538 & code` | texture category masked |
| 5..11 (`0x1002a378`) | `mode \| (attr & 0xff)`, or `0xf000 \| (attr & 0xff)` when masked | the light nibble never reaches `FUN_1002bd20` (light 0) |
| 12..15 | `mode` | the colour byte is dropped |

The shim's one-frame primitive log (`MW2_CIF_PRIMS`) on MAROSCN1 confirms it: the hangar the
player starts in (`TL1MKHGR.WTB`, mode-0 faces `0x0004`) is submitted with vertex colour
(0, 0, 0), palette 0, although `DAT_10086880` index 4 is (0, 0, 60) by then (probe `pal` line),
and its three `0x0030` faces with palette 3, (252, 204, 0). `native_texture_face_attr` now
implements the whole normal path; before, it covered only the masked cases, so the port drew
the hangar interior dark blue and MAROSCN1's mode-1 faces (`0x970`, `0xa50`, `0xf20`) with the
wrong row. No shipped world has a mode-7 face with light 0xf, so dropping the textured light
nibble changes no picture.

**Fire and smoke face the camera.** `FUN_1002cde0` (the camera update, once per frame)
ends with `FUN_10011ad0` (the SCRG ground) and `FUN_1002dbd0`, which walks the draw-node
list (`DAT_1017f6a0`, linked through +8) and turns every node of class 0x10 (fire) or 0x60
(smoke) with a transform: `FUN_1000ffe0(transform, 0, pitch, heading, 0)` with heading
`FUN_1002f180(camera.x - x, camera.z - z)` and pitch 0, or heading 180 and pitch -45 while
the map is up (`FUN_10003c70`, `DAT_10178b7c == 4`). `FUN_1000ff40` replaces the local 3x3
only (the OBJ scale stays) and `FUN_10010290` refreshes the world transforms. These models
are single quads (`FIR1_3.WTB`: 1372 x 1200 at scale 4, face normal +z), so without the turn
the back-face test in `FUN_1002b370` drops every fire seen from its back. The original's
MAROSCN1 frame has `fir1_3`'s quad at (395..626, 79..280), the corners of a quad turned
about 62 degrees toward the camera; the port drew no fire until `face_scene_sprites` ran
after the ground update in the viewer.

**`FUN_1002bd20`'s last argument is texel alpha, not filtering.** `FUN_100649e0` turns it
into flag 2, ATI3DCIF state 10 = 3 (texel alpha mask), and `FUN_1002a480` into its own
bit 0. Filtering is state 9 alone. It is set once from the Filter option and never per draw
(the AMY capture logs one `state 9 = 0x1`), so with the option on every textured mode is
bilinear, the mode 5 sky included. The port filters all textured modes when
`SceneMaterialContext::texture_filter` is set.

**Texel alpha.** Textures go to the driver as the CEL's raw 16-bit words (`FUN_10024640` loads
the resource, and `FUN_10064570` copies it), so bit 15 is the alpha. 765 of the 1404 CELs in
MW2.PRJ have texels with it clear (37% of all texels), nearly all black; 11 have clear texels
that are not black. With texture op 3 those texels are transparent. That covers modes 3 and
8–11. Mode 6 passes 0 and draws them, and `DAT_10182534` (modes 6 and 10) only makes the UVs
affine.
- The port keeps the bit as `Image::alpha_clear` (`decode_cel`) and masks on it for those
  modes. Before, it keyed black texels in modes 6 and 10 and in sprites instead.
- With bilinear filtering, clear texels drop out of the 2x2 blend, and the pixel is clear
  when the nearest texel is (the shim's rule).

**Mode 3 sprites (`FUN_1002a530`).** The face's vertices are classified by their u/v
(+0x14/+0x18):
- A has u and v both zero.
- B has u zero and v nonzero.
- A negative v on B or on the third vertex mirrors the sprite.

From the screen points, with h = ((B.y − A.y) >> 1, (B.x − A.x) >> 1), the quad is A ∓ h and
B ± h: a square of side |AB| standing on the segment. Its UVs come from 0x10182740:
(0,0) (1,0) (1,1) (0,1), with u swapped in pairs when mirrored. It is drawn by
`FUN_1002bd20(binding, 4, quad, -1, 1, 0, clip, 1)`:
- the binding `(attr & 0xff0) >> 4` with no +0x100;
- affine and unlit (white);
- filtered, through `FUN_100649e0` with flag 2, which sets texture op 3 (the texel alpha
  mask).

The training missions' scrolling ground (`TNW1SCR1.WTB`, 20 such faces on binding 36,
SPTNWF01 shrubs on alpha-clear black) is the main user. The corners' depth is left unset
by the original; the port gives A's corners A's depth and B's corners B's
(`SoftwareFramebuffer::rasterize_sprite`). Before this the port drew the triangles as
textured polygons, which showed as black shards.

---

## 3. Textured Polygon Setup & Perspective UV Math (`FUN_1002bd20` at `0x1002bd20`)

1. **Canopy Reflection UV Rotation (`param_1 == 0x8c`, `FUN_1002bcd0` at `0x1002bcd0`):**
   - When `param_1 == 0x8c` (low byte `140` -> binding `396`), `FUN_1002bd20` converts the canopy angle to radians (`angle * 0.017453292f`), computes `cos` and `sin`, adds horizontal pan `param_5 * 1e-5f`, and rotates normalized UVs around the texture center `(0.5, 0.5)`:
     $$u' = \cos\theta \cdot (u - 0.5) - \sin\theta \cdot (v - 0.5) + 0.5$$
     $$v' = (v - 0.5) \cdot \cos\theta + (u - 0.5) \cdot \sin\theta + 0.5$$
2. **Texture Table & On-Demand `.555` `CEL` Cache Lookup (`FUN_10024640` at `0x10024640`):**
   - Adds `0x100` (`256`) to `param_1` when `param_5 == 0`, indexing into the 512-entry `TextureTable` at `DAT_100930e0` (7 words = 14 bytes per binding) and `DAT_10094d10` (20 bytes per group frame).
   - If the `CEL` pointer at `DAT_10094d20[iVar7 * 5]` is `NULL`, calls `FUN_10024640` to load the `.555` `CEL` entry from `MW2.PRJ`.
   - Reads `width = *(int16_t*)cel_ptr`, `height = *(int16_t*)(cel_ptr + 2)`, and `texels = cel_ptr + 4`.
3. **Homogeneous Perspective vs. Affine Texture Coordinates:**
   - **Affine path (`param_6 == 0 || DAT_10182534 != 0`):**
     - `pf[5] = w = 1.0f`
     - `pf[3] = s = u / (float)width`
     - `pf[4] = t = v / (float)height`
   - **Perspective-correct path (`param_6 != 0 && DAT_10182534 == 0`):**
     - `pf[5] = w = *(float*)(camera_ctx + 0x8c) / z_eye`
     - `pf[3] = s = (u * w) / (float)width`
     - `pf[4] = t = (v * w) / (float)height`
   - Modes 6 and 10 therefore take the affine path: `DAT_10182534` is 1 for their call.
     Outside those calls `DAT_10182534` is the texture-perspective option (`0x10062a00`
     stores `value == 0`), and `FUN_10011f50` forces it to 1 for some instrument views.
     The port takes the option as on, so modes 5, 9 and 11 are perspective-weighted and
     the others affine. The orthographic radar/map path keeps this rule
     (`rasterize_screen_polygon`): w comes from the true vertex depth, though the screen
     points are orthographic. See cockpit-rendering-observations.md.

---

## 4. 2D Sutherland-Hodgman Screen Clipper (`FUN_100266f0` & `FUN_10064eb0`)

`FUN_100266f0(int num_verts, uint clip_mask, uint interp_flags)` clips the polygon in `0x100e5180`
against up to four 2D viewport planes in sequence, ping-ponging vertex pointers between two 255-entry
pointer arrays (`local_7f8` and `local_3fc`) and writing newly interpolated intersection vertices via
`FUN_10064eb0` (`0x10064eb0`):

1. **Bit `0x2` (Right Plane):** `x <= (viewport_right - viewport_left + 1)` (`axis = 1`)
2. **Bit `0x4` (Top Plane):** `y >= 0.0f` (`axis = 2`, tested via IEEE-754 sign bit `(uint)y < 0x80000001`)
3. **Bit `0x1` (Left Plane):** `x >= 0.0f` (`axis = 1`, tested via `(uint)x < 0x80000001`)
4. **Bit `0x8` (Bottom Plane):** `y <= (viewport_bottom - viewport_top + 1)` (`axis = 2`)

`FUN_10064eb0` interpolates attributes according to `interp_flags`:
- Bit `0x1`: Interpolate `r, g, b` (`pf[6..8]`)
- Bit `0x2`: Interpolate `a` (`pf[9]`)
- Bit `0x4`: Interpolate `s, t` (`pf[3..4]`)
- Bit `0x8`: Interpolate `w` (`pf[5]`)

Finally, `FUN_100266f0` copies the surviving `C3D_VTCF` vertices contiguously into `0x100e4ef0`.

---

## 5. ATI3DCIF Hardware Submission & Mipmap Generation (`0x10063af0`–`0x10064d30`)

| Address | Procedure | Role in ATI3DCIF Backend |
|---|---|---|
| `0x10063af0` | `FUN_10063af0` | Calls `_ATI3DCIF_Init_0`, `_ATI3DCIF_ContextCreate_0`, and sets initial `ContextSetState` states (`1, 2, 5, 9, 10, 11`) |
| `0x10063c40` | `FUN_10063c40` | Binds the render target surface (`state 0xd`), pitch (`state 0xe`), pixel format (`state 0xf`), and clip rect (`state 0x10`, `640x480`) |
| `0x10063d10` / `0x10063d30` | `FUN_10063d10` / `FUN_10063d30` | Wrappers around `_ATI3DCIF_RenderBegin_4` and `_ATI3DCIF_RenderEnd_0` |
| `0x10063d50` | `FUN_10063d50` | Expands 256-entry 6-bit VGA `.COL` palette into float RGB table at `DAT_10086880` (`(float)(byte << 2)`) |
| `0x10063eb0` | `FUN_10063eb0` | Builds fan-triangulated `C3D_PVTCF` pointer triples `(v[0], v[k+1], v[k+2])` (`count * 3 - 6` pointers) at `0x10086080` / `0x10086480` |
| `0x100640e0` / `0x100641a0` | `FUN_100640e0` / `FUN_100641a0` | Populates `C3D_TMAP` descriptor (`size = 0x44`, mipmap pointers at `+0x08..+0x30`, format `3` = ARGB1555) and calls `_ATI3DCIF_TextureReg_8` / `_ATI3DCIF_TextureUnreg_4` |
| `0x100643b0` | `FUN_100643b0` | 2x2 box-filter RGB555 mipmap generator: averages 4 texels per 5-bit channel and forces bit 15 (`0x8000`) high via `((sum_r \| 0x83) >> 2) << 10` |
| `0x10064930` | `FUN_10064930` | Submits untextured flat/Gouraud triangle list via `_ATI3DCIF_RenderPrimList_8` (`state 4 = 3`, `state 5 = 0`) |
| `0x100649e0` | `FUN_100649e0` | Submits affine/canopy textured triangle list via `_ATI3DCIF_RenderPrimList_8` (`state 5 = 1`, `state 8 = 0`) |
| `0x10064b60` | `FUN_10064b60` | Submits perspective-correct / color-keyed textured triangle list via `_ATI3DCIF_RenderPrimList_8` (`state 5 = 1`, `state 7 = 1`, `state 8 = 0 or 3`) |
| `0x10064d30` | `FUN_10064d30` | Submits wireframe line strip via `_ATI3DCIF_RenderPrimStrip_8` (`state 2 = 0`, `state 4 = 1`) |
