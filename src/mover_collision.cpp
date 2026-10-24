#include "mech2/mover_collision.hpp"

#include <algorithm>
#include <cmath>

namespace mech2 {

NativeMoverContact native_mover_collision(const NativeMoverCollisionInput& mover,
    std::span<const NativeMoverCollisionPeer> peers_in_registry_order) noexcept {
    NativeMoverContact result;
    result.position = mover.proposed_position;
    result.proposed_velocity = mover.proposed_velocity;
    result.response_velocity = mover.proposed_velocity;
    if (mover.power_state != 2 && mover.power_state != 4) return result;

    for (const auto& peer : peers_in_registry_order) {
        if (!peer.present || peer.object_id == mover.object_id || !peer.has_mover ||
            (peer.mover_flags_10d & 1u) != 0 || (peer.object_flags_15 & 0x40u) != 0) {
            continue;
        }
        const math::Vec3 separation{
            mover.proposed_position.x - peer.position.x,
            mover.proposed_position.y - peer.position.y,
            mover.proposed_position.z - peer.position.z};
        // 0x1000c26a: FCOM tests FUN_1002f390's x87 result against the float radius sum before
        // the distance is stored as a float; at the tangency a contact leaves, rounding first
        // can turn the next frame's "just inside" into "just outside".
        const double unrounded = native_approximate_length_unrounded(separation);
        const float distance = static_cast<float>(unrounded);
        const float combined_radius = mover.radius + peer.radius;
        const bool forced = peer.previous_contact_id == mover.object_id &&
                            peer.registry_index < mover.object_id;
        if (!forced && unrounded >= combined_radius) continue;

        result.peer_id = peer.object_id;
        result.forced_previous_contact = forced;
        if (peer.power_state == 4) {
            result.kind = NativeMoverContactKind::State4Effect;
            return result;
        }
        result.kind = NativeMoverContactKind::Contact;
        result.normal = distance <= 1.0e-7f
            ? math::Vec3{0.0f, 0.0f, 1.0f}
            : math::Vec3{separation.x / distance, separation.y / distance,
                         separation.z / distance};
        // 0x1000c4f1: radius * normal + peer on the x87 stack, rounded to float once.
        const auto place = [&](float origin, float axis) {
            return static_cast<float>(static_cast<double>(origin) + static_cast<double>(combined_radius) * axis);
        };
        result.position = {place(peer.position.x, result.normal.x), place(peer.position.y, result.normal.y),
                           place(peer.position.z, result.normal.z)};

        // Deliberately preserve the executable's asymmetric Z operand: its
        // assembly pushes peer Z directly and copies it into mover proposed Z.
        // The response norm is (moverX-peerX, moverY-peerY, peerZ), not delta Z.
        result.proposed_velocity.z = peer.proposed_velocity.z;
        const math::Vec3 relative{
            mover.proposed_velocity.x - peer.proposed_velocity.x,
            mover.proposed_velocity.y - peer.proposed_velocity.y,
            peer.proposed_velocity.z};
        const float response_speed = std::max(1.0f, native_approximate_length(relative) * 0.5f);
        result.response_velocity = {result.normal.x * response_speed,
                                    result.normal.y * response_speed,
                                    result.normal.z * response_speed};
        return result;
    }
    return result;
}

} // namespace mech2
