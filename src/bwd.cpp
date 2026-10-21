#include "mech2/bwd.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <fstream>
#include <set>
#include <stdexcept>

namespace mech2 {
namespace {
using Bytes = std::span<const std::uint8_t>;
[[noreturn]] void fail(const std::string& message) { throw std::runtime_error("BWD traversal: " + message); }
Bytes slice(Bytes bytes, std::size_t offset, std::size_t size) {
    if (offset > bytes.size() || size > bytes.size() - offset) fail("truncated record");
    return bytes.subspan(offset, size);
}
std::uint32_t u32(Bytes bytes, std::size_t offset) {
    const auto b = slice(bytes, offset, 4);
    return std::uint32_t(b[0]) | (std::uint32_t(b[1]) << 8) |
           (std::uint32_t(b[2]) << 16) | (std::uint32_t(b[3]) << 24);
}
std::int16_t s16(Bytes bytes, std::size_t offset) {
    const auto b = slice(bytes, offset, 2);
    return std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(b[0] | (std::uint16_t(b[1]) << 8)));
}
std::string text(Bytes bytes) {
    std::string result;
    for (const auto c : bytes) { if (!c) break; result += static_cast<char>(c); }
    return result;
}
std::string folded(std::string value) {
    for (auto& c : value) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return value;
}
std::string reference_name(Bytes bytes, std::size_t offset) {
    if (offset >= bytes.size()) fail("reference name is missing");
    // INCL's 20-byte chunks have only ten bytes after the ID, although the
    // original helper copies twelve. Never reproduce its cross-chunk overread.
    return text(bytes.subspan(offset, std::min<std::size_t>(12, bytes.size() - offset)));
}
Chunk chunk_at(Bytes bytes, std::size_t offset, std::uint32_t maximum) {
    const auto size = u32(bytes, offset + 4);
    if (size < 8 || size > maximum) fail("chunk length outside header bounds");
    const auto record = slice(bytes, offset, size);
    return {text(record.first(4)), offset, record.subspan(8)};
}
bool inside(const std::filesystem::path& root, const std::filesystem::path& candidate) {
    auto child = candidate.begin();
    for (auto parent = root.begin(); parent != root.end(); ++parent, ++child)
        if (child == candidate.end() || *parent != *child) return false;
    return true;
}

class Walker {
public:
    Walker(const Project& project, const BwdWalkOptions& options, const BwdVisitor& visitor)
        : project_(project), options_(options), visitor_(visitor) {
        if (options_.loose_directory) {
            std::error_code error;
            root_ = std::filesystem::canonical(*options_.loose_directory, error);
            if (error || !std::filesystem::is_directory(*root_)) fail("loose directory is unavailable");
        }
    }
    BwdWalkResult run(const BwdReference& reference) {
        visit(reference, 0);
        return result_;
    }
private:
    const Entry* archive_id(int id) const {
        for (const auto& entry : project_.entries())
            if (entry.category == "BWD" && entry.id == id) return &entry;
        return nullptr;
    }
    const Entry* archive_name(const std::string& name) const {
        const auto query = folded(name);
        for (const auto& entry : project_.entries())
            if (entry.category == "BWD" && folded(entry.name) == query) return &entry;
        return nullptr;
    }
    std::optional<std::filesystem::path> loose_path(std::string name) const {
        if (name.empty() || name == "." || name == "..") fail("invalid loose basename");
        for (const unsigned char c : name)
            if (c < 32 || c == 127 || c == '/' || c == '\\' || c == ':' || c == 0)
                fail("unsafe loose basename");
        if (name.find('.') == std::string::npos) name += ".BWD";
        if (!root_) return std::nullopt;
        std::optional<std::filesystem::path> found;
        for (const auto& entry : std::filesystem::directory_iterator(*root_)) {
            if (folded(entry.path().filename().string()) != folded(name)) continue;
            if (found) fail("ambiguous case-insensitive loose filename");
            std::error_code error;
            const auto resolved = std::filesystem::canonical(entry.path(), error);
            if (error || !inside(*root_, resolved)) fail("loose file escapes configured directory");
            if (!std::filesystem::is_regular_file(resolved)) fail("loose BWD is not a regular file");
            found = resolved;
        }
        return found;
    }
    BwdSource select(const BwdReference& reference) const {
        const Entry* entry = nullptr;
        if (reference.id < -2) fail("unsupported negative resource selector");
        if (reference.id == -1) {
            entry = archive_name(reference.name);
            // The original reports 0x3d before attempting a loose override.
            if (!entry) fail("named archive BWD not found: " + reference.name);
        } else if (reference.id >= 0) {
            entry = archive_id(reference.id);
        }
        if (reference.id == -2 || options_.prefer_loose_files) {
            // Numeric references can omit a name in the archive-only mode.
            // An empty override name simply has no loose candidate.
            if (!reference.name.empty()) {
                if (const auto path = loose_path(reference.name))
                    return {path->stem().string(), nullptr, *path};
                if (const auto* written = project_.loose_document(reference.name))
                    return {reference.name, nullptr, {}, written};
            } else if (reference.id == -2) {
                fail("external BWD name is empty");
            }
            if (reference.id == -2) fail("external BWD not found: " + reference.name);
        }
        if (!entry) fail("archive BWD identifier not found: " + std::to_string(reference.id));
        return {entry->name, entry, {}};
    }
    std::vector<std::uint8_t> read_loose(const std::filesystem::path& path) const {
        constexpr std::uintmax_t maximum = 64u * 1024u * 1024u;
        std::ifstream file(path, std::ios::binary | std::ios::ate);
        if (!file) fail("cannot open loose BWD");
        const auto size = file.tellg();
        if (size < 0 || static_cast<std::uintmax_t>(size) > maximum) fail("loose BWD exceeds 64 MiB");
        std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
        file.seekg(0);
        if (!file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())))
            fail("cannot read complete loose BWD");
        return bytes;
    }
    void visit(const BwdReference& reference, std::size_t depth) {
        if (depth > options_.max_depth) fail("depth budget exceeded");
        if (result_.documents >= options_.max_documents) fail("document budget exceeded");
        const auto source = select(reference);
        const auto identity = source.archive_entry ? "archive:" + std::to_string(source.archive_entry->id)
                            : source.written ? "written:" + folded(source.name)
                                             : "loose:" + source.loose_path.generic_string();
        if (!active_.insert(identity).second) fail("active reference cycle at " + source.name);
        const auto loose = source.archive_entry || source.written ? std::vector<std::uint8_t>{} : read_loose(source.loose_path);
        const Bytes bytes = source.archive_entry ? project_.data(*source.archive_entry)
                          : source.written ? Bytes(*source.written) : Bytes(loose);
        if (text(slice(bytes, 0, 4)) != "BWD" || u32(bytes, 0) != 0x00445742u)
            fail("unexpected document signature");
        if (u32(bytes, 4) != bytes.size()) fail("document length mismatch");
        const auto maximum = u32(bytes, 8);
        const auto revision = chunk_at(bytes, 12, maximum);
        constexpr std::array<std::uint8_t, 4> minimum_revision{'1', '.', '2', '2'};
        if (revision.tag != "REV" || revision.payload.size() < 4) fail("REV must be the first chunk");
        if (std::lexicographical_compare(revision.payload.begin(), revision.payload.begin() + 4,
                                         minimum_revision.begin(), minimum_revision.end()))
            fail("BWD revision precedes 1.22");
        const auto table = chunk_at(bytes, revision.offset + 8 + revision.payload.size(), maximum);
        if (table.tag != "DTBL" || table.payload.size() < 20) fail("DTBL must be the second chunk with its count fields");
        ++result_.documents;
        if (source.archive_entry) ++result_.archive_documents; else ++result_.loose_documents;
        result_.max_depth = std::max(result_.max_depth, depth);
        for (std::size_t offset = 12; offset < bytes.size();) {
            if (result_.chunks >= options_.max_chunks) fail("chunk budget exceeded");
            const auto chunk = chunk_at(bytes, offset, maximum);
            ++result_.chunks;
            if (visitor_) visitor_(source, chunk, depth);
            if (chunk.tag == "STBL") {
                if (chunk.payload.size() % 12 != 0) fail("STBL payload is not a multiple of twelve");
                substitutions_.clear(); substitution_index_ = 0;
                for (std::size_t slot = 0; slot < chunk.payload.size(); slot += 12)
                    substitutions_.push_back(text(chunk.payload.subspan(slot, 12)));
                have_substitutions_ = true;
            } else if (chunk.tag == "INCL") {
                BwdReference next{s16(chunk.payload, 0), reference_name(chunk.payload, 2)};
                // FUN_10040800: an INCL named ^... takes the next STBL name (FUN_10040550's table).
                if ((next.id == -1 || next.id == -2) && !next.name.empty() && next.name.front() == '^') {
                    if (!have_substitutions_) fail("INCL requires a preceding STBL");
                    if (substitution_index_ >= substitutions_.size()) fail("STBL substitutions exhausted");
                    next.name = substitutions_[substitution_index_++];
                }
                visit(next, depth + 1);
            } else if (chunk.tag == "GPS") {
                // Only follow the resource; actor/state handling is outside this API.
                visit({s16(chunk.payload, 2), reference_name(chunk.payload, 28)}, depth + 1);
            }
            offset += 8 + chunk.payload.size();
        }
        active_.erase(identity);
        // STBL storage/index intentionally remain global across child return.
    }
    const Project& project_;
    const BwdWalkOptions& options_;
    const BwdVisitor& visitor_;
    std::optional<std::filesystem::path> root_;
    BwdWalkResult result_;
    std::set<std::string> active_;
    std::vector<std::string> substitutions_;
    std::size_t substitution_index_{};
    bool have_substitutions_{};
};
}

