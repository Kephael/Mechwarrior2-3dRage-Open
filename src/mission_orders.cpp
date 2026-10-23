#include "mech2/mission_orders.hpp"

#include <algorithm>
#include <cctype>
#include <stdexcept>

namespace mech2 {
namespace {

std::int32_t s32(std::span<const std::uint8_t> b, std::size_t at) {
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(b[at]) |
        static_cast<std::uint32_t>(b[at + 1]) << 8 | static_cast<std::uint32_t>(b[at + 2]) << 16 |
        static_cast<std::uint32_t>(b[at + 3]) << 24);
}

std::int16_t s16(std::span<const std::uint8_t> b, std::size_t at) {
    return static_cast<std::int16_t>(static_cast<std::uint16_t>(b[at] | b[at + 1] << 8));
}

std::string cstr(std::span<const std::uint8_t> b, std::size_t at, std::size_t size) {
    std::string out;
    for (std::size_t i = at; i < at + size && i < b.size() && b[i] != 0; ++i)
        out += static_cast<char>(b[i]);
    return out;
}

bool iequals(const std::string& a, const std::string& b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
        return std::toupper(static_cast<unsigned char>(x)) == std::toupper(static_cast<unsigned char>(y));
    });
}

constexpr std::size_t kHeader = 0x1e;   // Chunk +0x26 minus the 8-byte chunk header.
constexpr std::size_t kRecord = 0x97;
constexpr std::size_t kMaxTargets = 0x28;

} // namespace

MtblTeamOrders decode_mtbl(std::span<const std::uint8_t> payload) {
    if (payload.size() < kHeader + kRecord) throw std::runtime_error("truncated MTBL chunk");
    MtblTeamOrders team;
    team.team = s32(payload, 0);
    team.time_limit = s32(payload, 4);
    team.success_sound = cstr(payload, 0x0a, 11);
    team.failure_sound = cstr(payload, 0x15, 9);
    const std::size_t count = (payload.size() - kHeader) / kRecord;
    for (std::size_t i = 0; i < count; ++i) {
        const auto r = payload.subspan(kHeader + i * kRecord, kRecord);
        MtblOrder order;
        order.type = s32(r, 0);
        order.visible = r[4] == 'V';
        order.all_conditions = r[6] != 0;
        order.field_2e = r[0x2e];
        order.mandatory = r[0x2f] == 'M';
        order.member_limit = r[0x30];
        order.aggression = r[0x31];
        order.time_limit = s32(r, 0x2a);
        order.success_sound = cstr(r, 0x34, 11);
        order.failure_sound = cstr(r, 0x3f, 11);
        order.target_group = cstr(r, 0x4a, 9);
        order.script_team = s16(r, 0x53);
        order.script_order = s16(r, 0x55);
        order.text = cstr(r, 0x57, kRecord - 0x57);
        for (std::size_t c = 0; c < order.conditions.size(); ++c) {
            const auto letter = r[0x0a + c * 4];
            order.conditions[c].code = letter == 'C' ? 1 : letter == 'S' ? 2 : letter == 'F' ? 3 : 0;
            order.conditions[c].order = r[0x0b + c * 4];
            order.conditions[c].team = r[0x0c + c * 4];
        }
        team.orders.push_back(std::move(order));
    }
    if (team.orders.front().type != 0x10) throw std::runtime_error("MTBL first order is not type 0x10");
    return team;
}

const NativeOrderTeam* NativeOrderSystem::team(std::int32_t index) const noexcept {
    return index >= 0 && static_cast<std::size_t>(index) < teams_.size() ? &teams_[static_cast<std::size_t>(index)] : nullptr;
}

NativeOrderTeam* NativeOrderSystem::team_mut(std::int32_t index) noexcept {
    return index >= 0 && static_cast<std::size_t>(index) < teams_.size() ? &teams_[static_cast<std::size_t>(index)] : nullptr;
}

