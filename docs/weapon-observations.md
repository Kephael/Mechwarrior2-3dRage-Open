# Weapons, Projectiles, and Mech Loadout (.MEK) Observations

Reverse-engineered from `extracted/MW2.DLL` (SHA-256 `c0509cefd31887301bd86ef8cca748211af224d9cce1a40cf87d2da6e942a739`)
and corroborated across all 97 `.MEK` assets in `extracted/MW2.PRJ`.

---

## 1. Simulation Architecture & Core DLL Functions

The combat and weapon simulation in MechWarrior 2 operates via an integrated set of projectile flight, particle effect, and damage dispatch routines located in `MW2.DLL`:

```
               [FUN_10041510] Weapon Firing Dispatcher
                             |
         +-------------------+-------------------+
         | Checks ammo & cooldown                | Allocates slot in DAT_100875b0
         v                                       v
[MW2.DLL Weapon Catalog]                 [Active Projectile Pool]
88 bytes/entry @ 0x1018e9b8              175 slots @ DAT_100875b0 (80 bytes each)
         |                                       |
         +-------------------+-------------------+
                             |
                   [FUN_10042700] Simulation Loop Tick (dt = DAT_1017ef9c)
                             |
         +-------------------+-------------------+
         |                                       |
         v                                       v
[FUN_100427b0] Flight Physics             [FUN_10043bc0] Visuals & FX
- Numerical integration (pos/vel)         - Query visual table 0x1018f478
- Gravity acceleration (PLNT chunk)       - Tracer rendering (FUN_10043e30)
- Collision raycasting (FUN_10010940)     - Particles & smoke (FUN_10043fe0)
- Rear armor angle calculation            - Environmental debris (FUN_10015ee0)
- Damage dispatch (FUN_100175d0)
```

### A. Initialization: `FUN_10042490` ("FirstShots")
- Resets simulation state and allocates/clears projectile and effect arrays.
- Clears 175 active projectile slots at `DAT_100875b0` (size `0x50` = 80 bytes per projectile record).
- Clears 256 particle/impact effect slots at `DAT_1008ac60` (size `0x28` = 40 bytes each).

### B. Weapon Firing Dispatcher: `FUN_10041510`
- Parameters: `shooter_mech_ptr`, `weapon_slot_index`, `target_entity_id`, `firing_flags`.
- Calculates entry in the catalog table: `weapon_def = 0x1018e9b8 + weapon_id * 0x58`.
- Checks weapon cycle timer and ammo count in the mech weapon instance block:
  - If weapon requires ammunition (`ammo_per_ton > 0`), verifies remaining ammo > 0 and decrements count by 1.
  - Applies weapon recycle cooldown ticks from `weapon_def + 0x4c` to the active cooldown timer.
- Allocates an empty slot in the active projectile array `DAT_100875b0`:
  - Sets projectile type, owner entity ID, starting world coordinates (from mech hardpoint joint transform), velocity vector scaled by muzzle velocity (`weapon_def + 0x2c`), base damage (`weapon_def + 0x30`), and max lifetime ticks (`weapon_def + 0x44`).

### C. Simulation Loop Tick: `FUN_10042700`
- Invoked every simulation step by the engine world tick.
- Advances active projectile timers by delta time `DAT_1017ef9c`.
- Discards expired projectiles when lifetime reaches zero.
- For all active projectiles, calls `FUN_100427b0` to compute physics and collision.

### D. Projectile Flight Physics & Collision: `FUN_100427b0`
- **Numerical Integration:**
  $$\mathbf{x}(t + \Delta t) = \mathbf{x}(t) + \mathbf{v}(t)\,\Delta t + \tfrac{1}{2}\,\mathbf{a}\,\Delta t^2$$
  $$\mathbf{v}(t + \Delta t) = \mathbf{v}(t) + \mathbf{a}\,\Delta t$$
  where $\mathbf{a} = [0, -g, 0]^T$ if ballistic gravity drop flag `+0x28` is set; planetary gravity $g$ is extracted from the BWD `PLNT` chunk (`_DAT_1017ede0`).
