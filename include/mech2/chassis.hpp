#pragma once

#include "mech2/assets.hpp"
#include "mech2/gameplay.hpp"

namespace mech2 {

// Entry pointers borrow the Project lifetime. Physics values are owned copies.
struct ChassisPhysicsBinding {
    const Entry* model{};
    const Entry* parameters{};
    MechPhysics physics;
};

// Follow a chassis BWD's MGDF reference, including BWD includes. Numeric MGDF
// selectors are authoritative; -1 resolves through native TABL category ID 5.
// Conflicting MGDFs, missing resources and loose-file references are errors.
ChassisPhysicsBinding load_chassis_physics(const Project& project, const Entry& model);

// Match an archive MEK's three-letter prefix through MECH.MTB, then load its
// model and physics. Unknown/non-chassis loadouts fail explicitly.
ChassisPhysicsBinding load_mech_chassis(const Project& project, const Entry& mek);

} // namespace mech2
