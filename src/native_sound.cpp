#include "mech2/native_sound.hpp"

#include "mech2/audio.hpp"
#include "mech2/bwd.hpp"
#include "mech2/native_hud.hpp"
#include "mech2/native_metric.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <limits>
#include <stdexcept>

namespace mech2 {
namespace {

std::uint32_t u32(std::span<const std::uint8_t> d, std::size_t o) {
    if (o + 4 > d.size()) throw std::runtime_error("sound resource overrun");
    return d[o] | (d[o + 1] << 8) | (d[o + 2] << 16) | (static_cast<std::uint32_t>(d[o + 3]) << 24);
}
std::uint16_t u16(std::span<const std::uint8_t> d, std::size_t o) {
    if (o + 2 > d.size()) throw std::runtime_error("sound resource overrun");
    return static_cast<std::uint16_t>(d[o] | (d[o + 1] << 8));
}

// MSVC __ftol: truncation, 0x80000000 when out of range.
std::int32_t ftol(double value) noexcept {
    if (!(value > -2147483649.0 && value < 2147483648.0)) return std::numeric_limits<std::int32_t>::min();
    return static_cast<std::int32_t>(value);
}

bool riff(std::span<const std::uint8_t> d) {
    return d.size() >= 12 && d[0] == 'R' && d[1] == 'I' && d[2] == 'F' && d[3] == 'F';
}

struct Wave { std::uint16_t channels{1}, bits{8}; std::uint32_t rate{11025}; std::span<const std::uint8_t> data; };
Wave parse_wave(std::span<const std::uint8_t> d) {
    if (!riff(d) || d.size() < 12 || d[8] != 'W' || d[9] != 'A' || d[10] != 'V' || d[11] != 'E')
        throw std::runtime_error("not a RIFF WAVE resource");
    Wave w;
    bool format = false;
    for (std::size_t o = 12; o + 8 <= d.size();) {
        const std::string_view tag(reinterpret_cast<const char*>(d.data() + o), 4);
        const std::size_t size = u32(d, o + 4);
        if (tag == "fmt " && o + 24 <= d.size()) {
            if (u16(d, o + 8) != 1) throw std::runtime_error("WAVE is not PCM");
            w.channels = u16(d, o + 10);
            w.rate = u32(d, o + 12);
            w.bits = u16(d, o + 22);
            format = true;
        } else if (tag == "data") {
            if (!format) break;
            w.data = d.subspan(o + 8, std::min(size, d.size() - (o + 8)));
            return w;
        }
        o += 8 + size + (size & 1);
    }
    throw std::runtime_error("WAVE has no PCM data chunk");
}

std::string upper(std::string_view text) {
    std::string out(text);
    for (auto& c : out) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return out;
}

constexpr int kKeepUser0 = 0, kActiveUser0 = 1, kVoiceUser0 = 2;

} // namespace

NativeSflx decode_native_sflx(std::span<const std::uint8_t> data) {
    if (data.size() < 14 || data[0] != 'S' || data[1] != 'F' || data[2] != 'L' || data[3] != 'X')
        throw std::runtime_error("not an SFLX resource");
    NativeSflx out;
    out.blocks = u32(data, 8);
    out.block_size = u16(data, 12);
    const std::size_t size = out.block_size;
    if (size < 4 || size > 0x400) throw std::runtime_error("unsupported SFLX block size");
    // DAT_10183e90 scratch, DAT_10184291 delta table, DAT_10183a90 upsampling buffer.
    std::array<std::uint8_t, 0x400 + 8> buffer{};
    std::array<std::uint8_t, 0x400> wide{};
    std::array<std::int32_t, 16> delta{};
    std::int32_t state = 0; // Channel +0x328.
    std::size_t at = 14;
    auto next = [&]() -> std::uint8_t {
        if (at >= data.size()) throw std::runtime_error("truncated SFLX block");
        return data[at++];
    };
    out.pcm.reserve(static_cast<std::size_t>(out.blocks) * size);
    for (std::uint32_t block = 0; block < out.blocks; ++block) {
        const auto header = next();
        const int mode = header >> 6;
        const std::size_t count = mode == 1 ? size >> 1 : mode == 2 ? size >> 2 : size;
        auto run = [&](int entries, int bits) {
            for (int i = 0; i < entries; ++i) delta[static_cast<std::size_t>(i)] = next() * 2 - 0x80;
            const int mask = (1 << bits) - 1;
            for (std::size_t written = 0; written < count;) {
                unsigned code = next();
                for (int k = 0; k < 8 / bits; ++k, code >>= bits) {
                    state = std::clamp(state + delta[code & static_cast<unsigned>(mask)], -127, 127);
                    buffer[written++] = static_cast<std::uint8_t>(state + 0x80);
                }
            }
        };
        switch (header & 0x0f) {
        case 0: std::fill_n(buffer.begin(), count, std::uint8_t{0x80}); state = 0; break;
        case 1: break; // The previous block's scratch buffer is reused.
        case 2: run(2, 1); break;
        case 3: run(4, 2); break;
        case 4: run(16, 4); break;
        case 5:
            for (std::size_t i = 0; i < count; ++i) buffer[i] = next();
            state = buffer[count - 1] - 0x80;
            break;
        default: throw std::runtime_error("unsupported SFLX block coding");
        }
        if (mode == 1) { // FUN_10032447
            for (std::size_t i = 0; i < size - 1; i += 2) {
                const auto b = i >> 1;
                wide[i] = buffer[b];
                wide[i + 1] = static_cast<std::uint8_t>((buffer[b] + buffer[b + 1]) >> 1);
            }
            std::copy_n(wide.begin(), size, buffer.begin());
        } else if (mode == 2) { // FUN_100323ef
            for (std::size_t i = 0; i < size - 1; i += 4) {
                const auto b = i >> 2;
                const int a = buffer[b], c = buffer[b + 1], mid = (a + c) >> 1;
                wide[i] = static_cast<std::uint8_t>(a);
                wide[i + 2] = static_cast<std::uint8_t>(mid);
                wide[i + 1] = static_cast<std::uint8_t>((mid + a) >> 1);
                wide[i + 3] = static_cast<std::uint8_t>((mid + c) >> 1);
            }
            std::copy_n(wide.begin(), size, buffer.begin());
        }
        out.pcm.insert(out.pcm.end(), buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(size));
    }
    return out;
}

std::int32_t native_sound_attenuation(std::int32_t distance) noexcept {
    if (distance > 50000) return 0;
    const auto q = distance / 100;
    return q * q * -100 / 250000 + 100;
}

std::int32_t native_sound_scale(std::int32_t volume, std::int32_t master) noexcept {
    const auto product = static_cast<std::uint64_t>(static_cast<std::int64_t>(volume) * master);
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(product >> 16) +
                                     static_cast<std::uint32_t>((product >> 15) & 1));
}

