# Milestone 6 completion — 2026-10-20

M6's cockpit/rendering integration is complete within the reconstruction scope.
The original DLL and mission archive ground the implementation; portable and
asset-backed tests validate the port. ATI hardware pixel equivalence and a
synchronized original-game comparison are unverified. Hardware availability is
not a completion gate, following the user's stated constraint.

| Area | Original implementation | Port and validation |
| --- | --- | --- |
| Main scene queue | `10029cb0`, `10029da0`, `1002b370`, `10029c20` | Main and map use the same node words, polygon keys, unstable sort, whole-node expansion and capacity limits. The main view disables depth rejection for all materials. Tests distinguish painter order from a depth-buffer result. |
| Mesh LOD | `1002e820`, `10029b30`, `1003fce0` | Camera scale is horizontal focal / (max(detail,1) * 160). WTBO threshold names select one level: the last whose threshold times the scale is at most the depth (corrected 2026-10-25: a threshold is where its level starts, so `_1` is the full model up to the next threshold; the port had drawn one level coarser). Ordinary concatenated meshes remain together. Boundary tests cover scale and the zero-head sentinel. |
| Mover representations | `10026490`, `10025ef0`, `100260a0`, `10026160` | Five representation slots, per-part variant-0 fallback, truncated camera-scaled 3600/8500/22500 thresholds, cockpit variant 4, destroyed player/NPC 0/1, subtype-0x50 retention and subtype-0x70 hiding. Main selection persists; map selection uses a view copy. Tests cover boundaries, destruction/respawn cache invalidation and unchanged-list order. |
| Runtime list order | `1000e420`, `10026160` | GT unhide, mover replacement and projectile/effect allocation carry activation stamps. Existing active effects are not reinserted on every rendered frame. |
| Projectile/effect geometry | `10042310`, `100427b0`, `10043430`, `10043bc0` | BTHG/XPLO roots and children instantiate original meshes and transforms in the world queue and MFDs. No generic spark/projectile pixels substitute for those models. Slot eligibility matches emission. Child identities are isolated; expired slots disappear. Projectile model angles remain the spawn angles; tracked ordnance camera bearing is updated separately. |
| Camera scripts | `1002c910`, `1002ca40`, `1002ca70`, `1001c450`, `1001c3d0` | Ten keys, six filters, one-segment advancement per frame, native completion latch, moving subject offsets and cockpit re-entry reset. Player hit and pre-contact landing impulses feed the consumer; existing scripts suppress new impulses. |
| Overlays | SimMain `10009533..1000956a`, `100631d0`, `100633a0`, `101996e8` | All six registered descriptors (4,5,1,7,8,3), 29 pages, credits, navigation, flags, input capture and live systems toggles. Command pages reflect available lance members and native state labels. Tests cover descriptor/layout, page stack, controls and toggles. |
| Lance callbacks | `100146b0`, `10014820`, `10014720`, `10019030`, `10030640` | Formation slots resolve command recipients; attack/engage/join/defend/shutdown use native target sets, AIT eligibility, transition/stack flags and radio. FTBL changes replace offsets and angles. Tests cover absent points, invalid targets, per-point and all-point orders. |
| Graphics callbacks | `10062960`, `100629b0`, `10062a00`, `10062a30`, `10025ac0`, raw `1002a0c0` | Filtering, object/terrain texture masks, detail/perspective, object density and image enhancement reach rendering. Enhancement uses black faces and native category-colored outlines. The invented near-black-to-alloy color fallback is removed. Chunk permission applies to future flag-0x8000 GT descriptor activation with a free physical slot (`10015610`); it does not switch off unrelated XPLO effects or retroactively hide loaded objects. |
| Systems/abort | `100626a0..100628bb`, `10061930`, `100178f0` | HUD, light amplification, image enhancement and auto-eject reach engine state. Abort/eject perform native destruction bookkeeping before rising-view presentation. Auto-eject controls ammo-explosion ejection, not the separate fatal-cockpit/environment flag. |
| Nonpowered controllers | `1001a530`, `1001c1d0` | Player wreck explosion/smoke/deadline use the shared native helper; thermal synchronization preserves the shared deadline. NPC AI runs before neutralization outside phase 2, with startup, powered flags, arrival/self-destruction and wreck stop timing. Tests include zero-tick frames, the player's 1810-tick deadline and AMY shutdown/startup/wreck integration. |

The normal main view retains its prior texture projection for modes 6/10 at the
user's request. Low-detail explicitly disables perspective; radar/map and auxiliary
instrument views use their recovered affine rules. This exception is deliberate
and is not a claim of exact `1002bd20` parity in the main view.

Evidence is indexed in [m6-completion-ledger.json](../evidence/m6-completion-ledger.json).
It pins the original DLL/archive identities and ignored REA exports:

- `scratch/rea-m6-completion-session.json`: controller, representation, camera,
  menu callbacks, descriptors and original data records.
- `scratch/rea-m6-render-completion.json`: queue, bounds, WTBO LOD, material masks,
  activation and projectile spawn routines.
- `scratch/rea-npc-timing-wreck.json`: retained controller/destruction audit reused
  for `1001a530`; no duplicate analysis is required.

The ledger records observed static queries and their limitations. Static evidence
is not execution evidence. The test logs and exact build-input hashes are in
[evidence/validation-status.json](../evidence/validation-status.json). Both clean
normal and ASan/UBSan suites pass 71/71, with zero compiler warnings and leak
checking enabled for the sanitizer run outside the ptrace sandbox.

Remaining boundaries are explicit: host float/transforms and conservative sphere
side culling are not a bit-for-bit x87 replay; software sampling/SDL presentation
are not ATI hardware; the native graphics cache's eviction and detached-part
registry are not fully reproduced. These do not imply missing cockpit integration.
Full GAMEKEY/INPUT axis handling remains M7, mission flow M8, and real transport
plus remote entity/effect delivery M10. Original capture status is separate in
[original-capture.md](original-capture.md); the replacement ATI shim's frames do
not establish hardware pixel or combat equivalence.
