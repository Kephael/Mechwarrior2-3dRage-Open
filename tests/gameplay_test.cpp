#include "mech2/assets.hpp"
#include "mech2/bwd.hpp"
#include "mech2/gameplay.hpp"

#include <cassert>
#include <cmath>
#include <cstring>
#include <iostream>
#include <vector>

namespace {

void test_synthetic_3di() {
    // Truncated header
    const std::vector<std::uint8_t> short_hdr{1, 2, 3};
    bool caught = false;
    try { (void)mech2::parse_3di(short_hdr); }
    catch (const std::exception&) { caught = true; }
    assert(caught && "Short 3DI header must throw");

    // Synthetic 3DI: 2 tracks, 4 frames
    // track 0: joint 1, type 1 (translation) -> values [10, 20, 30, 40]
    // track 1: joint 2, type 3 (rotation) -> values [0, 65536, 131072, -65536] -> [0.0, 1.0, 2.0, -1.0] deg
    std::vector<std::uint8_t> data;
    auto put32 = [&](std::int32_t val) {
        for (int i = 0; i < 4; ++i)
            data.push_back(static_cast<std::uint8_t>((val >> (i * 8)) & 0xff));
    };

    put32(2); // num_tracks
    put32(4); // num_frames
    // track 0
    put32(1); // joint_id
    put32(1); // track_type (linear)
    put32(10); put32(20); put32(30); put32(40);
    // track 1
    put32(2); // joint_id
    put32(3); // track_type (rotation)
    put32(0); put32(65536); put32(131072); put32(-65536);

    const auto anim = mech2::parse_3di(data);
    assert(anim.track_count == 2);
    assert(anim.frame_count == 4);
    assert(anim.tracks.size() == 2);
    assert(anim.tracks[0].joint_id == 1);
    assert(anim.tracks[0].track_type == 1);
    assert(anim.tracks[0].values.size() == 4);
    assert(anim.tracks[0].values[0] == 10.0f);
    assert(anim.tracks[0].values[3] == 40.0f);

    assert(anim.tracks[1].joint_id == 2);
    assert(anim.tracks[1].track_type == 3);
    assert(std::abs(anim.tracks[1].values[0] - 0.0f) < 1e-4f);
    assert(std::abs(anim.tracks[1].values[1] - 1.0f) < 1e-4f);
    assert(std::abs(anim.tracks[1].values[2] - 2.0f) < 1e-4f);
    assert(std::abs(anim.tracks[1].values[3] - (-1.0f)) < 1e-4f);
}

void test_synthetic_cpit() {
    // Truncated CPIT
    const std::vector<std::uint8_t> short_cpit(100, 0);
    bool caught = false;
    try { (void)mech2::decode_cpit(short_cpit); }
    catch (const std::exception&) { caught = true; }
    assert(caught && "Short CPIT must throw");

    // Synthetic CPIT: 164 bytes
    std::vector<std::uint8_t> data(164, 0);
    // Viewport 0: x=10, y=20, w=300, h=200
    auto put16 = [&](std::size_t offset, std::int16_t val) {
        data[offset] = static_cast<std::uint8_t>(val & 0xff);
        data[offset + 1] = static_cast<std::uint8_t>((val >> 8) & 0xff);
    };
    put16(0, 10); put16(2, 20); put16(4, 300); put16(6, 200);
    // Instrument 0: x=15, y=25, w=50, h=40 (offset 40)
    put16(40, 15); put16(42, 25); put16(44, 50); put16(46, 40);
    // Crosshair at offset 160: (320, 240)
    put16(160, 320); put16(162, 240);

    const auto cpit = mech2::decode_cpit(data);
    assert(cpit.viewports[0].x == 10);
    assert(cpit.viewports[0].y == 20);
    assert(cpit.viewports[0].width == 300);
    assert(cpit.viewports[0].height == 200);
    assert(cpit.instruments[0].x == 15);
    assert(cpit.instruments[0].y == 25);
    assert(cpit.instruments[0].width == 50);
    assert(cpit.instruments[0].height == 40);
    assert(cpit.crosshair_x == 320);
    assert(cpit.crosshair_y == 240);
}

void test_synthetic_hud() {
    // Truncated HUD
    const std::vector<std::uint8_t> short_hud(200, 0);
    bool caught = false;
    try { (void)mech2::decode_hud(short_hud); }
    catch (const std::exception&) { caught = true; }
    assert(caught && "Short HUD must throw");

    // Synthetic HUD: 292 bytes
    std::vector<std::uint8_t> data(292, 0);
    auto put32 = [&](std::size_t offset, std::int32_t val) {
        for (int i = 0; i < 4; ++i)
            data[offset + i] = static_cast<std::uint8_t>((val >> (i * 8)) & 0xff);
    };
    // Zone 0: CT Front: x=15, y=10, w=10, h=6 (offset 52)
    put32(52, 15); put32(56, 10); put32(60, 10); put32(64, 6);

    const auto hud = mech2::decode_hud(data);
    assert(hud.zones[0].x == 15);
    assert(hud.zones[0].y == 10);
    assert(hud.zones[0].width == 10);
    assert(hud.zones[0].height == 6);
}

void test_synthetic_mgeo() {
    // Truncated MGEO
    const std::vector<std::uint8_t> short_mgeo(20, 0);
    bool caught = false;
    try { (void)mech2::decode_mgeo(short_mgeo); }
    catch (const std::exception&) { caught = true; }
    assert(caught && "Short MGEO must throw");

    // Synthetic MGEO: 28 bytes
    std::vector<std::uint8_t> data(28, 0);
    auto put32 = [&](std::size_t offset, std::int32_t val) {
        for (int i = 0; i < 4; ++i)
            data[offset + i] = static_cast<std::uint8_t>((val >> (i * 8)) & 0xff);
    };
    put32(0, 750);      // ground clearance (legacy mass alias)
    put32(4, 5000);     // max forward speed
    put32(8, -5000);    // max reverse speed
    put32(12, 100);     // turn rate
    put32(16, 200);     // torso twist rate
    put32(20, 5898240); // 90 degrees (5898240 / 65536)
    put32(24, 400);     // collision radius (legacy armor_points alias)

    const auto phys = mech2::decode_mgeo(data);
    assert(phys.mass == 750);
    assert(phys.ground_clearance == 750);
    assert(phys.max_forward_speed == 5000);
    assert(phys.max_reverse_speed == -5000);
    assert(std::abs(phys.torso_twist_limit_deg - 90.0) < 1e-4);
    assert(phys.armor_points == 400);
    assert(phys.collision_radius == 400);
}

void test_synthetic_navp() {
    // Truncated NAVP
    const std::vector<std::uint8_t> short_navp(20, 0);
    bool caught = false;
    try { (void)mech2::parse_navp(short_navp); }
    catch (const std::exception&) { caught = true; }
    assert(caught && "Short NAVP must throw");

    // Synthetic NAVP: 36 bytes payload
    std::vector<std::uint8_t> data(48, 0);
    auto put32 = [&](std::size_t offset, std::int32_t val) {
        for (int i = 0; i < 4; ++i)
            data[offset + i] = static_cast<std::uint8_t>((val >> (i * 8)) & 0xff);
    };
    auto put16 = [&](std::size_t offset, std::int16_t val) {
        data[offset] = static_cast<std::uint8_t>(val & 0xff);
        data[offset + 1] = static_cast<std::uint8_t>((val >> 8) & 0xff);
    };
    put32(0, 1000); put32(4, 200); put32(8, 3000);
    put32(12, 2949120); // 45.0 degrees (2949120 / 65536)
    put16(16, 1);       // type
    put16(20, 0);       // flags
    put16(24, 5);       // radius = 5 * 100.0 = 500.0
    const char name[] = "NAV ALPHA";
    std::memcpy(&data[28], name, sizeof(name));

    const auto nav = mech2::parse_navp(data);
    assert(nav.x == 1000);
    assert(nav.y == 200);
    assert(nav.z == 3000);
    assert(std::abs(nav.yaw_deg - 45.0) < 1e-4);
    assert(nav.type == 1);
    assert(nav.radius == 500.0);
    assert(nav.name == "NAV ALPHA");
}

void test_corpus(const std::string& prj_path) {
    const auto project = mech2::Project::load(prj_path);
    std::size_t anim_count = 0, cpit_count = 0, hud_count = 0, mgeo_count = 0;

    for (const auto& entry : project.entries()) {
        const auto data = project.data(entry);
        if (entry.category == "ANIM") {
            const auto anim = mech2::parse_3di(data);
            assert(anim.track_count > 0);
            assert(anim.frame_count > 0);
            assert(anim.tracks.size() == static_cast<std::size_t>(anim.track_count));
            for (const auto& track : anim.tracks) {
                assert(track.values.size() == static_cast<std::size_t>(anim.frame_count));
            }
            ++anim_count;
        } else if (entry.category == "CPIT") {
            const auto cpit = mech2::decode_cpit(data);
            (void)cpit;
            ++cpit_count;
        } else if (entry.category == "HUD") {
            const auto hud = mech2::decode_hud(data);
            for (std::size_t i = 0; i < 15; ++i) {
                // Zone percentages must be 0..100
                assert(hud.zones[i].x >= 0 && hud.zones[i].x <= 100);
                assert(hud.zones[i].y >= 0 && hud.zones[i].y <= 100);
                assert(hud.zones[i].width >= 0 && hud.zones[i].width <= 100);
                assert(hud.zones[i].height >= 0 && hud.zones[i].height <= 100);
            }
            ++hud_count;
        } else if (entry.category == "MGEO") {
            const auto phys = mech2::decode_mgeo(data);
            assert(phys.mass >= 0);
            assert(phys.torso_twist_limit_deg >= 0.0);
            assert(phys.collision_radius > 0);
            if (entry.filename == "TIMBRWLF.MGI") {
                assert(phys.collision_radius == 545);
            } else if (entry.filename == "DIREWOLF.MGI") {
                assert(phys.collision_radius == 650);
            }
            ++mgeo_count;
        }
    }

    assert(anim_count == 38 && "Corpus must contain exactly 38 ANIM entries");
    assert(cpit_count == 1 && "Corpus must contain exactly 1 CPIT entry");
    assert(hud_count == 20 && "Corpus must contain exactly 20 HUD entries");
    assert(mgeo_count == 55 && "Corpus must contain exactly 55 MGEO entries");

    // Test NAVP parsing across corpus BWD files
    std::size_t navp_chunks = 0;
    for (const auto& entry : project.entries()) {
        if (entry.category != "BWD") continue;
        for (const auto& chunk : mech2::parse_bwd(project.data(entry))) {
            if (chunk.tag == "NAVP") {
                const auto nav = mech2::parse_navp(chunk.payload);
                (void)nav;
                ++navp_chunks;
            }
        }
    }

    std::cout << "Verified original gameplay assets from " << prj_path << ":\n"
              << "  " << anim_count << " ANIM .3DI animation files\n"
              << "  " << cpit_count << " CPIT cockpit layout files\n"
              << "  " << hud_count << " HUD paperdoll damage diagrams\n"
              << "  " << mgeo_count << " MGEO mech physics parameter files\n"
              << "  " << navp_chunks << " NAVP mission navigation points\n";
}

} // namespace

int main(int argc, char** argv) {
    try {
        test_synthetic_3di();
        test_synthetic_cpit();
        test_synthetic_hud();
        test_synthetic_mgeo();
        test_synthetic_navp();
        std::cout << "All synthetic gameplay tests passed\n";

        if (argc >= 2) {
            test_corpus(argv[1]);
        }
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
