#include "mech2/collision.hpp"
#include "mech2/native_metric.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <unordered_set>

namespace mech2 {
namespace {
using math::Vec3;
Vec3 add(Vec3 a, Vec3 b) { return {a.x+b.x, a.y+b.y, a.z+b.z}; }
Vec3 sub(Vec3 a, Vec3 b) { return {a.x-b.x, a.y-b.y, a.z-b.z}; }
Vec3 scale(Vec3 a, float b) { return {a.x*b, a.y*b, a.z*b}; }
float dot(Vec3 a, Vec3 b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
float length(Vec3 a) { return native_approximate_length(a); }
bool active(const NativeStaticObstacle& obstacle) {
    return !obstacle.disabled && (obstacle.flags & 0x100u) == 0;
}

// FUN_100299e0 is a conservative candidate hint, not an exact sphere ray hit.
float broadphase_distance(Vec3 start, Vec3 direction, float ray_length,
                          const NativeStaticObstacle& obstacle) {
    if (obstacle.radius < 1.0e-7f) return std::numeric_limits<float>::max();
    const auto offset = sub(obstacle.center, start);
    const float outside = dot(offset,offset)-obstacle.radius*obstacle.radius;
    if (outside < 0.0f) return 10.0f;
    const float projection = dot(direction,offset);
    if (projection < 0.0f || projection*projection-outside < 0.0f)
        return std::numeric_limits<float>::max();
    const float hint = std::max(0.0f,projection-obstacle.radius);
    return hint < ray_length ? hint : std::numeric_limits<float>::max();
}

bool box_ray(Vec3 start, Vec3 direction, float ray_length,
             const NativeStaticObstacle& obstacle, float& distance, Vec3& normal) {
    float enter = -std::numeric_limits<float>::max();
    float leave = std::numeric_limits<float>::max();
    const float origins[]{start.x,start.y,start.z};
    const float directions[]{direction.x,direction.y,direction.z};
    const float low[]{obstacle.minimum.x,obstacle.minimum.y,obstacle.minimum.z};
    const float high[]{obstacle.maximum.x,obstacle.maximum.y,obstacle.maximum.z};
    int axis = 0;
    for (int i=0;i<3;++i) {
        if (std::abs(directions[i]) < 1.0e-7f) {
            if (origins[i]<low[i] || origins[i]>high[i]) return false;
            continue;
        }
        float a=(low[i]-origins[i])/directions[i];
        float b=(high[i]-origins[i])/directions[i];
        if(a>b) std::swap(a,b);
        if(a>enter) {enter=a; axis=i;}
        leave=std::min(leave,b);
    }
    distance=std::max(0.0f,enter);
    if(distance>std::min(leave,ray_length)) return false;
    normal={};
    const float sign=directions[axis]<=0.0f?1.0f:-1.0f;
    if(axis==0) normal.x=sign;
    if(axis==1) normal.y=sign;
    if(axis==2) normal.z=sign;
    return true;
}
} // namespace

std::vector<NativeStaticObstacle> build_native_static_obstacles(const Scene& scene) {
    std::vector<NativeStaticObstacle> result;
    std::unordered_set<std::int32_t> mech_ids;
    for(const auto& gps:scene.gps_units) if(gps.root_object_id!=-1) mech_ids.insert(gps.root_object_id);
    bool changed=true;
    while(changed) {
        changed=false;
        for(const auto& object:scene.objects) {
            if(object.raw_parent_id!=-1 && object.raw_parent_id!=-2 &&
               mech_ids.contains(object.parent_id) && mech_ids.insert(object.id).second) changed=true;
        }
    }
    for(auto it=scene.objects.rbegin();it!=scene.objects.rend();++it) {
        const auto& object=*it;
        if(object.hidden || mech_ids.contains(object.id) ||
           (object.type!=0 && object.type!=1 && object.type!=6)) continue;
        NativeStaticObstacle obstacle;
        obstacle.object_id=object.id;
        obstacle.flags=object.flags;
        obstacle.shape=object.type==6?NativeObstacleShape::Sphere:NativeObstacleShape::Box;
        const float bound=std::numeric_limits<float>::max();
        Vec3 low{bound,bound,bound},high{-bound,-bound,-bound};
        std::vector<Vec3> vertices;
        // Native bounds use the representation at object +0x1c, the first
        // linked WTB mesh; a distant alternate representation must not enlarge it.
        if(object.meshes.empty()) continue;
        for(const auto& vertex:object.meshes.front().vertices) {
            const Vec3 p{vertex.x*object.scale.x,vertex.y*object.scale.y,vertex.z*object.scale.z};
            vertices.push_back(p);
            low={std::min(low.x,p.x),std::min(low.y,p.y),std::min(low.z,p.z)};
            high={std::max(high.x,p.x),std::max(high.y,p.y),std::max(high.z,p.z)};
        }
        if(vertices.empty()) continue;
        const auto center=scale(add(low,high),0.5f);
        float radius_squared=0;
        for(const auto p:vertices) radius_squared=std::max(radius_squared,dot(sub(p,center),sub(p,center)));
        obstacle.center=object.world.apply(center);
        obstacle.radius=std::sqrt(radius_squared);
        obstacle.minimum={bound,bound,bound}; obstacle.maximum={-bound,-bound,-bound};
        for(const auto p:vertices) {
            const auto world=object.world.apply(p);
            obstacle.minimum={std::min(obstacle.minimum.x,world.x),std::min(obstacle.minimum.y,world.y),std::min(obstacle.minimum.z,world.z)};
            obstacle.maximum={std::max(obstacle.maximum.x,world.x),std::max(obstacle.maximum.y,world.y),std::max(obstacle.maximum.z,world.z)};
        }
        result.push_back(obstacle);
    }
    return result;
}

NativeCollisionResult native_static_collision(
    Vec3 start, Vec3 displacement, Vec3 proposed_velocity, float mover_radius,
    float clearance, std::span<const NativeStaticObstacle> obstacles) noexcept {
    NativeCollisionResult result;
    result.position=add(start,displacement); result.velocity=proposed_velocity;
    for(const auto& obstacle:obstacles) {
        if(!active(obstacle) || obstacle.shape!=NativeObstacleShape::Sphere) continue;
        const auto separation=sub(result.position,obstacle.center);
        const float distance=length(separation);
        const float radius=obstacle.radius+mover_radius;
        if(distance>=radius) continue; // Native sphere tangency does not collide.
        // The native special branch transfers an impulse and aborts this scan.
        // Its equipment/fragments runtime is not reconstructed yet.
        if((obstacle.flags&0xf0u)==0x50u) break;
        result.normal=distance<std::bit_cast<float>(0x33d6bf96u)?Vec3{0,0,1}:scale(separation,1.0f/distance);
        result.position=add(obstacle.center,scale(result.normal,radius));
        const float quarter_speed=length(proposed_velocity)*0.25f;
        result.velocity=scale(result.normal,quarter_speed*(quarter_speed<=8.0f?0.5f:-0.5f));
        result.collided=true; result.object_id=obstacle.object_id;
        return result;
    }
    const float movement_length=length(displacement);
    if(movement_length==0) return result;
    const auto direction=scale(displacement,1.0f/movement_length);
    const float extension=(1.0f-std::abs(direction.y))*mover_radius+std::abs(direction.y)*clearance;
    const float ray_length=movement_length+extension;
    float best=std::numeric_limits<float>::max();
    for(const auto& obstacle:obstacles) {
        if(!active(obstacle) || obstacle.shape!=NativeObstacleShape::Box ||
           broadphase_distance(start,direction,ray_length,obstacle)>=best) continue;
        float hit{}; Vec3 normal{};
        if(!box_ray(start,direction,ray_length,obstacle,hit,normal)) continue;
        best=hit; result.normal=normal; result.object_id=obstacle.object_id;
    }
    if(result.object_id==-1) return result;
    result.collided=true;
    const auto reflected=sub(direction,scale(result.normal,2.0f*dot(direction,result.normal)));
    result.velocity=scale(reflected,-0.25f*length(proposed_velocity));
    // FUN_1000b860 retains a signed length: penetration can back up past start.
    const float backed_up=best-extension;
    result.position=add(start,scale(direction,backed_up));
    const float remainder=movement_length-backed_up;
    if(remainder>0) result.position=add(result.position,scale(reflected,remainder*0.25f));
    return result;
}

NativeCollisionResult native_static_collision_step(
    Vec3 start, Vec3 displacement, Vec3 proposed_velocity, float mover_radius,
    float clearance, std::span<const NativeStaticObstacle> obstacles) noexcept {
    auto first=native_static_collision(start,displacement,proposed_velocity,mover_radius,clearance,obstacles);
    if(!first.collided) return first;
    const auto second=native_static_collision(start,sub(first.position,start),proposed_velocity,
                                             mover_radius,clearance,obstacles);
    if(second.collided) {
        if(second.object_id!=first.object_id) first.position=start;
        first.velocity=scale(first.velocity,2.0f);
    }
    return first;
}
} // namespace mech2
