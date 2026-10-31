#pragma once
// The in-game menu's port settings (a port extension): MAIN MENU > Graphics gains Resolution and
// Display, and MAIN MENU a Controls page. The menu holds choice indexes; this keeps them in step
// with the DisplaySettings and ControlSettings that the window, MECH2DSP.CFG and MECH2CTL.CFG use.
#include "mech2/display_settings.hpp"
#include "mech2/modern_controls.hpp"
#include "mech2/native_menu.hpp"

#include <optional>
#include <utility>
#include <vector>

namespace mech2 {

struct PortMenuSettings {
    DisplaySettings display;
    ControlSettings controls;
    friend bool operator==(const PortMenuSettings&, const PortMenuSettings&) = default;
};
// The resolutions the menu steps through, with `current` first when it is not a preset.
[[nodiscard]] std::vector<std::pair<int, int>> port_menu_resolutions(const DisplaySettings& current);
// Turns the port's rows on and seeds their labels and values (the getters read them from
// `engine` as each page opens).
void bind_port_menu(NativeOverlayState& menu, const PortMenuSettings& settings);
// The settings after the menu's setters ran (Accept on a page holding them), given the ones it
// was bound with; nothing when none ran or they changed nothing.
[[nodiscard]] std::optional<PortMenuSettings> take_port_menu_changes(NativeOverlayState& menu,
    const PortMenuSettings& current);

} // namespace mech2
