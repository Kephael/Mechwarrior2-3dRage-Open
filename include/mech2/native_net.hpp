#pragma once

#include "mech2/input.hpp"
#include "mech2/native_hud.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace mech2 {

// Network play, game side (docs/network-observations.md). MW2.DLL imports only DPLAY.DLL
// ordinals 1 and 2; the shell hands SimMain a session record ([ebp+0x14]: +0 IDirectPlay*,
// +4 own DPID, +0x10 DPID per mech slot, +0x24 mission name). Everything below runs
// behind NativeNetSession; the DirectPlay transport itself is milestone 10.

// FUN_1003e510: the 0x17-byte config block (MW2NET.CFG 0x1017f194 networked, mw2dif.cfg
// 0x1017f1b0 otherwise). The heap block is zero-filled (flags 9), so a short or missing file
// leaves zeros. Single player forces +9 = 1 and zeroes +0x0b..+0x16; a session sets
// +5 = 2 and +1 = 0. DAT_101842dc > 1 (never written by SimMain) would also force
// +4 = 1, +0 = 0, +2 = 1, +3 = 1.
inline constexpr std::size_t kNativeGameConfigSize = 0x17;
inline constexpr std::string_view kNativeNetConfigName = "MW2NET.CFG";
inline constexpr std::string_view kNativeDifficultyConfigName = "mw2dif.cfg";
struct NativeGameConfig {
    std::array<std::uint8_t, kNativeGameConfigSize> bytes{};
    [[nodiscard]] bool regenerate() const noexcept { return bytes[8] != 0; } // +8: FUN_100360a0 prompt 2.
    [[nodiscard]] bool panels() const noexcept { return bytes[9] != 0; }     // +9: radar panels.
    [[nodiscard]] bool team_play() const noexcept { return bytes[10] != 0; } // +10: friendly/enemy messages.
};
[[nodiscard]] NativeGameConfig native_game_config(std::span<const std::uint8_t> file, std::int32_t network) noexcept;

// Native key words (DAT_1008de64): the low byte is the key (lower-case ASCII, 8 BSP,
// 0x0d Enter, 0x1b Esc, 0xb1.. F-keys), plus these modifier bits (table 0x1018caa8).
inline constexpr std::uint16_t kNativeKeyCtrl = 0x100;
inline constexpr std::uint16_t kNativeKeyShift = 0x200;
inline constexpr std::uint16_t kNativeKeyAlt = 0x400;

// FUN_10002c00 (text, font, ticks, priority): two HUD text slots (0x1017d6f8, 9 dwords
// each). A free slot is taken first; otherwise the active slot with the lowest priority
// not above the new one (and below 0x29a), the later expiry on ties. Returns false when
// every slot outranks the text. FUN_10002cf0 frees a slot at its expiry.
struct NativeHudTextSlot {
    std::string text;          // +0x00, 0xff bytes.
    bool active{};             // +0x0c
    std::int32_t priority{};   // +0x10
    std::int32_t font{1};      // +0x14: DAT_101791e4 + font (at least 1).
    std::int64_t expires{};    // +0x1c: FUN_10008a30() + ticks.
};
struct NativeHudText {
    std::array<NativeHudTextSlot, 2> slots{};
    bool show(std::string_view text, std::int32_t font, std::int32_t ticks, std::int32_t priority, std::int64_t now);
    void update(std::int64_t now) noexcept; // FUN_10002cf0 expiry (draw_native_hud_text draws).
};
// FUN_10002b20 (once per mission at 0x100024de): each slot's surface is the full window
// (extent width-1 x height-1) sized about its centre to the bounds of shape 0x4f + DAT_101791e4
// (FUN_10006d30 -> FUN_10006c30), then moved to x 0: slot 0 to the top edge, slot 1 to the
// bottom. The text origin is 0x28f/65536 of the band width (FUN_10006980) and
// (band height + 1 - font height) / 2. `bounds` is FUN_1005e297's (xmax << 16 | height).
struct NativeHudTextBand {
    NativeHudRect band{};
    std::int32_t x{}, y{};
};
[[nodiscard]] std::array<NativeHudTextBand, 2> native_hud_text_bands(std::int32_t width, std::int32_t height,
    std::uint32_t bounds, std::int32_t font_height) noexcept;
