#include "mech2/launcher.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <fstream>
#include <system_error>

namespace mech2 {

namespace {

constexpr std::array<const char*, 3> kRequired{"MW2.PRJ", "DATABASE.MW2", "MW2SHELL.DLL"};

std::filesystem::path environment_path(const char* name) {
    const char* value = std::getenv(name);
    return value && *value ? std::filesystem::path(value) : std::filesystem::path{};
}

} // namespace

std::filesystem::path user_data_directory() {
#if defined(_WIN32)
    const auto root = environment_path("APPDATA");
    return root.empty() ? root : root / "mech2";
#elif defined(__APPLE__)
    const auto home = environment_path("HOME");
    return home.empty() ? home : home / "Library" / "Application Support" / "mech2";
#else
    if (const auto data = environment_path("XDG_DATA_HOME"); !data.empty()) return data / "mech2";
    const auto home = environment_path("HOME");
    return home.empty() ? home : home / ".local" / "share" / "mech2";
#endif
}

std::vector<std::string> missing_game_files(const std::filesystem::path& directory) {
    std::vector<std::string> missing;
    for (const char* name : kRequired) {
        std::error_code error;
        if (!std::filesystem::is_regular_file(directory / name, error)) missing.emplace_back(name);
    }
    return missing;
}

std::optional<std::filesystem::path> find_game_directory(std::span<const std::filesystem::path> candidates) {
    for (const auto& candidate : candidates) {
        if (candidate.empty()) continue;
        std::error_code error;
        if (!std::filesystem::is_directory(candidate, error)) continue;
        if (missing_game_files(candidate).empty()) return candidate;
        std::vector<std::filesystem::path> inside;
        for (const auto& entry : std::filesystem::directory_iterator(candidate, error))
            if (entry.is_directory(error)) inside.push_back(entry.path());
        std::sort(inside.begin(), inside.end());
        for (const auto& folder : inside)
            if (missing_game_files(folder).empty()) return folder;
    }
    return std::nullopt;
}

std::vector<std::filesystem::path> game_directory_candidates(const std::filesystem::path& program,
    const std::filesystem::path& data, const char* environment) {
    std::vector<std::filesystem::path> candidates;
    if (environment && *environment) candidates.emplace_back(environment);
    if (!data.empty()) {
        std::string remembered;
        if (std::ifstream in(data / "gamedir.txt"); in && std::getline(in, remembered)) {
            while (!remembered.empty() && (remembered.back() == '\r' || remembered.back() == '\n')) remembered.pop_back();
            if (!remembered.empty()) candidates.emplace_back(remembered);
        }
    }
    if (!program.empty()) {
        candidates.push_back(program / "game");
        candidates.push_back(program);
    }
    if (!data.empty()) candidates.push_back(data / "game");
    return candidates;
}

std::optional<LaunchFolders> choose_launch_folders(const std::filesystem::path& program,
    const std::filesystem::path& data, const char* environment, const std::optional<std::filesystem::path>& named) {
    if (data.empty()) return std::nullopt;
    std::error_code error;
    std::filesystem::create_directories(data / "save", error);
    std::filesystem::create_directories(data / "game", error);
    std::optional<std::filesystem::path> game;
    if (named) {
        const std::array<std::filesystem::path, 1> only{*named};
        game = find_game_directory(only);
        if (game) {
            const auto absolute = std::filesystem::absolute(*game, error);
            std::ofstream(data / "gamedir.txt") << (error ? *game : absolute).string() << '\n';
        }
    } else {
        const auto candidates = game_directory_candidates(program, data, environment);
        game = find_game_directory(candidates);
    }
    if (!game) return std::nullopt;
    return LaunchFolders{*game, data / "save"};
}

std::string missing_game_message(const std::filesystem::path& data) {
    // Broken into short lines by hand: SDL's message boxes do not wrap.
    std::string text = "The MechWarrior 2 game files were not found.\n\n"
                       "This program is an engine only. It needs your own copy of the\n"
                       "ATI 3D Rage edition: the game's folder, the one that holds\n";
    for (std::size_t i = 0; i < kRequired.size(); ++i)
        text += std::string(i == 0 ? "" : i + 1 == kRequired.size() ? " and " : ", ") + kRequired[i];
    text += ".\n\nCopy that folder's contents into\n\n    " + (data / "game").string() + "\n\nand start again.";
    return text;
}

} // namespace mech2
