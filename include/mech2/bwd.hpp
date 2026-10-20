#pragma once
#include "mech2/assets.hpp"
#include <functional>
#include <optional>

namespace mech2 {
struct BwdReference { std::int16_t id{}; std::string name; };
struct BwdWalkOptions {
    std::optional<std::filesystem::path> loose_directory;
    bool prefer_loose_files = false;
    std::size_t max_depth = 64, max_documents = 4096, max_chunks = 1000000;
    // The player's chosen chassis model: the first non-AI GPS unit loads this BWD
    // instead of the mission's own (the shell's mech choice).
    std::optional<std::string> player_model;
};
struct BwdSource {
    std::string name;
    const Entry* archive_entry{};
    std::filesystem::path loose_path;
    const std::vector<std::uint8_t>* written{}; // Project::loose_document
};
struct BwdWalkResult {
    std::size_t documents{}, chunks{}, archive_documents{}, loose_documents{}, max_depth{};
};
// Source references and all Chunk spans are borrowed only during the callback.
// A child is traversed immediately after its INCL/GPS callback (pre-order).
using BwdVisitor = std::function<void(const BwdSource&, const Chunk&, std::size_t depth)>;
BwdWalkResult walk_bwd(const Project&, const Entry&, const BwdWalkOptions&, const BwdVisitor&);
BwdWalkResult walk_bwd(const Project&, const BwdReference&, const BwdWalkOptions&, const BwdVisitor&);

// MW2SHELL.DLL FUN_10001d73: the shell writes userstar.bwd (star 0, the player's lance)
// and en01..05star.bwd (stars 1..5 at decreasing skill) before each mission.
struct ShellStarPilot { std::string mek; std::string pilot; };
[[nodiscard]] std::vector<std::uint8_t> native_shell_star(const Project& project,
    const std::vector<ShellStarPilot>& pilots, std::int32_t star, std::int32_t skill);
} // namespace mech2
