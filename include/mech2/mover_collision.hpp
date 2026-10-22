#pragma once

#include "mech2/math.hpp"
#include "mech2/native_metric.hpp"

#include <cstdint>
#include <span>

namespace mech2 {

struct NativeMoverCollisionInput {
    std::int32_t object_id{-1};
    std::int32_t power_state{2}; // FUN_1000bd50 dispatches states 2 and 4 only.
    float radius{};            // MGDF -> mover +0xe8; caller supplies real geometry.
    math::Vec3 proposed_position{};
    math::Vec3 proposed_velocity{}; // Native world units/tick, mover +0x100..108.
};

struct NativeMoverCollisionPeer {
    std::int32_t object_id{-1};
    std::int32_t registry_index{};
    std::int32_t previous_contact_id{-1}; // World object +0x7c.
    std::int32_t power_state{2};
    float radius{};
    math::Vec3 position{};
    math::Vec3 proposed_velocity{};
    bool present{true};
    bool has_mover{true};
    std::uint8_t mover_flags_10d{};
    std::uint8_t object_flags_15{};
    std::int32_t tonnage{1};             // FUN_1000c960 scales head damage by the other's mass.
};

enum class NativeMoverContactKind {
    None,
    Contact,
    // FUN_1000c190 requests FUN_1000cc40 for state4 and stops scanning, returning
    // false to the outer collision dispatcher. Caller handles this lifecycle
    // effect independently; no projectile behavior is substituted here.
    State4Effect
};

struct NativeMoverContact {
    NativeMoverContactKind kind{NativeMoverContactKind::None};
    std::int32_t peer_id{-1};
    math::Vec3 position{};
    math::Vec3 response_velocity{}; // Writes mover +0xf4..fc on ordinary contact.
    math::Vec3 proposed_velocity{}; // Contact copies peer +0x108 into this Z.
    math::Vec3 normal{};
    bool forced_previous_contact{};
};

// Ordinary mover contact in FUN_1000c190, including candidate filtering and
// persistent peer guard. Peers must be supplied in ascending native registry
// index order. Stops on the first contact/effect; does not mutate the peer.
NativeMoverContact native_mover_collision(const NativeMoverCollisionInput& mover,
    std::span<const NativeMoverCollisionPeer> peers_in_registry_order) noexcept;

} // namespace mech2