NativeSoundBearing native_sound_bearing(math::Vec3 o) noexcept {
    NativeSoundBearing b;
    b.yaw = native_heading_degrees(o.x, o.z);
    auto divide = [](float a, float s) {
        return std::fabs(s) < 1e-7f ? 0.0f : static_cast<float>(static_cast<double>(a) / static_cast<double>(s));
    };
    b.horizontal = std::fabs(o.x) <= std::fabs(o.z)
        ? divide(o.z, native_table_sin(b.yaw + 90.0f)) : divide(o.x, native_table_sin(b.yaw));
    b.pitch = native_heading_degrees(o.y, b.horizontal);
    b.distance = divide(b.horizontal, native_table_sin(b.pitch + 90.0f));
    return b;
}

std::int32_t native_sound_pan(float camera_yaw, float angle) noexcept {
    const auto value = ftol(static_cast<double>(native_table_sin(camera_yaw - angle)) * 64.0) + 0x40;
    return std::clamp(value, 0x0f, 0x6f);
}

std::int32_t native_weapon_sound_pan(std::int32_t location) noexcept {
    switch (location) {
    case 2: case 5: return 0x4f;
    case 4: case 6: return 0x2f;
    default: return 0x40;
    }
}

NativeSoundRuntime::NativeSoundRuntime() : NativeSoundRuntime(Settings{}) {}
NativeSoundRuntime::NativeSoundRuntime(Settings settings) : settings_(settings) {}

void NativeSoundRuntime::load(const Project& project) {
    for (const auto& entry : project.entries()) {
        if (entry.category == "SNDS") add_sound(entry.id, project.data(entry));
        else if (entry.category == "TABL" && entry.id == 11)
            for (auto& [name, id] : decode_tabl_audio_dictionary(project.data(entry))) add_name(name, id);
    }
}

void NativeSoundRuntime::add_sound(std::int32_t id, std::span<const std::uint8_t> resource) {
    Sound sound;
    if (riff(resource)) {
        // AIL_allocate_file_sample reads the WAVE header; FUN_10031ac0 then forces 8-bit mono.
        const auto wave = parse_wave(resource);
        sound.pcm.assign(wave.data.begin(), wave.data.end());
    } else {
        auto decoded = decode_native_sflx(resource);
        sound.pcm = std::move(decoded.pcm);
        sound.block_size = decoded.block_size;
        sound.sflx = true;
    }
    std::lock_guard lock(mutex_);
    sounds_[id] = std::move(sound);
}

