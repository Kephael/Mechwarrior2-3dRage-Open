#include "mech2/display_settings.hpp"

#include <array>
#include <charconv>
#include <fstream>
#include <iterator>
#include <sstream>
#include <tuple>

namespace mech2 {

std::optional<std::pair<int, int>> parse_display_resolution(std::string_view text) {
    const auto x = text.find_first_of("xX");
    if (x == std::string_view::npos) return std::nullopt;
    int width = 0, height = 0;
    const auto w = std::from_chars(text.data(), text.data() + x, width);
    const auto h = std::from_chars(text.data() + x + 1, text.data() + text.size(), height);
    if (w.ec != std::errc{} || w.ptr != text.data() + x || h.ec != std::errc{} || h.ptr != text.data() + text.size())
        return std::nullopt;
    if (width < 320 || height < 200 || width > 7680 || height > 4320) return std::nullopt;
    return std::pair{width, height};
}

std::string format_display_resolution(int width, int height) {
    return std::to_string(width) + "x" + std::to_string(height);
}

std::span<const std::pair<int, int>> display_resolution_presets() noexcept {
    static constexpr std::array<std::pair<int, int>, 11> presets{{
        {640, 480}, {1024, 768}, {800, 600}, {1280, 720}, {1280, 960}, {1600, 900}, {1600, 1200},
        {1920, 1080}, {2560, 1440}, {3440, 1440}, {3840, 2160}}};
    return presets;
}

DisplaySettings parse_display_settings(std::string_view text) {
    DisplaySettings settings;
    std::istringstream in{std::string(text)};
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const auto equals = line.find('=');
        if (equals == std::string::npos) continue;
        const auto key = std::string_view(line).substr(0, equals);
        const auto value = std::string_view(line).substr(equals + 1);
        if (key == "resolution") {
            if (const auto size = parse_display_resolution(value)) std::tie(settings.width, settings.height) = *size;
        } else if (key == "fullscreen") {
            settings.fullscreen = value == "1";
        }
    }
    return settings;
}

std::string format_display_settings(const DisplaySettings& settings) {
    return "resolution=" + format_display_resolution(settings.width, settings.height) +
        "\nfullscreen=" + (settings.fullscreen ? "1" : "0") + "\n";
}

DisplaySettings load_display_settings(const std::filesystem::path& directory) {
    std::ifstream in(directory / kDisplaySettingsFile, std::ios::binary);
    if (!in) return {};
    const std::string text((std::istreambuf_iterator<char>(in)), {});
    return parse_display_settings(text);
}

void save_display_settings(const std::filesystem::path& directory, const DisplaySettings& settings) {
    std::ofstream(directory / kDisplaySettingsFile, std::ios::binary) << format_display_settings(settings);
}

} // namespace mech2
