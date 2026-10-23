#pragma once

#include "mech2/ai.hpp"
#include "mech2/collision.hpp"
#include "mech2/mover_collision.hpp"
#include "mech2/native_damage.hpp"

#include <functional>
#include <span>
#include <vector>

namespace mech2 {

struct NativeNpcPhysicsEvent {
    std::uint32_t unit_id{};
    NativeDamageEvent event;
};

// FUN_10018bc0 runs mover physics before the later controller dispatch. Bound
// NPCs consume their retained controller targets, with native tick velocities.
// The player snapshot and NPC peers are visited in ascending registry order;
// each NPC's updated snapshot is visible to the following movers. No geometry
// is invented for unbound NPCs. AI intent, jump commands and thermal controllers
// remain separate from this common ground/free-fall physics stage.
std::vector<NativeNpcPhysicsEvent> advance_native_npc_physics(
    std::span<NpcMechUnit> units,NativeMoverCollisionPeer player,
    std::span<const NativeStaticObstacle> obstacles,std::int32_t elapsed_ticks,
    float gravity_multiplier,NativeRandomSequence& random,
    bool falling_damage_enabled=true,
    // Detached parts (native_detached_part_contact); each contact appends the part and the
    // mover's velocity (+0xf4) to `kicks` for FUN_10015d30.
    std::span<const NativeStaticObstacle> detached_parts={},
    std::vector<std::pair<std::int32_t,math::Vec3>>* kicks=nullptr,
    // DAT_101808c0 (PLNT +32, the horizon distance): the rising-jet damping denominator of
    // native_airborne_motion for every mover.
    float vertical_damping_denominator=100000.0f,
    // DAT_101808c4 (PLNT +44 as 16.16, else 0.125): the slope term's projection threshold.
    float slope_threshold=0.125f,
    // FUN_1000cc40 on the wreck (power state 4) with this object id, at the point the native
    // code calls it: a mover touching it (FUN_1000c190), or the wreck's own contact or landing
    // faster than 5.38 units a tick (0x10019ea4, 0x1001a21c). True when it flew apart (mover
    // +0x10d bit 0); later movers then skip it. Each call is also reported as a 0x1000cc40 event.
    const std::function<bool(std::int32_t)>& shatter={});

} // namespace mech2
