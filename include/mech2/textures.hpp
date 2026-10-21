#pragma once
#include "mech2/assets.hpp"
#include <array>
#include <cstdint>
#include <optional>

namespace mech2 {
struct BwdWalkOptions;
struct TextureBinding {
    std::int16_t group{-1};
    std::uint16_t frame{}, period{}, mode{};
    std::int16_t state{-2};
    std::uint32_t last_tick{0xffffffffu};
};

// Recovered bitmap-group state machine; CEL decoding remains separate.
class TextureTable {
public:
    static constexpr std::size_t capacity = 512, frames_per_group = 32;
    using Group = std::array<std::int16_t, frames_per_group>;
    TextureTable();                                       // FUN_1002c350
    void add_frame(int image, int group = -1);            // FUN_1002c210 (BMPJ)
    void bind(int binding, int group = -1);               // FUN_1002c2d0 (BMID)
    void set_period(int binding, std::uint16_t period);   // FUN_1002c450 (BSEC)
    void set_mode(int binding, std::uint16_t mode);       // FUN_1002c3c0 (BMEN)
    void advance(std::uint32_t tick);                     // FUN_1002c150
    std::optional<std::uint16_t> image_id(int binding) const; // FUN_1002c480
    const TextureBinding& binding(int id) const;
    const Group& group(int id) const;
    std::size_t binding_count() const noexcept;
    std::size_t group_count() const noexcept;
private:
    std::array<Group, capacity> groups_{};
    std::array<TextureBinding, capacity> bindings_{};
    int current_group_{};
    bool increment_pending_{}, last_added_group_animated_{};
};

// Reads BMPJ/BMID/BSEC/BMEN in stream order. INCL is explicitly unsupported.
TextureTable load_texture_table(const Project& project, const Entry& entry);
// Replays bitmap commands across the recovered INCL/GPS traversal order.
// Actor placement, geometry and gameplay commands remain outside this API.
TextureTable load_texture_table_recursive(const Project& project, const Entry& entry,
                                          const BwdWalkOptions& options);
} // namespace mech2
