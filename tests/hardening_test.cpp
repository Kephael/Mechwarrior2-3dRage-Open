// Crafted inputs against the guards added after the 2026-11-11 security review: each case was
// a read past a buffer, a crash or a hang on a hostile file before its fix. None of them
// changes what valid data does; the checks below also hold the valid cases to their old
// results. Run under the sanitizer build, the reads past the end fail loudly without the
// fixes; the two hangs fail on the time limit.
#include "mech2/hud2d.hpp"
#include "mech2/mpack.hpp"
#include "mech2/native_ai.hpp"
#include "mech2/shell_controls.hpp"
#include "mech2/shell_mechlab.hpp"
#include "mech2/shell_sound.hpp"
#include "mech2/shell_ui.hpp"
#include "mech2/weapons.hpp"
#include "mech2/winfont.hpp"

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <future>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace mech2;

namespace {

int failures = 0;
void check(bool condition, const std::string& message) {
    if (condition) return;
    ++failures;
    std::cerr << "FAIL: " << message << '\n';
}

void put16(std::vector<std::uint8_t>& out, std::size_t at, std::uint16_t v) {
    out[at] = static_cast<std::uint8_t>(v);
    out[at + 1] = static_cast<std::uint8_t>(v >> 8);
}
void put32(std::vector<std::uint8_t>& out, std::size_t at, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) out[at + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(v >> (8 * i));
}

// Runs `work` on its own thread; a hang ends the test program, since the thread cannot be
// stopped.
template <class F> void finishes_within(std::chrono::seconds limit, const char* what, F work) {
    auto done = std::make_shared<std::promise<void>>();
    auto future = done->get_future();
    std::thread([done, work]() mutable {
        try { work(); } catch (...) {}
        done->set_value();
    }).detach();
    if (future.wait_for(limit) == std::future_status::ready) return;
    std::cerr << "FAIL: " << what << " did not finish within " << limit.count() << " s\n";
    std::_Exit(1);
}

void mech_lab_counts() {
    // shell_mechlab.cpp: the weapon and item counts are int32s; their sum wrapped to -43 and
    // passed the size check, and the weapons loop read on past the 0x800-byte file.
    std::vector<std::uint8_t> mek(0x800, 0);
    put32(mek, 16, 0x7fffffffu);
    put32(mek, 20, 0x7fffffd6u);
    check(!load_mechlab_mech(mek), "a .mek whose counts overflow is refused");
    put32(mek, 16, 0xffu); // More records than the file holds.
    put32(mek, 20, 0);
    check(!load_mechlab_mech(mek), "a .mek with more weapon records than bytes is refused");
    put32(mek, 16, 2); // Counts that fit still load.
    put32(mek, 20, 1);
    check(load_mechlab_mech(mek).has_value(), "a .mek whose counts fit loads");
}

void font_shift() {
    // winfont.cpp: the NE resource table's alignment shift came from the file and was used
    // as a shift count, undefined from 64 bits on.
    std::vector<std::uint8_t> fon(0x200, 0);
    fon[0] = 'M';
    fon[1] = 'Z';
    put32(fon, 0x3c, 0x40);
    fon[0x40] = 'N';
    fon[0x41] = 'E';
    put16(fon, 0x40 + 0x24, 0x60);   // The resource table at 0xa0.
    put16(fon, 0xa0, 64);            // Alignment shift.
    put16(fon, 0xa2, 0x8008);        // RT_FONT, one entry.
    put16(fon, 0xa4, 1);
    put16(fon, 0xaa, 1);             // Offset 1 << shift, length 1 << shift.
    put16(fon, 0xac, 1);
    std::string error;
    try { (void)parse_fon(fon); } catch (const std::exception& e) { error = e.what(); }
    check(error.find("shift") != std::string::npos, "a FON whose alignment shift exceeds 15 is refused (got: " + error + ")");
}

void looping_voice() {
    // shell_sound.cpp: a looping voice took its position back by one length only, so a step
    // longer than the sound (a high sample rate) indexed past it on every output sample.
    auto fast = std::make_shared<ShellPcm>();
    fast->rate = 1'000'000;
    fast->samples.assign(4, 1000);
    ShellVoice voice(fast, 1);
    voice.volume(127);
    voice.loop_forever();
    voice.start();
    std::vector<float> out(256, 0.0f);
    voice.mix(out, 11025);
    bool inside = true;
    for (const float o : out) inside = inside && o == 1000.0f;
    check(inside, "a looping voice with a step longer than its sound stays inside its samples");
    // The ordinary case is the original's subtraction exactly.
    auto plain = std::make_shared<ShellPcm>();
    plain->rate = 11025;
    for (int i = 0; i < 10; ++i) plain->samples.push_back(static_cast<std::int16_t>(i));
    ShellVoice again(plain, 2);
    again.volume(127);
    again.loop_forever();
    again.start();
    std::vector<float> loop(25, 0.0f);
    again.mix(loop, 11025);
    bool same = true;
    for (std::size_t i = 0; i < loop.size(); ++i) same = same && loop[i] == static_cast<float>(i % 10);
    check(same, "a looping voice at its own rate repeats sample for sample");
}

void tall_font_layout() {
    // shell_ui.cpp layout_shell_text: with lines taller than the box, a first word that
    // wrapped rewound the page to where it began, and the next page did the same forever.
    VfxFont tall;
    tall.point_height = 1000;
    tall.glyphs.resize(256);
    for (auto& g : tall.glyphs) g.width = 6;
    std::vector<ShellTextPage> pages;
    finishes_within(std::chrono::seconds(10), "laying out text in a font taller than its box",
        [&] { pages = layout_shell_text(tall, "Hello world", 10, 10, 20, 100); });
    // An ordinary font still lays the text out.
    VfxFont normal = tall;
    normal.point_height = 10;
    const auto laid = layout_shell_text(normal, "Hello world", 10, 10, 200, 100);
    check(laid.size() == 1 && !laid[0].lines.empty(), "an ordinary font lays out a page");
}

void short_pack_entry() {
    // mpack.cpp: an entry shorter than its four-byte size field was cut at 4 before the field
    // was checked.
    std::vector<std::uint8_t> pack(10, 0);
    put32(pack, 0, 1);
    put32(pack, 4, 8);
    const MPackDatabase database(pack);
    bool refused = false;
    try { (void)database.unpack(1); } catch (const std::runtime_error&) { refused = true; }
    check(refused, "a pack entry shorter than its header is refused");
}

void mek_rating_bounds() {
    // weapons.cpp native_mek_rating: a zone's critical count came from the file, and its
    // slots were read past a 344-byte record when it exceeded 12.
    std::vector<std::uint8_t> mek(344, 0);
    put16(mek, 24 + 7 * 40 + 0x24, 0x7fff);
    (void)native_mek_rating(mek);
    check(true, "native_mek_rating reads inside its record");
}

void hostile_shell_dll() {
    // shell_controls.cpp pe_strings: e_lfanew near 2^32 wrapped the 32-bit header check and
    // the reads went about 4 GiB past the file. The keyboard's descriptions fall back to its
    // key names.
    std::vector<std::uint8_t> dll(0x100, 0);
    dll[0] = 'M';
    dll[1] = 'Z';
    put32(dll, 0x3c, 0xffffff90u);
    const auto devices = giddi_devices({}, dll);
    check(!devices.empty() && devices[0].button_descriptions == devices[0].buttons,
        "a DLL whose header offset wraps gives the keyboard its own key names");
}

void many_movers() {
    // native_ai.cpp iterate: movers are named by a byte; the 257th came back as 0x100, the next
    // call masked it to 0 and the walk began again, forever.
    NativeAiWorld world;
    world.teams.resize(1);
    world.teams[0].leader = 0;
    world.teams[0].alliance = 0;
    world.movers.resize(300);
    for (std::size_t i = 0; i < world.movers.size(); ++i) {
        auto& m = world.movers[i];
        m.id = static_cast<std::int32_t>(i);
        m.team = 0;
        m.formation_slot = i == 0 ? 0 : 1;
        world.teams[0].members.push_back(static_cast<std::int32_t>(i));
    }
    world.player = 0;
    world.movers[0].current = 0x400;
    bool ordered = false;
    finishes_within(std::chrono::seconds(10), "a player order in a mission with 300 movers",
        [&] { ordered = native_ai_player_order(world, 0, 2); });
    check(ordered, "the order is given");
}

} // namespace

int main(int argc, char** argv) {
    // With a name, only that case (to check each one against the code without its fix).
    const std::string only = argc > 1 ? argv[1] : "";
    const std::pair<const char*, void (*)()> cases[] = {{"mech_lab_counts", mech_lab_counts},
        {"font_shift", font_shift}, {"looping_voice", looping_voice}, {"tall_font_layout", tall_font_layout},
        {"short_pack_entry", short_pack_entry}, {"mek_rating_bounds", mek_rating_bounds},
        {"hostile_shell_dll", hostile_shell_dll}, {"many_movers", many_movers}};
    bool ran = false;
    for (const auto& [name, run] : cases)
        if (only.empty() || only == name) {
            run();
            ran = true;
        }
    if (!ran) {
        std::cerr << "no case named " << only << '\n';
        return 2;
    }
    if (failures) {
        std::cerr << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "hardening test passed\n";
    return 0;
}
