# Weapons and mech loadout observations

The authoritative audit of catalog offsets, native units, firing, spread and
guidance is [combat-fidelity-observations.md](combat-fidelity-observations.md).
It supersedes this file's former catalog and combat architecture descriptions,
which reversed cooldown/lifetime and conflated table flags.

All 31 entries at MW2.DLL VA `0x1018e9b8` are checked directly against supplied
binary bytes in `combat_test`; query provenance is in
`evidence/combat-ledger.json`. Passing regressions does not establish full
original-game combat fidelity. The remaining loadout notes follow.

## 3. The `.MEK` Binary Asset Format (394..514 Bytes)

`.MEK` assets define individual mech configurations. Extracted from the `MEK` category in `MW2.PRJ`, each record contains a 24-byte header, 320 bytes of zone damage/slot records (8 zones $\times$ 40 bytes), and a variable-length weapon/ammo binding table.

```
+-------------------------------------------------------------+
| Header (24 bytes, offsets 0x00..0x17)                       |
|   tonnage, walk_mp, jump_jets, heat_sinks,                  |
|   weapon pair count (+16), ammo pair count (+20)            |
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
|   +16 weapon pairs: [item_id, location or -1]               |
|   then +20 ammo pairs: [bin_id, weapon item_id]             |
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
`FUN_1003efc0` (`0x1003f3ca..0x1003f5f0`) reads the table by the header's counts, not by
id ranges. Header `+16` counts weapon pairs `[item_id, location]` (clamped to ten records at
`0x1003f197`); header `+20` counts the ammo pairs `[bin_id, weapon item_id]` that follow
them. A bin binds to the weapon whose item equals its second word (up to 25 bins,
`0x1003f4d8`); a bin naming no weapon binds nothing (GRG03STD's third pair is text).
- A weapon pair's second word is the record's `+0x28` location when it is not negative:
  `BTM00STD` / `BTM00NET` carry `[401, 0]`, an SRM 6 in the head, and `TUR01DRP` gives its
  ten lasers 4/5/1/3/2. The id-range reading used before dropped those weapons.
- **Hardpoint Location when the word is -1:** resolved by locating `item_id` in the 8 zone
  critical slot arrays (`0x1003f5f0`: the zone index, with legs 6/7 stored as 1/3):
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
