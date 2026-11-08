# Network play (game side)

Target: caller-owned ATI `MW2.DLL`, SHA-256
`c0509cefd31887301bd86ef8cca748211af224d9cce1a40cf87d2da6e942a739`.
These are static REA/Ghidra 12.1.2 observations plus `/tmp/mw2.asm` reads. Query IDs
are in [network-ledger.json](../evidence/network-ledger.json). No original network
session was captured, so nothing here is checked against a running game.

The port is in `include/mech2/native_net.hpp` and `src/native_net.cpp`, plus
`Simulation::set_network`, `native_frame` and `respawn_player`. The viewer drives it
with `mech2 play ... --network-loopback`.

## Binary boundaries

- `MW2.DLL` imports only `DPLAY.DLL` ordinals 1 and 2, which `FUN_10034640` calls:
  - Ordinal 2 is called as `(callback FUN_10034530, 0)`. That callback picks the provider named
    "WinSock IPX Connection For DirectPlay" (`0x10184430`).
  - Ordinal 1 is called as `(provider GUID, &DAT_10184338, 0)`.
  - These are `DirectPlayEnumerate` and `DirectPlayCreate`. The names are inferred from
    the call shapes and the log strings ("DirectPlayCreate() failed").
- `MW2.DLL` never calls `NETLAYER.DLL` or `NETMECHW.DLL`:
  - `NETLAYER.DLL` exports `NumNetworkTransportLayers` (ordinal 2) and imports only
    KERNEL32 and ADVAPI32.
  - `NETMECHW.DLL` exports `Launcher` and `_DllMain@12`, and imports DPLAY, USER32, GDI32
    and COMCTL32. It is the lobby that builds the session.
  - These DLLs were read with `objdump -p` only. Their internals are not reversed.
- SimMain's 4th argument (`[ebp+0x14]`) is the session record:
  - `+0`: the `IDirectPlay*`.
  - `+4`: own DPID. `0x1000928a`: `DAT_10184320` = 1 when it is 1, else 2.
  - `+0x10`: pointer to the DPID per mech slot (`FUN_10032480` maps DPID to slot).
  - `+0x24`: the mission name (`strncpy` 0x40).
- With a session record, `FUN_10034640` takes the external path: `DAT_101842e8` = 1, the
  DPID is copied, `DAT_1018431c` = 1, then `FUN_10034b40`.
- Without one, it runs its own DirectPlay `Open` (+0x50) and `CreatePlayer` (+0x14):
  - Session GUID `0x10184328` = `5a237e00-ea03-11ce-97dc-0020af24c64a`.
  - Player names "Master Mech Player" / "Slave Mech2 Player".
  - SimMain only reaches `FUN_10032500` with `DAT_101842dc` set, so this path needs a
    non-null record. It is therefore unreachable from SimMain (inferred).
- The vtable slots match the DirectX 2 `IDirectPlay` layout:
  - `+0x14` CreatePlayer, `+0x20` DestroyPlayer, `+0x34` EnumPlayers, `+0x50` Open,
    `+0x54` Receive, `+0x5c` Send.
- Send flags:
  - `FUN_10039180` (one player) always passes 4.
  - `FUN_100390b0` (broadcast to DPID 0) passes 4 unless the previous broadcast failed
    (`DAT_10072410` set to 5, .bss initial 0), then 1.
  - These are the SDK `DPSEND_TRYONCE` and `DPSEND_GUARANTEE` values. Their names come
    from the header, not the binary.
  - On `DPERR_BUSY` (0x8877010e) or another error it sleeps 0/100/200 ms by retry count.
- `FUN_100391a0` receives into `DAT_1008dff0` (0x100 bytes), with flags 1 and
  `DPERR_NOMESSAGES` (0x887700be) as the empty result.

## Election and start (`FUN_10034b40`, `FUN_10034150`, SimMain)

- `FUN_10034b40` ("ElectMaster") enumerates players. `FUN_10034470` counts them in
  `DAT_1008df70` and keeps the lowest DPID in `DAT_10184340`.
  - One player: `DAT_1018431c` = 2, `DAT_10184320` = 0, and `DAT_1017f118 |= 1`.
  - Own DPID lowest: master (`DAT_10184320` = 1).
  - Otherwise: slave (2, `DAT_1017efa0` = 2).
