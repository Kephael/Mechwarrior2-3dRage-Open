#include "mech2/assets.hpp"
#include "mech2/mission_orders.hpp"
#include "mech2/scene.hpp"

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <iostream>
#include <set>
#include <vector>

using namespace mech2;

namespace {

void check(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}

void put32(std::vector<std::uint8_t>& b, std::size_t at, std::int32_t v) {
    for (int i = 0; i < 4; ++i) b[at + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(static_cast<std::uint32_t>(v) >> (8 * i));
}

void put16(std::vector<std::uint8_t>& b, std::size_t at, std::int16_t v) {
    b[at] = static_cast<std::uint8_t>(v & 0xff);
    b[at + 1] = static_cast<std::uint8_t>((static_cast<std::uint16_t>(v) >> 8) & 0xff);
}

struct OrderSpec {
    std::int32_t type;
    const char* group;
    char mandatory;
    std::int32_t time_limit;
    std::vector<MtblCondition> conditions;
    bool all{};
};

std::vector<std::uint8_t> mtbl(std::int32_t team, std::int32_t time_limit, const std::vector<OrderSpec>& orders) {
    std::vector<std::uint8_t> b(0x1e + orders.size() * 0x97, 0);
    put32(b, 0, team);
    put32(b, 4, time_limit);
    for (std::size_t i = 0; i < orders.size(); ++i) {
        const auto r = 0x1e + i * 0x97;
        put32(b, r, orders[i].type);
        b[r + 6] = orders[i].all ? 1 : 0;
        b[r + 0x2f] = static_cast<std::uint8_t>(orders[i].mandatory);
        put32(b, r + 0x2a, orders[i].time_limit);
        std::memcpy(&b[r + 0x4a], orders[i].group, std::strlen(orders[i].group));
        put16(b, r + 0x53, -1);
        put16(b, r + 0x55, -1);
        for (std::size_t c = 0; c < 8; ++c) b[r + 0x0a + c * 4] = 0xff;
        for (std::size_t c = 0; c < orders[i].conditions.size(); ++c) {
            const auto& condition = orders[i].conditions[c];
            b[r + 0x0a + c * 4] = condition.code == 1 ? 'C' : condition.code == 2 ? 'S' : 'F';
            b[r + 0x0b + c * 4] = condition.order;
            b[r + 0x0c + c * 4] = condition.team;
        }
    }
    return b;
}

void synthetic_orders() {
    // Team 0 (player): drop site, destroy ENEMY (mandatory). Team 1: drop site,
    // then destroy PLAYER after its own drop site completes.
    std::vector<SceneOrderEvent> events;
    events.push_back({SceneOrderEvent::Kind::Document, "MISSION", 0, 0, {}});
    events.push_back({SceneOrderEvent::Kind::Mtbl, "MISSION", 0, 0,
        mtbl(0, 600, {{0x10, "mission", 'M', -1, {}}, {0x2, "enemy", 'M', -1, {{1, 0, 0}}}})});
    events.push_back({SceneOrderEvent::Kind::Mtbl, "MISSION", 0, 0,
        mtbl(1, -1, {{0x10, "", 'M', -1, {}}, {0x2, "player", 'M', -1, {{1, 0, 1}}}})});
    events.push_back({SceneOrderEvent::Kind::Document, "PLAYER", 0, 0, {}});
    events.push_back({SceneOrderEvent::Kind::Unit, "PLAYER", 0x33, 0, {}});
    events.push_back({SceneOrderEvent::Kind::Document, "ENEMY", 0, 0, {}});
    events.push_back({SceneOrderEvent::Kind::Unit, "ENEMY", 0x33, 1, {}});
    events.push_back({SceneOrderEvent::Kind::Unit, "ENEMY", 0x33, 2, {}});
    events.push_back({SceneOrderEvent::Kind::Unit, "ENEMY", 0x04, 3, {}}); // Mask excludes destroy.
    const std::vector<std::int32_t> movers{0, 1, 2, 3};

    NativeOrderSystem orders;
    orders.load(events, movers, 0);
    const auto& destroy = orders.team(0)->orders[1].targets;
    check(destroy.size() == 2 && destroy[0] == 0x201 && destroy[1] == 0x202, "ENEMY mechs bound to destroy order");
    check(orders.team(1)->orders[1].targets == std::vector<std::uint16_t>{0x200}, "player bound to enemy order");
    check(orders.team(0)->orders[1].status == 7, "bound order marked 7 before start");

    orders.start(0);
    check(orders.team(0)->orders[1].status == 7 && orders.team(0)->orders[0].status != 3,
          "mission start keeps the load statuses (FUN_1000b500 is the network respawn's)");
    std::set<std::uint16_t> dead;
    NativeOrderQueries queries;
    queries.target_inactive = [&](std::uint16_t t) { return dead.contains(t); };

    auto changed = orders.update(1, queries);
    check(orders.team(0)->orders[0].status == 5, "type 0x10 drop site completes immediately");
    check(orders.team(0)->current == 1 && orders.team(1)->current == 1, "conditions advance to destroy orders");
    check(changed.size() == 2, "both teams report a current-order change");
    check(orders.team(0)->orders[1].status == 3, "destroy pending while targets live");

    dead.insert(0x201);
    (void)orders.update(2, queries);
    check(orders.team(0)->orders[1].status == 3, "one of two targets is not enough");
    dead.insert(0x202);
    (void)orders.update(3, queries);
    check(orders.team(0)->orders[1].status == 5, "all targets destroyed succeeds");
    check(orders.team(0)->mission_status == 2, "all mandatory orders succeed the mission");
    bool succeeded = false;
    for (const auto& e : orders.events()) succeeded = succeeded || e.kind == NativeOrderEvent::Kind::MissionSucceeded;
    check(succeeded, "player mission success event");
    // FUN_1000b3d0: the player's visible orders go to mw2msn.cfg.
    const auto results = decode_mission_results(encode_mission_results(native_mission_results(orders)));
    check(results.status == 2 && results.start == 0 && results.end == 3, "mw2msn.cfg team result and times");
    std::size_t visible = 0;
    for (const auto& order : orders.team(0)->orders) visible += order.visible;
    check(results.orders.size() == visible, "mw2msn.cfg holds the visible orders");

    // Time limit: the player's team fails after 600 seconds without success.
    NativeOrderSystem timed;
    timed.load(events, movers, 0);
    timed.start(0);
    dead.clear();
    (void)timed.update(10, queries);
    (void)timed.update(601, queries);
    check(timed.team(0)->mission_status == 4, "header time limit expires the mission");
    std::cout << "[PASS] MTBL decode, FUN_1003dbd0/FUN_1003dcc0 binding and FUN_1000aa00/FUN_1000b1e0 flow\n";
}

void original_amy(const std::filesystem::path& prj) {
    const auto project = Project::load(prj);
    const Entry* world = nullptr;
    for (const auto& e : project.entries())
        if (e.filename == "AMY_SCN1.BWD") world = &e;
    check(world != nullptr, "AMY_SCN1.BWD present");
    const auto scene = load_world_scene(project, *world, 0);
    std::size_t mtbl_count = 0;
    for (const auto& e : scene.order_events) mtbl_count += e.kind == SceneOrderEvent::Kind::Mtbl;
    check(mtbl_count == 3, "Amy has three MTBL teams");
    std::vector<std::int32_t> movers(scene.gps_units.size());
    for (std::size_t i = 0; i < movers.size(); ++i) movers[i] = static_cast<std::int32_t>(i);
    NativeOrderSystem orders;
    orders.load(scene.order_events, movers, 0);
    const auto& team0 = *orders.team(0);
    check(team0.data.orders[1].text == "Destroy First Mech Star", "order text decoded");
    check(team0.orders[1].targets.size() == 2 && team0.orders[2].targets.size() == 2, "both enemy stars bound");
    for (const auto t : team0.orders[1].targets) {
        const auto index = static_cast<std::size_t>(t & 0xff);
        check((t & 0xff00) == 0x200 && scene.gps_units[index].star_id == 1, "first-star targets are star 1 mechs");
    }
    std::cout << "[PASS] Original AMY_SCN1 MTBL orders bind enemy star mechs by resource name\n";
    // The shipped mw2msn.cfg (a failed mission): FUN_1000b3d0's layout round-trips.
    std::ifstream msn(prj.parent_path() / "MW2MSN.CFG", std::ios::binary);
    if (msn) {
        const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(msn)), {});
        check(bytes.size() == kMissionResultsSize, "mw2msn.cfg is 0x9d4 bytes");
        const auto shipped = decode_mission_results(bytes);
        check(shipped.status == 3 && shipped.end == 210 && shipped.orders.size() == 4, "shipped mw2msn.cfg header");
        check(shipped.orders[0].priority == 1 && shipped.orders[2].priority == 2 && shipped.orders[3].priority == 4 &&
            shipped.orders[0].mandatory == 1 && shipped.orders[2].mandatory == 0, "shipped priorities and mandatory flags");
        check(shipped.orders[0].text.starts_with("Destroy Chemical Plant"), "shipped objective text");
        check(encode_mission_results(shipped) == bytes, "mw2msn.cfg round-trips");
        std::cout << "[PASS] mw2msn.cfg (FUN_1000b3d0) decodes and round-trips\n";
    }
}

