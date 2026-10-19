#pragma once

#include "mech2/math.hpp"

#include <cstdint>

namespace mech2 {

struct NativeAirborneInput {
    math::Vec3 velocity{}; // World units/native tick; 181 ticks/second.
    float heading_sine{}; // Cached before this update's yaw integration.
    float heading_cosine{1.0f};
    float gravity{};      // World units/native tick squared.
    float speed_coefficient{}; // Mover +0x88, after environment division.
    float jet_thrust{};   // Mover +0xec: jet count / movement rating * 0.1184.
    float vertical_damping_denominator{100000.0f}; // DAT_101808c0 / PLNT payload +32.
    float rudder{};       // Native input +0x0c; only its near-zero test matters here.
    bool grounded{};
    bool jump_held{};
    std::int32_t fuel_ticks{}; // Counter visible when this physics phase executes.
    bool operational{true};  // Mover state +0xa0 == 2.
    bool jet_left{};      // Input byte +0x1e; priority over subsequent directions.
    bool jet_right{};     // Input byte +0x1f.
    bool jet_forward{};   // Input byte +0x20.
    bool jet_backward{};  // Input byte +0x21.
};

struct NativeAirborneMotion {
    math::Vec3 velocity{};
    math::Vec3 displacement{};
    math::Vec3 acceleration{};
};

// The native horizontal branch ignores the operational-state gate here.
bool native_uses_airborne_motion(bool grounded, bool jump_held,
                                 std::int32_t fuel_ticks);

// FUN_100196a0 airborne/held-jet branch before collisions and terrain contact.
// Caller must select this branch using native_uses_airborne_motion; grounded
// non-jumping movement belongs to native_ground_axis instead. Nonpositive time
// preserves velocity and produces zero displacement.
NativeAirborneMotion native_airborne_motion(const NativeAirborneInput& input,
                                            std::int32_t elapsed_ticks);

} // namespace mech2
