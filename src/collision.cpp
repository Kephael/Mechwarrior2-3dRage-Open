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
Vec3 g_shared_face_normal{}; // DAT_1017f788, zero in the original's .bss.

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

// FUN_10010ff0, and the equivalent XY/YZ projections selected by 0x10010f40.
bool projected_polygon(std::span<const Vec3> vertices, Vec3 point, int projection) {
    const auto coordinates=[projection](Vec3 p) -> std::array<float,2> {
        if(projection==0) return {p.x,p.z};
        if(projection==1) return {p.y,p.z};
        return {p.x,p.y};
    };
    if(vertices.size()<3) return false;
    const auto q=coordinates(point);
    unsigned mask=0;
    for(auto it=vertices.rbegin();it!=vertices.rend() && mask!=15;++it) {
        const auto p=coordinates(*it);
        mask|=q[0]<p[0]?2u:1u; mask|=q[1]<p[1]?8u:4u;
    }
    if(mask!=15) return false;
    bool left=false,right=false;
    auto previous=coordinates(vertices.front());
    for(auto it=vertices.rbegin();it!=vertices.rend();++it) {
        const auto p=coordinates(*it);
        const auto prior=previous; previous=p;
        if((p[1]<q[1] && prior[1]<q[1]) || (q[1]<p[1] && q[1]<prior[1])) continue;
        if(p[1]==q[1] && prior[1]==q[1])
            return !((p[0]<q[0] && prior[0]<q[0]) || (q[0]<p[0] && q[0]<prior[0]));
        if(p[1]==q[1]) continue;
        if(p[0]<q[0] && prior[0]<q[0]) {
            if(left) return false;
            if(right) return true;
            left=true; continue;
        }
        if(q[0]<p[0] && q[0]<prior[0]) {
            if(right) return false;
            if(left) return true;
            right=true; continue;
        }
        const float crossing=static_cast<float>(static_cast<long double>(p[0])-q[0]+
            (static_cast<long double>(q[1])-p[1])*(static_cast<long double>(prior[0])-p[0])/
            (static_cast<long double>(prior[1])-p[1]));
        if(!std::signbit(crossing)) {
            if(crossing<std::bit_cast<float>(0x33d6bf96u)) return true;
            if(right) return false;
            if(left) return true;
            right=true;
        } else {
            if(left) return false;
            if(right) return true;
            left=true;
        }
    }
    return false;
}

bool polygon_ray(const NativeCollisionPolygon& polygon, Vec3 start, Vec3 direction,
                 float ray_length,float& distance) {
    if(polygon.vertices.size()<3) return false;
    const float denominator=dot(direction,polygon.normal);
    // Native polygon rays accept the front side only, including vertical walls.
    if(!std::signbit(denominator)) return false;
    const float separation=dot(sub(start,polygon.vertices.front()),polygon.normal);
    constexpr float epsilon=1e-7f;
    if(separation<epsilon) return false;
    const long double parameter=-static_cast<long double>(separation)/denominator;
    distance=static_cast<float>(parameter);
    if(parameter<epsilon || distance>ray_length) return false;
    const auto normal=polygon.normal;
    const int projection=std::abs(normal.x)<std::abs(normal.y) &&
        std::abs(normal.z)<std::abs(normal.y)?0:(std::abs(normal.z)<std::abs(normal.x)?1:2);
    return projected_polygon(polygon.vertices,add(start,scale(direction,distance)),projection);
}

bool overlaps_xz(const NativeCollisionPolygon& face,Vec3 low,Vec3 high) {
    return face.minimum.x<=high.x && low.x<=face.maximum.x &&
        face.minimum.z<=high.z && low.z<=face.maximum.z;
}

