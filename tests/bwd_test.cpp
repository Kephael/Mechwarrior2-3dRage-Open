#include "mech2/bwd.hpp"
#include <cstdlib>
#include <algorithm>
#include <fstream>
#include <iostream>
#include <random>
#include <stdexcept>

namespace {
using Data = std::vector<std::uint8_t>;
void check(bool condition, const char* message) { if (!condition) throw std::runtime_error(message); }
template<class F> void rejects(F action) {
    bool rejected = false;
    try { action(); } catch (const std::runtime_error&) { rejected = true; }
    check(rejected, "invalid traversal accepted");
}
void put16(Data& data, std::size_t at, std::uint16_t value) {
    data.at(at) = static_cast<std::uint8_t>(value); data.at(at + 1) = static_cast<std::uint8_t>(value >> 8);
}
void put32(Data& data, std::size_t at, std::uint32_t value) {
    put16(data, at, static_cast<std::uint16_t>(value)); put16(data, at + 2, static_cast<std::uint16_t>(value >> 16));
}
void putstr(Data& data, std::size_t at, const std::string& value) {
    for (const auto c : value) data.at(at++) = static_cast<std::uint8_t>(c);
}
Data chunk(const std::string& tag, Data payload = {}) {
    Data result(8 + payload.size()); putstr(result, 0, tag);
    put32(result, 4, static_cast<std::uint32_t>(result.size()));
    std::copy(payload.begin(), payload.end(), result.begin() + 8); return result;
}
Data doc(const std::vector<Data>& chunks = {}) {
    Data result(12); putstr(result, 0, "BWD");
    const auto add = [&](const Data& value) { result.insert(result.end(), value.begin(), value.end()); };
    add(chunk("REV", {'1', '.', '2', '2'})); add(chunk("DTBL", Data(20)));
    for (const auto& value : chunks) add(value);
    put32(result, 4, static_cast<std::uint32_t>(result.size())); put32(result, 8, 4096); return result;
}
Data reference(const std::string& name, std::int16_t id = -2, bool gps = false) {
    Data result(gps ? 40 : 12);
    put16(result, gps ? 2 : 0, static_cast<std::uint16_t>(id));
    putstr(result, gps ? 28 : 2, name);
    return chunk(gps ? "GPS" : "INCL", result);
}
Data stbl(const std::vector<std::string>& names) {
    Data result(names.size() * 12);
    for (std::size_t i = 0; i < names.size(); ++i) putstr(result, i * 12, names[i]);
    return chunk("STBL", result);
}
struct Fixture {
    std::filesystem::path directory;
    Fixture() {
        std::random_device random;
        for (unsigned i = 0; i < 100; ++i) {
            directory = std::filesystem::temp_directory_path() / ("mech2-bwd-test-" + std::to_string(std::rand()));
            if (std::filesystem::create_directory(directory)) return;
        }
        throw std::runtime_error("cannot create fixture directory");
    }
    ~Fixture() { std::error_code error; std::filesystem::remove_all(directory, error); }
    void file(const std::string& name, const Data& bytes) {
        std::ofstream output(directory / name, std::ios::binary);
        output.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        if (!output) throw std::runtime_error("cannot write fixture");
    }
    mech2::Project empty_project() {
        Data data(26); putstr(data, 0, "PROJ"); put32(data, 4, 18);
        putstr(data, 12, "DDIT"); put32(data, 16, 6);
        file("empty.prj", data); return mech2::Project::load(directory / "empty.prj");
    }
    mech2::Project archive_project() {
        const auto payload = doc({chunk("ARCH")});
        const auto record_size = 62 + payload.size();
        Data data(146 + record_size); putstr(data, 0, "PROJ"); put32(data, 4, static_cast<std::uint32_t>(data.size() - 8));
        putstr(data, 12, "DDIT"); put32(data, 16, 30); put16(data, 24, 1);
        putstr(data, 26, "BWD"); put32(data, 30, 50); put32(data, 34, 38); put32(data, 38, 88); put32(data, 42, 58);
        putstr(data, 50, "INDX"); put32(data, 54, 30); putstr(data, 62, "BWD");
        put16(data, 66, 2); put16(data, 68, 2); put16(data, 70, 2);
        put32(data, 80, 146); put32(data, 84, static_cast<std::uint32_t>(record_size));
        putstr(data, 88, "SYMB"); put32(data, 92, 50); putstr(data, 100, "BWD");
        put16(data, 104, 2); put16(data, 106, 1); putstr(data, 110, "archive"); put16(data, 126, 1);
        putstr(data, 146, "DATA"); put32(data, 150, static_cast<std::uint32_t>(record_size - 8));
        putstr(data, 158, "BWD"); put16(data, 170, 1); putstr(data, 176, "archive"); putstr(data, 192, "ARCHIVE.BWD");
        std::copy(payload.begin(), payload.end(), data.begin() + 208);
        file("archive.prj", data); return mech2::Project::load(directory / "archive.prj");
    }
};

void order_and_substitution() {
    Fixture f; const auto project = f.empty_project();
    f.file("ROOT.BWD", doc({stbl({"child", "wrong"}), reference("^first"), reference("^next"), chunk("DONE")}));
    f.file("Child.bWd", doc({stbl({"nested", "tail"}), reference("^nested")}));
    f.file("nested.BWD", doc()); f.file("tail.BWD", doc());
    mech2::BwdWalkOptions options; options.loose_directory = f.directory;
    std::vector<std::string> sequence;
    const auto result = mech2::walk_bwd(project, mech2::BwdReference{-2, "root"}, options,
        [&](const auto& source, const auto& c, std::size_t depth) {
            sequence.push_back(source.name + ":" + c.tag + ":" + std::to_string(depth));
        });
    check(result.documents == 4 && result.loose_documents == 4 && result.archive_documents == 0 && result.max_depth == 2,
          "global STBL document result");
    check(sequence == std::vector<std::string>{"ROOT:REV:0", "ROOT:DTBL:0", "ROOT:STBL:0", "ROOT:INCL:0",
          "Child:REV:1", "Child:DTBL:1", "Child:STBL:1", "Child:INCL:1", "nested:REV:2", "nested:DTBL:2",
          "ROOT:INCL:0", "tail:REV:1", "tail:DTBL:1", "ROOT:DONE:0"}, "pre-order and child STBL persistence");
    check(result.chunks == sequence.size(), "callback/chunk count mismatch");
    f.file("repeat.BWD", doc({reference("tail"), reference("TAIL")}));
    check(mech2::walk_bwd(project, {-2, "repeat"}, options, {}).documents == 3, "nonactive repeat incorrectly treated as cycle");
    f.file("gps.BWD", doc({stbl({"wrong"}), reference("^literal", -2, true)}));
    f.file("^literal.BWD", doc());
    check(mech2::walk_bwd(project, {-2, "gps"}, options, {}).documents == 2, "GPS incorrectly consumed STBL substitution");
}

void selection_policy() {
    Fixture f; const auto project = f.archive_project();
    f.file("Archive.BwD", doc({chunk("LOOS")})); f.file("onlyloose.BWD", doc());
    mech2::BwdWalkOptions options; options.loose_directory = f.directory;
    const auto visit = [&](mech2::BwdReference reference) { return mech2::walk_bwd(project, reference, options, {}); };
    check(visit({1, "archive"}).archive_documents == 1, "numeric selector must default to archive");
    check(visit({-1, "ARCHIVE"}).archive_documents == 1, "case-insensitive archive name lookup");
    check(visit({-2, "archive.BWD"}).loose_documents == 1, "external selector must choose loose");
    check(mech2::walk_bwd(project, project.entries()[0], options, {}).archive_documents == 1, "Entry root overload");
    options.prefer_loose_files = true;
    check(visit({1, "archive"}).loose_documents == 1 && visit({-1, "archive"}).loose_documents == 1, "loose preference override");
    check(visit({1, "missing"}).archive_documents == 1, "missing loose override must fall back to numeric archive");
    rejects([&] { visit({-1, "onlyloose"}); });
    rejects([&] { visit({-3, "archive"}); });
    rejects([&] { visit({-2, "missing"}); });
    options.loose_directory.reset();
    rejects([&] { visit({-2, "archive"}); });
    check(visit({1, "archive"}).archive_documents == 1, "preference without loose directory falls back");
}

void rejects_malformed() {
    Fixture f; const auto project = f.empty_project();
    mech2::BwdWalkOptions options; options.loose_directory = f.directory;
    const auto visit = [&](const std::string& name) { return mech2::walk_bwd(project, {-2, name}, options, {}); };
    f.file("self.BWD", doc({reference("self")})); rejects([&] { visit("self"); });
    f.file("a.BWD", doc({reference("b")})); f.file("b.BWD", doc({reference("a")})); rejects([&] { visit("a"); });
    f.file("nostbl.BWD", doc({reference("^name")})); rejects([&] { visit("nostbl"); });
    f.file("exhaust.BWD", doc({stbl({}), reference("^name")})); rejects([&] { visit("exhaust"); });
    f.file("badstbl.BWD", doc({chunk("STBL", Data(13))})); rejects([&] { visit("badstbl"); });
    f.file("badincl.BWD", doc({chunk("INCL", Data(1))})); rejects([&] { visit("badincl"); });
    f.file("badgps.BWD", doc({chunk("GPS", Data(28))})); rejects([&] { visit("badgps"); });
    auto old = doc(); old[22] = '1'; f.file("old.BWD", old); rejects([&] { visit("old"); });
    auto missing = doc(); missing[12] = 'X'; f.file("norev.BWD", missing); rejects([&] { visit("norev"); });
    missing = doc(); missing[24] = 'X'; f.file("nodtbl.BWD", missing); rejects([&] { visit("nodtbl"); });
    auto invalid = doc(); put32(invalid, 16, 0); f.file("zero.BWD", invalid); rejects([&] { visit("zero"); });
    invalid = doc(); put32(invalid, 4, 1); f.file("length.BWD", invalid); rejects([&] { visit("length"); });
    invalid = doc(); put32(invalid, 8, 8); f.file("maximum.BWD", invalid); rejects([&] { visit("maximum"); });
    f.file("empty.BWD", doc());
    rejects([&] { visit("../empty"); }); rejects([&] { visit("..\\empty"); }); rejects([&] { visit("/empty"); });
    rejects([&] { visit("C:empty"); }); rejects([&] { visit(""); });
    // Two names that differ only in case are ambiguous. Windows and macOS volumes hold one
    // file for both, so there the second write replaces the first and nothing is ambiguous.
    f.file("EMPTY.bwd", doc());
    if (std::filesystem::exists(f.directory / "empty.BWD") &&
        !std::filesystem::equivalent(f.directory / "empty.BWD", f.directory / "EMPTY.bwd"))
        rejects([&] { visit("empty"); });
    else visit("empty");
    f.file("chain.BWD", doc({reference("leaf")})); f.file("leaf.BWD", doc());
    options.max_depth = 0; rejects([&] { visit("chain"); });
    options.max_depth = 64; options.max_documents = 1; rejects([&] { visit("chain"); });
    options.max_documents = 4096; options.max_chunks = 1; rejects([&] { visit("leaf"); });
    options.max_chunks = 0; rejects([&] { visit("leaf"); });
    options.max_chunks = 1000000;
    Fixture outside; outside.file("outside.BWD", doc());
    std::error_code error;
    std::filesystem::create_symlink(outside.directory / "outside.BWD", f.directory / "escape.BWD", error);
    if (!error) rejects([&] { visit("escape"); });
    // Sparse fixture checks the size cap without allocating its contents.
    f.file("huge.BWD", {}); std::filesystem::resize_file(f.directory / "huge.BWD", 64u * 1024u * 1024u + 1);
    rejects([&] { visit("huge"); });
}

void corpus(const char* path) {
    const auto project = mech2::Project::load(path);
    mech2::BwdWalkOptions options; options.loose_directory = std::filesystem::path(path).parent_path();
    const auto find = [&](const std::string& filename) -> const mech2::Entry& {
        const auto it = std::find_if(project.entries().begin(), project.entries().end(), [&](const auto& entry) { return entry.filename == filename; });
        if (it == project.entries().end()) throw std::runtime_error("missing corpus BWD");
        return *it;
    };
    const auto shot = mech2::walk_bwd(project, find("MW2_SHT1.BWD"), options, {});
    check(shot.documents == 2 && shot.archive_documents == 2 && shot.loose_documents == 0,
          "MW2_SHT1 include traversal");
    std::cout << "MW2_SHT1: " << shot.documents << " documents, " << shot.chunks << " chunks\n";
    // This supplied external star contains two GPS references into the archive.
    const auto star = mech2::walk_bwd(project, {-2, "EN00STAR"}, options, {});
    check(star.documents == 3 && star.loose_documents == 1 && star.archive_documents == 2,
          "EN00STAR loose GPS traversal");
    std::cout << "EN00STAR: " << star.documents << " documents, " << star.chunks << " chunks\n";
}
}

int main(int argc, char** argv) {
    try {
        order_and_substitution(); selection_policy(); rejects_malformed();
        if (argc > 1) corpus(argv[1]);
        std::cout << "BWD traversal tests passed\n"; return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n'; return 1;
    }
}
