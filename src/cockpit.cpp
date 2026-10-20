#include "mech2/cockpit.hpp"
#include "mech2/chassis.hpp"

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

// XYC and CPIT coordinates describe the original 320x200 logical screen. Keep
// the composition in those coordinates so fonts, sprites and instrument boxes
// stay aligned when the host window changes size.
struct Overlay {
    std::vector<std::uint8_t> rgb=std::vector<std::uint8_t>(320u*200u*3u,0);
    std::vector<bool> mask=std::vector<bool>(320u*200u,false);
    void pixel(int x,int y,RgbColor c) {
        if(x<0||x>=320||y<0||y>=200)return;
        const auto i=static_cast<std::size_t>(y*320+x);
        rgb[i*3]=c.r;rgb[i*3+1]=c.g;rgb[i*3+2]=c.b;mask[i]=true;
    }
    void line(int x0,int y0,int x1,int y1,RgbColor c) {
        const int dx=std::abs(x1-x0),dy=-std::abs(y1-y0);
        const int sx=x0<x1?1:-1,sy=y0<y1?1:-1;
        int err=dx+dy;
        for(;;){pixel(x0,y0,c);if(x0==x1&&y0==y1)break;
            const int twice=2*err;if(twice>=dy){err+=dy;x0+=sx;}if(twice<=dx){err+=dx;y0+=sy;}}
    }
    void rect(int x,int y,int w,int h,RgbColor c) {
        for(int yy=std::max(0,y);yy<std::min(200,y+h);++yy)
            for(int xx=std::max(0,x);xx<std::min(320,x+w);++xx)pixel(xx,yy,c);
    }
    void text(const VfxFont* font,int x,int y,std::string_view s,RgbColor c,int max_width=320) {
        if(!font)return;
        int cursor=x;
        for(const unsigned char ch:s){
            if(ch>=font->glyphs.size())continue;
            const auto& g=font->glyphs[ch];
            if(cursor+static_cast<int>(g.width)>x+max_width)break;
            for(std::uint32_t yy=0;yy<g.height;++yy)for(std::uint32_t xx=0;xx<g.width;++xx){
                const auto i=static_cast<std::size_t>(yy)*g.width+xx;
                if(i<g.pixels.size()&&g.pixels[i]!=font->font_background)
                    pixel(cursor+static_cast<int>(xx),y+static_cast<int>(yy),c);
            }
            cursor+=static_cast<int>(g.width)+1;
        }
    }
    void composite(SoftwareFramebuffer& fb) const noexcept {
        for(int y=0;y<fb.height();++y)for(int x=0;x<fb.width();++x){
            const auto i=static_cast<std::size_t>((y*200/fb.height())*320+x*320/fb.width());
            if(mask[i])fb.set_pixel(x,y,rgb[i*3],rgb[i*3+1],rgb[i*3+2]);
        }
    }
};
void blit_xyc(SoftwareFramebuffer& fb,const XycTable& image,const Palette& palette) noexcept {
    if(image.width<=0||image.height<=0||image.pixels.empty())return;
    for(int y=0;y<fb.height();++y){
        const int sy=y*200/fb.height()-image.y;
        if(sy<0||sy>=image.height)continue;
        for(int x=0;x<fb.width();++x){
            const int sx=x*320/fb.width()-image.x;
            if(sx<0||sx>=image.width)continue;
            const auto i=static_cast<std::size_t>(sy)*image.width+sx;
            if(i>=image.pixels.size()||image.pixels[i]==0)continue;
            const auto c=palette.colors[image.pixels[i]];
            fb.set_pixel(x,y,c.r,c.g,c.b);
        }
    }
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
    return out;
}

