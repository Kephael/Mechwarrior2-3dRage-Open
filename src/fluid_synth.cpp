#include "mech2/fluid_synth.hpp"
#include "mech2/launcher.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <vector>

#ifdef MECH2_HAS_FLUIDSYNTH
#include <fluidsynth.h>
#endif

namespace mech2 {

std::filesystem::path find_soundfont(const std::filesystem::path& game_directory) {
    if (const char* env = std::getenv("MECH2_SOUNDFONT"); env && *env && std::filesystem::exists(env)) return env;
    // The per-user folder is where a packaged game's player can drop one (launcher.hpp).
    for (const auto& folder : {game_directory, user_data_directory(), std::filesystem::path("/usr/share/soundfonts"),
             std::filesystem::path("/usr/share/sounds/sf2"), std::filesystem::path("/usr/local/share/soundfonts")}) {
        if (folder.empty()) continue;
        std::error_code error;
        std::vector<std::filesystem::path> found;
        for (const auto& file : std::filesystem::directory_iterator(folder, error)) {
            auto ext = file.path().extension().string();
            for (auto& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (ext == ".sf2" || ext == ".sf3") found.push_back(file.path());
        }
        std::sort(found.begin(), found.end());
        if (!found.empty()) return found.front();
    }
    return {};
}

#ifdef MECH2_HAS_FLUIDSYNTH

namespace {

class FluidSynth final : public MidiSynth {
public:
    FluidSynth(fluid_settings_t* settings, fluid_synth_t* synth) : settings_(settings), synth_(synth) {}
    ~FluidSynth() override {
        delete_fluid_synth(synth_);
        delete_fluid_settings(settings_);
    }
    FluidSynth(const FluidSynth&) = delete;
    FluidSynth& operator=(const FluidSynth&) = delete;

    void event(std::uint8_t status, std::uint8_t a, std::uint8_t b) override {
        const int channel = status & 0x0f;
        switch (status & 0xf0) {
        case 0x80: fluid_synth_noteoff(synth_, channel, a); break;
        case 0x90: fluid_synth_noteon(synth_, channel, a, b); break;
        case 0xa0: fluid_synth_key_pressure(synth_, channel, a, b); break;
        case 0xb0: fluid_synth_cc(synth_, channel, a, b); break;
        case 0xc0: fluid_synth_program_change(synth_, channel, a); break;
        case 0xd0: fluid_synth_channel_pressure(synth_, channel, a); break;
        case 0xe0: fluid_synth_pitch_bend(synth_, channel, a | b << 7); break;
        default: break;
        }
    }

    void render(std::span<float> out, std::uint32_t) override {
        left_.assign(out.size(), 0.0f);
        right_.assign(out.size(), 0.0f);
        fluid_synth_write_float(synth_, static_cast<int>(out.size()), left_.data(), 0, 1, right_.data(), 0, 1);
        for (std::size_t i = 0; i < out.size(); ++i) out[i] += (left_[i] + right_[i]) * 0.5f * 32767.0f;
    }

private:
    fluid_settings_t* settings_;
    fluid_synth_t* synth_;
    std::vector<float> left_, right_;
};

} // namespace

std::unique_ptr<MidiSynth> make_fluid_synth(const std::filesystem::path& soundfont, std::uint32_t rate, std::string& note) {
    if (soundfont.empty()) {
        note = "no SoundFont found (set MECH2_SOUNDFONT); the music is silent";
        return nullptr;
    }
    auto* settings = new_fluid_settings();
    fluid_settings_setnum(settings, "synth.sample-rate", static_cast<double>(rate));
    // The MIDI-to-wave balance was the sound card mixer's; FluidSynth's 0.2 leaves the music
    // (CC 7 at 50/127, about -20 dB) far under the samples, so the port takes 1.0.
    fluid_settings_setnum(settings, "synth.gain", 1.0);
    auto* synth = new_fluid_synth(settings);
    if (!synth || fluid_synth_sfload(synth, soundfont.string().c_str(), 1) == FLUID_FAILED) {
        if (synth) delete_fluid_synth(synth);
        delete_fluid_settings(settings);
        note = "FluidSynth could not load " + soundfont.string();
        return nullptr;
    }
    note = "music through FluidSynth with " + soundfont.string();
    return std::make_unique<FluidSynth>(settings, synth);
}

#else

std::unique_ptr<MidiSynth> make_fluid_synth(const std::filesystem::path&, std::uint32_t, std::string& note) {
    note = "this build has no FluidSynth; the music is silent";
    return nullptr;
}

#endif

} // namespace mech2
