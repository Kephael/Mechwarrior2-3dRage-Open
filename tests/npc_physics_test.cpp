#include "mech2/npc_physics.hpp"
#include "mech2/movement.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
using namespace mech2;
void check(bool condition,const char* message) {if(!condition) throw std::runtime_error(message);}
void near(float actual,float expected,float tolerance=0.004f) {
    if(!std::isfinite(actual) || std::abs(actual-expected)>tolerance)
        throw std::runtime_error("NPC physics value "+std::to_string(actual)+" expected "+std::to_string(expected));
}
NpcMechUnit unit(std::uint32_t id=1) {
    NpcMechUnit npc;npc.unit_id=id;npc.physics_bound=true;npc.scene_root_id=static_cast<int>(id)+100;
    npc.physics.ground_clearance=10;npc.physics.collision_radius=2;npc.position={0,10,0};
    npc.loadout.armor.fill(100);npc.loadout.internal_structure.fill(100);
    npc.health.init_from_loadout(npc.loadout);npc.damage=initialize_native_damage(npc.loadout);
    return npc;
}
NativeMoverCollisionPeer absent_player() {
    NativeMoverCollisionPeer peer;peer.object_id=0;peer.present=false;return peer;
}
void response_and_heading() {
    NativeRandomSequence random;
    auto npc=unit();npc.target_speed=1810;npc.target_yaw_rate=90;npc.throttle_target=0.5f;
    const auto events=advance_native_npc_physics({&npc,1},absent_player(),{},18,1,random);
    // 0x1001972f smooths the controller's +0x48 into +0x4c: 0.5 * (18/181)/0.2.
    near(npc.smoothed_throttle,0.2486188f,1e-6f);
    check(!npc.airborne && !npc.running_cleared,"standing NPC keeps gait running bit");
    check(events.empty(),"ordinary ground motion produces no damage events");
    const float speed=movement_response(0,1810,18.0f/181,0.2f);
    const float yaw=movement_response(0,90,18.0f/181,0.3f);
    const auto axis=native_ground_axis(0,speed/181,18);
    near(npc.current_speed,speed);near(npc.native_velocity.z,axis.velocity);near(npc.position.z,axis.displacement);
    near(npc.position.x,0);near(npc.heading_deg,yaw*18/181);
    near(npc.position.y,10);
    // Physics retained the heading from the start of its update; the newly
    // integrated yaw affects the next update's ground direction.
    advance_native_npc_physics({&npc,1},absent_player(),{},18,1,random);
    check(npc.position.x>0,"NPC uses updated heading in following physics update");
}
void unbound_and_zero_tick() {
    NativeRandomSequence random;
    auto npc=unit();npc.physics_bound=false;npc.target_speed=1000;npc.native_velocity={3,4,5};
    advance_native_npc_physics({&npc,1},absent_player(),{},50,1,random);
    near(npc.position.x,0);near(npc.position.y,10);near(npc.position.z,0);near(npc.native_velocity.y,4);
    npc.physics_bound=true;
    advance_native_npc_physics({&npc,1},absent_player(),{},0,1,random);
    near(npc.position.y,10);near(npc.native_velocity.y,4);
    bool rejected=false;
    try {advance_native_npc_physics({&npc,1},absent_player(),{},-1,1,random);}
    catch(const std::invalid_argument&) {rejected=true;}
    check(rejected,"negative NPC interval rejected");
}
void free_fall_and_landing() {
    NativeRandomSequence random;
    auto npc=unit();npc.position={0,100,0};npc.grounded=false;npc.native_velocity={2,-3,0};
    advance_native_npc_physics({&npc,1},absent_player(),{},10,1,random);
    near(npc.position.x,20);near(npc.position.y,68.52f);near(npc.native_velocity.y,-3.296f);
    check(!npc.grounded,"falling NPC retains positive ground gap");
    check(npc.airborne && npc.running_cleared,"gap above clearance clears gait running bit 0 (0x1001a1a2)");
    npc.position={0,10.5f,0};npc.native_velocity={0,-20,0};npc.grounded=false;
    const auto events=advance_native_npc_physics({&npc,1},absent_player(),{},1,1,random);
    near(npc.position.y,10);near(npc.native_velocity.y,0);check(npc.grounded,"NPC landing snaps to actual clearance");
    check(npc.damage.zones[6].front_armor<100 && npc.damage.zones[7].front_armor<100,
        "native landing damage reaches both leg zones");
    near(npc.damage.zones[4].front_armor,100);near(npc.damage.zones[5].front_armor,100);
    const float armor=npc.damage.zones[6].front_armor;
    advance_native_npc_physics({&npc,1},absent_player(),{},1,1,random);
    near(npc.damage.zones[6].front_armor,armor);
    (void)events;
    auto safe=unit();safe.position={0,10.5f,0};safe.grounded=false;safe.native_velocity.y=-20;
    advance_native_npc_physics({&safe,1},absent_player(),{},1,1,random,false);
    near(safe.damage.zones[6].front_armor,100);near(safe.damage.zones[7].front_armor,100);
}
void native_contacts() {
    NativeRandomSequence random;
    auto npc=unit();
    NativeStaticObstacle obstacle;obstacle.object_id=20;obstacle.shape=NativeObstacleShape::Sphere;
    obstacle.center={0,10,0};obstacle.radius=3;
    advance_native_npc_physics({&npc,1},absent_player(),{&obstacle,1},1,1,random);
    near(npc.position.z,5);check(npc.previous_contact_id==-1,"static contact is not a mover previous-contact id");
    npc=unit();auto player=absent_player();player.present=true;player.position={0,10,0};player.radius=3;
    advance_native_npc_physics({&npc,1},player,{},1,1,random);
    near(npc.position.z,5);near(npc.native_velocity.z,1);check(npc.previous_contact_id==0,"NPC records player mover contact");
    npc=unit();npc.damage.power_state=3;
    advance_native_npc_physics({&npc,1},player,{&obstacle,1},1,1,random);
    near(npc.position.z,0);check(npc.previous_contact_id==-1,"shutdown NPC skips native collision dispatch");
}
void registry_order() {
    NativeRandomSequence random;
    // Supply reverse storage order. Registry1 updates before registry2, and
    // its corrected location must be visible to registry2 in the same phase.
    std::vector<NpcMechUnit> units{unit(2),unit(1)};
    advance_native_npc_physics(units,absent_player(),{},1,1,random);
    near(units[1].position.z,4);
    near(units[0].position.z,0);
    check(units[1].previous_contact_id==2,"first registry mover sees later initial snapshot");
    check(units[0].previous_contact_id==-1,"later mover sees first corrected snapshot at strict tangency");
}
void type0_support_and_state4() {
    NativeRandomSequence random;
    NativeStaticObstacle box;box.object_id=10;box.native_type=0;box.shape=NativeObstacleShape::Box;
    box.center={0,5,0};box.radius=150;box.minimum={-100,0,-100};box.maximum={100,20,100};
    auto npc=unit();npc.position.y=31;npc.grounded=false;npc.native_velocity.y=-2;
    advance_native_npc_physics({&npc,1},absent_player(),{&box,1},1,1,random);
    near(npc.position.y,30);near(npc.ground_normal.y,1);check(npc.grounded,"NPC uses native type0 top height");
    npc=unit();npc.damage.power_state=4;npc.grounded=false;npc.position.y=10.1f;npc.native_velocity.y=-1;
    auto events=advance_native_npc_physics({&npc,1},absent_player(),{},1,1,random);
    check(npc.grounded,"state4 NPC settles on terrain");
    check(events.empty(),"a slow wreck landing (above -5.38 units a tick) does not fly apart");
    events=advance_native_npc_physics({&npc,1},absent_player(),{},1,1,random);
    check(events.empty(),"grounded state4 NPC does not repeat physics effect");
}
void stacked_movers() {
    NativeRandomSequence random;
    // Three movers dropped on one point (ORANSCN1's lance): the NPC under the player meets the
    // player, and at the first contact's position (straight below it) the other NPC. FUN_100196a0
    // compares only the two FUN_1000bd50 calls' obstacles, none for a mover contact, so it keeps
    // that position; the landing below clearance then zeroes the vertical speed. Restoring the
    // start instead left the doubled response (0,-2,0), which grew under gravity each update
    // until the collision head damage broke the NPC.
    static_assert(!native_contact_obstacle_differs(true,0,true,2),"two mover contacts never differ");
    static_assert(native_contact_obstacle_differs(true,0,false,0) && native_contact_obstacle_differs(false,7,false,8),
        "a mover and an obstacle, or two obstacles, differ");
    std::vector<NpcMechUnit> units{unit(1),unit(2)};
    units[1].position={0,10.5f,0};
    auto player=absent_player();player.present=true;player.position={0,12,0};player.radius=3;
    for(int i=0;i<20;++i) advance_native_npc_physics(units,player,{},1,1,random);
    near(units[0].position.y,10);near(units[0].native_velocity.y,0);
    // Object +0x7c names the last mover FUN_1000c190 met: the second call's NPC, not the player.
    check(units[0].previous_contact_id==2,"+0x7c is the second contact's mover");
    check(units[0].contact.hit && units[0].contact.mover && units[0].contact.id==2,
        "the contact effects go to the last mover met (local_60)");
}
const auto is_shatter=[](const NativeNpcPhysicsEvent& e,std::uint32_t id) {
    return e.unit_id==id && e.event.native_function==0x1000cc40u;
};
void wreck_shatter() {
    NativeRandomSequence random;
    std::vector<std::int32_t> calls;
    std::vector<NpcMechUnit> units;
    // The sim's FUN_1000cc40: the wreck takes mover +0x10d bit 0.
    const auto shatter=[&](std::int32_t id) {
        calls.push_back(id);
        for(auto& u:units) if(static_cast<std::int32_t>(u.unit_id)==id) u.shattered=true;
        return true;
    };
    // 0x1001a204: a wreck landing faster than 5.38 units a tick flies apart and returns before
    // the position is committed, the snap or the falling damage.
    units={unit()};units[0].damage.power_state=4;units[0].grounded=false;units[0].position.y=11;
    units[0].native_velocity.y=-6;
    const auto legs=units[0].damage.zones[6].front_armor;
    auto events=advance_native_npc_physics(units,absent_player(),{},1,1,random,true,{},nullptr,100000,0.125f,shatter);
    check(calls==std::vector<std::int32_t>{1} && units[0].shattered,"FUN_1000cc40 for the hard-landing wreck");
    check(std::any_of(events.begin(),events.end(),[](const auto& e){return is_shatter(e,1);}),"reported as 0x1000cc40");
    near(units[0].position.y,11);check(units[0].grounded,"object +0x78 is set before the test");
    check(units[0].damage.zones[6].front_armor==legs,"no falling damage on the way out");
    // 0x100196d1: a mover with +0x10d bit 0 has no physics at all.
    units[0].grounded=false;units[0].native_velocity.y=-1;
    events=advance_native_npc_physics(units,absent_player(),{},5,1,random,true,{},nullptr,100000,0.125f,shatter);
    near(units[0].position.y,11);check(events.empty() && calls.size()==1,"a shattered wreck stays where it flew apart");
    // FUN_1000c190: a mover walking into a wreck shatters it and passes; the next scan skips it.
    calls.clear();
    units={unit(1),unit(2)};
    units[1].damage.power_state=4;units[1].position={0,10,3};
    units[0].target_speed=181*2;units[0].current_speed=181*2;
    events=advance_native_npc_physics(units,absent_player(),{},1,1,random,true,{},nullptr,100000,0.125f,shatter);
    check(calls==std::vector<std::int32_t>{2} && units[1].shattered,"the touched wreck flies apart (FUN_1000cc40 on the peer)");
    check(units[0].previous_contact_id==-1,"a state-4 peer is no ordinary contact");
    events=advance_native_npc_physics(units,absent_player(),{},1,1,random,true,{},nullptr,100000,0.125f,shatter);
    check(calls.size()==1 && events.empty(),"FUN_1000c190 skips a peer with +0x10d bit 0");
    // Without the sim's consent (a network peer) the wreck stays and is met again.
    calls.clear();
    units={unit(1),unit(2)};units[1].damage.power_state=4;units[1].position={0,10,3};
    const auto refuse=[&](std::int32_t id) {calls.push_back(id);return false;};
    advance_native_npc_physics(units,absent_player(),{},1,1,random,true,{},nullptr,100000,0.125f,refuse);
    advance_native_npc_physics(units,absent_player(),{},1,1,random,true,{},nullptr,100000,0.125f,refuse);
    check(calls.size()>=2 && !units[1].shattered,"a refused shatter leaves the peer in the scan");
}
}
int main() {
    try {response_and_heading();unbound_and_zero_tick();free_fall_and_landing();native_contacts();registry_order();type0_support_and_state4();wreck_shatter();stacked_movers();
        std::cout<<"NPC physics tests passed\n";
    } catch(const std::exception& error) {std::cerr<<error.what()<<'\n';return 1;}
}
