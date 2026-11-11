# Reference ATI3DCIF driver

The user supplied `wme-j5-30-1-b02.exe` (ATI Rage Pro drivers for Windows 98/ME,
SHA-256 `7344838553d41fe9ac74b42d3fd159c9a8bf33b651cd75008e21523568559a26`). It was
unpacked with `7z` without running it. `ATIDrive/ATI3DCIF.DL_` (SZDD) expands to
`ATI3DCIF.DLL`, SHA-256 `8d6e780e3222af76dabb08f8509f56ab5c99abb0f3411d782a9d0c09e0ac3688`,
"ATI Technologies 3D Rage CIF" 4.12.2696 (October 1999, Rage Pro). Both stay in ignored
`scratch/ati-driver/`. MW2's ATI edition dates from 1996 and targeted the first 3D Rage;
this is a later build of the same API, so it is a reference, not the shipped driver.

## Why it cannot replace the shim

It exports every function `MW2.DLL` imports, under the same decorated names, plus later
additions (palettes, meshes, indexed primitives). `ATI3DCIF_Init` (`0x10005870`,
`ev_fcd53a201570117689fd282c2302e64dba74cdcddcf6a6a2f938f61a4ff44cbf`) reaches the
hardware only through `GDI32!ExtEscape` into ATI's Windows 9x display driver: escape
`0x7306` (presence), `0x73f0` (adapter record: chip `0x4741`, revisions `0x305..0x408`)
and `0xc03` (register access). Under Wine there is no such driver, so `Init` returns 1;
everything after it programs Rage registers through a command FIFO.

## Contract checks against the shim

From `ContextSetState` (`0x10009830`, a 0x27-entry handler table at `0x10027128`),
`TextureReg`, `RenderPrimList` and `RenderPrimStrip`
(`ev_551828743363e6997e7a915e6c452b51d2ab5022740f0021c2ca8858ea40e367`) and the handler
disassembly:

- Texture descriptor (0x44 bytes): size, mipmap flag, level pointers from dword 2,
  log2 width/height at dwords 13/14, format at 15, chroma key at 16 (`R | G<<8 | B<<16`),
  palette at 17 for palettised formats. Formats: 1/2 4/8-bit palettised, 3 1:5:5:5,
  4 5:6:5, 6 32-bit, 7 3:3:2, 0xf 4:4:4:4. The key is converted to the texel format
  (format 3: red in bits 10..14). This matches the shim.
- Primitive types (context `+0xe8`): 0 lines, 1 triangles, 2 quads, 3 rectangles,
  4 points. Vertex stride is 40 bytes for vertex type 3 (MW2 sets 3) and 44 otherwise.
  Triangle strips alternate winding; quad strips advance two vertices.
- State 7 writes bits 22..23 of register index `0x7f` (`SCALE_3D_CNTL`, the
  texture-lighting function): MW2's 1 is modulate.
- State 14 (pitch) must be a multiple of 8 and is stored as pitch/8 in
  `DST_OFF_PITCH` bits 22+: MW2's 0x280 is 640 pixels.
- State 15 (format) sets `DP_PIX_WIDTH` bits 0..3 (register index `0xb4`): 3 is 15-bit
  5:5:5, 4 is 16-bit 5:6:5.

These confirm the shim's surface and texture assumptions. The capture's wrong colors
came from elsewhere: comparing the shim's own 3D-layer dumps (`MW2_CIF_DUMP`) with the
screen showed every pixel written as 1:5:5:5 and displayed as 5:6:5 (a sky pixel
(74,49,106) became (33,154,107), exactly the 5:5:5 bits read as 5:6:5).

## Display format under Wine

