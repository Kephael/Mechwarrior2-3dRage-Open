# Gameplay, animation, cockpit and mission observations

Reverse-engineered from `MW2.DLL` (SHA-256 `c0509cefd31887301bd86ef8cca748211af224d9cce1a40cf87d2da6e942a739`)
using Ghidra 12.1.2 through REA. Corroborated against the complete `extracted/MW2.PRJ` asset corpus.

## Master BWD chunk tag dictionary

The main BWD tag dispatcher `FUN_1003bb70` recognizes 64 distinct 4-byte chunk tags stored in a lookup table
at `0x1018e7a0`. Every chunk tag corresponds to a specific engine subsystem:

| Tag | Hex | Subsystem / function | Handler |
|---|---|---|---|
| `BWD\0` | `0x1018e7a0` | File format header | Root container check |
| `REV\0` | `0x1018e7a4` | Revision/version | Header version check |
| `DTBL` | `0x1018e7a8` + 0 | Default table | Asset table init |
| `PLNT` | `0x1018e7a8` + 4 | Planet parameters | Gravity, horizon, atmosphere |
| `PALG` | `0x1018e7a8` + 8 | Palette group | 20 time-of-day/night vision/heat palette IDs |
| `TERR` | `0x1018e7a8` + 12 | Terrain map | Heightfield & ground surface bindings |
| `CLIM` | `0x1018e7a8` + 16 | Climate / weather | Ambient temperature, dust, snow |
| `LITE` | `0x1018e7a8` + 20 | Directional sun lighting | Light vector (X, Y, Z) & ambient intensity |
| `VWSP` | `0x1018e7a8` + 24 | Viewport spawn | Initial camera position |
| `VWST` | `0x1018e7a8` + 28 | Viewport state | Field-of-view & clip planes |
| `INIT` | `0x1018e7a8` + 32 | Initialization script | Initial actor/mission trigger |
| `STBL` | `0x1018e7a8` + 36 | String table | Dynamic resource name resolution |
| `MTBL` | `0x1018e7a8` + 40 | Mech table | Active mech loadout table |
| `GTBL` | `0x1018e7a8` + 44 | Group table | Combat group/lance definitions |
| `BMPJ` | `0x1018e7a8` + 48 | Bitmap frame append | Appends CEL texture frame to current group |
| `BMID` | `0x1018e7a8` + 52 | Bitmap bind | Binds texture group to binding ID |
| `BSEC` | `0x1018e7a8` + 56 | Bitmap period | Sets animation frame interval (ticks) |
| `BMEN` | `0x1018e7a8` + 60 | Bitmap mode | Sets playback mode (0=stop, 1=loop, 2=ping-pong) |
| `FPRJ` | `0x1018e7a8` + 64 | Fast project load | Preloaded asset bank |
| `HRZM` | `0x1018e7a8` + 68 | Horizon mesh | Distant mountain backdrop |
| `GNDM` | `0x1018e7a8` + 72 | Ground mesh | Ground plane geometry |
| `SKYM` | `0x1018e7a8` + 76 | Sky mesh / dome | Skybox geometry |
| `PLGO` | `0x1018e7a8` + 80 | Polygon object override | Level geometry binding |
| `BLKX` | `0x1018e7a8` + 84 | Block execution | Conditional script block |
| `REPR` | `0x1018e7a8` + 88 | Representation / LOD | Level of detail group header |
| `ENDR` | `0x1018e7a8` + 92 | End representation | Closes LOD group |
| `BLK\0` | `0x1018e7a8` + 96 | Block open | Script scope block |
| `ELSB` | `0x1018e80c` + 0 | Else block | Conditional script branch |
| `ENDB` | `0x1018e80c` + 4 | End block | Closes conditional block |
| `OBJ\0` | `0x1018e80c` + 8 | 3D object / mesh node | Object ID, parent, scale, rotation, translation, POLY ID |
| `ANIM` | `0x1018e818` + 0 | Animation script (.3DI) | Skeletal joint animation tracks (`FUN_1000ed20`) |
| `SCRG` | `0x1018e81c` | Scrolling ground | Object that follows the camera on a grid (`FUN_10011950`, `FUN_10011ad0`); see mission-observations |
| `THNG` | `0x1018e818` + 8 | Thing / prop entity | Interactive scenery / destructible building |
| `GP\0\0` | `0x1018e824` | Group placement | Combat unit lance / star actor placement |
| `CPTF` | `0x1018e828` + 0 | Cockpit layout (.CPI) | Viewport and MFD bounding rectangles (`FUN_1003e250`) |
| `PITF` | `0x1018e828` + 4 | Cockpit 3D interior | Cockpit 3D model container (nested BWD) |
| `VPTF` | `0x1018e828` + 8 | Viewport 3D frame | Cockpit canopy frame model container (nested BWD) |
| `HUDF` | `0x1018e828` + 12 | HUD layout (.HDI) | 15-zone mech paperdoll damage display (`FUN_1003e100`) |
| `MGDF` | `0x1018e828` + 16 | Mech geometry/physics | Ground clearance, unresolved words, torso twist limit, collision radius (`FUN_1003de10`) |
| `EYEO` | `0x1018e828` + 20 | Eye / pilot viewpoint | Pilot camera node attached to mech joint |
| `GT\0\0` | `0x1018e840` | Ground target | Weapon target / hardpoint attachment |
| `OBJL` | `0x1018e844` + 0 | Object link | Hierarchy link / constraint |
| `BTHG` | `0x1018e844` + 4 | Building thing | Destructible installation |
| `XPLO` | `0x1018e844` + 8 | Explosion effect | Explosion particle binding |
| `NAVP` | `0x1018e844` + 12 | Navpoint | Navigation waypoint position, heading, radius, name |
| `NAVO` | `0x1018e844` + 16 | Navpoint object attach | Dynamic navpoint attached to moving actor |
| `LITO` | `0x1018e844` + 20 | Light object | The object whose position the frame routine writes into the camera's light vector (`0x100048db`); CHEDPLT1 and TEALPLT1 |
| `TSK\0` | `0x1018e844` + 24 | Task script | AI behavior script (patrol, escort, engage, defend, hunt, flee) |
| `POS\0` | `0x1018e860` | Position offset | Procedural translation override |
| `ROT\0` | `0x1018e864` | Rotation offset | Procedural rotation override |
| `INCL` | `0x1018e868` | Include BWD container | Recursive BWD inclusion |
| `GRP\0` | `0x1018e86c` | Group container | Hierarchy node group |
| `GPS\0` | `0x1018e870` | Group spawn | Sub-actor spawn definition |
| `MOFF` | `0x1018e874` + 0 | Namespace off | Reset ID namespace offset to 0 |
| `MON\0` | `0x1018e874` + 4 | Namespace on | Increment ID namespace offset by 0x10000 |
| `GON\0` | `0x1018e880` + 0 | Geometry on | Enable geometry node rendering |
| `GOFF` | `0x1018e880` + 4 | Geometry off | Disable geometry node rendering |
| `ANM2` | `0x1018e880` + 8 | Animation script 2 | Movement state sequence selector (`FUN_100408e0`) |
| `STAR` | `0x1018e880` + 12 | Star field | Space celestial background |
| `VIEW` | `0x1018e880` + 16 | View distance | The camera's near and far distance (`0x1003bd10`; [terrain](terrain-observations.md)) |
| `POFO` | `0x1018e880` + 20 | Power / fire offset | Weapon projectile muzzle offset |
| `AFFL` | `0x1018e880` + 28 | Affiliation | Clan Wolf (0) vs Jade Falcon (1) mission faction |
| `ORDR` | `0x1018e898` | Mission orders | Shell data: `FUN_1003bb70` never tests it |
| `MUSI` | `0x1018e880` + 48 | Music track | CD-DA audio track assignment |

