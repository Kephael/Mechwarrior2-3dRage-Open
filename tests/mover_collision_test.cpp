#include "mech2/mover_collision.hpp"

#include <array>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
void check(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
void near(float actual, float expected, const char* message) {
    check(std::isfinite(actual) && std::abs(actual - expected) <= 1.0e-5f, message);
}
void vector_near(mech2::math::Vec3 actual, mech2::math::Vec3 expected, const char* message) {
    near(actual.x, expected.x, message);
    near(actual.y, expected.y, message);
    near(actual.z, expected.z, message);
}
}

int main() {
    try {
        using namespace mech2;
        near(native_approximate_length({3, 4, 5}), 6.75f, "native approximate norm");
        near(native_approximate_length({-5, -3, -4}), 6.75f, "absolute component permutation");
        near(native_approximate_length({4, 5, 3}), 6.75f, "largest Y component");
        near(native_approximate_length({0, 0, -8}), 8.0f, "axis norm");
        near(native_approximate_length({1, 1, 1}), 1.5f, "diagonal norm is not sqrt three");

        NativeMoverCollisionInput mover;
        mover.object_id = 10;
        mover.radius = 2;
        mover.proposed_position = {14, 0, 20};
        mover.proposed_velocity = {10, 4, 99};
        NativeMoverCollisionPeer peer;
        peer.object_id = 3;
        peer.registry_index = 3;
        peer.radius = 3;
        peer.position = {10, 0, 20};
        peer.proposed_velocity = {2, 2, 6};
        auto result = native_mover_collision(mover, std::array{peer});
        check(result.kind == NativeMoverContactKind::Contact && result.peer_id == 3,
              "overlapping ordinary mover contact");
        vector_near(result.position, {15, 0, 20}, "snap to sum of actual radii");
        vector_near(result.normal, {1, 0, 0}, "contact normal points away from peer");
        vector_near(result.response_velocity, {5, 0, 0},
                    "native response uses half approximate asymmetric velocity norm");
        vector_near(result.proposed_velocity, {10, 4, 6},
                    "native Z copy preserves proposed X and Y");
        check(!result.forced_previous_contact, "ordinary overlap needs no previous peer");

        mover.proposed_velocity.z = -999;
        result = native_mover_collision(mover, std::array{peer});
        near(result.response_velocity.x, 5, "self proposed Z does not affect native response norm");

        mover.radius = 1;
        peer.radius = 1;
        peer.position = {};
        peer.proposed_velocity = {};
        mover.proposed_velocity = {};
        mover.proposed_position = {1.5f, 0, 1.5f};
        result = native_mover_collision(mover, std::array{peer});
        check(result.kind == NativeMoverContactKind::Contact,
              "approximate sphere overlaps although Euclidean spheres are apart");
        vector_near(result.normal, {0.8f, 0, 0.8f}, "approximate metric normalization");
        vector_near(result.position, {1.6f, 0, 1.6f}, "diagonal approximate boundary projection");
        vector_near(result.response_velocity, {0.8f, 0, 0.8f}, "minimum response speed is one");
        near(native_approximate_length(result.response_velocity), 1,
             "minimum response has native unit magnitude");

        mover.proposed_position = {2, 0, 0};
        result = native_mover_collision(mover, std::array{peer});
        check(result.kind == NativeMoverContactKind::None, "exact tangency does not overlap");
        mover.proposed_position = {};
        result = native_mover_collision(mover, std::array{peer});
        vector_near(result.normal, {0, 0, 1}, "coincident fallback normal");
        vector_near(result.position, {0, 0, 2}, "coincident centers separate along positive Z");

        mover.proposed_position = {10, 0, 0};
        peer.previous_contact_id = mover.object_id;
        result = native_mover_collision(mover, std::array{peer});
        check(result.kind == NativeMoverContactKind::Contact && result.forced_previous_contact,
              "lower registry peer remembers current mover and forces separation");
        vector_near(result.position, {2, 0, 0}, "forced peer contact applies outside overlap");
        peer.registry_index = mover.object_id;
        result = native_mover_collision(mover, std::array{peer});
        check(result.kind == NativeMoverContactKind::None, "peer guard uses strict registry index");
        peer.registry_index = 3;
        peer.previous_contact_id = -1;
        mover.proposed_position = {1, 0, 0};

        for (int gate = 0; gate < 5; ++gate) {
            auto excluded = peer;
            if (gate == 0) excluded.object_id = mover.object_id;
            if (gate == 1) excluded.present = false;
            if (gate == 2) excluded.has_mover = false;
            if (gate == 3) excluded.mover_flags_10d = 1;
            if (gate == 4) excluded.object_flags_15 = 0x40;
            check(native_mover_collision(mover, std::array{excluded}).kind == NativeMoverContactKind::None,
                  "native candidate exclusion gate");
        }
        peer.power_state = 3;
        check(native_mover_collision(mover, std::array{peer}).kind == NativeMoverContactKind::Contact,
              "shutdown peer remains solid");
        peer.mover_flags_10d = 2;
        check(native_mover_collision(mover, std::array{peer}).kind == NativeMoverContactKind::Contact,
              "candidate filter tests exact bit zero, not all mover flags");
        peer.mover_flags_10d = 0;
        peer.power_state = 4;
        result = native_mover_collision(mover, std::array{peer});
        check(result.kind == NativeMoverContactKind::State4Effect && result.peer_id == peer.object_id,
              "dying lifecycle peer requests separate effect instead of ordinary response");
        vector_near(result.position, mover.proposed_position, "state4 effect does not change proposed position");

        auto second = peer;
        second.object_id = 4;
        second.registry_index = 4;
        second.power_state = 2;
        result = native_mover_collision(mover, std::array{peer, second});
        check(result.kind == NativeMoverContactKind::State4Effect,
              "state4 peer aborts scan before later ordinary peer");
        peer.power_state = 2;
        result = native_mover_collision(mover, std::array{peer, second});
        check(result.peer_id == peer.object_id, "first registry contact wins");
        mover.power_state = 1;
        check(native_mover_collision(mover, std::array{peer}).kind == NativeMoverContactKind::None,
              "startup mover does not enter collision dispatcher");
        mover.power_state = 4;
        check(native_mover_collision(mover, std::array{peer}).kind == NativeMoverContactKind::Contact,
              "dying mover state four is eligible in outer dispatcher");

        std::cout << "mover collision tests passed\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
