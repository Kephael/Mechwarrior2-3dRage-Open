#pragma once

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

// The packaged game's start (a port extension; MECH2.EXE was started from its own folder).
// A double-clicked program gets no arguments, so it looks for the player's own copy of the
// game in a few fixed places and keeps its saves in a per-user folder.
namespace mech2 {

// The per-user folder: %APPDATA%\mech2 on Windows, ~/Library/Application Support/mech2 on
// macOS, $XDG_DATA_HOME/mech2 (~/.local/share/mech2) elsewhere. Empty when the environment
// names none.
[[nodiscard]] std::filesystem::path user_data_directory();

// The files the shell cannot start without that `directory` lacks: MW2.PRJ, DATABASE.MW2
// and MW2SHELL.DLL (its dialogs), by the names the port opens them with.
[[nodiscard]] std::vector<std::string> missing_game_files(const std::filesystem::path& directory);

// The first candidate that holds the game, or the first folder inside one that does (a
// copied "MECH2" folder). Candidates are tried in order.
[[nodiscard]] std::optional<std::filesystem::path> find_game_directory(std::span<const std::filesystem::path> candidates);

struct LaunchFolders {
    std::filesystem::path game; // The player's copy of the game.
    std::filesystem::path save; // Pilots, settings and the mission hand-over files.
};

// Where a start with no named folder looks, in order: MECH2_GAME_DIR, the folder
// `data/gamedir.txt` remembers, `program/game`, `program`, `data/game`. `program` is the
// folder of the executable (a bundle's Resources on macOS).
[[nodiscard]] std::vector<std::filesystem::path> game_directory_candidates(const std::filesystem::path& program,
    const std::filesystem::path& data, const char* environment);

// The folders for a start: `named` when it holds the game (and it is then remembered in
// `data/gamedir.txt`), else the first candidate. The save folder is `data/save`, created.
// nullopt when no candidate holds the game.
[[nodiscard]] std::optional<LaunchFolders> choose_launch_folders(const std::filesystem::path& program,
    const std::filesystem::path& data, const char* environment, const std::optional<std::filesystem::path>& named);

// What the player is told when the game is not found: the folder to copy it into.
[[nodiscard]] std::string missing_game_message(const std::filesystem::path& data);

} // namespace mech2
