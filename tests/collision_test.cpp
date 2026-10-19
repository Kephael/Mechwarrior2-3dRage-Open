#include "mech2/collision.hpp"
#include "mech2/movement.hpp"
#include "mech2/sim.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
using namespace mech2;
void check(bool condition,const char* message) {if(!condition) throw std::runtime_error(message);}
void near(float value,float expected) {
    if(!std::isfinite(value) || std::abs(value-expected)>0.003f)
        throw std::runtime_error("collision value "+std::to_string(value)+" expected "+std::to_string(expected));
}
void near(math::Vec3 value,math::Vec3 expected) {near(value.x,expected.x); near(value.y,expected.y); near(value.z,expected.z);}
NativeStaticObstacle sphere(int id,math::Vec3 center,float radius) {
    NativeStaticObstacle obstacle; obstacle.object_id=id; obstacle.center=center; obstacle.radius=radius;
    return obstacle;
}
void spheres() {
    auto obstacle=sphere(8,{0,0,0},10);
    auto collide=[&](math::Vec3 candidate,math::Vec3 velocity) {
        return native_static_collision(candidate,{},velocity,2,5,{&obstacle,1});
    };
    auto result=collide({3,4,0},{0,-8,0});
    check(result.collided && result.object_id==8,"ordinary type-6 overlap");
    near(result.position,{7.578947f,10.105263f,0});
    near(result.velocity,{0.6315789f,0.8421053f,0});
    // The native overlap metric is max(abs) + quarter of the other components.
    near(collide({8,8,0},{}).position,{9.6f,9.6f,0});
    near(collide({0,0,0},{}).position,{0,0,12});
    check(!collide({12,0,0},{-8,0,0}).collided,"sphere tangency is not overlap");
    check(!collide({0,13,0},{0,-8,0}).collided,"sphere overlap is three dimensional");
    near(collide({1,0,0},{32,0,0}).velocity,{4,0,0});
    near(collide({1,0,0},{32.001f,0,0}).velocity,{-4.000125f,0,0});
    // The response is normal-directed even for tangential or outward input.
    near(collide({1,0,0},{0,0,8}).velocity,{1,0,0});
    near(collide({1,0,0},{8,0,0}).velocity,{1,0,0});
    obstacle.flags=0x100;
    check(!collide({0,0,0},{}).collided,"native disabled byte is BWD flag0x100");
    obstacle.flags=0x50;
    check(!collide({0,0,0},{8,0,0}).collided,"impulse branch is not an ordinary solid sphere");
    obstacle.flags=0;
    auto other=sphere(9,{0,0,0},20);
    const NativeStaticObstacle pair[]{obstacle,other};
    result=native_static_collision({1,0,0},{},{8,0,0},2,5,pair);
    check(result.object_id==8,"sphere scan returns first hit, not largest or nearest");
    // Endpoint sphere testing deliberately does not invent a continuous sweep.
    result=native_static_collision({-30,0,0},{60,0,0},{8,0,0},2,5,{&obstacle,1});
    check(!result.collided,"native endpoint sphere can be crossed in one large step");
}
NativeStaticObstacle box() {
    auto obstacle=sphere(10,{10,0,0},std::sqrt(12.0f));
    obstacle.shape=NativeObstacleShape::Box;
    obstacle.minimum={8,-2,-2}; obstacle.maximum={12,2,2};
    return obstacle;
}
void boxes() {
    const auto obstacle=box();
    auto result=native_static_collision({0,0,0},{10,0,0},{8,0,0},2,3,{&obstacle,1});
    check(result.collided,"extended ray intersects type0/1 bounds");
    near(result.position,{5,0,0}); near(result.normal,{-1,0,0}); near(result.velocity,{2,0,0});
    // Signed ray backing length is negative for an initially penetrating mover.
    result=native_static_collision({7,0,0},{1,0,0},{8,0,0},2,3,{&obstacle,1});
    near(result.position,{5.5f,0,0});
    result=native_static_collision_step({0,0,0},{10,0,0},{8,0,0},2,3,{&obstacle,1});
    near(result.position,{5,0,0}); near(result.velocity,{2,0,0});
    result=native_static_collision({0,3,0},{10,0,0},{8,0,0},2,3,{&obstacle,1});
    check(!result.collided,"ray extension does not expand perpendicular AABB axes");
    result=native_static_collision({0,0,0},{},{8,0,0},2,3,{&obstacle,1});
    check(!result.collided,"no displacement skips extended ray stage");
    result=native_static_collision({20,0,0},{-10,0,0},{-8,0,0},2,3,{&obstacle,1});
    near(result.position,{15,0,0}); near(result.normal,{1,0,0}); near(result.velocity,{-2,0,0});
    auto floor=box(); floor.center={0,-10,0}; floor.minimum={-2,-12,-2}; floor.maximum={2,-8,2};
    result=native_static_collision({0,0,0},{0,-10,0},{0,-8,0},2,3,{&floor,1});
    near(result.position,{0,-3.75f,0}); near(result.velocity,{0,-2,0});
    // Sphere priority wins even when an earlier box ray would also hit.
    const NativeStaticObstacle priority[]{obstacle,sphere(11,{10,0,0},3)};
    result=native_static_collision({0,0,0},{10,0,0},{8,0,0},2,3,priority);
    check(result.object_id==11,"type6 precedes all box contacts");
}
SceneObject object(int id,int type) {
    SceneObject result; result.id=id; result.type=static_cast<std::int16_t>(type);
    result.raw_parent_id=-1; result.parent_id=-1;
    Mesh mesh; mesh.vertices={{0,0,0},{2,4,6}};
    result.meshes.push_back(mesh); return result;
}
void registration() {
    Scene scene; auto item=object(1,6); item.scale={2,3,4};
    Mesh alternate; alternate.vertices={{10000,10000,10000}};
    item.meshes.push_back(alternate);
    item.world=math::make_transform({0,90,0},{100,200,300});
    scene.objects.push_back(item); scene.objects.push_back(object(2,0));
    scene.objects.push_back(object(3,5));
    auto hidden=object(4,6); hidden.hidden=true; scene.objects.push_back(hidden);
    auto obstacles=build_native_static_obstacles(scene);
    check(obstacles.size()==2 && obstacles[0].object_id==2,"registration newest first, excludes terrain and hidden");
    near(obstacles[1].center,{112,206,298}); near(obstacles[1].radius,std::sqrt(184.0f));
    GpsUnitPlacement gps; gps.root_object_id=1; scene.gps_units.push_back(gps);
    auto child=object(5,6); child.parent_id=1; child.raw_parent_id=1; scene.objects.push_back(child);
    obstacles=build_native_static_obstacles(scene);
    check(obstacles.size()==1 && obstacles[0].object_id==2,"GPS mover hierarchy is not a static obstacle");
}
void simulation() {
    Scene scene; auto item=object(1,6); item.meshes[0].vertices={{-10,-10,-10},{10,10,10}};
    item.world.translation={0,100,0}; scene.objects.push_back(item);
    Simulation sim; MechPhysics physics; physics.ground_clearance=100; physics.collision_radius=2;
    sim.init_mech({},physics); sim.bind_world_scene(&scene);
    sim.step(1.0f/181.0f,{});
    near(sim.state().pos_z,std::sqrt(300.0f)+2);
    near(sim.state().pos_y,100);
    // Rebinding and hidden/rubble flags remove stale spheres.
    scene.objects[0].hidden=true; sim.bind_world_scene(&scene);
    sim.mutable_state().pos_z=0; sim.step(1.0f/181.0f,{}); near(sim.state().pos_z,0);

    // Explicit mover snapshots exercise the real priority path without guessed
    // NPC dimensions. A mover contact takes precedence over static geometry.
    scene.objects.clear(); sim.bind_world_scene(&scene);
    NativeMoverCollisionPeer peer; peer.object_id=3; peer.registry_index=3;
    peer.position={0,100,0}; peer.radius=3;
    sim.set_mover_collision_peers(10,{peer});
    sim.mutable_state().pos_z=0;
    sim.step(1.0f/181.0f,{});
    near(sim.state().pos_z,5);
    near(sim.state().ground_velocity.z,181);
    sim.mutable_state().pos_z=0; sim.mutable_state().ground_velocity={};
    sim.dispatch_command(CommandId::ShutdownMech);
    sim.step(1.0f/181.0f,{}); // Physics precedes the discrete shutdown dispatch.
    sim.mutable_state().pos_z=0; sim.mutable_state().ground_velocity={};
    sim.step(1.0f/181.0f,{});
    near(sim.state().pos_z,0); // Native state3 does not enter collision dispatch.
}
void corpus(const char* path) {
    const auto project=Project::load(path);
    std::size_t spheres=0,boxes_count=0;
    for(const auto name:{"PROVWLD1.BWD","AMY_SCN1.BWD"}) {
        const auto entry=std::find_if(project.entries().begin(),project.entries().end(),
            [&](const Entry& item){return item.filename==name;});
        check(entry!=project.entries().end(),"corpus collision scene missing");
        const auto scene=load_world_scene(project,*entry);
        const auto obstacles=build_native_static_obstacles(scene);
        for(const auto& obstacle:obstacles) {
            check(std::isfinite(obstacle.radius) && obstacle.radius>=0,"finite corpus sphere bounds");
            if(obstacle.shape==NativeObstacleShape::Sphere) ++spheres; else ++boxes_count;
        }
        std::cout<<name<<": "<<obstacles.size()<<" supported static registrations\n";
    }
    check(boxes_count>0,"corpus must exercise native AABB registration");
    std::cout<<"corpus spheres="<<spheres<<" boxes="<<boxes_count<<'\n';
}
}
int main(int argc,char** argv) {
    try {spheres(); boxes(); registration(); simulation(); if(argc>1) corpus(argv[1]);
        std::cout<<"collision tests passed\n";
    } catch(const std::exception& error) {std::cerr<<error.what()<<'\n';return 1;}
}