void reports() {
    NativeOrderTeam team;
    MtblOrder order;
    order.visible=true;
    order.text="Destroy\t  First Mech Star";
    team.data.orders.push_back(order);
    NativeOrderEvent event{NativeOrderEvent::Kind::OrderSucceeded,0,0};
    check(native_order_report_text(team,event)=="Destroy First Mech Star successful",
          "FUN_1000a590 success and FUN_1000a120 whitespace compression");
    event.kind=NativeOrderEvent::Kind::OrderFailed;
    check(native_order_report_text(team,event)=="Destroy First Mech Star failed","native order failure text");
    team.data.orders[0].visible=false;
    check(native_order_report_text(team,event).empty(),"hidden objective has no text report");
    team.data.orders[0].visible=true;
    team.data.orders[0].text=" hidden";
    check(native_order_report_text(team,event).empty(),"leading space suppresses the native order text");
    event.kind=NativeOrderEvent::Kind::MissionTimeExceeded;
    check(native_order_report_text(team,event)=="Mission time exceeded","FUN_1000a780 timeout text");
    event.kind=NativeOrderEvent::Kind::MissionSucceeded;
    check(native_order_report_text(team,event)=="Mission successful","native mission success text");
    event.kind=NativeOrderEvent::Kind::MissionFailed;
    check(native_order_report_text(team,event)=="Mission failed","native mission failure text");
}
} // namespace

int main(int argc, char** argv) {
    synthetic_orders();
    reports();
    if (argc > 1) original_amy(argv[1]);
    return 0;
}