void NativeSoundRuntime::load_loose_voices(const std::filesystem::path& directory) {
    std::error_code ec;
    std::filesystem::path folder;
    for (const auto& e : std::filesystem::directory_iterator(directory, ec))
        if (e.is_directory(ec) && upper(e.path().filename().string()) == "KEATING") folder = e.path();
    if (folder.empty()) return;
    std::lock_guard lock(mutex_);
    for (const auto& e : std::filesystem::directory_iterator(folder, ec)) {
        auto name = upper(e.path().filename().string());
        if (name.size() < 4 || name.compare(name.size() - 4, 4, ".SFL") != 0) continue;
        if (loose_.size() >= 200) break; // FUN_1003ac80(0x23): "Too many project file entries"
        loose_[name] = e.path();
    }
}

std::int32_t NativeSoundRuntime::loose_voice(std::string_view name) {
    std::filesystem::path path;
    {
        std::lock_guard lock(mutex_);
        const auto it = loose_.find(upper(std::string(name) + ".sfl"));
        if (it == loose_.end()) return 0;
        path = it->second;
    }
    std::ifstream in(path, std::ios::binary);
    if (!in) return 0;
    const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), {});
    std::int32_t id{};
    {
        std::lock_guard lock(mutex_);
        id = next_loose_++;
    }
    add_sound(id, bytes);
    return id;
}

void NativeSoundRuntime::add_name(std::string name, std::int32_t id) {
    std::lock_guard lock(mutex_);
    names_[upper(name)] = id;
}

std::int32_t NativeSoundRuntime::sound_id(std::string_view name) const {
    std::lock_guard lock(mutex_);
    const auto it = names_.find(upper(name));
    return it == names_.end() ? -1 : it->second;
}

std::string NativeSoundRuntime::sound_name(std::int32_t id) const {
    std::lock_guard lock(mutex_);
    for (const auto& [name, value] : names_)
        if (value == id) return name;
    return {};
}

bool NativeSoundRuntime::has_sound(std::int32_t id) const {
    std::lock_guard lock(mutex_);
    return sounds_.count(id) != 0;
}

void NativeSoundRuntime::set_settings(Settings settings) {
    std::lock_guard lock(mutex_);
    settings_ = settings;
}

NativeSoundRuntime::Settings NativeSoundRuntime::settings() const {
    std::lock_guard lock(mutex_);
    return settings_;
}

void NativeSoundRuntime::set_clock(std::int64_t now, std::int32_t elapsed) {
    std::lock_guard lock(mutex_);
    now_ = now;
    elapsed_ = elapsed;
}

std::array<NativeSoundRuntime::Channel, kNativeSoundChannels> NativeSoundRuntime::channels() const {
    std::lock_guard lock(mutex_);
    return channels_;
}

std::int32_t NativeSoundRuntime::instances(std::int32_t id) const {
    std::lock_guard lock(mutex_);
    if (!native_sound_priority(id).listed) return -1;
    const auto it = instances_.find(id);
    return it == instances_.end() ? 0 : it->second;
}

