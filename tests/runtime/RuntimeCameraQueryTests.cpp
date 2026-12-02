#include "runtime/SceneCameraQuery.h"
#include "runtime/CameraQueryBridge.h"
#include "runtime/RuntimeBehavior.h"
#include "scene/Scene.h"
#include "scene/CameraComponent.h"
#include "scene/TransformComponent.h"
#include "../math/QueryTestChecks.h"
#include <cstring>
#include <iostream>
#include <limits>

int run_runtime_camera_query_tests() {
    using namespace sentwin::runtime; using namespace sentwin::math; using namespace sentwin::tests;
    struct Mutation : IRuntimeMutation {RuntimeBehaviorResult apply(const RuntimeMutationRequest&) override {return {};}} mutation;
    try {
        Scene scene; scene.initialize_asset_manager();
        auto& object=scene.create_game_object("Query Camera");const auto id=object.id();
        object.add_component<TransformComponent>();object.add_component<CameraComponent>();scene.game_camera().game_object_id=id;
        scene.update(0);
        const CameraQueryScope scope{"camera-project",{"camera-scene"},PlaySessionGeneration{31},RuntimeEpoch{7}};
        SceneCameraQuery provider(scene,scope,{1920,960},true);
        const auto frame=provider.read(scope);check(frame.success(),"actual Scene camera provider");
        const auto token=frame.value->identity;
        check(provider.read(scope,&token).success(),"stable identity resolves each call");
        check(viewport_ray(frame.value->projection,{{.5f,.5f}}).success(),"provider publishes validated derived projection");
        for (int i=0;i<20;++i) check(provider.read(scope,&token).success(),"cached frame lookup");
        check(provider.matrix_preparation_count()==1,"unchanged source prepares/inverts once per dispatch");
        object.component<TransformComponent>()->local_scale()={0,1,1};scene.update(0);
        check(!provider.read(scope,&token),"invalid source transform cannot use decomposition fallback");
        object.component<TransformComponent>()->local_scale()={1,1,1};scene.update(0);
        auto wrong=scope;wrong.project_uuid="new-project";
        check(provider.read(wrong,&token).status==QueryStatus::ScopeExpired,"project identity isolation");
        wrong=scope;wrong.scene={"new-scene"};check(!provider.read(wrong,&token),"scene identity isolation");
        wrong=scope;wrong.epoch=RuntimeEpoch{8};check(!provider.read(wrong,&token),"runtime generation isolation");
        auto new_play=scope;new_play.play=PlaySessionGeneration{32};
        check(SceneCameraQuery(scene,new_play,{1920,960},true).read(new_play,&token).status==QueryStatus::ScopeExpired,"old Play token rejected");
        check(SceneCameraQuery(scene,scope,{1920,960},false).read(scope).status==QueryStatus::ViewUnavailable,"headless/unready view fails");
        RuntimeBehaviorContext context{scope.project_uuid,scope.scene,scope.play,scope.epoch,id,0,0,{},&mutation};
        context.camera_query=&provider;
        auto input=std::make_shared<InputActionSnapshot>();
        input->project_uuid=scope.project_uuid;input->play_session_generation=scope.play.value();
        input->input_generation=1;input->action_asset_generation=1;
        input->pointer_screen_valid=true;input->pointer_screen_position={960,480};input->pointer_screen_extent={1920,960};
        context.input=input;
        SenTwinCoordinateRequest q{};q.Size=sizeof(q);q.AbiVersion=SENTWIN_MANAGED_BRIDGE_ABI_VERSION;
        SenTwinCoordinateResponse out{};execute_camera_query(context,q,out);
        check(out.Status==0 && out.Width==1920,"bridge binds actual presented camera");
        q.Camera=out.Camera;q.Operation=6;q.X=960;q.Y=480;
        execute_camera_query(context,q,out);check(out.Status==0,"bridge screen ray");
        close(glm::length(glm::vec3(out.DX,out.DY,out.DZ)),1,"native bridge normalized direction");
        q.X=-1;execute_camera_query(context,q,out);check(out.Status==unsigned(QueryStatus::OutsideImage),"bridge black bars/outside fail");
        q.Operation=7;execute_camera_query(context,q,out);check(out.Status==0 && out.X==960,"uses existing immutable input pointer");
        input->pointer_screen_extent={800,600};execute_camera_query(context,q,out);
        check(out.Status==unsigned(QueryStatus::ViewUnavailable),"resize mapping cannot pair with wrong RT");
        q.Operation=2;q.Depth=std::numeric_limits<float>::quiet_NaN();execute_camera_query(context,q,out);
        check(out.Status==unsigned(QueryStatus::InvalidDepth) && out.X==0,"invalid depth has no stale result");
        q.Operation=8;q.X=0;q.Y=5;q.Z=0;q.DX=0;q.DY=-2;q.DZ=0;q.NY=4;q.PlaneOffset=0;
        execute_camera_query(context,q,out);check(out.Status==0 && out.Distance==5,"plane bridge accepts nonunit normal");
        q.Operation=6;q.X=960;q.Y=480;
        const auto before=scene.content_generation();
        const auto preparations=provider.matrix_preparation_count();
        for(int i=0;i<5;++i)execute_camera_query(context,q,out);
        check(scene.content_generation()==before,"read queries do not mutate Scene/Revision");
        check(provider.matrix_preparation_count()==preparations,"C# query sequence reuses prepared projection");
        scene.begin_play_runtime(scope.epoch.value(),scope.play.value());
        Transform display; display.position={3,4,5};
        const auto camera_generation=scene.camera_generation();
        check(scene.set_runtime_render_pose(id,display.matrix()),"existing published render pose path");
        check(scene.camera_generation()==camera_generation,"render-only pose changes published data without a camera generation bump");
        const auto displayed=provider.read(scope,&token);check(displayed.success(),"changed render-only snapshot remains queryable");
        check(provider.matrix_preparation_count()==preparations+1,"render-only change invalidates cache without a camera generation bump");
        close(glm::vec3(glm::inverse(displayed.value->projection.view_matrix())[3]),display.position,"uses render snapshot, not stale source transform");
        auto* camera_component=object.component<CameraComponent>();camera_component->set_field_of_view_degrees(70);
        scene.notify_component_changed(id,ComponentType::Camera,sentwin::scene::ComponentPropertyChangeImpact::RenderData);scene.update(0);
        check(provider.read(scope,&token).success() && provider.matrix_preparation_count()==preparations+2,
            "lens publication invalidates query cache");
        check(scene.remove_component(id,ComponentType::Camera).success(),"remove camera component");
        check(provider.read(scope,&token).status==QueryStatus::CameraMissing,"removed camera rejected");
        auto& replacement=scene.create_game_object("replacement");replacement.add_component<TransformComponent>();replacement.add_component<CameraComponent>();
        scene.game_camera().game_object_id=replacement.id();scene.update(0);
        check(!provider.read(scope,&token),"old ID never silently switches to new camera");
        const auto replacement_frame=provider.read(scope);check(replacement_frame.success(),"replacement binds explicitly");
        const auto replacement_id=replacement.id();
        check(scene.remove_game_object_for_command(replacement_id),"delete camera through existing command target path");
        check(provider.read(scope,&replacement_frame.value->identity).status==QueryStatus::CameraMissing,"deleted camera object rejected");
        Scene next;next.initialize_asset_manager();auto& same=next.create_game_object_for_snapshot("same ID",id,0);
        same.add_component<TransformComponent>();same.add_component<CameraComponent>();next.game_camera().game_object_id=id;next.update(0);
        check(SceneCameraQuery(next,scope,{1920,960},true).read(scope,&token).status==QueryStatus::ScopeExpired,
            "same ID in a different Scene lifetime cannot use old token");
        context.camera_query=nullptr;execute_camera_query(context,q,out);
        check(out.Status==unsigned(QueryStatus::ViewUnavailable),"Stop detaches provider");
        context.runtime_mutation=nullptr;execute_camera_query(context,q,out);
        check(out.Status==unsigned(QueryStatus::ScopeExpired),"outside active runtime fails");
        next.begin_play_runtime(scope.epoch.value(),scope.play.value());
        SceneCameraQuery stopping(next,scope,{1920,960},true);
        const auto stopping_frame=stopping.read(scope);check(stopping_frame.success(),"cache before Stop");
        next.begin_stop_runtime(scope.epoch.value()+1);
        check(stopping.read(scope,&stopping_frame.value->identity).status==QueryStatus::ScopeExpired,
            "Stop rejects already prepared frame even before host unbind");
        std::cout<<"Runtime camera stable scope and bridge contract passed\n";return 0;
    } catch(const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
}
