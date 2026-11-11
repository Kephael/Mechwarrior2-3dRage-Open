#include "mech2/cockpit_messages.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <utility>

namespace mech2 {
namespace {

// DAT_101829b8 {sound, priority, max duplicates, rate}, in table order; every rate is -1.
constexpr std::int16_t kPriorityRows[][3] = {
    {15, 80, 1}, {14, 80, 1}, {64, 80, 1}, {327, 10, 1}, {136, 80, -1}, {118, 80, -1}, {120, 80, -1},
    {121, 80, -1}, {131, 80, -1}, {135, 80, -1}, {64, 80, -1}, {75, 80, -1}, {16, 80, -1}, {62, 80, -1},
    {68, 80, -1}, {12, 80, -1}, {258, 80, -1}, {189, 80, -1}, {226, -1, -1}, {197, 100, 1}, {181, -1, 1},
    {110, 100, -1}, {112, 80, -1}, {231, 80, -1}, {236, 80, -1}, {208, 100, -1}, {254, 80, -1},
    {233, 80, -1}, {240, 80, -1}, {200, 80, -1}, {249, 80, -1}, {252, 80, -1}, {255, 80, -1}, {223, 0, -1},
    {316, 0, 1}, {209, 80, 2}, {210, 80, 2}, {211, 80, 2}, {246, 80, 2}, {235, 80, 2}, {188, 80, 2},
    {298, 80, 2}, {299, 80, 2}, {227, 100, 4}, {269, 80, -1}, {267, 80, -1}, {268, 80, -1}, {177, 80, -1},
    {175, 80, -1}, {176, 80, -1}, {101, 80, -1}, {97, 80, -1}, {96, 80, -1}, {98, 80, -1}, {99, 80, -1},
    {100, 80, -1}, {186, 80, -1}, {183, 80, -1}, {184, 80, -1}, {185, 80, -1}, {182, 80, -1}, {290, 80, -1},
    {289, 80, -1}, {288, 80, -1}, {326, 80, -1}, {323, 80, -1}, {324, 80, -1}, {322, 80, -1}, {315, 80, -1},
    {313, 80, -1}, {314, 80, -1}, {312, 80, -1}, {117, 80, -1}, {115, 80, -1}, {116, 80, -1}, {114, 80, -1},
    {287, 80, -1}, {283, 80, -1}, {284, 80, -1}, {285, 80, -1}, {286, 80, -1}, {311, 80, -1}, {308, 80, -1},
    {309, 80, -1}, {310, 80, -1}, {307, 80, -1}, {91, 80, -1}, {93, 80, -1}, {95, 80, -1}, {90, 80, -1},
    {92, 80, -1}, {338, 80, -1}, {336, 80, -1}, {337, 80, -1}, {263, 80, -1}, {261, 80, -1}, {262, 80, -1},
    {276, 80, -1}, {275, 80, -1}, {280, 80, -1}, {279, 80, -1}, {174, 80, -1}, {171, 80, -1}, {334, 80, -1},
    {331, 80, -1}, {332, 80, -1}, {333, 80, -1}, {330, 80, -1}, {297, 80, -1}, {292, 80, -1}, {293, 80, -1},
    {294, 80, -1}, {295, 80, -1}, {296, 80, -1}, {170, 80, -1}, {165, 80, -1}, {166, 80, -1}, {168, 80, -1},
    {169, 80, -1}, {89, 80, -1}, {88, 80, -1}, {109, 80, -1}, {102, 80, -1}, {103, 80, -1}, {104, 80, -1},
    {105, 80, -1}, {106, 80, -1}, {108, 80, -1}, {107, 80, -1}, {9, 80, -1}, {3, 80, -1}, {4, 80, -1},
    {5, 80, -1}, {274, 80, -1}, {271, 80, -1}, {270, 80, -1}, {272, 80, -1}, {273, 80, -1}, {320, 80, -1},
    {321, 80, -1},
};

// FUN_10066e40 strncat into the 0x33-byte text buffer.
void append(std::string& text, std::string_view part) {
    const auto room = text.size() < 0x33 ? 0x33 - text.size() : 0;
    text.append(part.substr(0, std::min(room, part.size())));
}

} // namespace

const std::array<NativeMessageRecord, 34>& native_cockpit_messages() noexcept {
    static constexpr std::array<NativeMessageRecord, 34> table{{
        {64, "Heat level critical"}, {75, "Thermal threshold has been exceeded. Shutdown sequence initiated"},
        {78, "Shutdown sequence overridden"}, {15, "Shutdown sequence initiated"},
        {16, "Self-destruct sequence initiated"}, {17, "Target is currently engaged"}, {18, "Chain fire"},
        {19, "Group fire"}, {48, "Internal ammo explosion detected"}, {58, "NARC missle probe"},
        {59, "Anti-missle suite"}, {54, "Critical hit : "}, {12, "Ejecting"}, {14, "Shutting down"},
        {122, "Enemy target of opportunity identified"}, {123, "Friendly target identified"},
        {128, "Neutral target identified"}, {66, "External camera engaged"}, {67, "Satellite link established"},
        {68, "Inspection successful"}, {69, "Target is beyond inspection radius"}, {70, "Enemy mech destroyed"},
        {71, "Enemy vehicle destroyed"}, {72, "Enemy aircraft destroyed"}, {73, "Enemy target destroyed"},
        {73, "Enemy target destroyed"}, {74, "Enemy power-up detected"}, {76, "Image enhancement"},
        {77, "Light amplification"}, {65, "Autopilot"}, {60, "ECM suite"}, {61, "MASC"},
        {63, "Atmosphere hostile : ejection aborted"}, {62, "Alotted mission time has been exceeded"},
    }};
    return table;
}

const std::array<NativeMessageRecord, 3>& native_message_channels() noexcept {
    static constexpr std::array<NativeMessageRecord, 3> table{{{84, "disengaged"}, {80, "engaged"}, {84, "disengaged"}}};
    return table;
}

const std::array<NativeMessageRecord, 11>& native_radio_messages() noexcept {
    static constexpr std::array<NativeMessageRecord, 11> table{{
        {0, "cannot do this"}, {10, "attacking your target"}, {180, "joining formation"},
        {266, "patrolling your target"}, {113, "running awayyyyyy"}, {34, "reports target destroyed"},
        {35, "destroyed"}, {54, "critical hit"}, {12, "ejecting"}, {13, "reports system shutdown"},
        {42, "reports task complete. Rejoining formation"},
    }};
    return table;
}

const std::array<NativeMessageRecord, 3>& native_radio_speakers() noexcept {
    static constexpr std::array<NativeMessageRecord, 3> table{{{2, "All points"}, {264, "Point 2"}, {265, "Point 3"}}};
    return table;
}

NativeSoundPriority native_sound_priority(std::int32_t sound) noexcept {
    NativeSoundPriority result;
    if (sound <= 0 || sound >= 0x4b0) return result;
    for (const auto& row : kPriorityRows)
        if (row[0] == sound) result = {row[1], row[2], -1, true};
    return result;
}

const NativeMessageRecord& native_critical_prefix() noexcept {
    static constexpr NativeMessageRecord record{54, "Critical hit : "};
    return record;
}

const std::array<NativeMessageRecord, 39>& native_critical_messages() noexcept {
    static constexpr std::array<NativeMessageRecord, 39> table{{
        {20, "weapon destroyed"}, {48, "internal ammo explosion detected"}, {58, "NARC missle probe"},
        {59, "anti-missle suite"}, {21, "jump-jet exhaust port"}, {22, "heat-sink"}, {23, "life-support"},
        {24, "engine"}, {25, "gyro"}, {26, "sensors"}, {27, "leg"}, {28, "hip"}, {29, "arm"}, {30, "torso"},
        {31, "left leg"}, {32, "right leg"}, {33, "left arm"}, {36, "right arm"}, {37, "left torso"},
        {38, "right torso"}, {39, "center torso"}, {40, "head"}, {41, "LRM"}, {43, "SRM"},
        {44, "streak SRM"}, {45, "machine gun"}, {46, "gauss rifle"}, {47, "LBX auto cannon"},
        {49, "Ultra auto cannon"}, {50, "particle cannon"}, {51, "ER large laser"},
        {52, "ER medium laser"}, {53, "ER small laser"}, {55, "large pulse laser"},
        {56, "medium pulse laser"}, {57, "small pulse laser"}, {65, "autopilot"}, {60, "ECM suite"},
        {61, "MASC"},
    }};
    return table;
}

bool NativeMessageQueue::push(std::optional<NativeMessageRecord> first, std::optional<NativeMessageRecord> second,
                              std::int64_t now, std::int32_t priority) {
    if (!first) {
        if (!second) return false;
        first = second;
        second.reset();
    }
    if (first->sound < 0) first->sound = 0;
    if (first->sound == 0 && first->text.empty()) first = second; // `second` is kept as well.
    if (!first) return false;
    if (second) {
        if (second->sound < 0) second->sound = 0;
        if (second->sound == 0) second.reset(); // Kept only with a nonzero sound.
    }
    if (occupied_ >= 8) return false; // No free slot in 0x10071890.
    ++occupied_; // Native duplicate rejection below does not free this slot.
    NativeMessage message;
    message.first_sound = first->sound;
    message.second_sound = second ? second->sound : 0;
    append(message.text, first->text);
    if (second && !second->text.empty()) {
        append(message.text, " ");
        append(message.text, second->text);
    }
    if (!message.text.empty()) append(message.text, ".");
    message.priority = priority == -1 && message.first_sound != 0
        ? native_sound_priority(message.first_sound).priority : priority;
    if (queue_.empty()) {
        if (!start(message, now)) { --occupied_; return false; }
        queue_.push_back(std::move(message));
        return true;
    }
    int duplicates = 0;
    for (std::size_t i = 1; i < queue_.size(); ++i) {
        const auto& queued = queue_[i];
        if (queued.first_sound != 0 && queued.first_sound == message.first_sound &&
            (queued.second_sound == 0 || message.second_sound == queued.second_sound)) {
            const auto limit = native_sound_priority(message.first_sound).max_duplicates;
            if (limit == -1 || limit <= ++duplicates) return false;
        }
        if (queued.priority < message.priority) {
            queue_.insert(queue_.begin() + static_cast<std::ptrdiff_t>(i), std::move(message));
            return true;
        }
    }
    queue_.push_back(std::move(message));
    return true;
}

bool NativeMessageQueue::push_message(std::int32_t message, std::int32_t channel, std::int64_t now) {
    const auto& messages = native_cockpit_messages();
    if (message < 0 || static_cast<std::size_t>(message) >= messages.size() || channel == 0) return false;
    std::optional<NativeMessageRecord> suffix;
    if (channel > 0 && static_cast<std::size_t>(channel) < native_message_channels().size())
        suffix = native_message_channels()[static_cast<std::size_t>(channel)];
    const bool queued = push(messages[static_cast<std::size_t>(message)], suffix, now);
    if (static const bool trace = std::getenv("MW2_MESSAGE_TRACE") != nullptr; trace) // FUN_10030660 calls.
        std::fprintf(stderr, "message tick=%lld id=0x%x channel=%d sound=0x%x queued=%d\n", static_cast<long long>(now),
            message, channel, messages[static_cast<std::size_t>(message)].sound, queued ? 1 : 0);
    return queued;
}

bool NativeMessageQueue::push_radio(std::int32_t radio, std::int32_t speaker, std::int64_t now) {
    const auto& radios = native_radio_messages();
    if (radio < 0 || static_cast<std::size_t>(radio) >= radios.size()) return false;
    std::optional<NativeMessageRecord> who;
    // The table holds three speakers; higher slots read past it in the original.
    if (speaker >= 0 && static_cast<std::size_t>(speaker) < native_radio_speakers().size())
        who = native_radio_speakers()[static_cast<std::size_t>(speaker)];
    return push(who, radios[static_cast<std::size_t>(radio)], now);
}

bool NativeMessageQueue::push_critical(std::int32_t component, std::int64_t now) {
    const auto& table = native_critical_messages();
    if (component < 0 || static_cast<std::size_t>(component) >= table.size()) return false;
    return push(native_critical_prefix(), table[static_cast<std::size_t>(component)], now);
}

void NativeMessageQueue::show(const NativeMessage& message, std::int64_t now) {
    displayed_ = message;
    displayed_->expires = now + kNativeMessageTicks;
    history_.push_back(message.text);
}

bool NativeMessageQueue::start(NativeMessage& message, std::int64_t now) {
    if (voice_ && voice_->voice_enabled()) {
        // 0x10030257: +0x14 cleared; a lone second sound is promoted. A record with no sound
        // and no voice data fails at 0x10030275 (-> 0x100302c4) before anything is shown: with
        // the voice system on, no message puts text on the HUD (the FUN_10002c00 call at
        // 0x10030372 needs a zero sound, which cannot reach it).
        message.expires = 0;
        auto first = message.first_sound, second = message.second_sound;
        if (first == 0 && second != 0) std::swap(first, second);
        if (first == 0) return false;
        return voice_->start_voice(first, second);
    }
    // FUN_10030230 without the voice system: FUN_10002c00 shows the text for 0x712 ticks.
    if (message.text.empty()) return false;
    message.expires = now + kNativeMessageTicks;
    show(message, now);
    return true;
}

void NativeMessageQueue::update(std::int64_t now) {
    if (displayed_ && now >= displayed_->expires) displayed_.reset();
    // Confirmed at 0x100301da..0x100301e9: JGE skips retirement, not JL.
    if (queue_.empty()) return;
    const auto expires = queue_.front().expires;
    if (expires == 0 ? voice_ && voice_->voice_playing() : now >= expires) return;
    queue_.erase(queue_.begin());
    --occupied_;
    while (!queue_.empty() && !start(queue_.front(), now)) {
        queue_.erase(queue_.begin());
        --occupied_;
    }
}

} // namespace mech2