---

## Animation subsystem (`ANIM` and `ANM2`)

### `.3DI` Skeletal joint animation files (`ANIM` category)

The `ANIM` category in `MW2.PRJ` contains 38 `.3DI` resources, providing skeletal animations for all 16 Clan
battlemechs, aerospace fighters, helicopters, elementals, hovercraft and tracked vehicles.

File structure:
- **Header** (8 bytes):
  - `int32 num_tracks`: Number of animated joint tracks (e.g. 10 for `TIMBANIM.3DI`).
  - `int32 num_frames`: Number of keyframes in the animation cycle (e.g. 32 frames for standard walk cycle).
- **Tracks** (`num_tracks` sequential records):
  - `int32 joint_id`: Target joint index in the mech hierarchy (0..31, matching `OBJ` hierarchy).
  - `int32 track_type`: Channel type:
    - `1`: Linear position offset (X/Y/Z translation). Stored as integer world coordinates.
    - `3`: Angular rotation (degrees). Stored as fixed-point 16.16 integers; `FUN_1003df20` converts each value to degrees via `val * (1.0 / 65536.0)`.
  - `int32 values[num_frames]`: Keyframe samples for this track.
- **Controller state block** (256 bytes):
  - Post-track joint state array pointing to runtime playback cursor, loop mode and blend weights.

