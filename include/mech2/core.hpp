#pragma once

#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace mech2 {

// MW2.DLL 0x1006784d / 0x10067857. State arithmetic intentionally wraps.
class LegacyRandom {
public:
    explicit constexpr LegacyRandom(std::uint32_t seed = 1) : state_(seed) {}
    constexpr void seed(std::uint32_t value) { state_ = value; }
    constexpr std::uint32_t next() {
        state_ = state_ * 0x343fdu + 0x269ec3u;
        return (state_ >> 16u) & 0x7fffu;
    }
    constexpr std::uint32_t state() const { return state_; }
private:
    std::uint32_t state_;
};

// The hash loop at 0x10008cea rotates AX, not EAX. This is intentionally
// neither tolower() nor a 32-bit rotate; see docs/reconstruction.md.
std::uint32_t project_name_bucket(std::string_view name);

// 0x100643b0: average each 2x2 group of 5:5:5 channels and force bit 15.
// Accepts a square power-of-two level, matching the original shift-based size.
std::vector<std::uint16_t> downsample_555(std::span<const std::uint16_t> pixels,
                                          std::size_t width);

// Arithmetic and pause flags recovered from 0x1003b84c / 0x1003b9cc.
// These are logical timer ticks, not frames or milliseconds. Platform timer
// scheduling and the original handle allocator have not been reconstructed.
class TickCounters {
public:
    void advance(std::uint32_t ticks = 1);
    void pause(std::uint16_t selector, bool paused);
    [[nodiscard]] std::uint32_t read(std::uint16_t selector) const;
    [[nodiscard]] std::uint32_t pause_mask() const { return pause_mask_; }
    [[nodiscard]] std::uint32_t elapsed(std::uint16_t selector,
                                      std::uint32_t start) const {
        return read(selector) - start;
    }
private:
    std::uint32_t first_ = 0;
    std::uint32_t second_ = 0;
    std::uint32_t pause_mask_ = 0;
};

} // namespace mech2
