#include "mech2/assets.hpp"
#include "mech2/bwd.hpp"
#include "mech2/terrain.hpp"

#include <cassert>
#include <cmath>
#include <iostream>
#include <vector>

namespace {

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
    put32(plnt_data, 12, 2400);   // atmosphere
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
    assert(plnt.ground_color_index == 0);
    assert(plnt.day_length_ticks == 27000);
    assert(plnt.ambient_temperature == 25);
    assert(plnt.horizon_distance == 5000.0f);
    assert(plnt.max_clip_distance == 20000.0f);
    assert(plnt.min_clip_distance == 1000.0f);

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
    put16(lite_data, 20, 30);     // raw ambient = 30 -> 0.30 intensity
    put32(lite_data, 24, 52428);  // raw diffuse = 52428 -> 0.8 intensity
    const auto lite = mech2::decode_lite(lite_data);
    assert(std::abs(lite.dir_x - 0.5f) < 1e-4f);
    assert(std::abs(lite.dir_y - 1.0f) < 1e-4f);
    assert(std::abs(lite.dir_z - 0.0f) < 1e-4f);
    assert(std::abs(lite.ambient_intensity - 0.30f) < 1e-4f);
    assert(std::abs(lite.diffuse_intensity - 0.80f) < 1e-3f);
    assert(lite.raw_ambient == 30);
    assert(lite.raw_diffuse == 52428);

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
    put16(view_data, 0, 64);      // camera object ID 64
    put16(view_data, 2, 0);       // viewport index 0
    put32(view_data, 4, 80000);   // view distance 80000
    const auto view = mech2::decode_view(view_data);
    assert(view.camera_object_id == 64);
    assert(view.viewport_index == 0);
    assert(view.view_distance == 80000.0f);

    // 7. Synthetic LTBL (16 bytes payload)
    std::vector<std::uint8_t> ltbl_data(16, 0);
    put16(ltbl_data, 0, 2);
    ltbl_data[2] = 's'; ltbl_data[3] = 't'; ltbl_data[4] = 'a'; ltbl_data[5] = 'n';
    ltbl_data[6] = 'd'; ltbl_data[7] = 'a'; ltbl_data[8] = 'r'; ltbl_data[9] = 'd';
    const auto ltbl = mech2::decode_ltbl(ltbl_data);
    assert(ltbl.table_id == 2);
    assert(ltbl.table_name == "standard");

    // 8. Error handling on truncated payloads
    bool plnt_truncated_caught = false;
    try {
        std::vector<std::uint8_t> truncated(10, 0);
        mech2::decode_plnt(truncated);
    } catch (const std::runtime_error&) {
        plnt_truncated_caught = true;
    }
    assert(plnt_truncated_caught);

    std::cout << "All synthetic chunk tests passed successfully.\n";
}

void test_corpus_bwd_terrain(const std::string& prj_path) {
    const auto prj = mech2::Project::load(prj_path);
    std::size_t plnt_count = 0;
    std::size_t clim_count = 0;
    std::size_t lite_count = 0;
    std::size_t hrzm_count = 0;
    std::size_t view_count = 0;
    std::size_t ltbl_count = 0;
    std::size_t ltbl_standard_count = 0;
    std::size_t ltbl_training_count = 0;

    for (const auto& entry : prj.entries()) {
        if (entry.category == "BWD") {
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
                    assert(view.camera_object_id == 64 || view.camera_object_id == 0);
                    assert(view.viewport_index == 0);
                    assert(view.view_distance >= 30000.0f && view.view_distance <= 260000.0f);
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
                }
            }
        }
    }

    std::cout << "Verified " << plnt_count << " PLNT, " << clim_count << " CLIM, "
              << lite_count << " LITE, " << hrzm_count << " HRZM, "
              << view_count << " VIEW, " << ltbl_count << " LTBL chunks ("
              << ltbl_standard_count << " standard, " << ltbl_training_count << " training) "
              << "across BWD corpus.\n";

    assert(plnt_count == 55 && "Corpus must contain exactly 55 PLNT chunks");
    assert(clim_count == 55 && "Corpus must contain exactly 55 CLIM chunks");
    assert(lite_count == 55 && "Corpus must contain exactly 55 LITE chunks");
    assert(hrzm_count == 43 && "Corpus must contain exactly 43 HRZM chunks");
    assert(view_count == 55 && "Corpus must contain exactly 55 VIEW chunks");
    assert(ltbl_count == 55 && "Corpus must contain exactly 55 LTBL chunks");
    assert(ltbl_standard_count == 53 && "Corpus must contain exactly 53 standard LTBL chunks");
    assert(ltbl_training_count == 2 && "Corpus must contain exactly 2 training LTBL chunks");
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