- **Collision Detection:** Raycasts against terrain heightfield and entity bounding geometry via `FUN_10010940`.
- **Rear Armor Angle Resolution:**
  Upon hitting a target mech, the engine computes projectile travel vector azimuth relative to target torso yaw:
  ```c
  fVar6 = FUN_1002f180(vel_x, vel_z);          // atan2(vel_x, vel_z) in degrees
  angle_diff = target_yaw - fVar6;              // normalized to [-180, 180]
  if (angle_diff < 90.0f && angle_diff > -90.0f) {
      hit_location |= 0x8000;                   // bit 0x8000 designates rear armor strike
  }
  ```
- **Damage Dispatch:** Dispatches damage packet through `FUN_100175d0(shooter_id, target_ptr, damage, hit_location)`.

### E. Visual Effects & Particle Update: `FUN_10043bc0`
- Iterates through 256 particle effect slots in `DAT_1008ac60`.
- Queries visual property table at `DAT_1018f478 + type * 0x1c` (28 bytes per entry).
- Dispatches tracer rendering via `FUN_10043e30`, smoke/spark trail particle generation via `FUN_10043fe0`, and environmental debris spawning via `FUN_10015ee0`.

---

## 2. MW2.DLL Weapon Catalog Table Specification

The master weapon catalog resides at virtual address `0x1018e9b8` (raw file offset `0x81db8` in `MW2.DLL`).
The table contains exactly 31 entries (indices 0 through 30), with each record spanning 88 bytes (`0x58`):

### Record Byte Layout (`0x58` = 88 bytes)
| Offset | Type | Field Description |
|---|---|---|
| `+0x00` | `int32` | Projectile visual effect type (0=Large beam, 1=Med beam, 2=Small beam, 3=SRM, 4=LRM, 5=Slug, 6=PPC, 7=Gauss) |
| `+0x10` | `int32` | Class category flag (0=Missile/Gauss/PPC, 1=Lasers/Autocannons/MGun) |
| `+0x14` | `int32` | Active entry flag (1) |
| `+0x18` | `int32` | Ammo required flag (0=Consumes ammo, 1=Energy/infinite) |
| `+0x1c` | `int32` | Volley / missile count per trigger (e.g. 20 for LRM20, 2 for Pulse lasers) |
| `+0x20` | `int32` | Ammunition rounds per ton (-1 for energy weapons) |
| `+0x28` | `int32` | Gravity ballistic drop flag (1=affected by planetary gravity, 0=flat trajectory) |
| `+0x2c` | `int32` | Muzzle velocity (m/s in simulation units) |
| `+0x30` | `float32`| Base damage points |
| `+0x34` | `float32`| Heat generated per firing |
| `+0x38` | `float32`| Explicit recycle time in seconds (e.g. 3.5s for PPC) |
| `+0x3c` | `int32` | Minimum range (simulation units; divide by 100 for meters) |
| `+0x40` | `int32` | Maximum range (simulation units; divide by 100 for meters) |
| `+0x44` | `int32` | Projectile lifetime in simulation ticks |
| `+0x4c` | `int32` | Recycle cooldown ticks (~181 ticks = 1.0 second) |
| `+0x50` | `char[8]`| ASCII identifier string (null-terminated) |

### Complete 31-Weapon Catalog Table

