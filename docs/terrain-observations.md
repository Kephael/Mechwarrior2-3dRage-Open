# Terrain, Environment and Lighting Observations

Reverse-engineered from `MW2.DLL` (SHA-256 `c0509cefd31887301bd86ef8cca748211af224d9cce1a40cf87d2da6e942a739`)
using Ghidra 12.1.2 through REA. Corroborated and verified against all 55 mission world BWD files across `extracted/MW2.PRJ`.

---

## Executive Summary

MechWarrior 2 ATI 3D Rage Edition organizes mission environment state into six foundational configuration chunks
embedded in each mission's root BWD container:
- **`PLNT`** (80 bytes): Planetary physical constants (gravity fixed-point scale, atmospheric density, horizon visibility distance, sky/ground palette indices, near/far clipping distances, orbital days, rotation period, ambient temperature).
- **`CLIM`** (32 bytes): Regional climate classification, weather flags (snow, dust, rain), and ambient temperature override.
- **`LITE`** (40 bytes): Directional sunlight vector (X, Y, Z), ambient illumination intensity, and diffuse lighting scale.
- **`HRZM`** (32 bytes): Horizon mountain backdrop mesh geometry binding, vertical height displacement, and rotation scale.
- **`VIEW`** (16 bytes): Primary camera viewport binding, scene node target ID, and initial camera viewing distance.
- **`LTBL`** (24 bytes): Reference to global illumination ramp tables in `TABL` asset bank (`"standard"` vs `"training"`).

At simulation startup, `FUN_100081d0` (`FirstEnvironment`) evaluates these parameters to calculate four progressive
atmospheric fog threshold distances and normalizes planetary gravity between simulation physics units and Earth Gs.

---

## 1. Disassembly & Subsystem Architecture

### 1.1 FirstEnvironment (`FUN_100081d0`)

When a mission world BWD is initialized, `FUN_100081d0` is invoked to calibrate planetary atmospheric fog and gravity:

```c
void FUN_100081d0(void)
{
    int iVar1;
    
    // DAT_1017edec stores atmospheric density from PLNT offset 12
    iVar1 = DAT_1017edec / 0x18;  // Base fog factor = density / 24
    
    DAT_10070060 = 1;
    DAT_10070068 = iVar1 * 5;     // Fog Zone 0 distance (near haze start)
    DAT_1007006c = iVar1 * 7;     // Fog Zone 1 distance (light fog)
    _DAT_10070070 = iVar1 * 0x11; // Fog Zone 2 distance (heavy fog: iVar1 * 17)
    _DAT_10070074 = iVar1 * 0x13; // Fog Zone 3 distance (maximum opacity cutoff: iVar1 * 19)
    
    if (DAT_1017edd8 != -1) {
        DAT_1017edf8 = (&DAT_10070068)[DAT_1017edd8];
    }
    DAT_1017edfc = DAT_1017edf8;
    DAT_1017edd8 = 0xffffffff;
    
    // _DAT_1017ede0 stores simulation gravity = raw_gravity * (1.0 / 65536.0) * 0.0296
    // 33.783783 is approximately 1.0 / 0.0296 (0.0296 * 33.783783 = 0.99999998)
    DAT_1017ede4 = _DAT_1017ede0 * 33.783783; // Restores standard Earth Gs
    return;
}
```

### 1.2 Master Tag Dispatcher (`FUN_1003bb70`)

