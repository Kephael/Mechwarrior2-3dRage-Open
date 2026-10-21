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
// sections {front armor, rear armor, internal, 12 critical IDs (u16), count (s16), flag},
// the weapons {id, -1}, the items {ammo id, weapon id} and a 0x32-byte name. Masses are in
// hundredths of a ton.
//
// Item IDs: weapons type * 100 + n; MASC 5001..; actuators and fixed parts 5300..5999 (the
// section's 1 or 2 in the units); heat sinks 6001..; jump jets 7001..; endo steel 8001..8007;
// ferro-fibrous 9001..9007; ammo 10000 + weapon id * 100 + ton. A critical slot holds an
// item ID, 0 when free, -1 past the section's slots.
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
    std::int32_t heat_sink_kind{1};            // 0x10080a20: 1 single, 2 double (its criticals each)
    std::int32_t heat_sink_mass{};             // 0x10080a24: past the ten free ones
    std::int32_t heat_sink_items{-1};          // 0x10080a28: heat sinks needing criticals
    std::int32_t jump_jet_each{50};            // 0x10080a2c
    std::int32_t jump_jet_mass{};              // 0x10080a30
    bool endo_steel{};                         // 0x10080a38
    std::int32_t internal_mass{};              // 0x10080a3c: tons * 10, halved with endo steel
    bool ferro_fibrous{};                      // 0x10080a44
    std::int32_t armor_mass{};                 // 0x10080a48
    std::int32_t armor_points{};               // 0x10080a50: the "Factor" the mass buys
    std::int32_t armor_allocated{};            // 0x10080a54
    std::int32_t weapons_mass{};               // 0x10080a58
    std::int32_t ammo_mass{};                  // 0x10080a60: a ton per ammo item
    std::int32_t equipment_mass{};             // 0x10080a68: MASC
    std::int32_t walk{};                       // 0x10080a70: rating / tons
    std::int32_t run{};                        // 0x10080a74: (walk * 3 + 2) / 2
    std::int32_t jump_jets{};                  // 0x10080a78
    std::array<std::int32_t, 25> ammo{};       // 0x10080a7c, -1 empty
    std::array<std::int32_t, 10> weapons{};    // 0x10080ae0, -1 empty
    std::int32_t selected_weapon{};            // 0x10080b08: an id, or a type * 100 from the table
    std::int32_t section{};                    // 0x10080b0c: the armor and criticals section
    std::array<std::array<std::int32_t, 12>, 8> criticals{}; // 0x10080b10
    std::int32_t unassigned_count{};           // 0x10080c94
    struct Unassigned { std::int32_t item{-1}, criticals{}; };
    std::array<Unassigned, 78> unassigned{};   // 0x10080c98
    // 0x10080f08: per section {internal, maximum armor, front, rear (-1: none)}.
    struct Section { std::int32_t internal{}, max_armor{}, front{}, rear{-1}; };
    std::array<Section, 8> sections{};
    std::int32_t armor_cursor{};               // DAT_10082370: FUN_10010f84's round robin
    bool masc{};                               // 0x10080f88
    bool right_lower_arm{}, right_hand{}, left_lower_arm{}, left_hand{}; // 0x10080f8c..f98
    std::int32_t masc_items{};                 // 0x10080f9c: (max / 25 + 50) / 100

    // FUN_1001154b's heat sink count: (mass + 50) / 100 + 10.
    [[nodiscard]] std::int32_t heat_sinks() const noexcept { return (heat_sink_mass + 50) / 100 + 10; }
    // FUN_100107a4: tons of ammo for a weapon id.
    [[nodiscard]] std::int32_t ammo_tons(std::int32_t weapon) const noexcept;

    // The design operations (FUN_10015fb7's panels). Each recomputes what the original does.
    void faster();                             // FUN_10012a5e
    void slower();                             // FUN_10012b11
    void toggle_engine_type();                 // FUN_10012bd6: XL takes two criticals in each side torso
    void add_heat_sink();                      // FUN_10012dbb
    void remove_heat_sink();                   // FUN_10012de6
    void toggle_heat_sink_type();              // FUN_10012e1e
    void add_jump_jet();                       // FUN_10012d1c
    void remove_jump_jet();                    // FUN_10012d71
    void toggle_endo_steel();                  // FUN_10013030
    void toggle_ferro_fibrous();               // FUN_10012f26
    void add_armor();                          // FUN_10012ec3: half a ton
    void remove_armor();                       // FUN_10012eee
    void next_section();                       // FUN_100134f5
    void front_up();                           // FUN_100136d4
    void rear_up();                            // FUN_100137f2
    void front_down();                         // FUN_100137a7
    void rear_down();                          // FUN_100138a7
    // FUN_10013418 / FUN_10013484: a weapons-list id or a table type; true when the click
    // repeats the selection (the double click deletes or adds).
    bool select_weapon(std::int32_t id);
    void add_weapon();                         // FUN_10013156
    void add_ammo();                           // FUN_100132ad
    void remove_weapon();                      // FUN_10013232
    void remove_ammo();                        // FUN_10013367
    // FUN_100138f2 over 5000 (MASC), 0x1519/0x154b (right lower arm / hand), 0x151a/0x154c.
    void toggle_equipment(std::int32_t item);
    // FUN_1001364a: a slot of the current section to the unassigned list; false for the
    // fixed parts (5300..5999: "Selected critical can not be removed").
    bool unassign_slot(std::int32_t slot);
    // FUN_1001355d: an unassigned entry into the current section. "jump" for jump jets in
    // the head or arms, "full" when the section lacks room, "" on success.
    std::string assign(std::int32_t entry);

    // The critical machinery.
    std::int32_t take_item(std::int32_t item);                     // FUN_1001009d
    bool place(std::int32_t section, std::int32_t item, std::int32_t count); // FUN_1001013e
    void push_unassigned(std::int32_t item, std::int32_t count);   // FUN_100102ee
    void drop_unassigned(std::int32_t item);                       // FUN_10010224
    void unassign(std::int32_t item);                              // FUN_10010340
    void remove_item(std::int32_t item);                           // FUN_100103e0
    std::int32_t add_ammo_item(std::int32_t id);                   // FUN_100106ef
    void set_slot(std::int32_t section, std::int32_t slot, std::int32_t item); // FUN_100143e8
    void derive_engine();                      // FUN_10010dba
    void derive_jump_jets();                   // FUN_10010e5a
    void derive_weapons();                     // FUN_10010f16
    void derive_ammo();                        // FUN_100110e4
    void derive_armor();                       // FUN_10010f84
    void derive_heat_sinks();                  // FUN_10010cf4
    void derive_masses();                      // FUN_10010ef7: FUN_10010bd6, FUN_10010ca7
};

