#include "mech2/bwd.hpp"
#include "mech2/scene.hpp"
#include "scene_fixture.hpp"
#include <algorithm>
#include <limits>
#include <cassert>
#include <cmath>
#include <fstream>
#include <iterator>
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
    // FUN_1003fce0 scales the vertices it stores and FUN_100294f0 takes the face normals from
    // them: each object's faces carry the normals of its own scale.
    for(const auto& object:scene.objects)for(const auto& mesh:object.meshes)for(const auto& face:mesh.faces) {
        const auto n=mech2::native_face_normal(mesh.vertices,face.indices,{object.scale.x,object.scale.y,object.scale.z});
        check(n[0]==face.normal_x&&n[1]==face.normal_y&&n[2]==face.normal_z,"face normals follow the object's scale");
    }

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
    { // FUN_100196a0 sets the two torso nodes' rotations outright each frame (FUN_1000ffe0), so
      // a rotation track bound to THNG 0 or 1 leaves nothing; its translation track does, and
      // so does a rotation track on any other joint.
        mech2::Scene mech;
        const auto part=[&](std::int32_t id,std::int32_t parent,mech2::math::Vec3 at) {
            mech2::SceneObject o;
            o.id=id;o.parent_id=parent;o.raw_id=static_cast<std::int16_t>(id);
            o.raw_parent_id=static_cast<std::int16_t>(parent);
            o.base_local=o.local=o.world=make_transform({},at);
            mech.objects.push_back(o);
        };
        part(1,-1,{0,0,0});part(2,1,{0,100,0});part(3,2,{0,50,0});part(4,3,{0,0,40});part(5,3,{0,20,0});part(6,5,{0,0,40});
        // Hip 2 pitches (track 0); torso 3 pitches (track 1) and rises (track 2); the pitch
        // node 5 rolls (track 3).
        mech.anim_bindings={{2,2,70,129,0},{3,3,70,1,1},{3,3,70,1,2},{5,5,70,1,3}};
        mech.thng_object_ids={3,5};
        mech2::Animation gait;
        gait.tracks.resize(4);
        gait.tracks[0].track_type=3;gait.tracks[1].track_type=3;gait.tracks[2].track_type=1;gait.tracks[3].track_type=5;
        const std::array<float,4> turned{{0.0F,30.0F,7.0F,45.0F}};
        const auto identity=make_transform({}).rotation;
        const auto rotation_near=[](const std::array<float,9>& a,const std::array<float,9>& b) {
            for(std::size_t i=0;i<9;++i)if(std::abs(a[i]-b[i])>1e-5F)return false;
            return true;
        };
        mech2::apply_track_deltas_pose(mech,gait,turned,0.0F,0.0F);
        check(rotation_near(mech.objects[2].local.rotation,identity),"a rotation track does not turn the twist node");
        near(mech.objects[2].local.translation,{0,57,0});          // Its translation track stays.
        check(rotation_near(mech.objects[4].local.rotation,identity),"nor the pitch node");
        near(mech.objects[3].world.translation,{0,157,40});        // The eye under it keeps its place.
        const std::array<float,4> hip{{20.0F,0.0F,0.0F,0.0F}};
        mech2::apply_track_deltas_pose(mech,gait,hip,0.0F,0.0F);
        check(!rotation_near(mech.objects[1].local.rotation,identity),"a rotation track turns any other joint");
        mech2::apply_track_deltas_pose(mech,gait,turned,90.0F,0.0F);
        check(rotation_near(mech.objects[2].local.rotation,make_transform({0.0F,90.0F,0.0F}).rotation),
              "the twist node holds the twist alone");
        mech2::apply_subtree_track_deltas(mech,1,gait,turned,0.0F,0.0F);
        check(rotation_near(mech.objects[2].local.rotation,identity)&&rotation_near(mech.objects[4].local.rotation,identity),
              "the world subtree pose follows the same rule");
        near(mech.objects[2].local.translation,{0,57,0});
    }
    std::cout<<"[PASS] world subtree gait posing\n";
}
// FUN_100260a0(mover, 1): located parts take the variant-1 POLY and subtype on their
// variant-0 objects; location-0 and 0x70 nodes are hidden; absent variants fall back.
void mesh_levels() {
    // A level-of-detail mesh's switch distance is the number after the first '_' of its
    // name, read as std::from_chars reads a float (these are its results); the port has its
    // own reader because Apple's libc++ has none for floats.
    const float inf=std::numeric_limits<float>::infinity();
    const std::pair<const char*,float> cases[]={
        {"120",120.0f},{"1.5e3",1500.0f},{"-2",-2.0f},{"+5",0.0f},{" 7",0.0f},{"0x10",0.0f},{"12abc",12.0f},
        {"",0.0f},{"INFO",inf},{".5",0.5f},{"5.",5.0f},{"1e",1.0f},{"1e+",1.0f},{"-",0.0f},{".",0.0f},
        {"-.25e-1x",-0.025f},{"3000000000",3.0e9f},{"1e39",0.0f},{"0.1",0.1f},{"16777217",16777216.0f},
        {"1e-46",0.0f},{"-inf",-inf},{"Infinity9",inf},{"0.000",0.0f},{"1_2",1.0f}};
    mech2::SceneObject object;
    for(const auto& [suffix,expected]:cases) {
        mech2::Mesh mesh;
        mesh.name=std::string("M_")+suffix;
        mesh.flags=0x1000;
        object.meshes={mesh};
        const auto levels=mech2::native_mesh_levels(object);
        if(levels.size()!=1||levels.front().threshold!=expected)
            std::cerr<<"mesh level \""<<suffix<<"\": "<<levels.front().threshold<<" not "<<expected<<'\n';
        assert(levels.size()==1&&levels.front().threshold==expected);
    }
    // FUN_10029120: the levels are ordered by distance, equal ones in mesh order.
    object.meshes.clear();
    for(const char* name:{"M_300","M_100","N_300","M_200"}) {
        mech2::Mesh mesh;
        mesh.name=name;
        mesh.flags=0x1000;
        object.meshes.push_back(std::move(mesh));
    }
    const auto ordered=mech2::native_mesh_levels(object);
    assert(ordered.size()==4&&ordered[0].begin==1&&ordered[1].begin==3&&ordered[2].begin==0&&ordered[3].begin==2);
    mech2::Mesh nan;
    nan.name="M_nanometre";
    nan.flags=0x1000;
    object.meshes={nan};
    assert(std::isnan(mech2::native_mesh_levels(object).front().threshold));
    // Without the flag the meshes are one level at distance 0, whatever their names say.
    object.meshes[0].flags=0;
    object.meshes[0].name="M_120";
    assert(mech2::native_mesh_levels(object).size()==1&&mech2::native_mesh_levels(object).front().threshold==0.0f);
}

