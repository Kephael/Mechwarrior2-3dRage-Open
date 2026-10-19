#include "mech2/chassis.hpp"

#include "mech2/bwd.hpp"
#include "mech2/hud2d.hpp"

#include <algorithm>
#include <bit>
#include <stdexcept>

namespace mech2 {
namespace {
[[noreturn]] void fail(const std::string& message) {
    throw std::runtime_error("mech chassis: " + message);
}
std::string upper(std::string text) {
    for (auto& c : text) if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    return text;
}
template <class Predicate>
const Entry* unique_entry(const Project& project, Predicate matches, std::string description) {
    const Entry* result = nullptr;
    for (const auto& entry : project.entries()) {
        if (!matches(entry)) continue;
        if (result) fail("ambiguous " + description);
        result = &entry;
    }
    if (!result) fail("missing " + description);
    return result;
}
const Entry& geometry_reference(const Project& project, std::span<const std::uint8_t> payload) {
    if (payload.size() < 2) fail("truncated MGDF selector");
    const auto raw = static_cast<std::uint16_t>(payload[0] | (std::uint16_t(payload[1]) << 8));
    const auto selector = std::bit_cast<std::int16_t>(raw);
    std::uint16_t id = raw;
    if (selector == -1) {
        // The original helper copies twelve bytes even from ten-byte names.
        // Bound the copy to this chunk rather than reading into the next one.
        std::string name;
        for (const auto c : payload.subspan(2, std::min<std::size_t>(12, payload.size() - 2))) {
            if (!c) break;
            name += static_cast<char>(c);
        }
        if (name.empty()) fail("empty named MGDF reference");
        const auto* table_entry = unique_entry(project, [](const Entry& e) {
            return e.category == "TABL" && e.id == 5;
        }, "MGDTABLE (TABL:5)");
        const auto table = parse_tabl_directory(project.data(*table_entry));
        const auto resolved = table.find(name);
        if (!resolved) fail("MGDF name not in MGDTABLE: " + name);
        id = *resolved;
    } else if (selector < 0) {
        fail("unsupported external MGDF selector " + std::to_string(selector));
    }
    return *unique_entry(project, [id](const Entry& e) {
        return e.category == "MGEO" && e.id == id;
    }, "MGEO:" + std::to_string(id));
}
} // namespace

ChassisPhysicsBinding load_chassis_physics(const Project& project, const Entry& model) {
    if (model.category != "BWD") fail("model must be a BWD resource");
    const Entry* parameters = nullptr;
    walk_bwd(project, model, {}, [&](const BwdSource&, const Chunk& chunk, std::size_t) {
        if (chunk.tag != "MGDF") return;
        const auto& resolved = geometry_reference(project, chunk.payload);
        if (parameters && parameters != &resolved) fail("conflicting MGDF references in " + model.filename);
        parameters = &resolved;
    });
    if (!parameters) fail("no MGDF reference in " + model.filename);
    return {&model, parameters, decode_mgeo(project.data(*parameters))};
}

ChassisPhysicsBinding load_mech_chassis(const Project& project, const Entry& mek) {
    if (mek.category != "MEK") fail("loadout must be a MEK resource");
    const auto name = upper(mek.filename.empty() ? mek.name : mek.filename);
    if (name.size() < 3) fail("loadout name has no three-letter chassis prefix");
    const auto prefix = name.substr(0, 3);
    const auto* table_entry = unique_entry(project, [](const Entry& e) {
        return e.category == "MTAB" && upper(e.filename) == "MECH.MTB";
    }, "MECH.MTB chassis table");
    const auto table = parse_mtab_table(project.data(*table_entry));
    const MtabRecord* chassis = nullptr;
    for (const auto& record : table.records) {
        if (upper(record.code3) != prefix) continue;
        if (chassis) fail("ambiguous chassis prefix " + prefix);
        chassis = &record;
    }
    if (!chassis) fail("loadout prefix not in MECH.MTB: " + prefix);
    if (chassis->internal_name.empty()) fail("empty chassis model name for " + prefix);
    const auto model_name = upper(chassis->internal_name);
    const auto* model = unique_entry(project, [&](const Entry& e) {
        return e.category == "BWD" && (upper(e.name) == model_name ||
                                       upper(e.filename) == model_name + ".BWD");
    }, "chassis model " + model_name);
    return load_chassis_physics(project, *model);
}

} // namespace mech2
