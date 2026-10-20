#include "mech2/smacker.hpp"

#include <algorithm>
#include <stdexcept>

namespace mech2 {
namespace {

[[noreturn]] void invalid(const char* message) { throw std::runtime_error(std::string("Smacker: ") + message); }

std::uint32_t u32(std::span<const std::uint8_t> b, std::size_t at) {
    if (at + 4 > b.size()) invalid("truncated");
    return static_cast<std::uint32_t>(b[at]) | static_cast<std::uint32_t>(b[at + 1]) << 8 |
        static_cast<std::uint32_t>(b[at + 2]) << 16 | static_cast<std::uint32_t>(b[at + 3]) << 24;
}

// Bits are read least significant first from little-endian bytes, through a 64-bit
// window; reads past the end fail.
class BitReader {
public:
    explicit BitReader(std::span<const std::uint8_t> data) : data_(data.data()), size_(data.size()) {}
    std::uint32_t peek(unsigned count) {
        refill();
        return static_cast<std::uint32_t>(window_ & ((std::uint64_t{1} << count) - 1));
    }
    void skip(unsigned count) {
        refill();
        if (count > available_) invalid("bitstream overrun");
        window_ >>= count;
        available_ -= count;
    }
    unsigned bit() {
        const auto value = peek(1);
        skip(1);
        return value;
    }
    std::uint32_t bits(unsigned count) {
        const auto value = peek(count);
        skip(count);
        return value;
    }
private:
    void refill() {
        while (available_ <= 56 && next_ < size_) {
            window_ |= static_cast<std::uint64_t>(data_[next_++]) << available_;
            available_ += 8;
        }
    }
    const std::uint8_t* data_;
    std::size_t size_;
    std::size_t next_{};
    std::uint64_t window_{};
    unsigned available_{};
};

// A binary prefix tree read as Smacker stores it (1: branch, zero then one; 0: leaf),
// decoded through a lookup table of its first kTableBits bits.
class PrefixTree {
public:
    static constexpr unsigned kTableBits = 10;

    void clear() { nodes_.clear(); table_.clear(); }
    [[nodiscard]] bool empty() const noexcept { return nodes_.empty(); }

    // Reads the shape; `leaf` reads a leaf's payload and returns its value.
    template <class Leaf>
    void read(BitReader& in, Leaf&& leaf) {
        build(in, leaf, 0);
        index();
    }
    // The value of the next leaf (no bits for a single-leaf tree).
    std::int32_t decode(BitReader& in) const {
        const auto& entry = table_[in.peek(kTableBits)];
        in.skip(entry.length);
        auto at = entry.node;
        while (nodes_[static_cast<std::size_t>(at)].zero >= 0) {
            const auto& node = nodes_[static_cast<std::size_t>(at)];
            at = in.bit() ? node.one : node.zero;
        }
        return nodes_[static_cast<std::size_t>(at)].value;
    }

private:
    struct Node { std::int32_t zero{-1}, one{-1}, value{}; };
    struct Entry { std::int32_t node{}; unsigned length{}; };

    template <class Leaf>
    std::int32_t build(BitReader& in, Leaf& leaf, int depth) {
        if (depth > 64) invalid("tree too deep");
        const auto index = static_cast<std::int32_t>(nodes_.size());
        nodes_.emplace_back();
        if (in.bit()) {
            const auto zero = build(in, leaf, depth + 1);
            const auto one = build(in, leaf, depth + 1);
            nodes_[static_cast<std::size_t>(index)].zero = zero;
            nodes_[static_cast<std::size_t>(index)].one = one;
        } else {
            nodes_[static_cast<std::size_t>(index)].value = leaf(in);
        }
        return index;
    }
    // Each table slot walks up to kTableBits bits from the root and stops at a leaf.
    void index() {
        table_.assign(std::size_t{1} << kTableBits, {});
        for (std::uint32_t code = 0; code < table_.size(); ++code) {
            std::int32_t at = 0;
            unsigned length = 0;
            while (length < kTableBits && nodes_[static_cast<std::size_t>(at)].zero >= 0) {
                const auto& node = nodes_[static_cast<std::size_t>(at)];
                at = ((code >> length) & 1) ? node.one : node.zero;
                ++length;
            }
            table_[code] = {at, length};
        }
    }

