#include "mech2/scene.hpp"
#include "scene_fixture.hpp"
#include <cmath>
#include <iostream>
#include <set>
#include <tuple>

namespace {
using namespace scene_fixture;
void check(bool condition,const char* message) {if(!condition)throw std::runtime_error(message);}
void near(float actual,float expected) {
    if(!std::isfinite(actual)||std::abs(actual-expected)>=0.002F)
        throw std::runtime_error("scene coordinate mismatch: "+std::to_string(actual)+" expected "+std::to_string(expected));
}
void near(mech2::math::Vec3 actual,mech2::math::Vec3 expected) {near(actual.x,expected.x);near(actual.y,expected.y);near(actual.z,expected.z);}
template<class F>void rejects(F fn,const std::string& message) {
    try {fn();}catch(const std::exception& error) {
        check(std::string(error.what()).find(message)!=std::string::npos,"unexpected rejection reason");return;
    }
    throw std::runtime_error("invalid scene accepted: "+message);
}
const mech2::SceneObject& object_at(const mech2::Scene& scene,std::int16_t raw_id) {
    for(const auto& object:scene.objects)if(object.raw_id==raw_id)return object;
    throw std::runtime_error("scene object absent");
}
void synthetic() {
    TemporaryProject fixture;
    auto project=fixture.load({object(0,-1,{100,200,0},{0,0,90*65536},{2,3,4}),
                               object(1,0,{10,0,0},{0,90*65536,0},{0,-2,0})});
    auto scene=mech2::load_scene(project,entry(project));
    check(scene.objects.size()==2&&scene.representation_count==1,"implicit scene representation");
    const auto& child=scene.objects[1];
    near(child.scale,{1,-2,1});near(child.local.translation,{10,0,0});
    near(child.world.translation,{100,210,0}); // Parent scale must not affect offset.
    near(child.world.apply({1,0,0}),{100,210,-1});
    check(child.meshes[0].vertices[0].x==1,"source geometry must retain unscaled coordinates");
    check(child.type==-1&&child.mesh_name=="FIXTURE.WTB","raw object metadata retained");

    project=fixture.load({marker("MON"),object(0,-1),object(1,0,{10,0,0}),marker("MOFF"),
                          object(0,-1,{20,0,0}),marker("MON"),object(0,-1,{30,0,0})});
    scene=mech2::load_scene(project,entry(project));
    check(scene.objects[0].id==65536&&scene.objects[0].parent_id==65535,"MON maps signed negative parent");
    check(scene.objects[1].id==65537&&scene.objects[1].parent_id==65536,"MON parent mapping");
    check(scene.objects[2].id==0&&scene.objects[2].parent_id==-1,"MOFF base reset");
    check(scene.objects[3].id==131072&&scene.objects[3].raw_id==0,"MON counter survives MOFF");
    project=fixture.load({marker("MON"),object(-1,-2,{5,6,7}),object(0,-2,{8,9,10})});
    scene=mech2::load_scene(project,entry(project));
    check(scene.objects[0].id==65535&&scene.objects[0].parent_id==-2,"negative ID mapping and direct parent sentinel");
    near(scene.objects[0].world.translation,{5,6,7});

    project=fixture.load({object(0,-1),marker("REPR"),object(1,0,{10,0,0}),
                          marker("REPR"),object(1,0,{20,0,0}),marker("ENDR"),object(2,0,{30,0,0})});
    for(std::size_t representation=0;representation<2;++representation) {
        scene=mech2::load_scene(project,entry(project),representation);
        check(scene.objects.size()==3&&scene.representation_count==2,"representation selection");
        near(scene.objects[1].world.translation.x,representation==0?10.F:20.F);
        check(scene.objects[2].raw_id==2,"common geometry after ENDR");
    }
    rejects([&]{mech2::load_scene(project,entry(project),2);},"representation does not exist");
    const auto invalid=[&](std::vector<Bytes> chunks,const std::string& reason) {
        auto invalid_project=fixture.load(chunks);
        rejects([&]{mech2::load_scene(invalid_project,entry(invalid_project));},reason);
    };
    invalid({object(0,-1),object(0,-1)},"duplicate scene object");
    invalid({object(1,0),object(0,-1)},"missing or forward scene parent");
    invalid({object(0,-1),object(1,7)},"missing or forward scene parent");
    invalid({object(0,-2),object(1,0)},"without a graph node");
    invalid({object(0,-1,{},{},{1,1,1},2)},"missing POLY resource");
    invalid({object(0,-1,{},{},{1,1,1},-1)},"negative OBJ mesh reference");
    invalid({marker("REPR"),object(0,-1)},"unterminated");
    invalid({marker("ENDR"),object(0,-1)},"unmatched");
    invalid({marker("REPR"),object(0,-1),marker("ENDR"),marker("REPR")},"multiple independent");
    invalid({marker("REPR"),marker("MON"),object(0,-1),marker("ENDR")},"MON/MOFF inside");
    for(const std::string tag:{"INCL","BLK","BLKX","ELSB","ENDB","POS","ROT","GRP","GPS","PLGO"})
        invalid({object(0,-1),marker(tag)},"cannot resolve "+tag);
    invalid({object(0,-1),marker("NEW!")},"unsupported static scene command");
    auto short_object=object(0,-1);short_object.resize(58);put32(short_object,4,58);
    invalid({short_object},"unsupported OBJ record size");
    invalid({},"no selected OBJ geometry");
}
// FUN_1000fef0/FUN_10010020 on a mover subtree of a world scene: only enabled TSK:3
// bindings and THNG pivots below the root move; the root and other movers do not.
void subtree_pose() {
    using mech2::math::make_transform;
    mech2::Scene world;
    const auto object=[&](std::int32_t id,std::int32_t parent,mech2::math::Vec3 at) {
        mech2::SceneObject o;
        o.id=id;o.parent_id=parent;o.raw_id=static_cast<std::int16_t>(id);
        o.raw_parent_id=static_cast<std::int16_t>(parent);
        o.base_local=o.local=o.world=make_transform({},at);
        world.objects.push_back(o);
    };
    object(10,-1,{1000,0,0});object(11,10,{0,50,0});object(12,11,{0,0,30});object(13,12,{0,0,10});
    object(20,-1,{0,7,0});
    world.objects[0].local=make_transform({},{5,5,5});    // Mover-owned root transform.
    world.objects[4].local=make_transform({},{0,8,0});    // Another mover's posed joint.
    world.anim_bindings={{11,11,70,129,0},{20,20,70,1,0},{12,12,70,0,1}};
    world.thng_object_ids={12};
    mech2::Animation anim;
    anim.tracks.resize(2);anim.tracks[0].track_type=1;anim.tracks[1].track_type=0;
    const std::array<float,2> deltas{{5.0F,9.0F}};
    mech2::apply_subtree_track_deltas(world,10,anim,deltas,90.0F,0.0F);
    near(world.objects[0].local.translation,{5,5,5});
    near(world.objects[1].local.translation,{0,55,0});       // Base 50 + track0 delta 5.
    near(world.objects[2].local.translation,{0,0,30});       // Disabled binding ignored.
    near(world.objects[4].local.translation,{0,8,0});        // Outside the subtree.
    near(world.objects[1].world.translation,{0,50,0});       // World not recomputed.
    mech2::recompute_scene_world_transforms(world);
    near(world.objects[2].world.translation,{5,60,35});
    const auto foot=world.objects[3].world.translation;
    near(std::abs(foot.x-5.0F),10.0F);near(foot.z,35.0F);    // THNG yaw turns its child.
    std::cout<<"[PASS] world subtree gait posing\n";
}
void corpus(const std::filesystem::path& path) {
    const auto project=mech2::Project::load(path);
    for(const auto& [filename,representations,count]:{
            std::tuple<std::string,std::size_t,std::size_t>{"TIMBRWLF.BWD",5,26},
            {"AIRCRF1A.BWD",4,11}}) {
        std::set<std::uint16_t> variants;
        for(std::size_t representation=0;representation<representations;++representation) {
            const auto scene=mech2::load_scene(project,entry(project,filename),representation);
            check(scene.objects.size()==count&&scene.representation_count==representations,"original model count");
            check(scene.objects[0].id==65536&&scene.objects[0].raw_parent_id==-1,"original model namespace");
            const auto& first=object_at(scene,1);variants.insert(first.mesh_id);
            if(filename=="TIMBRWLF.BWD") {
                const std::array<std::string,5> names{"TW1_HIPS.WTB","TW2_HIPS.WTB","TW3_HIPS.WTB","TW4_HIPS.WTB","DUMMY.WTB"};
                check(first.mesh_name==names[representation],"selected timberwolf mesh variant");
                // Independently enumerated original OBJ translations: representations
                // change both geometry and attachment offsets, not only mesh IDs.
                const std::array<mech2::math::Vec3,5> hips{{{0,548,66},{-10,661,1},{-10,665,1},{-8,579,75},{-13,814,27}}};
                const std::array<mech2::math::Vec3,5> upper{{{-187,546,0},{-137,600,-20},{-176,559,-1},{-319,558,52},{-206,719,0}}};
                const std::array<mech2::math::Vec3,5> lower{{{-191,368,-157},{-196,351,-168},{-228,416,-226},{-229,386,-198},{-299,518,-272}}};
                near(first.world.translation,hips[representation]);
                near(object_at(scene,4).world.translation,upper[representation]);
                near(object_at(scene,5).world.translation,lower[representation]);
                check(object_at(scene,5).parent_id==object_at(scene,4).id,"original mech parent link");
            } else {
                check(first.mesh_name=="AA"+std::to_string(representation+1)+"_MAIN.WTB","selected aircraft mesh variant");
                near(first.world.translation,{0,10000,0});
                near(object_at(scene,9).world.translation,{165,9980,790});
                near(object_at(scene,10).world.translation,{-169,9980,790});
            }
        }
        check(variants.size()==representations,"representation mesh IDs must differ");
        std::cout<<filename<<": "<<representations<<" representations, "<<count<<" objects each\n";
    }

    // Verify skeletal .3DI animation binding and walk-cycle evaluation on TIMBRWLF.BWD
    auto tw=mech2::load_scene(project,entry(project,"TIMBRWLF.BWD"),0);
    check(tw.anim_id==19&&tw.anim_bindings.size()==10,"TIMBRWLF ANIM and 10 TSK type 3 bindings");
    check(tw.thng_object_ids.size()==2&&tw.eye_object_id==65556,"TIMBRWLF THNG and EYEO bindings");
    for(const auto pofo_id:tw.pofo_object_ids)check(pofo_id!=-1,"TIMBRWLF 8 POFO muzzle origins");
    const auto anim=mech2::load_scene_animation(project,tw);
    check(anim.has_value()&&anim->track_count==10&&anim->frame_count==32,"resolved ANIM:19 .3DI");

    // Frame 0 is rest pose; frame 11 returns to rest pose (closed 0..11 sum == 0)
    const auto rest_foot=object_at(tw,6).world.translation;
    mech2::apply_animation_pose(tw,*anim,0.0F);
    near(object_at(tw,6).world.translation,rest_foot);
    mech2::apply_animation_pose(tw,*anim,2.0F);
    check(std::abs(object_at(tw,1).world.translation.y-610.0F)<1.0F,"pelvis vertical bob at frame 2 (+62)");
    check(std::abs(object_at(tw,6).world.translation.z-rest_foot.z)>50.0F,"left foot swings forward at frame 2");
    mech2::apply_animation_pose(tw,*anim,11.0F);
    near(object_at(tw,6).world.translation,rest_foot);

    // Verify periodic continuity of 6-frame walk cycle [3..8] and torso yaw/pitch pivots
    mech2::apply_walk_cycle_pose(tw,*anim,0.0F);
    const auto loop_start_foot=object_at(tw,6).world.translation;
    mech2::apply_walk_cycle_pose(tw,*anim,1.0F);
    near(object_at(tw,6).world.translation,loop_start_foot);
    mech2::apply_walk_cycle_pose(tw,*anim,0.25F,35.0F,-15.0F);
    check(std::abs(object_at(tw,13).world.translation.x)>20.0F,"torso yaw rotates cockpit head X");

    // Verify recursive multi-document world scene assembly on AMY_SCN1.BWD, PROVWLD1.BWD, PROVPLT1.BWD
    const auto amy_world=mech2::load_world_scene(project,entry(project,"AMY_SCN1.BWD"),0);
    // 69 (AMY_ARE1) + 17 (AMY_ARE2) + 8 (AMY_ARE3) + 4 mechs * 26 + 1 Rifleman * 28 = 226 objects (365 BTHG/XPLO filtered out)
    check(amy_world.objects.size()==226,"AMY_SCN1.BWD assembled world objects with BTHG/XPLO filtered");
    check(amy_world.gps_units.size()==5&&amy_world.navpoints.size()==5,"AMY_SCN1.BWD 5 GPS units and 5 NAVPs");
    near(amy_world.gps_units[0].spawn_position,{80858.0F,5750.0F,-83068.0F});
    near(amy_world.gps_units[1].spawn_position,{37955.0F,2000.0F,-29233.0F});

    const auto prov_world=mech2::load_world_scene(project,entry(project,"PROVWLD1.BWD"),0);
    check(prov_world.objects.size()==65,"PROVWLD1.BWD 65 mountain/structure objects");
    const auto prov_plt=mech2::load_world_scene(project,entry(project,"PROVPLT1.BWD"),0);
    check(prov_plt.objects.size()==65,"PROVPLT1.BWD companion PROVWLD1.BWD fallback assembly");
}
}
int main(int argc,char** argv) {
    try {synthetic();subtree_pose();if(argc>1)corpus(argv[1]);std::cout<<"Scene tests passed\n";}
    catch(const std::exception& error) {std::cerr<<error.what()<<'\n';return 1;}
}