BwdWalkResult walk_bwd(const Project& project, const BwdReference& reference,
                       const BwdWalkOptions& options, const BwdVisitor& visitor) {
    return Walker(project, options, visitor).run(reference);
}
BwdWalkResult walk_bwd(const Project& project, const Entry& entry,
                       const BwdWalkOptions& options, const BwdVisitor& visitor) {
    if (entry.category != "BWD" || entry.id > 32767) fail("root entry is not a supported BWD identifier");
    return walk_bwd(project, BwdReference{static_cast<std::int16_t>(entry.id), entry.name}, options, visitor);
}
} // namespace mech2

namespace mech2 {
namespace {
void put16(std::vector<std::uint8_t>& out, std::size_t at, std::uint16_t value) {
    out[at] = static_cast<std::uint8_t>(value);
    out[at + 1] = static_cast<std::uint8_t>(value >> 8);
}
void put32(std::vector<std::uint8_t>& out, std::size_t at, std::uint32_t value) {
    for (int i = 0; i < 4; ++i) out[at + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(value >> (8 * i));
}
std::int32_t resource_id(const Project& project, const char* category, const std::string& name) {
    const auto query = folded(name);
    for (const auto& entry : project.entries())
        if (entry.category == category && folded(entry.name) == query) return entry.id;
    return -1;
}
} // namespace

std::vector<std::uint8_t> native_shell_star(const Project& project, const std::vector<ShellStarPilot>& pilots,
                                            std::int32_t star, std::int32_t skill) {
    // FUN_10001b41's 3-letter MEK prefix -> model table (0x10086484).
    static constexpr std::array<std::pair<const char*, const char*>, 18> models{{
        {"frm", "firemoth"}, {"ktf", "kitfox"}, {"jnr", "jenner"}, {"nva", "nova"}, {"stm", "strmcrow"},
        {"mdg", "maddog"}, {"hlb", "hellbrgr"}, {"rfl", "rifleman"}, {"smn", "summoner"},
        {"tbr", "timbrwlf"}, {"grg", "gargoyle"}, {"whm", "warhammr"}, {"mrd", "marauder"},
        {"whk", "warhawk"}, {"drw", "direwolf"}, {"ele", "elementl"}, {"tar", "tarantul"},
        {"btm", "btllmstr"}}};
    // AI words by skill (0x10076130, ten bytes a row).
    static constexpr std::array<std::array<std::uint16_t, 5>, 9> skills{{
        {0, 0, 0, 0, 0}, {1, 850, 1, 850, 1}, {2, 700, 1, 700, 2}, {3, 650, 1, 650, 2},
        {3, 550, 1, 550, 3}, {4, 450, 1, 450, 3}, {4, 350, 1, 350, 4}, {5, 300, 1, 300, 4},
        {5, 250, 1, 250, 5}}};
    // FUN_10001a14: BWD (length, largest chunk), REV "1.22" and an empty 0x1c DTBL.
    std::vector<std::uint8_t> out(12 + 12 + 0x1c, 0);
    std::copy_n("BWD", 4, out.begin());
    std::copy_n("REV", 4, out.begin() + 12);
    put32(out, 16, 0xc);
    std::copy_n("1.22", 4, out.begin() + 20);
    std::copy_n("DTBL", 4, out.begin() + 24);
    put32(out, 28, 0x1c);
    std::uint32_t largest = 0x1c;
    for (std::size_t index = 0; index < pilots.size(); ++index) {
        const auto& mek = pilots[index].mek;
        const auto model = std::find_if(models.begin(), models.end(), [&](const auto& m) {
            return mek.size() >= 3 && folded(mek.substr(0, 3)) == folded(m.first); });
        if (model == models.end()) continue;
        const auto level = star == 0 ? 0 : std::clamp(skill, 1, 8);
        // FUN_10001b41: a 0x5a-byte GPS record, padded to 0x5c by FUN_1000198f.
        std::vector<std::uint8_t> gps(0x5c, 0);
        std::copy_n("GPS", 4, gps.begin());
        put32(gps, 4, 0x5c);
        const bool stock = mek.size() >= 8 && folded(mek.substr(5, 3)) == "std";
        put16(gps, 8, static_cast<std::uint16_t>(stock ? resource_id(project, "MEK", mek) : -2));
        put16(gps, 10, static_cast<std::uint16_t>(resource_id(project, "BWD", model->second)));
        gps[12] = static_cast<std::uint8_t>(star);
        gps[13] = index == 0;
        gps[14] = index == 0 && star == 0 ? 0 : 2;
        for (std::size_t w = 0; w < 5; ++w) put16(gps, 16 + 2 * w, skills[static_cast<std::size_t>(level)][w]);
        put16(gps, 0x20, 6);
        put16(gps, 0x22, 0x400);
        std::copy_n(model->second, std::min<std::size_t>(8, std::strlen(model->second)), gps.begin() + 0x24);
        std::copy_n(mek.begin(), std::min<std::size_t>(8, mek.size()), gps.begin() + 0x2d);
        const auto& pilot = pilots[index].pilot;
        std::copy_n(pilot.begin(), std::min<std::size_t>(15, pilot.size()), gps.begin() + 0x36);
        out.insert(out.end(), gps.begin(), gps.end());
        largest = std::max<std::uint32_t>(largest, 0x5c);
    }
    put32(out, 4, static_cast<std::uint32_t>(out.size()));
    put32(out, 8, largest);
    return out;
}
} // namespace mech2
