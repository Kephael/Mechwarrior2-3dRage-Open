# AI Decision Tables, BWD Scene Tasks (`TSK`), and 3D Combat Reverse-Engineering Observations

## 1. AI Decision Tables (`.AIT` in `MW2.PRJ`)

### 1.1 Loader & Runtime Evaluation in `MW2.DLL`
- **`FUN_10014630` (`0x10014630`, called from `FirstAIs` at `0x10015000`):**
  Loops `edi = 1..9` (`cmp $0x9, %edi`) and loads the 9 `.AIT` assets from the `AIT` directory of `MW2.PRJ` via `FUN_10024640` into the global pointer array `DAT_1011c504[0..8]` (`0x1011c504`).
- **`FUN_100123a0` (`0x100123a0`):**
  Iterates backwards across the NPC Mech's 3 active `.AIT` table slots (`mech + 0x11c`, `+0x120`, `+0x124`, indexed by `0x16(%esp) = 2, 1, 0`) to collect matching 12-byte transition rules for the Mech's current AI state (`uint16_t` at `mech + 0x14a`) into the rule buffer at `*(mech + 0x118)`:
  - Reads `state_count = *(uint16_t*)edi` at offset `0x00`.
  - Scans the `state_count` 4-byte state headers starting at word index `bp = 1` (byte offset `0x02`):
    - `uint16_t state_id` at `(%edi, %edx, 2)`
    - `uint16_t rule_count` at the next 16-bit word
    - Accumulates `bx += rule_count` for all preceding states until `state_id == mech->current_state_id`.
  - Computes the byte offset to the first rule of the matching state (`0x10012454..0x10012466`):
    ```asm
    imul $0x3, %bx, %bx   ; bx = prior_rules * 3
    add  (%edi), %bx      ; bx = prior_rules * 3 + state_count
    shl  $0x2, %bx        ; bx = prior_rules * 12 + state_count * 4
    add  $0x2, %bx        ; bx = 2 + state_count * 4 + prior_rules * 12
    ```
  - Walks `rule_count` 12-byte rules (`add $0xc, %edi`), deduplicating by `(condition_type, sub_condition)`.
- **`FUN_10014290` (`0x10014290`) & `FUN_10014390` (`0x10014390`):**
  Executes state transitions and resolves target coordinates based on the high nibble of `mech + 0x14c` (`& 0x0f00`):
  - `0x0100` (`"n"`): Navpoint target in `DAT_10117ef0` (stride `21 * 4 = 84` bytes).
  - `0x0200` (`"p"`): Pilot / Mech unit target in `DAT_10113e50[index]` (world position at `+0x50, +0x54, +0x58`).
  - `0x0400` (`"t"`): Terrain / Scene object target in `DAT_10113f44`.

### 1.2 Native AI State & Sub-State String Tables in `MW2.DLL`
Recovered from the debug telemetry formatter at `0x100127e7..0x10012900` (via lookup helper `FUN_100124e0`):

| Table VA | Code (`int32` / `uint16`) | Mnemonic | Meaning |
|---|---|---|---|
| `0x1017f9f0` | `-1` (`0xFFFF`) | `"nil"` | Uninitialized / wildcard state |
| `0x1017f9f8` | `0` (`0x0000`) | `"idl"` | Idle |
| `0x1017fa00` | `1` (`0x0001`) | `"avd"` | Avoid obstacle |
| `0x1017fa08` | `2` (`0x0002`) | `"tgt"` | Acquire target |
| `0x1017fa10` | `3` (`0x0003`) | `"atk"` | Attack target |
| `0x1017fa18` | `4` (`0x0004`) | `"fle"` | Flee / retreat (`FLEAVE.AIT`, `LLEAVE.AIT`) |
| `0x1017fa20` | `5` (`0x0005`) | `"fol"` | Follow leader / starmate |
| `0x1017fa28` | `6` (`0x0006`) | `"rec"` | Reconnoiter (`LRECON.AIT`) |
| `0x1017fa30` | `7` (`0x0007`) | `"ptl"` | Patrol navpoints |
| `0x1017fa38` | `8` (`0x0008`) | `"god"` | Go destination / guard / defend (`LDEFEND.AIT`, `LDESTROY.AIT`) |
| `0x1017fa40` | `10` (`0x000A`) | `"res"` | Restart reactor |
| `0x1017fa48` | `11` (`0x000B`) | `"shu"` | Shutdown reactor |
| `0x1017fa50` | `12` (`0x000C`) | `"ded"` | Destroyed / dead |

