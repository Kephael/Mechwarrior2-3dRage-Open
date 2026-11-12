#include "mech2/native_ai.hpp"

#include "mech2/npc_combat.hpp"
#include "mech2/native_metric.hpp"
#include "mech2/native_camera.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <numbers>

namespace mech2 {
namespace {

constexpr float kRadToDeg = static_cast<float>(180.0 / std::numbers::pi);
constexpr std::size_t kMaxNavs = 0x80;

// FUN_1001d1d0 / FUN_1001d380 / FUN_1001d600 result codes.
constexpr int kBelow = -1;
constexpr int kBeyond = -2;

NativeAiMover* mover_at(NativeAiWorld& world, std::int32_t id) {
    return id >= 0 && static_cast<std::size_t>(id) < world.movers.size() ? &world.movers[static_cast<std::size_t>(id)] : nullptr;
}
const NativeAiMover* mover_at(const NativeAiWorld& world, std::int32_t id) {
    return id >= 0 && static_cast<std::size_t>(id) < world.movers.size() ? &world.movers[static_cast<std::size_t>(id)] : nullptr;
}

// FUN_10019350: zero-initialized team leaders default to mover 0.
std::int32_t leader_of(const NativeAiWorld& world, std::int32_t team) {
    if (team < 0 || team >= 16) return 0;
    return static_cast<std::size_t>(team) < world.teams.size() ? world.teams[static_cast<std::size_t>(team)].leader : 0;
}

// FUN_10019400.
std::int32_t alliance_of(const NativeAiWorld& world, std::int32_t mover) {
    const auto* m = mover_at(world, mover);
    if (!m || m->team < 0 || static_cast<std::size_t>(m->team) >= world.teams.size()) return 0;
    return world.teams[static_cast<std::size_t>(m->team)].alliance;
}

std::uint16_t mech_flags(const NativeAiMover& m) {
    return static_cast<std::uint16_t>((m.hidden ? 2 : 0) | (m.destroyed ? 4 : 0) | (m.flag10 ? 0x10 : 0) |
        (m.designated ? 0x20 : 0));
}

const NativeOrderTeam* orders_of(const NativeAiWorld& world, std::int32_t team) {
    return world.orders ? world.orders->team(team) : nullptr;
}

std::int32_t current_order(const NativeAiWorld& world, std::int32_t team) {
    const auto* orders = orders_of(world, team);
    return orders ? orders->current : -1;
}

// FUN_1000b590: first type-0x20 order's first target, else order 0's.
std::uint16_t order_nav(const NativeAiWorld& world, std::int32_t team) {
    const auto* orders = orders_of(world, team);
    if (!orders || orders->orders.empty()) return 0;
    const auto first = [&](std::size_t o) -> std::uint16_t {
        return orders->orders[o].targets.empty() ? 0x800 : orders->orders[o].targets.front();
    };
    for (std::size_t o = 0; o < orders->orders.size(); ++o)
        if (orders->data.orders[o].type == 0x20) return first(o);
    return first(0);
}

// FUN_10013ee0.
std::uint16_t iterate(const NativeAiWorld& world, const NativeAiMover& m, std::uint16_t set, std::uint16_t previous) {
    std::uint16_t result = 0xffff;
    if ((set & 0x6000) == 0) {
        if (((previous ^ set) & 0xfff) == 0) return 0xffff;
        return set;
    }
    if (previous != 0xffff) {
        if (set & 0x2000) return 0xffff;
        previous &= 0xff;
    }
    if ((set & 0x200) == 0) {
        if ((set & 0x400) == 0 && (set & 0x100) != 0) {
            if (set == 0x2100) result = order_nav(world, m.team);
            else if (set == 0x2101) result = static_cast<std::uint16_t>(m.own_nav);
        }
    } else if ((set & 0x4000) == 0) {
        if (set == 0x2200) result = static_cast<std::uint16_t>(world.player);
        else if (set == 0x2201) result = static_cast<std::uint16_t>(leader_of(world, m.team));
        else if (set == 0x2202) result = static_cast<std::uint16_t>(m.id);
    } else if (set == 0x4200) {
        for (;;) {
            previous = static_cast<std::uint16_t>(previous + 1);
            const auto index = static_cast<std::int16_t>(previous);
            // The result keeps the index in its low byte; past 255 a mission's movers cannot
            // be named, and the next call would wrap to 0 and walk them again (a guard).
            if (index < 0 || index > 0xff || static_cast<std::size_t>(index) >= world.movers.size()) { result = 0xffff; break; }
            if (leader_of(world, world.movers[static_cast<std::size_t>(index)].team) == world.player) { result = previous; break; }
            // 0x10013f91: with DAT_1017ffa4 the player's friends (FUN_10019400 == 0) qualify too.
            if (world.any_target && alliance_of(world, index) == 0) { result = previous; break; }
        }
    } else if (set == 0x4201) {
        for (;;) {
            previous = static_cast<std::uint16_t>(previous + 1);
            const auto index = static_cast<std::int16_t>(previous);
            // The result keeps the index in its low byte; past 255 a mission's movers cannot
            // be named, and the next call would wrap to 0 and walk them again (a guard).
            if (index < 0 || index > 0xff || static_cast<std::size_t>(index) >= world.movers.size()) { result = 0xffff; break; }
            if (alliance_of(world, index) != alliance_of(world, m.id) && alliance_of(world, index) != 2) {
                result = previous;
                break;
            }
        }
    }
    if (result != 0xffff && (result & 0xf00) == 0) result = static_cast<std::uint16_t>(result | (set & 0xf00));
    return result;
}

// FUN_100140d0: true when the target is unusable for the given order flag.
bool target_dead(const NativeAiWorld& world, std::uint16_t target, int flags) {
    if (target & 0xf000) return true;
    const auto category = target & 0xff00;
    const auto index = target & 0xff;
    std::uint16_t word = 0;
    if (category == 0x100) {
        if (static_cast<std::size_t>(index) >= world.navs.size()) return true;
        word = world.navs[static_cast<std::size_t>(index)].flags;
    } else if (category == 0x200) {
        const auto* m = mover_at(world, index);
        if (!m) return true;
        word = mech_flags(*m);
    } else if (category == 0x400) {
        if (static_cast<std::size_t>(index) >= world.objects.size()) return true;
        word = world.objects[static_cast<std::size_t>(index)].destroyed ? 4 : 0;
    } else {
        return true;
    }
    std::uint16_t mask = 0; // Unhandled flags leave the original's mask uninitialized.
    if (flags == 4 || flags == 1 || flags == 2 || flags == 0x1000) {
        if (category == 0x100) return false;
        mask = 4;
    } else if (flags == 8 || flags == 0x100) {
        mask = 0x20;
    }
    return (word & mask) != 0;
}

math::Vec3 nav_position(const NativeAiWorld& world, std::size_t index) { return world.navs[index].position; }

// FUN_1001dc40, as FUN_1001d1d0/FUN_1001d380/FUN_1001d600 record it: the horizontal distance
// (+0xc0) is the larger axis over the table sine of the quantized bearing, not the Euclidean
// length. It runs up to ~0.2% off and snaps back each time the bearing crosses a table step, and
// FUN_10020bc0's closing rate reads those snaps: maneuvers 2 and 3 end far from 8000.
void set_metrics(NativeAiMover& m, const math::Vec3& target) {
    const auto metrics = native_bearing(target.x - m.position.x, target.y - m.position.y, target.z - m.position.z);
    m.horizontal = metrics.horizontal;
    m.distance = metrics.distance;
    m.bearing = metrics.bearing;
    m.elevation = metrics.elevation;
}

constexpr float kSensorRange = 175000.0f; // bitfloat(0x482ae600)

std::int32_t object_alliance(const NativeAiWorld& world, std::int32_t index) {
    // FUN_10019420: the object's AFFL team names an affiliation, not a team.
    const auto& object = world.objects[static_cast<std::size_t>(index)];
    if (object.team < 0) return 2;
    if (static_cast<std::size_t>(object.team) >= world.affiliation_alliance.size()) return 0;
    return world.affiliation_alliance[static_cast<std::size_t>(object.team)];
}

// FUN_1001d1d0.
int validate_nav(NativeAiWorld& world, NativeAiMover& m, int index, std::uint32_t flags, bool record) {
    if (index < 0) return kBelow;
    if (static_cast<std::size_t>(index) >= world.navs.size()) return kBeyond;
    if (flags & 0xe) return -9;
    const auto& nav = world.navs[static_cast<std::size_t>(index)];
    if (nav.exists == 0) return -3;
    if ((flags & 0x10000) && (nav.flags & 0x40) == 0) return -4;
    if (nav.flags & 1) {
        if (nav.owner != (m.id | 0x200)) return -6;
    } else if (flags & 0x100) {
        return -6;
    }
    if (m.team != nav.team) return -6;
    if (record) set_metrics(m, nav.position);
    return 1;
}

// FUN_1001d380. Sensor gates apply only to the player's own queries.
int validate_mech(NativeAiWorld& world, NativeAiMover& m, int index, std::uint32_t flags, bool record) {
    if (index < 0) return kBelow;
    if (static_cast<std::size_t>(index) >= world.movers.size()) return kBeyond;
    if (flags & 0x15) return -9;
    const auto& target = world.movers[static_cast<std::size_t>(index)];
    const bool player = m.id == world.player;
    if (!world.reticle_target && target.flag10 && player) return -3; // Powered down.
    if (target.hidden || target.destroyed) return -3;
    if (target.id == m.id) return -3;
    if ((flags & 0x10000) && (target.sensor_flags & 0x40) == 0) return -4;
    if ((flags & 0x20000) && alliance_of(world, target.id) != 0) return -9;
    if ((flags & 0x40000) && alliance_of(world, target.id) != 1) return -9;
    if (!world.reticle_target && (target.sensor_flags & 0x1400) == 0 && player) return -5;
    if ((target.sensor_flags & 0x800) && player) return -5;
    const float dx = target.position.x - m.position.x, dy = target.position.y - m.position.y,
        dz = target.position.z - m.position.z;
    if ((target.sensor_flags & 0x1000) == 0 && player && std::sqrt(dx * dx + dy * dy + dz * dz) > kSensorRange)
        return -7;
    if (record) set_metrics(m, target.position);
    return 1;
}

// FUN_1001d600.
int validate_object(NativeAiWorld& world, NativeAiMover& m, int index, std::uint32_t flags, bool record) {
    if (index < 0) return kBelow;
    if (static_cast<std::size_t>(index) >= world.objects.size()) return kBeyond;
    if (flags & 0x23) return -9;
    const auto& object = world.objects[static_cast<std::size_t>(index)];
    if (object.destroyed) return -3;
    if ((flags & 0x20000) && object_alliance(world, index) != 0) return -9;
    if ((flags & 0x40000) && object_alliance(world, index) != 1) return -9;
    const bool player = m.id == world.player;
    if (!world.reticle_target && (object.flags & 0x1400) == 0 && player) return -5;
    if ((object.flags & 0x800) && player) return -5;
    if (!object.ray_node) return -8; // FUN_10025930 / FUN_10025950 of GT +0x04.
    const float dx = object.position.x - m.position.x, dy = object.position.y - m.position.y,
        dz = object.position.z - m.position.z;
    if ((object.flags & 0x1000) == 0 && player && std::sqrt(dx * dx + dy * dy + dz * dz) > kSensorRange)
        return -7;
    if (record) set_metrics(m, object.position);
    return 1;
}

// FUN_1001cfd0.
void cycle_target(NativeAiWorld& world, NativeAiMover& m, int step, std::uint32_t flags) {
    if (m.id == world.player) world.reticle_target = false;
    std::uint32_t index;
    std::uint32_t category = m.current & 0xf00;
    int increment;
    if (step == 0 || (m.current & 0x1000)) {
        category = 0x200;
        index = 0;
        increment = 1;
    } else {
        index = (m.current & 0xff) + static_cast<std::uint32_t>(step);
        increment = step;
    }
    const int total = static_cast<int>(world.movers.size() + world.navs.size() + world.objects.size()) + 3;
    bool found = false;
    for (int iteration = 1; iteration <= total && !found; ++iteration) {
        const auto signed_index = static_cast<int>(index);
        if (category == 0x100) {
            const int r = validate_nav(world, m, signed_index, flags, true);
            if (r == kBeyond) { index = 0; category = 0x200; }
            else if (r == kBelow) { index = static_cast<std::uint32_t>(static_cast<int>(world.objects.size()) - 1); category = 0x400; }
            else if (r == 1) found = true;
            else index += static_cast<std::uint32_t>(increment);
        } else if (category == 0x200) {
            const int r = validate_mech(world, m, signed_index, flags, true);
            if (r == kBeyond) { index = 0; category = 0x400; }
            else if (r == kBelow) { index = static_cast<std::uint32_t>(static_cast<int>(world.navs.size()) - 1); category = 0x100; }
            else if (r == 1) found = true;
            else index += static_cast<std::uint32_t>(increment);
        } else if (category == 0x400) {
            const int r = validate_object(world, m, signed_index, flags, true);
            if (r == kBeyond) { index = 0; category = 0x100; }
            else if (r == kBelow) { index = static_cast<std::uint32_t>(static_cast<int>(world.movers.size()) - 1); category = 0x200; }
            else if (r == 1) found = true;
            else index += static_cast<std::uint32_t>(increment);
        } else {
            index = 0;
            category = 0x200;
        }
    }
    if (found) m.current = index | category;
    else m.current |= 0x1000;
}

// FUN_100144e0.
void advance_nav(NativeAiWorld& world, NativeAiMover& m, std::uint16_t target) {
    m.current = static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(target)));
    cycle_target(world, m, 1, 0x101);
    if (m.own_nav == m.current) cycle_target(world, m, 1, 0x101);
    m.state_target = static_cast<std::uint16_t>(m.current);
}

