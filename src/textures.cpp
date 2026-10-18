#include "mech2/textures.hpp"
#include "mech2/bwd.hpp"
#include <algorithm>
#include <bit>
#include <cctype>
#include <stdexcept>

namespace mech2 {
namespace {
std::size_t index(int value) {
    if (value < 0 || value >= static_cast<int>(TextureTable::capacity))
        throw std::runtime_error("texture table index outside 0..511");
    return static_cast<std::size_t>(value);
}
std::uint16_t u16(std::span<const std::uint8_t> data, std::size_t at) {
    if (at > data.size() || data.size() - at < 2)
        throw std::runtime_error("truncated bitmap-table chunk");
    return static_cast<std::uint16_t>(data[at] | (static_cast<unsigned>(data[at + 1]) << 8));
}
std::int16_t s16(std::span<const std::uint8_t> data, std::size_t at) {
    return std::bit_cast<std::int16_t>(u16(data, at));
}
std::string lower(std::string value) {
    for (auto& c : value) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return value;
}
}

TextureTable::TextureTable() {
    for (auto& group : groups_) group.fill(-1);
}

void TextureTable::add_frame(int image, int requested_group) {
    if (image <= 0 || image > 32767)
        throw std::runtime_error("CEL identifier must be a positive signed 16-bit value");
    if (requested_group == -1) {
        if (increment_pending_) {
            ++current_group_;
            increment_pending_ = false;
        }
        requested_group = current_group_;
    }
    auto& frames = groups_[index(requested_group)];
    std::size_t frame = 0;
    if (frames[0] > 0) {
        last_added_group_animated_ = true;
        frame = 1;
        while (frame < frames.size() && frames[frame] != -1) ++frame;
        if (frame == frames.size()) throw std::runtime_error("bitmap group exceeds 32 frames");
    } else {
        last_added_group_animated_ = false;
    }
    frames[frame] = static_cast<std::int16_t>(image);
}

void TextureTable::bind(int id, int requested_group) {
    auto& record = bindings_[index(id)];
    if (requested_group == -1) {
        increment_pending_ = true;
        requested_group = current_group_;
    }
    index(requested_group);
    record.group = static_cast<std::int16_t>(requested_group);
    record.frame = 0;
    record.state = 1;
    record.mode = 1;
    if (last_added_group_animated_) record.period = 45;
    // The original does not reset last_tick or a static group's prior period.
}

void TextureTable::set_period(int id, std::uint16_t period) {
    bindings_[index(id)].period = period;
}
void TextureTable::set_mode(int id, std::uint16_t mode) {
    auto& record = bindings_[index(id)];
    if (record.state != -2) record.mode = mode;
    if (record.period == 0) record.period = 45;
}

void TextureTable::advance(std::uint32_t tick) {
    for (auto& record : bindings_) {
        if (record.state < 0 || record.mode == 0 || record.period == 0) continue;
        const auto& frames = groups_[index(record.group)];
        if (record.last_tick == 0) record.last_tick = tick;
        const auto elapsed = std::bit_cast<std::int32_t>(tick - record.last_tick);
        const auto steps = elapsed / static_cast<std::int32_t>(record.period);
        if (steps <= 0) continue;
        const auto old_frame = record.frame;
        // Public mutations only append positive frames contiguously. Modulo is
        // equivalent to the original per-step 0x1f mask / invalid-slot reset.
        const auto end = std::find_if(frames.begin(), frames.end(), [](auto id) { return id < 1; });
        const auto length = static_cast<std::uint32_t>(end - frames.begin());
        record.frame = length == 0 ? 0 : static_cast<std::uint16_t>(
            (record.frame + static_cast<std::uint32_t>(steps)) % length);
        if (record.mode == 2 && record.frame < old_frame) {
            record.mode = 0;
            record.frame = 0;
        }
        const auto consumed = static_cast<std::uint32_t>(steps) * record.period;
        record.last_tick += consumed;
    }
}

std::optional<std::uint16_t> TextureTable::image_id(int id) const {
    const auto& record = bindings_[index(id)];
    if (record.group < 0) return std::nullopt;
    const auto image = groups_[index(record.group)][record.frame];
    if (image < 1) return std::nullopt;
    return static_cast<std::uint16_t>(image);
}
const TextureBinding& TextureTable::binding(int id) const { return bindings_[index(id)]; }
const TextureTable::Group& TextureTable::group(int id) const { return groups_[index(id)]; }
std::size_t TextureTable::binding_count() const noexcept {
    return static_cast<std::size_t>(std::count_if(bindings_.begin(), bindings_.end(), [](const auto& b) { return b.group >= 0; }));
}
std::size_t TextureTable::group_count() const noexcept {
    return static_cast<std::size_t>(std::count_if(groups_.begin(), groups_.end(), [](const auto& g) { return g[0] > 0; }));
}

namespace {
void apply_bitmap_command(const Project& project,TextureTable& table,const Chunk& chunk) {
        if (chunk.tag == "BMPJ") {
            int image = s16(chunk.payload, 0);
            if (image == -1) {
                if (chunk.payload.size() < 3) throw std::runtime_error("missing BMPJ resource name");
                const auto begin = chunk.payload.begin() + 2;
                const auto end = std::find(begin, chunk.payload.end(), 0);
                if (end == chunk.payload.end()) throw std::runtime_error("unterminated BMPJ resource name");
                const std::string name(begin, end);
                const auto match = std::find_if(project.entries().begin(), project.entries().end(), [&](const auto& candidate) {
                    return candidate.category == "CEL" && lower(candidate.name) == lower(name);
                });
                if (match == project.entries().end()) throw std::runtime_error("BMPJ CEL name not found");
                image = match->id;
            }
            if (std::none_of(project.entries().begin(), project.entries().end(), [&](const auto& candidate) {
                return candidate.category == "CEL" && candidate.id == image;
            })) throw std::runtime_error("BMPJ CEL identifier not found");
            table.add_frame(image);
        } else if (chunk.tag == "BMID") {
            u16(chunk.payload, 2); // Validate stored second word; loader ignores it.
            table.bind(s16(chunk.payload, 0));
        } else if (chunk.tag == "BSEC") {
            table.set_period(s16(chunk.payload, 0), u16(chunk.payload, 2));
            table.set_mode(s16(chunk.payload, 0), 1);
        } else if (chunk.tag == "BMEN") {
            table.set_mode(s16(chunk.payload, 0), u16(chunk.payload, 2));
        }
}
}

TextureTable load_texture_table(const Project& project, const Entry& entry) {
    if (entry.category != "BWD") throw std::runtime_error("bitmap table requires a BWD resource");
    TextureTable table;
    for(const auto& chunk:parse_bwd(project.data(entry))) {
        if(chunk.tag=="INCL" || chunk.tag=="GPS")
            throw std::runtime_error("standalone bitmap table requires recursive loading for "+chunk.tag);
        apply_bitmap_command(project,table,chunk);
    }
    return table;
}

TextureTable load_texture_table_recursive(const Project& project,const Entry& entry,
                                          const BwdWalkOptions& options) {
    TextureTable table;
    walk_bwd(project,entry,options,[&](const BwdSource&,const Chunk& chunk,std::size_t) {
        apply_bitmap_command(project,table,chunk);
    });
    return table;
}
} // namespace mech2
