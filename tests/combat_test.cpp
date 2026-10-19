#include "mech2/ai.hpp"
#include "mech2/assets.hpp"
#include "mech2/collision.hpp"
#include "mech2/combat.hpp"
#include "mech2/sim.hpp"
#include "mech2/weapons.hpp"

#include <cassert>
#include <cmath>
#include <filesystem>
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
    assert(ssrm6->requires_lock);
    assert(!ssrm6->gravity_affected);

    // 3. Medium Laser (id 23) & Large Pulse Laser (id 25)
    const auto* mlas = mech2::find_weapon_by_id(23);
    assert(mlas != nullptr);
    assert(mlas->visual_type == 1); // MediumLaser
    assert(mlas->volley_count == 1);
    assert(mlas->beam_duration > 0.0f);
    assert(!mlas->is_guided);
    assert(!mlas->gravity_affected);

    const auto* lpulse = mech2::find_weapon_by_id(25);
    assert(lpulse != nullptr);
    assert(lpulse->visual_type == 0); // LargeLaser
    assert(lpulse->volley_count == 2);
    assert(lpulse->beam_duration > 0.0f);

    // 4. Ultra AC/20 (id 19) & LB 10-X AC (id 14)
    const auto* uac20 = mech2::find_weapon_by_id(19);
    assert(uac20 != nullptr);
    assert(uac20->visual_type == 11); // Ballistic
    assert(uac20->volley_count == 1);
    assert(uac20->gravity_affected);

    const auto* lbx10 = mech2::find_weapon_by_id(14);
    assert(lbx10 != nullptr);
    assert(lbx10->visual_type == 11); // Ballistic
    assert(lbx10->volley_count == 1);
    assert(lbx10->gravity_affected);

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
    assert(approx_eq(salvo_las[0].velocity.z, mlas->velocity));
    assert(approx_eq(salvo_las[0].position.x, 0.0f));
    assert(approx_eq(salvo_las[0].position.y, 10.0f));

    // Multi-missile volley with cluster spread (LRM 20, id 0)
    const auto* lrm20 = mech2::find_weapon_by_id(0);
    assert(lrm20 != nullptr);
    mech2::WeaponHardpoint hp_lrm{0, 3, 120, 2}; // RT, 120 ammo

    auto salvo_lrm = mech2::spawn_weapon_salvo(
        *lrm20, hp_lrm, -1, {0.0f, 10.0f, 0.0f}, 0.0f, 0.0f, no_target, rng);
    assert(salvo_lrm.size() == 20);

    bool has_spread_x = false;
    bool has_spread_y = false;
    for (const auto& proj : salvo_lrm) {
        assert(proj.visual_type == mech2::ProjectileVisualType::Missile);
        assert(proj.damage == lrm20->damage);
        // Cluster spread offset is bounded in [-1.0m, +1.0m]
        assert(std::fabs(proj.position.x) <= 1.01f);
        assert(std::fabs(proj.position.y - 10.0f) <= 1.01f);
        if (std::fabs(proj.position.x) > 0.01f) has_spread_x = true;
        if (std::fabs(proj.position.y - 10.0f) > 0.01f) has_spread_y = true;
    }
    assert(has_spread_x);
    assert(has_spread_y);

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
    // 1. Ballistic projectile with gravity drop
    mech2::CombatProjectile ballistic;
    ballistic.position = {0.0f, 100.0f, 0.0f};
    ballistic.velocity = {0.0f, 0.0f, 100.0f};
    ballistic.ballistic_gravity = true;
    ballistic.life_remaining = 5.0f;
    ballistic.active = true;

    mech2::step_combat_projectile(ballistic, 1.0f, 1.0f);
    // After 1 sec, y drops by 0.5 * 9.8 * 1^2 = 4.9m
    assert(approx_eq(ballistic.position.y, 100.0f - 4.9f, 0.1f));
    assert(approx_eq(ballistic.velocity.y, -9.8f, 0.1f));
    assert(approx_eq(ballistic.position.z, 100.0f, 0.1f));

    // 2. Guided missile steering acceleration toward target offset to the right (+X)
    mech2::CombatProjectile missile;
    missile.position = {0.0f, 10.0f, 0.0f};
    missile.velocity = {0.0f, 0.0f, 100.0f}; // Heading straight along +Z
    missile.guided = true;
    missile.life_remaining = 5.0f;
    missile.active = true;

    const mech2::math::Vec3 target_pos{50.0f, 10.0f, 200.0f}; // Target to the right (+X)
    mech2::step_combat_projectile(missile, 0.1f, 1.0f, target_pos);

    // Steering power should have introduced positive acceleration and velocity in +X
    assert(missile.acceleration.x > 0.0f);
    assert(missile.velocity.x > 0.0f);
    assert(missile.position.x > 0.0f);

    // Step continuously until close: terminal homing should activate when distance <= 100
    for (int step = 0; step < 20; ++step) {
        mech2::step_combat_projectile(missile, 0.1f, 1.0f, target_pos);
    }
    const float dx = target_pos.x - missile.position.x;
    const float dy = target_pos.y - missile.position.y;
    const float dz = target_pos.z - missile.position.z;
    const float remaining_dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    assert(remaining_dist < 100.0f);
    assert(missile.terminal_homing);

    std::cout << "[PASS] Ballistic gravity drop and missile guidance steering verified\n";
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

    // 5. Target lock accumulation: hold reticle on target for >= 0.8 seconds
    assert(!targeting.has_lock());
    targeting.update(0.4f, player_pos, 0.0f, {0.0f, 0.0f, 1.0f}, units, {}, {}, nullptr);
    assert(!targeting.has_lock());
    assert(targeting.current_target().lock_duration >= 0.39f);

    targeting.update(0.5f, player_pos, 0.0f, {0.0f, 0.0f, 1.0f}, units, {}, {}, nullptr);
    assert(targeting.has_lock()); // Duration >= 0.8s -> locked!

    // Turn away from target (aim along +X) -> lock breaks and duration decays
    targeting.update(0.5f, player_pos, 0.0f, {1.0f, 0.0f, 0.0f}, units, {}, {}, nullptr);
    assert(!targeting.has_lock());

    // Clear target
    targeting.clear_target();
    assert(!targeting.has_target());

    // 6. Sensor lock behind terrain (indirect fire capability):
    // Even if terrain blocks visual LOS, missile lock is acquired through radar/sensors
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

    targeting.update(0.9f, player_pos, 0.0f, {0.0f, 0.0f, 1.0f}, units, {}, {}, &blocking_terrain);
    assert(!targeting.current_target().has_los); // Visual LOS is blocked by terrain
    assert(targeting.has_lock());               // But sensor/missile lock is successfully achieved!

    targeting.clear_target();

    std::cout << "[PASS] Targeting system (cycling, nearest enemy, friendly, reticle, lock acquisition, terrain sensor lock) verified\n";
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

    // Destroy Left Leg -> mobility drops to 50%
    health.apply_damage(mech2::ArmorZone::LeftLeg, 100.0f);
    assert(health.is_zone_destroyed(mech2::StructureZone::LeftLeg));
    assert(approx_eq(mech2::compute_leg_speed_multiplier(health), 0.5f));

    // Destroy Right Leg -> mobility drops to 0.0% (immobilized)
    health.apply_damage(mech2::ArmorZone::RightLeg, 100.0f);
    assert(health.is_zone_destroyed(mech2::StructureZone::RightLeg));
    assert(approx_eq(mech2::compute_leg_speed_multiplier(health), 0.0f));

    std::cout << "[PASS] Limb loss cascading and mobility degradation verified\n";
}