Chunk processing is driven by `FUN_1003bb70` iterating through chunks returned by `FUN_1003ea60`:
- **`PLNT`** (Tag offset `0x1018e7a8 + 4`):
  ```c
  if (s_DTBLPLNTPALGTERRCLIMLITEVWSPVWST_1018e7a8._4_4_ == iVar12) {
      if (*(int *)(DAT_1017f0a4 + 0xf) == 0) {
          iVar6 = piVar5[2]; // Payload offset 0: raw gravity
      } else {
          iVar6 = *(int *)(DAT_1017f0a4 + 0xf);
      }
      _DAT_1017ede0 = (float)iVar6 * 1.5258789e-05 * 0.0296; // 1.5258789e-05 = 1/65536
      DAT_1017edf0 = piVar5[4]; // Payload offset 8: days per year (365)
      DAT_1017edec = piVar5[5]; // Payload offset 12: atmospheric density
      DAT_1017ee00 = *(int *)(DAT_1017f0a4 + 0x13);
      if (DAT_1017ee00 == 0) {
          DAT_1017ee00 = piVar5[9]; // Payload offset 28: ambient temperature
      }
      DAT_10182738 = piVar5[0xf];   // Payload offset 52
      DAT_1017ee04 = (uint)(piVar5[0xe] == 0);  // Payload offset 48
      DAT_1018e9a0 = (uint)(piVar5[0x10] == 0); // Payload offset 56
      DAT_101824fc = (uint)(piVar5[0x11] == 0); // Payload offset 60
      DAT_10182500 = (uint)(piVar5[0x12] == 0); // Payload offset 64
      DAT_10182504 = (uint)(piVar5[0x13] == 0); // Payload offset 68
      if (0 < piVar5[10]) {
          DAT_101808c0 = (float)piVar5[10];     // Payload offset 32: horizon distance
      }
      if ((piVar5[0xb] != 0) || (piVar5[0xc] != 0)) {
          DAT_1017d758 = piVar5[0xc]; // Payload offset 40: near clip distance
          DAT_1017d75c = piVar5[0xb]; // Payload offset 36: far clip distance
      }
      if (0 < piVar5[0xd]) {
          _DAT_101808c4 = (float)piVar5[0xd] * 1.5258789e-05;
      }
  }
  ```
- **`CLIM`** (Tag offset `0x1018e7a8 + 16`):
  ```c
  else if (s_DTBLPLNTPALGTERRCLIMLITEVWSPVWST_1018e7a8._16_4_ == iVar12) {
      _DAT_1017ede8 = (int)(short)piVar5[3]; // Payload offset 4: ambient temperature
  }
  ```
- **`LITE`** (Tag offset `0x1018e7a8 + 20`):
  ```c
  else if (s_DTBLPLNTPALGTERRCLIMLITEVWSPVWST_1018e7a8._20_4_ == iVar12) {
      DAT_10182454 = (float)piVar5[4] * 1.5258789e-05; // Payload offset 8: Sun Dir X
      DAT_10182458 = (float)piVar5[5] * 1.5258789e-05; // Payload offset 12: Sun Dir Y
      DAT_1018245c = (float)piVar5[6] * 1.5258789e-05; // Payload offset 16: Sun Dir Z
      DAT_10182460 = *(short *)((int)piVar5 + 0x1e);   // Payload offset 22: light flags
      _DAT_1018252c = piVar5[8];                       // Payload offset 24: diffuse lighting
      *(short *)(PTR_DAT_101824dc + 0x2a) = (short)piVar5[7]; // Payload offset 20: ambient illumination
      if (0 < _DAT_1018252c) {
          DAT_10182524 = 1; // Enable sunlight illumination
      }
  }
  ```
- **`HRZM`** (Tag offset `0x1018e7a8 + 68`):
  ```c
  else if (s_DTBLPLNTPALGTERRCLIMLITEVWSPVWST_1018e7a8._68_4_ == iVar12) {
      // Passes chunk pointer to FUN_10040510
      // Extracts mesh ID into DAT_1018272c and vertical height offset into DAT_10182550
      FUN_10040510((int)piVar5, (undefined4 *)&DAT_1018272c, &DAT_10182550, (undefined4 *)0x0);
  }
  ```
