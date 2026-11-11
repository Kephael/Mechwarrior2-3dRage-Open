mech2: a reconstruction of the MechWarrior 2 (ATI 3D Rage edition) engine
=========================================================================

This package holds the engine only. It contains no game data. To play you need
your own copy of MechWarrior 2: 31st Century Combat, ATI 3D Rage edition: the
installed game's folder (or the CD's), the one that holds MW2.PRJ, DATABASE.MW2
and MW2SHELL.DLL.

Starting
--------
Windows: run mech2w.exe.
macOS:   open Mech2.app. The app is not signed by a registered developer, so
         the first time right-click it and choose Open, or allow it under
         System Settings > Privacy & Security.

The first start tells you where the game files go and offers to open that
folder:

    Windows  %APPDATA%\mech2\game
    macOS    ~/Library/Application Support/mech2/game

Copy the contents of your game folder there (the folder itself also works) and
start again. Other places the program looks, in order: the folder named by the
MECH2_GAME_DIR environment variable, a folder you once named on the command
line ("mech2 run <folder>", which is remembered), and a "game" folder beside
the program.

Your pilots, settings and key bindings are kept beside it in "save", and the
last run's output in "mech2.log". Nothing is written to the game folder.

Music
-----
The menus' music is MIDI and needs a General MIDI SoundFont, which this package
does not include. Put any .sf2 or .sf3 file in the folder above (beside "game"
and "save"), or set MECH2_SOUNDFONT to its path. Without one the music is
silent; everything else works.

Display and controls
--------------------
Options > Combat Variables in the menus sets the resolution, fullscreen and the
control scheme (modern keyboard and mouse by default). Esc in a mission opens
the same settings. The game draws with Vulkan when a driver is present and in
software otherwise.

Command line
------------
mech2.exe (Windows) and Mech2.app/Contents/MacOS/Mech2 (macOS) are also the
project's command-line tool: run them with --help.

Bundled libraries
-----------------
The libraries shipped with the program (SDL, FluidSynth, the Vulkan loader and
what they load) are other projects' work under their own licences; see the
"licenses" folder (Contents/Resources/licenses in the app).
