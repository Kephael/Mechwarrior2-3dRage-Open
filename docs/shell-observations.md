# MW2SHELL.DLL front end

The front end (`ShellMain`, `MW2SHELL.DLL`, sha256 `e2ef8627…`) draws its screens from
three sources:
- **Pictures, music and sounds:** MPack databases.
- **Animation:** Smacker videos (`SMK\*.SMK`, see
  [HUD observations](hud2d-observations.md#shell-pictures-and-video-mw2shelldll)).
- **Sprites:** loose VFX shape tables (`LAUNCH\`, `SMK\`).

Career, debrief and hand-over files are in
[mission observations](mission-observations.md).

## MPack databases (`TMPackDataBase`)

`DATABASE.MW2`, `ARCHJF.MW2` and `ARCHWO.MW2` share a layout:
- a U32 count;
- count U32 offsets;
- entry n runs to the next offset (the last to the end of the file).

IDs are 1-based: `FUN_1001da87` looks up `id - 1` through `FUN_10024b20`.
- **Stored entries.** `FUN_1001dae2(id)` returns the bytes as stored.
- **Packed entries.** `FUN_1001dbd0(id)` reads a U32 unpacked size, then LZSS:
  - a zeroed 4 KB window (`0x1005f778`) written from position 0;
  - flag bytes read least significant bit first, where 1 is a literal byte;
  - a 0 bit is a little-endian word: absolute window position (low 12 bits) and length
    (high 4 bits + 3).

  The original copies a whole match even past the unpacked size; the port stops there.

`DATABASE.MW2` (105 entries):

| IDs | Contents |
| --- | --- |
| 1–5, 9–24 | Packed 640 x 480 8-bit PCX screens (with their own palettes). ID 1 is the main menu, 9 the trial launch screen, 11–24 clan-hall and briefing backgrounds |
| 6–8, 25 | Stored VFX shape tables (`ID 8` is loaded by `0x100028f4`) |
| 26–32 | Stored VFX fonts (`0x1001c46b..` load `0x19`..`0x20`) |
| 33 | A stored executable (`MZ`) |
| 34–73 | Packed XMIDI music (`FORM`/`XDIR`) |
| 74–105 | Stored WAVs. Sounds are loaded by immediate ID (`0x4a`..`0x52`, `0x64`..`0x69`); ID `0x68` is the main menu's (`FUN_10005190`) |

`ARCHJF.MW2` (87 entries) and `ARCHWO.MW2` (70) are the clans' Archive hypertext:
- stored records beginning `00 01`, a title ("Archive Holoprojector", "Clan History",
  "Glossary", …), then text with `\t`/`\c` escapes;
- plus stored VFX shape tables.

The record markup is not decoded yet.

**Port:**
- `mpack.{hpp,cpp}`: `MPackDatabase` (`raw`, `unpack`), `mpack_unpack` and `decode_pcx`.
- `mech2 mpack <file.MW2>` lists the entries; `mech2 mpack <file.MW2> <id> <out>`
  exports one, with PCX written as PPM.

## Main menu (`FUN_10005190`)

The main menu:
1. Selects a 100-unit palette fade (`FUN_10005a15(1, 0, 0, 0, 0x64)`).
2. Plays sound ID `0x68` (`FUN_1001dae2` into `FUN_10025299`).
3. Shows the screen (`FUN_1001edf6`).
4. Builds the hotspot object (`FUN_10003b60(…, table 0x10077eb8, 3)`).
5. Enters its loop (`FUN_1001d555(0x100052a5)`).

Hotspots are seven dwords: `{x1, y1, x2, y2, label x, label y, label*}`. A `~` label
prefix centres the text and `<` left-aligns it.

| Hotspot | Rectangle | Label at |
| --- | --- | --- |
| ~TRIALS OF GRIEVANCE | (219, 294)–(426, 419) | (320, 395) |
| ~WOLF CLAN HALL | (427, 245)–(634, 373) | (525, 374) |
| ~JADE FALCON CLAN HALL | (10, 197)–(200, 370) | (124, 374) |
| ~EXIT | (0, 450)–(639, 479) | (320, 455) |

The rectangles match `DATABASE.MW2` ID 1: the Jade Falcon emblem on the left, Wolf on
the right and the Trial mech in the centre.

**Building the hotspots (`FUN_10003b60`).**
- `FUN_10005190` passes a count of 3, so the EXIT record is never built.
- The text remap is the identity, except 0 is transparent (255) and 1 maps to palette 6.
- The font is `DAT_10087a20`, DATABASE ID `0x1c`. At start the shell loads fonts by ID:
  `0x1a` → `DAT_10087a18`, `0x1b` → `a1c`, `0x1c` → `a20`, `0x1e` → `a24`, `0x1f` → `a28`,
  `0x20` → `a30` (the debrief text). ID `0x19` builds the mouse object (`DAT_10087a0c`).

**Labels.**
- A label starting with `<` is drawn once, when the screen is built.
- Any other label is drawn by `FUN_100044b6` while the mouse is inside the rectangle and
  removed when it leaves.
- `FUN_10019156` places the text: a leading `~` centres it at `x - width / 2`, where the
  width is the sum of `VFX_character_width` (`FUN_1001753e`). `y` is the top.

**Input.**
- **Hit test (`FUN_10003f0a`).** The last enabled hotspot whose inclusive rectangle
  (`FUN_100046d1`) holds the mouse (`DAT_10087a0c + 0x2b/+0x2f`).
- **Click.** The mouse object's `+0x10` (`FUN_100011a4`).

**Actions (`FUN_100052a5`).** It runs on message `0x404` and also starts the `0x4a` sound
loop. A click on:
- Trials of Grievance posts `0x40d` with mode 2;
- Wolf Clan Hall posts `0x415` with mode 0;
- Jade Falcon Clan Hall posts `0x415` with mode 1.

The unreachable case 3 asks "Embrace cowardice? Yes/No" and posts `0x402`. Leaving frees
the screen and posts the message with `0x40e`.

**Clan identity.** Mode is the campaign index in `FUN_1000f159`. So campaign table 0
(`yellSCN1` … `irenSCN1`, which includes `amy_SCN1`) is **Wolf** and table 1 (`pinkSCN1` …
`marySCN1`) is **Jade Falcon**. The default career's clan split (slots 0–9 clan 0) and the
archive table's order (`ARCHWO` before `ARCHJF`) agree. The port has not traced the clan
hall that copies the mode into a new pilot's `+0x08`.

**Port.**
- `shell_ui.{hpp,cpp}`: `ShellCanvas`, `draw_shell_text`, `shell_hotspot_at` and
  `ShellMainMenu`.
- `mech2 shell <game directory>` opens the menu in a window and prints the clicked
  action. With `--mouse X,Y [--click] --screenshot out.ppm` it renders headless.
- The window uses the system cursor; the shell's own cursor (ID `0x19`) is not drawn.

## Screen messages (`ShellWindowProc`)

Screens move by posting `0x4xx` messages. The message window's handler switches on
`message - 0x406` through the table at `0x1001c1cc`; `0x402` is handled before the table.
`DAT_1005f76c` is the mode, `DAT_1005f770` a flag and `DAT_1005f768` the mission.

| Message | Handler | Does |
| --- | --- | --- |
| `0x406` | `0x1001be87` | `FUN_10007280(mode, mission)` |
| `0x407` | `0x1001bcab` | Flag clear: the clan registration video (`aworgstr` / `ajfrgstr`, `FUN_10007c68`), then `0x412`. Flag set: `FUN_10004730` |
| `0x409` | `0x1001bf21` | The mission return and debrief, `FUN_1000f159` |
| `0x40b` | `0x1001bdc7` | `FUN_10021f10` |
| `0x40d` | `0x1001bc85` | `FUN_10019d26(mission)`, Trials of Grievance |
| `0x40e` | `0x1001bc3a` | The main menu, `FUN_10005190` |
| `0x40f` | `0x1001be51` | `FUN_10015614` / `FUN_100065da` |
| `0x411` | `0x1001be06` | `FUN_10019d26` |
| `0x412` | `0x1001bd78` | `FUN_10017eb7(mode, &flag, &mission)` |
| `0x413` | `0x1001be6e` | `FUN_100065da` / `FUN_10007280` |
| `0x414` | `0x1001bde4` | `FUN_100218d0(mission)` |
| `0x415` | `0x1001bf3f` | The landing movie: `mwoland` for Wolf (mode 0), `mjfland` for Jade Falcon (1), each falling back to the other. Then `0x407` |
| `0x416` | `0x1001c004` | The ending movies (`mend`, `mend2`), then `0x407` |

**The tick (`ShellMain`, 0x1001c23d).** After startup ShellMain spins on
`PeekMessageA(PM_REMOVE)`; on each pass with the window active (`DAT_100896d8`) it runs
`FUN_10001335` (the mouse), `FUN_1001d5ae` (the current screen's procedure with message
0x404, then `FUN_1000832b`, the Smacker slots) and `FUN_1001e6a8` / `FUN_1001e9e8` (the
present). Nothing paces the loop:
- `FUN_1001e131` opens display driver 5 (`FUN_10026050(5, …)`, table 0x1008b2a0), the GDI
  driver: it presents with `BitBlt` from a DIB section (`FUN_1002a033` full screen,
  `FUN_1002a0b1` a dirty rectangle). The DirectDraw drivers 0–3 (0x1008a208…) that `Flip`
  with `DDFLIP_WAIT` are not the shell's.
- There is no timer, `Sleep` or vsync wait; Smacker slots keep their own frame rates.
So a "tick" is as long as one pass takes on the machine. Per-tick counters: the type-out
(one step per tick), the training idle countdown (20000 ticks). The port fixes a tick at
1 ms (`kShellTickMs`), an estimate: at that rate a briefing page types in a second or two
and training idles about 20 s between clips.

**Mouse (`FUN_10001335`).** Each tick: `GetCursorPos` → client coordinates (+0x2b/+0x2f)
when inside 640 × 480; `GetAsyncKeyState` for the three buttons (+0x33/+0x37/+0x3b);
+0x10/+0x14/+0x18 are the press edges (down now, up last tick). +0x1c, the double click
(`FUN_10001170`), is set when a left press comes within 200 ms (`timeGetTime`,
`diff <= 0xc8`) of the last recorded press; otherwise the press time is recorded
(+0x1f). Position plays no part, and a double click does not record its own time. The
port's runner does the same with the time its steps add up (`clock_ms_`), and the SDL
window clicks on the button press.

**Cursor.** The shell draws none: it shows and hides the window's class cursor, which
MECH2.EXE registers as `LoadCursorA(NULL, IDC_ARROW)` (0x40123f) — the system arrow.
- DATABASE ID 0x19 (a 423-byte VFX shape table) is loaded into the mouse object's +0
  (`FUN_10001000`), but nothing reads it back.
- `ShowCursor` loops to hidden or shown, with DAT_10087fb8 set while hidden:
  - ShellMain: hidden at a fresh start (the intro movie), shown when its command line
    holds "sim" (0x10087fa8, the return from SimMain).
  - ShellWindowProc: shown for 0x40e (0x1001bc54), 0x407 with the flag set (0x1001bd29),
    0x412 (0x1001bd78) and WM_NCMOUSEMOVE (0x1001b747); hidden for 0x415 (0x1001bf3f),
    0x416 (0x1001c019) and on WM_MOUSEMOVE while `FUN_100088f7` (slot 0 active with
    flag 0x1000, a full-screen movie) holds (0x1001b77a).
- `FUN_100011f8`, a debug readout: while the right button is held it prints the mouse
  "(%d,%d)" (0x10076000) at (0x230, 0x14) in font +8. It runs when DAT_10087a48 is 0,
  which ShellMain sets only for an empty command line (its default is 1). MECH2.EXE never
  passes one (see Sound), so the readout is for running the DLL on its own; not ported.
- Port: `ShellRunner::cursor_shown()`; the SDL window shows or hides its system cursor
  to match (the window border's WM_NCMOUSEMOVE case does not arise).

**Keys (`FUN_10016bd9`, `FUN_10048371`).** WM_KEYDOWN / WM_SYSKEYDOWN go through the table
at 0x1008f970 (virtual key → shell code, else `MapVirtualKeyA`), with Ctrl 0x100, Alt
0x400 and Shift 0x200 added, into a 64-entry ring; `FUN_10016bd9` reads one into
`*DAT_10087a00` (Shift: the upper-case form). Codes: Backspace 8, Tab 9, Enter 0xd,
Escape 0x1b, Insert 0xc0, Delete 0xc1, Home 0xc2, End 0xc3, Page Up 0xc4, Page Down 0xc5,
Up 0xc6, Down 0xc7, Right 0xc8, Left 0xc9, F1–F12 0xb1–0xbc, letters lower case; the
keypad gives the navigation codes (7 Home, 9 Page Up, 3 Page Down, …).

**Movie screens (`FUN_10007c68`, through `FUN_10007d35`).**
- `FUN_10009178(slot 0, name, 0, 0, 0x1000, 0)` opens `smk\<name>.smk` in one of 32
  Smacker slots (`0x10079a90`, stride `0x4c`). Flag `0x1000` makes the slot own the
  screen palette.
- A file that cannot open posts the next message at once.
- Otherwise `FUN_10007b9e` runs each tick. It ends the movie when it is over, on a click
  (`DAT_10087a0c + 0x10`) or on a key (`FUN_10016bd9`), then posts the next message.

**Port.** `ShellRunner` (`shell_ui.{hpp,cpp}`) dispatches the ported messages, `0x40e`,
`0x415`, `0x407` (flag clear) and `0x416`, and plays movies through `ShellMovie`. Notes:
- Placement. `FUN_10007c68` opens the movie in slot 0 at (0, 0), flag 0x1000 (the 640 x 480
  registration videos). `FUN_10007d35` (mintro, the landings, the endings) also greys the
  menu (`FUN_1001cf90`) and sets movie mode (DAT_10087a54), which ShellMain's present
  turns into `FUN_1001e9e8`: with LittleMovies set (DAT_100896f8, the default) the screen
  is cleared to index 0 (`FUN_1001f990`) and `FUN_1002a240` BitBlts the 320 x 200 frame
  unscaled to (160, 140) (its height argument repeats the width, so 120 rows of the cleared
  surface follow); with it clear, a StretchBlt fills 640 x 480.
- Movie sound plays through SDL in the window.
- `mech2 shell <game directory>` runs it. A headless script of `--mouse X,Y`, `--click`,
  `--key` and `--wait MS` steps, with `--screenshot`, prints the message log.

## Registry (`0x412`, `FUN_10017eb7` / `FUN_10018197`)

The clan's Sibko roster. It opens after the registration video.

**Setup (`FUN_10017eb7`).**
- **Assets.** Background: DATABASE ID `0x11` (Wolf) or `0x18` (Jade Falcon), from
  `0x10078cc8[mode]`. Hotspots: 15 records at `0x10076550` / `0x10077290` (both clans are
  identical), from `0x10078cc0[mode]`.
- **Roster.** Rows 1–10 are the clan's `MW2REG.CFG` slots: Wolf 0–9, Jade Falcon 10–19.
- **Current pilot.** The first slot with `+0x04` (selected) set and `+0x00` (exists) equal
  to 1 becomes current (`DAT_10087c48`). Every other selection is cleared.
- **Names.** Font ID `0x1b`, no remap, at (42, `0x5c` + row × `0x23`) (`FUN_10017a10`).
- **Disabled buttons.** With no pilot, ACCEPT, DELETE, LAUNCH OLD MISSION and PILOT INFO
  (`0xb`–`0xe`) are disabled. Otherwise PILOT INFO is, and LAUNCH OLD MISSION too when
  `+0x0c` is 0. Disabling (`FUN_1000423d`) also removes a hotspot's static label.
- **Sound.** ID `0x51` loops.

| Hotspot | Rectangle | Does |
| --- | --- | --- |
| 0 NEW ALLEGIANCE | (466, 450)–(619, 474) | Back to `0x40e` |
| 1–10 rows | (32, 83 + …)–(297, …) | Live pilot: select it (`FUN_10017bee` clears the other nine `+0x04`); a double click (`FUN_10001170`) enters the hall. Empty slot: name entry |
| 11 ACCEPT | (294, 450)–(393, 474) | Flag = 1, `0x407` (the hall) |
| 12 DELETE MECHWARRIOR | (20, 450)–(221, 474) | After "Terminate MechWarrior? Yes/No", `FUN_10017b5a` |
| 13 LAUNCH OLD MISSION | (373, 403)–(562, 427) | Shows the mission list |
| 14 PILOT INFO | (418, 403)–(517, 427) | Back to the pilot panel |

**Name entry and new pilots.**
- Name entry is `FUN_10016ea1`: at most 14 characters, 300 pixels wide. The name is
  upper-cased (`FUN_10023796`).
- A non-empty name creates the pilot: exists and selected 1, campaign and rank 0, and
  honor `trunc(rand() / 32767.0 * 1000 + 1000)`. `rand` is the MSVC LCG
  (`FUN_1004a1a3`, seeded from the clock), and constants `0x100750b0`/`b8` are 32767 and
  1000. The shipped pilots' honors (1073–1901) fit the formula.

**Deletion (`FUN_10017b5a`).** It clears `+0x00` and `strcpy`'s an empty string over the
name. Only the first byte changes, which is why the shipped `MW2REG.CFG` holds
"\0EW GUY" and "\0REEBIRTHTOAD".

**Panels (`FUN_1000fe1d` over item tables of `0x2c` bytes).** Each item is `{x, y, w, h,
…, sprite, make, hit, arg}`. A y of `0x80000000 | rows << 4 | offset` means `rows` ×
the previous height + `offset` below the previous item. All text is centred on x 468.
- **Pilot info (`DAT_10086dd0`):**
  - the name at 92 (font `0x1b`);
  - "RANK" at 209 (font `0x1c`), with the rank name below;
  - "HONOR", with `+0x14` below;
  - "MISSION", with `0x10078bc0[mode][+0x0c].title` below, read unchecked.
- **Mission list (`DAT_10086f50`):**
  - the name, then "Select Mission" at 200;
  - 16 rows (x 418, width 100, font `0x1a`), each drawn only below the pilot's `+0x0c`;
  - a click on a row (`FUN_10013b5b`) sets the mission to that entry's world and posts
    `0x410` after `FUN_10019737(world, 1, 0)` and `FUN_10005687(0, 0, name)`, which set
    up the star.

**Leaving.** Any exit writes `MW2REG.CFG` (`FUN_100201cc`) and posts the message with
`0x412`.

## Launch (`0x410`, `0x1001bea6`)

With a mission ready (`DAT_10087a48`), `0x410` calls `FUN_10021782(resume, mode, flag,
mission)` and exits ShellMain with `0x401`. The resume message is the wParam, with `0x406`
becoming `0x409`. MECH2.EXE then runs SimMain. Back in the shell, `FUN_10021640` posts
`0x410` again with the stored message, and without a mission ready that re-posts it.

So a mission replayed from the registry (wParam `0x412`) returns to the registry, while
the hall's `0x406` returns to the `0x409` debrief. Replays never touch the career.

**Port.** `ShellRegistry` and the runner's `0x410`:
- The runner writes `mw2prm.cfg` (mission, mode, flag, pilot, resume message) to the
  save directory.
- The star records that `FUN_10019737`/`FUN_10005687` would set up are not reconstructed.
- DELETE MECHWARRIOR asks "Terminate MechWarrior?#Yes|No" (0x100183bc) through the
  message box below.
- `MW2REG.CFG` is read from and written to `mech2 shell --save DIR` (by default the game
  directory).

## Smacker slots (`FUN_10009178`, `FUN_1000832b`)

There are 32 slots at `0x10079a90`, each `0x4c` bytes. `FUN_10009178(slot, name, x, y,
flags, rate)` opens `smk\<name>.smk` (`FUN_10008d53`) and ORs the flags with
`0x80000100` (open, dirty). `FUN_100092fa` takes a free slot. `SMACKW32.DLL` is imported
by ordinal; its export table gives the names:

| Ordinal | Name |
| --- | --- |
| 14 | `SmackClose` |
| 17 | `SmackDoFrame` |
| 19 | `SmackGetTrackData` |
| 20 | `SmackGoto` |
| 21 | `SmackNextFrame` |
| 22 | `SmackOpen` |
| 25 | `SmackSoundInTrack` |
| 28 | `SmackToBuffer` |
| 32 | `SmackWait` |

`FUN_1000832b` runs every tick. A slot advances when `SmackWait` allows, that is at the
file's frame rate. Flag bits:

| Flag | Meaning |
| --- | --- |
| `0x1` | Stopped |
| `0x2` | Decode into the screen buffer (otherwise into the slot's own buffer, then blit) |
| `0x4` | Hold the last frame |
| `0x8` | Loop: `SmackGoto(1)` |
| neither `0x4` nor `0x8` | The slot closes and is erased (`0x40000001`) at the end |
| `0x20` | Hidden |
| `0x40` | Opens with `SmackOpen` flag `0x20` |
| `0x80` | Anchor: x at the centre, y at the bottom |
| `0x1000` | Full screen, owning the palette |

`FUN_10008821(slot)` tells whether a slot is still open. `FUN_100089d0(slot, mask, value)`
sets `flags = flags & ~mask | value & mask`; `FUN_10008a37(slot)` clears a set `0x20`
(shows the slot).

**Shape slots.** `FUN_10009178` first checks for `smk\<name>.smk` (`FUN_10007b22`). Without
one, `FUN_1000908e` loads `smk\<name>.shp`, a VFX "1.10" shape table, with the CD path as a
fallback. Its frames are the shapes: shape 0's bounds (`FUN_10034d67`) give the size, and
the anchor flag applies the same way. `FUN_1000832b` draws the current shape transparently
(`FUN_1001f5d6`) and steps it when `FUN_1000810f` allows: `1000 / rate` ms, rate 10 when
0. The hold, loop and close rules are the video ones.

The disc ships many slots only as shapes: the star configuration's 'Mech pictures
(`AWOSC<code>.SHP`), Jade Falcon's design light (`WJFDSGN.SHP`) and all the Trials buttons.
`ShellSlot` takes either kind.

**Slot sound (`FUN_10008d53`).** Every Smacker slot opens with all tracks (`0xfe00`). With the
digital driver up (DAT_10087a04) and sound in track 0 (`SmackSoundInTrack(…, 0x200)`), it is
reopened with the tracks and flag 0x2000, and SMACKW32 plays the track through MSS; otherwise
it is reopened without them. The training intro and door clips (`awotrnwn`, `awotrndr`, Jade
Falcon's `ajf…`) carry 22050 Hz 8-bit sound. Port: `ShellSlot::sound_driver` (set by
`ShellRunner`) and `ShellStream`, each shown frame's audio queued and mixed at full volume.

**Full-screen movies.** `SmackToBuffer` writes at the slot's (x, y) with no doubling. While
one plays (`DAT_10087a54`), the window repaints the 320 x 200 rectangle through
`FUN_1001e9e8`, a display-driver blit (`DAT_100899f4 + 0x20`) whose scaling is not traced.

## Clan hall (`0x407` with the flag set, `FUN_10004730` / `FUN_10004aca`)

The hall builds four of the five hotspots: `~EXIT` is left out, as on the main menu. The
labels are hover-only and left-aligned.

| Clan | Background | Hotspots | Slots (name, x, y, flags) |
| --- | --- | --- | --- |
| Wolf | ID `0xb` | `0x10076438` | `awoball` (0x5b, 0x17c, 10), `awoarcht` (0x148, 0x14c, 0x4a), `awolite1/2/3` (0/0x9e/0x244, 0x118/300/0x113, 0x4a); sound ID `0x4f` |
| Jade Falcon | ID `0x12` | `0x10077178` | `ajfarcht` (0xdc, 0x118, 0x4a), `ajfball` (400, 0x180, 0x4a); arriving from 0x414 `ajf8orl1` (0, 0, 2), from 0x411 `ajf8orr1` (0x194, 1, 2), from 0x412 both |

Arriving from the registry with a new pilot plays sound ID `0x69`: at once for Wolf, after
the doors for Jade Falcon.

| Hotspot | Wolf | Jade Falcon |
| --- | --- | --- |
| CADET TRAINING | `0x414` | Waits for slot 2, plays `ajf8torl`, then `0x414` |
| ARCHIVE HOLOPROJECTOR | `awoholop` (0x14c, 0xe8, 2) in slot 1, then `0x40b` | `ajfholop` (0xd1, 0xca, 2), then `0x40b` |
| READY ROOM | `0x411` | Waits for slot 3, plays `ajf8torr`, then `0x411` |
| REGISTER | The registration video, then `0x412` | Same |

READY ROOM with the campaign position at 16 or more shows "This pilot has already won
the game" and posts `0x416` (the ending). Messages leave the hall with wParam `0x407`.

**Port.** `ShellSlot` and `ShellHall`. The hall's sounds are not played. Slots draw their
frames' indices over the background palette.

## Stars and briefings (`FUN_10005a15`, `FUN_10005687`, `FUN_100196a0`, `FUN_10019737`)

**Stars.** The two star records start as the DLL's static data, each with three
100-ton slots:
- **Player:** Timber Wolf `tbr00std` (chassis 12) "MechWarrior", then `drw00std`
  "Friend 1" and `frm00std` "Friend 2".
- **Enemy:** the same MEKs, piloted by "Enemy 1"–"Enemy 3".

The static chassis indices (12, 0, 1) do not match their MEKs until rewritten.
`DAT_10079760` selects the star the functions act on.

| Function | Does |
| --- | --- |
| `FUN_10005a15(star, member, slots, count, tons)` | Selects the star and sets `+0x00`, `+0x08`, `+0x0c` (slots and count clamped to 3) and `+0x10`. A negative argument leaves that field |
| `FUN_10005687(member, mek, pilot)` | Sets `+0x04` to the member (negative: reuse it), copies the pilot name to member `+0x14`, then the MEK. The MEK's prefix is looked up in the chassis table; a bare prefix gets `00std`. A chassis heavier than `+0x10` is refused (returns 0) and the member keeps its old MEK. Setting member == count while count < slots grows the star |
| `FUN_1000591c(i)` | The member's chassis, or -1 past the slots or count. A negative i means `+0x04` |

**Chassis table (`0x10086480`, stride `0x18`).** Each row is `{clip code, MEK prefix,
model, display name, tons, rating}`:

| Code | Prefix | Model | Name | Tons |
| --- | --- | --- | --- | --- |
| ds | frm | firemoth | Firemoth | 20 |
| kf | ktf | kitfox | Kit Fox | 30 |
| jn | jnr | jenner | Jenner IIC | 35 |
| bh | nva | nova | Nova | 50 |
| sc | stm | strmcrow | Stormcrow | 55 |
| md | mdg | maddog | Mad Dog | 60 |
| lo | hlb | hellbrgr | Hellbringer | 65 |
| rf | rfl | rifleman | Rifleman IIC | 65 |
| su | smn | summoner | Summoner | 70 |
| mc | tbr | timbrwlf | Timber Wolf | 75 |
| mw | grg | gargoyle | Gargoyle | 80 |
| wh | whm | warhammr | Warhammer II | 80 |
| mr | mrd | marauder | Marauder IIC | 85 |
| ms | whk | warhawk | Warhawk | 85 |
| da | drw | direwolf | Dire Wolf | 100 |
| el | ele | elementl | Elemental | 100 |
| ta | tar | tarantul | Tarantula | 100 |
| bm | btm | btllmstr | Battle Master | 100 |

**Briefings.** `FUN_10019737(world, load_stars, show_text)` reads `<first four letters of
the world>brf2.BWD` from MW2.PRJ (for example `AMY_BRF2.BWD`). It finds chunks through the
shell's tag table (`DAT_10076008`, indices `0x45`–`0x47`):
- **`SUPS`:** the launch picture (`LAUNCH\<name>.SHP`), copied to `0x10089400`. It becomes
  the command line's `-b=`; without one the old value (initially `xxxxxxxx.xxx`) stays.
- **`SDSC`:** `{+0, tons per slot, count, slots, 16-byte MEK names}`. `FUN_100196a0` loads
  the first into the player star and the second into the enemy star. The second's `+0`
  becomes `DAT_1007618c`, the enemy skill base for the `en0Nstar` files.
- **`PDSC`:** `+0` is the planet picture (`aplanNN`, 1-based, at (0x19e, 10)), followed by
  three text lines drawn in font `0x1a` at (0xef, 0x45 + 12 × line).

The 68 briefings were checked against the tonnage rule. Only `AMY_BRF2` breaks it: a
60-ton Mad Dog in a 50-ton slot, with no `SUPS` either. In the original, Amy (Wolf Trial 2)
keeps whatever MEK the player's first member had before, normally the previous mission's.

**Port.** `ShellStars`, `load_shell_briefing` and `apply_shell_briefing`
(`shell_params.{hpp,cpp}`). The runner loads briefings as the ready room and the
registry's LAUNCH OLD MISSION do. `0x410` writes both stars and the `SUPS` picture into
`mw2prm.cfg`. `mech2 sim-main` takes the enemy skill base from the briefing.

## Ready room (`0x411` in modes 0 and 1, `FUN_1001acd2` / `FUN_1001af4d`)

**On arrival** (from `0x407` or `0x409`):
1. `FUN_10005a15(0, 0, 3, 1, 100)`.
2. The mission becomes `0x10078bc0[mode][+0x0c].world`, and its briefing loads.
3. `FUN_10005a15(1, 0, 0, 0, 100)`, then `FUN_10005687(0, 0, 0)`.

**Screen.**
- Background ID `0xe` (Wolf) or `0x15` (Jade Falcon) from `0x10078d58`.
- Hotspots from `0x10076980` / `0x100776c0`: CLAN HALL, ~MECH LAB, ~STAR CONFIG and
  ~MISSION BRIEFING. A pilot named FREEBIRTHTOAD, the developers' pilot (the shipped
  career's deleted slot 10), also gets all twenty: one per campaign mission (YELLOW …
  IRENE, PINK … MARY).
- Slots: `awogrid1` (0x12f, 0x149) or `ajfgrid1` (0x115, 0x155), flags `0x44` (held on
  the last frame). Jade Falcon arriving from the hall plays `ajfv8trd` in slot `0x10`. Wolf
  moves the mouse to (0x1b3, 0x168).

| Hotspot | Does |
| --- | --- |
| CLAN HALL | Wolf: `0x407`. Jade Falcon: waits for slot `0x10`, plays `ajfv8tru`, then `0x407` |
| MECH LAB | On a ranked (Trial) mission: "Trial Protocol: X0769-Q / Keshik to determine appropriate / 'Mech for trial." Otherwise: the mech's table clip `awo<code>tbl` (0x131, 0xb9) or `ajf<code>tbl` (0x114, 0xa4) (`rf` when no mech), sound ID 100, then `0x40f` |
| STAR CONFIG | Ranked: "Your 'Mech has been / selected for you. / Prepare for Trial!" Otherwise `0x413` |
| MISSION BRIEFING | The briefing clip `awobrief` (0x69, 100) or `ajfbrief` (0x6b, 0x69), flags 6, then `0x406` |
| 4–19 (FREEBIRTHTOAD) | Sets `+0x0c`, saves the career, loads that mission, then the briefing clip |

Messages leave with wParam `0x411`. A slot counts as finished (`FUN_10008821`) once it is
closed or stopped; a clip held on its last frame stays drawn.

**Message boxes (`FUN_10002c19`).** `|` separates lines and `#` starts the button labels,
for example `Embrace cowardice?#Yes|No`. See [Message box](#message-box-fun_10002c19--fun_10002d8e).

## Mission briefing (`0x406`, `FUN_10007280` / `FUN_10007681`)

- Text: the `ORDR` chunk of `<world's first four letters, '_' padded>BRF1.BWD` in MW2.PRJ;
  the last campaign mission (position 15) at rank > 5 uses `KTWOBRF1` (0x10079a60) or
  `KTJFBRF1` (0x10079a6c). `FUN_10003325` writes a terminator over the chunk's last byte.
- Box (x, y, w, h): Wolf (0x58, 0x1e, 0x1c6, 400), Jade Falcon (0x62, 0x33, 0x193, 0x174),
  otherwise (0x58, 0x1e, 0x1c6, 0x198). Font ID 0x20 (DAT_10087a30) through a remap with
  only index 1 opaque. Backgrounds 0x10078de8: ID 0x10 Wolf, 0x17 Jade Falcon, 0xa trials.
- Hotspots 0x10076bd8 / 0x10077918: ABORT (430,450)-(529,474) → 0x411, SITUATION
  (110,450)-(209,474), LAUNCH (270,450)-(369,474) → 0x410, SKIP (540,450)-(639,474) → 0x409;
  SKIP is only counted for a pilot named FERRARI. SITUATION is disabled with a single page.
  Every exit posts with wParam 0x406, which the launch turns into a 0x409 resume.
- No pages at all: 0x410 is posted at once.
- The loop (`FUN_10007681`, message 0x404) calls `FUN_10021356` every tick: the first line
  whose +0x35 byte is clear gets `FUN_100190fd`, the type-out (one `FUN_10018c80` step, a
  character or an escape, per tick; lines in order). The tick after a line's last step
  only sets its +0x35. Once every line is done, `FUN_100255ce` stops the typing sound,
  an AIL sample at +0x28 that `FUN_1002129a` starts (`ShellSound`, sample 0x4d).
- An empty line would never be marked done (`FUN_100190fd` returns early); the typesetter
  makes none.
- SITUATION stops the type-out (`FUN_100213db`), frees the hotspot set and opens
  `FUN_1002326d` with every page, an empty title (DAT_10079a88), font 0x20 (DAT_10087a2c)
  and the table at 0x10078e10 (four records). A viewer result of 0x402 or 0x40e leaves;
  0x40b keeps it open; anything else closes it, rebuilds the hotspots and restarts the
  type-out (`FUN_1002129a`).
- The port's type-out takes one step per shell tick (`kShellTickMs`, above).

### Typesetter (`FUN_10020240`, `FUN_100209e3`, `FUN_1002040a`, `FUN_10018c80`)

- `FUN_10020240(font, surface, remap, x, y, w, h)` builds pages; `FUN_100209e3` fills one and
  returns the rest. Line height = font height + 2; y starts one line above the box and
  `FUN_100208af` adds a line height before drawing. A page is full when the next line would
  pass y + h.
- Tokens (`FUN_1002040a`, characters & 0x7f, words end at a space and keep their trailing
  spaces): `\a##` link (6), `\b###` back up (7), `\c` centre (2: pad with
  (w − line width) / 2 / space width spaces), `\g###` column (8), `\n` newline (1),
  `\s` page break (3), `\t` tab (5). Any other escape keeps its backslash and drops the
  character after it.
- `FUN_100209e3` details the port follows:
  - `\b` and `\g` go into the line as `\b%03d` / `\g%03d` words, and both subtract their
    value from the running line width.
  - Widths are plain glyph sums (`FUN_1001753e`), escape characters included.
  - A newline when the page is full drops that line; a page break does not flush the
    pending word. The text's last word is appended bare.
  - A `\a##` link records a rectangle for the word: when the word wrapped, (x, line y);
    otherwise (x + line width − word width, font height + line y); the line height tall;
    id ##.
- Tab stops 0x10076260: every 36 px from 0 to 612, then 640.
- `FUN_10018c80` draws a line: `\a` switches the colour (DAT_100872e0) until a space,
  `\b###` moves x back N, `\g###` sets x to the line start + N, `\t` jumps to the next stop;
  any other backslash is skipped and the following character drawn (`FUN_10017797`).

## Debrief screen (`0x409`, `FUN_1000f159` / `FUN_1000f49e`)

- Same backgrounds (0x10078d88) and text boxes as the briefing. Hotspots 0x10076d00 (Wolf
  and mode 2) / 0x10077a40 (Jade Falcon): EXIT (270,450)-(369,474), AFTERMATH
  (110,450)-(209,474), REPLAY (430,450)-(529,474).
- Text (`FUN_1000eebd`, campaigns only): `<four letters>DBFS.BWD` on success, `DBFF.BWD`
  otherwise; on success above rank 7 the prefix is `KTWO` (0x1007dc3c) or `KTJF`
  (0x1007dc44). The ORDR text goes through `FUN_10002e90` with `FUN_1000e956`'s debrief
  text, then the typesetter. Mode 2 makes no pages.
- `FUN_10002e90` macros: `\Q` the debrief text, `\H` the pilot's honor (`%d`, 0x10079248),
  `\R0`/`\R1`/`\R2` the rank names at rank + 0..2 (capped at index 9, one past the table;
  any other `\R` drops two characters); other escapes are kept. It also writes the raw text
  to `tmp.out` (not reproduced).
- AFTERMATH is disabled (`FUN_1000423d`) with no pages or without a success; it opens the
  viewer (`FUN_1002326d`, table 0x10078db0) the way SITUATION does.
- EXIT posts 0x411. After a campaign success the mission becomes the campaign entry at the
  pilot's new position, or 0x416 (the ending) from position 16.
- REPLAY posts 0x406. After a success it first asks "Are you Sure?#Yes|No" (0x1007dc70);
  Yes restores the pilot snapshot taken before the debrief (0x1005b638) and saves MW2REG.CFG.
- All exits post with wParam 0x409.

`FUN_1000e956`'s text (0x1007d81c..0x1007dc0c):
- Header `Time\g050Type\g170Objective\g370Status\n\n`, then rows
  `%s\g050%s\g170%s\g370%s\n`.
- Score lines end in `\g%03d\b%03d%s\n`: x 0x15e (350), the width of the points string in
  font 0x20 (`FUN_1001753e`), and the points. The labels use tabs (`Secondary Objective
  Completed:\t\t%d\t(x%d)`, `\t\t\t\t\t\tdirect\ttotal\n`, …); the notes are centred
  (`\n\c...\n`).
- Then `\nCareer Honor:` with the same column.
- Re-read 2026-10-22 (`evidence/cockpit-ledger.json`): `FUN_1000dd8d`'s clauses (5000 unless a
  primary failed, 1500 / 500 per secondary / tertiary, -4000 per team loss on a success, 250
  per visible enemy 'Mech and 125 per visible vehicle, 25 per spare ton, 750 for a hit ratio
  of 0.7..1.0, zero for heat tracking off, the difficulty multiplier on a success, zero for
  altered reality or a failure) match `native_debrief`.

**Resume (`FUN_10021640`).** `ShellRunner::resume` reads mw2prm.cfg from the save
directory (mode, flag, stars, mission) and posts 0x410 with the stored message. With no
mission ready, 0x410 re-posts it, so a briefing launch comes back to 0x409.
- The port reads SimMain's `mw2msn.cfg`, `MW2CAR.CFG` (first 0x50 bytes) and `MW2DIF.CFG`
  from the save directory, then the game directory, in either case.
- Without MW2DIF.CFG the port assumes medium with heat tracking.
- `mech2 shell <dir> --save DIR --resume` starts there.
- The interactive `mech2 shell` runs MECH2.EXE's loop (`FUN_0040161d`): when the shell
  launches, its window closes. `sim-main` then runs in the same process with the save
  directory's `mw2prm.cfg`, writing `mw2msn.cfg` and `MW2CAR.CFG` there, and a new shell
  resumes from them.

## Message box (`FUN_10002c19` / `FUN_10002d8e`)

**What `FUN_10002c19(text, flag)` does:**
- Splits the text before `#` at `|` into up to three lines (pointers 0x100542c8/cc/d0,
  copied to 0x10053888). A single line moves to the middle slot.
- Counts the items after `#`, but never shows their labels: two items open DIALOG 0x80,
  any other count DIALOG 0x81. The labels exist only to be counted.
- Runs it through `DialogBoxParamA(module, id, shell window, FUN_10002d8e)`.
- The second argument (0 or 1 at the call sites) is not used by the code shown here.

**Dialog procedure (`FUN_10002d8e`):**
- WM_INITDIALOG sets statics 1005, 1006 and 1007 to the three lines.
- WM_COMMAND IDOK (1) or IDYES (6) ends the dialog with 0, and IDNO (7) with 1.
- Anything else, IDCANCEL (Escape) included, is ignored.

**Dialog templates** (resources 0x80 and 0x81, both captioned "MECHWARRIOR 2"). Style
0x90c000c0 is popup, visible, caption, DS_MODALFRAME and DS_SETFONT, with no system menu.
Geometry is in dialog units.

| Control | 0x80 (Yes/No) | 0x81 (OK) |
| --- | --- | --- |
| Font | MS Sans Serif 8 | MS Sans Serif 9 |
| Dialog | (125, 90) 172 × 85 | (125, 90) 171 × 84 |
| Buttons | `&Yes` 6 (default) at (26, 59, 50, 14); `&No` 7 at (94, 59, 50, 14) | `OK` 1 (default) at (60, 57, 50, 14) |
| Static 1005 | (62, 15, 103, 9) | (59, 14, 112, 9) |
| Static 1006 | (62, 26, 103, 7) | (59, 25, 112, 9) |
| Static 1007 | (62, 37, 103, 10) | (59, 37, 112, 9) |
| Icon 103 (`SS_ICON`) | (27, 20) | (25, 19) |

Group icon 103 names RT_ICON 1, a 32 × 32 4-bit DIB with an AND mask.

**Call sites:**
- The hall: "This pilot has|already won the game.#Finale", then 0x416.
- The main menu's EXIT case (unreachable: its hotspot is never built).
- The registry's delete.
- The ready room's Trial notices.
- The debrief's REPLAY.
- The Clan menu's "Flee to Windows" (command 0x9c43, `0x1001b973`): Yes calls
  `FUN_10021782(0x402, …, "exittos")` and leaves.
- The mech lab and cockpit-control errors.

**Port (`ShellMessageBox`, `ShellRunner::message_box`):**
- Parses the text the same way, places the dialog by its template, and draws a Windows 95 frame and caption, the buttons with the
  default outline, and icon 103 from MW2SHELL.DLL.
- Colours are the shell palette's nearest to the Windows system colours.
- Text is MS Sans Serif 8 (`winfont.{hpp,cpp}`). At 96 dpi both templates' sizes (8 and 9)
  resolve to its 13-pixel face, and its metrics give the base units, 6 × 13.
  - It reads the FNT 3.0 raster fonts in a `.FON` file.
  - `find_ms_sans_serif` looks for `sserife.fon` in `$MECH2_FONT_DIR`, the game directory,
    Windows' Fonts folder (Microsoft's own font) and Wine's font folders (Wine's
    metric-compatible LGPL font).
  - The caption is bold by GDI's simulation (each glyph drawn twice, one pixel apart).
  - Without the font, the shell's font 0x20 stands in. No font file is committed.
- The box is modal: the screens do not advance while it is open.
- Enter, space, Y and N answer; Escape does not.
- The window's close button stands in for "Flee to Windows".

## Star configuration (`0x413`, `FUN_100065da` / `FUN_10006be0`)

**Setup.** It works on the active star (`DAT_10079760`). Backgrounds come from 0x10078d28:
15 for Wolf, 22 for Jade Falcon, 10 for the Trials.

**Hotspots** (0x10076e68 for Wolf and the Trials, 0x10077ba8 for Jade Falcon, nine each):

| # | Hotspot | Rectangle | Notes |
| --- | --- | --- | --- |
| 0 | `<~EXIT CONFIG` | (50,445)-(149,469) | |
| 1 | `~MECH LAB` | (404,414)-(474,474) | |
| 2 | NEXT FORMATION | (263,425)-(302,469) | |
| 3 | PREV FORMATION | (237,425)-(262,469) | |
| 4 | ADD STARMATE | (303,425)-(330,469) | |
| 5 | DELETE STARMATE | (200,425)-(236,469) | |
| 6–8 | CHANGE MECH, one per place | Wolf (159,195), (391,162), (586,218); Jade Falcon (125,201), (358,156), (573,246) | 28 × 34 |

**Slots** (`FUN_10009178`):

| Slot | Wolf | Jade Falcon | Trials | Flags |
| --- | --- | --- | --- | --- |
| 0 | `awogrid` | `ajfgrid` | `aiagrid` | 0x4a |
| 1–3 | `awostr1..3` | `ajfstr1..3` | `aiastr1` ×3 | 0x44 |
| 4 | `wwobkg` | `wjfbkg` | `wiabkg2` | 2 (Trials 4) |
| 5 | `wwodsgn` | `wjfdsgn` | `wiadsgn` | design light |
| 6–9 | `cn`, `cp`, `vn`, `vp` buttons | | | 100, hidden |
| 10–12 | 'Mech pictures | | | |

The star frames (slots 1–3) are the panels behind each place's text.

**Places** (0x10079408 for Wolf and the Trials, 0x10079528 for Jade Falcon). The tables give
six formations × three positions of {member, x, y, place}.
- Formations are star `+0x00`; their names are at 0x100797f8: Echelon Left/Right, Line
  Abreast/Astern, V-Form, Wedge.
- The text corners per place are at 0x10079828/38 (Wolf: x 81, 313, 508; y 166, 133, 189)
  and 0x10079848/58 (Jade Falcon: x 47, 280, 495; y 172, 127, 217).

**`FUN_10005f30(formation, position)`:**
- For a member below `+0x0c`:
  - shows the place's star slot and enables its CHANGE MECH;
  - opens `awosc` / `ajfsc` / `aiasc` + chassis code at the foot (x, y), flags 0x88;
  - draws the pilot name, cut to 0x5c pixels and written back (`FUN_10005cfa`), then the
    chassis name and `%d.00 T` 12 and 24 pixels lower, in font 0x20.
- Otherwise it closes the picture and hides the star slot.

**`FUN_100062ee`** draws the header, centred at x 320:
- the formation in font 0x1b at y 4;
- then in font 0x20:
  - `~Mission: %s` (the campaign title) or `~Mission: Trial of Grievance`, y 0x23;
  - `~Maximum 'Mechs in current Star: %d` (`+0x08`), y 0x32;
  - `~Keshik Defined Maximum Tonnage (KDMT) per 'Mech: %d.00 T` (`+0x10`), y 0x41;
  - `~Current Total Mass of the Star: %d.00 T` (the members' tons), y 0x50.

**Loop (`FUN_10006be0`):**
- **Slot flags every tick:** the design light (slot 5) is frozen, or hidden in the Trials,
  unless MECH LAB is hovered. The four button slots are hidden unless their hotspot is
  hovered with the button down (`+0x33`).
- **Formations:** NEXT and PREV cycle `+0x00` through 0..5.
- **Starmates:** ADD raises `+0x0c` up to `+0x08`; DELETE lowers it down to 1.
- **CHANGE MECH:** sets `+0x04` to the member at that place, `DAT_10086694 = 1`, and posts
  0x40f. MECH LAB posts 0x40f with `DAT_10086694 = 0`. EXIT CONFIG posts 0x411. All post
  with wParam 0x413.
- **Renaming (`FUN_10005d7e`):** a click on a place's 100 × 10 name box edits that pilot.
  The checks are member ≤ count, and member 0 only in the Trials.
  - Editing uses `FUN_10016ea1`, a modal entry that starts from the current name plus `_`.
  - It accepts at most 15 characters, each with a glyph and not `~`, narrower than 100
    pixels.
  - Enter, Escape and a click all keep the text.
- **Double click (`FUN_10005bc0`):** within ±50 pixels of a foot and up to 100 pixels above
  it, on a member with a chassis, it opens the mech lab for that member.
- With QuickTips on (`DAT_100896e4`), the first tick shows dialog 0x7c (see QuickTips).

**Port (`ShellStarConfig`):**
- Mech lab (0x40f): `ShellMechLab`.
- The button slots show only on the tick of a click, because the runner gets clicks, not
  held buttons.
- The formation's second string (`echelonl`, …) is not used here.

## Mech lab (`0x40f`, `FUN_10015614` / `FUN_10015fb7`): browsing

**Entry.**
- `DAT_1005bc08` (editing a starmate) is set when star configuration's CHANGE MECH sent us
  here (`DAT_10086694` and wParam 0x413). Otherwise `FUN_10005687(0, 0, 0)` makes the
  player's member current.
- Backgrounds are at 0x10078e78: 15, 22, 10.
- The chassis count is 15. In the Trials it comes from `FUN_10019c02`, which reads the
  player's pilot name: "Enzo" 18, "Hobbes" 17, "Calvin" 16.
- The current member's chassis is `FUN_1000591c`, and its variant comes from the MEK name:
  `(name[3]-'0')*10 + name[4]-'0'`, plus 100 unless the suffix is `std`.
- The header is `~CALLSIGN: %s (%d.00 T MAX)`, from the member's pilot and the star's
  tons per slot.
- Return messages are posted with wParam 0x40f; ACCEPT MECH returns to the entry wParam
  (`DAT_100866a0`).

**Slots:**

| Slot | Clip |
| --- | --- |
| 0 | grid |
| 1 | `mp1` |
| 4 | bkg |
| 5 | star light |
| 6–9 | buttons |
| 10–14 | the design views `mp4ar`, `mp7cr`, `mp4mp`, `mp5wa`, `mp1es` |
| 0x10 | the turntable, a shape: `awomp`/`ajfmp`/`aiamp` + chassis code at (0x146 or 0x136 in the Trials, 0x17f), anchored, 14 a second |

The chassis table's sixth column (0x10086494) is a sound ID that `FUN_1001512d` plays on
entry and on each chassis change (see Sound).

**Hotspots** (0x10076ff8 / 0x10077d38):

| # | Hotspot | Action |
| --- | --- | --- |
| 0 | EXIT LAB | 0x411 |
| 1 | STAR CONFIG | 0x413; a starmate's variant is assigned first, and refused over KDMT |
| 2 / 3 | NEXT / PREV CHASSIS | Variant 0; CUSTOMIZE only for chassis < 15 |
| 4 / 5 | NEXT / PREV VARIANT | Skip empty slots, wrapping 199 → 0 |
| 6 | CUSTOMIZE | Design mode |
| 7 | ACCEPT MECH | `FUN_10005687(-1, variant)`, refused over the KDMT |
| 8 / 9 | SAVE / ABORT | Design only |
| 10 | DELETE | User variants only: "Delete this 'Mech?" then `mek\%s.mek` removed |

At entry, SAVE and ABORT are disabled. A starmate disables EXIT, CUSTOMIZE, ACCEPT and
DELETE.

**Variants (`FUN_10014e62`, 200 × 13 bytes at 0x1005be38).**
- Slot 0 is always `%s00std` with the MEK prefix.
- Slots 1–99 are the `%s%02dstd` names present in MW2.PRJ's MEK category.
- Slots 100–199 come from `mek\<prefix>??usr.mek`.

**Loading.** `FUN_10014253` reads a `std` variant from MW2.PRJ (`FUN_100016df`, category 6)
and any other from `mek\<name>.mek` (0x800 bytes).

**MEK image (`FUN_1001446c`):**
- Header `0x1005ea18`: tons, walk, jump jets, heat sinks, weapons, items.
- Eight sections at `0x1005bc10`, 0x28 bytes each: front and rear armor, internal, 12
  critical IDs (u16), and the count (s16).
- Weapons `{id, -1}` at `0x1005e9c8`, then items `{ammo id, weapon id}` at `0x1005bd50`,
  then a 0x32-byte name (copied with its newline).

**Derived state (masses in hundredths of a ton):**
- **Engine:** rating = clamp(walk × tons, 10, 400); index (rating − 10) / 5 into
  0x10081930 {rating, mass}, + 10000 with a 5850 critical in the centre torso (XL, mass
  halved).
- **Walk and run:** walk = rating × 100 / max mass; run = (walk × 3 + 2) / 2.
- **Jump jets:** at most walk, 0.5 / 1 / 2 tons each below 55 / 85 tons / above.
- **Gyro and cockpit:** the gyro is the rating rounded up to a whole ton; the cockpit is
  3 tons.
- **Internal structure:** a tenth of the tonnage, halved with an 8001 critical
  (endo steel).
- **Armor:** front + rear points / 16, or / 19.2 with a 9001 critical (ferro-fibrous),
  × 100, truncated, then to the nearest half ton.
- **Heat sinks:** `(count × 4 − 40) × 25` past the ten free. They are double with a 6001
  critical, or when the design is otherwise overweight with an even half (mass / 2 − 500).
- **Ammo:** a ton per item, numbered per weapon (`FUN_100106ef`: 10000 + weapon id × 100
  + n).
- **Equipment:** with a 5001 critical, `(max / 25 + 50) / 100` tons.
- **Weapons** from 0x10081ea8 {mass, criticals, rounds per ton, name}.

**View panel (0x10085a10, 11-dword entries).**
- **Entries:** {x, y, w, h, -, remap, sprite, builder, click, data, data}.
- **Positions:** a negative y is `((y & 0xff0) >> 4)` rows of the previous height plus
  `(y & 0xf)` below the previous entry.
- **Fonts:** 0x1b for the callsign and chassis, 0x20 for the rest.
- **Colour:** index 1 of 0x1005ea70 is palette 6; Used Mass turns to 0x1005ec70's (0x17,
  Trials 0xca) when over.
- **Masses:** `%d.%d%d T`.
- **Notes column:**
  - Engine `%dXL` or `%d`.
  - Heat sinks `%d` or `%d (%d)`.
  - Jump jets `%d`.
  - Internal `Endo-S` / `Std`; armor `Ferro-F` / `Std`.
- **Weapons:** `%s #%d` or `%s #%d (ammo %dT/%d)`, or `-`.

**Port:**
- `shell_mechlab.{hpp,cpp}` holds `load_mechlab_mech`, `mechlab_variants` and
  `mechlab_mek_bytes`.
- The `ShellMechLab` screen uses user variants from `mek\` in the save directory.
- Not yet: the chassis sounds.

## Mech lab design mode (CUSTOMIZE / SAVE / ABORT)

**CUSTOMIZE (hotspot 6).**
- Needs a free user slot (100..199), else "Error: Too many mechs|of this variant to save."
- The variant becomes `User Variant #%d` (slot − 99).
- The grid freezes and the turntable closes (`FUN_100150d1`).
- The design panel (0x10085220) replaces the view panel, with the engine sub-panel
  (0x10082478).
- Hotspots 0–7 and 10 are disabled; SAVE (8) and ABORT (9) are enabled.

**Design panel.** It repeats the view panel with the component names clickable
(`FUN_10012859` opens their sub-panel `+0x28`), the variant name editable (`FUN_100129a9`:
`FUN_10016ea1`, 28 characters under 130 pixels) and "Assign Criticals".

A sub-panel's click is tried only when the main panel's is not (`FUN_10013b5b`). Sub-panels
draw over the art slots:

| Slot | Art | Sub-panel |
| --- | --- | --- |
| 14 | `mp1es` | the plain sub-panels |
| 10 + 12 | `mp4ar` + the section highlight | armor |
| 11 + 13 | `mp7cr` + `mp5wa` | weapons |
| 10 + 11 + 12 | the three | criticals |

**Slot 12** is an 8-frame shape. `FUN_1001113c` sets its frame to the section and moves it
to (0x10082378[s] + 0xd8, 0x10082398[s] + 0x34).

A flag-2 slot decodes into the background buffer. When it ends, the restore
(`FUN_1001f353`) copies that buffer, so its last frame stays painted. `ShellSlot` keeps it
as "baked": drawn first, and no longer open.

**Sub-panels and their actions:**
- **Engine:**
  - FASTER / SLOWER (`FUN_10012a5e`/`b11`): rating = tons × (walk ± 1), within 10..400.
  - Std/XL (`FUN_10012bd6`): an XL takes slots 0–1 of both side torsos (5850), and anything
    there is unassigned.
  - Manufacturer: the engine table's third word.
  - Speeds: `%1.1f kph` at walk / run × 10.8.
- **Heat sinks:**
  - ADD / DELETE ±1 ton (`FUN_10012dbb`/`de6`).
  - Single/Double (`FUN_10012e1e`).
  - `FUN_10010cf4` keeps `rating / 25` sinks in the engine and lists the rest (6001..) as
    unassigned with 1 or 2 criticals each.
- **Jump jets:**
  - ADD (up to walk, 7001..) and DELETE.
  - Jets cannot go in the head or arms ("Jump Jets may only be assigned to torso or leg
    sections").
- **Internal structure:**
  - Endo-S/Std (`FUN_10013030`): 8001..8007 listed or removed.
  - It also shows per-section structure from 0x100806c8 by tonnage ({centre torso, side
    torso, arm, leg}, head 3).
- **Armor (0x10083088):**
  - **Factor:** ADD / DELETE ½ ton (`FUN_10012ec3`/`eee`). The factor is mass × 16 (× 1.2
    ferro), + 49, / 100 (`FUN_10010f84`). An over-allocation is trimmed a point per section
    in turn, front then rear.
  - **Ferro-F/Std:** 9001..9007.
  - **Sections:** the section line cycles; the four arrow buttons (glyphs 1 and 2) are
    FRONT+, REAR+, FRONT−, REAR− (`FUN_100136d4`/`137f2`/`137a7`/`138a7`). A section takes up
    to twice its structure (head 9).
  - **Diagram:** the eight regions select a section.
- **Weapons and ammo (0x10083c18):**
  - **The list:** selects a weapon; a double click deletes it (`FUN_10013418`).
  - **The weapons table:** selects a type; a double click adds it (`FUN_10013484`).
  - **ADD WEAPON:** the next instance, listed with its criticals, plus a ton of ammo when it
    uses ammo.
  - **ADD AMMO / DELETE AMMO:** at most 10 tons per weapon.
  - **DELETE WEAPON:** renumbers later instances and takes the ammo with it (`FUN_100109c0`,
    `FUN_100103e0`).
  - **WEAPON INFO:**

    | Line | Source |
    | --- | --- |
    | Type | name, or name `#n` |
    | Heat | +0 |
    | Mass | `%d.%d%dT` etc. |
    | Damage | +4, negative "per missile" |
    | Crit | |
    | Range | +0x14 |
    | Ammo | rounds per ton |

  - The weapon table row is 0x10081e90 + 0x28 × type.
- **Equipment (0x10083878):**
  - Yes/No for MASC: 5001..`max/25+50)/100` items, and that many tons.
  - The lower arm and hand actuators: slots 2 and 3 of each arm.
- **Criticals (0x10084670):**
  - The section's 12 slots: `-`, the weapon `#n`, the equipment name by ID / 50
    (0x10080590), or `Ammo (%s #%d) #%d`. Clicking unassigns, except 5300..5999.
  - The unassigned list: 34 rows plus "More...". Clicking places the item into free slots
    of the section (`FUN_1001038b`), or "Insufficient criticals for item placement".

**Loading also fits the arm actuators** (`FUN_100143e8`). Shoulders and upper arms are in
slots 0 and 1 of each arm; lower arms and hands go in slots 2 and 3 only if the MEK had
them. Anything displaced is replaced in the section or listed.

**SAVE (`FUN_1001548c`).**
- **Refusals** (stay in the design):
  - unassigned criticals ("Invalid 'Mech specification:|Unassigned criticals detected.");
  - overweight ("...|Chassis can not support|current mass.").
- **Otherwise:** the first free user slot is named `%s%02dusr` (prefix, slot − 100), and
  `FUN_10013cdf` writes `mek\<name>.mek`, creating `mek\`.
- **Error messages:** "Error saving 'Mech." and "Too many mechs" leave the design anyway.
- **The image:**
  - Header: tons, walk, jump jets, heat sinks `((mass + 50) / 100 + 10) × kind`, weapons,
    items.
  - Sections: front armor, rear (side torsos and centre only), the structure, 12 criticals
    with ammo IDs mapped back to item IDs, the count (12, or 6 when any slot is past the
    section), and a flag of 1.
  - Weapons `{id, -1}`; items `{type × 100 + 10001 (+n), weapon id}`; the 0x32-byte name.
- Of the 97 shipped MEKs, 52 re-encode byte for byte up to the name. The rest differ only in
  stale bytes past a section's slot count or name, or are not lab 'Mechs (doors, turrets,
  dropships).

**ABORT and the end of SAVE** close the design art. The variant reloads (`FUN_10014ffa`),
the grid resumes, and the browse hotspots come back.

## Trials of Grievance (`0x40d`, and `0x411` in mode 2: `FUN_10019d26` / `FUN_1001a102`)

**Entry.**
- Background 9; 25 hotspots at 0x10077ff8.
- The Trial index is `DAT_1005f148`, which is mw2prm.cfg `+0x110` (`DAT_10061888`). From
  the main menu (wParam 0x40e) it starts at 0; otherwise it is kept, so a resume returns to
  the same Trial.
- The worlds (0x100877b0) are jack, ched, edam, prov, goud, colb, goat, whiz, rico, swis
  (`scn1`).
- `FUN_10019737(world, load_stars, 1)` reads `<world>brf2.BWD`:
  - SUPS goes to the `-b=` picture;
  - with `load_stars` (from the main menu, or on the next Trial), both SDSC stars;
  - PDSC gives the planet `aplanNN` (slot 0 at (0x19e, 10), flags 0x42, then the looping
    `aplanNNc` once it closes), and up to three lines at (0xef, 0x45 + 12i).
- Text uses font 0x20 with remap 0x1005f040 (glyph 1 → palette 0x22).

**Hotspots:**

| # | Action |
| --- | --- |
| 0 | LAUNCH: shows `wialanch`, writes `instmap1.bwd`, posts 0x410 (resume 0x40d) |
| 1 | EXIT (0x40e) |
| 2 | Next Trial |
| 3–5 / 7–9 | Friendly members 1–3: next / previous chassis |
| 14–16 / 18–20 | Enemy members: next / previous chassis |
| 6 / 10, 17 / 21 | Formations (`+0x00`), next / previous |
| 11 / 22 | The clan pictures (0x10087818: wiawolf, wiajf, wiaghost, wiasmoke, wianova, wiasteel), never both sides the same |
| 12 / 23 | That star's mech lab (0x40f) |
| 13 / 24 | Its star configuration (0x413) |

**Chassis cycling.** It steps through `DAT_10087860` chassis (15, or 16–18 for the pilots
Calvin, Hobbes and Enzo) and offers each prefix to `FUN_10005687` until one is accepted.
Past the end comes `""`, which removes the last member. The names (`[none]` for −1) are
drawn at the member hotspots' label corners, and the formation names at hotspots 6 and 17.

**`FUN_10001f1f` → `instmap1.bwd`.**
- Header and fixed chunks: "BWD\0", total size, largest chunk; REV "1.22"; an empty 0x1c
  DTBL.
- Then three pairs of a BMPJ (0x1c bytes: the MAPTABLE.TBL ID of the name from
  `FUN_1002acc0(8, …)`, then the name) and a BMID (texture, −1):
  - textures 0x114 and 0x115 get the two sides' camouflage (0x100761d8: l1wolfcl, l1jadefn,
    l1gostbr, l1smojag, l1novact, l1steelv);
  - texture 0x101 gets `jscamoia`.
- The original leaves stack bytes after each name; the port writes zeros.
- The disc's INSTMAP1.BWD is this file for Wolf and Steel Viper, but its CEL IDs (0x26e …)
  predate the shipped MW2.PRJ (MAPTABLE: 0x2b3).

**Port:**
- `ShellTrials` and `encode_shell_instmap`.
- The runner writes `instmap1.bwd` to the save directory, and `sim-main` loads it from
  beside `mw2prm.cfg`.
- QuickTips' dialog 0x6f: see QuickTips.


## Cadet training (`0x414`, `FUN_100218d0` / `FUN_10021a10`)

- Not in mode 2. Backgrounds 13 (Wolf) / 20 (Jade Falcon).
- Hotspots 0x100767f0 / 0x10077530: CLAN HALL (hover label) → 0x407, then `<~NAV
  COMPUTER`, `<~MECH HANDLING`, `<~WEAPONS USAGE`, `<~HUNTING`, `<~INSPECTION`, `<~TRIAL`.
  Only CLAN HALL is live until the intro clip in slot 0 (awotrnwn at (0x1c5, 0) / ajftrnwn
  at (0x1a0, 0), flags 0x42) ends.
- Slot 3 idles on awotrnwa / awotrnwb (ajftrnwa / ajftrnwb) at (0x48, 0xe0), flags 2,
  alternating; the countdown starts at −1 and resets to 20000 ticks.
- A course picks mission tnwNSCN1 / tnjNSCN1 (0x10078c88 → 0x10078c10 / 0x10078c70),
  loads it (`FUN_10019737(world, 0, 0)`) and plays the door, awotrndr at (0x230, 0xa8) /
  ajftrndr at (0x21c, 0xa8), in slot 0x10 with flags 2. When it ends, 0x410 is posted with
  wParam 0x414, so SimMain returns to training.
- Port: `ShellTraining`.

## Archive and the hypertext viewer (`0x40b`, `FUN_10021f10` / `FUN_1002201d`, `FUN_1002326d`)

**Archive.** Background 12 (Wolf) / 19 (Jade Falcon) (0x10078cf8). The database is
ARCHWO.MW2 / ARCHJF.MW2 (0x100762d8), an MPack file; the viewer opens topic 1 with the
table at 0x10078cf0 (0x10076720 Wolf, 0x10077460 Jade Falcon: hover labels `~EXIT`
(0,440)-(639,479), `~PREV PAGE`, `~NEXT PAGE`, `~BACK` (67,358)-(120,410)) and a count of 1.
A viewer result of 0x405 or 0x403 posts the wParam the archive arrived with (the hall's
0x407), with wParam 0x40b; 0x402 posts 0x402.

**`FUN_1002326d(obj, title, font, topic, dbflag, db, pages, table, count)`.**
- Hotspots: the first `count` table records (ids = their indices), then record 3 again
  with id 3. `FUN_10003b60` ignores the font it is passed: labels are always in
  DAT_10087a20 (ID 0x1c).
- The title is drawn at (320, 50) in font 0x1b without a remap; an archive topic's title is
  `~` + its 0x100 string.
- SITUATION / AFTERMATH tables (0x10076c70 / 0x100779b0 and 0x10076d78 / 0x10077ab8, all
  four identical): `<~EXIT` (110,450)-(209,474), `<~PREV PAGE` (270,450)-(369,474),
  `<~NEXT PAGE` (430,450)-(529,474), and an empty record at (510,550)-(609,574).

**Topic format (`FUN_10022c0b`).** Little-endian u16 commands in the raw MPack entry:
- 0x0100: the title string.
- 0x0400: u16 target topic, then a label string; the link's hotspot id is its index + 4.
- 0x0300: picture entry byte, flag byte; a VFX shape from the same file, drawn centred
  (`FUN_10019350`) on the current page (a page is created if there is none).
- 0x0200: text. Lines up to '\n' are each appended with a space until the NUL; the part
  before the NUL is not appended. It is typeset at (0x58, 0x46, 0x1d2, 0xde) through the
  identity remap with 0 transparent and glyph 1 in palette 5; the first page fills a page a
  picture opened.
- 0xff00: the end. Anything else is "Unknown Archive Command Code".
- Link words draw through `FUN_10018b00`'s remap (DAT_100872e0: glyph 1 in palette 1).

**Paging.**
- Previous (`FUN_10022298`): with one page remove id 2; between pages remove the link
  hotspots (ids ≥ 4); page − 1, clamped at 0; on page 0 remove id 1; with more pages
  remove and re-add record 2; add the page's links (its rectangle, id link + 4, no label);
  restart the type-out. Opening the viewer calls it with page −1.
- Next (`FUN_1002257b`): page + 1, clamped at the last; on the last remove id 2; past page 0
  remove and re-add record 1.
- First (`FUN_100221dc`): with one page remove id 2; page 0; then previous.

**Click (`FUN_10022934`).** A child viewer takes the click first; when it returns anything
but 0x40b it is destroyed, and a 0x403 from it counts as 0x40b. Otherwise: id 0 → 0x405;
1 → previous; 2 → next; 3 → 0x403 on page 0, else first; any other id with a database
follows the matching link into a child viewer (`FUN_100227ba`) with the same table and
count. Keys: when `*DAT_10087a00` is 0xc2 (Home), 0xc4 (Page Up) or 0xc5 (Page Down) the
hit becomes 3, 1 or 2 and `FUN_1000129a(mouse, 0)` forces a left press, so the key acts
as a click on BACK, PREV PAGE or NEXT PAGE even when that hotspot is not shown. The
viewer also runs its page's type-out (`FUN_10021356` on +0x135) and draws the title on
first use (`FUN_100175ce`, font DAT_10087a1c = 0x1b, no remap).

**Port:** `ShellViewer`, `ShellArchive`; `ShellPagedScreen::open_viewer` for SITUATION and
AFTERMATH; `ShellRunner::key_code` (Home, Page Up and Page Down in the window). The
type-out runs one step per shell tick.

## Sound

**AIL (WAIL32.DLL).** `FUN_10024d30` starts AIL when music (DAT_10087a3c) or samples
(DAT_10087a40) are on; both default to 1 and ShellMain clears them (with DAT_10087a48)
when its command line is empty. MECH2.EXE never passes an empty one: its loader
(0x401448, through the thunk 0x40102d) calls `ShellMain(module, 0, command, flag, hwnd)`,
first with "intro" (0x40d440, from 0x4018d2) and, after each SimMain, with "sim" (0x40d650,
from 0x401a16). So in play sound is on, the readout is off and launching works
(DAT_10087a48 = 1); the port follows that. Samples go through `AIL_waveOutOpen` at 11025 Hz, 8-bit mono (`FUN_10024e09`); music
through `AIL_midiOutOpen` (the Windows MIDI mapper).

**Sample object (`FUN_10025299`, 0x2c bytes)** over a DATABASE entry (`FUN_1001dae2`, a RIFF
WAVE, 8-bit mono at 11025 or 22050 Hz, some with a LIST chunk first): +0x10 volume
(starts at 1), +0x14 loop count (starts at 1; `FUN_100254ff` sets 0, forever).
- `FUN_10025640(v)`: clamps to 0..127 and sets `AIL_set_sample_volume(master × v >> 16)`;
  the master (DAT_10087f54, set by the options slider at 0x10002676) is 0x10000.
- `FUN_1002553b`: loop count, volume, `AIL_start_sample` (from the start).
- `FUN_100255ce` stops, `FUN_100255fe` is "playing", `FUN_1002538f` frees (and so ends) it.
- `FUN_10025589`: start, then spin until it ends.
- `FUN_100253e1(interval, steps, from, to)` / `FUN_1002544a` per tick: a fade, one volume
  step toward `to` every `interval` ticks while steps remain.

**Who plays what (DATABASE IDs; volume):**

| Screen | Sample |
| --- | --- |
| Main menu (`FUN_10005190` / `FUN_100052a5`) | 0x68 (120) on entry; once it ends, 0x4a looped, fading 0 → 30 a step per 500 ticks |
| Hall (`FUN_10004730`) | Wolf: 0x4f looped (50). A pilot created in the registry (DAT_10087c4c, set by `FUN_10018197`'s name entry, cleared by DELETE) gets 0x69 (127) on arriving from 0x412: at once for Wolf, after both door slots for Jade Falcon (`FUN_10004aca`) |
| Registry (`FUN_10017eb7`) | 0x51 (30) on entry |
| Ready room (`FUN_1001af4d`) | 0x64 (50) with MECH LAB's table clip |
| Star configuration (`FUN_10006be0`) | 0x65 (50) on hotspots 2–8; 0x66 (50) on MECH LAB, freed in the same tick as the screen closes |
| Mech lab (`FUN_10015614` / `FUN_10015fb7`) | The chassis's sound (40) on entry and NEXT/PREV CHASSIS, replacing the last (`FUN_1001512d`); 0x65 (50) on NEXT/PREV VARIANT; 0x66 (50) on STAR CONFIG; 0x50 (40) on a section change (`FUN_100134f5`, `FUN_10013537`). 0x4b is loaded and looped but never started |
| Trials (`FUN_10019d26` / `FUN_1001a102`) | 0x52 (30) arriving from the main menu; LAUNCH plays 0x4e through `FUN_10025589` (volume never set: 1) before the launch |
| Training (`FUN_10021a10`) | 0x4c looped (50) once the courses open |
| Archive (`FUN_10021f10`, `FUN_10022c0b`) | 0x67 (50), restarted as each topic loads |
| Typesetter (`FUN_10020240`) | 0x4d looped, volume never set (1): started by `FUN_1002129a`, stopped when every line is typed (`FUN_10021356`) or by `FUN_100213db` |
| Options > Combat Variables (`FUN_100028ca`) | 0x66 (50) for the volume slider |

Each screen frees its samples as it closes.

**Music (`FUN_1001cb3c(message, mode)`, from ShellWindowProc after each screen message
when DAT_10087a3c is set).** Tables of 18 dwords for messages 0x406..0x417 at
0x10087b70 (Trials / mode 2), 0x10087bb8 (Wolf) and 0x10087c00 (Jade Falcon), read as
`base + message × 4` from 0x10086b58 / 0x10086ba0 / 0x10086be8. An entry of 0 leaves the
music alone; 0x20000000 stops it; 0x10000000 restarts it; otherwise the DATABASE ID is the
low 24 bits + DAT_10087fc0 (0x18), unpacked (`FUN_1001dbd0`), and a different ID from the
one playing replaces it (`FUN_10025018`: loop forever, volume 50, `FUN_10025177`).
- The 40 XMIDIs (34–73) are five banks of the same eight songs; the shell's base 0x18
  picks the fourth (58–65).
- Mode 2: 0x406, 0x40d, 0x40f, 0x413 → 59; 0x40a, 0x40e, 0x410, 0x415, 0x416 stop.
- Wolf: 0x406, 0x40f, 0x411, 0x413 → 61; 0x407, 0x40b, 0x412 → 60; 0x40d → 59; 0x414 → 62;
  0x40a, 0x40e, 0x410, 0x415, 0x416 stop.
- Jade Falcon: 0x406, 0x40f, 0x411, 0x413 → 64; 0x407, 0x40b, 0x412 → 63; 0x40d → 59;
  0x414 → 65; the same stops.

**XMIDI.** Each song is FORM XDIR (INFO), then CAT XMID holding one FORM XMID with TIMB (the
timbres an FM driver would load) and EVNT. In EVNT a run of bytes below 0x80 is an
interval (their sum, at AIL's fixed 120 Hz); a note-on carries its duration as a
variable-length number in place of a note-off; there is no running status; controllers
110..120 are AIL's own (locks, FOR/NEXT loops, callbacks). The shell's eight songs run
86–124 s, each with a lead-in of up to 3 s before its first note.

**Port:**
- `ShellSound` / `ShellVoice` (`shell_sound.{hpp,cpp}`) mix the samples at 22050 Hz.
- `parse_xmidi` / `xmidi_to_smf` (`xmidi.{hpp,cpp}`) read the songs.
- `ShellMusic` (`shell_music.{hpp,cpp}`) is the AIL sequence: 120 Hz ticks, looping, the
  channel volume (CC 7, starting at the GM default 100) scaled by 50/127, through a
  `MidiSynth`.
- `ShellRunner` starts the samples as above and applies `shell_music_for` after each
  screen message; the SDL window plays the mix.
- The window's synth is FluidSynth (optional at build time) with a General MIDI SoundFont
  found at run time (`MECH2_SOUNDFONT`, the game directory, `/usr/share/soundfonts`, …);
  without one the music is silent. The MIDI-to-wave balance was the sound card mixer's,
  so FluidSynth's gain is set to 1.0, a port choice.
- `mech2 shell-music <game dir> <id> <out.mid|out.wav> [seconds]` exports or renders a song.

## QuickTips and the registration choice

**Settings (`FUN_1001d052`).** HKLM\Software\Activision\MechWarrior 2: `QuickTips`
(DAT_100896e4), `ShowDialog` (DAT_100896e8) and `LittleMovies` (DAT_100896f8), each 1
when missing; `FUN_1001d1ae` writes them back as ShellMain ends. The port keeps the first
two in the save directory's `MW2SHELL.REG` ("QuickTips=1" lines).

**The registration choice (`FUN_10018197`, procedure `FUN_100188d6`).** On the registry's
tick, with ShowDialog set and the clan's flag clear (DAT_100872a0 Wolf, DAT_1008729c Jade
Falcon; never reset in a session), dialog 0x66 (Wolf) or 0x65 (Jade Falcon): "Play with
QuickTips" (1000) and "Play without QuickTips" (1001) start checked from QuickTips and stay
exclusive; "Do not show me this box again" (1002) clears ShowDialog; after any command
QuickTips is 1000's state; OK (1) ends it.

**The QuickTips** (procedure `FUN_1001d2ef`: OK ends), each once per visit (its flag clears
as the screen closes), all DS_MODALFRAME templates in MS Sans Serif 8:

| Dialog | Screen | When |
| --- | --- | --- |
| 0x7c STAR CONFIGURATION | `FUN_10006be0` | The first tick |
| 0x71 'MECH LAB | `FUN_10015fb7` | Once the chassis sound (DAT_10086690) is done |
| 0x72 CUSTOMIZE 'MECH | `FUN_10015fb7` | CUSTOMIZE (DAT_100866a8) |
| 0x6f TRIALS OF GRIEVANCE | `FUN_1001a102` | Arriving from the main menu |
| 0x70 COMBAT READY ROOM | `FUN_1001af4d` | Arriving from the hall, slot 0x10 (the Jade Falcon door) done |
| 0x68 CADET TRAINING | `FUN_10021a10` | Arriving from the hall, the courses open |

Dialog 0x8a (movie playback size, `FUN_1001d394`) belongs to the Clan menu, which the port
lacks.

**Port:** `ShellDialog` lays out any of MW2SHELL's DIALOG templates (push buttons, auto
check boxes, word-wrapped statics, icon 103) with `ShellMessageBox`'s drawing; the runner
shows them modally as above.

## The menu bar (MENU 0x68, ShellWindowProc's WM_COMMAND)

ShellMain loads MENU 0x68 and sets it when the window is not full screen (DAT_10089d24 !=
1; full screen shows it only while the mouse is in the top rows, WM_MOUSEMOVE at
0x1001b77a). The template:

| Popup | Item | ID | Command |
| --- | --- | --- | --- |
| &Clan | &New Allegiance | 0x9c41 | The screen's procedure with 0x40e: it closes and posts it |
| | &Hall of Honor | 0x9c42 | `FUN_10003599` |
| | &QuickTips | 0x9c72 | Flips DAT_100896e4 and the check |
| | &Flee to Windows | 0x9c43 | "Embrace cowardice?#Yes|No", then 0x402 |
| &Options | Combat &Variables... | 0x9c94 | `FUN_100028ca` |
| | Cock&pit Controls... | 0x9c4b | `FUN_1000d62f` |
| | &Movie Playback... | 0x9c96 | Dialog 0x8a (`FUN_1001d394`): 320 x 200 (1000) or 640 x 480 (1001); OK sets LittleMovies, Cancel leaves it |
| &Help | &Codes and Procedures | 0x9c4c | WinHelp |
| | &Technical Help | 0x9c95 | WinHelp |
| | The &Keshik | 0x9c92 | `FUN_1000f8f0` |

The template greys New Allegiance, Hall of Honor, the Options popup and its items;
`FUN_1001ceac` (on a resume, and from `FUN_10008aa0` whenever a 0x1000 slot, i.e. a movie,
closes) enables everything and sets QuickTips' check; `FUN_1001cf90` (from
`FUN_10007d35`) greys everything.

**Port:** `ShellMenuBar` (Windows 95 metrics at 96 dpi with MS Sans Serif 8; its layout is
an approximation, not traced from USER) over the 640 x 480 frame in the window, with
New Allegiance, QuickTips, Flee, Movie Playback, Hall of Honor, Combat Variables, Cockpit
Controls and The Keshik working; WinHelp has no stand-in.
`ShellRunner::start` is ShellMain's fresh start (mintro, then 0x40e).

## Combat Variables (Options, `FUN_100028ca` / `FUN_10002a13`)

**Entry (`FUN_100028ca`).** Saves the palette (`FUN_1001ebaa`), loads shape table 8 (the
slider's knob, frame 0, and track, frame 1) and sample 0x66 (volume 50), decodes PCX 3 (the
whole "COMBAT VARIABLES" screen, labels and all, with its palette, `FUN_1001f46f`), fills
(375, 124) 258 × 352 with index 0 (`FUN_1001f353` with +0x3a6 = 0: `FUN_10032773` fills
when its last argument is 0..255 and copies otherwise), opens amwlogo1 at (120, 4)
(`FUN_10007d82`), reads MW2SND.CFG (0x3c bytes at DAT_10087f50) and MW2DIF.CFG (0x17 at
DAT_10087f90), lays out table 0x10078ed0 and pushes `FUN_10002a13` over the screen's
procedure (`FUN_1001d610`). The menu item greys while it runs.

**Rows (0x10078ed0, 0x2c bytes: x, y, w, h, …, draw, click, variable).** Values in font
0x1b, centred in x 393..492 (font 0x1b, no remap):

| y | Label (PCX 3) | Variable | Values (draw / click) |
| --- | --- | --- | --- |
| 128 / 152 / 176 | MUSIC / EFFECTS / VOICE | DAT_10087f5c / f54 / f58 (MW2SND +0xc / +4 / +8) | Sliders: the band (335, 128) 285 × 78 is filled with 0 (`FUN_100025b0`); each row draws the track at (335, y) and the knob at (343 + v / 256, y − 1) (`FUN_100025e8`). A press follows the mouse while held (`FUN_10002673`): v = clamp(x − 350, 0, 256) << 8, playing 0x66 at the new level when it moves by more than 0x9ff |
| 219 | DIFFICULTY | MW2DIF +5 | ~EASY / ~MEDIUM / ~HARD (0x10078ec0), cycling (`FUN_100024a9`) |
| 239 | HEAT TRACKING | MW2DIF +4 | ~ON / ~OFF |
| 277 / 297 | OBJECT / TERRAIN TEXTURES | MW2SND +0x14 / +0x18 | ~ON / ~OFF |
| 317 / 337 | DISPLAY DETAIL / OBJECT DENSITY | MW2SND +0x1c / +0x20 | ~HIGH / ~LOW |
| 357 | CHUNKY EXPLOSIONS | MW2SND +0x24 | ~ON / ~OFF |
| 416 / 436 | INVULNERABILITY / UNLIMITED AMMO | MW2DIF +1 / +0 | "ON (Dishonorable)" (from 14 left of the centre) / ~OFF |
| 456 | NO COLLISION DAMAGE | MW2DIF +3 | Set: ~OFF; clear: "ON (Dishonorable)" |

PCX 3's resolution row (320x200 / 640x480 / 1024x768) lies in the cleared rectangle and has
no entry. The port uses that space for RESOLUTION and DISPLAY rows of its own (modern display
settings in `MECH2DSP.CFG`, [viewer](viewer.md#modern-displays)), and the gap at y 258 under
HEAT TRACKING for CONTROLS (MODERN / CLASSIC, `MECH2CTL.CFG`, [viewer](viewer.md#modern-controls)); it also appends Modern Controls to MENU 0x68's Options popup (ID 0x9cf0). MW2SND.CFG's remaining fields: +0 0x10000, +0x10 0xf, +0x28 9, +0x2c the video
driver name ("vesa480.dll" on the disc).

**Exit.** A right press (`FUN_100011c0`) or a key: MW2SND.CFG and MW2DIF.CFG are written
(`FUN_10002877`, `FUN_10002824`), the palette and the screen are restored (fill −1: copy),
and the item is enabled again.

**Port:** `ShellCombatVariables` as a modal overlay; a click sets a slider at once (the
port's input has no held button). The effects and music levels take effect in the mixer
and the sequence volume. The detail flags are written but the port's simulation does not
read MW2SND.CFG yet.

## Hall of Honor (`FUN_10003599` / `FUN_100039f5`) and The Keshik (`FUN_1000f8f0` / `FUN_1000f9d2`)

Both save the palette, decode their PCX over the screen (`FUN_1001f46f`: 2 and 5, the logo
and title on black), open amwlogo1 at (120, 4), push their procedure (`FUN_1001d610`) and
grey their menu item; a left or right press or a key closes them, restoring the screen and
palette.

**Hall of Honor.** The 20 career records (DAT_1005f260, 0x3c bytes) are qsorted by
`FUN_100034c0`: rank (+0x10), then honor (+0x14), then campaign position (+0x0c), larger
first. Header at y 150 in font 0x1c (DAT_10087a20): Pilot (x 0), Clan (125), Rank (200),
Honor (325), Kills (400), Hit % (460), Last Mission (520). Of the first eight sorted
records, each that exists takes a row in font 0x20, 16 apart from y 182: the name (+0x28),
the clan (0x10087b58: Wolf, Jade Falcon, Ghost Bear), the rank name (0x10087ae8), "%d"
honor, "%d" kills (+0x18), hits × 100 / shots "%d%%" (or "-" with no shots), and the
title of the campaign entry before the current one (0x10078bc0), or "----" at position 0.

**The Keshik.** The credits are the 512 string pointers at 0x1007fad8 (null: a blank line).
Each tick (`FUN_1000f9d2`): the band (0, 125) 640 × 335 is filled with 0; from the first
line still on screen (DAT_1005baf8), lines 20 apart from y = first × 20 + DAT_1005bc00
(starting at 460) are drawn while y < 460, centred on x 320: '<' in font 0x1b, '>' in 0x1c,
'~' in 0x1b through a remap with glyph 1 in palette 0x10, others in 0x20 (DAT_10087a18);
a line above y 105 becomes the first. The strips at y 105 and 460 (20 high) are filled
with 0 and the top moves up a pixel. A pass of the loop is a tick, so the speed is the
machine's; the port scrolls 60 pixels a second.

**Port:** `ShellHallOfHonor`, `ShellKeshik` (reading the credits from MW2SHELL.DLL).

## Cockpit Controls (Options, `FUN_1000d62f`): the GIDDI configuration

**Devices (`FUN_1001f9f0`, 0x78-byte records).** Three drivers (0x100883d0: keyboard,
mouse, joystick) list their devices: +0x04 the INPUT.MAP name ("keyboard", "mouse",
"joystick1"), +0x50 the class a configuration names ("keyboard", "mouse", or a joystick
class such as "sidewind" / "fltstick" / "tmaster"), +0x5c / +0x60 the axis and button
counts, +0x68 / +0x70 their names. The keyboard's names (0x1008f5a0) are MW2.DLL's
table. Without a "keyboard" device: "Error: keyboard not initialized".

**Joysticks (the driver at 0x1008f370: count `FUN_10046a50`, open `FUN_10046a66`).** Each
ID below joyGetNumDevs whose joyGetDevCapsA succeeds becomes "joystick%d" (ID + 1). Its
display name is the registry's OEM name (`FUN_1004794e`: HKLM
...\MediaResources\Joystick\<szRegKey>\CurrentJoystickSettings "Joystick%dOEMName" names a key
under ...\MediaProperties\PrivateProperties\Joystick\OEM\ whose "OEMName" it is), else "Joystick %d".
Axes: Down/Up and Left/Right, then by wCaps Throttle (Z; "HeadRoll" for a tracker), Rudder
(R), 5thAxis (U), 6thAxis (V); buttons Button1..wNumButtons ("Button %d" described), then
with JOYCAPS_HASPOV HatUp, HatRight, HatDown, HatLeft. The class (`FUN_10047ab1`, strstr on
the OEM name, case-sensitive): "Tracker" → tracker; "SideWinder", or Z + R + POV + POV4DIR
with 8 buttons → sidewind; "Flightstick Pro", or Z + POV + POV4DIR with 4 buttons →
fltstick; "Thrustmaster", or R + POV + POV4DIR with 4 buttons → tmaster; else joystick.

**giddi\configNN.cpc (0xf20 bytes; `FUN_1000d033` reads, `FUN_1000d147` writes
config00).** A 0x40-byte name ("Default Config", "Custom Config #%d"), 16 device slots
{index, 12-byte class}, then 4 × 37 bindings of 0x18 bytes: {type (0 axis, 1 button, 2 a
pair), device slot (−1 unbound), modifiers (bits 0..2 Control/Alt/Shift held, 4..6 not
held, bit 31 inverts), the pair's second modifiers, control, second control}, for the 37
actions at 0x1007a8a8 (throttle, legs_pan_delta, torso_pan, torso_tilt, pilot_pan,
pilot_tilt, zoom_factor, torso_tilt_reset, the glances, jumpjet_enabled and its four
fires, the weapon and target commands, advance_nav; six null). Strings are strcpy'd, so
bytes past a terminator survive (CONFIG00's name is "Default Config\01").

**Attaching (`FUN_1000c6de`).** Each live device claims the first unclaimed slot of its
class (case-insensitive); a slot whose joystick class nobody has takes the first joystick
no slot holds (message 0x65, or 100 without one). Bindings then name the live device, and
lose a control past its axis count (an axis: type 0, no second control) or button count.
The slots are rewritten from the live devices.

**INPUT.MAP (`FUN_1000bfab`, written to temp.map, then input.map → input.bak, temp.map →
input.map by `FUN_1000d3a0`).**
- A pair's second half takes its own modifiers, or the first's as "not held" when both
  halves are one control.
- A binding with a held modifier marks the others on its control "not held" (axes among
  axes; buttons and pairs among each other, halves included; the device is not compared).
- Header "# mw2shell CockPit Config generated map file"; each bound binding (`FUN_1000bbc8`):
  an axis "%s {" / "\t%c %s\t%s" (sign '-' with bit 31, the device's +4 name, the axis
  name) / conditions / "}"; a button "\t+ %s\t%s"; a pair two buttons, name minus "_delta"
  plus "_minus" then "_plus" (reversed with bit 31). Conditions (`FUN_1000b7e9`): "\t+
  keyboard\tControl" / "\t- keyboard\tControl", then Alt, then Shift.
- Twins: pilot_tilt → track_height_delta, pilot_pan → eyepoint_pan_delta, zoom_factor →
  track_distance_delta (bit 31 flipped), torso_tilt_reset → pilot_tilt_reset,
  torso_pan_reset, pilot_pan_reset, glance_up / down → track_height_minus / plus,
  glance_right / left → eyepoint_pan_plus / minus; any jumpjet_fire_ button also writes
  jumpjet_enabled.
- Then keyboard GreyDelete (0x66) for legs_pan_minus and jumpjet_enabled, GreyPageDown
  (100) for legs_pan_plus and jumpjet_enabled, and "# analog count = %d" / "# discrete
  count = %d". Over 40 analog or 90 discrete blocks: "Error: Sim can not handle that many
  controls" and nothing is replaced.
- CONFIG00.CPC on the disc gives the disc's INPUT.MAP exactly (the port's test).

**The editor (`FUN_1000d62f` / `FUN_1000d97f`).** PCX 4 is decoded for its palette and the
screen cleared (`FUN_1001f990`); amwlogo1 at (120, 4); everything else is text in font
0x20 (identity remap; highlighted: glyph 1 → 0x10, 0x10058920; dim: glyph 1 → 7,
0x10058a20) laid out by `FUN_1000fe1d`, plus lines at x 172 and 477 from y 120 to 470 in
colour 0x10 (`FUN_1000b4bd`). Start-up: the device table from the live devices, the name
"NO CONFIG", every binding unbound (`FUN_1000cb4b`: actions 0..6 axes, the rest buttons),
config00.cpc (`FUN_1000d033`), then `FUN_1000c51c`: the keyboard and every device a
binding names are in use (at most four; a binding naming a missing device is reset), the
last one current.

- Page 0 (0x1007ca90): "Current Config:" and the name; "SELECT INPUT DEVICES" and twelve
  device rows (+0x10 display names, shortened with "..." to 175 pixels; in use:
  highlighted, otherwise dim once four are in use; a click toggles one other than the
  keyboard, `FUN_1000b322`); "No joysticks configured" with fewer than three devices
  (message 0x66); JOYSTICK CONTROL PANEL (control.exe joy.cpl); REFRESH (`FUN_1000d2fc`);
  ACCEPT (y 400: defaults first if devices changed, then `FUN_1000d3a0`, and the screen
  ends); CUSTOM CONFIGURATION (y 420, to page 1); ABORT (y 440). A right press ends it.
- Page 1 (0x1007ac70): "GAME CONTROLS" and the set ("Primary" … "Quaternary Controls", a
  click cycles); 31 rows of a label (0x1007a620), for rows 0..6 a sign pair right after it
  ("-/+", "L/R", "D/U", "I/O" or reversed with bit 31; a click flips it), the modifier at
  260 ("~--", "~Ctrl", "~Shft": a click cycles none → Control → Shift), the control at 285
  ("key Home", "mouse LeftBtn": the device's +4 name, "key" for the keyboard, then the
  control's name, or "----"; highlighted when chosen), and for a pair "/<second>" right
  after it. The right column: the current device ("Joystick N" or its name), "Directional"
  (seven axis descriptions; a click makes the chosen row that axis), "Buttons" with ↑ / ↓
  (glyphs 1 and 2, at 19 buttons or more) and 18 button descriptions from a scroll offset
  (a click binds the chosen half; a button on an axis row makes it a pair). The left
  column: INPUT DEVICES (a click makes an in-use device current), "Current Config:" with
  "Default" / "Custom N" and the editable name, RESET DEFAULTS, Load Custom 1..4, Save
  Custom 1..4, ACCEPT CONFIG AND EXIT, ABORT.
- A row's control cell, clicked when chosen, steps to the device's next nameable control
  (`FUN_1000a0d7`: not empty, not '*'; past the end the binding is unbound); a right
  click clears it (`FUN_1000a1ee` / `FUN_1000a613`).
- Escape ends the screen on either page (`FUN_10016bd9`'s 3).
- RESET DEFAULTS (`FUN_1000d2fc` / `FUN_1000cd74`): every binding unbound, then for each
  device in use giddi\<class>.cpc, each of whose bindings for that device takes the first
  set where the action is unbound (stopping at an identical one); the name becomes
  "Default Config". Save Custom N (`FUN_1000d147`) renames "Default Config" or "Custom
  Config #…" to "Custom Config #N" and says "Configuration N Saved.#Ok".
- The joystick messages (0x65, 0x66, 100) go through MessageBoxA "MechWarrior 2 Message".

**Port:** `shell_controls.{hpp,cpp}` (the files, attachment, INPUT.MAP) and
`ShellCockpitControls` (the editor) from Options; it reads giddi\ from the save
directory, then the game's, and writes giddi\configNN.cpc and input.map (input.bak) to
the save directory, where `sim-main` now finds input.map. Joysticks
(`giddi_devices`, `giddi_joystick_class`) are the SDL game controllers sim-main reads, in
the same order, as joystick1..: the controller's name stands in for the OEM name, with
caps Z, R, U, V and a four-way hat and the 11 buttons before the d-pad (`run_shell`). A
controller is therefore class "joystick" (JOYSTICK.CPC) unless its name holds one of the
names above. Plain SDL joysticks that are not game controllers are not offered, as the sim
does not read them. The joystick messages use the shell's message box, shortened.

## Formations on the command line and the ready room's second grid

- **Formations.** FUN_10021782 calls `FUN_10005ac1` unless the message is 0x414 or 0x402
  (`0x1002185a`). It appends `" -of="` (0x10079888) and the name of the player star's
  formation (record +0x00 indexes the table at 0x100797fc, stride 8: echelonl, echelonr,
  lineabreast, lineastern, vform, wedge). When the enemy star has members (+0x0c,
  0x100796ec), it also appends `" -oe="` and the enemy formation's name. SimMain's parser
  (`0x100375d7`) takes `-OF=` into DAT_1018e918 and `-OE=` into DAT_1018e91c.
  `FUN_100408e0` gives the player's STAR record (DAT_101807f8) the OF name and every other
  record the OE name before `FUN_10018f70` looks it up in FTBL (case-insensitive).
  Port: `append_shell_formations`, `SimCommandLine::player_formation` / `other_formation`,
  `Simulation::set_formation_overrides`.
- **Ready room grid2.** While no clip is pending (DAT_100878dc == -1), the ready room's
  frame (`0x1001afe8`) calls `FUN_1001ac40`. Once slot 0 is no longer playing
  (`FUN_10008821`: open and not stopped; grid1's flag 4 holds its last frame), it opens
  awogrid2 at (0x12f, 0x149) for mode 0 or ajfgrid2 at (0x115, 0x155) for mode 1, with
  flags 0x48 (a loop). Port: `ShellReadyRoom::advance`.
