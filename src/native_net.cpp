#include "mech2/native_net.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <utility>

namespace mech2 {
namespace {

constexpr std::int64_t kSilentTicks = 0x38e;     // FUN_10032700: a slot silent this long is lost.
constexpr std::int32_t kGameNoticeTicks = 0x712; // Destroyed/resurrected/exited/successful notices.

void put16(std::vector<std::uint8_t>& out, std::size_t at, std::uint16_t v) {
    out[at] = static_cast<std::uint8_t>(v);
    out[at + 1] = static_cast<std::uint8_t>(v >> 8);
}
void put32(std::vector<std::uint8_t>& out, std::size_t at, std::uint32_t v) {
    for (std::size_t i = 0; i < 4; ++i) out[at + i] = static_cast<std::uint8_t>(v >> (8 * i));
}
std::uint16_t get16(std::span<const std::uint8_t> in, std::size_t at) noexcept {
    return static_cast<std::uint16_t>(in[at] | (in[at + 1] << 8));
}
std::uint32_t get32(std::span<const std::uint8_t> in, std::size_t at) noexcept {
    std::uint32_t v{};
    for (std::size_t i = 0; i < 4; ++i) v |= static_cast<std::uint32_t>(in[at + i]) << (8 * i);
    return v;
}
std::int32_t gets32(std::span<const std::uint8_t> in, std::size_t at) noexcept {
    return static_cast<std::int32_t>(get32(in, at));
}

constexpr std::array<std::string_view, 9> kTags{"", "DA", "WE", "CO", "GO", "SN", "SU", "SS", "CH"};

std::vector<std::uint8_t> tagged(NativePacket kind, std::size_t size) {
    std::vector<std::uint8_t> out(size);
    const auto tag = kTags[static_cast<std::size_t>(kind)];
    out[0] = static_cast<std::uint8_t>(tag[0]);
    out[1] = static_cast<std::uint8_t>(tag[1]);
    return out;
}

// "%s" substitution for the single- and double-argument notice formats.
std::string format(std::string_view pattern, std::string_view a, std::string_view b = {}) {
    std::string out;
    int n = 0;
    for (std::size_t i = 0; i < pattern.size(); ++i) {
        if (pattern[i] == '%' && i + 1 < pattern.size() && pattern[i + 1] == 's') {
            out += n++ == 0 ? a : b;
            ++i;
        } else {
            out += pattern[i];
        }
    }
    return out;
}

NativeNetEvent event(NativeNetEvent::Kind kind, std::int32_t slot) {
    NativeNetEvent e;
    e.kind = kind;
    e.slot = slot;
    return e;
}
NativeNetEvent notice(std::int32_t slot, std::string text, std::int32_t ticks, std::int32_t priority) {
    auto e = event(NativeNetEvent::Kind::Notice, slot);
    e.notice = {std::move(text), ticks, priority};
    return e;
}

} // namespace

NativeGameConfig native_game_config(std::span<const std::uint8_t> file, std::int32_t network) noexcept {
    NativeGameConfig config;
    std::copy_n(file.begin(), std::min(file.size(), config.bytes.size()), config.bytes.begin());
    auto& b = config.bytes;
    if (network == 0) {
        b[9] = 1;
        std::fill(b.begin() + 0x0b, b.end(), std::uint8_t{0});
    } else {
        b[5] = 2;
        b[1] = 0;
    }
    if (network > 1) {
        b[4] = 1;
        b[0] = 0;
        b[2] = 1;
        b[3] = 1;
    }
    return config;
}

bool NativeHudText::show(std::string_view text, std::int32_t font, std::int32_t ticks, std::int32_t priority,
    std::int64_t now) {
    std::int32_t chosen = -1, lowest = 0x29a;
    std::int64_t latest{};
    for (std::size_t i = 0; i < slots.size(); ++i) {
        const auto& s = slots[i];
        if (!s.active) {
            chosen = static_cast<std::int32_t>(i);
            break;
        }
        if (s.priority > priority) continue;
        if (s.priority < lowest) {
            lowest = s.priority;
            latest = s.expires;
            chosen = static_cast<std::int32_t>(i);
        } else if (s.priority == lowest && latest < s.expires) {
            latest = s.expires;
            chosen = static_cast<std::int32_t>(i);
        }
    }
    if (chosen < 0) return false;
    auto& s = slots[static_cast<std::size_t>(chosen)];
    s.text = std::string(text.substr(0, 0xff));
    s.active = true;
    s.priority = priority;
    s.expires = now + ticks;
    s.font = std::max(font, 1);
    return true;
}

namespace {
// FUN_10006790 / FUN_10006980 / FUN_10006c30: 16.16 product rounded on bit 15.
std::int32_t round16(std::int64_t product) noexcept {
    return static_cast<std::int32_t>((product >> 16) + ((product >> 15) & 1));
}
} // namespace

std::array<NativeHudTextBand, 2> native_hud_text_bands(std::int32_t width, std::int32_t height,
    std::uint32_t bounds, std::int32_t font_height) noexcept {
    std::array<NativeHudTextBand, 2> out{};
    for (std::size_t i = 0; i < out.size(); ++i) {
        // FUN_10006790 of the .data rectangle (0, 0, 0x10000, 0x10000).
        NativeHudRect r{0, 0, width - 1, height - 1};
        // FUN_10006d30: the shape's size as fractions of the surface extent.
        const auto xmax = static_cast<std::int32_t>(bounds) >> 16;
        const std::int64_t wf = (static_cast<std::int64_t>(xmax) << 16) / (r.x1 - r.x0 + 1);
        const std::int64_t hf = (static_cast<std::int64_t>(bounds & 0xffffu) << 16) / (r.y1 - r.y0 + 1);
        // FUN_10006c30: scale about the centre.
        const std::int32_t cx = ((r.x1 - r.x0 + 1) >> 1) + r.x0, cy = ((r.y1 - r.y0 + 1) >> 1) + r.y0;
        NativeHudRect b{round16(static_cast<std::int64_t>(r.x0 - cx) * wf) + cx,
                        round16(static_cast<std::int64_t>(r.y0 - cy) * hf) + cy,
                        round16(static_cast<std::int64_t>(r.x1 - cx) * wf) + cx,
                        round16(static_cast<std::int64_t>(r.y1 - cy) * hf) + cy};
        // FUN_10002b20: x0 to 0; slot 0 moves up by y0, slot 1 down by y0.
        const auto x0 = b.x0;
        b.x0 = 0;
        const auto dy = b.y0 * (i == 0 ? -1 : 1);
        b.y0 += dy;
        b.x1 -= x0;
        b.y1 += dy;
        auto& band = out[i];
        band.band = b;
        band.x = round16(static_cast<std::int64_t>(b.x1 - b.x0) * 0x28f); // Slot +0x04 (.data 0x28f)
        band.y = ((b.y1 - b.y0) + 1 - font_height) / 2;
    }
    return out;
}

void draw_native_pause_picture(const NativeHudLayout& layout, NativeHudCanvas& canvas) {
    const auto shape = kNativePauseShape + layout.resolution;
    const auto bounds = canvas.shape_bounds(shape);
    if (!bounds) return;
    const std::int64_t ex = layout.width - 1, ey = layout.height - 1;
    const NativeHudRect r{0, round16(0x3333 * ey), round16(0x10000 * ex), round16(0x6666 * ey)};
    const auto xmax = static_cast<std::int32_t>(*bounds) >> 16;
    const std::int64_t wf = (static_cast<std::int64_t>(xmax) << 16) / (r.x1 - r.x0 + 1);
    const std::int64_t hf = (static_cast<std::int64_t>(*bounds & 0xffffu) << 16) / (r.y1 - r.y0 + 1);
    const std::int32_t cx = ((r.x1 - r.x0 + 1) >> 1) + r.x0, cy = ((r.y1 - r.y0 + 1) >> 1) + r.y0;
    const NativeHudRect b{round16(static_cast<std::int64_t>(r.x0 - cx) * wf) + cx,
                          round16(static_cast<std::int64_t>(r.y0 - cy) * hf) + cy,
                          round16(static_cast<std::int64_t>(r.x1 - cx) * wf) + cx,
                          round16(static_cast<std::int64_t>(r.y1 - cy) * hf) + cy};
    canvas.shape(shape, b.x0, b.y0, b); // FUN_1005f8f1(pane, shape, 0, 0, 0)
}

void draw_native_hud_text(const NativeHudText& text, const NativeHudLayout& layout, NativeHudCanvas& canvas,
    std::int64_t now, std::uint8_t color) {
    const auto shape = kNativeHudTextShape + layout.resolution;
    const auto bounds = canvas.shape_bounds(shape);
    if (!bounds) return; // FUN_10024640 found no shape: FUN_10002cf0 draws nothing.
    const auto bands = native_hud_text_bands(layout.width, layout.height, *bounds, canvas.font_height());
    for (std::size_t i = 0; i < text.slots.size(); ++i) {
        const auto& slot = text.slots[i];
        if (!slot.active || now >= slot.expires) continue;
        const auto& b = bands[i];
        canvas.shape(shape, b.band.x0, b.band.y0, b.band);
        canvas.text(b.band.x0 + b.x, b.band.y0 + b.y, slot.text, color, b.band);
    }
}

void NativeHudText::update(std::int64_t now) noexcept {
    for (auto& s : slots)
        if (s.active && now >= s.expires) s.active = false;
}

char native_shift_char(char c) noexcept {
    // FUN_100670e0 with DAT_1019a648 == 0 (C locale).
    if (c > 0x60 && c < 0x7b) c = static_cast<char>(c - 0x20);
    // FUN_10035e40: ',' .. ';' through the local table, '[' .. ']' + 0x20, '\'' and '`'.
    static constexpr std::string_view row = "<_>?)!@#$%^&*(::";
    if (c == '\'') c = '"';
    else if (c >= ',' && c <= ';') c = row[static_cast<std::size_t>(c - ',')];
    else if (c >= '[' && c <= ']') c = static_cast<char>(c + 0x20);
    if (c == '`') c = '~';
    return c;
}

bool native_message_key(NativeHudState& state, std::uint16_t key, std::int32_t player_slot,
    std::string_view player_name, std::optional<NativeChatOut>& sent) {
    auto& to = state.communication;
    auto& buffer = state.message; // Cursor DAT_10184844 == buffer.size().
    std::int32_t target = to == player_slot ? 0 : to;
    if (key & kNativeKeyAlt) return false;
    char c = static_cast<char>(key & 0xff);
    if (c == '\b') {
        if (!buffer.empty()) buffer.pop_back();
        return true;
    }
    if (c == '\r') {
        if (to >= 1) {
            to = 0;
        } else if (to == -1) {
            target = -1;
            to = 0;
        }
    } else if (c == 0x1b) {
        to = 0;
        buffer.clear();
        return true;
    }
    // A full buffer swallows every key; an Enter that got here already closed the prompt.
    if (buffer.size() >= kNativeMessageLength) return true;
    if (key & kNativeKeyCtrl) {
        if (to != -1) return false;
        if (c == 'e') target = -3;
        else if (c == 'f') target = -2;
        else return false;
        to = 0;
    }
    if (key & kNativeKeyShift) c = native_shift_char(c);
    if (to == 0) {
        sent = NativeChatOut{target, buffer, std::string(player_name.substr(0, 21)) + ": " + buffer};
        buffer.clear();
        return true;
    }
    if (c > 0x1f && c != 0x7f) {
        buffer += c;
        return true;
    }
    return false;
}

void native_track_cycle(std::int32_t& tracked, std::int32_t player_slot,
    std::span<const NativeHudInput::Mech> mechs, bool advance, bool reset) noexcept {
    const auto count = static_cast<std::int32_t>(mechs.size());
    if (count == 0) return;
    for (std::int32_t lap = 0; lap <= count; ++lap) {
        std::int32_t step = -1;
        if (reset) {
            step = 0;
            tracked = player_slot;
        } else if (advance) {
            step = 1;
        }
        tracked += step;
        if (tracked < 0) tracked = count - 1;
        else if (tracked >= count) tracked = 0;
        if (((mechs[static_cast<std::size_t>(tracked)].flags >> 8) & 0x48) == 0) return;
    }
}

NativeNetFrameResult native_net_frame(NativeNetFlow& flow, NativeHudState& hud, const NativeNetFrameInput& in) {
    NativeNetFrameResult out;
    if (in.paused) return out;
    if (flow.voice_at > 0 && flow.voice_at < in.now) {
        out.voice = true;
        flow.voice_at = 0;
    }
    if (flow.deadline == 0 && !flow.exit_prompt) {
        if (!flow.mission_over && !flow.abandoned) {
            if (in.player_destroyed) {
                hud.communication = 0;
                native_track_cycle(flow.tracked, in.player_slot, in.mechs, false, true);
                out.vision_off = true;
                flow.voice_at = in.now + 0x108;
                if (in.role == 0) {
                    flow.deadline = in.now + 0x71c;
                    flow.exit_prompt = true;
                    out.notices.push_back({"Press CTRL-Q to exit...", 0x1536, 100}); // 0x10184be4
                } else {
                    flow.deadline = in.now + 0x43e;
                }
            }
        } else {
            flow.voice_at = in.now + 0x108;
            flow.deadline = in.now + 0x71c;
            flow.view = 0;
            flow.exit_prompt = true;
            out.notices.push_back({"Press CTRL-Q to exit...", 0x1536, 100}); // 0x10184bcc
        }
    } else if (flow.deadline > 0 && flow.deadline < in.now) {
        flow.exit_prompt = true;
        if (in.role == 0 || flow.mission_over || flow.abandoned) {
            flow.exit = true;
        } else if (!in.regenerate) {
            flow.deadline = -1;
            out.notices.push_back({"Press SPACEBAR to advance viewpoint, or CTRL-Q to exit.", 0x58610, 100});
            flow.view = 1;
            flow.advance = true;
        } else {
            flow.deadline = 0;
            flow.view = 2;
        }
    }
    if (!in.network) out.cheat_keys = true;
    if (hud.communication != 0 && native_message_key(hud, in.key, in.player_slot, in.player_name, out.chat))
        return out;
    const auto command = in.command;
    if (command == CommandId::Unknown) return out;
    if (!flow.exit_prompt) {
        out.command = command;
        return out;
    }
    if (in.role == 0 || flow.mission_over || flow.abandoned) {
        if (command == CommandId::ExitSim) flow.exit = true;
        return out;
    }
    if (in.regenerate) {
        if (command == CommandId::MainMenu) {
            out.main_menu = true;
        } else if (command == CommandId::Spacebar) {
            // Also DAT_101839d4 = 0 and DAT_1008de32/35/48 = 1 (unidentified flags).
            out.vision_off = true;
            out.respawn = true;
            flow.voice_at = 0;
            flow.view = 0;
            flow.deadline = 0;
            flow.exit_prompt = false;
            flow.mission_over = false;
            flow.advance = false;
        } else if (command == CommandId::ExitSim) {
            flow.exit = true;
        }
        return out;
    }
    if (flow.advance) {
        if (command == CommandId::MainMenu) out.main_menu = true;
        else if (command == CommandId::Spacebar) native_track_cycle(flow.tracked, in.player_slot, in.mechs, true, false);
        else if (command == CommandId::ExitSim) flow.exit = true;
    }
    return out;
}

bool native_net_pass_begin(NativeNetStart& start, NativeNetFlow& flow, bool network, std::int64_t clock) noexcept {
    if (start.bits == 7) {
        start.bits |= 0x80000000u;
        flow.view = 0;
        return true;
    }
    if (network && !(start.bits & 0x80000000u)) {
        if (start.deadline == 0) start.deadline = clock + 0xb5;
        else if (clock > start.deadline) flow.view = 3;
    }
    return false;
}

void native_net_credit(NativeNetScore& score, const NativeKill& kill, std::int32_t player_slot) noexcept {
    if (kill.killer >= 0 && kill.killer < 8 && kill.victim >= 0 && kill.victim < 8) {
        auto& cell = score.matrix[static_cast<std::size_t>(kill.killer)][static_cast<std::size_t>(kill.victim)];
        cell = static_cast<std::uint16_t>(cell + 1);
    }
    if (kill.killer != player_slot) return;
    const bool by_alliance = kill.alliance >= 0 && kill.alliance <= 2;
    if (kill.kind == 1) {
        score.kills += kill.victim == player_slot ? -1 : 1;
        if (by_alliance) ++score.mech_kills[static_cast<std::size_t>(kill.alliance)];
    } else if (by_alliance) {
        ++score.other_kills[static_cast<std::size_t>(kill.alliance)];
    }
}

void native_net_rank(NativeNetScore& score, bool network, bool team_play,
    std::span<const NativeHudObjective> objectives) noexcept {
    if (!network || team_play) return;
    std::int32_t visible = 0;
    bool secondary = false;
    for (const auto& o : objectives) {
        visible += o.visible ? 1 : 0;
        if (o.visible && o.priority == 2) secondary = true;
    }
    if (!secondary || visible != 1) return;
    std::int32_t best = -0x7fff, previous = 0;
    for (std::int32_t i = 0; i < 8; ++i) {
        std::int32_t s = 0;
        for (std::int32_t j = 0; j < 8; ++j) {
            const std::int32_t v = score.matrix[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)];
            s += i == j ? -v : v;
        }
        std::int32_t leader = i;
        if (s <= best) {
            leader = s == best ? -2 : previous;
            s = best;
        }
        best = s;
        previous = leader;
        score.leader = leader;
    }
}

