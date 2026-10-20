#include "mech2/native_sound.hpp"
#include <algorithm>
#include <iostream>
#include <stdexcept>
using namespace mech2;
namespace {
void check(bool yes,const char* text){if(!yes)throw std::runtime_error(text);}
std::vector<std::uint8_t> raw(std::initializer_list<std::uint8_t> samples){
    std::vector<std::uint8_t> data{'S','F','L','X',0,0,0,0,1,0,0,0,4,0,5};
    data.insert(data.end(),samples);return data;
}
void playback(){
    NativeSoundRuntime sound;
    const auto data=raw({160,180,200,220});
    const auto pcm=decode_native_sflx(data).pcm;
    check(pcm==std::vector<std::uint8_t>({160,180,200,220}),"raw SFLX decoding");
    sound.add_sound(500,data);sound.add_sound(501,data);
    sound.set_clock(100,1);
    const auto slot=sound.play(10,0,500,100,kNativeSoundMaster,0x40,0x32);
    check(slot>=0,"sample allocated");
    std::array<std::uint8_t,8> output{};
    sound.service({});sound.mix(output);
    check(std::all_of(output.begin(),output.end(),[](auto x){return x==128;}),"delayed sample remains silent");
    sound.set_clock(110,1);sound.service({});sound.mix(output);
    check(std::any_of(output.begin(),output.end(),[](auto x){return x>128;}),"due sample produces stereo PCM");
    sound.stop_all(true);
    check(sound.start_voice(500,501),"two-part voice starts");
    for(int i=0;i<12;++i){sound.service({});sound.mix(output);}
    check(!sound.voice_playing(),"voice completion releases the queue");
    auto settings=sound.settings();settings.enabled=false;sound.set_settings(settings);
    check(sound.cockpit(500,100)==NativeSoundRuntime::kNoSystem,"disabled audio has native failure");
    check(native_sound_attenuation(0)==100 && native_sound_attenuation(50001)==0,"distance attenuation bounds");
    check(native_weapon_sound_pan(2)==0x4f && native_weapon_sound_pan(4)==0x2f,"weapon location pan");
}
void cd(){
    NativeCdAudio cd;
    cd.set_track_data(2,{1000,-1000,2000,-2000});
    check(cd.play(2),"injected CD track plays");
    std::array<std::int16_t,4> out{};cd.mix(out);
    check(out[0]>0 && out[1]<0,"CD stereo data mixed");
    cd.update();check(cd.playing(),"finished CD track restarts");
    cd.pause();check(!cd.playing(),"CD pause");cd.resume();check(cd.playing(),"CD resume");
}
}
int main(){try{playback();cd();std::cout<<"native sound tests passed\n";}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
