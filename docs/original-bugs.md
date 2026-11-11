# Suspected bugs in the original game

The port reproduces the shipped behaviour, including what look like mistakes in the original
code. This file collects those cases in one place, so a future "fixed" mode, or anyone
comparing against the real game, can find them. The observation docs and code comments named
below describe each one; this list doesn't change any behaviour.

Confidence:
- **Confirmed:** read directly from the assembly; the effect follows mechanically.
- **Likely:** the code is clear, but whether it shows up in play depends on data or timing
  that hasn't been measured.
- **Suspected:** the reading is plausible, but the call sites or data haven't all been checked.

## Gameplay

| Area | Original | What happens | Shows up in shipped data? | Confidence | Port |
| --- | --- | --- | --- | --- | --- |
| Turret aim | `0x10021e2d` in the turret controller (`0x10021d20`) | With a twist limit under 360°, the controller only clamps the previous twist target to ±limit. It never reads the AI's pan (control +4), which only the ≥360° branch copies. Such a turret keeps its twist at 0 and can't turn toward a target. | Yes: TURRETI (twist limit 270, FUCHJFT1 / FUCHSCN1) aims straight ahead only. Every other shipped turret has 361. DOORA has 50 but is not a turret. | Confirmed | `Simulation::turret_controls` |
| Turret heat shutdown | Turret power switch (`0x10021f38`), case 3 | Power state 3 (heat shutdown, set by `FUN_10016360`) goes straight back to 0 on the next frame, then through the timed start-up. The mech controller waits for the heat to fall first. An overheated turret just restarts after about 6 to 8 s. | Turrets that overheat | Likely (it might be intended) | `advance_npc_combat` |
| Door arrival | `0x10022336` in `FUN_100221f0` | Once a door is within one step (`elapsed * speed * 0.009479`) of its navpoint, its ramp target becomes `step * direction`. That is a short vector near the world origin, not the door's position plus the step, so the door would lurch toward (0, 0, 0). | No: the door's order (type 0x100) completes before the door gets that close. DOR00CYN's step is 2 units a tick. | Confirmed (the code); never seen in play | `Simulation::door_controls` |
| Ammo critical boundary | Critical dispatcher in `FUN_100175d0` | Heat selects ammo IDs from 10001, but the dispatcher needs `id / 100 > 100`. IDs 10001 to 10099 lose a critical slot without exploding. | LRM20 bins | Confirmed | `docs/physics-damage-runtime-observations.md` |
| Empty-bin handoff | `FUN_10041510` | A shot from an already empty bin takes a round off the weapon's total and moves the bin cursor on, without taking a round from the next bin. Per-bin and total counts drift apart. | Any multi-bin weapon | Confirmed | `native_consume_weapon_round` |
| Last round | `FUN_10041510` dispatcher | The last round still fires a projectile, but the dispatcher returns 0, so its caller skips that shot's heat and sound, ends the burst and clears the trigger latch. The emptied record gets `+0x08 = -1`, the destroyed-component value, so cycling skips it and the instrument draws it destroyed. | Any weapon running dry | Confirmed | `docs/combat-fidelity-observations.md` |
| Detached-part walk | `FUN_10015940` | It recurses into a node's first child **and its next sibling** (`+4`, `+8`), so detaching a node also detaches its later siblings. `FUN_1000fcb0` puts each loaded chunk at the head of its parent's list, so when a rubble's flag-0x8000 piece flies apart (`FUN_100254e0`), every child of that rubble loaded before it and still attached flies too. | Yes, rarely: 2 of the 1,923 rubble objects have children other than flag-0x8000 pieces | Confirmed | `Simulation::ground_target_destroyed` (the attached siblings follow the piece) |
| Rubble record read | `FUN_10025460` | It tests the rubble chunk's object record (`+0x18`) for flag 0x8000, but a rubble chunk never gets a record, so it reads `DAT_10113f40 + (-1) * 0x40 + 1` = 0x10113f01. That is a byte of mover pointer 44 in `DAT_10113e50`. | No: the largest mission has 22 movers, so that pointer stays 0 and the test fails. The real break-up happens in `FUN_100254e0`. | Confirmed | not reproduced (the result is always "no") |
| Lance activation without an order | `FUN_100149b0` | With no current order (`-1`) the aggression byte is read from `order * 0x13f + 0xb7`, i.e. from the bytes before the team's order table. | Every team at mission start until the first order evaluation | High (decompile) | `native_ai_activate_team` uses 0 |
| Dead condition entry | `FUN_10012280` | Condition types below 8 dispatch through `0x1017fff0`, whose entry 0 is null; a rule with condition type 0 would call it. | No shipped AIT rule has type 0 before its terminator | High (bytes) | Type 0 is treated as no condition |

## Messages, menus and shell

