#include "PublishedPlayerSample.h"
#include "SceneSwitchSampleEnvironment.h"
#include "core/ResourceCommitBudget.h"
#include "core/ResourceWorkAdmission.h"
#include "scene/CameraComponent.h"
#include "scene/MeshRendererComponent.h"
#include "runtime/NativeManagedBridge.h"
#include <condition_variable>
#include <mutex>
#include <map>
#include <tuple>
#include <cmath>
namespace {
namespace fs=std::filesystem;
using namespace sentwin;
using namespace sentwin::player;
constexpr auto scene_a="8f21d3a0-7000-4000-8000-00000000a001";
constexpr auto scene_b="8f21d3a0-7000-4000-8000-00000000b001";
void require(bool ok,const std::string& why){if(!ok)throw std::runtime_error(why);}
GameObjectId id(int n){char suffix[13];std::snprintf(suffix,sizeof(suffix),"%012x",n);return GameObjectId(std::string("8f21d3a0-7000-4000-8000-")+suffix);}
struct Barrier {
    std::mutex mutex;std::condition_variable changed;
    bool block=false,entered=false,released=false;unsigned finished=0;
    void observe(ScenePrepareCheckpoint checkpoint) {
        std::unique_lock lock(mutex);
        if(checkpoint==ScenePrepareCheckpoint::Finished){++finished;changed.notify_all();return;}
        if(checkpoint!=ScenePrepareCheckpoint::BeforeRead||!block)return;
        entered=true;changed.notify_all();
        if(!changed.wait_for(lock,std::chrono::seconds(15),[&]{return released;}))throw std::runtime_error("Preparation barrier timeout");
    }
    void arm(){std::lock_guard lock(mutex);block=true;entered=released=false;}
    void wait_entered(){std::unique_lock lock(mutex);require(changed.wait_for(lock,std::chrono::seconds(10),[&]{return entered;}),"Worker did not reach controlled read");}
    void release(){std::lock_guard lock(mutex);block=false;released=true;changed.notify_all();}
    void wait_finished(unsigned n){std::unique_lock lock(mutex);require(changed.wait_for(lock,std::chrono::seconds(10),[&]{return finished>=n;}),"Worker did not finish");}
    ~Barrier(){release();}
};
using Fingerprint=std::map<fs::path,std::tuple<uintmax_t,fs::file_time_type,std::string>>;
Fingerprint fingerprint(const fs::path& package) {
    Fingerprint out;
    for(const auto& entry:fs::recursive_directory_iterator(package)) {
        std::string digest;
        if(entry.is_regular_file())require(player_file_sha256(entry.path(),digest).success(),"Package fingerprint failed");
        out.emplace(entry.path().lexically_relative(package),std::tuple{entry.is_regular_file()?entry.file_size():0,entry.last_write_time(),digest});
    }
    return out;
}
void run_scene(const fs::path& package,bool inject_faults=true) {
    const auto before=inject_faults?Fingerprint{}:fingerprint(package);
    PlayerRuntimeContext context;auto resolved=resolve_player_runtime_context(package/"SenTwinPlayer.exe",{},context);require(resolved.success(),resolved.message);
    require(context.packaged_manifest&&context.packaged_manifest->scenes.size()==2,"Formal package must contain A/B");
    const auto& resources=context.packaged_manifest->resources;
    for(auto uuid:{"8f21d3a0-7000-4000-8000-00000000d001","8f21d3a0-7000-4000-8000-00000000d002","8f21d3a0-7000-4000-8000-00000000d003"})
        require(std::count_if(resources.begin(),resources.end(),[&](const auto& r){return r.asset_uuid==uuid;})==1,"Shared/unique material closure not preserved");
    for(const auto* scene:{scene_a,scene_b}) {
        const auto row=std::find_if(resources.begin(),resources.end(),[&](const auto& r){return r.asset_uuid==scene;});
        require(row!=resources.end(),"Published Scene resource missing");
        const auto has=[&](const char* uuid){return std::find(row->dependencies.begin(),row->dependencies.end(),uuid)!=row->dependencies.end();};
        require(has("8f21d3a0-7000-4000-8000-00000000d001")&&
            has(scene==scene_a?"8f21d3a0-7000-4000-8000-00000000d002":"8f21d3a0-7000-4000-8000-00000000d003")&&
            !has(scene==scene_a?"8f21d3a0-7000-4000-8000-00000000d003":"8f21d3a0-7000-4000-8000-00000000d002"),"A/B independent and shared resource edges were mixed");
    }
    Log::init(package.parent_path()/"SceneSwitchLogs","SenTwinSceneSwitchPackageTests",false);
    std::vector<std::string> events;events.reserve(256);bool overflow=false;
    runtime::set_native_managed_log_handler([&](uint32_t,std::string_view text){if(text.starts_with("scene-demo.")){if(events.size()<256)events.emplace_back(text);else overflow=true;}});
    struct ResetLogs{~ResetLogs(){runtime::set_native_managed_log_handler({});}}reset_logs;
    auto gate=std::make_shared<Barrier>();auto admission=std::make_shared<core::ResourceWorkAdmission>();
    PlayerSceneSession session(admission,[gate](auto checkpoint,auto){gate->observe(checkpoint);});
    auto result=session.load(context,package.parent_path()/"SceneSwitchUser");require(result.success(),result.message);
    result=session.start();require(result.success(),result.message);
    input::InputDeviceState device;device.set_window_focused(true);
    core::ResourceCommitBudget budget;uint64_t frame=0;
    const auto tick=[&](bool down=false,float y=5){device.begin_frame();device.set_mouse_game_view_position({640,y});device.set_mouse_button(input::SenTwinMouseButton::Left,down);session.tick(device,1.f/60,1280,720);device.end_frame();};
    const auto boundary=[&]{core::CommitFrameBinding binding(budget,++frame);session.advance_scene_switch_at_frame_boundary();};
    const auto status=[&]{return session.render_scene().game_object(id(3))->component<UITextComponent>()->data().utf8_text;};
    const auto check_camera_framing=[&] {
        const auto& data=session.render_scene().extract_render_data();
        require(data.camera.active,"Sample camera is inactive");
        const auto camera=data.camera.projection_matrix(1280.f/720.f)*data.camera.view_matrix();
        const auto framed=[&](const SceneMeshRenderData& mesh) {
            const auto clip=camera*mesh.world_transform[3];
            return mesh.active&&mesh.mesh_ready&&clip.w>0&&clip.z>=0&&clip.z<=clip.w&&
                std::abs(clip.x)<clip.w&&std::abs(clip.y)<clip.w;
        };
        for (const auto& object : {id(0x1020),id(0x1030)}) {
            const auto mesh=std::find_if(data.mesh_renderers.begin(),data.mesh_renderers.end(),
                [&](const auto& candidate){return candidate.game_object_id==object;});
            require(mesh!=data.mesh_renderers.end()&&framed(*mesh),"Sample camera misses a shared/unique mesh");
        }
    };
    const auto click=[&](int button){const float y=335.f+(button-4)*80.f;tick(false,y);tick(true,y);tick(false,y);};
    const auto until=[&](const auto& ready){const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(20);while(!ready()){
        require(std::chrono::steady_clock::now()<deadline,"Scene condition timeout: "+status());tick();boundary();
        const auto state=session.scene_switch_status();
        if((state.phase==SceneSwitchPhase::Failed||state.phase==SceneSwitchPhase::FailedAfterCommit)&&!ready())throw std::runtime_error(state.message);
        std::this_thread::yield();}};
    tick();tick();require(status().find("A / CYAN")!=std::string::npos,"A lifecycle did not query active Scene");
    check_camera_framing();
    for(int i=0;i<100;++i)tick();
    const auto initial_pose=session.local_transform(id(0x1030));
    require(initial_pose&&std::abs(initial_pose->position.y)<.15f&&session.contact_event_count()>0,"A gravity/collision did not settle on the packaged floor");
    click(7);require(status().find("NoChange")!=std::string::npos,"C# NoChange result missing");
    click(5);require(status().find("InvalidTarget")!=std::string::npos&&session.active_scene_uuid()==scene_a,"Unpublished UUID did not show an error in A");
    // A deterministic test barrier only; the project script never inserts a delay.
    gate->arm();click(4);gate->wait_entered();const auto request=session.scene_switch_status().request_id;
    require(session.active_scene_uuid()==scene_a,"Managed UI request synchronously replaced A");
    const auto steps=session.completed_physics_steps();for(int i=0;i<4;++i)tick();require(session.completed_physics_steps()>steps,"A stopped while C# request prepared");
    click(4);require(session.scene_switch_status().request_id==request&&status().find("Reused")!=std::string::npos,"Repeated C# request did not reuse RequestId");
    click(7);require(status().find("NoChange")!=std::string::npos,"Current scene did not return NoChange during preparation");
    click(5);require(status().find("Busy")!=std::string::npos,"Different target did not return Busy across ABI");
    click(6);require(status().find("Cancelled")!=std::string::npos&&session.active_scene_uuid()==scene_a,"Old C# script could not observe cancellation");
    require(!session.cancel_scene_switch(request),"Already cancelled running request accepted another cancellation");
    gate->release();gate->wait_finished(1);boundary();require(admission->statistics().outstanding==0,"Cancelled C# request retained admission");
    if(inject_faults) {
    fs::path bpath;require(resolve_player_scene_path(context,scene_b,bpath).success(),"B path lookup");
    std::ifstream original(bpath,std::ios::binary);const std::string bytes((std::istreambuf_iterator<char>(original)),{});original.close();
    // Preserve the formally published bytes after each isolated failure injection.
    struct RestoreFile{fs::path path;std::string bytes;~RestoreFile(){std::ofstream(path,std::ios::binary)<<bytes;}}restore{bpath,bytes};
    std::ofstream(bpath,std::ios::binary)<<"{broken";
    click(4);until([&]{return session.scene_switch_status().phase==SceneSwitchPhase::Failed;});tick();
    require(status().find("Failed")!=std::string::npos&&session.active_scene_uuid()==scene_a,"C# corruption result lost A");
    boundary();std::ofstream(bpath,std::ios::binary)<<bytes;fs::remove(bpath);
    click(4);until([&]{return session.scene_switch_status().phase==SceneSwitchPhase::Failed;});tick();
    require(status().find("MissingResource")!=std::string::npos,"C# missing dependency result not structured");
    boundary();std::ofstream(bpath,std::ios::binary)<<bytes;
    const auto b_material=std::find_if(resources.begin(),resources.end(),[](const auto& resource){
        return resource.asset_uuid=="8f21d3a0-7000-4000-8000-00000000d003";});
    require(b_material!=resources.end(),"B-only published material missing");
    fs::path material_path;
    require(resolve_player_data_path(context.data_root,b_material->relative_path,material_path).success(),"B-only material path");
    const auto absent=fs::path(material_path).replace_extension(".offline");
    require(!fs::exists(absent),"B-only dependency fault path occupied");
    fs::rename(material_path,absent);
    {
        struct RestoreMove {
            fs::path from,to;
            ~RestoreMove(){std::error_code ignored;fs::rename(from,to,ignored);}
        } restore_material{absent,material_path};
        const auto play=session.play_session_generation();
        const auto steps_before_failure=session.completed_physics_steps();
        click(4);until([&]{return session.scene_switch_status().phase==SceneSwitchPhase::Failed;});boundary();tick();
        const auto failed=session.scene_switch_status();
        require(failed.code==SceneSwitchCode::MissingResource&&
            failed.message.find(b_material->asset_uuid)!=std::string::npos&&status().find("MissingResource")!=std::string::npos&&
            session.active_scene_uuid()==scene_a&&session.play_session_generation()==play&&
            session.completed_physics_steps()>steps_before_failure&&admission->statistics().outstanding==0,
            "Missing B-only dependency did not preserve A and release the preparation lease");
    }
    require(fs::is_regular_file(material_path),"Disposable B-only dependency was not restored");
    }
    unsigned commits=0;
    for(const auto* target:{scene_b,scene_a}) {
        click(4);require(session.active_scene_uuid()!=target,"UI callback committed inline");
        until([&]{return session.scene_switch_status().committed();});tick();tick();++commits;
        require(session.active_scene_uuid()==target&&session.runtime_identity().consistent,"Managed switch retained Startup Scene identity");
        require(status().find("Committed")!=std::string::npos&&status().find(target==scene_b?"B / AMBER":"A / CYAN")!=std::string::npos,"New lifecycle did not observe committed/current Scene");
        const auto camera=session.render_scene().game_object_for_camera()->id();require(camera==id(target==scene_b?0x100b:0x100a),"Distinct camera not selected");
        check_camera_framing();
        for(int i=0;i<100;++i)tick();
        const auto pose=session.local_transform(id(0x1030));
        require(pose&&std::abs(pose->position.y)<.15f&&session.contact_event_count()>0,"New scene Physics did not restart and collide");
        require(session.render_scene().display_settings().environment.environment_uuid==
            (target==scene_b?"8f21d3a0-7000-4000-8000-00000000e002":"8f21d3a0-7000-4000-8000-00000000e001"),"New Scene selected the wrong packaged environment");
        click(7);require(status().find("NoChange")!=std::string::npos,"NoChange still used startup UUID");
    }
    const auto event_index=[&](const std::string& text,size_t from=0){for(size_t i=from;i<events.size();++i)if(events[i]==text)return i;throw std::runtime_error("Missing real C# event: "+text);};
    auto cursor=event_index(std::string("scene-demo.disable:")+scene_a);cursor=event_index(std::string("scene-demo.destroy:")+scene_a,cursor+1);
    const auto destroyed_a=cursor;cursor=event_index(std::string("scene-demo.awake:")+scene_b,cursor+1);cursor=event_index(std::string("scene-demo.start:")+scene_b,cursor+1);
    cursor=event_index(std::string("scene-demo.disable:")+scene_b,cursor+1);cursor=event_index(std::string("scene-demo.destroy:")+scene_b,cursor+1);
    cursor=event_index(std::string("scene-demo.awake:")+scene_a,cursor+1);
    for(size_t i=destroyed_a+1;i<cursor;++i)require(!events[i].starts_with(std::string("scene-demo.status:")+scene_a),"Destroyed A received a completion callback");
    require(!overflow&&commits==2,"Unbounded host-side result/event retention");
    const auto active_play=session.play_session_generation();
    click(6); // No barrier and no artificial latency: request/cancel inside one C# UI callback.
    gate->wait_finished(inject_faults?7:4);boundary();tick();
    require(status().find("Cancelled")!=std::string::npos&&session.active_scene_uuid()==scene_a&&
        session.play_session_generation()==active_play&&admission->statistics().outstanding==0,
        "Single-click cancel probe committed or retained preparation budget");
    gate->arm();click(4);gate->wait_entered();session.shutdown();gate->release();gate->wait_finished(inject_faults?8:5);
    require(admission->statistics().outstanding==0,"Loading-close leaked C# preparation budget");
    require(verify_player_data(*context.packaged_manifest,context.data_root).success(),"Sample package bytes were changed");
    if(!inject_faults)require(fingerprint(package)==before,"Read-only runtime changed package paths/bytes/timestamps");
    Log::shutdown();std::cout<<"SceneSwitch formal publication and real C# UI A-B-A, active identity, Busy/NoChange, invalid/corrupt/missing, cancel, lifecycle and loading-close passed.\n";
}
}
int wmain(int argc,wchar_t** argv) {
    try {
        if(argc==3&&(std::wstring_view(argv[1])==L"--runtime-only"||std::wstring_view(argv[1])==L"--readonly-runtime")){
            run_scene(fs::absolute(argv[2]),std::wstring_view(argv[1])==L"--runtime-only");return 0;}
        require(argc==4||argc==5,"Usage: SenTwinSceneSwitchPackageTests <workspace> <project> <new-output> [--publish-only]");
        const auto output=fs::absolute(argv[3]);sentwin::test::publish_scripted_player_sample(fs::absolute(argv[1]),fs::absolute(argv[2]),output,sentwin::test::prepare_scene_switch_environments);
        if(argc==4)run_scene(output);return 0;
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';Log::shutdown();return 1;}
}
