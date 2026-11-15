#include "mech2/ai.hpp"

#include <cassert>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iostream>
#include <map>
#include <vector>

namespace {

bool approx_eq(float a, float b, float eps = 1.0e-3f) {
    return std::fabs(a - b) <= eps;
}

void test_ait_tables(const mech2::PrjArchive& archive) {
    const auto tables = mech2::load_all_ait_tables(archive);
    assert(tables.size() == 9);

    for (const auto& t : tables) {
        assert(t.state_count == t.states.size());
        const std::size_t expected_active_bytes =
            2 + static_cast<std::size_t>(t.state_count) * 4 + t.active_rule_count() * 12;
        assert(t.active_byte_size() == expected_active_bytes);
        assert(expected_active_bytes <= t.raw_byte_size);

        const std::size_t reconstructed_total =
            2 + static_cast<std::size_t>(t.state_count) * 4 +
            t.total_rule_count() * 12 + t.trailing_slack.size();
        assert(reconstructed_total == t.raw_byte_size);
    }

    // Verify DEFLT.AIT (id=1, 206 bytes, 9 states, 14 rules, 0 trailing slack: 2 + 9*4 + 14*12 == 206)
    const auto& deflt = tables[0];
    assert(deflt.name == "DEFLT");
    assert(deflt.raw_byte_size == 206);
    assert(deflt.state_count == 9);
    assert(deflt.active_rule_count() == 14);
    assert(2 + deflt.state_count * 4 + deflt.active_rule_count() * 12 == deflt.raw_byte_size);
    assert(deflt.find_state(0x0000) != nullptr);
    assert(deflt.find_state(0x0003) != nullptr);
    assert(deflt.find_state(0x0004) != nullptr);

    // Verify FLEAVE.AIT (18 bytes: 2 + 1*4 + 1*12 == 18)
    const auto& fleave = tables[3];
    assert(fleave.name == "FLEAVE");
    assert(fleave.raw_byte_size == 18);
    assert(fleave.state_count == 1);
    assert(fleave.active_rule_count() == 1);
    assert(2 + fleave.state_count * 4 + fleave.active_rule_count() * 12 == fleave.raw_byte_size);

    // Verify LRECON.AIT (102 bytes: 2 + 4*4 + 7*12 == 102)
    const auto& lrecon = tables[8];
    assert(lrecon.name == "LRECON");
    assert(lrecon.raw_byte_size == 102);
    assert(lrecon.state_count == 4);
    assert(lrecon.active_rule_count() == 7);
    assert(2 + lrecon.state_count * 4 + lrecon.active_rule_count() * 12 == lrecon.raw_byte_size);

    std::cout << "[PASS] Parsed all 9 .AIT tables from MW2.PRJ\n";
}

void test_tsk_chunks_in_archive(const mech2::PrjArchive& archive, const std::filesystem::path& prj_path) {
    // 1. Test indexed BWD entries via extract_bwd_scene_tasks
    std::size_t indexed_tsk_count = 0;
    for (const auto& entry : archive.entries()) {
        if (entry.category == "BWD") {
            const auto data = archive.data(entry);
            if (data.size() >= 8 && std::memcmp(data.data(), "BWD\0", 4) == 0) {
                const auto tasks = mech2::extract_bwd_scene_tasks(data);
                indexed_tsk_count += tasks.size();
            }
        }
    }
    assert(indexed_tsk_count == 1023);

    // 2. Scan raw MW2.PRJ for all 1,099 TSK chunks (including unindexed DATA records)
    std::ifstream file(prj_path, std::ios::binary | std::ios::ate);
    assert(file.is_open());
    const auto file_size = static_cast<std::size_t>(file.tellg());
    std::vector<std::uint8_t> raw_prj(file_size);
    file.seekg(0);
    file.read(reinterpret_cast<char*>(raw_prj.data()), static_cast<std::streamsize>(file_size));

    std::size_t total_tsk = 0;
    std::map<mech2::SceneTaskType, std::size_t> counts_by_type;

    for (std::size_t i = 0; i + 14 <= raw_prj.size(); ++i) {
        if (raw_prj[i] == 'T' && raw_prj[i + 1] == 'S' &&
            raw_prj[i + 2] == 'K' && raw_prj[i + 3] == '\0') {
            const std::uint32_t chunk_size =
                static_cast<std::uint32_t>(raw_prj[i + 4]) |
                (static_cast<std::uint32_t>(raw_prj[i + 5]) << 8) |
                (static_cast<std::uint32_t>(raw_prj[i + 6]) << 16) |
                (static_cast<std::uint32_t>(raw_prj[i + 7]) << 24);
            assert(chunk_size >= 14 && i + chunk_size <= raw_prj.size());

            std::span<const std::uint8_t> chunk_span(raw_prj.data() + i, chunk_size);
            const auto task = mech2::parse_tsk_chunk(chunk_span);
            counts_by_type[task.type]++;
            ++total_tsk;
            i += 3;
        }
    }

    assert(total_tsk == 1099);
    assert(counts_by_type[mech2::SceneTaskType::EulerRotation] == 74);
    assert(counts_by_type[mech2::SceneTaskType::FaceColorCycling] == 345);
    assert(counts_by_type[mech2::SceneTaskType::CircularOrbitSweep] == 93);
    assert(counts_by_type[mech2::SceneTaskType::KeyframeAnimation] == 289);
    assert(counts_by_type[mech2::SceneTaskType::PositionalSound] == 191);
    assert(counts_by_type[mech2::SceneTaskType::SplinePathFollower] == 107);

    std::cout << "[PASS] Parsed all 1,099 TSK chunks (and 1,023 indexed BWD TSK chunks) with 0 failures\n";
}

mech2::SceneTask make_raw_tsk(std::uint16_t type,
                             std::uint16_t p1,
                             std::uint16_t p2,
                             const std::string& desc) {
    std::vector<std::uint8_t> buf(6 + desc.size() + 1, 0);
    buf[0] = static_cast<std::uint8_t>(type & 0xFF);
    buf[1] = static_cast<std::uint8_t>((type >> 8) & 0xFF);
    buf[2] = static_cast<std::uint8_t>(p1 & 0xFF);
    buf[3] = static_cast<std::uint8_t>((p1 >> 8) & 0xFF);
    buf[4] = static_cast<std::uint8_t>(p2 & 0xFF);
    buf[5] = static_cast<std::uint8_t>((p2 >> 8) & 0xFF);
    std::memcpy(buf.data() + 6, desc.data(), desc.size());
    return mech2::parse_tsk_chunk(buf);
}

void test_scene_task_runner() {
    mech2::SceneTaskRunner runner;
    // Type 0: Euler rotation ("0;0,360,0,8" -> 45 deg/sec Y rotation)
    runner.add_task(make_raw_tsk(0, 0, 0, "0;0,360,0,8"));
    // Type 1: face colour cycling ("1;9,10,11,10", param1 = 35 ticks)
    runner.add_task(make_raw_tsk(1, 35, 0, "1;9,10,11,10"));
    // Type 2: Circular orbit ("2;1500,10,1,0" -> radius 1500, period 10s)
    runner.add_task(make_raw_tsk(2, 0, 0, "2;1500,10,1,0"));
    // Type 3: Keyframe animation ("3;37,129,4" -> angular track >= 3)
    runner.add_task(make_raw_tsk(3, 0, 0, "3;37,129,4"));
    // Type 4: Positional sound ("4;1500,helicptr,1")
    runner.add_task(make_raw_tsk(4, 1, 0, "4;1500,helicptr,1"));
    runner.set_object_base_position(4, {300.0f, 0.0f, 400.0f}); // distance 500 from origin
    // Type 5: Spline path follower ("5;oneshot,rotate,bridge")
    runner.add_task(make_raw_tsk(5, 0, 0, "5;oneshot,rotate,bridge"));

    runner.step(2.0f, {0.0f, 0.0f, 0.0f});

    // Check Type 0 (obj 0): 2.0s / 8.0s * 360 = 90 deg
    const auto* st0 = runner.find_object_state(0);
    assert(st0 != nullptr && approx_eq(st0->euler_angles_deg.y, 90.0f));
    {   // FUN_10025260: a hidden chunk's tasks hold still.
        mech2::SceneTaskRunner paused;
        paused.add_task(make_raw_tsk(0, 0, 0, "0;0,360,0,8"));
        paused.set_paused_objects({0});
        paused.step(2.0f, {});
        const auto* held = paused.find_object_state(0);
        assert(held == nullptr || approx_eq(held->euler_angles_deg.y, 0.0f));
        paused.set_paused_objects({});
        paused.step(2.0f, {});
        assert(approx_eq(paused.find_object_state(0)->euler_angles_deg.y, 90.0f));
    }

    {   // Type 1, FUN_1000edc0: each number is kept << 4, and face i takes the word
        // (i + (now / period) % count) % count along. At tick 362 with a period of 35 the
        // list has stepped 10 % 4 = 2 places.
        const auto task = make_raw_tsk(1, 35, 0, "1;9,10,11,10");
        assert(task.type == mech2::SceneTaskType::FaceColorCycling);
        assert((task.face_words == std::vector<std::uint16_t>{0x90, 0xa0, 0xb0, 0xa0}));
        assert(mech2::native_face_cycle_word(task, 0, 362) == 0xb0);
        assert(mech2::native_face_cycle_word(task, 1, 362) == 0xa0);
        assert(mech2::native_face_cycle_word(task, 2, 362) == 0x90);
        assert(mech2::native_face_cycle_word(make_raw_tsk(1, 0, 0, "1;9,10"), 0, 3) == 0xa0); // Period 0 is 1.
        // Golden Spade's shield dome (GOLDARE8.BWD object 3, TL1SHIEL). The original at tick
        // 13702 drew faces 0-4, 16-19 and 31-34 with word 0x210 (palette 0x21) and face 15
        // with 0x220 (the shim's MW2_CIF_FACES log): 13702 / 10 = 1370, a whole number of turns.
        const auto dome = make_raw_tsk(1, 10, 0, "3;33,33,33,33,33,34,33,33,33,33");
        for (const std::size_t face : {0u, 1u, 2u, 3u, 4u, 16u, 17u, 18u, 19u, 31u, 32u, 33u, 34u})
            assert(mech2::native_face_cycle_word(dome, face, 13702) == 0x210);
        assert(mech2::native_face_cycle_word(dome, 15, 13702) == 0x220);
        assert(mech2::native_face_cycle_word(dome, 14, 13712) == 0x220); // One face on, ten ticks later.
        assert(mech2::native_face_cycle_word(mech2::SceneTask{}, 0, 0) == 0);
    }

    // Check Type 2 (obj 2): 2.0s / 10.0s * 360 = 72 deg orbit angle. FUN_1000f130 moves the
    // object along the tangent at its old angle, 2 s x 1500 x 2pi / 10 = 1885 units toward
    // (sin 90, 0, -sin 0), and turns it 72 degrees about its own y.
    const auto* st2 = runner.find_object_state(2);
    assert(st2 != nullptr && approx_eq(st2->orbit_angle_deg, 72.0f));
    assert(st2->tangential_speed > 900.0f);
    assert(std::fabs(st2->orbit_offset.x - 1884.96f) < 0.5f && approx_eq(st2->orbit_offset.z, 0.0f));
    assert(approx_eq(st2->orbit_yaw_deg, 72.0f));
    {   // In small steps the object circles through its OBJ position: radius 1500 about (0, 0,
        // -1500), back where it started after one period. A zero first integer field is idle.
        mech2::SceneTaskRunner orbit;
        orbit.add_task(make_raw_tsk(2, 0, 0, "7;1500,10,1,0"));
        orbit.add_task(make_raw_tsk(2, 0, 0, "8;1500,10,0,0"));
        for (int k = 0; k < 905; ++k) orbit.step(10.0f / 1810.0f, {});
        const auto* half = orbit.find_object_state(7);
        assert(std::fabs(half->orbit_offset.x) < 25.0f && std::fabs(half->orbit_offset.z + 3000.0f) < 25.0f);
        for (int k = 0; k < 905; ++k) orbit.step(10.0f / 1810.0f, {});
        const auto* full = orbit.find_object_state(7);
        assert(std::fabs(full->orbit_offset.x) < 25.0f && std::fabs(full->orbit_offset.z) < 25.0f);
        const auto* idle = orbit.find_object_state(8);
        assert(idle == nullptr || (idle->orbit_offset.x == 0.0f && idle->orbit_offset.z == 0.0f));
    }

    // Check Type 3 (obj 3): angular track
    const auto* st3 = runner.find_object_state(3);
    assert(st3 != nullptr && st3->keyframe_is_angular && st3->keyframe_cursor > 0.0f);

    // Check Type 4 (sound cue): distance = 500, max_dist = 1500 -> volume = 1 - 500/1500 = 2/3
    assert(runner.sound_cues().size() == 1);
    assert(runner.sound_cues()[0].sound_name == "helicptr");
    assert(approx_eq(runner.sound_cues()[0].current_distance, 500.0f));
    assert(approx_eq(runner.sound_cues()[0].attenuated_volume, 2.0f / 3.0f));

    // Check Type 5 (obj 5): 2.0s / 10.0s = 0.2 progress
    const auto* st5 = runner.find_object_state(5);
    assert(st5 != nullptr && approx_eq(st5->spline_progress, 0.2f) && !st5->spline_finished);

    std::cout << "[PASS] SceneTaskRunner verified across all 6 task types\n";
}

void test_ray_aabb_and_damage_model() {
    const mech2::Aabb3d box{{-3.0f, 0.0f, 17.0f}, {3.0f, 12.0f, 23.0f}};

    // Direct hit along +Z onto front face (z = 17.0f)
    const mech2::Ray3d hit_ray{{0.0f, 6.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, 100.0f};
    const auto hit = mech2::intersect_ray_aabb(hit_ray, box);
    assert(hit.hit);
    assert(approx_eq(hit.distance, 17.0f));
    assert(approx_eq(hit.point.z, 17.0f));
    assert(hit.hit_axis == 2);
    assert(approx_eq(hit.normal.z, -1.0f));

    // Miss ray pointing away
    const mech2::Ray3d miss_ray{{0.0f, 6.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, 100.0f};
    assert(!mech2::intersect_ray_aabb(miss_ray, box).hit);

    // XZ containment (FUN_1000dc90)
    assert(mech2::point_in_aabb_xz({0.0f, 99.0f, 20.0f}, box));
    assert(!mech2::point_in_aabb_xz({5.0f, 6.0f, 20.0f}, box));

    // Test 11-zone armor and 8-zone internal structure damage overflow
    mech2::MekLoadout loadout{};
    loadout.armor = {18, 40, 14, 30, 10, 30, 10, 24, 24, 30, 30};
    loadout.internal_structure = {3, 25, 17, 17, 13, 13, 17, 17};

    mech2::MechHealthState health(loadout);
    assert(!health.is_destroyed());

    // Hit Center Torso Front with 30 damage (absorbed entirely by 40 CT armor -> 10 remaining)
    auto r1 = health.apply_damage(mech2::ArmorZone::CenterTorso, 30.0f);
    assert(approx_eq(r1.armor_damage_applied, 30.0f));
    assert(approx_eq(r1.structure_damage_applied, 0.0f));
    assert(approx_eq(health.armor(mech2::ArmorZone::CenterTorso), 10.0f));
    assert(approx_eq(health.structure(mech2::StructureZone::CenterTorso), 25.0f));
    assert(!r1.mech_destroyed);

    // Hit Center Torso Front with 20 damage (10 absorbed by armor, 10 overflows to CT structure -> 15 remaining)
    auto r2 = health.apply_damage(mech2::ArmorZone::CenterTorso, 20.0f);
    assert(approx_eq(r2.armor_damage_applied, 10.0f));
    assert(approx_eq(r2.structure_damage_applied, 10.0f));
    assert(approx_eq(health.armor(mech2::ArmorZone::CenterTorso), 0.0f));
    assert(approx_eq(health.structure(mech2::StructureZone::CenterTorso), 15.0f));
    assert(!r2.mech_destroyed);

    // Hit Center Torso Rear with 30 damage (14 absorbed by CTR armor, 16 overflows to same CT structure -> 0!)
    auto r3 = health.apply_damage(mech2::ArmorZone::CenterTorsoRear, 30.0f);
    assert(approx_eq(r3.armor_damage_applied, 14.0f));
    assert(approx_eq(r3.structure_damage_applied, 15.0f));
    assert(r3.zone_destroyed);
    assert(r3.mech_destroyed);
    assert(health.is_destroyed());

    std::cout << "[PASS] 3D Ray-AABB slab intersection and 11-zone armor / 8-zone structure overflow verified\n";
}

void test_ai_manager_combat_and_transitions(const mech2::PrjArchive& archive) {
    mech2::AiManager ai;
    ai.set_ait_tables(mech2::load_all_ait_tables(archive));

    mech2::NavPoint wp0{};
    wp0.x = 0; wp0.y = 0; wp0.z = 100; wp0.radius = 20.0; wp0.name = "Alpha";
    mech2::NavPoint wp1{};
    wp1.x = 100; wp1.y = 0; wp1.z = 100; wp1.radius = 20.0; wp1.name = "Beta";
    ai.set_navpoints({wp0, wp1});

    mech2::MekLoadout npc_loadout{};
    npc_loadout.armor = {18, 30, 10, 20, 10, 20, 10, 16, 16, 20, 20};
    npc_loadout.internal_structure = {3, 20, 15, 15, 10, 10, 15, 15};
    npc_loadout.weapons.push_back(mech2::WeaponHardpoint{21, 1, 0, 1}); // PPC (Energy, long_range=1200)

    mech2::InitRecord init_rec{0.0f, 0.0f, 50.0f, 1, 1, "TIMBER"};
    const std::size_t idx = ai.spawn_unit(init_rec, npc_loadout, mech2::AiBehaviorState::Patrol, 0);
    assert(idx == 0);

    // 1. Player is far away (2000m): NPC stays in Patrol and moves toward wp0 (z=100)
    ai.step(1.0f, {0.0f, 0.0f, 2000.0f});
    assert(ai.units()[0].behavior == mech2::AiBehaviorState::Patrol);
    assert(ai.units()[0].position.z > 50.0f);

    // 2. Player moves within combat range (z = 250m): NPC transitions to Attack and fires PPC
    ai.step(0.5f, {0.0f, 0.0f, 250.0f});
    assert(ai.units()[0].behavior == mech2::AiBehaviorState::Attack);
    assert(!ai.npc_projectiles().empty());

    // 3. Player fires ray attacks that heavily damage the NPC (< 25% total health) -> Evade (FLEAVE)
    const mech2::Ray3d player_shot{{0.0f, 6.0f, 250.0f}, {0.0f, 0.0f, -1.0f}, 500.0f};
    ai.units()[0].health.apply_damage(mech2::ArmorZone::LeftTorso, 34.0f);
    ai.units()[0].health.apply_damage(mech2::ArmorZone::LeftTorsoRear, 10.0f);
    ai.units()[0].health.apply_damage(mech2::ArmorZone::RightTorso, 34.0f);
    ai.units()[0].health.apply_damage(mech2::ArmorZone::RightTorsoRear, 10.0f);
    ai.units()[0].health.apply_damage(mech2::ArmorZone::CenterTorsoRear, 10.0f);
    ai.units()[0].health.apply_damage(mech2::ArmorZone::LeftArm, 25.0f);
    ai.units()[0].health.apply_damage(mech2::ArmorZone::RightArm, 25.0f);
    ai.units()[0].health.apply_damage(mech2::ArmorZone::LeftLeg, 34.0f);
    ai.units()[0].health.apply_damage(mech2::ArmorZone::RightLeg, 34.0f);
    auto hit_res = ai.resolve_ray_attack(player_shot, 25.0f);
    assert(hit_res.has_value());
    assert(!ai.units()[0].health.is_destroyed());
    assert(ai.units()[0].health.health_fraction() < 0.25f);

    ai.step(0.5f, {0.0f, 0.0f, 250.0f});
    assert(ai.units()[0].behavior == mech2::AiBehaviorState::Evade);
    assert(ai.units()[0].native_state_id == static_cast<std::uint16_t>(mech2::AitNativeStateId::Flee));

    // 4. Finishing shot aimed at the retreating NPC destroys its Center Torso -> Dead
    const auto npc_pos = ai.units()[0].position;
    const mech2::Ray3d fatal_shot{{npc_pos.x, 6.0f, npc_pos.z + 50.0f}, {0.0f, 0.0f, -1.0f}, 200.0f};
    auto fatal_res = ai.resolve_ray_attack(fatal_shot, 100.0f);
    assert(fatal_res.has_value() && fatal_res->mech_destroyed);
    assert(ai.units()[0].behavior == mech2::AiBehaviorState::Dead);

    std::cout << "[PASS] AiManager Patrol -> Attack -> Evade (FLEAVE) -> Dead lifecycle verified\n";
}

void test_spline_path_follower_ptbl() {
    // FUN_1000f863: the position target runs linearly along the segment, the angle targets
    // are the segment's start point, and 0.3 s (54.3-tick) ramps follow both.
    mech2::PtblPath path;
    path.name = "drawbridge";
    path.points = {
        mech2::PtblControlPoint{0.0f, 100.0f, 0.0f, 0.0f, 0.0f, 0.0f, 181.0f},
        mech2::PtblControlPoint{100.0f, 150.0f, 0.0f, 0.0f, 90.0f, 45.0f, 181.0f},
        mech2::PtblControlPoint{100.0f, 200.0f, 200.0f, 0.0f, 180.0f, 90.0f, 181.0f}
    };
    const auto run = [](mech2::SceneTaskRunner& r, float seconds) {
        for (int k = 0; k < static_cast<int>(std::lround(seconds / 0.05f)); ++k) r.step(0.05f);
    };

    mech2::SceneTaskRunner runner;
    runner.add_path(path);
    assert(runner.find_path("DRAWBRIDGE") != nullptr); // Case-insensitive lookup
    runner.add_task(make_raw_tsk(5, 0, 0, "10;oneshot,norotate,drawbridge"));

    run(runner, 0.5f); // Segment 0, u = 0.5: target (50, 125, 0), angles held at P0.
    const auto* st = runner.find_object_state(10);
    assert(st != nullptr);
    assert(st->position.x > 15.0f && st->position.x < 40.0f); // The ramp trails the target by ~rate x 54 ticks.
    assert(approx_eq(st->euler_angles_deg.y, 0.0f) && approx_eq(st->euler_angles_deg.z, 0.0f));
    assert(!st->spline_finished);

    run(runner, 1.0f); // 1.5 s: segment 1, angles turning toward P1 (90, 45).
    st = runner.find_object_state(10);
    assert(st->euler_angles_deg.y > 60.0f && st->euler_angles_deg.y < 90.0f);
    assert(st->euler_angles_deg.z > 30.0f && st->euler_angles_deg.z < 45.0f);
    assert(st->position.z > 50.0f && st->position.z < 100.0f);

    run(runner, 0.6f); // 2.1 s, past 362 ticks: at P2, the last point, "oneshot" stops.
    st = runner.find_object_state(10);
    assert(st->spline_finished);
    const auto frozen = *st;
    run(runner, 1.0f);
    st = runner.find_object_state(10);
    assert(approx_eq(st->position.z, frozen.position.z) && approx_eq(st->euler_angles_deg.y, frozen.euler_angles_deg.y));
    assert(st->euler_angles_deg.y < 90.0f); // Never turned toward P2's 180.

    // "loop": the last point runs back to the first, then wraps; "rotate" adds the segment
    // heading (FUN_1002f180) to ry.
    mech2::PtblPath route;
    route.name = "convoy_route";
    route.points = {
        mech2::PtblControlPoint{0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 181.0f},
        mech2::PtblControlPoint{100.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 181.0f},
        mech2::PtblControlPoint{100.0f, 0.0f, 100.0f, 0.0f, 0.0f, 0.0f, 181.0f}
    };
    mech2::SceneTaskRunner loop;
    loop.add_path(route);
    loop.add_task(make_raw_tsk(5, 0, 0, "20;loop,rotate,convoy_route"));
    run(loop, 0.9f); // Segment 0 heads east (90 degrees).
    st = loop.find_object_state(20);
    assert(st->euler_angles_deg.y > 80.0f && st->euler_angles_deg.y <= 90.0f);
    run(loop, 1.5f); // 2.4 s: segment 2 runs P2 -> P0, heading south-west (-135 degrees).
    st = loop.find_object_state(20);
    assert(!st->spline_finished);
    assert(st->euler_angles_deg.y > -135.0f && st->euler_angles_deg.y < -90.0f); // Toward -135, the short way.
    assert(st->position.x < 100.0f && st->position.z < 100.0f);
    run(loop, 0.5f); // 2.9 s: wrapped into segment 0 again.
    st = loop.find_object_state(20);
    assert(!st->spline_finished && st->position.z < 50.0f);

    // "repeat" restarts at P0 with the ramps reset.
    mech2::SceneTaskRunner repeat;
    repeat.add_path(route);
    repeat.add_task(make_raw_tsk(5, 0, 0, "30;repeat,norotate,convoy_route"));
    run(repeat, 2.1f); // Past P2 (362 ticks): back to P0.
    st = repeat.find_object_state(30);
    assert(!st->spline_finished && st->position.x < 20.0f && approx_eq(st->position.z, 0.0f));

    std::cout << "[PASS] FUN_1000f863 PTBL path follower (segment-start angles, 0.3 s ramps, oneshot, loop, repeat)\n";
}

} // namespace

int main(int argc, char** argv) {
    test_scene_task_runner();
    test_spline_path_follower_ptbl();
    test_ray_aabb_and_damage_model();
    std::filesystem::path prj_path = (argc >= 2) ? std::filesystem::path(argv[1]) : std::filesystem::path("extracted/MW2.PRJ");
    if (std::filesystem::exists(prj_path)) {
        const auto archive = mech2::PrjArchive::load(prj_path);
        test_ait_tables(archive);
        test_tsk_chunks_in_archive(archive, prj_path);
        test_ai_manager_combat_and_transitions(archive);
    }
    std::cout << "All AI, Scene Task, and 3D Combat tests passed!\n";
    return 0;
}
