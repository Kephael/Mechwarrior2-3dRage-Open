#pragma once

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace mech2 {

class MPackDatabase;

// A screen's request to start a DATABASE sample at a volume (FUN_10025640 + FUN_1002553b).
struct ShellSoundCue {
    std::int32_t id{-1};
    int volume{};
    bool replaces{};  // The screen's single object for it: the last one so started stops (FUN_1001512d)
};

// A RIFF WAVE's PCM, 8-bit unsigned or 16-bit signed, mono or stereo, as signed 16-bit mono.
struct ShellPcm {
    std::uint32_t rate{11025};
    std::vector<std::int16_t> samples;
};
// The 'fmt ' and 'data' chunks, wherever they sit (some DATABASE WAVs lead with LIST).
[[nodiscard]] ShellPcm decode_shell_wav(std::span<const std::uint8_t> wav);

// MW2SHELL's AIL sample object (FUN_10025299, 0x2c bytes) over a DATABASE WAV: volume
// +0x10 (0..127, FUN_10025640; 1 until set), loop count +0x14 (1 once, 0 forever,
// FUN_100254ff), and the fade of FUN_100253e1 / FUN_1002544a. The mixer plays it while the
// owner holds it; dropping it is FUN_1002538f, which ends the sample.
class ShellVoice {
public:
    ShellVoice(std::shared_ptr<const ShellPcm> pcm, std::int32_t id,
        std::shared_ptr<std::vector<std::int32_t>> started = nullptr)
        : pcm_(std::move(pcm)), id_(id), started_(std::move(started)) {}
    void volume(int v) noexcept;                    // FUN_10025640: clamped to 0..127
    void loop_forever() noexcept { loops_ = 0; }    // FUN_100254ff
    void start() noexcept;                          // FUN_1002553b: from the beginning
    void stop() noexcept { playing_ = false; }      // FUN_100255ce
    [[nodiscard]] bool playing() const noexcept { return playing_; } // FUN_100255fe
    // FUN_100253e1(interval, steps, from, to): the volume steps toward `to` once every
    // `interval` ticks of fade_step, `steps` times at most.
    void fade(int interval, int steps, int from, int to) noexcept;
    void fade_step() noexcept;                      // FUN_1002544a, once per tick
    [[nodiscard]] int volume() const noexcept { return volume_; }
    [[nodiscard]] std::int32_t id() const noexcept { return id_; }
    // Adds this voice to `out` (at `rate` Hz), advancing it.
    void mix(std::span<float> out, std::uint32_t rate);

private:
    std::shared_ptr<const ShellPcm> pcm_;
    std::int32_t id_{};
    std::shared_ptr<std::vector<std::int32_t>> started_;
    int volume_{1};
    int loops_{1};
    int remaining_{};
    bool playing_{};
    double position_{};
    int interval_{-1}, countdown_{-1}, steps_{-1}, target_{1};
};

// A Smacker slot's track 0 as SMACKW32 plays it through MSS (FUN_10008d53 reopens a slot
// whose track 0 has sound with every track, flag 0x2000, when the digital driver
// DAT_10087a04 is up): each decoded frame's audio is queued and played at full volume,
// outside the shell's sample master. Dropping it ends the sound (SmackClose).
class ShellStream {
public:
    // One frame's PCM: 8-bit unsigned or 16-bit LE, mono or stereo (mixed down), at `rate`.
    void push(std::span<const std::uint8_t> pcm, std::uint32_t rate, bool sixteen_bit, bool stereo);
    // Adds the queued sound to `out` (at `rate` Hz), consuming it.
    void mix(std::span<float> out, std::uint32_t rate);
    [[nodiscard]] std::size_t queued() const noexcept { return samples_.size() - read_; }

private:
    std::vector<std::int16_t> samples_;
    std::uint32_t rate_{22050};
    std::size_t read_{};
    double position_{};
};

// The shell's samples (AIL through waveOut, 11025 Hz 8-bit mono, FUN_10024e09): DATABASE
// WAVs by ID (FUN_1001dae2), mixed for the window. The master volume (DAT_10087f54) is
// 0x10000, so a voice's 0..127 is its AIL volume.
class ShellSound {
public:
    static constexpr std::uint32_t kRate = 22050;
    explicit ShellSound(const MPackDatabase& database) : database_(&database) {}
    // FUN_10025299 over DATABASE `id`: stopped, volume 1, played once.
    [[nodiscard]] std::shared_ptr<ShellVoice> load(std::int32_t id);
    // Mixes `frames` at kRate from the voices still held, as 16-bit samples.
    [[nodiscard]] std::vector<std::int16_t> mix(std::size_t frames);
    // Adds the voices to `out` at kRate, in 16-bit sample units, scaled by the master.
    void mix_into(std::span<float> out);
    // DAT_10087f54, Combat Variables' EFFECTS level: 0..0x10000 (FUN_10025640's master).
    void master(std::int32_t level) noexcept { master_ = level; }
    // A Smacker slot's sound, mixed while the slot holds it.
    [[nodiscard]] std::shared_ptr<ShellStream> open_stream();
    // The IDs started since the last call, oldest first (for tests and the log).
    [[nodiscard]] std::vector<std::int32_t> take_started();

private:
    const MPackDatabase* database_;
    std::shared_ptr<std::vector<std::int32_t>> started_ = std::make_shared<std::vector<std::int32_t>>();
    std::vector<std::pair<std::int32_t, std::shared_ptr<const ShellPcm>>> cache_;
    std::vector<std::weak_ptr<ShellVoice>> voices_;
    std::vector<std::weak_ptr<ShellStream>> streams_;
    std::int32_t master_{0x10000};
};

} // namespace mech2
