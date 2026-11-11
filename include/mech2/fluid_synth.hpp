#pragma once

#include "mech2/shell_music.hpp"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

namespace mech2 {

// A General MIDI SoundFont for the shell's music: $MECH2_SOUNDFONT, else the first .sf2 /
// .sf3 in the game directory, the per-user folder (launcher.hpp), /usr/share/soundfonts,
// /usr/share/sounds/sf2 or /usr/local/share/soundfonts. Empty when there is none.
[[nodiscard]] std::filesystem::path find_soundfont(const std::filesystem::path& game_directory);

// FluidSynth over `soundfont` at `rate` Hz; nullptr when this build has no FluidSynth or the
// SoundFont does not load. `note` says what happened.
[[nodiscard]] std::unique_ptr<MidiSynth> make_fluid_synth(const std::filesystem::path& soundfont, std::uint32_t rate,
    std::string& note);

} // namespace mech2
