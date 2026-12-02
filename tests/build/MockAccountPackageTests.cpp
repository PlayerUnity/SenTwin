#define SENTWIN_SAMPLE_DOTNET_ROOT SENTWIN_MOCK_DOTNET_ROOT
#define SENTWIN_SAMPLE_DOTNET_VERSION SENTWIN_MOCK_DOTNET_VERSION
#include "PublishedPlayerSample.h"
#include "build/PlayerBuildService.h"
#include "assets/registry/AssetRegistryScanner.h"
#include "core/ProjectDescriptor.h"
#include "core/BuildSettingsService.h"
#include "core/Log.h"
#include "player/PlayerSceneSession.h"
#include "scene/UIInputFieldComponent.h"
#include "scene/UITextComponent.h"
#include "scene/Scene.h"
#include "input/InputDeviceState.h"
#include "runtime/ui/SceneUILayoutSnapshot.h"
#include "runtime/ui/UIRuntimeLayoutSystem.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include <thread>
#include <iostream>
#include <set>
#include <cstdio>
#include <chrono>
namespace fs=std::filesystem;
using namespace sentwin;
using Json=nlohmann::json;
namespace {
void require(bool ok,const std::string& why){if(!ok)throw std::runtime_error(why);}
GameObjectId id(int n){char suffix[13];snprintf(suffix,sizeof(suffix),"%012x",n);return GameObjectId(std::string("eb9804bc-0000-4000-8000-")+suffix);}
void run_scene(const fs::path& output){
    player::PlayerRuntimeContext context;
    auto result=player::resolve_player_runtime_context(output/"SenTwinPlayer.exe",{},context);require(result.success(),result.message);
    Log::init(output.parent_path()/"mock-account-validation-logs","MockAccountValidation",false);
    player::PlayerSceneSession session;result=session.load(context,output.parent_path()/"mock-account-validation-user");require(result.success(),result.message);
    result=session.start();require(result.success(),result.message);
    input::InputDeviceState device;device.set_window_focused(true);
    const auto tick=[&](bool down=false,float x=5,float y=5,float delta=.1f,bool enter=false){
        device.begin_frame();device.set_mouse_game_view_position({x,y});device.set_mouse_button(input::SenTwinMouseButton::Left,down);
        device.set_key(input::SenTwinKey::Enter,enter);
        session.tick(device,delta,1280,720);device.end_frame();
    };
    tick();tick();
    const auto layout_check=[&]{
        for(const auto size:{runtime::ui::UiVec2{960,540},runtime::ui::UiVec2{1280,720},runtime::ui::UiVec2{1920,1080}}) {
            runtime::ui::UIRuntimeLayoutSystem layout;
            layout.update(runtime::ui::capture_scene_ui_layout_snapshot(session.render_scene(),context.project_uuid,
                context.startup_scene_uuid,session.render_scene().lifetime_generation()),size);
            for(const auto& entry:layout.entries()) {
                const auto* object=session.render_scene().game_object(entry.game_object_id);
                if(!object||!object->component<UIInputFieldComponent>()||!session.render_scene().game_object_active_in_hierarchy(object->id()))continue;
                require(entry.screen_rect.min.x>=0&&entry.screen_rect.min.y>=0&&entry.screen_rect.min.x+entry.screen_rect.size.x<=size.x&&
                    entry.screen_rect.min.y+entry.screen_rect.size.y<=size.y,"InputField escaped a supported viewport");
            }
        }
    };
    layout_check();
    const auto command=[&](int target,runtime::ui::RuntimeTextOperation operation,std::string text){
        auto* field=session.render_scene().game_object(id(target))->component<UIInputFieldComponent>();
        runtime::RuntimeMutationRequest request;request.kind=runtime::RuntimeMutationRequest::Kind::EditInputField;
        request.target_id=id(target);request.component_identity=field->instance_identity();
        request.property_id=static_cast<std::uint32_t>(operation);
        request.play_session_generation=runtime::PlaySessionGeneration{session.play_session_generation()};
        request.runtime_epoch=runtime::RuntimeEpoch{session.runtime_epoch()};request.value=text;
        require(session.submit_runtime_mutation(request).success(),"Field mutation queue rejected");
    };
    const auto set=[&](int target,const std::string& text){command(target,runtime::ui::RuntimeTextOperation::SetTextSilent,text);};
    const auto click=[&](float x,float y){tick(false,x,y);tick(true,x,y);tick(false,x,y);};
    const auto status=[&]{return session.render_scene().game_object(id(5))->component<UITextComponent>()->data().utf8_text;};
    set(0x10,"demo");set(0x11,"test-only-not-a-credential");tick();tick();
    click(640,404);require(status()=="Simulating request...","Real C# click did not enter Submitting");
    click(640,404); // A disabled button cannot start another request.
    for(int i=0;i<16;i++)tick();
    require(session.render_scene().game_object(id(4))->active(),"Real managed demo did not reach Welcome");
    require(status().find("No account was created")!=std::string::npos,"Success disclaimer missing");
    click(640,465);tick();
    set(0x10,"fail");set(0x11,"test-only-not-a-credential");tick();tick();click(640,404);
    for(int i=0;i<16;i++)tick();
    require(status().find("failed")!=std::string::npos,"Deterministic failure did not reach native Text component");
    set(0x10,"demo");set(0x11,"test-only-not-a-credential");tick();tick();
    command(0x11,runtime::ui::RuntimeTextOperation::Focus,"");tick();tick();
    tick(false,5,5,.1f,true);tick();
    require(status()=="Simulating request...","InputField Enter did not use the shared C# submit handler");
    click(640,472); // Switch to registration while the delayed request is pending.
    for(int i=0;i<16;i++)tick();
    require(session.render_scene().game_object(id(3))->active()&&!session.render_scene().game_object(id(4))->active(),"Closed page accepted a stale completion");
    layout_check();
    set(0x20,"demo");set(0x21,"test-only-A");set(0x22,"test-only-B");tick();tick();click(640,432);
    require(status().find("do not match")!=std::string::npos,"Registration confirmation validation missing");
    set(0x22,"test-only-A");tick();tick();click(640,432);click(640,686);
    for(int i=0;i<16;i++)tick();require(status()=="Simulation cancelled.","Cancel button did not invalidate pending result");
    set(0x21,"test-only-A");set(0x22,"test-only-A");tick();tick();click(640,432);
    for(int i=0;i<16;i++)tick();require(session.render_scene().game_object(id(4))->active(),"Registration success did not reach welcome");
    runtime::RuntimeMutationRequest expired;expired.kind=runtime::RuntimeMutationRequest::Kind::EditInputField;
    expired.target_id=id(0x11);expired.component_identity=session.render_scene().game_object(id(0x11))->component<UIInputFieldComponent>()->instance_identity();
    expired.play_session_generation=runtime::PlaySessionGeneration{session.play_session_generation()};
    expired.runtime_epoch=runtime::RuntimeEpoch{session.runtime_epoch()};expired.value=std::string("stale");
    session.stop_runtime();
    require(!session.submit_runtime_mutation(expired).success(),"Stopped player accepted an old text request");
    session.shutdown();
    require(player::verify_player_data(*context.packaged_manifest,context.data_root).success(),"Runtime modified packaged Scene/data");
    Log::shutdown();
}
}
int wmain(int argc,wchar_t** argv){
    try {
        require(argc==4,"Usage: SenTwinMockAccountPackageTests <workspace> <project> <new-output>");
        const fs::path workspace=fs::absolute(argv[1]),project_file=fs::absolute(argv[2]),output=fs::absolute(argv[3]);
        sentwin::test::publish_scripted_player_sample(workspace,project_file,output);
        run_scene(output);
        std::cout<<"Mock Account package integrity and real native/managed lifecycle validation passed.\n";return 0;
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';Log::shutdown();return 1;}
}
