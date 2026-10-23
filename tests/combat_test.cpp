#include "mech2/ai.hpp"
#include "mech2/assets.hpp"
#include "mech2/collision.hpp"
#include "mech2/combat.hpp"
#include "mech2/native_effects.hpp"
#include "mech2/native_sound.hpp"
#include "mech2/sim.hpp"
#include "mech2/weapons.hpp"

#include <cassert>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <bit>
#include "mech2/native_metric.hpp"
#include "mech2/movement.hpp"
#include "mech2/vertical.hpp"
#include <iostream>
#include <vector>

namespace {

bool approx_eq(float a, float b, float eps = 1.0e-3f) {
    return std::fabs(a - b) <= eps;
}

void test_weapon_catalog_fidelity() {
    const auto& catalog = mech2::get_standard_weapon_catalog();
    assert(catalog.size() == 31);

    // 1. LRM 20 (id 0)
    const auto* lrm20 = mech2::find_weapon_by_id(0);
    assert(lrm20 != nullptr);
    assert(lrm20->visual_type == 3); // Missile
    assert(lrm20->volley_count == 20);
    assert(lrm20->is_guided);
    assert(!lrm20->requires_lock);
    assert(!lrm20->gravity_affected);

    // 2. Streak SRM 6 (id 7)
    const auto* ssrm6 = mech2::find_weapon_by_id(7);
    assert(ssrm6 != nullptr);
    assert(ssrm6->visual_type == 3); // Missile
    assert(ssrm6->volley_count == 6);
    assert(ssrm6->is_guided);
    assert(!ssrm6->requires_lock); // Native dispatcher permits an unguided launch.
    assert(ssrm6->gravity_affected); // +0x28 initial acceleration, overwritten by guidance.

    // 3. Medium Laser (id 23) & Large Pulse Laser (id 25)
    const auto* mlas = mech2::find_weapon_by_id(23);
    assert(mlas != nullptr);
    assert(mlas->visual_type == 1); // MediumLaser
    assert(mlas->volley_count == 1);
    assert(mlas->burst_interval_ticks == 60);
    assert(!mlas->is_guided);
    assert(!mlas->gravity_affected);

    const auto* lpulse = mech2::find_weapon_by_id(25);
    assert(lpulse != nullptr);
    assert(lpulse->visual_type == 0); // LargeLaser
    assert(lpulse->volley_count == 2);
    assert(lpulse->burst_interval_ticks == 60);

    // 4. Ultra AC/20 (id 19) & LB 10-X AC (id 14)
    const auto* uac20 = mech2::find_weapon_by_id(19);
    assert(uac20 != nullptr);
    assert(uac20->visual_type == 11); // Ballistic
    assert(uac20->volley_count == 1);
    assert(!uac20->gravity_affected);

    const auto* lbx10 = mech2::find_weapon_by_id(14);
    assert(lbx10 != nullptr);
    assert(lbx10->visual_type == 11); // Ballistic
    assert(lbx10->volley_count == 1);
    assert(!lbx10->gravity_affected);

    // 5. Gauss Rifle (id 11) & Clan ER PPC (id 21)
    const auto* gauss = mech2::find_weapon_by_id(11);
    assert(gauss != nullptr);
    assert(gauss->visual_type == 11); // Ballistic
    assert(!gauss->gravity_affected);

    const auto* erppc = mech2::find_weapon_by_id(21);
    assert(erppc != nullptr);
    assert(erppc->visual_type == 6); // Ppc
    assert(!erppc->gravity_affected);

    std::cout << "[PASS] Weapon catalog fidelity properties verified\n";
}

void test_salvo_spawning_and_cluster_spread() {
    mech2::NativeRandomSequence rng;

    // Single shot beam weapon (Medium Laser, id 23)
    const auto* mlas = mech2::find_weapon_by_id(23);
    assert(mlas != nullptr);
    mech2::WeaponHardpoint hp_las{23, 4, 0, 1}; // Arm, group 1
    mech2::TargetLockState no_target{};

    auto salvo_las = mech2::spawn_weapon_salvo(
        *mlas, hp_las, -1, {0.0f, 10.0f, 0.0f}, 0.0f, 0.0f, no_target, rng);
    assert(salvo_las.size() == 1);
    assert(salvo_las[0].visual_type == mech2::ProjectileVisualType::MediumLaser);
    assert(salvo_las[0].damage == mlas->damage);
    assert(approx_eq(salvo_las[0].velocity.z, mlas->velocity * 181.0f));
    assert(approx_eq(salvo_las[0].position.x, 0.0f));
    assert(approx_eq(salvo_las[0].position.y, 10.0f));
    const auto diagonal = mech2::spawn_weapon_salvo(*mlas,hp_las,-1,{},45,0,no_target,rng);
    // FLD/FMUL/FSTP retains fractional velocity; pseudocode's int pointer types
    // must not be interpreted as integer truncation (10041704..10041729).
    assert(approx_eq(diagonal[0].velocity.x,280.0f*0.8f*181.0f,0.01f));
    const auto pitched = mech2::spawn_weapon_salvo(*mlas,hp_las,-1,{},0,30,no_target,rng);
    assert(pitched[0].velocity.y < 0); // Native mode-0 positive pitch looks down.

    // Multi-missile volley with cluster spread (LRM 20, id 0)
    const auto* lrm20 = mech2::find_weapon_by_id(0);
    assert(lrm20 != nullptr);
    mech2::WeaponHardpoint hp_lrm{0, 3, 120, 2}; // RT, 120 ammo

    auto salvo_lrm = mech2::spawn_weapon_salvo(
        *lrm20, hp_lrm, -1, {0.0f, 10.0f, 0.0f}, 0.0f, 0.0f, no_target, rng);
    assert(salvo_lrm.size() == 20);

    bool has_spread_x = false;
    bool has_correlated_offset = false;
    for (const auto& proj : salvo_lrm) {
        assert(proj.visual_type == mech2::ProjectileVisualType::Missile);
        assert(proj.damage == lrm20->damage);
        // Correlated native displacement is bounded by 100 world units (1m)
        assert(std::fabs(proj.position.x) <= 100.0f);
        assert(std::fabs(proj.position.y - 10.0f) <= 100.0f);
        if (std::fabs(proj.position.x) > 0.01f) has_spread_x = true;
        if (approx_eq(proj.position.x, proj.position.y - 10.0f)) has_correlated_offset = true;
    }
    assert(has_spread_x);
    assert(has_correlated_offset);
    for (const auto& proj : salvo_lrm) assert(approx_eq(proj.position.x, proj.position.y - 10.0f));

    // LB 10-X AC (id 14) single shot ballistic slug in baseline catalog
    const auto* lbx10 = mech2::find_weapon_by_id(14);
    assert(lbx10 != nullptr);
    mech2::WeaponHardpoint hp_lbx{14, 5, 20, 1};
    auto salvo_lbx = mech2::spawn_weapon_salvo(
        *lbx10, hp_lbx, -1, {0.0f, 10.0f, 0.0f}, 0.0f, 0.0f, no_target, rng);
    assert(salvo_lbx.size() == 1);
    assert(approx_eq(salvo_lbx[0].damage, lbx10->damage));
    assert(salvo_lbx[0].visual_type == mech2::ProjectileVisualType::Ballistic);

    // Streak SRM requires lock (id 7)
    const auto* ssrm6 = mech2::find_weapon_by_id(7);
    assert(ssrm6 != nullptr);
    mech2::WeaponHardpoint hp_ssrm{7, 2, 60, 1};

    mech2::TargetLockState unlocked_target{};
    unlocked_target.category = mech2::TargetCategory::Mech;
    unlocked_target.target_id = 0;
    unlocked_target.locked = false;

    auto salvo_unlocked = mech2::spawn_weapon_salvo(
        *ssrm6, hp_ssrm, -1, {0.0f, 10.0f, 0.0f}, 0.0f, 0.0f, unlocked_target, rng);
    assert(salvo_unlocked.size() == 6);
    for (const auto& p : salvo_unlocked) {
        assert(!p.guided); // Not guided without full lock
    }

    mech2::TargetLockState locked_target = unlocked_target;
    locked_target.locked = true;

    auto salvo_locked = mech2::spawn_weapon_salvo(
        *ssrm6, hp_ssrm, -1, {0.0f, 10.0f, 0.0f}, 0.0f, 0.0f, locked_target, rng);
    assert(salvo_locked.size() == 6);
    for (const auto& p : salvo_locked) {
        assert(p.guided); // Guided when lock is confirmed
    }

    std::cout << "[PASS] Salvo spawning, cluster spread, damage splitting, and lock gating verified\n";
}

void test_missile_guidance_physics() {
    constexpr float tick = 1.0f / 181.0f;
    mech2::CombatProjectile ballistic;
    ballistic.position = {0, 1000, 0};
    ballistic.velocity = {0, 0, 18100};
    ballistic.ballistic_gravity = true;
    ballistic.life_remaining = 5;
    mech2::step_combat_projectile(ballistic, tick, 1);
    assert(approx_eq(ballistic.position.y, 1000.0f - 0.5f*0.0296f));
    assert(approx_eq(ballistic.velocity.y, -0.0296f*181.0f));
    assert(approx_eq(ballistic.position.z, 100));

    mech2::CombatProjectile missile;
    missile.position = {0, 1000, 0};
    missile.velocity = {0, 0, 18100};
    missile.guided = true;
    missile.life_remaining = 5;
    const mech2::math::Vec3 target{1000, 1000, 10000};
    mech2::step_combat_projectile(missile, tick, 1, target);
    // Steering is computed after integration, for the next tick.
    assert(approx_eq(missile.position.x, 0));
    assert(approx_eq(missile.velocity.x, 0));
    const float length = mech2::native_approximate_length({1000,0,9900});
    const float expected = 1000.0f / length * 181.0f * 181.0f;
    assert(approx_eq(missile.acceleration.x, expected));
    mech2::step_combat_projectile(missile, tick, 1, target);
    assert(missile.position.x > 0);
    assert(missile.velocity.x > 0);
    assert(!missile.terminal_homing);
    missile.position = {0,1000,0};
    missile.velocity = {};
    missile.acceleration = {};
    mech2::step_combat_projectile(missile, tick, 1, mech2::math::Vec3{99,1000,0});
    assert(missile.terminal_homing);
    std::cout << "[PASS] Native tick units, deferred approximate-normal guidance and 100-unit terminal flag verified\n";
}

void test_native_weapon_cycle() {
    const auto& lrm = *mech2::find_weapon_by_id(0);
    mech2::NativeWeaponCycle cycle;
    assert(mech2::arm_native_weapon_cycle(cycle, lrm));
    assert(!mech2::arm_native_weapon_cycle(cycle, lrm));
    assert(mech2::advance_native_weapon_cycle(cycle,lrm,10) == 0);
    assert(mech2::advance_native_weapon_cycle(cycle,lrm,1) == 1);
    assert(mech2::advance_native_weapon_cycle(cycle,lrm,22) == 2);
    assert(mech2::advance_native_weapon_cycle(cycle,lrm,17*11) == 17);
    assert(cycle.remaining_shots == 0);
    assert(cycle.phase == mech2::NativeWeaponCycle::Phase::Streaming);
    assert(mech2::advance_native_weapon_cycle(cycle,lrm,1) == 0);
    assert(cycle.phase == mech2::NativeWeaponCycle::Phase::Cooling);
    assert(mech2::advance_native_weapon_cycle(cycle,lrm,2533) == 0);
    assert(!mech2::arm_native_weapon_cycle(cycle,lrm));
    assert(mech2::advance_native_weapon_cycle(cycle,lrm,1) == 0);
    assert(mech2::arm_native_weapon_cycle(cycle,lrm));

    // Catalog +0x10 held fire: the final shot enters repeat (3) while a trigger is
    // held; after +0x44 the selected slot streams again, otherwise it is ready.
    const auto& laser = *mech2::find_weapon_by_id(23);
    assert(laser.held_fire_repeat && !lrm.held_fire_repeat);
    const mech2::NativeCycleTriggers held{true, false, true};
    mech2::NativeWeaponCycle beam;
    assert(mech2::arm_native_weapon_cycle(beam, laser));
    assert(mech2::advance_native_weapon_cycle(beam, laser, laser.burst_interval_ticks, held) == 1);
    assert(beam.phase == mech2::NativeWeaponCycle::Phase::Repeat && beam.remaining_shots == 1);
    const auto cooldown = static_cast<int>(std::lround(laser.recycle_time * 181.0f));
    assert(mech2::advance_native_weapon_cycle(beam, laser, cooldown - 1, {}) == 0);
    assert(mech2::advance_native_weapon_cycle(beam, laser, 1, {false, false, true}) == 0);
    assert(beam.phase == mech2::NativeWeaponCycle::Phase::Streaming); // Selected: re-fires.
    assert(mech2::advance_native_weapon_cycle(beam, laser, laser.burst_interval_ticks, {}) == 1);
    assert(beam.phase == mech2::NativeWeaponCycle::Phase::Streaming && beam.remaining_shots == 0);
    mech2::NativeWeaponCycle other;
    assert(mech2::arm_native_weapon_cycle(other, laser));
    mech2::advance_native_weapon_cycle(other, laser, laser.burst_interval_ticks, held);
    mech2::advance_native_weapon_cycle(other, laser, cooldown, {});
    assert(other.phase == mech2::NativeWeaponCycle::Phase::Ready); // Unselected, no group trigger.
    mech2::NativeWeaponCycle missile;
    assert(mech2::arm_native_weapon_cycle(missile, lrm));
    mech2::advance_native_weapon_cycle(missile, lrm, 20 * 11, held);
    assert(missile.phase == mech2::NativeWeaponCycle::Phase::Streaming); // No +0x10 repeat.

    // FUN_1003a1e0: integer steps truncate toward zero; a zero step still stamps the tick.
    {
        mech2::NativeIntInterpolator slow{0, 50010, 50000, 3620};
        assert(mech2::advance_native_interpolator(slow, 6) == 50000 && slow.last == 6);
        mech2::NativeIntInterpolator fast{0, 2000, 50000, 36};
        assert(mech2::advance_native_interpolator(fast, 6) == 42000);
        assert(mech2::advance_native_interpolator(fast, 1000) == 2000); // Overshoot snaps to target.
        mech2::NativeConvergence convergence;
        assert(mech2::update_native_convergence(convergence, 1500.0f, 0) == 50000);
        assert(convergence.hit.current == 2000 && convergence.range.target == 2000); // max(hit, 2000)
        // No hit: the 20 s range drifts to 2238, then +0xa0 steps (18 * -47762) / 36.
        assert(mech2::update_native_convergence(convergence, std::nullopt, 18) == 26119);
        const auto ahead = mech2::native_aim_direction(0.0f, 0.0f);
        const auto right = mech2::native_aim_direction(90.0f, 0.0f);
        const auto down = mech2::native_aim_direction(0.0f, 90.0f);
        assert(std::abs(ahead.z - 1.0f) < 1e-6f && std::abs(right.x - 1.0f) < 1e-6f && std::abs(down.y + 1.0f) < 1e-6f);
        // FUN_10042130/10042310: aim from the mount at the convergence point, two radii ahead.
        const auto& laser = *mech2::find_weapon_by_id(23);
        mech2::NativeRandomSequence random(7);
        const auto shot = mech2::spawn_native_projectile(laser, {23, 4, 0, 0, 0}, -1, {0, 0, 0}, {0, 0, 1000},
            10.0f, 5, {}, random);
        assert(std::abs(shot.position.z - 20.0f) < 1e-5f && std::abs(shot.velocity.z - laser.velocity * 181.0f) < 1e-3f);
        assert(std::abs(shot.life_remaining - static_cast<float>(laser.projectile_lifetime_ticks - 5) / 181.0f) < 1e-6f);
        assert(!mech2::find_weapon_by_id(20)->spawns_projectile); // Flamer: catalog +0x14 == 0.
    }

    // FUN_10043430 effect remaps, pool suppression and the chance-limited sound draw.
    {
        mech2::NativeEffectPool pool;
        for(std::size_t i=0;i<pool.slots.size();++i) {
            pool.slots[i].type=static_cast<int>(i/8);
            pool.slots[i].model_object_id=static_cast<int>(i+1);
            pool.slots[i].model_available=true;
        }
        const auto clear=[&] {
            pool.active.clear(); pool.debris={}; pool.camera={};
            pool.camera.enabled=true;pool.camera.focus={100000,0,0};
            for(auto& slot:pool.slots)slot.active=false;
        };
        clear();
        mech2::NativeRandomSequence a(1234), b(1234);
        const mech2::math::Vec3 at{0,0,0}, back{-100,0,0};
        auto spawned = mech2::native_spawn_effect(pool, 0x0 | mech2::kNativeHitImpact, at, back, -1, 6, a);
        assert(spawned.size()==1 && spawned[0].type==9 && spawned[0].spawned);
        assert(pool.active.size()==1 && pool.active[0].remaining_ticks==162+6);
        const bool heard = static_cast<std::int32_t>(b.next(100)) < 10; // Row 9: 10 percent.
        assert((spawned[0].sound==239)==heard && a.next(1000)==b.next(1000));
        clear();
        // A missile on a GT: type 0x13 with flash and sound, followed by four type11 debris models.
        spawned = mech2::native_spawn_effect(pool, 0x3 | mech2::kNativeHitTarget, at, back, -1, 0, a);
        assert(spawned.size()==5 && spawned[0].type==0x13 && spawned[0].flash==1 && spawned[0].sound==210);
        assert(spawned[1].type==0x0b && spawned[1].decal_size==4 && spawned[1].spawned);
        // Player front hit by a laser-class visual 1 uses type 0x0f; kind-5 mech hits sit at `back`.
        spawned = mech2::native_spawn_effect(pool, 0x1 | mech2::kNativeHitPlayerFront | mech2::kNativeHitPlayer, at, back, 2, 0, a);
        assert(spawned[0].type==0x0f && !spawned[0].sound_positional);
        clear();
        spawned = mech2::native_spawn_effect(pool, 0x5 | mech2::kNativeHitMech, at, back, 2, 0, a);
        assert(spawned[0].type==8 && pool.active[0].position.x==-100.0f);
        // Three nearby effects are allowed; a fourth suppresses spawn and sound.
        clear();
        for (int i=0;i<3;++i) assert(mech2::native_spawn_effect(pool, 0x0 | mech2::kNativeHitMech, at, back, 0, 0, a)[0].spawned);
        assert(mech2::native_spawn_effect(pool, 0x0 | mech2::kNativeHitMech, at, back, 0, 0, a).empty());
        assert(mech2::native_spawn_effect(pool, 0x0 | mech2::kNativeHitMech, {600,0,0}, back, 0, 0, a)[0].spawned);
        mech2::advance_native_effects(pool, 270, a);
        assert(pool.active.size()==4);
        mech2::advance_native_effects(pool, 1, a);
        assert(pool.active.empty());
    }

    // Preserve FUN_10041510's empty-bin handoff: it consumes aggregate ammo
    // without deducting from the newly selected bin during that same shot.
    mech2::NativeDamageState ammo;
    ammo.weapons.push_back({1,4,2,6,true,0});
    ammo.ammo.push_back({10001,0,0,3});
    ammo.ammo.push_back({10002,0,1,3});
    assert(mech2::native_consume_weapon_round(ammo,0));
    assert(ammo.weapons[0].ammo_rounds==1 && ammo.weapons[0].current_ammo_index==1);
    assert(ammo.ammo[1].rounds==1);
    assert(mech2::native_consume_weapon_round(ammo,0));
    assert(ammo.weapons[0].ammo_rounds==0 && ammo.ammo[1].rounds==0);
    assert(!ammo.weapons[0].enabled); // The emptying round writes record +0x08 = -1.
    assert(!mech2::native_consume_weapon_round(ammo,0));
}

void test_terrain_line_of_sight() {
    // Construct synthetic terrain with a hill
    mech2::Scene scene;
    mech2::SceneObject obj;
    obj.type = 5;
    mech2::Mesh mesh;
    mesh.vertices = {
        mech2::Vertex{-100, 50,  50},
        mech2::Vertex{ 100, 50,  50},
        mech2::Vertex{ 100, 50, 150},
        mech2::Vertex{-100, 50, 150}
    };
    mech2::Face face;
    face.indices = {0, 1, 2, 3};
    mesh.faces.push_back(face);
    obj.meshes.push_back(mesh);
    scene.objects.push_back(obj);

    mech2::TerrainCollider collider;
    collider.build_from_scene(scene);

    // 1. Ray high above terrain (eye Y = 200m, target Y = 200m) has clear LOS
    const mech2::math::Vec3 high_from{0.0f, 200.0f, 0.0f};
    const mech2::math::Vec3 high_to{0.0f, 200.0f, 200.0f};
    assert(mech2::check_line_of_sight(high_from, high_to, collider));

    // 2. Empty collider always has clear LOS
    mech2::TerrainCollider empty_collider;
    assert(mech2::check_line_of_sight(high_from, high_to, empty_collider));

    std::cout << "[PASS] Terrain line-of-sight raycasts verified\n";
}

void test_targeting_system() {
    mech2::TargetingSystem targeting;

    // Create 3 synthetic NPC units
    std::vector<mech2::NpcMechUnit> units(3);
    // Unit 0: Enemy at (0, 0, 300)
    units[0].unit_id = 1;
    units[0].position = {0.0f, 0.0f, 300.0f};
    units[0].spawn_record.group_id = 1;
    units[0].loadout.internal_structure.fill(20);
    units[0].health.init_from_loadout(units[0].loadout);

    // Unit 1: Friendly at (50, 0, 100)
    units[1].unit_id = 2;
    units[1].position = {50.0f, 0.0f, 100.0f};
    units[1].spawn_record.group_id = 0; // Friendly
    units[1].loadout.internal_structure.fill(20);
    units[1].health.init_from_loadout(units[1].loadout);

    // Unit 2: Distant enemy at (0, 0, 1200)
    units[2].unit_id = 3;
    units[2].position = {0.0f, 0.0f, 1200.0f};
    units[2].spawn_record.group_id = 2;
    units[2].loadout.internal_structure.fill(20);
    units[2].health.init_from_loadout(units[2].loadout);

    const mech2::math::Vec3 player_pos{0.0f, 0.0f, 0.0f};
    const float player_heading = 0.0f; // Facing +Z

    // 1. Target Nearest Enemy: should pick Unit 0 (dist 300 < 1200)
    targeting.target_nearest_enemy(player_pos, player_heading, units, nullptr);
    assert(targeting.has_target());
    assert(targeting.current_target().category == mech2::TargetCategory::Mech);
    assert(targeting.current_target().target_id == 0);
    assert(approx_eq(targeting.current_target().distance, 300.0f));

    // 2. Target Friendly: should pick Unit 1 (group 0)
    targeting.target_friendly(player_pos, player_heading, units, nullptr);
    assert(targeting.has_target());
    assert(targeting.current_target().target_id == 1);

    // 3. Cycle Target (+1): cycles to next mech
    targeting.cycle_target(+1, player_pos, player_heading, units, {}, {}, nullptr);
    assert(targeting.current_target().target_id == 2);

    // 4. Target at Reticle: aiming directly at Unit 0 (dir = {0, 0, 1})
    targeting.target_at_reticle(player_pos, {0.0f, 0.0f, 1.0f}, units, {}, nullptr);
    assert(targeting.current_target().target_id == 0);

    // 5. Native lock (FUN_10041db0) for a selected Streak SRM 6: 362 ticks in the box.
    const auto& streak = mech2::get_standard_weapon_catalog()[7];
    assert(!targeting.has_lock());
    targeting.update(0.0f, player_pos, 0.0f, {0.0f, 0.0f, 1.0f}, units, {}, {}, nullptr);
    targeting.advance_lock(&streak, 0.0f, 0.0f, 0.0f, 181, player_pos);
    assert(targeting.lock_state().in_cone && targeting.lock_state().acquiring);
    targeting.advance_lock(&streak, 0.0f, 0.0f, 0.0f, 181, player_pos);
    assert(!targeting.has_lock());
    targeting.advance_lock(&streak, 0.0f, 0.0f, 0.0f, 181, player_pos);
    assert(!targeting.has_lock()); // Countdown reaches zero; lock appears next update.
    targeting.advance_lock(&streak, 0.0f, 0.0f, 0.0f, 181, player_pos);
    assert(targeting.has_lock() && targeting.current_target().locked);

    // Torso azimuth away from the target drops lock at once.
    targeting.advance_lock(&streak, 0.0f, 90.0f, 0.0f, 1, player_pos);
    assert(!targeting.has_lock() && !targeting.lock_state().in_cone);

    // Unguided selected weapons never lock.
    targeting.advance_lock(&mech2::get_standard_weapon_catalog()[23], 0.0f, 0.0f, 0.0f, 1, player_pos);
    assert(!targeting.has_lock() && !targeting.lock_state().acquiring);
    targeting.clear_target();

    // 6. Native lock has no optical LOS term, so terrain does not block it.
    targeting.target_nearest_enemy(player_pos, player_heading, units, nullptr);
    assert(targeting.has_target());

    mech2::Scene block_scene;
    mech2::SceneObject block_obj;
    block_obj.type = 5;
    mech2::Mesh block_mesh;
    block_mesh.vertices = {
        mech2::Vertex{-100,  0, 100},
        mech2::Vertex{ 100,  0, 100},
        mech2::Vertex{ 100, 50, 150},
        mech2::Vertex{-100, 50, 150}
    };
    mech2::Face block_face;
    block_face.indices = {0, 1, 2, 3};
    block_mesh.faces.push_back(block_face);
    block_obj.meshes.push_back(block_mesh);
    block_scene.objects.push_back(block_obj);
    mech2::TerrainCollider blocking_terrain;
    blocking_terrain.build_from_scene(block_scene);

    targeting.update(0.0f, player_pos, 0.0f, {0.0f, 0.0f, 1.0f}, units, {}, {}, &blocking_terrain);
    assert(!targeting.current_target().has_los);
    for (int i = 0; i < 4; ++i) targeting.advance_lock(&streak, 0.0f, 0.0f, 0.0f, 181, player_pos);
    assert(targeting.has_lock());

    targeting.clear_target();

    std::cout << "[PASS] Prototype target selection and native FUN_10041db0 lock integration verified\n";
}

void test_native_lock_state_machine() {
    mech2::NativeLockInput in;
    in.weapon_selected = in.target_lockable = in.weapon_guided = true;
    in.min_range_world = 7500;
    in.max_range_world = 100100;
    in.distance_squared = 30000.0f * 30000.0f;
    in.elapsed_ticks = 10;
    mech2::NativeLockState st;

    mech2::advance_native_lock(st, in);
    assert(st.in_cone && st.acquiring && !st.locked && st.countdown_ticks == 362);
    for (int i = 0; i < 36; ++i) mech2::advance_native_lock(st, in);
    assert(st.countdown_ticks == 2 && !st.locked);
    mech2::advance_native_lock(st, in);
    assert(st.countdown_ticks == -8 && !st.locked);
    mech2::advance_native_lock(st, in);
    assert(st.locked && st.countdown_ticks == 0);

    // Leaving the box clears lock immediately; acquisition decays by elapsed ticks.
    auto away = in;
    away.target_bearing_deg = 20.0f;
    mech2::advance_native_lock(st, away);
    assert(!st.locked && !st.in_cone && st.acquiring && st.countdown_ticks == 10);
    mech2::advance_native_lock(st, in);
    assert(!st.locked && st.countdown_ticks == 0);
    mech2::advance_native_lock(st, in);
    assert(st.locked);
    for (int i = 0; i < 36; ++i) mech2::advance_native_lock(st, away);
    assert(st.acquiring && st.countdown_ticks == 360);
    mech2::advance_native_lock(st, away);
    assert(!st.acquiring && st.countdown_ticks == 370);
    mech2::advance_native_lock(st, in);
    assert(st.acquiring && st.countdown_ticks == 362);

    // Range gate is min^2 < d^2 <= max^2.
    mech2::NativeLockState range;
    auto edge = in;
    edge.distance_squared = 7500.0f * 7500.0f;
    mech2::advance_native_lock(range, edge);
    assert(!range.in_cone && !range.acquiring);
    edge.max_range_world = 8192; // Exact float square; native also stores d^2 as float.
    edge.distance_squared = 8192.0f * 8192.0f;
    mech2::advance_native_lock(range, edge);
    assert(range.in_cone);
    edge.distance_squared = 8193.0f * 8193.0f;
    mech2::advance_native_lock(range, edge);
    assert(!range.in_cone);

    // Heading is normalized to [0,360); each subtraction wraps once.
    mech2::NativeLockState wrap;
    auto turned = in;
    turned.heading_deg = 350.0f;
    turned.target_bearing_deg = -5.0f;
    turned.torso_azimuth_deg = 10.0f;
    mech2::advance_native_lock(wrap, turned);
    assert(wrap.in_cone);
    turned.torso_azimuth_deg = -12.0f; // 5 - (-12) = 17: outside.
    mech2::advance_native_lock(wrap, turned);
    assert(!wrap.in_cone);

    // Positive torso elevation pitches down; it cancels a target above.
    mech2::NativeLockState pitch;
    auto above = in;
    above.target_elevation_deg = 10.0f;
    above.torso_elevation_deg = -10.0f;
    mech2::advance_native_lock(pitch, above);
    assert(pitch.in_cone);
    above.torso_elevation_deg = 10.0f;
    mech2::advance_native_lock(pitch, above);
    assert(!pitch.in_cone);

    // The 16-degree box is strict.
    mech2::NativeLockState box;
    auto boundary = in;
    boundary.target_bearing_deg = 16.0f;
    mech2::advance_native_lock(box, boundary);
    assert(!box.in_cone);

    // Failed preconditions clear 0x8000/0x40 but leave the countdown untouched.
    auto unguided = in;
    unguided.weapon_guided = false;
    mech2::advance_native_lock(st, unguided);
    assert(!st.in_cone && !st.acquiring && !st.locked && st.countdown_ticks == 362);

    std::cout << "[PASS] Native FUN_10041db0 lock countdown, decay, range and box gates verified\n";
}

void test_limb_loss_combat_consequences() {
    mech2::MechLoadout loadout;
    loadout.armor.fill(20);
    loadout.internal_structure = {5, 20, 15, 15, 10, 10, 15, 15};

    mech2::MechHealthState health(loadout);

    // Weapons across locations: 0=HD, 1=CT, 2=LT, 3=RT, 4=LA, 5=RA, 6=LL, 7=RL
    mech2::WeaponHardpoint hp_hd{0, 0, 0, 1};
    mech2::WeaponHardpoint hp_ct{0, 1, 0, 1};
    mech2::WeaponHardpoint hp_lt{0, 2, 0, 1};
    mech2::WeaponHardpoint hp_rt{0, 3, 0, 1};
    mech2::WeaponHardpoint hp_la{0, 4, 0, 1};
    mech2::WeaponHardpoint hp_ra{0, 5, 0, 1};
    mech2::WeaponHardpoint hp_ll{0, 6, 0, 1};
    mech2::WeaponHardpoint hp_rl{0, 7, 0, 1};

    // Initially all functional
    assert(mech2::is_weapon_hardpoint_functional(hp_hd, health));
    assert(mech2::is_weapon_hardpoint_functional(hp_ct, health));
    assert(mech2::is_weapon_hardpoint_functional(hp_lt, health));
    assert(mech2::is_weapon_hardpoint_functional(hp_rt, health));
    assert(mech2::is_weapon_hardpoint_functional(hp_la, health));
    assert(mech2::is_weapon_hardpoint_functional(hp_ra, health));
    assert(mech2::is_weapon_hardpoint_functional(hp_ll, health));
    assert(mech2::is_weapon_hardpoint_functional(hp_rl, health));
    assert(approx_eq(mech2::compute_leg_speed_multiplier(health), 1.0f));

    // Destroy Right Arm
    health.apply_damage(mech2::ArmorZone::RightArm, 100.0f);
    assert(health.is_zone_destroyed(mech2::StructureZone::RightArm));
    assert(!mech2::is_weapon_hardpoint_functional(hp_ra, health));
    assert(mech2::is_weapon_hardpoint_functional(hp_rt, health)); // RT still intact

    // Destroy Left Torso -> cascades to disabling both LT and LA!
    health.apply_damage(mech2::ArmorZone::LeftTorso, 100.0f);
    assert(health.is_zone_destroyed(mech2::StructureZone::LeftTorso));
    assert(!mech2::is_weapon_hardpoint_functional(hp_lt, health));
    assert(!mech2::is_weapon_hardpoint_functional(hp_la, health)); // Cascaded!

    // Destroy Left Leg -> native movement field becomes zero
    health.apply_damage(mech2::ArmorZone::LeftLeg, 100.0f);
    assert(health.is_zone_destroyed(mech2::StructureZone::LeftLeg));
    assert(approx_eq(mech2::compute_leg_speed_multiplier(health), 0.0f));

    // Destroy Right Leg -> mobility drops to 0.0% (immobilized)
    health.apply_damage(mech2::ArmorZone::RightLeg, 100.0f);
    assert(health.is_zone_destroyed(mech2::StructureZone::RightLeg));
    assert(approx_eq(mech2::compute_leg_speed_multiplier(health), 0.0f));

    std::cout << "[PASS] Limb loss cascading and mobility degradation verified\n";
}

void test_reticle_pitch_dispatch() {
    mech2::Simulation sim;
    mech2::MechLoadout loadout;
    loadout.internal_structure.fill(20);
    sim.init_mech(loadout,{});
    auto& units=sim.ai_manager().units();
    units.resize(2);
    for (auto& unit:units) unit.health.init_from_loadout(loadout);
    units[0].position={0,50,86.60254f};
    units[1].position={0,-50,86.60254f};
    sim.mutable_state().torso_pitch_deg=30;
    sim.dispatch_command(mech2::CommandId::TargetAtReticle);
    assert(sim.targeting_system().current_target().target_id==1);
    sim.mutable_state().torso_pitch_deg=-30;
    sim.dispatch_command(mech2::CommandId::TargetAtReticle);
    assert(sim.targeting_system().current_target().target_id==0);
}

void test_simulation_combat_integration() {
    mech2::Simulation sim;
    mech2::MechLoadout loadout;
    loadout.tonnage=75; loadout.walk_mp=5; loadout.armor.fill(30);
    loadout.internal_structure.fill(20);
    loadout.weapons.push_back({0,2,60,3});
    loadout.weapons.push_back({23,5,0,1});
    mech2::MechPhysics physics; physics.ground_clearance=1000;
    sim.init_mech(loadout,physics);
    mech2::PlanetEnvironment planet; planet.gravity=1;
    sim.init_environment(planet,{});
    sim.fire_weapons(3);
    assert(sim.combat_projectiles().empty()); // First shot waits eleven native ticks.
    mech2::AnalogControlState controls;
    sim.step(10.01f/181.0f, controls);
    assert(sim.combat_projectiles().empty());
    sim.step(1.01f/181.0f, controls);
    assert(sim.combat_projectiles().size()==1);
    assert(sim.damage_state().weapons[0].ammo_rounds == 60*20-1);
    assert(sim.state().current_heat > .59f);
    sim.step(22.01f/181.0f,controls);
    assert(sim.combat_projectiles().size()==3);
    assert(sim.damage_state().weapons[0].ammo_rounds == 60*20-3);
    assert(sim.state().current_heat > 1.79f);
    // Damage disables an armed component before the next streamed round.
    sim.player_health().apply_damage(mech2::ArmorZone::LeftTorso, 200);
    const auto rounds=sim.damage_state().weapons[0].ammo_rounds;
    sim.step(22.01f/181.0f,controls);
    assert(sim.damage_state().weapons[0].ammo_rounds==rounds);
    // A laser is scheduled by its 60-tick interval, not an invented beam timer.
    sim.fire_weapons(1);
    const auto before=sim.combat_projectiles().size();
    sim.step(59.01f/181.0f,controls);
    assert(sim.combat_projectiles().size()==before);
    sim.step(1.01f/181.0f,controls);
    assert(sim.combat_projectiles().size()==before+1);
    std::cout << "[PASS] Streamed player rounds, per-projectile ammo and heat, component gating verified\n";

    // Native final-ammo behavior emits the last projectile but skips its heat.
    mech2::Simulation last;
    mech2::MechLoadout last_loadout;
    last_loadout.tonnage=20; last_loadout.walk_mp=5;
    last_loadout.weapons.push_back({6,1,1,1}); // One SRM2 trigger = two rounds.
    last.init_mech(last_loadout,physics);
    last.init_environment(planet,{});
    last.fire_weapons(1);
    last.step(45.01f/181.0f,controls);
    assert(last.damage_state().weapons[0].ammo_rounds==1);
    const auto heat=last.state().current_heat;
    last.step(45.01f/181.0f,controls);
    assert(last.damage_state().weapons[0].ammo_rounds==0);
    assert(last.combat_projectiles().size()==2);
    assert(last.state().current_heat<=heat);
    // FUN_10041510 marks the emptied record destroyed; the HUD row and cycling treat it so.
    assert(!last.damage_state().weapons[0].enabled);

    // A held native trigger: the emptying round clears latch bit 0 of +0x10c, so the
    // still-held trigger presses again on the next update and finds the record destroyed.
    mech2::Simulation held;
    held.init_mech(last_loadout,physics);
    held.init_environment(planet,{});
    mech2::AnalogControlState cycle; cycle.weapon_cycle=true; // Selection starts at slot 0 (empty).
    held.step(1.01f/181.0f,cycle);
    mech2::AnalogControlState fire; fire.fire_primary=true;
    held.step(1.01f/181.0f,fire);
    assert(held.player_weapon_state().latched);
    for(int i=0;i<400 && held.damage_state().weapons[0].ammo_rounds>0;++i) held.step(1.01f/181.0f,fire);
    assert(held.damage_state().weapons[0].ammo_rounds==0 && !held.damage_state().weapons[0].enabled);
    assert(!held.player_weapon_state().latched);
    held.step(1.01f/181.0f,fire);
    assert(held.player_weapon_state().latched); // Pressed again; the selection is no longer ready.
    std::cout << "[PASS] Emptied record is destroyed (+0x08 = -1) and the trigger latch clears\n";

    // 0x100412ae / 0x10041362: the catalog +0x24 sample plays for the volley's first round
    // only. A held large pulse laser (two rounds 60 ticks apart, 45-tick cooldown) heats by
    // two rounds per cycle but sounds once per cycle, as the original's trigger-held probe
    // logs (one PULSEBIG per 0.92 s while the heat climbs 3.5 per round).
    mech2::Simulation pulse;
    mech2::MechLoadout pulse_loadout;
    pulse_loadout.tonnage=60; pulse_loadout.walk_mp=5; pulse_loadout.heat_sinks=0;
    pulse_loadout.weapons.push_back({25,4,0,1}); // Large pulse laser, no ammo bins.
    pulse.init_mech(pulse_loadout,physics);
    pulse.init_environment(planet,{});
    mech2::NativeSoundRuntime pulse_runtime; // Requests are recorded only with a runtime attached.
    pulse.attach_sound(&pulse_runtime);
    pulse.step(1.01f/181.0f,cycle);
    int volley_sounds=0, pulse_rounds=0;
    float last_heat=pulse.state().current_heat;
    for(int i=0;i<60;++i) { // 60 steps of 9 ticks: three full cycles.
        pulse.step(9.0f/181.0f,fire);
        for(const auto& r:pulse.sound_requests()) if(r.sound==277) ++volley_sounds;
        if(pulse.state().current_heat>last_heat+3.0f) ++pulse_rounds;
        last_heat=pulse.state().current_heat;
    }
    assert(pulse_rounds>=5 && pulse_rounds<=7);
    assert(volley_sounds*2==pulse_rounds || volley_sounds*2==pulse_rounds+1);
    std::cout << "[PASS] One shot sample per volley (" << pulse_rounds << " rounds, " << volley_sounds << " PULSEBIG starts)\n";
}

void test_original_weapon_table(const std::filesystem::path& dll) {
    if (!std::filesystem::exists(dll)) return;
    std::ifstream file(dll,std::ios::binary);
    file.seekg(0x81db8);
    std::vector<std::uint8_t> table(31*88);
    file.read(reinterpret_cast<char*>(table.data()),static_cast<std::streamsize>(table.size()));
    assert(file.gcount()==static_cast<std::streamsize>(table.size()));
    const auto word=[&](std::size_t offset) {
        std::uint32_t value=0;
        for (unsigned i=0;i<4;++i) value|=static_cast<std::uint32_t>(table[offset+i])<<(8*i);
        return value;
    };
    const auto& catalog=mech2::get_standard_weapon_catalog();
    for (std::size_t i=0;i<catalog.size();++i) {
        const auto& w=catalog[i]; const auto o=i*88;
        assert(w.projectile_kind==static_cast<std::int32_t>(word(o)));
        assert(w.visual_type==static_cast<std::int32_t>(word(o+4)));
        assert(w.is_guided==(word(o+0x18)!=0));
        assert(w.volley_count==static_cast<std::int32_t>(word(o+0x1c)));
        assert(w.gravity_affected==(word(o+0x28)!=0));
        assert(w.held_fire_repeat==(word(o+0x10)!=0));
        assert(w.velocity==static_cast<float>(word(o+0x2c)));
        assert(w.damage==std::bit_cast<float>(word(o+0x30)));
        assert(w.heat==std::bit_cast<float>(word(o+0x34)));
        assert(w.victim_heat==std::bit_cast<float>(word(o+0x38)));
        assert(w.spawns_projectile==(word(o+0x14)!=0));
        assert(w.min_range==static_cast<int>(word(o+0x3c))/100);
        assert(w.long_range==static_cast<int>(word(o+0x40))/100);
        assert(w.min_range_world==static_cast<std::int32_t>(word(o+0x3c)));
        assert(w.max_range_world==static_cast<std::int32_t>(word(o+0x40)));
        assert(w.recycle_time==static_cast<float>(word(o+0x44))/181.0f);
        assert(w.burst_interval_ticks==static_cast<int>(word(o+0x48)));
        assert(w.projectile_lifetime_ticks==static_cast<int>(word(o+0x4c)));
        // +0x20 rounds per ton (-1 for energy weapons and Narc; the port keeps 0) and +0x24 shot sound.
        assert(w.ammo_per_ton==std::max(0,static_cast<int>(word(o+0x20))));
        assert(w.fire_sound==static_cast<std::int32_t>(word(o+0x24)));
    }
    std::cout << "[PASS] All 31 catalog flight, gravity, damage, heat and scheduling fields compared to supplied DLL bytes\n";
    // DAT_1018e258 (file offset 0x81658): FUN_1003f830's per-catalog rating value. A MEK with no
    // tonnage, no slots and one weapon rates exactly that entry.
    file.clear();
    file.seekg(0x81658);
    std::vector<std::uint8_t> values(31*2);
    file.read(reinterpret_cast<char*>(values.data()),static_cast<std::streamsize>(values.size()));
    assert(file.gcount()==static_cast<std::streamsize>(values.size()));
    for (std::size_t id=0;id<31;++id) {
        std::vector<std::uint8_t> mek(352,0);
        mek[16]=1;
        const std::int32_t item=id==0?1:static_cast<std::int32_t>(id*100+1);
        for (unsigned k=0;k<4;++k) { mek[344+k]=static_cast<std::uint8_t>(static_cast<std::uint32_t>(item)>>(8*k)); mek[348+k]=0xff; }
        const auto expected=static_cast<std::int16_t>(values[id*2]|values[id*2+1]<<8);
        assert(mech2::native_mek_rating(mek)==expected);
    }
    std::cout << "[PASS] DAT_1018e258 weapon rating values compared to supplied DLL bytes\n";
    // DAT_1018f460 effect rows (file offset = VA - 0x1010cc00).
    file.clear();
    file.seekg(0x1018f460 - 0x1010cc00);
    std::vector<std::uint8_t> rows(32*28);
    file.read(reinterpret_cast<char*>(rows.data()),static_cast<std::streamsize>(rows.size()));
    assert(file.gcount()==static_cast<std::streamsize>(rows.size()));
    const auto field=[&](std::size_t row,std::size_t column) {
        std::uint32_t value=0;
        for (unsigned i=0;i<4;++i) value|=static_cast<std::uint32_t>(rows[row*28+column*4+i])<<(8*i);
        return static_cast<std::int32_t>(value);
    };
    for (std::size_t t=0;t<32;++t) {
        const auto& e=mech2::native_effect_types()[t];
        assert(e.lifetime_ticks==field(t,0) && e.flash==field(t,1) && e.sound==field(t,2));
        assert(e.sound_chance==field(t,3) && e.camera_flash==(field(t,4)!=0));
        assert(e.pooled==(field(t,5)!=0) && e.extra==field(t,6));
    }
    std::cout << "[PASS] 32 FUN_10043430 effect rows compared to supplied DLL bytes\n";
}

} // namespace