    std::vector<Node> nodes_;
    std::vector<Entry> table_;
};

// An 8-bit tree: present bit, the tree, then a terminating bit. A missing tree decodes 0.
struct ByteTree {
    PrefixTree tree;
    void read(BitReader& in) {
        tree.clear();
        if (!in.bit()) return;
        tree.read(in, [](BitReader& r) { return static_cast<std::int32_t>(r.bits(8)); });
        (void)in.bit();
    }
    std::uint8_t decode(BitReader& in) const {
        return tree.empty() ? 0 : static_cast<std::uint8_t>(tree.decode(in));
    }
};

} // namespace

struct SmackerVideo::Tree {
    PrefixTree tree;                     // Leaves hold indices into values.
    std::vector<std::uint16_t> values;   // Leaf values; the three escape leaves change.
    std::array<std::int32_t, 3> last{};  // Leaf indices of the cached values.

    void read(BitReader& in) {
        tree.clear();
        values.clear();
        last = {-1, -1, -1};
        if (in.bit()) {
            ByteTree low, high;
            low.read(in);
            high.read(in);
            std::array<std::uint16_t, 3> escapes{};
            for (auto& e : escapes) e = static_cast<std::uint16_t>(in.bits(16));
            tree.read(in, [&](BitReader& r) {
                auto value = static_cast<std::uint16_t>(low.decode(r) | high.decode(r) << 8);
                const auto leaf = static_cast<std::int32_t>(values.size());
                if (value == escapes[0]) { last[0] = leaf; value = 0; }
                else if (value == escapes[1]) { last[1] = leaf; value = 0; }
                else if (value == escapes[2]) { last[2] = leaf; value = 0; }
                values.push_back(value);
                return leaf;
            });
            (void)in.bit();
        }
        // Escapes that never appear (and a missing tree) cache into spare leaves.
        for (auto& l : last)
            if (l < 0) {
                l = static_cast<std::int32_t>(values.size());
                values.push_back(0);
            }
    }

    void reset() noexcept {
        for (const auto l : last) values[static_cast<std::size_t>(l)] = 0;
    }

