#include "mech2/native_net.hpp"
#include "mech2/sim.hpp"

#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

using namespace mech2;

namespace {

void check(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}

bool type(NativeHudState& hud, std::uint16_t key, std::optional<NativeChatOut>& sent, std::int32_t slot = 2) {
    return native_message_key(hud, key, slot, "Wolf", sent);
}

void test_config() {
    // A 0x17-byte file whose every byte is 7.
    const std::vector<std::uint8_t> file(0x17, 7);
    const auto net = native_game_config(file, 1);
    check(net.bytes[5] == 2 && net.bytes[1] == 0 && net.bytes[0] == 7 && net.bytes[0x16] == 7, "session +5/+1");
    const auto solo = native_game_config(file, 0);
    check(solo.bytes[9] == 1 && solo.bytes[0x0a] == 7 && solo.bytes[0x0b] == 0 && solo.bytes[0x16] == 0,
        "single player +9 and +0x0b..+0x16");
    const auto forced = native_game_config(file, 2);
    check(forced.bytes[4] == 1 && forced.bytes[0] == 0 && forced.bytes[2] == 1 && forced.bytes[3] == 1, "network > 1");
    // A short file stays zero-filled (HeapAlloc flags 9).
    const std::vector<std::uint8_t> shortfile{0, 0, 0, 0, 0, 0, 0, 0, 1};
    const auto cfg = native_game_config(shortfile, 1);
    check(cfg.regenerate() && !cfg.team_play() && cfg.bytes[0x10] == 0, "regenerate byte 8, zero padding");
}

void test_text_bands() {
    // 640x480, a 640x16 band shape, a 7-pixel font. Surface (0, 0, 639, 479); fractions
    // w = (640 << 16) / 640 = 65536, h = (16 << 16) / 480 = 2184; centre (320, 240).
    // y0 = round16(-240 * 2184) + 240 = -8 + 240, y1 = round16(239 * 2184) + 240 = 8 + 240.
    const auto bands = native_hud_text_bands(640, 480, (640u << 16) | 16u, 7);
    check(bands[0].band == NativeHudRect{0, 0, 639, 16}, "slot 0 moves to the top edge");
    check(bands[1].band == NativeHudRect{0, 464, 639, 480}, "slot 1 moves down by y0");
    // x = round16(639 * 0x28f) = 6; y = (16 + 1 - 7) / 2 = 5.
    check(bands[0].x == 6 && bands[0].y == 5 && bands[1].x == 6 && bands[1].y == 5, "text origin");
    NativeHudText text;
    check(text.show("one", 0, 0x712, 0x32, 0) && text.slots[0].font == 1, "font 0 becomes 1");
    check(text.show("two", 0, 0x712, 0x32, 0) && text.slots[1].active, "the second slot fills");
    check(!text.show("low", 0, 0x712, 0x31, 0), "lower priority than every slot is rejected");
    check(text.show("prompt", 1, 0x1536, 100, 1) && text.slots[0].text == "prompt",
          "a higher priority replaces the earlier lowest slot");
}

void test_shift() {
    check(native_shift_char('a') == 'A' && native_shift_char('z') == 'Z', "toupper");
    check(native_shift_char('1') == '!' && native_shift_char('0') == ')' && native_shift_char('9') == '(', "digits");
    check(native_shift_char(',') == '<' && native_shift_char('-') == '_' && native_shift_char('.') == '>', "punctuation");
    check(native_shift_char('/') == '?' && native_shift_char(';') == ':' && native_shift_char(':') == ':', "slash, semicolon");
    check(native_shift_char('[') == '{' && native_shift_char('\\') == '|' && native_shift_char(']') == '}', "brackets");
    check(native_shift_char('\'') == '"' && native_shift_char('`') == '~' && native_shift_char('=') == '=', "quote, grave, equals");
}

void test_editor() {
    NativeHudState hud;
    hud.network = true;
    std::optional<NativeChatOut> sent;
    check(native_hud_command(hud, CommandId::StarmateMenu) && hud.communication == -1, "STARMATE_MENU opens to all");
    check(type(hud, 'h', sent) && type(hud, 'i', sent) && hud.message == "hi", "append");
    check(type(hud, kNativeKeyShift | '1', sent) && hud.message == "hi!", "shifted 1");
    check(type(hud, kNativeKeyShift | 'x', sent) && hud.message == "hi!X", "shifted letter");
    check(type(hud, 8, sent) && hud.message == "hi!", "backspace");
    check(!type(hud, kNativeKeyAlt | 'q', sent) && hud.message == "hi!", "alt is not consumed");
    check(!type(hud, 1, sent) && !type(hud, 0x7f, sent), "control characters are not consumed");
    check(!type(hud, kNativeKeyCtrl | 'q', sent) && hud.communication == -1, "other ctrl keys pass");
    check(type(hud, '\r', sent) && sent && sent->target == -1 && sent->text == "hi!" && sent->echo == "Wolf: hi!",
        "Enter sends to everyone");
    check(hud.communication == 0 && hud.message.empty(), "send clears");

    sent.reset();
    hud.communication = -1;
    hud.message = "go";
    check(type(hud, kNativeKeyCtrl | 'e', sent) && sent && sent->target == -3, "CTRL-E enemy");
    sent.reset();
    hud.communication = -1;
    hud.message = "go";
    check(type(hud, kNativeKeyCtrl | 'f', sent) && sent && sent->target == -2, "CTRL-F friendly");
    sent.reset();
    hud.communication = 3;
    check(!type(hud, kNativeKeyCtrl | 'e', sent) && !sent && hud.communication == 3, "CTRL-E needs the all prompt");
    check(type(hud, '\r', sent) && sent && sent->target == 3 && sent->text.empty(), "Enter to player 3");
    sent.reset();
    hud.communication = 2; // The player's own slot sends to slot 0.
    check(type(hud, '\r', sent) && sent && sent->target == 0, "own slot maps to 0");

    sent.reset();
    hud.communication = -1;
    hud.message = "abc";
    check(type(hud, 0x1b, sent) && hud.communication == 0 && hud.message.empty() && !sent, "Esc aborts");

    hud.communication = -1;
    hud.message = std::string(40, 'm');
    check(type(hud, 'x', sent) && hud.message.size() == 40, "full buffer swallows keys");
    check(type(hud, '\r', sent) && !sent && hud.communication == 0 && hud.message.size() == 40,
        "Enter on a full buffer closes without sending");
    hud.message.clear();
    hud.communication = 1;
    check(type(hud, 8, sent) && hud.message.empty(), "backspace at the start");

    NativeHudState solo;
    check(!native_hud_command(solo, CommandId::StarmateMenu) && solo.communication == 0, "single player keeps 0");
}

void test_text_slots() {
    NativeHudText text;
    check(text.show("a", 1, 100, 0x50, 0) && text.show("b", 0, 50, 0x32, 0), "two free slots");
    check(text.slots[1].font == 1 && text.slots[1].expires == 50, "font at least 1, expiry");
    // Lowest priority not above 0x32: slot 1 (0x32).
    check(text.show("c", 1, 10, 0x32, 5) && text.slots[1].text == "c" && text.slots[0].text == "a", "replace lowest");
    check(!text.show("d", 1, 10, 0x10, 5), "outranked");
    text.update(15);
    check(text.slots[0].active && !text.slots[1].active, "expiry at now >= expires");
}

void test_track_cycle() {
    std::array<NativeHudInput::Mech, 3> mechs{};
    mechs[1].flags = 0x4800;
    std::int32_t tracked = 0;
    native_track_cycle(tracked, 0, mechs, true, false);
    check(tracked == 2, "advance skips +0x15 & 0x48");
    native_track_cycle(tracked, 0, mechs, true, false);
    check(tracked == 0, "advance wraps");
    native_track_cycle(tracked, 0, mechs, false, false);
    check(tracked == 2, "back wraps");
    native_track_cycle(tracked, 2, mechs, false, true);
    check(tracked == 2, "reset to the player");
    mechs[0].flags = mechs[2].flags = 0x800;
    native_track_cycle(tracked, 2, mechs, true, false);
    check(tracked >= 0 && tracked < 3, "all blocked terminates");
}

void test_flow() {
    std::array<NativeHudInput::Mech, 2> mechs{};
    NativeHudState hud;
    hud.network = true;
    hud.communication = -1;
    NativeNetFlow flow;
    NativeNetFrameInput in;
    in.network = true;
    in.role = 1;
    in.regenerate = true;
    in.mechs = mechs;
    in.now = 1000;
    in.player_destroyed = true;
    auto out = native_net_frame(flow, hud, in);
    check(flow.deadline == 1000 + 0x43e && !flow.exit_prompt && flow.voice_at == 1000 + 0x108, "network death timers");
    check(hud.communication == 0 && out.vision_off && out.notices.empty(), "death closes the prompt");
    in.now = 1000 + 0x108 + 1;
    out = native_net_frame(flow, hud, in);
    check(out.voice && flow.voice_at == 0, "voice once passed");
    in.now = 1000 + 0x43e + 1;
    out = native_net_frame(flow, hud, in);
    check(flow.view == 2 && flow.deadline == 0 && flow.exit_prompt, "regenerate prompt");
    in.command = CommandId::NextTarget;
    out = native_net_frame(flow, hud, in);
    check(!out.command && !out.respawn, "prompt swallows commands");
    in.command = CommandId::Spacebar;
    out = native_net_frame(flow, hud, in);
    check(out.respawn && flow.view == 0 && !flow.exit_prompt && flow.deadline == 0, "SPACEBAR regenerates");

    // Without config +8: the tracking camera.
    NativeNetFlow track;
    in.regenerate = false;
    in.command = CommandId::Unknown;
    in.now = 0;
    in.player_slot = 0;
    native_net_frame(track, hud, in);
    in.now = 0x43e + 1;
    out = native_net_frame(track, hud, in);
    check(track.view == 1 && track.advance && track.deadline == -1 && out.notices.size() == 1 &&
        out.notices[0].text == "Press SPACEBAR to advance viewpoint, or CTRL-Q to exit." &&
        out.notices[0].ticks == 0x58610, "tracking prompt");
    in.command = CommandId::Spacebar;
    native_net_frame(track, hud, in);
    check(track.tracked == 1, "SPACEBAR advances the tracked slot");
    in.command = CommandId::ExitSim;
    native_net_frame(track, hud, in);
    check(track.exit, "CTRL-Q exits");

    // Single player: the exit prompt then the automatic exit.
    NativeNetFlow solo;
    in = {};
    in.player_destroyed = true;
    in.now = 10;
    out = native_net_frame(solo, hud, in);
    check(solo.exit_prompt && solo.deadline == 10 + 0x71c && out.notices.size() == 1 &&
        out.notices[0].text == "Press CTRL-Q to exit..." && out.notices[0].ticks == 0x1536 && out.cheat_keys,
        "single player prompt");
    in.now = 10 + 0x71c + 1;
    native_net_frame(solo, hud, in);
    check(solo.exit && solo.view == 0, "single player exit");

    // Alive: commands pass through and the message prompt takes keys first.
    NativeNetFlow alive;
    in = {};
    in.network = true;
    in.command = CommandId::NextTarget;
    out = native_net_frame(alive, hud, in);
    check(out.command && *out.command == CommandId::NextTarget, "command dispatch");
    hud.communication = -1;
    in.key = 'b';
    out = native_net_frame(alive, hud, in);
    check(!out.command && hud.message == "b", "editor consumes the key");
    in.key = '\r';
    in.command = CommandId::Unknown;
    in.player_name = "Wolf";
    out = native_net_frame(alive, hud, in);
    check(out.chat && out.chat->echo == "Wolf: b", "chat request");

    // Mission over: CTRL-Q prompt with the view cleared.
    NativeNetFlow over;
    over.mission_over = true;
    over.view = 3;
    in = {};
    in.network = true;
    in.role = 1;
    out = native_net_frame(over, hud, in);
    check(over.view == 0 && over.exit_prompt && over.deadline == 0x71c && out.notices.size() == 1, "mission over");
}

void test_start_gate() {
    NativeNetStart start{2, 0};
    NativeNetFlow flow;
    check(!native_net_pass_begin(start, flow, true, 100) && start.deadline == 100 + 0xb5 && flow.view == 0, "arm");
    native_net_pass_end(start);
    check(start.bits == 6, "pass end");
    native_net_pass_begin(start, flow, true, 100 + 0xb5);
    check(flow.view == 0, "not past the deadline");
    native_net_pass_begin(start, flow, true, 100 + 0xb6);
    check(flow.view == 3, "waiting for remote players");
    start.bits |= 1;
    check(native_net_pass_begin(start, flow, true, 400) && flow.view == 0 && start.bits == 0x80000007u, "start");
    flow.view = 0;
    native_net_pass_begin(start, flow, true, 5000);
    check(flow.view == 0, "started stays clear");
    NativeNetStart solo{2, 0};
    native_net_pass_begin(solo, flow, false, 100);
    check(solo.deadline == 0, "single player never waits");
}

void test_score() {
    NativeNetScore score;
    native_net_credit(score, {0, 1, 1, 1}, 0);
    native_net_credit(score, {0, 1, 1, 1}, 0);
    native_net_credit(score, {0, 0, 1, 0}, 0);
    native_net_credit(score, {1, 0, 1, 0}, 0);
    native_net_credit(score, {0, -1, 2, 2}, 0);
    native_net_credit(score, {-2, 1, 1, 1}, 0);
    check(score.kills == 1 && score.matrix[0][1] == 2 && score.matrix[0][0] == 1 && score.matrix[1][0] == 1,
        "kills and matrix");
    check(score.mech_kills[1] == 2 && score.mech_kills[0] == 1 && score.other_kills[2] == 1, "alliance counts");
    std::vector<NativeHudObjective> objectives(2);
    objectives[0].visible = true;
    objectives[0].priority = 2;
    native_net_rank(score, true, true, objectives);
    check(score.leader == -1, "team play does not rank");
    native_net_rank(score, true, false, objectives);
    // Slot 0: 2 - 1 = 1; slot 1: 1; the rest 0. Slot 1 ties slot 0.
    check(score.leader == -2, "tie");
    score.matrix[1][0] = 0;
    native_net_rank(score, true, false, objectives);
    check(score.leader == 0, "leader");
    objectives[1].visible = true;
    score.leader = -1;
    native_net_rank(score, true, false, objectives);
    check(score.leader == -1, "two visible objectives");
}

void test_packets() {
    NativeNetMechState s;
    s.slot = 3;
    s.target = 0x205;
    s.attacker = -1;
    s.flags = 0x412;
    s.front[7] = 0x10000;
    s.internal[0] = -5;
    s.rear = {11, 22, 33};
    s.tick = 0x01020304;
    s.position = {-100, 200, 300};
    s.orientation = {0, 90 << 16, 0};
    s.mover = {1, 2, 3, 4, 5};
    const auto p = native_state_packet(s);
    check(p.size() == 0x85 && p[0] == 'D' && p[1] == 'A' && p[2] == 3 && p[3] == 5 && p[4] == 2, "DA header");
    check(p[5] == 0xff && p[6] == 0xff && p[7] == 0x12 && p[8] == 4, "attacker and flags");
    check(p[0x11] == 11 && p[0x0d] == 22 && p[0x09] == 33, "rear armor order");
    check(p[0x55] == 4 && p[0x58] == 1 && p[0x15 + 28 + 2] == 1 && p[0x35] == 0xfb, "tick, zone 7 front, zone 0 internal");
    check(p[0x59] == 0x9c && p[0x5c] == 0xff && p[0x81] == 5, "position and mover");
    const auto r = native_read_state(p);
    check(r && r->slot == 3 && r->target == 0x205 && r->attacker == -1 && r->rear[2] == 33 && r->tick == 0x01020304 &&
        r->position[0] == -100 && r->orientation[1] == (90 << 16) && r->mover[4] == 5 && r->power_state() == 2,
        "DA round trip");
    check(native_packet_kind(std::vector<std::uint8_t>{'c', 'h', 0}) == NativePacket::Chat, "tags ignore case");
    check(native_packet_kind(std::vector<std::uint8_t>{'X', 'Y'}) == NativePacket::Unknown, "unknown tag");
    const auto we = native_weapons_packet(1, 0x205);
    check(we == std::vector<std::uint8_t>{'W', 'E', 1, 5, 2}, "WE");
    const auto chat = native_chat_packet("hi");
    check(chat && *chat == std::vector<std::uint8_t>{'C', 'H', 'h', 'i', 0}, "CH");
    check(!native_chat_packet(std::string(0x50, 'x')) && native_chat_packet(std::string(0x4f, 'x'))->size() == 0x52,
        "CH limit");
    std::array<bool, kNativeObjectCount> objects{};
    objects[0] = objects[15] = objects[250] = true;
    const auto sn = native_objects_packet(7, objects);
    check(sn.size() == 0x27 && sn[2] == 7 && sn[6] == 0x80 && sn[7] == 0x01 && sn[0x25] == 0 && sn[0x26] == 0,
        "SN bits; the partial last byte is never stored");
    check(native_tag_packet(NativePacket::Go) == std::vector<std::uint8_t>{'G', 'O'}, "GO");
    check(native_collision_packet({1, 2, 3, 4, 5, 6}).size() == 0x1a, "CO size");
}

bool has_notice(const std::vector<NativeNetEvent>& events, const std::string& text) {
    for (const auto& e : events)
        if (e.kind == NativeNetEvent::Kind::Notice && e.notice.text == text) return true;
    return false;
}

void test_loopback() {
    NativeLoopbackNetwork hub(2);
    auto sa = hub.endpoint(0);
    auto sb = hub.endpoint(1);
    NativeNetGame a(*sa, 2, 0), b(*sb, 2, 0);
    for (auto* g : {&a, &b}) {
        g->players()[0].name = "Alpha";
        g->players()[1].name = "Bravo";
        g->players()[1].alliance = 1;
    }
    check(a.role() == 1 && b.role() == 2 && a.player_slot() == 0 && b.player_slot() == 1, "election by DPID");
    std::int64_t ta = 0, tb = 0;
    NativeNetMechState sa_state, sb_state;
    sa_state.slot = 0;
    sb_state.slot = 1;
    sa_state.flags = sb_state.flags = 2;
    std::vector<NativeNetEvent> ea, eb;
    const std::array<bool, kNativeObjectCount> objects{};
    a.update(0, ta, sa_state, objects, ea);
    b.update(0, tb, sb_state, objects, eb);
    check(!a.started() && !b.started() && a.players()[0].ready, "master marks itself ready");
    a.update(1, ta, sa_state, objects, ea);
    check(a.started() && (a.start_bit() & 1), "slave GO starts the master");
    b.update(1, tb, sb_state, objects, eb);
    check(b.started() && (b.start_bit() & 1), "master GO starts the slave");

    // Sync at 0x24: the master's DA sets the slave's clock.
    sa_state.tick = 500;
    a.update(0x24, ta, sa_state, objects, ea);
    b.update(0x24, tb, sb_state, objects, eb);
    check(tb == 500 && b.heard_master() && b.players()[0].state && b.players()[0].state->tick == 500, "slave adopts DA tick");

    // Bravo is destroyed by Alpha.
    sb_state.flags = 4;
    sb_state.attacker = 0;
    sb_state.tick = 600;
    b.update(0x48, tb, sb_state, objects, eb);
    ea.clear();
    a.update(0x48, ta, sa_state, objects, ea);
    NativeNetScore score;
    for (const auto& e : ea)
        if (e.kind == NativeNetEvent::Kind::Kill) native_net_credit(score, e.kill, a.player_slot());
    check(score.kills == 1 && has_notice(ea, "'Bravo' destroyed by 'Alpha'."), "remote kill credit");
    // A repeat DA does not count twice; an older tick is ignored.
    sb_state.tick = 700;
    b.update(0x6c, tb, sb_state, objects, eb);
    ea.clear();
    a.update(0x6c, ta, sa_state, objects, ea);
    check(ea.empty(), "dead once");
    sb_state.flags = 2;
    sb_state.tick = 800;
    b.update(0x90, tb, sb_state, objects, eb);
    ea.clear();
    a.update(0x90, ta, sa_state, objects, ea);
    check(has_notice(ea, "'Bravo' resurrected.") && ea[0].kind == NativeNetEvent::Kind::Respawn, "resurrected");

    // Chat to everyone and to enemies.
    check(a.send_chat({-1, "hello", "Alpha: hello"}), "chat send");
    eb.clear();
    b.update(0x91, tb, sb_state, objects, eb);
    check(has_notice(eb, "Alpha: hello") && eb[0].sound == 0xdc && eb[0].notice.ticks == 0x43e, "chat receive");
    check(a.send_chat({-3, "enemy", ""}), "enemy chat");
    eb.clear();
    b.update(0x92, tb, sb_state, objects, eb);
    check(has_notice(eb, "Alpha: enemy"), "enemy chat reaches alliance 1");
    check(a.send_chat({-2, "friend", ""}), "friendly chat");
    eb.clear();
    b.update(0x93, tb, sb_state, objects, eb);
    check(eb.empty(), "friendly chat skips alliance 1");

    // Weapons fired since the last sync and destroyed objects.
    a.fire_weapons(0x3);
    auto gone = objects;
    gone[4] = true;
    a.update(0xb4, ta, sa_state, gone, ea);
    eb.clear();
    b.update(0xb4, tb, sb_state, objects, eb);
    bool weapons = false, object = false;
    for (const auto& e : eb) {
        weapons = weapons || (e.kind == NativeNetEvent::Kind::Weapons && e.weapons == 3);
        object = object || (e.kind == NativeNetEvent::Kind::DestroyObject && e.object == 4);
    }
    check(weapons, "WE");
    check(object, "SN destroys object 4");
    eb.clear();
    a.update(0xd8, ta, sa_state, gone, ea);
    b.update(0xd8, tb, sb_state, objects, eb);
    object = false;
    for (const auto& e : eb) object = object || e.kind == NativeNetEvent::Kind::DestroyObject;
    check(!object, "SN only on odd syncs");

    // Silence beyond 0x38e ticks hides the slot; the next packet restores it.
    a.update(0xd9, ta, sa_state, objects, ea);
    ea.clear();
    a.update(0xd9 + 0x38f, ta, sa_state, objects, ea);
    check((a.players()[1].flags & 0x4800) == 0x4800 && !ea.empty() && ea[0].kind == NativeNetEvent::Kind::Lost,
        "silent slot lost");
    b.update(0x500, tb, sb_state, objects, eb);
    ea.clear();
    a.update(0x501, ta, sa_state, objects, ea);
    check(!(a.players()[1].flags & 0x4000) && !ea.empty() && ea[0].kind == NativeNetEvent::Kind::Rejoined, "rejoined");

    // Bravo leaves: Alpha is alone (DAT_1018431c 2, role 0).
    b.leave();
    ea.clear();
    a.update(0x502, ta, sa_state, objects, ea);
    check(has_notice(ea, "'Bravo' exited the game.") && a.role() == 0 && !a.active(), "exit and election");
}

void test_simulation() {
    Simulation sim;
    NativeGameConfig config = native_game_config(std::vector<std::uint8_t>(0x17, 0), 1);
    config.bytes[10] = 1;
    sim.set_network(true, 1, config, 1, 2);
    sim.net_mechs()[1] = {true, 1, 0, 0, "Wolf"};
    sim.net_score().kills = 4;
    auto in = sim.native_hud_input();
    check(sim.native_hud().network && in.config_10 && in.player_slot == 1 && in.tracked == 1 && in.kills == 4 &&
        in.mechs[1].name == "Wolf", "network HUD input");
    sim.dispatch_command(CommandId::StarmateMenu);
    check(sim.native_hud().communication == -1, "message prompt");
    sim.native_frame('o', CommandId::Unknown);
    sim.native_frame('k', CommandId::Unknown);
    const auto out = sim.native_frame('\r', CommandId::Unknown);
    check(out.chat && out.chat->text == "ok" && sim.hud_text().slots[0].text == "Wolf: ok" &&
        sim.hud_text().slots[0].expires == 0x2d4, "chat echo through FUN_10002c00");
}

// FUN_10032c00's mover fields and DAT_1008d4b0 (0x10041357) for "WE".
void test_sender() {
    Simulation sim;
    MechLoadout loadout;
    loadout.tonnage = 75;
    loadout.walk_mp = 5;
    loadout.heat_sinks = 15;
    WeaponHardpoint ppc;
    ppc.location = 5;
    ppc.weapon_id = 21;
    ppc.weapon_group = 1;
    loadout.weapons.push_back(ppc);
    sim.init_mech(loadout, {});
    sim.set_network(true, 1, native_game_config({}, 1), 0, 2);
    sim.mutable_state().current_speed = 5.0f * 181.0f;
    check(sim.network_state().mover[0] == 5 << 16, "+0x71 is the speed in world units a tick (+0x2c)");
    AnalogControlState fire;
    fire.fire_primary = true;
    std::uint16_t fired = 0;
    for (int i = 0; i < 40 && !fired; ++i) {
        sim.step(0.05f, fire);
        fired = sim.take_fired_weapons();
    }
    check(fired == 1, "the volley's first round marks record 0 for \"WE\"");
    check(sim.take_fired_weapons() == 0, "the bits are taken once");
}

} // namespace

int main() {
    test_config();
    test_text_bands();
    test_shift();
    test_editor();
    test_text_slots();
    test_track_cycle();
    test_flow();
    test_start_gate();
    test_score();
    test_packets();
    test_loopback();
    test_simulation();
    test_sender();
    std::cout << "native_net tests passed\n";
    return 0;
}