inline constexpr std::int32_t kNativeHudTextShape = 0x4f; // Slot +0x18 (both slots).
// FUN_10002cf0, after the overlays each frame: every active, unexpired slot draws its
// background shape at the band origin, then the text at the band origin plus (x, y) in
// the current glyph-14 color (0x1017953c, left by the last HUD or overlay text).
// FUN_10034f70: while paused, shape 0x61 (+ DAT_101791e4) centred in the band y 0.2..0.4
// of the window (pane 0x101846c0 through FUN_10006790, sized by FUN_10006d30).
inline constexpr std::int32_t kNativePauseShape = 0x61;
void draw_native_pause_picture(const NativeHudLayout& layout, NativeHudCanvas& canvas);
void draw_native_hud_text(const NativeHudText& text, const NativeHudLayout& layout, NativeHudCanvas& canvas,
    std::int64_t now, std::uint8_t color);

struct NativeNetNotice {
    std::string text;
    std::int32_t ticks{};
    std::int32_t priority{};
};

// FUN_100330e0 targets: -1 everyone, -2 friendly (alliance 0, not the player), -3 enemy
// (alliance 1), otherwise one slot (DAT_10180388 n, or 0 when n is the player's own slot).
struct NativeChatOut {
    std::int32_t target{};
    std::string text;          // DAT_10117ec0
    std::string echo;          // "%s: %s" (0x10184bc4) of the player's name and the text.
};
inline constexpr std::size_t kNativeMessageLength = 0x28; // DAT_10117ec0, 10 dwords.
// FUN_100670e0 (C-locale toupper) then FUN_10035e40's US shift row.
[[nodiscard]] char native_shift_char(char c) noexcept;
// FUN_10035ed0 on the open message prompt (DAT_10180388 != 0). Returns the native
// result (true: the key was consumed); `sent` is set when Enter (or CTRL-E/F under
// team play) sends the buffer, which is then echoed through FUN_10002c00(1, 0x2d4, 0x32).
bool native_message_key(NativeHudState& state, std::uint16_t key, std::int32_t player_slot,
    std::string_view player_name, std::optional<NativeChatOut>& sent);

// FUN_1002d1c0(advance, reset) over DAT_10113e50 slots 0..count-1 (DAT_101807f0):
// reset restarts at the player's slot, advance steps forward, otherwise back; slots with
// +0x15 & 0x48 are skipped. The native recursion never ends when every slot is skipped;
// this stops after one lap and leaves the last candidate.
void native_track_cycle(std::int32_t& tracked, std::int32_t player_slot,
    std::span<const NativeHudInput::Mech> mechs, bool advance, bool reset) noexcept;

// FUN_100360a0 state (per-frame death/exit flow and key routing).
struct NativeNetFlow {
    std::int64_t voice_at{};   // DAT_10184820: FUN_10030430(1) once passed.
    std::int64_t deadline{};   // DAT_1018481c; -1 while the tracking camera runs.
    bool exit_prompt{};        // DAT_10184834
    bool mission_over{};       // DAT_10184848 (0x1000b32e, the player team's mission ended).
    bool abandoned{};          // DAT_10195ae0 (0x100619cb, set from the in-game menu).
    std::int32_t view{};       // DAT_1018484c: 1 tracking, 2 regenerate prompt, 3 waiting.
    bool advance{};            // DAT_10182990: SPACEBAR advances the tracking camera.
    std::int32_t tracked{};    // DAT_10182998
    bool exit{};               // DAT_1017f098 = 1 with DAT_1017f09c = 0x29a, or CTRL-Q (FUN_10036440 case 0x59).
};
struct NativeNetFrameInput {
    std::int64_t now{};                 // DAT_1017ef94
    bool network{};                     // DAT_101842dc
    std::int32_t role{};                // DAT_10184320: 0 alone, 1 master, 2 slave.
    bool regenerate{};                  // Config +8.
    bool player_destroyed{};            // DAT_101808e8
    bool paused{};                      // DAT_1017f108
    std::int32_t player_slot{};         // DAT_1017f0a8
    std::string_view player_name;       // Player mech +0xe8.
    std::span<const NativeHudInput::Mech> mechs; // DAT_10113e50, DAT_101807f0 entries.
    std::uint16_t key{};                // DAT_1008de64 (0: no key this frame).
    CommandId command{CommandId::Unknown}; // FUN_10038fa0(key): DAT_1018c1f8[key].
};
struct NativeNetFrameResult {
    std::vector<NativeNetNotice> notices;   // FUN_10002c00 requests.
    std::optional<NativeChatOut> chat;      // FUN_100330e0 request.
    std::optional<CommandId> command;       // FUN_10036440 dispatch (no exit prompt).
    bool voice{};                           // FUN_10030430(1)
    bool vision_off{};                      // DAT_1018251c = 0, FUN_100083b0(0, 0).
    bool respawn{};                         // FUN_100238a0(player, 0), FUN_1002d070(0).
    bool main_menu{};                       // FUN_10062ab0(4) (MAIN_MENU, 0x33).
    bool cheat_keys{};                      // FUN_10035940 ran (single player; not ported).
};
NativeNetFrameResult native_net_frame(NativeNetFlow& flow, NativeHudState& hud,
    const NativeNetFrameInput& in);