int terrain_child(NativeStaticObstacle& obstacle,Vec3 low,Vec3 high,int quadrant,int depth) {
    const float xmid=(low.x+high.x)*0.5f,zmid=(low.z+high.z)*0.5f;
    if((quadrant&1)==0) high.x=xmid; else low.x=xmid+1.0f;
    if((quadrant&2)==0) high.z=zmid; else low.z=zmid+1.0f;
    if(!(low.x<high.x && low.z<high.z)) return -1;
    std::vector<std::size_t> faces;
    low.y=3.4e38f; high.y=-3.4e38f;
    for(std::size_t i=0;i<obstacle.polygons.size();++i) {
        const auto& face=obstacle.polygons[i];
        if(!overlaps_xz(face,low,high)) continue;
        faces.push_back(i);
        low.y=std::min(low.y,face.minimum.y); high.y=std::max(high.y,face.maximum.y);
    }
    if(faces.empty()) low.y=high.y=0;
    const int index=static_cast<int>(obstacle.terrain_nodes.size());
    obstacle.terrain_nodes.push_back({low,high,{-1,-1,-1,-1},{}});
    // Native subdivision is geometry bounded. The cap only guards malformed
    // extreme float coordinates that cannot make progress at midpoint+1.
    if(faces.size()>25 && depth<64) {
        for(int child=0;child<4;++child)
            obstacle.terrain_nodes[static_cast<std::size_t>(index)].children[static_cast<std::size_t>(child)]=
                terrain_child(obstacle,low,high,child,depth+1);
    } else obstacle.terrain_nodes[static_cast<std::size_t>(index)].polygons=std::move(faces);
    return index;
}

bool terrain_ray(const NativeStaticObstacle& obstacle,int index,Vec3 start,Vec3 direction,
                 float ray_length,float& distance,Vec3& normal) {
    if(index<0) return false;
    const auto& node=obstacle.terrain_nodes[static_cast<std::size_t>(index)];
    NativeStaticObstacle bounds; bounds.minimum=node.minimum; bounds.maximum=node.maximum;
    float entry{}; Vec3 unused{};
    if(!box_ray(start,direction,ray_length,bounds,entry,unused)) return false;
    if(!node.polygons.empty()) {
        for(const auto face_index:node.polygons) {
            const auto& polygon=obstacle.polygons[face_index];
            if(polygon_ray(polygon,start,direction,ray_length,distance)) {
                normal=polygon.normal; return true;
            }
        }
        return false;
    }
    bool found=false; float best=3.4e38f;
    for(const auto child:node.children) {
        float candidate{};
        if(terrain_ray(obstacle,child,start,direction,ray_length,candidate,normal)) {
            found=true; best=std::min(best,candidate);
        }
    }
    // 0x1000d640 keeps the shortest child ray but the shared normal comes from
    // the last successful child. Preserve that native distinction.
    if(found) distance=best;
    return found;
}

bool terrain_height(const NativeStaticObstacle& obstacle,int index,float x,float z,
                    float& height,Vec3& current_normal) {
    if(index<0) return false;
    const auto& node=obstacle.terrain_nodes[static_cast<std::size_t>(index)];
    if(x<node.minimum.x || node.maximum.x<x || z<node.minimum.z || node.maximum.z<z) return false;
    if(!node.polygons.empty()) {
        for(const auto face_index:node.polygons) {
            const auto& face=obstacle.polygons[face_index];
            if(face.normal.y<=0 || !projected_polygon(face.vertices,{x,0,z},0)) continue;
            const auto first=face.vertices.front();
            height=static_cast<float>(static_cast<long double>(first.y)-
                ((static_cast<long double>(x)-first.x)*face.normal.x+
                 (static_cast<long double>(z)-first.z)*face.normal.z)/face.normal.y);
            current_normal=face.normal; return true;
        }
        height=0; return true;
    }
    for(const auto child:node.children)
        if(terrain_height(obstacle,child,x,z,height,current_normal)) return true;
    height=0; return true;
}

// FUN_1000d280 returns 0 outside XZ, 2 above, 3 below. Its caller
// (0x1000ddb0) keeps only bit 0. Child order and strict below tests matter.
int terrain_point(const NativeStaticObstacle& obstacle,int index,Vec3 point) {
    if(index<0) return 0;
    const auto& node=obstacle.terrain_nodes[static_cast<std::size_t>(index)];
    if(point.x<node.minimum.x || node.maximum.x<point.x ||
       point.z<node.minimum.z || node.maximum.z<point.z) return 0;
    if(node.maximum.y<point.y) return 2;
    if(point.y<node.minimum.y) return 3;
    if(!node.polygons.empty()) {
        for(const auto face_index:node.polygons) {
            const auto& face=obstacle.polygons[face_index];
            if(face.normal.y<=0 || !projected_polygon(face.vertices,point,0)) continue;
            const auto first=face.vertices.front();
            const float height=static_cast<float>(static_cast<long double>(first.y)-
                ((static_cast<long double>(point.x)-first.x)*face.normal.x+
                 (static_cast<long double>(point.z)-first.z)*face.normal.z)/face.normal.y);
            g_shared_face_normal=face.normal; // FUN_10010550
            return point.y<height?3:2;
        }
        return 2;
    }
    for(const auto child:node.children)
        if(const int result=terrain_point(obstacle,child,point)) return result;
    return 2;
}

