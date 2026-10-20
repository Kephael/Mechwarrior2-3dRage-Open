#pragma once

#include "mech2/assets.hpp"

#include <cstdint>
#include <span>
#include <vector>

namespace mech2 {

// MW2SHELL's "TMPackDataBase" (DATABASE.MW2, ARCHJF.MW2, ARCHWO.MW2): a U32 count, then
// count U32 file offsets; entry n runs to the next offset (the last to the end of file).
// IDs are 1-based (FUN_1001da87 looks up id - 1).
class MPackDatabase {
public:
    explicit MPackDatabase(std::vector<std::uint8_t> data);
    [[nodiscard]] std::size_t size() const noexcept { return offsets_.size(); }
    // FUN_1001dae2: the stored bytes of `id`.
    [[nodiscard]] std::span<const std::uint8_t> raw(std::int32_t id) const;
    // FUN_1001dbd0: `id` decompressed (a U32 unpacked size, then LZSS).
    [[nodiscard]] std::vector<std::uint8_t> unpack(std::int32_t id) const;

private:
    std::vector<std::uint8_t> data_;
    std::vector<std::uint32_t> offsets_;
};

// FUN_1001dbd0's LZSS: a zeroed 4 KB window written from 0; flag bytes LSB first (1 a
// literal); a reference is a little-endian word, window position (low 12 bits) and
// length (high 4 bits + 3). The original copies a whole match past `size`; this stops.
[[nodiscard]] std::vector<std::uint8_t> mpack_unpack(std::span<const std::uint8_t> packed, std::size_t size);

// An 8-bit ZSoft PCX with its trailing 256-colour palette (0x0c marker).
struct PcxImage {
    std::uint32_t width{}, height{};
    std::vector<std::uint8_t> pixels; // width * height palette indices
    Palette palette;
};
[[nodiscard]] PcxImage decode_pcx(std::span<const std::uint8_t> data);

} // namespace mech2