// SimMain start gate (0x10009785..0x1000981c, 0x10009a4d). `bits` is DAT_1017f118: bit 1
// without DAT_1017d2ec, bits 1|2 after every pass, bit 0 when the session starts (GO,
// FUN_10034b40 alone, or single player) and bit 31 once started. `deadline` is
// DAT_1017f0ac on the DAT_1017ef98 clock.
struct NativeNetStart {
    std::uint32_t bits{};
    std::int64_t deadline{};
};
// Loop top: returns true on the pass that starts the game (FUN_10030a20, view 0).
bool native_net_pass_begin(NativeNetStart& start, NativeNetFlow& flow, bool network, std::int64_t clock) noexcept;
inline void native_net_pass_end(NativeNetStart& start) noexcept { start.bits |= 6; }

// FUN_10016690 scoring and FUN_1000a6a0 ranking.
struct NativeNetScore {
    std::int32_t kills{};                             // DAT_1018034c
    std::array<std::array<std::uint16_t, 8>, 8> matrix{}; // 0x10177ed2[killer * 8 + victim]
    std::int32_t leader{-1};                          // DAT_10177f52: -2 tie, -1 none.
    // Player kills by victim alliance {0, 1, 2}: mechs (0x10177e8b/87/89) and other
    // movers (0x10177ec8/c4/c6).
    std::array<std::int32_t, 3> mech_kills{}, other_kills{};
};
struct NativeKill {
    std::int32_t killer{};   // FUN_10016690 ecx; -2 when a player left (SS).
    std::int32_t victim{};   // Mover +4
    std::int32_t kind{1};    // Mover +0: 1 mech.
    std::int32_t alliance{}; // FUN_10019400(victim)
};
void native_net_credit(NativeNetScore& score, const NativeKill& kill, std::int32_t player_slot) noexcept;
// FUN_1000a6a0: networked free-for-all (config +10 clear) whose single visible objective is
// secondary ranks every slot by kills of others minus suicides; ties yield -2.
void native_net_rank(NativeNetScore& score, bool network, bool team_play,
    std::span<const NativeHudObjective> objectives) noexcept;

// Packets: a two-letter tag (compared with __strcmpi) followed by the payload.
enum class NativePacket : std::uint8_t { Unknown, State, Weapons, Collision, Go, Objects, Success, Exit, Chat };
[[nodiscard]] NativePacket native_packet_kind(std::span<const std::uint8_t> packet) noexcept;
inline constexpr std::size_t kNativeStatePacketSize = 0x85;   // DAT_1008dff4
inline constexpr std::size_t kNativeObjectsPacketSize = 0x27; // DAT_1008e000
inline constexpr std::size_t kNativeObjectCount = 0xfe;
inline constexpr std::size_t kNativeCollisionPacketSize = 0x1a;

