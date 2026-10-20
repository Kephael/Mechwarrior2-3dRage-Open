#include "mech2/cockpit.hpp"
#include "mech2/chassis.hpp"
#include "mech2/native_ai.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <unordered_map>

namespace mech2 {
namespace {
constexpr float pi = 3.14159265358979323846f;
float dot(math::Vec3 a, math::Vec3 b) noexcept { return a.x*b.x+a.y*b.y+a.z*b.z; }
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
math::Vec3 CockpitCamera::direction_to_camera(const math::Vec3& v) const noexcept {
    const auto& r=transform_.rotation;
    return {r[0]*v.x+r[3]*v.y+r[6]*v.z,r[1]*v.x+r[4]*v.y+r[7]*v.z,r[2]*v.x+r[5]*v.y+r[8]*v.z};
}
math::Vec3 CockpitCamera::world_to_camera(const math::Vec3& v) const noexcept {
    const auto& e=transform_.translation;
    return direction_to_camera({v.x-e.x,v.y-e.y,v.z-e.z});
}
float CockpitCamera::focal_length(float width) const noexcept { return std::floor(width*.5f)*normalized_focal_; }
float CockpitCamera::fov_deg() const noexcept { return std::atan(1.0f/normalized_focal_)*360.0f/pi; }
std::optional<math::Vec3> CockpitCamera::camera_to_screen(const math::Vec3& p,float w,float h) const noexcept {
    const float f=focal_length(w);
    const float near_z=clip_override_?near_:f*.5f+1.0f;
    if(!std::isfinite(p.x)||!std::isfinite(p.y)||!std::isfinite(p.z)||p.z<near_z||p.z>far_||w<=0||h<=0)return std::nullopt;
    return math::Vec3{std::floor(w*.5f)+f*p.x/p.z,std::floor(h*.5f)-f*vertical_scale_*p.y/p.z,p.z};
}
std::optional<math::Vec3> CockpitCamera::world_to_screen(const math::Vec3& p,float w,float h) const noexcept {
    return camera_to_screen(world_to_camera(p),w,h);
}
float CockpitCamera::horizon_screen_y(float h) const noexcept {
    return std::floor(h*.5f)-focal_length(h*aspect_)*vertical_scale_*std::tan(pitch_*pi/180.0f);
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
    set_aspect_ratio(static_cast<float>(width)/height);
    if(!clip_override_)near_=focal_length(static_cast<float>(width))*.5f+1.0f;
}
void CockpitCamera::set_clip_planes(float n,float f) noexcept {
    if(std::isfinite(n)&&std::isfinite(f)&&n>0&&f>n){near_=n;far_=f;clip_override_=true;}
}
bool CockpitCamera::is_sphere_visible(const math::Vec3& center,float radius) const noexcept {
    const auto p=world_to_camera(center);const float r=std::max(0.0f,radius);
    if(!std::isfinite(p.x)||!std::isfinite(p.y)||!std::isfinite(p.z)||!std::isfinite(r))return false;
    if(p.z+r<near_||p.z-r>far_)return false;
    const float tx=1.0f/normalized_focal_,ty=tx/(aspect_*vertical_scale_);
    return std::abs(p.x)<=p.z*tx+r*std::sqrt(1+tx*tx) &&
           std::abs(p.y)<=p.z*ty+r*std::sqrt(1+ty*ty);
}
bool CockpitCamera::is_aabb_visible(const Aabb3d& b) const noexcept {
    math::Vec3 c{(b.min.x+b.max.x)*.5f,(b.min.y+b.max.y)*.5f,(b.min.z+b.max.z)*.5f};
    return is_sphere_visible(c,length({b.max.x-c.x,b.max.y-c.y,b.max.z-c.z}));
}

CockpitResources load_cockpit_resources(const Project& project,const std::string& mek_filename) {
    CockpitResources out;
    if(const auto* e=find(project,"CPIT","MW2MECH.CPI")){out.layout=decode_cpit(project.data(*e));out.has_layout=true;}
    // Follow the same MEK->MTAB->BWD chassis resolution as the simulation, rather
    // than guessing the chassis from substrings or falling back to another mech.
    std::string model_name=mek_filename;
    if(const auto* mek=find(project,"MEK",mek_filename)) model_name=load_mech_chassis(project,*mek).model->filename;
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
        // HUD field +40 is the base SHP resource ID (1001b5c0), not a scale.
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
        char name[5]{};float sky=0,ground=0,rate=0;
        // "mission=%4s tile_sky=%f tile_ground=%f anim_rate=%f", then a 4-byte strncmp.
        if(std::sscanf(line.c_str()," mission=%4s tile_sky=%f tile_ground=%f anim_rate=%f",name,&sky,&ground,&rate)!=4)continue;
        if(key.size()<4||std::string_view(name,4)!=key)continue;
        out.tile_sky=sky;out.tile_ground=ground;
        out.skirt_v=sky*0.2f;out.scroll=sky*rate;
        out.u0=0.0f;out.u1=sky;
        return out;
    }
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

void render_sky_and_horizon(SoftwareFramebuffer& fb,const CockpitCamera& camera,const PlanetEnvironment& planet,const SceneMaterialContext& materials,NativeSkyGround* sky_ground) {
    // 10027930 selects texture bindings 0x18c/0x108 and feeds their RGB555
    // averages to sky/ground clear. Palette fallback is for minimal fixtures.
    const auto sky=materials.resolve_binding_image(396)?materials.resolve_mode15_color(396):
        materials.palette.colors[static_cast<std::uint8_t>(planet.sky_color_index)];
    const auto ground=materials.resolve_binding_image(264)?materials.resolve_mode15_color(264):
        materials.palette.colors[static_cast<std::uint8_t>(planet.ground_color_index)];
    fb.clear(sky.r,sky.g,sky.b); // clear depth as well: framebuffer is reused across frames
    const float horizon=camera.horizon_screen_y(static_cast<float>(fb.height()));
    const int split=static_cast<int>(std::clamp(horizon,0.0f,static_cast<float>(fb.height())));
    for(int y=split;y<fb.height();++y)for(int x=0;x<fb.width();++x)fb.set_pixel(x,y,ground.r,ground.g,ground.b);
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

void render_world_scene_geometry(SoftwareFramebuffer& fb,const CockpitCamera& camera,const Scene& scene,const SceneMaterialContext& materials,const SunLight& sun,const PlanetEnvironment&,const CockpitRenderOptions& options) {
    struct Deferred {std::uint16_t attr;std::vector<RasterVertex3D> vertices;float depth;};
    std::vector<Deferred> translucent;
    CockpitCamera culling=camera;culling.set_viewport(fb.width(),fb.height());
    const float focal=camera.focal_length(static_cast<float>(fb.width()));
    const float near_z=std::max(culling.near_clip(),options.near_z);
    std::unordered_map<std::int32_t,const SceneObject*> object_by_id;
    for(const auto& object:scene.objects)object_by_id.emplace(object.id,&object);
    for(const auto& object:scene.objects){
        if(object.hidden)continue;
        bool ignored=false;
        const SceneObject* ancestor=&object;
        // Bound traversal also protects against malformed parent cycles.
        for(std::size_t n=0;n<=scene.objects.size();++n){
            if(options.ignored_scene_root>=0&&ancestor->id==options.ignored_scene_root){ignored=true;break;}
            const auto parent=object_by_id.find(ancestor->parent_id);
            if(parent==object_by_id.end()||parent->second==ancestor)break;
            ancestor=parent->second;
            if(ancestor->hidden){ignored=true;break;}
        }
        if(ignored)continue;
        if(options.only_scene_root>=0){
            bool inside=false;
            const SceneObject* node=&object;
            for(std::size_t n=0;n<=scene.objects.size()&&node;++n){
                if(node->id==options.only_scene_root){inside=true;break;}
                const auto parent=object_by_id.find(node->parent_id);
                if(parent==object_by_id.end()||parent->second==node)break;
                node=parent->second;
            }
            if(!inside)continue;
        }
        for(const auto& mesh:object.meshes){
            if(mesh.vertices.empty())continue;
            // Transform each vertex once. Reuse the projected vertices across all
            // faces, and reject the whole mesh before polygon assembly.
            std::vector<RasterVertex3D> vertices;vertices.reserve(mesh.vertices.size());
            std::vector<math::Vec3> world_positions,world_normals;
            world_positions.reserve(mesh.vertices.size());world_normals.reserve(mesh.vertices.size());
            Aabb3d bounds{{std::numeric_limits<float>::max(),std::numeric_limits<float>::max(),std::numeric_limits<float>::max()},
                          {std::numeric_limits<float>::lowest(),std::numeric_limits<float>::lowest(),std::numeric_limits<float>::lowest()}};
            for(const auto& v:mesh.vertices){
                const auto p=object.world.apply({static_cast<float>(v.x)*object.scale.x,static_cast<float>(v.y)*object.scale.y,static_cast<float>(v.z)*object.scale.z});
                bounds.min.x=std::min(bounds.min.x,p.x);bounds.min.y=std::min(bounds.min.y,p.y);bounds.min.z=std::min(bounds.min.z,p.z);
                bounds.max.x=std::max(bounds.max.x,p.x);bounds.max.y=std::max(bounds.max.y,p.y);bounds.max.z=std::max(bounds.max.z,p.z);
                const auto cp=camera.world_to_camera(p);
                auto normal=vector_transform(object.world,{static_cast<float>(v.normal_x),static_cast<float>(v.normal_y),static_cast<float>(v.normal_z)});
                world_positions.push_back(p);world_normals.push_back(normal);
                const float shade=options.enable_lighting&&sun.light_flags!=0?native_vertex_light(sun,normal,p):1.0f;
                vertices.push_back({cp.x,cp.y*culling.vertical_scale(),cp.z,static_cast<float>(v.u),static_cast<float>(v.v),shade});
            }
            if(!culling.is_aabb_visible(bounds))continue;
            for(const auto& face:mesh.faces){
                if(face.indices.size()<(face.render_mode()==2?2u:3u))continue;
                if(face.indices.front()>=mesh.vertices.size())throw std::runtime_error("Cockpit mesh face references absent vertex");
                if(face.indices.size()>=3){
                    // 1002b370 accepts a polygon only when the sign bit of
                    // dot(vertex0-eye, transformed face normal) is set.
                    const auto p=world_positions[face.indices.front()];
                    const auto n=vector_transform(object.world,{static_cast<float>(face.normal_x),static_cast<float>(face.normal_y),static_cast<float>(face.normal_z)});
                    const auto eye=camera.eye_position();
                    const float facing=(p.y-eye.y)*n.y+(p.x-eye.x)*n.x+(p.z-eye.z)*n.z;
                    if(!std::signbit(facing))continue;
                }
                std::vector<RasterVertex3D> polygon;polygon.reserve(face.indices.size());
                float depth=0;
                for(const auto idx:face.indices){
                    if(idx>=vertices.size())throw std::runtime_error("Cockpit mesh face references absent vertex");
                    auto vertex=vertices[idx];
                    // Positional 1002b370 light uses polygon vertex 0 for the
                    // shared light vector, with each current vertex's normal.
                    if(options.enable_lighting&&sun.light_flags==0)
                        vertex.shade=native_vertex_light(sun,world_normals[idx],world_positions[face.indices.front()]);
                    polygon.push_back(vertex);depth+=vertex.cam_z;
                }
                // Native rejects an entirely far polygon; crossing far edges
                // are retained. Only the near plane generates intersections.
                if(std::all_of(polygon.begin(),polygon.end(),[&](const auto& v){return v.cam_z>camera.far_clip();}))continue;
                // Per-vertex normals can be absent in flat-shaded meshes.
                // The material dispatcher retains the original face light level.
                if(face.render_mode()==7)translucent.push_back({face.attr,std::move(polygon),depth/static_cast<float>(face.indices.size())});
                else fb.rasterize_polygon(face.attr,polygon,focal,materials,options.enable_lighting,near_z);
            }
        }
    }
    std::stable_sort(translucent.begin(),translucent.end(),[](const auto& a,const auto& b){return a.depth>b.depth;});
    for(const auto& p:translucent)fb.rasterize_polygon(p.attr,p.vertices,focal,materials,options.enable_lighting,near_z);
}
void render_world_npc_mechs(SoftwareFramebuffer& fb,const CockpitCamera& camera,const Simulation&,const SceneMaterialContext& materials,const SunLight& sun,const Scene* scene) {
    if(scene)render_world_scene_geometry(fb,camera,*scene,materials,sun,{},{});
}
void render_combat_projectiles_and_effects(SoftwareFramebuffer& fb,const CockpitCamera& camera,const Simulation& sim,const ClimateEnvironment&,float) noexcept {
    // Visibility adapters only. Lifetimes and movement remain owned by combat;
    // these small marks are a host visualization, not recovered native sprites.
    for(const auto& projectile:sim.combat_projectiles()){
        if(!projectile.active)continue;
        const auto screen=camera.world_to_screen(projectile.position,static_cast<float>(fb.width()),static_cast<float>(fb.height()));
        if(screen)fb.set_pixel(static_cast<int>(screen->x),static_cast<int>(screen->y),255,220,120);
    }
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
                         std::int32_t player_root)
        :fb_(fb),res_(res),palette_(palette),camera_(camera),sim_(sim),world_(world),materials_(materials),
         sun_(sun),planet_(planet),player_root_(player_root) {
        const auto index=static_cast<std::size_t>(std::clamp(resolution,0,2));
        font_=res.hud_fonts[index]?&*res.hud_fonts[index]:res.hud_fonts[0]?&*res.hud_fonts[0]:res.font?&*res.font:nullptr;
        camera_.set_viewport(fb.width(),fb.height());
    }
    void shape(std::int32_t id,std::int32_t x,std::int32_t y,const NativeHudRect& clip,std::int32_t recolor6) override {
        if(const auto* s=find(id))draw(*s,x,y,clip,recolor6);
    }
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
        out.visible=front&&out.x>=0&&out.x<w&&out.y>=0&&out.y<h;
        return out;
    }
    float focal_length() const override { return camera_.focal_length(static_cast<float>(fb_.width())); }
    std::int32_t viewport_width() const override { return fb_.width(); }
    float vertical_scale() const override { return camera_.vertical_scale(); }
    void fill(const NativeHudRect& pane,std::uint8_t color) override {
        for(int y=pane.y0;y<=pane.y1;++y)for(int x=pane.x0;x<=pane.x1;++x)put(x,y,color,pane);
    }
    bool view(const NativeHudView& v,const NativeHudRect& pane) override {
        if(!world_||!materials_||!sun_||!planet_)return false;
        const int w=pane.width(),h=pane.height();
        if(w<2||h<2)return false;
        CockpitRenderOptions options;
        if(v.kind==NativeHudView::Kind::Map){render_map(v,pane);return true;}
        if(v.kind==NativeHudView::Kind::Radar){
            // FUN_10001000 is orthographic; approximate it with a distant narrow
            // camera (normalized focal 16) whose ground footprint spans `range`.
            const float height=8.0f*v.range;
            SoftwareFramebuffer sub(w,h);
            CockpitCamera camera;
            camera.update({v.eye.x,v.eye.y+height,v.eye.z},v.yaw,0.0f,90.0f,0.0f);
            camera.set_viewport(w,h);
            camera.set_clip_planes(height*0.5f,height*2.0f);
            camera.set_projection_scale(16.0f*static_cast<float>(w)/(2.0f*std::floor(w*.5f)),camera_.vertical_scale());
            // FUN_10001180(0) skips the FUN_10027930 clear: only drawn polygons replace the frame.
            sub.clear(0,0,0);
            options.ignored_scene_root=player_root_;
            render_world_scene_geometry(sub,camera,*world_,*materials_,*sun_,*planet_,options);
            blit(sub,pane,true);
            return true;
        }
        if(v.kind==NativeHudView::Kind::Target){
            const auto index=static_cast<std::int32_t>(v.target&0xffu);
            for(std::size_t u=0;u<sim_.ai_manager().units().size();++u)
                if(sim_.npc_mover_id(u)==index&&(v.target&0xf00u)==0x200u)options.only_scene_root=sim_.ai_manager().units()[u].scene_root_id;
            if(options.only_scene_root<0)return false;
        } else {
            options.ignored_scene_root=player_root_;
        }
        SoftwareFramebuffer sub(w,h);
        CockpitCamera camera;
        camera.update(v.eye,v.yaw,0.0f,v.pitch,0.0f);
        camera.set_viewport(w,h);
        camera.set_projection_scale(v.focal,camera.vertical_scale());
        if(v.kind==NativeHudView::Kind::Target){
            const auto c=palette_.colors[0];
            sub.clear(c.r,c.g,c.b);
            options.enable_lighting=v.lit;
        } else {
            render_sky_and_horizon(sub,camera,*planet_,*materials_);
        }
        render_world_scene_geometry(sub,camera,*world_,*materials_,*sun_,*planet_,options);
        blit(sub,pane);
        return true;
    }
private:
    // FUN_100032b0 map: FUN_10001000's orthographic top-down camera at height `range`
    // (north up, range/width units per pixel) drawn through the map hooks:
    // FUN_10003d40 skips nodes, FUN_10003d90 recolors faces by node code and
    // FUN_10003f70 draws class 0 as a color-0 fill outlined in the face color and class
    // 0x4000 as the FUN_10004020 Gouraud height ramp (FUN_100040d0 shade | row).
    void render_map(const NativeHudView& v,const NativeHudRect& pane) {
        const int w=pane.width(),h=pane.height();
        const double scale=static_cast<double>(v.range)/w,vs=camera_.vertical_scale();
        const int cx=w>>1,cy=h>>1;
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
        SoftwareFramebuffer sub(w,h);
        sub.clear(0,0,0);
        std::vector<std::uint8_t> drawn(static_cast<std::size_t>(w)*static_cast<std::size_t>(h),0);
        const auto outline=[&](const std::vector<C3dVertex>& p,const RgbColor& c){
            for(std::size_t i=0;i<p.size();++i){
                const auto& a=p[i];const auto& b=p[(i+1)%p.size()];
                const int n=static_cast<int>(std::ceil(std::max(std::abs(b.x-a.x),std::abs(b.y-a.y))));
                if(n>4*(w+h))continue; // Native clips; far-off edges never reach the pane.
                for(int k=0;k<=n;++k){
                    const float t=n?static_cast<float>(k)/static_cast<float>(n):0.0f;
                    const int x=static_cast<int>(std::lround(a.x+(b.x-a.x)*t)),y=static_cast<int>(std::lround(a.y+(b.y-a.y)*t));
                    if(x<0||y<0||x>=w||y>=h)continue;
                    sub.set_pixel(x,y,c.r,c.g,c.b);
                    drawn[static_cast<std::size_t>(y)*static_cast<std::size_t>(w)+static_cast<std::size_t>(x)]=1;
                }
            }
        };
        const auto fan=[&](const std::vector<C3dVertex>& p){
            for(std::size_t k=1;k+1<p.size();++k)sub.rasterize_triangle(p[0],p[k],p[k+1],nullptr,false,false,false,false);
        };
        const math::Vec3 eye{v.eye.x,static_cast<float>(range),v.eye.z};
        for(const auto& object:world_->objects){
            if(object.hidden)continue;
            std::uint16_t code=static_cast<std::uint16_t>(object.flags&0xffffu);
            Mech owner{2,0};
            bool hidden=false;
            const SceneObject* node=&object;
            for(std::size_t n=0;n<=world_->objects.size()&&node;++n){
                if(const auto m=mechs.find(node->id);m!=mechs.end()){
                    code=native_mover_part_code(static_cast<std::uint16_t>(object.flags&0xffffu));
                    owner=m->second;break;
                }
                const auto parent=by_id.find(node->parent_id);
                if(parent==by_id.end()||parent->second==node)break;
                node=parent->second;
                if(node->hidden){hidden=true;break;}
            }
            if(hidden||native_map_culled(code,owner.flags))continue;
            for(const auto& mesh:object.meshes){
                std::vector<math::Vec3> world;world.reserve(mesh.vertices.size());
                for(const auto& vtx:mesh.vertices)
                    world.push_back(object.world.apply({static_cast<float>(vtx.x)*object.scale.x,
                        static_cast<float>(vtx.y)*object.scale.y,static_cast<float>(vtx.z)*object.scale.z}));
                for(const auto& face:mesh.faces){
                    if(face.indices.size()<3)continue;
                    bool valid=true;
                    for(const auto idx:face.indices)valid=valid&&idx<world.size();
                    if(!valid)continue;
                    // FUN_1002b370 back-face test against the camera point.
                    const auto n=vector_transform(object.world,{static_cast<float>(face.normal_x),static_cast<float>(face.normal_y),static_cast<float>(face.normal_z)});
                    const auto& p0=world[face.indices.front()];
                    if(!std::signbit((p0.x-eye.x)*n.x+(p0.y-eye.y)*n.y+(p0.z-eye.z)*n.z))continue;
                    const auto attr=native_map_face_attr(code,face.attr,owner.alliance);
                    const auto mode=attr>>12;
                    if(mode==3)continue; // FUN_1002a530 sprites: no static world face uses them.
                    std::vector<C3dVertex> poly;poly.reserve(face.indices.size());
                    bool any=false;
                    for(const auto idx:face.indices){
                        const auto& p=world[idx];
                        C3dVertex c{};
                        c.x=static_cast<float>(cx+(static_cast<double>(p.x)-eye.x)/scale);
                        c.y=static_cast<float>(cy-(static_cast<double>(p.z)-eye.z)/scale*vs);
                        c.z=static_cast<float>(range)-p.y;c.w=1.0f;
                        any=any||(c.x>=-1&&c.x<=w&&c.y>=-1&&c.y<=h);
                        if(mode==4){
                            const auto index=static_cast<std::uint8_t>(native_map_shade(range,c.z,ramp[0],ramp[1])|(attr&0xf0));
                            const auto rgb=materials_->palette_floats.lookup(index);
                            c.r=rgb.r;c.g=rgb.g;c.b=rgb.b;
                        }
                        poly.push_back(c);
                    }
                    float minx=poly[0].x,maxx=minx,miny=poly[0].y,maxy=miny;
                    for(const auto& c:poly){minx=std::min(minx,c.x);maxx=std::max(maxx,c.x);miny=std::min(miny,c.y);maxy=std::max(maxy,c.y);}
                    if(!any&&(maxx<0||minx>w||maxy<0||miny>h))continue;
                    if(mode==0||mode==2){
                        if(mode==0){
                            const auto fill=materials_->palette_floats.lookup(0);
                            for(auto& c:poly){c.r=fill.r;c.g=fill.g;c.b=fill.b;}
                            fan(poly);
                        }
                        outline(poly,materials_->palette_floats.lookup(static_cast<std::uint8_t>(attr&0xffu)));
                    } else if(mode==4){
                        fan(poly);
                    } else {
                        // FUN_10026b30 unchanged: express the orthographic screen point as a
                        // camera point the perspective dispatcher projects back onto it.
                        std::vector<RasterVertex3D> cam;cam.reserve(poly.size());
                        for(std::size_t i=0;i<poly.size();++i){
                            const auto& vtx=mesh.vertices[face.indices[i]];
                            const float z=std::max(poly[i].z,1.0f);
                            cam.push_back({(poly[i].x-static_cast<float>(w/2))*z,(static_cast<float>(h/2)-poly[i].y)*z,z,
                                           static_cast<float>(vtx.u),static_cast<float>(vtx.v),1.0f});
                        }
                        sub.rasterize_polygon(attr,cam,1.0f,*materials_,false,0.5f);
                    }
                }
            }
        }
        // FUN_10001180(0) does not clear: only drawn pixels replace the 0xef fill.
        for(int y=0;y<h;++y)for(int x=0;x<w;++x){
            const auto i=static_cast<std::size_t>(y)*static_cast<std::size_t>(w)+static_cast<std::size_t>(x);
            if(!drawn[i]&&!std::isfinite(sub.zbuffer()[i]))continue;
            const auto c=sub.get_pixel(x,y);
            if(pane.x0+x>=0&&pane.x0+x<fb_.width()&&pane.y0+y>=0&&pane.y0+y<fb_.height())fb_.set_pixel(pane.x0+x,pane.y0+y,c.r,c.g,c.b);
        }
    }
    void blit(const SoftwareFramebuffer& sub,const NativeHudRect& pane,bool drawn_only=false) {
        for(int y=0;y<sub.height();++y)for(int x=0;x<sub.width();++x){
            if(drawn_only&&!std::isfinite(sub.zbuffer()[static_cast<std::size_t>(y)*static_cast<std::size_t>(sub.width())+static_cast<std::size_t>(x)]))continue;
            const auto c=sub.get_pixel(x,y);
            if(pane.x0+x>=0&&pane.x0+x<fb_.width()&&pane.y0+y>=0&&pane.y0+y<fb_.height())fb_.set_pixel(pane.x0+x,pane.y0+y,c.r,c.g,c.b);
        }
    }
    const VfxShape* find(std::int32_t id) const {
        const auto it=res_.hud_shapes.find(id);
        if(it==res_.hud_shapes.end()||it->second.shapes.empty())return nullptr;
        return &it->second.shapes.front();
    }
    void put(int x,int y,std::uint8_t index,const NativeHudRect& clip) {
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
    const VfxFont* font_{};
};
} // namespace

void render_cockpit_hud_and_mfds(SoftwareFramebuffer& fb,const CockpitCamera& camera,const CockpitResources& resources,const Simulation& sim,const CockpitRenderOptions& options,const Palette* palette,const Scene* world,const SceneMaterialContext* materials,const SunLight* sun,const PlanetEnvironment* planet) {
    if(!options.enable_hud)return;
    Palette fallback;
    for(std::size_t i=0;i<fallback.colors.size();++i){
        const auto v=static_cast<std::uint8_t>(i);
        fallback.colors[i]={v,v,v};
    }
    const auto layout=native_hud_layout(resources.has_layout?&resources.layout:nullptr,fb.width(),fb.height(),options.hud_panels);
    NativeHudState local=sim.native_hud();
    auto& state=options.hud_state?*options.hud_state:local;
    if(!state.animations_loaded){ // PITF -> MW2PIT.BWD ANM2 (FUN_10002120) at mech load.
        for(const auto& record:resources.hud_animations)(void)native_hud_add_animation(state,record);
        state.animations_loaded=true;
    }
    FramebufferHudCanvas canvas(fb,resources,palette?*palette:fallback,camera,layout.resolution,sim,world,materials,sun,planet,options.ignored_scene_root);
    draw_native_hud(state,layout,sim.native_hud_input(),resources.paperdoll,canvas,options.hud_panels,options.hud_random);
}
void render_first_person_cockpit(SoftwareFramebuffer& fb,const CockpitCamera& camera,const CockpitResources& resources,const Simulation& sim,const Scene* world,const SceneMaterialContext& materials,const PlanetEnvironment& planet,const ClimateEnvironment& climate,const SunLight& sun,const Scene*,const CockpitRenderOptions& options) {
    CockpitCamera view=camera;view.set_viewport(fb.width(),fb.height());
    render_sky_and_horizon(fb,view,planet,materials,options.sky);
    if(world)render_world_scene_geometry(fb,view,*world,materials,sun,planet,options);
    render_combat_projectiles_and_effects(fb,view,sim,climate);
    if(options.enable_cockpit_frame)render_cockpit_canopy_frame(fb,resources,materials,options.view_mode);
    render_cockpit_hud_and_mfds(fb,view,resources,sim,options,&materials.palette,world,&materials,&sun,&planet);
}
} // namespace mech2