// FUN_1001cde0.
int create_nav(NativeAiWorld& world, const NativeAiMover& m, float x, float y, float z) {
    if (world.navs.size() >= kMaxNavs) return -1;
    NativeAiNav nav;
    nav.exists = 1;
    nav.owner = m.id | 0x200;
    nav.team = m.team;
    nav.radius = 3000.0f;
    nav.position = {x, y, z};
    nav.flags = 0x401;
    world.navs.push_back(nav);
    return static_cast<int>(world.navs.size()) - 1;
}

// FUN_10014320.
void release_my_navs(NativeAiWorld& world, NativeAiMover& m) {
    for (std::uint32_t index = 0; index < world.navs.size(); ++index) {
        const auto& nav = world.navs[index];
        if ((nav.flags & 1) && nav.owner == (m.id | 0x200) &&
            ((m.own_nav & 0x1000) || (m.own_nav & 0xff) != index))
            native_ai_release_nav(world, m.id, index | 0x100);
    }
}

// FUN_100153b0.
void reset_own_nav(NativeAiWorld& world, NativeAiMover& m) {
    if (m.own_nav == 0) {
        native_ai_release_nav(world, m.id, 0);
        m.own_nav = kAiNoTarget;
    }
}

// FUN_10014530.
void claim_formation_nav(NativeAiWorld& world, NativeAiMover& m) {
    release_my_navs(world, m);
    math::Vec3 point{};
    float angle = 0.0f;
    if (!native_ai_formation_point(world, m.id, point, angle)) return;
    // The original passes the formation angle as the navpoint's Y coordinate.
    const int index = create_nav(world, m, point.x, angle, point.z);
    if (index == -1) return;
    auto& nav = world.navs[static_cast<std::size_t>(index)];
    nav.flags |= 1;
    nav.owner = m.id | 0x200;
    m.state_target = static_cast<std::uint16_t>(index | 0x100);
}

// FUN_10014390.
void defend_circuit(NativeAiWorld& world, NativeAiMover& m) {
    float range = native_ai_engagement_range(world, m.state_target);
    const auto category = m.state_target & 0xf00;
    const auto index = static_cast<std::size_t>(m.state_target & 0xff);
    math::Vec3 centre{};
    if (category == 0x100 && index < world.navs.size()) centre = nav_position(world, index);
    else if (category == 0x200 && index < world.movers.size()) centre = world.movers[index].position;
    else if (category == 0x400 && index < world.objects.size()) {
        centre = world.objects[index].position;
        range = 25000.0f;
    } else {
        return;
    }
    (void)create_nav(world, m, centre.x - range, centre.y, centre.z);
    (void)create_nav(world, m, centre.x, centre.y, centre.z - range);
    (void)create_nav(world, m, centre.x + range, centre.y, centre.z);
    (void)create_nav(world, m, centre.x, centre.y, centre.z + range);
    advance_nav(world, m, 0x100);
}

float relative_bearing(const NativeAiMover& m) { // FUN_10014070
    float relative = m.bearing - m.heading_deg;
    if (relative > 180.0f) return relative - 360.0f;
    if (relative < -180.0f) relative += 360.0f;
    return relative;
}

float steer(NativeAiMover& m) { // FUN_10013a90
    const float relative = std::fmod(relative_bearing(m), 360.0f);
    if (relative > 45.0f) m.controls.rudder = 819.2f;
    else if (relative < -45.0f) m.controls.rudder = -819.2f;
    else m.controls.rudder = relative * 18.204445f;
    return relative;
}

void sweep(NativeAiWorld& world, NativeAiMover& m) { // FUN_10015400
    if (m.kind != 1) return;
    const std::int64_t interval = std::fabs(m.controls.throttle) < 1e-7f ? 0x40 : 0x20;
    const std::int64_t next = world.now + interval;
    if (next < m.timer_178) m.timer_178 = next;
    if (m.timer_178 > world.now) return;
    m.controls.azimuth += m.value_180 == 0 ? -5.0f : 5.0f;
    if (std::fabs(m.controls.azimuth) > 45.0f) m.value_180 = m.value_180 == 0;
    m.timer_178 = next;
}

// FUN_101810f0 side table: (x, z) divisors, 0 means the axis is zero.
constexpr float kSides[16][2] = {{0, 1}, {2, 1}, {1, 1}, {1, 2}, {1, 0}, {1, -2}, {1, -1}, {2, -1},
                                 {0, -1}, {-2, -1}, {-1, -1}, {-1, -2}, {-1, 0}, {-1, 2}, {-1, 1}, {-2, 1}};

float side_component(float divisor, float length) {
    if (divisor == 0.0f) return 0.0f;
    return divisor == 1.0f ? length : length / divisor;
}

math::Vec3 frame_point(const NativeAiMover& m, float x, float z) {
    return math::make_transform({0.0f, m.heading_deg, 0.0f}, m.position).apply({x, 0.0f, z});
}

// FUN_100207b0: horizontal probe from the mover (or a hull edge) along a side.
void probe(const NativeAiMover& m, int direction, int index, float length, bool edge,
    math::Vec3& from, math::Vec3& to) {
    int side = index;
    if (direction < 0) side = ((16 - index) % 16 + 16) % 16;
    side &= 0xf;
    const float x = side_component(kSides[side][0], length);
    const float z = side_component(kSides[side][1], length);
    to = frame_point(m, x, z);
    if (edge) from = frame_point(m, direction < 0 ? 1.0f - m.collision_radius : m.collision_radius - 1.0f, 0.0f);
    else from = m.position;
    from.y = m.position.y;
    to.y = m.position.y;
}

// FUN_10020940: which side of the mover's heading the hit node lies on, from the node's world
// sphere centre (+0x34..+0x3c) whatever it is: a building, a mech part or a GT piece.
int obstacle_side(const NativeAiMover& m, math::Vec3 at) {
    float relative = native_heading_degrees(at.x - m.position.x, at.z - m.position.z) - m.heading_deg;
    if (relative > 180.0f) relative -= 360.0f;
    else if (relative < -180.0f) relative += 360.0f;
    return relative >= 0.0f ? -1 : 1;
}

// FUN_10020490: probe ahead and steer around obstacles. True when it took the controls.
bool obstacle(NativeAiWorld& world, NativeAiMover& m) {
    if (!world.ray || !m.movable || (m.obstacle_side == 0 && std::fabs(m.controls.throttle) == 0.0f) ||
        m.controls.hold)
        return false;
    if (world.now < m.obstacle_tick) return m.obstacle_target != 0;
    if (m.obstacle_side == 0) {
        // FUN_1002f390(v.x, 0, v.z): the approximate length, up to 12% over the true one on a diagonal.
        float scale = static_cast<float>(native_approximate_length_unrounded({m.velocity.x, 0.0f, m.velocity.z}) * 0.12987013);
        if (m.kind != 1) scale *= 0.5f;
        m.probe_scale = std::max(scale, 0.3f);
    }
    float bias = 0.0f;
    int k = 0;
    static const bool trace = std::getenv("MW2_AI_TRACE") != nullptr;
    for (; k < 4; ++k) {
        math::Vec3 from{}, to{};
        probe(m, m.obstacle_side, k, m.probe_scale * 5000.0f, false, from, to);
        const auto hit = world.ray(from, to, m.id);
        if (trace)
            std::fprintf(stderr, "probe now=%lld mover=%d k=%d side=%d scale=%.2f from=(%.0f,%.0f,%.0f) to=(%.0f,%.0f,%.0f) hit=%d target=0x%x passable=%d heading=%.1f\n",
                static_cast<long long>(world.now), m.id, k, m.obstacle_side, m.probe_scale, from.x, from.y, from.z, to.x, to.y, to.z,
                hit.hit ? 1 : 0, hit.target, hit.passable ? 1 : 0, m.heading_deg);
        if (!hit.hit) {
            if (k == 0) {
                if (std::fabs(relative_bearing(m)) <= 1.0f) {
                    m.obstacle_target = 0;
                    m.obstacle_side = 0;
                }
                if (m.obstacle_side != 0) {
                    probe(m, -m.obstacle_side, 1, m.probe_scale * 5000.0f, true, from, to);
                    const auto edge = world.ray(from, to, m.id);
                    if (trace)
                        std::fprintf(stderr, "edge  now=%lld mover=%d side=%d from=(%.0f,%.0f,%.0f) to=(%.0f,%.0f,%.0f) hit=%d target=0x%x passable=%d\n",
                            static_cast<long long>(world.now), m.id, m.obstacle_side, from.x, from.y, from.z, to.x, to.y, to.z,
                            edge.hit ? 1 : 0, edge.target, edge.passable ? 1 : 0);
                    if (edge.hit && !edge.passable) bias += static_cast<float>(m.obstacle_side) * 409.6f;
                }
            }
            break;
        }
        if (hit.passable) break;
        if (m.obstacle_side == 0) {
            m.obstacle_side = static_cast<std::int16_t>(obstacle_side(m, hit.center));
            if (trace) // The shim logs the original's as "side ... node= pos= h= -> side".
                std::fprintf(stderr, "side now=%lld m=%d node=%.0f,%.0f,%.0f pos=%.0f,%.0f,%.0f h=%.0f -> %d\n",
                    static_cast<long long>(world.now), m.id, hit.center.x, hit.center.y, hit.center.z,
                    m.position.x, m.position.y, m.position.z, m.heading_deg, m.obstacle_side);
            m.obstacle_target = hit.target == kAiNoTarget ? 0xffff : hit.target;
        }
        bias += static_cast<float>(m.obstacle_side) * 204.8f;
    }
    if (bias != 0.0f) {
        m.controls.rudder = std::clamp(bias, -819.2f, 819.2f);
        // Only the edge probe hit: an NPC walks at 1/64; the player takes +0x180, the throttle
        // FUN_10016010 last saved on a clear frame (0 when the walk began with the autopilot).
        if (k != 0) m.controls.throttle = 0.00390625f;
        else m.controls.throttle = m.id == world.player ? m.autopilot_throttle : 0.015625f;
        if (m.kind == 6) m.controls.throttle = m.controls.rudder = 0.0f;
    }
    if (m.id == world.player) m.obstacle_tick = world.now + 10;
    else m.obstacle_tick = world.now + (m.obstacle_target == 0 ? 0x5a + 0x5b : 0x5a);
    return bias != 0.0f;
}

