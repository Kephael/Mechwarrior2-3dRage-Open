#include "mech2/assets.hpp"
#include "mech2/bwd.hpp"
#include "mech2/mission.hpp"

#include <cassert>
#include <iostream>
#include <vector>

namespace {

void test_synthetic_mission() {
    // Synthetic OBJL
    std::vector<std::uint8_t> objl_data = {
        'O', 'B', 'J', 'L',
        12, 0, 0, 0,
        36, 0, // target_id = 36
        1, 0   // type = 1 (Primary)
    };
    const auto obj = mech2::decode_objl(objl_data);
    assert(obj.target_id == 36);
    assert(obj.type == mech2::ObjectiveType::Primary);

    // Synthetic INIT
    std::vector<std::uint8_t> init_data(28, 0);
    init_data[0] = 'I'; init_data[1] = 'N'; init_data[2] = 'I'; init_data[3] = 'T';
    init_data[4] = 28;
    // time_limit = 300s at offset 8+8 = 16
    init_data[16] = 44; init_data[17] = 1; // 300 = 0x012c
    const auto init = mech2::decode_init(init_data);
    assert(init.time_limit_seconds == 300);

    // Synthetic SDSC
    std::vector<std::uint8_t> sdsc_data(72, 0);
    sdsc_data[0] = 'S'; sdsc_data[1] = 'D'; sdsc_data[2] = 'S'; sdsc_data[3] = 'C';
    sdsc_data[4] = 72;
    sdsc_data[8] = 1;   // group_id = 1
    sdsc_data[12] = 100; // skill = 100
    sdsc_data[16] = 2;  // active_count = 2
    sdsc_data[20] = 2;  // max_count = 2
    std::string m1 = "tbr00std";
    std::string m2 = "mdg00std";
    for (std::size_t i = 0; i < m1.size(); ++i) sdsc_data[24 + i] = static_cast<std::uint8_t>(m1[i]);
    for (std::size_t i = 0; i < m2.size(); ++i) sdsc_data[40 + i] = static_cast<std::uint8_t>(m2[i]);
    const auto sdsc = mech2::decode_sdsc(sdsc_data);
    assert(sdsc.group_id == 1);
    assert(sdsc.skill_level == 100);
    assert(sdsc.mech_loadouts.size() == 2);
    assert(sdsc.mech_loadouts[0] == "tbr00std");
    assert(sdsc.mech_loadouts[1] == "mdg00std");

    // Synthetic PDSC
    std::string briefing = "Planet: Mannedorf\nEnvironment: Canyon\n";
    std::vector<std::uint8_t> pdsc_data(12 + briefing.size(), 0);
    pdsc_data[0] = 'P'; pdsc_data[1] = 'D'; pdsc_data[2] = 'S'; pdsc_data[3] = 'C';
    pdsc_data[4] = static_cast<std::uint8_t>(pdsc_data.size());
    for (std::size_t i = 0; i < briefing.size(); ++i) pdsc_data[12 + i] = static_cast<std::uint8_t>(briefing[i]);
    const auto pdsc = mech2::decode_pdsc(pdsc_data);
    assert(pdsc.text == briefing);

    // Test MissionManager
    mech2::MissionManager mgr;
    mgr.init(init);
    mgr.add_objective(obj);
    assert(!mgr.is_success());
    assert(!mgr.is_failed());

    mgr.update(10.0f);
    assert(mgr.time_remaining() == 290.0f);

    mgr.complete_objective(36);
    assert(mgr.is_primary_complete());
    assert(mgr.is_success());
}

void test_corpus_mission_chunks(const std::string& prj_path) {
    const auto prj = mech2::Project::load(prj_path);
    std::size_t objl_count = 0;
    std::size_t init_count = 0;
    std::size_t sdsc_count = 0;
    std::size_t pdsc_count = 0;

    for (const auto& entry : prj.entries()) {
        if (entry.category == "BWD") {
            const auto chunks = mech2::parse_bwd(prj.data(entry));
            for (const auto& chunk : chunks) {
                if (chunk.tag == "OBJL") {
                    const auto obj = mech2::decode_objl(chunk.payload);
                    (void)obj;
                    ++objl_count;
                } else if (chunk.tag == "INIT") {
                    const auto init = mech2::decode_init(chunk.payload);
                    assert(init.time_limit_seconds >= -100000 && init.time_limit_seconds <= 100000);
                    ++init_count;
                } else if (chunk.tag == "SDSC") {
                    const auto sdsc = mech2::decode_sdsc(chunk.payload);
                    (void)sdsc;
                    ++sdsc_count;
                } else if (chunk.tag == "PDSC") {
                    const auto pdsc = mech2::decode_pdsc(chunk.payload);
                    (void)pdsc;
                    ++pdsc_count;
                }
            }
        }
    }

    std::cout << "Verified mission chunks across PRJ corpus: "
              << objl_count << " OBJL, "
              << init_count << " INIT, "
              << sdsc_count << " SDSC, "
              << pdsc_count << " PDSC.\n";

    assert(objl_count == 478 && "Corpus must contain 478 OBJL chunks");
    assert(init_count == 55 && "Corpus must contain 55 INIT chunks");
    assert(sdsc_count == 52 && "Corpus must contain 52 SDSC chunks");
    assert(pdsc_count == 10 && "Corpus must contain 10 PDSC chunks");
}

} // namespace

int main(int argc, char* argv[]) {
    try {
        test_synthetic_mission();

        if (argc > 1) {
            test_corpus_mission_chunks(argv[1]);
        }
        std::cout << "All mission tests passed successfully.\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Mission test failed: " << e.what() << '\n';
        return 1;
    }
}