bool point_callback(const NativeStaticObstacle& obstacle,Vec3 point) {
    switch(obstacle.native_type) {
    case 0:
        return obstacle.minimum.x<=point.x && point.x<=obstacle.maximum.x &&
            obstacle.minimum.y<=point.y && point.y<=obstacle.maximum.y &&
            obstacle.minimum.z<=point.z && point.z<=obstacle.maximum.z;
    case 1: // FUN_1000dc90 ignores Y.
        return obstacle.minimum.x<=point.x && point.x<=obstacle.maximum.x &&
            obstacle.minimum.z<=point.z && point.z<=obstacle.maximum.z;
    case 2: // FUN_1000de20: first downward-facing polygon, strictly above it.
        for(const auto& face:obstacle.polygons) {
            if(face.normal.y>=0 || !projected_polygon(face.vertices,point,0)) continue;
            g_shared_face_normal=face.normal; // 0x1000de9e
            const auto first=face.vertices.front();
            const long double height=static_cast<long double>(first.y)-
                ((static_cast<long double>(point.x)-first.x)*face.normal.x+
                 (static_cast<long double>(point.z)-first.z)*face.normal.z)/face.normal.y;
            return height<point.y;
        }
        return false;
    case 4: return false; // FUN_1000dcf0.
    case 5:
        if(!obstacle.terrain_nodes.empty()) return (terrain_point(obstacle,0,point)&1)!=0;
        // The unpartitioned fallback is FUN_1000dd10.
        for(const auto& face:obstacle.polygons) {
            if(face.normal.y<=0 || !projected_polygon(face.vertices,point,0)) continue;
            g_shared_face_normal=face.normal; // FUN_10010550
            const auto first=face.vertices.front();
            const float height=static_cast<float>(static_cast<long double>(first.y)-
                ((static_cast<long double>(point.x)-first.x)*face.normal.x+
                 (static_cast<long double>(point.z)-first.z)*face.normal.z)/face.normal.y);
            return point.y<height;
        }
        return false;
    default: return true; // Null callbacks for kinds 3, 6 and 7.
    }
}
} // namespace

math::Vec3 native_polygon_normal(std::span<const Vec3> vertices) noexcept {
    if(vertices.size()<3) return {1,0,0};
    const auto cross=[](Vec3 a,Vec3 b,Vec3 c,Vec3& normal) {
        const long double ux=static_cast<long double>(b.x)-a.x,uy=static_cast<long double>(b.y)-a.y,
            uz=static_cast<long double>(b.z)-a.z;
        const long double vx=static_cast<long double>(c.x)-b.x,vy=static_cast<long double>(c.y)-b.y,
            vz=static_cast<long double>(c.z)-b.z;
        const long double nx=uz*vy-uy*vz,ny=ux*vz-uz*vx,nz=uy*vx-ux*vy;
        const long double norm=std::sqrt(nx*nx+ny*ny+nz*nz);
        if(norm>0) normal={static_cast<float>(nx/norm),static_cast<float>(ny/norm),static_cast<float>(nz/norm)};
        return norm;
    };
    Vec3 normal{1,0,0};
    if(vertices.size()==3) {cross(vertices[0],vertices[1],vertices[2],normal); return normal;}
    std::size_t previous=0,edge_a=0,edge_b=0;
    float longest=0;
    for(std::size_t i=vertices.size();i--!=0;) {
        const float distance=length(sub(vertices[previous],vertices[i]));
        if(longest<distance) {longest=distance;edge_a=i;edge_b=previous;}
        previous=i;
    }
    if(longest<1e-7f) return normal;
    long double best=-1;
    for(std::size_t i=vertices.size();i--!=0;) {
        if(i==edge_a || i==edge_b) continue;
        Vec3 candidate=normal;
        const long double area=std::trunc(cross(vertices[edge_a],vertices[edge_b],vertices[i],candidate));
        if(best<area) {best=area; normal=candidate;}
        if(area>=17) break;
    }
    return normal;
}

