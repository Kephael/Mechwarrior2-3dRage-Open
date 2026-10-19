# MechWarrior 2 Combat Fidelity Observations & Reverse-Engineered Specifications

## 1. Overview
This document records the reverse-engineered specifications, Ghidra disassembly addresses, formulas, and baseline constants for combat simulation in MechWarrior 2 (ATI 3D Rage Edition, `extracted/MW2.DLL` and `extracted/MW2.PRJ`).

These findings define Milestone 5 ("Combat Fidelity"), ensuring complete parity with the original simulation:
1. **Weapon catalog simulation attributes**: Projectile visual representation, burst salvo counts, ballistic trajectory flags, sustained beam durations, and lock requirements.
2. **Cluster spread & salvo dispersion**: Exact missile salvo cluster geometry.
3. **Missile guidance physics & terminal homing**: Proportional steering acceleration and terminal homing phase.
4. **Targeting & radar system**: Target categories, radar acquisition range, reticle cone angle, lock acquisition delay, and target cycling logic.
5. **Damage consequences & limb loss**: Component functional state tied to internal structure integrity, leg loss speed penalties, and hit effect generation.
6. **Terrain Line-of-Sight & AI decision execution**: Direct raycasting against terrain heightfield and condition evaluation for AI state transitions.

---

## 2. Master Weapon Catalog Decoding (`FUN_10041510` & `0x1018e9b8`)

In `MW2.DLL`, the master weapon table is stored at static address `0x1018e9b8` and indexed by weapon catalog ID (0..30). Each entry is exactly 88 bytes (`0x58` bytes) long.

Exact byte-level layout decoded across all 31 weapons:
- **`offset +0x04` (`int32_t visual_type`)**:
  - `-1` (`0xFFFFFFFF`): Flamer stream
  - `0`: Large Laser / Large Pulse Laser
  - `1`: Medium Laser / Medium Pulse Laser
  - `2`: Small Laser / Small Pulse Laser
  - `3`: Guided/Unguided Missiles (LRM, SRM, Streak SRM)
  - `5`: Machine Gun tracer, AMS
  - `6`: Particle Projection Cannon (PPC bolt)
  - `8`: Narc beacon missile
  - `11`: Autocannon shell / Gauss rifle slug
  - `22`: Nuclear warhead
- **`offset +0x10` (`int32_t gravity_affected`)**:
  - `1`: Affected by planetary vertical gravity (Machine Gun, Standard ACs, LB-X ACs, Ultra ACs, AMS, Lasers).
  - `0`: Unaffected by gravity (Missiles, PPC, Gauss rifle, Flamer).
- **`offset +0x18` (`int32_t is_guided`)**:
  - `1`: Guided missile tracking (LRM 5/10/15/20, Streak SRM 2/4/6, Narc).
  - `0`: Unguided projectile (SRMs, Ballistics, Energy).
- **`offset +0x1c` (`int32_t volley_count`)**:
  - Number of individual sub-projectiles spawned per trigger pull:
    - LRM 20: 20
    - LRM 15: 15
    - LRM 10: 10
    - LRM 5: 5
    - SRM 6 / Streak SRM 6: 6
    - SRM 4 / Streak SRM 4: 4
    - SRM 2 / Streak SRM 2: 2
    - Pulse Lasers (LPLAS, MPLAS, SPLAS): 2
    - Autocannons, Gauss Rifle, PPC, Standard Lasers, Flamer, MGun: 1
- **`offset +0x28` (`int32_t requires_lock`)**:
  - `1`: Lock required to fire (Streak SRM 2/4/6, Narc, AMS, Machine Gun auto-aim). Streak SRMs cannot launch without an active target lock.
  - `0`: Can fire without target lock (LRMs, SRMs, Lasers, ACs, PPC).
- **`offset +0x2c` (`int32_t projectile_speed`)**:
  - Nominal velocity: 100 (LRMs), 70 (SRMs), 280 (Gauss, Lasers), 300 (MGun), 240 (LB-X), 220 (Ultra ACs). Scaled by planetary scale factor at `0x1017ede0` (`PLNT` chunk).
- **`offset +0x30` (`float damage`)**:
  - 2.0 (LRMs), 3.0 (SRMs), 18.0 (Gauss), 5.0 (MLaser), 8.0 (LLaser), 3.0 (SLaser), 15.0 (LB 10-X), etc.
