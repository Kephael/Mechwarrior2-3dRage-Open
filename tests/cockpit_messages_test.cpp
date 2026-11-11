#include "mech2/cockpit_messages.hpp"

#include <array>
#include <bit>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <vector>

namespace {
using namespace mech2;
void check(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

void queue_tests() {
    NativeMessageQueue queue;
    check(!queue.push_message(6,0,100), "zero channel suppresses the cockpit message");
    check(queue.push_message(6,-1,100), "standalone chain-fire message starts");
    check(queue.current()->text=="Chain fire.", "native message punctuation");
    check(queue.push_radio(10,1,100), "lancemate report is queued");
    check(queue.queue().back().text=="Point 2 reports task complete. Rejoining formation.",
          "radio prefix and report text");
    queue.update(101);
    check(queue.history().size()==2 && queue.current()->first_sound==264,
          "native text-only queue retires before its deadline");
    queue.update(102);
    check(!queue.current() && queue.displayed(), "queue retirement keeps the separate HUD text");
    queue.update(101+kNativeMessageTicks-1);
    check(queue.displayed(), "HUD text remains until its own deadline");
    queue.update(101+kNativeMessageTicks);
    check(!queue.displayed(), "HUD text expires at its own deadline");

    NativeMessageQueue late;
    check(late.push_message(7,-1,0), "group-fire message starts");
    late.update(kNativeMessageTicks);
    check(late.current() && !late.displayed(), "native JGE retains an overdue queue record");

    NativeMessageQueue priorities;
    check(priorities.push(NativeMessageRecord{0,"Current"},std::nullopt,0), "active record starts");
    check(priorities.push(NativeMessageRecord{223,"Low"},std::nullopt,0), "low priority queues");
    check(priorities.push(NativeMessageRecord{197,"High"},std::nullopt,0), "high priority queues");
    check(priorities.queue()[1].text=="High." && priorities.queue()[2].text=="Low.",
          "priority reorders pending records without interrupting the active one");
    check(priorities.push(NativeMessageRecord{0,"Objective"},std::nullopt,0,80), "native objective report queues");
    check(priorities.queue()[2].priority==80 && priorities.queue()[2].text=="Objective.",
          "FUN_100306b0 uses explicit priority 0x50");

    NativeMessageQueue duplicates;
    check(duplicates.push(NativeMessageRecord{0,"Current"},std::nullopt,0), "duplicate fixture starts");
    check(duplicates.push_message(0,-1,0), "one heat warning queues");
    for (int i=0;i<6;++i)
        check(!duplicates.push_message(0,-1,0), "native duplicate warning rejection");
    check(duplicates.queue().size()==2, "duplicates do not join the pending chain");
    check(!duplicates.push_message(7,-1,0), "rejected duplicates consume original logical pool slots");
    duplicates.update(1); // Frees only the active record, not the orphan slots.
    check(duplicates.push_message(7,-1,1), "retirement returns one pool slot");

    // FUN_10030230 with the voice system on (0x10030257): a sound plays and nothing is shown;
    // a record with no sound fails (0x10030275) and is not shown either.
    struct Voice : NativeVoicePort {
        bool enabled{true};
        int started{};
        bool voice_enabled() const override { return enabled; }
        bool start_voice(std::int32_t, std::int32_t) override { ++started; return true; }
        bool voice_playing() const override { return started > 0; }
    } voice;
    NativeMessageQueue voiced;
    voiced.set_voice(&voice);
    check(!voiced.push(NativeMessageRecord{0,"Drop Site: Omega successful"},std::nullopt,0,80) || !voiced.current(),
          "a soundless record does not start while voices are on");
    check(voiced.history().empty() && !voiced.displayed() && voice.started==0, "and puts no text on the HUD");
    check(voiced.push(NativeMessageRecord{197,"Spoken"},std::nullopt,0) && voice.started==1 && voiced.current(),
          "a record with a sound starts its voice");
    check(voiced.history().empty() && !voiced.displayed(), "which shows no text either");
    voice.enabled=false;
    NativeMessageQueue silent;
    silent.set_voice(&voice);
    check(silent.push(NativeMessageRecord{0,"Drop Site: Omega successful"},std::nullopt,0,80) &&
          silent.history().size()==1 && silent.displayed() && silent.displayed()->expires==0x712,
          "with voices off the text shows for 0x712 ticks");

    NativeMessageQueue text;
    const std::string long_text(80,'x');
    check(text.push(NativeMessageRecord{0,long_text},std::nullopt,0), "long text starts");
    check(text.current()->text.size()==51, "message text is bounded to 0x33 characters");
    check(native_sound_priority(64).priority==80 && native_sound_priority(64).max_duplicates==-1,
          "later sound priority rows override earlier rows");
}

// Read caller-owned DLL data independently; no game bytes are embedded here.
class DllBytes {
public:
    explicit DllBytes(const char* path) {
        std::ifstream input(path,std::ios::binary);
        if (!input) throw std::runtime_error("Cannot read supplied DLL");
        bytes_={std::istreambuf_iterator<char>(input),std::istreambuf_iterator<char>()};
        pe_=u32(0x3c);
        check(u32(pe_)==0x4550,"PE signature");
        base_=u32(pe_+24+28);
    }
    std::uint32_t u32(std::size_t at) const {
        std::uint32_t value=0;
        for (int i=0;i<4;++i) value|=std::uint32_t(bytes_.at(at+i))<<(8*i);
        return value;
    }
    std::int16_t short_at(std::uint32_t va) const {
        const auto at=offset(va);
        return std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(bytes_.at(at)|(std::uint16_t(bytes_.at(at+1))<<8)));
    }
    std::size_t offset(std::uint32_t va) const {
        const auto rva=va-base_;
        const auto section=pe_+24+(bytes_.at(pe_+20)|(std::uint16_t(bytes_.at(pe_+21))<<8));
        const auto count=bytes_.at(pe_+6)|(std::uint16_t(bytes_.at(pe_+7))<<8);
        for (int i=0;i<count;++i) {
            const auto at=section+i*40;
            const auto start=u32(at+12), size=u32(at+16);
            if (rva>=start && rva-start<size) return u32(at+20)+rva-start;
        }
        throw std::runtime_error("DLL VA has no file mapping");
    }
    void records(std::uint32_t va, const auto& table) const {
        for (const auto& row:table) {
            check(std::bit_cast<std::int32_t>(u32(offset(va)))==row.sound,"original message sound ID");
            const auto pointer=u32(offset(va+4));
            std::string original;
            if (pointer)
                for (auto at=offset(pointer);bytes_.at(at)!=0;++at) original+=static_cast<char>(bytes_.at(at));
            check(original==row.text,"original message text");
            check(u32(offset(va+8))==0,"stock message third field is zero");
            va+=12;
        }
    }
private:
    std::vector<std::uint8_t> bytes_;
    std::size_t pe_{};
    std::uint32_t base_{};
};

void original_records(const char* path) {
    DllBytes dll(path);
    dll.records(0x10183450,native_cockpit_messages());
    dll.records(0x101830c8,native_message_channels());
    dll.records(0x10182f68,native_radio_messages());
    dll.records(0x10182e50,native_radio_speakers());
    std::array<NativeSoundPriority,1200> expected{};
    for (int i=0;i<140;++i) {
        const auto row=0x101829b8u+static_cast<unsigned>(i)*8;
        const auto id=dll.short_at(row);
        if (id>0 && id<1200) expected[id]={dll.short_at(row+2),dll.short_at(row+4)};
    }
    for (int id=0;id<1200;++id) {
        const auto actual=native_sound_priority(id);
        check(actual.priority==expected[id].priority && actual.max_duplicates==expected[id].max_duplicates,
              "all original sound-priority rows and overrides");
    }
}
}
int main(int argc,char** argv) {
    try {
        queue_tests();
        if (argc>1) original_records(argv[1]);
        std::cout<<"Native cockpit/radio queue tests passed\n";
    } catch (const std::exception& e) {
        std::cerr<<e.what()<<'\n';return 1;
    }
}
