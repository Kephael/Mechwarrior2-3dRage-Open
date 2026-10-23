#include "mech2/native_random.hpp"

#include <limits>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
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
    // FUN_1003b660: each signed sample sums thirty further CRT draws, then
    // applies the four double constants at 0x1017c450..0x1017c468 and truncates.
    const long double root=std::sqrt(90.0L);
    const double offset=static_cast<double>(root);
    const double scale=static_cast<double>(root*2.0L*
        std::bit_cast<double>(std::uint64_t{0x3eb1113333777800}));
    for(auto& value:signed_values_) {
        std::int32_t sum=0;
        for(int sample=0;sample<30;++sample) {
            seed=seed*214013u+2531011u;
            sum+=static_cast<std::int32_t>((seed>>16)&0x7fffu);
        }
        value=static_cast<std::int32_t>((static_cast<long double>(sum)*scale-offset)*1024.0L);
    }
    signed_index_=0;
}

std::int32_t NativeRandomSequence::next_signed() {
    const auto result=signed_values_[signed_index_];
    signed_index_=(signed_index_+1)%signed_values_.size();
    return result;
}

std::uint32_t NativeRandomSequence::next(std::uint32_t bound) {
    if (bound == 0 || bound > static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max()))
        throw std::invalid_argument("native RNG bound must be a positive signed 32-bit integer");
    const auto value = values_[index_];
    index_ = (index_ + 1) % values_.size();
    if (static const bool trace = std::getenv("MW2_RNG_TRACE") != nullptr; trace)
        std::fprintf(stderr, "rng draw=%zu bound=%u value=%u -> %u\n", index_, bound, value, value % bound);
    return value % bound;
}

} // namespace mech2