- **`offset +0x34` (`float heat`)**:
  - 0.60 (LRM20), 1.34 (SRM6), 0.50 (Gauss), 2.50 (MLaser), 6.00 (LLaser), 12.50 (PPC), etc.
- **`offset +0x3c` (`int32_t min_range`)**:
  - Minimum armed range in internal units (100 units = 1 meter): 7,500 units (75m) for LRM20.
- **`offset +0x40` (`int32_t max_range`)**:
  - Maximum effective range in internal units: 100,100 units (1,001m) for LRM20, 182,000 units (1,820m) for Gauss, 50,960 units (510m) for MLaser.
- **`offset +0x44` (`int32_t recycle_ticks`)**:
  - Recycle duration in 181 Hz ticks (`u68`).
- **`offset +0x48` (`int32_t burst_interval_ticks`)**:
  - Inter-shot interval in 181 Hz ticks (`u72`): 11 ticks (0.061s) for LRM salvo streaming and pulse lasers; 60 ticks (0.331s) for sustained laser beams; 181 ticks (1.0s) for Flamer.
- **`offset +0x4c` (`int32_t cooldown_ticks`)**:
  - Cooldown time in 181 Hz ticks (`u76`): 905 ticks (5.0s) for LRM20/15/10/5, 543 ticks (3.0s) for SRM6/4/2, 181 ticks (1.0s) for MLaser, 362 ticks (2.0s) for LLaser, 90 ticks (0.5s) for SLaser.
- **`offset +0x50..+0x58` (`char name[8]`)**:
  - 8-byte ASCII weapon tag (`"LRM20\0\0"`, `"SRM6\0\0\0"`, `"GAUSS\0\0\0"`, `"MLASER\0\0"`, etc.).

---

## 3. Salvo Cluster Spread & Dispersion (`FUN_10042310`)

When a multi-projectile salvo is spawned (e.g. LRM or SRM volleys), `FUN_10042310` offsets each projectile from the muzzle axis:
- A perpendicular right vector $\mathbf{r} = \hat{\mathbf{v}}_{\text{fwd}} \times (0, 1, 0)$ and up vector $\mathbf{u} = \hat{\mathbf{v}}_{\text{fwd}} \times \mathbf{r}$ are computed.
- For each sub-projectile $i \in [1, N-1]$:
  $$\Delta x = \text{random\_range}(-100, +100) \times 0.01\text{m} = [-1.0\text{m}, +1.0\text{m}]$$
  $$\Delta y = \text{random\_range}(-100, +100) \times 0.01\text{m} = [-1.0\text{m}, +1.0\text{m}]$$
  $$\mathbf{p}_i = \mathbf{p}_{\text{muzzle}} + \mathbf{r} \cdot \Delta x + \mathbf{u} \cdot \Delta y$$
- Projectile velocities are oriented along the forward vector with a small divergence angle ($< 1.5^\circ$), giving realistic cluster dispersion.

---

## 4. Missile Guidance Physics & Terminal Homing (`FUN_10043090`)

`FUN_10043090` updates guided missile trajectory each tick towards the target position $\mathbf{p}_{\text{target}}$:
1. **Target Vector**:
   $$\mathbf{d} = \mathbf{p}_{\text{target}} - \mathbf{p}_{\text{proj}}, \quad D = \|\mathbf{d}\|$$
2. **Proportional Steering Acceleration**:
   - For $D > 100$ meters:
     $$\hat{\mathbf{d}} = \frac{\mathbf{d}}{D}, \quad \hat{\mathbf{v}} = \frac{\mathbf{v}}{\|\mathbf{v}\|}$$
     $$\mathbf{a}_{\text{steer}} = (\hat{\mathbf{d}} - \hat{\mathbf{v}}) \times \text{steer\_power}$$
     $$\mathbf{v}_{\text{new}} = \text{normalize}(\mathbf{v} + \mathbf{a}_{\text{steer}} \cdot \Delta t) \times v_{\text{nominal}}$$
     where $\text{steer\_power} \approx 6.0\text{ rad/s}$.
3. **Terminal Homing Phase**:
   - When $D \le 100$ meters:
     $$\mathbf{v}_{\text{new}} = \hat{\mathbf{d}} \times v_{\text{nominal}}$$
     The missile locks its velocity directly along the line of sight to the target center.

---

