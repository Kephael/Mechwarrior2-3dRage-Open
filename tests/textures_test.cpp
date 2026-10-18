#include "mech2/textures.hpp"
#include <algorithm>
#include <iostream>
#include <stdexcept>

namespace {
void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
template<class F> void rejects(F action) {
    bool rejected = false;
    try { action(); } catch (const std::runtime_error&) { rejected = true; }
    check(rejected, "invalid texture operation accepted");
}
mech2::TextureTable animated() {
    mech2::TextureTable table;
    table.add_frame(10); table.add_frame(20); table.add_frame(30);
    table.bind(0);
    return table;
}
void construction_and_bounds() {
    mech2::TextureTable table;
    check(table.binding_count() == 0 && table.group_count() == 0, "initial counts");
    check(!table.image_id(0), "unbound image must be absent");
    check(table.binding(511).last_tick == 0xffffffffu && table.binding(511).state == -2, "initial sentinel fields");
    table.set_mode(511, 2);
    check(table.binding(511).mode == 0 && table.binding(511).period == 45, "mode setter's unbound period side effect");
    rejects([&] { table.add_frame(0); });
    rejects([&] { table.add_frame(-1); });
    rejects([&] { table.add_frame(32768); });
    rejects([&] { table.add_frame(1, -2); });
    rejects([&] { table.add_frame(1, 512); });
    rejects([&] { table.bind(-1); });
    rejects([&] { table.bind(512); });
    rejects([&] { table.bind(0, -2); });
    rejects([&] { table.set_period(512, 1); });
    rejects([&] { table.set_mode(-1, 0); });
    rejects([&] { (void)table.image_id(512); });
    rejects([&] { (void)table.group(-1); });
    table.add_frame(32767, 511); table.bind(511, 511);
    check(table.image_id(511) == 32767, "last group and binding must be usable");
}
void groups_and_capacity() {
    mech2::TextureTable table;
    for (int id = 1; id <= 32; ++id) table.add_frame(id);
    rejects([&] { table.add_frame(33); });
    table.bind(0); table.bind(1); // Repeated binds still schedule one increment.
    check(table.binding(0).period == 45 && table.binding(1).group == 0, "animated default bind");
    table.set_period(0, 1); table.advance(31);
    check(table.binding(0).frame == 0, "full 32-frame group wrap");
    table.add_frame(100, 7); // Explicit writes do not consume the pending increment.
    table.add_frame(200);
    check(table.group(1)[0] == 200 && table.group(7)[0] == 100, "deferred increment and explicit group");
    table.bind(2); table.bind(3);
    table.add_frame(201); table.add_frame(202);
    check(table.group(2)[0] == 201 && table.group(2)[1] == 202, "one increment after multiple binds");
    // Binding period depends on the last add globally, not the selected group.
    table.bind(4, 1);
    check(table.binding(4).period == 45, "global animation marker on explicit bind");
    table.set_period(4, 77);
    table.add_frame(300, 8); table.bind(4, 8);
    check(table.binding(4).period == 77, "static rebind retains prior period");
    check(table.binding(4).last_tick == 0xffffffffu, "rebind retains timestamp");
}
void timing() {
    auto table = animated();
    table.set_period(0, 10);
    table.advance(8);
    check(table.binding(0).frame == 0, "sub-period does not advance");
    table.advance(9);
    check(table.binding(0).frame == 1 && table.binding(0).last_tick == 9, "initial timestamp is minus one, not zero");
    table.advance(24);
    check(table.binding(0).frame == 2 && table.binding(0).last_tick == 19, "remainder retained");
    table.advance(28);
    check(table.binding(0).frame == 2, "rounding must not consume remainder early");
    table.advance(29);
    check(table.binding(0).frame == 0 && table.binding(0).last_tick == 29, "rounded period boundary");
    table.set_period(0, 0); table.advance(100);
    check(table.binding(0).last_tick == 29, "zero period disables advance");
    table.set_mode(0, 0);
    check(table.binding(0).period == 45, "mode setter fills zero period even when disabling");
    table.advance(100); check(table.binding(0).last_tick == 29, "mode zero disables advance");
    table.set_period(0, 65535); check(table.binding(0).period == 65535, "unsigned period preserved");

    auto zero = animated(); zero.set_period(0, 1); zero.advance(0);
    check(zero.binding(0).frame == 1 && zero.binding(0).last_tick == 0, "zero tick reached");
    zero.advance(100);
    check(zero.binding(0).frame == 1 && zero.binding(0).last_tick == 100, "zero timestamp reinitializes on next tick");

    auto wrap = animated(); wrap.set_period(0, 1);
    wrap.advance(0xfffffff0u);
    check(wrap.binding(0).last_tick == 0xffffffffu, "negative signed elapsed rejected");
    wrap.advance(0x7ffffffeu);
    check(wrap.binding(0).frame == 1 && wrap.binding(0).last_tick == 0x7ffffffeu, "large positive elapsed");
    wrap.advance(0xfffffffeu);
    check(wrap.binding(0).last_tick == 0x7ffffffeu, "signed half-range elapsed rejected");
    wrap.advance(0xfffffffcu); wrap.advance(4);
    check(wrap.binding(0).frame == 0 && wrap.binding(0).last_tick == 4, "unsigned timestamp wraps with signed delta");
}
void mode_two() {
    auto table = animated(); table.set_period(0, 10); table.advance(9);
    table.set_mode(0, 2); table.advance(39);
    check(table.binding(0).frame == 1 && table.binding(0).mode == 2, "complete loop with equal final frame does not stop");
    table.advance(79);
    check(table.binding(0).frame == 2 && table.binding(0).mode == 2, "crossing boundary with greater final frame does not stop");
    table.advance(99);
    check(table.binding(0).frame == 0 && table.binding(0).mode == 0, "smaller final frame stops and resets");
    table.advance(1000); check(table.binding(0).last_tick == 99, "stopped mode retains timestamp");
    table.bind(0, 0);
    check(table.binding(0).last_tick == 99 && table.binding(0).frame == 0, "rebind preserves noninitial timestamp");
}
void corpus(const char* path) {
    const auto project = mech2::Project::load(path);
    const auto find = [&](const std::string& filename) -> const mech2::Entry& {
        const auto it = std::find_if(project.entries().begin(), project.entries().end(), [&](const auto& entry) { return entry.filename == filename; });
        if (it == project.entries().end()) throw std::runtime_error("missing corpus fixture");
        return *it;
    };
    const auto& entry = find("MW2_XPL1.BWD");
    auto table = mech2::load_texture_table(project, entry);
    check(table.binding_count() == 179 && table.group_count() == 30, "MW2_XPL1 table corpus counts");
    for (int id = 70; id <= 79; ++id)
        check(table.binding(id).group == 0 && table.image_id(id) == 5, "MW2_XPL1 shared animation binding");
    for (int frame = 0; frame < 15; ++frame)
        check(table.group(0)[static_cast<std::size_t>(frame)] == frame + 5, "MW2_XPL1 first animation frames");
    check(table.group(0)[15] == -1, "MW2_XPL1 first group terminator");
    for (int id = 0; id < 512; ++id)
        if (table.binding(id).group >= 0) check(table.image_id(id).has_value(), "bound corpus image missing");
    auto truncated = entry; truncated.payload_size = 13;
    rejects([&] { (void)mech2::load_texture_table(project, truncated); });
    rejects([&] { (void)mech2::load_texture_table(project, find("MW2_SHT1.BWD")); });
    std::cout << "Original MW2_XPL1: 30 groups, 179 bindings verified\n";
}
}

int main(int argc, char** argv) {
    try {
        construction_and_bounds(); groups_and_capacity(); timing(); mode_two();
        if (argc > 1) corpus(argv[1]);
        std::cout << "Texture state-machine tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
