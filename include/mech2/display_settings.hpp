#pragma once
// Modern display settings (a port extension; MW2.DLL knows 320x200, 640x480 and 1024x768 only).
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace mech2 {

// "WIDTHxHEIGHT" from 320x200 to 7680x4320.
[[nodiscard]] std::optional<std::pair<int, int>> parse_display_resolution(std::string_view text);
[[nodiscard]] std::string format_display_resolution(int width, int height);
// The resolutions the shell's COMBAT VARIABLES screen cycles through, the native ones first.
[[nodiscard]] std::span<const std::pair<int, int>> display_resolution_presets() noexcept;

// MECH2DSP.CFG beside the shell's MW2REG.CFG: "resolution=WxH" and "fullscreen=0|1" lines. The
// defaults are the native 640x480 in a window.
struct DisplaySettings {
    int width{640}, height{480};
    bool fullscreen{false};
    friend bool operator==(const DisplaySettings&, const DisplaySettings&) = default;
};
inline constexpr std::string_view kDisplaySettingsFile = "MECH2DSP.CFG";
[[nodiscard]] DisplaySettings parse_display_settings(std::string_view text);
[[nodiscard]] std::string format_display_settings(const DisplaySettings& settings);
// A missing or unreadable file gives the defaults.
[[nodiscard]] DisplaySettings load_display_settings(const std::filesystem::path& directory);
void save_display_settings(const std::filesystem::path& directory, const DisplaySettings& settings);

} // namespace mech2