bool jump_ok(const NativeAiMover& m, int heat_limit) { // FUN_10020d00
    return m.jump_fuel >= 6 && std::fabs(m.jet_thrust) >= 1.0e-7f && static_cast<int>(m.heat) < heat_limit;
}

bool regulate_jets(NativeAiMover& m) { // FUN_100203c0; returns ground contact.
    if (m.jump_fuel >= 0 && m.jet_thrust != 0.0f) {
        bool jump = m.controls.jump;
        if (m.position.y < 20000.0f) {
            if (m.vertical_velocity < -13.730763f) jump = true;
            else if (m.vertical_velocity > -12.115379f) jump = false;
        }
        m.controls.jump = jump;
    }
    return m.grounded;
}

float closing_rate(NativeAiWorld& world, NativeAiMover& m, std::int32_t elapsed) { // FUN_10020bc0
    (void)world;
    if (elapsed == 0) return 0.0f;
    const float rate = (m.last_horizontal - m.horizontal) / static_cast<float>(elapsed);
    m.last_horizontal = m.horizontal;
    return rate;
}

void turn_jump(NativeAiWorld& world, NativeAiMover& m) { // FUN_10020c20
    if (!(m.behaviour & 1) || m.obstacle_side != 0 || m.maneuver == 10) return;
    (void)native_ai_validate(world, m, m.state_target);
    const float relative = std::fabs(relative_bearing(m));
    if (m.torso_limit <= relative) {
        if (jump_ok(m, 0x14) && m.grounded && !m.controls.jump) m.controls.jump = true;
    } else if (!m.jets_locked && m.controls.jump && m.grounded) {
        m.controls.jump = false;
    }
}

bool keep_turning(NativeAiMover& m, float relative) { // FUN_1001fbe0
    if (std::fabs(relative) <= 5.0f) return false;
    if (std::fabs(m.controls.throttle) == 0.0f) m.controls.throttle = 0.0015625f;
    return true;
}

void fire(NativeAiWorld& world, NativeAiMover& m, float relative) {
    if (world.fire_attempt) world.fire_attempt(m, relative);
}

int octant_from(const NativeAiWorld& world, const NativeAiMover& target, const NativeAiMover& me) { // FUN_100209e0
    float relative = native_heading_degrees(me.position.x - target.position.x, me.position.z - target.position.z)
        - target.heading_deg;
    if (relative > 180.0f) relative -= 360.0f;
    else if (relative < -180.0f) relative += 360.0f;
    (void)world;
    const int zone = static_cast<int>(std::fmod(relative + 360.0f, 360.0f) * 0.022222223f + 0.5f);
    return zone >= 8 ? 0 : zone;
}

std::int32_t pick_zone(NativeAiWorld& world, NativeAiMover& m) { // FUN_10020fd0
    const auto* target = mover_at(world, m.target & 0xff);
    if (!target) return 0;
    int zone = octant_from(world, *target, m);
    if (zone == 0) {
        const int base = (world.random && world.random->next(2) == 0) ? 4 : 0;
        zone = base + 2;
        if (m.zone_hits[static_cast<std::size_t>(2 + base)] != 0) zone = zone == 2 ? 6 : 2;
    } else if (zone != 1 && zone != 7) {
        bool found = false;
        int k;
        if (zone < 5) {
            for (k = 2; !found && k < 5; ++k) found = target->zone_hits[static_cast<std::size_t>(k)] == 0;
            return (k - 1) * 2;
        }
        for (k = 6; !found && k > 3; --k) found = target->zone_hits[static_cast<std::size_t>(k)] == 0;
        return (k + 1) * 2;
    }
    if (zone == 1) zone = 3;
    if (zone == 7) zone = 5;
    return zone * 2;
}

// FUN_1001f980 + FUN_1001f900: a waypoint at a side of a mech or object.
void orbit(NativeAiWorld& world, NativeAiMover& m, std::uint16_t around, int side, float distance) {
    side &= 0xf;
    const float x = side_component(kSides[side][0], distance);
    const float z = side_component(kSides[side][1], distance);
    math::Vec3 point{};
    float y = 0.0f;
    if ((around & 0xf00) == 0x200) {
        const auto* anchor = mover_at(world, around & 0xff);
        if (!anchor) return;
        point = frame_point(*anchor, x, z);
        y = anchor->heading_deg; // The original passes the heading as the waypoint's Y.
    } else if ((around & 0xf00) == 0x400 && static_cast<std::size_t>(around & 0xff) < world.objects.size()) {
        const auto& object = world.objects[around & 0xff];
        point = {object.position.x + x, 0.0f, object.position.z + z};
    } else {
        point = {x, 0.0f, z};
    }
    const int index = create_nav(world, m, point.x, y, point.z);
    if (index == -1) return;
    auto& nav = world.navs[static_cast<std::size_t>(index)];
    nav.flags |= 1;
    nav.owner = m.id | 0x200;
    advance_nav(world, m, 0x100);
}

// FUN_10020360: the current target is a mech above this mover and hidden from its own height.
bool target_above_hidden(NativeAiWorld& world, const NativeAiMover& m) {
    const auto* target = mover_at(world, m.current & 0xff);
    return (m.current & 0xf00) == 0x200 && target && !native_ai_line_clear(world, m, m.position.y) &&
        m.position.y < target->position.y - 800.0f && m.jump_fuel >= 0;
}

// FUN_1001f300.
std::int16_t select_maneuver(NativeAiWorld& world, NativeAiMover& m) {
    struct Row { std::int16_t mode; std::vector<std::int16_t> next; };
    static const std::vector<Row> mech{{0, {0, 1, 2, 3, 4, 4}}, {1, {0, 1, 2, 3, 4}}, {2, {7, 8, 4}}, {3, {7, 8}},
        {4, {5, 5, 8}}, {5, {7, 8}}, {6, {6}}, {7, {0, 1, 8}}, {8, {0, 1, 2, 3, 4}}, {9, {0, 8, 7}},
        {10, {7, 7, 4}}, {11, {3, 1}}, {0, {}}};
    static const std::vector<Row> jumper{{0, {0, 1, 2, 3, 4, 4, 4}}, {1, {0, 1, 2, 3, 4, 4}}, {2, {7, 8, 4, 4}},
        {3, {7, 8, 4, 4}}, {4, {5, 5, 8}}, {5, {7, 8}}, {6, {6}}, {7, {0, 1, 2, 8, 4}}, {8, {0, 1, 2, 3, 4, 4}},
        {9, {0, 8, 7}}, {10, {7, 7, 4, 4}}, {11, {3}}, {0, {}}};
    static const std::vector<Row> other{{0, {0}}};
    static const std::vector<Row> kind5{{12, {12}}};
    static const std::vector<Row> kind8{{1, {1}}};
    const auto& table = m.jump_table ? jumper : m.kind == 1 ? mech : m.kind == 5 ? kind5 : m.kind == 8 ? kind8 : other;
    const int initial = m.kind == 1 || m.jump_table ? 6 : 1; // Count 13 minus 7 for the mech tables.
    const auto draw = [&](int bound) { return world.random && bound > 0 ? static_cast<int>(world.random->next(static_cast<std::uint32_t>(bound))) : 0; };
    for (;;) {
        (void)native_ai_validate(world, m, m.state_target);
        if (m.maneuver_request != 0) {
            std::int16_t result = -1;
            if (m.maneuver_request == -2) {
                native_ai_transition(world, m, 4, m.target, false);
                m.flags152 = 1;
            } else {
                result = static_cast<std::int16_t>(m.maneuver_request);
            }
            m.maneuver_request = 0;
            return result;
        }
        if (m.kind == 1) {
            if (m.blocked && !m.controls.hold && !m.jets_locked && m.maneuver != 10) return 10;
            if (((m.target >> 8) & 2) == 0) return 0;
            if (jump_ok(m, 0x14) && (m.behaviour & 2)) {
                // FUN_10020360, then FUN_10020a80 clear from the target's height.
                const bool climb = target_above_hidden(world, m) &&
                    native_ai_line_clear(world, m, world.movers[m.current & 0xff].position.y);
                if (climb) {
                    if (m.last_maneuver == 0) return 9;
                    if (draw(2) != 0) return 8;
                    return 0;
                }
            }
        }
        std::int16_t mode;
        if (m.last_maneuver == -1) {
            mode = table[static_cast<std::size_t>(std::min<int>(draw(initial), static_cast<int>(table.size()) - 1))].mode;
        } else {
            std::size_t row = 0;
            for (std::size_t r = 0; r < table.size(); ++r)
                if (table[r].mode == m.last_maneuver) { row = r; break; }
            const auto& choices = table[row].next;
            mode = choices.empty() ? 0 : choices[static_cast<std::size_t>(draw(static_cast<int>(choices.size())))];
        }
        if (m.last_maneuver == 4 && m.value_184 == 1) return 5;
        if (mode == 4) {
            if (!jump_ok(m, 0x14) || !(m.behaviour & 2)) mode = -1;
            else if (relative_bearing(m) > m.torso_limit) mode = 0; // 0x1001f44d: signed, no fabs.
        }
        if (mode == 3 && m.torso_limit < 10.0f) mode = 2;
        if (mode == 5 && m.grounded) mode = 0; // 0x1001f47a: ground contact (+0x78) cancels the DFA.
        if (mode != -1) return mode;
    }
}