int NativeSoundRuntime::allocate(std::int32_t id, std::uint16_t priority, int forced, int user0) {
    // FUN_10030df0 with a resource ID (the data-pointer form is unused by stock records).
    const auto row = native_sound_priority(id);
    if (row.listed && row.max_duplicates != -1 && row.max_duplicates <= instances_[id]) return kInstanceLimit;
    int chosen = -1;
    if (forced != -1) {
        if (channels_[static_cast<std::size_t>(forced)].active) return kBusy;
        chosen = forced;
    } else {
        int victim = -1;
        const unsigned flags = priority >> 8;
        // FUN_10030df0 scans the pool count at DAT_10183a70 +0x44, the 8 of FUN_10030bf0;
        // the file-sample channels above it belong to the TSK emitters.
        for (std::size_t i = 0; i < kNativeSoundPoolChannels; ++i) {
            auto& c = channels_[i];
            if (const unsigned held = c.priority >> 8) {
                if (held & 1) { // An exclusive (voice) sample is never reused while active.
                    if (flags & 1) return kExclusive;
                    continue;
                }
                if ((held & 4) && (flags & 4) && c.sound == id) return kInstanceLimit;
                if ((held & 2) && (flags & 2) && c.sound == id) {
                    end_sample(i);
                    c.active = false;
                    c.priority = 0;
                }
            }
            if (!c.active) { chosen = static_cast<int>(i); break; }
            // Signed low byte against the whole new word: the last lower channel is taken.
            if (static_cast<std::int8_t>(c.priority & 0xff) < static_cast<int>(priority)) victim = static_cast<int>(i);
        }
        if (chosen == -1) {
            if (victim == -1) return kBusy;
            chosen = victim;
            end_sample(static_cast<std::size_t>(victim));
            channels_[static_cast<std::size_t>(victim)].active = false;
        }
    }
    const auto sound = sounds_.find(id);
    if (sound == sounds_.end() || sound->second.pcm.empty()) return kNoSound;
    if (!sound->second.sflx) return kNotSflx; // memcmp against "SFLX" at DAT_10183a78.
    auto& c = channels_[static_cast<std::size_t>(chosen)];
    c.priority = priority;
    c.sound = id;
    c.data = id;
    c.streaming = true;
    const std::uint32_t size = sound->second.block_size;
    const std::uint32_t per_buffer = 0x2000 / size;           // +0x1e8
    c.chunk = size * per_buffer;                               // +0x268
    c.loaded = 0;
    c.end_marked = c.playing = c.loop = false;
    c.position = 0;
    if (c.handle == Channel::Handle::File) c.handle = Channel::Handle::Pool; // AIL_init_sample reuse
    c.miles_volume = 127;
    c.miles_pan = 0x40;
    c.rate = kNativeSoundRate;
    if (user0 != kKeepUser0) c.voice = user0 == kVoiceUser0;
    c.chain = 0;
    c.eos = true;
    ++c.starts;
    if (row.listed) ++instances_[id];
    return chosen;
}

int NativeSoundRuntime::play_locked(std::int32_t delay, std::int32_t angle, std::int32_t id, std::int32_t volume,
                                    std::int32_t master, std::int32_t pan, std::uint16_t priority, bool voice) {
    if (!settings_.enabled) return kNoSystem;
    if (volume == 0) return kNoVolume;
    if (id < 1) return kNoSound;
    const auto row = native_sound_priority(id);
    const std::uint16_t word = static_cast<std::uint16_t>((priority & 0xff00) |
        (row.priority != -1 ? static_cast<std::uint16_t>(row.priority) : 0x32));
    const int chosen = allocate(id, word, -1, voice ? kVoiceUser0 : kActiveUser0);
    if (chosen < 0) return chosen;
    auto& c = channels_[static_cast<std::size_t>(chosen)];
    c.rate = row.rate != -1 ? row.rate : kNativeSoundRate;
    c.start = static_cast<std::int32_t>(now_);
    if (elapsed_ < delay) c.start = static_cast<std::int32_t>(now_ + delay);
    c.pan = pan;
    c.angle = angle;
    c.volume = native_sound_scale(volume, master);
    c.active = true;
    return chosen;
}

int NativeSoundRuntime::play(std::int32_t delay, std::int32_t angle, std::int32_t id, std::int32_t volume,
                             std::int32_t master, std::int32_t pan, std::uint16_t priority) {
    std::lock_guard lock(mutex_);
    return play_locked(delay, angle, id, volume, master, pan, priority, false);
}

int NativeSoundRuntime::cockpit(std::int32_t id, std::int32_t volume, std::int32_t pan,
                                std::int32_t, std::uint16_t priority) {
    std::lock_guard lock(mutex_);
    return play_locked(0, 0, id, volume, settings_.sfx, pan, priority, false);
}

int NativeSoundRuntime::direct(std::int32_t delay, std::int32_t angle, std::int32_t id, std::int32_t volume,
                               std::int32_t pan, std::uint16_t priority) {
    std::lock_guard lock(mutex_);
    return play_locked(delay, angle, id, volume, settings_.sfx, pan, priority, false);
}

std::int32_t NativeSoundRuntime::positional(std::int32_t id, bool half, math::Vec3 offset, int* channel) {
    const auto bearing = native_sound_bearing(offset);
    const auto distance = ftol(bearing.distance);
    auto volume = native_sound_attenuation(distance);
    int result = kNoVolume;
    if (volume > 0) {
        if (half) volume >>= 1;
        const auto delay = ftol(static_cast<double>(bearing.distance) * static_cast<double>(kNativeSoundDelayPerUnit));
        result = direct(delay, ftol(bearing.yaw), id, volume, -1, 0x32);
    }
    if (channel) *channel = result;
    return distance;
}

