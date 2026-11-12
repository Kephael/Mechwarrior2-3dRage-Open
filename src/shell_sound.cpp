#include "mech2/shell_sound.hpp"

#include "mech2/mpack.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

namespace mech2 {

namespace {

std::uint32_t le32(std::span<const std::uint8_t> b, std::size_t at) {
    return static_cast<std::uint32_t>(b[at]) | static_cast<std::uint32_t>(b[at + 1]) << 8 |
        static_cast<std::uint32_t>(b[at + 2]) << 16 | static_cast<std::uint32_t>(b[at + 3]) << 24;
}
std::uint16_t le16(std::span<const std::uint8_t> b, std::size_t at) {
    return static_cast<std::uint16_t>(b[at] | b[at + 1] << 8);
}

} // namespace

ShellPcm decode_shell_wav(std::span<const std::uint8_t> wav) {
    if (wav.size() < 12 || std::string(wav.begin(), wav.begin() + 4) != "RIFF" ||
        std::string(wav.begin() + 8, wav.begin() + 12) != "WAVE")
        throw std::runtime_error("not a RIFF WAVE");
    ShellPcm pcm;
    std::uint16_t format = 0, channels = 0, bits = 0;
    std::span<const std::uint8_t> data;
    for (std::size_t at = 12; at + 8 <= wav.size();) {
        const std::string tag(wav.begin() + static_cast<std::ptrdiff_t>(at), wav.begin() + static_cast<std::ptrdiff_t>(at + 4));
        const auto size = std::min<std::size_t>(le32(wav, at + 4), wav.size() - at - 8);
        if (tag == "fmt " && size >= 16) {
            format = le16(wav, at + 8);
            channels = le16(wav, at + 10);
            pcm.rate = le32(wav, at + 12);
            bits = le16(wav, at + 22);
        } else if (tag == "data") data = wav.subspan(at + 8, size);
        at += 8 + size + (size & 1);
    }
    if (format != 1 || (bits != 8 && bits != 16) || channels == 0 || pcm.rate == 0)
        throw std::runtime_error("WAVE is not 8- or 16-bit PCM");
    const std::size_t frame = static_cast<std::size_t>(channels) * (bits / 8);
    pcm.samples.reserve(data.size() / frame);
    for (std::size_t at = 0; at + frame <= data.size(); at += frame) {
        int sum = 0;
        for (std::size_t c = 0; c < channels; ++c)
            sum += bits == 8 ? (data[at + c] - 128) * 256 : static_cast<std::int16_t>(le16(data, at + c * 2));
        pcm.samples.push_back(static_cast<std::int16_t>(sum / channels));
    }
    return pcm;
}

void ShellVoice::volume(int v) noexcept { volume_ = std::clamp(v, 0, 127); }

void ShellVoice::start() noexcept {
    playing_ = true;
    position_ = 0;
    remaining_ = loops_;
    if (started_) started_->push_back(id_);
}

void ShellVoice::fade(int interval, int steps, int from, int to) noexcept {
    interval_ = countdown_ = interval;
    steps_ = steps;
    target_ = to;
    volume(from);
}

void ShellVoice::fade_step() noexcept {
    // FUN_1002544a: when the countdown runs out with steps left, restart it and move a step.
    if (--countdown_ != 0 || steps_ == 0) return;
    if (--steps_ <= 0) return;
    countdown_ = interval_;
    if (volume_ != target_) volume(volume_ + (volume_ < target_ ? 1 : -1));
}

void ShellVoice::mix(std::span<float> out, std::uint32_t rate) {
    if (!playing_ || !pcm_ || pcm_->samples.empty()) return;
    const double step = static_cast<double>(pcm_->rate) / rate;
    const float gain = static_cast<float>(volume_) / 127.0f;
    const auto& s = pcm_->samples;
    for (auto& o : out) {
        auto i = static_cast<std::size_t>(position_);
        if (i >= s.size()) {
            // AIL's loop count: 0 forever, else that many plays.
            if (remaining_ == 0 || --remaining_ > 0) {
                // The remainder, which is the original's one subtraction whenever a step is
                // shorter than the sound (exactly: x - y is exact for y <= x < 2y), and stays
                // inside it when a sample rate makes the step longer.
                position_ = std::fmod(position_, static_cast<double>(s.size()));
                i = static_cast<std::size_t>(position_);
            } else {
                playing_ = false;
                return;
            }
        }
        o += static_cast<float>(s[i]) * gain;
        position_ += step;
    }
}

void ShellStream::push(std::span<const std::uint8_t> pcm, std::uint32_t rate, bool sixteen_bit, bool stereo) {
    if (rate) rate_ = rate;
    // Drop what has been played before the queue grows.
    if (read_ > 0 && read_ == samples_.size()) {
        samples_.clear();
        read_ = 0;
        position_ = 0;
    }
    const std::size_t width = (sixteen_bit ? 2u : 1u) * (stereo ? 2u : 1u);
    for (std::size_t at = 0; at + width <= pcm.size(); at += width) {
        auto sample = [&](std::size_t c) {
            if (!sixteen_bit) return (static_cast<int>(pcm[at + c]) - 128) * 256;
            return static_cast<int>(static_cast<std::int16_t>(pcm[at + c * 2] | pcm[at + c * 2 + 1] << 8));
        };
        samples_.push_back(static_cast<std::int16_t>(stereo ? (sample(0) + sample(1)) / 2 : sample(0)));
    }
}

void ShellStream::mix(std::span<float> out, std::uint32_t rate) {
    const double step = static_cast<double>(rate_) / rate;
    for (auto& o : out) {
        const auto i = read_ + static_cast<std::size_t>(position_);
        if (i >= samples_.size()) break; // Starved: silence until the next frame's audio.
        o += static_cast<float>(samples_[i]);
        position_ += step;
    }
    const auto whole = static_cast<std::size_t>(position_);
    read_ = std::min(samples_.size(), read_ + whole);
    position_ -= static_cast<double>(whole);
}

std::shared_ptr<ShellStream> ShellSound::open_stream() {
    auto stream = std::make_shared<ShellStream>();
    std::erase_if(streams_, [](const auto& w) { return w.expired(); });
    streams_.push_back(stream);
    return stream;
}

std::shared_ptr<ShellVoice> ShellSound::load(std::int32_t id) {
    std::shared_ptr<const ShellPcm> pcm;
    for (const auto& [cached, p] : cache_)
        if (cached == id) pcm = p;
    if (!pcm) {
        pcm = std::make_shared<const ShellPcm>(decode_shell_wav(database_->raw(id)));
        cache_.emplace_back(id, pcm);
    }
    auto voice = std::make_shared<ShellVoice>(pcm, id, started_);
    std::erase_if(voices_, [](const auto& w) { return w.expired(); });
    voices_.push_back(voice);
    return voice;
}

void ShellSound::mix_into(std::span<float> out) {
    std::vector<float> voices(out.size(), 0.0f);
    for (const auto& weak : voices_)
        if (const auto voice = weak.lock()) voice->mix(voices, kRate);
    const float gain = static_cast<float>(master_) / 65536.0f;
    for (std::size_t i = 0; i < out.size(); ++i) out[i] += voices[i] * gain;
    for (const auto& weak : streams_)
        if (const auto stream = weak.lock()) stream->mix(out, kRate);
}

std::vector<std::int16_t> ShellSound::mix(std::size_t frames) {
    std::vector<float> sum(frames, 0.0f);
    mix_into(sum);
    std::vector<std::int16_t> out(frames);
    for (std::size_t i = 0; i < frames; ++i) out[i] = static_cast<std::int16_t>(std::clamp(sum[i], -32768.0f, 32767.0f));
    return out;
}

std::vector<std::int32_t> ShellSound::take_started() {
    std::vector<std::int32_t> out;
    out.swap(*started_);
    return out;
}

} // namespace mech2
