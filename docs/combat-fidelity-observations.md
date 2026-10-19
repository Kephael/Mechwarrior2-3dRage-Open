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

In `MW2.DLL`, the master weapon table is stored at static address `0x1018e9b8` and indexed by weapon catalog ID (0..30). Each entry is 88 bytes (`0x58` bytes) long.

Key fields extracted from `FUN_10041510` and `FUN_10042490`:
- **`visual_type` (`offset +0x24`, uint16)**:
  - `0`: Missile (`0` = LRM, `1` = SRM / Streak SRM)
  - `2`: Ballistic projectile (Autocannon shell)
  - `3`: Machine gun tracer
  - `4`: Energy beam (Standard Laser)
  - `5`: Pulse laser beam
  - `6`: Particle Projection Cannon (PPC bolt)
  - `7`: Flamer cone
- **`volley_count` (`offset +0x28`, uint16)**:
  - Number of individual projectiles or sub-bursts spawned per trigger pull:
    - LRM 20: 20
    - LRM 15: 15
    - LRM 10: 10
    - LRM 5: 5
    - SRM 6 / Streak SRM 6: 6
    - SRM 4 / Streak SRM 4: 4
    - SRM 2 / Streak SRM 2: 2
    - Ultra Autocannons (UAC/2, UAC/5, UAC/10, UAC/20): 2
    - LB-X Autocannons (LB 2-X, LB 5-X, LB 10-X, LB 20-X): 2..5 cluster pellets
    - Pulse Lasers: 2..4 pulse bursts
    - Single-shot weapons (PPC, Standard Lasers, Standard ACs, Gauss Rifle): 1
- **`gravity_affected` (`offset +0x2A`, uint16)**:
  - `1`: Affected by planetary vertical gravity (Machine Gun, Standard ACs, LB-X ACs, Ultra ACs).
  - `0`: Unaffected by gravity (Energy beams, PPC, Gauss rifle, Guided/Unguided Missiles).
- **`beam_duration` (`offset +0x2C`, float)**:
  - Duration of continuous beam or burst delivery:
    - Small Laser: 0.20s
    - Medium Laser: 0.35s
    - Large Laser: 0.50s
    - Small Pulse Laser: 0.15s
    - Medium Pulse Laser: 0.25s
    - Large Pulse Laser: 0.35s
- **`is_guided` & `requires_lock` (`offset +0x34`, uint16)**:
  - Guided missiles: LRM 5/10/15/20 and Streak SRM 2/4/6 have `is_guided = true`.
  - Lock required to fire: Streak SRM 2/4/6 have `requires_lock = true`. They cannot be launched without an active target lock.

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