NativePacket native_packet_kind(std::span<const std::uint8_t> packet) noexcept {
    if (packet.size() < 2) return NativePacket::Unknown;
    for (std::size_t i = 1; i < kTags.size(); ++i) {
        // __strcmpi of the two bytes (then NUL) against the tag.
        if (std::toupper(packet[0]) == kTags[i][0] && std::toupper(packet[1]) == kTags[i][1])
            return static_cast<NativePacket>(i);
    }
    return NativePacket::Unknown;
}

std::vector<std::uint8_t> native_state_packet(const NativeNetMechState& s) {
    auto out = tagged(NativePacket::State, kNativeStatePacketSize);
    out[2] = s.slot;
    put16(out, 3, static_cast<std::uint16_t>(s.target));
    put16(out, 5, static_cast<std::uint16_t>(s.attacker));
    put16(out, 7, s.flags);
    put32(out, 0x11, static_cast<std::uint32_t>(s.rear[0]));
    put32(out, 0x0d, static_cast<std::uint32_t>(s.rear[1]));
    put32(out, 0x09, static_cast<std::uint32_t>(s.rear[2]));
    for (std::size_t i = 0; i < 8; ++i) {
        put32(out, 0x15 + 4 * i, static_cast<std::uint32_t>(s.front[i]));
        put32(out, 0x35 + 4 * i, static_cast<std::uint32_t>(s.internal[i]));
    }
    put32(out, 0x55, s.tick);
    for (std::size_t i = 0; i < 3; ++i) {
        put32(out, 0x59 + 4 * i, static_cast<std::uint32_t>(s.position[i]));
        put32(out, 0x65 + 4 * i, static_cast<std::uint32_t>(s.orientation[i]));
    }
    for (std::size_t i = 0; i < 5; ++i) put32(out, 0x71 + 4 * i, static_cast<std::uint32_t>(s.mover[i]));
    return out;
}