void wreck_parts() {
    using mech2::math::make_transform;
    const auto part=[](std::int32_t id,std::int32_t parent,std::uint16_t mesh,std::uint32_t flags,float y) {
        mech2::SceneObject o;
        o.id=id;o.parent_id=parent;o.raw_id=static_cast<std::int16_t>(id&0xffff);
        o.raw_parent_id=static_cast<std::int16_t>(parent<0?parent:parent&0xffff);
        o.mesh_id=mesh;o.mesh_name="M"+std::to_string(mesh);o.flags=flags;
        o.meshes.resize(1);o.base_local=o.local=o.world=make_transform({},{0,y,0});
        return o;
    };
    mech2::Scene intact,variant1;
    intact.objects={part(10,-1,1,0,0),part(11,10,5,0,10),part(12,11,7,0x70,20),part(13,10,9,0,30)};
    intact.object_locations={{11,3},{12,2},{13,4}};
    variant1.objects={part(10,-1,2,0,1),part(11,10,6,0xa0,99),part(12,11,8,0x70,21)};
    const auto wreck=mech2::native_wreck_scene(intact,variant1);
    check(wreck.objects[0].meshes.empty()&&wreck.objects[0].mesh_id==1,"location-0 node hidden, not swapped");
    check(wreck.objects[1].mesh_id==6&&wreck.objects[1].mesh_name=="M6"&&wreck.objects[1].meshes.size()==1&&
          (wreck.objects[1].flags&0xf0u)==0xa0u,"located part takes the variant-1 POLY and subtype");
    near(wreck.objects[1].local.translation,{0,10,0}); // Variant-0 part object transform.
    check(wreck.objects[2].mesh_id==8&&wreck.objects[2].meshes.empty(),"variant-1 0x70 node hidden");
    check(wreck.objects[3].mesh_id==9&&wreck.objects[3].meshes.size()==1,"variant 0 copied forward (FUN_10025ef0)");
    mech2::Scene world;
    world.objects={part(0x20000,-1,50,0,0)};
    for(auto object:intact.objects) {
        object.id|=0x30000;if(object.parent_id>=0)object.parent_id|=0x30000;
        world.objects.push_back(object);
    }
    world.objects.push_back(part(0x4000b,-1,5,0,0)); // Same raw ID 11, another mover.
    mech2::apply_wreck_subtree(world,0x3000a,wreck);
    check(world.objects[0].mesh_id==50&&world.objects[5].mesh_id==5&&world.objects[5].meshes.size()==1,
          "parts outside the subtree keep their nodes");
    check(world.objects[1].meshes.empty()&&world.objects[2].mesh_id==6&&(world.objects[2].flags&0xf0u)==0xa0u&&
          world.objects[3].meshes.empty()&&world.objects[4].mesh_id==9,"world subtree takes the wreck parts");
    near(world.objects[2].local.translation,{0,10,0});
    std::cout<<"[PASS] FUN_100260a0 wreck parts\n";
}
// ASND (0x1003bdd2): word -1 resolves the C string at payload +2 through TABL 11;
// a project without that table leaves -1. GP payload +2 is the object class.
void control_chunks() {
    TemporaryProject fixture;
    const auto chunk=[](const std::string& tag,std::int16_t word0,std::int16_t word1,const std::string& name) {
        Bytes b(12+name.size()+1);text(b,0,tag);put32(b,4,static_cast<std::uint32_t>(b.size()));
        put16(b,8,static_cast<std::uint16_t>(word0));
        if(name.empty())put16(b,10,static_cast<std::uint16_t>(word1));else text(b,10,name);
        return b;
    };
    auto project=fixture.load({object(0,-1),chunk("GP",0,4,""),chunk("ASND",-1,0,"footstep_long1")});
    auto scene=mech2::load_scene(project,entry(project));
    check(scene.mover_class==4&&scene.footstep_sound==-1&&scene.footstep_sound_name=="footstep_long1",
          "GP class and the whole ASND name; no TABL 11 keeps -1");
    check(mech2::native_sound_table_id(project,"footstep_long1")==-1,"absent SNDTABLE");
    std::cout<<"[PASS] ASND/GP control chunks\n";
}
void corpus(const std::filesystem::path& path) {
    const auto project=mech2::Project::load(path);
    // FUN_10025c20 on TABL 11 (SNDTABLE): 411 entries, the decoded entry 411 is compared too.
    check(mech2::native_sound_table_id(project,"mecfsmed")==214&&mech2::native_sound_table_id(project,"MECFSMED")==214,
          "SNDTABLE MECFSMED is 214, case-insensitively");
    check(mech2::native_sound_table_id(project,"ALLPOINT")==2&&mech2::native_sound_table_id(project,"TAUPDBFS")==1123&&
          mech2::native_sound_table_id(project,"NOSUCHSND")==-1,"SNDTABLE first, one-past-count and absent names");
    {
        const auto timber=mech2::load_scene(project,entry(project,"TIMBRWLF.BWD"));
        check(timber.footstep_sound==214&&timber.footstep_sound_name=="mecfsmed"&&timber.mover_class==1,
              "TIMBRWLF ASND 214 mecfsmed, GP class 1");
        check(mech2::load_scene(project,entry(project,"TANKA.BWD")).mover_class==4&&
              mech2::load_scene(project,entry(project,"VEHICLEG.BWD")).mover_class==4&&
              mech2::load_scene(project,entry(project,"VEHICLEA.BWD")).mover_class==2,"GP classes 4 and 2");
        const auto wreck=mech2::native_wreck_scene(timber,mech2::load_scene(project,entry(project,"TIMBRWLF.BWD"),1));
        std::size_t shown=0;
        for(const auto& o:wreck.objects)shown+=!o.meshes.empty();
        // OBJL-located, non-0x70 parts: raw 1, 4..13, 22, 24.
        check(shown==13&&object_at(wreck,1).mesh_name=="TW2_HIPS.WTB","TIMBRWLF wreck shows 13 variant-1 parts");
        near(object_at(wreck,1).world.translation,{0,548,66}); // Variant-0 hips placement.
    }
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
    {
        // Silent Thunder's TLAMTNWA mountains stand at scale (2, 1, 2). The slope beside Nav Alpha
        // rises 35 degrees in the mesh's own units and 19.5 as placed, and its face normal is the
        // placed one (FUN_1003fce0 scales, then FUN_100294f0): the original draws it from above
        // while the 'Mech climbs it.
        const auto pink=mech2::load_world_scene(project,entry(project,"PINKSCN1.BWD"),0);
        std::size_t mountains=0,slopes=0;
        for(const auto& object:pink.objects) {
            if(object.mesh_name!="TLAMTNWA.WTB")continue;
            const double sx=object.scale.x,sy=object.scale.y,sz=object.scale.z;
            if(sx!=2||sy!=1||sz!=2)continue;
            ++mountains;
            for(const auto& mesh:object.meshes)for(const auto& face:mesh.faces) {
                if(face.indices.size()!=3)continue;
                const auto& a=mesh.vertices[face.indices[0]];
                const auto& b=mesh.vertices[face.indices[1]];
                const auto& c=mesh.vertices[face.indices[2]];
                // Each scaled edge lies in the face's plane.
                const double e1[3]{sx*(b.x-a.x),sy*(b.y-a.y),sz*(b.z-a.z)},e2[3]{sx*(c.x-b.x),sy*(c.y-b.y),sz*(c.z-b.z)};
                const double ab=face.normal_x*e1[0]+face.normal_y*e1[1]+face.normal_z*e1[2];
                const double bc=face.normal_x*e2[0]+face.normal_y*e2[1]+face.normal_z*e2[2];
                check(std::abs(ab)<1e-3*(std::abs(e1[0])+std::abs(e1[1])+std::abs(e1[2])+1)&&
                      std::abs(bc)<1e-3*(std::abs(e2[0])+std::abs(e2[1])+std::abs(e2[2])+1),
                      "a scaled mountain's face normal is its placed face's");
                ++slopes;
            }
        }
        check(mountains>=1&&slopes>=100,"PINKSCN1 has a TLAMTNWA mountain at scale (2, 1, 2)");
    }
    const auto amy_world=mech2::load_world_scene(project,entry(project,"AMY_SCN1.BWD"),0);
    {
        // FUN_100215d0's FUN_100260a0(target, 0): the target camera draws a mover's subtree alone
        // in representation 0, whatever the main view's distance chose.
        auto far_world=mech2::load_scene(project,entry(project,"TIMBRWLF.BWD"));
        const auto root=far_world.objects.front().id;
        mech2::bind_mover_representations(far_world,root,project,entry(project,"TIMBRWLF.BWD"));
        check(far_world.mover_representations.size()==1,"the Timber Wolf's representations are bound");
        mech2::apply_mover_representations(far_world,{1.0e7f,0.0f,1.0e7f},1.0f,-1,false); // Its last level.
        check(far_world.mover_representations.front().current==3,"far away it is at representation 3");
        far_world.objects.push_back(far_world.objects.front()); // Something outside the subtree.
        far_world.objects.back().id=999999;far_world.objects.back().parent_id=-1;
        const auto near_scene=mech2::mover_representation_scene(far_world,root,0);
        check(near_scene.objects.size()+1==far_world.objects.size(),"the subtree alone");
        std::size_t differing=0,subtree=0;
        for(const auto& object:near_scene.objects) {
            const auto original=std::find_if(far_world.objects.begin(),far_world.objects.end(),
                [&](const auto& o){return o.id==object.id;});
            check(original!=far_world.objects.end(),"the subtree's objects are the world's");
            near(object.world.translation,original->world.translation);
            ++subtree;
            differing+=object.mesh_name!=original->mesh_name;
        }
        check(differing>subtree/2,"representation 0's meshes replace the far level's");
        const auto same=mech2::mover_representation_scene(far_world,root,3);
        for(const auto& object:same.objects) {
            const auto original=std::find_if(far_world.objects.begin(),far_world.objects.end(),
                [&](const auto& o){return o.id==object.id;});
            check(object.mesh_name==original->mesh_name,"the current representation is kept as it is");
        }
    }
    // 69 (AMY_ARE1) + 17 (AMY_ARE2) + 8 (AMY_ARE3) + 4 mechs * 26 + 1 Rifleman * 28 = 226 objects (365 BTHG/XPLO filtered out)
    check(amy_world.objects.size()==226,"AMY_SCN1.BWD assembled world objects with BTHG/XPLO filtered");
    check(amy_world.gps_units.size()==5&&amy_world.navpoints.size()==5,"AMY_SCN1.BWD 5 GPS units and 5 NAVPs");
    near(amy_world.gps_units[0].spawn_position,{80858.0F,5750.0F,-83068.0F});
    near(amy_world.gps_units[1].spawn_position,{37955.0F,2000.0F,-29233.0F});
    // FUN_1003c320 runs the TSK chunks of every included document: AMY_ARE2's drawbridge
    // path task names its raw object 2, which is 0x90002 (S_1DBRDG) in the world.
    bool bridge=false;
    for(const auto& record:amy_world.task_records) {
        const std::string descriptor(record.payload.begin()+6,std::find(record.payload.begin()+6,record.payload.end(),0));
        if(descriptor=="2;oneshot,norotate,bridge") bridge=record.object_base+2==0x90002;
    }
    check(bridge,"AMY_ARE2's drawbridge task is collected with its document's object base");
    check(std::any_of(amy_world.objects.begin(),amy_world.objects.end(),
              [](const auto& o){return o.id==0x90002;}),"object 0x90002 exists");
    check(std::all_of(amy_world.task_records.begin(),amy_world.task_records.end(),
              [](const auto& r){return r.chunk;}),"AMY_SCN1's world tasks find their chunks");
    // 0x1003cefe: a TSK whose object is not in the load's chunk table goes on the global list,
    // where FUN_1000f370's init fails. BRONSCN1's four helicopter units carry a type 4 task on
    // their GPS model's root, which is no chunk; its other 18 sound tasks sit inside BLKs.
    const auto bron=mech2::load_world_scene(project,entry(project,"BRONSCN1.BWD"),0);
    int listed=0,unlisted=0;
    for(const auto& record:bron.task_records)
        if(record.payload.size()>=2&&record.payload[0]==4&&record.payload[1]==0) (record.chunk?listed:unlisted)++;
    check(listed==18&&unlisted==4,"BRONSCN1: 18 sound tasks on chunks, 4 helicopter tasks off the table");

    // WARHAWK.BWD's root is its own parent; TURRETB.BWD's fourth OBJ group repeats REPR 2.
    const auto warhawk=mech2::load_scene(project,entry(project,"WARHAWK.BWD"));
    check(!warhawk.objects.empty()&&warhawk.objects.front().raw_parent_id==-1,"a self-parented root loads as a root");
    const auto turret=mech2::load_scene(project,entry(project,"TURRETB.BWD"),2);
    check(turret.representation_count==3&&turret.objects.size()==8&&turret.objects[1].mesh_id==4182,
          "a repeated REPR group replaces the variant's records");
    // MW2SHELL.DLL FUN_10001b41: the player's userstar.bwd lets the UserStar missions load.
    auto shell=mech2::Project::load(path);
    const auto star=mech2::native_shell_star(shell,{{"MDG00STD","Player"},{"nva00std","Wing"}},0,0);
    const auto chunks=mech2::parse_bwd(star);
    check(chunks.size()==4&&chunks[2].tag=="GPS"&&chunks[2].payload.size()==0x54,"REV/DTBL header and 0x5c GPS records");
    const auto& player=chunks[2].payload;const auto& wing=chunks[3].payload;
    check(player[5]==1&&player[6]==0&&player[0x18]==6&&player[0x1a]==0&&player[0x1b]==4,
          "the player leads with AI 0, nav slot 6, flags 0x400");
    check(wing[5]==0&&wing[6]==2,"a wingman follows with AI 2");
    shell.add_loose_document("userstar.bwd",star);
    const auto red=mech2::load_world_scene(shell,entry(shell,"RED_SCN1.BWD"),0);
    check(!red.gps_units.empty()&&red.gps_units[0].is_ai==0&&red.gps_units[0].mek_name=="MDG00STD"&&
          red.gps_units[0].bwd_name=="maddog","RED_SCN1 reads the generated UserStar");
    // Proving Grounds reads the disc's loose EN0xSTAR.BWD enemy stars from the game directory.
    for(const auto* name:{"EN01STAR.BWD","EN02STAR.BWD","EN03STAR.BWD","EN04STAR.BWD","EN05STAR.BWD"}) {
        std::ifstream in(path.parent_path()/name,std::ios::binary);
        if(in)shell.add_loose_document(name,std::vector<std::uint8_t>((std::istreambuf_iterator<char>(in)),{}));
    }
    if(shell.loose_document("EN01STAR.BWD")) {
        const auto proving=mech2::load_world_scene(shell,entry(shell,"PROVSCN1.BWD"),0);
        check(proving.gps_units.size()>=3&&proving.gps_units[0].is_ai==0,"PROVSCN1 loads the player and the disc's enemy stars");
    }
    const auto prov_world=mech2::load_world_scene(project,entry(project,"PROVWLD1.BWD"),0);
    check(prov_world.objects.size()==65,"PROVWLD1.BWD 65 mountain/structure objects");
    const auto prov_plt=mech2::load_world_scene(project,entry(project,"PROVPLT1.BWD"),0);
    check(prov_plt.objects.size()==65,"PROVPLT1.BWD companion PROVWLD1.BWD fallback assembly");
}
}
// FUN_10011ad0: a node with children recentres once the camera is past the threshold.
void scrolling_ground() {
    mech2::Scene scene;
    mech2::SceneObject node;node.id=7;scene.objects.push_back(node);
    scene.scrolling_ground=7;scene.scrolling_cell_size=0x4000;scene.scrolling_threshold=9216;
    scene.scrolling_by_distance=true;
    check(!mech2::update_scrolling_ground(scene,{9000,0,0}),"inside the threshold the ground stays");
    check(mech2::update_scrolling_ground(scene,{9300,0,-20000}),"past it the ground recentres");
    check(scene.scrolling_cell_x==1&&scene.scrolling_cell_z==-1,"cells round half away from zero");
    near(scene.objects[0].local.translation,{16384,0,-16384});
    scene.scrolling_by_distance=false;
    check(mech2::update_scrolling_ground(scene,{40000,0,-100}),"a childless node snaps every update");
    check(scene.scrolling_cell_x==2&&scene.scrolling_cell_z==0,"childless cells truncate toward zero");
    // FUN_10011c30: terrain textmaps off hides the node; on shows and relinks it.
    mech2::set_scrolling_ground_visible(scene,false);
    check(scene.objects[0].hidden,"terrain textmaps off hides the SCRG ground");
    const auto clock=scene.render_relink_clock;
    mech2::set_scrolling_ground_visible(scene,true);
    check(!scene.objects[0].hidden&&scene.render_relink_clock>clock,"turning them on shows and relinks it");
}