namespace {
math::Vec3 request_offset(const NativeSoundRequest& r, const NativeSoundListener& listener) noexcept {
    return r.reversed
        ? math::Vec3{r.position.x - listener.eye.x, r.position.y - listener.eye.y, r.position.z - listener.eye.z}
        : math::Vec3{listener.eye.x - r.position.x, listener.eye.y - r.position.y, listener.eye.z - r.position.z};
}
} // namespace

bool native_sound_draws_rate(const NativeSoundRequest& r, const NativeSoundListener& listener) noexcept {
    const auto audible = [&] {
        return native_sound_attenuation(ftol(native_sound_bearing(request_offset(r, listener)).distance)) > 0;
    };
    switch (r.kind) {
    case NativeSoundRequest::Kind::Cockpit: return r.draws_rate;
    case NativeSoundRequest::Kind::Positional: return audible();
    case NativeSoundRequest::Kind::Weapon: return r.sound > 0 && ((r.player && listener.cockpit) || audible());
    }
    return false;
}

int NativeSoundRuntime::request(const NativeSoundRequest& r, const NativeSoundListener& listener) {
    const math::Vec3 offset = request_offset(r, listener);
    int result = kNoSound;
    switch (r.kind) {
    case NativeSoundRequest::Kind::Cockpit:
        result = cockpit(r.sound, r.volume, r.pan, 5, static_cast<std::uint16_t>(r.priority));
        break;
    case NativeSoundRequest::Kind::Positional:
        (void)positional(r.sound, r.half < 0 ? listener.cockpit : r.half != 0, offset, &result);
        break;
    case NativeSoundRequest::Kind::Weapon:
        if (r.sound <= 0) break; // Catalog +0x24 must be positive.
        if (r.player && listener.cockpit) // FUN_1001bfc0 -> FUN_100319a0(0, 0, id, 0x32, pan, 0x32)
            result = direct(0, 0, r.sound, 0x32, native_weapon_sound_pan(r.location), 0x32);
        else
            (void)positional(r.sound, listener.cockpit, offset, &result);
        break;
    }
    return result;
}

bool NativeSoundRuntime::voice_enabled() const {
    std::lock_guard lock(mutex_);
    return settings_.enabled && settings_.voice != 0;
}

bool NativeSoundRuntime::start_voice(std::int32_t first, std::int32_t second) {
    std::lock_guard lock(mutex_);
    voice_channel_ = -1;
    voice_paused_ = false; // A new sample replaces the stopped one.
    if (second != 0 && (!sounds_.count(first) || !sounds_.count(second))) return false;
    const int chosen = play_locked(0, 0, first, 100, settings_.voice, 0x40, 0x150, true);
    if (chosen < 0) return false;
    voice_channel_ = chosen;
    channels_[static_cast<std::size_t>(chosen)].chain = second;
    return true;
}

void NativeSoundRuntime::pause_voice() {
    std::lock_guard lock(mutex_);
    voice_paused_ = voice_channel_ != -1;
}

void NativeSoundRuntime::resume_voice(std::int32_t voice_master) {
    std::lock_guard lock(mutex_);
    if (!voice_paused_) return;
    voice_paused_ = false;
    if (voice_channel_ == -1) return;
    auto& c = channels_[static_cast<std::size_t>(voice_channel_)];
    c.volume = c.miles_volume = native_sound_scale(100, voice_master); // +0x468, AIL_set_sample_volume
}

bool NativeSoundRuntime::voice_playing() const {
    std::lock_guard lock(mutex_);
    return voice_channel_ != -1;
}

void NativeSoundRuntime::end_sample(std::size_t index) {
    // AIL_end_sample stops a started sample and runs its EOS callback (FUN_10031210).
    auto& c = channels_[index];
    const bool started = c.playing || c.end_marked;
    c.playing = false;
    if (started && c.eos && c.handle != Channel::Handle::None) end_of_sample(index);
}

void NativeSoundRuntime::end_of_sample(std::size_t index) {
    auto& c = channels_[index];
    c.playing = false;
    c.active = false;
    if (native_sound_priority(c.data).listed && instances_[c.data] > 0) --instances_[c.data];
    const auto chain = c.chain;
    if (chain != 0 && chain != -1) {
        const auto priority = c.priority;
        if (allocate(chain, priority, static_cast<int>(index), kKeepUser0) >= 0) {
            c.chain = (priority & 0x1000) ? chain : -1;
            c.active = true;
            return;
        }
    }
    c.sound = 0;
    c.priority = 0;
    if (c.voice) voice_channel_ = -1; // User data 0 is &DAT_101839d0.
}

