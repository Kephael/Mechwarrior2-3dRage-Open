# Verified static OBJ assembly

`load_scene(project, entry, representation)` in `src/scene.cpp` assembles the
common OBJ records and one explicitly selected REPR group from a single BWD.
This is an inspection of the initial static pose, not a recovered game loop or
automatic representation-selection policy. It retains all concatenated WTBO
objects and records that their internal selection policy remains unknown.

## Source evidence

The source DLL is `extracted/MW2.DLL`, SHA-256
`c0509cefd31887301bd86ef8cca748211af224d9cce1a40cf87d2da6e942a739`.
The following retained records are in `evidence/rea-ghidra-session.json`:

| Function | Static evidence ID | Established behavior |
| --- | --- | --- |
| `0x10040ac0` | `ev_a621b37b2417329eb81764065b7be8351e32b61cce9dd5433402c369f033f38e` | OBJ signed field decoding; geometry lookup; graph versus direct-parent branch |
| `0x10040aa0` | `ev_a3276eb508dfe09d9b9b85f9aa9f6ab191afdeebfdae696cca2c4ce9ec4c890a` | Add current namespace base to IDs, including negative IDs |
| `0x1003bb70` | `ev_14bf0a29badaab74a004b6235c825c0809c3d859ddc40d2c1f46c61cd3508680` | MON/MOFF dispatch and representation markers |
| `0x1000fcb0` | `ev_33ce898c401f6a5508184c22dfb1e55077dc04cfe792e312c4a1d5e4ae8b5fd6` | Graph-node construction |
| `0x10010230` | `ev_b866a58bbbb97a79c89ec5b8a70178e14937eaac09b9860abda39bd8f3574b7f` | Parent/local world-transform composition |
| `0x1003fce0` | `ev_88cbfb26f77c58658aca2d023ee49eafc73d410f082965c8fa482de9b459642e` | Geometry conversion and use of scale |

Read-only instruction inspection of `0x1003fc50` corroborates replacement of
per-axis scales with 1 when absolute value is below the stored epsilon. OBJ
scales originate as signed integers, so only stored integer zero enters this
branch. Negative scales are preserved. See `docs/transform-observations.md`
for the independently translated rotation constructor and numerical limitations.

## API and explicit boundaries

`SceneObject::node_word` is the geometry node `+0` word, `0x8000 | (selector & 0x10f)`.
`FUN_10040ac0` passes OBJ `+0x32` (the selector) through `FUN_1003fcd0`/`DAT_1018e8e4`
to `FUN_100295f0`, and `FUN_10029250` starts the word at 0x8000. Its bits select the
draw-queue sort key; see cockpit-rendering-observations.md.

`SceneObject` preserves raw signed IDs, mapped IDs, type, selector, flags, mesh
reference/name, effective scale, local and world transforms, and parsed meshes.
The meshes retain raw byte spans borrowing the Project lifetime. Rendering a
vertex requires componentwise object scale followed by the world transform.
Scale is not included in the parent transform and does not multiply child
translation. The tests distinguish these cases with a scaled, rotated parent.

MON increments a local namespace counter by 65536 and selects that base. MOFF
selects base zero without resetting the counter. Thus two MON scopes can both
contain raw ID 0 while producing mapped IDs 65536 and 131072. Parent -1 is
also mapped. If its lookup misses, the object has the identity parent. Parent
-2 is handled before mapping and receives a direct geometry transform.

The original falls back to no graph parent for a failed lookup. For a named
non-root parent, the port instead throws an explicit missing/forward-parent
diagnostic. It also throws when a child references an object created by the
direct-transform path, whose geometry has no graph node. These are deliberate
conservative inspection boundaries, not claims about original error behavior.

Only one contiguous sequence of REPR alternatives is accepted. Root/common OBJ
records before and after the group remain selected. Duplicate IDs within the
chosen assembly throw; duplicates in unselected alternatives are not flattened
into a common map. A resource with no REPR markers has one implicit view.
MON/MOFF inside alternatives is explicitly unsupported because broader scope
interaction is not yet reconstructed.