void NativeOrderSystem::load(std::span<const SceneOrderEvent> events,
    std::span<const std::int32_t> unit_mover_ids, std::int32_t player_team) {
    teams_.clear();
    events_.clear();
    reported_.clear();
    player_team_ = player_team;
    mission_reported_ = false;
    for (const auto& event : events) {
        switch (event.kind) {
        case SceneOrderEvent::Kind::Document:
            mark(event.name);
            break;
        case SceneOrderEvent::Kind::Mtbl: {
            auto data = decode_mtbl(event.payload);
            if (data.team < 0 || data.team >= 16) throw std::runtime_error("MTBL team out of range");
            if (teams_.size() <= static_cast<std::size_t>(data.team)) teams_.resize(static_cast<std::size_t>(data.team) + 1);
            auto& team = teams_[static_cast<std::size_t>(data.team)];
            team.orders.assign(data.orders.size(), {});
            for (std::size_t i = 0; i < data.orders.size(); ++i) team.orders[i].visible = data.orders[i].visible;
            team.data = std::move(data);
            team.current = 0;
            mark(event.name); // FUN_1003dbd0 on the current file after loading.
            break;
        }
        case SceneOrderEvent::Kind::Unit:
            if (event.index < unit_mover_ids.size() && unit_mover_ids[event.index] >= 0)
                bind(event.name, event.mask,
                    static_cast<std::uint16_t>((unit_mover_ids[event.index] & 0xff) | 0x200));
            break;
        case SceneOrderEvent::Kind::Navpoint:
            bind(event.name, event.mask, static_cast<std::uint16_t>((event.index & 0xff) | 0x100));
            break;
        case SceneOrderEvent::Kind::Object:
            bind(event.name, event.mask, static_cast<std::uint16_t>((event.index & 0xff) | 0x400));
            break;
        case SceneOrderEvent::Kind::Star:
            break;
        }
    }
    std::size_t most = 0;
    for (const auto& team : teams_) most = std::max(most, team.orders.size());
    reported_.assign(most, false);
}

void NativeOrderSystem::mark(const std::string& name) {
    for (auto& team : teams_)
        for (std::size_t i = 0; i < team.orders.size(); ++i) {
            auto& order = team.orders[i];
            if ((order.status == 0 || order.status == 1 || order.status == 7) &&
                iequals(name, team.data.orders[i].target_group))
                order.status = 7;
        }
}

void NativeOrderSystem::bind(const std::string& name, std::uint16_t mask, std::uint16_t id) {
    for (auto& team : teams_)
        for (std::size_t i = 0; i < team.orders.size(); ++i) {
            auto& order = team.orders[i];
            const auto& data = team.data.orders[i];
            if (order.status == 7 && iequals(name, data.target_group) &&
                (static_cast<std::uint32_t>(data.type) & mask) != 0 && order.targets.size() < kMaxTargets)
                order.targets.push_back(id);
        }
}

void NativeOrderSystem::start(std::int32_t now_seconds) {
    for (auto& team : teams_) {
        // The orders keep their load status (7 bound by FUN_1003dbd0, else 0) until
        // FUN_1000aa00 first finds their conditions met and writes 3. FUN_1000b500, which
        // resets a team's orders to 3, runs only from the network respawn FUN_100238a0.
        for (auto& order : team.orders) {
            order.start = -1;
            order.status_time = -1;
        }
        team.mission_status = 0;
        team.end = -1;
        team.start = now_seconds;
    }
}

// FUN_1000a940 over its conditions; FUN_1000a8b0 tests one (C: done, S: succeeded, F: failed).
bool NativeOrderSystem::conditions_met(std::int32_t team_index, std::int32_t order_index) const {
    const auto* team = this->team(team_index);
    if (!team || order_index < 0 || static_cast<std::size_t>(order_index) >= team->orders.size()) return false;
    const auto& order = team->orders[static_cast<std::size_t>(order_index)];
    const auto& data = team->data.orders[static_cast<std::size_t>(order_index)];
    if (order.status == 5 || order.status == 6) return false;
    if (data.type == 0x10) return true;
    bool all = true;
    for (const auto& condition : data.conditions) {
        if (condition.code == 0) break;
        const auto* other = this->team(condition.team);
        const std::uint8_t status = other && condition.order < other->orders.size()
            ? other->orders[condition.order].status : 0;
        const bool met = (condition.code == 1 && (status == 5 || status == 6)) ||
            (condition.code == 2 && status == 5) || (condition.code == 3 && status == 6);
        if (!data.all_conditions) {
            if (met) return true;
        } else if (!(all = all && met)) {
            return false;
        }
    }
    return data.all_conditions;
}