- **`VIEW`** (Tag offset `0x1018e880 + 16`):
  ```c
  else if (s_GOFFANM2STARVIEWPOFOAFFLORDRMUSI_1018e880._16_4_ == iVar12) {
      if (DAT_1018e920 != (undefined4 *)0x0) {
          iVar19 = FUN_10040aa0((int)(short)piVar5[2]); // Payload offset 0: Camera Object ID (64 or 0)
          iVar6 = DAT_1018e920[8];
          iVar19 = FUN_10024ba0(iVar19);
          if ((-1 < iVar19) && (iVar19 = FUN_10026450(iVar19), iVar19 != 0)) {
              *(int *)(iVar6 + 0x68 + *(short *)((int)piVar5 + 10) * 4) = iVar19; // Offset 2: Viewport slot index
          }
      }
  }
  ```
- **`LTBL`** (Tag offset `0x1018e880 + 36`, address `0x1018e8a4`):
  ```c
  else if (s_GOFFANM2STARVIEWPOFOAFFLORDRMUSI_1018e880._36_4_ == iVar12) {
      iVar6 = (int)(short)piVar5[2]; // Payload offset 0: Table ID (2 or 3)
      if ((iVar6 != -1) || (iVar6 = FUN_10025c20(0xd, (char *)((int)piVar5 + 10)), iVar6 != -1)) {
          _DAT_10182794 = iVar6;     // Stores resolved TABL resource ID (0xd = TABL category)
      }
  }
  ```

---

## 2. Chunk Payload Byte Layouts

All BWD chunks consist of an 8-byte framing prefix (`char tag[4]`, `uint32_t total_size`), followed by the payload.

### 2.1 `PLNT` Chunk (Total 80 Bytes, Payload 72 Bytes)

| Payload Offset | Bytes | Type | Field | Description | Corpus Range |
|---|---|---|---|---|---|
| `0x00` | 4 | `int32` | `raw_gravity` | 16.16 fixed-point gravity (divided by 65536 to Earth Gs) | `[39321 .. 85196]` (`0.60 .. 1.30` Gs) |
| `0x04` | 4 | `int32` | `sky_color_index` | Sky color palette index (default 0) | `0` |
| `0x08` | 4 | `int32` | `days_per_year` | Planetary year orbital length in days (modulo divisor in `FUN_100082fa`) | `365` |
| `0x0c` | 4 | `int32` | `atmospheric_density` | Atmospheric density; divided by 24 for fog thresholds in `FUN_100081d0` | `[300 .. 50000]` |
| `0x10` | 4 | `int32` | `ground_color_index` | Ground terrain color palette index (default 0) | `0` |
| `0x14` | 4 | `int32` | `day_length_ticks` | Planetary diurnal rotation cycle period (ticks/ms) | `27000` or `270000` |
| `0x18` | 4 | `int32` | `reserved_0` | Reserved planetary parameter | `0` |
| `0x1c` | 4 | `int32` | `ambient_temperature`| Surface ambient temperature in degrees Celsius | `[-200 .. 40]` |
| `0x20` | 4 | `int32` | `horizon_distance` | Maximum visibility horizon / fog cutoff distance in world units | `[1000 .. 350000]` |
| `0x24` | 4 | `int32` | `max_clip_distance` | Far clipping plane distance (`DAT_1017d75c`) | `[0 .. 350000]` |
| `0x28` | 4 | `int32` | `min_clip_distance` | Near clipping plane distance (`DAT_1017d758`) | `[0 .. 40000]` |
| `0x2c` | 4 | `int32` | `haze_scale` | Secondary atmospheric haze multiplier (16.16 fixed-point) | `[0 .. 65536]` |
| `0x30` | 4 | `int32` | `flag_sky_active` | Sky dome active flag (0=disable, 1=enable) | `[0, 1]` |
| `0x34` | 4 | `int32` | `flag_ground_active`| Ground plane active flag | `[0, 1]` |
| `0x38` | 4 | `int32` | `flag_sun_active` | Sunlight directional lighting enabled | `1` |
| `0x3c` | 4 | `int32` | `flag_clouds_active`| Cloud layer rendering flag | `[0, 1]` |
| `0x40` | 4 | `int32` | `reserved_1` | Reserved feature flag | `0` |
| `0x44` | 4 | `int32` | `flag_shadows` | Terrain shadow projection flag | `[0, 1]` |

