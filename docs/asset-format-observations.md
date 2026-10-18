# ATI edition asset observations

These findings come from read-only byte inspection of the supplied media, not
from execution. Reproduce with `python3 tools/inspect_assets.py extracted/MW2.PRJ`.
The C++ implementation separately verifies framing and bounds. The parent REA
investigation corroborated BWD iteration in function `0x1003ea60` and PRJ directory
iteration in `0x1003b410`; retained evidence is in `evidence/rea-session.json`.

## Identity and coverage

`extracted/MW2.PRJ`: 46,409,421 bytes, SHA-256
`3487f669d46de6d4949e85147e1e035c76fc511e24339c7817689a2ae26f198e`.
`extracted/MECH2/MW2.PRJ` is a 22-byte placeholder, not a second game archive.
All offsets below are hexadecimal where prefixed `0x`; all numbers are little
endian. Field meanings distinguish proven framing from inferred semantics.

## PRJ framing (high confidence, complete supplied archive)

Root: `PROJ` at 0; uint32 at 4 equals file length minus 8. `DDIT` at `0xc`.
Directory count uint16 at `0x18` is 23. Records start at `0x1a`, stride 24:

| Relative offset | Field |
|---|---|
| 0 | category, 4 bytes |
| 4, 8 | INDX absolute offset and total length, uint32 |
| 12, 16 | SYMB absolute offset and total length, uint32 |
| 20, 22 | uint16 values 62 and 58; exact purpose unresolved |

The first category is FREE and uses a different layout; skip it for live asset
enumeration. INDX header is 22 bytes: magic at 0, uint32 length excluding 8 at 4,
opaque uint32 at 8, category at 12, capacity uint16 at 16, used slots uint16 at
18 and repeated at 20. Slots are absolute DATA offset and total size, two uint32.
Slot 0 is empty. All live slots are consistent with category and ID metadata.
SYMB header is 22 bytes, followed by 18-byte records (16-byte name, uint16 ID).
SYMB entries are sorted by name, not necessarily ID. Its capacity is at 16 and
used count at 18; the uint16 at 20 is opaque and zero in this archive. All 10,896
symbol names and IDs were cross-checked against DATA records. The C++ reader
validates DDIT allocation and record count, both table capacities and lengths,
reserved index slot zero, empty slots beyond the used extent, and one-to-one
live symbol references. The supplied archive has no holes among live IDs;
the reader does not use an empty slot as an early termination marker.

DATA header is 62 bytes: magic at 0, uint32 total length minus 8 at 4, category
at 12, uint16 ID at 24, 16-byte name at 30, 16-byte filename at 46. Payload starts
at 62. Remaining header fields are retained but not assigned meanings. Example:
POLY ID 1 DATA is at `0x2954`, total length 746; payload `0x2992`, filename
`AA1BLADE.WTB`. INDX is at `0x9ed70c`, SYMB at `0x9fad3a`.

Live resources: 10,896. Categories: POLY 6574, TABL 17, ANIM 38, CPIT 1,
HUD 20, MGEO 55, MEK 97, AIT 9, PAL 161, CEL 1404, XYC 20, FONT 3,
SHP 297, SNDS 411, MUS 26, LUMA 3, TEXT 34, BWD 1672, DISP 2, NTXT 51,
MTAB 1. ARCH has no live resource.

## BWD chunks (high confidence framing, unknown most payload semantics)

Header is 12 bytes: `BWD\0`, uint32 total file size, uint32 maximum allowed chunk
size. At byte 12, repeat 4-byte tag plus uint32 total chunk size including the
8-byte header. Every one of 1,672 archive resources ends exactly on a chunk
boundary, and every chunk obeys the maximum. Standalone USERSTAR.BWD is 328 bytes,
SHA-256 `6838b3d22f7f3fa14716a633092844311dfa52dcd6fb3f8bd553d6a760b334c7`;
its chunks begin `REV` at 12, `DTBL` at 24, `GPS` at 52, 144 and 236.

Common tags include BMPJ (24,190), OBJ (14,335), BMID (12,292), BSEC (3,404),
GT (2,966), INCL (2,052). The scanner emits all counts. Example INCL in
MW2_SHT1.BWD at absolute `0x23e3b04` has size 20, uint16 at chunk+8 = 58,
string at chunk+10 = `mw2_xpl1`. This supports a named-resource reference
hypothesis; loading/assembly semantics still require binary corroboration.
OBJ in AIRCRF1A.BWD at `0x239fd56` is 60 bytes; its transform/parent fields
have not been established. Do not infer world assembly from this name alone.

## WTBO geometry (high confidence framing and indices)

All 6,574 POLY resources contain WTBO objects. Some concatenate several complete
objects. Parse until the payload ends: 8,458 objects total, 152,979 vertices,
150,046 faces. Concatenation is observed; calling these objects LODs or mesh
parts is currently an inference.

Object header: magic `WTBO`, opaque uint32 at 4, 16-byte name at 8, uint16 vertex
count at 24, uint16 face count at 26, uint32 flags at 28. Normal layout has
40-byte vertices: signed int32 x/y/z at 0/4/8; three little-endian doubles at
12/20/28 (normal-vector candidates); two uint16 at 36/38 (UV candidates).
Faces begin after all vertices. Header is 32 bytes: 6 opaque bytes; three
doubles at 6/14/22 (normal-vector candidates); uint16 corner count at 30.
Indices are uint16 starting at 32. Allocate index slots according to
`max(4, 3*((corner_count+1)//3)+1)`; all indices are less than vertex count.
Three/four corners occupy 40 bytes; five/six/seven occupy 46 bytes. Padding
contents are not guaranteed zero. Two dummy/light faces have one vertex.

Observed flags are 0, 2, 3, 4096 and 4098. Exactly one resource has flags 3:
TH1_FULL.WTB, DATA at `0x478eb4`, payload 3510 bytes, 139 vertices, 99 faces.
It uses 16-byte vertices (xyz int32 followed by 4 opaque bytes) and 4-byte face
headers (opaque uint16, count uint16), followed by the same padded index array.
This compact form parses to the exact end; broad flag bit meanings remain
unknown. Every supplied WTBO resource parses exactly with these two layouts.

Signed XYZ geometry and face connectivity are sufficient for a geometry
preview. Rendering colors, normals, texture assignment, winding, units,
coordinate-system orientation and animation require further verification.

## Palette and texture observations

All 161 PAL files have `.COL` extension and exactly 768 bytes, each value 0–63.
ALLBLK is zero; ALLRED repeats `[33,0,0]`, supporting RGB triples. Expanding to
8-bit display RGB is a modern rendering choice until original conversion is
corroborated. CEL contains 1,404 `.555` files, all with uint16 width and height
followed by exactly width*height*2 bytes. REA function `0x100643b0` corroborates
three five-bit channels at bit offsets 0, 5 and 10, with bit 15 forced in the
downsample output. Assigning those channels to RGB remains an assumption;
the high-bit behavior alone does not prove transparency semantics. The port's
mipmap implementation follows the recovered channel arithmetic.

## Validation and scope limits

`tests/assets_test.cpp` tests compact/normal polygons, signed positions,
concatenation, every truncation of small valid objects, invalid indices, BWD
zero/overflow lengths, a generated PRJ fixture and every truncation of it,
oversized directory/table/data offsets and counts, mismatched categories,
invalid symbol references, and optionally every original BWD/WTBO via archive path.
The corpus is static validation, not original-engine runtime equivalence.
All other resource codecs and gameplay systems remain unresolved in this report.