void NativeOrderSystem::report(std::int32_t team, std::int32_t order, std::uint8_t status) {
    // FUN_1000a590 messages only the player's team, once per order index.
    if (team != player_team_ || order < 0 || static_cast<std::size_t>(order) >= reported_.size() ||
        reported_[static_cast<std::size_t>(order)]) return;
    if (status == 5) events_.push_back({NativeOrderEvent::Kind::OrderSucceeded, team, order});
    else if (status == 6) events_.push_back({NativeOrderEvent::Kind::OrderFailed, team, order});
    reported_[static_cast<std::size_t>(order)] = true;
}

void NativeOrderSystem::finish(std::int32_t team, std::uint8_t status) {
    // FUN_1000a780 reports only the player's team, once.
    if (team != player_team_ || mission_reported_) return;
    mission_reported_ = true;
    const auto kind = status == 2 ? NativeOrderEvent::Kind::MissionSucceeded
        : status == 3 ? NativeOrderEvent::Kind::MissionFailed : NativeOrderEvent::Kind::MissionTimeExceeded;
    events_.push_back({kind, team, -1});
}

std::string native_order_report_text(const NativeOrderTeam& team, const NativeOrderEvent& event) {
    using Kind=NativeOrderEvent::Kind;
    if (event.kind==Kind::MissionSucceeded) return "Mission successful";
    if (event.kind==Kind::MissionFailed) return "Mission failed";
    if (event.kind==Kind::MissionTimeExceeded) return "Mission time exceeded";
    if (event.order<0 || static_cast<std::size_t>(event.order)>=team.data.orders.size()) return {};
    const auto& order=team.data.orders[static_cast<std::size_t>(event.order)];
    if (!order.visible || order.text.empty() || order.text.front()==' ') return {};
    std::string text=order.text+(event.kind==Kind::OrderSucceeded?" successful":" failed");
    // FUN_1000a120 compresses ASCII whitespace after the first character.
    std::string result;
    const auto space=[](char c) {return c==' ' || (c>='\t' && c<='\r');};
    for (std::size_t i=0;i<text.size();) {
        result+=text[i++];
        if (i<text.size() && space(text[i])) {
            while (i<text.size() && space(text[i])) ++i;
            result+=' ';
        }
    }
    return result;
}