| ID | String | Name | Type | Damage | Heat | Ammo/Ton | Velocity | Min Range | Max Range | Recycle | Tons | Slots |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| 0 | `LRM20` | LRM 20 | Missile | 2.0 | 0.60 | 6 | 100 | 75 m | 1001 m | 5.0 s | 5.0 | 4 |
| 1 | `LRM15` | LRM 15 | Missile | 2.0 | 0.60 | 8 | 100 | 75 m | 1001 m | 5.0 s | 3.5 | 2 |
| 2 | `LRM10` | LRM 10 | Missile | 2.0 | 0.80 | 12 | 100 | 75 m | 1001 m | 5.0 s | 2.5 | 1 |
| 3 | `LRM5` | LRM 5 | Missile | 2.0 | 0.80 | 24 | 100 | 75 m | 1001 m | 5.0 s | 1.0 | 1 |
| 4 | `SRM6` | SRM 6 | Missile | 3.0 | 1.34 | 15 | 70 | 0 m | 496 m | 3.0 s | 1.5 | 1 |
| 5 | `SRM4` | SRM 4 | Missile | 3.0 | 1.50 | 25 | 70 | 0 m | 496 m | 3.0 s | 1.0 | 1 |
| 6 | `SRM2` | SRM 2 | Missile | 3.0 | 2.00 | 50 | 100 | 0 m | 496 m | 3.0 s | 0.5 | 1 |
| 7 | `SSRM6` | Streak SRM 6 | Missile | 3.0 | 1.33 | 15 | 70 | 0 m | 496 m | 3.0 s | 3.0 | 2 |
| 8 | `SSRM4` | Streak SRM 4 | Missile | 3.0 | 1.50 | 25 | 70 | 0 m | 496 m | 3.0 s | 2.0 | 1 |
| 9 | `SSRM2` | Streak SRM 2 | Missile | 3.0 | 2.00 | 50 | 70 | 0 m | 496 m | 3.0 s | 1.0 | 1 |
| 10 | `MGun` | Machine Gun | Ballistic | 1.0 | 0.00 | 200 | 300 | 0 m | 175 m | 0.3 s | 0.25 | 1 |
| 11 | `GAUSS` | Gauss Rifle | Ballistic | 18.0 | 0.50 | 8 | 280 | 0 m | 1820 m | 3.5 s | 12.0 | 6 |
| 12 | `xAC2` | LB 2-X AC | Ballistic | 3.0 | 0.50 | 45 | 240 | 0 m | 800 m | 1.8 s | 5.0 | 3 |
| 13 | `xAC5` | LB 5-X AC | Ballistic | 7.5 | 0.50 | 20 | 240 | 0 m | 700 m | 1.6 s | 7.0 | 4 |
| 14 | `xAC10` | LB 10-X AC | Ballistic | 15.0 | 1.00 | 10 | 240 | 0 m | 600 m | 1.4 s | 10.0 | 5 |
| 15 | `xAC20` | LB 20-X AC | Ballistic | 30.0 | 3.00 | 5 | 240 | 0 m | 450 m | 1.0 s | 12.0 | 9 |
| 16 | `uAC2` | Ultra AC/2 | Ballistic | 3.0 | 0.50 | 45 | 220 | 0 m | 700 m | 1.7 s | 5.0 | 2 |
| 17 | `uAC5` | Ultra AC/5 | Ballistic | 7.5 | 0.50 | 20 | 220 | 0 m | 600 m | 1.5 s | 7.0 | 3 |
| 18 | `uAC10` | Ultra AC/10 | Ballistic | 15.0 | 1.50 | 10 | 220 | 0 m | 500 m | 1.25 s | 10.0 | 4 |
| 19 | `uAC20` | Ultra AC/20 | Ballistic | 30.0 | 3.50 | 5 | 220 | 0 m | 400 m | 1.0 s | 12.0 | 8 |
| 20 | `FLAMER` | Flamer | Energy | 20.0 | 12.00 | 8 | 80 | 10 m | 800 m | 1.0 s | 0.5 | 1 |
| 21 | `PPC` | PPC (ER PPC) | Energy | 17.0 | 12.50 | -1 | 70 | 0 m | 1200 m | 3.5 s | 6.0 | 2 |
| 22 | `LLASER` | ER Large Laser | Energy | 8.0 | 6.00 | -1 | 280 | 0 m | 1019 m | 2.0 s | 4.0 | 1 |
| 23 | `MLASER` | ER Medium Laser | Energy | 5.0 | 2.50 | -1 | 280 | 0 m | 509 m | 1.0 s | 1.0 | 1 |
| 24 | `SLASER` | ER Small Laser | Energy | 3.0 | 1.00 | -1 | 280 | 0 m | 254 m | 0.5 s | 0.5 | 1 |
| 25 | `LPLAS` | Large Pulse Laser | Energy | 4.0 | 3.50 | -1 | 280 | 0 m | 815 m | 1.6 s | 6.0 | 2 |
| 26 | `MPLAS` | Medium Pulse Laser | Energy | 2.0 | 1.50 | -1 | 280 | 0 m | 407 m | 0.8 s | 2.0 | 1 |
| 27 | `SPLAS` | Small Pulse Laser | Energy | 1.0 | 0.50 | -1 | 280 | 0 m | 203 m | 0.4 s | 1.0 | 1 |
| 28 | `NARC` | Narc Missile Beacon | Missile | 0.0 | 4.00 | -1 | 80 | 0 m | 2000 m | 8.0 s | 2.0 | 1 |
| 29 | `AMS` | Anti-Missile System | Ballistic | 1.0 | 0.00 | 24 | 600 | 0 m | 100 m | 1.5 s | 0.5 | 1 |
| 30 | `NUKE` | Nuclear Device | Ballistic | 100.0 | 0.00 | 1 | 0 | 0 m | 2000 m | 30.0 s | 0.0 | 1 |