int main(int argc, char** argv) {
    test_weapon_catalog_fidelity();
    test_salvo_spawning_and_cluster_spread();
    test_missile_guidance_physics();
    test_native_weapon_cycle();
    test_terrain_line_of_sight();
    test_targeting_system();
    test_native_lock_state_machine();
    test_limb_loss_combat_consequences();
    test_simulation_combat_integration();
    test_reticle_pitch_dispatch();

    std::filesystem::path prj_path = (argc >= 2) ? std::filesystem::path(argv[1]) : std::filesystem::path("extracted/MW2.PRJ");
    test_original_weapon_table(prj_path.parent_path()/"MW2.DLL");
    if (std::filesystem::exists(prj_path)) {
        const auto archive = mech2::PrjArchive::load(prj_path);
        // Verify real loadout decoding and combat properties
        const mech2::Entry* entry = nullptr;
        for (const auto& e : archive.entries()) {
            if (e.name == "TBR00STD.MEK" || e.filename == "TBR00STD.MEK") {
                entry = &e;
                break;
            }
        }
        if (entry) {
            const auto loadout = mech2::decode_mek(archive.data(*entry));
            assert(loadout.tonnage == 75);
            assert(!loadout.weapons.empty());
        }
    }

    std::cout << "Combat reconstruction regression tests passed (see documented fidelity limits).\n";
    return 0;
}