Attack sub-states (`mech + 0x170` when `state == 3`, table at `0x1017fdb0`):
`0="stupid"`, `1="behind"`, `2="achick"`, `3="asrp  "`, `4="ajmpin"`, `5="adfa  "`, `6="kama  "`, `7="wchick"`, `8="wbackp"`, `9="wpeek "`, `10="avoid "`, `11="sprint"`, `12="circle"`.

### 1.3 Binary Layout & Inventory of All 9 `.AIT` Files in `MW2.PRJ`
- Offset `0x00`: `uint16_t state_count`
- Offset `0x02 .. 2 + state_count * 4`: `state_count` 4-byte state headers (`uint16_t state_id`, `uint16_t rule_count`)
- Offset `2 + state_count * 4 ..`: `12`-byte rules (`condition_type`, `sub_condition`, `param0`, `param1`, `next_ait_index`, `next_state_id`).

| ID | Name | Filename | Size (Bytes) | `state_count` | Active Rules | Active Bytes (`2 + 4*S + 12*R`) | Trailing Buffer Bytes |
|---|---|---|---|---|---|---|---|
| 1 | `DEFLT` | `DEFLT.AIT` | 206 | 9 | 14 | 206 | 0 |
| 2 | `FDEFEND` | `FDEFEND.AIT` | 114 | 1 | 1 | 18 | 96 (8 trailing rules) |
| 3 | `FDESTROY` | `FDESTROY.AIT` | 114 | 1 | 1 | 18 | 96 (8 trailing rules) |
| 4 | `FLEAVE` | `FLEAVE.AIT` | 18 | 1 | 1 | 18 | 0 |
| 5 | `FRECON` | `FRECON.AIT` | 114 | 4 | 5 | 78 | 36 (3 trailing rules) |
| 6 | `LDEFEND` | `LDEFEND.AIT` | 102 | 1 | 1 | 18 | 84 (7 trailing rules) |
| 7 | `LDESTROY` | `LDESTROY.AIT` | 74 | 1 | 1 | 18 | 56 (4 trailing rules + 8B) |
| 8 | `LLEAVE` | `LLEAVE.AIT` | 18 | 1 | 1 | 18 | 0 |
| 9 | `LRECON` | `LRECON.AIT` | 102 | 4 | 7 | 102 | 0 |

---

## 2. BWD Scene Task (`TSK`) Chunk Parser & Executor

### 2.1 Dispatcher in `MW2.DLL`
- **`FUN_1003c320` (`0x1003c3bb`):** When the BWD loader encounters a `"TSK\0"` chunk (`0x1018e818`), it advances past the 8-byte BWD chunk header (`lea 0x8(%edi), %ecx`) and invokes `FUN_1000ed20`, which dispatches through the 6-entry function table at `0x1018e928`:
  - Offset `0x00`: `uint16_t task_type` (`0..5`)
  - Offset `0x02`: `uint16_t param1` (tick delay / period parameter)
  - Offset `0x04`: `uint16_t param2` (secondary flags)
  - Offset `0x06`: Null-terminated ASCII descriptor `<object_id>;<comma-separated args>`

