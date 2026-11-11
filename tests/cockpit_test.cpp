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
// Modern displays (a port extension): square pixels on frames that are not 4:3.
void square_pixel_tests(){
    mech2::CockpitCamera native,square;
    square.set_modern_display(true);
    native.set_viewport(640,480);square.set_viewport(640,480);
    check(close(native.focal_length(640),square.focal_length(640))&&close(native.vertical_scale(),square.vertical_scale())&&
          close(square.vertical_scale(),1),"a 4:3 frame is the same with square pixels");
    square.set_viewport(1920,1080);
    check(close(square.focal_length(1920),720)&&close(square.vertical_scale(),1),
          "a 16:9 frame takes its focal length from its 4:3 part (1440 wide)");
    auto edge=square.camera_to_screen({4.0f/3.0f*1000.0f,0,1000},1920,1080);
    check(edge&&close(edge->x,960+960),"the 4:3 view's edge lands at the 4:3 part's edge");
    auto top=square.camera_to_screen({0,750,1000},1920,1080);
    check(top&&close(top->y,540-540),"the vertical view matches the native 4:3 one");
    check(square.is_sphere_visible({1250,0,1000},1)&&!native.is_sphere_visible({1250,0,1000},1),
          "the wider frame shows a point outside the 4:3 view");
    native.set_viewport(1920,1080);
    check(close(native.focal_length(1920),960)&&close(native.vertical_scale(),.75f),
          "without square pixels the 4:3 view stretches over the frame");
    square.set_viewport(1280,1024);
    check(close(square.focal_length(1280),640)&&close(square.vertical_scale(),1),"a 5:4 frame keeps its width's view");
}
// The native near plane is half the focal length in pixels; modern displays keep 640x480's,
// which leaves the cockpit window frames (160..320 in front of the eye) in view.
void modern_near_plane_tests(){
    mech2::CockpitCamera native,modern;
    modern.set_modern_display(true);
    native.set_viewport(640,480);modern.set_viewport(640,480);
    check(close(native.near_clip(),161)&&close(modern.near_clip(),161),"640x480 keeps the native near plane");
    native.set_viewport(1024,768);modern.set_viewport(1024,768);
    check(close(native.near_clip(),257)&&close(modern.near_clip(),161),"a modern 1024x768 frame keeps 640x480's near plane");
    native.set_viewport(3840,2160);modern.set_viewport(3840,2160);
    check(close(native.near_clip(),961)&&close(modern.near_clip(),161),"a modern 3840x2160 frame keeps 640x480's near plane");
    check(modern.camera_to_screen({0,0,200},3840,2160)&&!native.camera_to_screen({0,0,200},3840,2160),
          "a point 200 in front of the eye projects on a modern frame");
    modern.set_projection_scale(2,modern.vertical_scale());modern.set_viewport(3840,2160);
    check(close(modern.near_clip(),321),"the cockpit zoom still scales the modern near plane");
}
void camera_tests(){
    square_pixel_tests();
    modern_near_plane_tests();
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
    { // No 0x18c / 0x108 image: FUN_1002c500 leaves the zeroed averages, a black clear.
        const auto sky=fb.get_pixel(0,0),ground=fb.get_pixel(0,199);
        check(sky.r==0&&sky.g==0&&sky.b==0&&ground.r==0&&ground.g==0&&ground.b==0,"untextured sky and ground clear black");
    }
    mech2::Scene scene;mech2::SceneObject object;object.id=7;object.parent_id=-1;
    mech2::Mesh mesh;mesh.vertices={{-30,-30,100},{30,-30,100},{0,30,100}};
    mech2::Face face;face.attr=5;face.normal_z=-1;face.indices={0,1,2};mesh.faces.push_back(face);object.meshes.push_back(mesh);scene.objects.push_back(object);
    mech2::CockpitRenderOptions options;options.enable_lighting=false;
    mech2::render_world_scene_geometry(fb,camera,scene,material,{},planet,options);
    check(std::isfinite(fb.zbuffer()[100*320+160]),"world triangle reaches framebuffer depth");
    fb.clear(255,255,255);material.image_enhancement=true;
    material.palette.colors[8]={0,255,0};material.palette_floats=mech2::build_palette_float_table(material.palette);
    mech2::render_world_scene_geometry(fb,camera,scene,material,{},planet,options);
    check(fb.get_pixel(160,100).r==0 && fb.get_pixel(160,100).g==0,"image enhancement fills the face black");
    bool edge=false;for(int y=0;y<200;++y)for(int x=0;x<320;++x){const auto c=fb.get_pixel(x,y);edge=edge||(c.r==0&&c.g==252&&c.b==0);}
    check(edge,"image enhancement draws original category-colored edges");
    material.image_enhancement=false;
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
    // 0x100047c0's backdrop pass: no far-distance cull; the main pass excludes its root.
    camera.set_clip_planes(1,50);
    mech2::render_sky_and_horizon(fb,camera,planet,material);
    mech2::render_world_scene_geometry(fb,camera,scene,material,{},planet,options);
    check(!std::isfinite(fb.zbuffer()[100*320+160]),"beyond the far plane the normal pass culls");
    options.unlimited_far=true;
    mech2::render_world_scene_geometry(fb,camera,scene,material,{},planet,options);
    check(std::isfinite(fb.zbuffer()[100*320+160]),"the backdrop pass has no far limit");
    {
        // The down view's 90 degrees: the horizon is above the frame, so the ground fills it
        // (the float tangent is negative there), and below it looking straight up.
        mech2::CockpitCamera down;
        down.update({},0,0,90.0f,0);
        check(down.horizon_screen_y(200.0f)<0.0f,"looking straight down the horizon is above the frame");
        down.update({},0,0,-90.0f,0);
        check(down.horizon_screen_y(200.0f)>200.0f,"looking straight up it is below");
        down.update({},0,0,0.0f,0);
        check(down.horizon_screen_y(200.0f)==100.0f,"level, it is the middle row");
    }
    // The world's VIEW distance (camera +0x40) moves the far plane alone.
    options.unlimited_far=false;
    {
        mech2::CockpitCamera view=camera;
        const float near_before=view.near_clip();
        view.set_far_clip(1000);
        check(view.near_clip()==near_before&&view.far_clip()==1000,"set_far_clip leaves the near plane");
        mech2::render_sky_and_horizon(fb,view,planet,material);
        mech2::render_world_scene_geometry(fb,view,scene,material,{},planet,options);
        check(std::isfinite(fb.zbuffer()[100*320+160]),"inside the far distance the object is drawn");
        view.set_far_clip(50);
        mech2::render_sky_and_horizon(fb,view,planet,material);
        mech2::render_world_scene_geometry(fb,view,scene,material,{},planet,options);
        check(!std::isfinite(fb.zbuffer()[100*320+160]),"beyond the far distance it is culled");
        view.set_far_clip(-1);
        check(view.far_clip()==50,"a far distance that is not positive is ignored");
    }
    camera.set_clip_planes(1,1000);options.only_scene_root=-1;options.excluded_scene_root=7;
    mech2::render_sky_and_horizon(fb,camera,planet,material);
    mech2::render_world_scene_geometry(fb,camera,scene,material,{},planet,options);
    check(!std::isfinite(fb.zbuffer()[100*320+160]),"the main pass leaves the backdrop out");
    options.excluded_scene_root=-1;
    // LAB_1002a210: enhancement colours a mover part (+2 & 0x100) by its damage level.
    scene.objects[0].flags=0x100;scene.objects[0].damage_level=5;
    material.image_enhancement=true;material.palette.colors[3]={0,0,255};
    material.palette_floats=mech2::build_palette_float_table(material.palette);
    fb.clear(255,255,255);
    mech2::render_world_scene_geometry(fb,camera,scene,material,{},planet,options);
    bool damaged=false;for(int y=0;y<200;++y)for(int x=0;x<320;++x){const auto c=fb.get_pixel(x,y);damaged=damaged||(c.r==0&&c.g==0&&c.b>240);}
    check(damaged,"a damaged part's edges take colour 3");
    material.image_enhancement=false;scene.objects[0].flags=0;scene.objects[0].damage_level=0;
    { // FUN_1002b370: a mover part is shaded by its damage level (1 - level / 15).
        mech2::Scene lit;mech2::SceneObject part;part.id=1;part.parent_id=-1;part.flags=0;
        mech2::Mesh m;m.vertices={{-30,-30,100},{30,-30,100},{0,30,100}};
        for(auto& v:m.vertices){v.normal_x=0;v.normal_y=0;v.normal_z=-1;v.r=v.g=v.b=240;}
        // Mode 4, the cockpit frames' own: each vertex's colour times its light (FUN_10027070).
        mech2::Face f;f.attr=0x4040;f.normal_z=-1;f.indices={0,1,2};m.faces.push_back(f);part.meshes.push_back(m);
        lit.objects.push_back(part);
        mech2::GpsUnitPlacement unit;unit.root_object_id=1;lit.gps_units.push_back(unit);
        // The light at about 0.3 of the normal: 5 * 0.3 still clamps to 1 when undamaged.
        mech2::SunLight toward;toward.dir_x=0.954f;toward.dir_y=0;toward.dir_z=-0.3f;toward.raw_ambient=0;toward.light_flags=1;
        mech2::CockpitRenderOptions lighting;lighting.enable_lighting=true;
        mech2::CockpitCamera eye;eye.set_clip_planes(1,1000);
        const auto red=[&](unsigned level,bool brightens){
            lit.objects[0].damage_level=static_cast<std::uint8_t>(level);
            auto world=planet;world.damage_brightens=brightens;
            fb.clear(0,0,0);
            mech2::render_world_scene_geometry(fb,eye,lit,material,toward,world,lighting);
            return static_cast<int>(fb.get_pixel(160,100).r);
        };
        const int whole=red(0,false),half=red(12,false),gone=red(15,false);
        check(whole>200,"an undamaged mover part is fully lit");
        check(half>whole/8&&half<whole/2,"damage level 12 leaves a fifth of the light");
        check(gone==0,"damage level 15 is black");
        check(red(12,true)==whole,"PLNT +0x34 brightens instead, which the clamp to 1 hides");
        lit.gps_units.clear(); // Not a mover part: the node code has no 0x100.
        check(red(15,false)==whole,"a world object ignores the level bits");
    }
    { // 0x1000498d: the cockpit pass. A class-0xa0 part inside the camera's near plane is cut
      // away by the world pass, and drawn whole, last, by the cockpit view's own pass.
        mech2::Scene cabin;
        mech2::SceneObject wall;wall.id=1;wall.parent_id=-1;
        mech2::Mesh far_mesh;far_mesh.vertices={{-300,-300,400},{300,-300,400},{0,300,400}};
        for(auto& v:far_mesh.vertices){v.r=16;v.g=40;v.b=80;}
        mech2::Face wall_face;wall_face.attr=0x4040;wall_face.normal_z=-1;wall_face.indices={0,1,2};
        far_mesh.faces.push_back(wall_face);wall.meshes.push_back(far_mesh);cabin.objects.push_back(wall);
        mech2::SceneObject strut;strut.id=2;strut.parent_id=-1;strut.flags=0xa0;
        mech2::Mesh near_mesh;near_mesh.vertices={{-10,-10,40},{10,-10,40},{0,10,40}};
        for(auto& v:near_mesh.vertices){v.r=248;v.g=8;v.b=16;}
        mech2::Face strut_face;strut_face.attr=0x4040;strut_face.normal_z=-1;strut_face.indices={0,1,2};
        near_mesh.faces.push_back(strut_face);strut.meshes.push_back(near_mesh);cabin.objects.push_back(strut);
        mech2::CockpitRenderOptions pass;pass.enable_lighting=false;pass.enable_cockpit_frame=false;pass.enable_hud=false;
        mech2::CockpitCamera eye; // The camera's own near plane: 161 at 640x480, 81 here.
        mech2::SoftwareFramebuffer frame(320,200);
        mech2::CockpitResources none;
        mech2::Simulation sim;
        const auto centre=[&](bool cockpit_view){
            pass.hide_detail_objects=cockpit_view;
            mech2::render_first_person_cockpit(frame,eye,none,sim,&cabin,material,planet,{},{},nullptr,pass);
            return frame.get_pixel(160,100);
        };
        const auto outside=centre(false),inside=centre(true);
        check(outside.r<40&&outside.b>60,"outside the cockpit view the near plane cuts the part away");
        check(inside.r>200&&inside.b<40,"the cockpit pass draws it with the near plane at 8, over the world");
    }
    // FUN_10027460: first 4-byte strncmp match wins; missing missions keep the defaults.
    const auto par=mech2::parse_skygnd_par("mission=amy_ tile_sky=5.0 tile_ground=30000.0  anim_rate=0.000275\n"
        "mission=amy_ tile_sky=9.0 tile_ground=1.0 anim_rate=0.1\n","amy_scn1.bwd");
    check(close(par.tile_sky,5)&&close(par.tile_ground,30000)&&close(par.skirt_v,1)&&close(par.u1,5)&&
          std::abs(par.scroll-5*0.000275f)<1e-7f,"SKYGND.PAR tiles and per-frame scroll");
    // strncmp is case-sensitive. Without a match the last line's tiles stay, and the sky
    // UVs and scroll stay zero (the flat sky of an upper-case "AMY_SCN1" launch).
    const auto none=mech2::parse_skygnd_par("mission=amy_ tile_sky=5.0 tile_ground=30000.0 anim_rate=0.0\n"
        "mission=dobe tile_sky=2.0 tile_ground=40000.0  anim_rate=0.0004\r\n\r\n","AMY_SCN1");
    check(close(none.tile_sky,2)&&close(none.tile_ground,40000)&&close(none.skirt_v,2.4f)&&
          close(none.u0,0)&&close(none.u1,0)&&close(none.scroll,0),"unmatched SKYGND.PAR mission");
    const auto missing=mech2::parse_skygnd_par("","amy_scn1");
    check(close(missing.tile_sky,12)&&close(missing.tile_ground,50)&&close(missing.u1,12),"missing SKYGND.PAR defaults");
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
void native_render_runtime_tests(){
    check(mech2::native_gt_descriptor_enabled(0,false,false),"ordinary GT descriptors ignore explosion chunks");
    check(mech2::native_gt_descriptor_enabled(0x8000,true,true),"chunk GT descriptor needs setting and free physical slot");
    check(!mech2::native_gt_descriptor_enabled(0x8000,false,true)&&
        !mech2::native_gt_descriptor_enabled(0x8000,true,false),"disabled chunks or full registry skip chunk descriptors");
    { // FUN_10026490, independently of concatenated WTBO levels.
        mech2::Scene world;mech2::SceneObject root;root.id=10;root.raw_id=1;root.parent_id=-1;
        root.meshes.push_back({});world.objects.push_back(root);
        mech2::SceneMoverRepresentations mover;mover.root=10;
        for(std::size_t r=0;r<5;++r){auto part=root;part.mesh_id=static_cast<std::uint16_t>(20+r);mover.parts[r].push_back(part);}
        world.mover_representations.push_back(mover);
        const auto select=[&](float distance,float scale,bool internal,bool destroyed,int player) {
            world.mover_representations[0].destroyed=destroyed;
            mech2::apply_mover_representations(world,{0,0,-distance},scale,player,internal);
            return world.mover_representations[0].current;
        };
        check(select(3599,1,false,false,-1)==0,"mover near representation below 3600");
        check(select(3600,1,false,false,-1)==1 && world.objects[0].mesh_id==21,"mover threshold selects representation 1");
        check(select(8500,1,false,false,-1)==2 && select(22500,1,false,false,-1)==3,"remaining strict representation thresholds");
        check(select(7000,2,false,false,-1)==0,"camera detail scales mover representation thresholds");
        check(select(25000,1,true,false,10)==4,"player cockpit selects representation 4");
        check(select(25000,1,false,true,-1)==1,"destroyed NPC selects representation 1");
        check(select(25000,1,false,true,10)==0,"destroyed external player selects representation 0");
        const auto clock=world.render_relink_clock;
        (void)select(25000,1,false,true,10);
        check(world.render_relink_clock==clock,"unchanged representation preserves render-list order");
        mech2::Scene replacement;replacement.objects=mover.parts[1];
        mech2::apply_wreck_subtree(world,10,replacement);
        check(world.mover_representations[0].current==-1,"destruction or respawn invalidates the camera selection cache");
        (void)select(25000,1,false,true,10);
        check(world.objects[0].mesh_id==20,"external player death reapplies variant 0 after a variant-1 wreck swap");
        // FUN_100260a0 hides location-zero parts before the type-0x50 skip.
        world.mover_representations[0].current=-1;
        world.mover_representations[0].unlocated_parts={1};
        world.objects[0].flags=0x50;
        (void)select(25000,1,false,true,10);
        check(world.objects[0].meshes.empty(),"unlocated wreck parts hide even when the previous node subtype was 0x50");
    }
    check(mech2::native_texture_face_attr(0x100,0x5a15,0x300)==0xf015,"object texture off selects average binding color");
    check(mech2::native_texture_face_attr(0x50,0x6f15,0x100)==0xf015,"object texture mask also covers debris subtype50");
    check(mech2::native_texture_face_attr(0x800,0x9a15,0x300)==0x9015,"object texture off leaves terrain textured, without its light nibble");
    // LAB_1002a0c0 on untextured faces: MAROSCN1's hangar (attr 0x0004) draws palette 0, its
    // 0x0030 faces palette 3, and a mode-1 0xf20 face palette 0xf0 | 0xf.
    check(mech2::native_texture_face_attr(0,0x0004,0)==0x0000,"mode 0 colour 4 at light 0 is palette 0");
    check(mech2::native_texture_face_attr(0,0x0030,0)==0x0003,"mode 0 colour 0x30 is palette 3");
    check(mech2::native_texture_face_attr(0,0x0b70,0)==0x00b7,"mode 0 row from the light nibble");
    check(mech2::native_texture_face_attr(0,0x1f20,0)==0x10f0,"mode 1 keeps the light nibble as the colour");
    check(mech2::native_texture_face_attr(0,0x4a35,0)==0x40a0,"mode 4 likewise");
    check(mech2::native_texture_face_attr(0,0x2c35,0)==0x20c3,"mode 2 shifts the light and colour nibbles");
    check(mech2::native_texture_face_attr(0,0x7f15,0)==0x7015,"mode 7 drops its light nibble");
    check(mech2::native_texture_face_attr(0,0xf215,0)==0xf000,"raw mode 15 keeps only the mode");
    check(mech2::native_texture_face_attr(0x800,0x9a15,0x800)==0xf015,"terrain texture off uses same binding average");
    check(mech2::native_texture_face_attr(0x400,0x3120,0x400)==0xf012,"sprite fallback extracts packed binding");

    mech2::SceneObject object;
    mech2::Mesh near;near.flags=0x1000;near.name="LOD_100";
    mech2::Mesh far=near;far.name="LOD_500";
    object.meshes={far,near};
    // FUN_10029b30: the last level whose threshold * scale is at most the depth, else the head.
    check(mech2::native_mesh_level(object,99,1).begin==1,"LOD levels sorted by numeric suffix");
    check(mech2::native_mesh_level(object,300,1).begin==1,"a level holds up to the next threshold");
    check(mech2::native_mesh_level(object,500,1).begin==0,"LOD equality advances to next level");
    check(mech2::native_mesh_level(object,10000,1).begin==0,"past final LOD retains final level");
    check(mech2::native_mesh_level(object,300,.5f).begin==0,"display detail scales LOD thresholds");
    near.name="LOD_0";object.meshes={near,far};
    check(mech2::native_mesh_level(object,10000,1).begin==0,"zero head threshold bypasses LOD traversal");
    near.flags=0;far.flags=0;object.meshes={near,far};
    check(mech2::native_mesh_level(object,100,1).end==2,"ordinary concatenated WTBOs merge into head geometry");
    mech2::Scene scene;
    object.id=1;scene.objects.push_back(object);object.id=2;scene.objects.push_back(object);
    check(mech2::native_scene_draw_list(scene).front()->id==2,"native creation list is newest first");
    mech2::native_scene_relink(scene,scene.objects.front());
    check(mech2::native_scene_draw_list(scene).front()->id==1,"runtime activation moves node to list head");

    mech2::SceneMaterialContext material;
    material.palette.colors[5]={255,0,0};material.palette.colors[6]={0,255,0};
    material.palette_floats=mech2::build_palette_float_table(material.palette);
    mech2::Mesh tri;tri.vertices={{-30,-30,100},{30,-30,100},{0,30,100}};
    // Mode-0 colours 0x50 / 0x60 draw palette 5 / 6 through LAB_1002a0c0.
    mech2::Face face;face.attr=0x50;face.normal_z=-1;face.indices={0,1,2};tri.faces={face};
    mech2::SceneObject first;first.id=1;first.parent_id=-1;first.meshes={tri};
    auto second=first;second.id=2;second.world.translation.z=100;second.meshes[0].faces[0].attr=0x60;
    // The +2^28 key deliberately submits the physically near polygon first.
    first.node_word=0x8001;scene.objects={first,second};
    mech2::SoftwareFramebuffer fb(320,200);mech2::CockpitCamera camera;
    mech2::CockpitRenderOptions options;options.enable_lighting=false;
    mech2::render_world_scene_geometry(fb,camera,scene,material,{},{},options);
    check(fb.get_pixel(160,100).g>240&&fb.get_pixel(160,100).r==0,"main view obeys biased painter queue instead of depth occlusion");
    check(fb.depth_test_enabled(),"native scene renderer restores caller depth state");
    // True distance cull removes diagonal objects whose Z alone is inside far.
    camera.set_clip_planes(1,200);second.world.translation={160,0,70};
    second.meshes[0].vertices={{-5,-5,100},{5,-5,100},{0,5,100}};scene.objects={second};
    fb.clear(0,0,0);mech2::render_world_scene_geometry(fb,camera,scene,material,{},{},options);
    check(fb.get_pixel(310,100).g==0,"sphere culler uses camera-distance far bound");

    mech2::Scene source;first.id=20;first.world.translation={1000,0,0};
    second=first;second.id=21;second.parent_id=20;second.world.translation={1005,0,0};
    source.effect_templates={first,second};
    mech2::CombatProjectile projectile;projectile.model_object_id=20;projectile.position={10,20,300};
    mech2::NativeEffectPool pool;mech2::NativeEffect effect;effect.model_object_id=20;
    effect.pose.translation={40,50,600};pool.active.push_back(effect);
    const auto combat=mech2::native_combat_scene(source,std::span(&projectile,1),pool);
    check(combat.objects.size()==4,"BTHG and XPLO instantiate original root and child geometry");
    check(close(combat.objects[0].world.translation.x,10)&&close(combat.objects[1].world.translation.x,15)&&
        close(combat.objects[2].world.translation.x,40)&&close(combat.objects[3].world.translation.x,45),
        "pool poses replace template root while preserving child offsets");
    check(combat.objects[0].id!=combat.objects[2].id&&combat.objects[1].parent_id==combat.objects[0].id&&
        combat.objects[3].parent_id==combat.objects[2].id,"instances have isolated child parent IDs");
    projectile.active=false;pool.active.clear();
    check(mech2::native_combat_scene(source,std::span(&projectile,1),pool).objects.empty(),"expired pool models disappear");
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
    // The mission's player record can pair a MEK with another body (the disc's USERSTAR.BWD:
    // TBR00STD on NOVA.BWD); the paperdoll follows the model (FUN_1003bb70, player-only HUDF).
    const auto nova=mech2::load_cockpit_resources(project,"NOVA.BWD");
    check(nova.has_damage_diagram&&nova.paperdoll_shapes&&nova.paperdoll_shapes->name!="TIMBDMG.SHP",
          "a model BWD selects its own HDI paperdoll");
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
int main(int argc,char** argv){try{camera_tests();render_tests();node_word_tests();native_render_runtime_tests();if(argc>1)asset_tests(argv[1]);std::cout<<"cockpit camera, culling, resource layout, and headless rendering passed\n";return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
