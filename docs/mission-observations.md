# Mission flow: chunks, results and the shell handoff

Mission logic is the MTBL lance-order runtime ([AI and mission
observations](ai-mission-observations.md#mtbl-orders)). An earlier (milestone 0) reading of
this file was wrong in places, and is corrected here:
- **`OBJL`** is not an objective list. It gives a mech part its damage location
  (`FUN_10026160`, see [combat fidelity](combat-fidelity-observations.md)).
- **`INIT`** carries the start phase (`+8`) and day (`+12`) of the day/night cycle
  (`FUN_1003bb70`, `terrain.hpp`), not a mission time limit. Time limits are the MTBL
  header's and each order's.
- **`SDSC`, `PDSC`, `ORDR` and `SUPS`** are never read by `MW2.DLL`. They are shell data.

`MissionManager` (`mission.{hpp,cpp}`) is a port adapter for scenes without MTBL
orders. It has no original counterpart.

## Host loop (`MECH2.EXE`)

`FUN_0040161d` (the WinMain body) runs the single-player loop:
1. `FUN_00401448(hwnd, "intro", 1)` loads `MW2SHELL.DLL` and calls
   `ShellMain(module, 0, "intro", 1, hwnd)`.
2. It reads `mw2prm.cfg` (`0x218` bytes) and calls `FUN_0040137b` (SimMain in `MW2.DLL`)
   with the command line at `+0x118`. The shipped file holds `exittos -b=...`.
3. It calls `ShellMain(..., "sim", 1, hwnd)`, which shows the debrief, and repeats from 2.

Exits from the loop:
- A result of exactly `-1` shows "MECHWARRIOR 2 is unable to locat…" and exits.
- Any other result with low byte `0xff` returns.

Other command lines:
- **`net…`** (`strnicmp`, three characters) loops `NETMECHW.DLL`'s `Launcher` and SimMain.
- **Any other non-empty command line** goes straight to SimMain with no shell. This is
  the developer path that `mech2 play` mirrors.

## Shell parameters (`mw2prm.cfg`)

The shell keeps `0x218` bytes at `0x10061778`.
- **Writing (`FUN_10021782(message, mode, flag, mission)`).** It sets `+0x00`, `+0x04` and
  `+0x08`, builds the command line, records the pilot slot, and then calls:
  - `FUN_100055d0`, which saves the stars;
  - `FUN_10005ac1`, unless the message is `0x414` or `0x402`.
  It then writes the file.
- **Callers.** Leaving to fight (`0x1001bee8`) passes the selected mission
  (`DAT_1005f768`) and exits the shell with `0x401`. Quitting (`0x1001c0df`) passes
  `"exittos"` with message `0x402` and exits with `0x402`. MW2.DLL has no "exittos"
  string, so how SimMain ends that run is not traced.
- **Reading back (`FUN_10021640`, the shell's start).** It returns `+0x04`, `+0x08` and the
  command line, cut at the first character ≤ space. It points `DAT_10087c48` at the pilot,
  restores the stars (`FUN_1000562d`), and posts `0x410` with `+0x00` to resume the menu.

| Offset | Field |
| --- | --- |
| `+0x000` | Shell message to resume |
| `+0x004` | Mode (0/1 campaigns, 2 none) |
| `+0x008` | A byte flag (`DAT_1005f770`) |
| `+0x00c` | 1 when the current star (`DAT_10079760`) is the player's |
| `+0x010` | Player star (`0x10079660`, `0x80` bytes) |
| `+0x090` | Enemy star (`0x100796e0`) |
| `+0x110` | `DAT_1005f148` (reset by message `0x40e`) |
| `+0x114` | `MW2REG.CFG` slot, or -1 |
| `+0x118` | Command line: `<mission> -b=xxxxxxxx.xxx`, `strcpy`'d so a longer old line's tail remains |

**Star records:**
- Header: `+0x04` (2 on the shipped enemy star), `+0x08` slots, `+0x0c` members in use,
  `+0x10` tons per slot.
- Three members of `0x24` bytes: chassis index (`0x10086484`, -1 empty), MEK name[16],
  pilot name[16].
- `FUN_10001d73(player count, members, enemy count, members)` writes `userstar.bwd` from
  the player star and `en01..05star.bwd` from the enemy star. Skipped members are those
  past the count or with chassis < 0.
- The enemy skill row starts at `DAT_1007618c - 2` = 6. `MW2DIF +5` moves it: easy +1,
  hard -1. Each star is one row lower.

The shipped file is a quit (`exittos`). Its player star is one Mad Dog in three 100-ton
slots. Its enemy star has count 0 and three stale members.

**SimMain's parser (`FUN_100373e0`).** It `strtok`s the command line on `" ,"`. A token not
starting with `/` or `-` is the mission (the last one wins). Options are keyed by their
upper-cased second character:

| Option | Effect |
| --- | --- |
| `1[=x]`/`2[=x]` | `DAT_10184320` 1/2, value `DAT_101842e0` |
| `B=x` | `DAT_1017ecb8` (the shell's `-b=`) |
| `C` | Caller flag 0 |
| `D` | Debug (`DAT_10184838`) |
| `E` | `mw2debug.txt` log |
| `F[=n]` | `DAT_1017efb4 = 181 / n`, n default 10; n = 0 divides by zero |
| `G=x` | `DAT_1017ecbc` |
| `J[=x]` | `DAT_1018dbd8`, then as `L` |
| `L` | `DAT_1018dc24` |
| `M` | `FUN_1003a670` and debug |
| `N[=n]` | Network `DAT_101842dc` (default 1) |
| `OE=`/`OF=` | `DAT_1018e91c`/`DAT_1018e918` |
| `P` | `DAT_1018e1a0` |
| `Q` | `FUN_1000d8d0` |
| `R` | `DAT_1017f0b4` |
| `S` | Caller flag 1 cleared |
| `VG[=name]` | `DAT_1008dea0` bit 1, a 12-character name |
| `V=digit` | `DAT_1017d784` |
| `X=F/M/S` | `FUN_10008670(4/1/2)`, then as `M` and `S` |

Any other option raises error 10. `FUN_1003aae0` (given the mission) pads a local copy and
does nothing else.

**Port:**
- `shell_params.{hpp,cpp}`: `decode_shell_params`/`encode_shell_params`,
  `set_shell_command_line`, `shell_command_mission`, `shell_chassis_tons`, `debrief_star`
  and `parse_sim_command_line`.
- `mech2 sim-main <MW2.PRJ> <mw2prm.cfg> [play options]` is MECH2.EXE's hand-over. It plays
  the parsed mission with the player star's first MEK, the shell stars as `userstar.bwd` and
  `en01..05star.bwd`, and `MW2DIF.CFG`'s skill shift.
- `mech2 debrief --params mw2prm.cfg` takes the mode, pilot and underweight star from the
  file.

## Mission results (`mw2msn.cfg`)

SimMain calls `FUN_1000b3d0` as it exits (`0x10009b30`, after `FUN_1000b3b0` stores
`DAT_1017ef94 / 0xb5` seconds in `DAT_1013bcb0`). It writes `0x9d4` bytes for the player
team (`DAT_101807f8`, record `0x1013bdd0 + team * 0x3c0a`):

| Offset | Field |
| --- | --- |
| `+0x00` | `"MW2M"` (`DAT_1017f620`) |
| `+0x04` | Record count |
| `+0x08` | Team `+0x04`: mission start (seconds) |
| `+0x0c` | Team `+0x08`: end (seconds, -1 while running) |
| `+0x10` | Team `+0x38`: 2 success, 3 failure, 4 time exceeded |
| `+0x14` | Up to 48 records of `0x34` bytes |

There is one record per order whose runtime `+0xae` visible flag is set, in order:

| Record | Order runtime | Field |
| --- | --- | --- |
| `+0x00` | `+0x3a == 5` | Succeeded |
| `+0x04` | `+0x3b` (MTBL `+0x2e`) | Priority: 1 primary, 2 secondary, 4 tertiary |
| `+0x08` | `+0xa1` | Start (seconds) |
| `+0x0c` | `+0xa5` | Status time |
| `+0x10` | `+0xaf` | `'M'` mandatory, stored as a dword (`0x1003d8cf`) |
| `+0x14` | `+0xe7` | Objective text, `strcpy`'d |

A text longer than 32 bytes runs into the next record, whose fields then overwrite
it. The shipped `MW2MSN.CFG` is a failed mission (status 3, end 210 s), and its last
text reads "Destroy any ... Targets of Opportunity" past its record. The port's
`native_mission_results`/`encode_mission_results` produce this file, and `mech2 play
--mission-results FILE` writes it on exit. `mission_orders_test` round-trips the
shipped file.

## Mission statistics (`MW2CAR.CFG`)

SimMain keeps 16-bit counters at `DAT_10177e80`. `FUN_10042490` zeroes them as a mission
loads. `0x10009767` sets `+0x1d = 1` and `+0xd2 = -1`. As SimMain exits (`0x10009ae3`),
`FUN_10044580` writes the `0xd6` bytes to `MW2CAR.CFG` through `FUN_1003e4c0`, which opens
with `0x8101` (create, write, binary, no truncate).

Triples are indexed by alliance: `FUN_10019400` for movers, `FUN_10019420` for objects.
Each lists its friendly / enemy / neutral offsets.

| Offsets | Writer | Counter |
| --- | --- | --- |
| `+0x0b/+0x07/+0x09` | `FUN_10016690` | Mechs (object kind 1) the player destroyed |
| `+0x11/+0x0d/+0x0f` | `FUN_100441c0` | Objects the player destroyed (killer `DAT_1018e9a4`) |
| `+0x13` | `FUN_10041510` (`0x10041565`) | Player discharges that pass the round check |
| `+0x19/+0x15/+0x17` | `FUN_100427b0` (`0x10042bb7`) | The player's mech hits |
| `+0x1b` | `FUN_100427b0` | Hits on the player |
| `+0x1d` (byte) | `FUN_10016690` | 1 running; 2 or 4 when the player died in power state 5 (eject/abort), 4 with `DAT_1017ee04` |
| `+0x22/+0x1e/+0x20` | `FUN_10016690` | Destroyed mechs whose object `+0x14` has `0x1400` (seen by the player's sensors) |
| `+0x28/+0x24/+0x26` | `FUN_100441c0` | Objects destroyed by the player's team |
| `+0x2a` | `FUN_10041510` | The player's team's discharges |
| `+0x2c/+0x30/+0x2e` | `FUN_100427b0` | The player's team's mech hits |
| `+0x32` | `FUN_100427b0` | Hits on the player's team |
| `+0x34`, `+0x36` | `FUN_10016690` | Player-team movers destroyed; `+0x36` when still in power state 5 |
| `+0x38/+0x3c/+0x3a`, `+0x3e/+0x42/+0x40` | `FUN_1003d450` | Census of movers and objects at the start |
| `+0x48/+0x44/+0x46` | `FUN_10016690` | Non-mech movers the player destroyed |
| `+0x4e/+0x4a/+0x4c` | `FUN_10016690` | Seen non-mech movers destroyed |
| `+0x50` | `FUN_10032500` | Network mover count |
| `+0x52` | `FUN_10016690` | 8 x 8 kills, `[killer * 8 + victim]`, for movers below 8 |
| `+0xd2` | `FUN_1000a6a0`, `FUN_100343f0` | Network winner (-1 otherwise) |

Notes:
- "The player's team" compares `(&DAT_10113e50)[id] + 8`, so it includes the player.
- `+0x00..+0x06` are never written.
- The shell reads only the first `0x50` bytes (`0x1000f24a`). The shipped 80-byte
  `MW2CAR.CFG` (14 shots, 2 enemy hits) is that prefix.

The port keeps this block in `NativeMissionStats` (`mission_stats.{hpp,cpp}`). It updates
the block where its own destruction, hit and discharge paths run, and only when the native
AI is bound. The original's checks are mirrored:
- `native_destroy_mech`'s first-destruction gate stands in for `FUN_10016690`'s
  `+0x14 & 6`.
- `native_consume_weapon_round` stands in for the `+0x20` round check.

`mech2 play --mission-stats FILE` writes the block.

## Debrief (`MW2SHELL.DLL` `FUN_1000dd8d`)

The shell loads its inputs before the debrief:
- `MW2DIF.CFG`: `0x17` bytes into `DAT_10087f90` (`FUN_100027d0`).
- `MW2CAR.CFG`: its first `0x50` bytes.
- `MW2MSN.CFG`: through `FUN_1000ee5c` into `0x1005ac60`.

It then calls `FUN_1000dd8d(difficulty, stats, results, text)` through `FUN_1000e956`.
The text uses the shell's own escapes: `\n`, `\t`, `\c` centre, and `\g%03d\b%03d`, a
points column at x = 350 whose width comes from `FUN_1001753e`. Scoring, in order:

1. **Completion: 5000**, or 0 if any priority-1 order failed.
2. **Secondary and tertiary orders:** +1500 for each succeeded priority-2 order and
   +500 for each priority-4 order. The lines read "1500 (x*n*)", multiplier first.
3. **Wingman deaths:** −4000 × `+0x34`, only when the result is 2.
4. **Enemy mechs:** 250 × `+0x1e`, shown as "direct `+0x07`, total `+0x1e`".
5. **Enemy vehicles:** 125 × `+0x4a`, shown as `+0x44`/`+0x4a`.
6. **Star underweight:** `(slots × tons per slot − Σ member tonnage) × 25` when positive.
   The star record is `FUN_100059ce(0)` = `0x10079660`, with `+8` slots, `+0x10` tons per
   slot (100), and members of 9 dwords from `+0x14`. Member tonnage comes from the
   chassis table `0x10086490` (stride `0x18`): 20, 30, 35, 50, 55, 60, 65, 65, 70, 75, 80,
   80, 85, 85 and 100 ×4.
7. **Hit percentage:** `+0x15 / +0x13`, or 0 with no shots. Only when the ratio is at
   most 1.0 does it print, adding 750 if the ratio is at least 0.7 (doubles
   `0x10075060`/`68`).
8. **Pilot record (`DAT_10087c48`):** +0x18 gains `+0x1e` and `+0x44`; +0x1c gains
   `+0x15`; +0x20 gains `+0x13`.
9. **Heat tracking:** with `MW2DIF +4` clear, "The Keshik deems it Dishonorable to Alter
   Heat Tracking" and honor 0. Otherwise, on result 2, it prints "Mission Honor" and
   applies the `MW2DIF +5` multiplier: EASY 0.8, MEDIUM 1.0, HARD 1.3, truncated by
   `__ftol`. Any other result keeps the unmultiplied sum.
10. **Altered reality:** `FUN_1000dca0` (byte 0 or 1 equal to 1, or byte 3 zero) gives
    "No Career Advancement with Altered Reality Enabled" and honor 0.
11. **Failure:** result 3 gives "Mission Failed: NO HONOR ACQUIRED" and honor 0.

## Mission return and the career (`FUN_1000f159`)

ShellMain's "sim" return runs `FUN_1000f159(window, mode, ...)`. Modes 0 and 1 are the
two campaigns; mode 2 has no career consequences. In order:
1. It loads `MW2REG.CFG` (`FUN_10020060`), the first `0x50` bytes of `MW2CAR.CFG`, and
   `MW2MSN.CFG` (`FUN_1000ee5c`).
2. Except in mode 2, it snapshots the pilot record to `0x1005b638`.
3. `FUN_1000e956` builds the debrief text:
   - The header `Time\g050Type\g170Objective\g370Status\n\n`.
   - One row per `mw2msn.cfg` record, `%s\g050%s\g170%s\g370%s\n`, sorted by
     `FUN_1000dcf6` (status time ascending, negative last, via the CRT `qsort`):
     - **Time:** `%02d:%02d` minutes:seconds of the status time, or `DNF`.
     - **Type** by priority: 0 Default, 1 Primary, 2 Secondary, 4 Tertiary, 8 Return
       Objective, otherwise Unknown.
     - **Objective:** the text through `FUN_1000e8de`, which turns each run of characters
       ≤ 0x20 into one space.
     - **Status:** Failed or Successful.
   - Then `FUN_1000dd8d`'s lines. On result 2 the honor is added to the pilot's `+0x14`
     (`0x1000edbb`), and `\nCareer Honor:` shows the new total.
4. Except in mode 2:
   - `+0x10` (rank) gains `FUN_1000f075`, capped at 8.
   - On result 2 without altered reality, `+0x0c` (the campaign position) increments.
   - `FUN_100201cc` writes `MW2REG.CFG` ("Error Writing Career File" on failure).

**`FUN_1000f075` (rank gain)** returns the number of succeeded priority-1 orders, and 0
unless all of these hold:
- the pilot's `+0x08` clan is not 2;
- the campaign entry `0x10078bc0[clan][+0x0c]` has its ranked byte set;
- altered reality is off;
- the result is 2;
- `MW2DIF +4` is exactly 1.

**Ranks (`0x10087ae8`):** Mechwarrior, Star Commander, Nova Commander, Star Captain, Nova
Captain, Star Colonel, Nova Colonel, Galaxy Commander, Khan.

**Campaign position:** `+0x0c` ≥ 16 means the campaign is complete (`0x10004da3`), and the
last mission (15) checks rank ≥ 6 (`0x1000736b`).

**Campaign tables (`0x10078bc0`, two pointers):** 16 entries of 9 bytes, `{world*, ranked,
title*}`. The ranked entries are the four "Trial" missions.

| # | Clan 0 | Clan 1 |
| --- | --- | --- |
| 0 | yellSCN1 Pyre Light | pinkSCN1 Silent Thunder |
| 1 | oranSCN1 Flame Tongue | greeSCN1 Arkham Bridge |
| 2 | tealSCN1 Blade Splint | red_SCN1 Mirror Cage |
| 3 | taupSCN1 Temper Edge | fuchSCN1 Bone Machine |
| 4 | **jennSCN1 Trial 1** | **cindSCN1 Trial 1** |
| 5 | sablSCN1 Sable Flame | rustSCN1 Bouk Obelisk |
| 6 | greySCN1 Burning Chrome | umbeSCN1 Umber Wall |
| 7 | browSCN1 Scorching Sand | tan_SCN1 Rogue Chariot |
| 8 | **amy_SCN1 Trial 2** | **heidSCN1 Trial 2** |
| 9 | silvSCN1 Silver Staff | plumSCN1 Plum Wine |
| 10 | aquaSCN1 Aquiline Fire | whitSCN1 Rust Heart |
| 11 | **kim_SCN1 Trial 3** | **jillSCN1 Trial 3** |
| 12 | cyanSCN1 Cold Crescent | puceSCN1 Armor Veil |
| 13 | maroSCN1 Velvet Hammer | blonSCN1 Iron Piston |
| 14 | goldSCN1 Golden Spade | bronSCN1 Bronze Anvil |
| 15 | **irenSCN1 Trial 4** | **marySCN1 Trial 4** |

Clan 0 is Wolf and clan 1 is Jade Falcon. The main menu's hall hotspots post modes 0
(Wolf) and 1 (Jade Falcon), and the mode is the campaign index; see
[shell observations](shell-observations.md#main-menu-fun_10005190).

**`MW2REG.CFG`:** 20 records of `0x3c` bytes at `DAT_1005f260`. A missing file gives empty
records, with slots 10–19 in clan 1. `+0x38` is cleared after every load.

| Offset | Field |
| --- | --- |
| `+0x08` | Clan |
| `+0x0c` | Campaign position |
| `+0x10` | Rank |
| `+0x14` | Career honor |
| `+0x18` | Kills |
| `+0x1c` | Hits |
| `+0x20` | Shots |
| `+0x28` | Name, 16 bytes |

`+0x00`, `+0x04` and `+0x24` are not decoded. In the shipped file every named pilot has a
cleared first name byte ("\0REEBIRTHTOAD", clan 1, position 6, honor 1606), which is how
deleted pilots look.

**Port:**
- `shell_career.{hpp,cpp}`: `decode_career`/`encode_career`, `shell_campaign`,
  `shell_rank_name`, `native_rank_gain`, `native_debrief_objectives` and
  `native_shell_mission_return`. Ties in the objective sort keep file order; the CRT
  `qsort` tie order is not reproduced.
- `mech2 debrief ... --career MW2REG.CFG --pilot N --mode M [--write]` applies and saves
  the return.

`native_debrief` (`debrief.{hpp,cpp}`) reproduces the scoring and lines, without the
column codes. `mech2 debrief mw2msn.cfg mw2car.cfg [--difficulty MW2DIF.CFG] [--star
SLOTS:TONS[:T1,...]]` prints them. `debrief_test` checks the layout, counters and scoring,
and that the shipped trio scores 0 ("Mission Failed").

## BWD chunks `MW2.DLL` handles outside the order runtime

`FUN_1003bb70` compares each chunk tag with the table at `0x1018e7a0`. Mission BWDs
also carry `ORDR`, `PDSC`, `SDSC` and `SUPS`, which it never tests: they are shell
(`MW2SHELL.DLL`) data. Two more chunks matter to the simulation.

**`SCRG` (`0x1003c3dc`, twelve TNJ/TNW training missions).** The payload's object ID
(mapped through `FUN_10040aa0`) names a ground object that follows the viewer.
- **Setup (`FUN_10011950`).** It takes the larger x/z extent of the node's mesh,
  using the raw vertex floats at `+0x1c`/`+0x18`, stride 0x50.
  - With children (node `+4`), the cell (`DAT_1017f7ac`) is
    `((extent >> 14) + 1) * 0x4000`.
  - Without children it uses a third of the extent.
  - The threshold (`DAT_100712f8`) is `(size / 8 + size) / 2`.
- **Per frame (`FUN_10011ad0`, end of `FUN_1002cde0`).** It truncates the camera's x
  and z.
  - A childless node snaps to the camera's cell (`x / size`, `z / size`).
  - A node with children recentres only when the camera is more than the threshold
    from the current origin (`DAT_10071308`/`0c`), rounding half away from zero.
  - On a change, `FUN_1000fec0(node, cell x * size, 0, cell z * size)` moves it.
- **Training missions.** `TNJ1SCRI.BWD` (or `TNW1SCRI`) holds a 3 x 3 grid of
  `TNJ1SCR1.WTB` tiles at 16384 spacing. The mesh extent is 16070, so the cell is
  16384 and the threshold 9216.
- **Port.** `update_scrolling_ground`, called after the camera update.

**`HTXT` (`0x1003bcde`, ten missions' `*PLT1.BWD`).** A C string copied to
`0x10112460`. `FUN_10021110` labels an unidentified installation with it (object
flags `0x100` set, `0x20` clear), copying "Unknown" in first when it is empty. The
shipped texts are "Empty" and "Nothing". Unidentified mechs and navs keep their own
fixed "Unknown" (`0x10181434`, `0x10181410`).

## Shell-written stars (`userstar.bwd`)

34 missions `INCL` the external (-2) document `UserStar`. `MW2SHELL.DLL`'s
`FUN_10001d73` writes it, and `en01star..en05star.bwd`, before each mission.
- **Header (`FUN_10001a14`).** `BWD` (length, largest chunk), `REV` "1.22", and a
  zeroed `0x1c` `DTBL`.
- **Records (`FUN_10001b41`).** One `GPS` per pilot, 0x5a bytes padded to 0x5c by
  `FUN_1000198f`:
  - MEK ID: `FUN_1002acc0(6, name)` when name[5..7] is "std", else -2 (a mech-lab file).
  - Model BWD ID from the 3-letter prefix table at `0x10086484` (frm firemoth ...
    btm btllmstr).
  - Star, leader (first pilot), AI (0 only for the player).
  - AI words from the skill rows at `0x10076130`; row 0 for the user star. Enemy stars
    use `DAT_1007618c - 2` adjusted by MW2DIF.CFG and clamped to 1..8.
  - Nav slot 6, object flags 0x400, and the model, MEK and pilot names.
- **Game directory.** External references read loose files from the game directory.
  The disc ships `USERSTAR.BWD` and `EN00..07STAR.BWD` there, which Proving Grounds
  (`PROVSCN1`) needs. `mech2 play` registers the directory's loose BWDs before writing
  the player's star.
- **Port.** The shipped `EN0xSTAR.BWD` files on the disc are an older 0x64-byte layout.
  `native_shell_star` builds the shell's format, and `mech2 play` writes a
  player-only `userstar.bwd` into the project's loose documents
  (`Project::add_loose_document`), where both BWD walkers find it.


## The loading screen (StartSupanim)

`FUN_10007d10` runs as SimMain starts loading the mission. It formats
`"%c:%s\\%s6.%s"` with the current drive, "launch", a name and "shp". The name is the -B=
picture (DAT_1017ecb8), or "supanm" without one, and "netmech" replaces either in a network
game. If that file is missing, it retries on the CD drive (`FUN_10008450`) before giving up.
The picture's shape 0 is drawn at (0, 0), and its palette (`FUN_1005e33a` into a zeroed
0x300 buffer) becomes the display palette. In a single-player game the -G= animation
(DAT_1017ecbc, default "launch") is loaded too. Its frames are drawn at
x = ftol((x1 - x0) * 0.55) (0x1017b090), y 0: once for driver type 1, otherwise every 0.33 s
from the AIL timer `0x10008090`, which cycles `DAT_1017ecf0` through the shape count.
`0x10008160` stops the timer and frees both files. The shipped LAUNCH folder has a picture
per briefing (LIA*/LJF*/LWO*), plus SUPANM6, NETMECH6 and NETWAIT6. Port:
`render_launch_screen`, shown by `run_playable_sim` before the world loads;
`--launch-screenshot` writes it.
