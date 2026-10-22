#include "mech2/assets.hpp"
#include "mech2/weapons.hpp"

#include <cassert>
#include <iostream>
#include <string>
#include <vector>

namespace {

void test_weapon_catalog() {
    const auto& catalog = mech2::get_standard_weapon_catalog();
    assert(catalog.size() == 31 && "Standard weapon catalog must contain exactly 31 weapons matching MW2.DLL");

    // Weapon 0: LRM 20
    const auto* lrm20 = mech2::find_weapon_by_id(0);
    assert(lrm20 != nullptr);
    assert(lrm20->damage == 2.0f);
    assert(lrm20->heat == 0.60f);
    assert(lrm20->ammo_per_ton == 6);
    assert(lrm20->type == mech2::WeaponType::Missile);

    // Weapon 10: Machine Gun
    const auto* mgun = mech2::find_weapon_by_id(10);
    assert(mgun != nullptr);
    assert(mgun->damage == 1.0f);
    assert(mgun->ammo_per_ton == 200);
    assert(mgun->type == mech2::WeaponType::Ballistic);

    // Weapon 11: Gauss Rifle
    const auto* gauss = mech2::find_weapon_by_id(11);
    assert(gauss != nullptr);
    assert(gauss->damage == 18.0f);
    assert(gauss->heat == 0.50f);
    assert(gauss->ammo_per_ton == 8);
    assert(gauss->type == mech2::WeaponType::Ballistic);

    // Weapon 21: PPC
    const auto* ppc = mech2::find_weapon_by_id(21);
    assert(ppc != nullptr);
    assert(ppc->damage == 17.0f);
    assert(ppc->heat == 12.50f);
    assert(ppc->recycle_time == 452.0f / 181.0f);
    assert(ppc->long_range == 1200);
    assert(ppc->type == mech2::WeaponType::Energy);

    // Weapon 23: Medium Laser
    const auto* mlaser = mech2::find_weapon_by_id(23);
    assert(mlaser != nullptr);
    assert(mlaser->damage == 5.0f);
    assert(mlaser->heat == 2.50f);

    // Test find_weapon_by_id with raw critical slot item instance IDs (e.g. 2101, 2302)
    assert(mech2::find_weapon_by_id(2101) == ppc);
    assert(mech2::find_weapon_by_id(2302) == mlaser);
    assert(mech2::find_weapon_by_id(1101) == gauss);
    assert(mech2::find_weapon_by_id(9999) == nullptr);

    // Test find_weapon_by_name with exact names, MW2.DLL internal names, and common aliases
    assert(mech2::find_weapon_by_name("PPC") == ppc);
    assert(mech2::find_weapon_by_name("ER PPC") == ppc);
    assert(mech2::find_weapon_by_name("ppc") == ppc);
    assert(mech2::find_weapon_by_name("Gauss Rifle") == gauss);
    assert(mech2::find_weapon_by_name("GAUSS") == gauss);
    assert(mech2::find_weapon_by_name("gauss") == gauss);
    assert(mech2::find_weapon_by_name("LRM 20") == lrm20);
    assert(mech2::find_weapon_by_name("LRM20") == lrm20);
    assert(mech2::find_weapon_by_name("Medium Laser") == mlaser);
    assert(mech2::find_weapon_by_name("MLASER") == mlaser);
    assert(mech2::find_weapon_by_name("ER Medium Laser") == mlaser);
    assert(mech2::find_weapon_by_name("UnknownWeapon") == nullptr);
}

void test_synthetic_mek() {
    // 1. Minimal header payload (64 bytes)
    {
        std::vector<std::uint8_t> data(64, 0);
        auto put32 = [&](std::size_t offset, std::int32_t val) {
            for (int i = 0; i < 4; ++i)
                data[offset + i] = static_cast<std::uint8_t>((val >> (i * 8)) & 0xff);
        };

        put32(0, 75);  // 75 tons
        put32(4, 5);   // 5 walk MP
        put32(8, 0);   // 0 jump jets
        put32(12, 32); // 32 heat sinks
        put32(16, 10); // Ten weapon pairs declared, none present.

        const auto loadout = mech2::decode_mek(data);
        assert(loadout.tonnage == 75);
        assert(loadout.walk_mp == 5);
        assert(loadout.jump_jets == 0);
        assert(loadout.heat_sinks == 32);
        assert(loadout.engine_rating == 75 * 5);
        assert(loadout.weapons.empty());
    }

    // 2. Full synthetic MEK with 8 zones and binding table (360 bytes)
    {
        std::vector<std::uint8_t> data(360, 0);
        auto put32 = [&](std::size_t offset, std::int32_t val) {
            for (int i = 0; i < 4; ++i)
                data[offset + i] = static_cast<std::uint8_t>((val >> (i * 8)) & 0xff);
        };
        auto put16 = [&](std::size_t offset, std::int16_t val) {
            data[offset] = static_cast<std::uint8_t>(val & 0xff);
            data[offset + 1] = static_cast<std::uint8_t>((val >> 8) & 0xff);
        };

        put32(0, 75);  // 75 tons
        put32(4, 5);   // 5 walk MP
        put32(8, 4);   // 4 jump jets
        put32(12, 32); // 32 heat sinks
        put32(16, 2);  // FUN_1003efc0: two weapon pairs, no ammo pairs.

        // Zone 0 (Head): front=9, rear=0, is=3
        put32(24 + 0 * 40, 9);
        put32(24 + 0 * 40 + 4, 0);
        put32(24 + 0 * 40 + 8, 3);

        // Zone 1 (Left Torso): front=25, rear=7, is=16
        // Contains Machine Gun #1 (item 1001) in critical slot 0
        put32(24 + 1 * 40, 25);
        put32(24 + 1 * 40 + 4, 7);
        put32(24 + 1 * 40 + 8, 16);
        put16(24 + 1 * 40 + 12, 1001);

        // Zone 2 (Center Torso): front=36, rear=9, is=23
        put32(24 + 2 * 40, 36);
        put32(24 + 2 * 40 + 4, 9);
        put32(24 + 2 * 40 + 8, 23);

        // Zone 3 (Right Torso): front=25, rear=7, is=16
        // Contains ER PPC #1 (item 2101) in critical slot 0 and 1
        put32(24 + 3 * 40, 25);
        put32(24 + 3 * 40 + 4, 7);
        put32(24 + 3 * 40 + 8, 16);
        put16(24 + 3 * 40 + 12, 2101);
        put16(24 + 3 * 40 + 14, 2101);

        // Zone 4 (Left Arm): front=24, rear=0, is=12
        put32(24 + 4 * 40, 24);
        put32(24 + 4 * 40 + 8, 12);

        // Zone 5 (Right Arm): front=24, rear=0, is=12
        put32(24 + 5 * 40, 24);
        put32(24 + 5 * 40 + 8, 12);

        // Zone 6 (Left Leg): front=32, rear=0, is=16
        put32(24 + 6 * 40, 32);
        put32(24 + 6 * 40 + 8, 16);

        // Zone 7 (Right Leg): front=32, rear=0, is=16
        put32(24 + 7 * 40, 32);
        put32(24 + 7 * 40 + 8, 16);

        // Binding table at offset 344:
        // Entry 1: item 2101 (ER PPC), target -1
        // Entry 2: item 1001 (Machine Gun), target -1
        put32(344, 2101);
        put32(348, -1);
        put32(352, 1001);
        put32(356, -1);

        const auto loadout = mech2::decode_mek(data);
        assert(loadout.tonnage == 75);
        assert(loadout.jump_jets == 4);
        assert(loadout.engine_rating == 375);

        // Verify 11 armor zones
        assert(loadout.armor[0] == 9);   // HD
        assert(loadout.armor[1] == 36);  // CT
        assert(loadout.armor[2] == 9);   // CTR
        assert(loadout.armor[3] == 25);  // LT
        assert(loadout.armor[4] == 7);   // LTR
        assert(loadout.armor[5] == 25);  // RT
        assert(loadout.armor[6] == 7);   // RTR
        assert(loadout.armor[7] == 24);  // LA
        assert(loadout.armor[8] == 24);  // RA
        assert(loadout.armor[9] == 32);  // LL
        assert(loadout.armor[10] == 32); // RL

        // Verify 8 internal structure zones
        assert(loadout.internal_structure[0] == 3);  // HD
        assert(loadout.internal_structure[1] == 23); // CT
        assert(loadout.internal_structure[2] == 16); // LT
        assert(loadout.internal_structure[3] == 16); // RT
        assert(loadout.internal_structure[4] == 12); // LA
        assert(loadout.internal_structure[5] == 12); // RA
        assert(loadout.internal_structure[6] == 16); // LL
        assert(loadout.internal_structure[7] == 16); // RL

        // Verify weapons
        assert(loadout.weapons.size() == 2);
        assert(loadout.weapons[0].weapon_id == 21); // PPC
        assert(loadout.weapons[0].location == 3);   // Right Torso (loc 3)
        assert(loadout.weapons[0].ammo_count == 0); // Energy weapon

        assert(loadout.weapons[1].weapon_id == 10); // MGun
        assert(loadout.weapons[1].location == 2);   // Left Torso (loc 2)
        assert(loadout.weapons[1].ammo_count == 0); // No ammo bins linked yet
    }

    // 3. FUN_1003efc0's table: header +16 weapon pairs with explicit +0x28 locations (BTM00STD's
    //    SRM 6 is [401, 0]; TUR01DRP's lasers carry 4/5/1/3/2), then header +20 ammo pairs bound
    //    by weapon item. Pairs beyond the counts are not read.
    {
        std::vector<std::uint8_t> data(344 + 8 * 6, 0);
        auto put32 = [&](std::size_t offset, std::int32_t val) {
            for (int i = 0; i < 4; ++i)
                data[offset + i] = static_cast<std::uint8_t>((val >> (i * 8)) & 0xff);
        };
        put32(0, 85); put32(4, 4);
        put32(16, 3); put32(20, 2);
        put32(344, 401);  put32(348, 0);   // SRM 6 in the head
        put32(352, 2201); put32(356, 1);   // ER Large Laser, native 1 = left torso
        put32(360, 1001); put32(364, -1);  // Machine gun with no slot: location falls back
        put32(368, 10401); put32(372, 401);  // SRM ammo bound to the SRM 6
        put32(376, 11001); put32(380, 9999); // A bin whose weapon is not in the table binds nothing
        put32(384, 2301); put32(388, -1);    // Past the counts: never read
        const auto loadout = mech2::decode_mek(data);
        assert(loadout.weapons.size() == 3);
        assert(loadout.weapons[0].weapon_id == 4 && loadout.weapons[0].location == 0);
        assert(loadout.weapons[1].weapon_id == 22 && loadout.weapons[1].location == 2); // LT in WeaponHardpoint numbering
        assert(mech2::native_weapon_location(loadout.weapons[1].location) == 1);
        assert(loadout.weapons[2].weapon_id == 10);
        assert(loadout.ammo_bindings.size() == 1 && loadout.ammo_bindings[0].instance_id == 10401);
        assert(loadout.weapons[0].ammo_count > 0 && loadout.weapons[2].ammo_count == 0);
    }
}

void test_corpus_meks(const std::string& prj_path) {
    const auto prj = mech2::Project::load(prj_path);
    std::size_t count = 0;

    bool found_tbr = false;
    bool found_drw = false;
    bool found_whk = false;
    bool found_bhm = false;

    for (const auto& entry : prj.entries()) {
        if (entry.category == "MEK") {
            const auto data = prj.data(entry);
            const auto loadout = mech2::decode_mek(data);
            assert(loadout.tonnage >= 0 && loadout.tonnage <= 10000);
            ++count;

            if (entry.name == "TBR00STD") {
                found_tbr = true;
                assert(loadout.tonnage == 75);
                assert(loadout.walk_mp == 5);
                assert(loadout.jump_jets == 0);
                assert(loadout.heat_sinks == 32);
                assert(loadout.engine_rating == 375);

                // Exact armor points: 230 total
                // HD:9, CT:36/9, LT:25/7, RT:25/7, LA:24, RA:24, LL:32, RL:32
                assert(loadout.armor[0] == 9);
                assert(loadout.armor[1] == 36);
                assert(loadout.armor[2] == 9);
                assert(loadout.armor[3] == 25);
                assert(loadout.armor[4] == 7);
                assert(loadout.armor[5] == 25);
                assert(loadout.armor[6] == 7);
                assert(loadout.armor[7] == 24);
                assert(loadout.armor[8] == 24);
                assert(loadout.armor[9] == 32);
                assert(loadout.armor[10] == 32);

                // Internal structure: 3, 23, 16, 16, 12, 12, 16, 16 (total 114)
                assert(loadout.internal_structure[0] == 3);
                assert(loadout.internal_structure[1] == 23);
                assert(loadout.internal_structure[2] == 16);
                assert(loadout.internal_structure[3] == 16);
                assert(loadout.internal_structure[4] == 12);
                assert(loadout.internal_structure[5] == 12);
                assert(loadout.internal_structure[6] == 16);
                assert(loadout.internal_structure[7] == 16);

                // 10 equipped weapons: 2x ERLL (22), 2x ERML (23), 1x ERSL (24), 1x MPL (26), 2x MGun (10), 2x LRM20 (0)
                assert(loadout.weapons.size() == 10);
                int lrm20_count = 0;
                int mgun_count = 0;
                for (const auto& w : loadout.weapons) {
                    if (w.weapon_id == 0) {
                        ++lrm20_count;
                        assert(w.ammo_count == 6); // 1 ton of LRM 20 ammo per launcher
                    } else if (w.weapon_id == 10) {
                        ++mgun_count;
                        assert(w.ammo_count == 200); // 1 ton of MGun ammo per launcher
                    }
                }
                assert(lrm20_count == 2);
                assert(mgun_count == 2);
            } else if (entry.name == "DRW00STD") {
                found_drw = true;
                assert(loadout.tonnage == 100);
                assert(loadout.walk_mp == 3);
                assert(loadout.heat_sinks == 38);
                assert(loadout.engine_rating == 300);

                // Exact armor points: 304 total
                // HD:9, CT:47/14, LT:32/10, RT:32/10, LA:34, RA:34, LL:41, RL:41
                assert(loadout.armor[0] == 9);
                assert(loadout.armor[1] == 47);
                assert(loadout.armor[2] == 14);
                assert(loadout.armor[3] == 32);
                assert(loadout.armor[4] == 10);
                assert(loadout.armor[5] == 32);
                assert(loadout.armor[6] == 10);
                assert(loadout.armor[7] == 34);
                assert(loadout.armor[8] == 34);
                assert(loadout.armor[9] == 41);
                assert(loadout.armor[10] == 41);

                // Internal structure: 3, 31, 21, 21, 17, 17, 21, 21
                assert(loadout.internal_structure[0] == 3);
                assert(loadout.internal_structure[1] == 31);
                assert(loadout.internal_structure[2] == 21);
                assert(loadout.internal_structure[3] == 21);
                assert(loadout.internal_structure[4] == 17);
                assert(loadout.internal_structure[5] == 17);
                assert(loadout.internal_structure[6] == 21);
                assert(loadout.internal_structure[7] == 21);

                // 10 equipped weapons: 4x MPL (26), 4x LPL (25), 1x uAC/5 (17), 1x LRM 10 (2)
                assert(loadout.weapons.size() == 10);
                for (const auto& w : loadout.weapons) {
                    if (w.weapon_id == 17) {
                        assert(w.ammo_count == 60); // 3 bins * 20 ammo/ton
                    } else if (w.weapon_id == 2) {
                        assert(w.ammo_count == 24); // 2 bins * 12 ammo/ton
                    }
                }
            } else if (entry.name == "WHK00STD") {
                found_whk = true;
                assert(loadout.tonnage == 85);
                assert(loadout.walk_mp == 4);
                assert(loadout.heat_sinks == 40);
                assert(loadout.engine_rating == 340);

                // Exact armor points: 259 total
                assert(loadout.armor[0] == 9);
                assert(loadout.armor[1] == 42);
                assert(loadout.armor[2] == 10);
                assert(loadout.armor[3] == 26);
                assert(loadout.armor[4] == 10);
                assert(loadout.armor[5] == 26);
                assert(loadout.armor[6] == 10);
                assert(loadout.armor[7] == 28);
                assert(loadout.armor[8] == 28);
                assert(loadout.armor[9] == 35);
                assert(loadout.armor[10] == 35);

                // 8 equipped weapons: 4x ER PPC (21), 2x LRM 10 (2), 1x ERSL (24), 1x SPL (27)
                assert(loadout.weapons.size() == 8);
                int ppc_count = 0;
                int lrm10_count = 0;
                for (const auto& w : loadout.weapons) {
                    if (w.weapon_id == 21) {
                        ++ppc_count;
                        assert(w.location == 4 || w.location == 5); // Arms
                    } else if (w.weapon_id == 2) {
                        ++lrm10_count;
                        assert(w.ammo_count == 12);
                    }
                }
                assert(ppc_count == 4);
                assert(lrm10_count == 2);
            } else if (entry.name == "BHM00STD") {
                found_bhm = true;
                assert(loadout.tonnage == 100);
                assert(loadout.walk_mp == 3);
                assert(loadout.jump_jets == 3);
                assert(loadout.heat_sinks == 20);
                assert(loadout.engine_rating == 300);

                // Exact armor points: 288 total
                // HD:9, CT:46/15, LT:27/14, RT:27/14, LA:32, RA:32, LL:36, RL:36
                assert(loadout.armor[0] == 9);
                assert(loadout.armor[1] == 46);
                assert(loadout.armor[2] == 15);
                assert(loadout.armor[3] == 27);
                assert(loadout.armor[4] == 14);
                assert(loadout.armor[5] == 27);
                assert(loadout.armor[6] == 14);
                assert(loadout.armor[7] == 32);
                assert(loadout.armor[8] == 32);
                assert(loadout.armor[9] == 36);
                assert(loadout.armor[10] == 36);

                // Internal structure: 3, 31, 21, 21, 17, 17, 21, 21
                assert(loadout.internal_structure[0] == 3);
                assert(loadout.internal_structure[1] == 31);
                assert(loadout.internal_structure[2] == 21);
                assert(loadout.internal_structure[3] == 21);
                assert(loadout.internal_structure[4] == 17);
                assert(loadout.internal_structure[5] == 17);
                assert(loadout.internal_structure[6] == 21);
                assert(loadout.internal_structure[7] == 21);

                // 5 equipped weapons: 2x Gauss (11), 2x LPL (25), 1x SPL (27)
                assert(loadout.weapons.size() == 5);
                int gauss_count = 0;
                for (const auto& w : loadout.weapons) {
                    if (w.weapon_id == 11) {
                        ++gauss_count;
                        assert(w.ammo_count == 16); // 2 bins * 8 rounds/ton = 16
                    }
                }
                assert(gauss_count == 2);
            }
        }
    }

    std::cout << "Verified " << count << " MEK files from project archive.\n";
    assert(count == 97 && "Corpus must contain 97 MEK entries");
    assert(found_tbr && "TBR00STD must be present in corpus");
    assert(found_drw && "DRW00STD must be present in corpus");
    assert(found_whk && "WHK00STD must be present in corpus");
    assert(found_bhm && "BHM00STD must be present in corpus");
}

} // namespace

int main(int argc, char* argv[]) {
    try {
        test_weapon_catalog();
        test_synthetic_mek();

        if (argc > 1) {
            test_corpus_meks(argv[1]);
        }
        std::cout << "All weapons tests passed successfully.\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Weapons test failed: " << e.what() << '\n';
        return 1;
    }
}