### 2.2 The 6 Scene Task Types (`0x1018e928`)
| Type | Handler VA | Indexed `BWD` Count | Raw `MW2.PRJ` Count | Descriptor Format & Semantics |
|---|---|---|---|---|
| `0` | `0x1000ef60` | 71 | 74 | `"<obj_id>;<rx>,<ry>,<rz>,<period_sec>"` (e.g., `"0;0,360,0,8"`). Computes Euler angular rates over `period_sec * 181.0f` ticks and rotates the object (`FUN_10010020`). |
| `1` | `0x1000edc0` | 342 | 345 | `"<obj_id>;<n0>,<n1>,..."` (e.g., `"0;9,10,11,10"`). Face colour cycling: keeps up to 16 numbers, each shifted left 4, and every `param1` ticks writes face `i` of the object's mesh the word `(i + (now / param1) % count) % count` along the list (`FUN_100295a0`); section 2.2.1. |
| `2` | `0x1000f130` | 82 | 93 | `"<obj_id>;<radius>,<period_sec>,<flag1>[,<flag2>]"` (e.g., `"2;1500,10,1,0"`). Incremental circle: idle unless `flag1` is set; each run moves the object along the tangent and turns it about its own y (section 2.4). |
| `3` | `0x1000e5b0` | 253 | 289 | `"<obj_id>;<anim_id>,<flags>[,<track_idx>]"` (e.g., `"1;37,129,0"`). Plays linear (`track_idx < 3`) or angular (`track_idx >= 3`) keyframe track. |
| `4` | `0x1000f370` | 173 | 191 | `"<obj_id>;<max_dist>,<sound_name>[,<loop_flag>]"` (e.g., `"0;150000,helicptr,1"`). Resolves `sound_name` in `SNDS` (`TABL:11`) and attenuates 3D volume linearly up to `max_dist` (`FUN_10031ac0`). |
| `5` | `0x1000f4f0` | 102 | 107 | `"<obj_id>;<loop_mode>,<rotate_mode>,<path_name>"` (e.g., `"2;oneshot,norotate,bridge"`). Spline path follower supporting `oneshot`/`loop`/`repeat` and `rotate`/`norotate`. |
#### 2.2.1 TSK Type 1: face colour cycling (`FUN_1000edc0`)
- **Init (message 0):** the numbers after the `;` are read with `strtol` (base 0, `0x1000ee5f`), at most 16
  (`0x1000ee55`), and stored shifted left 4 (`0x1000ee64`). The object is looked up in the chunk table (`FUN_10024c10`,
  `FUN_10024cb0`); a task whose object is not there is dropped.
- **Run (message 1, `0x1000eebe`):** the mesh is the node's (`*(*object)`), and the faces written are
  those of its current level (mesh `+0x20`). The face count is read once (`FUN_10029550`, `0x1000ef13`),
  on the first run, and kept while it is not -1. Then for every face `i` below that count,
  `FUN_100295a0(mesh, i, word[(i + (now / period) % count) % count])` (`0x1000ef1d..0x1000ef3d`) stores
  the word as the face's attribute (`+0x00` of the 0x24-byte face record), if the current level has a
  face `i`. `now` is the tick counter `DAT_1017ef94` and `period` the TSK's first word (0 counts as 1);
  `FUN_10008c10` runs the task once per period.
- **Which level:** `FUN_10029110` makes each level current as `FUN_10029120` creates it, and
  `FUN_10029b30` makes the level it draws current. `SimMain` runs the chunk lists once before any frame
  (`FUN_10024be0` under "UpdateGeoCache...") and then each frame before the draw, so the count is that
  of the level created last (the last in the WTB), and each run writes the level the last frame drew.
  A level that is not current keeps the words it had.
- **What it draws:** a stored number `n << 4` is a mode 0 word, and the main view's material map
  (`LAB_1002a0c0`, `0x1002a310`) turns mode 0 into palette index `(light << 4) | (colour >> 4)`, which is `n`.
  So the faces are flat palette colours that step one face along the mesh each period, whatever the WTB
  stored for them. Some of the meshes these tasks drive are stored as mode 2 (outline) faces with an RGB
  triple: Golden Spade's shield dome `TL1SHIEL` (64 faces, every word `0x2070`, RGB 0,0,255) has
  `"3;33,33,33,33,33,34,33,33,33,33"` with period 10, so it is a solid shell of palette 0x21 (0,0,124 there)
  with every tenth face 0x22 (0,0,196), moving one face every 10 ticks.
