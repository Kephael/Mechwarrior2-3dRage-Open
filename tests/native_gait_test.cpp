#include "mech2/assets.hpp"
#include "mech2/native_gait.hpp"
#include "mech2/scene.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
void check(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
void near(float value, float expected, const char* message) {
    check(std::abs(value - expected) < 0.0001f, message);
}
void put32(std::vector<std::uint8_t>& data, std::uint32_t value) {
    for (int i = 0; i < 4; ++i) data.push_back(static_cast<std::uint8_t>(value >> (i * 8)));
}
mech2::Animation fixture() {
    std::vector<std::uint8_t> data;
    put32(data, 1); put32(data, 4);
    put32(data, 0); put32(data, 0);
    put32(data, 0); put32(data, 10); put32(data, static_cast<std::uint32_t>(-20)); put32(data, 10);
    for (auto flag : {1u, 0x10u, 0x800u, 0x400u}) {
        put32(data, flag); put32(data, 0xffffffff);
    }
    auto result = mech2::parse_3di(data);
    check(result.commands.size() == 4, "parser retains shared command footer");
    check(result.commands[2].flags == 0x800 && result.commands[2].selectors[3] == -1,
          "parser retains unsigned flags and signed selectors");
    data.pop_back();
    bool caught = false;
    try { (void)mech2::parse_3di(data); } catch (const std::runtime_error&) { caught = true; }
    check(caught, "partial command footer rejected");
    return result;
}
// FUN_1000e5b0 runs every enabled TSK:3 task: a non-master track keeps its own
// command index and deltas but uses the master's interval and gait state.
void joint_tracks() {
    auto animation = fixture();
    auto joint = animation.tracks[0];
    joint.track_type = 4;
    joint.values = {0.0f, 4.0f, 6.0f, 8.0f};
    animation.tracks.push_back(joint);
    animation.track_count = 2;
    mech2::NativeGaitRuntime gait;
    gait.bind(animation, 0, 10, {1});
    gait.request(mech2::native_requested_gait(0.5f, false));
    gait.advance(3);
    check(gait.track_command(1) == -1, "only the master starts the shared running state");
    gait.advance(3);
    check(gait.track_command(1) == 1, "joint track schedules its own command 1");
    gait.advance(3);
    near(gait.track_delta(1), 1.2f, "joint delta uses its own sample over the shared interval");
    near(gait.track_delta(0), 3.0f, "master delta unaffected");
    gait.advance(7);
    near(gait.track_delta(1), 4.0f, "joint completes its command with the master");
    check(gait.track_command(1) == 2, "joint advances on the same command boundary");
    near(gait.track_delta(5), 0.0f, "unbound tracks report no delta");
    std::cout << "[PASS] FUN_1000e5b0 per-joint TSK:3 clocks\n";
}
// FUN_10008ac0 pushes tasks at the list head and FUN_10008c10 runs from the head, so
// the later TSK:3 tracks run before the master and carry with the interval +0x94 the
// master used, not the one it writes at the same boundary.
void task_order() {
    auto animation = fixture();
    auto joint = animation.tracks[0];
    joint.values = {0.0f, 4.0f, 6.0f, 8.0f};
    animation.tracks.push_back(joint);
    mech2::NativeGaitRuntime gait;
    gait.bind(animation, 0, 10, {1});
    gait.request(mech2::native_requested_gait(0.1f, false)); // Tier1: 10 + 5 ticks.
    gait.advance(1); gait.advance(1);
    check(gait.track_command(1) == 1 && gait.remaining_ticks() == 15, "both tracks schedule command1 over 15 ticks");
    gait.request(mech2::native_requested_gait(1.0f, false)); // Tier3: 10 - 2 ticks.
    gait.advance(15);
    near(gait.track_delta(1), 4.0f, "joint completes command1");
    check(gait.track_command(1) == 2 && gait.remaining_ticks() == 15, "master carries the old interval");
    gait.advance(5);
    near(gait.track_delta(1), 6.0f, "joint carries the same 15-tick interval: 4 + 5*6/15");
    near(gait.track_delta(0), 10.0f - 20.0f / 3.0f, "master: 10 + 5*(-20)/15");
    gait.advance(10);
    check(gait.track_command(1) == 3 && gait.command_index() == 3 && gait.remaining_ticks() == 8,
          "both tracks then use the master's tier3 interval");
    std::cout << "[PASS] FUN_10008c10 head-first TSK:3 task order\n";
}

void timing() {
    mech2::NativeGaitRuntime gait;
    gait.bind(fixture(), 0, 10);
    gait.request(mech2::native_requested_gait(0.5f, false));
    check(!gait.advance(3).command_changed && gait.running(), "activation has no command transition");
    check(gait.advance(3).command_changed && gait.command_index() == 1 && gait.speed_gate(),
          "first processed command selects frame1 and reads actual flag10");
    near(gait.remaining_delta(), 10, "first delta queued");
    near(gait.advance(3).delta, 3, "partial command proportional delta");
    check(gait.speed_gate() && gait.remaining_ticks() == 7, "speed gate lasts entire command interval");
    const auto step = gait.advance(7);
    near(step.delta, 7, "remainder applied before command selection");
    check(step.footstep && gait.command_index() == 2 && !gait.speed_gate(),
          "command boundary clears gate and queues actual footstep");
    near(gait.advance(5).delta, -10, "negative angular/translation deltas retain fraction");
    near(gait.advance(5).delta, -10, "negative remaining delta clamps by sign");
    gait.request({});
    gait.advance(10);
    check(!gait.running() && gait.current_gait() == -1 && gait.command_index() == -1,
          "end command stops only after neutral request");

    gait.bind(fixture(), 0, 10);
    gait.request(mech2::native_requested_gait(0.5f, false));
    gait.advance(0); gait.advance(0);
    near(gait.advance(1000).delta, 10, "large elapsed interval cannot overshoot sample");
    check(gait.command_index() == 2 && gait.remaining_ticks() == -10,
          "at most one command advanced per scheduler call with bounded overrun");
    near(gait.advance(1).delta, -20, "carried overrun consumes following whole sample");
    check(gait.command_index() == 3, "overrun still advances only one command");
    gait.reset();
    check(!gait.running() && gait.current_gait() == -1 && gait.requested_gait() == 0,
          "native reset retains requested gait");

    gait.bind(fixture(), 0, 10);
    gait.request(mech2::native_requested_gait(0.1f, false));
    gait.advance(1); gait.advance(1);
    check(gait.remaining_ticks() == 15, "tier1 uses base plus arithmetic half");
    gait.request(mech2::native_requested_gait(1, false));
    gait.advance(15);
    check(gait.remaining_ticks() == 15, "new tier interval applies after boundary carry");
    gait.advance(15);
    check(gait.remaining_ticks() == 8, "tier3 interval subtracts floor quarter");
}
void requests_and_equipment() {
    check(mech2::native_requested_gait(0.03125f, false).gait == -1, "inclusive neutral threshold");
    check(mech2::native_requested_gait(0.0312501f, false).tier == 1, "above neutral activates tier1");
    check(mech2::native_requested_gait(0.25f, false).tier == 2, "quarter throttle inclusive tier2");
    check(mech2::native_requested_gait(0.75f, false).gait == 1, "three quarters inclusive run");
    check(mech2::native_requested_gait(1, true).gait == 2, "reverse request independent of tier");
    const std::array<std::uint16_t, 2> below{{4999, 5050}};
    const std::array<std::uint16_t, 2> boundaries{{5000, 5049}};
    check(!mech2::native_masc_equipped(below) && mech2::native_masc_equipped(boundaries),
          "native MASC equipment inclusive 5000 exclusive5050");
    mech2::NativeMascState masc{false, 192};
    check(!mech2::native_toggle_masc(masc, false, true) && !masc.enabled, "equipment gates toggle");
    check(!mech2::native_toggle_masc(masc, true, false) && !masc.enabled, "power gates toggle");
    check(mech2::native_toggle_masc(masc, true, true) && masc.enabled && masc.last_check_tick == 192,
          "successful toggle preserves malfunction cadence");
    check(mech2::native_toggle_masc(masc, true, true) && !masc.enabled, "second toggle disables");

    mech2::NativeGaitRuntime gait;
    gait.bind(fixture(), 0, 10);
    gait.request(mech2::native_requested_gait(1, false));
    mech2::native_toggle_masc(masc, true, true);
    masc.last_check_tick = 0;
    check(!mech2::native_masc_check_due(masc, 182, true, gait.speed_gate(), false),
          "enabled equipment cannot malfunction without actual animation gate");
    gait.advance(1); gait.advance(1);
    auto speed = mech2::native_ground_speed_command(1, 10, false, gait.speed_gate(), false, masc.enabled);
    near(speed.target, 15, "actual resource flag enables player MASC speed bonus");
    check(speed.extend_response, "actual gait command requests retained half-second response");
    float heat = 40;
    check(mech2::native_masc_check(masc, 182, true, gait.speed_gate(), false, true, true, 12, heat),
          "due retained draw triggers failure only through actual gait command");
    near(heat, 50, "malfunction increases persistent heat by one quarter");
    speed = mech2::native_ground_speed_command(1, 10, false, gait.speed_gate(), false, masc.enabled);
    near(speed.target, 10, "same controller phase loses MASC speed bonus after failure");
}
// FUN_100196a0/FUN_1001a530 clear running bit 0; FUN_1000bb10 consumes flag 8;
// FUN_1000bc50 selects the player's gait transition sound from 0x1017f638.
void consumers() {
    mech2::NativeGaitRuntime gait;
    gait.bind(fixture(), 0, 10);
    gait.request(mech2::native_requested_gait(0.5f, false));
    gait.advance(3);
    gait.pause();
    check(!gait.running(), "pause clears running bit 0");
    check(!gait.advance(5).command_changed && gait.running() && gait.command_index() == -1,
          "paused master restarts and returns");
    check(gait.advance(3).command_changed && gait.command_index() == 1 && gait.remaining_ticks() == 10,
          "first command after restart");
    near(gait.advance(4).delta, 4, "partial command before pause");
    gait.pause();
    const auto held = gait.advance(4);
    near(held.delta, 0, "paused update applies no delta");
    check(gait.remaining_ticks() == 6 && !held.command_changed, "paused update keeps the remaining ticks");
    near(gait.advance(4).delta, 4, "resumed command continues where it stopped");
    near(gait.accumulated_delta(), 8, "two partial deltas accumulated");

    gait.bind(fixture(), 0, 10);
    gait.request(mech2::native_requested_gait(0.5f, false));
    gait.advance(3); gait.advance(3);
    check(gait.advance(10).footstep && gait.footstep_pending(), "command 0x800 sets world flag 8");
    check(!gait.advance(10).footstep && !gait.footstep_pending() && gait.command_index() == 3,
          "an unconsumed footstep clears at the next command");
    gait.bind(fixture(), 0, 10);
    gait.request(mech2::native_requested_gait(0.5f, false));
    gait.advance(3); gait.advance(3); gait.advance(10);
    check(gait.take_footstep() && !gait.footstep_pending() && !gait.take_footstep(),
          "FUN_1000bb10 consumes flag 8 once");

    std::int32_t previous = -2;
    check(mech2::native_gait_transition_sound(previous, -1, -1) == -1 && previous == -2,
          "settled neutral after load plays nothing");
    check(mech2::native_gait_transition_sound(previous, -1, 0) == 0x12e && previous == -1,
          "walk request from neutral plays word 1");
    check(mech2::native_gait_transition_sound(previous, -1, 0) == -1 && previous == -1,
          "pending request repeats nothing");
    check(mech2::native_gait_transition_sound(previous, 0, 0) == -1 && previous == -2,
          "reached walk: word 5 is -1, settles");
    check(mech2::native_gait_transition_sound(previous, 0, 1) == -1 && previous == 0,
          "run request from walk: word 6 is -1");
    check(mech2::native_gait_transition_sound(previous, 1, 1) == 0x148 && previous == -2,
          "reached run plays word 10");
    check(mech2::native_gait_transition_sound(previous, 2, 0) == 0x119 && previous == 2,
          "walk request while reversing plays word 13");
    check(mech2::native_gait_transition_sound(previous, 0, 0) == 0x12e && previous == -2,
          "walk after reverse uses word 1");
    check(mech2::kNativeNpcFootstepSound == 0x103, "FUN_1000ba90 NPC footstep 0x103");
    // FUN_1000bb10 class 4 (0x1000bbd2): the request becomes the current gait at once,
    // so the next tier cap (current gait 2) applies without an animation transition.
    gait.bind(fixture(), 0, 10);
    gait.request(mech2::native_requested_gait(1, true));
    check(gait.current_gait() == -1 && gait.tier() == 3, "class 1 keeps current gait until the animation");
    gait.adopt_request();
    check(gait.current_gait() == 2, "class 4 copies request +0x88 into current +0x84");
    gait.request(mech2::native_requested_gait(1, false));
    check(gait.requested_gait() == 1 && gait.tier() == 2, "tier cap reads the adopted reverse gait");
    std::cout << "[PASS] gait pause, footstep and transition sound consumers\n";
}

void corpus(const std::string& path) {
    const auto project = mech2::Project::load(path);
    std::size_t count = 0;
    for (const auto& entry : project.entries()) {
        if (entry.category != "ANIM") continue;
        const auto animation = mech2::parse_3di(project.data(entry));
        check(animation.commands.size() == static_cast<std::size_t>(animation.frame_count),
              "every original animation has complete commands");
        mech2::NativeGaitRuntime gait;
        gait.bind(animation, 0, 70);
        for (int tick = 0; tick < 1000; ++tick) {
            const float throttle = tick < 150 ? 0.1f : tick < 350 ? 0.5f : tick < 600 ? 1.0f : 0.0f;
            gait.request(mech2::native_requested_gait(throttle, tick >= 350 && tick < 500));
            const auto step = gait.advance(9);
            check(std::isfinite(step.delta) && std::isfinite(gait.remaining_delta()),
                  "original command progression remains finite");
            check(gait.command_index() >= -1 && gait.command_index() < animation.frame_count,
                  "original command references remain bounded");
        }
        if (entry.id == 19) {
            gait.bind(animation, 0, 70);
            bool walk_gate = false;
            for (int tick = 0; tick < 250; ++tick) {
                gait.request(mech2::native_requested_gait(0.5f, false));
                gait.advance(9);
                walk_gate = walk_gate || gait.speed_gate();
            }
            check(walk_gate && gait.current_gait() == 0, "Timber Wolf walk comes from command loop");
            for (int tick = 0; tick < 250; ++tick) {
                gait.request(mech2::native_requested_gait(1, false)); gait.advance(9);
            }
            check(gait.current_gait() == 1, "Timber Wolf transitions walk to run through markers");
            for (int tick = 0; tick < 250; ++tick) {
                gait.request(mech2::native_requested_gait(1, true)); gait.advance(9);
            }
            check(gait.current_gait() == 2 && gait.tier() == 2, "reverse gait caps retained tier");
            for (int tick = 0; tick < 250; ++tick) { gait.request({}); gait.advance(9); }
            check(!gait.running() && gait.current_gait() == -1, "Timber Wolf stops via command400");
        }
        ++count;
    }
    // FUN_1003bb70 (0x1003bdd2) ASND: TIMBRWLF.BWD word 214 "mecfsmed" is the player's
    // footstep sound (object +0x90).
    for (const auto& entry : project.entries()) {
        if (entry.category != "BWD" || entry.filename != "TIMBRWLF.BWD") continue;
        const auto scene = mech2::load_scene(project, entry);
        check(scene.footstep_sound == 214 && scene.footstep_sound_name == "mecfsmed", "Timber Wolf ASND");
    }
    check(count == 38, "all38 shipped animations decoded");
}
}

int main(int argc, char** argv) {
    try {
        requests_and_equipment(); timing(); joint_tracks(); task_order(); consumers();
        if (argc > 1) corpus(argv[1]);
        std::cout << "Native gait command, timing and equipment checks passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