### 2.2 `CLIM` Chunk (Total 32 Bytes, Payload 24 Bytes)

| Payload Offset | Bytes | Type | Field | Description | Corpus Range |
|---|---|---|---|---|---|
| `0x00` | 4 | `int32` | `climate_type` | Regional climate classification ID | `0` |
| `0x04` | 2 | `int16` | `ambient_temperature`| Regional ambient temperature override in degrees Celsius | `0` |
| `0x06` | 2 | `int16` | `weather_flags` | Bitmask: bit 0 = Dust, bit 1 = Snow, bit 2 = Rain | `0` |
| `0x08` | 16 | `byte[16]` | `reserved` | Reserved climate parameter padding | `0` |

*Observation*: All 55 mission world files across the shipped PRJ archive contain zeroed payloads in the `CLIM` chunk.
The simulation defaults to the planetary temperature defined in `PLNT` (offset 28).

### 2.3 `LITE` Chunk (Total 40 Bytes, Payload 32 Bytes)

| Payload Offset | Bytes | Type | Field | Description | Corpus Range |
|---|---|---|---|---|---|
| `0x00` | 4 | `int32` | `reserved_0` | Leading alignment padding | `0` |
| `0x04` | 4 | `int32` | `reserved_1` | Leading alignment padding | `0` |
| `0x08` | 4 | `int32` | `dir_x` | Sun light vector X (16.16 fixed-point divided by 65536) | `[-4.8804 .. 10.8507]` |
| `0x0c` | 4 | `int32` | `dir_y` | Sun light vector Y (16.16 fixed-point divided by 65536) | `[-0.6409 .. 2.8534]` |
| `0x10` | 4 | `int32` | `dir_z` | Sun light vector Z (16.16 fixed-point divided by 65536) | `[-0.5246 .. 138.8550]` |
| `0x14` | 2 | `int16` | `raw_ambient` | Ambient illumination parameter (0..100 percentage) | `[0, 20 .. 115]` |
| `0x16` | 2 | `int16` | `light_flags` | Sun lighting flags (`DAT_10182460`) | `[0, 1]` |
| `0x18` | 4 | `int32` | `raw_diffuse` | Diffuse lighting intensity scale (16.16 fixed-point) | `[-190000 .. 500000]` (`-2.8992 .. 7.6294`) |
| `0x1c` | 4 | `int32` | `sun_enable` | Sun lighting enabled flag (`DAT_10182524 = 1` if > 0) | `[0, 1]` |

### 2.4 `HRZM` Chunk (Total 32 Bytes, Payload 24 Bytes)

| Payload Offset | Bytes | Type | Field | Description | Corpus Range |
|---|---|---|---|---|---|
| `0x00` | 2 | `int16` | `horizon_mesh_id` | Backdrop mesh geometry asset ID (`DAT_1018272c`) | `0` |
| `0x02` | 2 | `int16` | `reserved_0` | Alignment padding | `0` |
| `0x04` | 4 | `int32` | `height_offset` | Vertical height displacement (`DAT_10182550`, loaded via `fild`) | `[20.0 .. 450.0]` |
| `0x08` | 4 | `int32` | `rotation_scale` | Rotation multiplier scale (16.16 fixed-point; 0 defaults to 1.0) | `0` (1.0 default) |
| `0x0c` | 12 | `byte[12]` | `reserved_1` | Reserved horizon backdrop parameters | `0` |

*Observation*: Exactly 43 of the 55 mission worlds contain an `HRZM` chunk. The remaining 12 missions are orbital, space, or asteroid worlds that lack distant mountain backdrops.

### 2.5 `VIEW` Chunk (Total 16 Bytes, Payload 8 Bytes)