std::optional<NativeNetMechState> native_read_state(std::span<const std::uint8_t> p) noexcept {
    if (p.size() < kNativeStatePacketSize || native_packet_kind(p) != NativePacket::State) return std::nullopt;
    NativeNetMechState s;
    s.slot = p[2];
    s.target = static_cast<std::int16_t>(get16(p, 3));
    s.attacker = static_cast<std::int16_t>(get16(p, 5));
    s.flags = get16(p, 7);
    s.rear = {gets32(p, 0x11), gets32(p, 0x0d), gets32(p, 0x09)};
    for (std::size_t i = 0; i < 8; ++i) {
        s.front[i] = gets32(p, 0x15 + 4 * i);
        s.internal[i] = gets32(p, 0x35 + 4 * i);
    }
    s.tick = get32(p, 0x55);
    for (std::size_t i = 0; i < 3; ++i) {
        s.position[i] = gets32(p, 0x59 + 4 * i);
        s.orientation[i] = gets32(p, 0x65 + 4 * i);
    }
    for (std::size_t i = 0; i < 5; ++i) s.mover[i] = gets32(p, 0x71 + 4 * i);
    return s;
}

std::vector<std::uint8_t> native_weapons_packet(std::uint8_t slot, std::uint16_t fired) {
    auto out = tagged(NativePacket::Weapons, 5);
    out[2] = slot;
    put16(out, 3, fired);
    return out;
}

