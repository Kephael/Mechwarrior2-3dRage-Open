The engine only: these packages contain no game data. To play you need your own copy of
MechWarrior 2: 31st Century Combat, ATI 3D Rage edition: the folder that holds `MW2.PRJ`,
`DATABASE.MW2` and `MW2SHELL.DLL`. The first start says where to copy it.

| Package | For |
|---|---|
| `mech2-@VERSION@-windows-x86_64.zip` | Windows, x86-64. Unzip it anywhere and run `mech2w.exe`. |
| `mech2-@VERSION@-macos-arm64.dmg` | Macs with Apple Silicon. |
| `mech2-@VERSION@-macos-x86_64.dmg` | Intel Macs. It also runs on Apple Silicon under Rosetta. |

- The Mac app is not notarized: the first time, right-click `Mech2.app` and choose Open, or
  allow it under System Settings > Privacy & Security. It needs macOS 15 or later.
- On Apple Silicon `long double` has 64 bits rather than the x87's 80, so the arm64 build's
  simulation rounds some steps differently from the original's. The x86_64 builds keep the
  80 bits.
- No SoundFont is included, so the menu music is silent until you put an `.sf2` or `.sf3`
  file in the folder beside `game`, or set `MECH2_SOUNDFONT` to one.

`README.txt` in each package has the rest. The packages are built and tested by the `ci`
workflow from the tagged commit.
