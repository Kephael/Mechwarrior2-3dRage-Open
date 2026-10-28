#pragma once

#include <cstdint>

namespace mech2 {

// FUN_1003a240, FUN_10019460: native time is 181 ticks per second.
inline constexpr float kMovementTicksPerSecond = 181.0f;
// FUN_10008740: the tick clock DAT_1017ef94 counts a Miles timer (AIL_register_timer with
// LAB_1003b84c, AIL_set_timer_divisor 0x199c) on the 1193180 Hz PIT clock, so it advances
// 1193180 / 6556 = 181.998 ticks per real second while the game's own conversions take 181 a
// second; a 1500 s mission limit (271500 ticks) runs out after 1491.8 real seconds.
inline constexpr double kNativeTimerTicksPerSecond = 1193180.0 / 6556.0;
// Simulation::step takes game seconds (181 ticks); a real second is this many of them.
inline constexpr double kRealToGameSeconds = kNativeTimerTicksPerSecond / kMovementTicksPerSecond;
inline constexpr float kNativeSpeedToKph = 6.516f;
inline constexpr float kSpeedResponseSeconds = 0.2f;
inline constexpr float kYawResponseSeconds = 0.3f;
inline constexpr float kPlayerTorsoResponseSeconds = 0.2f;
inline constexpr float kNpcTorsoResponseSeconds = 0.6f;

// One FUN_1003a280 response update; the time ratio is independent of units.
// This is a repeated approach toward the target, not a constant acceleration.
float movement_response(float current, float target, float elapsed_seconds,
                        float response_seconds);
// FUN_1003a280 on the scalar speed record (physics +0x24..+0x30): its current value +0x2c is
// in world units a tick, so the 1e-7 snap to the target is 1e-7 of those, not of the port's
// units a second. A stopping mover reaches exactly zero speed then, which ends the turn its
// last rudder keeps up (FUN_1001a530 turns only while +0x2c is non-zero).
float speed_response(float current, float target, float elapsed_seconds, float response_seconds);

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