std::vector<std::uint8_t> native_collision_packet(const std::array<std::int32_t, 6>& values) {
    auto out = tagged(NativePacket::Collision, kNativeCollisionPacketSize);
    for (std::size_t i = 0; i < values.size(); ++i) put32(out, 2 + 4 * i, static_cast<std::uint32_t>(values[i]));
    return out;
}

std::vector<std::uint8_t> native_objects_packet(std::uint32_t sequence, const std::array<bool, kNativeObjectCount>& destroyed) {
    auto out = tagged(NativePacket::Objects, kNativeObjectsPacketSize);
    put32(out, 2, sequence);
    // Only full bytes are stored: objects 0xf8..0xfd never leave the sender.
    std::uint8_t bits = 0;
    std::size_t count = 0, at = 6;
    for (std::size_t i = 0; i < kNativeObjectCount; ++i) {
        bits = static_cast<std::uint8_t>((bits << 1) | (destroyed[i] ? 1 : 0));
        if (++count == 8) {
            count = 0;
            out[at++] = bits;
            bits = 0;
        }
    }
    return out;
}

std::optional<std::vector<std::uint8_t>> native_chat_packet(std::string_view text) {
    const auto end = text.find('\0');
    if (end != std::string_view::npos) text = text.substr(0, end);
    if (text.size() >= 0x50) return std::nullopt;
    auto out = tagged(NativePacket::Chat, text.size() + 3);
    std::copy(text.begin(), text.end(), out.begin() + 2);
    return out;
}