- **Evidence:** the shim's `MW2_CIF_FACES=1` log (with `MW2_CIF_PRIMS` and `MW2_CIF_PRIMS_FRAME`) lists, for
  one frame, each face the material map is given and each polygon the dispatcher draws. At tick 13702 of
  Golden Spade the dome's visible faces (0-4, 15-19, 31-34) arrive as `0x0210`, face 15 as `0x0220`, and are
  drawn as untextured triangles 0,0,124 and 0,0,196; no line primitive is submitted while the dome is on
  screen. The port had read the list as representation IDs and drew the stored outlines.
- **A count of one:** the shield generator's 24 plasma slabs (`S_APOWRA`..`D`, GOLDARE8 objects 9, 11,
  13, 15, 27, ...) are a four-face slab (`s-1powra_1`: top, two sides, bottom, all `0x1270`, flat red)
  followed by a one-face level from 25000 (`s-2powra_25000`). The count is the far level's 1, so only
  face 0 cycles: the near slab's top runs through palette 0x21..0x24 and its sides stay red. At tick
  27258 the log has, for each of the 24 slabs, one face `0x0210`..`0x0240` and one `0x1270`. The port
  (`Simulation::update_face_cycles`, with the renderer's drawn levels) does the same.

### 2.3 TSK Type 5 Spline Path Follower & `PTBL` Integration (`FUN_1000f4f0`, `FUN_1000f863`)
- **Path Resolution:**
  - `path_name` in descriptor `"<obj_id>;<loop_mode>,<rotate_mode>,<path_name>"` resolves against `PTBL` chunks loaded via `FUN_100406a0` (`0x100406a0`).
  - Each `PTBL` chunk contains a 64-byte ASCII name followed by $N$ 28-byte control points: `[x, y, z, rx, ry, rz, dur_ticks]`.
- **Set-up (`FUN_1000f4f0`).** The loop word is `loop` 0, `repeat` 1, anything else
  (`oneshot`) 2 (`0x1000f6c1`); `rotate` sets `+0x14`. `+0x10` is the sum of every point's
  ticks, the last point's included (`0x1000f5f0`), and `+0x0c` is the start tick. Six ramps
  start: x/y/z (`+0x1c/+0x2c/+0x3c`, `FUN_1003a240`) at point 0, and rx/ry/rz
  (`+0x4c/+0x60/+0x74`, `FUN_1003a350`, period 360) at 0. All take 0.3 s x 181 ticks.
- **Segment (`FUN_1000f863`).** With t = now - start, the walk takes the first point whose
  running total of ticks reaches t. A path needs two points (`0x1000f8b7`). At or past the
  last point:
  - mode 2 returns and the object keeps its last pose (`0x1000f91f`);
  - mode 1 restarts at now, with the ramps reset (`0x1000f92f`);
  - mode 0 wraps once past the end (`0x1000f9d2`), and its last point runs back to point 0
    (`0x1000fa04`).
- **Targets (`0x1000fa27..0x1000fc78`).**
  - Position: P_i + u (P_i+1 - P_i), with u = (t - segment start) / P_i ticks. These go into
    the linear ramps (`FUN_1003a280`), and `FUN_1000fec0` places the object at their values.
  - Angles: the segment's start point, not interpolated. rx is `+0x0c`, ry `+0x10`, rz `+0x14`.
    `rotate` adds the segment heading to ry (`FUN_1002f180`) and subtracts
    asin(dy / 65536) in degrees from rx (`0x1000fb5d`, CRT `asin`).
  - Each angle target is first expressed within ±180° of its ramp. `FUN_1003a3a0` turns the
    short way, modulo 360, and `FUN_1000ffe0` gets (rx, ry, rz).
- **Ramps.** `FUN_1003a280` / `FUN_1003a3a0` move by (now - last) x gap / duration, never
  past the target. So a pose holds for its whole segment, then eases into the next one.
  AMY_ARE2's `bridge` (182, 546, 182, 182 ticks; rz 0, 0, 90, 90) stays raised until 728
  ticks (4.0 s). It then turns toward 90 for the 182-tick segment and stops at about 87°,
  where the `oneshot` ends.
- **All documents (`FUN_1003c320`).** Every loaded BWD's TSK chunks run, and object ids are
  mapped through that document's base. The drawbridge's task is in AMY_ARE2, so the
  viewer collects `Scene::task_records` from the whole world walk, not only the top file.
- **Scene.** `Simulation::step` writes the ramp values into the bound scene's object locals and recomputes the world matrices (e.g. lowering drawbridges, moving convoys, dropship paths).

### 2.4 TSK Type 2 Circle (`FUN_1000f130`)
- **Set-up.** `"%f,%f,%d,%d"`: radius, period, `flag1` (`+0x14`), an unread fourth field. The
  task keeps 360 / period (`+0x0c`) and radius x 2pi / period (`+0x10`), both floats, the angle
  `+0x08` = 0 and the start tick (`+0x18`). Without `flag1` (or without its chunk) it does nothing.
- **Each run (`0x1000f276..0x1000f356`).** dt = (now - last tick) x 0.005524862 (float 1/181,
  `0x1017b194`). With the table sine `FUN_1002f090`:
  - `FUN_1000fef0` adds (sin(a + 90) x dt x tangential, 0, -(dt x tangential x sin(a))) to the
    node's translation `+0x30..+0x38`.
  - `FUN_10010020` turns the node by dt x 360 / period about its own y: `FUN_1000ff90` multiplies
    the turn into its rotation, node first.
  - a = fmod(a + turn, 360) (`0x1017b180`).
- So the object circles through its OBJ position, about a centre a radius away, and keeps the
  OBJ pose underneath. BRONCNV1's convoy vehicles carry two such tasks each (radii 10 to 300,
  periods of opposite sign): a wobble around their formation slots, which reach 24000 from the
  root that follows `route1`. The port had set the translation to (r cos a, 0, r sin a) and the
  rotation to the angle alone, which put all twelve vehicles on the root; the original's
  `MW2_CIF_PROBE_GT` positions match the port within 10 units at 30 and 60 s since the fix
  (2026-10-27).