// "DA" (FUN_10032c00 / FUN_10033330). 16.16 values are ftol(x * 65536).
struct NativeNetMechState {
    std::uint8_t slot{};          // +0x02: mech +4
    std::int16_t target{};        // +0x03: +0xdc
    std::int16_t attacker{};      // +0x05: +0x114
    std::uint16_t flags{};        // +0x07: power state & 0xf, 0x10 reverse, 0x20..0x200 control
                                  //        +0x1d..+0x21, 0x400 GT designation, 0x800 +0x10c & 0x80.
    std::array<std::int32_t, 8> front{}, internal{}; // +0x15/+0x35 + 4i: zone [0], [2]
    std::array<std::int32_t, 3> rear{};              // Zone 1, 2, 3 [1]: +0x11, +0x0d, +0x09
    std::uint32_t tick{};         // +0x55: DAT_1017ef94
    std::array<std::int32_t, 3> position{};    // +0x59: object +0x50..+0x58 (world units)
    std::array<std::int32_t, 3> orientation{}; // +0x65: +0x5c..+0x64, 16.16
    std::array<std::int32_t, 5> mover{};       // +0x71: mover [0xa]/[0xb], [0x12]/[0x13], [0xe], [2], [6]
    [[nodiscard]] std::int32_t power_state() const noexcept { return flags & 0xf; }
};
[[nodiscard]] std::vector<std::uint8_t> native_state_packet(const NativeNetMechState& state);
[[nodiscard]] std::optional<NativeNetMechState> native_read_state(std::span<const std::uint8_t> packet) noexcept;
// "WE" (FUN_10033ce0, 5 bytes): slot and the weapons fired since the last sync (bits 0..9).
[[nodiscard]] std::vector<std::uint8_t> native_weapons_packet(std::uint8_t slot, std::uint16_t fired);
// "CO" (FUN_10033e50, 26 bytes to one slot): six 16.16 values, the contact point
// (DAT_1017f7a0..a8) and the impulse for the receiver's copy of the sender (+0x100..+0x108).
[[nodiscard]] std::vector<std::uint8_t> native_collision_packet(const std::array<std::int32_t, 6>& values);
// "SN" (FUN_10034210): sequence DAT_101842f0 and 0xfe object bits (object +0 & 4), MSB first.
[[nodiscard]] std::vector<std::uint8_t> native_objects_packet(std::uint32_t sequence,
    const std::array<bool, kNativeObjectCount>& destroyed);
// "CH" (FUN_100330e0): the text with its NUL; rejected (nullopt) at 0x50 characters.
[[nodiscard]] std::optional<std::vector<std::uint8_t>> native_chat_packet(std::string_view text);
// "GO" (FUN_10034100), "SU" (FUN_100343a0) and "SS" (FUN_10034a00) are the bare tag.
[[nodiscard]] std::vector<std::uint8_t> native_tag_packet(NativePacket kind);

// IDirectPlay as MW2.DLL uses it: Send (+0x5c), Receive (+0x54), EnumPlayers (+0x34),
// the session +0x10 slot table and the own DPID (+4).
struct NativeNetMessage {
    std::uint32_t from{};
    std::vector<std::uint8_t> data;
};
inline constexpr std::uint32_t kNativeSendGuaranteed = 1; // DPSEND_GUARANTEE (SDK header name).
inline constexpr std::uint32_t kNativeSendTryOnce = 4;    // DPSEND_TRYONCE (SDK header name).
class NativeNetSession {
public:
    virtual ~NativeNetSession() = default;
    [[nodiscard]] virtual std::uint32_t local_id() const = 0;
    [[nodiscard]] virtual std::uint32_t slot_id(std::int32_t slot) const = 0; // 0 when empty.
    [[nodiscard]] virtual std::vector<std::uint32_t> players() const = 0;
    // `to` 0 broadcasts. Returns false on failure (the native code then retries guaranteed).
    virtual bool send(std::uint32_t to, std::span<const std::uint8_t> data, std::uint32_t flags) = 0;
    virtual std::optional<NativeNetMessage> receive() = 0;
    virtual void leave() {} // FUN_10034a00: IDirectPlay::DestroyPlayer (+0x20).
};

// In-process transport: every endpoint shares the hub; DPIDs are 1.. in join order and
// slot n holds DPID n + 1.
class NativeLoopbackNetwork {
public:
    explicit NativeLoopbackNetwork(std::size_t players);
    [[nodiscard]] std::unique_ptr<NativeNetSession> endpoint(std::size_t index);
private:
    struct Shared;
    std::shared_ptr<Shared> shared_;
};

// One remote or local mech as the network code sees it.
struct NativeNetPlayer {
    bool present{};
    std::string name;            // +0xe8
    std::uint16_t flags{};       // +0x14: 0x4800 while silent, 6 destroyed.
    std::int32_t alliance{};     // FUN_10019400
    std::int64_t heard{};        // DAT_1008dfd0: clock of the last packet.
    std::uint32_t state_tick{};  // DAT_1008df80: newest DA tick.
    bool destroyed{};            // DAT_1008dfa0
    bool ready{};                // DAT_1008dff8
    std::int32_t objects_sequence{}; // DAT_1008dfb0
    std::optional<NativeNetMechState> state;
};
struct NativeNetEvent {
    enum class Kind { Notice, Kill, Respawn, Weapons, Collision, DestroyObject, Lost, Rejoined } kind{};
    std::int32_t slot{-1};
    NativeNetNotice notice;      // Kind::Notice
    NativeKill kill;             // Kind::Kill
    std::uint16_t weapons{};     // Kind::Weapons: DAT_1008d480 bits, then FUN_10041bf0.
    std::array<std::int32_t, 6> collision{}; // Kind::Collision
    std::int32_t object{};       // Kind::DestroyObject: FUN_100441c0
    std::int32_t sound{-1};      // FUN_10031960 request with the notice (0xdc chat, 0xf0 collision).
};