INCL, blocks, POS/ROT, actor/group placement and PLGO throw rather than omit
their geometry or invent transformations. Known animation, cockpit, sound,
bitmap-table and actor-metadata commands are listed in `Scene::limitations`
as commands not executed by the static preview. Unknown commands also throw;
they are not assumed to be harmless metadata. External/negative mesh references
and missing archive meshes are explicit errors. Recursive include loading is
still separate future work.

## Completed validation

`tests/scene_test.cpp` uses a generated minimal PRJ with independent OBJ and
WTBO fixtures. Temporary files are removed automatically. Synthetic checks cover:

- Zero and negative scales; raw mesh coordinates remain unchanged.
- Parent rotation/translation composition and absence of inherited scale.
- MON/MOFF counters, remapped positive/negative IDs and the -2 sentinel.
- Common geometry plus selected representation, including common records after ENDR.
- Duplicate IDs, missing/forward parents, absent meshes, external references,
  invalid marker ordering, short OBJ records and unsupported commands.

The same executable optionally loads `extracted/MW2.PRJ` and verifies every
requested representation against independently inspected bytes:

| Resource | Representations | Objects per selected scene | Object 1 mesh filenames |
| --- | ---: | ---: | --- |
| TIMBRWLF.BWD | 0–4 | 26 | TW1_HIPS, TW2_HIPS, TW3_HIPS, TW4_HIPS, DUMMY (all `.WTB`) |
| AIRCRF1A.BWD | 0–3 | 11 | AA1_MAIN through AA4_MAIN (all `.WTB`) |

TIMBRWLF alternatives change attachment offsets as well as geometry. Its first
object world translations are `(0,548,66)`, `(-10,661,1)`, `(-10,665,1)`,
`(-8,579,75)`, `(-13,814,27)`. The fifth group's DUMMY reference is observed;
its intended runtime meaning has not been assigned. Tests also verify composed
upper/lower-leg positions for every group. AIRCRF1A's object 1 is `(0,10000,0)`
in every group; its descendant objects 9 and 10 are `(165,9980,790)` and
`(-169,9980,790)` respectively.

Standalone warning-enabled C++20 compilation and all synthetic/corpus tests
passed. This is static binary-informed validation, not an original-runtime
differential test. Integrated CMake and sanitizer status belongs to the root
validation report rather than being inferred from this standalone result.

## Model irregularities the original tolerates

- **Self-parented root.** `WARHAWK.BWD`'s root OBJ names itself as parent (0, 0)
  instead of -1. `FUN_10026160` finds no parent node for it, so it is a root. The
  loaders treat a self parent as -1.
- **Repeated REPR group.** `TURRETB.BWD` has three `REPR` markers but four OBJ groups;
  the fourth follows the third without a marker. `FUN_10025ef0` keys variants by the
  `REPR` counter, so the fourth group re-registers variant 2 for the same parts and the
  later records win. `load_scene` replaces an object whose ID repeats inside the
  representations; outside them a repeat is still an error.