void start_maneuver(NativeAiWorld& world, NativeAiMover& m) { // FUN_1001f560
    m.target = m.state_target;
    m.timer_17c = 0;
    m.last_horizontal = 0.0f;
    m.value_184 = 0;
    m.value_180 = 0;
    m.jets_locked = false;
    m.timer_178 = world.now + 0x235a;
    const auto draw = [&](std::uint32_t bound) { return world.random ? static_cast<int>(world.random->next(bound)) : 0; };
    switch (m.maneuver) {
    case 0: m.timer_178 = world.now + draw(5) * 0xb5 + 0x5a8; break;
    case 1: m.value_184 = -1; m.timer_178 = world.now + 0xe24; break;
    case 3: m.value_180 = draw(2) == 0 ? -1 : 1; break;
    case 4:
        m.jets_locked = true;
        m.controls.throttle = m.controls.rudder = 0.0f;
        m.controls.jump = true;
        m.timer_178 = world.now + 0x389;
        break;
    case 5: (void)closing_rate(world, m, 1); m.jets_locked = true; break;
    case 7:
        if (m.horizontal > 3999.9998f) orbit(world, m, static_cast<std::uint16_t>(m.id | 0x200), draw(2) == 0 ? 15 : 3, 10000.0f);
        else orbit(world, m, static_cast<std::uint16_t>(m.id | 0x200), draw(2) == 0 ? 12 : 4, 10000.0f);
        break;
    case 8: m.timer_178 = world.now + draw(11) * 0xb5 + 0x712; m.controls.hold = true; break;
    case 9: m.value_180 = 0; m.controls.rudder = 0.0f; m.jets_locked = true; break;
    case 10: // Blocked by something other than a mover (+0x7c == -1) after an avoid: a short retry.
        if (m.blocked && m.last_maneuver == 10 && m.contact_mover == -1) m.timer_178 = world.now + 0x2d4;
        else { m.timer_178 = world.now + 0x5a8; m.controls.hold = true; }
        break;
    case 11:
        m.jets_locked = true;
        m.controls.rudder = 0.0f;
        m.controls.jet_left = true;
        m.controls.jump = true;
        m.timer_178 = world.now + 0x16a;
        break;
    case 12: m.timer_178 = world.now + 0x46b4; defend_circuit(world, m); break;
    default: break;
    }
}

void end_maneuver(NativeAiWorld& world, NativeAiMover& m) { // FUN_1001f7d0
    switch (m.maneuver) {
    case 1:
        release_my_navs(world, m);
        if ((m.target & 0x200) != 0)
            if (auto* target = mover_at(world, m.target & 0xff); target && m.value_180 / 2 < 8)
                --target->zone_hits[static_cast<std::size_t>(std::max(0, m.value_180 / 2))];
        break;
    case 5: m.controls.jet_forward = m.controls.jet_backward = false; break;
    case 7:
    case 12: release_my_navs(world, m); break;
    case 8:
    case 10: m.controls.hold = false; break;
    case 11:
        m.controls.jet_left = m.controls.jet_right = false;
        m.controls.jet_forward = m.controls.jet_backward = false;
        break;
    default: break;
    }
    m.controls.jump = false;
    m.last_maneuver = m.maneuver;
    m.maneuver = -1;
    m.state_target = m.target;
    m.timer_17c = m.timer_178 = 0;
    m.value_184 = m.value_180 = 0;
    (void)native_ai_validate(world, m, m.target);
}

float approach(NativeAiWorld& world, NativeAiMover& m, float range) {
    if (!obstacle(world, m)) {
        m.controls.throttle = native_attack_throttle(m.horizontal, range, m.controls.rudder, m.heat);
        return steer(m);
    }
    return relative_bearing(m);
}

// FUN_1001ed10.
void run_maneuver(NativeAiWorld& world, NativeAiMover& m, std::uint16_t target, std::int32_t elapsed) {
    if (m.maneuver == -1) {
        m.maneuver = select_maneuver(world, m);
        if (m.maneuver != -1) start_maneuver(world, m);
        return;
    }
    bool done = false;
    const auto draw = [&](std::uint32_t bound) { return world.random ? static_cast<int>(world.random->next(bound)) : 0; };
    switch (m.maneuver) {
    case 0: { // FUN_1001fc20
        (void)regulate_jets(m);
        (void)native_ai_validate(world, m, target);
        float relative;
        if (!obstacle(world, m)) {
            m.controls.throttle = native_attack_throttle(m.horizontal, 15000.0f, m.controls.rudder, m.heat);
            relative = steer(m);
            (void)keep_turning(m, relative);
        } else {
            relative = relative_bearing(m);
        }
        if (m.horizontal < 4500.0f) m.maneuver_request = 10;
        fire(world, m, relative);
        turn_jump(world, m);
        break;
    }
    case 1: { // Orbit, then FUN_1001fca0.
        if (m.timer_17c <= world.now) {
            release_my_navs(world, m);
            auto* victim = mover_at(world, m.target & 0xff);
            if (victim && m.value_180 != 0) --victim->zone_hits[static_cast<std::size_t>((m.value_180 / 2) & 7)];
            m.timer_17c = world.now + 0x21f;
            if (m.value_184 == -1) {
                m.value_180 = pick_zone(world, m);
                m.value_184 = 0;
            }
            orbit(world, m, m.target, m.value_180, 15000.0f);
            if (victim) ++victim->zone_hits[static_cast<std::size_t>((m.value_180 / 2) & 7)];
        }
        (void)regulate_jets(m);
        (void)native_ai_validate(world, m, m.target);
        const float relative = relative_bearing(m);
        fire(world, m, relative);
        if (m.value_184 == 0) {
            (void)native_ai_validate(world, m, m.state_target);
            if (!obstacle(world, m)) {
                (void)steer(m);
                m.controls.throttle = native_attack_throttle(m.horizontal, 4000.0f, m.controls.rudder, m.heat);
            }
            if (std::fabs(m.controls.throttle) < 1e-7f && std::fabs(relative) > 5.0f) m.value_184 = 1;
            turn_jump(world, m);
        }
        if (m.value_184 == 1) {
            const float turn = !obstacle(world, m) ? steer(m) : relative_bearing(m);
            if (!keep_turning(m, turn)) m.controls.throttle = 0.0f;
            else turn_jump(world, m);
            (void)native_ai_validate(world, m, m.state_target);
            if (m.horizontal > 4500.0f) m.value_184 = 0;
        }
        break;
    }
    case 2:
    case 3: { // FUN_1001fdc0 (3 weaves the rudder).
        (void)regulate_jets(m);
        (void)native_ai_validate(world, m, target);
        const float relative = approach(world, m, 5500.0f);
        fire(world, m, relative);
        const float last = m.last_horizontal;
        float scale = closing_rate(world, m, elapsed) * 0.12987013f;
        if (scale < 1.0f) scale = 1.0f;
        done = m.horizontal <= scale * 8000.0f;
        if (static const bool trace = std::getenv("MW2_CLOSE_TRACE") != nullptr; trace) {
            const auto* victim = mover_at(world, target & 0xff);
            const math::Vec3 to = victim && (target & 0xf00) == 0x200 ? victim->position : m.position;
            std::fprintf(stderr, "close now=%lld m=%d man=%d el=%d hz=%.1f last=%.1f end=%.0f done=%d target=0x%x d=%.1f,%.1f\n",
                static_cast<long long>(world.now), m.id, m.maneuver, elapsed, m.horizontal, last, scale * 8000.0f,
                done ? 1 : 0, static_cast<unsigned>(target), to.x - m.position.x, to.z - m.position.z);
        }
        turn_jump(world, m);
        if (m.maneuver == 3) {
            if (!obstacle(world, m)) m.controls.rudder += static_cast<float>(m.value_180 * 0x1c2);
            if (m.timer_17c <= world.now) {
                m.value_180 = -m.value_180;
                m.timer_17c = world.now + 0x21f;
            }
        }
        break;
    }
    case 4: { // FUN_100200a0
        (void)native_ai_validate(world, m, target);
        fire(world, m, relative_bearing(m));
        const auto* victim = mover_at(world, target & 0xff);
        const float target_y = victim && (target & 0xf00) == 0x200 ? victim->position.y : m.position.y;
        done = target_y + 2000.0f <= m.position.y;
        break;
    }
    case 5: { // FUN_10020100
        (void)native_ai_validate(world, m, target);
        const float relative = relative_bearing(m);
        fire(world, m, relative);
        done = m.grounded || m.blocked;
        if (m.value_180 != 2) {
            const float turn = std::fabs(relative);
            bool backward = !(turn <= m.torso_limit || m.torso_limit * 3.0f <= turn);
            if (m.horizontal <= 1000.0f) {
                if (m.controls.jump) ++m.value_180;
                m.controls.jump = false;
                m.controls.jet_forward = m.controls.jet_backward = false;
            } else {
                const float limit = m.horizontal <= 6000.0f ? 9.0f : 36.0f;
                if (closing_rate(world, m, elapsed) <= limit) backward = !backward;
                m.controls.jet_forward = backward;
                m.controls.jet_backward = !backward;
                m.controls.jump = true;
                if (!jump_ok(m, 0x28)) done = true;
            }
        }
        done = done || m.jump_fuel < 1;
        break;
    }
    case 6: { // FUN_1001fe60
        (void)native_ai_validate(world, m, target);
        const bool blocked = obstacle(world, m);
        if (!blocked || target == m.obstacle_target) {
            (void)steer(m);
            m.controls.throttle = native_attack_throttle(m.horizontal, 0.0f, m.controls.rudder, m.heat);
        }
        done = m.distance <= 2000.0f;
        if (done) m.controls.arrived = true;
        break;
    }
    case 7: { // FUN_1001ff10
        (void)regulate_jets(m);
        (void)native_ai_validate(world, m, m.target);
        fire(world, m, relative_bearing(m));
        (void)native_ai_validate(world, m, m.state_target);
        if (!obstacle(world, m)) {
            m.controls.throttle = native_attack_throttle(m.horizontal, 3000.0f, m.controls.rudder, m.heat);
            (void)steer(m);
        }
        turn_jump(world, m);
        done = m.horizontal <= 3000.0f;
        break;
    }
    case 8: { // FUN_1001fed0
        (void)regulate_jets(m);
        (void)native_ai_validate(world, m, target);
        fire(world, m, steer(m));
        m.controls.throttle = 0.015625f;
        turn_jump(world, m);
        done = m.blocked;
        break;
    }
    case 9: { // FUN_1001ff90
        (void)native_ai_validate(world, m, target);
        fire(world, m, relative_bearing(m));
        if (m.value_180 == 0) {
            if (jump_ok(m, 0x28) && target_above_hidden(world, m)) { // Keep climbing.
                m.controls.jump = true;
                break;
            }
            m.controls.jump = false;
            m.value_180 = 1;
            if (jump_ok(m, 0x14) && draw(4) == 0) m.maneuver_request = 5;
            m.timer_17c = world.now + 0xb5;
        } else if (m.value_180 == 1) {
            const bool hold = world.now <= m.timer_17c;
            if (!hold) m.value_180 = 2;
            m.controls.jump = hold;
            (void)steer(m);
        } else {
            done = regulate_jets(m);
        }
        break;
    }
    case 10: { // FUN_10020240
        (void)native_ai_validate(world, m, target);
        const float relative = (!m.controls.hold && obstacle(world, m)) ? relative_bearing(m) : steer(m);
        fire(world, m, relative);
        m.controls.throttle = 0.015625f;
        turn_jump(world, m);
        break;
    }
    case 11: // FUN_100200e0
        (void)native_ai_validate(world, m, target);
        fire(world, m, relative_bearing(m));
        break;
    case 12: { // FUN_100202a0
        (void)regulate_jets(m);
        (void)native_ai_validate(world, m, m.target);
        if (m.timer_17c < world.now) {
            if (m.horizontal > 15000.0f) {
                release_my_navs(world, m);
                defend_circuit(world, m);
            }
            m.timer_17c = world.now + 0x5a8;
        }
        fire(world, m, relative_bearing(m));
        (void)native_ai_validate(world, m, m.state_target);
        if (!obstacle(world, m)) {
            m.controls.throttle = native_attack_throttle(m.horizontal, 3000.0f, m.controls.rudder, m.heat);
            (void)steer(m);
        }
        turn_jump(world, m);
        if (m.horizontal <= 3000.0f) advance_nav(world, m, m.state_target);
        break;
    }
    default:
        break;
    }
    if (m.movable && m.weapons_exhausted && !m.jets_locked && m.maneuver != 6 && m.state != 4) {
        if (draw(4) == 0 || m.last_maneuver == 5 || !jump_ok(m, 0x28)) {
            m.maneuver_request = draw(2) == 0 ? -2 : 6;
            if (!(m.behaviour & 0x20)) m.maneuver_request = -2;
        } else {
            m.maneuver_request = 4;
            m.value_184 = 1;
        }
    }
    if (m.kind == 1 && m.blocked && !m.controls.hold && !m.jets_locked && m.maneuver != 10) done = true;
    if (m.timer_178 != 0 && m.timer_178 <= world.now) done = true;
    if (m.maneuver_request != 0) done = true;
    if (done) end_maneuver(world, m);
}

