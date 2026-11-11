#include "mech2/assets.hpp"
#include "mech2/bwd.hpp"
#include "mech2/scene.hpp"
#include "mech2/terrain.hpp"

#include <cassert>
#include <cmath>
#include <iostream>
#include <vector>

namespace {

mech2::Face mkface(std::vector<std::uint16_t> idx) {
    mech2::Face f;
    f.indices = std::move(idx);
    return f;
}

void put32(std::vector<std::uint8_t>& buf, std::size_t offset, std::int32_t val) {
    for (int i = 0; i < 4; ++i)
        buf[offset + i] = static_cast<std::uint8_t>((val >> (i * 8)) & 0xff);
}

void put16(std::vector<std::uint8_t>& buf, std::size_t offset, std::int16_t val) {
    for (int i = 0; i < 2; ++i)
        buf[offset + i] = static_cast<std::uint8_t>((val >> (i * 8)) & 0xff);
}

void test_synthetic_chunks() {
    // 1. Synthetic PLNT (72 bytes payload)
    std::vector<std::uint8_t> plnt_data(72, 0);
    put32(plnt_data, 0, 65536);   // 1.0 G
    put32(plnt_data, 4, 0);       // sky color
    put32(plnt_data, 8, 365);     // days per year
    put32(plnt_data, 12, 2400);   // native day period in seconds
    put32(plnt_data, 16, 0);      // ground color
    put32(plnt_data, 20, 27000);  // day length
    put32(plnt_data, 28, 25);     // temperature 25 C
    put32(plnt_data, 32, 5000);   // horizon distance
    put32(plnt_data, 36, 20000);  // max clip
    put32(plnt_data, 40, 1000);   // min clip

    const auto plnt = mech2::decode_plnt(plnt_data);
    assert(std::abs(plnt.gravity - 1.0f) < 1e-4f);
    assert(plnt.sky_color_index == 0);
    assert(plnt.days_per_year == 365);
    assert(plnt.atmospheric_density == 2400.0f);
    assert(plnt.day_period_seconds == 2400);
    assert(plnt.ground_color_index == 0);
    assert(plnt.day_length_ticks == 27000);
    assert(plnt.ambient_temperature == 25);
    assert(plnt.horizon_distance == 5000.0f);
    assert(plnt.max_clip_distance == 20000.0f);
    assert(plnt.min_clip_distance == 1000.0f);
    assert(plnt.hrzm_band); // payload +0x44 == 0
    {
        auto no_band = plnt_data;
        put32(no_band, 0x44, 1);
        assert(!mech2::decode_plnt(no_band).hrzm_band);
    }

    // PLNT +0x34 (DAT_10182738) and +0x38 (DAT_1018e9a0, set when the word is zero).
    assert(!plnt.damage_brightens && plnt.effect_lights);
    {
        auto flags = plnt_data;
        put32(flags, 0x34, 1);
        put32(flags, 0x38, 1);
        const auto decoded = mech2::decode_plnt(flags);
        assert(decoded.damage_brightens && !decoded.effect_lights);
    }
    // FUN_1002b370's object multiplier (0x1002b8ee): mover parts (code & 0x100) and debris
    // (class 0x50) by their damage level; every other node 1.
    assert(mech2::native_damage_shade(0x100, 0, false) == 1.0f);
    assert(std::abs(mech2::native_damage_shade(0x100, 6, false) - 0.6f) < 1e-6f);
    assert(mech2::native_damage_shade(0x1a0, 15, false) == 0.0f);
    assert(std::abs(mech2::native_damage_shade(0x100, 6, true) - 1.4f) < 1e-6f);
    assert(std::abs(mech2::native_damage_shade(0x50, 3, false) - 0.8f) < 1e-6f);
    assert(mech2::native_damage_shade(0x0, 15, false) == 1.0f && mech2::native_damage_shade(0x400, 15, false) == 1.0f);
    {   // The multiplier scales the lit value before the clamp to 1 (0x1002bb59..0x1002bb82).
        mech2::SunLight up;
        up.dir_x = 0; up.dir_y = 1; up.dir_z = 0; up.raw_ambient = 30; up.light_flags = 1;
        assert(mech2::native_vertex_light(up, {0, 1, 0}, {}, 0.6f) == 1.0f); // 5 * 0.6 clamps.
        assert(std::abs(mech2::native_vertex_light(up, {0, -1, 0}, {}, 0.6f) - 30.0f / 256.0f * 0.6f) < 1e-6f);
        assert(mech2::native_vertex_light(up, {0, 1, 0}, {}, 0.0f) == 0.0f);
    }

    // Also test 80-byte PLNT chunk with 'PLNT' tag header
    std::vector<std::uint8_t> plnt_chunk(80, 0);
    plnt_chunk[0] = 'P'; plnt_chunk[1] = 'L'; plnt_chunk[2] = 'N'; plnt_chunk[3] = 'T';
    put32(plnt_chunk, 4, 80);
    std::copy(plnt_data.begin(), plnt_data.end(), plnt_chunk.begin() + 8);
    const auto plnt_from_chunk = mech2::decode_plnt(plnt_chunk);
    assert(std::abs(plnt_from_chunk.gravity - 1.0f) < 1e-4f);
    assert(plnt_from_chunk.horizon_distance == 5000.0f);

    // 2. FUN_100081d0 (FirstEnvironment) simulation calculation
    const auto sim = mech2::compute_first_environment(plnt);
    assert(sim.fog_distances[0] == 500);  // (2400/24) * 5
    assert(sim.fog_distances[1] == 700);  // (2400/24) * 7
    assert(sim.fog_distances[2] == 1700); // (2400/24) * 17
    assert(sim.fog_distances[3] == 1900); // (2400/24) * 19
    assert(sim.day_phase_boundaries == sim.fog_distances); // Legacy alias only.
    const auto night = mech2::native_day_phase(2400, 499);
    assert(night.phase == 3 && night.palette_slot == 8 && night.transition_ticks == 2715);
    const auto dawn = mech2::native_day_phase(2400, 500);
    assert(dawn.phase == 0 && dawn.palette_slot == 4);
    const auto day = mech2::native_day_phase(2400, 700);
    assert(day.phase == 1 && day.palette_slot == 0);
    const auto dusk = mech2::native_day_phase(2400, 1700);
    assert(dusk.phase == 2 && dusk.palette_slot == 4 && dusk.transition_ticks == 3620);
    assert(mech2::native_day_phase(2400, 1900).phase == 3);
    assert(mech2::native_day_phase(2400, 2400 + 700).phase == 1);
    // Native integer division happens before multiplying the hour boundaries.
    assert(mech2::native_day_phase(2410, 699).phase == 0);

    // FUN_10008260: the third frame fades over 362 ticks; later phases never fade
    // again because DAT_1017edd8 is only reset at mission start and night vision off.
    auto clock = mech2::NativeDayClock::start(2400, 365, 1, 0); // epoch 700 (daytime)
    assert(!clock.update(0) && !clock.update(10));
    const auto first = clock.update(20);
    assert(first && first->slot == 0 && first->ticks == 0x16a && clock.applied == 1);
    assert(!clock.update(20 + 0x712));
    assert(!clock.update(181 * 2400));

    // FUN_100083b0 / FUN_10008330 night vision on the same epoch-700 clock.
    {
        auto nv = mech2::NativeDayClock::start(2400, 365, 1, 0);
        assert(!nv.update(0) && !nv.update(10));
        auto f = nv.toggle_night_vision(false);
        assert(f && f->slot == 12 && f->ticks == 181 && nv.night_vision && !nv.fades_enabled);
        assert(!nv.set_night_vision(true, false)); // already on
        // DAT_10070060 clear: the third-frame evaluation runs but does not fade.
        assert(!nv.update(20) && nv.applied == -1 && nv.next_eval == 20 + 0x712 && nv.frames == 2);
        f = nv.toggle_night_vision(false);
        assert(f && f->slot == 0 && f->ticks == 181);
        assert(nv.night_vision && nv.fades_enabled && nv.applied == -1 && nv.next_eval == 0);
        // Next frame: the phase fade clears DAT_10178064; frames == 2 still wins (0x16a).
        f = nv.update(30);
        assert(f && f->slot == 0 && f->ticks == 0x16a && !nv.night_vision && nv.applied == 1 && nv.frames == 3);
        // Instrument 0 damaged: on is refused.
        assert(!nv.toggle_night_vision(true) && !nv.night_vision);
        // Without the frames == 2 override, the post-off fade lasts 181 ticks.
        assert(nv.toggle_night_vision(false));
        assert(nv.toggle_night_vision(false)->slot == 0);
        f = nv.update(40);
        assert(f && f->slot == 0 && f->ticks == 181 && !nv.night_vision);
        // Damage while on forces off, then the re-armed clock fades at once (2715 ticks).
        assert(nv.toggle_night_vision(false));
        f = nv.update(50, true);
        assert(f && f->slot == 0 && f->ticks == 2715 && !nv.night_vision && nv.fades_enabled);
    }
    // FUN_1002a970 light colors.
    {
        const auto green = mech2::native_light_color(12);
        assert(green.enabled && green.r == 0 && green.g == 255 && green.b == 8);
        const auto black = mech2::native_light_color(16);
        assert(black.enabled && black.r == 0 && black.g == 0 && black.b == 0);
        const auto red = mech2::native_light_color(17);
        assert(red.enabled && red.r == 255 && red.g == 8 && red.b == 8);
        for (std::uint8_t slot : {0, 4, 8, 11, 13, 15, 18, 19})
            assert(!mech2::native_light_color(slot).enabled);
    }
    // FUN_10027930: the HRZM band is unreachable for every Sky/Ground setting history.
    for (int history = 0; history < 256; ++history) {
        mech2::NativeSkyFillFlags flags;
        flags.hrzm_band = true;
        for (int frame = 0; frame < 4; ++frame) {
            const bool sky = (history >> (frame * 2)) & 1, ground = (history >> (frame * 2 + 1)) & 1;
            mech2::native_sky_fill_flags(flags, sky, ground);
            assert(flags.fill_ground == !ground && flags.fill_sky == !sky && !flags.band_drawn());
            if (!sky) assert(!flags.hrzm_band);
        }
    }

    // FUN_1005eb30: Bresenham steps reach the target exactly after `steps` frames.
    std::vector<std::uint8_t> from(768, 10), to(768, 10);
    to[0] = 63; to[1] = 0; to[2] = 11;
    mech2::NativePaletteFade fade;
    fade.start(from, to, 362, 9); // ftol(362 / 9 + 0.5) = 40 frames
    assert(fade.steps == 40);
    fade.advance();
    assert(fade.current[0] == 11 && fade.current[1] == 10 && fade.current[2] == 10);
    for (int i = 1; i < 40; ++i) fade.advance();
    assert(!fade.active() && fade.current[0] == 63 && fade.current[1] == 0 && fade.current[2] == 11);
    assert(mech2::native_day_phase(2410, 700).phase == 1);
    assert(std::abs(sim.simulation_gravity - 0.0296f) < 1e-4f);
    assert(std::abs(sim.earth_gravity - 1.0f) < 1e-3f);

    // 3. Synthetic CLIM (24 bytes payload)
    std::vector<std::uint8_t> clim_data(24, 0);
    put32(clim_data, 0, 3);       // Climate type 3
    put16(clim_data, 4, -15);     // -15 deg C
    put16(clim_data, 6, mech2::WeatherFlag_Snow | mech2::WeatherFlag_Dust);
    const auto clim = mech2::decode_clim(clim_data);
    assert(clim.climate_type == 3);
    assert(clim.ambient_temperature == -15);
    assert(clim.has_snow());
    assert(clim.has_dust());
    assert(!clim.has_rain());

    // 4. Synthetic LITE (32 bytes payload)
    std::vector<std::uint8_t> lite_data(32, 0);
    put32(lite_data, 8, 32768);   // dir_x = 0.5
    put32(lite_data, 12, 65536);  // dir_y = 1.0
    put32(lite_data, 16, 0);      // dir_z = 0.0
    put16(lite_data, 20, 30);     // raw ambient floor = 30/256
    put16(lite_data, 22, 1);      // Directional light
    put32(lite_data, 24, 52428);  // raw diffuse = 52428 -> 0.8 intensity
    const auto lite = mech2::decode_lite(lite_data);
    assert(std::abs(lite.dir_x - 0.5f) < 1e-4f);
    assert(std::abs(lite.dir_y - 1.0f) < 1e-4f);
    assert(std::abs(lite.dir_z - 0.0f) < 1e-4f);
    assert(std::abs(lite.ambient_intensity - 30.0f / 256.0f) < 1e-4f);
    assert(std::abs(lite.diffuse_intensity - 0.80f) < 1e-3f);
    assert(lite.raw_ambient == 30);
    assert(lite.raw_diffuse == 52428);
    assert(lite.light_flags == 1);
    assert(mech2::native_vertex_light(lite, {0,1,0}, {}) == 1.0f);
    assert(mech2::native_vertex_light(lite, {0,-1,0}, {}) == 30.0f / 256.0f);
    assert(std::abs(mech2::native_vertex_light(lite, {0,0.1f,0}, {}) -
        0.5f / 1.125f) < 1.0e-6f); // Native approximate light length, not Euclidean.
    auto positional = lite;
    positional.light_flags = 0;
    assert(mech2::native_vertex_light(positional, {0,1,0}, {0.5f,2,0}) == 30.0f / 256.0f);
    assert(mech2::native_vertex_light(positional, {0,1,0}, {0.5f,1,0}) == 1.0f);

    // 5. Synthetic HRZM (24 bytes payload)
    std::vector<std::uint8_t> hrzm_data(24, 0);
    put16(hrzm_data, 0, 10);      // mesh ID 10
    put32(hrzm_data, 4, 150);     // height offset 150
    put32(hrzm_data, 8, 65536);   // rotation scale 1.0
    const auto hrzm = mech2::decode_hrzm(hrzm_data);
    assert(hrzm.horizon_mesh_id == 10);
    assert(hrzm.height_offset == 150.0f);
    assert(std::abs(hrzm.rotation_scale - 1.0f) < 1e-4f);

    // 6. Synthetic VIEW (8 bytes payload)
    std::vector<std::uint8_t> view_data(8, 0);
    put32(view_data, 0, 64);      // near 64 (camera +0x3c)
    put32(view_data, 4, 80000);   // far 80000 (camera +0x40)
    const auto view = mech2::decode_view(view_data);
    assert(view.near_distance == 64.0f);
    assert(view.far_distance == 80000.0f);
    assert(mech2::ViewportView{}.far_distance == 150000.0f); // The camera record's initial far.

    // 7. Synthetic LTBL (16 bytes payload)
    std::vector<std::uint8_t> ltbl_data(16, 0);
    put16(ltbl_data, 0, 2);
    ltbl_data[2] = 's'; ltbl_data[3] = 't'; ltbl_data[4] = 'a'; ltbl_data[5] = 'n';
    ltbl_data[6] = 'd'; ltbl_data[7] = 'a'; ltbl_data[8] = 'r'; ltbl_data[9] = 'd';
    const auto ltbl = mech2::decode_ltbl(ltbl_data);
    assert(ltbl.table_id == 2);
    assert(ltbl.table_name == "standard");

    // 8. Synthetic GT (6 bytes payload, FUN_100252e0)
    std::vector<std::uint8_t> gt_data(68, 0);
    put16(gt_data, 0, 37);
    put16(gt_data, 2, 36);
    put16(gt_data, 16, 25);
    const auto gt = mech2::decode_gt(gt_data);
    assert(gt.intact_object_id == 37);
    assert(gt.destroyed_object_id == 36);
    assert(gt.hit_points == 25);

    // 9. Synthetic PTBL (64 + 2*28 = 120 bytes payload, FUN_100406a0)
    std::vector<std::uint8_t> ptbl_data(120, 0);
    ptbl_data[0] = 'b'; ptbl_data[1] = 'r'; ptbl_data[2] = 'i';
    ptbl_data[3] = 'd'; ptbl_data[4] = 'g'; ptbl_data[5] = 'e';
    put32(ptbl_data, 64 + 0, 1000);
    put32(ptbl_data, 64 + 4, 250);
    put32(ptbl_data, 64 + 8, -500);
    put32(ptbl_data, 64 + 28 + 0, 2000);
    put32(ptbl_data, 64 + 28 + 4, 500);
    put32(ptbl_data, 64 + 28 + 8, -1000);
    const auto ptbl = mech2::decode_ptbl(ptbl_data);
    assert(ptbl.name == "bridge");
    assert(ptbl.points.size() == 2);
    assert(ptbl.points[0].x == 1000.0f && ptbl.points[0].y == 250.0f && ptbl.points[0].z == -500.0f);
    assert(ptbl.points[1].x == 2000.0f && ptbl.points[1].y == 500.0f && ptbl.points[1].z == -1000.0f);

    // 10. Synthetic FTBL (16 + 3*12 = 52 bytes payload, FUN_10040760)
    std::vector<std::uint8_t> ftbl_data(52, 0);
    ftbl_data[0] = 'w'; ftbl_data[1] = 'e'; ftbl_data[2] = 'd'; ftbl_data[3] = 'g'; ftbl_data[4] = 'e';
    put32(ftbl_data, 16 + 0, -600);
    put32(ftbl_data, 16 + 4, -600);
    put32(ftbl_data, 16 + 8, 90 * 65536);
    const auto ftbl = mech2::decode_ftbl(ftbl_data);
    assert(ftbl.name == "wedge");
    assert(ftbl.slots.size() == 3);
    assert(ftbl.slots[0].offset_x == -600.0f && ftbl.slots[0].offset_z == -600.0f);
    assert(std::abs(ftbl.slots[0].angle_deg - 90.0f) < 1e-3f);

    // 11. Synthetic TerrainCollider quadtree subdivision (> 25 faces) & height sampling + raycast
    {
        mech2::Scene terrain_scene;
        mech2::SceneObject mountain;
        mountain.id = 1;
        mountain.raw_id = 1;
        mountain.raw_parent_id = -1;
        mountain.parent_id = -1;
        mountain.type = 5; // Terrain quadtree object type (FUN_1000ccc0)

        // Create a 6x6 grid of sloped quads (36 faces > 25 leaf threshold)
        // Height follows plane y = 0.25 * x + 0.5 * z + 100.0
        mech2::Mesh grid;
        const int nx = 6, nz = 6;
        for (int iz = 0; iz <= nz; ++iz) {
            for (int ix = 0; ix <= nx; ++ix) {
                const std::int32_t x = ix * 100;
                const std::int32_t z = iz * 100;
                const std::int32_t y = static_cast<std::int32_t>(0.25f * x + 0.5f * z + 100.0f);
                grid.vertices.push_back(mech2::Vertex{x, y, z, 0, 1, 0, 0, 0});
            }
        }
        for (int iz = 0; iz < nz; ++iz) {
            for (int ix = 0; ix < nx; ++ix) {
                const auto v00 = static_cast<std::uint16_t>(iz * (nx + 1) + ix);
                const auto v10 = static_cast<std::uint16_t>(iz * (nx + 1) + ix + 1);
                const auto v11 = static_cast<std::uint16_t>((iz + 1) * (nx + 1) + ix + 1);
                const auto v01 = static_cast<std::uint16_t>((iz + 1) * (nx + 1) + ix);
                grid.faces.push_back(mkface({v00, v10, v11, v01}));
            }
        }
        mountain.meshes.push_back(std::move(grid));
        terrain_scene.objects.push_back(std::move(mountain));

        // Add a destructible GT building (intact ID 10, destroyed rubble ID 11, 20 HP)
        mech2::SceneObject intact_bldg;
        intact_bldg.id = 10; intact_bldg.raw_id = 10; intact_bldg.parent_id = -1; intact_bldg.raw_parent_id = -1;
        intact_bldg.type = 0; intact_bldg.flags = 0x200u; // FUN_100252e0 via FUN_10029490
        mech2::Mesh bmesh;
        bmesh.vertices = {
            {-20, 0, -20, 0, 1, 0, 0, 0}, {20, 0, -20, 0, 1, 0, 0, 0},
            {20, 50, 20, 0, 1, 0, 0, 0}, {-20, 50, 20, 0, 1, 0, 0, 0}
        };
        bmesh.faces.push_back(mkface({0, 1, 2, 3}));
        intact_bldg.meshes.push_back(bmesh);
        intact_bldg.local = mech2::math::make_transform({}, {250.0f, 0.0f, 250.0f});
        intact_bldg.world = intact_bldg.local;

        mech2::SceneObject rubble_bldg = intact_bldg;
        rubble_bldg.id = 11; rubble_bldg.raw_id = 11;
        rubble_bldg.flags = 0; rubble_bldg.hidden = true; // Hidden until destroyed

        terrain_scene.objects.push_back(intact_bldg);
        terrain_scene.objects.push_back(rubble_bldg);
        {
            mech2::SceneGroundTarget target;
            target.intact_object_id = target.raw_intact_id = 10;
            target.destroyed_object_id = target.raw_destroyed_id = 11;
            target.hit_points = 20;
            terrain_scene.ground_targets.push_back(target);
        }

        mech2::TerrainCollider tc;
        tc.build_from_scene(terrain_scene);
        assert(tc.faces().size() == 36);
        assert(tc.nodes().size() > 1 && "36 faces (> 25) must subdivide quadtree into child quadrants");

        // Sample height at (240, 320): expected y = 0.25*240 + 0.5*320 + 100 = 60 + 160 + 100 = 320
        const auto h = tc.sample_height(240.0f, 320.0f);
        assert(h.hit);
        assert(std::abs(h.ground_y - 320.0f) < 1e-2f);
        assert(h.normal.y > 0.8f);

        // Raycast straight down from (240, 500, 320): should hit at y = 320 (distance = 180)
        const auto rc = tc.raycast({240.0f, 500.0f, 320.0f}, {0.0f, -1.0f, 0.0f}, 1000.0f);
        assert(rc.hit);
        assert(std::abs(rc.ground_y - 320.0f) < 1e-2f);
        assert(std::abs(rc.distance - 180.0f) < 1e-2f);

        // Test BuildingCollider push-out and GT destruction state swap
        mech2::BuildingCollider bc;
        bc.build_from_scene(terrain_scene);
        assert(bc.obstacles().size() == 1);
        assert(bc.obstacles()[0].destructible);
        assert(bc.obstacles()[0].hit_points == 20.0f);

        // Mech inside building AABB [230..270, 230..270] gets pushed out
        const auto col = bc.resolve_sphere_collision({232.0f, 10.0f, 250.0f}, 5.0f, {10.0f, 0.0f, 0.0f});
        assert(col.collided);
        assert(col.resolved_position.x <= 225.01f);
        assert(col.resolved_velocity.x < 0.0f); // Reflected velocity

        // Hit building with 25 damage projectile -> destroys building & swaps 0x800 flag to rubble
        std::int32_t hit_id = -1;
        const bool hit = bc.apply_projectile_hit(
            {200.0f, 25.0f, 250.0f}, {300.0f, 25.0f, 250.0f}, 25.0f, &terrain_scene, &hit_id);
        assert(hit && hit_id == 10);
        assert(bc.obstacles()[0].destroyed);
        assert(terrain_scene.ground_targets[0].destroyed);
        assert(terrain_scene.objects[1].hidden); // Intact building now hidden
        assert(!terrain_scene.objects[2].hidden); // Rubble mesh now visible
    }

    // 12. Error handling on truncated payloads
    bool plnt_truncated_caught = false;
    try {
        std::vector<std::uint8_t> truncated(10, 0);
        mech2::decode_plnt(truncated);
    } catch (const std::runtime_error&) {
        plnt_truncated_caught = true;
    }
    assert(plnt_truncated_caught);

    std::cout << "All synthetic chunk & quadtree collision tests passed successfully.\n";
}

void test_corpus_bwd_terrain(const std::string& prj_path) {
    const auto prj = mech2::Project::load(prj_path);
    std::size_t plnt_count = 0;
    std::size_t clim_count = 0;
    std::size_t lite_count = 0;
    std::size_t hrzm_count = 0;
    std::size_t plnt_band_count = 0;
    std::size_t view_count = 0;
    std::size_t ltbl_count = 0;
    std::size_t ltbl_standard_count = 0;
    std::size_t ltbl_training_count = 0;
    std::size_t gt_count = 0;
    std::size_t ptbl_count = 0;
    std::size_t ftbl_count = 0;

    const mech2::Entry* amy_scn1 = nullptr;
    const mech2::Entry* prov_wld1 = nullptr;

    for (const auto& entry : prj.entries()) {
        if (entry.category == "BWD") {
            if (entry.filename == "AMY_SCN1.BWD") amy_scn1 = &entry;
            if (entry.filename == "PROVWLD1.BWD") prov_wld1 = &entry;
            const auto chunks = mech2::parse_bwd(prj.data(entry));
            for (const auto& chunk : chunks) {
                if (chunk.tag == "PLNT") {
                    const auto plnt = mech2::decode_plnt(chunk.payload);
                    // Validated bounds across all 55 mission world files
                    assert(plnt.gravity >= 0.59f && plnt.gravity <= 1.31f);
                    assert(plnt.atmospheric_density >= 300.0f && plnt.atmospheric_density <= 50000.0f);
                    assert(plnt.horizon_distance >= 1000.0f && plnt.horizon_distance <= 350000.0f);
                    assert(plnt.sky_color_index == 0);
                    assert(plnt.ground_color_index == 0);
                    assert(plnt.min_clip_distance >= 0.0f && plnt.min_clip_distance <= 40000.0f);
                    assert(plnt.max_clip_distance >= 0.0f && plnt.max_clip_distance <= 350000.0f);
                    assert(plnt.days_per_year == 365);
                    assert(plnt.day_length_ticks == 27000 || plnt.day_length_ticks == 270000);
                    assert(plnt.ambient_temperature >= -200 && plnt.ambient_temperature <= 40);

                    // Test simulation environment computation
                    const auto sim = mech2::compute_first_environment(plnt);
                    assert(sim.fog_distances[0] < sim.fog_distances[1]);
                    assert(sim.fog_distances[1] < sim.fog_distances[2]);
                    assert(sim.fog_distances[2] < sim.fog_distances[3]);
                    assert(std::abs(sim.earth_gravity - plnt.gravity) < 1e-3f);

                    if (plnt.hrzm_band) ++plnt_band_count;
                    ++plnt_count;
                } else if (chunk.tag == "CLIM") {
                    const auto clim = mech2::decode_clim(chunk.payload);
                    // Corpus CLIM chunks are zeroed placeholders
                    assert(clim.ambient_temperature == 0);
                    assert(clim.weather_flags == 0);
                    assert(clim.climate_type == 0);
                    assert(!clim.has_snow() && !clim.has_dust() && !clim.has_rain());
                    ++clim_count;
                } else if (chunk.tag == "LITE") {
                    const auto lite = mech2::decode_lite(chunk.payload);
                    // Validated directional bounds across all 55 mission world files
                    assert(lite.dir_x >= -4.9f && lite.dir_x <= 10.9f);
                    assert(lite.dir_y >= -0.7f && lite.dir_y <= 2.9f);
                    assert(lite.dir_z >= -0.6f && lite.dir_z <= 139.0f);
                    assert(lite.raw_ambient >= 0 && lite.raw_ambient <= 115);
                    assert(lite.diffuse_intensity >= -3.0f && lite.diffuse_intensity <= 7.7f);
                    ++lite_count;
                } else if (chunk.tag == "HRZM") {
                    const auto hrzm = mech2::decode_hrzm(chunk.payload);
                    assert(hrzm.horizon_mesh_id == 0);
                    assert(hrzm.height_offset >= 20.0f && hrzm.height_offset <= 450.0f);
                    assert(hrzm.rotation_scale == 1.0f);
                    ++hrzm_count;
                } else if (chunk.tag == "VIEW") {
                    const auto view = mech2::decode_view(chunk.payload);
                    assert(view.near_distance == 64.0f || view.near_distance == 0.0f);
                    assert(view.far_distance >= 30000.0f && view.far_distance <= 260000.0f);
                    ++view_count;
                } else if (chunk.tag == "LTBL") {
                    const auto ltbl = mech2::decode_ltbl(chunk.payload);
                    assert(ltbl.table_id == 2 || ltbl.table_id == 3);
                    assert(ltbl.table_name == "standard" || ltbl.table_name == "training");
                    if (ltbl.table_name == "standard") {
                        assert(ltbl.table_id == 2);
                        ++ltbl_standard_count;
                    } else if (ltbl.table_name == "training") {
                        assert(ltbl.table_id == 3);
                        ++ltbl_training_count;
                    }
                    ++ltbl_count;
                } else if (chunk.tag == "GT" && chunk.payload.size() >= 18) {
                    const auto gt = mech2::decode_gt(chunk.payload);
                    assert(gt.intact_object_id >= 0 && gt.destroyed_object_id >= -1);
                    assert(gt.hit_points >= 0);
                    ++gt_count;
                } else if (chunk.tag == "PTBL" && chunk.payload.size() >= 64) {
                    const auto ptbl = mech2::decode_ptbl(chunk.payload);
                    assert(!ptbl.name.empty());
                    assert(!ptbl.points.empty());
                    ++ptbl_count;
                } else if (chunk.tag == "FTBL" && chunk.payload.size() >= 16) {
                    const auto ftbl = mech2::decode_ftbl(chunk.payload);
                    assert(!ftbl.name.empty());
                    assert(!ftbl.slots.empty());
                    ++ftbl_count;
                }
            }
        }
    }

    // Verify TerrainCollider & BuildingCollider on real mission scenes (AMY_SCN1.BWD & PROVWLD1.BWD)
    assert(amy_scn1 != nullptr && prov_wld1 != nullptr);
    {
        auto amy_scene = mech2::load_world_scene(prj, *amy_scn1, 0);
        assert(!amy_scene.ground_targets.empty() && "AMY_SCN1 includes GT destructible targets");
        

        mech2::TerrainCollider amy_tc;
        amy_tc.build_from_scene(amy_scene);
        assert(!amy_tc.empty() && "AMY_SCN1 must extract object.type == 5 terrain quadtree faces");
        assert(amy_tc.nodes().size() > 1 && "AMY_SCN1 terrain quadtree must subdivide");

        // Sample height at the centroid of the first terrain face
        const auto& f0 = amy_tc.faces().front();
        float cx = 0.0f, cz = 0.0f;
        for (const auto& v : f0.vertices) {
            cx += v.x;
            cz += v.z;
        }
        cx /= static_cast<float>(f0.vertices.size());
        cz /= static_cast<float>(f0.vertices.size());
        const auto h_sample = amy_tc.sample_height(cx, cz);
        assert(h_sample.hit && std::isfinite(h_sample.ground_y));

        mech2::BuildingCollider amy_bc;
        amy_bc.build_from_scene(amy_scene);
        assert(!amy_bc.obstacles().empty());
    }
    {
        auto prov_scene = mech2::load_world_scene(prj, *prov_wld1, 0);
        mech2::TerrainCollider prov_tc;
        prov_tc.build_from_scene(prov_scene);
        assert(!prov_tc.empty() && "PROVWLD1 must extract object.type == 5 mountain terrain faces");
        assert(prov_tc.nodes().size() > 1);
    }

    std::cout << "Verified " << plnt_count << " PLNT, " << clim_count << " CLIM, "
              << lite_count << " LITE, " << hrzm_count << " HRZM, "
              << view_count << " VIEW, " << ltbl_count << " LTBL ("
              << ltbl_standard_count << " standard, " << ltbl_training_count << " training), "
              << gt_count << " GT, " << ptbl_count << " PTBL, " << ftbl_count << " FTBL chunks "
              << "across BWD corpus; " << plnt_band_count << " PLNT set the HRZM band flag.\n";

    assert(plnt_count == 55 && "Corpus must contain exactly 55 PLNT chunks");
    assert(clim_count == 55 && "Corpus must contain exactly 55 CLIM chunks");
    assert(lite_count == 55 && "Corpus must contain exactly 55 LITE chunks");
    assert(hrzm_count == 43 && "Corpus must contain exactly 43 HRZM chunks");
    assert(plnt_band_count == 54 && "54 PLNT chunks have payload +0x44 == 0 (DAT_10182504)");
    assert(view_count == 55 && "Corpus must contain exactly 55 VIEW chunks");
    assert(ltbl_count == 55 && "Corpus must contain exactly 55 LTBL chunks");
    assert(ltbl_standard_count == 53 && "Corpus must contain exactly 53 standard LTBL chunks");
    assert(ltbl_training_count == 2 && "Corpus must contain exactly 2 training LTBL chunks");
    assert(gt_count > 0 && "Corpus must contain GT destructible target chunks");
    assert(ptbl_count > 0 && "Corpus must contain PTBL path chunks");
    assert(ftbl_count > 0 && "Corpus must contain FTBL formation chunks");
}

} // namespace

int main(int argc, char* argv[]) {
    try {
        test_synthetic_chunks();

        if (argc > 1) {
            test_corpus_bwd_terrain(argv[1]);
        }
        std::cout << "All terrain tests passed successfully.\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Terrain test failed: " << e.what() << '\n';
        return 1;
    }
}
