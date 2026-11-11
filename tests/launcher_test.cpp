// The packaged start's folder choice (src/launcher.cpp).
#include "mech2/launcher.hpp"

#include <array>
#include <cassert>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>

namespace fs = std::filesystem;

namespace {

void touch(const fs::path& path) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << 'x';
}

void make_game(const fs::path& folder) {
    for (const char* name : {"MW2.PRJ", "DATABASE.MW2", "MW2SHELL.DLL"}) touch(folder / name);
}

} // namespace

int main() {
    const fs::path root = fs::temp_directory_path() / ("mech2_launcher_test_" + std::to_string(std::rand()));
    fs::remove_all(root);
    const fs::path program = root / "program", data = root / "data";
    fs::create_directories(program);

    // A folder is the game when it holds the three files the shell opens.
    assert(mech2::missing_game_files(root / "nowhere").size() == 3);
    touch(root / "partial" / "MW2.PRJ");
    const auto missing = mech2::missing_game_files(root / "partial");
    assert(missing.size() == 2 && missing[0] == "DATABASE.MW2" && missing[1] == "MW2SHELL.DLL");

    // Nothing anywhere: no folders, but the per-user tree now exists for the player to fill.
    assert(!mech2::choose_launch_folders(program, data, nullptr, std::nullopt));
    assert(fs::is_directory(data / "game") && fs::is_directory(data / "save"));
    const auto message = mech2::missing_game_message(data);
    assert(message.find((data / "game").string()) != std::string::npos);
    assert(message.find("MW2.PRJ") != std::string::npos);

    // The per-user game folder, and a copied folder one level inside it.
    make_game(data / "game" / "MECH2");
    auto folders = mech2::choose_launch_folders(program, data, nullptr, std::nullopt);
    assert(folders && folders->game == data / "game" / "MECH2" && folders->save == data / "save");
    make_game(data / "game");
    folders = mech2::choose_launch_folders(program, data, nullptr, std::nullopt);
    assert(folders && folders->game == data / "game");

    // The order: beside the program before the per-user folder, "game" before the folder itself.
    make_game(program);
    folders = mech2::choose_launch_folders(program, data, nullptr, std::nullopt);
    assert(folders && folders->game == program);
    make_game(program / "game");
    folders = mech2::choose_launch_folders(program, data, nullptr, std::nullopt);
    assert(folders && folders->game == program / "game");

    // A named folder wins, is remembered, and a remembered one is found on a bare start.
    make_game(root / "named");
    const auto named = (root / "named").string();
    folders = mech2::choose_launch_folders(program, data, nullptr, root / "named");
    assert(folders && folders->game == root / "named");
    folders = mech2::choose_launch_folders(program, data, nullptr, std::nullopt);
    assert(folders && folders->game == root / "named");
    // A named folder without the game is refused and does not replace the remembered one.
    assert(!mech2::choose_launch_folders(program, data, nullptr, root / "partial"));
    folders = mech2::choose_launch_folders(program, data, nullptr, std::nullopt);
    assert(folders && folders->game == root / "named");

    // The environment comes first of all; one that does not hold the game is passed over.
    make_game(root / "env");
    const auto env = (root / "env").string();
    folders = mech2::choose_launch_folders(program, data, env.c_str(), std::nullopt);
    assert(folders && folders->game == root / "env");
    const auto wrong = (root / "partial").string();
    folders = mech2::choose_launch_folders(program, data, wrong.c_str(), std::nullopt);
    assert(folders && folders->game == root / "named");

    // A remembered folder that has gone is passed over too.
    fs::remove_all(root / "named");
    folders = mech2::choose_launch_folders(program, data, nullptr, std::nullopt);
    assert(folders && folders->game == program / "game");

    // No per-user folder at all (no HOME or APPDATA): nothing to start with.
    assert(!mech2::choose_launch_folders(program, {}, nullptr, std::nullopt));

    assert(!mech2::user_data_directory().empty() && mech2::user_data_directory().filename() == "mech2");

    fs::remove_all(root);
    std::cout << "launcher_test passed\n";
    return 0;
}