## 5. Targeting & Radar System (`FUN_1001d380`, `FUN_1001cfd0`, `FUN_1001de30`, `FUN_1001db40`, `FUN_1001d840`)

### Target Categories & Representation
- `0x100` (`TargetCategory::Navpoint`): Mission navigation waypoints.
- `0x200` (`TargetCategory::Mech`): Active enemy and friendly mechs.
- `0x400` (`TargetCategory::Object`): Destructible buildings and scene objects.

### Radar Range & Reticle Acquisition
- **Maximum Radar Range**: 175,000 internal units = **1,750 meters** (`kMaxRadarRange`).
- **360-Degree Sensor Penetration**: In authentic MW2 gameplay and BattleTech canon, mechs emit massive electromagnetic and thermal radiation. The active radar/sensor suite in `MW2.DLL` operates omnidirectionally within 1,750m and does not require optical line-of-sight (`FUN_1001d380` only validates range $\le 175,000$, alive state, and valid category). Targets behind ridges, mountains, and terrain features can be targeted and locked onto.
- **Reticle Cone Angle**: Half-angle $\theta \le 20.0^\circ$ (`kMaxReticleAngleDeg`).
- **Lock Acquisition Delay**: $0.8$ seconds of aiming within the reticle cone towards the targeted radar contact (`kLockAcquireTimeSeconds`). Gating lock strictly on line-of-sight is not present in `MW2.DLL`, enabling signature MechWarrior 2 **indirect LRM fire** over ridges. Visual line-of-sight (`has_los`) is preserved as a separate metric for AI behavior transitions (`.AIT` condition 2) and HUD reticle symbology.
- **Target Selection Logic**:
  - `TargetNearestEnemy`: Scans all units within 1,750m where `spawn_record.group_id != 0` (skips friendly starmates) and unit is alive, regardless of intervening terrain. Picks closest unit.
  - `TargetFriendly`: Scans units with `spawn_record.group_id == 0` (friendly starmates).
  - `TargetAtReticle`: Aim-ray picking against visible geometry (using software rasterizer picking at `0x1018e95c` or raycast).
  - Target Cycling (`NextTarget` / `PrevTarget`): Cycles systematically through all eligible radar targets within 1,750m.

---

## 6. Damage Model, Component Destruction & Mobility Penalties

### Component Hardpoint Integrity
- Each weapon is mounted to a specific BattleTech body zone (`ArmorZone`):
  - Head (`0`), Center Torso (`1`), Left Torso (`2`), Right Torso (`3`), Left Arm (`4`), Right Arm (`5`), Left Leg (`6`), Right Leg (`7`).
- When an internal structure zone is depleted to 0:
  - All weapon hardpoints mounted on that component are permanently disabled.
  - Attempting to fire disabled weapons consumes no ammo, incurs no heat, and fires no projectiles.

### Leg Loss Mobility Penalties
- Derived from `FUN_100196a0`:
  - 1 Leg Destroyed: Maximum speed is capped at **50%** of nominal speed.
  - 2 Legs Destroyed: Mech is completely incapacitated (**0%** speed).

### Visual & Audio Hit Effects
- Projectile impacts spawn `CombatHitEffect`:
  - Sparks (`HitSparks`): Lifetime 0.4s, scale 1.0..1.2m on armor or building impact.
  - Explosion (`Explosion`): Lifetime 0.8..1.2s, scale 3.0..4.0m on component or mech destruction.

---

## 7. Line-of-Sight & AI Decision Execution

### Terrain Raycasting (`TerrainCollider::raycast`)
- Line of sight between eye position and target center is validated using `TerrainCollider::raycast`.
- Steps along ray at intervals up to heightfield grid resolution (128 units). If heightfield elevation $Y_{\text{terrain}} > Y_{\text{ray}}$, LOS is occluded.

### AI Decision Tables (`.AIT`)
- Evaluated in `FUN_100123a0`:
  - `ConditionType 0`: Unconditional transition.
  - `ConditionType 1`: Range check (checks if distance to player $\le$ parameter).
  - `ConditionType 2`: Line-of-sight check (verifies terrain LOS).
  - `ConditionType 3`: Facing angle check (checks if angle to target $\le$ threshold).
  - `ConditionType 4`: Health fraction check (checks if health $\le$ percentage, triggering `FLEAVE.AIT` / Evade).