- Every sync tick before the start, a slave broadcasts "GO" and the master marks itself
  ready (`DAT_1008dff8`).
- A "GO" received by the master marks the sender ready. Once slots `0..DAT_1008df70-1`
  are all ready, `FUN_10034100` broadcasts "GO" and sets `DAT_1017f118 |= 1` and
  `DAT_10184300`. A slave starts on "GO" from the master's slot.
- SimMain's start gate:
  - `0x10009758`: `DAT_1017f118 |= 2` without `DAT_1017d2ec`.
  - `0x10009a4d`: `|= 6` after every pass.
  - Pass top (`0x1000979f`): at exactly 7, bit 31 is set, `FUN_10030a20` runs and
    `DAT_1018484c` = 0.
  - Otherwise, networked with bit 31 clear: the first pass arms `DAT_1017f0ac` = clock + 0xb5,
    and later passes past it set `DAT_1018484c` = 3 ("Waiting for remote players...").
  - Port: `native_net_pass_begin`/`native_net_pass_end`.
- `DAT_1017f11b & 0x80` (bit 31) also gates `FUN_10024be0`, `FUN_10030c20` and
  `FUN_100301c0` in the loop. The port does not gate the simulation on it.

## Per frame (`FUN_10032700`)

It runs while `DAT_1018431c` = 1 and no exit is requested.

- **Receive.** For each packet from a slot other than the player's whose mech is present:
  - Its `DAT_1008dfd0` is set to the clock.
  - A slot hidden for silence (`+0x14 & 0x4000`) is restored: flags `&= 0xb7ff`, then
    ElectMaster.
  - The two-letter tag is compared with `__strcmpi`.
- **Silence.** Every `DAT_101842d8` ticks, a present slot not heard for more than 0x38e
  ticks gets `+0x14 |= 0x4800`, then ElectMaster.
  - `DAT_101842d8` is 0x24 in .data. The 0x2d store at `0x100349de` is reachable only
    through `0x10034700`, which follows an unconditional jump.
- **Send.** Before the start, a slave sends "GO" and the master marks itself ready.
  After the start it sends:
  - "DA";
  - "WE" if a weapon fired;
  - "SN" on odd values of the incremented `DAT_101842f0`.
- **Slave clock.** A slave adopts `DAT_1017ef94` from the master's "DA". Without a master
  packet that frame, it advances by `FUN_10008a40` (the caller owns that clock in the port).

## Packets

| Tag | Sender | Size | Payload | Receiver |
| --- | --- | --- | --- | --- |
| `DA` | `FUN_10032c00`, broadcast | 0x85 | see below | `FUN_10033330` |
| `WE` | `FUN_10033ce0`, broadcast | 5 | +2 slot, +3 u16 weapons fired (`DAT_1008d4b0[0..9]`) | `FUN_10033db0`: `DAT_1008d480`, `FUN_10041bf0` (`fire_remote_weapons`) |
| `CO` | `FUN_10033e50`, one slot (from `0x10019f3d`, `0x1001a09c`) | 0x1a | six 16.16: contact normal `DAT_1017f7a0..a8`, the sender's velocity +0x100..+0x108 | `FUN_10033f60`: sound 0xf0, `FUN_1000c8d0` (`apply_remote_collision`) |
| `GO` | `FUN_10034100`, broadcast | 2 | none | `FUN_10034150` |
| `SN` | `FUN_10034210`, broadcast | 0x27 | +2 u32 sequence, +6 object bits | `FUN_100342d0`: `FUN_100441c0` per newly set bit |
| `SU` | `FUN_100343a0` (mission success, once) | 2 | none | `FUN_100343f0`: "'%s' successful.", `DAT_10177f52` = sender |
| `SS` | `FUN_10034a00` (shutdown) | 2 | none | `FUN_10032700`: `FUN_10016690(-2)` unless `DAT_10184848`, ElectMaster, "'%s' exited the game." |
| `CH` | `FUN_100330e0` | len + 3 | text and NUL, len < 0x50 | `FUN_100332a0`: byte +0x52 cleared, "%s: %s" (0x43e, 0x32), sound 0xdc |

