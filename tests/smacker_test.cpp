// Asset-gated: every shipped Smacker video (SMK\*.SMK) decodes frame by frame, and its
// DPCM audio is a waveform rather than noise. Also checks the shell shapes' VFX_shape_colors.
#include "mech2/hud2d.hpp"
#include "mech2/mpack.hpp"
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

void lzss() {
    // Flags 0b11111011: two literals, a reference to window 0 of length 3, five literals.
    const std::vector<std::uint8_t> packed{0xfb, 'a', 'b', 0x00, 0x00, 'c', 'd', 'e', 'f', 'g'};
    check(mpack_unpack(packed, 10) == std::vector<std::uint8_t>{'a', 'b', 'a', 'b', 'a', 'c', 'd', 'e', 'f', 'g'},
        "FUN_1001dbd0 LZSS: overlapping reference from window 0");
    check(mpack_unpack(packed, 4).size() == 4, "a reference stops at the unpacked size");
    std::cout << "[PASS] MPack LZSS\n";
}

int main(int argc, char** argv) {
    lzss();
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

    // DATABASE.MW2: 105 entries; IDs 1-5 and 9-24 are packed 640x480 PCX screens.
    const MPackDatabase database(read(directory / "DATABASE.MW2"));
    check(database.size() == 105, "DATABASE.MW2 has 105 entries");
    std::size_t screens = 0;
    for (std::int32_t id = 1; id <= 24; ++id) {
        if (id >= 6 && id <= 8) continue;
        const auto image = decode_pcx(database.unpack(id));
        check(image.width == 640 && image.height == 480, "DATABASE.MW2 screen " + std::to_string(id));
        ++screens;
    }
    check(screens == 21, "21 packed screens");
    check(std::string(database.raw(6).begin(), database.raw(6).begin() + 4) == "1.10", "ID 6 is stored VFX shapes");
    const auto music = database.unpack(34);
    check(std::string(music.begin() + 8, music.begin() + 12) == "XDIR", "ID 34 is XMIDI");
    check(std::string(database.raw(105).begin(), database.raw(105).begin() + 4) == "RIFF", "ID 105 is a WAV");
    const MPackDatabase archive(read(directory / "ARCHJF.MW2"));
    const auto record = archive.raw(1);
    check(archive.size() == 87 && std::string(reinterpret_cast<const char*>(record.data()) + 2) == "Archive Holoprojector",
        "ARCHJF.MW2 holds stored archive records");
    std::cout << "[PASS] MPack databases\n";
    return 0;
}