TerrainSampleResult native_ground_sample(float x,float z,float reference_y,
    std::span<const NativeStaticObstacle> obstacles,Vec3 previous_normal,Vec3* scratch_normal) noexcept {
    TerrainSampleResult near{},below{};
    near.ground_y=below.ground_y=-3.4e38f;
    Vec3 current_normal=scratch_normal?*scratch_normal:previous_normal;
    for(const auto& obstacle:obstacles) {
        float height{}; bool found=false;
        if(obstacle.native_type==0 && obstacle.shape==NativeObstacleShape::Box &&
            obstacle.minimum.x<=x && x<=obstacle.maximum.x &&
            obstacle.minimum.z<=z && z<=obstacle.maximum.z) {
            height=obstacle.maximum.y; current_normal={0,1,0}; found=true;
        } else if(obstacle.shape==NativeObstacleShape::Terrain && !obstacle.terrain_nodes.empty())
            found=terrain_height(obstacle,0,x,z,height,current_normal);
        if(!found) continue;
        const TerrainSampleResult candidate{true,height,current_normal,obstacle.object_id,0};
        if(!near.hit && height<reference_y && below.ground_y<height) below=candidate;
        if(reference_y<height+1000.0f && height-1000.0f<reference_y && near.ground_y<height)
            near=candidate;
    }
    if(scratch_normal) *scratch_normal=current_normal;
    if(near.hit) return near;
    if(below.hit) return below;
    TerrainSampleResult missing; missing.normal=previous_normal; return missing;
}

math::Vec3& native_shared_face_normal() noexcept { return g_shared_face_normal; }

NativeGroundContactKind native_ground_contact_kind(float normal_y,float ground_gap,
    bool mover_contact,bool special_mover_support_enabled) noexcept {
    if(special_mover_support_enabled && mover_contact && normal_y>=std::bit_cast<float>(0x3f5db22eu))
        return NativeGroundContactKind::SpecialMoverSupport;
    if(normal_y>=std::bit_cast<float>(0x3f350482u) &&
        ground_gap<=std::bit_cast<float>(0x4479ffffu) && ground_gap>=std::bit_cast<float>(0xc61c3fffu))
        return NativeGroundContactKind::StepSupport;
    return NativeGroundContactKind::SolidCollision;
}

std::optional<NativeObjectSphere> native_object_bound_sphere(const SceneObject& object) {
    if(object.meshes.empty() || object.meshes.front().vertices.empty()) return std::nullopt;
    const float bound=std::numeric_limits<float>::max();
    Vec3 low{bound,bound,bound},high{-bound,-bound,-bound};
    std::vector<Vec3> vertices;
    for(const auto& vertex:object.meshes.front().vertices) {
        const Vec3 p{vertex.x*object.scale.x,vertex.y*object.scale.y,vertex.z*object.scale.z};
        vertices.push_back(p);
        low={std::min(low.x,p.x),std::min(low.y,p.y),std::min(low.z,p.z)};
        high={std::max(high.x,p.x),std::max(high.y,p.y),std::max(high.z,p.z)};
    }
    const auto center=scale(add(low,high),0.5f);
    float radius_squared=0;
    for(const auto p:vertices) radius_squared=std::max(radius_squared,dot(sub(p,center),sub(p,center)));
    return NativeObjectSphere{object.world.apply(center),std::sqrt(radius_squared),center};
}

