#pragma once

#include <cstdint>

namespace mech2 {

// FUN_1003a240, FUN_10019460: native time is 181 ticks per second.
inline constexpr float kMovementTicksPerSecond = 181.0f;
inline constexpr float kNativeSpeedToKph = 6.516f;
inline constexpr float kSpeedResponseSeconds = 0.2f;
inline constexpr float kYawResponseSeconds = 0.3f;
inline constexpr float kPlayerTorsoResponseSeconds = 0.2f;
inline constexpr float kNpcTorsoResponseSeconds = 0.6f;

// One FUN_1003a280 response update; the time ratio is independent of units.
// This is a repeated approach toward the target, not a constant acceleration.
float movement_response(float current, float target, float elapsed_seconds,
                        float response_seconds);

struct NativeGroundAxis {
    float velocity{};       // World coordinate units per native tick.
    float displacement{};   // World coordinate units during this update.
};

// Grounded, non-jumping branch of FUN_100196a0, before collision/terrain.
// Preserve native units explicitly: these are not metres per second.
NativeGroundAxis native_ground_axis(float velocity, float target_velocity,
                                   std::int32_t elapsed_ticks);

// FUN_1001a530: the ordinary grounded yaw command. Native speed is the
// smoothed mover scalar (+0x2c), in world coordinate units per tick.
float native_ground_yaw_rate(float native_speed, float normalized_rudder);

// FUN_1003efc0 / FUN_10019460 / FUN_100081d0 / FUN_1001a530:
// undamaged forward speed at full throttle, in world units per native tick.
float native_maximum_ground_speed(std::int32_t walk_mp, float gravity_multiplier = 1.0f);

} // namespace mech2