void NativeOrderSystem::evaluate(std::int32_t team_index, std::int32_t order_index, std::int32_t now,
    const NativeOrderQueries& queries) {
    auto& team = teams_[static_cast<std::size_t>(team_index)];
    auto& order = team.orders[static_cast<std::size_t>(order_index)];
    const auto& data = team.data.orders[static_cast<std::size_t>(order_index)];
    if (order.status == 5 || order.status == 6 || !conditions_met(team_index, order_index)) {
        order.started = false;
        return;
    }
    if (order.start == -1) {
        order.started = true;
        order.start = now;
    }
    const auto type = data.type;
    bool all = true;      // bVar3
    bool none = true;     // bVar4
    const auto inactive = [&](std::uint16_t t) { return queries.target_inactive && queries.target_inactive(t); };
    const auto designated = [&](std::uint16_t t) { return queries.designated && queries.designated(t, team_index); };
    const auto near = [&](std::uint16_t t) { return queries.leader_near && queries.leader_near(t, team_index); };
    if (type == 4) {
        for (const auto t : order.targets) {
            const bool gone = inactive(t);
            all = all && !gone;
            none = none && gone;
        }
    } else if (type > 0 && type < 3) {
        for (const auto t : order.targets) all = all && inactive(t);
    } else if (type == 0x20) {
        for (const auto t : order.targets) all = all && designated(t);
        for (std::size_t j = 0; j < team.orders.size(); ++j)
            if (team.data.orders[j].mandatory && static_cast<std::int32_t>(j) != order_index &&
                (!all || team.orders[j].status != 5))
                all = false;
    } else if (type == 8) {
        for (const auto t : order.targets) all = all && designated(t);
    } else if (type == 0x100) {
        if (team_index != player_team_ && (!all || team.current != order_index)) all = false;
        for (const auto t : order.targets) all = all && near(t);
    } else if (type == 0x2000) {
        for (const auto t : order.targets) all = all && !near(t);
    }
    const bool expired = data.time_limit >= 0 && order.start >= 0 && data.time_limit < now - order.start;

    std::uint8_t result = 3;
    enum class Path { Store, Success, Timed, General } path = Path::General;
    const auto script_team = [&]() -> NativeOrderTeam* {
        return data.script_team >= 0 && static_cast<std::size_t>(data.script_team) < teams_.size()
            ? &teams_[static_cast<std::size_t>(data.script_team)] : nullptr;
    };
    const auto script_order = [&](NativeOrderTeam* target) -> NativeOrderRuntime* {
        return target && data.script_order >= 0 && static_cast<std::size_t>(data.script_order) < target->orders.size()
            ? &target->orders[static_cast<std::size_t>(data.script_order)] : nullptr;
    };
    if (type == 4) {
        if (!expired) {
            if (!all) {
                result = team_index == player_team_ ? 6 : 8;
                report(team_index, order_index, 6);
            }
            if (none) result = 6;
            path = Path::Store;
        } else if (!all) {
            result = 6;
            path = Path::Store;
        } else {
            path = Path::Success;
        }
    } else if (type == 0 || type == 0x200 || type == 0x400 || type == 0x800) {
        path = Path::Timed;
    } else if (type == 0x10000 || type == 0x20000) {
        auto* target = script_team();
        if (!target) path = Path::Store;
        else {
            target->mission_status = type == 0x10000 ? 2 : 3;
            finish(data.script_team, target->mission_status);
            target->end = now;
            path = Path::Success;
        }
    } else if (type == 0x40000) {
        auto* other = script_order(script_team());
        if (!other) path = Path::Store;
        else {
            other->visible = !other->visible;
            path = Path::Success;
        }
    } else if (type == 0x100000 || type == 0x80000) {
        auto* other = script_order(script_team());
        if (!other || other->status == 5 || other->status == 6) path = Path::Store;
        else {
            other->status = type == 0x100000 ? 5 : 6;
            other->status_time = now;
            report(data.script_team, data.script_order, other->status);
            path = Path::Success;
        }
    } else if (type == 0x200000) {
        auto* target = script_team();
        if (!target) path = Path::Store;
        else {
            for (std::size_t j = 0; j < target->orders.size(); ++j) {
                target->orders[j].status = 3;
                target->orders[j].start = -1;
                target->orders[j].status_time = -1;
                if (target->data.orders[j].type != 0x10 && j < reported_.size()) reported_[j] = false;
            }
            target->mission_status = 0;
            target->end = -1;
            path = Path::Success;
        }
    } else if (type == 0x400000) {
        auto* target = script_team();
        auto* other = script_order(target);
        if (!other) path = Path::Store;
        else {
            other->start = -1;
            other->status_time = -1;
            other->status = 3;
            // The original clears DAT_1013bd00[team * 0x3c0a]; only team 0 is in bounds.
            if (target->data.orders[static_cast<std::size_t>(data.script_order)].type != 0x10 &&
                team_index == 0 && !reported_.empty())
                reported_[0] = false;
            path = Path::Success;
        }
    }

    if (path == Path::Timed) path = expired ? Path::Success : Path::Store;
    if (path == Path::General) {
        if (all) path = Path::Success;
        else if (!expired) path = Path::Store;
        else {
            result = 6;
            report(team_index, order_index, 6);
            path = Path::Store;
        }
    }
    if (path == Path::Success) {
        result = 5;
        report(team_index, order_index, 5);
    }
    order.status = result;
    if (result != 3) order.status_time = now;
}

std::vector<std::int32_t> NativeOrderSystem::update(std::int32_t now_seconds, const NativeOrderQueries& queries) {
    std::vector<std::int32_t> changed;
    for (std::size_t t = 0; t < teams_.size(); ++t) {
        auto& team = teams_[t];
        const auto team_index = static_cast<std::int32_t>(t);
        for (std::size_t o = 0; o < team.orders.size(); ++o)
            evaluate(team_index, static_cast<std::int32_t>(o), now_seconds, queries);
        if (team.mission_status == 0) {
            bool succeeded = true;
            bool failed = false;
            for (std::size_t o = 0; o < team.orders.size(); ++o) {
                if (!team.data.orders[o].mandatory || team.orders[o].status == 5) continue;
                succeeded = false;
                if (team.orders[o].status == 6 || team.orders[o].status == 8) failed = true;
            }
            std::uint8_t status = 0;
            if (succeeded || success_override_) status = 2; // 0x1000b283: DAT_1017f5ac
            else if (failed) status = 3;
            else if (team.data.time_limit > 0 && team.data.time_limit <= now_seconds - team.start) status = 4;
            if (status != 0) {
                team.mission_status = status;
                finish(team_index, status);
                team.end = now_seconds;
            }
        }
        std::int32_t current = -1;
        for (std::size_t o = 0; o < team.orders.size(); ++o) {
            if (!conditions_met(team_index, static_cast<std::int32_t>(o))) continue;
            current = static_cast<std::int32_t>(o);
            if ((static_cast<std::uint32_t>(team.data.orders[o].type) & 0xffff0000u) == 0) break;
            current = -1;
        }
        if (team.current != current) {
            team.current = current;
            changed.push_back(team_index);
        }
    }
    return changed;
}