void NativeSoundRuntime::stop_all(bool stop_voice) {
    std::lock_guard lock(mutex_);
    for (std::size_t i = 0; i < channels_.size(); ++i) {
        if (!channels_[i].active) continue;
        if (static_cast<int>(i) == voice_channel_ && !stop_voice) continue;
        end_sample(i);
        channels_[i].active = false;
    }
}

void NativeSoundRuntime::refresh(Channel& c, const NativeSoundListener& listener) {
    c.miles_pan = c.pan == -1 ? native_sound_pan(listener.yaw, static_cast<float>(c.angle)) : c.pan;
    c.miles_volume = c.volume;
}

void NativeSoundRuntime::service(const NativeSoundListener& listener) {
    std::lock_guard lock(mutex_);
    for (auto& c : channels_) {
        if (!c.active || !c.streaming || c.start > now_ || c.handle == Channel::Handle::None || c.end_marked) continue;
        if (voice_paused_ && static_cast<int>(&c - channels_.data()) == voice_channel_) continue;
        const auto sound = sounds_.find(c.data);
        if (sound == sounds_.end() || c.chunk == 0) continue;
        const auto total = static_cast<std::uint32_t>(sound->second.pcm.size());
        const auto chunks = (total + c.chunk - 1) / c.chunk;
        const auto finished = std::min<std::uint32_t>(c.loaded, static_cast<std::uint32_t>((c.position >> 16) / c.chunk));
        if (c.loaded - finished >= 2) continue; // AIL_sample_buffer_ready: both buffers queued.
        refresh(c, listener);
        if (c.loaded < chunks) {
            ++c.loaded;
            c.playing = true;
        } else {
            c.end_marked = true; // Zero-length AIL_load_sample_buffer ends the stream.
        }
    }
}

void NativeSoundRuntime::mix(std::span<std::uint8_t> stereo) {
    std::lock_guard lock(mutex_);
    const std::size_t frames = stereo.size() / 2;
    std::vector<std::int64_t> left(frames), right(frames);
    for (std::size_t i = 0; i < channels_.size(); ++i) {
        auto& c = channels_[i];
        if (!c.playing || c.handle == Channel::Handle::None) continue;
        if (voice_paused_ && static_cast<int>(i) == voice_channel_) continue; // AIL_stop_sample
        const auto sound = sounds_.find(c.data);
        if (sound == sounds_.end() || sound->second.pcm.empty()) continue;
        const auto& pcm = sound->second.pcm;
        const std::uint64_t length = pcm.size();
        const std::uint64_t limit = c.streaming ? std::min<std::uint64_t>(length, std::uint64_t{c.loaded} * c.chunk) : length;
        const std::int64_t volume = std::clamp(c.miles_volume, 0, 127);
        const std::int64_t pan = std::clamp(c.miles_pan, 0, 127);
        const std::int64_t gain_left = std::min<std::int64_t>(127, 2 * (127 - pan));
        const std::int64_t gain_right = std::min<std::int64_t>(127, 2 * pan);
        const std::uint64_t step = (static_cast<std::uint64_t>(std::max(c.rate, 1)) << 16) / kNativeSoundRate;
        bool ended = false;
        for (std::size_t f = 0; f < frames; ++f) {
            auto index = c.position >> 16;
            if (index >= length && c.loop) {
                c.position %= length << 16;
                index = c.position >> 16;
            }
            if (index >= length) { ended = true; break; }
            if (index >= limit) break; // Waiting for FUN_10031500 to load the next buffer.
            const std::int64_t sample = static_cast<std::int64_t>(pcm[index]) - 128;
            left[f] += sample * volume * gain_left;
            right[f] += sample * volume * gain_right;
            c.position += step;
        }
        if (!ended && !c.loop && (c.position >> 16) >= length) ended = true;
        if (ended && (!c.streaming || c.end_marked)) {
            if (c.eos) end_of_sample(i);
            else c.playing = false;
        }
    }
    for (std::size_t f = 0; f < frames; ++f) {
        stereo[f * 2] = static_cast<std::uint8_t>(std::clamp<std::int64_t>(left[f] / (127 * 127), -128, 127) + 128);
        stereo[f * 2 + 1] = static_cast<std::uint8_t>(std::clamp<std::int64_t>(right[f] / (127 * 127), -128, 127) + 128);
    }
}

