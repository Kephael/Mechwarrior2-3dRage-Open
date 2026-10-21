#pragma once

#include "mech2/xmidi.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>

namespace mech2 {

// A General MIDI synthesizer the music plays through (AIL_midiOutOpen's MIDI mapper).
class MidiSynth {
public:
    virtual ~MidiSynth() = default;
    virtual void event(std::uint8_t status, std::uint8_t data1, std::uint8_t data2) = 0;
    // Adds `out.size()` mono frames at `rate` Hz to `out`, in 16-bit sample units.
    virtual void render(std::span<float> out, std::uint32_t rate) = 0;
};

// FUN_1001cb3c's table for (message, mode): the DATABASE ID to play (the entry's low 24 bits
// + DAT_10087fc0 = 0x18), 0 to stop (0x20000000), or nullopt to leave the music alone.
// Mode 0 is Wolf (0x10087bb8), 1 Jade Falcon (0x10087c00), anything else the Trials
// (0x10087b70); messages 0x406..0x417.
[[nodiscard]] std::optional<std::int32_t> shell_music_for(std::uint32_t message, std::int32_t mode) noexcept;

// The AIL sequence (FUN_10025018): an XMIDI played at 120 ticks a second, looping forever
// (loop count 0). Its volume is FUN_100251f1's ((music level x 50) >> 16) x 1.27 (63 at the
// full level 0x10000, DAT_10087f5c), which AIL applies by scaling each channel's volume
// controller (7) by volume / 127.
class ShellMusic {
public:
    void set_synth(std::unique_ptr<MidiSynth> synth);
    [[nodiscard]] bool has_synth() const noexcept { return synth_ != nullptr; }
    // Starts `sequence` (DATABASE `id`) from its beginning; the previous one stops.
    void play(std::int32_t id, XmidiSequence sequence, int volume = 63);
    // FUN_100251f1 on the playing sequence: each channel's volume again at the new scale.
    void set_volume(int volume);
    void stop();                                    // FUN_1002511e
    [[nodiscard]] std::int32_t playing() const noexcept { return id_; } // 0 when none
    // Advances `out.size()` frames at `rate` Hz: the due events go to the synth, which then
    // renders into `out`.
    void render(std::span<float> out, std::uint32_t rate);

private:
    void send(const XmidiEvent& e);
    void silence();
    std::unique_ptr<MidiSynth> synth_;
    XmidiSequence sequence_;
    std::int32_t id_{};
    int volume_{63};
    std::array<std::uint8_t, 16> channel_volume_{};    // The song's own CC 7 values
    std::size_t next_{};
    double tick_{};
};

} // namespace mech2