// FUN_1002dbd0: class 0x10 / 0x60 nodes turn their local +z toward the camera (x/z only);
// the map turns them to heading 180 at pitch -45. Other classes keep their rotation.
void face_sprites() {
    mech2::Scene scene;
    mech2::SceneObject fire;fire.id=1;fire.flags=0x10;fire.local.translation=fire.world.translation={1000,0,0};
    auto smoke=fire;smoke.id=2;smoke.flags=0x60;smoke.local.translation=smoke.world.translation={0,0,4000};
    auto wall=fire;wall.id=3;wall.flags=0x00;
    scene.objects={fire,smoke,wall};
    mech2::face_scene_sprites(scene,{1000,500,5000},false);
    const auto facing=[&](std::size_t i){ // where local +z points (column 2 of the row-major matrix)
        const auto& r=scene.objects[i].world.rotation;return mech2::math::Vec3{r[2],r[5],r[8]};};
    near(facing(0),{0,0,1});   // camera straight down +z from the fire
    near(facing(1),{0.70710678f,0,0.70710678f}); // camera at +x, +z from the smoke: heading 45
    near(facing(2),{0,0,1});   // the wall is untouched (identity)
    near(scene.objects[0].world.translation,{1000,0,0});
    mech2::face_scene_sprites(scene,{1000,500,5000},true);
    const auto expected=mech2::math::make_transform({-45,180,0}).rotation;
    bool same=true;for(std::size_t k=0;k<9;++k)same=same&&std::abs(scene.objects[0].world.rotation[k]-expected[k])<1e-5f;
    check(same,"the map turns sprites to heading 180, pitch -45");
}

int main(int argc,char** argv) {
    try {face_sprites();scrolling_ground();synthetic();subtree_pose();mesh_levels();wreck_parts();control_chunks();if(argc>1)corpus(argv[1]);std::cout<<"Scene tests passed\n";}
    catch(const std::exception& error) {std::cerr<<error.what()<<'\n';return 1;}
}
