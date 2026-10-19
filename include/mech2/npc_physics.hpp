#pragma once

#include "mech2/ai.hpp"
#include "mech2/collision.hpp"
#include "mech2/mover_collision.hpp"
#include "mech2/native_damage.hpp"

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
    bool falling_damage_enabled=true);

} // namespace mech2