`MW2.DLL` sets `SetDisplayMode(w, h, 16)` (`0x100056c0`) and reads the surface
description (`GetSurfaceDesc` into `0x101787f0`) but never its color masks: its palette
is RGB555 (`FUN_1002a860`) and it gives ATI3DCIF format 3. ATI's 16-bit modes were
5:5:5; Wine's 16-bit DirectDraw surfaces are 5:6:5, and Wine cannot profile video modes
on a 15-bit X display ("SYSERR_VFXDRIVER: Error profiling video modes").

The shim's compat layer therefore hooks `DDRAW!DirectDrawCreate` in `MW2.DLL`, then
`IDirectDraw::CreateSurface` and the surface `Lock` (`+0x64`) and `Unlock` (`+0x80`).
Locking a 16-bit 5:6:5 surface converts the locked area to 5:5:5 for the game; unlocking
converts it back, which is lossless for anything written as 5:5:5. MW2 builds its
textures inside DirectDraw surfaces, so after unlocking they hold 5:6:5; the shim
records the converted surface ranges and decodes format-3 textures found there as
5:6:5 (with the chroma key compared in that format), as the Rage would have read its own
5:5:5 copy. `MW2_CIF_NO_555=1` disables the conversion.

With this, the original's AMY start (`scratch/original-vs-port-colour.png`, local)
matches the port closely: sky (74,49,107) against the port's (66,49,99), the ground,
the HUD colors and the radar ring. Remaining visible differences: the original draws
grey Gouraud-shaded struts and an overhead band through ATI3DCIF (3D geometry, so not
the XYC cockpit art, which `MW2.DLL` never uses) that the port does not draw; its sky
is flat where the port's is a textured gradient (an artefact of launching with an upper-case
mission name, see [terrain-observations.md](terrain-observations.md)); and its radar shows
no terrain image (radar layouts draw no geometry; the port's did, see
[cockpit-rendering-observations.md](cockpit-rendering-observations.md))
at that moment. The struts have since been traced to the player's REPR-4 cockpit model
and are drawn by the port ([cockpit-rendering-observations.md](cockpit-rendering-observations.md)).

## The remaining states MW2 sets

MW2 sets states 1 = 3, 2, 4, 5, 6, 7 = 1, 8, 9, 10, 11 = 1, 12 = 0 and 13..16
(`FUN_10063af0`, `FUN_10063c40`, the submitters at `0x10064930..0x10064d30`).

- **8, perspective** (`0x100071b0`): 0 is off and 1..9 select the correction quality;
  the value is a subdivision factor (1.9 down to 1.1, `DAT_1002a0ec`). Context
  `+0x1c0` = value != 0. MW2 sets 0, or 3 for faces with attr `& 0x600`
  (`FUN_10064b60`). The shim divides per pixel for any nonzero value.
- **9, texture filter** (`0x10007300`): a jump table at `0x100073dc` calls two
  methods (`+0x88` min, `+0x8c` mag) with these values: 0 → (0, 0); 1, 2 → (2, 1);
  3 → (1, 0); 4 → (1, 1); 5 → (3, 1), Rage Pro (chip >= 0x401) only; 6 → (2, 0).
  This matches the SDK names point/2x2 magnification and point/2x2/mip-linear/
  trilinear minification. MW2 sets 4 at start (`0x10063bc1`), then
  `FUN_100648a0(0|1|2)` from its filter setting. The AMY capture uses 1. The shim
  bilinear-filters magnification for 1, 2, 4 and 5 and minification for every value
  except 0 and 3. For 3, 4 and 5 on mipmapped textures it selects the nearest level by
  the per-pixel footprint, without the trilinear blend.