std::vector<std::uint8_t> native_tag_packet(NativePacket kind) { return tagged(kind, 2); }

struct NativeLoopbackNetwork::Shared {
    std::vector<std::deque<NativeNetMessage>> queues;
    std::vector<bool> joined;
};

namespace {
class LoopbackSession final : public NativeNetSession {
public:
    LoopbackSession(std::shared_ptr<void> keep, std::vector<std::deque<NativeNetMessage>>& queues,
        std::vector<bool>& joined, std::size_t index)
        : keep_(std::move(keep)), queues_(queues), joined_(joined), index_(index) {}
    std::uint32_t local_id() const override { return static_cast<std::uint32_t>(index_ + 1); }
    std::uint32_t slot_id(std::int32_t slot) const override {
        return slot >= 0 && static_cast<std::size_t>(slot) < joined_.size() ? static_cast<std::uint32_t>(slot + 1) : 0;
    }
    std::vector<std::uint32_t> players() const override {
        std::vector<std::uint32_t> ids;
        for (std::size_t i = 0; i < joined_.size(); ++i)
            if (joined_[i]) ids.push_back(static_cast<std::uint32_t>(i + 1));
        return ids;
    }
    bool send(std::uint32_t to, std::span<const std::uint8_t> data, std::uint32_t) override {
        if (!joined_[index_]) return false;
        for (std::size_t i = 0; i < queues_.size(); ++i) {
            if (!joined_[i]) continue;
            if (to == 0 ? i == index_ : i + 1 != to) continue;
            queues_[i].push_back({local_id(), {data.begin(), data.end()}});
        }
        return true;
    }
    std::optional<NativeNetMessage> receive() override {
        auto& q = queues_[index_];
        if (q.empty()) return std::nullopt;
        auto m = std::move(q.front());
        q.pop_front();
        return m;
    }
    void leave() override {
        joined_[index_] = false;
        queues_[index_].clear();
    }
private:
    std::shared_ptr<void> keep_;
    std::vector<std::deque<NativeNetMessage>>& queues_;
    std::vector<bool>& joined_;
    std::size_t index_;
};
} // namespace