| Payload Offset | Bytes | Type | Field | Description | Corpus Range |
|---|---|---|---|---|---|
| `0x00` | 2 | `int16` | `camera_object_id`| Target scene hierarchy node ID for camera placement | `64` (44 missions) or `0` (11 missions) |
| `0x02` | 2 | `int16` | `viewport_index` | Cockpit viewport slot index (0 = primary forward viewport) | `0` |
| `0x04` | 4 | `int32` | `view_distance` | Initial camera viewing distance / clip range | `[30000.0 .. 260000.0]` |

### 2.6 `LTBL` Chunk (Total 24 Bytes, Payload 16 Bytes)

| Payload Offset | Bytes | Type | Field | Description | Corpus Range |
|---|---|---|---|---|---|
| `0x00` | 2 | `int16` | `table_id` | Lighting ramp table ID in `TABL` asset bank | `2` (53 missions) or `3` (2 missions) |
| `0x02` | 14 | `char[14]` | `table_name` | Null-terminated symbolic name of the lighting table | `"standard"` (53 missions), `"training"` (2 missions) |

*Observation*: 53 mission worlds reference table ID 2 (`"standard"`). Exactly two training missions (`TRNJPLT1` and `TRNWPLT1`) reference table ID 3 (`"training"`).

---

## 3. Mission Corpus Statistical Analysis (55 Worlds)

Across the complete corpus of 55 mission world BWD files in `extracted/MW2.PRJ`:

| Chunk | Required | Shipped Count | Size (Total / Payload) | Key Fields & Corpus Bounds |
|---|---|---|---|---|
| `PLNT` | Yes | 55 | 80 B / 72 B | Gravity: `0.5999 .. 1.3000` Gs; Atmosphere: `300 .. 50000`; Horizon: `1000 .. 350000`; Temperature: `-200 .. 40` °C |
| `CLIM` | Yes | 55 | 32 B / 24 B | Climate: 0; Temperature: 0 °C; Weather: 0 (clear) |
| `LITE` | Yes | 55 | 40 B / 32 B | Sun Dir X: `[-4.88 .. 10.85]`; Sun Dir Y: `[-0.64 .. 2.85]`; Ambient: `0 .. 115`; Diffuse: `[-2.90 .. 7.63]` |
| `HRZM` | Conditional | 43 | 32 B / 24 B | Mesh ID: 0; Height offset: `20.0 .. 450.0`; Rotation scale: 1.0 (43 surface worlds; 12 space worlds omit) |
| `VIEW` | Yes | 55 | 16 B / 8 B | Camera Node: {0, 64}; Viewport Index: 0; View distance: `30000.0 .. 260000.0` |
| `LTBL` | Yes | 55 | 24 B / 16 B | Table ID: 2 (`"standard"`, 53 worlds), Table ID: 3 (`"training"`, 2 worlds: `TRNJPLT1`, `TRNWPLT1`) |

---

## 4. Verification & Testing

The reconstruction implementation in `include/mech2/terrain.hpp` and `src/terrain.cpp` is validated by `tests/terrain_test.cpp`:
- **Synthetic Unit Tests**: Verify chunk extraction from both raw payloads and full tagged chunk buffers, validate bitmask operations for weather flags, and assert mathematical equivalence of `compute_first_environment` against `FUN_100081d0`.
- **Corpus Sweep**: Iterates over all 1,672 BWD entries in `MW2.PRJ`, parses all 55 mission worlds, and asserts that all 55 `PLNT`, 55 `CLIM`, 55 `LITE`, 43 `HRZM`, 55 `VIEW`, and 55 `LTBL` chunks conform strictly to the reverse-engineered schemas, bounds, and counts.
- **Sanitizer Verification**: Both `build/` (release) and `build-sanitize/` (AddressSanitizer + UndefinedBehaviorSanitizer) pass 100% (19/19 tests) with zero warnings and zero memory leaks.
