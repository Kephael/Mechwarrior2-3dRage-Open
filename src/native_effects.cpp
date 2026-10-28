#include "mech2/native_effects.hpp"
#include "mech2/native_metric.hpp"
#include "mech2/movement.hpp"

#include <algorithm>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <stdexcept>
#include <unordered_map>

namespace mech2 {
namespace {
math::Transform inverse_rigid(const math::Transform& t) {
    math::Transform result;
    for(std::size_t r=0;r<3;++r)for(std::size_t c=0;c<3;++c)result.rotation[r*3+c]=t.rotation[c*3+r];
    result.translation=result.apply({-t.translation.x,-t.translation.y,-t.translation.z});
    return result;
}
NativeEffect* active_slot(NativeEffectPool& pool,std::size_t slot) {
    const auto found=std::find_if(pool.active.begin(),pool.active.end(),
        [slot](const auto& e){return e.slot==slot;});
    return found==pool.active.end()?nullptr:&*found;
}
void start_camera(NativeEffectPool& pool,NativeEffect& effect,math::Vec3 back,NativeEffectSpawn& event) {
    auto& view=pool.camera;
    if(!native_effect_types()[static_cast<std::size_t>(effect.type)].camera_flash || !view.enabled)return;
    const auto horizontal=[&](math::Vec3 p){const float x=p.x-view.position.x,z=p.z-view.position.z;return x*x+z*z;};
    if(view.active && horizontal(view.focus)<=horizontal(effect.position))return;
    if(!view.active) {
        view.saved_focus=view.focus;
        view.saved_word28=view.word28;view.saved_word2a=view.word2a;
        view.saved_auxiliary=view.auxiliary;
        view.word2a=static_cast<std::int16_t>(view.word2a-10);
        if(view.word2a<0 || view.word2a>255)view.word2a=64;
        view.word28=0;view.auxiliary=0;view.active=true;
    }
    view.selected_slot=effect.slot;
    view.focus=back;
    event.flash=native_effect_types()[static_cast<std::size_t>(effect.type)].flash;
}
// FUN_100156f0's launch, shared by effect debris and detached parts.
void launch(const NativeEffectPool& pool,NativeDebris& debris,NativeRandomSequence& random) {
    auto* found=&debris;
    found->acceleration_y=-pool.gravity*0.0296f;
    // DAT_1017ede4 = DAT_1017ede0 * 33.783783, retained as floats.
    const float earth=pool.gravity*0.0296f*33.783783f;
    const long double denominator=static_cast<long double>(earth)*1024.0L;
    const auto linear=[&](std::int32_t sample){return static_cast<float>(static_cast<long double>(sample)/denominator*5.5L);};
    found->velocity.x=linear(random.next_signed());
    found->velocity.z=linear(random.next_signed());
    found->velocity.y=linear(random.next_signed()+1024);
    found->angular_velocity.x=static_cast<float>(random.next_signed())*0.5f/1024.0f;
    found->angular_velocity.y=static_cast<float>(random.next_signed())*0.5f/1024.0f;
    found->angular_velocity.z=static_cast<float>(random.next_signed())*0.5f/1024.0f;
}
void launch_debris(NativeEffectPool& pool,NativeEffect& effect,NativeRandomSequence& random) {
    auto found=std::find_if(pool.debris.begin(),pool.debris.end(),[&](const auto& d){return d.active&&d.effect_slot==effect.slot;});
    if(found==pool.debris.end())found=std::find_if(pool.debris.begin(),pool.debris.end(),[](const auto& d){return !d.active;});
    if(found==pool.debris.end())return;
    *found={};found->active=true;found->effect_slot=effect.slot;
    found->pose=effect.pose;found->model_center=effect.model_center;found->model_radius=effect.model_radius;
    launch(pool,*found,random);
}
void step_debris(NativeEffectPool& pool,std::int32_t ticks,NativeRandomSequence& random,const TerrainCollider* terrain) {
    for(auto& debris:pool.debris) {
        if(!debris.active)continue;
        auto* effect=active_slot(pool,debris.effect_slot);
        // Physics registration survives a pooled model's visual lifetime.
        const auto center=debris.pose.apply(debris.model_center);
        const float old_y=center.y-debris.model_radius*0.5f;
        const float old_velocity=debris.velocity.y;
        float velocity_change=debris.acceleration_y*static_cast<float>(ticks);
        float next_y=(velocity_change*0.5f+old_velocity)*static_cast<float>(ticks)+old_y;
        float next_velocity=old_velocity+velocity_change;
        bool stop=false;
        if(next_velocity<1.0e-7f) {
            float ground=0;
            if(terrain&&!terrain->empty()) {
                const auto sample=terrain->sample_height(center.x,center.z,old_y);
                if(sample.hit)ground=sample.ground_y;
            }
            if(next_y<=ground) {
                // Native compares IEEE bits to bf0d6fbc after its downward gate.
                stop=std::bit_cast<std::uint32_t>(next_velocity)<0xbf0d6fbcu || old_velocity>1.0e-7f;
                next_y=ground;next_velocity=-(next_velocity*0.25f);
                if(random.next(2)!=0) {
                    next_velocity*=0.5f;
                    debris.velocity.x=-(debris.velocity.x*0.5f);
                    debris.velocity.z=-(debris.velocity.z*0.5f);
                }
                debris.angular_velocity.x=-(debris.angular_velocity.x*0.5f);
                debris.angular_velocity.y=-(debris.angular_velocity.y*0.5f);
                debris.angular_velocity.z=-(debris.angular_velocity.z*0.5f);
            }
        }
        debris.velocity.y=next_velocity;
        debris.pose.translation.x+=debris.velocity.x*static_cast<float>(ticks);
        debris.pose.translation.y+=next_y-old_y;
        debris.pose.translation.z+=debris.velocity.z*static_cast<float>(ticks);
        const auto delta=math::make_transform({debris.angular_velocity.x*static_cast<float>(ticks),
            debris.angular_velocity.y*static_cast<float>(ticks),debris.angular_velocity.z*static_cast<float>(ticks)});
        debris.pose=math::compose(debris.pose,delta);
        if(effect)effect->pose=debris.pose;
        if(stop)debris={};
    }
}
}

int launch_object_debris(NativeEffectPool& pool,std::int32_t object_id,const math::Transform& pose,
    math::Vec3 model_center,float model_radius,NativeRandomSequence& random) {
    auto found=std::find_if(pool.debris.begin(),pool.debris.end(),[&](const auto& d){return d.active&&d.object_id==object_id;});
    if(found==pool.debris.end())found=std::find_if(pool.debris.begin(),pool.debris.end(),[](const auto& d){return !d.active;});
    if(found==pool.debris.end())return -1;
    *found={};found->active=true;found->object_id=object_id;
    found->pose=pose;found->model_center=model_center;found->model_radius=model_radius;
    launch(pool,*found,random);
    return static_cast<int>(found-pool.debris.begin());
}

void kick_debris(NativeDebris& debris,math::Vec3 impulse) noexcept {
    const float push=native_approximate_length(impulse); // FUN_1002f390
    const float current=native_approximate_length(debris.velocity);
    if(push<current) {
        const float scale=push/current*2.0f;
        debris.velocity={debris.velocity.x*scale,debris.velocity.y*scale,debris.velocity.z*scale};
    }
    debris.velocity={debris.velocity.x+impulse.x,debris.velocity.y+impulse.y,debris.velocity.z+impulse.z};
}

void bind_native_effect_pool(NativeEffectPool& pool,const Scene& scene) {
    const float gravity=pool.gravity;
    const auto view=pool.camera;
    pool={};pool.gravity=gravity;pool.camera=view;
    for(std::size_t i=0;i<std::min<std::size_t>(256,scene.effect_slots.size());++i) {
        const auto& source=scene.effect_slots[i];auto& slot=pool.slots[i];
        slot.type=source.type<0||source.type>31?3:source.type;
        slot.model_object_id=source.object_id;slot.light_id=source.light_id;
        const auto model=std::find_if(scene.effect_templates.begin(),scene.effect_templates.end(),
            [&](const auto& object){return object.id==source.object_id;});
        slot.model_available=model!=scene.effect_templates.end();
        // The model's own sphere (object +0x6c, +0x40), the radius FUN_10043bc0 gives the
        // effect's damage areas. The templates are untyped (-1), so the static obstacle
        // builder, which takes types 0..7, has no bound for them.
        if(slot.model_available)
            if(const auto sphere=native_object_bound_sphere(*model)) {
                slot.model_radius=sphere->radius;
                slot.model_center=sphere->local_center;
            }
        if(static const bool trace=std::getenv("MW2_EFFECT_TRACE")!=nullptr;trace)
            std::fprintf(stderr,"fxslot %zu type=%d object=%d light=%d model=%d radius=%.1f\n",i,slot.type,
                slot.model_object_id,slot.light_id,slot.model_available?1:0,slot.model_radius);
    }
}

std::vector<NativeEffectSpawn> native_spawn_effect(NativeEffectPool& pool,std::uint32_t flags,
    math::Vec3 at,math::Vec3 back,std::int32_t shooter,std::int32_t elapsed_ticks,
    NativeRandomSequence& random,math::Vec3 angles) {
    if(elapsed_ticks<0)throw std::invalid_argument("negative native effect ticks");
    std::vector<NativeEffectSpawn> out;
    if(flags&0x80000000u)return out;
    std::uint32_t type=flags&0xffu;if(type>=32)return out;
    bool debris_chain=false;
    switch(type) {
    case 0:case 1:case 2:
        if(flags&kNativeHitPlayerFront)type+=14;
        else if(flags&kNativeHitImpact)type=9;
        break;
    case 3:case 4:
        if(flags&kNativeHitImpact)type=12;
        else if(flags&kNativeHitPlayerFront)type=17;
        else if(flags&kNativeHitTarget)type=type==3?19:20;
        debris_chain=true;break;
    case 5:
        if(flags&kNativeHitMech){at.x=back.x;at.z=back.z;type=8;}
        else if(flags&kNativeHitImpact)type=9;
        else if(flags&kNativeHitPlayerFront)type=18;
        break;
    case 6:if(flags&kNativeHitImpact)type=21;break;
    case 11:{
        const int count=(flags&kNativeHitKind7)?16:(flags&(kNativeHitMech|kNativeHitTarget))?4:8;
        int emitted=0;
        for(std::size_t i=0;i<pool.slots.size()&&emitted<count;++i) {
            auto& slot=pool.slots[i];
            if(slot.type!=11||slot.active||!slot.model_available)continue;
            // FUN_10015640 can fail when all 128 physical slots are occupied.
            const bool physical_available=std::any_of(pool.debris.begin(),pool.debris.end(),
                [&](const auto& d){return !d.active||d.effect_slot==i;});
            if(!physical_available)continue;
            slot.active=true;
            NativeEffect effect{11,at,native_effect_types()[11].lifetime_ticks,shooter};
            effect.slot=i;effect.model_object_id=slot.model_object_id;
            effect.model_radius=slot.model_radius;effect.model_center=slot.model_center;effect.light_id=slot.light_id;
            effect.pose=math::make_transform({},at);
            pool.active.push_back(effect);
            launch_debris(pool,pool.active.back(),random);
            NativeEffectSpawn event;event.type=11;event.spawned=true;event.slot=i;event.decal_size=count;
            out.push_back(event);++emitted;
        }
        return out;
    }
    default:break;
    }
    const auto& row=native_effect_types()[type];
    NativeEffectSpawn event;event.type=static_cast<int>(type);
    if(row.camera_flash||row.pooled) {
        std::size_t free=pool.slots.size();int nearby=0;
        for(std::size_t i=0;i<pool.slots.size();++i) {
            const auto& slot=pool.slots[i];if(slot.type!=static_cast<int>(type))continue;
            if(!slot.active) {
                if(free==pool.slots.size()&&(!row.pooled||slot.model_available))free=i;
            }else if(type<23) {
                const auto* effect=active_slot(pool,i);
                if(effect&&native_approximate_length({effect->position.x-at.x,effect->position.y-at.y,effect->position.z-at.z})<500) {
                    ++nearby;if(!pool.allow_three_nearby||nearby>2)return out;
                }
            }
        }
        if(free==pool.slots.size())return out;
        auto& slot=pool.slots[free];slot.active=true;
        NativeEffect effect{static_cast<int>(type),at,row.lifetime_ticks+elapsed_ticks,shooter};
        effect.slot=free;effect.model_object_id=slot.model_object_id;
        effect.model_radius=slot.model_radius;effect.model_center=slot.model_center;effect.light_id=slot.light_id;
        effect.pose=math::make_transform(angles,at);
        if(slot.model_available&&type>=23&&pool.pending_mount) {
            effect.pose=*pool.pending_mount;effect.position=effect.pose.translation;pool.pending_mount.reset();
        }
        pool.active.push_back(effect);event.spawned=true;event.slot=free;
        if(slot.model_available&&slot.light_id!=-1)pool.lights.push_back({slot.light_id,2,0});
        start_camera(pool,pool.active.back(),back,event);
    }
    out.push_back(event);
    if(debris_chain) {
        auto chain=native_spawn_effect(pool,0x10bu,at,back,shooter,elapsed_ticks,random);
        out.insert(out.end(),chain.begin(),chain.end());
    }
    if(row.sound>0&&(row.sound_chance==-1||static_cast<int>(random.next(100))<row.sound_chance)) {
        out.front().sound=row.sound;out.front().sound_positional=(flags&kNativeHitPlayer)==0;
    }
    return out;
}

void advance_native_effects(NativeEffectPool& pool,std::int32_t elapsed_ticks,
    NativeRandomSequence& random,const TerrainCollider* terrain) {
    if(elapsed_ticks<0)throw std::invalid_argument("negative native effect ticks");
    pool.areas.clear();pool.camera.restore_requested=false;
    step_debris(pool,elapsed_ticks,random,terrain);
    for(auto& effect:pool.active) {
        const auto& row=native_effect_types()[static_cast<std::size_t>(effect.type)];
        if(row.extra!=0)pool.areas.push_back({effect.position,effect.model_radius,
            static_cast<float>(elapsed_ticks)*0.00390625f,effect.shooter});
        effect.remaining_ticks-=elapsed_ticks;
        if(effect.remaining_ticks>0)continue;
        if(pool.camera.active&&pool.camera.selected_slot==effect.slot) {
            if(pool.camera.light_transition_active)continue;
            pool.camera.focus=pool.camera.saved_focus;
            pool.camera.word28=pool.camera.saved_word28;pool.camera.word2a=pool.camera.saved_word2a;
            pool.camera.auxiliary=pool.camera.saved_auxiliary;
            pool.camera.active=false;pool.camera.selected_slot=256;pool.camera.restore_requested=true;
        }
        pool.slots[effect.slot].active=false;
        if(effect.light_id>0)pool.lights.push_back({effect.light_id,0,0});
    }
    std::erase_if(pool.active,[&](const auto& e){return !pool.slots[e.slot].active;});
}

Scene native_effect_scene(const NativeEffectPool& pool,const Scene& source) {
    Scene result;
    std::unordered_map<int,const SceneObject*> objects;
    for(const auto& object:source.effect_templates)objects.emplace(object.id,&object);
    for(const auto& effect:pool.active) {
        const auto root=objects.find(effect.model_object_id);if(root==objects.end())continue;
        const auto inverse=inverse_rigid(root->second->world);
        for(const auto& object:source.effect_templates) {
            const SceneObject* cursor=&object;
            std::size_t guard=0;
            while(cursor->id!=effect.model_object_id&&guard++<source.effect_templates.size()) {
                const auto parent=objects.find(cursor->parent_id);
                if(parent==objects.end()){cursor=nullptr;break;}
                cursor=parent->second;
            }
            if(!cursor||cursor->id!=effect.model_object_id)continue;
            auto copy=object;copy.hidden=false;
            copy.world=math::compose(effect.pose,math::compose(inverse,object.world));
            result.objects.push_back(std::move(copy));
        }
    }
    return result;
}
} // namespace mech2
