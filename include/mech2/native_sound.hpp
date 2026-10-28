#pragma once

#include "mech2/assets.hpp"
#include "mech2/cockpit_messages.hpp"
#include "mech2/math.hpp"
#include "mech2/native_random.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace mech2 {

// SFLX resources (FUN_10030df0 header copy, FUN_100321b0 block decoder): "SFLX", length - 4,
// block count (+8) and block size (+0xc), then blocks of one header byte (bits 6..7 rate
// divisor 1/2/4, bits 0..3 coding) followed by: 0 silence, 1 repeat the scratch buffer,
// 2/3/4 a 2/4/16-entry delta table (byte * 2 - 0x80) indexed by 1/2/4-bit codes, 5 raw.
// Deltas accumulate into a state clamped to -127..127. Half/quarter-rate blocks are expanded
// by averaging neighbours (FUN_10032447 / FUN_100323ef), reading one byte past the coded
// samples. The scratch buffer (DAT_10183e90) persists between blocks; trailing file bytes
// after the counted blocks are ignored.
struct NativeSflx {
    std::uint32_t blocks{};
    std::uint16_t block_size{};
    std::vector<std::uint8_t> pcm; // 8-bit unsigned mono, blocks * block_size samples.
};
[[nodiscard]] NativeSflx decode_native_sflx(std::span<const std::uint8_t> data);

inline constexpr std::int32_t kNativeSoundRate = 11025;            // DAT_10183a5c
inline constexpr std::size_t kNativeSoundPoolChannels = 8;         // FUN_10030bf0 -> FUN_10031330(8): the DAT_10183a70 pool
inline constexpr std::size_t kNativeSoundChannels = 16;            // The pool plus the file-sample handles (FUN_10031330 caps at 16)
inline constexpr std::int32_t kNativeSoundMaster = 0x10000;        // DAT_101839ec/f0/f4 defaults
// DAT_10183a48, indexed by FUN_10031a50 (RNG(10)).
inline constexpr std::array<std::int32_t, 10> kNativeSoundRates{
    9922, 10143, 10364, 10584, 10804, 11025, 11246, 11466, 11686, 11907};
inline constexpr float kNativeSoundDelayPerUnit = 0.00549f;        // DAT_1017eddc

// FUN_10031d60: 0 beyond 50000 units, else 100 - (d/100)^2 * 100 / 250000 (integer).
[[nodiscard]] std::int32_t native_sound_attenuation(std::int32_t distance) noexcept;
// The 16.16 imul/shrd/adc product FUN_100316e0 stores at +0x468: (a*b) >> 16, rounded.
[[nodiscard]] std::int32_t native_sound_scale(std::int32_t volume, std::int32_t master) noexcept;
// FUN_1001dc40 on an offset: table heading, horizontal and slant distance, elevation.
struct NativeSoundBearing { float yaw{}, distance{}, horizontal{}, pitch{}; };
[[nodiscard]] NativeSoundBearing native_sound_bearing(math::Vec3 offset) noexcept;
// FUN_10031a10: ftol(sin(camera yaw - angle) * 64) + 0x40, clamped to 0x0f..0x6f.
[[nodiscard]] std::int32_t native_sound_pan(float camera_yaw, float angle) noexcept;

// DAT_101824dc (eye and +0xc yaw) and DAT_10182988 (1 in the FUN_1002d790 cockpit view).
struct NativeSoundListener {
    math::Vec3 eye{};
    float yaw{};
    bool cockpit{true};
};

