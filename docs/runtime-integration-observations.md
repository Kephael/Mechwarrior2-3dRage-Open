# Recovered camera, menu and sound integration

The stopped Claude worktrees were preserved as commits and merged into the
`milestone-5-6` integration branch after `2ec3bde`. All six workstreams are now in
one tree: NPC timing/wrecks, network game logic, radar draw order, camera/menu,
sound playback and original-game capture tooling.

`native_camera` reconstructs the cockpit/external/free-eye/ordnance/rising mode
handlers, angular/linear filters, tracking, zoom state and destruction override.
`native_menu` reconstructs overlay 4's main, abort, graphics, audio, combat and
flee pages, input consumption, page stack, pending/active overlay state and draw
geometry. Single-player menus pause physics; network menus keep it running.
Menu graphics choices currently wire sky/ground; audio sliders wire effects,
voice and CD volume. Other graphics choices retain values without changing the
host renderer. Other overlay descriptors and scripted camera keyframes remain
unimplemented; complete input-axis binding belongs to M7.

The merged integration connects network tracking to the camera, renders the
player in external views, uses the rendered camera for the audio listener, and
services camera/menu requests while physics is paused. The F10 ordnance adapter
tracks the latest allocation only when it is a live player shot, preserves its
identity when other vector entries expire, follows position and native velocity
bearing with zero pitch/roll, and restores the prior mode on expiry. Host handles
adapt the native fixed pool; native allocation-slot reuse is not reproduced by
this camera adapter.

`native_sound` reconstructs SFLX block decoding, rate expansion, channel allocation
and priority/instance limits, native tick delays, distance attenuation, stereo
pan, voice chaining and TSK:4 emitters. An SDL callback replaces WAIL sample
playback. Mission MUSI/MUS selects user-supplied CD track WAVs; playback restarts
finished tracks. The mixer and CD backend are host adapters, not a sample-exact
WAIL/MCI replay. The play loop loads all SNDS resources; no audio assets are
committed. Weapon catalog fire sounds, notifications, gait/footsteps, radar,
night vision and effect requests use this runtime.

Independent REA checks of the supplied DLL are pinned in the rendering ledger's
`m6_integration_queries`: `10031d60` attenuation, `100316e0` allocation/delay and
volume rounding, `1002cde0` camera dispatch and `100631d0` overlay traversal.
`10044130`/`100440e0` and `100427b0` establish ordnance selection, expiry and the
camera record; `1002d360` establishes mode restoration. Decompiled signatures with
unaffiliated registers are incomplete; source comments and regression tests do
not make them runtime evidence. Raw queries remain in ignored
`scratch/rea-m6-integration-session.json`.

The main view's previous perspective behavior for texture modes 6/10 was restored
as requested. The recovered affine behavior remains scoped to radar/map calls.
This preserves the requested scope and leaves the main view's known difference
from `FUN_1002bd20` explicit.

Validation adds focused sound tests (delayed samples, actual stereo PCM, voice
completion, disabled backend, pan/attenuation and CD lifecycle), camera/menu tests
(mode transitions, ordnance expiry, filters, submenu navigation and network pause
gate), and headless rendered external/menu frames. Default and ASan/UBSan results,
logs and exact source hashes are recorded in `evidence/validation-status.json`.
Original runtime capture status is separate in [original capture](original-capture.md).