With these, every single-player mission loads in `mech2 play` (54 of 68 `*SCN1` BWDs).
The 14 that do not are the NetMech arenas (APAC, CALI, COLL, DOBE, HUSK, IROQ, NAVA,
OSAG, PERS, SHEP, SIAM, SIOU, TABB, TERR). They `INCL` `en00star`, which the shell
never writes. The disc's `EN00STAR.BWD` carries MEK IDs from an older PRJ (105 for
tbr00STD). `FUN_1003efc0` tries `<name>.MEK` on disk (empty `MEK\` directory), then
the ID, so the original does not load them alone either; in a network game the stars come
from the session. Observed on 2026-11-09: `MECH2.EXE apacscn1` takes a page fault at
`0x1003f44e`, the read of the weapon table (`0x1018e9d8 + type * 88`) in `FUN_1003efc0`, on
a weapon type far outside the table (read address `0x0f745a98`), which is what a resource
that is not a MEK would give. The other 13 were not launched. The load-time fault leaves
Wine's debugger holding the prefix; `run_original_script.py` now takes the prefix down
when no first frame arrives.


## The BLK chunk table and flying rubble pieces

`DAT_100f2340` holds 0x7c-byte chunk records, up to 0x402 of them. Each record keeps:
- +0x00 the object, +0x04 the representation, +0x08 the parent chunk (-1 the world,
  -2 none);
- +0x0c flags: 0x1ff the OBJ selector, 0x200 destroyed, 0x400 a GT, 0x800 hidden,
  0xf000 the kind;
- +0x14 the rubble chunk and +0x18 the object record (`DAT_10113f40`);
- +0x1c the geometry and +0x20 the node;
- +0x24.. the transform, and +0x78 the chunk's task list.

How records are created and marked:
- `FUN_10040ac0` registers each OBJ read inside BLK..ENDB through `FUN_10024cc0`, under its
  parent OBJ's chunk.
- The GT handler (`0x1003c8b8`) fills an object record. +0x00 takes the flags (payload
  +0x14), +0x04 the intact chunk and +0x08 the hit points, plus the name and contents.
  The 0x44-byte payload is fully accounted for: +0x00/+0x02 the intact and rubble OBJs,
  +0x10 the hit points, +0x12 the order mask (`FUN_1003bb50`), +0x14 the flags, +0x18 the
  name and +0x2e the contents. The handler never reads +0x04..+0x0f or +0x16; in all 2,929
  named GT records of `MW2.PRJ` they are six -1 words and a zero word. Record +0x10, the
  designation radius, comes from the start census `FUN_1003d450`.
  `FUN_100252e0` then marks the intact chunk as a GT, records its rubble and object, and hides
  the rubble (0x800).

The id table that finds a record by object (`DAT_10181e2c` ids, `DAT_10181e28` records,
`FUN_10024c10`, last match) lives only during the load. `FUN_100249b0` allocates it, a BLK at
nesting depth 0 empties it (`FUN_10024dc0`), and `FUN_10024ac0` frees it once `FUN_1003bb70`
returns (`0x1003d407`). A TSK chunk therefore finds an object of the current top-level BLK, or of
the one just closed (`docs/audio-observations.md`, "Which tasks get an emitter"); the port keeps
that lookup per task record (`Scene::TaskRecord::chunk`).

`FUN_100254e0` makes one pass over the chunk records:
- **Destruction:** a child whose parent is destroyed (0x200) goes through `FUN_10025350`. Only
  GT chunks act on it: the record's +0 gets bit 4 and +4 = -1, the intact geometry is freed
  and the rubble is loaded (`FUN_10025620`). It scores nothing.
- **Hiding:** a parent's hiding hides its children (`FUN_10025900` frees their geometry).
- **Reappearing:** a hidden, undestroyed child of a visible parent is loaded again. If it is a
  GT with flag 0x8000, it is detached at once into flying parts (`FUN_10015940` with
  `FUN_10025a80`, third argument 0), and `FUN_10025a10` frees its chunk and clears its object
  record (`FUN_10018ce0`).

`FUN_10025620` only loads a GT chunk with flag 0x8000 when explosion chunks are on
(`DAT_10181e9c`) and a physical slot is free (`FUN_10015610`). A rubble chunk has no record,
so it always loads.

In the 68 mission scenes, all 1,786 flag-0x8000 GTs are children of rubble objects: these
are the explosion chunks of destroyed buildings. 383 GTs sit under another GT (89 in
CYANSCN1).

Port:
- `Simulation::ground_target_destroyed`, called after each GT kill, cascades to the GTs
  under it and flings or skips the rubble's pieces.
- `BuildingCollider::destroy_ground_target` / `remove_ground_target`.
- `build_native_static_obstacles` drops everything under a hidden object.
- `SceneTaskRunner::set_paused_objects` holds the tasks of unloaded chunks.
