# BWD object, representation and image-reference observations

This is a static, complete-corpus byte survey of `extracted/MW2.PRJ`. It does not
execute the game or establish mission/gameplay behavior. The source SHA-256 is
`3487f669d46de6d4949e85147e1e035c76fc511e24339c7817689a2ae26f198e`.
Reproduce the counts and complete selected-resource chunk records with:

```sh
python3 tools/inspect_world.py extracted/MW2.PRJ \
  --sample AIRCRF1A.BWD --sample TIMBRWLF.BWD --sample MW2_XPL1.BWD \
  --output evidence/world-byte-observations.json
```

Offsets in field tables are relative to the beginning of the chunk, including
its eight-byte tag/length header. Integers are little endian. The script uses
offset-based labels so interpretations can be revised without losing raw facts.

## Complete-corpus correspondences

All 1,672 archive BWD resources were scanned to exact chunk boundaries.

| Chunk | Count | Total size | Observed correspondence |
| --- | ---: | --- | --- |
| OBJ | 14,335 | Always 60 | Every value at +56 resolves a live POLY resource |
| INCL | 2,052 | Always 20 | 1,877 numeric IDs and names match BWD resources; 175 use special ID `0xfffe` and loose-file names |
| BMPJ | 24,190 | 24,189 are 20; one is 16 | Every uint16 at +8 and name at +10 matches the same CEL resource |
| BMID | 12,292 | Always 12 | uint16 at +10 is always `0xffff`; +8 ranges from 0 through 509 |
| REPR | 229 | Always 8 | Empty marker; selected models repeat OBJ identifiers after these markers |
| ENDR | 55 | Always 8 | Empty marker; ends the repeated groups in the selected models |

OBJ+58 is zero in all 14,335 instances. Thus a survey reading uint32 at +56
matches the same resource IDs as reading uint16. **The binary loader's signed
16-bit read at +56, reported by the concurrent REA investigation, is the stronger
width evidence.** Use signed 16-bit POLY IDs in a reconstruction; do not infer a
32-bit semantic field merely from zero padding in the corpus.

Likewise BMPJ is not a mesh reference: its ID/name pairs match CEL, while OBJ's
mesh field matches POLY. BMID's first field is not established as a direct CEL
ID: 58 instances have values without a matching CEL record, and its placement
among BMPJ/BSEC groups suggests an index into a separately built image table.
The table semantics require loader evidence.

The single short BMPJ is in `TNW1SCRI.BWD`, archive offset `0x2594666`, raw bytes
`424d504a100000002703736e6f770000`: CEL ID 807, name `snow`. A parser must obey
the recorded chunk size rather than always consuming 20 bytes.

## OBJ field candidates and binary corroboration boundary

| Chunk offset | Stored width | Byte-level observation / interpretation |
| --- | --- | --- |
| +8 | int16 | Object identifier, observed range 0–604 |
| +10 | int16 | Parent identifier candidate; 5,144 values are -1, 2,920 are -2; other values point into object-ID space |
| +12 | int16 | Type candidate; values include -1, 0, 1, 4, 5, 6 and 7 |
| +14,+18,+22 | three int32 | Often `(1,1,1)` in the selected models; scale fields per concurrent REA loader inspection |
| +26,+30,+34 | three int32 | Often zero; rotation fields per REA, with conversion factor 1/65536; angular units/order require the math reconstruction |
| +38,+42,+46 | three int32 | Signed translation candidates, corroborated by REA loader |
| +50 | int16 | Flags/selector; preserve exact value |
| +52 | uint32 | Variant/flags field per loader; preserve exact value |
| +56 | int16 | POLY resource ID, all resolve; see signed-width qualification above |
| +58 | uint16 | Always zero in the supplied corpus; do not assign a meaning |

The parent interpretation has strong structural support in both samples below.
Byte correlation alone does not establish -1/-2 behavior, scale clamping,
rotation ordering, representation selection or world-transform composition.
Those must follow the original loader/math routines, not guesses from names.

## AIRCRF1A.BWD: complete grouping and first representation

Archive BWD ID 3, payload at `0x239fd1a`, 2,804 bytes, SHA-256
`1593632b4d5aaff86452f9dad9e0bfe7aa8c938eea9d43e6747f41be46ff4d3f`.
All 66 chunks are retained in the evidence JSON. The sequence is REV, DTBL,
MON, root OBJ, four REPR groups of ten OBJ records each, ENDR, followed by
THNG/GP/OBJL/ANIM/TSK/POFO/EYEO/MGDF/MOFF/ASND records.

The root OBJ is at payload offset `0x3c`, identifier 0, parent -1, POLY ID 248
(`DUMMY.WTB`). REPR markers are at `0x78`, `0x2d8`, `0x538`, `0x798`; ENDR is
at `0x9f8`. Every group repeats object IDs 1 through 10, with the same parent
and translation values. The first seven mesh references change between AA1,
AA2, AA3 and AA4 filename variants; the last three remain DUMMY. This proves
alternative groups, but does not by itself prove an LOD distance policy.

