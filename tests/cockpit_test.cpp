#include "mech2/cockpit.hpp"
#include "mech2/chassis.hpp"
#include "mech2/scene.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
void check(bool condition,const char* message){if(!condition)throw std::runtime_error(message);}
bool close(float a,float b,float epsilon=1e-3f){return std::abs(a-b)<=epsilon;}
void camera_tests(){
    mech2::CockpitCamera camera;
    camera.set_viewport(321,201);
    check(close(camera.focal_length(321),160),"native odd viewport uses integer half width");
    check(close(camera.near_clip(),81),"native near plane derives from horizontal focal length");
    auto odd=camera.camera_to_screen({0,0,100},321,201);
    check(odd&&close(odd->x,160)&&close(odd->y,100),"native odd viewport center truncates to integer");
    camera.set_projection_scale(99,1);
    check(close(camera.focal_length(321),2560),"native normalized focal upper clamp");
    camera.set_projection_scale(.1f,1);
    check(close(camera.focal_length(321),80),"native normalized focal lower clamp");
    camera.set_projection_scale(1,1);
    camera.set_viewport(320,200);
    const auto sample=camera.camera_to_screen({100,50,200},320,200);
    check(sample&&close(sample->x,240)&&close(sample->y,66.666664f),"native nonsquare pixel perspective scale");
    camera.update({100,200,300},0,0,0,50);
    auto p=camera.world_to_camera({110,270,400});
    check(close(p.x,10)&&close(p.y,20)&&close(p.z,100),"camera translation preserves native world units");
    camera.update({},90,0,0);
    p=camera.world_to_camera({100,0,0});
    check(close(p.x,0)&&close(p.z,100),"native yaw ninety looks toward world positive X");
    camera.update({},0,0,30);
    p=camera.world_to_camera({0,-50,86.60254f});
    check(close(p.y,0)&&close(p.z,100),"native positive pitch looks down");
    check(camera.horizon_screen_y(200)<100,"native positive pitch raises horizon");
    camera.update({},0,0,0);camera.set_clip_planes(1,1000);
    const auto center=camera.world_to_screen({0,0,100},320,200);
    check(center&&close(center->x,160)&&close(center->y,100),"eye axis projects to screen center");
    check(!camera.world_to_screen({0,0,.5f},320,200),"near point excluded");
    check(!camera.world_to_screen({0,0,1001},320,200),"far point excluded");
    check(!camera.world_to_screen({std::numeric_limits<float>::quiet_NaN(),0,100},320,200),"nonfinite projected point excluded");
    check(camera.is_sphere_visible({0,0,100},1),"forward sphere visible");
    check(!camera.is_sphere_visible({0,0,-100},1),"behind sphere rejected");
    check(!camera.is_sphere_visible({0,0,1100},10),"far sphere rejected");
    check(camera.is_sphere_visible({0,0,990},20),"sphere crossing far plane stays conservative");
    check(!camera.is_sphere_visible({1000,0,100},1),"horizontal sphere rejected");
    camera.set_aspect_ratio(4);
    check(!camera.is_sphere_visible({0,100,100},1),"native vertical scale rejects outside sphere");
    camera.set_aspect_ratio(1);
    check(!camera.is_sphere_visible({0,100,100},1),"native 4:3 physical aspect stays consistent across pixel resolutions");
    check(camera.is_sphere_visible({0,0,0},5),"sphere crossing near plane survives conservative cull");
}
void render_tests(){
    mech2::SceneMaterialContext material;
    material.palette.colors[1]={20,40,80};material.palette.colors[2]={60,40,20};material.palette.colors[5]={250,10,20};
    material.palette_floats=mech2::build_palette_float_table(material.palette);
    mech2::PlanetEnvironment planet;planet.sky_color_index=1;planet.ground_color_index=2;
    mech2::CockpitCamera camera;
    mech2::SoftwareFramebuffer fb(320,200);
    mech2::render_sky_and_horizon(fb,camera,planet,material);
    check(fb.get_pixel(0,0).b==80&&fb.get_pixel(0,199).r==60,"PLNT sky and ground palette colors");
    mech2::Scene scene;mech2::SceneObject object;object.id=7;object.parent_id=-1;
    mech2::Mesh mesh;mesh.vertices={{-30,-30,100},{30,-30,100},{0,30,100}};
    mech2::Face face;face.attr=5;face.normal_z=-1;face.indices={0,1,2};mesh.faces.push_back(face);object.meshes.push_back(mesh);scene.objects.push_back(object);
    mech2::CockpitRenderOptions options;options.enable_lighting=false;
    mech2::render_world_scene_geometry(fb,camera,scene,material,{},planet,options);
    check(std::isfinite(fb.zbuffer()[100*320+160]),"world triangle reaches framebuffer depth");
    mech2::render_sky_and_horizon(fb,camera,planet,material);
    check(!std::isfinite(fb.zbuffer()[100*320+160]),"next frame resets previous geometry depth");
    scene.objects[0].meshes[0].faces[0].normal_z=1;
    mech2::render_world_scene_geometry(fb,camera,scene,material,{},planet,options);
    check(!std::isfinite(fb.zbuffer()[100*320+160]),"native backface dot rejects inward wall before depth write");
    scene.objects[0].meshes[0].faces[0].normal_z=-1;
    scene.objects[0].hidden=true;
    mech2::render_world_scene_geometry(fb,camera,scene,material,{},planet,options);
    check(!std::isfinite(fb.zbuffer()[100*320+160]),"hidden geometry excluded");
    scene.objects[0].hidden=false;options.ignored_scene_root=7;
    mech2::render_world_scene_geometry(fb,camera,scene,material,{},planet,options);
    check(!std::isfinite(fb.zbuffer()[100*320+160]),"player root excluded from first person");
    scene.objects[0].hidden=false;options.ignored_scene_root=-1;options.only_scene_root=8;
    mech2::render_world_scene_geometry(fb,camera,scene,material,{},planet,options);
    check(!std::isfinite(fb.zbuffer()[100*320+160]),"only_scene_root excludes other subtrees");
    options.only_scene_root=7;
    mech2::render_world_scene_geometry(fb,camera,scene,material,{},planet,options);
    check(std::isfinite(fb.zbuffer()[100*320+160]),"only_scene_root keeps its own subtree");
    // FUN_10027460: first 4-byte strncmp match wins; missing missions keep the defaults.
    const auto par=mech2::parse_skygnd_par("mission=amy_ tile_sky=5.0 tile_ground=30000.0  anim_rate=0.000275\n"
        "mission=amy_ tile_sky=9.0 tile_ground=1.0 anim_rate=0.1\n","amy_scn1.bwd");
    check(close(par.tile_sky,5)&&close(par.tile_ground,30000)&&close(par.skirt_v,1)&&close(par.u1,5)&&
          std::abs(par.scroll-5*0.000275f)<1e-7f,"SKYGND.PAR tiles and per-frame scroll");
    const auto none=mech2::parse_skygnd_par("mission=amy_ tile_sky=5.0 tile_ground=30000.0 anim_rate=0.0\n","AMY_SCN1");
    check(close(none.tile_sky,12)&&close(none.tile_ground,50),"strncmp is case-sensitive; defaults 12/50");
    // MW2.DLL never addresses the XYC category: no canopy artwork is composited.
    mech2::CockpitResources resources;mech2::XycTable xyc;xyc.width=2;xyc.height=1;xyc.x=10;xyc.y=20;xyc.pixels={1,0};resources.topline_xyc=xyc;
    mech2::SoftwareFramebuffer large(640,400);large.clear(9,9,9);
    mech2::render_cockpit_canopy_frame(large,resources,material);
    check(large.get_pixel(20,40).r==9&&large.get_pixel(10,20).r==9,"XYC artwork is not drawn in missions");
}
// FUN_10029250 (0x8000 | DAT_10182710, which is 0) then FUN_100295f0 with OBJ +0x32 & 0x10f.
void node_word_tests(){
    check(mech2::native_node_word(0)==0x8000&&mech2::native_node_word(1)==0x8001&&mech2::native_node_word(2)==0x8002&&
          mech2::native_node_word(4)==0x8004,"shipped selectors 0/1/2/4 keep their key bits");
    check(mech2::native_node_word(0x0130)==0x8100&&mech2::native_node_word(-1)==static_cast<std::uint16_t>(0x810f),
          "only bits 0x10f reach the node word");
}
void asset_tests(const char* path){
    const auto project=mech2::Project::load(path);
    const auto resources=mech2::load_cockpit_resources(project,"TBR00STD.MEK");
    check(resources.has_layout&&resources.has_damage_diagram&&resources.font,"actual MEK resolves cockpit layout, chassis HUD, and font");
    check(resources.layout.viewports[0].width==0&&resources.layout.crosshair_x==0,"zero native CPIT viewport is preserved, not fabricated");
    const auto armor=resources.layout.instruments[0];
    check(armor.x==13&&armor.y==10&&armor.width==67&&armor.height==50,"CPIT armor instrument resource coordinates");
    check(resources.damage_diagram.anchors[0].x==128&&resources.damage_diagram.scale[0]==250,"chassis-specific HUD fields preserved");
    check(resources.paperdoll_shapes&&resources.paperdoll_shapes->name=="TIMBDMG.SHP", "HUD base shape resource ID resolves original chassis silhouette");
    check(resources.paperdoll_shapes->shapes[0].width==40&&resources.paperdoll_shapes->shapes[0].height==43,"native paperdoll source dimensions");
    check(resources.mfd_frames.size()==15,"fifteen alternative MON images decoded");
    for(const auto& image:resources.mfd_frames)check(image.x==209&&image.y==1&&image.width==111&&image.height==91,"MON images share native display coordinates");
    check(resources.ego_xyc&&resources.ego_xyc->x==32&&resources.ego_xyc->y==38,"EGO resource position");
    check(resources.hud_shapes.count(28)&&resources.hud_shapes.at(28).name=="COMPASS.SHP","SHP resource 28 is the 320x200 compass");
    check(resources.hud_fonts[0]&&resources.hud_fonts[0]->point_height==7&&resources.hud_fonts[2],"FONT 1..3 per resolution");
    check(resources.paperdoll.shape_id==250,"paperdoll SHP from HUD integer 0");
    const auto* model=static_cast<const mech2::Entry*>(nullptr);
    for(const auto& entry:project.entries())if(entry.category=="BWD"&&entry.filename=="TIMBRWLF.BWD")model=&entry;
    check(model,"actual Timbrwolf chassis exists");
    const auto scene=mech2::load_scene(project,*model);
    bool eye_found=false;
    for(const auto& object:scene.objects)if(object.id==scene.eye_object_id){
        mech2::CockpitCamera camera;camera.update(object.world.translation,0,0,0);
        check(close(camera.eye_position().y,object.world.translation.y),"actual EYE anchor stays in BWD world units");eye_found=true;
    }
    check(eye_found,"actual chassis EYE node resolved");
    for(const auto& object:scene.objects)check(object.node_word==mech2::native_node_word(object.selector),"loaded node words");
    const mech2::Entry* world=nullptr;
    for(const auto& entry:project.entries())if(entry.category=="BWD"&&entry.filename=="GREYARE1.BWD")world=&entry;
    check(world,"GREYARE1.BWD exists");
    bool average=false,minimum=false; // OBJ +0x32 is 2 or 4 there.
    for(const auto& object:mech2::load_world_scene(project,*world).objects){
        check(object.node_word==mech2::native_node_word(object.selector),"world node words");
        average|=object.node_word==0x8002;minimum|=object.node_word==0x8004;
    }
    check(average&&minimum,"GREYARE1.BWD carries the average and minimum key selectors");
    const auto materials=mech2::load_scene_materials(project);
    mech2::SoftwareFramebuffer fb(320,200);mech2::Simulation sim;mech2::CockpitCamera camera;
    mech2::render_first_person_cockpit(fb,camera,resources,sim,nullptr,materials,{},{},{});
    std::size_t nonzero=0;for(const auto c:fb.rgb())nonzero+=c!=0;
    check(nonzero>100,"decoded artwork and native font produce headless cockpit frame");
}
}
int main(int argc,char** argv){try{camera_tests();render_tests();node_word_tests();if(argc>1)asset_tests(argv[1]);std::cout<<"cockpit camera, culling, resource layout, and headless rendering passed\n";return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
