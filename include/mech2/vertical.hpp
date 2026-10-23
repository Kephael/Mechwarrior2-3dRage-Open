#pragma once

#include <cstdint>

namespace mech2 {

// FUN_100196a0 uses world units/tick, world units/tick^2 and 181 ticks/second.
struct NativeVerticalAxis {
    float velocity{};
    float displacement{};
};

float native_vertical_gravity(float gravity_multiplier);
NativeVerticalAxis native_vertical_axis(float velocity, float acceleration,
                                        std::int32_t elapsed_ticks);

// The native caller sends this amount separately to locations 8 and 7.
// The enabled flag represents its explicit falling-damage option gate;
// downstream invulnerability/network/damage-system gates are separate.
float native_landing_damage(float velocity, bool enabled = true);

struct NativeGroundContact {
    float position_y{};
    float velocity{};
    bool grounded{};  // Native object +0x78, including its small positive epsilon.
    bool airborne{}; // Native object +0x80 & 4: a distinct clearance threshold.
    bool landed{};   // Negative clearance gap triggered the native snap branch.
    float damage_per_leg{};
};

NativeGroundContact native_ground_contact(float proposed_y, float velocity,
                                          float terrain_y, float clearance,
                                          bool falling_damage_enabled = true);

// End-of-update scalar-speed adjustment from the sampled face normal.
// This does not immediately change position or horizontal velocity.
float native_terrain_slope_speed_adjustment(float normal_x, float normal_z,
                                           float heading_sine, float heading_cosine,
                                           float gravity, std::int32_t elapsed_ticks,
                                           bool grounded,
                                           float projection_threshold = 0.125f); // DAT_101808c4

} // namespace mech2