| Object | Parent | Translation (+38,+42,+46) | POLY ID / filename, first group |
| ---: | ---: | --- | --- |
| 1 | 0 | 0, 10000, 0 | 6 / AA1_MAIN.WTB |
| 2 | 1 | 0, 300, 600 | 5 / AA1WINSH.WTB |
| 3 | 1 | 266, 100, 100 | 4 / AA1RWING.WTB |
| 4 | 1 | -245, 100, 100 | 2 / AA1LWING.WTB |
| 5 | 1 | 0, 300, -2200 | 3 / AA1RRTER.WTB |
| 6 | 1 | 0, 300, -1300 | 7 / AA1_TAIL.WTB |
| 7 | 1 | 0, 481, 0 | 1 / AA1BLADE.WTB |
| 8 | 1 | 0, -20, 758 | 248 / DUMMY.WTB |
| 9 | 8 | 165, 0, 32 | 248 / DUMMY.WTB |
| 10 | 8 | -169, 0, 32 | 248 / DUMMY.WTB |

ANIM at payload `0xa6c` contains ID 4 and name `chpranim`; MGDF at `0xac0`
contains ID 1 and name `aircrf1a`. These are separate references, not POLY IDs.

## TIMBRWLF.BWD: root and first five objects

Archive BWD ID 38, payload at `0x23cf8fc`, SHA-256
`4048b9568a41e4e4a2fff0bdbc6aede634f606742915a6fd7228d9fe43565d8d`.
Its 178 chunks contain **126 OBJ records: one root plus five groups of 25**.
REPR markers are at offsets 120, 1628, 3136, 4644 and 6152; ENDR is at 7660.
Object IDs 1–25 repeat in each group, so flattening the whole BWD into a single
ID-keyed map silently discards alternatives. Retain root plus the selected
representation as distinct parsing state.

All six records below have type -1, stored scale `(1,1,1)`, and stored rotation
`(0,0,0)`. The final two columns preserve separate trailing fields.

| Offset | Object | Parent | Translation | POLY ID / filename | +50 | +52 |
| --- | ---: | ---: | --- | --- | ---: | ---: |
| `0x3c` | 0 | -1 | 0, 0, 0 | 248 / DUMMY.WTB | 0 | 112 |
| `0x80` | 1 | 0 | 0, 548, 66 | 5214 / TW1_HIPS.WTB | 0 | 0 |
| `0xbc` | 2 | 1 | -98, -63, 10 | 248 / DUMMY.WTB | 0 | 112 |
| `0xf8` | 3 | 1 | 78, -63, 10 | 248 / DUMMY.WTB | 0 | 112 |
| `0x134` | 4 | 1 | -187, -2, -66 | 5207 / TW1LULEG.WTB | 0 | 0 |
| `0x170` | 5 | 4 | -4, -178, -157 | 5205 / TW1LLLEG.WTB | 0 | 0 |

The following records provide further parent-chain evidence: object 6/7 have
parent 5 (left toe filenames), object 8 parent 1 (right upper leg), object 9
parent 8 (right lower leg), and objects 10/11 parent 9 (right toes). Mesh names
support the interpretation but are not a substitute for transform math.

## INCL and loose files

All 1,877 ordinary INCL records resolve both their numeric BWD ID and string
name to the same resource. Example: MW2_SHT1 includes BWD ID 58, `mw2_xpl1`,
at payload `0x3c`, absolute `0x23e3b04`.

The other 175 use `0xfffe`. Their names, case-insensitively, are `userstar`,
`en00star` through `en07star`, and `instmap1`. All have matching standalone
`.BWD` files directly under `extracted/`. This is strong evidence for an
external-name sentinel, pending the loader branch. Counts are preserved in
the JSON, including original name capitalization.

`extracted/CINDST01.WLD` is a 62-byte text line:

```text
navpoint       300,5500,-45000 0 0 0 0 0 0 BEGIN;return;goto
```

It is not a BWD container or a complete binary world root. The actual line has
CRLF. Do not derive a general WLD parser or simulation grammar from this single
record.

## Texture-table sample

MW2_XPL1.BWD is BWD ID 58, payload `0x23e0c10`, SHA-256
`45e6c07b6c4ea635e691c5f796fc5c0e634a4a4551973dfba73062ab2baeacaa`.
It contains 340 BMPJ, 179 BMID, 177 BSEC, one REV and one DTBL; no OBJ.
The first 15 BMPJ records reference CEL IDs 5–19, names `a9blas01`–`a9blas15`.
Then BMID values 70 onward alternate with BSEC records. These concrete
relationships distinguish image-table assembly from object/mesh assembly.

Remaining work includes BSEC mapping, inclusion scopes, recursion/duplicate-ID
rules, representation selection policy, complete transforms and material
assignment. The separate RNG oracle's SIGSYS execution blocker is unchanged;
this static survey makes no claim of original-runtime equivalence.