---

## 3. 3D Ray-AABB Hit Detection & BattleTech 11-Zone Armor / 8-Zone Structure Model

- **`FUN_1000da80` (`0x1000da80`) & `FUN_1000b9a0` (`0x1000b9a0`):**
  - Performs 3-axis slab intersection against the 24-byte `Aabb3d` pointed to by `*(entity + 0x44)` (`[min_x, max_x, min_y, max_y, min_z, max_z]`).
  - `FUN_1000b9a0` compares `fabs(dir_axis)` against `epsilon` (`0x1017b0c4`); if parallel and outside `[slab_min, slab_max]`, returns `1` (miss); if parallel and inside, returns `[-3.4e38f, +3.4e38f]` (`0xff7fc99e`, `0x7f7fc99e`); otherwise computes ordered `[t_near, t_far]`.
  - Tracks the entry slab axis in `%edi` (`0=X`, `1=Y`, `2=Z`), clamps negative `t_min` to `0.0f` (`cmp $0x80000000, %eax`), verifies `t_min <= min(t_max, ray_len)`, evaluates hit point (`FUN_1000b860`), and writes the outward unit normal (`±1.0f`) to `0x1017f788..0x1017f790`.
- **`FUN_1000dc90` (`0x1000dc90`):**
  - Tests 2D horizontal XZ containment (`min_x <= x <= max_x && min_z <= z <= max_z`) against `*(entity + 0x44)`.
