// Asset-gated: every shipped Smacker video (SMK\*.SMK) decodes frame by frame, and its
// DPCM audio is a waveform rather than noise. Also checks the shell shapes' VFX_shape_colors.
#include "mech2/hud2d.hpp"
#include "mech2/mpack.hpp"
#include "mech2/shell_ui.hpp"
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

    // The main menu (FUN_10005190/FUN_100052a5): three hotspots and their actions.
    const ShellMainMenu menu(database);
    check(menu.hotspots().size() == 3, "the main menu builds three of 0x10077eb8's four hotspots");
    check(shell_hotspot_at(menu.hotspots(), 219, 294) == 0 && shell_hotspot_at(menu.hotspots(), 426, 419) == 0 &&
        shell_hotspot_at(menu.hotspots(), 218, 294) == -1, "FUN_100046d1 rectangles are inclusive");
    const auto trials = menu.click(320, 350), wolf = menu.click(500, 300), falcon = menu.click(100, 300);
    check(trials && trials->message == 0x40d && trials->mode == 2, "Trials of Grievance: 0x40d, mode 2");
    check(wolf && wolf->message == 0x415 && wolf->mode == 0, "Wolf Clan Hall: 0x415, mode 0");
    check(falcon && falcon->message == 0x415 && falcon->mode == 1, "Jade Falcon Clan Hall: 0x415, mode 1");
    check(!menu.click(320, 460), "no EXIT hotspot is built");
    const auto idle = menu.render(-1, -1), hover = menu.render(320, 350);
    std::size_t label = 0;
    for (std::size_t i = 0; i < idle.pixels.size(); ++i)
        if (idle.pixels[i] != hover.pixels[i]) {
            check(hover.pixels[i] == 6, "the hover label is drawn in palette index 6");
            ++label;
        }
    check(label > 100, "hovering draws the centred label");
    std::cout << "[PASS] Shell main menu\n";

    // ShellWindowProc: Jade Falcon hall -> 0x415 landing movie -> (key) 0x407 registration
    // video -> (click) 0x412, not ported yet.
    ShellRunner shell(directory);
    shell.post(0x40e);
    shell.step(0, -1, -1, false);
    check(shell.screen() == 0x40e && !shell.movie(), "the shell starts at the main menu");
    shell.step(0, 100, 300, true);
    check(shell.screen() == 0x415 && shell.mode() == 1 && shell.movie() &&
        shell.movie()->video().frame_count() == 692, "the Jade Falcon hall plays mjfland");
    shell.step(1000, 100, 300, false);
    shell.step(0, 100, 300, false, true);
    check(shell.screen() == 0x407 && shell.movie() && shell.movie()->next() == 0x412, "a key skips to ajfrgstr");
    for (int i = 0; i < 200 && shell.movie(); ++i) shell.step(10, -1, -1, false);
    check(shell.screen() == 0x412 && shell.stopped(), "the registration video ends at 0x412");
    std::cout << "[PASS] Shell message flow\n";
    return 0;
}