void NativeSoundRuntime::update_emitter(NativeSoundEmitter& e, math::Vec3 position,
                                        const NativeSoundListener& listener, NativeRandomSequence& random) {
    std::unique_lock lock(mutex_);
    if (!settings_.enabled) return;
    if (e.skip) { e.skip = false; return; }
    const auto bearing = native_sound_bearing({listener.eye.x - position.x, listener.eye.y - position.y,
                                               listener.eye.z - position.z});
    auto stop = [&] {
        lock.unlock();
        stop_emitter(e);
    };
    if (static_cast<float>(e.max_distance) < bearing.distance) return stop();
    bool started = false;
    if (e.channel == -1) {
        for (std::size_t i = 8; i < channels_.size(); ++i)
            if (!channels_[i].active) { e.channel = static_cast<int>(i); break; }
        if (e.channel == -1) return;
        const auto sound = sounds_.find(e.sound);
        // AIL_allocate_file_sample understands RIFF WAVE files; an SFLX resource fails.
        if (sound == sounds_.end() || sound->second.sflx || sound->second.pcm.empty()) {
            e.channel = -1;
            e.loaded = false;
            return;
        }
        e.loaded = true;
        auto& c = channels_[static_cast<std::size_t>(e.channel)];
        c.handle = Channel::Handle::File;
        c.sound = c.data = e.sound;
        c.priority = 0x1000;
        c.streaming = c.eos = c.playing = false;
        c.loop = true;
        started = true;
    }
    auto& c = channels_[static_cast<std::size_t>(e.channel)];
    const auto volume = native_sound_attenuation(ftol(bearing.distance));
    if (volume < 1) return stop();
    c.miles_pan = native_sound_pan(listener.yaw, bearing.yaw);
    c.miles_volume = native_sound_scale(volume, settings_.sfx) >> 2;
    c.rate = kNativeSoundRates[random.next(10)]; // FUN_10031a50
    if (started || !c.active) {
        ++c.starts; // AIL_start_sample
        // Approximation: a stolen slot is reinstalled as this emitter's file sample.
        c.handle = Channel::Handle::File;
        c.data = e.sound;
        c.streaming = c.eos = false;
        c.loop = c.playing = true;
        c.position = 0;
        c.active = true;
    }
}

void NativeSoundRuntime::stop_emitter(NativeSoundEmitter& e) {
    std::lock_guard lock(mutex_);
    if (!e.loaded) return;
    if (e.channel >= 0) {
        // FUN_10031d00 zeroes the pool slot's sample handle as it releases the file sample.
        auto& c = channels_[static_cast<std::size_t>(e.channel)];
        c.handle = Channel::Handle::None;
        c.active = c.playing = false;
        c.sound = 0;
    }
    e.channel = -1;
    e.loaded = false;
}

std::int32_t native_mission_music(const Project& project, const Entry& world) {
    std::int32_t result = -1;
    std::unordered_map<std::string, std::uint16_t> names;
    for (const auto& e : project.entries())
        if (e.category == "TABL" && e.id == 12) names = decode_tabl_audio_dictionary(project.data(e));
    walk_bwd(project, world, {}, [&](const BwdSource&, const Chunk& c, std::size_t) {
        if (c.tag != "MUSI" || c.payload.size() < 2) return;
        std::int32_t id = static_cast<std::int16_t>(c.payload[0] | (c.payload[1] << 8));
        if (id == -1) {
            std::string name;
            for (std::size_t i = 2; i < c.payload.size() && c.payload[i]; ++i) name.push_back(static_cast<char>(c.payload[i]));
            const auto it = names.find(upper(name));
            id = it == names.end() ? -1 : it->second;
        }
        result = id;
    });
    return result;
}

std::int32_t native_music_track(std::span<const std::uint8_t> mus) {
    const std::string text(mus.begin(), mus.end());
    int track = -1;
    if (std::sscanf(text.c_str(), "%d", &track) != 1) return -1;
    return track;
}

std::int32_t native_music_track(const Project& project, std::int32_t mus_id) {
    if (mus_id < 1) return -1; // FUN_10030a20 returns before parsing.
    for (const auto& e : project.entries())
        if (e.category == "MUS" && e.id == mus_id) return native_music_track(project.data(e));
    return -1;
}

NativeCdAudio::NativeCdAudio(std::filesystem::path directory) : directory_(std::move(directory)) {
    std::error_code error;
    if (directory_.empty() || !std::filesystem::is_directory(directory_, error)) return;
    for (const auto& item : std::filesystem::directory_iterator(directory_, error)) {
        const auto name = upper(item.path().filename().string());
        int track = 0;
        char tail[8]{};
        if (name.size() == 11 && std::sscanf(name.c_str(), "TRACK%2d%5s", &track, tail) == 2 &&
            std::string_view(tail) == ".WAV" && track > 0)
            files_[track] = item.path();
    }
}