std::uint16_t nearest(NativeAiWorld& world, NativeAiMover& m, std::uint16_t set, std::int16_t param) { // FUN_100130a0
    const int limit = param == -3 ? 100000000 : param * 100;
    int best = limit;
    std::uint16_t pick = 0xffff;
    for (std::uint16_t c = iterate(world, m, set, 0xffff); c != 0xffff; c = iterate(world, m, set, c)) {
        if (target_dead(world, c, 2) || !native_ai_validate(world, m, c)) continue;
        const int d = static_cast<int>(m.horizontal);
        if (d < best) { best = d; pick = c; }
    }
    return best < limit && pick != 0xffff ? pick : 0;
}

std::uint16_t farthest(NativeAiWorld& world, NativeAiMover& m, std::uint16_t set, std::int16_t param) { // FUN_10013150
    int threshold = 0;
    if (param == -4) threshold = m.range_166;
    else if (param == -2) threshold = m.range_162;
    else if (param == 0) threshold = static_cast<int>(native_ai_engagement_range(world, set));
    else if (param != -3) threshold = param * 100;
    int best = threshold;
    std::uint16_t pick = 0xffff;
    for (std::uint16_t c = iterate(world, m, set, 0xffff); c != 0xffff; c = iterate(world, m, set, c)) {
        if (target_dead(world, c, 2) || !native_ai_validate(world, m, c)) continue;
        const int d = static_cast<int>(m.horizontal);
        if (best < d) { best = d; pick = c; }
    }
    return threshold < best && pick != 0xffff ? pick : 0;
}

// FUN_10013290. Returns the lancemate already engaging the nearest candidate.
std::int32_t lance_nearest(NativeAiWorld& world, NativeAiMover& m, std::uint16_t set, std::int16_t param,
    std::uint16_t& unengaged, std::uint16_t& any) {
    unengaged = any = 0;
    std::int32_t engaged_by = -1;
    std::vector<std::int32_t> members;
    if (static_cast<std::size_t>(m.team) < world.teams.size())
        for (const auto id : world.teams[static_cast<std::size_t>(m.team)].members)
            if (const auto* member = mover_at(world, id); member && !member->hidden && !member->destroyed)
                members.push_back(id);
    if (members.empty()) return -1;
    const auto current = current_order(world, m.team);
    if (current == -1) return -1;
    const auto order_type = static_cast<std::int16_t>(orders_of(world, m.team)->data.orders[static_cast<std::size_t>(current)].type);
    int best = 100000000;
    for (std::uint16_t c = iterate(world, m, set, 0xffff); c != 0xffff; c = iterate(world, m, set, c)) {
        if (!native_ai_validate(world, m, c)) continue;
        const int d = static_cast<int>(m.horizontal);
        bool candidate = false;
        if (d < best) {
            candidate = true;
            any = c;
            best = d;
            if (!(c & 0x200)) {
                unengaged = c;
                continue;
            }
        }
        if (!(c & 0x200)) continue;
        for (const auto id : members) {
            const auto& member = world.movers[static_cast<std::size_t>(id)];
            if (member.id != m.id && (mech_flags(member) & 0x16) == 0 && (member.target & 0xf000) == 0 &&
                member.target == c && (member.state == 3 || member.state == 2) && candidate && order_type != 4) {
                candidate = false;
                engaged_by = member.id;
                break;
            }
        }
        if (candidate) unengaged = c;
    }
    if (unengaged && nearest(world, m, unengaged, param) == 0) unengaged = 0;
    if (any && nearest(world, m, any, param) == 0) any = 0;
    return engaged_by;
}

std::uint16_t resolve_set(NativeAiWorld& world, NativeAiMover& m, std::uint16_t target) { // FUN_10012f60
    if ((target & 0xf000) == 0) return target;
    std::uint16_t unengaged = 0, any = 0;
    (void)lance_nearest(world, m, target, -3, unengaged, any);
    if (m.state == 2) return unengaged; // DAT_1017ffa8 == 1 never falls back to the engaged target.
    return any;
}

std::uint16_t resolve(std::uint16_t value, std::uint16_t current, std::uint16_t result, std::uint16_t state_target) { // FUN_10013890
    if (value == 0x40) return current;
    if (value == 0x25) return result;
    if (value == 0x2a) return state_target;
    return value;
}

std::uint16_t condition(NativeAiWorld& world, NativeAiMover& m, std::uint16_t type, std::uint16_t set, std::int16_t param) {
    switch (type) {
    case 1: return nearest(world, m, set, param);
    case 2: return farthest(world, m, set, param);
    case 3: { // FUN_10012fe0
        if (param != 0) return nearest(world, m, set, param);
        // 0x10012ffd: the x87 product truncates, so a 22000 radius gives 219 (21900), not 220.
        const auto limit = static_cast<std::int16_t>(static_cast<int>(
            static_cast<long double>(native_ai_engagement_range(world, set)) * 0.01f));
        const auto result = nearest(world, m, set, limit);
        if (result == 0 || (set & 0x100) == 0) return result;
        if (static_cast<std::int32_t>(m.own_nav) == static_cast<std::int16_t>(set)) reset_own_nav(world, m);
        if (m.state == 7) {
            advance_nav(world, m, set);
            if (m.current & 0x1000) advance_nav(world, m, 0x100);
        } else {
            advance_nav(world, m, set);
        }
        return result;
    }
    case 4: return set;
    case 5: return 0;
    case 6: { // FUN_10013520
        if (!target_dead(world, set, 2)) return 0;
        if (leader_of(world, m.team) == world.player && world.radio) world.radio(5, m.formation_slot);
        return set;
    }
    case 7: { // FUN_10013480
        if (m.flags152 & 3) return 0;
        std::int16_t range = param;
        if (param == -2) range = static_cast<std::int16_t>(m.range_162 / 100);
        else if (param == -1) range = static_cast<std::int16_t>(m.range_15e / 100);
        else if (param == 0) range = static_cast<std::int16_t>(static_cast<int>(native_ai_engagement_range(world, set)));
        std::uint16_t unengaged = 0, any = 0;
        (void)lance_nearest(world, m, set, range, unengaged, any);
        return unengaged;
    }
    default: return 0;
    }
}

void exit_state(NativeAiWorld& world, NativeAiMover& m); // FUN_10013b10
void enter_state(NativeAiWorld& world, NativeAiMover& m, std::uint16_t state); // FUN_10013c20

bool state_listed(const NativeAiWorld& world, const NativeAiMover& m, std::int16_t state) { // FUN_10014220
    for (const auto id : m.ait) {
        if (id <= 0) continue;
        for (const auto& table : world.ait_tables)
            if (table.id == id)
                for (const auto& block : table.states)
                    if (static_cast<std::int32_t>(block.state_id) == state) return true;
    }
    return false;
}

void push_state(NativeAiMover& m) { // FUN_10013750
    m.stack[0] = static_cast<std::uint32_t>(m.state) | static_cast<std::uint32_t>(m.target) << 16;
    if (m.stack_depth == 0) ++m.stack_depth;
}

// FUN_100141d0: transition now, or overwrite the pending stack entry.
void order_state(NativeAiWorld& world, NativeAiMover& m, std::int16_t state, std::uint16_t target) {
    if (m.stack_depth == 0) {
        native_ai_transition(world, m, state, target, false);
        return;
    }
    if (m.stack_depth < m.stack.size())
        m.stack[m.stack_depth] = static_cast<std::uint16_t>(state) | static_cast<std::uint32_t>(target) << 16;
}

bool action(NativeAiWorld& world, NativeAiMover& m, const AitStateRule& rule) {
    switch (rule.action) {
    case 0: return true;
    case 1: m.stack_depth = 0; return true;
    case 2: push_state(m); return true;
    case 3: { // FUN_100137b0
        if (m.stack_depth == 0) return true;
        --m.stack_depth;
        const auto entry = m.stack[m.stack_depth];
        native_ai_transition(world, m, static_cast<std::int16_t>(entry & 0xffff), static_cast<std::uint16_t>(entry >> 16), false);
        return false;
    }
    case 4: { // FUN_10014670
        if (auto* leader = mover_at(world, leader_of(world, m.team)); leader && leader->event_code == 0) {
            leader->event_code = rule.condition_type;
            leader->event_value = static_cast<std::uint16_t>(m.current);
        }
        return false;
    }
    default: return false;
    }
}

void assist(NativeAiWorld& world, NativeAiMover& m) { // FUN_10012a80
    if (m.flags152 & 1) return;
    std::uint16_t attacker = 0xffff;
    for (const auto& other : world.movers) { // FUN_10013800
        if ((other.hidden || other.destroyed) || other.target != static_cast<std::uint16_t>(m.id | 0x200)) continue;
        if (alliance_of(world, other.id) == alliance_of(world, m.id) || other.state != 3) continue;
        attacker = static_cast<std::uint16_t>(other.id | 0x200);
        break;
    }
    if (attacker == 0xffff) return;
    if (m.own_nav == m.target && m.state == 8) return;
    if ((m.state == 2 || m.state == 3) && attacker == m.target) return;
    std::uint16_t unengaged = 0, any = 0;
    const auto engaged_by = lance_nearest(world, m, attacker, -3, unengaged, any);
    if (auto* mate = mover_at(world, engaged_by)) {
        if ((mate->flags152 & 0x40) == 0) native_ai_transition(world, *mate, 0, 0, false);
        else attacker = 0xffff;
    }
    if (attacker != 0xffff) native_ai_transition(world, m, 2, attacker, true);
}

bool run_rules(NativeAiWorld& world, NativeAiMover& m) { // FUN_10012280
    assist(world, m);
    bool matched = false;
    for (std::size_t i = 0; i < m.rules.size(); ++i) { // Native reads the live +0x118 list.
        const auto* rule = m.rules[i];
        auto value = resolve(rule->target_set, m.target, 0, m.state_target);
        const auto param = static_cast<std::int16_t>(resolve(static_cast<std::uint16_t>(rule->param), m.target, 0, m.state_target));
        if (m.event_code == rule->condition_type &&
            static_cast<std::int32_t>(m.event_value) == static_cast<std::int16_t>(value)) {
            matched = true;
            m.event_code = 0;
        }
        if (!matched) {
            if (rule->condition_type == 0 || rule->condition_type >= 8) continue;
            value = condition(world, m, rule->condition_type, value, param);
            if (value == 0) continue;
        }
        if (action(world, m, *rule)) {
            const auto target = resolve(rule->next_target, m.target, value, m.state_target);
            native_ai_transition(world, m, rule->next_state, target, false);
            return true;
        }
    }
    return false;
}