### `ANM2` Animation sequence definitions

The `ANM2` chunk configures movement state mappings for a combat unit:
- Record count: `(chunk_size - 8) / 24` records.
- Each record (24 bytes):
  - `int32 sequence_id`: Movement state ID (0=Idle, 1=Walk, 2=Run, 3=Reverse, 4=Turn Left, 5=Turn Right, 6=Jump, 7=Fall, 8=Death).
  - `int32 flags`: Playback flags (looping, transition blending).
  - `char name[16]`: 16-byte null-terminated animation resource identifier.

---

## Cockpit and HUD subsystem

### Cockpit instrument panel layout (`CPIT` category, `CPTF` chunk)

Loaded by `FUN_1003e250`. Payload size is exactly 164 bytes (82 signed 16-bit integers):
- **5 Viewports** (40 bytes = 20 shorts):
  - 5 sets of `(x, y, width, height)` bounding rectangles:
    0. Forward cockpit viewport
    1. Left cockpit viewport
    2. Right cockpit viewport
    3. Rear cockpit viewport
    4. Overhead / sky viewport
- **15 MFD / Instrument Display Rectangles** (120 bytes = 60 shorts):
  - 15 sets of `(x, y, width, height)` in screen pixels:
    - `0`: Left Multi-Function Display (MFD)
    - `1`: Radar / 360-degree tactical compass map
    - `2`: Target MFD / wireframe inspection display
    - `3..7`: Left weapon cluster status indicators (5 weapon groups)
    - `8..12`: Right weapon cluster status indicators (5 weapon groups)
    - `13`: Throttle & Jump Jet thrust gauge
    - `14`: Internal Heat scale & Emergency shutdown warning gauge
- **Crosshair Center** (4 bytes = 2 shorts):
  - `int16 center_x, center_y`: HUD targeting reticle calibration point.

### Mech paperdoll damage diagram (`HUD` category, `HUDF` chunk)

Loaded by `FUN_1003e100`. All 20 `HUD` entries in `MW2.PRJ` have an identical 62-byte header and exactly
**292 bytes of payload** (73 32-bit integers):
- **5 Header coordinate pairs** (40 bytes = 10 ints):
  - Screen anchor points `(x, y)` for HUD sub-panels.
- **3 Scale parameters** (12 bytes = 3 ints):
  - HUD zoom, baseline resolution and aspect scaling.
- **15 BattleTech Mech Damage Zones** (240 bytes = 60 ints):
  - 15 sets of `(x, y, width, height)` expressed in normalized percentage coordinates (0..100):
    - `0`: Center Torso (Front)
    - `1`: Head / Cockpit
    - `2`: Center Torso (Rear)
    - `3`: Right Torso (Front)
    - `4`: Right Torso (Rear)
    - `5`: Left Torso (Front)
    - `6`: Left Torso (Rear)
    - `7`: Right Arm
    - `8`: Right Arm Weapon cluster
    - `9`: Left Arm
    - `10`: Left Arm Weapon cluster
    - `11`: Right Leg
    - `12`: Right Foot
    - `13`: Left Leg
    - `14`: Left Foot