void native_select_obstacle_level(NativeStaticObstacle& obstacle, std::size_t begin) {
    for(std::size_t k=0;k<obstacle.level_begins.size();++k) {
        if(obstacle.level_begins[k]!=begin) continue;
        if(k!=obstacle.level || !obstacle.level_drawn[k]) {
            obstacle.level=k;
            obstacle.level_drawn[k]=true;
            obstacle.polygons=obstacle.level_polygons[k];
        }
        return;
    }
}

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
    // A hidden chunk's children are unloaded too (FUN_100254e0 -> FUN_10025900 frees their
    // geometry), so nothing under a hidden object collides.
    std::unordered_set<std::int32_t> hidden_ids;
    for(const auto& object:scene.objects) if(object.hidden) hidden_ids.insert(object.id);
    for(changed=!hidden_ids.empty();changed;) {
        changed=false;
        for(const auto& object:scene.objects)
            if(object.parent_id!=object.id && hidden_ids.contains(object.parent_id) && hidden_ids.insert(object.id).second)
                changed=true;
    }
    for(auto it=scene.objects.rbegin();it!=scene.objects.rend();++it) {
        const auto& object=*it;
        if(hidden_ids.contains(object.id) || mech_ids.contains(object.id) ||
           (object.type!=0 && object.type!=1 && object.type!=2 && object.type!=3 &&
            object.type!=5 && object.type!=6 && object.type!=7)) continue;
        NativeStaticObstacle obstacle;
        obstacle.object_id=object.id;
        obstacle.flags=object.flags;
        obstacle.native_type=object.type;
        obstacle.shape=object.type==6?NativeObstacleShape::Sphere:
            (object.type==3?NativeObstacleShape::BoundSphereRay:
            (object.type==5?NativeObstacleShape::Terrain:
            (object.type==2 || object.type==7?NativeObstacleShape::PolygonMesh:NativeObstacleShape::Box)));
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
        // One WTB's faces in record order, transformed to the world (or left local).
        const auto append_polygons=[&](std::vector<NativeCollisionPolygon>& out,const Mesh& mesh,bool untransformed=false) {
            const auto place=[&](Vec3 p) {return untransformed?p:object.world.apply(p);};
            std::vector<Vec3> points;
            points.reserve(mesh.vertices.size());
            for(const auto& vertex:mesh.vertices)
                points.push_back({vertex.x*object.scale.x,vertex.y*object.scale.y,vertex.z*object.scale.z});
            for(const auto& face:mesh.faces) {
                if(face.indices.size()<3) continue;
                std::vector<Vec3> local;
                bool valid=true;
                for(const auto index:face.indices) {
                    if(index>=points.size()) {valid=false;break;}
                    local.push_back(points[index]);
                }
                if(!valid) continue;
                NativeCollisionPolygon polygon;
                const auto local_normal=native_polygon_normal(local);
                const auto& r=object.world.rotation;
                polygon.normal=untransformed?local_normal:Vec3{r[0]*local_normal.x+r[1]*local_normal.y+r[2]*local_normal.z,
                    r[3]*local_normal.x+r[4]*local_normal.y+r[5]*local_normal.z,
                    r[6]*local_normal.x+r[7]*local_normal.y+r[8]*local_normal.z};
                polygon.minimum={bound,bound,bound}; polygon.maximum={-bound,-bound,-bound};
                for(const auto p:local) {
                    const auto world=place(p);
                    polygon.vertices.push_back(world);
                    polygon.minimum={std::min(polygon.minimum.x,world.x),std::min(polygon.minimum.y,world.y),std::min(polygon.minimum.z,world.z)};
                    polygon.maximum={std::max(polygon.maximum.x,world.x),std::max(polygon.maximum.y,world.y),std::max(polygon.maximum.z,world.z)};
                }
                out.push_back(std::move(polygon));
            }
        };
        if(obstacle.shape==NativeObstacleShape::PolygonMesh) {
            // 0x1000df20 reads the current level (+0x20): every level is kept, the last
            // created one current (FUN_10029110), until a draw picks another.
            std::size_t last=0;
            for(const auto& level:native_mesh_levels(object)) {
                std::vector<NativeCollisionPolygon> faces,local;
                for(auto m=level.begin;m<level.end;++m) {
                    append_polygons(faces,object.meshes[m]);
                    append_polygons(local,object.meshes[m],true);
                }
                if(obstacle.level_begins.empty() || level.begin>obstacle.level_begins[last])
                    last=obstacle.level_polygons.size();
                obstacle.level_polygons.push_back(std::move(faces));
                obstacle.level_local_polygons.push_back(std::move(local));
                obstacle.level_begins.push_back(level.begin);
                obstacle.level_drawn.push_back(false);
            }
            obstacle.level=last;
            if(!obstacle.level_local_polygons.empty()) obstacle.polygons=obstacle.level_local_polygons[last];
        }
        if(obstacle.shape==NativeObstacleShape::Terrain) {
            append_polygons(obstacle.polygons,object.meshes.front());
            {
                obstacle.terrain_nodes.push_back({obstacle.minimum,obstacle.maximum,{-1,-1,-1,-1},{}});
                for(int child=0;child<4;++child)
                    obstacle.terrain_nodes[0].children[static_cast<std::size_t>(child)]=
                        terrain_child(obstacle,obstacle.minimum,obstacle.maximum,child,0);
            }
        }
        result.push_back(obstacle);
    }
    return result;
}

