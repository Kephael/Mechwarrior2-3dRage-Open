#include "mech2/core.hpp"

#include <bit>
#include <limits>
#include <stdexcept>

namespace mech2 {

std::uint32_t project_name_bucket(std::string_view name) {
    std::uint32_t hash = 0;
    for (const unsigned char byte : name) {
        if (byte == 0) break;
        hash += static_cast<std::uint32_t>(byte | 0x20u);
        hash = (hash & 0xffff0000u) |
               std::rotl(static_cast<std::uint16_t>(hash), 1);
    }
    return hash % 101u;
}

std::vector<std::uint16_t> downsample_555(std::span<const std::uint16_t> pixels,
                                       std::size_t width) {
    if (width < 2 || !std::has_single_bit(width) ||
        width > std::numeric_limits<std::size_t>::max() / width ||
        pixels.size() != width * width)
        throw std::runtime_error("mipmap requires a complete square power-of-two level of at least 2x2");
    const auto next_width = width / 2;
    std::vector<std::uint16_t> result(next_width * next_width);
    for (std::size_t y=0; y<next_width; ++y) {
        for (std::size_t x=0; x<next_width; ++x) {
            const auto index = 2*y*width + 2*x;
            std::uint16_t pixel = 0x8000;
            for (const unsigned shift : {0u,5u,10u}) {
                const auto sum = ((pixels[index] >> shift) & 31u) +
                                 ((pixels[index+1] >> shift) & 31u) +
                                 ((pixels[index+width] >> shift) & 31u) +
                                 ((pixels[index+width+1] >> shift) & 31u);
                pixel |= static_cast<std::uint16_t>((sum / 4u) << shift);
            }
            result[y*next_width+x] = pixel;
        }
    }
    return result;
}

void TickCounters::advance(std::uint32_t ticks) {
    if ((pause_mask_ & 0x200u) == 0) first_ += ticks;
    if ((pause_mask_ & 0x100u) == 0) second_ += ticks;
}

void TickCounters::pause(std::uint16_t selector, bool paused) {
    std::uint32_t mask = 0;
    if ((selector & 0x80u) != 0) mask |= 0x200u;
    if ((selector & 0x100u) != 0) mask |= 0x100u;
    if (paused) pause_mask_ |= mask;
    else pause_mask_ &= ~mask;
}

std::uint32_t TickCounters::read(std::uint16_t selector) const {
    return (selector & 0x80u) != 0 ? first_ : second_;
}

} // namespace mech2
