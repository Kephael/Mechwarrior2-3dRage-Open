#include "mech2/airborne.hpp"

#include <bit>
#include <cmath>

namespace mech2 {
namespace {
constexpr float kEpsilon = std::bit_cast<float>(std::uint32_t{0x33d6bf95});

math::Vec3 directional_drag(const NativeAirborneInput& in) {
    const float speed = std::sqrt(in.velocity.x * in.velocity.x +
                                  in.velocity.z * in.velocity.z);
    const float reference_speed = in.speed_coefficient * 0.0390625f;
    if (speed <= kEpsilon || reference_speed <= kEpsilon ||
        in.jet_thrust <= kEpsilon) {
        return {};
    }
    // Preserve the executable's fitted linear/quadratic curve and operations.
    // No replacement damping is invented for its singular reference speeds.
    const double reference = reference_speed;
    const double square = reference * reference;
    const double quadratic = (static_cast<double>(in.jet_thrust) / reference *
                              static_cast<double>(-0.33333334f) + in.jet_thrust) /
                             (square - reference * 0.75);
    const double linear = (in.jet_thrust - square * quadratic) / reference;
    const double magnitude = -(linear + static_cast<double>(speed) * quadratic) * speed;
    return {static_cast<float>(in.velocity.x / static_cast<double>(speed) * magnitude),
            0.0f,
            static_cast<float>(in.velocity.z / static_cast<double>(speed) * magnitude)};
}
} // namespace

bool native_uses_airborne_motion(bool grounded, bool jump_held,
                                 std::int32_t fuel_ticks) {
    return !grounded || (jump_held && fuel_ticks > 0);
}

NativeAirborneMotion native_airborne_motion(const NativeAirborneInput& in,
                                            std::int32_t elapsed_ticks) {
    NativeAirborneMotion out;
    out.velocity = in.velocity;
    if (elapsed_ticks <= 0) return out;

    out.acceleration.y = -in.gravity;
    const bool firing = in.jump_held && in.fuel_ticks > 0 && in.operational;
    if (firing) {
        float damping = 0.0f;
        if (in.velocity.y > kEpsilon) {
            damping = static_cast<float>((static_cast<double>(in.gravity) - in.jet_thrust) /
                       in.vertical_damping_denominator * in.velocity.y * 3620.0);
        }
        out.acceleration.y = static_cast<float>(static_cast<double>(in.jet_thrust) -
                                               in.gravity + damping);

        // Turning redirects jet power even if no directional byte is held.
        const bool steering = std::abs(in.rudder) >= kEpsilon;
        const bool directional = in.jet_left || in.jet_right ||
                                 in.jet_forward || in.jet_backward;
        if (steering || directional) {
            out.acceleration.y = in.velocity.y < kEpsilon ? 0.0f : -in.gravity;
        }
        if (!steering && directional) {
            const auto drag = directional_drag(in);
            out.acceleration.x = drag.x;
            out.acceleration.z = drag.z;
            if (in.jet_left) {
                out.acceleration.x -= in.heading_cosine * in.jet_thrust;
                out.acceleration.z += in.heading_sine * in.jet_thrust;
            } else if (in.jet_right) {
                out.acceleration.x += in.heading_cosine * in.jet_thrust;
                out.acceleration.z -= in.heading_sine * in.jet_thrust;
            } else if (in.jet_forward) {
                out.acceleration.x += in.heading_sine * in.jet_thrust;
                out.acceleration.z += in.heading_cosine * in.jet_thrust;
            } else {
                out.acceleration.x -= in.heading_sine * in.jet_thrust;
                out.acceleration.z -= in.heading_cosine * in.jet_thrust;
            }
        }
    } else if (in.grounded && std::abs(in.velocity.y) < kEpsilon) {
        out.velocity.y = 0.0f;
        out.acceleration.y = 0.0f;
    }

    const float ticks = static_cast<float>(elapsed_ticks);
    const auto integrate = [ticks](float velocity, float acceleration,
                                   float& new_velocity, float& displacement) {
        new_velocity = static_cast<float>(static_cast<double>(ticks) * acceleration + velocity);
        displacement = static_cast<float>((static_cast<double>(velocity) +
                       static_cast<double>(ticks) * acceleration * 0.5) * ticks);
    };
    integrate(out.velocity.x, out.acceleration.x, out.velocity.x, out.displacement.x);
    integrate(out.velocity.z, out.acceleration.z, out.velocity.z, out.displacement.z);
    // Native horizontal deadband also discards this update's displacement.
    if (std::abs(out.velocity.x) < 0.0625f) {
        out.velocity.x = 0.0f;
        out.displacement.x = 0.0f;
    }
    if (std::abs(out.velocity.z) < 0.0625f) {
        out.velocity.z = 0.0f;
        out.displacement.z = 0.0f;
    }
    // Vertical arithmetic is explicitly rounded through float temporaries.
    const float change = out.acceleration.y * ticks;
    out.displacement.y = (out.velocity.y + change * 0.5f) * ticks;
    out.velocity.y += change;
    return out;
}

} // namespace mech2