std::vector<NativeStaticObstacle> native_mover_part_obstacles(const Scene& model,
    const math::Transform& mover, std::int32_t owner, std::span<const SceneObject> variant) {
    std::vector<NativeStaticObstacle> result;
    for(auto it=model.objects.rbegin();it!=model.objects.rend();++it) {
        const auto& posed=*it;
        const auto selected=std::find_if(variant.begin(),variant.end(),
            [&](const auto& part){return part.raw_id==posed.raw_id;});
        const auto& object=selected!=variant.end()?*selected:posed;
        if(posed.hidden || (object.flags&0xf0u)==0x70u || object.meshes.empty() ||
           object.meshes.front().vertices.empty()) continue;
        // The node's mesh list starts at its lowest threshold (FUN_10029120).
        const auto level=native_mesh_levels(object).front();
        const float bound=std::numeric_limits<float>::max();
        Vec3 low{bound,bound,bound},high{-bound,-bound,-bound};
        std::vector<Vec3> vertices;
        for(auto m=level.begin;m<level.end;++m)
            for(const auto& vertex:object.meshes[m].vertices) {
                const Vec3 p{static_cast<float>(vertex.x),static_cast<float>(vertex.y),static_cast<float>(vertex.z)};
                vertices.push_back(p);
                low={std::min(low.x,p.x),std::min(low.y,p.y),std::min(low.z,p.z)};
                high={std::max(high.x,p.x),std::max(high.y,p.y),std::max(high.z,p.z)};
            }
        if(vertices.empty()) continue;
        const auto center=scale(add(low,high),0.5f);
        float radius_squared=0;
        for(const auto p:vertices) radius_squared=std::max(radius_squared,dot(sub(p,center),sub(p,center)));
        NativeStaticObstacle part;
        part.object_id=posed.id;
        part.native_type=6;
        part.shape=NativeObstacleShape::Sphere;
        part.flags=(object.flags&0xf0u)|0x100u;
        part.owner=owner;
        for(const auto& [id,location]:model.object_locations)
            if(id==posed.id) part.location=static_cast<std::uint16_t>(location);
        part.center=mover.apply(posed.world.apply(center));
        part.radius=std::sqrt(radius_squared);
        result.push_back(std::move(part));
    }
    return result;
}

