#include "mech2/native_camera.hpp"
#include "mech2/native_menu.hpp"
#include "mech2/sim.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>
using namespace mech2;
namespace {
void check(bool yes,const char* text){if(!yes)throw std::runtime_error(text);}
void frame(NativeOverlayState& menu){native_overlay_frame(menu,false,nullptr,640,480,0);}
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
}
int main(){try{camera();menu();std::cout<<"native camera and menu tests passed\n";}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
