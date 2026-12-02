#include "PlayerSceneSwitchFixture.h"
#include "runtime/ui/RuntimeInputFieldAccess.h"
namespace {
void round_trip() {
    SwitchFixture fixture;auto gate=std::make_shared<Gate>();gate->released=true;
    SwitchBackend backend;input::InputSystem input(backend);
    PlayerSceneSession session(core::resource_work_admission(),[gate](auto stage,auto stop){gate->observe(stage,stop);});
    auto loaded=session.load(fixture.context,fixture.root/"User");require(loaded.success(),loaded.message);
    require(session.start(input).success(),"A start");
    auto* stable=&session.render_scene();auto* cache=&stable->asset_manager().cpu_asset_cache();
    const auto mesh=stable->game_object(GameObjectId("shared-body"))->component<MeshRendererComponent>()->mesh().asset;
    const auto before=session.runtime_identity();require(before.consistent&&before.active_scene_uuid=="scene-a","A identities");
    runtime::CameraQueryScope old_scope{fixture.context.project_uuid,{"scene-a"},runtime::PlaySessionGeneration{before.play},runtime::RuntimeEpoch{before.epoch}};
    runtime::SceneCameraQuery old_camera(*stable,old_scope,{800,600},true);require(bool(old_camera.read(old_scope)),"A camera");
    runtime::RuntimeMutationRequest old_remove;old_remove.kind=runtime::RuntimeMutationRequest::Kind::RemoveGameObject;
    old_remove.target_id=GameObjectId("shared-body");old_remove.play_session_generation=runtime::PlaySessionGeneration{before.play};old_remove.runtime_epoch=runtime::RuntimeEpoch{before.epoch};
    const auto field_identity=stable->game_object(GameObjectId("field"))->component<UIInputFieldComponent>()->instance_identity();
    runtime::RuntimeMutationRequest focus;focus.kind=runtime::RuntimeMutationRequest::Kind::EditInputField;focus.target_id=GameObjectId("field");
    focus.component_identity=field_identity;focus.property_id=uint32_t(runtime::ui::RuntimeTextOperation::Focus);
    focus.play_session_generation=runtime::PlaySessionGeneration{before.play};focus.runtime_epoch=runtime::RuntimeEpoch{before.epoch};
    require(session.submit_runtime_mutation(focus).success(),"A focus request");
    const auto tick=[&]{backend.state.begin_frame();backend.state.set_window_focused(true);input.publish_device_snapshot(backend.state);session.tick(backend.state,1.f/60,800,600);};
    tick();tick();require(std::any_of(stable->runtime_ui_input_fields().begin(),stable->runtime_ui_input_fields().end(),[](const auto& field){return field.focused;}),"A field focus");
    backend.state.set_key(input::SenTwinKey::Space,true);backend.state.set_mouse_button(input::SenTwinMouseButton::Left,true);tick();backend.locked=backend.captured=true;
    core::ResourceCommitBudget budget;wait_prepared(session,"scene-b",*gate,1);
    // Pump alone never commits; construction leaves an explicit cancellable frame.
    boundary(session,budget,1);require(session.active_scene_uuid()=="scene-a","Candidate construction retired A");
    boundary(session,budget,2);
    const auto committed=session.scene_switch_status();const auto next=session.runtime_identity();
    require(committed.committed()&&committed.irreversible&&committed.commit_milliseconds>=0&&committed.first_valid_frame_milliseconds<0,"Commit/readiness semantics");
    require(next.consistent&&next.active_scene_uuid=="scene-b"&&next.play!=before.play&&next.epoch!=before.epoch&&next.physics_generation!=before.physics_generation,"B identities/generation");
    require(&session.render_scene()==stable&&&stable->asset_manager().cpu_asset_cache()==cache,"Stable Scene/project cache replaced");
    require(stable->game_object(GameObjectId("shared-body"))->component<MeshRendererComponent>()->mesh().asset==mesh,"Shared primitive CPU object not reused");
    require(stable->game_object_for_camera()->id()==GameObjectId("camera-b")&&stable->display_settings().exposure_ev==1.5f,"B camera/display");
    require(!old_camera.read(old_scope)&&!session.submit_runtime_mutation(old_remove).success()&&!session.submit_runtime_mutation(focus).success(),"Old scope/handle acted on same-ID B");
    require(stable->game_object(GameObjectId("field"))->component<UIInputFieldComponent>()->instance_identity()!=field_identity,"UI instance reused");
    require(!backend.locked&&!backend.captured&&session.completed_physics_steps()==0&&session.contact_event_count()==0,"Physics/capture not reset");
    require(stable->runtime_ui_input_fields().empty(),"A focus presentation survived commit");
    tick();require(session.completed_physics_steps()==1&&!input.router().last_frame().runtime.key_down(input::SenTwinKey::Space)&&
        !input.router().last_frame().runtime.mouse_button_down(input::SenTwinMouseButton::Left),"Held switch gesture entered B");
    tick();require(!input.router().last_frame().runtime.key_down(input::SenTwinKey::Space),"Held gesture unblocked before release");
    require(std::none_of(stable->runtime_ui_input_fields().begin(),stable->runtime_ui_input_fields().end(),[](const auto& field){return field.focused;}),"B stole A text focus");
    backend.state.set_key(input::SenTwinKey::Space,false);backend.state.set_mouse_button(input::SenTwinMouseButton::Left,false);tick();
    require(input.router().last_frame().runtime.key_phase(input::SenTwinKey::Space)==input::InputButtonPhase::Up&&
        input.router().last_frame().runtime.mouse_button_phase(input::SenTwinMouseButton::Left)==input::InputButtonPhase::Up,"A's release edge entered B");
    backend.state.set_key(input::SenTwinKey::Space,true);tick();require(input.router().last_frame().runtime.key_down(input::SenTwinKey::Space),"Fresh B press suppressed");
    require(session.request_scene_switch("scene-b").code==SceneSwitchCode::NoChange,"Current B was confused with startup A");
    session.notify_scene_frame_presented(stable->runtime_scene_scope()+100);require(session.scene_switch_status().first_valid_frame_milliseconds<0,"Wrong-scope frame accepted");
    // A request from B's first Update must not erase B's first-presentation record.
    const auto b_request=committed.request_id;
    wait_prepared(session,"scene-a",*gate,2);
    session.notify_scene_frame_presented(stable->runtime_scene_scope());
    require(session.last_scene_commit().request_id==b_request&&session.last_scene_commit().first_valid_frame_milliseconds>=0&&
        session.scene_switch_status().first_valid_frame_milliseconds<0,"First valid frame metric crossed requests");
    boundary(session,budget,3);boundary(session,budget,4);
    require(session.active_scene_uuid()=="scene-a"&&session.runtime_identity().consistent&&session.play_session_generation()!=before.play&&fixture.context.startup_scene_uuid=="scene-a","B to A / immutable startup");
    require(stable->game_object_for_camera()->id()==GameObjectId("camera-a")&&!session.submit_runtime_mutation(old_remove).success(),"Second A accepted first A handle");
}
void faults_and_cancel() {
    for(const auto stage:{SceneCommitCheckpoint::BeforeCandidateBuild,SceneCommitCheckpoint::BeforeExit,SceneCommitCheckpoint::AfterExit,
        SceneCommitCheckpoint::AfterPublication,SceneCommitCheckpoint::AfterRuntimeStart}) {
        SwitchFixture fixture;auto gate=std::make_shared<Gate>();gate->released=true;auto admission=std::make_shared<core::ResourceWorkAdmission>();
        PlayerSceneSession session(admission,[gate](auto checkpoint,auto stop){gate->observe(checkpoint,stop);});fixture.start(session);
        const auto play=session.play_session_generation();auto* stable=&session.render_scene();
        session.set_scene_commit_observer([&](auto checkpoint){if(checkpoint==stage)throw std::runtime_error("Injected commit failure");});
        wait_prepared(session,"scene-b",*gate,1);core::ResourceCommitBudget budget;boundary(session,budget,1);boundary(session,budget,2);
        const auto status=session.scene_switch_status();
        if(stage==SceneCommitCheckpoint::BeforeCandidateBuild||stage==SceneCommitCheckpoint::BeforeExit) {
            require(status.phase==SceneSwitchPhase::Failed&&!status.irreversible&&session.running()&&session.active_scene_uuid()=="scene-a"&&session.play_session_generation()==play,"Pre-exit failure damaged A");
        } else {
            require(status.phase==SceneSwitchPhase::FailedAfterCommit&&status.irreversible&&!session.running()&&session.object_count()==0&&
                session.active_scene_uuid().empty()&&&session.render_scene()==stable&&!session.start().success(),"Post-exit failure pretended to restore A / kept partial B");
        }
        require(!status.required_data_ready&&!status.streaming_resources_pending&&status.candidate_object_count==0,
            "Terminal commit failure advertised a released candidate or its streaming work");
        require(admission->statistics().outstanding==0,"Commit failure leaked preparation lease");
    }
    SwitchFixture fixture;auto gate=std::make_shared<Gate>();gate->released=true;
    PlayerSceneSession session(core::resource_work_admission(),[gate](auto checkpoint,auto stop){gate->observe(checkpoint,stop);});fixture.start(session);
    wait_prepared(session,"scene-b",*gate,1);core::ResourceCommitBudget budget;boundary(session,budget,1);
    const auto id=session.scene_switch_status().request_id;session.set_scene_commit_observer([&](auto checkpoint){if(checkpoint==SceneCommitCheckpoint::BeforeExit)require(session.cancel_scene_switch(id),"Cancellation boundary");});
    boundary(session,budget,2);require(session.running()&&session.active_scene_uuid()=="scene-a"&&session.scene_switch_status().phase==SceneSwitchPhase::Cancelled,"Last cancellable boundary did not preserve A");
    session.set_scene_commit_observer({});wait_prepared(session,"scene-b",*gate,2);
    const auto next_id=session.scene_switch_status().request_id;
    session.set_scene_commit_observer([&](auto checkpoint){if(checkpoint==SceneCommitCheckpoint::AfterRuntimeStart) {
        const auto duplicate=session.request_scene_switch("scene-b");
        require(duplicate.code==SceneSwitchCode::Reused&&duplicate.request_id==next_id,"Commit callback duplicated the active request");
        require(session.request_scene_switch("scene-c").code==SceneSwitchCode::Busy,"Commit callback queued another target");
        require(!session.cancel_scene_switch(next_id),"Initialized B still accepted cancellation");
    }});
    boundary(session,budget,3);boundary(session,budget,4);
    require(session.scene_switch_status().committed(),"Commit callback request changed the current switch");
}
void changed_input_and_irreversible_fault() {
    for(bool changed_input:{true,false}) {
        SwitchFixture fixture;auto gate=std::make_shared<Gate>();gate->released=true;
        auto admission=std::make_shared<core::ResourceWorkAdmission>();
        PlayerSceneSession session(admission,[gate](auto checkpoint,auto stop){gate->observe(checkpoint,stop);});fixture.start(session);
        wait_prepared(session,"scene-b",*gate,1);core::ResourceCommitBudget budget;boundary(session,budget,1);
        const auto id=session.scene_switch_status().request_id;
        bool cancellation_rejected=false;
        if(changed_input) {
            fs::path scene_path;const auto resolved=resolve_player_scene_path(fixture.context,"scene-b",scene_path);
            require(resolved.success(),resolved.message);
            fs::remove(scene_path); // The fully constructed candidate must still be rejected before A exits.
        } else {
            session.set_scene_commit_observer([&](auto checkpoint){if(checkpoint==SceneCommitCheckpoint::AfterExit) {
                cancellation_rejected=!session.cancel_scene_switch(id);
                throw 7; // Catch-all must apply exactly the same fatal cleanup policy.
            }});
        }
        boundary(session,budget,2);
        if(changed_input) require(session.running()&&session.active_scene_uuid()=="scene-a"&&
            session.scene_switch_status().phase==SceneSwitchPhase::Failed,"Changed prepared input damaged A");
        else require(cancellation_rejected&&!session.running()&&session.active_scene_uuid().empty()&&session.object_count()==0&&
            session.scene_switch_status().phase==SceneSwitchPhase::FailedAfterCommit,"Unknown post-exit exception left a live Scene");
        require(admission->statistics().outstanding==0,"Fault retained preparation budget");
    }
}
void published_failure_is_not_cancellable() {
    SwitchFixture fixture;
    auto gate=std::make_shared<Gate>();gate->released=true;
    auto admission=std::make_shared<core::ResourceWorkAdmission>();
    PlayerSceneSession session(admission,[gate](auto checkpoint,auto stop){gate->observe(checkpoint,stop);});
    fixture.start(session);
    fs::path target;
    require(resolve_player_scene_path(fixture.context,"scene-b",target).success(),"B path lookup");
    write(target,"{broken");
    wait_prepared(session,"scene-b",*gate,1);
    const auto failed=session.scene_switch_status();
    require(failed.phase==SceneSwitchPhase::Failed&&!failed.message.empty(),"Worker failure was not published");
    require(!session.cancel_scene_switch(failed.request_id),"Cancel overwrote a terminal worker failure");
    const auto retained=session.scene_switch_status();
    require(retained.phase==failed.phase&&retained.code==failed.code&&retained.message==failed.message&&
        session.active_scene_uuid()=="scene-a","Rejected cancel changed the terminal record or active scene");
    core::ResourceCommitBudget budget;boundary(session,budget,1);
    require(admission->statistics().outstanding==0,"Uncancellable failure retained admission");
}
}
int main() {
    const auto logs=fs::temp_directory_path()/("SenTwinSceneSwitchLogs-"+generate_asset_uuid());
    try {Log::init(logs,"SenTwinSceneSwitchTests",false);round_trip();faults_and_cancel();changed_input_and_irreversible_fault();published_failure_is_not_cancellable();Log::shutdown();fs::remove_all(logs);
        std::cout<<"Scene switch: A-B-A, scopes, same-ID rejection, input/UI/physics, cache reuse, commit faults passed\n";return 0;}
    catch(const std::exception& error){Log::shutdown();std::cerr<<error.what()<<'\n';return 1;}
}