NativeLoopbackNetwork::NativeLoopbackNetwork(std::size_t players) : shared_(std::make_shared<Shared>()) {
    shared_->queues.resize(players);
    shared_->joined.assign(players, true);
}

std::unique_ptr<NativeNetSession> NativeLoopbackNetwork::endpoint(std::size_t index) {
    if (index >= shared_->queues.size()) return nullptr;
    return std::make_unique<LoopbackSession>(shared_, shared_->queues, shared_->joined, index);
}

NativeNetGame::NativeNetGame(NativeNetSession& session, std::int32_t mech_count, std::int64_t clock)
    : session_(session), mech_count_(std::clamp(mech_count, 0, 8)) {
    // FUN_10034640 with the shell's session record: DAT_1018431c = 1, master = own DPID.
    master_ = session_.local_id();
    elect();
    if (session_.local_id() != 0) player_slot_ = slot_of(session_.local_id());
    for (std::int32_t i = 0; i < mech_count_; ++i) players_[static_cast<std::size_t>(i)].present = true;
    next_sync_ = clock;
}

std::int32_t NativeNetGame::slot_of(std::uint32_t id) const noexcept {
    for (std::int32_t i = 0; i < 8; ++i)
        if (session_.slot_id(i) == id) return i;
    return 0;
}