---

## 3. The `.MEK` Binary Asset Format (394..514 Bytes)

`.MEK` assets define individual mech configurations. Extracted from the `MEK` category in `MW2.PRJ`, each record contains a 24-byte header, 320 bytes of zone damage/slot records (8 zones $\times$ 40 bytes), and a variable-length weapon/ammo binding table.

```
+-------------------------------------------------------------+
| Header (24 bytes, offsets 0x00..0x17)                       |
|   tonnage, walk_mp, jump_jets, heat_sinks, engine_rating    |
+-------------------------------------------------------------+
| 8 Zone Records (40 bytes each = 320 bytes, offsets 24..343) |
|   Zone 0: Head        (HD)                                  |
|   Zone 1: Left Torso  (LT)                                  |
|   Zone 2: Center Torso(CT)                                  |
|   Zone 3: Right Torso (RT)                                  |
|   Zone 4: Left Arm    (LA)                                  |
|   Zone 5: Right Arm   (RA)                                  |
|   Zone 6: Left Leg    (LL)                                  |
|   Zone 7: Right Leg   (RL)                                  |
|   Layout per zone:                                          |
|     +0x00: Front Armor (int32)                              |
|     +0x04: Rear Armor (int32)                               |
|     +0x08: Internal Structure (int32)                       |
|     +0x0c: 12 Critical Hit Slots (int16[12] = 24 bytes)     |
|     +0x24: Active Critical Slots (int16)                    |
|     +0x26: Zone Flag (int16)                                |
+-------------------------------------------------------------+
| Binding Table (offset 344 to end of table)                  |
|   Pairs of int32: [item_id, target_id]                      |
|     target == -1  -> Equipped weapon instance               |
|     target != -1  -> Ammo bin linked to weapon instance     |
+-------------------------------------------------------------+
| Trailing Editor Metadata / Text Scripts (optional)          |
+-------------------------------------------------------------+
```

### A. Header Layout (24 bytes)
- `+0x00` (`int32`): Mech tonnage (20, 25, 30, 35, 50, 55, 60, 65, 70, 75, 80, 85, 100).
- `+0x04` (`int32`): Walking movement points (`walk_mp`). Running MP = `1.5 * walk_mp`.
- `+0x08` (`int32`): Jump jet count.
- `+0x0c` (`int32`): Double heat sink heat dissipation capacity (e.g. 32 dissipation points = 16 Clan DHS).
- `+0x10` (`int32`): Engine rating factor. Engine rating is computed as:
  $$\text{Engine Rating} = \text{Tonnage} \times \text{Walk MP}$$
- `+0x14` (`int32`): Internal engine flag.

### B. Zone Order & Armor/Structure Mapping
The 8 zones appear in sequential order inside the 320-byte block:
- **Zone 0**: Head (`HD`)
- **Zone 1**: Left Torso (`LT`)
- **Zone 2**: Center Torso (`CT`)
- **Zone 3**: Right Torso (`RT`)
- **Zone 4**: Left Arm (`LA`)
- **Zone 5**: Right Arm (`RA`)
- **Zone 6**: Left Leg (`LL`)
- **Zone 7**: Right Leg (`RL`)

#### 11 BattleTech Armor Zones Mapping
- `armor[0]`  = Head (`HD` front)
- `armor[1]`  = Center Torso (`CT` front)
- `armor[2]`  = Center Torso (`CT` rear)
- `armor[3]`  = Left Torso (`LT` front)
- `armor[4]`  = Left Torso (`LT` rear)
- `armor[5]`  = Right Torso (`RT` front)
- `armor[6]`  = Right Torso (`RT` rear)
- `armor[7]`  = Left Arm (`LA`)
- `armor[8]`  = Right Arm (`RA`)
- `armor[9]`  = Left Leg (`LL`)
- `armor[10]` = Right Leg (`RL`)