// One sound request in native call order.
struct NativeSoundRequest {
    enum class Kind {
        Cockpit,    // FUN_10031960(id, volume, pan, rate index, priority word)
        Positional, // FUN_100319f0(id, half, offset)
        Weapon,     // FUN_10040ff0 shot: FUN_1001bfc0 in the cockpit for the player, else positional
    };
    Kind kind{Kind::Cockpit};
    std::int32_t sound{-1};
    std::int32_t volume{100}, pan{0x40}, priority{0x50};
    math::Vec3 position{};      // World source; the offset is eye - position.
    std::int8_t half{-1};       // FUN_100319f0 second argument; -1 passes DAT_10182988.
    bool reversed{};            // 0x10016f64 passes position - eye instead.
    bool player{};              // Weapon: shooter is DAT_1017f0a8.
    std::int32_t location{};    // Weapon record +0x28: FUN_1001bfc0 pan selector.
    bool draws_rate{};          // Cockpit: FUN_10031830, FUN_10034ff0 or FUN_10035010 (RNG(10)).
};
// Whether the original draws FUN_10031a50 (RNG(10)) for this request. FUN_10031890 and the
// three cockpit calls above draw before FUN_100316e0 looks for a sound system, so the draw
// happens with sound off (-s) too: a FUN_100319f0 request draws when FUN_10031d60 of the
// distance is positive (FUN_100318d0), the player's cockpit weapon sound always
// (FUN_1001bfc0 -> FUN_100319a0), and FUN_10031960 never.
[[nodiscard]] bool native_sound_draws_rate(const NativeSoundRequest& request,
                                           const NativeSoundListener& listener) noexcept;
// 0x10041378 jump table: record +0x28 location 2/5 -> 0x4f, 4/6 -> 0x2f, else 0x40.
[[nodiscard]] std::int32_t native_weapon_sound_pan(std::int32_t location) noexcept;

// FUN_1000f370 TSK type 4 record ("%d,%[^,],%d"): max distance * 100, TABL:11 sound,
// third field (nonzero keeps the emitter alive). FUN_10031ac0 updates it each frame.
struct NativeSoundEmitter {
    std::int32_t max_distance{};  // +0x00
    std::int32_t channel{-1};     // +0x04
    bool loaded{};                // +0x08 file sample resource
    std::int32_t object{};        // +0x10 FUN_100295d0 object
    bool enabled{};               // +0x14
    bool skip{true};              // +0x18: the first update only clears it.
    std::int32_t sound{-1};       // +0x1c
};

// WAIL32 sample pool and the DAT_10183a70 channel arrays. Every public call locks, so the
// audio callback may mix while the simulation thread requests and services sounds.
class NativeSoundRuntime : public NativeVoicePort {
public:
    // FUN_100316e0 / FUN_10030df0 results.
    static constexpr int kNoSystem = -2, kNoVolume = -11, kNoSound = -6, kInstanceLimit = -10,
        kBusy = -8, kExclusive = -9, kNotSflx = -7;
    struct Settings {
        std::int32_t sfx{kNativeSoundMaster};   // DAT_101839ec
        std::int32_t voice{kNativeSoundMaster}; // DAT_101839f0; zero clears DAT_101839f8 bit 2.
        bool enabled{true};                     // DAT_10183a70 allocated
    };
    struct Channel {
        // DAT_10183a70 arrays.
        bool active{};             // +0x48
        std::int32_t sound{};      // +0x4a8
        std::uint16_t priority{};  // +0x4e8: low byte priority, high byte flags
        std::int32_t start{-1};    // +0x3a8 native tick
        std::int32_t angle{};      // +0x3e8 FUN_100318d0 heading
        std::int32_t pan{0x40};    // +0x428, -1 follows the listener (FUN_10031a10)
        std::int32_t volume{};     // +0x468
        bool streaming{};          // +0x368: SFLX blocks are serviced by FUN_10031500
        // WAIL32 sample handle.
        enum class Handle { Pool, File, None } handle{Handle::Pool};
        std::int32_t data{-1};     // Decoded sound ID being played.
        std::uint64_t position{};  // 16.16 sample cursor
        std::int32_t rate{kNativeSoundRate};
        std::int32_t miles_volume{}, miles_pan{0x40};
        bool playing{}, loop{}, eos{}, end_marked{};
        std::uint32_t loaded{};    // Double-buffered chunks loaded by FUN_10031500.
        std::uint32_t chunk{};     // +0x268 samples per buffer
        std::int32_t chain{};      // User data 3: next sound (FUN_10031210)
        bool voice{};              // User data 0 is &DAT_101839d0.
        std::uint32_t starts{};    // Telemetry: counts the samples started on this channel.
    };

    NativeSoundRuntime();
    explicit NativeSoundRuntime(Settings settings);

