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
the right and the Trial mech in the centre. They also settle the clan names of the
career's campaign tables only if the hall a hotspot opens selects table 0 or 1, which is
not yet traced.