void handle_state(NativeAiWorld& world, NativeAiMover& m, std::uint16_t target) {
    switch (m.state) {
    case 0:
    case 11:
        m.horizontal = 0.0f; // FUN_10013570
        return;
    case 3:
        m.controls.trigger = false; // FUN_10013720, then FUN_1001ed10.
        run_maneuver(world, m, target, world.elapsed);
        return;
    default:
        break;
    }
    // FUN_10013580: validate, FUN_100203c0, then the engagement range.
    (void)native_ai_validate(world, m, target);
    (void)regulate_jets(m);
    const float range = native_ai_engagement_range(world, target);
    switch (m.state) {
    case 2: {
        m.controls.trigger = false;
        float relative;
        if (!obstacle(world, m)) {
            m.controls.throttle = native_attack_throttle(m.horizontal, range, m.controls.rudder, m.heat);
            relative = steer(m);
        } else {
            relative = relative_bearing(m);
        }
        if (world.fire_attempt) world.fire_attempt(m, relative);
        return;
    }
    case 4:
        m.bearing = std::fmod(m.bearing + 180.0f, 360.0f);
        if (!obstacle(world, m)) {
            m.controls.throttle = 0.015625f;
            (void)steer(m);
        }
        return;
    case 5:
        sweep(world, m);
        if (!obstacle(world, m)) {
            m.controls.throttle = native_attack_throttle(m.horizontal, range, m.controls.rudder, m.heat);
            (void)steer(m);
        }
        claim_formation_nav(world, m);
        return;
    case 6:
    case 7:
    case 8:
        sweep(world, m);
        if (!obstacle(world, m)) {
            m.controls.throttle = native_attack_throttle(m.horizontal, range, m.controls.rudder, m.heat);
            (void)steer(m);
        }
        return;
    default:
        if (m.ai) m.controls.throttle = 0.0125f;
        return;
    }
}

void exit_state(NativeAiWorld& world, NativeAiMover& m) {
    m.controls.trigger = false;
    std::uint16_t keep = 0;
    // FUN_10030600(10, +0x0c): "reports task complete. Rejoining formation".
    const auto report = [&](int mask) {
        if (target_dead(world, m.target, mask) && (m.flags152 & 0x10) && world.radio) world.radio(10, m.formation_slot);
    };
    switch (m.state) {
    case 2:
        if (!target_dead(world, m.target, 2)) keep = m.flags152;
        else if ((m.flags152 & 0x10) && world.radio) world.radio(10, m.formation_slot);
        break;
    case 3:
        end_maneuver(world, m); // FUN_1001f7d0
        m.controls.rudder = 0.0f;
        m.controls.elevation = 0.0f;
        m.controls.azimuth = 0.0f;
        [[fallthrough]];
    case 6:
        report(8);
        break;
    case 7:
        report(4);
        [[fallthrough]];
    case 5:
        release_my_navs(world, m);
        break;
    default:
        break;
    }
    m.flags152 = static_cast<std::uint16_t>((m.flags152 & 0xffef) | keep);
}

void enter_state(NativeAiWorld& world, NativeAiMover& m, std::uint16_t state) {
    if (m.flag10) { // +0x14 & 0x10: mover +0xa0 = 0 (startup requested).
        m.flag10 = false;
        if (world.power) world.power(m.id, false);
    }
    if (state != 3) {
        const auto* player = mover_at(world, world.player);
        if (player && player->team == m.team) m.flags152 &= 3;
    }
    switch (state) {
    case 2: {
        const auto draw = world.random ? world.random->next(10) : 0;
        m.next_attempt = world.now + static_cast<std::int64_t>(draw) * 22;
        const auto leader = leader_of(world, m.team != world.player ? 1 : 0);
        if (leader != 0 && m.state == 7 && (m.own_nav & 0x1000)) {
            const int index = create_nav(world, m, m.position.x, m.position.y, m.position.z);
            if (index != -1) {
                auto& nav = world.navs[static_cast<std::size_t>(index)];
                nav.flags |= 1;
                nav.owner = m.id | 0x200;
                m.own_nav = static_cast<std::uint32_t>(index) | 0x100;
            }
        }
        break;
    }
    case 4:
        m.flags152 = 1;
        break;
    case 5:
        claim_formation_nav(world, m);
        break;
    case 7:
        defend_circuit(world, m);
        break;
    case 11:
        m.flags152 = 1;
        [[fallthrough]];
    case 10:
        m.flag10 = true;
        if (world.power) world.power(m.id, true); // Mover +0xa0 |= 3: reactor shutdown.
        [[fallthrough]];
    case 0:
        m.horizontal = 0.0f;
        m.controls.throttle = 0.0f;
        break;
    default:
        break;
    }
    m.state = state;
}

void elect_leader(NativeAiWorld& world, std::int32_t team) { // FUN_10012b30
    if (team < 0 || static_cast<std::size_t>(team) >= world.teams.size()) return;
    auto& t = world.teams[static_cast<std::size_t>(team)];
    const auto old = t.leader;
    t.leader = -1;
    for (const auto id : t.members) {
        const auto* m = mover_at(world, id);
        if (m && id != old && !m->hidden && !m->destroyed) { t.leader = id; break; }
    }
}

void renumber_slots(NativeAiWorld& world, std::int32_t team) { // FUN_10019370
    if (leader_of(world, team) == -1) elect_leader(world, team);
    const auto leader = leader_of(world, team);
    if (leader == -1 || static_cast<std::size_t>(team) >= world.teams.size()) return;
    std::int32_t slot = 1;
    for (const auto id : world.teams[static_cast<std::size_t>(team)].members) {
        auto* m = mover_at(world, id);
        if (!m || m->kind != 1 || m->hidden || m->destroyed) continue;
        m->formation_slot = id == leader ? 0 : slot++;
    }
}

// FUN_10014d70 with an enemy-sighted event.
void lance_event(NativeAiWorld& world, std::int32_t team, std::uint16_t code, std::uint16_t target) {
    if (code != 7 || (target & 0xf000)) return;
    const auto leader = leader_of(world, team);
    if (leader == -1 || static_cast<std::size_t>(team) >= world.teams.size()) return;
    std::vector<std::int32_t> members;
    for (const auto id : world.teams[static_cast<std::size_t>(team)].members)
        if (const auto* m = mover_at(world, id); m && !m->hidden && !m->destroyed) members.push_back(id);
    if (members.empty()) return;
    std::int32_t rating = 0;
    if (((target >> 8) & 0xf) == 2)
        if (const auto* t = mover_at(world, target & 0xff)) rating = t->rating;
    const auto free = [&](const NativeAiMover& m) {
        return m.state != 2 && m.state != 3 && !m.weapons_exhausted && m.hostile_to_player != 0;
    };
    if (current_order(world, team) == 4) { // The original tests the order index, not the type.
        const auto* orders = orders_of(world, team);
        int limit = orders && orders->data.orders.size() > 4 ? orders->data.orders[4].member_limit : 0;
        if (limit == 0) limit = static_cast<int>(members.size());
        for (const auto id : members) {
            if (limit == 0) return;
            auto& m = world.movers[static_cast<std::size_t>(id)];
            if (free(m)) native_ai_transition(world, m, 2, target, true);
        }
        return;
    }
    std::int32_t chosen = -1;
    int best = 0x7fff;
    for (const auto id : members) {
        const auto& m = world.movers[static_cast<std::size_t>(id)];
        if (m.id == leader || (m.flags152 & 3) || !free(m)) continue;
        const int difference = std::abs(m.rating - rating);
        if (difference < best) { best = difference; chosen = m.id; }
    }
    auto* pick = mover_at(world, chosen);
    if (!pick) {
        pick = mover_at(world, leader);
        if (!pick || (pick->flags152 & 3) || pick->state == 2 || pick->state == 3 || pick->weapons_exhausted ||
            pick->hostile_to_player == 0)
            return;
    }
    native_ai_transition(world, *pick, 2, target, true);
    pick->flags152 = static_cast<std::uint16_t>((pick->flags152 | 0x20) & 0xffbf);
}

std::int16_t order_index_bit(std::uint32_t flags) {
    std::int16_t bit = 0;
    while (bit < 16 && (flags & (1u << bit)) == 0) ++bit;
    return bit;
}

std::uint16_t aggression_flags(std::uint8_t value) { // FUN_10014b70
    return value == 1 ? 2 : value == 2 ? 1 : 0;
}

// FUN_10014ff0 after the leader event: assign a free member to the order target.
void lance_orders(NativeAiWorld& world, std::int32_t team) {
    const auto leader = leader_of(world, team);
    if (leader == -1) return;
    if (auto* l = mover_at(world, leader); l && l->event_code != 0) {
        lance_event(world, team, l->event_code, l->event_value);
        l->event_code = 0;
    }
    if (world.player == leader) return;
    const auto* orders = orders_of(world, team);
    const auto current = current_order(world, team);
    if (!orders || current == -1) return;
    const auto& data = orders->data.orders[static_cast<std::size_t>(current)];
    const auto& runtime = orders->orders[static_cast<std::size_t>(current)];
    const auto flags = static_cast<std::uint32_t>(data.type);
    if (flags == 0 || (flags & 0xe10)) return;
    std::vector<std::int32_t> members;
    for (const auto id : world.teams[static_cast<std::size_t>(team)].members)
        if (const auto* m = mover_at(world, id); m && (mech_flags(*m) & 0x16) == 0) members.push_back(id);
    if (members.empty()) return;
    std::uint16_t target = 0;
    for (std::size_t k = 0; k < runtime.targets.size() && target == 0; ++k) {
        int limit = data.member_limit != 0 ? data.member_limit : static_cast<int>(members.size());
        target = runtime.targets[k];
        if (target_dead(world, target, static_cast<int>(flags))) { target = 0; continue; }
        for (const auto id : members) {
            if (limit == 0) break;
            const auto& m = world.movers[static_cast<std::size_t>(id)];
            if (m.target != target) continue;
            const auto s = m.state;
            const bool counts = (flags == 4 && s == 7) || ((flags == 1 || flags == 2) && (s == 2 || s == 3)) ||
                (flags == 8 && s == 2) || ((flags == 0x20 || flags == 0x100 || flags == 0x200 || flags == 0x400) && s == 8) ||
                flags == 0x1000 || (flags == 0x2000 && s == 4);
            if (counts) --limit;
        }
        if (limit == 0) target = 0;
    }
    if (target == 0) return;
    NativeAiMover* chosen = nullptr;
    for (const auto id : members) {
        auto& m = world.movers[static_cast<std::size_t>(id)];
        if ((m.state == 0 || (m.state == 5 && !m.weapons_exhausted)) && m.id != leader) { chosen = &m; break; }
    }
    if (!chosen) {
        auto* l = mover_at(world, leader);
        if (!l || l->state != 0 || l->weapons_exhausted) return;
        chosen = l;
    }
    chosen->ait[2] = native_ait_for_order(order_index_bit(flags) + 1, chosen->id == leader);
    std::int16_t state = -1;
    if (flags == 4) state = 7;
    else if (flags == 1 || flags == 2 || flags == 8) state = 2;
    else if (flags == 0x20 || flags == 0x100 || flags == 0x200 || flags == 0x400) state = 8;
    else if (flags == 0x1000) {
        state = 0;
        if (world.nuke) world.nuke(chosen->id); // FUN_10044750
    } else if (flags == 0x2000) state = 4;
    if (state == -1) return;
    order_state(world, *chosen, state, target);
    chosen->flags152 = static_cast<std::uint16_t>(chosen->flags152 | aggression_flags(data.aggression) | 0x40);
}

} // namespace