NativeCollisionResult native_static_collision(
    Vec3 start, Vec3 displacement, Vec3 proposed_velocity, float mover_radius,
    float clearance, std::span<const NativeStaticObstacle> obstacles, bool spheres) noexcept {
    NativeCollisionResult result;
    result.position=add(start,displacement); result.velocity=proposed_velocity;
    for(const auto& obstacle:obstacles) {
        if(!spheres) break;
        if(!active(obstacle) || obstacle.shape!=NativeObstacleShape::Sphere) continue;
        const auto separation=sub(result.position,obstacle.center);
        const float distance=length(separation);
        const float radius=obstacle.radius+mover_radius;
        if(distance>=radius) continue; // Native sphere tangency does not collide.
        // A detached part aborts the scan (native_detached_part_contact kicks it).
        if((obstacle.flags&0xf0u)==0x50u) break;
        result.normal=distance<std::bit_cast<float>(0x33d6bf96u)?Vec3{0,0,1}:scale(separation,1.0f/distance);
        result.position=add(obstacle.center,scale(result.normal,radius));
        const float quarter_speed=length(proposed_velocity)*0.25f;
        result.velocity=scale(result.normal,quarter_speed*(quarter_speed<=8.0f?0.5f:-0.5f));
        result.collided=true; result.object_id=obstacle.object_id;
        return result;
    }
    // FUN_10010a90: one swept ray over every non-sphere kind, keeping the nearest hit.
    const float movement_length=length(displacement);
    if(movement_length==0) return result;
    const auto direction=scale(displacement,1.0f/movement_length);
    const float extension=(1.0f-std::abs(direction.y))*mover_radius+std::abs(direction.y)*clearance;
    const float ray_length=movement_length+extension;
    float best=std::numeric_limits<float>::max();
    for(const auto& obstacle:obstacles) {
        if(!active(obstacle) || obstacle.shape==NativeObstacleShape::Sphere) continue;
        const float hint=broadphase_distance(start,direction,ray_length,obstacle);
        if(hint>=best) continue;
        float hit{}; Vec3 normal{};
        bool collided=false;
        // The callbacks test the ray as earlier hits shortened it (FUN_1000b860 / FUN_1000b700),
        // so a farther face is no hit, and an accepted one leaves its normal (DAT_1017f788).
        const float limit=std::min(ray_length,best);
        if(obstacle.shape==NativeObstacleShape::Box)
            collided=box_ray(start,direction,limit,obstacle,hit,normal);
        else if(obstacle.shape==NativeObstacleShape::Terrain && !obstacle.terrain_nodes.empty())
            collided=terrain_ray(obstacle,0,start,direction,limit,hit,normal);
        else if(obstacle.shape==NativeObstacleShape::PolygonMesh) {
            for(const auto& polygon:obstacle.polygons) {
                if(polygon_ray(polygon,start,direction,limit,hit)) {
                    normal=polygon.normal; collided=true;break;
                }
            }
        } else if(obstacle.shape==NativeObstacleShape::BoundSphereRay) {
            // A null callback in 0x10010bb0 invokes 0x10010d10, which accepts
            // the conservative sphere hint rather than an exact sphere hit.
            hit=hint>0?hint:ray_length;
            normal=sub(hint==10.0f?start:add(start,scale(direction,hit)),obstacle.center);
            const float normal_length=length(normal);
            if(normal_length>1e-7f) normal=scale(normal,1.0f/normal_length);
            if(normal.x==0 && normal.y==0 && normal.z==0) {
                normal=sub(add(start,scale(direction,hit)),obstacle.center);
                const float fallback_length=length(normal);
                if(fallback_length>1e-7f) normal=scale(normal,1.0f/fallback_length);
            }
            collided=true;
        }
        if(!collided) continue;
        if(obstacle.shape!=NativeObstacleShape::BoundSphereRay) g_shared_face_normal=normal;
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

std::int32_t native_detached_part_contact(Vec3 position, float mover_radius,
    std::span<const NativeStaticObstacle> parts) noexcept {
    for(const auto& part:parts) {
        if(!active(part) || part.shape!=NativeObstacleShape::Sphere || (part.flags&0xf0u)!=0x50u) continue;
        if(length(sub(position,part.center))<part.radius+mover_radius) return part.object_id;
    }
    return -1;
}

namespace {
NativeWorldRayHit scan_ray(Vec3 from, Vec3 direction, float ray_length,
    std::span<const NativeStaticObstacle> first, std::span<const NativeStaticObstacle> second,
    std::int32_t self) noexcept;
}

float native_ray_length(Vec3 delta, NativeRayLength setup) noexcept {
    return setup==NativeRayLength::Exact ? std::sqrt(dot(delta,delta)) : length(delta);
}

NativeWorldRayHit native_world_ray_along(Vec3 from, Vec3 direction, float ray_length,
    std::span<const NativeStaticObstacle> first, std::span<const NativeStaticObstacle> second,
    std::int32_t self) noexcept {
    return scan_ray(from,direction,ray_length,first,second,self);
}

NativeWorldRayHit native_world_ray(Vec3 from, Vec3 to,
    std::span<const NativeStaticObstacle> first, std::span<const NativeStaticObstacle> second,
    std::int32_t self, NativeRayLength setup) noexcept {
    NativeWorldRayHit result;
    const auto delta=sub(to,from);
    const float ray_length=native_ray_length(delta,setup);
    if(ray_length<=0) {
        // FUN_10010890 chooses one strictly nearest enclosing sphere, before
        // FUN_10010900 dispatches the point callback. It does not apply self
        // filtering or try a second candidate when that callback rejects it.
        float best=3.4e38f;
        for(const auto list:{first,second})
        for(std::size_t i=0;i<list.size();++i) {
            const auto& obstacle=list[i];
            if(obstacle.disabled || obstacle.native_type==4) continue;
            const auto offset=sub(obstacle.center,from);
            const auto radius=obstacle.radius;
            if(!(offset.x<=radius && -radius<=offset.x && offset.y<=radius && -radius<=offset.y &&
                 offset.z<=radius && -radius<=offset.z && 0<radius*radius-dot(offset,offset))) continue;
            const float distance=length(offset);
            if(distance<best) {best=distance; result={false,i,&obstacle,0,{}};}
        }
        if(result.object) result.hit=point_callback(*result.object,from);
        return result;
    }
    return scan_ray(from,scale(delta,1.0f/ray_length),ray_length,first,second,self);
}

namespace {
NativeWorldRayHit scan_ray(Vec3 from, Vec3 direction, float ray_length,
    std::span<const NativeStaticObstacle> first, std::span<const NativeStaticObstacle> second,
    std::int32_t self) noexcept {
    NativeWorldRayHit result;
    float best=3.4e38f;
    for(const auto list:{first,second})
    for(std::size_t i=0;i<list.size();++i) {
        const auto& obstacle=list[i];
        // Hidden nodes are off the visible list (FUN_1000e3e0); type 4's callbacks
        // (0x1000dcf0 / 0x1000dd00) never hit. Terrain (OBJ flag 0x800) is listed and hit.
        if(obstacle.disabled || obstacle.native_type==4) continue;
        // FUN_10010940's signed self check excludes *all* owned parts for a
        // negative selector; a nonnegative selector excludes only that owner.
        if((obstacle.flags&0x100u) && (self<0 || obstacle.owner==self)) continue;
        const float hint=broadphase_distance(from,direction,ray_length,obstacle);
        if(!(hint<best)) continue;
        float hit{}; Vec3 normal{};
        bool collided=false;
        switch(obstacle.native_type) {
        case 0: case 1:
            collided=box_ray(from,direction,ray_length,obstacle,hit,normal); break;
        case 2: case 7:
            for(const auto& polygon:obstacle.polygons)
                if(polygon_ray(polygon,from,direction,ray_length,hit)) { normal=polygon.normal; collided=true; break; }
            break;
        case 5:
            collided=!obstacle.terrain_nodes.empty() &&
                terrain_ray(obstacle,0,from,direction,ray_length,hit,normal);
            break;
        default: {
            // FUN_10010d10: the ray ends at a positive hint; the normal runs from
            // the center to the start (inside, hint 10) or to the new end.
            hit=hint>0?hint:ray_length;
            normal=sub(hint==10.0f?from:add(from,scale(direction,hit)),obstacle.center);
            const float normal_length=length(normal);
            if(normal_length>1e-7f) normal=scale(normal,1.0f/normal_length);
            collided=true;
        }
        }
        if(!collided || !(hit<best)) continue;
        if(obstacle.native_type<=2 || obstacle.native_type==5 || obstacle.native_type==7)
            g_shared_face_normal=normal; // FUN_1000da80 / FUN_10010d90
        best=hit; result={true,i,&obstacle,hit,normal};
    }
    return result;
}
}

NativeWorldRayHit native_world_ray(Vec3 from, Vec3 to,
    std::span<const NativeStaticObstacle> obstacles, std::int32_t self) noexcept {
    return native_world_ray(from,to,{},obstacles,self);
}

bool native_ray_passable(const NativeStaticObstacle& obstacle, Vec3 normal) noexcept {
    const bool ground=obstacle.native_type==0 || obstacle.native_type==5;
    return (ground && normal.y>std::bit_cast<float>(0x3f441892u)) || (obstacle.flags&0xf0u)==0x50u;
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
