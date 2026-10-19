#include "mech2/physics_effects.hpp"

#include <bit>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {
void check(bool value, std::string_view message) {
    if (!value) throw std::runtime_error(std::string(message));
}
void near(float actual, float expected, std::string_view message) {
    check(std::abs(actual - expected) < 1.0e-5f, message);
}

void test_native_math() {
    using mech2::native_effect_heading;
    near(mech2::native_effect_vector_length({3, 4, 0}), 4.75f, "native norm is max-axis approximation");
    near(mech2::native_effect_vector_length({-2, -2, -2}), 3, "native norm handles equal negative axes");
    near(native_effect_heading(0, 0), 45, "native zero-vector heading is 45");
    near(native_effect_heading(0, 1), 0, "native +Z heading");
    near(native_effect_heading(0, -1), 180, "native -Z heading");
    near(native_effect_heading(1, 0), 90, "native +X heading");
    near(native_effect_heading(-1, 0), -90, "native -X heading");
    near(native_effect_heading(1, 1), 45, "native equal axes bypass table");
    near(native_effect_heading(-1, -1), -135, "native negative quadrant");
    const float x = 100.0f / 512.0f;
    const float table_angle = static_cast<float>(std::atan(100.0L / 512) * 57.29577957855229L);
    near(native_effect_heading(x, 1), table_angle, "native ratio table quantization");
    check(native_effect_heading(x + 0.0009f, 1) == table_angle,
          "ratios below half-table-step retain index");
    check(native_effect_heading(x + 0.0010f, 1) > table_angle,
          "ratios above half-table-step round to next index");
    const float epsilon = std::bit_cast<float>(0x33d6bf95u);
    check(native_effect_heading(epsilon * 0.5f, 1) == 0, "near-zero X uses exact axis branch");
    bool rejected = false;
    try { (void)native_effect_heading(std::numeric_limits<float>::infinity(), 1); }
    catch (const std::invalid_argument&) { rejected = true; }
    check(rejected, "invalid heading input rejected");
}

void test_collision_mapping() {
    mech2::NativeCollisionDamageContext context;
    auto packets = mech2::native_collision_damage_packets(10, {0, -1, 0}, context);
    check(packets.size() == 1 && packets[0].zone == 1 && packets[0].attacker_id == -2,
          "downward normal selects head and environmental attacker");
    mech2::NativeCollisionOtherMover other{17, 100, {}};
    context.tonnage = 25;
    packets = mech2::native_collision_damage_packets(10, {0, -1, 0}, context, other);
    near(packets[0].damage, 80, "head collision scales by twice other/self tonnage");
    check(packets[0].attacker_id == 17, "mover attacker retained");
    context.tonnage = 300;
    packets = mech2::native_collision_damage_packets(10, {0, -1, 0}, context, other);
    near(packets[0].damage, 10, "head tonnage factor never reduces base damage");
    packets = mech2::native_collision_damage_packets(10, {0, 1, 0}, context, other);
    check(packets.size() == 2 && packets[0].zone == 7 && packets[1].zone == 8,
          "upward normal selects left then right leg");
    near(packets[0].damage, 5, "collision leg packets split damage");
    const std::array<mech2::math::Vec3, 8> normals{{
        {-1, 0, 0}, {1, 0, 0}, {0, 0, -1}, {0, 0, 1},
        {-1, 0, -1}, {1, 0, -1}, {-1, 0, 1}, {1, 0, 1}}};
    const std::array<std::uint16_t, 8> expected{5, 6, 4, 2, 5, 6, 5, 6};
    for (std::size_t i = 0; i < normals.size(); ++i) {
        packets = mech2::native_collision_damage_packets(10, normals[i], context);
        check(packets.size() == 1 && packets[0].zone == expected[i],
              "native arm/torso quadrant and inclusive 45/135 boundaries");
    }
    context.leg_heading_deg = 80;
    context.torso_twist_deg = 10;
    packets = mech2::native_collision_damage_packets(10, {-1, 0, 0}, context);
    check(packets[0].zone == 4, "collision mapping subtracts leg and torso heading");
    context.leg_heading_deg = 0; context.torso_twist_deg = 0;
    const float top = std::bit_cast<float>(0xbf5db22du);
    packets = mech2::native_collision_damage_packets(10, {-1, top, 0}, context);
    check(packets[0].zone == 5, "exact top-normal boundary stays horizontal");
    packets = mech2::native_collision_damage_packets(10,
        {-1, std::nextafter(top, -1.0f), 0}, context);
    check(packets[0].zone == 1, "next negative top-normal bit selects head");
    const float lower = std::bit_cast<float>(0x3f350481u);
    packets = mech2::native_collision_damage_packets(10, {-1, lower, 0}, context);
    check(packets[0].zone == 5, "exact leg-normal boundary stays horizontal");
    packets = mech2::native_collision_damage_packets(10,
        {-1, std::nextafter(lower, 1.0f), 0}, context);
    check(packets.size() == 2 && packets[0].zone == 7, "next upward-normal bit selects legs");
}

