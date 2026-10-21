#pragma once

#include <array>
#include <cstdint>
#include <optional>

namespace mech2 {

// FUN_10035940's codes, typed with CTRL, ALT and SHIFT held (key word high byte 7). Each is
// stored XORed with 0x1a (0x10184850..0x10184b8c) and compared against the end of the
// 15-character buffer at 0x1008df50.
enum class NativeCheat : std::uint8_t {
    Blorb,        // Invulnerability toggle (config +1)
    Lemmy,        // Invulnerable, unlimited ammo, heat tracking off, infinite jump fuel
    Cia,          // Unlimited ammo toggle (config +0)
    Coldmiser,    // Heat tracking toggle (config +4)
    Dei,          // "F E I F"
    Enolagay,     // The target is nuked (FUN_10044750)
    Flygirl,      // "Jumpjets" (DAT_1008de94, never read)
    Front,        // The rear view looks forward (DAT_1011cad0)
    Fuck,         // "Freebirth vulgarity will not be tolerated!"
    Gankem,       // The target is destroyed (FUN_10016690)
    Hangaround,   // Debug mode toggle (DAT_10184838)
    Icanthackit,  // Mission success (DAT_1017f5ac)
    Idkfa,        // "This ain't DOOM, Bub." and EJECT (0x3b)
    Lairdo,       // Enemies may target any non-friendly mover (DAT_1017ffa4)
    Meepmeep,     // The time compression key (CRACK_MODE, 0x92) works (DAT_1018483c)
    Michelin,     // Bounding spheres (DAT_10180b80, DAT_1017d78c)
    Mightymouse,  // Infinite jump jet fuel toggle (DAT_101808c8)
    Shit,         // As Fuck
    Tinkerbell,   // Free-eye camera (FUN_1002d070(2))
    Xray,         // X-ray vision (DAT_1018251c = 2)
    Zmak,         // Time expansion toggle (DAT_1017efb0)
};

class NativeCheatMatcher {
public:
    // FUN_100358d0 then FUN_10035900 for each code in FUN_10035940's order: a key word with
    // high byte 7 enters its low byte into the buffer; the first code ending the buffer wins.
    std::optional<NativeCheat> key(std::uint16_t word);

private:
    std::array<char, 15> buffer_{};
};

} // namespace mech2
