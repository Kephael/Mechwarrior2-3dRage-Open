#pragma once

#include "mech2/ai.hpp"
#include "mech2/math.hpp"
#include "mech2/mission_orders.hpp"
#include "mech2/native_random.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <span>
#include <vector>

namespace mech2 {

// Native AI: FUN_100121b0 think, FUN_10012280 AIT interpreter, FUN_100123a0 rule
// merge, FUN_10014290 transitions, FUN_10013580 state handlers, lance order
// execution (FUN_100149b0, FUN_10014ff0, FUN_10014d70) and AI navpoints.
// Target IDs keep native encoding: low byte index, 0x100 navpoint, 0x200 mech,
// 0x400 object, 0x1000 none; 0x2xxx/0x4xxx are sets resolved by FUN_10013ee0.

inline constexpr std::uint16_t kAiNoTarget = 0x1000;
inline constexpr std::uint16_t kAiInactiveState = 12; // FUN_10012a00 for AI movers.

struct NativeAiNav {                 // DAT_10117ef0, stride 0x54.
    std::int32_t exists{1};          // +0x00; NAVP payload +16 for mission navs.
    std::int32_t owner{};            // +0x08: mover | 0x200 when claimed.
    std::int32_t team{};             // +0x0c
    float radius{3000.0f};           // +0x10; FUN_1001cde0 uses 3000.
    math::Vec3 position{};           // +0x18..+0x20
    std::uint16_t flags{};           // +0x24; bit 1 claimed, 0x20 designated.
    std::uint16_t designated_by{};   // +0x26 team bits.
};

struct NativeAiObject {              // DAT_10113f40, stride 0x40 (GT records).
    math::Vec3 position{};
    bool destroyed{};                // Flags & 4.
    bool designated{};               // Flags & 0x20.
    std::uint16_t designated_by{};   // +0x02 team bits.
    float radius{};                  // +0x10 integer: FUN_1003d450's __ftol of the chunk's sphere radius.
    std::uint16_t flags{};           // +0x00 GT payload +0x14: 0x400/0x1000 visible, 0x800 masked.
    std::int32_t team{-1};           // +0x0c from AFFL; FUN_10019420 gives 2 when negative.
    // The chunk has a node and a ray-list node (+0x20, +0x1c): FUN_1001d600 returns -8 without them.
    bool ray_node{true};
};

struct NativeAiTeam {                // DAT_10113ab0, stride 0x38.
    std::int32_t leader{-1};
    std::int32_t affiliation{};      // +0x08, from STAR record +0: the clan (0 Wolf, 1 Jade Falcon).
    std::int32_t formation{-1};       // +0x14, FTBL index.
    std::int32_t alliance{};         // +0x10, from STAR record +4.
    std::vector<std::int32_t> members;
    std::array<float, 8> formation_x{};     // DAT_101125c0 (FTBL, leader-relative).
    std::array<float, 8> formation_z{};
    std::array<float, 8> formation_angle{};
};

struct NativeAiControls {            // Mover +0x4c control record.
    float elevation{};               // +0x00 degrees, positive down.
    float azimuth{};                 // +0x04 degrees.
    float throttle{};                // +0x08; 1/64 is full.
    float rudder{};                  // +0x0c; +-1024 full.
    bool jump{};                     // +0x1d held jets.
    bool jet_left{}, jet_right{};    // +0x1e, +0x1f
    bool jet_forward{}, jet_backward{}; // +0x20, +0x21
    bool trigger{};                  // +0x25
    bool hold{};                     // +0x2f, set by maneuvers 8 and 10.
    bool arrived{};                  // +0x43, set when maneuver 6 arrives.
};

// FUN_10010940 adapter result for a probe or line-of-sight ray.
struct NativeAiRayHit {
    bool hit{};
    std::uint16_t target{kAiNoTarget}; // Hit mover | 0x200, object | 0x400, else none.
    bool passable{};                   // FUN_10020780: walkable normal or type 0x5x.
    math::Vec3 center{};               // The hit node's world sphere centre (+0x34..+0x3c).
};

struct NativeAiMover {
    std::int32_t id{};               // +0x04 registry index.
    std::int32_t team{};             // +0x08
    std::int32_t formation_slot{};   // +0x0c
    std::int32_t kind{1};            // Object +0x00; 1 for mechs.
    bool ai{};                       // Mover +0x10 == 2.
    // Mover +0x10, the GPS record's +0x0e (0x1003d14f): 0 a human slot, 1 a mover that never
    // thinks (FUN_100121b0 returns at once), 2 AI. Every shipped single-player mission has one 0
    // and 2s; the disc's EN01STAR.BWD, which a Trial of Grievance includes, has a 0 and a 1.
    std::int32_t controller{2};
    bool destroyed{};                // +0x14 & 4
    bool hidden{};                   // +0x14 & 2
    bool flag10{};                   // +0x14 & 0x10: states 10/11 and power state 3.
    // Object +0x14 GPS bits (payload +0x1a): 0x40 objective, 0x400/0x1000 visible to the
    // player's sensors (0x1000 lifts the 175000-unit range), 0x800 masked from the player.
    std::uint16_t sensor_flags{};
    float heat{};                    // Mover +0x98
    std::int64_t next_attempt{};     // +0x15a fire cadence (FUN_10023460).
    // Mover physics fields read by the maneuver machine.
    bool grounded{true};             // Object +0x78 ground contact.
    bool blocked{};                  // Mover +0xa4 collision contact.
    std::int32_t contact_mover{-1};  // Object +0x7c: the mover hit this update (FUN_1000bd50), else -1.
    bool movable{true};              // Mover +0x88 nonzero.
    std::int32_t jump_fuel{-2};      // Mover +0xc0
    float jet_thrust{};              // Mover +0xec
    float vertical_velocity{};       // Mover +0xf8, world units per tick.
    math::Vec3 velocity{};           // Mover +0xf4..+0xfc, world units per tick.
    float torso_limit{};             // Mover +0xe0 degrees.
    float collision_radius{};        // Mover +0xe8
    bool jump_table{};               // Mover +0xe4 == 1 selects the jump maneuver table.
    // Maneuver state (FUN_1001f100); +0x178/+0x180 are shared with the torso sweep.
    std::int8_t skill2{1};           // +0x159 from GPS word 4.
    std::uint32_t behaviour{};       // +0x19e
    std::int16_t maneuver{-1};       // +0x170
    std::int16_t last_maneuver{-1};  // +0x172
    std::int32_t maneuver_request{}; // +0x174
    std::int64_t timer_17c{};        // +0x17c
    std::int32_t value_184{};        // +0x184
    std::uint16_t obstacle_target{}; // +0x188
    std::int64_t obstacle_tick{};    // +0x18c
    std::int16_t obstacle_side{};    // +0x190
    float probe_scale{1.0f};         // +0x192
    bool jets_locked{};              // +0x196
    float last_horizontal{};         // +0x19a
    std::array<std::int8_t, 8> zone_hits{}; // +0x1a2 attackers per octant of this mover.
    float distance{};                // +0xc4 3D distance of the last validation.
    bool designated{};               // +0x14 & 0x20 with team bits +0x16.
    std::uint16_t designated_by{};   // +0x16 team bits.
    bool weapons_exhausted{};        // FUN_10020b50
    std::int32_t rating{};           // +0x150, FUN_1003f830 MEK rating.
    math::Vec3 position{};
    float heading_deg{};             // +0x60
    // AI record.
    std::uint16_t state{kAiInactiveState}; // +0x14a
    std::uint16_t state_target{};          // +0x14c
    std::uint16_t target{};                // +0x14e
    std::uint16_t flags152{};
    std::int32_t hostile_to_player{};      // +0x154
    std::uint16_t event_code{};            // +0x144
    std::uint16_t event_value{};           // +0x146
    std::uint16_t stack_depth{};           // +0x140
    std::array<std::uint32_t, 2> stack{};  // +0x128: state | target << 16.
    std::uint32_t own_nav{kAiNoTarget};    // +0x16a
    std::uint32_t current{kAiNoTarget};    // +0xdc
    std::array<std::int16_t, 3> ait{0, 0, 0}; // +0x11c..+0x124 AIT IDs (0 empty).
    std::vector<const AitStateRule*> rules;   // +0x118
    std::int32_t range_15e{25000}, range_162{25000}, range_166{25000};
    std::int64_t timer_178{};              // +0x178 sweep / maneuver timer.
    std::int32_t value_180{};              // +0x180 sweep direction / maneuver phase or side.
    // +0x180 again for the player: the throttle FUN_10016010 saved on its last clear frame
    // (FUN_10020490's edge walk takes it). Kept apart from value_180 because the --ai-pilot
    // harness runs the AI states on the player's mover, which the original never does.
    float autopilot_throttle{};
    float horizontal{};                    // +0xc0
    float bearing{};                       // +0xd4
    float elevation{};                     // +0xd8
    NativeAiControls controls;
};

struct NativeAiWorld {
    std::vector<NativeAiMover> movers;     // Index is the mover ID.
    // DAT_1017ffa4 (the lairdo code): set 0x4200 also takes the player's friends (alliance 0).
    bool any_target{};
    std::vector<NativeAiTeam> teams;
    // DAT_10113e30, indexed by an affiliation (AFFL, STAR +0): the alliance of the last STAR
    // record with it (FUN_100408e0). Objects take their alliance from here (FUN_10019420),
    // movers from their team. The table is zero until a record names the affiliation.
    std::array<std::int32_t, 8> affiliation_alliance{};
    std::vector<NativeAiNav> navs;
    std::vector<NativeAiObject> objects;
    std::span<const AitTable> ait_tables;  // AIT ID n is the table whose id is n.
    NativeOrderSystem* orders{};
    std::int32_t player{};                 // DAT_1017f0a8
    std::int64_t now{};                    // DAT_1017ef94 ticks.
    std::int32_t elapsed{};                // DAT_1017ef9c ticks this update.
    bool player_lance_ordered{};           // DAT_1017ffb0
    bool reticle_target{};                 // DAT_10180c30: set by FUN_1001db40, cleared by cycling.
    // Test harness only (no original counterpart): the player's mover thinks like an AI
    // mover so scripted runs can play a mission through.
    bool pilot_player{};
    NativeRandomSequence* random{};
    // FUN_10023460, given the relative-bearing argument. The callee owns cadence.
    std::function<void(NativeAiMover&, float)> fire_attempt;
    // FUN_10010940 scene ray query, excluding the given mover.
    std::function<NativeAiRayHit(const math::Vec3&, const math::Vec3&, std::int32_t)> ray;
    // FUN_10030600(radio message, speaker formation slot).
    std::function<void(std::int32_t, std::int32_t)> radio;
    // FUN_10013c20's mover +0xa0 writes: true for |= 3 (states 10/11 shut the reactor
    // down), false for = 0 (the next state entry with +0x14 & 0x10 set restarts it).
    std::function<void(std::int32_t, bool)> power;
    // FUN_10044750 on the member given a type-0x1000 order (FUN_10014ff0).
    std::function<void(std::int32_t)> nuke;
};

// FUN_10014b90 selection tables (identical for mover kinds 1..8).
[[nodiscard]] std::int16_t native_ait_for_order(int order_index, bool leader) noexcept;
// FUN_100138e0.
[[nodiscard]] float native_ai_engagement_range(const NativeAiWorld& world, std::uint16_t target) noexcept;
// FUN_10012560 / FUN_10012a00 per AI mover: ranges, slot 0 AIT, inactive state.
void native_ai_initialize(NativeAiWorld& world, NativeAiMover& mover, std::span<const std::uint16_t, 8> gps_words);
// FUN_100123a0.
void native_ai_rebuild_rules(const NativeAiWorld& world, NativeAiMover& mover);
// FUN_10012a00: a destroyed mover's AI leaves its state and targets (state 12 for an AI mover).
void native_ai_deactivate(NativeAiWorld& world, NativeAiMover& mover);
// FUN_100138c0 / FUN_1001d840. Records metrics; returns true when valid.
bool native_ai_validate(NativeAiWorld& world, NativeAiMover& mover, std::uint16_t target);
// FUN_100145a0: the player's own record takes state 3 against a mover it hit or met.
void native_ai_player_attacks(NativeAiWorld& world, std::int32_t victim);
// FUN_1001cfd0: cycle +0xdc by step (0 resets to the first valid mech) under the
// validator filter bits: navs reject 0xe, mechs 0x15, objects 0x23; 0x100 skips
// unclaimed navs; 0x10000 needs objective bit 0x40; 0x20000 friendly, 0x40000 enemy.
void native_ai_cycle_target(NativeAiWorld& world, NativeAiMover& mover, int step, std::uint32_t flags);
// FUN_10016010's steering for the player's autopilot: FUN_10020490 avoids an obstacle
// (true: it set rudder and throttle), else FUN_10013a90 steers the rudder at +0xd4.
bool native_ai_autopilot_steer(NativeAiWorld& world, NativeAiMover& mover);
// FUN_1001de30 for the player: the nearest enemy (0x40008) within 175000 units,
// confirmed by FUN_1001d840; otherwise the previous target is kept.
void native_ai_nearest_enemy(NativeAiWorld& world);
// FUN_1001db40 for the player with the renderer's picked target code (0 when nothing
// is under the reticle); sets DAT_10180c30 so sensor gates are bypassed.
void native_ai_target_picked(NativeAiWorld& world, std::uint16_t picked);
// FUN_10019400 / FUN_10019420 alliance: 0 friendly, 1 enemy, 2 neutral (as stored by STAR).
[[nodiscard]] std::int32_t native_ai_alliance(const NativeAiWorld& world, std::uint16_t target) noexcept;
// FUN_10014290.
void native_ai_transition(NativeAiWorld& world, NativeAiMover& mover, std::int16_t next_state,
    std::uint16_t target, bool push);
// FUN_100149a0 when a team's current order changes (FUN_100149b0).
void native_ai_activate_team(NativeAiWorld& world, std::int32_t team);
// FUN_10012520 at mission start: FUN_10019370 slot renumbering, then activation.
void native_ai_start_mission(NativeAiWorld& world);
// FUN_100146b0 / FUN_10014820 / FUN_10014720: point is a formation slot,
// zero selects the player-led lance. Radio is issued after an accepted command.
[[nodiscard]] std::int32_t native_ai_command_point(const NativeAiWorld& world, std::int32_t point);
bool native_ai_player_order(NativeAiWorld& world, std::int32_t point, std::int16_t order);
// FUN_10019280: formation position and angle for a mover.
bool native_ai_formation_point(const NativeAiWorld& world, std::int32_t mover, math::Vec3& position, float& angle);
// One FUN_100121b0 think.
void native_ai_think(NativeAiWorld& world, NativeAiMover& mover);
// FUN_1001ce70: release a claimed navpoint, renumbering later references.
void native_ai_release_nav(NativeAiWorld& world, std::int32_t mover, std::uint32_t nav);
// FUN_1001d840 designation, after the target passed its radar validation. The player
// designates a navpoint by entering its radius; a designate request (control +0x3a)
// marks a mech or object within its radius + 20000 for the mover's team. Returns the
// player HUD code DAT_10180c2c: 0 none, 1 designated, 2 too far, 3 already designated.
// Off autopilot (controller +0xbc != 1) the player's arrival at a nav marks it, plays
// sound 0xe7 (arrived is set) and moves +0xdc to the next nav (FUN_1001dd90(obj, 1, 0)).
std::int32_t native_ai_designate(NativeAiWorld& world, NativeAiMover& mover, bool request,
    bool autopilot = false, bool* arrived = nullptr);
// FUN_1000a2e0 for an order target (index | category << 8) and team.
[[nodiscard]] bool native_ai_designated(const NativeAiWorld& world, std::uint16_t target, std::int32_t team) noexcept;
// FUN_10020a80: ray from the mover at height from_y to its validated target (+0xc8).
bool native_ai_line_clear(const NativeAiWorld& world, const NativeAiMover& mover, float from_y);
// FUN_10020d90, called as each weapon arms (FUN_10040ff0, FUN_10041c90). A guided
// weapon (catalog +0x18) or catalog entry 0x15 may make the shooter's target dodge.
void native_ai_evade(NativeAiWorld& world, const NativeAiMover& shooter, std::size_t catalog_index, bool guided);

} // namespace mech2
