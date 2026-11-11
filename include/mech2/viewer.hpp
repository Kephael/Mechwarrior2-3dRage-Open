#pragma once
#include "mech2/input.hpp"
#include "mech2/modern_controls.hpp"
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <vector>
#include <string>

namespace mech2 {
class Project;
struct Entry;
struct ViewerOptions {
    std::optional<std::string> resource;
    bool ai_pilot{}; // Simulation::set_ai_pilot: the native AI flies the player (test harness).
    std::string player_formation, other_formation; // SimMain's -OF= / -OE= (FUN_100408e0).
    // A screenshot renders once with no window or display server and exits.
    std::optional<std::filesystem::path> screenshot;
    int width{960};
    int height{720};
    std::size_t representation{0};
    // 0 = wireframe, 1 = shaded, 2 = shaded + wireframe overlay
    int render_mode{1};
    bool show_hud{false};
    bool jumpjets{false}; // Headless play harness: hold vertical jets.
    std::vector<CommandId> commands; // Headless play harness: dispatched before the first tick.
    bool night_vision{false}; // Headless play harness: press INFRARED before the first tick.
    // Network play over the in-process loopback transport (NativeLoopbackNetwork): the player
    // is slot 0 (master) and a scripted remote is slot 1. MW2NET.CFG is read when present.
    bool network_loopback{false};
    std::string typed;  // Headless play harness: native keys typed after the commands.
    bool send{false};   // Headless play harness: Enter after `typed`.
    std::vector<std::int32_t> keys; // Headless play harness: native key codes for the menu, after the commands.
    bool debug{false};        // DAT_10184838 debug mode (FREEEYE_VIEW, TRACK_NEXT/PREV).
    // INPUT.MAP to load instead of the game directory's (the GIDDI .std files still apply).
    std::optional<std::filesystem::path> input_map;
    // The player's model from the mission's player GPS record (+2, FUN_1003bb70); its MGDF
    // gives the physics. Null: the MEK's chassis (MECH.MTB) as `play` names it.
    const Entry* player_model{};
    // SimMain's mw2snd.cfg (0x3c bytes, 0x10009112) and mw2dif.cfg (0x17, 0x100092e8); empty
    // when absent (the shipped defaults then apply).
    std::vector<std::uint8_t> sound_config, difficulty_config;
    // Headless play harness: keyboard controls (INPUT.MAP names such as "Equal") held for the
    // whole run; with any held, the native input poller drives the controls.
    std::vector<std::string> held;
    // Headless comparison runs: "<seconds> <down|up|tap> <SDL key name>" lines replayed against
    // simulation time through the native keyboard (key down, then key up with its key word), and
    // a screenshot plus a telemetry line every `shot_interval` seconds into `shot_dir`.
    std::optional<std::filesystem::path> input_script;
    // Interactive loop test hooks: leave after this many wall-clock seconds and print
    // "realtime: wall=... game_ticks=... passes=... clamped=... lost=..." (the game clock
    // against the real one, and the time the 0.5 s pass clamp dropped), and sleep this long
    // after each rendered frame to emulate a slow renderer.
    std::optional<double> run_seconds;
    int frame_stall_ms{};
    // The cockpit renderer: "software" draws directly; "replay" defers the frame through the
    // reference backend (bit-identical by construction, for testing the deferral); "vulkan"
    // draws the triangles on the GPU. "auto": Vulkan for the interactive window when it
    // initialises, software otherwise (screenshots and comparisons stay on the reference).
    std::string renderer{"auto"};
    // Modern displays (a port extension): square pixels on frames that are not 4:3 and the HUD
    // drawn scaled from a native mode (CockpitRenderOptions::modern_display). On for the
    // interactive window and for --resolution; native frames are unchanged either way.
    bool modern_display{false};
    // A desktop-sized borderless window. The frame renders at `width` x `height` when
    // `fixed_size` is set (--resolution), else at the window's size, and is scaled to the
    // screen with its aspect kept.
    bool fullscreen{false};
    bool fixed_size{false};
    // Modern keyboard and mouse controls (ModernControls, a port extension) when the scheme is
    // Modern: the interactive window captures the mouse, and a headless input script may also
    // move it ("<seconds> move DX DY", "<seconds> wheel N", mouse buttons by ModernInput name).
    // Classic keeps INPUT.MAP and GAMEKEY.MAP alone.
    ControlSettings controls{ControlScheme::Classic};
    // Where the in-game menu's Resolution, Display and Controls rows save what they change
    // (MECH2DSP.CFG and MECH2CTL.CFG): the shell's save directory for its missions; without it
    // they last for the run. The rows themselves come with modern displays in the window.
    std::optional<std::filesystem::path> settings_directory;
    // Control options came from the command line: the Controls rows then last for the run, and
    // MECH2CTL.CFG stays as the shell saved it.
    bool controls_for_run{};
    std::optional<std::filesystem::path> shot_dir;
    float shot_interval{5.0f};
    // Headless runs: simulated seconds per update (9.05 game ticks at 0.05). The original
    // updates once per rendered frame, about 5 ticks at its 35 fps under Wine.
    float step_seconds{0.05f};
    // Headless play harness: write the native mix (11025 Hz, 8-bit stereo) of every tick here;
    // each tick presents the audio requests as SimMain does once per update.
    std::optional<std::filesystem::path> audio_wav;
    // mw2msn.cfg written as the run ends (FUN_1000b3d0, called as SimMain exits).
    std::optional<std::filesystem::path> mission_results;
    // FUN_10030ce0 at exit: mw2snd.cfg written back with the in-game menu's changes.
    std::optional<std::filesystem::path> sound_config_out;
    // DUMP_GIF (CTRL+P, FUN_1003e680) writes mw2NNNN.888 here; the current directory when unset,
    // as the original's is the game's.
    std::optional<std::filesystem::path> image_dump_dir;
    // The Sky / Ground / Filter registry values (FUN_10008fd0 reads them, default 1; the menu
    // setters 0x100639d0 / 0x10063a40 / 0x10063aa0 save them as they run).
    std::optional<std::filesystem::path> graphics_registry;
    // FUN_10007d10's loading screen: SimMain's -B= picture and -G= animation (LAUNCH\<name>6.SHP);
    // --launch-screenshot writes it as a BMP.
    std::string launch_picture, launch_animation;
    std::optional<std::filesystem::path> launch_screenshot;
    // MW2CAR.CFG statistics written as the run ends (FUN_10044580).
    std::optional<std::filesystem::path> mission_stats;
    // Directory holding loose game files such as SKYGND.PAR (the MW2.PRJ directory).
    std::optional<std::filesystem::path> game_directory;
};
// A new inspection frontend for recovered geometry, not the original renderer.
// Project must remain alive throughout this call. Throws on SDL or asset errors.
int run_viewer(const Project& project, const ViewerOptions& options = {});
// Static assembled BWD hierarchy in its initial pose, with material/lighting preview.
int run_scene_viewer(const Project& project, const Entry& entry, const ViewerOptions& options = {});
// Interactive / headless playable combat simulation loop with 3D world rendering,
// 2D cockpit/HUD overlay, AI units, projectiles, and SDL2 audio mixer callback.
int run_playable_sim(const Project& project, const Entry& world_entry, const Entry& mek_entry,
                     const ViewerOptions& options = {}, int max_ticks = 60, bool fire = true);
class ShellRunner;
// The ported shell in a 640 x 480 window, from main menu on, until the window closes.
void run_shell(ShellRunner& shell);
// The packaged start (launcher.hpp). The folder of the executable, or a macOS bundle's
// Resources; empty when SDL cannot tell.
[[nodiscard]] std::filesystem::path program_directory();
// "The game files were not found": `text` with a button that opens `folder` in the file
// manager, where the player is to copy them.
void missing_game_dialog(const std::string& text, const std::filesystem::path& folder);
// An error for a player who started the program without a console.
void error_dialog(const std::string& text);

} // namespace mech2
