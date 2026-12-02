#include "runtime/ui/UIWorldPointer.h"
#include "runtime/ui/RuntimeUIInputFieldSystem.h"
#include "runtime/ui/UITextLayout.h"
#include <glm/gtc/matrix_transform.hpp>
#include <glm/ext/matrix_clip_space.hpp>
#include <algorithm>
#include <iostream>
#include <stdexcept>
using namespace sentwin::runtime::ui;
using namespace sentwin::input;
namespace {
void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
const UIPointerScope scope{"project","scene",1,1,1,1};
UiPointerCanvas canvas(const char* name,float z=0) {
    UiPointerCanvas c;c.id=GameObjectId::from_string(name);c.config.render_mode=UiCanvasRenderMode::WorldSpace;
    c.config.world_pointer_mode=UiWorldPointerMode::ColliderBlocking;c.config.world_size={800,600};
    const UiScope s{"project",{"scene"},sentwin::runtime::AuthoringScopeGeneration{1},
        sentwin::runtime::PlaySessionGeneration{1},sentwin::runtime::RuntimeEpoch{1}};
    auto g=build_world_canvas_geometry(c.config,glm::translate(glm::mat4(1),{0,0,z}),s,c.id,1,1,1,true);
    require(bool(g),"world geometry");c.geometry=g.value;
    UIDrawCommand command;command.game_object_id=GameObjectId::from_string(std::string(name)+"-button");
    command.canvas_id=c.id;command.screen_rect={{100,100},{600,400}};command.clip_rect={{0,0},{800,600}};
    command.target_identity=7;c.commands.push_back(command);return c;
}
sentwin::math::PreparedCameraProjection camera(glm::vec3 eye={0,0,8}) {
    const auto view=glm::lookAtRH(eye,glm::vec3(0),glm::vec3(0,1,0));
    auto p=glm::perspectiveRH_ZO(glm::radians(60.f),4.f/3,.1f,100.f);p[1][1]*=-1;
    auto prepared=sentwin::math::prepare_camera_projection({view,p});require(bool(prepared),"camera");return *prepared.value;
}
UiVec2 pixel(const UiPointerCanvas& c,UiVec2 local,const sentwin::math::PreparedCameraProjection& p) {
    const auto world=c.geometry->canvas_local_to_world*glm::vec4(local.x,local.y,0,1);
    const auto projected=sentwin::math::world_to_screen(p,{{0,0},{800,600}},glm::vec3(world));
    require(bool(projected),"world to screen");return {projected.value->point.pixels.x,projected.value->point.pixels.y};
}
RoutedInputFrame input(InputDeviceState& device,bool down,UiVec2 position) {
    device.begin_frame();device.set_window_focused(true);device.set_mouse_button(SenTwinMouseButton::Left,down);
    device.set_mouse_game_view_position({position.x,position.y});RoutedInputFrame f;f.runtime=device;
    f.runtime_allowed=f.ui_pointer_allowed=true;f.input_generation=1;f.play_session_generation=1;f.source_frame_sequence=device.frame_sequence();return f;
}
void picking() {
    const auto view=camera();std::vector<UiPointerCanvas> canvases{canvas("a"),canvas("b",1)};
    UiPointerProjectionFrame frame;frame.prepare(scope,canvases,{800,600},{400,300},&view);frame.resolve({true,{}});
    require(frame.resolved.hit.canvas==canvases[1].id,"nearer World Canvas");
    frame.resolve({false,{}});require(!frame.resolved.hit.object.valid(),"no Physics must fail closed");
    frame.resolve({true,.5f});require(!frame.resolved.hit.object.valid(),"Collider occlusion");
    canvases[0].config.sort_order=3;
    frame.prepare(scope,canvases,{800,600},{400,300},&view);frame.resolve({true,{}});
    require(frame.resolved.hit.canvas==canvases[0].id,"explicit Canvas sort order");
    auto overlay=canvas("overlay");overlay.config.render_mode=UiCanvasRenderMode::ScreenSpaceOverlay;
    overlay.config.sort_order=-100;canvases.push_back(overlay);
    frame.prepare(scope,canvases,{800,600},{400,300},&view);frame.resolve({false,{}});
    require(frame.resolved.hit.canvas==overlay.id,"Overlay always first");
    canvases.resize(1);canvases[0]=canvas("tilted");
    const auto model=glm::rotate(glm::mat4(1),.5f,glm::vec3(0,1,0))*glm::scale(glm::mat4(1),{2,.7f,1});
    const auto s=canvases[0].geometry->scope;
    auto geometry=build_world_canvas_geometry(canvases[0].config,model,s,canvases[0].id,1,1,2,true);
    require(bool(geometry),"rotated/scaled geometry");canvases[0].geometry=geometry.value;
    const UiVec2 local{300,240};const auto screen=pixel(canvases[0],local,view);
    frame.prepare(scope,canvases,{800,600},screen,&view);frame.resolve({true,{}});
    const auto round=frame.point_for(canvases[0].commands[0].game_object_id);
    require(round&&std::abs(round->x-local.x)<.002f&&std::abs(round->y-local.y)<.002f,"local/screen roundtrip");
    canvases[0].commands[0].clip_polygon={{350,100},{700,100},{700,500},{350,500}};
    frame.prepare(scope,canvases,{800,600},screen,&view);frame.resolve({true,{}});
    require(!frame.resolved.hit.object.valid(),"clipped child");
    frame.prepare(scope,canvases,{800,600},{-1,300},&view);frame.resolve({true,{}});
    require(!frame.resolved.hit.object.valid(),"outside image");
    const auto back=camera({0,0,-8});frame.prepare(scope,canvases,{800,600},{400,300},&back);frame.resolve({true,{}});
    require(!frame.resolved.hit.object.valid(),"back face rejected");
    canvases[0]=canvas("parallel");
    const auto side=camera({8,0,0});frame.prepare(scope,canvases,{800,600},{400,300},&side);frame.resolve({true,{}});
    require(!frame.resolved.hit.object.valid(),"parallel or backfacing ray");
    canvases[0]=canvas("far",-200);
    frame.prepare(scope,canvases,{800,600},{400,300},&view);frame.resolve({true,{}});
    require(!frame.resolved.hit.object.valid(),"clipped far-plane surface must not receive input");
    canvases[0]=canvas("mirrored");
    const auto reflected=build_world_canvas_geometry(canvases[0].config,glm::scale(glm::mat4(1),{-1,1,1}),
        canvases[0].geometry->scope,canvases[0].id,1,1,1,true);
    require(bool(reflected),"mirror geometry");canvases[0].geometry=reflected.value;
    frame.prepare(scope,canvases,{800,600},{400,300},&back);frame.resolve({true,{}});
    require(frame.resolved.hit.object.valid(),"mirrored positive face matches rendering");
    auto expired=scope;++expired.runtime_epoch;frame.prepare(expired,canvases,{800,600},screen,&view);frame.resolve({true,{}});
    require(!frame.resolved.hit.object.valid(),"expired epoch");
}
void capture() {
    std::vector<UiPointerCanvas> canvases{canvas("capture")};const auto view=camera();
    UiPointerProjectionFrame projection;RuntimeUIPointerEventSystem system;InputDeviceState device;
    auto run=[&](bool down,UiVec2 mouse){const auto f=input(device,down,mouse);
        projection.prepare(scope,canvases,{800,600},mouse,&view);projection.resolve({true,{}});
        return system.evaluate_resolved(scope,projection.targets,projection.resolved,{800,600},f);};
    auto press=run(true,{400,300});require(system.pressed_target().valid()&&press.consume_left_button,"press ownership");
    auto release=run(false,{1,1});require(release.consume_left_button&&!system.pressed_target().valid(),"outside release ownership");
    require(std::ranges::none_of(release.events,[](const auto& e){return e.type==UIPointerEventType::Click;}),"outside release cannot click");
    run(true,{400,300});canvases[0].commands.clear();release=run(false,{400,300});
    require(release.consume_left_button&&release.events.empty()&&!system.pressed_target().valid(),"delete cancels without stale callback");
    canvases[0]=canvas("capture");run(true,{400,300});++canvases[0].commands[0].target_identity;
    release=run(false,{400,300});require(std::ranges::none_of(release.events,[](const auto& e){return e.type==UIPointerEventType::Click;}),"replacement component cannot inherit press");
    run(true,{400,300});canvases[0].config.enabled=false;canvases[0].geometry->visible=false;
    release=run(false,{400,300});require(!system.pressed_target().valid(),"disabled Canvas capture");
}
}
int main()try{picking();capture();std::cout<<"World pointer query/capture passed\n";return 0;}
catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
