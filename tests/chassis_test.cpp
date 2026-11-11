#include "mech2/chassis.hpp"
#include "mech2/hud2d.hpp"
#include "mech2/sim.hpp"

#include <cstdlib>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iostream>
#include <map>
#include <random>
#include <stdexcept>

namespace {
using Data = std::vector<std::uint8_t>;
void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
template <class F> void rejects(F action) {
    try { action(); } catch (const std::runtime_error&) { return; }
    throw std::runtime_error("invalid chassis binding accepted");
}
void put16(Data& b, std::size_t at, std::uint16_t value) {
    b.at(at) = static_cast<std::uint8_t>(value);
    b.at(at + 1) = static_cast<std::uint8_t>(value >> 8);
}
void put32(Data& b, std::size_t at, std::uint32_t value) {
    put16(b, at, static_cast<std::uint16_t>(value));
    put16(b, at + 2, static_cast<std::uint16_t>(value >> 16));
}
void text(Data& b, std::size_t at, std::string_view value) {
    for (const char c : value) b.at(at++) = static_cast<std::uint8_t>(c);
}
Data ref(std::uint16_t id, std::string_view name = {}) {
    Data b(12);
    put16(b, 0, id);
    text(b, 2, name);
    return b;
}
Data doc(const std::vector<std::pair<std::string, Data>>& chunks) {
    Data b(12);
    text(b, 0, "BWD");
    put32(b, 8, 4096);
    auto all_chunks = std::vector<std::pair<std::string, Data>>{
        {"REV", {'1', '.', '2', '2'}}, {"DTBL", Data(20)}};
    all_chunks.insert(all_chunks.end(), chunks.begin(), chunks.end());
    for (const auto& [tag, payload] : all_chunks) {
        const auto at = b.size();
        b.resize(at + 8 + payload.size());
        text(b, at, tag);
        put32(b, at + 4, static_cast<std::uint32_t>(8 + payload.size()));
        std::copy(payload.begin(), payload.end(), b.begin() + static_cast<std::ptrdiff_t>(at + 8));
    }
    put32(b, 4, static_cast<std::uint32_t>(b.size()));
    return b;
}
struct Resource {
    std::string category;
    std::uint16_t id;
    std::string name, filename;
    Data data;
};
struct Fixture {
    std::filesystem::path directory;
    Fixture() {
        std::random_device random;
        for (int attempt = 0; attempt < 100; ++attempt) {
            directory = std::filesystem::temp_directory_path() /
                        ("mech2-chassis-" + std::to_string(std::rand()));
            if (std::filesystem::create_directory(directory)) return;
        }
        throw std::runtime_error("cannot create chassis fixture directory");
    }
    ~Fixture() { std::error_code error; std::filesystem::remove_all(directory, error); }
    mech2::Project load(const std::vector<Resource>& resources) const {
        std::map<std::string, std::vector<const Resource*>> groups;
        for (const auto& r : resources) groups[r.category].push_back(&r);
        Data b(26 + 24 * groups.size());
        text(b, 0, "PROJ"); text(b, 12, "DDIT");
        put32(b, 16, static_cast<std::uint32_t>(6 + 24 * groups.size()));
        put16(b, 24, static_cast<std::uint16_t>(groups.size()));
        std::size_t directory_index = 0;
        for (const auto& [category, entries] : groups) {
            std::uint16_t maximum_id = 0;
            for (const auto* r : entries) maximum_id = std::max(maximum_id, r->id);
            const auto used = static_cast<std::uint16_t>(maximum_id + 1);
            const auto index = b.size(), index_size = 22 + 8 * std::size_t(used);
            b.resize(index + index_size);
            const auto symbols = b.size(), symbols_size = 22 + 18 * std::size_t(used);
            b.resize(symbols + symbols_size);
            const auto dir = 26 + 24 * directory_index++;
            text(b, dir, category);
            put32(b, dir + 4, static_cast<std::uint32_t>(index));
            put32(b, dir + 8, static_cast<std::uint32_t>(index_size));
            put32(b, dir + 12, static_cast<std::uint32_t>(symbols));
            put32(b, dir + 16, static_cast<std::uint32_t>(symbols_size));
            text(b, index, "INDX"); put32(b, index + 4, static_cast<std::uint32_t>(index_size - 8));
            text(b, index + 12, category);
            put16(b, index + 16, used); put16(b, index + 18, used); put16(b, index + 20, used);
            text(b, symbols, "SYMB"); put32(b, symbols + 4, static_cast<std::uint32_t>(symbols_size - 8));
            text(b, symbols + 12, category); put16(b, symbols + 16, used);
            put16(b, symbols + 18, static_cast<std::uint16_t>(entries.size()));
            std::size_t symbol = 0;
            for (const auto* r : entries) {
                const auto at = b.size(), size = 62 + r->data.size();
                b.resize(at + size);
                text(b, at, "DATA"); put32(b, at + 4, static_cast<std::uint32_t>(size - 8));
                text(b, at + 12, category); put16(b, at + 24, r->id);
                text(b, at + 30, r->name); text(b, at + 46, r->filename);
                std::copy(r->data.begin(), r->data.end(), b.begin() + static_cast<std::ptrdiff_t>(at + 62));
                put32(b, index + 22 + r->id * 8, static_cast<std::uint32_t>(at));
                put32(b, index + 26 + r->id * 8, static_cast<std::uint32_t>(size));
                text(b, symbols + 22 + symbol * 18, r->name);
                put16(b, symbols + 38 + symbol++ * 18, r->id);
            }
        }
        put32(b, 4, static_cast<std::uint32_t>(b.size() - 8));
        const auto path = directory / "fixture.prj";
        std::ofstream stream(path, std::ios::binary | std::ios::trunc);
        stream.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
        stream.close(); check(bool(stream), "cannot write chassis fixture");
        return mech2::Project::load(path);
    }
};
const mech2::Entry& entry(const mech2::Project& project, std::string_view category, int id) {
    for (const auto& e : project.entries()) if (e.category == category && e.id == id) return e;
    throw std::runtime_error("fixture entry missing");
}
std::vector<Resource> resources() {
    Data table(49); put32(table, 0, 1);
    text(table, 4, "xx"); text(table, 7, "abc"); text(table, 11, "model");
    text(table, 20, "Fixture"); put32(table, 45, 75);
    Data geometry(28); put32(geometry, 0, 333); put32(geometry, 20, 30 * 65536); put32(geometry, 24, 77);
    Data names(24); text(names, 0, "TABL"); put32(names, 8, 1);
    const std::string alias = "alias";
    for (std::size_t i = 0; i < alias.size(); ++i)
        names[12 + i] = static_cast<std::uint8_t>(0u - static_cast<unsigned char>(alias[i]));
    put16(names, 22, 2);
    return {{"MTAB", 1, "MECH", "MECH.MTB", table},
            {"MEK", 1, "ABC00STD", "abc00std.mek", Data(24)},
            {"BWD", 1, "MODEL", "MODEL.BWD", doc({{"MGDF", ref(2, "wrong")}})},
            {"MGEO", 2, "PARAMS", "PARAMS.MGI", geometry},
            {"TABL", 5, "MGDTABLE", "MGDTABLE.TBL", names}};
}
void synthetic() {
    Fixture fixture;
    auto inputs = resources();
    auto project = fixture.load(inputs);
    auto bound = mech2::load_mech_chassis(project, entry(project, "MEK", 1));
    check(bound.model->id == 1 && bound.parameters->id == 2, "follow numeric MGDF rather than its name");
    check(bound.physics.ground_clearance == 333 && bound.physics.collision_radius == 77 &&
          bound.physics.torso_twist_limit_deg == 30, "load all verified geometry fields");

    inputs[2].data = doc({{"MGDF", ref(0xffff, "AlIaS")}});
    project = fixture.load(inputs);
    bound = mech2::load_mech_chassis(project, entry(project, "MEK", 1));
    check(bound.parameters->name == "PARAMS", "named selector uses TABL:5 alias lookup");
    for (auto malformed : {Data{1}, ref(0xffff), ref(0xfffe), ref(3, "alias"), ref(0xffff, "missing")}) {
        inputs[2].data = doc({{"MGDF", malformed}}); project = fixture.load(inputs);
        rejects([&] { (void)mech2::load_mech_chassis(project, entry(project, "MEK", 1)); });
    }
    inputs = resources(); inputs[1].filename = "BAD00STD.MEK";
    project = fixture.load(inputs);
    rejects([&] { (void)mech2::load_mech_chassis(project, entry(project, "MEK", 1)); });
    inputs = resources(); inputs[2].data = doc({}); project = fixture.load(inputs);
    rejects([&] { (void)mech2::load_chassis_physics(project, entry(project, "BWD", 1)); });
    inputs = resources();
    inputs[2].data = doc({{"MGDF", ref(2)}, {"MGDF", ref(1)}});
    inputs.push_back({"MGEO", 1, "OTHER", "OTHER.MGI", inputs[3].data});
    project = fixture.load(inputs);
    rejects([&] { (void)mech2::load_chassis_physics(project, entry(project, "BWD", 1)); });
    inputs = resources(); inputs[2].data = doc({{"INCL", ref(2, "child")}});
    inputs.push_back({"BWD", 2, "CHILD", "CHILD.BWD", doc({{"MGDF", ref(2)}})});
    project = fixture.load(inputs);
    check(mech2::load_mech_chassis(project, entry(project, "MEK", 1)).parameters->id == 2,
          "resolve MGDF in included chassis data");
    inputs = resources(); put32(inputs[3].data, 20, 0); project = fixture.load(inputs);
    bound = mech2::load_mech_chassis(project, entry(project, "MEK", 1));
    mech2::Simulation sim;
    sim.init_mech({}, bound.physics);
    check(sim.state().pos_y == 333, "initialize the model origin from selected MGDF clearance");
    mech2::AnalogControlState controls;
    controls.torso_yaw = 1;
    sim.step(1, controls);
    check(sim.state().torso_twist_deg == 0, "zero MGDF twist limit locks the torso");
}
void corpus(const std::filesystem::path& path) {
    const auto project = mech2::Project::load(path);
    const auto& table_entry = entry(project, "MTAB", 1);
    const auto table = mech2::parse_mtab_table(project.data(table_entry));
    std::size_t matched = 0, unsupported = 0;
    for (const auto& mek : project.entries()) {
        if (mek.category != "MEK") continue;
        const auto* record = table.find_by_code3(mek.filename.substr(0, 3));
        if (!record) {
            rejects([&] { (void)mech2::load_mech_chassis(project, mek); });
            ++unsupported; continue;
        }
        const auto bound = mech2::load_mech_chassis(project, mek);
        check(bound.physics.collision_radius > 0 && bound.physics.ground_clearance > 0,
              "corpus chassis has real geometry parameters");
        if (mek.filename == "TBR00STD.MEK") {
            check(bound.model->filename == "TIMBRWLF.BWD" && bound.parameters->filename == "TIMBRWLF.MGI",
                  "Timber Wolf resolves its own model and MGEO");
            check(bound.physics.ground_clearance == 550 && bound.physics.collision_radius == 545 &&
                  bound.physics.torso_twist_limit_deg == 90, "Timber Wolf corpus geometry values");
        }
        if (mek.filename == "KTF00STD.MEK")
            check(bound.model->filename == "KITFOX.BWD" && bound.physics.collision_radius == 450,
                  "Kit Fox is selected from its actual KTF prefix");
        ++matched;
    }
    check(matched == 76 && unsupported == 21, "cover all 97 corpus loadout selections");
    std::cout << "Corpus chassis bindings: " << matched << ", explicit unsupported loadouts: " << unsupported << '\n';
}
} // namespace
int main(int argc, char** argv) {
    try {
        synthetic();
        if (argc == 2) corpus(argv[1]);
        std::cout << "chassis binding tests passed\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n'; return 1;
    }
}
