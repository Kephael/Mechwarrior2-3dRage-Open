#include "mech2/assets.hpp"
#include "mech2/audio.hpp"

#include <cassert>
#include <iostream>
#include <vector>

namespace {

void test_synthetic_sflx() {
    // SFLX header: 'SFLX', length - 4, one block of 4 samples, then a raw (type 5) block.
    std::vector<std::uint8_t> data = {
        'S', 'F', 'L', 'X',
        15, 0, 0, 0,
        1, 0, 0, 0,
        4, 0,
        5, 128, 130, 126, 128 // FUN_100321b0 coding 5: 4 PCM samples
    };

    const auto sample = mech2::decode_sflx(data, "test");
    assert(sample.sample_rate == 11025);
    assert(sample.channels == 1);
    assert(sample.bits_per_sample == 8);
    assert(sample.pcm_data.size() == 4);
    assert(sample.pcm_data[0] == 128);
    assert(sample.pcm_data[1] == 130);

    const auto wav = mech2::sound_to_wav(sample);
    assert(wav.size() == 44 + 4);
    assert(wav[0] == 'R' && wav[1] == 'I' && wav[2] == 'F' && wav[3] == 'F');
    assert(wav[8] == 'W' && wav[9] == 'A' && wav[10] == 'V' && wav[11] == 'E');
}

void test_synthetic_tabl_audio() {
    // 12-byte header: 'TABL', flags=0, count=2
    std::vector<std::uint8_t> data = {
        'T', 'A', 'B', 'L',
        0, 0, 0, 0,
        2, 0, 0, 0
    };
    // Entry 1: name "TRACK0" negated, id 1
    // 'T'=0x54 -> (-0x54)&0xff = 0xac
    // 'R'=0x52 -> (-0x52)&0xff = 0xae
    // 'A'=0x41 -> (-0x41)&0xff = 0xbf
    // 'C'=0x43 -> (-0x43)&0xff = 0xbd
    // 'K'=0x4b -> (-0x4b)&0xff = 0xb5
    // '0'=0x30 -> (-0x30)&0xff = 0xd0
    const std::uint8_t e1[12] = {0xac, 0xae, 0xbf, 0xbd, 0xb5, 0xd0, 0, 0, 0, 0, 1, 0};
    const std::uint8_t e2[12] = {0xac, 0xae, 0xbf, 0xbd, 0xb5, 0xcf, 0, 0, 0, 0, 2, 0}; // TRACK1
    data.insert(data.end(), std::begin(e1), std::end(e1));
    data.insert(data.end(), std::begin(e2), std::end(e2));

    const auto dict = mech2::decode_tabl_audio_dictionary(data);
    assert(dict.size() == 2);
    assert(dict.at("TRACK0") == 1);
    assert(dict.at("TRACK1") == 2);
}

void test_synthetic_mus() {
    const std::string text = "5 1\r\n";
    const std::vector<std::uint8_t> data(text.begin(), text.end());
    const auto mus = mech2::decode_mus(data, "COMBAT");
    assert(mus.name == "COMBAT");
    assert(mus.track_number == 5);
    assert(mus.loop == true);
}

void test_sound_mixer() {
    mech2::SoundManager mixer(4);

    mech2::SoundSample s1;
    s1.sample_rate = 11025;
    s1.channels = 1;
    s1.bits_per_sample = 8;
    s1.pcm_data = {128, 140, 128, 116}; // sine-like wave

    mixer.register_sound(10, s1);
    const int ch = mixer.play(10, 1.0f);
    assert(ch == 0);

    std::vector<std::uint8_t> buffer(4, 128);
    mixer.mix_audio(buffer);
    assert(buffer[0] == 128);
    assert(buffer[1] == 140);
    assert(buffer[2] == 128);
    assert(buffer[3] == 116);
}

void test_corpus_audio(const std::string& prj_path) {
    const auto prj = mech2::Project::load(prj_path);

    const mech2::Entry* snd_table_entry = nullptr;
    const mech2::Entry* mus_table_entry = nullptr;
    for (const auto& e : prj.entries()) {
        if (e.category == "TABL" && e.id == 11) snd_table_entry = &e;
        if (e.category == "TABL" && e.id == 12) mus_table_entry = &e;
    }

    assert(snd_table_entry != nullptr && "TABL:11 (SNDTABLE.TBL) must exist");
    const auto sndt_dict = mech2::decode_tabl_audio_dictionary(prj.data(*snd_table_entry));
    assert(sndt_dict.size() == 411 && "SNDTABLE must have 411 sound effects");
    assert(sndt_dict.count("MECMGUN4") > 0);
    assert(sndt_dict.count("ALLPOINT") > 0);

    assert(mus_table_entry != nullptr && "TABL:12 (MUSTABLE.TBL) must exist");
    const auto must_dict = mech2::decode_tabl_audio_dictionary(prj.data(*mus_table_entry));
    assert(must_dict.size() == 26 && "MUSTABLE must have 26 music tracks");
    assert(must_dict.at("TRACK0") == 1);

    // Test all 411 SNDS resources
    std::size_t snds_count = 0;
    for (const auto& entry : prj.entries()) {
        if (entry.category == "SNDS") {
            const auto data = prj.data(entry);
            const auto sample = mech2::decode_sflx(data, entry.name);
            assert(sample.sample_rate >= 11025 && sample.sample_rate <= 44100);
            assert(sample.channels >= 1 && sample.channels <= 2);
            assert(!sample.pcm_data.empty());
            ++snds_count;
        }
    }
    std::cout << "Verified " << snds_count << " SNDS audio samples from project archive.\n";
    assert(snds_count == 411 && "Corpus must contain 411 SNDS entries");

    // Test all 26 MUS resources
    std::size_t mus_count = 0;
    for (const auto& entry : prj.entries()) {
        if (entry.category == "MUS") {
            const auto data = prj.data(entry);
            const auto mus = mech2::decode_mus(data, entry.name);
            (void)mus;
            ++mus_count;
        }
    }
    std::cout << "Verified " << mus_count << " MUS music track descriptors from project archive.\n";
    assert(mus_count == 26 && "Corpus must contain 26 MUS entries");
}

} // namespace

int main(int argc, char* argv[]) {
    try {
        test_synthetic_sflx();
        test_synthetic_tabl_audio();
        test_synthetic_mus();
        test_sound_mixer();

        if (argc > 1) {
            test_corpus_audio(argv[1]);
        }
        std::cout << "All audio tests passed successfully.\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Audio test failed: " << e.what() << '\n';
        return 1;
    }
}
