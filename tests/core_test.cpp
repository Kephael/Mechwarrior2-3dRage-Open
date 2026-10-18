#include "mech2/core.hpp"

#include <iostream>
#include <array>
#include <stdexcept>

static void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

int main() try {
    mech2::LegacyRandom random(1);
    for (const auto expected : {41u, 18467u, 6334u, 26500u, 19169u}) {
        check(random.next() == expected, "RNG reference sequence");
    }
    random.seed(0xffffffffu);
    check(random.next() == 35u, "RNG overflow");

    check(mech2::project_name_bucket("") == 0, "empty hash");
    check(mech2::project_name_bucket("A") == 93, "single-byte hash");
    check(mech2::project_name_bucket("MECH") ==
          mech2::project_name_bucket("mech"), "ASCII case alias");
    check(mech2::project_name_bucket("[") ==
          mech2::project_name_bucket("{"), "OR 0x20 is not tolower");
    check(mech2::project_name_bucket(std::string_view("a\0b", 3)) ==
          mech2::project_name_bucket("a"), "NUL terminates original hash");

    mech2::TickCounters timers;
    timers.advance(9);
    timers.pause(0x80, true);
    timers.advance(4);
    check(timers.read(0x80) == 9 && timers.read(0) == 13, "independent pause");
    timers.pause(0x100, true);
    timers.advance(50);
    check(timers.read(0) == 13, "both paused");
    timers.pause(0x80, false);
    check(timers.pause_mask() == 0x100, "resume preserves other pause bit");
    timers.advance(3);
    check(timers.read(0x80) == 12 && timers.read(0) == 13, "resume first");
    timers.pause(0x180, false);
    timers.advance(0xfffffff5u);
    check(timers.read(0x80) == 1 && timers.read(0) == 2, "tick wraparound");
    check(timers.elapsed(0x80, 0xffffffffu) == 2, "elapsed wraparound");

    check(mech2::downsample_555(std::array<std::uint16_t,4>{0,0,0,0},2)[0] == 0x8000,
          "mipmap forces high bit even for black");
    check(mech2::downsample_555(std::array<std::uint16_t,4>{0x7fff,0xffff,0x7fff,0xffff},2)[0] == 0xffff,
          "mipmap ignores input high bit");
    check(mech2::downsample_555(std::array<std::uint16_t,4>{0x7c00,0x03e0,0x001f,0},2)[0] == 0x9ce7,
          "mipmap independent channels, rounding down");
    std::array<std::uint16_t,16> level{};
    level[0]=level[1]=level[4]=level[5]=31;
    const auto down=mech2::downsample_555(level,4);
    check(down[0] == 0x801f && down[1] == 0x8000 && down[2] == 0x8000,
          "mipmap source row stride");
    bool rejected=false;
    try { (void)mech2::downsample_555(level,3); } catch (const std::runtime_error&) { rejected=true; }
    check(rejected,"mipmap rejects inconsistent dimensions");
    std::cout << "Core checks passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