// FUN_10032500 / FUN_10034640 (external session) / FUN_10034b40 / FUN_10032700.
class NativeNetGame {
public:
    NativeNetGame(NativeNetSession& session, std::int32_t mech_count, std::int64_t clock);
    // FUN_10034b40 ElectMaster: the lowest DPID is master; alone ends the session.
    void elect();
    // FUN_10032700 for one frame. `self` is the player's DA record; `ticks` is DAT_1017ef94,
    // which a slave adopts from the master's DA packets.
    void update(std::int64_t clock, std::int64_t& ticks, const NativeNetMechState& self,
        std::span<const bool> objects_destroyed, std::vector<NativeNetEvent>& events);
    bool send_chat(const NativeChatOut& chat);       // FUN_100330e0
    void fire_weapons(std::uint16_t fired) noexcept { fired_ |= fired; } // DAT_1008d4b0
    void send_success();                             // FUN_100343a0
    void send_collision(std::int32_t slot, const std::array<std::int32_t, 6>& values); // FUN_10033e50
    void leave();                                    // FUN_10034a00
    [[nodiscard]] std::int32_t role() const noexcept { return role_; }
    [[nodiscard]] bool active() const noexcept { return state_ == 1; } // DAT_1018431c
    [[nodiscard]] bool started() const noexcept { return started_; }   // DAT_10184300
    [[nodiscard]] std::int32_t player_slot() const noexcept { return player_slot_; }
    [[nodiscard]] std::int32_t sync_period() const noexcept { return sync_period_; }
    [[nodiscard]] std::uint32_t start_bit() const noexcept { return start_bit_; } // OR into DAT_1017f118.
    [[nodiscard]] bool succeeded() const noexcept { return succeeded_; } // DAT_101842fc
    // DAT_101842e4: a master DA arrived this frame. Otherwise a slave advances DAT_1017ef94
    // itself (FUN_10008a40); the caller owns that clock.
    [[nodiscard]] bool heard_master() const noexcept { return heard_master_; }
    std::array<NativeNetPlayer, 8>& players() noexcept { return players_; }
    [[nodiscard]] const std::array<NativeNetPlayer, 8>& players() const noexcept { return players_; }
    std::int32_t leader{-1};                         // DAT_10177f52 ("SU")
    bool mission_over{};                             // DAT_10184848 (suppresses SS kill credit)
private:
    std::int32_t slot_of(std::uint32_t id) const noexcept; // FUN_10032480
    bool broadcast(std::span<const std::uint8_t> data);     // FUN_100390b0
    void go();                                              // FUN_10034100
    void receive_state(std::int32_t slot, const NativeNetMechState& s, std::int64_t& ticks,
        std::vector<NativeNetEvent>& events);
    NativeNetSession& session_;
    std::array<NativeNetPlayer, 8> players_{};
    std::int32_t mech_count_{};
    std::int32_t player_slot_{};
    std::int32_t role_{};        // DAT_10184320
    std::int32_t state_{1};      // DAT_1018431c: 1 running, 2 alone.
    std::uint32_t master_{};     // DAT_10184340
    std::int32_t found_{};       // DAT_1008df70
    bool started_{};             // DAT_10184300
    std::uint32_t start_bit_{};
    bool succeeded_{};           // DAT_101842fc
    bool last_failed_{};         // DAT_10072410 >= 5
    bool heard_master_{};        // DAT_101842e4
    std::int32_t sync_period_{0x24}; // DAT_101842d8 (0x2d when FUN_10034640 sees session +0x14 & 1)
    std::int64_t next_sync_{};   // DAT_10184348
    std::uint32_t sequence_{};   // DAT_101842f0
    std::uint16_t fired_{};      // DAT_1008d4b0
};

} // namespace mech2
