// Asset-gated: every shipped Smacker video (SMK\*.SMK) decodes frame by frame, and its
// DPCM audio is a waveform rather than noise. Also checks the shell shapes' VFX_shape_colors.
#include "mech2/hud2d.hpp"
#include "mech2/mpack.hpp"
#include "mech2/shell_ui.hpp"
#include "mech2/assets.hpp"
#include "mech2/mission_orders.hpp"
#include "mech2/mission_stats.hpp"
#include "mech2/smacker.hpp"
#include "mech2/xmidi.hpp"
#include "mech2/shell_controls.hpp"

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
    // video -> 0x412 registry. Saves go to a scratch directory, never the game's.
    const auto flow_save = std::filesystem::temp_directory_path() / "mech2-shell-flow";
    std::filesystem::create_directories(flow_save);
    ShellRunner shell(directory, flow_save);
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
    check(shell.screen() == 0x412 && shell.registry(), "the registration video ends at the registry");
    std::filesystem::remove_all(flow_save);
    std::cout << "[PASS] Shell message flow\n";

    // The registry (0x412): a new pilot, ACCEPT, and a veteran's LAUNCH OLD MISSION.
    const auto save = std::filesystem::temp_directory_path() / "mech2-shell-test";
    std::filesystem::remove_all(save);
    std::filesystem::create_directories(save);
    // The scripted screens below run without QuickTips or the registration choice; the
    // QuickTips test turns them on in a save directory of its own.
    std::ofstream(save / "MW2SHELL.REG") << "QuickTips=0\nShowDialog=0\n";
    const auto to_registry = [&](ShellRunner& runner) {
        runner.post(0x40e);
        runner.step(0, -1, -1, false);
        runner.step(0, 500, 300, true);              // Wolf Clan Hall
        runner.step(0, -1, -1, false, true);          // skip mwoland
        for (int i = 0; i < 200 && runner.movie(); ++i) runner.step(10, -1, -1, false);
        check(runner.screen() == 0x412 && runner.registry(), "the Wolf registry opens");
    };
    {
        ShellRunner runner(directory, save);
        to_registry(runner);
        check(!runner.registry()->current() && !runner.registry()->enabled(11), "no pilot: ACCEPT is disabled");
        runner.step(0, 100, 100, true);               // An empty first row starts name entry.
        for (const char c : std::string("tester")) runner.type(c);
        runner.type('\r');
        auto* pilot = runner.registry()->current();
        check(pilot && std::string(pilot->name.data()) == "TESTER" && pilot->honor >= 1000 && pilot->honor <= 2000 &&
            pilot->exists == 1 && pilot->selected == 1, "a new pilot: upper-cased, honor 1000-2000");
        check(runner.registry()->enabled(11) && !runner.registry()->enabled(13), "ACCEPT on, LAUNCH OLD MISSION off");
        runner.step(0, 340, 460, true);               // ACCEPT
        check(runner.screen() == 0x407 && runner.flag() == 1, "ACCEPT enters the hall with the flag set");
        const auto saved = decode_career(read(save / "MW2REG.CFG"));
        check(std::string(saved[0].name.data()) == "TESTER", "leaving the registry writes MW2REG.CFG");
    }
    // FUN_10002c19's message box: dialog 0x80 for two buttons, the line in the middle slot.
    {
        ShellRunner runner(directory, save);
        to_registry(runner);
        runner.step(0, 121, 460, true);               // DELETE MECHWARRIOR
        const auto* box = runner.message();
        check(box && box->yes_no() && box->lines()[1] == "Terminate MechWarrior?" && box->lines()[0].empty(),
            "DELETE asks through the Yes/No dialog");
        check(box->window().x == 188 && box->window().y == 146, "the dialog sits at (125, 90) dialog units");
        runner.step(0, 50, 50, true);                 // Outside the buttons: still modal.
        check(runner.message() != nullptr, "the box is modal");
        runner.step(0, 360, 270, true);               // No
        check(!runner.message() && runner.registry()->current() && runner.registry()->current()->exists,
            "No keeps the pilot");
        runner.step(0, 121, 460, true);
        runner.type('\x1b');                          // IDCANCEL: ignored.
        check(runner.message() != nullptr, "Escape does not close it");
        runner.type('y');                             // The &Yes mnemonic
        check(!runner.message() && !runner.registry()->current(), "Yes deletes");
        const ShellMessageBox ok("Your 'Mech has been|selected for you.|Prepare for Trial!#Ok",
            parse_vfx_font(MPackDatabase(read(directory / "DATABASE.MW2")).raw(0x20)));
        check(!ok.yes_no() && ok.lines()[2] == "Prepare for Trial!" && ok.key('\r') == 0 && !ok.key('y'),
            "dialog 0x81: three lines and OK");
        // MS Sans Serif 8 (Wine's sserife.fon or Windows'), when installed: 13 pixels high,
        // dialog base units 6 x 13.
        if (const auto sans = find_ms_sans_serif(directory, 8)) {
            check(sans->face == "MS Sans Serif" && sans->points == 8 && sans->height == 13 && sans->average_width() == 6,
                "MS Sans Serif 8: 13 pixels, 6-pixel base unit");
            const ShellMessageBox drawn("Are you Sure?#Yes|No",
                parse_vfx_font(MPackDatabase(read(directory / "DATABASE.MW2")).raw(0x20)), {}, sans);
            check(drawn.system_font() && drawn.window().w == 264 && drawn.window().h == 162, "the 0x80 dialog's size");
            std::cout << "  message box font: MS Sans Serif " << sans->points << '\n';
        } else std::cout << "  message box font: none installed (shell font fallback)\n";
        ShellRunner quitting(directory, save);
        quitting.post(0x40e);
        quitting.step(0, -1, -1, false);
        quitting.flee();
        check(quitting.message() && quitting.message()->lines()[1] == "Embrace cowardice?", "Flee to Windows asks first");
        quitting.type('\r');
        const auto params = decode_shell_params(read(save / "mw2prm.cfg"));
        check(quitting.quit() && params.message == 0x402 && shell_command_mission(params) == "exittos",
            "Yes writes the exittos hand-over");
    }
    {
        auto pilots = decode_career(read(save / "MW2REG.CFG"));
        pilots[0].mission = 9;
        const auto bytes = encode_career(pilots);
        std::ofstream(save / "MW2REG.CFG", std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
        ShellRunner runner(directory, save);
        to_registry(runner);
        check(runner.registry()->current() && runner.registry()->enabled(13), "a veteran can LAUNCH OLD MISSION");
        runner.step(0, 468, 415, true);               // LAUNCH OLD MISSION
        runner.step(0, 468, 300, true);               // Row 8: Trial 2
        check(runner.screen() == 0x410 && runner.launch() && runner.mission() == "amy_SCN1" &&
            runner.launch()->message == 0x412, "Trial 2 hands amy_SCN1 over, resuming at the registry");
        const auto params = decode_shell_params(read(save / "mw2prm.cfg"));
        check(shell_command_mission(params) == "amy_SCN1" && params.pilot == 0, "mw2prm.cfg names the mission and pilot");
    }
    // The hall (0x407, flag set): Wolf's READY ROOM posts 0x411 at once; Jade Falcon's
    // plays its doors first; the holoprojector clip ends in 0x40b.
    const auto run_until = [&](ShellRunner& runner, std::uint32_t screen) {
        for (int i = 0; i < 3000 && runner.screen() != screen; ++i) runner.step(10, -1, -1, false);
        return runner.screen() == screen;
    };
    const auto to_hall = [&](ShellRunner& runner, int hall_x) {
        runner.post(0x40e);
        runner.step(0, -1, -1, false);
        runner.step(0, hall_x, 300, true);
        runner.step(0, -1, -1, false, true);
        check(run_until(runner, 0x412), "the registry opens");
        if (!runner.registry()->current()) {
            runner.step(0, 100, 100, true);
            for (const char c : std::string("hall")) runner.type(c);
            runner.type('\r');
        }
        runner.step(0, 340, 460, true);              // ACCEPT
        check(runner.screen() == 0x407 && runner.flag() == 1, "ACCEPT opens the hall");
    };
    // Options > Cockpit Controls: giddi\config00.cpc becomes the disc's INPUT.MAP (FUN_1000bfab).
    {
        auto config = decode_control_config(read(directory / "GIDDI" / "CONFIG00.CPC"));
        check(config.name() == "Default Config" && config.devices[0].kind() == "keyboard" && config.devices[1].kind() == "mouse",
            "CONFIG00.CPC: the default keyboard and mouse");
        check(encode_control_config(config) == read(directory / "GIDDI" / "CONFIG00.CPC"), "a .CPC re-encodes byte for byte");
        const auto devices = giddi_devices();
        attach_cockpit_devices(config, devices);
        const auto map = cockpit_input_map(config, devices);
        const auto disc = read(directory / "INPUT.MAP");
        std::string expected;
        for (const auto c : disc) if (c != '\r') expected += static_cast<char>(c);
        check(map.ok && map.text == expected, "FUN_1000bfab writes the shipped INPUT.MAP");
        // Joysticks (FUN_10046a66, FUN_10047ab1): the class from the OEM name or the caps.
        check(giddi_joystick_class({"Microsoft SideWinder 3D Pro", 0, 0}) == "sidewind" &&
            giddi_joystick_class({"", 0x33, 8}) == "sidewind" && giddi_joystick_class({"", 0x31, 4}) == "fltstick" &&
            giddi_joystick_class({"", 0x32, 4}) == "tmaster" && giddi_joystick_class({"Tracker", 1, 2}) == "tracker" &&
            giddi_joystick_class({"Xbox Controller", 0x3f, 11}) == "joystick", "joystick classes");
        const std::vector<GiddiJoystick> pads{{"Xbox Controller", 0x3f, 11}, {"", 0x11, 2}};
        const auto with_pads = giddi_devices(pads);
        check(with_pads.size() == 4 && with_pads[2].name == "joystick1" && with_pads[2].display == "Xbox Controller" &&
            with_pads[2].axes.size() == 6 && with_pads[2].buttons.size() == 15 && with_pads[2].buttons[11] == "HatUp" &&
            with_pads[3].display == "Joystick 2" && with_pads[3].axes == std::vector<std::string>{"Down/Up", "Left/Right", "Throttle"} &&
            with_pads[3].buttons.size() == 6, "joystick devices follow their caps");
        auto stick_config = decode_control_config(read(directory / "GIDDI" / "JOYSTICK.CPC"));
        attach_cockpit_devices(stick_config, with_pads);
        const auto stick_map = cockpit_input_map(stick_config, with_pads);
        check(stick_map.ok && stick_map.text.find("joystick1\t") != std::string::npos, "JOYSTICK.CPC binds joystick1");
        // The editor (FUN_1000d62f): ACCEPT on the device page writes input.map in the save directory.
        {
            // FUN_1001ac40: the ready room's grid1 holds its last frame, then grid2 loops in slot 0.
            const MPackDatabase rooms(read(directory / "DATABASE.MW2"));
            for (const int mode : {0, 1}) {
                ShellReadyRoom room(rooms, directory, mode, 0, false, 7);
                check(room.grid() && room.grid()->flags() == 0x44, "the ready room opens grid1");
                for (int i = 0; i < 600 && room.grid()->flags() != 0x48; ++i) (void)room.advance(50.0);
                check(room.grid()->flags() == 0x48 && room.grid()->playing(), "grid2 follows grid1 (flags 0x48)");
                for (int i = 0; i < 600; ++i) (void)room.advance(50.0);
                check(room.grid()->playing(), "grid2 loops");
            }
        }
        const auto cc_save = std::filesystem::temp_directory_path() / "mech2-shell-controls";
        std::filesystem::remove_all(cc_save);
        std::filesystem::create_directories(cc_save);
        const MPackDatabase database(read(directory / "DATABASE.MW2"));
        const auto dll = read(directory / "MW2SHELL.DLL");
        ShellCockpitControls editor(database, directory, cc_save, dll);
        check(editor.page() == 0 && editor.used(0) && editor.used(1) && editor.config().name() == "Default Config",
            "Cockpit Controls loads config00 with the keyboard and mouse");
        const auto find = [&](const std::string& label) {
            for (const auto& c : editor.cells())
                if (c.text == label) return std::pair{c.x + 2, c.y + 2};
            return std::pair{-1, -1};
        };
        auto [ax, ay] = find("ACCEPT");
        const auto accepted = editor.click(ax, ay);
        std::string written;
        for (const auto ch : read(cc_save / "input.map")) written += static_cast<char>(ch);
        check(accepted.close && accepted.notice == "Cockpit Control Configured.#Ok" && written == expected &&
            std::filesystem::exists(cc_save / "giddi" / "config00.cpc"), "ACCEPT writes the same input.map and config00.cpc");
        // CUSTOM CONFIGURATION: the target reticle row takes the mouse's right button.
        ShellCockpitControls custom(database, directory, cc_save, dll);
        auto [cx, cy] = find("CUSTOM CONFIGURATION");
        (void)custom.click(cx, cy);
        check(custom.page() == 1, "CUSTOM CONFIGURATION opens the grid");
        const auto find2 = [&](const std::string& label) {
            for (const auto& c : custom.cells())
                if (c.text == label && c.clickable) return std::pair{c.x + 2, c.y + 2};
            return std::pair{-1, -1};
        };
        auto [rx, ry] = find2("mouse MiddleBtn");      // Target Reticle's control cell
        (void)custom.click(rx, ry);
        auto [bx, by] = find2("Right button");
        (void)custom.click(bx, by);
        check(custom.row(26).device == 1 && custom.row(26).control == 2, "a button click binds the chosen row");
        auto [ex, ey] = find2("ACCEPT CONFIG AND EXIT");
        const auto done = custom.click(ex, ey);
        std::string map2;
        for (const auto ch : read(cc_save / "input.map")) map2 += static_cast<char>(ch);
        check(done.close && map2.find("target_reticle {\n\t+ mouse\tRightBtn\n}") != std::string::npos,
            "and ACCEPT CONFIG AND EXIT writes it");
        std::filesystem::remove_all(cc_save);
        if (map.text != expected) {
            std::size_t at = 0;
            while (at < map.text.size() && at < expected.size() && map.text[at] == expected[at]) ++at;
            std::cout << "  differs at " << at << ": ours [" << map.text.substr(at > 40 ? at - 40 : 0, 120) << "] disc ["
                      << expected.substr(at > 40 ? at - 40 : 0, 120) << "]\n";
        }
    }
    // The shell's music: DATABASE XMIDIs 34..73, unpacked as FUN_1001cb3c does (FUN_1001dbd0).
    {
        const MPackDatabase database(read(directory / "DATABASE.MW2"));
        bool all = true;
        std::size_t notes = 0;
        for (std::int32_t id = 34; id <= 73; ++id) {
            const auto song = parse_xmidi(database.unpack(id));
            int balance = 0;
            for (const auto& e : song.events) {
                if ((e.status & 0xf0) == 0x90) ++balance, ++notes;
                if ((e.status & 0xf0) == 0x80) --balance;
            }
            if (song.events.empty() || balance != 0 || song.length == 0) all = false;
            if (id == 60) {
                const auto smf = xmidi_to_smf(song);
                check(smf.size() > 22 && std::equal(smf.begin(), smf.begin() + 4, "MThd"), "an SMF of song 60");
                std::cout << "  song 60: " << song.events.size() << " events, " << song.length / 120.0 << " s\n";
            }
        }
        check(all && notes > 1000, "the 40 XMIDIs parse with matched notes");
        // FUN_1001cb3c's tables, and the sequence through a synth that records.
        check(shell_music_for(0x407, 0) == 60 && shell_music_for(0x407, 1) == 63 && shell_music_for(0x40d, 2) == 59 &&
            shell_music_for(0x414, 1) == 65 && shell_music_for(0x40e, 0) == 0 && !shell_music_for(0x409, 0),
            "the music tables");
        struct Recorder : MidiSynth {
            std::vector<XmidiEvent>* log;
            explicit Recorder(std::vector<XmidiEvent>* l) : log(l) {}
            void event(std::uint8_t s, std::uint8_t a, std::uint8_t b) override { log->push_back({0, s, a, b}); }
            void render(std::span<float>, std::uint32_t) override {}
        };
        std::vector<XmidiEvent> heard;
        ShellMusic music;
        music.set_synth(std::make_unique<Recorder>(&heard));
        XmidiSequence tiny;
        tiny.events = {{0, 0xb0, 7, 127}, {0, 0x90, 60, 100}, {60, 0x80, 60, 0}};
        tiny.length = 120;
        music.play(1, tiny);
        heard.clear();
        std::vector<float> second(ShellSound::kRate, 0.0f);
        music.render(second, ShellSound::kRate);
        const auto notes_on = std::count_if(heard.begin(), heard.end(), [](const XmidiEvent& e) { return e.status == 0x90; });
        check(notes_on == 2 && heard[0].status == 0xb0 && heard[0].data2 == 127 * 63 / 127,
            "a second of a one-second sequence plays it twice, its volume at 63/127");
        ShellRunner runner(directory, save);
        std::vector<XmidiEvent> hall;
        runner.music().set_synth(std::make_unique<Recorder>(&hall));
        runner.post(0x407);
        runner.step(0, -1, -1, false);
        const auto log = runner.take_log();
        check(std::find(log.begin(), log.end(), "music 60") != log.end() && runner.music().playing() == 60,
            "the Wolf hall plays song 60");
        runner.step(4000, -1, -1, false);                 // Its first note is at 3.08 s
        check(std::any_of(hall.begin(), hall.end(), [](const XmidiEvent& e) { return (e.status & 0xf0) == 0x90; }),
            "and its notes reach the synth");
    }
    // The shell's samples (AIL through waveOut): DATABASE WAVs, and the main menu's 0x68
    // then 0x4a, fading in a step per 500 ticks (FUN_100052a5).
    {
        const MPackDatabase database(read(directory / "DATABASE.MW2"));
        const auto intro = decode_shell_wav(database.raw(0x68)); // LIST before fmt
        const auto loop = decode_shell_wav(database.raw(0x4a));
        check(intro.rate > 0 && !intro.samples.empty() && loop.rate == 11025 && !loop.samples.empty(),
            "DATABASE WAVs decode");
        ShellRunner runner(directory, save);
        runner.sound_output(true);
        runner.post(0x40e);
        runner.step(0, -1, -1, false);
        const auto has = [](const std::vector<std::string>& log, const std::string& line) {
            return std::find(log.begin(), log.end(), line) != log.end();
        };
        check(has(runner.take_log(), "sound 104"), "the main menu plays 0x68");
        const double intro_ms = 1000.0 * static_cast<double>(intro.samples.size()) / intro.rate;
        for (double t = 0; t < intro_ms + 50; t += 10) runner.step(10, -1, -1, false);
        check(has(runner.take_log(), "sound 74"), "then loops 0x4a");
        const auto pcm = runner.take_sound();
        check(pcm.size() > static_cast<std::size_t>(intro_ms * ShellSound::kRate / 1000.0) &&
            std::any_of(pcm.begin(), pcm.end(), [](std::int16_t v) { return v != 0; }), "the mix is heard");
    }
    // QuickTips (DAT_100896e4) and the registration choice (dialogs 0x65 / 0x66).
    {
        const auto tips_save = std::filesystem::temp_directory_path() / "mech2-shell-tips";
        std::filesystem::remove_all(tips_save);
        std::filesystem::create_directories(tips_save);
        std::filesystem::copy_file(save / "MW2REG.CFG", tips_save / "MW2REG.CFG");
        ShellRunner runner(directory, tips_save);
        check(runner.quick_tips(), "QuickTips start on (FUN_1001d052's default)");
        const auto press = [&](int id) { // The click may close the dialog: find the spot first.
            std::optional<ShellDialog::Rect> at;
            for (const auto& c : runner.dialog()->controls())
                if (c.id == id) at = c.rect;
            if (at) runner.step(300, at->x + at->w / 2, at->y + at->h / 2, true);
        };
        runner.post(0x40e);
        runner.step(0, -1, -1, false);
        runner.step(0, 500, 300, true);              // Wolf Clan Hall
        runner.step(0, -1, -1, false, true);
        check(run_until(runner, 0x412), "the registry opens");
        runner.step(10, -1, -1, false);
        const auto* welcome = runner.dialog();
        check(welcome && welcome->id() == 0x66 && welcome->title() == "SIBKO IDENTITY REGISTRATION - CLAN WOLF" &&
            welcome->checked(1000) && !welcome->checked(1001), "the registry asks first (dialog 0x66)");
        press(1001);                                  // Play without QuickTips
        check(!runner.quick_tips() && !runner.dialog()->checked(1000), "the choice is exclusive and takes effect");
        press(1);                                     // OK
        check(!runner.dialog(), "OK ends it");
        std::string reg;
        std::getline(std::ifstream(tips_save / "MW2SHELL.REG"), reg);
        check(reg == "QuickTips=0", "and MW2SHELL.REG keeps it");
        runner.set_quick_tips(true);
        runner.post(0x414, 0x407);                    // Training from the hall
        for (int i = 0; i < 3000 && !runner.dialog(); ++i) runner.step(10, -1, -1, false);
        check(runner.dialog() && runner.dialog()->id() == 0x68 && runner.training()->courses_open(),
            "training's QuickTip waits for the courses (dialog 0x68)");
        press(1);
        check(!runner.dialog(), "OK closes the tip");
        // The Clan menu's QuickTips item (0x9c72) and Options' Movie Playback (0x9c96).
        const auto& bar = runner.menu_bar();
        check(bar.popups().size() == 3 && bar.popups()[0].text == "&Clan" && bar.popups()[0].items[2].id == 0x9c72,
            "MENU 0x68: Clan, Options, Help");
        const auto centre = [](const ShellMenuBar::Box& b) { return std::pair{b.x + b.w / 2, b.y + b.h / 2}; };
        auto [cx, cy] = centre(bar.bar_box(0));
        check(runner.menu_click(cx, cy) && bar.open() == 0, "a click on Clan opens it");
        std::tie(cx, cy) = centre(bar.item_box(0, 2));
        check(runner.menu_click(cx, cy) && bar.open() == -1 && !runner.quick_tips(), "QuickTips turns them off");
        std::tie(cx, cy) = centre(bar.bar_box(1));
        runner.menu_click(cx, cy);
        std::tie(cx, cy) = centre(bar.item_box(1, 2));
        runner.menu_click(cx, cy);
        check(runner.dialog() && runner.dialog()->id() == 0x8a && runner.dialog()->checked(1000),
            "Movie Playback opens dialog 0x8a at 320 x 200");
        press(1001);
        press(1);
        check(!runner.dialog() && !runner.little_movies(), "and OK takes the stretched size");
        check(!runner.menu_click(300, 300), "the menu leaves the game's clicks alone");
        // Options > Combat Variables (FUN_100028ca).
        runner.menu_click(centre(bar.bar_box(1)).first, centre(bar.bar_box(1)).second);
        runner.menu_click(centre(bar.item_box(1, 0)).first, centre(bar.item_box(1, 0)).second);
        const auto* combat = runner.combat_variables();
        check(combat != nullptr, "Combat Variables opens");
        const auto level = combat->value(ShellCombatVariables::rows()[0]);
        runner.step(300, 443, 225, true);             // DIFFICULTY
        check(combat->value(ShellCombatVariables::rows()[0]) == (level + 1) % 3, "a click steps the level");
        runner.step(300, 350, 138, true);             // The music slider's left end
        check(combat->value(ShellCombatVariables::rows()[10]) == 0, "the music slider takes the click's place");
        // The port's display rows (MECH2DSP.CFG): RESOLUTION steps through the presets and
        // DISPLAY toggles fullscreen.
        check(combat->display() == DisplaySettings{}, "the display settings start at 640x480 in a window");
        runner.step(300, 443, ShellCombatVariables::kResolutionRowY + 5, true);
        check(combat->display().width == 1024 && combat->display().height == 768, "RESOLUTION steps to 1024x768");
        runner.step(300, 443, ShellCombatVariables::kDisplayRowY + 5, true);
        check(combat->display().fullscreen, "DISPLAY turns fullscreen on");
        // CONTROLS (MECH2CTL.CFG): the modern controls unless the file says otherwise.
        check(combat->controls() == ControlScheme::Modern, "the controls start modern");
        runner.step(300, 443, ShellCombatVariables::kControlsRowY + 5, true);
        check(combat->controls() == ControlScheme::Classic, "CONTROLS switches to the original's");
        const auto heat = combat->value(ShellCombatVariables::rows()[1]);
        runner.step(300, 443, ShellCombatVariables::kControlsRowY - 3, true);
        check(combat->controls() == ControlScheme::Classic && combat->value(ShellCombatVariables::rows()[1]) == !heat,
              "HEAT TRACKING keeps its band");
        runner.step(300, 443, ShellCombatVariables::kControlsRowY - 3, true);
        runner.right_click(443, ShellCombatVariables::kControlsRowY - 3);
        check(!runner.combat_variables() && std::filesystem::exists(tips_save / "MW2SND.CFG") &&
            std::filesystem::exists(tips_save / "MW2DIF.CFG"), "a right click saves MW2SND.CFG and MW2DIF.CFG");
        check(load_display_settings(tips_save) == DisplaySettings{1024, 768, true} &&
              runner.display_settings() == DisplaySettings{1024, 768, true}, "and MECH2DSP.CFG with the display settings");
        check(load_control_settings(tips_save / kControlSettingsFile).scheme == ControlScheme::Classic &&
              runner.control_settings().scheme == ControlScheme::Classic &&
              load_control_settings(tips_save / kControlSettingsFile).bindings == default_modern_bindings(),
              "and MECH2CTL.CFG with the scheme and the bindings to edit");
        // Options > Modern Controls (MECH2CTL.CFG): the options, the table and its waits.
        check(bar.popups()[1].items.back().id == ShellMenuBar::kModernControlsItem, "Options ends with Modern Controls");
        const auto modern_item = bar.popups()[1].items.size() - 1;
        const auto open_modern = [&] {
            runner.menu_click(centre(bar.bar_box(1)).first, centre(bar.bar_box(1)).second);
            runner.menu_click(centre(bar.item_box(1, modern_item)).first, centre(bar.item_box(1, modern_item)).second);
        };
        using ModernClick = ShellModernControls::Click;
        const auto cell_click = [&](ModernClick what, int row = -1, int column = -1, bool right = false) {
            for (const auto& c : runner.modern_controls()->cells())
                if (c.click == what && c.row == row && c.column == column) {
                    if (right) { // It lands where it says, wherever the last step left the mouse.
                        runner.step(1, 0, 0, false);
                        runner.right_click(c.x + c.w / 2, c.y + c.h / 2);
                        return true;
                    }
                    runner.step(1, c.x + c.w / 2, c.y + c.h / 2, false);
                    runner.step(1, c.x + c.w / 2, c.y + c.h / 2, true);
                    return true;
                }
            return false;
        };
        const auto chords = [&](std::string_view action) {
            std::string out;
            for (const auto* b : runner.modern_controls()->bindings(std::string(action)))
                out += modern_chord_name(b->input, b->modifiers) + " ";
            return out;
        };
        const auto row_of = [&](std::string_view action) {
            const auto& list = runner.modern_controls()->actions();
            return static_cast<int>(std::find(list.begin(), list.end(), action) - list.begin());
        };
        open_modern();
        check(runner.modern_controls() && runner.modern_controls()->settings() == runner.control_settings(), "Modern Controls opens with the saved settings");
        check(runner.modern_controls()->settings().scheme == ControlScheme::Classic, "the scheme Combat Variables saved");
        runner.menu_click(centre(bar.bar_box(1)).first, centre(bar.bar_box(1)).second);
        check(!bar.popups()[1].items[0].enabled && !bar.popups()[1].items[modern_item].enabled,
              "the rest of the menu greys while it holds the inputs");
        runner.menu_click(centre(bar.bar_box(1)).first, centre(bar.bar_box(1)).second);
        const auto settings = [&]() -> const ControlSettings& { return runner.modern_controls()->settings(); };
        check(cell_click(ModernClick::Scheme) && settings().scheme == ControlScheme::Modern, "the scheme steps");
        check(cell_click(ModernClick::Sensitivity) && settings().mouse_sensitivity == 1.25f, "the sensitivity steps");
        check(cell_click(ModernClick::Invert) && settings().invert_mouse, "invert turns on");
        check(cell_click(ModernClick::Decay) && settings().throttle_decay, "decay turns on");
        check(cell_click(ModernClick::Groups) && !settings().weapon_groups_by_type, "groups by kind turn off");
        check(cell_click(ModernClick::Legs) && !settings().mouse_turns_legs, "mouse turns legs turns off");
        for (int i = 0; i < 8; ++i) cell_click(ModernClick::Sensitivity);
        check(settings().mouse_sensitivity == 1.0f, "the sensitivities wrap");
        const auto up = row_of("THROTTLE_UP");
        check(cell_click(ModernClick::Binding, up, 0) && runner.control_capture(), "a click on an input waits for one");
        runner.control_input(0x0c, true); // I
        runner.control_input(0x0c, false);
        check(!runner.control_capture() && chords("THROTTLE_UP") == "I ", "a key replaces the input");
        cell_click(ModernClick::Binding, up, 1);
        runner.control_input(modern_input::kMouseRight, true);
        check(chords("THROTTLE_UP") == "I MouseRight " && chords("FIRE_GROUP_2") == "2 ", "a mouse button is added and leaves its old action");
        check(runner.modern_controls()->notice().find("Fire Group 2") != std::string::npos, "and says so");
        const auto left = row_of("legs_pan_minus");
        cell_click(ModernClick::Binding, left, 0);
        runner.control_input(modern_input::kLeftShift, true);
        runner.control_input(0x0a, true); // G
        runner.control_input(0x0a, false);
        runner.control_input(modern_input::kLeftShift, false);
        check(chords("legs_pan_minus") == "Shift+G ", "a chord takes its held modifier");
        cell_click(ModernClick::Binding, left, 1);
        runner.control_input(modern_input::kRightAlt, true);
        check(runner.control_capture(), "a modifier alone waits for its release or a key");
        runner.control_input(modern_input::kRightAlt, false);
        check(!runner.control_capture() && chords("legs_pan_minus") == "Shift+G RightAlt ", "and binds as it is let go");
        cell_click(ModernClick::Binding, left, 1);
        runner.control_wheel(1);
        check(chords("legs_pan_minus") == "Shift+G WheelUp " && chords("ZOOM_IN").empty(), "a wheel notch binds during a wait");
        cell_click(ModernClick::Binding, left, 1);
        runner.control_input(0x29, true); // Escape: the wait ends with it and Escape stays the original's.
        check(runner.control_capture(), "Escape is not an input to bind");
        runner.type('\x1b');
        check(!runner.control_capture() && runner.modern_controls() && chords("legs_pan_minus") == "Shift+G WheelUp ", "and cancels the wait, not the screen");
        check(cell_click(ModernClick::Binding, left, 1, true) && chords("legs_pan_minus") == "Shift+G ", "a right click clears an input");
        const auto last = static_cast<int>(runner.modern_controls()->actions().size()) - 1;
        check(!cell_click(ModernClick::Binding, last, 0), "the last action starts below the table");
        while (cell_click(ModernClick::Down)) {}
        check(cell_click(ModernClick::Binding, last, 0), "PAGE DOWN reaches it");
        runner.type('\x1b');
        runner.control_wheel(30);
        runner.key_code(0xc5);
        runner.key_code(0xc2);
        check(cell_click(ModernClick::Binding, 0, 0), "Home returns to the top");
        runner.type('\x1b');
        // Left Ctrl is the free look, so it is no CTRL in a mission: the chord stays, and the line says so.
        cell_click(ModernClick::Binding, up, 1);
        runner.control_input(modern_input::kLeftCtrl, true);
        runner.control_input(0x0e, true); // K
        runner.control_input(0x0e, false);
        runner.control_input(modern_input::kLeftCtrl, false);
        check(chords("THROTTLE_UP").find("Ctrl+K") != std::string::npos &&
              runner.modern_controls()->notice().find("WILL NOT FIRE WITH LeftCtrl") != std::string::npos, "a chord through a bound modifier warns");
        cell_click(ModernClick::Binding, up, 1);
        runner.control_input(modern_input::kRightCtrl, true);
        runner.control_input(0x0d, true); // J
        runner.control_input(0x0d, false);
        runner.control_input(modern_input::kRightCtrl, false);
        check(chords("THROTTLE_UP") == "I Ctrl+J " && runner.modern_controls()->notice().empty(), "Right Ctrl is still a modifier");
        // The input the clicked cell already holds changes nothing; the row's other one moves into it.
        cell_click(ModernClick::Binding, up, 0);
        runner.control_input(0x0c, true); // I
        runner.control_input(0x0c, false);
        check(chords("THROTTLE_UP") == "I Ctrl+J ", "a cell's own input leaves the row alone");
        cell_click(ModernClick::Binding, up, 1);
        runner.control_input(0x0c, true);
        runner.control_input(0x0c, false);
        check(chords("THROTTLE_UP") == "I ", "the row's other input replaces the clicked one and stays once");
        cell_click(ModernClick::Binding, up, 1);
        runner.control_input(0x0d, true);
        runner.control_input(0x0d, false);
        check(chords("THROTTLE_UP") == "I J ", "an empty cell takes an input");
        // A wait gives way to the flee box, whose buttons the mouse must reach.
        cell_click(ModernClick::Binding, up, 1);
        check(runner.control_capture(), "a wait begins");
        runner.flee();
        check(runner.message() && !runner.control_capture(), "the flee box takes the mouse from it");
        runner.type('n');
        check(!runner.message() && !runner.quit() && runner.control_capture(), "and it resumes when the box says no");
        runner.type('\x1b');
        // Alt+F4 is let go under its box: Alt is no longer held, and did not bind alone.
        cell_click(ModernClick::Binding, up, 1);
        runner.control_input(modern_input::kLeftAlt, true);
        runner.flee();
        runner.control_input(modern_input::kLeftAlt, false);
        runner.type('n');
        check(runner.control_capture() && chords("THROTTLE_UP") == "I J ", "a modifier let go under the box binds nothing");
        runner.control_input(0x0e, true); // K
        runner.control_input(0x0e, false);
        check(chords("THROTTLE_UP") == "I K ", "and is not held afterwards");
        const auto saved_before = load_control_settings(tips_save / kControlSettingsFile);
        check(cell_click(ModernClick::Abort) && !runner.modern_controls() &&
              load_control_settings(tips_save / kControlSettingsFile) == saved_before &&
              runner.control_settings() == saved_before, "ABORT keeps nothing");
        open_modern();
        cell_click(ModernClick::Scheme);
        cell_click(ModernClick::Binding, up, 0);
        runner.control_input(0x0c, true);
        runner.type('\x1b');
        check(!runner.modern_controls() && load_control_settings(tips_save / kControlSettingsFile) == saved_before, "neither does Escape");
        open_modern();
        cell_click(ModernClick::Invert);
        cell_click(ModernClick::Binding, up, 0);
        runner.control_input(0x0c, true);
        check(cell_click(ModernClick::Accept) && !runner.modern_controls(), "ACCEPT ends the screen");
        const auto saved = load_control_settings(tips_save / kControlSettingsFile);
        check(saved == runner.control_settings() && saved.invert_mouse && saved.bindings != default_modern_bindings(),
              "and writes MECH2CTL.CFG");
        check(std::any_of(saved.bindings.begin(), saved.bindings.end(), [](const ModernBinding& b) {
                  return modern_action_name(b) == "THROTTLE_UP" && modern_chord_name(b.input, b.modifiers) == "I"; }), "with the new input");
        open_modern();
        check(chords("THROTTLE_UP") == "I " && cell_click(ModernClick::Reset) &&
              runner.modern_controls()->settings().bindings == default_modern_bindings(), "RESET DEFAULTS restores the table");
        check(runner.modern_controls()->settings().invert_mouse, "and leaves the options");
        cell_click(ModernClick::Accept);
        runner.menu_click(centre(bar.bar_box(1)).first, centre(bar.bar_box(1)).second);
        runner.menu_click(centre(bar.item_box(1, 0)).first, centre(bar.item_box(1, 0)).second);
        check(runner.combat_variables() != nullptr, "Combat Variables opens again");
        open_modern();
        check(!runner.modern_controls(), "Modern Controls waits for Combat Variables, which saves the same scheme");
        runner.right_click(10, 300);
        // Clan > Hall of Honor and Help > The Keshik.
        runner.menu_click(centre(bar.bar_box(0)).first, centre(bar.bar_box(0)).second);
        runner.menu_click(centre(bar.item_box(0, 1)).first, centre(bar.item_box(0, 1)).second);
        check(runner.hall_of_honor() && !runner.hall_of_honor()->rows().empty() &&
            !runner.hall_of_honor()->rows()[0].pilot.empty(), "the Hall of Honor lists the career");
        open_modern();
        check(runner.modern_controls() != nullptr, "Modern Controls opens over it");
        runner.type('\x1b');
        runner.step(10, -1, -1, false, true);
        check(!runner.modern_controls() && runner.hall_of_honor(), "Esc closes Modern Controls and not the Hall under it");
        runner.step(10, -1, -1, false, true);
        check(!runner.hall_of_honor(), "a key closes it");
        runner.menu_click(centre(bar.bar_box(2)).first, centre(bar.bar_box(2)).second);
        runner.menu_click(centre(bar.item_box(2, 3)).first, centre(bar.item_box(2, 3)).second);
        check(runner.keshik() && runner.keshik()->lines().size() == 0x200 &&
            runner.keshik()->lines()[0] == "<ACTIVISION presents", "the Keshik reads the credits from MW2SHELL.DLL");
        runner.step(300, 10, 300, true);
        check(!runner.keshik(), "a click closes it");
        std::filesystem::remove_all(tips_save);
    }
    // FUN_10001335: a second press within 200 ms is a double click, wherever it lands.
    {
        ShellRunner runner(directory, save);
        check(!runner.cursor_shown(), "the arrow starts hidden");
        const auto& start_bar = runner.menu_bar();
        const auto start_click = [&](const ShellMenuBar::Box& b) { runner.menu_click(b.x + b.w / 2, b.y + b.h / 2); };
        start_click(start_bar.bar_box(1));
        start_click(start_bar.item_box(1, start_bar.popups()[1].items.size() - 1));
        check(runner.modern_controls() && runner.cursor_shown(), "Modern Controls shows it");
        runner.type('\x1b');
        check(!runner.modern_controls() && !runner.cursor_shown(), "and hides it again as it closes");
        runner.post(0x40e);
        runner.step(0, -1, -1, false);
        check(runner.cursor_shown(), "the main menu shows it");
        runner.step(0, 500, 300, true);
        runner.step(0, -1, -1, false, true);
        check(run_until(runner, 0x412) && runner.registry()->current(), "the registry with a pilot");
        runner.step(500, 100, 100, true);             // Select the first pilot
        runner.step(300, 100, 100, true);             // 300 ms later: a single click
        check(runner.screen() == 0x412, "presses 300 ms apart are two clicks");
        runner.step(150, 120, 110, true);             // 150 ms later, elsewhere in the row
        check(runner.screen() == 0x407, "a press 150 ms later is a double click and enters the hall");
        check(runner.cursor_shown(), "the hall shows the arrow");
        runner.post(0x415);
        runner.step(0, 120, 110, false);
        check(!runner.cursor_shown(), "the landing movie hides it");
    }
    {
        ShellRunner runner(directory, save);
        to_hall(runner, 500);
        runner.step(0, 50, 300, true);                // Wolf READY ROOM
        check(run_until(runner, 0x411), "Wolf READY ROOM posts 0x411");
    }
    {
        ShellRunner runner(directory, save);
        to_hall(runner, 500);
        runner.step(0, 400, 350, true);               // ARCHIVE HOLOPROJECTOR
        check(runner.screen() == 0x407, "the holoprojector clip plays in the hall first");
        check(run_until(runner, 0x40b), "the holoprojector clip ends in 0x40b");
        const auto count = [](const std::vector<std::string>& log, const std::string& line) {
            return std::count(log.begin(), log.end(), line);
        };
        auto log = runner.take_log();
        check(count(log, "sound 79") == 1, "Wolf's hall loops 0x4f");
        check(count(log, "sound 103") == 1 && count(log, "sound 77") == 1,
            "the archive plays 0x67 and its typesetter loops 0x4d");
        const auto* archive = runner.archive();
        check(archive && archive->viewer().title() == "~Clan History" && archive->viewer().page_count() == 1 &&
            archive->viewer().hotspot_ids().size() > 4, "ARCHWO.MW2 topic 1 with its links");
        runner.step(0, 150, 133, true);               // "The Clans"
        check(archive->viewer().child() != nullptr, "a link opens its topic");
        check(count(runner.take_log(), "sound 103") == 1, "and 0x67 plays again (FUN_10022c0b)");
        runner.step(0, 90, 380, true);                // BACK out of the child
        check(runner.screen() == 0x40b && !archive->viewer().child(), "BACK on its first page closes the child");
        runner.step(0, 90, 380, true);                // BACK on the first topic page
        check(runner.screen() == 0x407, "and then leaves for the hall");
    }
    {
        ShellRunner runner(directory, save);
        to_hall(runner, 100);
        runner.step(0, 560, 250, true);               // Jade Falcon READY ROOM
        check(runner.screen() == 0x407, "the Jade Falcon doors play first");
        check(run_until(runner, 0x411), "then the ready room");
    }
    {
        auto pilots = decode_career(read(save / "MW2REG.CFG"));
        pilots[0].mission = 0;                        // The first Wolf mission.
        const auto bytes = encode_career(pilots);
        std::ofstream(save / "MW2REG.CFG", std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
        ShellRunner runner(directory, save);
        to_hall(runner, 500);
        runner.step(0, 50, 300, true);                // READY ROOM
        check(run_until(runner, 0x411) && runner.mission() == "yellSCN1", "the ready room loads the pilot's mission");
        const auto& player = runner.stars().stars[0];
        check(player.count == 1 && player.tons_per_slot == 60 && std::string(player.members[0].mek.data()) == "mdg00std" &&
            player.members[0].chassis == 5, "YELLBRF2's SDSC: one Mad Dog in a 60-ton slot");
        runner.step(0, 530, 445, true);               // STAR CONFIG (Pyre Light is not a Trial)
        check(runner.screen() == 0x413 && runner.star_config() &&
            runner.star_config()->header()[2] == "~Maximum 'Mechs in current Star: 1", "STAR CONFIG opens on YELLBRF2's star");
        runner.step(0, 100, 450, true);               // EXIT CONFIG
        check(runner.screen() == 0x411, "EXIT CONFIG returns to the ready room");
        runner.step(0, 270, 200, true);               // MISSION BRIEFING
        check(runner.screen() == 0x411, "the briefing clip plays first");
        check(run_until(runner, 0x406), "then 0x406");
        const auto* briefing = runner.briefing();
        check(briefing && !briefing->empty(), "YELLBRF1's orders lay out");
        std::string first;
        for (const auto& line : briefing->pages().front().lines) first += line.text + '|';
        std::cout << "  briefing: " << briefing->pages().size() << " page(s): " << first.substr(0, 400) << '\n';
        for (const auto& page : briefing->pages())
            for (const auto& line : page.lines)
                check(line.x == 0x58 && line.y >= 0x1e && line.y + 14 <= 0x1e + 400, "lines stay in the Wolf box");
        if (briefing->pages().size() > 1) {
            runner.step(0, 160, 460, true);           // SITUATION: every page in the viewer
            const auto* viewer = briefing->viewer();
            check(viewer && viewer->page() == 0 && viewer->page_count() == briefing->pages().size() &&
                viewer->title().empty(), "SITUATION opens the pages");
            runner.step(0, 480, 460, true);           // NEXT PAGE
            check(viewer->page() == 1, "NEXT PAGE");
            runner.key_code(0xc4);                    // Page Up
            check(viewer->page() == 0, "Page Up is PREV PAGE");
            runner.key_code(0xc5);                    // Page Down
            check(viewer->page() == 1, "Page Down is NEXT PAGE");
            runner.key_code(0xc2);                    // Home: back to the first page
            check(viewer->page() == 0 && briefing->viewer(), "Home goes to the first page");
            runner.step(0, 160, 460, true);           // EXIT
            check(!briefing->viewer() && runner.screen() == 0x406, "EXIT returns to the briefing");
        }
        runner.step(0, 300, 460, true);               // LAUNCH
        check(runner.screen() == 0x410 && runner.launch() && runner.launch()->message == 0x409,
            "LAUNCH hands over, resuming at the debrief");
        // SimMain's exit files: a success with the one primary order done, two mechs killed.
        MissionResults results;
        results.status = 2;
        results.orders.push_back({});
        results.orders[0].succeeded = true;
        results.orders[0].priority = 1;
        results.orders[0].status_time = 125;
        results.orders[0].text = "DESTROY the\r\nCHEMICAL PLANT";
        NativeMissionStats stats;
        stats.visible_mechs_destroyed[1] = 2;
        const auto write = [&](const char* name, const std::vector<std::uint8_t>& bytes) {
            std::ofstream(save / name, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()),
                static_cast<std::streamsize>(bytes.size()));
        };
        write("mw2msn.cfg", encode_mission_results(results));
        write("MW2CAR.CFG", encode_mission_stats(stats));
        std::vector<std::uint8_t> dif(0x17, 0);
        dif[3] = dif[4] = dif[5] = 1; // Medium, heat tracking, no altered reality.
        write("MW2DIF.CFG", dif);
        const auto honor_before = decode_career(read(save / "MW2REG.CFG"))[0].honor;
        ShellRunner back(directory, save);
        back.resume();
        check(run_until(back, 0x409) && back.debrief(), "the resume posts 0x410, which re-posts 0x409");
        const auto career = decode_career(read(save / "MW2REG.CFG"));
        // 5000 + 2 x 250; YELLBRF2's one 60-ton slot holds the 60-ton Mad Dog, so no underweight.
        check(career[0].mission == 1 && career[0].honor == honor_before + 5000 + 500 && career[0].kills == 2,
            "the debrief scores, advances the campaign and saves the career");
        const auto* debrief = back.debrief();
        check(!debrief->empty() && debrief->enabled(1), "YELLDBFS lays out; AFTERMATH is enabled");
        std::string text;
        for (const auto& line : debrief->pages().front().lines) text += line.text + '|';
        std::cout << "  debrief: " << text.substr(0, 300) << '\n';
        const auto markup = shell_debrief_markup(parse_vfx_font(MPackDatabase(read(directory / "DATABASE.MW2")).raw(0x20)),
            native_shell_mission_return(0, *std::make_unique<PilotRecord>(), decode_shell_difficulty(dif), stats, results));
        check(markup.starts_with("Time\\g050Type\\g170Objective\\g370Status\\n\\n02:05\\g050Primary Objective"
            "\\g170DESTROY the CHEMICAL PLANT\\g370Successful\\n\\nMission Completion:\\g350\\b"),
            "FUN_1000e956's markup");
        back.step(0, 160, 460, true);                 // AFTERMATH
        check(debrief->viewer() && debrief->viewer()->page_count() == debrief->pages().size(), "AFTERMATH opens the pages");
        back.step(10000, -1, -1, false);
        back.step(0, 160, 460, true);                 // The viewer's EXIT
        check(!debrief->viewer() && back.screen() == 0x409, "and EXIT closes them");
        back.step(0, 300, 460, true);                 // EXIT
        check(back.screen() == 0x411 && back.mission() == "oranSCN1", "EXIT goes to the ready room with the next mission");
    }
    // Star configuration (0x413).
    {
        const MPackDatabase database(read(directory / "DATABASE.MW2"));
        ShellStarRecord star;
        star.slots = 3;
        star.count = 1;
        star.tons_per_slot = 100;
        const std::array<std::pair<std::int32_t, const char*>, 3> crew{{{5, "Natasha"}, {9, "Aidan Pryde"}, {14, "Ulric"}}};
        for (std::size_t i = 0; i < 3; ++i) {
            star.members[i].chassis = crew[i].first;
            std::snprintf(star.members[i].pilot.data(), star.members[i].pilot.size(), "%s", crew[i].second);
        }
        ShellStarConfig config(database, directory, 0, star, "Pyre Light");
        auto header = config.header();
        check(header[0] == "~Echelon Left" && header[1] == "~Mission: Pyre Light" &&
            header[2] == "~Maximum 'Mechs in current Star: 3" &&
            header[3] == "~Keshik Defined Maximum Tonnage (KDMT) per 'Mech: 100.00 T" &&
            header[4] == "~Current Total Mass of the Star: 60.00 T", "FUN_100062ee's lines");
        // Echelon Left puts member 0 at place 0: only that CHANGE MECH hotspot is live.
        check(config.enabled(6) && !config.enabled(7) && !config.enabled(8), "CHANGE MECH follows the members");
        (void)config.click(310, 440, false);            // ADD STARMATE
        (void)config.click(310, 440, false);
        (void)config.click(310, 440, false);            // Capped at the three slots.
        check(star.count == 3 && config.header()[4] == "~Current Total Mass of the Star: 235.00 T", "ADD STARMATE");
        (void)config.click(220, 440, false);            // DELETE STARMATE
        check(star.count == 2 && config.enabled(7) && !config.enabled(8), "DELETE STARMATE");
        (void)config.click(280, 440, false);            // NEXT FORMATION
        check(star.field_00 == 1 && config.header()[0] == "~Echelon Right", "NEXT FORMATION");
        (void)config.click(250, 440, false);
        (void)config.click(250, 440, false);            // PREV FORMATION wraps to Wedge.
        check(star.field_00 == 5, "PREV FORMATION wraps");
        // Wedge: member 1 stands at place 2, its name at (508, 189).
        (void)config.click(510, 190, false);
        check(config.editing(), "a starmate's name opens the entry");
        for (int i = 0; i < 5; ++i) config.type('\b');
        for (const char c : std::string("Joanna")) config.type(c);
        config.type('\r');
        check(std::string(star.members[1].pilot.data()) == "Aidan Joanna", "the entry starts from the old name");
        (void)config.click(210, 175, false);            // Member 0's name: the player's, not editable.
        check(!config.editing(), "the player's own name is not editable outside the Trials");
        const auto change = config.click(600, 230, false); // CHANGE MECH at place 2
        check(change.message == 0x40f && change.starmate && star.field_04 == 1, "CHANGE MECH opens the mech lab");
        check(config.click(100, 450, false).message == 0x411, "EXIT CONFIG");
        const auto frame = config.render(-1, -1);
        check(std::count(frame.pixels.begin(), frame.pixels.end(), frame.pixels[0]) < 640 * 480, "it draws");
        std::cout << "[PASS] Shell star configuration\n";
    }
    // The mech lab (0x40f) over the stock Mad Dog.
    {
        const auto project = Project::load(directory / "MW2.PRJ");
        const auto bytes = mechlab_mek_bytes(project, save, "mdg00std");
        const auto mad_dog = load_mechlab_mech(bytes);
        check(mad_dog && mad_dog->variant == "Primary Config\n" && mad_dog->rating == 300 && mad_dog->engine >= 10000 &&
            mad_dog->engine_mass == 950 && mad_dog->gyro_mass == 300 && mad_dog->ferro_fibrous && mad_dog->armor_mass == 850 &&
            mad_dog->heat_sink_kind == 2 && mad_dog->heat_sinks() == 12 && mad_dog->weapons_mass == 2600 &&
            mad_dog->ammo_mass == 200 && mad_dog->internal_mass == 600 && mad_dog->used_mass == 6000 && mad_dog->walk == 5 &&
            mad_dog->run == 8, "FUN_1001446c's Mad Dog: XL 300, ferro armor, double heat sinks, 60 tons");
        check(mad_dog->ammo_tons(1) == 1 && mad_dog->weapons[4] == 1, "an LRM 20 and its ton of ammo");
        check(mechlab_variant_index("mdg03std") == 3 && mechlab_variant_index("mdg07usr") == 107, "variant slots");
        // A user variant to browse and delete.
        std::filesystem::create_directories(save / "mek");
        std::ofstream(save / "mek" / "mdg05usr.mek", std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
        const auto variants = mechlab_variants(project, save, "mdg");
        check(variants[0] == "mdg00std" && variants[1] == "mdg01std" && variants[105] == "mdg05usr", "FUN_10014e62's list");
        const MPackDatabase database(read(directory / "DATABASE.MW2"));
        ShellStars stars;
        stars.stars[0].count = 1;
        stars.stars[0].slots = 1;
        stars.stars[0].tons_per_slot = 60;
        stars.stars[0].members[0].chassis = 5;
        std::snprintf(stars.stars[0].members[0].mek.data(), 16, "mdg05usr");
        ShellMechLab lab(database, directory, save, project, 0, stars, false, 0x411);
        check(lab.chassis() == 5 && lab.variant() == 105 && lab.enabled(10) && !lab.enabled(8), "the lab opens on the member's variant");
        const auto text = lab.panel();
        check(text[0].text == "~CALLSIGN: TBR00STD (60.00 T MAX)" || text[0].text.starts_with("~CALLSIGN: "), "the callsign");
        check(text[1].text == "~Mad Dog" && text[8].text == "9.50 T" && text[9].text == "300XL" && text[16].text == "12 (24)" &&
            text[24].text == "8.50 T" && text[25].text == "Ferro-F", "the view panel");
        bool found = false;
        for (const auto& t : text) found |= t.text == "LRM 20 #1 (ammo 1T/6)";
        check(found, "FUN_10011aa5's weapon line");
        (void)lab.click(280, 440);                      // NEXT VARIANT wraps past 199 to 0
        check(lab.variant() == 0 && !lab.enabled(10), "NEXT VARIANT");
        (void)lab.click(250, 440);                      // PREV VARIANT back to the user variant
        check(lab.variant() == 105 && lab.enabled(10), "PREV VARIANT");
        const auto question = lab.click(540, 455);       // DELETE
        check(question.confirm_delete, "DELETE asks first");
        lab.delete_variant();
        check(!std::filesystem::exists(save / "mek" / "mdg05usr.mek") && lab.variant() == 0, "the user variant is deleted");
        (void)lab.click(310, 440);                      // NEXT CHASSIS
        check(lab.chassis() == 6 && lab.variant() == 0 && lab.panel()[1].text == "~Hellbringer", "NEXT CHASSIS");
        (void)lab.click(220, 440);
        (void)lab.click(220, 440);                      // PREV CHASSIS twice
        check(lab.chassis() == 4, "PREV CHASSIS");
        const auto accept = lab.click(100, 405);         // ACCEPT MECH: a 55-ton Stormcrow fits 60
        check(accept.message == 0x411 && std::string(stars.stars[0].members[0].mek.data()) == "stm00std" &&
            stars.stars[0].members[0].chassis == 4, "ACCEPT MECH puts the variant in the star");
        for (int i = 0; i < 10; ++i) (void)lab.click(310, 440); // On to the 100-ton Dire Wolf
        check(lab.chassis() == 14 && lab.click(100, 405).notice.starts_with("'Mech exceeds"), "the KDMT refuses a heavier 'Mech");
        // Design mode on the stock Mad Dog.
        auto design = *mad_dog;
        check(design.unassigned_count == 0 && design.criticals[4][0] == 0x14b5 && design.heat_sink_items >= 0,
            "the loaded design has its actuators and nothing unassigned");
        design.toggle_engine_type();                    // XL -> standard
        check(design.engine < 10000 && design.engine_mass == 1900 && design.used_mass == 6950 &&
            design.criticals[1][0] == 0 && design.criticals[3][1] == 0, "a standard engine: double mass, side torsos freed");
        design.toggle_engine_type();
        check(design.engine >= 10000 && design.criticals[1][0] == 0x16da && design.used_mass == 6000, "and back to XL");
        design.slower();
        check(design.walk == 4 && design.rating == 240 && design.engine_mass == 1150 / 2, "SLOWER: rating 240");
        design.faster();
        check(design.walk == 5 && design.rating == 300, "FASTER");
        design.add_jump_jet();
        check(design.jump_jets == 1 && design.unassigned[0].item == 7001 && design.jump_jet_mass == 100, "a jump jet to place");
        design.section = 0;
        check(design.assign(0) == "jump", "jump jets refuse the head");
        design.section = 6;                             // Right leg
        check(design.assign(0).empty() && design.unassigned_count == 0 && design.criticals[6][4] == 7001, "and go in a leg");
        check(!design.unassign_slot(0) && design.unassign_slot(4) && design.unassigned[0].item == 7001,
            "fixed parts stay; the jump jet comes back out");
        design.remove_jump_jet();
        check(design.jump_jets == 0 && design.unassigned_count == 0, "DELETE takes it from the list");
        design.selected_weapon = 23 * 100;              // ER Laser (Medium) from the table
        design.add_weapon();
        check(design.weapons[6] == 2301 && design.unassigned[0].item == 2301 && design.weapons_mass == 2700, "ADD WEAPON");
        design.selected_weapon = 2301;
        design.remove_weapon();
        check(design.weapons[6] == -1 && design.unassigned_count == 0 && design.weapons_mass == 2600, "DELETE WEAPON");
        design.selected_weapon = 1;                     // LRM 20 #1
        design.add_ammo();
        check(design.ammo_tons(1) == 2 && design.ammo_mass == 300 && design.unassigned[0].item == 10102, "ADD AMMO");
        design.remove_ammo();
        check(design.ammo_tons(1) == 1 && design.unassigned_count == 0, "DELETE AMMO");
        design.section = 2;                             // Centre torso: 23 front, 7 rear
        design.front_up();
        check(design.sections[2].front == 24 && design.sections[2].rear == 6 && design.armor_allocated == design.armor_points,
            "with no points to spare, front armor comes from the rear");
        design.remove_armor();
        check(design.armor_mass == 800 && design.armor_allocated <= design.armor_points, "DELETE armor trims the allocation");
        // The stock image re-encodes byte for byte up to its name.
        const auto encoded = encode_mechlab_mech(*mad_dog);
        check(encoded.size() == bytes.size() && std::equal(encoded.begin(), encoded.end() - 0x32, bytes.begin()),
            "FUN_10013cdf writes the stock Mad Dog back unchanged");
        // CUSTOMIZE then SAVE: a user variant in slot 100.
        ShellMechLab designer(database, directory, save, project, 0, stars, false, 0x411);
        (void)designer.click(100, 430);                 // CUSTOMIZE
        check(designer.designing() && designer.mech().variant == "User Variant #1" && designer.enabled(8) &&
            !designer.enabled(0), "CUSTOMIZE: a named design, SAVE and ABORT");
        (void)designer.click(30, 190);                  // "Weapons": the weapons panel
        check(designer.panel_shown() == ShellMechLab::Panel::Weapons, "the weapons panel");
        const auto saved = designer.click(100, 430);    // SAVE
        check(saved.notice.empty() && !designer.designing() && designer.variant() == 100 &&
            std::filesystem::exists(save / "mek" / "stm00usr.mek"), "SAVE writes mek\\stm00usr.mek and selects it");
        check(designer.mech().variant == "User Variant #1" && designer.mech().tons == 55, "the saved design reloads");
        std::filesystem::remove(save / "mek" / "stm00usr.mek");
        std::cout << "[PASS] Shell mech lab\n";
    }
    // Cadet training (0x414).
    {
        ShellRunner runner(directory, save);
        to_hall(runner, 500);
        runner.step(0, 210, 330, true);               // CADET TRAINING
        check(runner.screen() == 0x414, "the hall opens training");
        // FUN_10008d53: the intro clip (awotrnwn, track 0 at 22050 Hz) plays its own sound.
        runner.sound_output(true);
        (void)runner.take_sound();
        for (int i = 0; i < 50; ++i) runner.step(10, -1, -1, false);
        const auto intro = runner.take_sound();
        int loudest = 0;
        for (const auto v : intro) loudest = std::max(loudest, std::abs(static_cast<int>(v)));
        check(!runner.training()->courses_open() && intro.size() > 10000 && loudest > 1000,
            "the training intro clip plays its sound");
        runner.step(0, 540, 150, true);               // TRIAL before the intro ends: not yet a hotspot
        check(runner.screen() == 0x414 && !runner.launch(), "the courses wait for the intro clip");
        for (int i = 0; i < 3000 && runner.screen() == 0x414; ++i) {
            runner.step(10, -1, -1, false);
            if (i == 1500) runner.step(0, 540, 150, true); // TRIAL
        }
        check(runner.screen() == 0x410 && runner.launch() && runner.launch()->message == 0x414 &&
            shell_command_mission(*runner.launch()) == "tnw6SCN1", "TRIAL plays the door and launches tnw6SCN1");
    }
    // The Trials of Grievance (0x40d).
    {
        const auto project = Project::load(directory / "MW2.PRJ");
        // FUN_10001f1f with the Wolf and Steel Viper camouflage is the disc's INSTMAP1.BWD,
        // apart from the stack bytes after each name and the CEL IDs: the disc's predate
        // this MW2.PRJ (l1wolfcl 0x26e there, 0x2b3 in MAPTABLE.TBL).
        const auto instmap = encode_shell_instmap(project, 0, 5);
        const auto disc = read(directory / "INSTMAP1.BWD");
        bool same = instmap.size() == disc.size();
        for (std::size_t i = 0; same && i < disc.size(); ++i) {
            // BMPJ chunks at 0x34, 0x5c and 0x84 (0x1c each): ID at +8, the name at +10.
            const bool junk = (i >= 0x3e + 9 && i < 0x50) || (i >= 0x66 + 9 && i < 0x78) || (i >= 0x8e + 9 && i < 0xa0);
            const bool id = i == 0x3c || i == 0x3d || i == 0x64 || i == 0x65 || i == 0x8c || i == 0x8d;
            if (!junk && !id && instmap[i] != disc[i]) same = false;
        }
        check(same && instmap[0x3c] == 0xb3 && instmap[0x3d] == 0x02, "instmap1.bwd as FUN_10001f1f writes it");
        ShellRunner runner(directory, save);
        runner.post(0x40e);
        runner.step(0, -1, -1, false);
        runner.step(0, 320, 350, true);               // TRIALS OF GRIEVANCE
        check(runner.screen() == 0x40d && runner.mode() == 2 && runner.trials() && runner.mission() == "jackscn1",
            "the main menu opens the Trials at jackscn1");
        const auto* trials = runner.trials();
        check(trials->briefing().lines[1] == "Planet: Goat Path" && trials->member_chassis(0, 0) == 3 &&
            trials->member_chassis(1, 2) == 1, "JACKBRF2's planet and stars");
        runner.step(0, 300, 80, true);                // The next Trial
        check(runner.mission() == "chedscn1", "the scenario steps");
        const auto before = trials->member_chassis(0, 0);
        runner.step(0, 50, 130, true);                // Friendly member 1: the next chassis that fits
        check(trials->member_chassis(0, 0) != before, "a member's chassis cycles");
        runner.step(0, 50, 300, true);                // Friendly clan picture
        check(trials->clans()[0] == 2, "the clan picture skips the enemy's");
        runner.step(0, 300, 400, true);               // LAUNCH
        check(runner.screen() == 0x40d && !runner.launch(), "LAUNCH waits for sample 0x4e (FUN_10025589)");
        for (int i = 0; i < 300 && runner.screen() == 0x40d; ++i) runner.step(10, -1, -1, false);
        check(runner.screen() == 0x410 && runner.launch() && runner.launch()->message == 0x40d &&
            runner.launch()->ui_state == 1 && shell_command_mission(*runner.launch()) == "chedscn1" &&
            std::filesystem::exists(save / "instmap1.bwd"), "LAUNCH hands over chedscn1 and its camouflage");
        const auto written = read(save / "instmap1.bwd");
        check(std::string(reinterpret_cast<const char*>(written.data()) + 0x3e) == "l1gostbr" &&
            std::string(reinterpret_cast<const char*>(written.data()) + 0x66) == "l1jadefn", "the Ghost Bear camouflage");
        ShellRunner back(directory, save);
        back.resume();
        check(run_until(back, 0x40d) && back.mission() == "chedscn1", "the resume returns to the same Trial");
        std::cout << "[PASS] Shell Trials of Grievance\n";
    }
    std::filesystem::remove_all(save);
    std::cout << "[PASS] Shell registry, halls and ready room\n";

    // FUN_10005687 / FUN_100196a0 and the briefings (FUN_10019737).
    {
        const auto project = Project::load(directory / "MW2.PRJ");
        ShellStars stars;
        check(stars.stars[0].members[0].chassis == 12 && std::string(stars.stars[0].members[0].mek.data()) == "tbr00std",
            "the static player star");
        const auto prov = load_shell_briefing(project, "provscn1");
        check(prov && prov->launch_picture == "liadawn" && prov->stars.size() == 2 && prov->enemy_skill == 7 &&
            prov->planet == 9 && prov->lines[1] == "Planet: Garstedt", "PROVBRF2: SUPS, two SDSCs, PDSC");
        apply_shell_briefing(stars, *prov, true);
        check(stars.stars[1].count == 3 && std::string(stars.stars[1].members[1].mek.data()) == "whm00std" &&
            stars.stars[1].members[1].chassis == 11 && stars.current == 0, "the enemy star loads; the player's is active");
        // AMY_BRF2 asks for a 60-ton Mad Dog in a 50-ton slot: refused, the member stays.
        const auto amy = load_shell_briefing(project, "amy_SCN1");
        ShellStars fresh;
        apply_shell_briefing(fresh, *amy, true);
        check(amy->launch_picture.empty() && fresh.stars[0].tons_per_slot == 50 &&
            std::string(fresh.stars[0].members[0].mek.data()) == "tbr00std", "Amy's Mad Dog is refused");
        check(fresh.member(1, "nva", "x") == -1 && std::string(fresh.stars[0].members[1].mek.data()) == "nva00std",
            "a bare prefix gets 00std");
        std::cout << "[PASS] Shell stars and briefings\n";
    }
    return 0;
}
