#include "mech2/native_sound.hpp"
#include "mech2/sim.hpp"
#include "mech2/weapons.hpp"

#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace mech2;
void check(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

std::vector<std::uint8_t> sflx(std::uint16_t size, std::uint32_t blocks, const std::vector<std::uint8_t>& body) {
    std::vector<std::uint8_t> out{'S', 'F', 'L', 'X', 0, 0, 0, 0};
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<std::uint8_t>(blocks >> (8 * i)));
    out.push_back(static_cast<std::uint8_t>(size));
    out.push_back(static_cast<std::uint8_t>(size >> 8));
    out.insert(out.end(), body.begin(), body.end());
    const auto length = static_cast<std::uint32_t>(out.size() - 4);
    for (int i = 0; i < 4; ++i) out[4 + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(length >> (8 * i));
    return out;
}

// `blocks` raw (coding 5) blocks of one value.
std::vector<std::uint8_t> constant(std::uint16_t size, std::uint32_t blocks, std::uint8_t value) {
    std::vector<std::uint8_t> body;
    for (std::uint32_t b = 0; b < blocks; ++b) {
        body.push_back(5);
        body.insert(body.end(), size, value);
    }
    return sflx(size, blocks, body);
}

std::vector<std::uint8_t> wave(const std::vector<std::uint8_t>& pcm) {
    std::vector<std::uint8_t> out{'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E',
        'f', 'm', 't', ' ', 16, 0, 0, 0, 1, 0, 1, 0, 0x11, 0x2b, 0, 0, 0x11, 0x2b, 0, 0, 1, 0, 8, 0,
        'd', 'a', 't', 'a', static_cast<std::uint8_t>(pcm.size()), 0, 0, 0};
    out.insert(out.end(), pcm.begin(), pcm.end());
    return out;
}

void decoder_tests() {
    // Hand-coded FUN_100321b0 blocks of four samples.
    const std::vector<std::uint8_t> body{
        0x05, 10, 20, 30, 40,             // raw; state = 40 - 128 = -88
        0x02, 0x40, 0x48, 0xfa,           // deltas {0, +16}, bits 0,1,0,1 then four +16 overshoots
        0x41,                             // half rate, repeat: expands scratch[0..2]
        0x84, 0x40, 0x30, 0x40, 0x44, 0x40, 0x40, 0x40, 0x40, 0x40, 0x40, 0x40, 0x40, 0x40, 0x40, 0x40, 0x40,
        0x13,                             // quarter rate, nibbles 3 (+8) then 1 (-32)
        0x00,                             // silence; state reset
        0x03, 0x41, 0x42, 0x3f, 0x40, 0xe4, // deltas {+2,+4,-2,0}, codes 0,1,2,3
        0x02, 0x40, 0xff, 0x01,           // +382 clamps the state to 127
        0x77};                            // trailing byte is ignored
    const auto decoded = decode_native_sflx(sflx(4, 7, body));
    const std::vector<std::uint8_t> expected{10, 20, 30, 40, 40, 56, 56, 72, 40, 48, 56, 56, 144, 136, 128, 120,
        128, 128, 128, 128, 130, 134, 132, 132, 255, 255, 255, 255};
    check(decoded.blocks == 7 && decoded.block_size == 4, "SFLX header block count and size");
    check(decoded.pcm == expected, "FUN_100321b0 codings, overshoot state, expansion and clamping");
    bool rejected = false;
    try { (void)decode_native_sflx(sflx(4, 2, {0x05, 1, 2, 3, 4})); } catch (const std::exception&) { rejected = true; }
    check(rejected, "a block count beyond the data is rejected");
}

void math_tests() {
    check(native_sound_attenuation(0) == 100 && native_sound_attenuation(199) == 100 &&
          native_sound_attenuation(10000) == 96 && native_sound_attenuation(25050) == 75 &&
          native_sound_attenuation(50000) == 0 && native_sound_attenuation(50001) == 0,
          "FUN_10031d60 integer attenuation");
    check(native_sound_scale(100, 0x10000) == 100 && native_sound_scale(100, 0x8000) == 50 &&
          native_sound_scale(3, 0x8000) == 2, "16.16 volume product rounds on bit 15");
    const auto ahead = native_sound_bearing({0, 0, 10000});
    check(ahead.yaw == 0.0f && ahead.horizontal == 10000.0f && ahead.distance == 10000.0f, "bearing along +Z");
    const auto right = native_sound_bearing({1000, 0, 0});
    check(right.yaw == 90.0f && right.distance == 1000.0f, "bearing along +X");
    check(native_sound_pan(0, 0) == 0x40 && native_sound_pan(90, 0) == 0x6f && native_sound_pan(0, 90) == 0x0f &&
          native_sound_pan(30, 0) == 96, "FUN_10031a10 table pan and clamp");
    check(native_weapon_sound_pan(2) == 0x4f && native_weapon_sound_pan(3) == 0x40 && native_weapon_sound_pan(4) == 0x2f &&
          native_weapon_sound_pan(5) == 0x4f && native_weapon_sound_pan(0) == 0x40, "0x100414f0 location pans");
    const auto& catalog = get_standard_weapon_catalog();
    check(catalog[0].fire_sound == 189 && catalog[10].fire_sound == 226 && catalog[12].fire_sound == 1 &&
          catalog[27].fire_sound == 278, "catalog +0x24 shot sounds");
}

void allocation_tests() {
    NativeSoundRuntime rt;
    rt.add_sound(500, constant(4, 2, 0x90));
    rt.add_sound(197, constant(4, 2, 0x90));
    rt.set_clock(1000, 5);
    check(rt.cockpit(500, 100, 0x40, 5, 0x50) == 0, "first free channel");
    auto ch = rt.channels()[0];
    check(ch.active && ch.priority == 0x32 && ch.volume == 100 && ch.pan == 0x40 && ch.start == 1000,
          "unlisted sounds take priority 0x32; flags come from the high byte only");
    check(rt.cockpit(197, 100) == 1 && rt.channels()[1].priority == 100 && rt.instances(197) == 1,
          "DAT_101829b8 priority and instance count");
    check(rt.cockpit(197, 100) == NativeSoundRuntime::kInstanceLimit, "max duplicates 1 limits instances");
    check(rt.cockpit(999, 100) == NativeSoundRuntime::kNoSound && rt.cockpit(500, 0) == NativeSoundRuntime::kNoVolume,
          "missing resource and zero volume");
    rt.add_sound(400, wave({1, 2, 3}));
    check(rt.cockpit(400, 100) == NativeSoundRuntime::kNotSflx, "FUN_10030df0 requires the SFLX signature");

    NativeSoundRuntime full;
    full.add_sound(500, constant(4, 2, 0x90));
    full.add_sound(197, constant(4, 2, 0x90));
    for (int i = 0; i < 8; ++i) check(full.cockpit(500, 100) == i, "fill the eight pool channels (FUN_10030bf0)");
    check(full.cockpit(500, 100) == NativeSoundRuntime::kBusy, "equal priority cannot steal");
    check(full.cockpit(197, 100) == 7 && full.channels()[7].sound == 197, "the last lower-priority channel is stolen");

    NativeSoundRuntime flags;
    flags.add_sound(500, constant(4, 2, 0x90));
    flags.add_sound(501, constant(4, 2, 0x90));
    check(flags.cockpit(500, 100, 0x40, 5, 0x400) == 0 &&
          flags.cockpit(500, 100, 0x40, 5, 0x400) == NativeSoundRuntime::kInstanceLimit &&
          flags.cockpit(501, 100, 0x40, 5, 0x400) == 1, "flag 4 rejects the same sound");
    check(flags.cockpit(500, 100, 0x40, 5, 0x200) == 2 && flags.cockpit(500, 100, 0x40, 5, 0x200) == 2,
          "flag 2 ends and reuses the same sound's channel");

    NativeSoundRuntime delayed;
    delayed.add_sound(500, constant(4, 2, 0x90));
    delayed.set_clock(1000, 5);
    int channel = -100;
    check(delayed.positional(500, true, {0, 0, 10000}, &channel) == 10000 && channel == 0, "positional distance");
    ch = delayed.channels()[0];
    check(ch.start == 1054 && ch.volume == 48 && ch.pan == -1 && ch.angle == 0 && ch.priority == 0x32,
          "FUN_100318d0 delay 0.00549/unit, halved attenuation and listener pan");
    check(delayed.positional(500, false, {0, 0, 60000}, &channel) == 60000 && channel == NativeSoundRuntime::kNoVolume,
          "silent beyond 50000 units");
    NativeSoundListener listener{{0, 0, 0}, 90, true};
    delayed.service(listener);
    check(!delayed.channels()[0].playing, "a delayed sample waits for its start tick");
    delayed.set_clock(1054, 5);
    delayed.service(listener);
    ch = delayed.channels()[0];
    check(ch.playing && ch.miles_pan == 0x6f && ch.miles_volume == 48, "service applies listener pan and volume");
}

void mixing_tests() {
    NativeSoundRuntime rt;
    rt.add_sound(500, constant(4, 2, 0x90));
    rt.add_sound(197, constant(4, 2, 0x90));
    NativeSoundListener listener;
    rt.cockpit(500, 100);
    rt.service(listener);
    std::vector<std::uint8_t> out(8);
    rt.mix(out);
    check(out == std::vector<std::uint8_t>{140, 140, 140, 140, 140, 140, 140, 140},
          "16 * 100 * 126|127 / 127^2 at the center pan");
    rt.cockpit(500, 100);
    rt.service(listener);
    rt.mix(out);
    check(out == std::vector<std::uint8_t>{152, 153, 152, 153, 152, 153, 152, 153}, "two channels sum before clamping");
    // The second service loaded channel 0's end-of-stream buffer, so it ended with its data.
    check(!rt.channels()[0].active && rt.channels()[0].sound == 0 && rt.channels()[0].priority == 0,
          "FUN_10031210 clears the channel");
    rt.mix(out);
    check(rt.channels()[1].active && out == std::vector<std::uint8_t>(8, 140),
          "EOS waits for FUN_10031500's end-of-stream buffer");
    rt.service(listener);
    rt.mix(out);
    check(!rt.channels()[1].active && out == std::vector<std::uint8_t>(8, 128), "then the stream ends");

    check(rt.cockpit(197, 100) == 0 && rt.cockpit(197, 100) == NativeSoundRuntime::kInstanceLimit, "one 197 instance");
    rt.service(listener);
    rt.mix(out);
    rt.service(listener);
    rt.mix(out);
    check(rt.instances(197) == 0 && rt.cockpit(197, 100) == 0, "EOS releases the instance");

    // Streaming: 3 chunks of 0x2000 samples, at most two buffers queued.
    NativeSoundRuntime stream;
    stream.add_sound(500, constant(0x400, 20, 0x80));
    stream.cockpit(500, 100);
    stream.service(listener);
    stream.service(listener);
    stream.service(listener);
    check(stream.channels()[0].loaded == 2 && stream.channels()[0].chunk == 0x2000, "double buffering");
    std::vector<std::uint8_t> chunk(0x2000 * 2);
    stream.mix(chunk);
    stream.service(listener);
    check(stream.channels()[0].loaded == 3 && !stream.channels()[0].end_marked, "a consumed buffer is refilled");
    stream.mix(chunk);
    stream.service(listener);
    check(stream.channels()[0].end_marked, "the end marker follows the last chunk");
    stream.mix(chunk);
    check(!stream.channels()[0].active, "the stream ends after all 20 blocks");
}

void voice_tests() {
    NativeSoundRuntime rt;
    rt.add_sound(600, constant(4, 2, 0x90));
    rt.add_sound(601, constant(4, 2, 0x70));
    rt.add_sound(500, constant(4, 2, 0x90));
    NativeSoundListener listener;
    check(rt.start_voice(600, 601) && rt.voice_playing(), "voice starts");
    auto ch = rt.channels()[0];
    check(ch.priority == 0x132 && ch.chain == 601 && ch.volume == 100 && ch.voice, "0x150 word and chained suffix");
    check(rt.cockpit(500, 100, 0x40, 5, 0x100) == NativeSoundRuntime::kExclusive, "flag 1 is exclusive");
    check(rt.cockpit(500, 100) == 1, "other sounds skip the voice channel");
    rt.stop_all();
    check(rt.channels()[0].active && rt.voice_playing(), "FUN_10031a70(0) keeps the voice");
    std::vector<std::uint8_t> out(8);
    rt.service(listener);
    rt.mix(out);
    rt.service(listener);
    rt.mix(out);
    ch = rt.channels()[0];
    check(ch.active && ch.sound == 601 && ch.chain == -1 && rt.voice_playing(), "EOS chains the second record");
    rt.service(listener);
    rt.mix(out);
    check(out[0] == 128 - 12 && out[1] == 128 - 12, "the suffix plays with the stored volume");
    rt.service(listener);
    rt.mix(out);
    check(!rt.voice_playing() && rt.channels()[0].sound == 0, "the second EOS clears DAT_101839d0");

    // FUN_10030550 / FUN_10030580: pausing holds the voice in place; resuming sets the volume.
    {
        NativeSoundRuntime paused;
        paused.add_sound(600, constant(4, 2, 0x90));
        check(paused.start_voice(600, 0), "voice to pause");
        paused.pause_voice();
        std::vector<std::uint8_t> quiet(8);
        for (int i = 0; i < 3; ++i) { paused.service(listener); paused.mix(quiet); }
        check(quiet[0] == 128 && quiet[1] == 128 && paused.voice_playing() && paused.channels()[0].position == 0,
            "a paused voice is silent and keeps its place");
        paused.resume_voice(0x8000);
        check(paused.channels()[0].volume == 50, "the resumed voice takes the voice volume (100 * 0x8000 >> 16)");
        paused.service(listener);
        paused.mix(quiet);
        check(quiet[0] != 128, "the resumed voice plays");
    }
    {
        NativeSoundRuntime voices;
        voices.add_sound(18, constant(4, 2, 0x90));
        NativeMessageQueue pending;
        pending.set_voice(&voices);
        check(pending.push_message(6, -1, 0) && pending.push_message(6, -1, 0) && pending.queue().size() == 2,
            "two voiced messages queued");
        pending.drop_pending();
        check(pending.queue().size() == 1, "pausing keeps only the playing message");
    }

    // FUN_10030230 through the cockpit queue.
    NativeSoundRuntime voice;
    voice.add_sound(18, constant(4, 2, 0x90));
    NativeMessageQueue queue;
    queue.set_voice(&voice);
    check(queue.push_message(6, -1, 100) && queue.current() && !queue.displayed(), "voiced message replaces the text");
    queue.update(101);
    check(queue.current() != nullptr, "a voiced entry waits for the sample");
    for (int i = 0; i < 2; ++i) { voice.service(listener); voice.mix(out); }
    queue.update(102);
    check(!queue.current(), "the entry retires once DAT_101839d0 clears");
    check(!queue.push(NativeMessageRecord{0, "Hello"}, std::nullopt, 200, 80) && queue.displayed() &&
          queue.displayed()->text == "Hello.", "a soundless entry shows text and fails");
    check(!queue.push_message(28, 1, 300), "a missing voice resource rejects the entry");
    auto settings = voice.settings();
    settings.voice = 0;
    voice.set_settings(settings);
    check(queue.push_message(28, 1, 400) && queue.displayed()->text == "Light amplification engaged.",
          "zero voice volume restores the text path");
    check(queue.push_critical(0, 500) && queue.queue().back().text == "Critical hit :  weapon destroyed.",
          "FUN_10030690 prefix and component");
}

void emitter_tests() {
    NativeSoundRuntime rt;
    rt.add_sound(341, wave({0x90, 0x90, 0x90, 0x90}));
    rt.add_sound(342, constant(4, 2, 0x90));
    rt.add_sound(500, constant(4, 2, 0x90));
    NativeSoundListener listener;
    NativeRandomSequence random, reference;
    NativeSoundEmitter emitter;
    emitter.max_distance = 50000;
    emitter.enabled = true;
    emitter.sound = 341;
    rt.update_emitter(emitter, {0, 0, 1000}, listener, random);
    check(!emitter.skip && emitter.channel == -1, "the first update only clears +0x18");
    rt.update_emitter(emitter, {0, 0, 1000}, listener, random);
    auto ch = rt.channels()[8];
    check(emitter.channel == 8 && emitter.loaded && ch.active && ch.playing && ch.loop &&
          ch.handle == NativeSoundRuntime::Channel::Handle::File && ch.priority == 0x1000, "file sample on channel 8");
    check(ch.miles_volume == 25 && ch.miles_pan == 0x40 && ch.rate == kNativeSoundRates[reference.next(10)],
          "quarter volume, pan and a DAT_10183a48 rate from the shared RNG");
    check(random.next(100) == reference.next(100), "one RNG draw per update");
    rt.update_emitter(emitter, {0, 0, 60000}, listener, random);
    ch = rt.channels()[8];
    check(emitter.channel == -1 && !emitter.loaded && !ch.active &&
          ch.handle == NativeSoundRuntime::Channel::Handle::None, "FUN_10031d00 releases and zeroes the handle");
    for (int i = 0; i < 8; ++i) check(rt.cockpit(500, 100) == i, "the pool fills channels 0..7");
    check(rt.cockpit(500, 100) == NativeSoundRuntime::kBusy,
          "FUN_10030df0 scans the pool count (+0x44 = 8) and never reaches the released emitter channel");
    rt.service(listener);
    std::vector<std::uint8_t> out(16);
    rt.mix(out);
    check(!rt.channels()[8].active && rt.channels()[8].handle == NativeSoundRuntime::Channel::Handle::None,
          "the handleless channel stays free for the next emitter (FUN_10031ac0 scans 8..15)");

    NativeSoundEmitter coded;
    coded.max_distance = 50000;
    coded.enabled = true;
    coded.sound = 342;
    NativeSoundRuntime other;
    other.add_sound(342, constant(4, 2, 0x90));
    other.update_emitter(coded, {0, 0, 10}, listener, random);
    other.update_emitter(coded, {0, 0, 10}, listener, random);
    check(coded.channel == -1 && !coded.loaded, "AIL_allocate_file_sample rejects SFLX data");
}

void request_tests() {
    NativeSoundRuntime rt;
    rt.add_sound(600, constant(4, 2, 0x90));
    NativeSoundListener cockpit{{0, 0, 0}, 0, true};
    NativeSoundRequest weapon;
    weapon.kind = NativeSoundRequest::Kind::Weapon;
    weapon.sound = 600;
    weapon.player = true;
    weapon.location = 4;
    rt.request(weapon, cockpit);
    auto ch = rt.channels()[0];
    check(ch.volume == 0x32 && ch.pan == 0x2f && ch.start == 0, "FUN_1001bfc0 cockpit shot");
    NativeSoundListener external{{0, 0, 0}, 0, false};
    weapon.position = {0, 0, 1000};
    rt.request(weapon, external);
    ch = rt.channels()[1];
    check(ch.volume == 100 && ch.pan == -1 && ch.angle == 180, "external shots are positional at full volume");
    NativeSoundRequest ammo;
    ammo.kind = NativeSoundRequest::Kind::Positional;
    ammo.sound = 600;
    ammo.position = {0, 0, 1000};
    ammo.reversed = true;
    rt.request(ammo, cockpit);
    ch = rt.channels()[2];
    check(ch.angle == 0 && ch.volume == 50, "0x10016f64 reverses the offset and halves in the cockpit");
}

void rate_draw_tests() {
    // FUN_10031890 draws FUN_10031a50 before FUN_100316e0 checks for a sound system.
    NativeSoundListener cockpit{{0, 0, 0}, 0, true};
    NativeSoundListener external{{0, 0, 0}, 0, false};
    NativeSoundRequest positional;
    positional.kind = NativeSoundRequest::Kind::Positional;
    positional.sound = 0xf7;
    positional.position = {0, 0, 49999};
    check(native_sound_draws_rate(positional, cockpit), "FUN_100318d0 draws within hearing");
    positional.position = {0, 0, 50001};
    check(!native_sound_draws_rate(positional, cockpit), "FUN_10031d60 is 0 beyond 50000 units: no draw");
    positional.reversed = true;
    check(!native_sound_draws_rate(positional, cockpit), "the reversed offset has the same distance");
    NativeSoundRequest weapon;
    weapon.kind = NativeSoundRequest::Kind::Weapon;
    weapon.sound = 600;
    weapon.player = true;
    weapon.position = {0, 0, 60000};
    check(native_sound_draws_rate(weapon, cockpit), "FUN_1001bfc0 draws whatever the distance");
    check(!native_sound_draws_rate(weapon, external), "an external shot is positional");
    weapon.sound = 0;
    check(!native_sound_draws_rate(weapon, cockpit), "catalog +0x24 <= 0 plays nothing");
    NativeSoundRequest panel;
    check(!native_sound_draws_rate(panel, cockpit), "FUN_10031960 takes no draw");
    panel.draws_rate = true;
    check(native_sound_draws_rate(panel, cockpit), "FUN_10031830/FUN_10034ff0/FUN_10035010 draw");

    // The simulation takes the draw with no sound runtime attached (the original's -s).
    const auto cursor_after = [](bool slider) {
        Simulation sim;
        MechLoadout loadout;
        loadout.armor.fill(10);
        loadout.internal_structure.fill(10);
        sim.init_mech(loadout, {});
        sim.step(0.05f, {});
        sim.present_native_audio();
        if (slider) sim.native_overlays().live_changes.push_back({NativeMenuSetting::Effects, 0x8000});
        sim.present_native_audio(); // FUN_10030750's previews.
        return sim.random_cursor();
    };
    check(cursor_after(true) == (cursor_after(false) + 1) % 127, "the effects preview (FUN_10031830) draws once");
}

void music_tests() {
    const std::string text = "10 0\r\n";
    check(native_music_track(std::span(reinterpret_cast<const std::uint8_t*>(text.data()), text.size())) == 10,
          "MUS \"%d %d\" keeps the first value");
    check(native_music_track(std::span<const std::uint8_t>{}) == -1, "unparsable MUS");
    NativeCdAudio missing("/nonexistent/mech2/audio");
    check(!missing.available() && !missing.play(10), "no CD tracks: music is skipped");
    NativeCdAudio cd;
    cd.set_track_data(2, {100, -100, 200, -200});
    check(cd.valid_track(1) && cd.valid_track(2) && !cd.valid_track(3) && !cd.valid_track(0), "FUN_1002fed0 range");
    check(cd.play(2) && cd.track() == 2 && cd.playing(), "FUN_1002fc30 plays the track");
    std::vector<std::int16_t> out(6);
    cd.mix(out);
    check(out == std::vector<std::int16_t>{100, -100, 200, -200, 0, 0} && !cd.playing(), "one pass of the track");
    cd.update();
    check(cd.playing(), "FUN_10030bb0 replays the completed track");
    cd.set_volume(0x8000);
    cd.mix(out);
    check(out[0] == 50 && out[3] == -100, "auxSetVolume scales the replayed samples");
    cd.pause();
    cd.mix(out);
    check(out[0] == 0, "MCI pause");
}

void simulation_tests() {
    NativeSoundRuntime rt;
    rt.add_sound(0xb2, constant(4, 2, 0x90));
    Simulation sim;
    MechLoadout loadout;
    loadout.armor.fill(10);
    loadout.internal_structure.fill(10);
    sim.init_mech(loadout, {});
    sim.attach_sound(&rt);
    // FUN_1001e990's first pass sees +0xa0 = 2 against DAT_101810d0 = 0: MECBSYRX (0xce).
    sim.step(0.05f, {});
    check(sim.sound_requests().size() == 1 && sim.sound_requests()[0].sound == 0xce &&
          sim.sound_requests()[0].pan == 0x2f, "an operational mech reports systems online once");
    sim.report_night_vision();
    sim.step(0.05f, {});
    check(sim.sound_requests().size() == 1 && sim.sound_requests()[0].sound == 0xb2 &&
          sim.sound_requests()[0].kind == NativeSoundRequest::Kind::Cockpit, "night vision sound request");
    const auto ch = rt.channels()[0];
    check(ch.sound == 0xb2 && ch.priority == 0x32 && ch.playing, "the step plays and services the request");
    check(!sim.cockpit_messages().current(), "Light amplification has no voice resource here");
    sim.step(0.05f, {});
    check(sim.sound_requests().empty(), "requests play once");

    // FUN_10036440's display commands click (0xdc) only once the player's mover has
    // +0x14 & 0x2000, which the first power pass sets.
    Simulation displays;
    displays.init_mech(loadout, {});
    displays.attach_sound(&rt);
    const auto clicks = [&] {
        int n = 0;
        for (const auto& r : displays.sound_requests())
            n += r.sound == 0xdc && r.volume == 100 && r.pan == 0x40 && r.priority == 0x32 &&
                 r.kind == NativeSoundRequest::Kind::Cockpit;
        return n;
    };
    displays.dispatch_command(CommandId::MfdCycle);
    displays.step(0.05f, {});
    check(clicks() == 0, "no display click before the player powers up");
    for (const auto command : {CommandId::MfdCycle, CommandId::ToggleHtal, CommandId::ToggleRearView,
             CommandId::ToggleDownView, CommandId::ToggleWeaponDisplay, CommandId::ToggleDamageDisplay,
             CommandId::ToggleTargetDisplay, CommandId::ToggleHud}) {
        displays.dispatch_command(command);
        displays.step(0.05f, {});
        check(clicks() == 1, "each display command clicks once");
    }
    displays.dispatch_command(CommandId::DisplayObjectives);
    displays.step(0.05f, {});
    check(clicks() == 0, "DISPLAY_OBJECTIVES does not click");

    // FUN_1001b1a0 and FUN_10040ff0 in power state 2: the weapon selection steps with MECWPTG1
    // at half volume, TOGGLE_GROUP_FIRE queues "Group fire engaged" (FUN_10030660(7, 1)).
    MechLoadout armed = loadout;
    armed.weapons.push_back({23, 5, 0, 1});
    armed.weapons.push_back({23, 4, 0, 1});
    Simulation weapons;
    MechPhysics twisting;
    twisting.torso_twist_limit_deg = 60.0;
    weapons.init_mech(armed, twisting);
    weapons.attach_sound(&rt);
    weapons.step(0.05f, {});
    const auto count = [&](std::int32_t sound) {
        int n = 0;
        for (const auto& r : weapons.sound_requests()) n += r.sound == sound;
        return n;
    };
    AnalogControlState cycle;
    cycle.weapon_cycle = true;
    weapons.step(0.05f, cycle);
    check(count(0xfd) == 1 && weapons.sound_requests().back().volume == 0x32, "the weapon cycle plays MECWPTG1 at 50");
    weapons.step(0.05f, {});
    check(count(0xfd) == 0, "MECWPTG1 only on the cycle");
    rt.add_sound(19, constant(4, 2, 0x90));
    rt.add_sound(80, constant(4, 2, 0x90));
    AnalogControlState toggle;
    toggle.toggle_group_fire = true;
    weapons.step(0.05f, toggle);
    const auto* said = weapons.cockpit_messages().current();
    check(said && said->first_sound == 19 && said->second_sound == 80 && said->text == "Group fire engaged.",
          "TOGGLE_GROUP_FIRE says group fire engaged");

    // 0x1001b0f4: while the torso target leads the twist by more than 2 degrees the cockpit
    // requests TORSLOOP (0x13c) at the player.
    AnalogControlState twist;
    twist.torso_pan_deg = 30.0f;
    weapons.step(0.05f, twist);
    check(count(0x13c) == 1 && weapons.sound_requests().back().kind == NativeSoundRequest::Kind::Positional,
          "a turning torso requests TORSLOOP");
    for (int i = 0; i < 200; ++i) weapons.step(0.05f, twist);
    check(count(0x13c) == 0, "no TORSLOOP once the twist reaches its target");
}

void corpus_tests(const char* path) {
    const auto project = Project::load(path);
    NativeSoundRuntime rt;
    rt.load(project);
    check(rt.sound_id("mecmgun4") == 1 && rt.sound_id("JETTAXI") == 344 && rt.sound_id("nothing") == -1,
          "TABL:11 names");
    // FUN_10008dc0 / FUN_10008ec0: the trainer's keating\*.sfl lines, read by name.
    rt.load_loose_voices(std::filesystem::path(path).parent_path());
    const auto trainer = rt.loose_voice("trn1_02S");
    check(trainer >= NativeSoundRuntime::kLooseVoiceBase && rt.has_sound(trainer) && rt.loose_voice("gene001S") == 0 &&
          rt.loose_voice("trn1_02S") != trainer, "keating voices load per read, by name");
    for (const auto& entry : project.entries()) {
        if (entry.category != "SNDS" || entry.id != 1) continue;
        const auto decoded = decode_native_sflx(project.data(entry));
        check(decoded.blocks == 99 && decoded.pcm.size() == 99 * 128, "MECMGUN4 block count");
    }
    for (const auto& entry : project.entries()) {
        if (entry.category == "BWD" && entry.filename == "AMY_SCN1.BWD") {
            const auto mus = native_mission_music(project, entry);
            check(mus == 2 && native_music_track(project, mus) == 10, "AMY_SCN1 MUSI -> MUS:2 -> track 10");
        }
    }
    rt.set_clock(0, 0);
    check(rt.cockpit(0xb2, 100) == 0, "a stock SFLX resource plays");
}
} // namespace

int main(int argc, char** argv) {
    try {
        decoder_tests();
        math_tests();
        allocation_tests();
        mixing_tests();
        voice_tests();
        emitter_tests();
        request_tests();
        rate_draw_tests();
        music_tests();
        simulation_tests();
        if (argc > 1) corpus_tests(argv[1]);
        std::cout << "native sound tests passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "native sound test failed: " << e.what() << '\n';
        return 1;
    }
}
