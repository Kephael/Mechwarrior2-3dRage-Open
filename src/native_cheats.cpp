#include "mech2/native_cheats.hpp"

#include <string_view>

namespace mech2 {

namespace {

// FUN_10035940's comparisons in order, decoded (each stored byte XOR 0x1a).
constexpr std::array<std::pair<std::string_view, NativeCheat>, 21> kCodes{{
    {"blorb", NativeCheat::Blorb}, {"lemmy", NativeCheat::Lemmy}, {"cia", NativeCheat::Cia},
    {"coldmiser", NativeCheat::Coldmiser}, {"dei", NativeCheat::Dei}, {"enolagay", NativeCheat::Enolagay},
    {"flygirl", NativeCheat::Flygirl}, {"front", NativeCheat::Front}, {"fuck", NativeCheat::Fuck},
    {"gankem", NativeCheat::Gankem}, {"hangaround", NativeCheat::Hangaround},
    {"icanthackit", NativeCheat::Icanthackit}, {"idkfa", NativeCheat::Idkfa}, {"lairdo", NativeCheat::Lairdo},
    {"meepmeep", NativeCheat::Meepmeep}, {"michelin", NativeCheat::Michelin},
    {"mightymouse", NativeCheat::Mightymouse}, {"shit", NativeCheat::Shit},
    {"tinkerbell", NativeCheat::Tinkerbell}, {"xray", NativeCheat::Xray}, {"zmak", NativeCheat::Zmak},
}};

} // namespace

std::optional<NativeCheat> NativeCheatMatcher::key(std::uint16_t word) {
    if ((word >> 8) != 7) return std::nullopt; // FUN_100358d0
    for (std::size_t i = 0; i + 1 < buffer_.size(); ++i) buffer_[i] = buffer_[i + 1];
    buffer_.back() = static_cast<char>(word & 0xff);
    for (const auto& [code, cheat] : kCodes) { // FUN_10035900: the code ends the buffer.
        if (code.size() > buffer_.size()) continue;
        if (std::string_view(buffer_.data() + buffer_.size() - code.size(), code.size()) == code) return cheat;
    }
    return std::nullopt;
}

} // namespace mech2
