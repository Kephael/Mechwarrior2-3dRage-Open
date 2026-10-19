#include "mech2/native_random.hpp"

#include <array>
#include <cstdint>
#include <iostream>
#include <stdexcept>

namespace {
void check(bool condition) {
    if (!condition) throw std::runtime_error("native RNG regression failed");
}
} // namespace

int main() {
    mech2::NativeRandomSequence random;
    // Independently calculated unsigned CRT seed-0 values. A host std::rand
    // cannot supply this reference sequence portably.
    for (const auto expected : std::array<std::uint32_t, 5>{38, 7719, 21238, 2437, 8855})
        check(random.next(32768) == expected);
    random.reset();
    std::uint32_t checksum = 0;
    std::uint32_t last = 0;
    for (int i = 0; i < 127; ++i) {
        last = random.next(32768);
        checksum += last;
    }
    check(last == 26530 && checksum == 1974426);
    check(random.next(32768) == 38); // Ring restarts; CRT generator does not continue.
    check(random.next(32768) == 7719);

    random.reset(1);
    for (const auto expected : std::array<std::uint32_t, 5>{41, 18467, 6334, 26500, 19169})
        check(random.next(32768) == expected);
    random.reset();
    check(random.next(362) == 38);
    check(random.next(362) == 117);
    check(random.next(1) == 0); // A guaranteed result still consumes a draw.
    check(random.next(32768) == 2437);
    random.reset();
    for (const auto bound : {0u, 0x80000000u, 0xffffffffu}) {
        bool rejected = false;
        try { (void)random.next(bound); }
        catch (const std::invalid_argument&) { rejected = true; }
        check(rejected);
    }
    check(random.next(32768) == 38); // Invalid calls did not alter ring position.
    std::cout << "Native CRT seed, bounded draw and 127-entry ring tests passed\n";
}