- **11-Zone Armor / 8-Zone Internal Structure Damage Overflow (`MechHealthState`):**
  - Maps incoming ray hits onto the 11 BattleTech armor zones (`HD, CT, CTR, LT, LTR, RT, RTR, LA, RA, LL, RL`) based on normalized vertical height (`rel_y`), lateral offset perpendicular to the incoming ray in the Mech's local frame (`local_x`), and front/rear hemisphere (`dot(incoming_dir, mech_forward)`).
  - Depletes zone armor first and overflows excess damage into the corresponding 8-zone internal structure (`HD, CT, LT, RT, LA, RA, LL, RL`), flagging Mech destruction when `Head`, `CenterTorso`, or both `LeftLeg` and `RightLeg` reach `0` internal structure.

## 4. Turret and door controllers

The class table at `0x101806b0` has one 0x20-byte row per GP class: class, init, reset,
physics and controller functions. Classes 1, 2, 4, 5, 6 and 8 share the mech row
(`FUN_1001b4d0`, `FUN_10019460`, `FUN_100196a0`, `FUN_1001a530`). Class 3 (turrets) has
`0x10021f60` / `0x10021b80` / `FUN_10021cb0` / `0x10021d20`. Class 7 (doors) has
`0x10022470` / `0x10021ff0` / `0x10022130` / `FUN_100221f0`. Neither has ground physics.

- **Turret reset (`0x10021b80`).** The twist and pitch nodes are the model's first two THNG
  objects (`FUN_10040f40`). The mover's +0x04 and +0x14 ramps (`FUN_1003a240`) take 0.8 s
  (144.8 ticks).
- **Turret physics (`FUN_10021cb0`).** Each frame, before the controller, it runs both ramps
  (`FUN_1003a280`: current += elapsed * (target - current) / duration, capped at the
  target). It yaws THNG 0 by the twist, pitches THNG 1 and writes the twist to object +0x6c.
- **Turret controller (`0x10021d20`).** `FUN_100121b0` thinks every frame. In power state 2
  it fires (`FUN_10040ff0`), validates the target and runs `FUN_10041db0`, then sets the
  targets. With a twist limit (+0xe0) of at least 360, the twist target is the control pan
  (+4), and the current twist moves by whole turns so that the ramp turns the short way
  (`0x10021dbb`). Below 360, the previous target is only clamped to plus or minus the limit
  (`0x10021e2d`). TURRETI's limit is 270, so the FUCHSIA turrets never turn (see
  `docs/original-bugs.md`). The pitch target is control +0. Outside state 2 both targets and the
  control's first three words are cleared. It never clears object `+0x14 & 0x10`, sets `0x2000`
  or queues message `0x1a` as the mech controller's state 2 does (`0x1001b026`).
- **Turret power switch (`0x10021f38`).** State 0 goes to 1 with a timer of
  `0x43e + random(0x16a)` and no sound. State 1 goes to 2 when the timer passes. State 3
  goes straight back to 0. State 4 is the wreck (`FUN_1000b570`, `FUN_1001c1d0` after
  0x712 ticks).
- **Door physics (`0x10022130`).** In state 2, three 0.3 s ramps (+0x24 x, +0x44 y,
  +0x34 z) set the door node's translation (`FUN_1000fec0`). The door reset
  (`0x10021ff0`) seeds them from the placed position.
- **Door controller (`FUN_100221f0`).** It thinks, and in state 2 clears the target
  (+0xdc = 0). It then reads its team's current order: type +0x3c == 0x100, with a first
  target at +0x128..+0x12a whose category is 1 (navpoint). With
  `step = elapsed * (+0x88) * 0.009479167` (+0x88 = MEK +4 * 105.4945, 2 for DOR00CYN), a
  door farther than one step targets the navpoint itself. Otherwise the target becomes
  `step * direction`, which is not added to the door's position (`0x10022336`). The switch
  sends states 0, 1 and 3 to 2, and state 4 is the wreck.
- **Shipped data.** Turrets appear in 33 mission BWDs (turretb..i). Doors appear in
  CYANSCN1 (teams 6 and 7, orders alternating 0x800 holds and 0x100 moves between navs
  17/7 and 18/8) and in CYANDOR1/2.

Port: `NpcMechUnit::mover_class`, `Simulation::turret_controls` and
`Simulation::door_controls`; `advance_native_npc_physics` skips both classes.