std::int16_t native_ait_for_order(int order_index, bool leader) noexcept {
    static constexpr std::int16_t table[32] = {1, 1, 7, 3, 7, 3, 6, 2, 9, 5, 1, 1, 9, 5, 1, 1,
                                               1, 1, 9, 5, 1, 1, 1, 1, 1, 1, 1, 1, 8, 4, 0, 0};
    if (order_index < 0 || order_index >= 16) return 0;
    return table[order_index * 2 + (leader ? 0 : 1)];
}

float native_ai_engagement_range(const NativeAiWorld& world, std::uint16_t target) noexcept {
    const auto category = target & 0xf00;
    float range = 100.0f;
    if (category == 0x100) {
        const auto index = static_cast<std::size_t>(target & 0xff);
        range = index < world.navs.size() ? world.navs[index].radius : 0.0f;
    } else if (category == 0x200 || category == 0x400) {
        range = 10000.0f;
    }
    return range < 100.0f ? 100.0f : range;
}

void native_ai_initialize(NativeAiWorld& world, NativeAiMover& m, std::span<const std::uint16_t, 8> gps_words) {
    m.own_nav = kAiNoTarget;
    m.state = 0;
    m.state_target = m.target = 0;
    m.flags152 = 0;
    m.event_code = 0;
    m.stack_depth = 0;
    m.ait = {0, 0, 0};
    if (m.ai) {
        m.state = kAiInactiveState;
        m.ait[0] = native_ait_for_order(0, m.id == leader_of(world, m.team));
        const auto word = [](std::uint16_t value) { return (value == 0 ? 250 : value) * 100; };
        m.range_166 = word(gps_words[1]);
        m.range_15e = word(gps_words[2]);
        m.range_162 = word(gps_words[3]);
        m.skill2 = static_cast<std::int8_t>(gps_words[4] == 0 ? 1 : gps_words[4]); // +0x159 from GPS +0x138.
    } else {
        m.skill2 = 0; // Only AI movers copy the GPS word; FUN_1001f100 still runs.
    }
    // FUN_1001f100 for every mover: skill 2 clamped to 1..4, then behaviour bits.
    if (m.skill2 < 1 || m.skill2 > 4) m.skill2 = 1;
    m.behaviour = 0;
    if (m.skill2 < 4) m.behaviour |= 0x1 | 0x2;
    if (m.skill2 < 3) m.behaviour |= 0x4;
    if (m.kind == 1 && m.skill2 < 6) m.behaviour |= 0x8;
    if (m.skill2 < 5) m.behaviour |= 0x10;
    if (m.kind == 1 && m.skill2 < 2) m.behaviour |= 0x20;
    if (m.skill2 < 6) m.behaviour |= 0x40;
    m.maneuver = m.last_maneuver = -1;
    m.maneuver_request = 0;
    m.zone_hits = {};
    const auto* player = mover_at(world, world.player);
    m.hostile_to_player = player && player->team != m.team ? 1 : 0;
    native_ai_rebuild_rules(world, m);
}

// FUN_10012a00 (from FUN_10016690 outside network play): the mover leaves its state
// (FUN_10013b10), drops its state target, target, flags and state (12 for an AI mover, else
// 0), clears the three order slots (FUN_10014b90 with -1), the event stack, the fire cadence
// and its controls, releases its own nav (FUN_100153b0) and rebuilds the rules (FUN_100123a0).
void native_ai_deactivate(NativeAiWorld& world, NativeAiMover& m) {
    exit_state(world, m);
    m.state_target = 0;
    m.target = 0;
    m.flags152 = 0;
    m.state = m.ai ? kAiInactiveState : 0;
    m.ait = {0, 0, 0};
    m.stack_depth = 0;
    m.next_attempt = 0;
    m.event_code = 0;
    m.controls = {};
    reset_own_nav(world, m);
    native_ai_rebuild_rules(world, m);
}

void native_ai_rebuild_rules(const NativeAiWorld& world, NativeAiMover& m) {
    m.rules.clear();
    for (int slot = 2; slot >= 0; --slot) {
        const auto id = m.ait[static_cast<std::size_t>(slot)];
        if (id <= 0) continue;
        const AitTable* table = nullptr;
        for (const auto& candidate : world.ait_tables)
            if (candidate.id == id) table = &candidate;
        if (!table) continue;
        const AitStateBlock* block = nullptr;
        for (const auto& candidate : table->states)
            if (candidate.state_id == m.state) { block = &candidate; break; }
        if (!block) continue;
        for (const auto& rule : block->rules) {
            if (rule.condition_type == 0) break;
            const bool duplicate = std::any_of(m.rules.begin(), m.rules.end(), [&](const AitStateRule* existing) {
                return existing->target_set == rule.target_set && existing->condition_type == rule.condition_type;
            });
            if (!duplicate) m.rules.push_back(&rule);
        }
    }
}

bool native_ai_validate(NativeAiWorld& world, NativeAiMover& m, std::uint16_t target) {
    m.current = static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(target)));
    const auto category = m.current & 0xf00;
    const auto index = static_cast<int>(m.current & 0xff);
    int result = -3;
    if (category == 0x100) result = validate_nav(world, m, index, 0, true);
    else if (category == 0x200) result = validate_mech(world, m, index, 0, true);
    else if (category == 0x400) result = validate_object(world, m, index, 0, true);
    if (result < 0 || (category != 0x100 && category != 0x200 && category != 0x400)) {
        m.current |= 0x1000;
        return false;
    }
    return true;
}

void native_ai_cycle_target(NativeAiWorld& world, NativeAiMover& mover, int step, std::uint32_t flags) {
    cycle_target(world, mover, step, flags);
}

void native_ai_nearest_enemy(NativeAiWorld& world) {
    auto* m = mover_at(world, world.player);
    if (!m) return;
    const auto saved = m->current;
    float best = 3.4e38f;
    std::uint32_t best_code = 0xffffffffu, compared = 0;
    cycle_target(world, *m, 0, 0x40008); // FUN_1001de10(0)
    do {
        const auto code = m->current;
        if (code & 0x1000) break;
        compared = code;
        if (m->distance < best) {
            compared = 0;
            best_code = code;
            best = m->distance;
        }
        cycle_target(world, *m, 1, 0x40008);
    } while (best_code != compared);
    if (best_code == 0xffffffffu || best > kSensorRange) {
        m->current = saved;
        return;
    }
    if (!native_ai_validate(world, *m, static_cast<std::uint16_t>(best_code))) m->current = saved; // FUN_1001d840
}

void native_ai_target_picked(NativeAiWorld& world, std::uint16_t picked) {
    auto* m = mover_at(world, world.player);
    if (m && picked != 0) {
        const auto saved = m->current;
        const int index = picked & 0xff;
        std::uint32_t code = 0xffffffffu;
        // The validators still see the previous DAT_10180c30 here.
        if ((picked & 0xf00) == 0x200 && validate_mech(world, *m, index, 0, true) >= 0) code = index | 0x200u;
        else if ((picked & 0xf00) == 0x400 && validate_object(world, *m, index, 0, true) >= 0) code = index | 0x400u;
        if (code != 0xffffffffu && m->current != code &&
            !native_ai_validate(world, *m, static_cast<std::uint16_t>(code)))
            m->current = saved;
    }
    world.reticle_target = true;
}

std::int32_t native_ai_command_point(const NativeAiWorld& world,std::int32_t point) {
    const auto* player=mover_at(world,world.player);
    if(player) for(const auto& mover:world.movers)
        if(mover.team==player->team && mover.formation_slot==point) return mover.id;
    return -1;
}

bool native_ai_player_order(NativeAiWorld& world,std::int32_t point,std::int16_t order) {
    auto* player=mover_at(world,world.player);
    const auto recipient=native_ai_command_point(world,point);
    if(!player || recipient<0) return false;
    std::uint16_t target=kAiNoTarget;
    int radio=-1;
    switch(order) {
    case 2: target=player->current?static_cast<std::uint16_t>(player->current):kAiNoTarget;
        if(target&0x100) target=0xffff;
        radio=1;break;
    case 3: target=0;break;
    case 5: target=0x2201;radio=2;break;
    case 7: target=player->current?static_cast<std::uint16_t>(player->current):kAiNoTarget;radio=3;break;
    case 8: target=0x2100;radio=4;break;
    case 11: target=0;radio=9;break;
    default: break;
    }
    if(target&0x1000) return false;
    const auto set=recipient==world.player?static_cast<std::uint16_t>(0x4200):
        static_cast<std::uint16_t>(point|0x200);
    std::uint16_t previous=0xffff;
    for(;;) {
        previous=iterate(world,*player,set,previous);
        if(previous==0xffff) break;
        if((previous&0x200)==0 || previous==target) continue;
        auto* mover=mover_at(world,previous&0xff);
        if(!mover || mover->id==world.player || mover->state==kAiInactiveState || !state_listed(world,*mover,order)) continue;
        if(order==3) {mover->flags152&=0xfffc;mover->hostile_to_player=mover->hostile_to_player==0;}
        else {
            mover->flags152=0;
            native_ai_transition(world,*mover,order,target,order!=7);
            if(order==2) mover->flags152|=0x11;
            else {if(order==5) mover->hostile_to_player=0;mover->flags152|=0x12;}
        }
    }
    if(radio!=-1 && world.radio) world.radio(radio,point);
    return true;
}

std::int32_t native_ai_alliance(const NativeAiWorld& world, std::uint16_t target) noexcept {
    const int index = target & 0xff;
    if ((target & 0xf00) == 0x200) return alliance_of(world, index);
    if ((target & 0xf00) == 0x400 && static_cast<std::size_t>(index) < world.objects.size())
        return object_alliance(world, index);
    return 2;
}

void native_ai_transition(NativeAiWorld& world, NativeAiMover& m, std::int16_t next_state,
    std::uint16_t target, bool push) {
    if (next_state == -1 || !state_listed(world, m, next_state)) return;
    if (static const bool trace = std::getenv("MW2_AI_TRACE") != nullptr; trace)
        std::fprintf(stderr, "ai now=%lld mover=%d state %d -> %d target=0x%x push=%d order=%d rng=%zu\n",
            static_cast<long long>(world.now), m.id, m.state, next_state, target, push ? 1 : 0,
            current_order(world, m.team), world.random ? world.random->cursor() : 0);
    if (push) push_state(m);
    else m.stack_depth = 0;
    exit_state(world, m);
    if (next_state == 5 && target == 0x2201 && leader_of(world, m.team) == m.id) {
        next_state = 0;
        target = 0;
    }
    target = resolve_set(world, m, target);
    m.state_target = target;
    m.target = target;
    enter_state(world, m, static_cast<std::uint16_t>(next_state));
    native_ai_rebuild_rules(world, m);
}

