#include "mech2/shell_music.hpp"

#include <array>

namespace mech2 {

namespace {

// 0x10087b70 (the Trials), 0x10087bb8 (Wolf), 0x10087c00 (Jade Falcon): messages 0x406..0x417.
constexpr std::uint32_t kStop = 0x20000000;
constexpr std::array<std::array<std::uint32_t, 18>, 3> kMusic{{
    {0x23, 0, 0, 0, kStop, 0, 0, 0x23, kStop, 0x23, kStop, 0, 0, 0x23, 0, kStop, kStop, 0},
    {0x25, 0x24, 0, 0, kStop, 0x24, 0, 0x23, kStop, 0x25, kStop, 0x25, 0x24, 0x25, 0x26, kStop, kStop, 0},
    {0x28, 0x27, 0, 0, kStop, 0x27, 0, 0x23, kStop, 0x28, kStop, 0x28, 0x27, 0x28, 0x29, kStop, kStop, 0},
}};

} // namespace

std::optional<std::int32_t> shell_music_for(std::uint32_t message, std::int32_t mode) noexcept {
    if (message < 0x406 || message > 0x417) return std::nullopt;
    const auto& table = kMusic[mode == 0 ? 1 : mode == 1 ? 2 : 0];
    const auto entry = table[message - 0x406];
    if (entry == 0) return std::nullopt;
    if (entry & kStop) return 0;
    return static_cast<std::int32_t>(entry & 0xffffff) + 0x18; // DAT_10087fc0
}

void ShellMusic::set_synth(std::unique_ptr<MidiSynth> synth) { synth_ = std::move(synth); }

void ShellMusic::silence() {
    if (!synth_) return;
    for (std::uint8_t channel = 0; channel < 16; ++channel) {
        synth_->event(static_cast<std::uint8_t>(0xb0 | channel), 123, 0); // All notes off
        synth_->event(static_cast<std::uint8_t>(0xb0 | channel), 121, 0); // Reset controllers
    }
}

void ShellMusic::play(std::int32_t id, XmidiSequence sequence, int volume) {
    silence();
    sequence_ = std::move(sequence);
    id_ = id;
    volume_ = volume;
    next_ = 0;
    tick_ = 0;
    // The channel volumes start at the GM default of 100, scaled by the sequence volume.
    channel_volume_.fill(100);
    set_volume(volume_);
}

void ShellMusic::set_volume(int volume) {
    volume_ = volume;
    if (synth_ && id_)
        for (std::uint8_t channel = 0; channel < 16; ++channel)
            synth_->event(static_cast<std::uint8_t>(0xb0 | channel), 7,
                static_cast<std::uint8_t>(channel_volume_[channel] * volume_ / 127));
}

void ShellMusic::stop() {
    silence();
    id_ = 0;
    sequence_ = {};
    next_ = 0;
}

void ShellMusic::send(const XmidiEvent& e) {
    if ((e.status & 0xf0) == 0xb0 && e.data1 == 7) channel_volume_[e.status & 0x0f] = e.data2;
    if (!synth_) return;
    if ((e.status & 0xf0) == 0xb0 && e.data1 == 7)
        synth_->event(e.status, e.data1, static_cast<std::uint8_t>(e.data2 * volume_ / 127));
    else synth_->event(e.status, e.data1, e.data2);
}

void ShellMusic::render(std::span<float> out, std::uint32_t rate) {
    if (id_ == 0 || rate == 0) {
        if (synth_) synth_->render(out, rate); // Release tails
        return;
    }
    // Events go out at the tick they fall in, then the synth renders the span.
    tick_ += static_cast<double>(out.size()) * 120.0 / rate;
    while (true) {
        while (next_ < sequence_.events.size() && sequence_.events[next_].tick <= tick_) send(sequence_.events[next_++]);
        if (next_ < sequence_.events.size() || tick_ < sequence_.length || sequence_.length == 0) break;
        // The end: loop count 0 starts it again.
        tick_ -= sequence_.length;
        next_ = 0;
        for (std::uint8_t channel = 0; channel < 16; ++channel)
            if (synth_) synth_->event(static_cast<std::uint8_t>(0xb0 | channel), 123, 0);
    }
    if (synth_) synth_->render(out, rate);
}

} // namespace mech2
