#include "mech2/mpack.hpp"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <string>

namespace mech2 {
namespace {

[[noreturn]] void invalid(const char* message) { throw std::runtime_error(std::string("MPack: ") + message); }

std::uint32_t u32(std::span<const std::uint8_t> b, std::size_t at) {
    if (at + 4 > b.size()) invalid("truncated");
    return static_cast<std::uint32_t>(b[at]) | static_cast<std::uint32_t>(b[at + 1]) << 8 |
        static_cast<std::uint32_t>(b[at + 2]) << 16 | static_cast<std::uint32_t>(b[at + 3]) << 24;
}

std::uint16_t u16(std::span<const std::uint8_t> b, std::size_t at) {
    if (at + 2 > b.size()) invalid("truncated");
    return static_cast<std::uint16_t>(b[at] | b[at + 1] << 8);
}

} // namespace

MPackDatabase::MPackDatabase(std::vector<std::uint8_t> data) : data_(std::move(data)) {
    const std::span<const std::uint8_t> d(data_);
    const auto count = u32(d, 0);
    if (count > (d.size() - 4) / 4) invalid("entry count exceeds the file");
    for (std::uint32_t i = 0; i < count; ++i) {
        const auto offset = u32(d, 4 + 4 * i);
        if (offset > d.size() || (!offsets_.empty() && offset < offsets_.back())) invalid("entry offsets out of order");
        offsets_.push_back(offset);
    }
}

std::span<const std::uint8_t> MPackDatabase::raw(std::int32_t id) const {
    if (id < 1 || static_cast<std::size_t>(id) > offsets_.size()) invalid("no such entry");
    const auto index = static_cast<std::size_t>(id - 1);
    const std::size_t end = index + 1 < offsets_.size() ? offsets_[index + 1] : data_.size();
    return std::span<const std::uint8_t>(data_).subspan(offsets_[index], end - offsets_[index]);
}

std::vector<std::uint8_t> MPackDatabase::unpack(std::int32_t id) const {
    const auto entry = raw(id);
    if (entry.size() < 4) invalid("truncated"); // Before subspan(4), which needs four bytes.
    return mpack_unpack(entry.subspan(4), u32(entry, 0));
}

std::vector<std::uint8_t> mpack_unpack(std::span<const std::uint8_t> packed, std::size_t size) {
    std::vector<std::uint8_t> out;
    out.reserve(size);
    std::array<std::uint8_t, 0x1000> window{};
    std::size_t write = 0, in = 0;
    unsigned flags = 2;
    const auto next = [&] {
        if (in >= packed.size()) invalid("packed data ends early");
        return packed[in++];
    };
    while (out.size() < size) {
        flags >>= 1;
        if (flags == 1) flags = next() | 0x100u;
        if (flags & 1) {
            window[write] = next();
            out.push_back(window[write]);
            write = (write + 1) & 0xfff;
        } else {
            const unsigned word = next() | next() << 8;
            std::size_t read = word & 0xfffu;
            for (unsigned n = (word >> 12) + 3; n > 0 && out.size() < size; --n) {
                window[write] = window[read];
                out.push_back(window[write]);
                write = (write + 1) & 0xfff;
                read = (read + 1) & 0xfff;
            }
        }
    }
    return out;
}

PcxImage decode_pcx(std::span<const std::uint8_t> data) {
    if (data.size() < 128 + 769) invalid("PCX shorter than its header and palette");
    if (data[0] != 0x0a || data[2] != 1 || data[3] != 8) invalid("not an RLE 8-bit PCX");
    PcxImage image;
    const auto xmin = u16(data, 4), ymin = u16(data, 6), xmax = u16(data, 8), ymax = u16(data, 10);
    if (xmax < xmin || ymax < ymin) invalid("PCX bounds");
    image.width = static_cast<std::uint32_t>(xmax - xmin + 1);
    image.height = static_cast<std::uint32_t>(ymax - ymin + 1);
    const std::uint32_t planes = data[65], line = u16(data, 66);
    if (planes != 1 || line < image.width) invalid("PCX layout");
    image.pixels.assign(static_cast<std::size_t>(image.width) * image.height, 0);
    // The RLE stream is decoded as one run of line * height bytes, so a run crossing a
    // scanline (which the format discourages) still lands.
    std::size_t at = 128;
    const std::size_t end = data.size() - 769;
    std::vector<std::uint8_t> stream;
    const std::size_t total = static_cast<std::size_t>(line) * image.height;
    stream.reserve(total);
    while (stream.size() < total) {
        if (at >= end) invalid("PCX pixel data ends early");
        std::uint8_t value = data[at++];
        std::size_t count = 1;
        if ((value & 0xc0) == 0xc0) {
            count = value & 0x3fu;
            if (at >= end) invalid("PCX run ends early");
            value = data[at++];
        }
        for (; count > 0 && stream.size() < total; --count) stream.push_back(value);
    }
    for (std::uint32_t y = 0; y < image.height; ++y)
        std::copy_n(stream.begin() + static_cast<std::ptrdiff_t>(y * line), image.width,
            image.pixels.begin() + static_cast<std::ptrdiff_t>(y * image.width));
    if (data[end] != 0x0c) invalid("PCX palette marker missing");
    for (std::size_t i = 0; i < 256; ++i)
        image.palette.colors[i] = {data[end + 1 + i * 3], data[end + 2 + i * 3], data[end + 3 + i * 3]};
    return image;
}

} // namespace mech2
