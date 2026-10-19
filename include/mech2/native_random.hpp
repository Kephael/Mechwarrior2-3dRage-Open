#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace mech2 {

// FUN_1003b660 and FUN_1003b6f0: a seeded 127-entry ring of CRT rand values.
// Share one instance between native subsystems when reproducing their draw order.
// Matching this algorithm alone does not establish original frame/RNG parity.
class NativeRandomSequence {
public:
    explicit NativeRandomSequence(std::uint32_t seed = 0);
    void reset(std::uint32_t seed = 0);
    // The original signed modulo requires a positive bound. Reject invalid
    // bounds without consuming a draw instead of reproducing a divide fault.
    std::uint32_t next(std::uint32_t bound);

private:
    std::array<std::uint32_t, 127> values_{};
    std::size_t index_{};
};

} // namespace mech2