**`DA` layout.** All values are little endian. 16.16 values are `ftol(x * 65536)` and
are read back `* 1.5258789e-05`.
- `+2` u8: slot (mech `+4`).
- `+3` i16: target (`+0xdc`).
- `+5` i16: last attacker (`+0x114`).
- `+7` u16 flags:
  - `& 0xf`: power state (mover `[0x28]`).
  - `0x10`: reverse (control `+0x2f`).
  - `0x20..0x200`: control bytes `+0x1d..+0x21`, sent only with jump fuel and power state 2.
  - `0x400`: the target is a GT object with `+0 & 0x20` and the sender's team bit at
    `+2`. The receiver sets both.
  - `0x800`: mover `+0x10c & 0x80`.
- `+9`, `+0xd`, `+0x11`: rear armor of zones 3, 2, 1.
- `+0x15 + 4i`: zone i front armor; `+0x35 + 4i`: zone i internal.
- `+0x55`: `DAT_1017ef94`. It is applied only when newer than `DAT_1008df80[slot]`.
- `+0x59`: position, integer world units.
- `+0x65`: orientation (`+0x5c..+0x64`).
- `+0x71..+0x81`: mover `[0xa]/[0xb]`, `[0x12]/[0x13]`, `[0xe]`, `[2]`, `[6]`.

The receiver also redraws zone damage (`FUN_10010460`) and destroys zones
(`FUN_10016a50`).

## Remote movers (`FUN_10033330`, `FUN_10033db0`, `FUN_10033f60`)

The slot indexes the object table (`DAT_10113e50[slot]`), so in a network mission the
GPS unit for slot n is that player's 'Mech. The port spawns every GPS unit with AI 0 after
the player's as a remote mover. It is a unit with `remote_slot` set, with no AI and no
prototype controller.

- **Applying "DA" (`FUN_10033330`).**
  - Only a record newer than `DAT_1008df80[slot]` is applied.
  - It sets the target (`+0xdc`) and the attacker (`+0x114`), and object `+0x14 |= 1`.
  - Flag 0x400 with a GT target sets the object's `+0 & 0x20` and the sender's team bit.
  - It places position `+0x50..+0x58` and angles `+0x5c..+0x64` (`FUN_1000fec0`,
    `FUN_1000ffe0`).
  - It copies the mover values. These are the response ramps' targets and currents:
    speed `[0xa]/[0xb]` (+0x28/+0x2c, world units a tick), throttle `[0x12]/[0x13]`,
    leg-yaw target `[0xe]` (+0x38), torso azimuth `[2]` (+0x08) and elevation `[6]`
    (+0x18) targets.
  - It sets the power state, the 0x800 lock flag (`+0x10c & 0x80`), and control bytes
    `+0x2f` (reverse) and `+0x1d..+0x21` (jets).
  - Per zone, it writes armor and structure and the damage level `FUN_10010460`:
    15 - ftol(3 x (armor / DAT_10180344 + structure) / capacity nibble), the larger of
    rear and front. `FUN_10016a50` destroys a zone whose structure is below 1e-7 unless
    it is already destroyed (0x2000).
  - Power state 4 or 5 destroys the mover once (`FUN_10016690`). Another state on a
    destroyed slot regenerates it (`FUN_100238a0(slot, 0)`). That clears the ramps and
    controls, reloads records and model and targets 0x1000.
  - Port: `Simulation::apply_remote_state`, `respawn_remote`. The kill credit and notices
    stay with `NativeNetGame::receive_state`.
- **Between records** `FUN_100196a0` skips the whole physics of a mover with object
  `+0x14 & 1` (0x100196fa). It only refreshes the heading sine and cosine (`+0xbc/+0xb8`),
  so a remote 'Mech stands where the last "DA" put it. It still collides with the other
  movers. Port: `advance_native_npc_physics` skips it; its gait follows the throttle.
- **"WE" (`FUN_10033db0` -> `FUN_10041bf0`).** Each named record not destroyed starts
  its volley (`+8 = 2`, `+0x10 = 0`, `+0x24` the catalog's count), whatever its cycle,
  with the lock target when guided and `+0x10c & 0x80`.
  - The sender marks a record at its volley's first round (+0x24 equal to the count,
    0x100412ae). It uses the record's original index `+0x5c` (0x10041357, set before
    the cockpit reorder at 0x1001dfaf), so both ends index the MEK order.
  - Port: `fire_remote_weapons`, `take_fired_weapons`.
