#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace mech2 {

class Project;

// The mech lab's 'Mech (0x100807f8.., MW2SHELL FUN_1001446c), loaded from a MEK image:
// a 0x18-byte header {tons, walk, jump jets, heat sinks, weapons, items}, eight 0x28-byte
// sections {front armor, rear armor, internal, 12 critical IDs (u16), count (s16)}, the
// weapons {id, -1}, the items {ammo id, weapon id} and a 0x32-byte name. Masses are in
// hundredths of a ton.
struct MechLabMech {
    std::int32_t tons{};
    std::string variant;                       // 0x100808f8: the MEK's name
    std::int32_t max_mass{};                   // 0x100809f8: tons * 100
    std::int32_t used_mass{};                  // 0x100809fc
    std::int32_t engine{};                     // 0x10080a04: engine table index, + 10000 for an XL
    std::int32_t rating{};                     // 0x10080a08
    std::int32_t engine_mass{};                // 0x10080a0c: halved for an XL
    std::int32_t gyro_mass{};                  // 0x10080a18: the rating rounded up to a whole ton
    std::int32_t cockpit_mass{300};            // 0x10080a1c
    std::int32_t heat_sink_kind{1};            // 0x10080a20: 1 single, 2 double
    std::int32_t heat_sink_mass{};             // 0x10080a24: past the ten free ones
    std::int32_t jump_jet_mass{};              // 0x10080a30
    bool endo_steel{};                         // 0x10080a38: a critical 8001
    std::int32_t internal_mass{};              // 0x10080a3c: tons * 10, halved with endo steel
    bool ferro_fibrous{};                      // 0x10080a44: a critical 9001
    std::int32_t armor_mass{};                 // 0x10080a48: points / 16 (19.2 ferro), to half tons
    std::int32_t armor_points{};               // 0x10080a50
    std::int32_t weapons_mass{};               // 0x10080a58
    std::int32_t ammo_mass{};                  // 0x10080a60: a ton per ammo item
    std::int32_t equipment_mass{};             // 0x10080a68
    std::int32_t walk{};                       // 0x10080a70: rating / tons
    std::int32_t run{};                        // 0x10080a74: (walk * 3 + 2) / 2
    std::int32_t jump_jets{};                  // 0x10080a78
    std::array<std::int32_t, 25> ammo{};       // 0x10080a7c: 10000 + weapon id * 100 + ton, -1 empty
    std::array<std::int32_t, 10> weapons{};    // 0x10080ae0: weapon type * 100 + instance, -1 empty
    std::array<std::array<std::int32_t, 12>, 8> criticals{}; // 0x10080b10
    // FUN_1001154b's heat sink count: (mass + 50) / 100 + 10.
    [[nodiscard]] std::int32_t heat_sinks() const noexcept { return (heat_sink_mass + 50) / 100 + 10; }
    // FUN_100107a4: tons of ammo for a weapon id.
    [[nodiscard]] std::int32_t ammo_tons(std::int32_t weapon) const noexcept;
};

// FUN_1001446c over a MEK image; nullopt when it is too short for its counts.
[[nodiscard]] std::optional<MechLabMech> load_mechlab_mech(std::span<const std::uint8_t> mek);

// The engine table (0x10081930, {rating, mass}) and the weapon table (0x10081ea8, stride
// 0x28: {mass, criticals, rounds per ton, name, ...}).
struct MechLabEngine { std::int32_t rating, mass; };
[[nodiscard]] const MechLabEngine* mechlab_engine(std::int32_t index) noexcept;
struct MechLabWeapon { std::int32_t mass, criticals, rounds_per_ton; const char* name; };
[[nodiscard]] const MechLabWeapon* mechlab_weapon(std::int32_t type) noexcept;

// FUN_10014e62: the 200 variant names for a chassis prefix. 0 is <prefix>00std; 1..99 the
// <prefix>NNstd MEKs in MW2.PRJ; 100..199 the mek\<prefix>NNusr.mek files.
[[nodiscard]] std::array<std::string, 200> mechlab_variants(const Project& project,
    const std::filesystem::path& user_directory, const std::string& prefix);
// FUN_10014253: a "std" variant from MW2.PRJ, any other from mek\<name>.mek (0x800 bytes).
[[nodiscard]] std::vector<std::uint8_t> mechlab_mek_bytes(const Project& project,
    const std::filesystem::path& user_directory, const std::string& variant);
// FUN_10015614: a MEK name's variant slot, (name[3] - '0') * 10 + name[4] - '0', + 100 when
// the suffix is not "std".
[[nodiscard]] std::int32_t mechlab_variant_index(const std::string& mek) noexcept;

} // namespace mech2