void NativeNetGame::elect() {
    master_ = session_.local_id();
    found_ = 0;
    for (const auto id : session_.players()) {
        if (id < master_) master_ = id;
        ++found_;
    }
    if (found_ == 1) {
        state_ = 2;
        role_ = 0;
        start_bit_ |= 1;
    } else if (session_.local_id() == master_) {
        role_ = 1;
    } else {
        role_ = 2;
    }
}

bool NativeNetGame::broadcast(std::span<const std::uint8_t> data) {
    const bool ok = session_.send(0, data, last_failed_ ? kNativeSendGuaranteed : kNativeSendTryOnce);
    last_failed_ = !ok;
    return ok;
}

void NativeNetGame::go() {
    broadcast(native_tag_packet(NativePacket::Go));
    if (role_ == 1) {
        start_bit_ |= 1;
        started_ = true;
    }
}

bool NativeNetGame::send_chat(const NativeChatOut& chat) {
    const auto packet = native_chat_packet(chat.text);
    if (!packet) return false;
    const auto to = [&](std::int32_t slot) { session_.send(session_.slot_id(slot), *packet, kNativeSendTryOnce); };
    if (chat.target == -3 || chat.target == -2) {
        for (std::int32_t i = 0; i < 8; ++i) {
            const auto& p = players_[static_cast<std::size_t>(i)];
            if (!p.present) continue;
            if (chat.target == -3 ? p.alliance == 1 : p.alliance == 0 && i != player_slot_) to(i);
        }
    } else if (chat.target == -1) {
        broadcast(*packet);
    } else {
        to(chat.target);
    }
    return true;
}

void NativeNetGame::send_success() {
    if (succeeded_) return;
    broadcast(native_tag_packet(NativePacket::Success));
    succeeded_ = true;
}

void NativeNetGame::send_collision(std::int32_t slot, const std::array<std::int32_t, 6>& values) {
    session_.send(session_.slot_id(slot), native_collision_packet(values), kNativeSendTryOnce);
}

void NativeNetGame::leave() {
    if (role_ != 0) broadcast(native_tag_packet(NativePacket::Exit));
    session_.leave();
    state_ = 0;
}

void NativeNetGame::receive_state(std::int32_t slot, const NativeNetMechState& s, std::int64_t& ticks,
    std::vector<NativeNetEvent>& events) {
    auto& p = players_[static_cast<std::size_t>(slot)];
    if (s.slot == player_slot_ || !(static_cast<std::int32_t>(p.state_tick) < static_cast<std::int32_t>(s.tick)))
        return;
    p.state_tick = s.tick;
    p.state = s;
    p.flags |= 1;
    if (slot_of(master_) == slot) {
        heard_master_ = true;
        if (role_ == 2) ticks = s.tick;
    }
    const auto power = s.power_state();
    if (power == 4 || power == 5) {
        if (p.destroyed) return;
        auto kill = event(NativeNetEvent::Kind::Kill, slot);
        kill.kill = {s.attacker, slot, 1, p.alliance};
        events.push_back(kill);
        std::string text;
        if (s.attacker < 0 || s.attacker > 7) text = format("'%s' destroyed.", p.name);       // 0x101843c8
        else if (s.attacker == slot) text = format("'%s' destroyed.", p.name);                // 0x101843a0
        else text = format("'%s' destroyed by '%s'.", p.name, players_[static_cast<std::size_t>(s.attacker)].name);
        events.push_back(notice(slot, text, kGameNoticeTicks, 0x50));
        p.destroyed = true;
    } else if (p.destroyed) {
        events.push_back(event(NativeNetEvent::Kind::Respawn, slot));
        events.push_back(notice(slot, format("'%s' resurrected.", p.name), kGameNoticeTicks, 0x50));
        p.destroyed = false;
    }
}

