#pragma once
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace mech2 {

struct SoundSample {
    std::string name;
    std::uint32_t sample_rate{11025}; // Standard 11,025 Hz for MW2
    std::uint8_t channels{1};         // Mono
    std::uint8_t bits_per_sample{8};  // 8-bit unsigned PCM
    std::vector<std::uint8_t> pcm_data;

    float duration_seconds() const {
        if (sample_rate == 0 || channels == 0) return 0.0f;
        return static_cast<float>(pcm_data.size()) / static_cast<float>(sample_rate * channels);
    }
};

struct MusicTrackDef {
    std::string name;
    std::uint32_t track_number{0};
    bool loop{false};
};

// Decodes an SFLX sound effect payload (14-byte header + 8-bit unsigned PCM)
SoundSample decode_sflx(std::span<const std::uint8_t> data, std::string_view name = "");

// Converts SoundSample to a standard RIFF WAVE file byte stream
std::vector<std::uint8_t> sound_to_wav(const SoundSample& sample);

// Decodes SNDTABLE.TBL or MUSTABLE.TBL (TABL format with two's-complement negated names)
std::unordered_map<std::string, std::uint16_t> decode_tabl_audio_dictionary(std::span<const std::uint8_t> data);

// Decodes a .MUS asset payload (plain text track number and loop flag)
MusicTrackDef decode_mus(std::span<const std::uint8_t> data, std::string_view name = "");

class SoundManager {
public:
    struct ChannelState {
        bool active{false};
        std::uint16_t sound_id{0};
        std::size_t play_cursor{0};
        float volume{1.0f}; // 0.0 to 1.0
        float pan{0.5f};    // 0.0 (left) to 1.0 (right)
        bool loop{false};
    };

    explicit SoundManager(std::size_t max_channels = 16);

    void register_sound(std::uint16_t id, SoundSample sample);
    int play(std::uint16_t id, float volume = 1.0f, float pan = 0.5f, bool loop = false);
    void stop(int channel_index);
    void stop_all();

    // Mixes active channels into an 8-bit unsigned mono output buffer
    void mix_audio(std::span<std::uint8_t> output_buffer);

    const SoundSample* get_sound(std::uint16_t id) const;
    const std::vector<ChannelState>& channels() const { return channels_; }

private:
    std::vector<ChannelState> channels_;
    std::unordered_map<std::uint16_t, SoundSample> sound_bank_;
};

} // namespace mech2