// FUN_1001446c over a MEK image; nullopt when it is too short for its counts.
[[nodiscard]] std::optional<MechLabMech> load_mechlab_mech(std::span<const std::uint8_t> mek);
// FUN_10013cdf's image: the MEK SAVE writes.
[[nodiscard]] std::vector<std::uint8_t> encode_mechlab_mech(const MechLabMech& mech);

// The engine table (0x10081930, {rating, mass, manufacturer}) and the weapon table.
struct MechLabEngine { std::int32_t rating, mass; const char* maker; };
[[nodiscard]] const MechLabEngine* mechlab_engine(std::int32_t index) noexcept;
struct MechLabWeapon {
    std::int32_t heat, damage, field_08, field_0c, field_10, range, mass, criticals, rounds_per_ton;
    const char* name;
};
[[nodiscard]] const MechLabWeapon* mechlab_weapon(std::int32_t type) noexcept;
// 0x10080590: the equipment names by ID / 50 (MASC .. Ferro-Fibrous); nullptr when unknown.
[[nodiscard]] const char* mechlab_item_name(std::int32_t item) noexcept;
// 0x100806a8: Head, Right Torso, Center Torso, Left Torso, Right Arm, Left Arm, Right Leg, Left Leg.
[[nodiscard]] const char* mechlab_section_name(std::int32_t section) noexcept;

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