bool NativeCdAudio::available() const {
    std::lock_guard lock(mutex_);
    return !files_.empty() || !injected_.empty();
}

int NativeCdAudio::last_track() const {
    std::lock_guard lock(mutex_);
    int last = 0;
    if (!files_.empty()) last = files_.rbegin()->first;
    if (!injected_.empty()) last = std::max(last, injected_.rbegin()->first);
    return last;
}

bool NativeCdAudio::valid_track(int track) const {
    return available() && track >= 1 && track <= last_track();
}

void NativeCdAudio::set_track_data(int track, std::vector<std::int16_t> stereo) {
    std::lock_guard lock(mutex_);
    injected_[track] = std::move(stereo);
}

bool NativeCdAudio::play(int track) {
    if (!valid_track(track)) {
        std::lock_guard lock(mutex_);
        track_ = -1;
        return false;
    }
    std::vector<std::int16_t> frames;
    {
        std::lock_guard lock(mutex_);
        if (const auto it = injected_.find(track); it != injected_.end()) frames = it->second;
    }
    if (frames.empty()) {
        std::filesystem::path path;
        {
            std::lock_guard lock(mutex_);
            if (const auto it = files_.find(track); it != files_.end()) path = it->second;
        }
        std::ifstream in(path, std::ios::binary);
        const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        try {
            const auto wave = parse_wave(bytes);
            const std::size_t width = wave.bits / 8u;
            if ((width != 1 && width != 2) || wave.channels < 1 || wave.channels > 2 || wave.rate == 0)
                throw std::runtime_error("unsupported CD track format");
            const std::size_t count = wave.data.size() / (width * wave.channels);
            const auto out_frames = static_cast<std::size_t>(static_cast<std::uint64_t>(count) * kRate / wave.rate);
            frames.resize(out_frames * 2);
            for (std::size_t f = 0; f < out_frames; ++f) {
                const std::size_t in_frame = static_cast<std::size_t>(static_cast<std::uint64_t>(f) * wave.rate / kRate);
                for (std::size_t ch = 0; ch < 2; ++ch) {
                    const std::size_t at = (in_frame * wave.channels + std::min<std::size_t>(ch, wave.channels - 1u)) * width;
                    frames[f * 2 + ch] = width == 2
                        ? static_cast<std::int16_t>(wave.data[at] | (wave.data[at + 1] << 8))
                        : static_cast<std::int16_t>((wave.data[at] - 128) * 256);
                }
            }
        } catch (const std::exception&) {
            frames.clear();
        }
    }
    std::lock_guard lock(mutex_);
    if (frames.empty()) { track_ = -1; return false; }
    data_ = std::move(frames);
    cursor_ = 0;
    track_ = track;
    paused_ = finished_ = false;
    return true;
}

void NativeCdAudio::pause() { std::lock_guard lock(mutex_); paused_ = true; }
void NativeCdAudio::resume() { std::lock_guard lock(mutex_); paused_ = false; }

void NativeCdAudio::update() {
    std::lock_guard lock(mutex_);
    if (finished_ && !paused_ && track_ != -1) { // FUN_1002fbb0 status change -> FUN_1002fc30.
        cursor_ = 0;
        finished_ = false;
    }
}

void NativeCdAudio::set_volume(std::int32_t volume) {
    std::lock_guard lock(mutex_);
    volume_ = std::clamp(volume, 0, 0xffff);
}

int NativeCdAudio::track() const { std::lock_guard lock(mutex_); return track_; }
bool NativeCdAudio::playing() const {
    std::lock_guard lock(mutex_);
    return track_ != -1 && !paused_ && !finished_;
}

void NativeCdAudio::mix(std::span<std::int16_t> stereo) {
    std::lock_guard lock(mutex_);
    std::fill(stereo.begin(), stereo.end(), std::int16_t{0});
    if (track_ == -1 || paused_ || finished_) return;
    const std::size_t count = std::min(stereo.size(), data_.size() - cursor_);
    for (std::size_t i = 0; i < count; ++i)
        stereo[i] = static_cast<std::int16_t>(static_cast<std::int32_t>(data_[cursor_ + i]) * volume_ / 0xffff);
    cursor_ += count;
    if (cursor_ >= data_.size()) finished_ = true;
}

} // namespace mech2
