#include <array>
#include "mech2/collision.hpp"
#include "mech2/movement.hpp"
#include "mech2/sim.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <vector>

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
    // 0x1000c67c: a detached part (class 0x50) is a contact, not a collision, and ends the scan.
    {
        auto part=sphere(9,{0,0,0},10);part.flags=0x50;
        const std::array<NativeStaticObstacle,2> list{part,obstacle};
        check(native_detached_part_contact({3,4,0},2,list)==9,"a detached part touched by the endpoint");
        check(native_detached_part_contact({12,0,0},2,list)==-1,"detached-part tangency is no contact");
        check(native_detached_part_contact({3,4,0},2,{&obstacle,1})==-1,"only class 0x50 spheres kick");
        check(!native_static_collision({3,4,0},{},{0,-8,0},2,5,list).collided,"the part ends the sphere scan");
        check(!native_static_collision({3,4,0},{},{0,-8,0},2,5,{&obstacle,1},false).collided,
            "the sphere scan can be skipped");
    }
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
    // FUN_100254e0 / FUN_10025900: a hidden chunk's children are unloaded with it.
    auto under=object(6,6); under.parent_id=4; under.raw_parent_id=4; scene.objects.push_back(under);
    auto deeper=object(7,6); deeper.parent_id=6; deeper.raw_parent_id=6; scene.objects.push_back(deeper);
    obstacles=build_native_static_obstacles(scene);
    check(obstacles.size()==2,"nothing under a hidden object collides");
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
    auto rotated_obstacles=build_native_static_obstacles(rotated);
    native_select_obstacle_level(rotated_obstacles[0],0); // Drawn: its positions are world ones.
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
// 0x1000df20 tests the node's current level (+0x20) at its vertices' +0x0c positions: a
// node starts on its last level, whose positions stay local until a draw transforms them
// (FUN_10010060 from FUN_10029b30), and a draw makes the drawn level current.
void polygon_levels() {
    Scene scene; auto item=object(21,7); item.meshes.assign(2,{});
    item.meshes[0].name="sa1near_1"; item.meshes[0].flags=0x1000;
    item.meshes[1].name="sa2far_40000"; item.meshes[1].flags=0x1000;
    polygon(item.meshes[0],{{10,-20,-20},{10,20,-20},{10,-20,20}});
    polygon(item.meshes[1],{{10,-20,-20},{10,20,-20},{10,-20,20}});
    item.world=math::make_transform({0,0,0},{1000,0,0});
    scene.objects.push_back(std::move(item));
    auto obstacles=build_native_static_obstacles(scene);
    check(obstacles.size()==1 && obstacles[0].level_polygons.size()==2 && obstacles[0].level==1,
        "a node starts on its last level");
    const auto at_world=[&]{return native_static_collision({1000,-10,-10},{20,0,0},{8,0,0},2,3,obstacles).collided;};
    const auto at_origin=[&]{return native_static_collision({0,-10,-10},{20,0,0},{8,0,0},2,3,obstacles).collided;};
    // Its local faces lie at the origin while the sphere hint (FUN_100299e0) and the bounds
    // stay where the node stands, so the undrawn level stops nothing.
    check(!at_world() && !at_origin(),"an undrawn level collides at its local positions only");
    native_select_obstacle_level(obstacles[0],0);
    check(obstacles[0].level==0 && at_world() && !at_origin(),"a drawn level collides where it stands");
    native_select_obstacle_level(obstacles[0],1);
    check(obstacles[0].level==1 && at_world(),"drawing the far level transforms it too");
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
void shared_face_normal() {
    // DAT_1017f788: an accepted box ray leaves its face's axis, and a terrain leaf without a
    // containing face hands it to the next ground selection (FUN_100105e0).
    auto scene=stair_scene();
    scene.objects[0].meshes.front()={};
    polygon(scene.objects[0].meshes.front(),{{-100,20,-100},{100,20,-100},{-100,20,100}});
    auto obstacles=build_native_static_obstacles(scene);
    const auto wall=box();
    const auto ray=native_world_ray({0,0,0},{20,0,0},std::span<const NativeStaticObstacle>(&wall,1),-1);
    check(ray.hit,"world ray meets the box");
    near(native_shared_face_normal(),{-1,0,0});
    const auto inherited=native_ground_sample(70,70,40,obstacles,{0,0,0},&native_shared_face_normal());
    check(inherited.hit,"an empty terrain leaf is a candidate");
    near(inherited.normal,{-1,0,0});
    // A face found writes it instead.
    near(native_ground_sample(-90,-90,40,obstacles,{0,0,0},&native_shared_face_normal()).normal,{0,1,0});
    near(native_shared_face_normal(),{0,1,0});
    // The swept ray tests later candidates against the ray earlier hits shortened: a farther
    // box whose wide sphere passes the broad phase is no hit (FUN_1000b700).
    auto near_wall=box(); near_wall.center={12,0,0}; near_wall.minimum={11,-2,-2}; near_wall.maximum={13,2,2};
    auto far=box(); far.object_id=12; far.center={16,0,0}; far.radius=20; far.minimum={14,-2,-2}; far.maximum={18,2,2};
    const NativeStaticObstacle both[]{near_wall,far}; // The far sphere encloses the start: hint 10.
    const auto swept=native_static_collision({0,0,0},{20,0,0},{8,0,0},2,3,both);
    check(swept.collided && swept.object_id==near_wall.object_id,"the nearer box stays the swept hit");
    native_shared_face_normal()={};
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
// FUN_100196a0's contact branch (0x1001a015..0x1001a134): the player running into an obstacle
// above 3.07 units a tick plays 0xe5 at min(speed / 23.02, 1) * 200, once per contact
// (DAT_10071338), and takes FUN_1000cb30's damage; a slow touch does neither.
void contact_effects() {
    Scene scene; auto item=object(1,6); item.meshes[0].vertices={{-10,-10,-10},{10,10,10}};
    item.world.translation={0,100,60}; scene.objects.push_back(item);
    NativeSoundRuntime runtime;
    Simulation sim; MechPhysics physics; physics.ground_clearance=100; physics.collision_radius=2;
    MechLoadout loadout; loadout.tonnage=50; loadout.armor.fill(20); loadout.internal_structure.fill(20);
    sim.init_mech(loadout,physics); sim.bind_world_scene(&scene); sim.attach_sound(&runtime);
    const auto armor=[&]{float sum=0;for(const auto& z:sim.damage_state().zones) sum+=z.front_armor+z.rear_armor+z.internal_structure;return sum;};
    const float before=armor();
    sim.mutable_state().pos_y=100;
    sim.mutable_state().ground_velocity={0,0,50*181.0f}; // 50 units a tick toward the sphere.
    sim.step(1.0f/181.0f,{});
    bool loud=false;
    for(const auto& r:sim.sound_requests()) loud|=r.sound==0xe5 && r.volume==200 && r.pan==0x40 && r.priority==0x32;
    check(loud,"a fast contact plays 0xe5 at full volume");
    check(armor()<before,"FUN_1000cb30 damages the player");
    // A slow touch (under 3.0694 units a tick) makes no sound and no damage.
    Simulation slow; slow.init_mech(loadout,physics); slow.bind_world_scene(&scene); slow.attach_sound(&runtime);
    slow.mutable_state().pos_y=100; slow.mutable_state().pos_z=40;
    slow.mutable_state().ground_velocity={0,0,2*181.0f};
    slow.step(1.0f/181.0f,{});
    bool any=false; for(const auto& r:slow.sound_requests()) any|=r.sound==0xe5;
    float slow_sum=0; for(const auto& z:slow.damage_state().zones) slow_sum+=z.front_armor+z.rear_armor+z.internal_structure;
    check(!any && slow_sum==before,"a slow touch is silent and harmless");
}
void mech_parts(const Project& project) {
    // FUN_10026160 + OBJL (FUN_10026470): Direwolf parts as kind-6 spheres.
    const auto entry=std::find_if(project.entries().begin(),project.entries().end(),
        [](const Entry& item){return item.filename=="DIREWOLF.BWD";});
    check(entry!=project.entries().end(),"Direwolf model missing");
    const auto model=load_scene(project,*entry);
    check(model.object_locations.size()==13,"thirteen OBJL part locations");
    const auto parts=native_mover_part_obstacles(model,math::make_transform({0,90,0},{1000,0,0}),7);
    std::size_t visible=0;
    for(const auto& object:model.objects) if((object.flags&0xf0u)!=0x70u && !object.meshes.empty()) ++visible;
    check(parts.size()==visible && visible<model.objects.size(),"flag-0x70 joint dummies are removed");
    std::size_t located=0;
    for(const auto& part:parts) {
        check(part.native_type==6 && (part.flags&0x100u) && part.owner==7,"owned kind-6 part");
        check(part.radius>0 && std::isfinite(part.center.x),"part sphere from its first mesh");
        if(part.location!=0) ++located;
        if(part.object_id==model.objects[13].id) check(part.location==1,"windshield is location 1");
        if(part.object_id==model.objects[20].id) check(part.location==6,"left arm is location 6");
    }
    check(located==13,"every OBJL part keeps its location");
    // A ray through the torso hits a part of mover 7 but skips it for mover 7 itself.
    const auto torso=std::find_if(parts.begin(),parts.end(),[](const auto& p){return p.location==3;});
    check(torso!=parts.end(),"torso part");
    const math::Vec3 from{torso->center.x,torso->center.y,torso->center.z-5000};
    const math::Vec3 to{torso->center.x,torso->center.y,torso->center.z+5000};
    const auto hit=native_world_ray(from,to,parts,{},8);
    check(hit.hit && hit.object && hit.object->owner==7,"projectile ray strikes the mech");
    check(!native_world_ray(from,to,parts,{},7).hit,"the owner's own parts are skipped");
    // FUN_100260a0 variant 1 (second REPR) for a destroyed mover: located parts only.
    const auto wreck=load_scene(project,*entry,1);
    check(wreck.representation_count>1,"Direwolf has a variant-1 representation");
    auto wreck_parts=native_mover_part_obstacles(wreck,math::make_transform({0,90,0},{1000,0,0}),7);
    std::size_t kept=0;
    for(auto& part:wreck_parts) {
        for(const auto& [id,location]:model.object_locations) if(id==part.object_id) part.location=static_cast<std::uint16_t>(location);
        if(part.location!=0) ++kept;
    }
    check(kept==13,"every located part has variant-1 geometry");
    std::cout<<"[PASS] DIREWOLF parts: "<<parts.size()<<" spheres, 13 OBJL locations, "<<kept<<" wreck parts\n";
}

void corpus(const char* path) {
    const auto project=Project::load(path);
    mech_parts(project);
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
void world_rays() {
    // FUN_10010940: nearest hit in list order; FUN_10020780 walkable kinds 0/5.
    NativeStaticObstacle wall=sphere(1,{0,50,100},80);
    wall.native_type=1; wall.minimum={-50,0,90}; wall.maximum={50,100,110};
    NativeStaticObstacle floor=sphere(2,{0,-5,60},80);
    floor.native_type=0; floor.minimum={-50,-10,0}; floor.maximum={50,0,200};
    NativeStaticObstacle ball=sphere(3,{0,50,40},10); ball.native_type=6;
    std::vector<NativeStaticObstacle> list{wall,floor,ball};
    auto hit=native_world_ray({0,50,0},{0,50,200},list,-1);
    check(hit.hit && hit.index==2,"sphere hint is nearer than the wall");
    near(hit.distance,30); // Hint = projection - radius.
    near(hit.normal,{0,0,-1});
    check(!native_ray_passable(list[hit.index],hit.normal),"kind 6 is never ground-capable");
    list[2].native_type=4;
    hit=native_world_ray({0,50,0},{0,50,200},list,-1);
    check(hit.hit && hit.index==0,"kind 4 is off the ray list");
    near(hit.distance,90);
    check(!native_ray_passable(list[0],hit.normal),"a vertical box face is not walkable");
    list[0].flags=0x50;
    check(native_ray_passable(list[0],hit.normal),"flag byte 0x5x is passable");
    hit=native_world_ray({0,50,20},{0,-50,20},list,-1);
    check(hit.hit && hit.index==1 && native_ray_passable(list[1],hit.normal),"kind 0 box top is walkable");
    list[1].native_type=1;
    check(!native_ray_passable(list[1],hit.normal),"kind 1 is not ground-capable");
    // Negative selectors skip all owned parts; otherwise only self is skipped.
    list[0].flags=0x100; list[0].owner=3;
    check(!native_world_ray({0,50,0},{0,50,200},list,3).hit,"own attachment is skipped");
    check(native_world_ray({0,50,0},{0,50,200},list,2).index==0,"other mover's attachment is hit");
    check(!native_world_ray({0,50,0},{0,50,200},list,-1).hit,"negative self skips all mover attachments");
    // OBJ flag 0x800 (node +2, the terrain class) is not a ray filter: FUN_10010940 only skips
    // +2 & 0x100 parts; the type-4 marker 0x800 lives in node word +0 (native_type 4 above).
    list[0].flags=0x800;
    check(native_world_ray({0,50,0},{0,50,200},list,-1).index==0,"terrain-class objects are on the ray list");
    check(!native_world_ray({0,50,0},{0,50,0},list,-1).hit,"point outside all registered spheres");
}

void ray_setups() {
    // FUN_100421a0's aim ray (FUN_1000b670) keeps its unit direction and its 150000 length. A
    // two-point ray FUN_10010940 sets up through FUN_1000b720 divides by FUN_1002f390's
    // magnitude, 1.2% long 25 degrees off an axis, so the projection falls short and a part
    // sphere 22000 out drops out of the perpendicular test although the line passes 199 from
    // its centre. FUN_1000b7d0 (projectile steps over 3000) divides by the square root.
    const float yaw=25.0f*3.14159265f/180.0f;
    const math::Vec3 direction{std::cos(yaw),0,std::sin(yaw)};
    auto part=sphere(1,{direction.x*22000-direction.z*199,0,direction.z*22000+direction.x*199},472);
    part.native_type=6; part.flags=0x100; part.owner=0;
    const std::span<const NativeStaticObstacle> parts(&part,1);
    const math::Vec3 end{direction.x*150000,0,direction.z*150000};
    check(!native_world_ray({},end,parts,{},4).hit,"approximate setup misses the far part");
    const auto aim=native_world_ray_along({},direction,150000,parts,{},4);
    check(aim.hit && aim.object==&part && std::abs(aim.distance-(22000-472))<1,"aim ray hits at projection - radius");
    const auto exact=native_world_ray({},end,parts,{},4,NativeRayLength::Exact);
    check(exact.hit && std::abs(exact.distance-aim.distance)<1,"square-root setup matches the aim ray");
    check(std::abs(native_ray_length(end,NativeRayLength::Exact)-150000)<0.1f &&
        std::abs(native_ray_length(end,NativeRayLength::Approximate)-150000*(direction.x+0.25f*direction.z))<1,
        "the two lengths");
}

void point_queries() {
    auto part=sphere(1,{0,0,0},10); part.native_type=6; part.flags=0x100; part.owner=3;
    check(native_world_ray({},{},{&part,1},3).hit,"point query includes own parts");
    check(native_world_ray({},{},{&part,1},-1).hit,"point query ignores negative self filter");
    check(!native_world_ray({10,0,0},{10,0,0},{&part,1},3).hit,"sphere surface is excluded strictly");
    auto rejected=part; rejected.native_type=0; rejected.minimum={2,2,2}; rejected.maximum={4,4,4};
    const auto miss=native_world_ray({},{},{&rejected,1},{&part,1},3);
    check(!miss.hit && miss.object==&rejected,"ties preserve first object and rejection does not try the next");
    rejected.minimum={-1,-1,-1}; rejected.maximum={1,1,1};
    check(native_world_ray({},{},{&rejected,1},-1).hit,"kind0 point inside box");
    rejected.minimum.y=2; rejected.maximum.y=3;
    check(!native_world_ray({},{},{&rejected,1},-1).hit,"kind0 checks Y");
    rejected.native_type=1;
    check(native_world_ray({},{},{&rejected,1},-1).hit,"kind1 point ignores Y");
    NativeCollisionPolygon face; face.vertices={{-5,0,-5},{5,0,-5},{5,0,5},{-5,0,5}};
    face.normal={0,-1,0}; rejected.polygons={face}; rejected.native_type=2;
    check(native_world_ray({0,1,0},{0,1,0},{&rejected,1},-1).hit,"kind2 accepts above downward face");
    check(!native_world_ray({},{},{&rejected,1},-1).hit,"kind2 excludes coplanar point");
    rejected.native_type=7;
    check(native_world_ray({},{},{&rejected,1},-1).hit,"kind7 has no point callback");
    rejected.native_type=5; rejected.polygons[0].normal={0,1,0};
    rejected.terrain_nodes={{{-5,0,-5},{5,0,5},{-1,-1,-1,-1},{0}}};
    check(native_world_ray({0,-1,0},{0,-1,0},{&rejected,1},-1).hit,"kind5 below terrain");
    check(!native_world_ray({},{},{&rejected,1},-1).hit,"kind5 excludes terrain surface");
    check(!native_world_ray({0,1,0},{0,1,0},{&rejected,1},-1).hit,"kind5 above terrain");
}
}
int main(int argc,char** argv) {
    try {spheres(); boxes(); registration(); polygon_contacts(); polygon_levels(); terrain_contacts(); ground_selection(); shared_face_normal(); step_acceptance(); bound_sphere_rays(); world_rays(); ray_setups(); point_queries(); simulation(); contact_effects(); if(argc>1) corpus(argv[1]);
        std::cout<<"collision tests passed\n";
    } catch(const std::exception& error) {std::cerr<<error.what()<<'\n';return 1;}
}
