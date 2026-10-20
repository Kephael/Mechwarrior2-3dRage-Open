#pragma once

#include "mech2/assets.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace mech2 {

// RAD Game Tools Smacker video ("SMK2"/"SMK4"), the format of MW2SHELL's screens
// (SMK\*.SMK, played through SMACKW32.DLL). A clean-room decoder of the published
// format: 4x4 blocks coded with four adaptive 16-bit Huffman trees, delta palettes
// and DPCM audio.
struct SmackerAudioTrack {
    bool present{};
    bool compressed{};
    bool sixteen_bit{};
    bool stereo{};
    std::uint32_t rate{};
};

struct SmackerFrame {
    std::vector<std::uint8_t> pixels;            // width * height palette indices
    Palette palette;                             // 8-bit channels
    bool palette_changed{};
    bool keyframe{};
    std::array<std::vector<std::uint8_t>, 7> audio; // Decoded PCM per track (8-bit unsigned or 16-bit LE)
};

class SmackerVideo {
public:
    explicit SmackerVideo(std::vector<std::uint8_t> data);
    ~SmackerVideo();
    SmackerVideo(SmackerVideo&&) noexcept;
    SmackerVideo& operator=(SmackerVideo&&) noexcept;

    [[nodiscard]] std::uint32_t width() const noexcept { return width_; }
    [[nodiscard]] std::uint32_t height() const noexcept { return height_; }
    [[nodiscard]] std::uint32_t frame_count() const noexcept { return frames_; }
    // Header +0x14: > 0 milliseconds, < 0 units of 10 microseconds, 0 is 100 ms.
    [[nodiscard]] double frame_ms() const noexcept;
    [[nodiscard]] std::uint32_t flags() const noexcept { return flags_; }
    [[nodiscard]] bool version4() const noexcept { return version4_; }
    [[nodiscard]] const std::array<SmackerAudioTrack, 7>& audio_tracks() const noexcept { return tracks_; }

    // Decodes the next frame onto the persistent frame buffer; false after the last.
    bool next(SmackerFrame& frame);
    void rewind();

    struct Tree; // A 16-bit Huffman tree with its three cached escapes.

private:
    std::vector<std::uint8_t> data_;
    std::uint32_t width_{}, height_{}, frames_{}, flags_{};
    std::int32_t rate_{};
    bool version4_{};
    std::array<SmackerAudioTrack, 7> tracks_{};
    std::vector<std::uint32_t> frame_sizes_;
    std::vector<std::uint8_t> frame_types_;
    std::unique_ptr<Tree> mmap_, mclr_, full_, type_;
    std::size_t first_frame_{};
    std::size_t position_{};
    std::uint32_t current_{};
    std::vector<std::uint8_t> buffer_;
    Palette palette_{};
};

} // namespace mech2