#### 8 Internal Structure Locations Mapping
- `internal_structure[0]` = Head (`HD`)
- `internal_structure[1]` = Center Torso (`CT`)
- `internal_structure[2]` = Left Torso (`LT`)
- `internal_structure[3]` = Right Torso (`RT`)
- `internal_structure[4]` = Left Arm (`LA`)
- `internal_structure[5]` = Right Arm (`RA`)
- `internal_structure[6]` = Left Leg (`LL`)
- `internal_structure[7]` = Right Leg (`RL`)

### C. Critical Hit Slot Item ID Encoding
Each zone has 12 16-bit critical slots (`+0x0c` to `+0x23`):
- `0`: Empty slot.
- `1..30` (or `100..4999`): Weapon instance ID:
  - If `id < 100`: Weapon 0 (LRM 20) instance `id` (e.g. 1 = LRM 20 #1, 2 = LRM 20 #2).
  - If `100 <= id <= 4999`: Instance ID = `weapon_id * 100 + instance` (e.g. 2101 = ER PPC #1, 2102 = ER PPC #2, 2201 = ER Large Laser #1, 2301 = ER Medium Laser #1).
- `5001..5004`: Jump Jets.
- `5301..5402`: Arm Actuators (5301/5302=Shoulder, 5351/5352=Upper Arm, 5401/5402=Lower Arm, 5451/5452=Hand).
- `5501..5652`: Leg Actuators (5501/5502=Hip, 5551/5552=Upper Leg, 5601/5602=Lower Leg, 5651/5652=Foot).
- `5700`: Sensors, `5750`: Cockpit, `5800`: Fusion Engine, `5850`: Gyro, `5900`: Life Support.
- `6001..6010`: Additional Double Heat Sinks (each DHS consumes 2 critical slots).
- `8001..8007`: Endo Steel internal structure critical slots.
- `9001..9007`: Ferro-Fibrous armor critical slots.
- `10000..19999`: Ammunition Bins (`10000 + weapon_id * 100 + bin_instance`). For example, 10001 is LRM 20 ammo bin #1, 11001 is Machine Gun ammo bin #1.

### D. Hardpoint Location and Ammo Binding Table (Offset 344+)
The binding table contains consecutive 8-byte pairs: `[item_id, target_id]`.
- If `target_id == -1`: The entry declares an equipped weapon instance `item_id`.
- If `target_id != -1`: The entry binds ammo bin `item_id` to weapon instance `target_id`.
- **Hardpoint Location:** The physical mech location of each weapon is resolved by locating `item_id` in the 8 zone critical slot arrays:
  - Zone 0 -> Location 0 (Head)
  - Zone 1 -> Location 2 (Left Torso)
  - Zone 2 -> Location 1 (Center Torso)
  - Zone 3 -> Location 3 (Right Torso)
  - Zone 4 -> Location 4 (Left Arm)
  - Zone 5 -> Location 5 (Right Arm)
  - Zone 6 -> Location 6 (Left Leg)
  - Zone 7 -> Location 7 (Right Leg)
- **Total Ammunition:**
  $$\text{Ammo Count} = \text{Linked Bins} \times \text{Ammo per Ton}$$

---

## 4. Canonical Mech Loadout Case Studies

### A. Timber Wolf Prime (`TBR00STD.MEK`, 75 tons)
- **Engine & Mobility:** Walk MP = 5 (Run 8, 86.4 km/h), Jump Jets = 0, Engine Rating = 375 (`75 * 5`).
- **Heat Sinks:** 32 dissipation (16 Double Heat Sinks).
- **Armor Distribution (230 total points):**
  - Head: 9
  - Center Torso: 36 front / 9 rear
  - Left Torso: 25 front / 7 rear
  - Right Torso: 25 front / 7 rear
  - Left Arm: 24 | Right Arm: 24
  - Left Leg: 32 | Right Leg: 32
- **Internal Structure (114 points):** HD: 3, CT: 23, LT: 16, RT: 16, LA: 12, RA: 12, LL: 16, RL: 16.
- **Equipped Weapons (10 weapons):**
  - $2\times$ ER Large Laser (ID 22): Right Arm (loc 5), Left Arm (loc 4)
  - $2\times$ ER Medium Laser (ID 23): Left Arm (loc 4), Right Arm (loc 5)
  - $1\times$ ER Small Laser (ID 24): Right Torso (loc 3)
  - $1\times$ Medium Pulse Laser (ID 26): Right Torso (loc 3)
  - $2\times$ Machine Gun (ID 10): Left Torso (loc 2), Center Torso (loc 1) with 200 ammo each
  - $2\times$ LRM 20 (ID 0): Right Torso (loc 3), Left Torso (loc 2) with 6 ammo each

### B. Dire Wolf Prime (`DRW00STD.MEK`, 100 tons)
- **Engine & Mobility:** Walk MP = 3 (Run 5, 54.0 km/h), Jump Jets = 0, Engine Rating = 300 (`100 * 3`).
- **Heat Sinks:** 38 dissipation (19 Double Heat Sinks).
- **Armor Distribution (304 total points):**
  - Head: 9
  - Center Torso: 47 front / 14 rear
  - Left Torso: 32 front / 10 rear
  - Right Torso: 32 front / 10 rear
  - Left Arm: 34 | Right Arm: 34
  - Left Leg: 41 | Right Leg: 41
- **Internal Structure (152 points):** HD: 3, CT: 31, LT: 21, RT: 21, LA: 17, RA: 17, LL: 21, RL: 21.
- **Equipped Weapons (10 weapons):**
  - $4\times$ Large Pulse Laser (ID 25): 2 in Left Arm (loc 4), 2 in Right Arm (loc 5)
  - $4\times$ Medium Pulse Laser (ID 26): 2 in Left Arm (loc 4), 2 in Right Arm (loc 5)
  - $1\times$ Ultra AC/5 (ID 17): Left Arm (loc 4) with 60 ammo (3 bins $\times$ 20)
  - $1\times$ LRM 10 (ID 2): Right Torso (loc 3) with 24 ammo (2 bins $\times$ 12)

### C. Warhawk Prime (`WHK00STD.MEK`, 85 tons)
- **Engine & Mobility:** Walk MP = 4 (Run 6, 64.8 km/h), Jump Jets = 0, Engine Rating = 340 (`85 * 4`).
- **Heat Sinks:** 40 dissipation (20 Double Heat Sinks).
- **Armor Distribution (259 total points):**
  - Head: 9
  - Center Torso: 42 front / 10 rear
  - Left Torso: 26 front / 10 rear
  - Right Torso: 26 front / 10 rear
  - Left Arm: 28 | Right Arm: 28
  - Left Leg: 35 | Right Leg: 35
- **Internal Structure (130 points):** HD: 3, CT: 27, LT: 18, RT: 18, LA: 14, RA: 14, LL: 18, RL: 18.
- **Equipped Weapons (8 weapons):**
  - $4\times$ ER PPC (ID 21): 2 in Left Arm (loc 4), 2 in Right Arm (loc 5)
  - $2\times$ LRM 10 (ID 2): Left Torso (loc 2), Right Torso (loc 3) with 12 ammo each (1 bin $\times$ 12)
  - $1\times$ ER Small Laser (ID 24): Center Torso (loc 1)
  - $1\times$ Small Pulse Laser (ID 27): Center Torso (loc 1)

### D. Behemoth / Stone Rhino (`BHM00STD.MEK`, 100 tons)
- **Engine & Mobility:** Walk MP = 3 (Run 5), Jump Jets = 3, Engine Rating = 300 (`100 * 3`).
- **Heat Sinks:** 20 dissipation (10 Double Heat Sinks).
- **Armor Distribution (288 total points):**
  - Head: 9
  - Center Torso: 46 front / 15 rear
  - Left Torso: 27 front / 14 rear
  - Right Torso: 27 front / 14 rear
  - Left Arm: 32 | Right Arm: 32
  - Left Leg: 36 | Right Leg: 36
- **Internal Structure (152 points):** HD: 3, CT: 31, LT: 21, RT: 21, LA: 17, RA: 17, LL: 21, RL: 21.
- **Equipped Weapons (5 weapons):**
  - $2\times$ Gauss Rifle (ID 11): Right Torso (loc 3), Left Torso (loc 2) with 16 ammo total (2 bins $\times$ 8)
  - $2\times$ Large Pulse Laser (ID 25): Left Arm (loc 4), Right Arm (loc 5)
  - $1\times$ Small Pulse Laser (ID 27): Center Torso (loc 1)