void NativeNetGame::update(std::int64_t clock, std::int64_t& ticks, const NativeNetMechState& self,
    std::span<const bool> objects_destroyed, std::vector<NativeNetEvent>& events) {
    if (state_ != 1) return;
    heard_master_ = false;
    while (auto message = session_.receive()) {
        const auto slot = slot_of(message->from);
        if (slot == player_slot_ || slot < 0 || !players_[static_cast<std::size_t>(slot)].present) continue;
        auto& p = players_[static_cast<std::size_t>(slot)];
        const std::span<const std::uint8_t> data = message->data;
        p.heard = clock;
        if (p.flags & 0x4000) {
            p.flags &= 0xb7ff;
            elect();
            events.push_back(event(NativeNetEvent::Kind::Rejoined, slot));
        }
        bool stop = false;
        switch (native_packet_kind(data)) {
        case NativePacket::State:
            if (const auto s = native_read_state(data)) receive_state(slot, *s, ticks, events);
            break;
        case NativePacket::Weapons:
            if (data.size() >= 5 && data[2] != player_slot_) {
                auto e = event(NativeNetEvent::Kind::Weapons, slot);
                e.weapons = static_cast<std::uint16_t>(get16(data, 3) & 0x3ff);
                events.push_back(e);
            }
            break;
        case NativePacket::Collision:
            if (data.size() >= kNativeCollisionPacketSize) {
                auto e = event(NativeNetEvent::Kind::Collision, slot);
                for (std::size_t i = 0; i < 6; ++i) e.collision[i] = gets32(data, 2 + 4 * i);
                e.sound = 0xf0;
                events.push_back(e);
            }
            break;
        case NativePacket::Go: // FUN_10034150
            if (role_ == 1) {
                p.ready = true;
                std::int32_t i = 0;
                while (i < found_ && players_[static_cast<std::size_t>(i)].ready) ++i;
                if (i == found_) go();
            } else if (slot_of(master_) == slot) {
                start_bit_ |= 1;
                started_ = true;
            }
            break;
        case NativePacket::Objects: // FUN_100342d0
            if (data.size() >= kNativeObjectsPacketSize && p.objects_sequence < gets32(data, 2)) {
                p.objects_sequence = gets32(data, 2);
                for (std::size_t i = 0; i < kNativeObjectCount; ++i) {
                    const bool set = (data[6 + i / 8] << (i % 8)) & 0x80;
                    const bool local = i < objects_destroyed.size() && objects_destroyed[i];
                    if (set && !local) {
                        auto e = event(NativeNetEvent::Kind::DestroyObject, slot);
                        e.object = static_cast<std::int32_t>(i);
                        events.push_back(e);
                    }
                }
            }
            break;
        case NativePacket::Success: // FUN_100343f0
            events.push_back(notice(slot, format("'%s' successful.", p.name), kGameNoticeTicks, 0x50));
            leader = slot;
            succeeded_ = true;
            break;
        case NativePacket::Exit:
            if (!mission_over) {
                auto kill = event(NativeNetEvent::Kind::Kill, slot);
                kill.kill = {-2, slot, 1, p.alliance};
                events.push_back(kill);
            }
            elect();
            events.push_back(notice(slot, format("'%s' exited the game.", p.name), kGameNoticeTicks, 0x50));
            stop = true;
            break;
        case NativePacket::Chat: { // FUN_100332a0: byte +0x52 is cleared first.
            std::string text(data.begin() + 2, data.begin() + static_cast<std::ptrdiff_t>(std::min<std::size_t>(data.size(), 0x52)));
            text = text.substr(0, text.find('\0'));
            auto e = notice(slot, format("%s: %s", p.name, text), 0x43e, 0x32);
            e.sound = 0xdc;
            events.push_back(e);
            break;
        }
        case NativePacket::Unknown: break;
        }
        if (stop) break;
    }
    if (next_sync_ <= clock) {
        next_sync_ = sync_period_ + clock;
        for (std::int32_t i = 0; i < 8; ++i) {
            auto& p = players_[static_cast<std::size_t>(i)];
            if (i == player_slot_ || !p.present || (p.flags & 0x4000) || clock - p.heard <= kSilentTicks) continue;
            p.flags |= 0x4800;
            elect();
            events.push_back(event(NativeNetEvent::Kind::Lost, i));
        }
        if (!started_) {
            if (role_ == 2) go();
            else players_[static_cast<std::size_t>(player_slot_)].ready = true;
        } else {
            broadcast(native_state_packet(self));
            if (fired_) broadcast(native_weapons_packet(static_cast<std::uint8_t>(player_slot_), std::exchange(fired_, 0)));
            if (++sequence_ & 1) {
                std::array<bool, kNativeObjectCount> destroyed{};
                for (std::size_t i = 0; i < destroyed.size() && i < objects_destroyed.size(); ++i)
                    destroyed[i] = objects_destroyed[i];
                broadcast(native_objects_packet(sequence_, destroyed));
            }
        }
    }
}

} // namespace mech2