- **"CO" (`FUN_10033e50` / `FUN_10033f60`).**
  - A player in a network game touching a mover off a steep normal
    (normal.y <= 0.866, 0x10019eea) sends the contact normal (`DAT_1017f7a0..a8`, set by
    `FUN_1000c190`, default (0, 0, 1)) and its own velocity `+0x100..+0x108`. It plays
    0xf0 at ftol(min(|v|, 23.02) x 0.2046) and takes no damage there.
  - The receiver stores the normal and the sender's velocity, then plays 0xf0 at
    ftol(min(|v|, 23.02) x 200 / 150 / 6.516) (pan 0x40, priority 0x32).
  - Finally it runs `FUN_1000c8d0(player, sender)`.
  - Port: `take_collision_packets`, `apply_remote_collision`.
- **Sender fields.** `network_state` now fills the five mover values and the jet bits,
  sent only with fuel in power state 2. It reports power state 7 during a self-destruct.
- **Lock flag not sent.** The port has no player lock flag, so 0x800 is never set.
- **No real game to drive it yet.** A network mission's star with one AI-0 GPS unit per
  human comes from the shell's network lobby, which is not ported. `--network-loopback`
  on a single-player world has no slot-1 GPS unit, so it applies nothing. The archive
  test makes AMY_SCN1's second GPS unit human (`native_ai_test`).

**Death and resurrection from `DA`.**
- Power state 4 or 5 on a slot not yet marked destroyed (`DAT_1008dfa0`):
  - credits `FUN_10016690(attacker)`;
  - shows "'%s' destroyed." (attacker out of 0..7, or the victim itself) or
    "'%s' destroyed by '%s'." (victim, attacker) for 0x712 ticks at priority 0x50.
- Any other power state on a destroyed slot runs `FUN_100238a0(slot, 0)` and shows
  "'%s' resurrected.".

**`SN` quirk.** `FUN_10034210` stores a byte only after 8 bits, so the last 6 objects
(0xf8..0xfd) never leave the sender. Byte 0x26 stays at its zero fill.

## Message editor (`FUN_10035ed0`)

The editor runs while `DAT_10180388` is nonzero, called from `FUN_100360a0` before the
command lookup.
- The send target starts as `(DAT_10180388 == DAT_1017f0a8) - 1 & DAT_10180388`, so the
  player's own slot number becomes slot 0.