### Mech geometry & physics parameters (`MGEO` category, `MGDF` chunk)

Loaded by `FUN_1003de10` (`0x1003de10`). Exactly 28 bytes (7 32-bit integers):
1. `ground_clearance`: Standing model origin above terrain (550 for Timber Wolf), confirmed by `FUN_10019460` and `FUN_100196a0`. The earlier `mass` name remains only as a compatibility alias.
2. Payload `+4`: Integer converted to float. Legacy `max_forward_speed` interpretation is unverified.
3. Payload `+8`: Integer converted to float. Legacy `max_reverse_speed` interpretation is unverified.
4. Payload `+12`: Integer converted to float. Legacy `turn_rate` interpretation is unverified.
5. Payload `+16`: Integer converted to float. Legacy `torso_twist_rate` interpretation is unverified.
6. `torso_twist_limit`: Maximum torso azimuth angle (`val * (1.0 / 65536.0)` = degrees; 5,898,240 = 90.0°).
7. `collision_radius`: Mech mover collision radius in world coordinate units (offset `+24` in payload, stored into mover `[esi + 0xe8]`). Used in obstacle collision `FUN_1000c5d0` (`0x1000c5d0`): `dist < obstacle.radius + mover.collision_radius`. E.g. Timber Wolf = 545, Dire Wolf = 650, Kit Fox = 450, Marauder / Warhawk = 700, Elemental = 170. (Preserved as `armor_points` for backward compatibility).

Movement speed is derived from `.MEK`, not those raw MGDF words. See
[physics-movement-observations.md](physics-movement-observations.md) for consumers,
equations, evidence IDs and the corrected field interpretations.

---

## AI task behavior and navigation

### Navigation points (`NAVP`)

Stored in mission BWD files. Up to 128 navpoints per mission:
- `int32 x, y, z`: World Cartesian coordinates.
- `int32 yaw`: Heading angle (fixed-point 16.16 divided by 65536 to degrees).
- `int16 type`: 0=Standard navpoint, 1=Objective waypoint, 2=Dustoff / Evacuation LZ.
- `int16 flags`: Active, reached, hidden.
- `uint16 radius`: Trigger radius (`radius * 100.0` world units).
- `char name[22]`: Navpoint identifier string (e.g. "NAV ALPHA", "NAV BETA", "DUSTOFF").

### Scene Tasks (`TSK` chunk)

Dispatched to 6 core behavior routines stored in `PTR_FUN_1018e928` (`0x1018e928`):
- **Task 0 (`0x1000ef60`)**: Continuous Euler rotation (`"<obj_id>;<rx>,<ry>,<rz>,<period_sec>"`).
- **Task 1 (`0x1000edc0`)**: Face colour cycling (`"<obj_id>;<n0>,<n1>,..."`): every period it rewrites the
  attribute word of each face of the object's mesh from the list, one face further along (running lights,
  Golden Spade's shield dome). See [ai-observations.md](ai-observations.md), section 2.2.
- **Task 2 (`0x1000f130`)**: Circular orbit / turret sweep (`"<obj_id>;<radius>,<period_sec>,<flag1>[,<flag2>]"`).
- **Task 3 (`0x1000e5b0`)**: Keyframe animation track playback (`"<obj_id>;<anim_id>,<flags>[,<track_idx>]"`).
- **Task 4 (`0x1000f370`)**: 3D Positional sound emitter (`"<obj_id>;<max_dist>,<sound_name>[,<loop_flag>]"`).
- **Task 5 (`0x1000f4f0` / `0x1000f863`)**: Spline path follower (`"<obj_id>;<loop_mode>,<rotate_mode>,<path_name>"`), driven by 28-byte `PTBL` control points (`x, y, z, rx, ry, rz, dur_ticks` at 181 ticks/sec). Linear position interpolation, Euler or `atan2(dx, dz)` heading yaw, and `oneshot`/`loop`/`repeat` looping.
