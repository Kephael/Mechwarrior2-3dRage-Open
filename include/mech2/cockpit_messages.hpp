#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mech2 {

// Cockpit message and lance radio queue: FUN_10030660 (message, channel),
// FUN_10030600 (radio, speaker), FUN_1002ff40 queueing and FUN_10030230 start.
// Records are {sound, text}; the queue holds eight entries (0x10071890) ordered by
// the per-sound priority FUN_1002f5f0 copies from DAT_101829b8.
struct NativeMessageRecord {
    std::int32_t sound{};
    std::string_view text;
};

// DAT_10183450: 34 cockpit messages, e.g. 6 "Chain fire", 7 "Group fire",
// 0x14 "Target is beyond inspection radius", 0x15 "Enemy mech destroyed".
[[nodiscard]] const std::array<NativeMessageRecord, 34>& native_cockpit_messages() noexcept;
// DAT_101830c8: channel suffixes 0 "disengaged", 1 "engaged", 2 "disengaged".
[[nodiscard]] const std::array<NativeMessageRecord, 3>& native_message_channels() noexcept;
// DAT_10182f68: 11 lance radio reports, e.g. 6 "destroyed", 10 "reports task complete...".
[[nodiscard]] const std::array<NativeMessageRecord, 11>& native_radio_messages() noexcept;
// DAT_10182e50: speakers by formation slot: "All points", "Point 2", "Point 3".
[[nodiscard]] const std::array<NativeMessageRecord, 3>& native_radio_speakers() noexcept;

struct NativeSoundPriority {
    std::int16_t priority{-1};       // DAT_1008e050 +0
    std::int16_t max_duplicates{-1}; // +2; -1 rejects any queued duplicate.
};
// FUN_1002f5f0: DAT_101829b8 rows (later rows win); unlisted sounds are -1/-1.
[[nodiscard]] NativeSoundPriority native_sound_priority(std::int32_t sound) noexcept;

struct NativeMessage {
    std::int32_t first_sound{};   // +0x04
    std::int32_t second_sound{};  // +0x08
    std::int32_t priority{-1};    // +0x18
    std::string text;             // +0x1c, at most 51 characters
    std::int64_t expires{};       // +0x14 when shown without voice
};

class NativeMessageQueue {
public:
    // FUN_1002ff40 with priority -1. `first` may be absent (FUN_10030660 channel -1 or
    // FUN_10030600 speaker -1). Returns false when the message was rejected.
    bool push(std::optional<NativeMessageRecord> first, std::optional<NativeMessageRecord> second,
              std::int64_t now, std::int32_t priority = -1);
    bool push_message(std::int32_t message, std::int32_t channel, std::int64_t now); // FUN_10030660
    bool push_radio(std::int32_t radio, std::int32_t speaker, std::int64_t now);     // FUN_10030600
    // FUN_100301c0 has an inverted text-only timer comparison: it retires a
    // queue entry BEFORE its deadline, and retains one at/after it. The HUD
    // text installed by FUN_10002c00 has a separate 0x712-tick lifetime.
    void update(std::int64_t now);
    [[nodiscard]] const NativeMessage* current() const noexcept {
        return queue_.empty() ? nullptr : &queue_.front();
    }
    [[nodiscard]] const std::vector<NativeMessage>& queue() const noexcept { return queue_; }
    [[nodiscard]] const NativeMessage* displayed() const noexcept {
        return displayed_ ? &*displayed_ : nullptr;
    }
    // Every message that reached the display, oldest first.
    [[nodiscard]] const std::vector<std::string>& history() const noexcept { return history_; }

private:
    bool start(NativeMessage& message, std::int64_t now);
    std::vector<NativeMessage> queue_; // Front is DAT_101839cc, the playing message.
    std::vector<std::string> history_;
    std::optional<NativeMessage> displayed_;
    // Rejected duplicates leave their original pool slot occupied. Preserve
    // that capacity quirk without leaking host allocations.
    std::size_t occupied_{};
};

inline constexpr std::int64_t kNativeMessageTicks = 0x712; // 1810 ticks, 10 seconds.

} // namespace mech2