| Area | Original | What happens | Confidence | Port |
| --- | --- | --- | --- | --- |
| Message deadline | `0x100301da` / `0x100301dc` in `FUN_100301c0` | The text-only queue deadline test is inverted (`JGE` skips retirement). An entry is retired *before* its deadline and an overdue one stays. | Confirmed | `NativeMessageQueue::update` |
| Message pool | `FUN_1002ff40` | One of the eight 83-byte pool records is reserved before the duplicate check, and the rejection paths never release it. Each rejected duplicate permanently uses up a slot. | Confirmed | `NativeMessageQueue` (`occupied_`) |
| Menu label | Systems overlay item at `0x10198fb0` | "Image Emhancement" is misspelt in the shipped data. | Confirmed | `native_menu_data.inc` |
| Formation names | `FUN_10005ac1` (MW2SHELL) | The star's formation index is used unchecked against the six-name table at `0x100797fc`. An index above 5 reads past it. The shell's own UI only stores 0 to 5. | Confirmed (the code); unreachable through the UI | `append_shell_formations` appends nothing |
| Command line tail | `FUN_10021782` (MW2SHELL) | The command line is `strcpy`'d into the 0x100-byte field, and the old bytes after the terminator stay in mw2prm.cfg. | Confirmed; harmless | `set_shell_command_line` |

## Audio

| Area | Original | What happens | Shows up in shipped data? | Confidence | Port |
| --- | --- | --- | --- | --- | --- |
| Stolen-before-start instance leak | `FUN_10030df0`, the EOS callback at `0x10031210` | A sound's instance count (`DAT_1008e054 + id * 8 + 2`) rises when a channel is allocated and falls only in the end-of-sample callback. When a later request takes the channel as its victim before `FUN_10031500` has started the sample, `AIL_end_sample` stops an unstarted sample with no callback, so the count never falls. A sound with an instance limit of 1 is then refused for the rest of the mission. | Yes: TORSLOOP (priority 0, the first victim of any request). Burning Chrome's original run o15 started it 97 times until a NONFOOT took its channel at tick 43243, then never again; on Silver Staff the port loses it after three starts, one original run after 26 and another never. | Confirmed (log and code) | `NativeSoundRuntime::end_sample` (no callback before the start) |

## Network

| Area | Original | What happens | Confidence | Port |
| --- | --- | --- | --- | --- |
| `SN` packet | `FUN_10034210` | Bits are stored a byte at a time only after 8 have accumulated, so the last 6 objects (0xf8 to 0xfd) never leave the sender, and byte 0x26 stays zero. | Confirmed | `docs/network-observations.md` |

## Rendering and internal sorting

| Area | Original | What happens | Confidence | Port |
| --- | --- | --- | --- | --- |
| Draw queue sort | Quicksort in the HUD / draw queue | When every key is above the pivot, the scan reads past `r`. The `j <= r < i` test then ends the pass whatever it read, so the result is right, but the read is out of bounds. | Confirmed | `queue_sort` in `native_hud.cpp` (bounded) |
| Image dump header | `FUN_1003e680` (DUMP_GIF, CTRL+P) | The file's first two 16-bit words are written from locals the routine never sets, so they hold whatever was on the stack. The bar's text is the fixed "Image saved - MW2000?.888" whatever the file's number, and the numbering restarts at 0 in every run, so earlier dumps are overwritten. | Confirmed | The port writes the frame's width and height in the two words; the text and the numbering are the original's |
| Sky scroll per frame | `FUN_10027760` | The sky moves `tile_sky` × `anim_rate` (SKYGND.PAR) every frame, not per tick, so its speed follows the frame rate: at 71 and 74 frames a second Blade Splint's aurora is a third of a texture apart after 145 s. | Confirmed | Same: the port scrolls per drawn frame |
| Loading screen palette | `FUN_10007d10` | The display palette is only the launch picture's colours, set into a zeroed buffer. The animation (LAUNCH6) uses indices the default SUPANM6 palette leaves black, so its text shows only as faint dots on that picture. Briefing pictures carry the colours. | Likely (an asset mismatch rather than code) | `render_launch_screen` |

## Dead or unreachable features

These aren't bugs, but they ship in the binary and do nothing:

- **Brightness slider:** its menu record "Unused" at `0x10199780` is referenced by no menu
  item.
- **Gamma curve** (`FUN_10007c20`): it only reaches the 8-bit display drivers' palette, and
  the ATI edition runs in 16-bit.
- **MIDI engine:** the channel `DAT_10183a80` is never allocated. Mission MIDI music is cleared
  by `FUN_10030a20`, and `FUN_10032180` silences an absent channel.
- **Weapon row colour** (`FUN_1001eaf0`): a ready weapon (state 1) in a group other than
  0..2 takes an uninitialised stack word as its colour. The port draws group 0's 0x0e.
- **Target report voice** (`FUN_10021110`): `DAT_101813d0` would voice the target's alliance
  (messages 0xe/0xf/0x10) but nothing ever sets it.
- **FPRJ table** (`0x10179210`): never read.
- **Class-0xa0 render pass:** no shipped objects use it.
