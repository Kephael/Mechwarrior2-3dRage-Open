#include "mech2/port_menu.hpp"

#include <algorithm>
#include <array>
#include <string>
#include <tuple>

namespace mech2 {
namespace {

using S = NativeMenuSetting;
constexpr auto slot(S setting) noexcept { return static_cast<std::size_t>(setting); }
constexpr std::array kPortSettings{S::Resolution, S::DisplayMode, S::Controls, S::MouseSensitivity, S::InvertMouse,
    S::ThrottleDecay, S::WeaponGroupsByKind, S::MouseTurnsLegs};

template <class T>
std::int32_t index_of(const std::vector<T>& values, const T& value) {
    return static_cast<std::int32_t>(std::find(values.begin(), values.end(), value) - values.begin());
}

} // namespace

std::vector<std::pair<int, int>> port_menu_resolutions(const DisplaySettings& current) {
    const auto presets = display_resolution_presets();
    std::vector<std::pair<int, int>> out(presets.begin(), presets.end());
    const std::pair size{current.width, current.height};
    if (std::find(out.begin(), out.end(), size) == out.end()) out.insert(out.begin(), size);
    return out;
}

void bind_port_menu(NativeOverlayState& menu, const PortMenuSettings& settings) {
    menu.port_settings = true;
    auto& labels = menu.choice_labels;
    const auto resolutions = port_menu_resolutions(settings.display);
    labels[slot(S::Resolution)].clear();
    for (const auto& [w, h] : resolutions) labels[slot(S::Resolution)].push_back(format_display_resolution(w, h));
    labels[slot(S::DisplayMode)] = {"Window", "Fullscreen"};
    labels[slot(S::Controls)] = {"Classic", "Modern"};
    const auto sensitivities = modern_mouse_sensitivities(settings.controls.mouse_sensitivity);
    labels[slot(S::MouseSensitivity)].clear();
    for (const auto value : sensitivities) labels[slot(S::MouseSensitivity)].push_back(format_mouse_sensitivity(value));
    auto& engine = menu.engine;
    engine[slot(S::Resolution)] = index_of(resolutions, std::pair{settings.display.width, settings.display.height});
    engine[slot(S::DisplayMode)] = settings.display.fullscreen ? 1 : 0;
    engine[slot(S::Controls)] = settings.controls.scheme == ControlScheme::Modern ? 1 : 0;
    engine[slot(S::MouseSensitivity)] = index_of(sensitivities, settings.controls.mouse_sensitivity);
    engine[slot(S::InvertMouse)] = settings.controls.invert_mouse ? 1 : 0;
    engine[slot(S::ThrottleDecay)] = settings.controls.throttle_decay ? 1 : 0;
    engine[slot(S::WeaponGroupsByKind)] = settings.controls.weapon_groups_by_type ? 1 : 0;
    engine[slot(S::MouseTurnsLegs)] = settings.controls.mouse_turns_legs ? 1 : 0;
}

std::optional<PortMenuSettings> take_port_menu_changes(NativeOverlayState& menu, const PortMenuSettings& current) {
    std::uint32_t mask = 0;
    for (const auto setting : kPortSettings) mask |= 1u << slot(setting);
    if ((menu.written & mask) == 0) return std::nullopt;
    const auto written = menu.written;
    menu.written &= ~mask;
    // Only the accepted page's rows: the others may show state that is not to be saved (the
    // viewer keeps Throttle Decay on what Keypad + last left).
    const auto taken = [&](S setting) { return (written & (1u << slot(setting))) != 0; };
    const auto value = [&](S setting) { return menu.engine[slot(setting)]; };
    PortMenuSettings next = current;
    if (taken(S::Resolution))
        std::tie(next.display.width, next.display.height) =
            port_menu_resolutions(current.display)[static_cast<std::size_t>(value(S::Resolution))];
    if (taken(S::DisplayMode)) next.display.fullscreen = value(S::DisplayMode) != 0;
    if (taken(S::Controls)) next.controls.scheme = value(S::Controls) != 0 ? ControlScheme::Modern : ControlScheme::Classic;
    if (taken(S::MouseSensitivity))
        next.controls.mouse_sensitivity =
            modern_mouse_sensitivities(current.controls.mouse_sensitivity)[static_cast<std::size_t>(value(S::MouseSensitivity))];
    if (taken(S::InvertMouse)) next.controls.invert_mouse = value(S::InvertMouse) != 0;
    if (taken(S::ThrottleDecay)) next.controls.throttle_decay = value(S::ThrottleDecay) != 0;
    if (taken(S::WeaponGroupsByKind)) next.controls.weapon_groups_by_type = value(S::WeaponGroupsByKind) != 0;
    if (taken(S::MouseTurnsLegs)) next.controls.mouse_turns_legs = value(S::MouseTurnsLegs) != 0;
    if (next == current) return std::nullopt;
    bind_port_menu(menu, next); // A custom size or sensitivity may have left the choices.
    return next;
}

} // namespace mech2