    std::uint16_t decode(BitReader& in) {
        if (tree.empty()) return 0;
        auto* v = values.data();
        const auto value = v[tree.decode(in)];
        const auto l0 = static_cast<std::size_t>(last[0]), l1 = static_cast<std::size_t>(last[1]),
                   l2 = static_cast<std::size_t>(last[2]);
        if (value != v[l0]) {
            v[l2] = v[l1];
            v[l1] = v[l0];
            v[l0] = value;
        }
        return value;
    }
};

SmackerVideo::~SmackerVideo() = default;
SmackerVideo::SmackerVideo(SmackerVideo&&) noexcept = default;
SmackerVideo& SmackerVideo::operator=(SmackerVideo&&) noexcept = default;

SmackerVideo::SmackerVideo(std::vector<std::uint8_t> data) : data_(std::move(data)) {
    const std::span<const std::uint8_t> d(data_);
    if (d.size() < 104) invalid("shorter than its header");
    if (!std::equal(d.begin(), d.begin() + 3, "SMK") || (d[3] != '2' && d[3] != '4')) invalid("not SMK2/SMK4");
    version4_ = d[3] == '4';
    width_ = u32(d, 4);
    height_ = u32(d, 8);
    frames_ = u32(d, 12);
    rate_ = static_cast<std::int32_t>(u32(d, 16));
    flags_ = u32(d, 20);
    if (width_ == 0 || height_ == 0 || width_ > 4096 || height_ > 4096 || frames_ > 100000) invalid("bad dimensions");
    const auto trees_size = u32(d, 0x34);
    for (std::size_t t = 0; t < 7; ++t) {
        const auto rate = u32(d, 0x48 + 4 * t);
        auto& track = tracks_[t];
        track.present = (rate & 0x40000000u) != 0;
        track.compressed = (rate & 0x80000000u) != 0;
        track.sixteen_bit = (rate & 0x20000000u) != 0;
        track.stereo = (rate & 0x10000000u) != 0;
        track.rate = rate & 0xffffffu;
    }
    const std::size_t entries = frames_ + ((flags_ & 1) ? 1 : 0); // The ring frame.
    std::size_t at = 104;
    if (at + entries * 5 > d.size()) invalid("frame tables truncated");
    for (std::size_t i = 0; i < entries; ++i) frame_sizes_.push_back(u32(d, at + 4 * i));
    at += entries * 4;
    frame_types_.assign(d.begin() + static_cast<std::ptrdiff_t>(at), d.begin() + static_cast<std::ptrdiff_t>(at + entries));
    at += entries;
    if (at + trees_size > d.size()) invalid("trees truncated");
    BitReader trees(d.subspan(at, trees_size));
    mmap_ = std::make_unique<Tree>();
    mclr_ = std::make_unique<Tree>();
    full_ = std::make_unique<Tree>();
    type_ = std::make_unique<Tree>();
    mmap_->read(trees);
    mclr_->read(trees);
    full_->read(trees);
    type_->read(trees);
    first_frame_ = at + trees_size;
    rewind();
}

double SmackerVideo::frame_ms() const noexcept {
    if (rate_ > 0) return rate_;
    if (rate_ < 0) return -rate_ / 100.0;
    return 100.0;
}

void SmackerVideo::rewind() {
    position_ = first_frame_;
    current_ = 0;
    buffer_.assign(static_cast<std::size_t>(width_) * height_, 0);
    palette_ = {};
}

namespace {

// 6-bit palette components to 8 bits (Smacker's table: (c * 255 + 31) / 63).
std::uint8_t expand6(unsigned c) { return static_cast<std::uint8_t>((c * 255u + 31u) / 63u); }

void decode_palette(std::span<const std::uint8_t> chunk, Palette& palette) {
    const Palette old = palette;
    std::size_t in = 0, out = 0;
    while (out < 256 && in < chunk.size()) {
        const auto b = chunk[in++];
        if (b & 0x80) { // Keep (b & 0x7f) + 1 entries.
            out += (b & 0x7fu) + 1;
        } else if (b & 0x40) { // Copy (b & 0x3f) + 1 entries from the old palette.
            if (in >= chunk.size()) invalid("palette copy truncated");
            const std::size_t count = (b & 0x3fu) + 1;
            std::size_t source = chunk[in++];
            for (std::size_t k = 0; k < count && out < 256 && source < 256; ++k) palette.colors[out++] = old.colors[source++];
        } else {
            if (in + 2 > chunk.size()) invalid("palette entry truncated");
            palette.colors[out++] = {expand6(b & 0x3fu), expand6(chunk[in] & 0x3fu), expand6(chunk[in + 1] & 0x3fu)};
            in += 2;
        }
    }
}

std::vector<std::uint8_t> decode_audio(std::span<const std::uint8_t> chunk, const SmackerAudioTrack& track) {
    if (!track.compressed) return {chunk.begin(), chunk.end()};
    if (chunk.size() < 4) invalid("audio chunk truncated");
    const auto unpacked = u32(chunk, 0);
    BitReader in(chunk.subspan(4));
    if (!in.bit()) return std::vector<std::uint8_t>(unpacked, track.sixteen_bit ? 0 : 0x80); // No data.
    const bool stereo = in.bit() != 0;
    const bool sixteen = in.bit() != 0;
    const std::size_t channels = stereo ? 2 : 1;
    std::vector<ByteTree> trees(channels * (sixteen ? 2 : 1));
    for (auto& t : trees) t.read(in);
    std::vector<std::uint8_t> out;
    out.reserve(unpacked);
    if (sixteen) {
        std::array<std::int16_t, 2> pred{};
        for (std::size_t c = channels; c-- > 0;) {
            const auto first = in.bits(8), second = in.bits(8);
            pred[c] = static_cast<std::int16_t>(first << 8 | second);
        }
        const auto put = [&](std::int16_t s) {
            out.push_back(static_cast<std::uint8_t>(s));
            out.push_back(static_cast<std::uint8_t>(static_cast<std::uint16_t>(s) >> 8));
        };
        for (std::size_t c = 0; c < channels; ++c) put(pred[c]);
        for (std::size_t i = channels; i < unpacked / 2; ++i) {
            const auto c = i % channels;
            const auto lo = trees[c * 2].decode(in);
            const auto hi = trees[c * 2 + 1].decode(in);
            pred[c] = static_cast<std::int16_t>(pred[c] + static_cast<std::int16_t>(lo | hi << 8));
            put(pred[c]);
        }
    } else {
        std::array<std::uint8_t, 2> pred{};
        for (std::size_t c = channels; c-- > 0;) pred[c] = static_cast<std::uint8_t>(in.bits(8));
        for (std::size_t c = 0; c < channels; ++c) out.push_back(pred[c]);
        for (std::size_t i = channels; i < unpacked; ++i) {
            const auto c = i % channels;
            pred[c] = static_cast<std::uint8_t>(pred[c] + trees[c].decode(in));
            out.push_back(pred[c]);
        }
    }
    return out;
}

constexpr std::array<std::uint32_t, 64> kRuns = [] {
    std::array<std::uint32_t, 64> runs{};
    for (std::uint32_t i = 0; i < 59; ++i) runs[i] = i + 1;
    runs[59] = 128; runs[60] = 256; runs[61] = 512; runs[62] = 1024; runs[63] = 2048;
    return runs;
}();

} // namespace

bool SmackerVideo::next(SmackerFrame& frame) {
    if (current_ >= frames_) return false;
    const std::span<const std::uint8_t> d(data_);
    const std::size_t size = frame_sizes_[current_] & ~3u;
    if (position_ + size > d.size()) invalid("frame past the end of the file");
    auto chunk = d.subspan(position_, size);
    frame.keyframe = (frame_sizes_[current_] & 1) != 0;
    const auto type = frame_types_[current_];
    position_ += size;
    ++current_;

    frame.palette_changed = (type & 1) != 0;
    if (frame.palette_changed) {
        if (chunk.empty()) invalid("palette chunk missing");
        const std::size_t length = static_cast<std::size_t>(chunk[0]) * 4;
        if (length == 0 || length > chunk.size()) invalid("palette chunk length");
        decode_palette(chunk.subspan(1, length - 1), palette_);
        chunk = chunk.subspan(length);
    }
    for (std::size_t t = 0; t < 7; ++t) {
        frame.audio[t].clear();
        if (!(type & (2u << t))) continue;
        const auto length = u32(chunk, 0);
        if (length < 4 || length > chunk.size()) invalid("audio chunk length");
        frame.audio[t] = decode_audio(chunk.subspan(4, length - 4), tracks_[t]);
        chunk = chunk.subspan(length);
    }

    BitReader in(chunk);
    mmap_->reset();
    mclr_->reset();
    full_->reset();
    type_->reset();
    const std::size_t blocks_x = width_ / 4, blocks = blocks_x * (height_ / 4);
    std::size_t block = 0;
    while (block < blocks) {
        const auto code = type_->decode(in);
        auto run = kRuns[(code >> 2) & 0x3f];
        const auto kind = code & 3;
        const auto data = static_cast<std::uint8_t>(code >> 8);
        int full_mode = 0;
        if (kind == 1 && version4_) full_mode = in.bit() ? 1 : in.bit() ? 2 : 0;
        for (; run > 0 && block < blocks; --run, ++block) {
            auto* out = &buffer_[(block / blocks_x) * 4 * width_ + (block % blocks_x) * 4];
            const std::size_t stride = width_;
            switch (kind) {
            case 0: { // Two colours by a 16-bit mask.
                const auto colours = mclr_->decode(in);
                auto mask = mmap_->decode(in);
                const auto hi = static_cast<std::uint8_t>(colours >> 8), lo = static_cast<std::uint8_t>(colours);
                for (int y = 0; y < 4; ++y, out += stride)
                    for (int x = 0; x < 4; ++x, mask >>= 1) out[x] = (mask & 1) ? hi : lo;
                break;
            }
            case 1: // Full: each row as two values, the right pair first.
                if (full_mode == 0) {
                    for (int y = 0; y < 4; ++y, out += stride) {
                        const auto right = full_->decode(in);
                        const auto left = full_->decode(in);
                        out[2] = static_cast<std::uint8_t>(right); out[3] = static_cast<std::uint8_t>(right >> 8);
                        out[0] = static_cast<std::uint8_t>(left); out[1] = static_cast<std::uint8_t>(left >> 8);
                    }
                } else if (full_mode == 1) { // Doubled pixels (SMK4 only).
                    for (int half = 0; half < 2; ++half) {
                        const auto v = full_->decode(in);
                        for (int y = 0; y < 2; ++y, out += stride) {
                            out[0] = out[1] = static_cast<std::uint8_t>(v);
                            out[2] = out[3] = static_cast<std::uint8_t>(v >> 8);
                        }
                    }
                } else { // Doubled rows (SMK4 only; no shipped file uses it).
                    for (int half = 0; half < 2; ++half) {
                        const auto right = full_->decode(in);
                        const auto left = full_->decode(in);
                        for (int y = 0; y < 2; ++y, out += stride) {
                            out[0] = static_cast<std::uint8_t>(left); out[1] = static_cast<std::uint8_t>(left >> 8);
                            out[2] = static_cast<std::uint8_t>(right); out[3] = static_cast<std::uint8_t>(right >> 8);
                        }
                    }
                }
                break;
            case 2: // Unchanged.
                break;
            default: // Solid.
                for (int y = 0; y < 4; ++y, out += stride) std::fill_n(out, 4, data);
                break;
            }
        }
    }
    frame.pixels = buffer_;
    frame.palette = palette_;
    return true;
}

} // namespace mech2
