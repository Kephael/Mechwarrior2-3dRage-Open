# Milestone 5/6 integration handoff — 2026-10-19

All six Claude workstreams are merged after `2ec3bde`: NPC zero-tick timing and
wrecks, network loopback, radar ordering, camera/menu, sound playback and the
ATI capture shim. The stopped agents' changes were preserved in recovery commits
before merging; ignored scratch evidence was retained under `scratch/m6-recovery`.
No game assets or raw decompilation are committed.

The integration fixes single-player versus network menu pausing, connects
network tracking and ordnance views, renders the player in external views, uses
the actual camera listener, services camera/menu audio while paused and wires
audio volume controls. Main-view modes 6/10 keep their prior texture behavior;
the native correction remains scoped to the radar as requested.

The original mission now runs under Wine: `AMY_SCN1 -s`, with the replacement
ATI DLL. Seven frames and a fresh draw log are retained with hashes. This changes
the earlier missing-library blocker; it does not establish hardware pixel parity
or synchronized mission/combat equivalence. See
[original capture](docs/original-capture.md) for commands, evidence and limitations.

Validation: clean normal and ASan/UBSan builds both pass **71/71** tests with zero
compiler warnings. Leak detection was explicitly enabled for the host sanitizer run.

See [runtime integration](docs/runtime-integration-observations.md) for implementation
scope and [validation status](evidence/validation-status.json) for current clean
normal and ASan/UBSan results and source hashes. Sanitizer tests run outside the
ptrace sandbox with leak checking enabled.

M5 reconstruction is complete in the milestone's declared scope; original combat
comparison remains outstanding. M6 retains its matching mission-start layout exit
item. Remaining work includes the capture shim's rendering contracts and exact
start synchronization; unported overlay descriptors and scripted camera tracks;
menu graphics options beyond sky/ground; player case-4 presentation; network remote
render/effect delivery and real DirectPlay (M10); and full GAMEKEY/INPUT axes (M7).
Use MILESTONES.md as the checklist; passing synthetic or asset tests does not close
an original-runtime comparison.