void test_collision_dispatch() {
    const float threshold = std::bit_cast<float>(0x40447085u);
    near(mech2::native_collision_damage_amount(threshold), 0, "collision speed threshold is strict");
    near(mech2::native_collision_damage_amount(10),
         (10 - threshold) * std::bit_cast<float>(0x3d4d4ddbu) * 3, "native collision damage coefficient");
    mech2::NativeCollisionDamageContext context;
    mech2::NativeCollisionOtherMover other{9, 50, {1, 0, 0}};
    auto result = mech2::native_mover_collision_effects({5, 0, 0}, other, {-1, 0, 0}, context);
    check(result.damage.size() == 1 && result.damage[0].attacker_id == 9,
          "mover collisions use relative speed and other ID");
    near(result.damage[0].damage, mech2::native_collision_damage_amount(4), "relative velocity damage");
    context.collision_damage_enabled = false;
    check(mech2::native_mover_collision_effects({100, 0, 0}, other, {-1, 0, 0}, context).damage.empty(),
          "configuration gate suppresses normal mover collision damage");
    mech2::NativeCollisionObstacle obstacle{0x200, 123, {10, 20, 30}};
    result = mech2::native_static_collision_effects({10, 0, 0}, {-1, 0, 0}, context, obstacle);
    check(result.damage.empty() && result.effects.size() == 1 &&
          result.effects[0].kind == mech2::NativePhysicsEffectKind::ObstacleDamage,
          "breakable obstacle damage survives disabled mech collision damage");
    context.remote_authority = true;
    obstacle.flags = 0xb0;
    result = mech2::native_static_collision_effects({}, {}, context, obstacle);
    check(result.damage.size() == 2 && result.damage[0].damage == 50 && result.damage[1].damage == 50,
          "network b0 obstacle forces both leg packets regardless of speed/config gate");
    check(result.effects.size() == 2 && result.effects[0].id == 0xd && result.effects[1].id == 123 &&
          result.effects[1].kind == mech2::NativePhysicsEffectKind::RemoveObstacle,
          "network b0 obstacle emits effect13 then object removal");
}

void test_landing_and_camera() {
    const float threshold = std::bit_cast<float>(0xc1813b10u);
    auto result = mech2::native_landing_effects(threshold, {100, 200, 300}, {10, 20, 30}, 50);
    check(result.sound.id == 0xe6 && result.sound.position.x == 90 &&
          result.sound.position.y == 130 && result.sound.position.z == 270,
          "landing sound threshold and camera-relative ground origin");
    check(result.camera.requested, "local landing requests camera impulse");
    near(result.camera.keys[0].translation.y, -25, "normalized landing impulse translation");
    near(result.camera.keys[0].pitch, 30, "vertical landing impulse pitch");
    near(result.camera.keys[1].translation.y, 12.5f, "camera second key counter impulse");
    check(result.camera.keys[0].duration_ticks == 36 && result.camera.keys[1].duration_ticks == 90 &&
          result.camera.keys[2].duration_ticks == 36, "native camera key durations truncate seconds*181");
    result = mech2::native_landing_effects(std::nextafter(threshold, -100.0f), {}, {}, 0);
    check(result.sound.id == 0xe5, "harder-than-threshold landing selects sounde5");
    result = mech2::native_landing_effects(-10, {}, {}, 0, false);
    check(result.sound.id == 0xe6 && !result.camera.requested, "NPC landing sound without local camera impulse");
    result = mech2::native_landing_effects(-10, {}, {}, 0, true, true);
    check(!result.camera.requested, "active camera impulse suppresses replacement");
    const auto diagonal = mech2::native_physics_camera_impulse({3, 4, 0});
    near(diagonal.keys[0].translation.x, -3.0f / 4.75f * 25, "camera uses native approximate normalization");
    near(diagonal.keys[0].pitch, 4.0f / 4.75f * 5, "nonvertical camera pitch rule");
}
} // namespace

int main() {
    try {
        test_native_math();
        test_collision_mapping();
        test_collision_dispatch();
        test_landing_and_camera();
        std::cout << "Native physics effects checks passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
