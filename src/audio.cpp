#include "mech2/audio.hpp"

#include <algorithm>
#include <bit>
#include <sstream>
#include <stdexcept>

namespace mech2 {

namespace {

std::uint32_t u32_le(std::span<const std::uint8_t> data, std::size_t offset) {
    if (offset + 4 > data.size()) throw std::runtime_error("Audio buffer overrun reading uint32");
    return static_cast<std::uint32_t>(data[offset]) |
          (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
          (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
          (static_cast<std::uint32_t>(data[offset + 3]) << 24);
}

std::uint16_t u16_le(std::span<const std::uint8_t> data, std::size_t offset) {
    if (offset + 2 > data.size()) throw std::runtime_error("Audio buffer overrun reading uint16");
    return static_cast<std::uint16_t>(data[offset] | (static_cast<std::uint16_t>(data[offset + 1]) << 8));
}

void put32_le(std::vector<std::uint8_t>& buf, std::uint32_t val) {
    buf.push_back(static_cast<std::uint8_t>(val & 0xff));
    buf.push_back(static_cast<std::uint8_t>((val >> 8) & 0xff));
    buf.push_back(static_cast<std::uint8_t>((val >> 16) & 0xff));
    buf.push_back(static_cast<std::uint8_t>((val >> 24) & 0xff));
}

void put16_le(std::vector<std::uint8_t>& buf, std::uint16_t val) {
    buf.push_back(static_cast<std::uint8_t>(val & 0xff));
    buf.push_back(static_cast<std::uint8_t>(val >> 8));
}

} // namespace

SoundSample decode_sflx(std::span<const std::uint8_t> data, std::string_view name) {
    if (data.size() < 14) {
        throw std::runtime_error("Audio payload too short");
    }

    // Check for standard RIFF WAVE
    if (data.size() >= 44 && data[0] == 'R' && data[1] == 'I' && data[2] == 'F' && data[3] == 'F') {
        SoundSample sample;
        sample.name = std::string(name);
        sample.sample_rate = 11025;
        sample.channels = 1;
        sample.bits_per_sample = 8;

        std::size_t offset = 12; // Skip 'RIFF', size, 'WAVE'
        while (offset + 8 <= data.size()) {
            const std::string_view tag(reinterpret_cast<const char*>(data.data() + offset), 4);
            const std::uint32_t chunk_size = u32_le(data, offset + 4);
            if (tag == "fmt " && offset + 8 + 16 <= data.size()) {
                sample.channels = static_cast<std::uint8_t>(u16_le(data, offset + 10));
                sample.sample_rate = u32_le(data, offset + 12);
                sample.bits_per_sample = static_cast<std::uint8_t>(u16_le(data, offset + 22));
            } else if (tag == "data") {
                const std::size_t pcm_len = std::min<std::size_t>(chunk_size, data.size() - (offset + 8));
                sample.pcm_data.assign(data.data() + offset + 8, data.data() + offset + 8 + pcm_len);
                return sample;
            }
            offset += 8 + chunk_size;
            if (chunk_size % 2 != 0) ++offset; // Word-aligned
        }
        if (!sample.pcm_data.empty()) return sample;
    }

    if (data[0] != 'S' || data[1] != 'F' || data[2] != 'L' || data[3] != 'X') {
        throw std::runtime_error("Invalid SFLX or RIFF audio signature");
    }

    // MW2 simulation default sample rate is 11,025 Hz (DAT_10183a5c = 0x2b11)
    SoundSample sample;
    sample.name = std::string(name);
    sample.sample_rate = 11025;
    sample.channels = 1;
    sample.bits_per_sample = 8;

    // Header is 14 bytes; remainder is 8-bit unsigned PCM
    const auto pcm_span = data.subspan(14);
    sample.pcm_data.assign(pcm_span.begin(), pcm_span.end());
    return sample;
}

std::vector<std::uint8_t> sound_to_wav(const SoundSample& sample) {
    std::vector<std::uint8_t> wav;
    const std::uint32_t data_size = static_cast<std::uint32_t>(sample.pcm_data.size());
    const std::uint32_t riff_size = 36 + data_size;
    const std::uint16_t block_align = sample.channels * (sample.bits_per_sample / 8);
    const std::uint32_t byte_rate = sample.sample_rate * block_align;

    wav.reserve(44 + data_size);

    // "RIFF" chunk descriptor
    wav.push_back('R'); wav.push_back('I'); wav.push_back('F'); wav.push_back('F');
    put32_le(wav, riff_size);
    wav.push_back('W'); wav.push_back('A'); wav.push_back('V'); wav.push_back('E');

    // "fmt " sub-chunk
    wav.push_back('f'); wav.push_back('m'); wav.push_back('t'); wav.push_back(' ');
    put32_le(wav, 16); // Subchunk1Size for PCM
    put16_le(wav, 1);  // AudioFormat = 1 (PCM)
    put16_le(wav, sample.channels);
    put32_le(wav, sample.sample_rate);
    put32_le(wav, byte_rate);
    put16_le(wav, block_align);
    put16_le(wav, sample.bits_per_sample);

    // "data" sub-chunk
    wav.push_back('d'); wav.push_back('a'); wav.push_back('t'); wav.push_back('a');
    put32_le(wav, data_size);
    wav.insert(wav.end(), sample.pcm_data.begin(), sample.pcm_data.end());

    return wav;
}

std::unordered_map<std::string, std::uint16_t> decode_tabl_audio_dictionary(std::span<const std::uint8_t> data) {
    if (data.size() < 12) {
        throw std::runtime_error("TABL payload too short for 12-byte header");
    }

    if (data[0] != 'T' || data[1] != 'A' || data[2] != 'B' || data[3] != 'L') {
        throw std::runtime_error("Invalid TABL signature");
    }

    const std::uint32_t count = u32_le(data, 8);
    if (data.size() < 12 + static_cast<std::size_t>(count) * 12) {
        throw std::runtime_error("TABL payload too short for declared entry count");
    }

    std::unordered_map<std::string, std::uint16_t> dict;
    dict.reserve(count);

    for (std::uint32_t i = 0; i < count; ++i) {
        const std::size_t offset = 12 + static_cast<std::size_t>(i) * 12;
        // 10 bytes name (two's-complement negated) + 2 bytes uint16 ID
        std::string name;
        name.reserve(10);
        for (std::size_t j = 0; j < 10; ++j) {
            const std::uint8_t b = data[offset + j];
            if (b == 0) break;
            const char c = static_cast<char>((256 - b) & 0xff);
            if (c == '\0') break;
            name.push_back(c);
        }
        const std::uint16_t id = u16_le(data, offset + 10);
        if (!name.empty()) {
            dict[name] = id;
        }
    }

    return dict;
}

MusicTrackDef decode_mus(std::span<const std::uint8_t> data, std::string_view name) {
    MusicTrackDef def;
    def.name = std::string(name);

    std::string text(reinterpret_cast<const char*>(data.data()), data.size());
    std::istringstream stream(text);
    int track = 0;
    int loop = 0;
    if (stream >> track) {
        def.track_number = static_cast<std::uint32_t>(track);
        if (stream >> loop) {
            def.loop = (loop != 0);
        }
    }
    return def;
}

SoundManager::SoundManager(std::size_t max_channels)
    : channels_(max_channels) {}

void SoundManager::register_sound(std::uint16_t id, SoundSample sample) {
    sound_bank_[id] = std::move(sample);
}

int SoundManager::play(std::uint16_t id, float volume, float pan, bool loop) {
    auto it = sound_bank_.find(id);
    if (it == sound_bank_.end() || it->second.pcm_data.empty()) return -1;

    // Find first inactive channel
    for (std::size_t i = 0; i < channels_.size(); ++i) {
        if (!channels_[i].active) {
            channels_[i].active = true;
            channels_[i].sound_id = id;
            channels_[i].play_cursor = 0;
            channels_[i].volume = std::clamp(volume, 0.0f, 1.0f);
            channels_[i].pan = std::clamp(pan, 0.0f, 1.0f);
            channels_[i].loop = loop;
            return static_cast<int>(i);
        }
    }
    return -1; // All channels busy
}

void SoundManager::stop(int channel_index) {
    if (channel_index >= 0 && static_cast<std::size_t>(channel_index) < channels_.size()) {
        channels_[channel_index].active = false;
        channels_[channel_index].play_cursor = 0;
    }
}

void SoundManager::stop_all() {
    for (auto& ch : channels_) {
        ch.active = false;
        ch.play_cursor = 0;
    }
}

void SoundManager::mix_audio(std::span<std::uint8_t> output_buffer) {
    // 8-bit unsigned PCM: 128 is midpoint / silence
    std::vector<float> accum(output_buffer.size(), 0.0f);

    for (auto& ch : channels_) {
        if (!ch.active) continue;
        auto it = sound_bank_.find(ch.sound_id);
        if (it == sound_bank_.end()) {
            ch.active = false;
            continue;
        }

        const auto& pcm = it->second.pcm_data;
        for (std::size_t i = 0; i < output_buffer.size(); ++i) {
            if (ch.play_cursor >= pcm.size()) {
                if (ch.loop && !pcm.empty()) {
                    ch.play_cursor = 0;
                } else {
                    ch.active = false;
                    break;
                }
            }

            // Convert unsigned 8-bit (0..255) to signed (-128..127)
            const float sample = static_cast<float>(pcm[ch.play_cursor]) - 128.0f;
            accum[i] += sample * ch.volume;
            ++ch.play_cursor;
        }
    }

    // Convert back and clamp to 0..255
    for (std::size_t i = 0; i < output_buffer.size(); ++i) {
        const float val = accum[i] + 128.0f;
        output_buffer[i] = static_cast<std::uint8_t>(std::clamp(val, 0.0f, 255.0f));
    }
}

const SoundSample* SoundManager::get_sound(std::uint16_t id) const {
    auto it = sound_bank_.find(id);
    if (it != sound_bank_.end()) return &it->second;
    return nullptr;
}

} // namespace mech2
