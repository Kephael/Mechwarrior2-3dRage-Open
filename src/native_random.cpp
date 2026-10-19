#include "mech2/native_random.hpp"

#include <limits>
#include <stdexcept>

namespace mech2 {

NativeRandomSequence::NativeRandomSequence(std::uint32_t seed) {
    reset(seed);
}

void NativeRandomSequence::reset(std::uint32_t seed) {
    // FUN_1006784d / FUN_10067857. Unsigned arithmetic retains x86 wraparound.
    for (auto& value : values_) {
        seed = seed * 214013u + 2531011u;
        value = (seed >> 16) & 0x7fffu;
    }
    index_ = 0;
}

std::uint32_t NativeRandomSequence::next(std::uint32_t bound) {
    if (bound == 0 || bound > static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max()))
        throw std::invalid_argument("native RNG bound must be a positive signed 32-bit integer");
    const auto value = values_[index_];
    index_ = (index_ + 1) % values_.size();
    return value % bound;
}

} // namespace mech2