void render_sky_and_horizon(SoftwareFramebuffer& fb,const CockpitCamera& camera,const PlanetEnvironment& planet,const SceneMaterialContext& materials) noexcept {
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
    if(mode!=CockpitViewMode::Cockpit)return;
    if(res.topline_xyc)blit_xyc(fb,*res.topline_xyc,materials.palette);
    if(res.botmline_xyc)blit_xyc(fb,*res.botmline_xyc,materials.palette);
    // EGO/MON runtime selection remains unrecovered; do not invent canopy struts.
}
void render_cockpit_hud_and_mfds(SoftwareFramebuffer& fb,const CockpitCamera&,const CockpitResources& resources,const Simulation& sim,const CockpitRenderOptions& options,const Palette* palette) {
    if(!options.enable_hud)return;
    const auto* font=resources.font?&*resources.font:nullptr;
    const auto hud=sim.build_hud_state(font,resources.has_layout?&resources.layout:nullptr,resources.has_damage_diagram?&resources.damage_diagram:nullptr);
    Overlay out;
    const RgbColor green{0,235,64},amber{245,195,25}; // modern readout colors; not an RGB parity claim
    const auto& layout=resources.layout;
    const int cx=layout.crosshair_x?layout.crosshair_x:160,cy=layout.crosshair_y?layout.crosshair_y:100;
    out.line(cx-8,cy,cx-3,cy,green);out.line(cx+3,cy,cx+8,cy,green);
    out.line(cx,cy-8,cx,cy-3,green);out.line(cx,cy+3,cx,cy+8,green);
    if(resources.has_layout){
        char buffer[96];
        const auto gauge=layout.instruments[13];
        std::snprintf(buffer,sizeof(buffer),"%3.0f KPH",static_cast<double>(hud.speed_kph));
        out.text(font,gauge.x,gauge.y,buffer,green,gauge.width);
        std::snprintf(buffer,sizeof(buffer),"HEAT %3.0f",static_cast<double>(hud.heat));
        out.text(font,gauge.x,gauge.y+9,buffer,amber,gauge.width);
        std::snprintf(buffer,sizeof(buffer),"JJ %3.0f",static_cast<double>(hud.jump_jet_fuel_pct));
        out.text(font,gauge.x,gauge.y+18,buffer,green,gauge.width);
        const auto banner=layout.instruments[14];
        out.text(font,banner.x,banner.y,hud.mission_status,green,banner.width);
        for(std::size_t i=0;i<std::min<std::size_t>(10,hud.weapons.size());++i){
            const auto r=layout.instruments[3+i];
            out.text(font,r.x,r.y,hud.weapons[i].name,hud.weapons[i].ready?green:amber,r.width);
        }
        // 1001b5c0 centers the selected chassis SHP inside CPIT instrument 0.
        // Rectangles are raw SHP pixels; do not interpret them as percentages.
        if(resources.has_damage_diagram&&resources.paperdoll_shapes&&!resources.paperdoll_shapes->shapes.empty()){
            constexpr std::array<std::size_t,15> zone_map{0,2,2,1,1,3,3,4,4,5,5,6,6,7,7};
            const auto r=layout.instruments[0];
            const auto& shape=resources.paperdoll_shapes->shapes.front();
            const int left=r.x+(r.width-shape.width)/2,top=r.y+(r.height-shape.height)/2;
            for(int y=0;y<shape.height;++y)for(int x=0;x<shape.width;++x){
                const auto p=static_cast<std::size_t>(y)*shape.width+x;
                if(p>=shape.opaque_mask.size()||!shape.opaque_mask[p])continue;
                std::uint8_t selector=6;
                for(std::size_t i=0;i<resources.damage_diagram.zones.size();++i){
                    const auto z=resources.damage_diagram.zones[i];
                    if(x>=z.x&&x<z.x+z.width&&y>=z.y&&y<z.y+z.height)
                        selector=native_paperdoll_palette(sim.damage_state().zones[zone_map[i]]);
                }
                const auto color=palette?palette->colors[selector]:RgbColor{selector,selector,selector};
                out.pixel(left+x,top+y,color);
            }
        }
        const auto radar=layout.instruments[1];
        if(radar.width>0&&radar.height>0&&options.radar_range>0){
            const float yaw=sim.state().heading_deg*pi/180;
            const int x=radar.x+radar.width/2,y=radar.y+radar.height/2;
            out.line(x-2,y,x+2,y,green);out.line(x,y-2,x,y+2,green);
            for(const auto& unit:sim.ai_manager().units()){
                if(!unit.is_alive())continue;
                const float dx=unit.position.x-sim.state().pos_x,dz=unit.position.z-sim.state().pos_z;
                if(dx*dx+dz*dz>options.radar_range*options.radar_range)continue;
                const float rx=std::cos(yaw)*dx-std::sin(yaw)*dz,rz=std::sin(yaw)*dx+std::cos(yaw)*dz;
                const int sx=x+static_cast<int>(rx/options.radar_range*radar.width*.5f),sy=y-static_cast<int>(rz/options.radar_range*radar.height*.5f);
                out.rect(sx-1,sy-1,3,3,amber);
            }
        }
    }
    out.composite(fb);
}
void render_first_person_cockpit(SoftwareFramebuffer& fb,const CockpitCamera& camera,const CockpitResources& resources,const Simulation& sim,const Scene* world,const SceneMaterialContext& materials,const PlanetEnvironment& planet,const ClimateEnvironment& climate,const SunLight& sun,const Scene*,const CockpitRenderOptions& options) {
    CockpitCamera view=camera;view.set_viewport(fb.width(),fb.height());
    render_sky_and_horizon(fb,view,planet,materials);
    if(world)render_world_scene_geometry(fb,view,*world,materials,sun,planet,options);
    render_combat_projectiles_and_effects(fb,view,sim,climate);
    if(options.enable_cockpit_frame)render_cockpit_canopy_frame(fb,resources,materials,options.view_mode);
    render_cockpit_hud_and_mfds(fb,view,resources,sim,options,&materials.palette);
}
} // namespace mech2