- ALT (0x400) is not consumed.
- BSP decrements the cursor `DAT_10184844` (not below 0) and writes NUL there.
- Esc closes the prompt and clears the 40-byte `DAT_10117ec0`.
- Enter closes the prompt (0x42's -1 becomes target -1). It then falls through to the
  cursor test, so with 0x28 characters typed it returns 1 without sending and keeps the
  buffer.
- At the cursor limit (> 0x27) every key is consumed.
- CTRL (0x100) acts only in the -1 prompt: 'e' targets -3, 'f' targets -2, and both send.
  Other CTRL keys return 0.
- SHIFT (0x200) applies `FUN_100670e0` (C-locale `toupper`) and then `FUN_10035e40`:
  - `,-./0123456789:;` become `<_>?)!@#$%^&*(::`;
  - `[\]` become `{|}`;
  - `'` becomes `"` and `` ` `` becomes `~`;
  - `=` is unchanged.
- With the prompt closed, the text goes to `FUN_100330e0` and is echoed as "%s: %s"
  (player name, text) through `FUN_10002c00(1, 0x2d4, 0x32)`.
- Characters 0x20..0x7e append. Others return 0.

`FUN_100330e0` targets:
- -3: every present slot with alliance 1.
- -2: alliance 0, excluding the player.
- -1: broadcast.
- n: that slot's DPID.

## Death, regeneration and tracking (`FUN_100360a0`)

The flow is ported in `native_net_frame`, which returns requests the caller applies.
- **Death.** On `DAT_101808e8` (with neither `DAT_1018481c` nor `DAT_10184834` set):
  - `DAT_10180388` = 0;
  - `FUN_1002d1c0(0, 1)`;
  - night vision off;
  - the `FUN_10030430(1)` voice at now + 0x108.
- **Single player** (`DAT_10184320` = 0): "Press CTRL-Q to exit..." (0x1536 ticks,
  priority 100), and the exit fires 0x71c ticks later.
- **Networked**: the deadline is 0x43e ticks. After it:
  - Config `+8` set: `DAT_1018484c` = 2. SPACEBAR (command 0x4f) then:
    - runs `FUN_100238a0(player, 0)` and `FUN_1002d070(0)`;
    - clears the flow state;
    - sets `DAT_101839d4` = 0 and `DAT_1008de32/35/48` = 1. The latter are the control
      record's `pilot_tilt_reset`, `pilot_pan_reset` and `zoom_factor_reset` bytes
      (INPUT.MAP table `0x1018a850`) and are applied to the bound record;
      `DAT_101839d4` remains unidentified.
  - Otherwise: `DAT_1018484c` = 1, `DAT_10182990` = 1, `DAT_1018481c` = -1 and
    "Press SPACEBAR to advance viewpoint, or CTRL-Q to exit." (0x58610 ticks).
    SPACEBAR then runs `FUN_1002d1c0(1, 0)`.
- With the exit prompt showing, MAIN_MENU (0x33) opens overlay 4 and EXIT_SIM (0x59)
  exits (`DAT_1017f098` = 1, `DAT_1017f09c` = 0x29a). Other commands are dropped.
- Without it, every command goes to `FUN_10036440`, and EXIT_SIM exits there too: its
  case byte (`0x10036e3c + 0x59`) is 0x3f, case `0x10036b43`, which sets `DAT_1017f098` = 1
  and adds 2 to `DAT_1017f09c`. `SimMain` loops while `DAT_1017f09c` < 3 and adds 1 on the
  first pass that ends with `DAT_1017f098` set, so CTRL-Q leaves a mission at any time after
  the current pass, as at the prompt (`ev_a9d16d684cff8099c0c4e689c509d5a18787e032b1750e563836e64d7f58eff2`,
  `ev_b0b973374586fac28190603aa8f75af1fa9918daa9ea3305d3eb08bef7aa3701`,
  `ev_cbabf2a9e17ae479c6bbd9b6db5a322e0edfcb6b64ea781b7178bd812bf260db`). The port missed
  this case until 2026-11-08 (`Simulation::dispatch_command`).
- `DAT_10184848` (mission over, `0x1000b32e`) and `DAT_10195ae0` (`0x100619cb`) take the
  CTRL-Q path at once.
- In single player the per-frame key also goes to the cheat matcher `FUN_10035940`,
  which is not ported.
- `FUN_10038850` hard-wires SPACE to command 0x4f (`DAT_1018c218`) and CTRL+q to 0x59.
  0x4f has no GAMEKEY.MAP name and is `CommandId::Spacebar`. The previous
  `InputMap` mapped SPACE to TARGET_AT_RETICLE, which was wrong.
- `FUN_1002d1c0` recurses while the candidate slot has `+0x15 & 0x48`, so it would never
  end if every slot were skipped. The port stops after one lap. Its
  `DAT_10182970 = -1` camera reset is not ported.

## Scoring (`FUN_10016690`, `FUN_1000a6a0`)

- **`FUN_10016690(killer, mover)`.**
  - It returns at once for a destroyed victim (`+0x14 & 6`) or an invulnerable player.
  - It increments `0x10177ed2[killer * 8 + victim]` when both indices are 0..7.
  - When the killer is the player:
    - a mech victim changes `DAT_1018034c` by -1 (the player) or +1;
    - it also counts mech kills by victim alliance (`0x10177e8b/87/89`) and other kinds
      (`0x10177ec8/c4/c6`).
  - The port is `native_net_credit`. The early returns are the caller's.
- **`FUN_1000a6a0`.** It runs only networked with config `+10` clear (free for all), and
  only when exactly one objective of the player's team is visible (`+0xae`) and secondary
  (`+0x3b` = 2).
  - Each slot scores the sum of its matrix row with the diagonal (suicides) negated.
  - `DAT_10177f52` takes the best score, and equal bests give -2.
  - Absent slots score 0, so they can lead. The port is `native_net_rank`.
- **Team play.** Config `+10` turns off the ranking. It also turns on CTRL-F/CTRL-E
  messages and suppresses the objectives "Primary:" relabel. No other team scoring was
  found.
- **`FUN_1000b500(slot)`.** On a networked respawn it resets the slot's team order table:
  records `+0x3a` = 3, `+0xa1`/`+0xa5` = -1, team `+0x38` = 0, `+0x08` = -1,
  `+0x04` = now / 0xb5. It is not ported.

## HUD text (`FUN_10002c00`, `FUN_10002cf0`)

- There are two slots at `0x1017d6f8` of 9 dwords: text, x, y, active, priority, font,
  shape, expiry and pane.
- A new text takes a free slot. Otherwise it takes the active slot with the lowest
  priority not above its own and below 0x29a, with ties going to the later expiry.
  Font is at least 1.
- `FUN_10002cf0` frees a slot at its expiry and otherwise draws font
  `DAT_101791e4 + font` over shape `+6`.
- `FUN_10002b20` (once per mission, `0x100024de`) lays the slots out. Each slot's surface
  starts as the full window (`.data` 0..0x10000 fractions, extent width-1 x height-1).
  `FUN_10006d30` sizes it about its centre to the bounds of shape `0x4f + DAT_101791e4`
  (`FUN_1005e297`, `FUN_10006c30`), then it is moved to x 0: slot 0 to the top edge, slot 1
  down by its top (the bottom edge). The text x is `0x28f`/65536 of the band width
  (`FUN_10006980`); y is `(band height + 1 - font height) / 2`
  (`ev_96adc47ac8efd99fb1977f55184c607e7e9c3480b9b1b802eca189a8c4dfa542`).
- `FUN_10002cf0` runs after the overlays (`FUN_100631d0`) on every SimMain pass
  (`0x100098e9`, `0x100099b6`). It draws the shape at the band origin, then the text in
  font `DAT_101791e4 + font` through the `0x10179520` map, whose glyph-14 color
  (`0x1017953c`) is whatever the last HUD or overlay text set that frame
  (`ev_bf47c984c0289aae0094a8b9641a0325937f5368ee5e47d06990efce1d330419`).
- The message queue's text-only start (`FUN_10030230`, `0x10030372`/`0x1003039e`) calls
  `FUN_10002c00(text, 0, 0x712, 0x32)`, so radio, order and mission reports share the slots
  with the CTRL-Q prompts and chat.
- `NativeHudText` ports the selection and expiry, `draw_native_hud_text` the drawing,
  and `Simulation` installs each shown queue message. The canvas starts each frame with
  color 14 (the identity map) and then keeps its last text color; a frame without other
  text therefore uses 14 rather than the previous frame's color.

## Port status and approximations

- Ported:
  - config (`FUN_1003e510`);
  - message editor and `CH`;
  - flow (`FUN_100360a0`), start gate, election, `FUN_10032700` dispatch and timers;
  - all packet layouts;
  - scoring and ranking.
- `NativeNetSession` stands in for `IDirectPlay` (Send, Receive, EnumPlayers, the slot
  table, own DPID). `NativeLoopbackNetwork` is the in-process transport. The DirectPlay
  (IPX/DPLAY) transport is milestone 10.
- `--network-loopback` runs the player as slot 0 (master) and a scripted remote as
  slot 1:
  - the remote stands still, sends GO/DA and replies "Roger." to chat;
  - remote mechs are not rendered;
  - incoming `DA` only updates the network table.
- Interactive keys: in network mode the viewer turns SDL keys into native key words and
  looks them up through GAMEKEY.MAP. Only the network commands (STARMATE_*,
  DISPLAY_OBJECTIVES, SPACEBAR, EXIT_SIM, MAIN_MENU) are routed through `FUN_100360a0`,
  because the remaining bindings are still the viewer's prototype keys (milestone 7).
- `Simulation::respawn_player` resets armor, ammunition (from the `init_mech` loadout),
  heat, power, controls and weapon state, and returns to the bound GPS start.
  `FUN_100238a0` rebuilds from `DAT_101814cc` and a new model from `DAT_101819f0`; that
  placement is not traced.
- `network_state()` fills slot, target, power state, reverse, armor, tick, position
  and heading/pitch. Attacker is -1; the jet bits, `0x400`/`0x800` and the five mover
  words are 0.
- Not ported:
  - remote weapon fire (`WE`), collision (`CO`) and object destruction (`SN`) effects;
  - zone damage application from `DA`;
  - the `SU` sender hook (`FUN_1000a780`);
  - `FUN_10035940` cheats;
  - the `FUN_10030430` voice.
