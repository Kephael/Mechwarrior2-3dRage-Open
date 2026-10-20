// Asset-gated: every shipped Smacker video (SMK\*.SMK) decodes frame by frame, and its
// DPCM audio is a waveform rather than noise. Also checks the shell shapes' VFX_shape_colors.
#include "mech2/hud2d.hpp"
#include "mech2/smacker.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <array>
#include <string>
#include <vector>

using namespace mech2;

namespace {

void check(bool condition, const std::string& message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}

std::vector<std::uint8_t> read(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cout << "smacker test skipped (no game directory)\n";
        return 0;
    }
    const std::filesystem::path directory = argv[1];
    std::size_t videos = 0, frames = 0, with_audio = 0;
    for (const auto& entry : std::filesystem::directory_iterator(directory / "SMK")) {
        if (entry.path().extension() != ".SMK") continue;
        const auto name = entry.path().filename().string();
        SmackerVideo video(read(entry.path()));
        SmackerFrame frame;
        std::uint32_t decoded = 0;
        std::array<bool, 256> colours{};
        std::vector<double> samples;
        const auto& track = video.audio_tracks()[0];
        // The five full-screen movies (M*.SMK, 900-2300 frames) are sampled: their first
        // 120 frames keep the unoptimized sanitizer build fast.
        const std::uint32_t limit = name[0] == 'M' ? std::min<std::uint32_t>(120, video.frame_count()) : video.frame_count();
        while (decoded < limit && video.next(frame)) {
            ++decoded;
            check(frame.pixels.size() == static_cast<std::size_t>(video.width()) * video.height(), name + " frame size");
            for (const auto p : frame.pixels) colours[p] = true;
            if (!track.present) continue;
            if (track.sixteen_bit)
                for (std::size_t i = 0; i + 1 < frame.audio[0].size(); i += 2)
                    samples.push_back(static_cast<std::int16_t>(frame.audio[0][i] | frame.audio[0][i + 1] << 8));
            else
                for (const auto s : frame.audio[0]) samples.push_back(s - 128.0);
        }
        check(decoded == limit, name + " decodes its frames");
        check(std::count(colours.begin(), colours.end(), true) > 1, name + " is not a single colour");
        if (track.present) {
            ++with_audio;
            check(!samples.empty(), name + " has audio");
            const std::size_t channels = track.stereo ? 2 : 1;
            double energy = 0, step = 0;
            for (std::size_t i = 0; i < samples.size(); ++i) {
                energy += samples[i] * samples[i];
                if (i >= channels) step += std::fabs(samples[i] - samples[i - channels]);
            }
            const double rms = std::sqrt(energy / static_cast<double>(samples.size()));
            // Mis-decoded DPCM is noise, whose mean step exceeds its RMS.
            check(rms > 0 && step / static_cast<double>(samples.size()) < rms, name + " audio is a waveform");
        }
        ++videos;
        frames += decoded;
    }
    check(videos == 140 && with_audio == 24, "140 videos, 24 with audio");
    std::cout << "[PASS] " << videos << " Smacker videos, " << frames << " frames\n";

    // LAUNCH\*6.SHP: one 640x480 picture with its own VFX_shape_colors.
    const auto table = parse_vfx_shape_table(read(directory / "LAUNCH" / "LIABJAR6.SHP"));
    check(table.shapes.size() == 1 && table.shapes[0].width == 640 && table.shapes[0].height == 480 &&
        table.shapes[0].colors.size() == 250, "LIABJAR6.SHP picture and colours");
    Palette palette{};
    apply_vfx_shape_colors(palette, table.shapes[0]);
    const auto& first = table.shapes[0].colors[1];
    check(palette.colors[first.index].r == ((first.r & 0x3f) << 2), "VFX_shape_colors are 6-bit");
    std::cout << "[PASS] VFX_shape_colors\n";
    return 0;
}
