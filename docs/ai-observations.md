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
| `1` | `0x1000edc0` | 342 | 345 | `"<obj_id>;<rep0>,<rep1>,..."` (e.g., `"0;9,10,11,10"`). Cycles up to 16 `int16` representation IDs every `param1` ticks (`FUN_100295a0`). |
| `2` | `0x1000f130` | 82 | 93 | `"<obj_id>;<radius>,<period_sec>,<flag1>[,<flag2>]"` (e.g., `"2;1500,10,1,0"`). Circular orbit / turret sweep with angular velocity `360.0f / period_sec` deg/s and tangential speed `(radius * 2 * pi) / period_sec`. |
| `3` | `0x1000e5b0` | 253 | 289 | `"<obj_id>;<anim_id>,<flags>[,<track_idx>]"` (e.g., `"1;37,129,0"`). Plays linear (`track_idx < 3`) or angular (`track_idx >= 3`) keyframe track. |
| `4` | `0x1000f370` | 173 | 191 | `"<obj_id>;<max_dist>,<sound_name>[,<loop_flag>]"` (e.g., `"0;150000,helicptr,1"`). Resolves `sound_name` in `SNDS` (`TABL:11`) and attenuates 3D volume linearly up to `max_dist` (`FUN_10031ac0`). |
| `5` | `0x1000f4f0` | 102 | 107 | `"<obj_id>;<loop_mode>,<rotate_mode>,<path_name>"` (e.g., `"2;oneshot,norotate,bridge"`). Spline path follower supporting `oneshot`/`loop`/`repeat` and `rotate`/`norotate`. |
### 2.3 TSK Type 5 Spline Path Follower & `PTBL` Integration (`FUN_1000f4f0`, `FUN_1000f863`)
- **Path Resolution:**
  - `path_name` in descriptor `"<obj_id>;<loop_mode>,<rotate_mode>,<path_name>"` resolves against `PTBL` chunks loaded via `FUN_100406a0` (`0x100406a0`).
  - Each `PTBL` chunk contains a 64-byte ASCII name followed by $N$ 28-byte control points: `[x, y, z, rx, ry, rz, dur_ticks]`.
- **Timing & Progression (`FUN_1000f863` at `0x1000f863`):**
  - Simulation tick rate: `kTicksPerSecond = 181.0f` (`DAT_101824dc`).
  - Evaluates cumulative segment duration: segment $i$ from point $i$ to $i+1$ has duration `points[i].dur_ticks`.
  - For total ticks $T = \sum \text{dur}_i$:
    - `oneshot`: when `elapsed_ticks >= T`, clamps to final waypoint with `is_finished = true`.
    - `loop` / `repeat`: wraps modulo total ticks (`fmod(elapsed_ticks, T)`).
- **Interpolation (`0x1000fa27 - 0x1000fac0`):**
  - Position: Linear interpolation along active segment `pos = P0 + u * (P1 - P0)` where `u = (elapsed_ticks - accum_ticks) / seg_dur_ticks`.
  - Orientation:
    - If `rotate_mode == "rotate"` (`0x1000fac0`): Computes heading yaw from trajectory delta `atan2(dx, dz) * (180.0f / pi)`.
    - If `rotate_mode == "norotate"` (`0x1000fa79 - 0x1000fa95`): Linearly interpolates Euler angles `P0.rx/ry/rz` to `P1.rx/ry/rz` with shortest-arc yaw wrapping.
  - Active scene propagation: Updates `bound_scene_->objects` with interpolated local translation and rotation, then calls `recompute_scene_world_transforms` to drive hierarchical world matrices (e.g. lowering drawbridges, moving convoys, dropship paths).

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
