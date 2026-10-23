#include "mech2/native_camera.hpp"
#include "mech2/native_menu.hpp"
#include "mech2/native_sound.hpp"
#include "mech2/sim.hpp"
#include "mech2/physics_effects.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <algorithm>
using namespace mech2;
namespace {
void check(bool yes,const char* text){if(!yes)throw std::runtime_error(text);}
void frame(NativeOverlayState& menu){native_overlay_frame(menu,false,nullptr,640,480,0);}
void key(NativeOverlayState& menu,int code){check(native_menu_key(menu,code),"menu key captured");frame(menu);}
struct MenuCanvas final:NativeHudCanvas {
    std::vector<std::string> texts;
    void shape(int,int,int,const NativeHudRect&,int) override{}
    void text(int,int,std::string_view text,std::uint8_t,const NativeHudRect&) override{texts.emplace_back(text);}
    void line(int,int,int,int,std::uint8_t,const NativeHudRect&) override{}
    int font_height()const override{return 8;}
    int char_width(char)const override{return 6;}
    std::optional<std::array<int,2>> shape_size(int)const override{return std::nullopt;}
    int shape_origin_y(int)const override{return 0;}
    NativeHudProjection project(const math::Vec3&)const override{return {};}
    float focal_length()const override{return 1;}
    int viewport_width()const override{return 640;}
    void fill(const NativeHudRect&,std::uint8_t)override{}
};
void camera(){
    NativeCameraState state;native_camera_reset(state,0,0,true,false);
    NativeCameraInput in;in.radius=500;in.clearance=550;
    in.pose=[](int slot)->std::optional<NativeCameraPose>{if(slot!=0)return std::nullopt;return NativeCameraPose{{100,1000,200},5,30,0};};
    in.ground=[](const auto&){return 0.f;};
    native_camera_frame(state,in);
    check(state.cockpit && state.camera.position.y==1000 && state.camera.yaw==30,"cockpit follows eye pose");
    NativeCameraCommandContext context;context.mech_count=1;
    native_camera_command(state,CommandId::CockpitView,context);
    in.now=20;in.elapsed=20;native_camera_frame(state,in);
    check(state.mode==1 && !state.cockpit && state.camera.position.y>=200,"external view floor");
    native_camera_request(state,0,true);check(state.mode==1,"destruction overrides requested camera");
    state.death_mode=-1;
    native_camera_request(state,0,false);in.destroyed=false;native_camera_frame(state,in);
    context.ordnance_available=true;
    native_camera_command(state,CommandId::OrdinanceView,context);
    in.ordnance=NativeCameraRecord{{7,8,9},45,0,0,1};native_camera_frame(state,in);
    check(state.mode==3 && state.camera.position.x==7 && state.camera.yaw==45,"ordnance camera copies projectile record");
    in.ordnance.reset();native_camera_frame(state,in);
    check(state.mode==0,"expired projectile restores previous camera mode");
    NativeCameraFilter filter;native_camera_filter_init(filter,10,0,1,0);
    check(std::abs(native_camera_filter_step(filter,181)-10)<.001f,"camera filter duration");
}
void script(){
    NativeCameraState state;native_camera_reset(state,0,0,true,false);
    NativeCameraPose eye{{100,1000,200},5,30,2};
    NativeCameraInput in;in.pose=[&](int)->std::optional<NativeCameraPose>{return eye;};
    native_camera_frame(state,in);
    const auto impulse=native_physics_camera_impulse({0,1,0});
    check(native_camera_impulse(state,impulse,eye,0),"player impulse starts recovered sequence");
    check(!native_camera_impulse(state,impulse,eye,0),"active impulse suppresses replacement");
    in.now=18;in.elapsed=18;native_camera_frame(state,in);
    check(std::abs(state.camera.position.y-987.5f)<.001f && std::abs(state.camera.pitch-20)<.001f,
        "script adds linearly filtered translation and pitch to cockpit eye");
    eye.position.x+=50;eye.yaw+=10;
    in.now=36;in.elapsed=18;native_camera_frame(state,in);
    check(state.script.index==1 && state.script.elapsed==0 && state.camera.position.x==150,
        "segment boundary advances before filter sampling while following moving subject");
    in.now=126;in.elapsed=90;native_camera_frame(state,in);
    check(state.script.index==2,"counter impulse advances to final settling key");
    in.now=162;in.elapsed=36;native_camera_frame(state,in);
    check(state.script.active && state.script.index==3,"last segment completes with native one-frame active latch");
    in.now=163;in.elapsed=1;native_camera_frame(state,in);
    check(!state.script.active && state.camera.position.y==1000,"completed script restores plain cockpit pose");
    check(native_camera_impulse(state,impulse,eye,163),"later hit can start another impulse");
    native_camera_request(state,1,false);in.radius=100;in.now=164;native_camera_frame(state,in);
    native_camera_request(state,0,false);in.now=165;native_camera_frame(state,in);
    check(!state.script.active && state.script.count==0,"cockpit re-entry clears keyframes");
    std::array<NativeCameraKeyframe,11> keys{};
    for(auto& k:keys) k.duration_ticks=10;
    check(native_camera_script_start(state,keys,eye,165) && state.script.count==10,"native ten-key capacity");
    in.now=265;in.elapsed=100;native_camera_frame(state,in);
    check(state.script.index==1 && state.script.elapsed==0,"large frame advances only one segment and discards excess ticks");
}
void menu(){
    Simulation sim;sim.dispatch_command(CommandId::MainMenu);frame(sim.native_overlays());
    check(sim.native_paused() && !sim.native_overlays().input_enabled,"single-player menu pauses and captures controls");
    auto& overlay=sim.native_overlays();
    check(!native_menu_key(overlay,'x'),"menu leaves unhandled keys");
    check(native_menu_key(overlay,'2'),"numbered graphics menu key consumed");frame(overlay);frame(overlay);
    check(overlay.stack.back()==2,"graphics submenu entered");
    check(native_menu_key(overlay,0x1b),"escape captured");frame(overlay);frame(overlay);
    check(overlay.stack.back()==0,"escape returns to parent page");
    native_overlay_close(overlay,4);frame(overlay);
    check(!sim.native_paused() && overlay.input_enabled,"closing menu resumes controls");
    sim.set_network(true,1,native_game_config({},1),0,1);
    sim.dispatch_command(CommandId::MainMenu);frame(overlay);
    check(!sim.native_paused(),"network menu keeps simulation running");
}
void descriptors(){
    check(native_menu_pages().size()==29,"all recovered menu pages present");
    for(int id:{4,5,1,7,8,3}){
        NativeOverlayState state;check(native_overlay_open(state,id),"registered overlay requested");frame(state);
        check(native_overlay_status(state,id)==1 && state.open_count==1,"every recovered descriptor opens");
        const bool capture=id==4 || id==3;
        check(state.input_enabled!=capture,"descriptor input flag applied");
        check(native_menu_key(state,9)==capture,"only capturing descriptors intercept Tab");
        MenuCanvas canvas;native_overlay_frame(state,false,&canvas,640,480,0);
        const auto* descriptor=native_overlay_descriptor(id);
        check(std::find(canvas.texts.begin(),canvas.texts.end(),native_menu_pages()[static_cast<std::size_t>(descriptor->root)].title)!=canvas.texts.end(),
            "every descriptor draws its recovered page title");
        canvas.texts.clear();native_overlay_frame(state,true,&canvas,640,480,0);
        check(canvas.texts.empty()==((descriptor->flags&2)!=0),"shrunk-view gate uses descriptor flag 2");
        native_overlay_close(state,id);frame(state);
        check(state.open_count==0 && state.input_enabled,"overlay close balances open count and input capture");
    }
    NativeOverlayState systems;native_overlay_open(systems,5);frame(systems);frame(systems);
    key(systems,'1');
    check(systems.engine[static_cast<std::size_t>(NativeMenuSetting::LightAmplification)]==1,"systems choice commits immediately");
    key(systems,'1');
    check(systems.engine[static_cast<std::size_t>(NativeMenuSetting::LightAmplification)]==0,"systems choice reads fresh engine state");
    key(systems,'3');check(systems.engine[static_cast<std::size_t>(NativeMenuSetting::Hud)]==1,"systems HUD toggle uses numbered key");
    key(systems,0x1b);frame(systems);check(systems.open_count==0,"systems exit closes overlay");
    NativeOverlayState command;native_overlay_open(command,1);frame(command);frame(command);
    key(command,'1');frame(command);key(command,'2');
    check(command.commands.size()==1 && command.commands[0].formation && command.commands[0].value==1,
        "formation page emits evidenced formation index");
    frame(command);check(native_overlay_status(command,1)==0,"formation callback closes command computer");
    NativeOverlayState point;native_overlay_open(point,8);frame(point);frame(point);key(point,'1');
    check(point.commands.size()==1 && !point.commands[0].formation && point.commands[0].value==2 && point.commands[0].point==2,
        "command point 3 emits attack order for formation slot 2");
    NativeOverlayState credits;native_overlay_open(credits,3);frame(credits);frame(credits);key(credits,'1');frame(credits);
    check(native_menu_pages()[static_cast<std::size_t>(credits.stack.back())].title=="About Dorcs","programmer submenu navigation");
    check(!native_menu_pages()[static_cast<std::size_t>(credits.stack.back())].items[0].body.empty(),"programmer text block recovered");
    key(credits,0x1b);check(credits.stack.size()==1,"programmer page returns to index");
}
}
// FUN_1003bab0 / FUN_1003ba10: the Sky, Ground and Filter values round-trip through the file.
void sound_config(){
    NativeOverlayState s;native_overlay_open(s,4);frame(s);frame(s);
    s.engine[static_cast<std::size_t>(NativeMenuSetting::Effects)]=0x8000;
    s.engine[static_cast<std::size_t>(NativeMenuSetting::Music)]=0;
    key(s,'3');frame(s);frame(s);
    check(s.stack.back()==3,"audio page entered");
    key(s,'2'); // The numbered key moves the effects slider one step (FUN_10061df0).
    check(!s.live_changes.empty() && s.live_changes.back().first==NativeMenuSetting::Effects &&
          s.live_changes.back().second>0x8000,"a moved slider reports its live value (FUN_10030750)");
    check(s.written==0,"live moves are not setters");
    // FUN_10061df0 runs the selected slider's live setter every draw, changed or not.
    s.live_calls.clear();s.live_changes.clear();
    frame(s);frame(s);
    check(s.live_changes.empty() && s.live_calls.size()>=2 && s.live_calls.back()==NativeMenuSetting::Effects,
          "an unmoved selected slider still calls FUN_10030750 each draw");
    // DAT_10183a28: one latch. The menu's pause and an effects call pause the music once; the
    // music slider resumes it, and a later effects call pauses it again.
    NativeMusicPause music;
    check(music.pause() && !music.pause(),"FUN_10030af0 pauses once while latched");
    check(music.resume() && !music.resume(),"FUN_10030b40 resumes once and clears the latch");
    check(music.pause(),"an effects call after the music slider pauses again");
    key(s,'0');frame(s); // '0' is Enter on the Accept row.
    const auto bit=[](NativeMenuSetting x){return 1u<<static_cast<std::uint32_t>(x);};
    check((s.written&bit(NativeMenuSetting::Effects)) && (s.written&bit(NativeMenuSetting::Music)),
          "accept runs the page's setters");
    std::vector<std::uint8_t> original(0x3c,0);
    original[0x10]=0x0e;original[0x28]=9;
    const auto out=native_sound_config_after(original,s);
    const auto field=[&](std::size_t at){return out[at]|out[at+1]<<8|out[at+2]<<16|out[at+3]<<24;};
    check(out.size()==0x3c && field(4)==s.engine[static_cast<std::size_t>(NativeMenuSetting::Effects)],
          "mw2snd.cfg +4 takes the effects setting");
    check(field(0xc)==0 && field(0x10)==2,"music 0 clears the +0x10 music bits 0xc");
    check(field(0x28)==9 && field(0x14)==0,"untouched fields keep the file's bytes");
    check(native_sound_config_after({},NativeOverlayState{}).size()==0x3c,"a missing file is zero-filled");
    // SimMain reads the file the shell's Combat Variables saved: FUN_100628b0 runs the detail
    // setters on +0x14..+0x24 (object/terrain textures, display detail, density, chunks).
    std::vector<std::uint8_t> shell(0x3c,0);
    const auto put=[&](std::size_t at,std::uint32_t v){for(std::size_t b=0;b<4;++b) shell[at+b]=static_cast<std::uint8_t>(v>>(8*b));};
    put(4,0x4000);put(8,0x2000);put(0xc,0x6000);put(0x10,2);
    put(0x14,0);put(0x18,1);put(0x1c,0);put(0x20,1);put(0x24,0);
    NativeOverlayState loaded;
    loaded.engine.fill(7);
    native_apply_sound_config(loaded.engine,shell);
    const auto at=[&](NativeMenuSetting x){return loaded.engine[static_cast<std::size_t>(x)];};
    using S=NativeMenuSetting;
    check(at(S::Effects)==0x4000 && at(S::Voice)==0x2000 && at(S::Music)==0x6000,"the volumes reach the menu settings");
    check(at(S::ObjectTextmaps)==0 && at(S::TerrainTextmaps)==1 && at(S::DisplayDetail)==0 &&
          at(S::ObjectDensity)==1 && at(S::ExplosionChunks)==0,"the shell's detail switches reach the sim");
    put(0x10,0);
    native_apply_sound_config(loaded.engine,shell);
    check(at(S::Voice)==0,"flags +0x10 bit 1 clear: no voice");
    loaded.engine.fill(7);
    native_apply_sound_config(loaded.engine,std::span(shell).first(0x27));
    check(at(S::DisplayDetail)==7,"a file shorter than 0x28 bytes changes nothing");
    // The write-back keeps what was read: read, then written back unchanged.
    NativeOverlayState none;
    check(native_sound_config_after(shell,none)==shell,"an unchanged file is written back as read");
}
void graphics_registry(){
    const auto values=parse_graphics_registry("Sky=0\r\nGround=1\nbogus\nFilter=x\n");
    check(values.sky==0&&values.ground==1&&!values.filter,"graphics registry parse");
    check(format_graphics_registry(values)=="Sky=0\nGround=1\n","graphics registry format");
    check(parse_graphics_registry(format_graphics_registry({1,0,1}))==NativeGraphicsRegistry{1,0,1},"graphics registry round trip");
}
int main(){try{camera();script();menu();descriptors();graphics_registry();sound_config();std::cout<<"native camera and menu tests passed\n";}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
