#include "mech2/display_settings.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <iostream>

using namespace mech2;

namespace {
void check(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}
} // namespace

int main() {
    check(parse_display_resolution("3840x2160") == std::pair{3840, 2160}, "WIDTHxHEIGHT parses");
    check(parse_display_resolution("1920X1080") == std::pair{1920, 1080}, "an upper-case X parses");
    check(!parse_display_resolution("1920") && !parse_display_resolution("1920x") && !parse_display_resolution("x1080") &&
          !parse_display_resolution("1920x1080p") && !parse_display_resolution("100x100") &&
          !parse_display_resolution("9000x5000"), "malformed and out-of-range sizes are rejected");
    check(format_display_resolution(2560, 1440) == "2560x1440", "the format reads back");
    const auto presets = display_resolution_presets();
    check(presets.front() == std::pair{640, 480} && presets[1] == std::pair{1024, 768}, "the native sizes come first");
    check(std::find(presets.begin(), presets.end(), std::pair{1920, 1080}) != presets.end() &&
          std::find(presets.begin(), presets.end(), std::pair{3840, 2160}) != presets.end(), "1080p and 4K are offered");
    check(parse_display_settings("") == DisplaySettings{}, "an empty file keeps 640x480 in a window");
    const DisplaySettings chosen{3840, 2160, true};
    check(parse_display_settings(format_display_settings(chosen)) == chosen, "the file round-trips");
    check(parse_display_settings("resolution=bad\r\nfullscreen=1\r\n") == DisplaySettings{640, 480, true},
          "a bad resolution keeps the default; CRLF lines read");
    const auto directory = std::filesystem::temp_directory_path() / "mech2-display-settings-test";
    std::filesystem::remove_all(directory);
    std::filesystem::create_directories(directory);
    check(load_display_settings(directory) == DisplaySettings{}, "a missing file gives the defaults");
    save_display_settings(directory, chosen);
    check(load_display_settings(directory) == chosen, "a saved file loads back");
    std::filesystem::remove_all(directory);
    std::cout << "display settings test passed\n";
}
