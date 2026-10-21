#include "mech2/native_effects.hpp"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <filesystem>
#include <iostream>

namespace {
using namespace mech2;
bool close(float a,float b,float tolerance=0.001f){return std::abs(a-b)<tolerance;}
Scene fixture(std::initializer_list<int> types) {
    Scene scene;int id=10;
    for(const int type:types) {
        SceneObject object;object.id=id;object.raw_id=static_cast<std::int16_t>(id);
        object.type=6;object.raw_parent_id=-1;object.parent_id=-1;
        Mesh mesh;mesh.vertices={{-2,-2,-2},{2,2,2}};object.meshes.push_back(mesh);
        scene.effect_templates.push_back(object);
        scene.effect_slots.push_back({id,static_cast<std::int16_t>(id),static_cast<std::int16_t>(type)});++id;
    }
    return scene;
}
void test_signed_stream() {
    NativeRandomSequence random(0),unsigned_only(0);
    constexpr std::array<int,10> expected{-357,-347,1573,-215,475,1330,2605,-447,504,577};
    for(const auto value:expected)assert(random.next_signed()==value);
    assert(random.next(1000)==unsigned_only.next(1000));
    random.reset(0);assert(random.next_signed()==expected[0]);
    const auto first=random.next_signed();
    for(int i=0;i<126;++i)random.next_signed();
    assert(random.next_signed()==first);
}
void test_kick() { // FUN_10015d30
    NativeDebris d;d.velocity={8,0,0};
    kick_debris(d,{2,0,0});
    assert(d.velocity.x==6.0f); // |2| < |8|: scaled to 2/8*2 = 0.5, then the push added.
    d.velocity={1,0,0};
    kick_debris(d,{0,0,4});
    assert(d.velocity.x==1.0f && d.velocity.z==4.0f); // A stronger push is only added.
}

void test_type_partitions_and_debris() {
    NativeEffectPool pool;NativeRandomSequence random(0),expected(0);
    auto scene=fixture({0,0,0,0,9,11,11,11,11,11,11,11,11});
    bind_native_effect_pool(pool,scene);
    // Unassigned type19 cannot steal free type0/9 models, and consumes no RNG.
    assert(native_spawn_effect(pool,3|kNativeHitTarget,{}, {},0,0,random).empty());
    assert(random.next(999)==expected.next(999));
    for(int i=0;i<3;++i)assert(native_spawn_effect(pool,0,{}, {},0,0,random).front().spawned);
    assert(native_spawn_effect(pool,0,{}, {},0,0,random).empty());
    assert(native_spawn_effect(pool,0,{500,0,0},{},0,0,random).front().spawned); // Strict <500.
    assert(pool.active.size()==4);
    advance_native_effects(pool,271,random);
    assert(pool.active.empty());
    assert(!pool.slots[0].active&&pool.slots[0].type==0); // Partition survives expiry.
    pool.allow_three_nearby=false;
    assert(native_spawn_effect(pool,0,{}, {},0,0,random).front().spawned);
    assert(native_spawn_effect(pool,0,{}, {},0,0,random).empty());

    bind_native_effect_pool(pool,scene);
    NativeRandomSequence debris_random(0),unsigned_reference(0);
    const auto debris=native_spawn_effect(pool,11|kNativeHitMech,{0,1000,0},{},0,90,debris_random);
    assert(debris.size()==4);
    for(const auto& spawn:debris)assert(spawn.spawned&&spawn.type==11&&spawn.decal_size==4);
    assert(pool.active.front().remaining_ticks==1810); // FUN10044470 does not add this frame's ticks.
    assert(debris_random.next(997)==unsigned_reference.next(997));
    const auto& first=pool.debris[0];
    const float denominator=(0.0296f*33.783783f)*1024.0f;
    assert(close(first.velocity.x,-357.0f/denominator*5.5f));
    assert(close(first.velocity.z,-347.0f/denominator*5.5f));
    assert(close(first.velocity.y,(1573.0f+1024.0f)/denominator*5.5f));
    assert(close(first.angular_velocity.x,-215.0f*0.5f/1024.0f));
    advance_native_effects(pool,1,debris_random);
    assert(pool.active[0].position.y==1000); // Pool origin remains fixed.
    assert(pool.active[0].pose.translation.y>1000); // Physical model moves separately.
    // Only the four remaining type11 slots can be used by a request for sixteen.
    const auto second=native_spawn_effect(pool,11|kNativeHitKind7,{0,1000,0},{},0,0,debris_random);
    assert(second.size()==4);
    assert(native_spawn_effect(pool,11,{}, {},0,0,debris_random).empty());
    NativeEffectPool full;bind_native_effect_pool(full,scene);
    for(auto& physical:full.debris){physical.active=true;physical.effect_slot=255;}
    assert(native_spawn_effect(full,11,{}, {},0,0,debris_random).empty());
    assert(full.active.empty());
}
void test_models_camera_and_lights() {
    NativeEffectPool pool;NativeRandomSequence random;
    auto scene=fixture({3,6,6,23,10});
    scene.effect_slots[4].object_id=-1; // A model-less unpooled/no-flash row is valid.
    bind_native_effect_pool(pool,scene);
    pool.camera.enabled=true;pool.camera.position={};pool.camera.focus={10000,200,300};
    pool.camera.word28=27;pool.camera.word2a=5;pool.camera.auxiliary=123;
    const auto first=native_spawn_effect(pool,3,{100,0,0},{90,0,0},-1,6,random);
    assert(first.front().flash==1&&pool.camera.active&&pool.camera.selected_slot==0);
    assert(pool.camera.word28==0&&pool.camera.word2a==64&&pool.camera.auxiliary==0);
    assert(pool.lights.front().light_id==10&&pool.lights.front().mode==2);
    const auto farther=native_spawn_effect(pool,6,{2000,0,0},{1990,0,0},-1,0,random);
    assert(farther.front().spawned&&farther.front().flash==-1&&pool.camera.selected_slot==0);
    const auto nearer=native_spawn_effect(pool,6,{50,0,0},{40,0,0},-1,0,random);
    assert(nearer.front().flash==2&&pool.camera.selected_slot==2);
    pool.camera.light_transition_active=true;
    advance_native_effects(pool,1000,random);
    assert(pool.active.size()==1&&pool.active[0].slot==2); // Selected camera owner waits for light driver.
    assert(pool.areas.size()==3); // Area callbacks precede expiry, including final frame.
    assert(pool.areas[0].damage==1000.0f/256.0f);
    pool.camera.light_transition_active=false;
    advance_native_effects(pool,0,random);
    assert(pool.active.empty()&&pool.camera.restore_requested&&!pool.camera.active);
    assert(pool.camera.focus.x==10000&&pool.camera.focus.y==200&&pool.camera.focus.z==300);
    assert(pool.camera.word28==27&&pool.camera.word2a==5&&pool.camera.auxiliary==123);

    pool.pending_mount=math::make_transform({0,90,0},{50,60,70});
    const auto muzzle=native_spawn_effect(pool,23,{}, {},-2,3,random);
    assert(muzzle.front().spawned&&!pool.pending_mount);
    assert(pool.active.front().pose.translation.x==50&&pool.active.front().pose.translation.y==60);
    const auto silent=native_spawn_effect(pool,10,{}, {},-2,0,random);
    assert(silent.size()==1&&!silent.front().spawned);
    // A child follows its original model hierarchy through the emitted pose.
    SceneObject child=scene.effect_templates[3];child.id=100;child.parent_id=13;child.raw_parent_id=13;
    child.world.translation={1,0,0};scene.effect_templates.push_back(child);
    const auto geometry=native_effect_scene(pool,scene);
    assert(geometry.objects.size()==2);
    assert(close(geometry.objects[1].world.translation.x,50));
    assert(close(geometry.objects[1].world.translation.z,69));
}
void test_original(const std::filesystem::path& path) {
    const auto project=Project::load(path);
    const auto find=[&](std::string name)->const Entry&{
        const auto it=std::find_if(project.entries().begin(),project.entries().end(),[&](const auto& e){return e.filename==name;});
        assert(it!=project.entries().end());return *it;
    };
    const auto scene=load_world_scene(project,find("AMY_SCN1.BWD"));
    assert(!scene.effect_slots.empty()&&!scene.effect_templates.empty());
    NativeEffectPool pool;bind_native_effect_pool(pool,scene);
    for(std::size_t i=0;i<scene.effect_slots.size();++i) {
        assert(pool.slots[i].type==scene.effect_slots[i].type);
        assert(pool.slots[i].light_id==scene.effect_slots[i].light_id);
        if(scene.effect_slots[i].object_id!=-1)assert(pool.slots[i].model_available);
    }
    const auto debris=std::count_if(pool.slots.begin(),pool.slots.end(),[](const auto& s){return s.type==11&&s.model_available;});
    assert(debris>0);
    NativeRandomSequence random;
    const auto spawn=native_spawn_effect(pool,11,{0,1000,0},{},-2,0,random);
    assert(spawn.size()==std::min<std::size_t>(8,static_cast<std::size_t>(debris)));
    const auto geometry=native_effect_scene(pool,scene);
    assert(!geometry.objects.empty());
    for(const auto& o:geometry.objects)assert(!o.meshes.empty());
    std::cout<<"Original XPLO slots="<<scene.effect_slots.size()<<", type11="<<debris<<", templates="<<scene.effect_templates.size()<<'\n';
}
}
int main(int argc,char**argv) {
    test_signed_stream();test_kick();test_type_partitions_and_debris();test_models_camera_and_lights();
    if(argc>1)test_original(argv[1]);
    std::cout<<"Native effect allocation, debris, camera, lights and geometry regressions passed\n";
}
