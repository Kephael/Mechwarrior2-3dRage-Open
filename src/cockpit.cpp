#include "mech2/cockpit.hpp"
#include "mech2/chassis.hpp"
#include "mech2/native_ai.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <unordered_map>

namespace mech2 {
namespace {
constexpr float pi = 3.14159265358979323846f;
float dot(math::Vec3 a, math::Vec3 b) noexcept { return a.x*b.x+a.y*b.y+a.z*b.z; }
math::Vec3 difference(math::Vec3 a, math::Vec3 b) noexcept {return {a.x-b.x,a.y-b.y,a.z-b.z};}
float length(math::Vec3 v) noexcept { return std::sqrt(dot(v,v)); }
math::Vec3 vector_transform(const math::Transform& t, math::Vec3 v) noexcept {
    const auto& r=t.rotation;
    return {r[0]*v.x+r[1]*v.y+r[2]*v.z,r[3]*v.x+r[4]*v.y+r[5]*v.z,r[6]*v.x+r[7]*v.y+r[8]*v.z};
}
const Entry* find(const Project& p, std::string_view cat, std::string_view file) {
    for(const auto& e:p.entries()) if(e.category==cat && e.filename==file) return &e;
    return nullptr;
}

}

CockpitCamera::CockpitCamera() noexcept { update({},0,0,0); }
void CockpitCamera::update(const math::Vec3& position,float heading,float twist,float pitch,float eye_height) noexcept {
    yaw_=heading+twist;pitch_=pitch;
    transform_=math::make_transform({pitch,yaw_,0},{position.x,position.y+eye_height,position.z});
}
void CockpitCamera::set_record(const NativeCameraRecord& r) noexcept {
    yaw_=r.yaw;pitch_=r.pitch;
    transform_=math::make_transform({r.pitch,r.yaw,r.roll},r.position);
    set_projection_scale(r.focal,vertical_scale_);
}
math::Vec3 CockpitCamera::direction_to_camera(const math::Vec3& v) const noexcept {
    const auto& r=transform_.rotation;
    return {r[0]*v.x+r[3]*v.y+r[6]*v.z,r[1]*v.x+r[4]*v.y+r[7]*v.z,r[2]*v.x+r[5]*v.y+r[8]*v.z};
}
math::Vec3 CockpitCamera::world_to_camera(const math::Vec3& v) const noexcept {
    const auto& e=transform_.translation;
    return direction_to_camera({v.x-e.x,v.y-e.y,v.z-e.z});
}
float CockpitCamera::focal_length(float width) const noexcept {
    return std::floor((projection_width_>0?projection_width_:width)*.5f)*normalized_focal_;
}
float CockpitCamera::fov_deg() const noexcept { return std::atan(1.0f/normalized_focal_)*360.0f/pi; }
float CockpitCamera::default_near(float width) const noexcept {
    // The ATI edition draws only at 640x480 (its shell blanks the resolution row), where this is
    // 161; the player's REPR-4 window frames lie about 160..320 in front of the eye.
    const float focal=modern_display_?std::floor(640.0f*.5f)*normalized_focal_:focal_length(width);
    return focal*.5f+1.0f;
}
std::optional<math::Vec3> CockpitCamera::camera_to_screen(const math::Vec3& p,float w,float h) const noexcept {
    const float f=focal_length(w);
    const float near_z=clip_override_?near_:default_near(w);
    if(!std::isfinite(p.x)||!std::isfinite(p.y)||!std::isfinite(p.z)||p.z<near_z||p.z>far_||w<=0||h<=0)return std::nullopt;
    return math::Vec3{std::floor(w*.5f)+f*p.x/p.z,std::floor(h*.5f)-f*vertical_scale_*p.y/p.z,p.z};
}
std::optional<math::Vec3> CockpitCamera::world_to_screen(const math::Vec3& p,float w,float h) const noexcept {
    return camera_to_screen(world_to_camera(p),w,h);
}
float CockpitCamera::horizon_screen_y(float h) const noexcept {
    // Straight down (the down view's 90 degrees) or up, the horizon is off the frame: the float
    // tangent changes sign there and would fill the wrong half.
    const float radians=pitch_*pi/180.0f,cosine=std::cos(radians);
    if(cosine<1e-4f)return std::sin(radians)>0?-1.0e9f:1.0e9f;
    return std::floor(h*.5f)-focal_length(h*aspect_)*vertical_scale_*std::tan(radians);
}
void CockpitCamera::set_fov_deg(float v) noexcept {
    if(std::isfinite(v))normalized_focal_=std::clamp(1.0f/std::tan(std::clamp(v,1.0f,179.0f)*pi/360.0f),.5f,16.0f);
}
void CockpitCamera::set_projection_scale(float normalized_focal,float vertical_scale) noexcept {
    if(std::isfinite(normalized_focal))normalized_focal_=std::clamp(normalized_focal,.5f,16.0f);
    if(std::isfinite(vertical_scale)&&vertical_scale>0)vertical_scale_=vertical_scale;
}
void CockpitCamera::set_aspect_ratio(float v) noexcept { if(std::isfinite(v)&&v>0){aspect_=v;vertical_scale_=1.3333334f/v;} }
void CockpitCamera::set_viewport(int width,int height) noexcept {
    if(width<=0||height<=0)return;
    viewport_width_=static_cast<float>(width);
    viewport_height_=static_cast<float>(height);
    projection_width_=0;
    if(modern_display_&&width*3!=height*4){
        set_aspect_ratio(1.3333334f);
        projection_width_=std::min(static_cast<float>(width),static_cast<float>(height)*4.0f/3.0f);
    } else set_aspect_ratio(static_cast<float>(width)/height);
    if(!clip_override_)near_=default_near(static_cast<float>(width));
}
void CockpitCamera::set_clip_planes(float n,float f) noexcept {
    if(std::isfinite(n)&&std::isfinite(f)&&n>0&&f>n){near_=n;far_=f;clip_override_=true;}
}
void CockpitCamera::set_far_clip(float f) noexcept {
    if(std::isfinite(f)&&f>0)far_=f;
}
bool CockpitCamera::is_sphere_visible(const math::Vec3& center,float radius) const noexcept {
    const auto p=world_to_camera(center);const float r=std::max(0.0f,radius);
    if(!std::isfinite(p.x)||!std::isfinite(p.y)||!std::isfinite(p.z)||!std::isfinite(r))return false;
    if(p.z+r<near_||p.z-r>far_)return false;
    float tx=1.0f/normalized_focal_,ty=tx/(aspect_*vertical_scale_);
    if(projection_width_>0){ // Square pixels: the frame's own half extents over the focal length.
        const float f=focal_length(viewport_width_);
        tx=viewport_width_*.5f/f;
        ty=viewport_height_*.5f/(f*vertical_scale_);
    }
    return std::abs(p.x)<=p.z*tx+r*std::sqrt(1+tx*tx) &&
           std::abs(p.y)<=p.z*ty+r*std::sqrt(1+ty*ty);
}
bool CockpitCamera::is_aabb_visible(const Aabb3d& b) const noexcept {
    math::Vec3 c{(b.min.x+b.max.x)*.5f,(b.min.y+b.max.y)*.5f,(b.min.z+b.max.z)*.5f};
    return is_sphere_visible(c,length({b.max.x-c.x,b.max.y-c.y,b.max.z-c.z}));
}

CockpitResources load_cockpit_resources(const Project& project,const std::string& chassis) {
    CockpitResources out;
    if(const auto* e=find(project,"CPIT","MW2MECH.CPI")){out.layout=decode_cpit(project.data(*e));out.has_layout=true;}
    // Follow the same MEK->MTAB->BWD chassis resolution as the simulation, rather
    // than guessing the chassis from substrings or falling back to another mech.
    std::string model_name=chassis;
    if(const auto* mek=find(project,"MEK",chassis)) model_name=load_mech_chassis(project,*mek).model->filename;
    const auto dot_pos=model_name.find_last_of('.');
    const std::string hud_name=model_name.substr(0,dot_pos)+".HDI";
    if(const auto* e=find(project,"HUD",hud_name)){out.damage_diagram=decode_hud(project.data(*e));out.has_damage_diagram=true;}
    for(const auto& e:project.entries()){
        if(e.category=="FONT"&&e.filename=="BASE6X7.FNT")out.font=parse_vfx_font(project.data(e),e.filename);
        if(e.category!="XYC")continue;
        if(e.filename=="EGO.XYC")out.ego_xyc=parse_xyc_table(project.data(e),e.filename);
        else if(e.filename=="TOPLINE.XYC")out.topline_xyc=parse_xyc_table(project.data(e),e.filename);
        else if(e.filename=="BOTMLINE.XYC")out.botmline_xyc=parse_xyc_table(project.data(e),e.filename);
        else if(e.filename.starts_with("MON_"))out.mfd_frames.push_back(parse_xyc_table(project.data(e),e.filename));
    }
    if(out.has_damage_diagram){
        // HUD field +40 is the base SHP resource ID (0x1001b5c0), not a scale.
        for(const auto& entry:project.entries())if(entry.category=="SHP"&&entry.id==out.damage_diagram.scale[0]){
            out.paperdoll_shapes=parse_vfx_shape_table(project.data(entry),entry.filename);break;
        }
    }
    std::sort(out.mfd_frames.begin(),out.mfd_frames.end(),[](const auto& a,const auto& b){return a.name<b.name;});
    for(const auto& entry:project.entries()){
        if(entry.category=="SHP")out.hud_shapes.emplace(static_cast<std::int32_t>(entry.id),parse_vfx_shape_table(project.data(entry),entry.filename));
        else if(entry.category=="FONT"&&entry.id>=1&&entry.id<=3)out.hud_fonts[entry.id-1u]=parse_vfx_font(project.data(entry),entry.filename);
    }
    if(const auto* e=find(project,"BWD","MW2PIT.BWD"))out.hud_animations=native_hud_animation_records(project.data(*e));
    if(out.has_damage_diagram){
        out.paperdoll.shape_id=out.damage_diagram.scale[0];
        out.paperdoll.zones=out.damage_diagram.zones;
    }
    return out;
}

NativeSkyGround parse_skygnd_par(std::string_view text,std::string_view mission) {
    NativeSkyGround out;
    std::string key(mission.substr(0,std::min<std::size_t>(4,mission.size())));
    std::size_t pos=0;
    while(pos<text.size()){
        const auto eol=text.find('\n',pos);
        const std::string line(text.substr(pos,eol==std::string_view::npos?std::string_view::npos:eol-pos));
        pos=eol==std::string_view::npos?text.size():eol+1;
        char name[5]{};float rate=0;
        // "mission=%4s tile_sky=%f tile_ground=%f anim_rate=%f" straight into DAT_10182428 and
        // DAT_10182430, then a case-sensitive 4-byte strncmp (FUN_10066fa8).
        if(std::sscanf(line.c_str()," mission=%4s tile_sky=%f tile_ground=%f anim_rate=%f",name,&out.tile_sky,&out.tile_ground,&rate)!=4)continue;
        if(key.size()<4||std::string_view(name,4)!=key)continue;
        out.skirt_v=out.tile_sky*0.2f;out.scroll=out.tile_sky*rate;
        out.u0=0.0f;out.u1=out.tile_sky;
        return out;
    }
    // No line matched (0x1002750e falls out at EOF): the tiles keep the last line's values,
    // DAT_1018242c keeps its image value 2.4, and u1 and the scroll stay at their zero
    // initial values, so the sky quad samples one texel (a flat sky).
    if(!text.empty()){out.u0=out.u1=out.scroll=0.0f;}
    return out;
}

namespace {
// FUN_1002c630/FUN_1002c740: world quads in normalized repeating UVs on bindings 0x108/0x18c.
void sky_quad(SoftwareFramebuffer& fb,const CockpitCamera& camera,const SceneMaterialContext& materials,
              std::uint16_t attr,const std::array<math::Vec3,4>& p,const std::array<std::array<float,2>,4>& uv) {
    const auto* image=materials.resolve_binding_image(256+(attr&0xff));
    if(!image||image->width<=0||image->height<=0)return;
    std::array<RasterVertex3D,4> v{};
    for(std::size_t i=0;i<4;++i){
        const auto c=camera.world_to_camera(p[i]);
        v[i]={c.x,c.y*camera.vertical_scale(),c.z,uv[i][0]*static_cast<float>(image->width),
              uv[i][1]*static_cast<float>(image->height),1.0f};
    }
    fb.rasterize_polygon(attr,v,camera.focal_length(static_cast<float>(fb.width())),materials,false,camera.near_clip());
}
} // namespace

void render_sky_and_horizon(SoftwareFramebuffer& fb,const CockpitCamera& camera,const PlanetEnvironment&,const SceneMaterialContext& materials,NativeSkyGround* sky_ground) {
    // 0x10027930 selects texture bindings 0x18c/0x108 and feeds their RGB555
    // averages to sky/ground clear. Without an image FUN_1002c500 returns 0 and leaves
    // its outputs (DAT_100e4ed0.., zero-initialised) alone, so the clear is black.
    const auto sky=materials.resolve_binding_image(396)?materials.resolve_mode15_color(396):RgbColor{0,0,0};
    const auto ground=materials.resolve_binding_image(264)?materials.resolve_mode15_color(264):RgbColor{0,0,0};
    fb.clear(sky.r,sky.g,sky.b); // clear depth as well: framebuffer is reused across frames
    const float horizon=camera.horizon_screen_y(static_cast<float>(fb.height()));
    const int split=static_cast<int>(std::clamp(horizon,0.0f,static_cast<float>(fb.height())));
    fb.fill_rect(0,split,fb.width(),fb.height(),ground.r,ground.g,ground.b);
    if(!sky_ground)return;
    auto& g=*sky_ground;
    // The flags precede the horizon switch, so the HRZM gouraud band (FUN_10064930,
    // needing both DAT_10182504 and DAT_101824fc) is never drawn; see band_drawn().
    native_sky_fill_flags(g.flags,g.textured_sky,g.textured_ground);
    constexpr std::uint16_t mode=0x5000; // perspective textured, unlit
    if(g.textured_ground){ // FUN_10027860: +-16000000 at y 0, binding 0x108
        constexpr float e=16000000.0f;
        const float t=g.tile_ground;
        sky_quad(fb,camera,materials,mode|0x08,{{{-e,0,-e},{e,0,-e},{e,0,e},{-e,0,e}}},{{{0,0},{t,0},{t,t},{0,t}}});
    }
    if(g.textured_sky){
        // FUN_10027560: four skirts from the sky edge (y 2200000) to +-76800000 at y -400000.
        constexpr float a=64000000.0f,b=76800000.0f,top=2200000.0f,low=-400000.0f;
        const std::array<std::array<math::Vec3,4>,4> skirts{{
            {{{-a,top,-a},{a,top,-a},{b,low,-b},{-b,low,-b}}},
            {{{-a,top,a},{a,top,a},{b,low,b},{-b,low,b}}},
            {{{-a,top,-a},{-a,top,a},{-b,low,b},{-b,low,-b}}},
            {{{a,top,-a},{a,top,a},{b,low,b},{b,low,-b}}}}};
        const float u=g.tile_sky,v=g.skirt_v;
        for(const auto& q:skirts)sky_quad(fb,camera,materials,mode|0x8c,q,{{{0,0},{u,0},{u,v},{0,v}}});
        // FUN_10027760: +-64000000 at y 2000000, scrolled every frame by tile_sky * anim_rate.
        g.advance();
        constexpr float s=64000000.0f,y=2000000.0f;
        sky_quad(fb,camera,materials,mode|0x8c,{{{-s,y,-s},{s,y,-s},{s,y,s},{-s,y,s}}},
                 {{{g.u0,g.u0},{g.u1,g.u0},{g.u1,g.u1},{g.u0,g.u1}}});
    }
    // The backdrop is not depth-tested against the world.
    fb.clear_depth();
}

void render_world_scene_geometry(SoftwareFramebuffer& fb,const CockpitCamera& camera,const Scene& scene,const SceneMaterialContext& materials,const SunLight& sun,const PlanetEnvironment& planet,const CockpitRenderOptions& options) {
    struct Polygon {std::uint16_t attr;std::vector<RasterVertex3D> vertices;};
    struct Node {const SceneObject* object;math::Vec3 center;float radius;bool skip;std::uint16_t code;};
    std::vector<Polygon> polygons;
    std::vector<Node> nodes;
    std::vector<std::uint16_t> words;
    CockpitCamera culling=camera;culling.set_viewport(fb.width(),fb.height());
    if(options.unlimited_far)culling.set_clip_planes(culling.near_clip(),2147483648.0f); // FUN_1002e9f0(0x4f000000)
    const float focal=culling.focal_length(static_cast<float>(fb.width()));
    const float near_z=options.near_plane>0?options.near_plane:std::max(culling.near_clip(),options.near_z);
    const float lod_scale=focal/(std::max(1.0f,options.display_detail)*160.0f);
    std::unordered_map<std::int32_t,const SceneObject*> object_by_id;
    for(const auto& object:scene.objects)object_by_id.emplace(object.id,&object);
    for(const auto* ptr:native_scene_draw_list(scene)) {
        const auto& object=*ptr;
        if(object.meshes.empty())continue;
        bool skip=object.hidden||(options.hide_detail_objects&&(object.flags&0xf0u)==0xa0u)||
            (!options.object_density&&(object.flags&0xf0u)==0xc0u);
        bool inside=options.only_scene_root<0;
        auto code=static_cast<std::uint16_t>(object.flags);
        const SceneObject* ancestor=&object;
        for(std::size_t n=0;n<=scene.objects.size();++n) {
            for(const auto& unit:scene.gps_units)if(unit.root_object_id==ancestor->id)
                code=native_mover_part_code(static_cast<std::uint16_t>(object.flags));
            if(options.ignored_scene_root>=0&&ancestor->id==options.ignored_scene_root)skip=true;
            if(options.excluded_scene_root>=0&&ancestor->id==options.excluded_scene_root)skip=true;
            if(ancestor->id==options.only_scene_root)inside=true;
            if(ancestor->hidden)skip=true;
            const auto parent=object_by_id.find(ancestor->parent_id);
            if(parent==object_by_id.end()||parent->second==ancestor)break;
            ancestor=parent->second;
        }
        math::Vec3 lo{std::numeric_limits<float>::max(),std::numeric_limits<float>::max(),std::numeric_limits<float>::max()};
        math::Vec3 hi{std::numeric_limits<float>::lowest(),std::numeric_limits<float>::lowest(),std::numeric_limits<float>::lowest()};
        std::vector<math::Vec3> local;
        const auto levels=native_mesh_levels(object);
        const auto head=levels.front();
        for(auto i=head.begin;i<head.end;++i)for(const auto& v:object.meshes[i].vertices) {
            const math::Vec3 p{static_cast<float>(v.x)*object.scale.x,static_cast<float>(v.y)*object.scale.y,static_cast<float>(v.z)*object.scale.z};
            lo={std::min(lo.x,p.x),std::min(lo.y,p.y),std::min(lo.z,p.z)};
            hi={std::max(hi.x,p.x),std::max(hi.y,p.y),std::max(hi.z,p.z)};
            local.push_back(p);
        }
        if(local.empty())continue;
        const math::Vec3 center{(lo.x+hi.x)*0.5f,(lo.y+hi.y)*0.5f,(lo.z+hi.z)*0.5f};
        float radius2=0;
        for(const auto& p:local)radius2=std::max(radius2,dot(difference(p,center),difference(p,center)));
        nodes.push_back({ptr,object.world.apply(center),std::sqrt(radius2),skip||!inside,code});
        words.push_back(object.node_word);
    }
    const auto cull=[&](std::size_t i,float& depth) {
        const auto& n=nodes[i];depth=camera.world_to_camera(n.center).z;
        const auto delta=difference(n.center,camera.eye_position());
        const float far=camera.far_clip()+n.radius;
        if(options.cull_hidden_only)return n.skip;
        return n.skip||(!options.unlimited_far&&dot(delta,delta)>far*far)||!culling.is_sphere_visible(n.center,n.radius);
    };
    const auto walk=[&](std::size_t i,float depth,NativeDrawQueue& queue) {
        const auto& object=*nodes[i].object;
        const auto level=native_mesh_level(object,depth,lod_scale);
        if(options.drawn_levels)options.drawn_levels->emplace_back(object.id,level.begin);
        const float damage_shade=native_damage_shade(nodes[i].code,object.damage_level,planet.damage_brightens);
        for(auto m=level.begin;m<level.end;++m) {
            const auto& mesh=object.meshes[m];
            std::vector<RasterVertex3D> vertices;vertices.reserve(mesh.vertices.size());
            std::vector<math::Vec3> world_positions,world_normals;
            for(const auto& v:mesh.vertices) {
                const auto p=object.world.apply({static_cast<float>(v.x)*object.scale.x,static_cast<float>(v.y)*object.scale.y,static_cast<float>(v.z)*object.scale.z});
                const auto cp=camera.world_to_camera(p);
                const auto normal=vector_transform(object.world,{static_cast<float>(v.normal_x),static_cast<float>(v.normal_y),static_cast<float>(v.normal_z)});
                world_positions.push_back(p);world_normals.push_back(normal);
                const float shade=options.enable_lighting&&sun.light_flags!=0?native_vertex_light(sun,normal,p,damage_shade):1.0f;
                vertices.push_back({cp.x,cp.y*culling.vertical_scale(),cp.z,static_cast<float>(v.u),static_cast<float>(v.v),shade,{v.r,v.g,v.b}});
            }
            std::vector<bool> held(vertices.size(),false);
            const auto use=[&](std::size_t k){if(!held[k]){held[k]=true;queue.vertex();}};
            for(const auto& face:mesh.faces) {
                if(face.indices.size()<(face.render_mode()==2?2u:3u))continue;
                for(const auto k:face.indices)if(k>=vertices.size())throw std::runtime_error("Cockpit mesh face references absent vertex");
                const auto p0=world_positions[face.indices.front()];
                if(face.indices.size()>=3) {
                    const auto n=vector_transform(object.world,{static_cast<float>(face.normal_x),static_cast<float>(face.normal_y),static_cast<float>(face.normal_z)});
                    const auto delta=difference(p0,camera.eye_position());
                    if(!std::signbit(delta.y*n.y+delta.x*n.x+delta.z*n.z))continue;
                }
                std::vector<RasterVertex3D> in;in.reserve(face.indices.size());
                std::uint32_t all=3;
                for(const auto k:face.indices) {
                    auto v=vertices[k];
                    if(options.enable_lighting&&sun.light_flags==0)v.shade=native_vertex_light(sun,world_normals[k],p0,damage_shade);
                    all&=v.cam_z<near_z?1u:!options.unlimited_far&&v.cam_z>camera.far_clip()?2u:0u;
                    in.push_back(v);
                }
                if(all==1||all==2)continue;
                std::vector<RasterVertex3D> out;out.reserve(in.size()+2);
                std::uint32_t outside=15;
                const auto emit=[&](const RasterVertex3D& v) {
                    const float x=static_cast<float>(fb.width()/2)+focal*v.cam_x/v.cam_z;
                    const float y=static_cast<float>(fb.height()/2)-focal*v.cam_y/v.cam_z;
                    outside&=(x<0?1u:0u)|(x>fb.width()-1?2u:0u)|(y<0?4u:0u)|(y>fb.height()-1?8u:0u);
                    if(out.size()<20)out.push_back(v);else queue.go=false;
                };
                const auto cross=[&](std::size_t a,std::size_t b) {
                    use(face.indices[a]);use(face.indices[b]);queue.vertex();
                    const auto& lo=in[a].cam_z<in[b].cam_z?in[a]:in[b];
                    const auto& hi=in[a].cam_z<in[b].cam_z?in[b]:in[a];
                    const double t=(static_cast<double>(near_z)-lo.cam_z)/(static_cast<double>(hi.cam_z)-lo.cam_z);
                    const auto mix=[&](float x,float y){return static_cast<float>(x+(static_cast<double>(y)-x)*t);};
                    // FUN_1002ad40 interpolates the vertex color (+0x20..+0x28) too.
                    const auto channel=[&](std::uint8_t x,std::uint8_t y){return static_cast<std::uint8_t>(mix(x,y));};
                    emit({mix(lo.cam_x,hi.cam_x),mix(lo.cam_y,hi.cam_y),near_z,mix(lo.u,hi.u),mix(lo.v,hi.v),mix(lo.shade,hi.shade),
                          {channel(lo.vertex_color.r,hi.vertex_color.r),channel(lo.vertex_color.g,hi.vertex_color.g),
                           channel(lo.vertex_color.b,hi.vertex_color.b)}});
                };
                const auto near=[&](std::size_t k){return in[k].cam_z<near_z;};
                if(!near(0)){use(face.indices[0]);emit(in[0]);}
                for(std::size_t k=1;k<in.size();++k) {
                    if(near(k-1)!=near(k))cross(k-1,k);
                    if(!near(k)){use(face.indices[k]);emit(in[k]);}
                }
                if(near(in.size()-1)!=near(0))cross(in.size()-1,0);
                if(outside==0&&(out.size()>2||face.indices.size()<3)) {
                    std::vector<float> depths;depths.reserve(out.size());
                    for(const auto& v:out)depths.push_back(v.cam_z);
                    if(queue.polygon(static_cast<std::int32_t>(polygons.size()),depths)) {
                        auto attr=native_texture_face_attr(nodes[i].code,face.attr,materials.texture_disable_mask);
                        if(materials.image_enhancement) {
                            // Default enhancement hook, LAB_1002a210..0x1002a27b: mover parts (+2 &
                            // 0x100) take the node word's damage level (+0 & 0xf0), not the class bits.
                            const auto code=nodes[i].code;
                            const unsigned subtype=nodes[i].object->damage_level;
                            const unsigned color=(code&0x200u)?7u:(code&0x400u)?11u:
                                (code&0x100u)?(subtype<1?7u:subtype<12?3u:11u):8u;
                            attr=static_cast<std::uint16_t>(0x2000u|color);
                        } else if(materials.xray) {
                            attr=static_cast<std::uint16_t>(attr|0x2000u);
                        }
                        polygons.push_back({attr,std::move(out)});
                    }
                }
                if(!queue.go)return;
            }
        }
    };
    const auto order=native_draw_order(words,cull,walk);
    const bool previous_depth=fb.depth_test_enabled();
    fb.set_depth_test(false); // ATI3DCIF receives no Z state; all materials follow the same queue.
    const SceneMaterialContext black;
    for(const auto& entry:order) {
        const auto& polygon=polygons[static_cast<std::size_t>(entry.item)];
        if(materials.image_enhancement) {
            fb.rasterize_polygon(0,polygon.vertices,focal,black, false,near_z,options.force_affine_textures);
        }
        fb.rasterize_polygon(polygon.attr,polygon.vertices,focal,materials,options.enable_lighting,near_z,options.force_affine_textures);
    }
    fb.set_depth_test(previous_depth);
}
void render_world_npc_mechs(SoftwareFramebuffer& fb,const CockpitCamera& camera,const Simulation&,const SceneMaterialContext& materials,const SunLight& sun,const Scene* scene) {
    if(scene)render_world_scene_geometry(fb,camera,*scene,materials,sun,{},{});
}
Scene native_combat_scene(const Scene& source,std::span<const CombatProjectile> projectiles,const NativeEffectPool& effects) {
    Scene result;
    std::unordered_map<std::int32_t,const SceneObject*> templates;
    for(const auto& object:source.effect_templates)templates.emplace(object.id,&object);
    std::int32_t next_id=-2;
    for(const auto& object:source.objects)next_id=std::min(next_id,object.id-1);
    const auto append=[&](std::int32_t model,const math::Transform& pose,std::uint64_t relink) {
        const auto root=templates.find(model);
        if(root==templates.end())return;
        math::Transform inverse;
        const auto& base=root->second->world;
        for(std::size_t r=0;r<3;++r)for(std::size_t c=0;c<3;++c)inverse.rotation[r*3+c]=base.rotation[c*3+r];
        inverse.translation=inverse.apply({-base.translation.x,-base.translation.y,-base.translation.z});
        std::unordered_map<std::int32_t,std::int32_t> ids;
        const auto begin=result.objects.size();
        for(const auto& object:source.effect_templates) {
            const SceneObject* cursor=&object;
            for(std::size_t guard=0;guard<=source.effect_templates.size()&&cursor->id!=model;++guard) {
                const auto parent=templates.find(cursor->parent_id);
                if(parent==templates.end()||parent->second==cursor){cursor=nullptr;break;}
                cursor=parent->second;
            }
            if(!cursor||cursor->id!=model)continue;
            auto copy=object;
            ids.emplace(object.id,next_id--);
            copy.id=ids.at(object.id);copy.hidden=false;
            copy.render_relink=relink?relink+(result.objects.size()-begin):0;
            copy.world=math::compose(pose,math::compose(inverse,object.world));
            result.objects.push_back(std::move(copy));
        }
        for(auto i=begin;i<result.objects.size();++i) {
            auto& object=result.objects[i];
            const auto parent=ids.find(object.parent_id);
            object.parent_id=parent==ids.end()?-1:parent->second;
        }
    };
    for(const auto& projectile:projectiles)if(projectile.active&&projectile.model_object_id>=0)
        append(projectile.model_object_id,math::make_transform(projectile.model_angles,projectile.position),projectile.render_relink);
    for(const auto& effect:effects.active)append(effect.model_object_id,effect.pose,effect.render_relink);
    return result;
}
void render_combat_projectiles_and_effects(SoftwareFramebuffer& fb,const CockpitCamera& camera,
    const Simulation& sim,const Scene& source,const SceneMaterialContext& materials,const SunLight& sun,
    const CockpitRenderOptions& options) {
    const auto scene=native_combat_scene(source,sim.combat_projectiles(),sim.native_effect_pool());
    render_world_scene_geometry(fb,camera,scene,materials,sun,{},options);
}
void render_cockpit_canopy_frame(SoftwareFramebuffer& fb,const CockpitResources& res,const SceneMaterialContext& materials,CockpitViewMode mode) noexcept {
    // MW2.DLL never addresses the XYC category (0x1018d9b8 has no code references):
    // the ATI mission runtime composites no EGO/TOPLINE/BOTMLINE/MON artwork.
    (void)fb;(void)res;(void)materials;(void)mode;
}
namespace {
class FramebufferHudCanvas final : public NativeHudCanvas {
public:
    FramebufferHudCanvas(SoftwareFramebuffer& fb,const CockpitResources& res,const Palette& palette,
                         const CockpitCamera& camera,int resolution,const Simulation& sim,const Scene* world,
                         const SceneMaterialContext* materials,const SunLight* sun,const PlanetEnvironment* planet,
                         std::int32_t player_root,bool hide_player,const CockpitRenderOptions& render_options,
                         const NativeDisplayHudMapping& mapping)
        :fb_(fb),res_(res),palette_(palette),camera_(camera),sim_(sim),world_(world),materials_(materials),
         sun_(sun),planet_(planet),player_root_(player_root),hide_player_(hide_player),render_options_(render_options),
         map_(mapping) {
        const auto index=static_cast<std::size_t>(std::clamp(resolution,0,2));
        font_=res.hud_fonts[index]?&*res.hud_fonts[index]:res.hud_fonts[0]?&*res.hud_fonts[0]:res.font?&*res.font:nullptr;
        camera_.set_viewport(fb.width(),fb.height());
    }
    void shape(std::int32_t id,std::int32_t x,std::int32_t y,const NativeHudRect& clip,std::int32_t recolor6) override {
        if(const auto* s=find(id))draw(*s,x,y,clip,recolor6);
    }
    [[nodiscard]] std::uint8_t text_color() const noexcept {return text_color_;}
    void draw(const VfxShape& shape,std::int32_t x,std::int32_t y,const NativeHudRect& clip,std::int32_t recolor6) {
        const auto* s=&shape;
        const int ox=x+s->xmin,oy=y+s->ymin;
        for(int row=0;row<s->height;++row)for(int col=0;col<s->width;++col){
            const auto i=static_cast<std::size_t>(row)*static_cast<std::size_t>(s->width)+static_cast<std::size_t>(col);
            if(i>=s->opaque_mask.size()||!s->opaque_mask[i])continue;
            auto index=s->pixels[i];
            if(recolor6>=0&&index==6)index=static_cast<std::uint8_t>(recolor6);
            put(ox+col,oy+row,index,clip);
        }
    }
    void text(std::int32_t x,std::int32_t y,std::string_view text,std::uint8_t color,const NativeHudRect& clip) override {
        text_color_=color; // 0x1017953c keeps the last text color.
        if(!font_)return;
        for(const unsigned char ch:text){
            if(ch>=font_->glyphs.size())continue;
            const auto& g=font_->glyphs[ch];
            for(std::uint32_t gy=0;gy<g.height;++gy)for(std::uint32_t gx=0;gx<g.width;++gx){
                const auto i=static_cast<std::size_t>(gy)*g.width+gx;
                if(i>=g.pixels.size()||g.pixels[i]==static_cast<std::uint8_t>(font_->font_background&0xffu))continue;
                // 0x10179520 maps glyph index 14 to the text color (0x1017953c).
                put(x+static_cast<int>(gx),y+static_cast<int>(gy),g.pixels[i]==14?color:g.pixels[i],clip);
            }
            x+=static_cast<std::int32_t>(g.width);
        }
    }
    void line(std::int32_t x0,std::int32_t y0,std::int32_t x1,std::int32_t y1,std::uint8_t color,const NativeHudRect& clip) override {
        const int dx=std::abs(x1-x0),dy=-std::abs(y1-y0),sx=x0<x1?1:-1,sy=y0<y1?1:-1;
        int err=dx+dy;
        for(int guard=0;guard<100000;++guard){
            put(x0,y0,color,clip);
            if(x0==x1&&y0==y1)break;
            const int twice=2*err;
            if(twice>=dy){err+=dy;x0+=sx;}
            if(twice<=dx){err+=dx;y0+=sy;}
        }
    }
    void pixel(std::int32_t x,std::int32_t y,std::uint8_t color,const NativeHudRect& clip) override { put(x,y,color,clip); }
    std::int32_t font_height() const override { return font_?static_cast<std::int32_t>(font_->point_height):7; }
    std::int32_t char_width(char c) const override {
        const auto ch=static_cast<unsigned char>(c);
        return font_&&ch<font_->glyphs.size()?static_cast<std::int32_t>(font_->glyphs[ch].width):6;
    }
    std::optional<std::array<std::int32_t,2>> shape_size(std::int32_t id) const override {
        const auto* s=find(id);
        if(!s)return std::nullopt;
        return std::array<std::int32_t,2>{s->width,s->height};
    }
    std::int32_t shape_frames(std::int32_t id) const override {
        const auto it=res_.hud_shapes.find(id);
        return it==res_.hud_shapes.end()?0:static_cast<std::int32_t>(it->second.shapes.size());
    }
    void shape_frame(std::int32_t id,std::int32_t frame,std::int32_t x,std::int32_t y,const NativeHudRect& clip) override {
        const auto it=res_.hud_shapes.find(id);
        if(it==res_.hud_shapes.end()||frame<0||static_cast<std::size_t>(frame)>=it->second.shapes.size())return;
        draw(it->second.shapes[static_cast<std::size_t>(frame)],x,y,clip,-1);
    }
    std::optional<std::uint32_t> shape_bounds(std::int32_t id) const override {
        const auto* s=find(id);
        if(!s)return std::nullopt;
        return s->bounds;
    }
    std::int32_t shape_origin_y(std::int32_t id) const override {
        const auto* s=find(id);
        return s?static_cast<std::int32_t>(s->origin&0xffffu):0;
    }
    NativeHudProjection project(const math::Vec3& world) const override {
        // FUN_1002ea50: points behind the near plane project with |depth| and are not visible.
        const auto p=camera_.world_to_camera(world);
        const float w=static_cast<float>(fb_.width()),h=static_cast<float>(fb_.height());
        const float f=camera_.focal_length(w);
        const bool front=p.z>camera_.near_clip();
        const float z=std::max(std::abs(p.z),1.0e-7f);
        NativeHudProjection out{std::floor(w*.5f)+f*p.x/z,std::floor(h*.5f)-f*camera_.vertical_scale()*p.y/z,p.z,false};
        if(!map_.identity){ // Frame pixels back to the HUD's mode.
            out.x=(out.x-static_cast<float>(map_.offset_x))/map_.scale_x;
            out.y=(out.y-static_cast<float>(map_.offset_y))/map_.scale_y;
            out.visible=front&&out.x>=0&&out.x<static_cast<float>(map_.width)&&out.y>=0&&out.y<static_cast<float>(map_.height);
            return out;
        }
        out.visible=front&&out.x>=0&&out.x<w&&out.y>=0&&out.y<h;
        return out;
    }
    float focal_length() const override {
        return camera_.focal_length(static_cast<float>(fb_.width()))/map_.scale_x;
    }
    std::int32_t viewport_width() const override { return map_.identity?fb_.width():map_.width; }
    float vertical_scale() const override { return camera_.vertical_scale(); }
    void fill(const NativeHudRect& pane,std::uint8_t color) override {
        for(int y=pane.y0;y<=pane.y1;++y)for(int x=pane.x0;x<=pane.x1;++x)put(x,y,color,pane);
    }
    bool view(const NativeHudView& v,const NativeHudRect& hud_pane) override {
        if(!world_||!materials_||!sun_||!planet_)return false;
        if(v.ortho){render_ortho(v,*v.ortho,hud_pane);return true;}
        // A scaled HUD renders the view at the frame's resolution, over the pane's blocks.
        const auto corner=map_.block(hud_pane.x0,hud_pane.y0),end=map_.block(hud_pane.x1,hud_pane.y1);
        const NativeHudRect pane{corner[0],corner[1],end[2]-1,end[3]-1};
        const int w=pane.width(),h=pane.height();
        if(w<2||h<2)return false;
        CockpitRenderOptions options=render_options_;
        options.only_scene_root=-1;
        options.ignored_scene_root=-1;
        options.force_affine_textures=true;
        // FUN_10011f50, before every instrument view: DAT_10182534 = 1 (affine) and
        // DAT_10182538 = 0xb00, the mask that draws objects (0x300) and terrain (0x800) without
        // their textures.
        SceneMaterialContext materials=*materials_;
        materials.texture_disable_mask=0xb00;
        const Scene* scene=world_;
        Scene target_scene;
        if(v.kind==NativeHudView::Kind::Target){
            const auto index=static_cast<std::int32_t>(v.target&0xffu);
            for(std::size_t u=0;u<sim_.ai_manager().units().size();++u)
                if(sim_.npc_mover_id(u)==index&&(v.target&0xf00u)==0x200u)options.only_scene_root=sim_.ai_manager().units()[u].scene_root_id;
            if(options.only_scene_root<0)return false;
            // 0x100216c5: FUN_100260a0(target, 0) first, so the target is drawn in full detail.
            target_scene=mover_representation_scene(*world_,options.only_scene_root,0);
            scene=&target_scene;
            // 0x100217e3: DAT_1018251c = (DAT_101813cc == 1), so the xray code's 2 never applies.
            materials.image_enhancement=v.enhanced;
            materials.xray=false;
        } else if(v.kind!=NativeHudView::Kind::Ordnance||hide_player_) {
            // FUN_10011c80 cases 3 and 4 hide the player's node (+0x40, FUN_10010080) round the
            // view and show it again (FUN_100100b0); the ordnance view (case 5) leaves it.
            options.ignored_scene_root=player_root_;
        }
        SoftwareFramebuffer sub(w,h);
        CockpitCamera camera;
        camera.update(v.eye,v.yaw,0.0f,v.pitch,0.0f);
        camera.set_far_clip(camera_.far_clip()); // The one camera record's +0x40 serves every view.
        camera.set_viewport(w,h);
        camera.set_projection_scale(v.focal,camera.vertical_scale());
        if(v.kind==NativeHudView::Kind::Target){
            const auto c=palette_.colors[0];
            sub.clear(c.r,c.g,c.b);
        } else {
            render_sky_and_horizon(sub,camera,*planet_,materials);
        }
        render_world_scene_geometry(sub,camera,*scene,materials,*sun_,*planet_,options);
        blit_frame(sub,pane);
        return true;
    }
private:
    // FUN_100032b0 -> FUN_10001000 + FUN_10001180(0): the orthographic top-down render.
    // FUN_10029cb0 walks the geometry node list (FUN_1000e520 links at the head, so newest
    // first) through the cull hook (FUN_10001220; the map's 0x10003d40 first). FUN_10029b30
    // runs FUN_1002b370 per face: back-face test against the camera point, reject polygons
    // wholly nearer than +0x3c or beyond +0x40, clip at the near plane (FUN_1002ad40),
    // project with LAB_100013a0 to integer pane points and queue with the node word's sort
    // key. FUN_10029da0 quicksorts far to near, expands whole-node entries and draws through
    // DAT_1018254c: no clear (the pane keeps the frame or the map's 0xef fill) and no depth
    // test (ATI3DCIF has no Z state). The map adds 0x10003d90 (face colors) and 0x10003f70
    // (class 0 fill and outline, class 0x4000 FUN_10004020 height ramp).
    void render_ortho(const NativeHudView& v,const NativeOrthoCamera& cam,const NativeHudRect& pane) {
        const bool map=v.kind==NativeHudView::Kind::Map;
        const int w=pane.width(),h=pane.height();
        if(w<1||h<1)return;
        struct RestoreWorld {const Scene*& target;const Scene* original;~RestoreWorld(){target=original;}} restore{world_,world_};
        Scene map_world;
        if(map && !world_->mover_representations.empty()) {
            map_world=*world_;
            apply_mover_representations(map_world,cam.eye,
                camera_.focal_length(static_cast<float>(fb_.width()))/
                    (std::max(1.0f,render_options_.display_detail)*160.0f),player_root_,false);
            world_=&map_world;
        }
        const auto range=static_cast<std::int32_t>(v.range);
        const auto ramp=native_map_ramp(static_cast<std::int32_t>(planet_->max_clip_distance),
                                        static_cast<std::int32_t>(planet_->min_clip_distance));
        // FUN_10026160 codes every part of a GPS model 0x100 | subtype with owner +0x14
        // (DAT_10113e50 index, alliance FUN_10019400); the subtree walk finds that owner.
        struct Mech {std::int32_t alliance;std::uint16_t flags;};
        std::unordered_map<std::int32_t,Mech> mechs;
        const auto& ai=sim_.native_ai();
        const auto mech=[&](std::int32_t mover)->Mech{
            for(const auto& m:ai.movers)if(m.id==mover)
                return {native_ai_alliance(ai,static_cast<std::uint16_t>(0x200|(mover&0xff))),
                        static_cast<std::uint16_t>((m.hidden?2:0)|(m.destroyed?4:0)|(m.flag10?0x10:0))};
            return {2,0};
        };
        for(std::size_t u=0;u<sim_.ai_manager().units().size();++u)
            mechs[sim_.ai_manager().units()[u].scene_root_id]=mech(sim_.npc_mover_id(u));
        if(player_root_>=0)mechs[player_root_]=mech(ai.player);
        std::unordered_map<std::int32_t,const SceneObject*> by_id;
        for(const auto& o:world_->objects)by_id.emplace(o.id,&o);
        // Geometry nodes in list order. Hidden nodes (+0 & 0x1000: FUN_1000e3e0 relinks them
        // into 0x100712b0) are never walked: hidden objects and subtrees, and the subtype-0x70
        // parts FUN_10026160 hides. Only the map draws geometry (FUN_100032b0), after
        // running FUN_10026490 in camera mode 6.
        struct Node {const SceneObject* o;std::uint16_t code;Mech owner;bool skip;math::Vec3 center;float radius;};
        std::vector<Node> nodes;
        std::vector<std::uint16_t> words;
        for(const auto* ptr:native_scene_draw_list(*world_)){
            const auto& object=*ptr;
            if(object.meshes.empty())continue;
            Node n{&object,static_cast<std::uint16_t>(object.flags&0xffffu),{2,0},object.hidden||
                (!render_options_.object_density&&(object.flags&0xf0u)==0xc0u),{},0.0f};
            bool part=false;
            const SceneObject* node=&object;
            for(std::size_t k=0;k<=world_->objects.size()&&node&&!n.skip;++k){
                if(!map&&hide_player_&&player_root_>=0&&node->id==player_root_){n.skip=true;break;}
                if(const auto m=mechs.find(node->id);m!=mechs.end()){
                    n.code=native_mover_part_code(static_cast<std::uint16_t>(object.flags&0xffffu));
                    n.owner=m->second;part=true;break;
                }
                const auto parent=by_id.find(node->parent_id);
                if(parent==by_id.end()||parent->second==node)break;
                node=parent->second;
                if(node->hidden)n.skip=true;
            }
            if(part&&(n.code&0xf0)==0x70)n.skip=true;
            // FUN_10028d20 over the head LOD (the first WTBO and the ones merged into it): the
            // local AABB centre and the farthest vertex; FUN_10029840 moves the centre.
            math::Vec3 lo{std::numeric_limits<float>::max(),std::numeric_limits<float>::max(),std::numeric_limits<float>::max()};
            math::Vec3 hi{std::numeric_limits<float>::lowest(),std::numeric_limits<float>::lowest(),std::numeric_limits<float>::lowest()};
            std::vector<math::Vec3> local;
            const auto head=native_mesh_levels(object).front();
            for(std::size_t m=head.begin;m<head.end;++m){
                for(const auto& vtx:object.meshes[m].vertices){
                    const math::Vec3 p{static_cast<float>(vtx.x)*object.scale.x,static_cast<float>(vtx.y)*object.scale.y,static_cast<float>(vtx.z)*object.scale.z};
                    lo={std::min(lo.x,p.x),std::min(lo.y,p.y),std::min(lo.z,p.z)};
                    hi={std::max(hi.x,p.x),std::max(hi.y,p.y),std::max(hi.z,p.z)};
                    local.push_back(p);
                }
            }
            if(!local.empty()){
                const math::Vec3 c{(hi.x+lo.x)*0.5f,(hi.y+lo.y)*0.5f,(hi.z+lo.z)*0.5f};
                float r2=0.0f;
                for(auto k=local.size();k-->0;){
                    const float dx=local[k].x-c.x,dy=local[k].y-c.y,dz=local[k].z-c.z;
                    r2=std::max(r2,dx*dx+dz*dz+dy*dy);
                }
                n.center=object.world.apply(c);n.radius=std::sqrt(r2);
            }
            nodes.push_back(n);
            words.push_back(object.node_word);
        }
        struct Vtx {math::Vec3 c;float u,v,shade;std::array<std::int32_t,2> p{};};
        struct Poly {std::uint16_t attr;std::vector<Vtx> v;};
        std::vector<Poly> polys;
        const auto cull=[&](std::size_t i,float& depth){
            const auto& n=nodes[i];
            if(n.skip||(map&&native_map_culled(n.code,n.owner.flags)))return true; // 0x10003d40
            return cam.cull_sphere(n.center,n.radius,depth)!=0;
        };
        const auto walk=[&](std::size_t i,float depth,NativeDrawQueue& q){
            const auto& object=*nodes[i].o;
            const auto code=nodes[i].code;
            // FUN_10001000 retains the main camera's +0xa0 LOD threshold scale.
            const float lod_scale=camera_.focal_length(static_cast<float>(fb_.width()))/
                (std::max(1.0f,render_options_.display_detail)*160.0f);
            const auto level=native_mesh_level(object,depth,lod_scale);
            if(render_options_.drawn_levels)render_options_.drawn_levels->emplace_back(object.id,level.begin);
            const float damage_shade=native_damage_shade(code,object.damage_level,planet_->damage_brightens);
            for(auto m=level.begin;m<level.end;++m){
                const auto& mesh=object.meshes[m];
                std::vector<math::Vec3> world;world.reserve(mesh.vertices.size());
                std::vector<Vtx> verts;verts.reserve(mesh.vertices.size());
                for(const auto& vtx:mesh.vertices){
                    const auto p=object.world.apply({static_cast<float>(vtx.x)*object.scale.x,
                        static_cast<float>(vtx.y)*object.scale.y,static_cast<float>(vtx.z)*object.scale.z});
                    const auto n=vector_transform(object.world,{static_cast<float>(vtx.normal_x),static_cast<float>(vtx.normal_y),static_cast<float>(vtx.normal_z)});
                    const float shade=!map&&sun_->light_flags!=0?native_vertex_light(*sun_,n,p,damage_shade):1.0f;
                    world.push_back(p);
                    verts.push_back({cam.to_camera(p),static_cast<float>(vtx.u),static_cast<float>(vtx.v),shade});
                }
                // Vertex +0x24: a screen vertex (FUN_10025bb0) is taken on first use per call.
                std::vector<bool> held(mesh.vertices.size(),false);
                const auto use=[&](std::size_t idx){if(!held[idx]){held[idx]=true;q.vertex();}};
                for(const auto& face:mesh.faces){
                    const std::size_t minimum=!map&&face.render_mode()==2?2u:3u;
                    if(face.indices.size()<minimum)continue;
                    bool valid=true;
                    for(const auto idx:face.indices)valid=valid&&idx<world.size();
                    if(!valid)continue;
                    const auto& p0=world[face.indices.front()];
                    if(face.indices.size()>=3){ // FUN_1002b370 back-face test against the camera point.
                        const auto n=vector_transform(object.world,{static_cast<float>(face.normal_x),static_cast<float>(face.normal_y),static_cast<float>(face.normal_z)});
                        if(!std::signbit((p0.y-cam.eye.y)*n.y+(p0.x-cam.eye.x)*n.x+(p0.z-cam.eye.z)*n.z))continue;
                    }
                    const auto attr=map?native_map_face_attr(code,face.attr,nodes[i].owner.alliance):
                        native_texture_face_attr(code,face.attr,materials_->texture_disable_mask);
                    std::vector<Vtx> in;in.reserve(face.indices.size());
                    std::uint32_t all=3;
                    for(const auto idx:face.indices){
                        auto vtx=verts[idx];
                        // Positional light uses polygon vertex 0 with each vertex's normal.
                        if(!map&&sun_->light_flags==0){
                            const auto& m=mesh.vertices[idx];
                            vtx.shade=native_vertex_light(*sun_,vector_transform(object.world,{static_cast<float>(m.normal_x),static_cast<float>(m.normal_y),static_cast<float>(m.normal_z)}),p0,damage_shade);
                        }
                        all&=vtx.c.z<cam.near_z?1u:vtx.c.z>cam.far_z?2u:0u;
                        in.push_back(vtx);
                    }
                    if(all==1||all==2)continue;
                    // FUN_1002ad40: intersections at +0x3c, interpolated from the nearer vertex.
                    const auto clip=[&](const Vtx& a,const Vtx& b){
                        const Vtx& lo=a.c.z<b.c.z?a:b;const Vtx& hi=a.c.z<b.c.z?b:a;
                        const double span=static_cast<double>(hi.c.z)-lo.c.z;
                        if(std::fabs(span)<1.0e-7)return Vtx{{lo.c.x,lo.c.y,cam.near_z},lo.u,lo.v,lo.shade};
                        const double t=(static_cast<double>(cam.near_z)-lo.c.z)/span;
                        const auto mix=[&](float x,float y){return static_cast<float>(x+(static_cast<double>(y)-x)*t);};
                        return Vtx{{mix(lo.c.x,hi.c.x),mix(lo.c.y,hi.c.y),cam.near_z},mix(lo.u,hi.u),mix(lo.v,hi.v),mix(lo.shade,hi.shade)};
                    };
                    std::vector<Vtx> out;out.reserve(in.size()+2);
                    std::uint32_t outside=0x0f;
                    // LAB_100013a0: every vertex joins the outcodes; a 21st is dropped and stops the walk.
                    const auto emit=[&](Vtx x){
                        x.p=cam.to_screen(x.c);
                        outside&=(x.p[0]<0?1u:0u)|(x.p[0]>w-1?2u:0u)|(x.p[1]<0?4u:0u)|(x.p[1]>h-1?8u:0u);
                        if(out.size()<20)out.push_back(x);else q.go=false;
                    };
                    const auto near=[&](const Vtx& x){return x.c.z<cam.near_z;};
                    const auto index=[&](std::size_t k){return static_cast<std::size_t>(face.indices[k]);};
                    // FUN_1002ad40 takes both end points (FUN_1002ac80) and one new vertex.
                    const auto cross=[&](std::size_t a,std::size_t b){use(index(a));use(index(b));q.vertex();emit(clip(in[a],in[b]));};
                    if(!near(in[0])){use(index(0));emit(in[0]);}
                    for(std::size_t k=1;k<in.size();++k){
                        if(near(in[k-1])!=near(in[k]))cross(k-1,k);
                        if(!near(in[k])){use(index(k));emit(in[k]);}
                    }
                    if(near(in.back())!=near(in[0]))cross(in.size()-1,0);
                    if(outside==0&&(out.size()>2||face.indices.size()<3)){
                        std::vector<float> depths;depths.reserve(out.size());
                        for(const auto& x:out)depths.push_back(x.c.z);
                        if(q.polygon(static_cast<std::int32_t>(polys.size()),depths))polys.push_back({attr,std::move(out)});
                    }
                    if(!q.go)return;
                }
            }
        };
        const auto order=native_draw_order(words,cull,walk);
        SoftwareFramebuffer sub(w,h);
        for(int y=0;y<h;++y)for(int x=0;x<w;++x){
            const int fx=pane.x0+x,fy=pane.y0+y;
            const auto b=map_.block(fx,fy); // The block's first frame pixel stands for it.
            if(b[0]<0||b[1]<0||b[0]>=fb_.width()||b[1]>=fb_.height())continue;
            const auto c=fb_.get_pixel(b[0],b[1]);
            sub.set_pixel(x,y,c.r,c.g,c.b);
        }
        sub.set_depth_test(false);
        const auto outline=[&](const std::vector<Vtx>& p,const RgbColor& c){
            for(std::size_t i=0;i<p.size();++i){
                const auto& a=p[i].p;const auto& b=p[(i+1)%p.size()].p;
                const int n=std::max(std::abs(b[0]-a[0]),std::abs(b[1]-a[1]));
                if(n>4*(w+h))continue; // Native clips; far-off edges never reach the pane.
                for(int k=0;k<=n;++k){
                    const float t=n?static_cast<float>(k)/static_cast<float>(n):0.0f;
                    const int x=static_cast<int>(std::lround(a[0]+(b[0]-a[0])*t)),y=static_cast<int>(std::lround(a[1]+(b[1]-a[1])*t));
                    if(x>=0&&y>=0&&x<w&&y<h)sub.set_pixel(x,y,c.r,c.g,c.b);
                }
            }
        };
        const auto fan=[&](const std::vector<Vtx>& p,std::uint16_t attr,bool ramp_colors){
            std::vector<C3dVertex> c;c.reserve(p.size());
            const auto fill=materials_->palette_floats.lookup(0);
            for(const auto& x:p){
                C3dVertex s{};s.x=static_cast<float>(x.p[0]);s.y=static_cast<float>(x.p[1]);s.z=1.0f;s.w=1.0f;
                const auto rgb=ramp_colors?materials_->palette_floats.lookup(static_cast<std::uint8_t>(
                    native_map_shade(range,x.c.z,ramp[0],ramp[1])|(attr&0xf0))):fill;
                s.r=rgb.r;s.g=rgb.g;s.b=rgb.b;
                c.push_back(s);
            }
            for(std::size_t k=1;k+1<c.size();++k)sub.rasterize_triangle(c[0],c[k],c[k+1],nullptr,false,false,false,false,false);
        };
        for(const auto& entry:order){
            if(entry.item<0||static_cast<std::size_t>(entry.item)>=polys.size())continue;
            const auto& poly=polys[static_cast<std::size_t>(entry.item)];
            const auto mode=poly.attr>>12;
            if(map&&mode==3)continue; // FUN_1002a530 sprites: no static world face uses them.
            if(map&&(mode==0||mode==2)){
                if(mode==0)fan(poly.v,poly.attr,false);
                outline(poly.v,materials_->palette_floats.lookup(static_cast<std::uint8_t>(poly.attr&0xffu)));
            } else if(map&&mode==4){
                fan(poly.v,poly.attr,true);
            } else {
                // FUN_10026b30 on the integer pane points. FUN_1002bd20 still takes w = +0x8c /
                // depth (camera +0x8c is 1), so perspective-textured classes weight their UVs
                // by the true depth.
                std::vector<RasterVertex3D> c;c.reserve(poly.v.size());
                std::vector<std::array<float,2>> s;s.reserve(poly.v.size());
                for(const auto& x:poly.v){
                    c.push_back({0.0f,0.0f,x.c.z,x.u,x.v,x.shade});
                    s.push_back({static_cast<float>(x.p[0]),static_cast<float>(x.p[1])});
                }
                sub.rasterize_screen_polygon(poly.attr,c,s,*materials_,!map);
            }
        }
        blit(sub,pane);
    }
    // `pane` in frame pixels.
    void blit_frame(const SoftwareFramebuffer& sub,const NativeHudRect& pane) {
        for(int y=0;y<sub.height();++y)for(int x=0;x<sub.width();++x){
            const auto c=sub.get_pixel(x,y);
            if(pane.x0+x>=0&&pane.x0+x<fb_.width()&&pane.y0+y>=0&&pane.y0+y<fb_.height())fb_.set_pixel(pane.x0+x,pane.y0+y,c.r,c.g,c.b);
        }
    }
    // `pane` in HUD pixels: each sub pixel fills its block.
    void blit(const SoftwareFramebuffer& sub,const NativeHudRect& pane) {
        if(map_.identity){blit_frame(sub,pane);return;}
        for(int y=0;y<sub.height();++y)for(int x=0;x<sub.width();++x){
            const auto c=sub.get_pixel(x,y);
            fill_block(pane.x0+x,pane.y0+y,c);
        }
    }
    void fill_block(int x,int y,const RgbColor& c) {
        const auto b=map_.block(x,y);
        fb_.fill_rect(b[0],b[1],b[2],b[3],c.r,c.g,c.b);
    }
    const VfxShape* find(std::int32_t id) const {
        const auto it=res_.hud_shapes.find(id);
        if(it==res_.hud_shapes.end()||it->second.shapes.empty())return nullptr;
        return &it->second.shapes.front();
    }
    void put(int x,int y,std::uint8_t index,const NativeHudRect& clip) {
        if(!map_.identity){
            if(x<clip.x0||x>clip.x1||y<clip.y0||y>clip.y1||x<0||y<0||x>=map_.width||y>=map_.height)return;
            fill_block(x,y,palette_.colors[index]);
            return;
        }
        if(x<clip.x0||x>clip.x1||y<clip.y0||y>clip.y1||x<0||y<0||x>=fb_.width()||y>=fb_.height())return;
        const auto c=palette_.colors[index];
        fb_.set_pixel(x,y,c.r,c.g,c.b);
    }
    SoftwareFramebuffer& fb_;
    const CockpitResources& res_;
    const Palette& palette_;
    CockpitCamera camera_;
    const Simulation& sim_;
    const Scene* world_;
    const SceneMaterialContext* materials_;
    const SunLight* sun_;
    const PlanetEnvironment* planet_;
    std::int32_t player_root_;
    bool hide_player_{true}; // Set only when the caller asks to skip the player's subtree.
    const CockpitRenderOptions& render_options_;
    const VfxFont* font_{};
    std::uint8_t text_color_{14}; // 0x10179520 is the identity map until a text color is set.
    NativeDisplayHudMapping map_;
};
} // namespace

void render_cockpit_hud_and_mfds(SoftwareFramebuffer& fb,const CockpitCamera& camera,const CockpitResources& resources,const Simulation& sim,const CockpitRenderOptions& options,const Palette* palette,const Scene* world,const SceneMaterialContext* materials,const SunLight* sun,const PlanetEnvironment* planet) {
    const bool hud_text=std::any_of(sim.hud_text().slots.begin(),sim.hud_text().slots.end(),
        [](const NativeHudTextSlot& slot){return slot.active;});
    if(!options.enable_hud&&!options.overlays&&!hud_text)return;
    Palette fallback;
    for(std::size_t i=0;i<fallback.colors.size();++i){
        const auto v=static_cast<std::uint8_t>(i);
        fallback.colors[i]={v,v,v};
    }
    const auto mapping=native_display_hud_mapping(fb.width(),fb.height(),options.modern_display);
    const auto layout=native_hud_layout(resources.has_layout?&resources.layout:nullptr,mapping.width,mapping.height,options.hud_panels);
    NativeHudState local=sim.native_hud();
    auto& state=options.hud_state?*options.hud_state:local;
    if(!state.animations_loaded){ // PITF -> MW2PIT.BWD ANM2 (FUN_10002120) at mech load.
        for(const auto& record:resources.hud_animations)(void)native_hud_add_animation(state,record);
        state.animations_loaded=true;
    }
    const auto player=options.player_scene_root>=0?options.player_scene_root:options.ignored_scene_root;
    FramebufferHudCanvas canvas(fb,resources,palette?*palette:fallback,camera,layout.resolution,sim,world,materials,sun,planet,
                                player,options.ignored_scene_root>=0,options,mapping);
    if(options.enable_hud)draw_native_hud(state,layout,sim.native_hud_input(),resources.paperdoll,canvas,options.hud_panels,options.hud_random);
    // FUN_100631d0 runs after the main view and FUN_10018c70; DAT_10178af0 is this frame's glitch shrink.
    if(options.overlays)native_overlay_frame(*options.overlays,state.present_rect.has_value(),&canvas,mapping.width,mapping.height,layout.variant);
    draw_native_hud_text(sim.hud_text(),layout,canvas,sim.simulation_ticks(),canvas.text_color()); // FUN_10002cf0
    if(sim.pause_picture())draw_native_pause_picture(layout,canvas); // FUN_10034f70
}
namespace {
// MW2_RENDER_PROFILE: mean milliseconds per phase of render_first_person_cockpit, every 120
// frames. With the GPU renderer the triangle phases measure recording, not drawing.
struct RenderProfile {
    std::array<double,5> sum{};
    int frames{};
    std::chrono::steady_clock::time_point mark;
    bool on=std::getenv("MW2_RENDER_PROFILE")!=nullptr;
    void start(){if(on)mark=std::chrono::steady_clock::now();}
    void lap(std::size_t phase){
        if(!on)return;
        const auto now=std::chrono::steady_clock::now();
        sum[phase]+=std::chrono::duration<double,std::milli>(now-mark).count();
        mark=now;
    }
    void frame(){
        if(!on||++frames<120)return;
        std::fprintf(stderr,"render ms/frame: sky %.2f world %.2f canopy %.2f hud %.2f total %.2f\n",
            sum[0]/frames,sum[1]/frames,sum[2]/frames,sum[3]/frames,(sum[0]+sum[1]+sum[2]+sum[3])/frames);
        sum={};frames=0;
    }
};
RenderProfile render_profile;
}

void render_first_person_cockpit(SoftwareFramebuffer& fb,const CockpitCamera& camera,const CockpitResources& resources,const Simulation& sim,const Scene* world,const SceneMaterialContext& materials,const PlanetEnvironment& planet,const ClimateEnvironment&,const SunLight& sun,const Scene*,const CockpitRenderOptions& options) {
    render_profile.start();
    CockpitCamera view=camera;view.set_modern_display(options.modern_display);view.set_viewport(fb.width(),fb.height());
    render_sky_and_horizon(fb,view,planet,materials,options.sky);
    render_profile.lap(0);
    Scene combined;
    if(world&&(!sim.combat_projectiles().empty()||!sim.native_effects().empty())) {
        auto combat=native_combat_scene(*world,sim.combat_projectiles(),sim.native_effect_pool());
        if(!combat.objects.empty()) {
            combined=*world;
            for(auto& object:combat.objects) {
                combined.objects.push_back(std::move(object));
            }
            world=&combined;
        }
    }
    if(world) {
        // 0x100047c0 (FUN_10004720 at load): the first class-0x90 world object (the Trial
        // arena domes) leaves the world tree (FUN_10010140) and is drawn first, behind
        // everything, with the far plane at 2^31 and cull 0x1002ee20 (no distance test).
        const auto backdrop=std::find_if(world->objects.begin(),world->objects.end(),[](const SceneObject& o) {
            return o.parent_id<0&&(o.flags&0xf0u)==0x90u;
        });
        auto world_options=options;
        if(backdrop!=world->objects.end()&&options.only_scene_root<0) {
            auto backdrop_options=options;
            backdrop_options.only_scene_root=backdrop->id;
            backdrop_options.unlimited_far=true;
            render_world_scene_geometry(fb,view,*world,materials,sun,planet,backdrop_options);
            world_options.excluded_scene_root=backdrop->id;
        }
        render_world_scene_geometry(fb,view,*world,materials,sun,planet,world_options);
        // 0x1000498d: in the cockpit view (DAT_10182988) FUN_1002ec00 keeps every class-0xa0
        // part out of the world pass, and the first class-0xa0 object of the world list
        // (DAT_1017d7b4, found by FUN_10004720: the player's REPR-4 window frames) is drawn
        // last and alone (FUN_10029eb0) with the near plane at 8 (FUN_1002e9e0) and the cull
        // 0x1002efd0. The frames therefore cover the world whatever its distance, and the
        // camera's own near plane (161 at 640x480) does not cut the struts' near ends.
        if(options.hide_detail_objects&&options.only_scene_root<0) {
            std::unordered_map<std::int32_t,const SceneObject*> by_id;
            for(const auto& object:world->objects)by_id.emplace(object.id,&object);
            const auto shown=[&](const SceneObject& object) {
                const SceneObject* node=&object;
                for(std::size_t n=0;n<=world->objects.size();++n) {
                    if(node->hidden)return false;
                    const auto parent=by_id.find(node->parent_id);
                    if(parent==by_id.end()||parent->second==node)break;
                    node=parent->second;
                }
                return true;
            };
            const auto frames=std::find_if(world->objects.begin(),world->objects.end(),[&](const SceneObject& o) {
                return (o.flags&0xf0u)==0xa0u&&shown(o);
            });
            if(frames!=world->objects.end()) {
                auto cockpit_options=options;
                cockpit_options.hide_detail_objects=false;
                cockpit_options.only_scene_root=frames->id;
                cockpit_options.near_plane=8.0f;
                cockpit_options.cull_hidden_only=true;
                cockpit_options.drawn_levels=nullptr;
                render_world_scene_geometry(fb,view,*world,materials,sun,planet,cockpit_options);
            }
        }
    }
    render_profile.lap(1);
    if(options.enable_cockpit_frame)render_cockpit_canopy_frame(fb,resources,materials,options.view_mode);
    render_profile.lap(2);
    render_cockpit_hud_and_mfds(fb,view,resources,sim,options,&materials.palette,world,&materials,&sun,&planet);
    render_profile.lap(3);
    render_profile.frame();
}
} // namespace mech2