    // Registers every SNDS resource (SFLX decoded, RIFF kept for file samples) and TABL:11.
    void load(const Project& project);
    void add_sound(std::int32_t id, std::span<const std::uint8_t> resource);
    void add_name(std::string name, std::int32_t id);
    [[nodiscard]] std::int32_t sound_id(std::string_view name) const; // FUN_10025c20(0xb), -1 if absent
    [[nodiscard]] std::string sound_name(std::int32_t id) const;    // TABL:11 name, empty if unnamed
    [[nodiscard]] bool has_sound(std::int32_t id) const;
    // FUN_10008dc0: the loose voices, `directory`\keating\*.sfl (the trainer's lines), kept
    // by file name in the 200-entry table at 0x10070178.
    void load_loose_voices(const std::filesystem::path& directory);
    // FUN_10008ec0: `name`.sfl read from the keating directory when listed, else 0. The
    // original hands FUN_100306b0 the file's bytes as message data, played in place of a
    // sound ID; the port registers each read under a fresh ID from kLooseVoiceBase.
    [[nodiscard]] std::int32_t loose_voice(std::string_view name);
    static constexpr std::int32_t kLooseVoiceBase = 0x10000;

    void set_settings(Settings settings);
    [[nodiscard]] Settings settings() const;
    // DAT_1017ef94 and DAT_1017ef9c for request delays and service.
    void set_clock(std::int64_t now, std::int32_t elapsed);

    // FUN_100316e0(delay, angle, id, NULL, volume, master, pan, priority word).
    int play(std::int32_t delay, std::int32_t angle, std::int32_t id, std::int32_t volume,
             std::int32_t master, std::int32_t pan, std::uint16_t priority);
    // FUN_10031960: rate index selects DAT_10183a48 but FUN_100316e0 never reads it.
    int cockpit(std::int32_t id, std::int32_t volume, std::int32_t pan = 0x40,
                std::int32_t rate_index = 5, std::uint16_t priority = 0x32);
    // FUN_10031890 (via FUN_100319a0): FUN_100316e0 with the sfx master and a fixed pan.
    int direct(std::int32_t delay, std::int32_t angle, std::int32_t id, std::int32_t volume,
               std::int32_t pan, std::uint16_t priority = 0x32);
    // FUN_100319f0 -> FUN_100318d0. Returns ftol(distance); `channel` receives the result.
    std::int32_t positional(std::int32_t id, bool half, math::Vec3 offset, int* channel = nullptr);
    // Returns the channel taken, or the negative FUN_10030df0/FUN_100319a0 rejection code.
    int request(const NativeSoundRequest& request, const NativeSoundListener& listener);

    // FUN_10030230 voice path (NativeVoicePort).
    [[nodiscard]] bool voice_enabled() const override;
    bool start_voice(std::int32_t first, std::int32_t second) override;
    [[nodiscard]] bool voice_playing() const override;

    // FUN_10030550 (AIL_stop_sample on DAT_101839d0): the voice holds its place while paused;
    // FUN_10030580 resumes it at the voice volume (FUN_100316e0's 100 scaled by `voice_master`).
    void pause_voice();
    void resume_voice(std::int32_t voice_master);
    // FUN_10031a70: end every active sample; the voice is kept unless `stop_voice`.
    void stop_all(bool stop_voice = false);
    // FUN_10031ac0 and FUN_10031d00 for TSK type 4 file samples on channels 8..15.
    void update_emitter(NativeSoundEmitter& emitter, math::Vec3 position,
                        const NativeSoundListener& listener, NativeRandomSequence& random);
    void stop_emitter(NativeSoundEmitter& emitter);
    // FUN_10031500: start due samples and load one buffer per ready channel.
    void service(const NativeSoundListener& listener);
    // WAIL32 mixer adapter: interleaved 8-bit unsigned stereo at 11025 Hz (FUN_10030d50).
    void mix(std::span<std::uint8_t> stereo);