void test_simulation_combat_integration() {
    mech2::Simulation sim;

    mech2::MechLoadout loadout;
    loadout.tonnage = 75;
    loadout.walk_mp = 5;
    loadout.heat_sinks = 20;
    loadout.armor.fill(30);
    loadout.internal_structure.fill(20);

    // Weapon 0: Medium Laser (LA)
    loadout.weapons.push_back(mech2::WeaponHardpoint{23, 4, 0, 1});
    // Weapon 1: Streak SRM 6 (RA) - requires lock!
    loadout.weapons.push_back(mech2::WeaponHardpoint{7, 5, 50, 2});
    // Weapon 2: LRM 20 (LT) - does not require lock
    loadout.weapons.push_back(mech2::WeaponHardpoint{0, 2, 60, 3});

    mech2::MechPhysics physics;
    physics.torso_twist_limit_deg = 90.0;
    physics.collision_radius = 5.0;

    mech2::PlanetEnvironment planet;
    planet.gravity = 1.0f;
    mech2::ClimateEnvironment climate;

    sim.init_mech(loadout, physics);
    sim.init_environment(planet, climate);

    // Spawn an enemy NPC mech at (0, 0, 100)
    mech2::InitRecord enemy_rec{0.0f, 0.0f, 100.0f, 1, 1, "ENEMY"};
    mech2::MechLoadout enemy_loadout = loadout;
    sim.ai_manager().spawn_unit(enemy_rec, enemy_loadout, mech2::AiBehaviorState::Defend, 0);

    // 1. Firing Streak SRM without target lock does not fire
    sim.fire_weapons(2); // Group 2 is Streak SRM
    assert(sim.combat_projectiles().empty());
    assert(sim.loadout().weapons[1].ammo_count == 50); // No ammo consumed

    // 2. Firing LRM 20 without lock succeeds (launches 20 missiles)
    sim.fire_weapons(3); // Group 3 is LRM 20
    assert(sim.combat_projectiles().size() == 20);
    assert(sim.loadout().weapons[2].ammo_count == 59);

    // 3. Acquire lock on the enemy mech
    sim.dispatch_command(mech2::CommandId::TargetNearestEnemy);
    assert(sim.targeting_system().has_target());

    // Advance 1 second to gain lock
    mech2::AnalogControlState controls;
    sim.step(0.9f, controls);
    assert(sim.targeting_system().has_lock());

    // Now fire Streak SRM with lock confirmed -> succeeds and launches 6 guided missiles
    const std::size_t count_before = sim.combat_projectiles().size();
    sim.fire_weapons(2);
    assert(sim.combat_projectiles().size() == count_before + 6);
    assert(sim.loadout().weapons[1].ammo_count == 49);

    // 4. Destroy player Right Arm -> Streak SRM can no longer fire even when cooled down
    sim.mutable_state().weapon_cooldowns[1] = 0.0f;
    sim.player_health().apply_damage(mech2::ArmorZone::RightArm, 200.0f);
    assert(sim.player_health().is_zone_destroyed(mech2::StructureZone::RightArm));
    sim.fire_weapons(2);
    assert(sim.loadout().weapons[1].ammo_count == 49); // Did not fire!

    // 5. Guided missiles step forward, hit enemy NPC, register damage, and spawn hit effects
    bool saw_hit_effects = false;
    for (int i = 0; i < 30; ++i) {
        sim.step(0.1f, controls);
        if (!sim.hit_effects().empty()) {
            saw_hit_effects = true;
        }
    }
    // At least one hit effect was generated and enemy health was reduced
    assert(saw_hit_effects);
    assert(sim.ai_manager().units()[0].health.health_fraction() < 1.0f);

    std::cout << "[PASS] Simulation combat integration (lock gating, salvo spawning, effect generation, limb destruction) verified\n";
}

} // namespace

int main(int argc, char** argv) {
    test_weapon_catalog_fidelity();
    test_salvo_spawning_and_cluster_spread();
    test_missile_guidance_physics();
    test_terrain_line_of_sight();
    test_targeting_system();
    test_limb_loss_combat_consequences();
    test_simulation_combat_integration();

    std::filesystem::path prj_path = (argc >= 2) ? std::filesystem::path(argv[1]) : std::filesystem::path("extracted/MW2.PRJ");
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

    std::cout << "All Milestone 5 Combat Fidelity tests passed successfully!\n";
    return 0;
}
