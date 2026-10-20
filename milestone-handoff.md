# Milestone 5/6 handoff — 2026-10-20

M5 and M6 are complete within their reconstruction scope. M6 now includes the
native world queue, mesh/mover LOD, runtime node order, BTHG/XPLO geometry in world
and MFD views, scripted camera impulses, all registered overlays, live menu/lance
callbacks, player wreck presentation and nonpowered NPC controller integration.
See [MILESTONES.md](MILESTONES.md) and
[M6 completion observations](docs/m6-completion-observations.md).

Clean normal and ASan/UBSan builds pass **71/71** tests with zero warnings. The
sanitizer suite runs outside the ptrace sandbox with leak checking enabled.
[evidence/validation-status.json](evidence/validation-status.json) pins logs and
exact source/build-input hashes. [M6 evidence](evidence/m6-completion-ledger.json)
pins the original artifacts, REA query IDs and ignored exports. Raw decompilation,
game assets and captures remain uncommitted.

ATI hardware is unavailable. Hardware pixel equivalence and synchronized original
combat comparison remain unverified, and are accepted validation limits rather
than open M5/M6 implementation items. The original AMY mission runs under Wine
using the replacement ATI provider (`AMY_SCN1 -s`), but its incomplete replacement
renderer cannot establish hardware parity. Capture commands and hashes remain in
[original-capture.md](docs/original-capture.md).

Main-view modes 6/10 retain their prior texture behavior at the user's request;
radar/map and auxiliary views use the recovered affine rules. Low-detail mode
explicitly turns perspective off. Cache eviction/detached-part registry fidelity
and conservative host sphere culling remain bounded implementation differences,
not hardware-validated behavior.

Next is M7: finish GAMEKEY/INPUT axis binding and audio acceptance. Existing native
voice/SFX/CD delivery is integrated; user-supplied CD WAVs are still required for
music playback. M8 owns mission flow, and M10 owns real DirectPlay replacement and
remote entity/effect delivery. Do not reopen M5/M6 solely because ATI hardware is
unavailable, and do not describe component tests as original-game equivalence.