MissionResults native_mission_results(const NativeOrderSystem& orders) {
    MissionResults results;
    const auto* team = orders.team(orders.player_team());
    if (!team) return results;
    results.start = team->start;
    results.end = team->end;
    results.status = team->mission_status;
    for (std::size_t i = 0; i < team->orders.size() && i < team->data.orders.size(); ++i) {
        const auto& runtime = team->orders[i];
        if (!runtime.visible) continue;
        const auto& data = team->data.orders[i];
        results.orders.push_back({runtime.status == 5, data.field_2e, runtime.start, runtime.status_time,
            data.mandatory ? 1 : 0, data.text});
    }
    return results;
}

std::vector<std::uint8_t> encode_mission_results(const MissionResults& results) {
    std::vector<std::uint8_t> out(kMissionResultsSize);
    const auto put = [&](std::size_t at, std::uint32_t v) {
        for (int k = 0; k < 4; ++k) out[at + static_cast<std::size_t>(k)] = static_cast<std::uint8_t>(v >> (8 * k));
    };
    out[0] = 'M'; out[1] = 'W'; out[2] = '2'; out[3] = 'M'; // DAT_1017f620
    const std::size_t capacity = (kMissionResultsSize - 0x14) / kMissionResultOrderSize;
    const std::size_t count = std::min(results.orders.size(), capacity);
    put(4, static_cast<std::uint32_t>(count));
    put(8, static_cast<std::uint32_t>(results.start));
    put(12, static_cast<std::uint32_t>(results.end));
    put(16, results.status);
    for (std::size_t i = 0; i < count; ++i) {
        const auto& order = results.orders[i];
        const std::size_t at = 0x14 + i * kMissionResultOrderSize;
        put(at, order.succeeded ? 1u : 0u);
        put(at + 4, order.priority);
        put(at + 8, static_cast<std::uint32_t>(order.start));
        put(at + 12, static_cast<std::uint32_t>(order.status_time));
        put(at + 16, static_cast<std::uint32_t>(order.mandatory));
        // strcpy: a long text runs into the next record, which then overwrites it.
        const std::size_t room = kMissionResultsSize - (at + 20) - 1;
        std::copy_n(order.text.begin(), std::min(order.text.size(), room), out.begin() + static_cast<std::ptrdiff_t>(at + 20));
    }
    return out;
}

MissionResults decode_mission_results(std::span<const std::uint8_t> bytes) {
    if (bytes.size() < 0x14 || bytes[0] != 'M' || bytes[1] != 'W' || bytes[2] != '2' || bytes[3] != 'M')
        throw std::runtime_error("not an MW2M mission results file");
    MissionResults results;
    const auto count = s32(bytes, 4);
    results.start = s32(bytes, 8);
    results.end = s32(bytes, 12);
    results.status = static_cast<std::uint32_t>(s32(bytes, 16));
    if (count < 0 || 0x14 + static_cast<std::size_t>(count) * kMissionResultOrderSize > bytes.size())
        throw std::runtime_error("mission results record count out of range");
    for (std::int32_t i = 0; i < count; ++i) {
        const std::size_t at = 0x14 + static_cast<std::size_t>(i) * kMissionResultOrderSize;
        results.orders.push_back({s32(bytes, at) != 0, static_cast<std::uint32_t>(s32(bytes, at + 4)),
            s32(bytes, at + 8), s32(bytes, at + 12), s32(bytes, at + 16),
            cstr(bytes, at + 20, bytes.size() - (at + 20))}); // A C string; the next record ends it.
    }
    return results;
}

} // namespace mech2