    [[nodiscard]] std::array<Channel, kNativeSoundChannels> channels() const;
    [[nodiscard]] std::int32_t instances(std::int32_t id) const; // DAT_1008e050 +6, -1 unlisted

private:
    struct Sound { std::vector<std::uint8_t> pcm; bool sflx{}; std::uint16_t block_size{}; };
    int play_locked(std::int32_t delay, std::int32_t angle, std::int32_t id, std::int32_t volume,
                    std::int32_t master, std::int32_t pan, std::uint16_t priority, bool voice);
    int allocate(std::int32_t id, std::uint16_t priority, int forced, int user0);
    void end_sample(std::size_t channel);
    void end_of_sample(std::size_t channel);
    void refresh(Channel& channel, const NativeSoundListener& listener);

    mutable std::mutex mutex_;
    Settings settings_;
    std::array<Channel, kNativeSoundChannels> channels_{};
    std::map<std::int32_t, Sound> sounds_;
    std::map<std::string, std::int32_t, std::less<>> names_;
    std::map<std::string, std::filesystem::path, std::less<>> loose_;
    std::int32_t next_loose_{kLooseVoiceBase};
    std::map<std::int32_t, std::int16_t> instances_;
    std::int64_t now_{};
    std::int32_t elapsed_{};
    int voice_channel_{-1}; // DAT_101839d0
    bool voice_paused_{};
};

// Mission music: FUN_1003bb70 MUSI chunk (int16 MUS ID at +8, else the name at +0xa through
// TABL:12, FUN_10025c20(0xc)); the last chunk in walk order wins. -1 when absent.
[[nodiscard]] std::int32_t native_mission_music(const Project& project, const Entry& world);
// FUN_10030a20: sscanf("%d %d") of MUS:<id>; the second value is discarded (DAT_101839e4 = -1).
[[nodiscard]] std::int32_t native_music_track(std::span<const std::uint8_t> mus);
[[nodiscard]] std::int32_t native_music_track(const Project& project, std::int32_t mus_id);

// DAT_10183a28, the one latch over the music pause. FUN_10030af0 pauses the track when the
// latch is clear and sets it; FUN_10030b40 resumes it when set and clears it. Pausing the game
// (FUN_10030d20) and every live call of the effects or voice slider (FUN_10030750 indices 0
// and 1) pause; unpausing (FUN_10030d40) and the music slider (index 2) resume.
struct NativeMusicPause {
    bool latched{};
    bool pause() noexcept { if (latched) return false; latched = true; return true; }   // true: pause now
    bool resume() noexcept { if (!latched) return false; latched = false; return true; } // true: resume now
};

// MCI CD audio (FUN_1002f940..FUN_1002fc30) over user-supplied trackNN.wav files: tracks are
// 1..last (FUN_1002fd10; track 1 is the data track). FUN_1002fc30 plays one whole track and
// FUN_10030bb0 replays it when MCI reports it stopped; FUN_1002fef0 sets auxSetVolume.
class NativeCdAudio {
public:
    static constexpr int kRate = 44100;
    explicit NativeCdAudio(std::filesystem::path directory = {});
    [[nodiscard]] bool available() const;                 // DAT_10182e2c
    [[nodiscard]] int last_track() const;                 // DAT_10182e24
    [[nodiscard]] bool valid_track(int track) const;      // FUN_1002fed0
    bool play(int track);                                 // FUN_1002fc30
    void pause();                                         // FUN_10030af0
    void resume();                                        // FUN_10030b40
    void update();                                        // FUN_10030bb0
    void set_volume(std::int32_t volume);                 // FUN_1002fef0, clamped to 0xffff
    [[nodiscard]] int track() const;                      // DAT_101839e0, -1 none
    [[nodiscard]] bool playing() const;
    // Interleaved signed 16-bit stereo at 44100 Hz.
    void mix(std::span<std::int16_t> stereo);
    // Test hook: install decoded stereo frames for a track instead of reading a file.
    void set_track_data(int track, std::vector<std::int16_t> stereo);

private:
    mutable std::mutex mutex_;
    std::filesystem::path directory_;
    std::map<int, std::filesystem::path> files_;
    std::map<int, std::vector<std::int16_t>> injected_;
    std::vector<std::int16_t> data_;
    std::size_t cursor_{};
    int track_{-1};
    std::int32_t volume_{0xffff};
    bool paused_{}, finished_{};
};

} // namespace mech2
