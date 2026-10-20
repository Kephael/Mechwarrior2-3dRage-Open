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
is flat where the port's is a textured gradient; and its radar shows no terrain image
at that moment. The remaining state handlers (shading, blending, fog, filtering,
perspective) are still to be read.
