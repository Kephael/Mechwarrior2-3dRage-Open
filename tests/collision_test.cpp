#include "mech2/collision.hpp"
#include "mech2/movement.hpp"
#include "mech2/sim.hpp"

#include <algorithm>
#include <bit>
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
    check(obstacles.size()==3 && obstacles[0].object_id==3,"registration newest first, includes native terrain and excludes hidden");
    near(obstacles[2].center,{112,206,298}); near(obstacles[2].radius,std::sqrt(184.0f));
    GpsUnitPlacement gps; gps.root_object_id=1; scene.gps_units.push_back(gps);
    auto child=object(5,6); child.parent_id=1; child.raw_parent_id=1; scene.objects.push_back(child);
    obstacles=build_native_static_obstacles(scene);
    check(obstacles.size()==2 && obstacles[1].object_id==2,"GPS mover hierarchy is not a static obstacle");
}

void polygon(Mesh& mesh,std::initializer_list<math::Vec3> points) {
    Face face;
    for(const auto p:points) {
        face.indices.push_back(static_cast<std::uint16_t>(mesh.vertices.size()));
        mesh.vertices.push_back({static_cast<std::int32_t>(p.x),static_cast<std::int32_t>(p.y),static_cast<std::int32_t>(p.z)});
    }
    mesh.faces.push_back(std::move(face));
}
Scene polygon_scene(int type) {
    Scene scene; auto item=object(20,type); item.meshes.front()={};
    // Native normal is -X: a one-sided vertical triangular footprint.
    polygon(item.meshes.front(),{{10,-20,-20},{10,20,-20},{10,-20,20}});
    scene.objects.push_back(std::move(item)); return scene;
}
void polygon_contacts() {
    for(const int type:{2,7}) {
        const auto obstacles=build_native_static_obstacles(polygon_scene(type));
        check(obstacles.size()==1 && obstacles[0].shape==NativeObstacleShape::PolygonMesh,"native polygon kind registration");
        near(obstacles[0].polygons[0].normal,{-1,0,0});
        auto contact=native_static_collision({0,-10,-10},{20,0,0},{8,0,0},2,3,obstacles);
        check(contact.collided,"native polygon accepts front-face ray");
        near(contact.position,{5, -10,-10}); near(contact.normal,{-1,0,0});
        check(!native_static_collision({20,-10,-10},{-20,0,0},{-8,0,0},2,3,obstacles).collided,
            "native polygon rejects back-face ray");
        check(!native_static_collision({0,15,15},{20,0,0},{8,0,0},2,3,obstacles).collided,
            "triangular footprint rejects a point inside its AABB");
        check(!native_static_collision({10,-10,-10},{1,0,0},{8,0,0},2,3,obstacles).collided,
            "ray starting on polygon plane does not collide");
    }
    const auto none=build_native_static_obstacles(polygon_scene(4));
    check(none.empty(),"native type4 ray callback explicitly returns zero");
    auto rotated=polygon_scene(7);rotated.objects[0].world=math::make_transform({0,90,0});
    const auto rotated_obstacles=build_native_static_obstacles(rotated);
    const auto rotated_hit=native_static_collision({-10,-10,0},{0,0,-20},{0,0,-8},2,3,rotated_obstacles);
    check(rotated_hit.collided,"transformed normal selects XY projection");
    near(rotated_hit.normal,{0,0,1});
    const math::Vec3 triangle[]{{0,0,0},{10,0,0},{0,0,10}};
    near(native_polygon_normal(triangle),{0,1,0});
    const math::Vec3 reversed[]{{0,0,10},{10,0,0},{0,0,0}};
    near(native_polygon_normal(reversed),{0,-1,0});
    const math::Vec3 slope[]{{0,0,0},{10,10,0},{0,0,10}};
    near(native_polygon_normal(slope),{-std::sqrt(0.5f),std::sqrt(0.5f),0});
}
Scene stair_scene() {
    Scene scene; auto item=object(30,5); item.meshes.front()={};
    polygon(item.meshes.front(),{{-100,0,-100},{10,0,-100},{10,0,100},{-100,0,100}});
    polygon(item.meshes.front(),{{10,0,-100},{10,20,-100},{10,20,100},{10,0,100}});
    polygon(item.meshes.front(),{{10,20,-100},{100,20,-100},{100,20,100},{10,20,100}});
    scene.objects.push_back(std::move(item)); return scene;
}
void terrain_contacts() {
    auto scene=stair_scene(); auto obstacles=build_native_static_obstacles(scene);
    check(obstacles.size()==1 && obstacles[0].shape==NativeObstacleShape::Terrain,"terrain collision registration");
    auto contact=native_static_collision({-20,10,-10},{40,0,0},{8,0,0},2,3,obstacles);
    check(contact.collided,"native terrain vertical riser blocks movement");
    near(contact.position,{5,10,-10}); near(contact.normal,{-1,0,0});
    const auto lower=native_ground_sample(-20,-10,10,obstacles);
    const auto upper=native_ground_sample(20,-10,30,obstacles);
    check(lower.hit && upper.hit,"native stair treads provide support");
    near(lower.ground_y,0); near(upper.ground_y,20); near(upper.normal,{0,1,0});
    check(!native_static_collision({-20,30,-10},{40,0,0},{8,0,0},2,3,obstacles).collided,
        "movement above terrain riser does not hit its world AABB");
    contact=native_static_collision({20,30,-10},{0,-20,0},{0,-8,0},2,3,obstacles);
    check(contact.collided,"terrain top accepts downward front-side ray"); near(contact.normal,{0,1,0});
    check(!native_static_collision({20,10,-10},{0,20,0},{0,8,0},2,3,obstacles).collided,
        "terrain top rejects upward back-side ray");
    const auto missing=native_ground_sample(200,-10,30,obstacles,{0.6f,0.8f,0});
    check(!missing.hit,"outside terrain bounds has no selected surface");
    near(missing.ground_y,0); near(missing.normal,{0.6f,0.8f,0});

    // Within one leaf, first matching positive-Y face wins even when another
    // overlapping plane is nearer to the query or higher.
    scene.objects[0].meshes.front()={};
    polygon(scene.objects[0].meshes.front(),{{-100,0,-100},{100,0,-100},{100,0,100},{-100,0,100}});
    polygon(scene.objects[0].meshes.front(),{{-100,50,-100},{100,50,-100},{100,50,100},{-100,50,100}});
    obstacles=build_native_static_obstacles(scene);
    near(native_ground_sample(-10,-10,49,obstacles).ground_y,0);
    const auto ordered_ray=native_static_collision({-10,70,-10},{0,-80,0},{0,-8,0},2,3,obstacles);
    check(ordered_ray.collided,"ordered terrain leaf ray");
    near(ordered_ray.position,{-10,6.25f,-10}); // First plane0, not nearer plane50.
    // The high native quadrant begins at midpoint+1. The central one-unit gap
    // gives native height0 without substituting the nearest polygon plane.
    near(native_ground_sample(0.5f,-10,49,obstacles).ground_y,0);
    check(!native_static_collision({0.5f,70,-10},{0,-40,0},{0,-8,0},2,3,obstacles).collided,
        "native terrain quadrant gap remains a ray gap");

    // A root/leaf region containing no matching polygon contributes height0.
    scene.objects[0].meshes.front()={};
    polygon(scene.objects[0].meshes.front(),{{-100,20,-100},{100,20,-100},{-100,20,100}});
    obstacles=build_native_static_obstacles(scene);
    const auto hole=native_ground_sample(70,70,40,obstacles,{0.6f,0.8f,0});
    check(hole.hit,"terrain leaf miss contributes a native zero-height candidate");
    near(hole.ground_y,0);near(hole.normal,{0.6f,0.8f,0});
    math::Vec3 scratch_normal{1,0,0};
    near(native_ground_sample(70,70,40,obstacles,{0,0,0},&scratch_normal).normal,{1,0,0});
    const auto outside=native_ground_sample(200,200,40,obstacles,{0,0,0},&scratch_normal);
    near(outside.normal,{0,0,0});near(scratch_normal,{1,0,0});

    // More than25 overlapping face candidates trigger native recursive
    // subdivision. Bounds and face order remain per-object.
    scene.objects[0].meshes.front()={};
    for(int x=0;x<12;++x) for(int z=0;z<12;++z) {
        const float low_x=static_cast<float>(x*100),low_z=static_cast<float>(z*100);
        const float height=static_cast<float>(x+z);
        polygon(scene.objects[0].meshes.front(),{{low_x,height,low_z},{low_x+100,height,low_z},
            {low_x+100,height,low_z+100},{low_x,height,low_z+100}});
    }
    obstacles=build_native_static_obstacles(scene);
    check(obstacles[0].terrain_nodes.size()>5,"native terrain recurses beyond root quadrants");
    const auto tiled=native_ground_sample(125,225,20,obstacles);
    check(tiled.hit,"recursive terrain height query"); near(tiled.ground_y,3);
    const auto tiled_ray=native_static_collision({125,30,225},{0,-40,0},{0,-8,0},2,3,obstacles);
    check(tiled_ray.collided,"recursive terrain ray query");near(tiled_ray.normal,{0,1,0});
}
void ground_selection() {
    auto first=box();first.native_type=0;first.maximum.y=20;first.object_id=1;
    auto second=first;second.maximum.y=40;second.object_id=2;
    NativeStaticObstacle pair[]{first,second};
    near(native_ground_sample(10,0,30,pair).ground_y,40);
    near(native_ground_sample(10,0,1500,pair).ground_y,40);
    const auto far_above=native_ground_sample(10,0,-2000,pair,{0,0,1});
    check(!far_above.hit,"surfaces only far above reference are not support");
    near(far_above.ground_y,0);near(far_above.normal,{0,0,1});
    second.native_type=1;pair[1]=second;
    near(native_ground_sample(10,0,30,pair).ground_y,20);
    first.flags=0x100;pair[0]=first;
    near(native_ground_sample(10,0,30,pair).ground_y,20); // Height selector does not test disabled flag.
    first.maximum.y=1030;pair[0]=first;
    check(!native_ground_sample(10,0,30,pair).hit,"native near-height window is strict at1000");
}
void step_acceptance() {
    check(native_ground_contact_kind(std::bit_cast<float>(0x3f350482u),0)==NativeGroundContactKind::StepSupport,
        "native step normal includes exact boundary");
    check(native_ground_contact_kind(0.7070f,0)==NativeGroundContactKind::SolidCollision,
        "native step normal rejects steeper face");
    check(native_ground_contact_kind(1,1000)==NativeGroundContactKind::SolidCollision,
        "step gap rejects positive1000");
    check(native_ground_contact_kind(1,-10000)==NativeGroundContactKind::SolidCollision,
        "step gap rejects negative10000");
    check(native_ground_contact_kind(1,999.9999f)==NativeGroundContactKind::StepSupport,
        "step gap accepts representable value below1000");
    check(native_ground_contact_kind(1,-9999.999f)==NativeGroundContactKind::StepSupport,
        "step gap accepts representable value above negative10000");
    check(native_ground_contact_kind(0.87f,0,true,true)==NativeGroundContactKind::SpecialMoverSupport,
        "native special mover support precedes step branch");
    check(native_ground_contact_kind(0.87f,0,true,false)==NativeGroundContactKind::StepSupport,
        "special mover global gates distinct support branch");
    check(native_ground_contact_kind(0.86f,0,true,true)==NativeGroundContactKind::StepSupport,
        "special mover support uses higher normal threshold");
}
void bound_sphere_rays() {
    auto scene=polygon_scene(3);const auto obstacles=build_native_static_obstacles(scene);
    check(obstacles.size()==1 && obstacles[0].shape==NativeObstacleShape::BoundSphereRay,
        "native null-callback kind3 registration");
    auto contact=native_static_collision({-50,0,0},{70,0,0},{8,0,0},2,3,obstacles);
    check(contact.collided,"kind3 accepts broadphase sphere hint");near(contact.normal,{-1,0,0});
    // Unlike kind6, kind3 enters the ray stage and requires displacement.
    check(!native_static_collision({10,0,0},{},{8,0,0},2,3,obstacles).collided,
        "kind3 is not endpoint sphere overlap");
    contact=native_static_collision({10,0,0},{20,0,0},{8,0,0},2,3,obstacles);
    check(contact.collided,"kind3 origin inside sphere uses constant10 hint");near(contact.normal,{1,0,0});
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
    std::size_t spheres=0,boxes_count=0,polygons=0,terrain=0,hints=0;
    for(const auto name:{"PROVWLD1.BWD","AMY_SCN1.BWD"}) {
        const auto entry=std::find_if(project.entries().begin(),project.entries().end(),
            [&](const Entry& item){return item.filename==name;});
        check(entry!=project.entries().end(),"corpus collision scene missing");
        const auto scene=load_world_scene(project,*entry);
        const auto obstacles=build_native_static_obstacles(scene);
        for(const auto& obstacle:obstacles) {
            check(std::isfinite(obstacle.radius) && obstacle.radius>=0,"finite corpus sphere bounds");
            if(obstacle.shape==NativeObstacleShape::Sphere) ++spheres;
            else if(obstacle.shape==NativeObstacleShape::Box) ++boxes_count;
            else if(obstacle.shape==NativeObstacleShape::PolygonMesh) ++polygons;
            else if(obstacle.shape==NativeObstacleShape::Terrain) ++terrain;
            else ++hints;
        }
        std::cout<<name<<": "<<obstacles.size()<<" supported static registrations\n";
    }
    check(boxes_count>0,"corpus must exercise native AABB registration");
    check(polygons>0 && terrain>0,"corpus must exercise native polygon and terrain registration");
    std::cout<<"corpus spheres="<<spheres<<" boxes="<<boxes_count<<" polygons="<<polygons<<" terrain="<<terrain<<" sphere hints="<<hints<<'\n';
}
}
int main(int argc,char** argv) {
    try {spheres(); boxes(); registration(); polygon_contacts(); terrain_contacts(); ground_selection(); step_acceptance(); bound_sphere_rays(); simulation(); if(argc>1) corpus(argv[1]);
        std::cout<<"collision tests passed\n";
    } catch(const std::exception& error) {std::cerr<<error.what()<<'\n';return 1;}
}