bool native_ai_formation_point(const NativeAiWorld& world, std::int32_t id, math::Vec3& position, float& angle) {
    const auto* m = mover_at(world, id);
    if (!m) return false;
    const auto leader_id = leader_of(world, m->team);
    const auto* leader = mover_at(world, leader_id);
    if (!leader) return false;
    if (leader_id == id) {
        position = leader->position;
        angle = leader->heading_deg;
        return true;
    }
    if (m->team < 0 || static_cast<std::size_t>(m->team) >= world.teams.size()) return false;
    const auto& team = world.teams[static_cast<std::size_t>(m->team)];
    const auto slot = static_cast<std::size_t>(std::clamp(m->formation_slot, 0, 7));
    angle = team.formation_angle[slot];
    position = math::make_transform({0.0f, leader->heading_deg, 0.0f}, leader->position)
        .apply({team.formation_x[slot], 0.0f, team.formation_z[slot]});
    return true;
}

void native_ai_release_nav(NativeAiWorld& world, std::int32_t mover, std::uint32_t nav) {
    if ((nav & 0x100) == 0) return;
    const auto index = nav & 0xff;
    if (index >= world.navs.size()) return;
    const auto& record = world.navs[index];
    if ((record.flags & 1) == 0 || record.owner != (mover | 0x200)) return;
    world.navs.erase(world.navs.begin() + static_cast<std::ptrdiff_t>(index));
    const auto fix16 = [&](std::uint16_t& value) {
        if ((value & 0x100) && index < (value & 0xffu)) value = static_cast<std::uint16_t>(value - 1);
    };
    const auto fix32 = [&](std::uint32_t& value) {
        if ((value & 0x100) && index < (value & 0xffu)) value -= 1;
    };
    for (auto& m : world.movers) {
        fix16(m.state_target);
        fix16(m.target);
        if (m.id != world.player) fix32(m.current);
        fix32(m.own_nav);
    }
}

void native_ai_activate_team(NativeAiWorld& world, std::int32_t team) { // FUN_100149b0
    if (team < 0 || static_cast<std::size_t>(team) >= world.teams.size()) return;
    auto leader = leader_of(world, team);
    if (leader == -1) {
        elect_leader(world, team);
        leader = leader_of(world, team);
        if (leader == -1) return;
    }
    std::vector<std::int32_t> members;
    for (const auto id : world.teams[static_cast<std::size_t>(team)].members)
        if (const auto* m = mover_at(world, id); m && !m->hidden && !m->destroyed) members.push_back(id);
    if (members.empty()) return;
    const auto* orders = orders_of(world, team);
    const auto current = current_order(world, team);
    std::uint32_t flags = 0x200;
    std::uint8_t aggression = 0;
    if (orders && current != -1) {
        flags = static_cast<std::uint32_t>(orders->data.orders[static_cast<std::size_t>(current)].type) & 0xffff;
        aggression = orders->data.orders[static_cast<std::size_t>(current)].aggression;
    }
    std::int16_t state = 5;
    if (flags == 0x400) state = 10;
    else if (flags == 0x800 || flags == 0x10) state = 11;
    const auto bit = order_index_bit(flags);
    for (const auto id : members) {
        auto& m = world.movers[static_cast<std::size_t>(id)];
        if (!m.ai) continue;
        m.ait[2] = native_ait_for_order(bit + 1, m.id == leader);
        if (leader == world.player && world.player_lance_ordered) continue;
        if (m.id == leader && state == 5) order_state(world, m, 0, 0);
        else order_state(world, m, state, 2);
        m.flags152 = static_cast<std::uint16_t>((m.flags152 & 0xfffc) | aggression_flags(aggression) | 0x40);
        reset_own_nav(world, m);
    }
    if (leader == world.player && flags != 0x10) world.player_lance_ordered = true;
}

void native_ai_start_mission(NativeAiWorld& world) {
    for (std::size_t team = 0; team < world.teams.size(); ++team) {
        renumber_slots(world, static_cast<std::int32_t>(team));
        native_ai_activate_team(world, static_cast<std::int32_t>(team));
    }
}

void native_ai_player_attacks(NativeAiWorld& world, std::int32_t victim) { // FUN_100145a0
    auto* player = mover_at(world, world.player);
    if (!player) return;
    player->state = 3;
    player->target = static_cast<std::uint16_t>(victim | 0x200);
}

void native_ai_think(NativeAiWorld& world, NativeAiMover& m) {
    if (m.controller == 1) return; // 0x100121b0: before the leader's events too.
    if (m.state == kAiInactiveState) return;
    if (leader_of(world, m.team) == m.id) lance_orders(world, m.team);
    if (m.id == world.player && !world.pilot_player) {
        // FUN_100121b0 for a mover that is not AI (+0x10 0, the player): after the leader's
        // events, a contact this update (+0xa4) with an enemy mover (+0x7c, alliance 1)
        // makes its record attack that mover.
        if (m.blocked && m.contact_mover >= 0 && alliance_of(world, m.contact_mover) == 1)
            native_ai_player_attacks(world, m.contact_mover);
        return;
    }
    if (!m.ai) return;
    if (!run_rules(world, m)) handle_state(world, m, m.state_target);
    (void)native_ai_validate(world, m, m.target);
}

bool native_ai_line_clear(const NativeAiWorld& world, const NativeAiMover& m, float from_y) {
    if (!world.ray) return true;
    math::Vec3 to{};
    const auto index = static_cast<std::size_t>(m.current & 0xff);
    if ((m.current & 0xf00) == 0x200 && index < world.movers.size()) to = world.movers[index].position;
    else if ((m.current & 0xf00) == 0x400 && index < world.objects.size()) to = world.objects[index].position;
    else if ((m.current & 0xf00) == 0x100 && index < world.navs.size()) to = world.navs[index].position;
    else return true;
    const auto hit = world.ray({m.position.x, from_y, m.position.z}, to, m.id);
    if (!hit.hit) return true;
    // A mech (+2 & 0x100) or object (+2 & 0x200) hit is clear only when it is the target.
    const std::uint32_t category = hit.target & 0xf00u;
    return (category == 0x200 || category == 0x400) && category == (m.current & 0xf00) &&
        (hit.target & 0xff) == (m.current & 0xff);
}

void native_ai_evade(NativeAiWorld& world, const NativeAiMover& shooter, std::size_t catalog_index, bool guided) {
    const auto draw = [&](std::uint32_t bound) { return world.random ? static_cast<int>(world.random->next(bound)) : 0; };
    if (!(shooter.behaviour & 0x4) || draw(3) == 0) return;
    if (!guided && catalog_index != 0x15) return;
    const std::uint32_t aimed = !shooter.ai && (shooter.target & 0x200) ? shooter.target : shooter.current;
    const auto index = static_cast<std::int32_t>(aimed & 0xff);
    if (index == 0 || (aimed & 0xf00) != 0x200) return;
    auto* victim = mover_at(world, index);
    if (!victim || victim->maneuver_request == 4) return;
    if (!shooter.ai) {
        // FUN_10022f00/FUN_1002ea50 require the aim point and target on screen; the
        // remaining test is |fmod(relative bearing, 360)| < 15 (elevation/3840 < 3).
        float relative = std::atan2(victim->position.x - shooter.position.x, victim->position.z - shooter.position.z)
            * kRadToDeg - shooter.heading_deg;
        relative = std::fmod(relative, 360.0f);
        if (relative > 180.0f) relative -= 360.0f;
        else if (relative < -180.0f) relative += 360.0f;
        if (!(relative < 15.0f && relative > -15.0f)) return;
    }
    if (!jump_ok(*victim, 0x41)) return;
    if (draw(3) != 0) {
        // FUN_100209e0: the shooter's bearing in the victim's frame, 0..360.
        float relative = std::atan2(shooter.position.x - victim->position.x, shooter.position.z - victim->position.z)
            * kRadToDeg - victim->heading_deg;
        const float angle = std::fmod(std::fmod(relative, 360.0f) + 360.0f, 360.0f);
        int direction = draw(2) == 0 ? 1 : -1;
        const int side = ((static_cast<int>(angle * 0.011111111f) + 1) % 4) * 4;
        for (int attempt = 0; attempt < 2; ++attempt) {
            math::Vec3 from{}, to{};
            probe(*victim, direction, side, 5000.0f, false, from, to);
            if (!world.ray || !world.ray(from, to, victim->id).hit) {
                victim->maneuver_request = 11;
                victim->value_180 = side; // FUN_1001f560 clears +0x180 before mode 11 runs.
                break;
            }
            direction = -direction;
        }
    }
    if (victim->maneuver_request == 0 && (victim->behaviour & 0x2)) victim->maneuver_request = 4;
}

std::int32_t native_ai_designate(NativeAiWorld& world, NativeAiMover& m, bool request, bool autopilot, bool* arrived) {
    const bool player = m.id == world.player;
    const auto category = m.current & 0xf00;
    const auto index = static_cast<std::size_t>(m.current & 0xff);
    const auto bit = static_cast<std::uint16_t>(1u << (static_cast<unsigned>(m.team) & 0x1f));
    if (category == 0x100 && index < world.navs.size()) {
        auto& nav = world.navs[index];
        // 0x1001d8b2: inside the radius, off autopilot (mover +0x20 -> +0xbc != 1).
        if (player && m.horizontal < nav.radius && !autopilot) {
            if (!(nav.flags & 0x20)) {
                nav.flags |= 0x20;
                nav.designated_by |= bit;
                if (arrived) *arrived = true; // FUN_10031960(0xe7, 100)
            }
            cycle_target(world, m, 1, 1); // FUN_1001dd90(obj, 1, 0)
            return 0;
        }
    }
    std::int32_t code = 0;
    if (!request) return code;
    if (category == 0x200) {
        auto* target = mover_at(world, static_cast<std::int32_t>(index));
        if (!target) return code;
        if (target->designated_by & bit) return 3;
        if (m.horizontal < target->collision_radius + 20000.0f) {
            target->designated = true;
            target->designated_by |= bit;
            return 1;
        }
        return 2;
    }
    if (category == 0x400 && index < world.objects.size()) {
        auto& object = world.objects[index];
        if (object.designated_by & bit) return 3;
        if (m.horizontal < object.radius + 20000.0f) {
            object.designated = true;
            object.designated_by |= bit;
            return 1;
        }
        return 2;
    }
    return 0; // Navpoint and other targets return before the HUD code is set.
}

bool native_ai_designated(const NativeAiWorld& world, std::uint16_t target, std::int32_t team) noexcept {
    const auto index = static_cast<std::size_t>(target & 0xff);
    const auto bit = 1u << (static_cast<unsigned>(team) & 0x1f);
    switch (target >> 8) {
    case 1: return index < world.navs.size() && (world.navs[index].flags & 0x20) && (world.navs[index].designated_by & bit);
    case 2: return index < world.movers.size() && world.movers[index].designated && (world.movers[index].designated_by & bit);
    case 4: return index < world.objects.size() && world.objects[index].designated && (world.objects[index].designated_by & bit);
    default: return false;
    }
}

bool native_ai_autopilot_steer(NativeAiWorld& world, NativeAiMover& mover) {
    if (obstacle(world, mover)) return true;
    (void)steer(mover);
    return false;
}

} // namespace mech2