- **10, texture op** (`0x10007400`, table `0x100075a0`): 1 enables the chroma key
  (method `+0xd4`). 2 enables the texel alpha (`+0x94`). 3 enables it plus the alpha
  mask (`+0x9c`) and clears bit 29 of `SCALE_3D_CNTL` (register `0x7f`). MW2 uses 3
  for faces with flag 1 (`FUN_10064b60`) and 0 otherwise. Its chroma key is always
  `0xffffff`, so it is never used for transparency.
  - Measured in the AMY run: transparent texels have alpha bit 0 (one texture had
    1000 opaque texels and 3096 clear ones, all black). Opaque black keeps bit 15
    set.
  - Before this, the shim treated any nonzero state 10 as a chroma key and drew these
    texels black. It now masks on the alpha bit.
  - The compat layer keeps that bit in the low green bit of Wine's 5:6:5 surfaces.
    The 5→6-bit expansion only repeats the top bit there, so the round trip is
    lossless.
- **11/12, alpha blend source/destination** (`0x100075b0` writes bits 16..18 of
  `SCALE_3D_CNTL`). MW2 only sets 1 and 0 (one, zero: no blending), which the shim
  matches by writing opaquely.
- **4, shading**: MW2 uses 3 (Gouraud) for triangles and 1 (solid colour, state 3)
  for its line strips, as the shim does. **7** = 1 is modulate (above).

Hardware details the shim does not model: subpixel and fill rules, dithering, the Rage's
texel-centre convention and perspective subdivision error.

## Shim review (2026-10-22)

The shim was read against the entry points `MW2.DLL` actually drives, decompiled again this
pass (`ev_3d9309eee9fa4c154973c5965546ef4a9823af505cf0829800cd649725abd19a`):

- `FUN_10063af0` (init) sets 12 = 0, 11 = 1, 1 = 3, 2 = 1, 9 = 4 then the filter option
  (`FUN_100648a0`: 0, 1 or 2), 5 = 1, 10 = 3. `FUN_10063c40` sets 13 (the locked back
  buffer), 14 = (lock pitch + 1) / 2 in pixels, 15 = 3 and the 16 rectangle
  `{0x1df, 0, 0, 0x27f}`; the shim sorts the pair, so the order of the rectangle's words
  does not matter. An instrument view sets 16 to its pane's rectangle (the target camera:
  349, 20, 428, 122) and submits vertices relative to the pane with 13 still at the frame, so
  the viewport is the origin of the vertex coordinates as well as their clip; the shim adds
  its corner to every vertex.
- `FUN_10064930` (Gouraud polygons, 5 = 0, 4 = 3) and `FUN_10064b60` (textured, 10 = 3 for
  attribute bit 1 else 0, 8 = 3 for `& 0x600` else 0, 6 = handle, 7 = 1, 5 = 1) fan each
  n-gon into `3 (n - 2)` vertex pointers and call `RenderPrimList`. `FUN_10064d30` (5 = 0,
  2 = 0, 4 = 1, 3 = the packed colour) is the only `RenderPrimStrip` caller, for line strips,
  and restores 2 = 1 / 4 = 3 afterwards. So triangles lists, solid line strips and the
  states above are the whole contract; the shim's quad, rectangle and point paths and its
  quad-strip handling are never exercised.
- Every texture level the game registers lies inside a converted DirectDraw surface
  (`TextureReg ... in565=` in the log: level 0 and all seven mip levels of the two mipmapped
  128x128 maps). The shim now records the test per level rather than taking level 0's
  answer for all of them.
- The frame summaries of the 60-second runs show 600..1000 triangles and no lines per
  frame; the line path is exercised by the radar ring and the map only.

Not modelled, and visible only as sub-texel differences against the port: the Rage's
sub-pixel and fill conventions (the shim samples pixel centres and draws shared edges
twice, harmless without blending), dithering, the perspective-correction subdivision error
(the shim divides per pixel) and the trilinear blend of filter 5 (never set by MW2). Colour
packing truncates to 5 bits where the Rage dithered. The compat layer assumes a 16-bit
5:6:5 surface; a nested lock of a surface already converted is left alone. Lines now walk
exactly their Bresenham length instead of a fixed pixel budget. The `MW2_CIF_PROBE` sampler
dereferences the game's mover pointers and is diagnostics only.
