#include "runtime/DotNetHost.h"
#include "runtime/CSharpScriptRuntime.h"
#include "runtime/RuntimeBehaviorWorld.h"
#include "runtime/SceneRuntimeMutation.h"
#include "scene/Scene.h"
#include "scene/PointLightComponent.h"
#include "scene/SpotLightComponent.h"
#include "scene/TransformComponent.h"
#include "scene/SceneAuthoringSnapshot.h"
#include "scene/SceneRestoreTransaction.h"
#include "scene/LocalLightViewBuilder.h"
#include <glm/gtc/matrix_transform.hpp>
#include "editor/PlayModeIdentity.h"
#include "core/Log.h"
#include "core/ProjectContext.h"
#include "assets/AssetUuid.h"
#include <iostream>
#include <stdexcept>
#include <filesystem>

using namespace sentwin::runtime;
using namespace sentwin::scene;
namespace {
void check(bool value,const char* text) {if(!value)throw std::runtime_error(text);}
struct Sink : IRuntimeMutation {
    Scene& scene;
    explicit Sink(Scene& value):scene(value){}
    RuntimeBehaviorResult apply(const RuntimeMutationRequest& request) override {return apply_scene_runtime_mutation(scene,request,true);}
    std::optional<RuntimeLocalLightState> read_local_light(const RuntimeLocalLightIdentity& id) const override {return read_scene_runtime_light(scene,id);}
};
const GameObjectId object_id("script-light-owner");
void fixture(Scene& scene) {
    auto& object=scene.create_game_object_for_snapshot("Light",object_id,0);
    object.add_component<TransformComponent>(); object.add_component<PointLightComponent>(); object.add_component<SpotLightComponent>();
    scene.begin_play_runtime(7,31);
}
RuntimeResourcePaths host_paths() {
    RuntimeResourcePaths paths;
    paths.installation_root=std::filesystem::path(SENTWIN_TEST_EDITOR_EXECUTABLE).parent_path();
    paths.dotnet_root=SENTWIN_TEST_DOTNET_ROOT; paths.hostfxr_path=SENTWIN_TEST_HOSTFXR_PATH;
    paths.managed_assemblies_root=SENTWIN_TEST_MANAGED_ROOT;
    paths.script_host_assembly=paths.managed_assemblies_root/"SenTwin.ScriptHost.dll";
    paths.script_host_runtime_config=paths.managed_assemblies_root/"SenTwin.ScriptHost.runtimeconfig.json";
    return paths;
}
RuntimeMutationRequest edit(const RuntimeLocalLightState& state,ComponentPropertyId property,ComponentPropertyValue value) {
    RuntimeMutationRequest request;
    request.kind=RuntimeMutationRequest::Kind::SetValue; request.target_id=state.identity.object;
    request.component_type=state.identity.type; request.component_identity=state.identity.component; request.scene_scope=state.identity.scene_scope;
    request.play_session_generation=PlaySessionGeneration{state.identity.play}; request.runtime_epoch=RuntimeEpoch{state.identity.epoch};
    request.property_id=static_cast<std::uint32_t>(property); request.value=std::move(value);
    return request;
}
}
int main() try {
    const auto root=std::filesystem::temp_directory_path()/("SenTwinLightScript-"+generate_asset_uuid());
    std::filesystem::create_directories(root);
    struct Cleanup { std::filesystem::path root; ~Cleanup(){Log::shutdown();std::error_code e;std::filesystem::remove_all(root,e);} } cleanup{root};
    Log::init(root,"SenTwinLocalLightScriptTests",false);
    Scene scene; fixture(scene); Sink sink(scene);
    RuntimeBehaviorWorld world; RuntimeBehaviorRegistry registry;
    const RuntimeBehaviorWorldIdentity scope{"light-project",{"light-scene"},PlaySessionGeneration{31},RuntimeEpoch{7}};
    check(world.initialize(scene,registry,scope,sink).success(),"production World fixture");
    const auto bind=[&](ComponentType type){return *world.read_local_light({object_id,type});};
    auto point=bind(ComponentType::PointLight), spot=bind(ComponentType::SpotLight);
    const auto generation=scene.local_lighting_generation();
    check(sink.apply(edit(point,ComponentPropertyId::PointLightIntensity,1.f)).success() &&
        scene.local_lighting_generation()==generation,"unchanged native write must not advance generation");
    check(scene.set_runtime_game_object_active(object_id,false) && world.read_local_light(point.identity).has_value(),
        "disabled owner retains stable component reference, not a second light Active flag");
    check(std::none_of(scene.extract_render_data().local_lights.begin(),scene.extract_render_data().local_lights.end(),
        [](const auto& light){return light.active;}),"disabled owner removes both contributions from rendering");
    check(scene.set_runtime_game_object_active(object_id,true),"re-enable fixture");
    const auto enabled_generation=scene.local_lighting_generation();
    check(!apply_scene_runtime_mutation(scene,edit(point,ComponentPropertyId::PointLightIntensity,2.f),false).success() &&
        scene.local_lighting_generation()==enabled_generation,"callback edit gate cannot be bypassed");
    auto unbound=edit(point,ComponentPropertyId::PointLightIntensity,2.f);unbound.component_identity=0;
    check(!sink.apply(unbound).success(),"unbound mutation rejected");
    auto expired=edit(point,ComponentPropertyId::PointLightIntensity,2.f);expired.runtime_epoch=RuntimeEpoch{8};
    check(!sink.apply(expired).success(),"old epoch rejected at apply");
    // Queue a valid edit, replace the component before commit: new component is
    // not modified by the old identity, even though GameObjectId is unchanged.
    check(world.apply(edit(point,ComponentPropertyId::PointLightIntensity,8.f)).success(),"queue fixture");
    check(scene.remove_component(object_id,ComponentType::PointLight).success() &&
        scene.add_component(object_id,ComponentType::PointLight).success(),"replace component fixture");
    check(!world.commit_pending_mutations(scene,registry).success() &&
        scene.game_object(object_id)->component<PointLightComponent>()->data().intensity==1,"deferred stale component cannot write replacement");
    const auto fresh_point=bind(ComponentType::PointLight);
    auto later=edit(fresh_point,ComponentPropertyId::PointLightRange,13.f);later.sequence=102;
    auto earlier=edit(fresh_point,ComponentPropertyId::PointLightRange,11.f);earlier.sequence=101;
    check(world.apply(later).success() && world.apply(earlier).success() &&
        world.read_local_light(fresh_point.identity)->data.range==13 && world.commit_pending_mutations(scene,registry).success() &&
        scene.game_object(object_id)->component<PointLightComponent>()->data().range==13,
        "queued light reads and commit use the same stable explicit sequence order");
    DotNetHost host;
    const auto initialized=host.initialize(host_paths());
    check(initialized.success(),initialized.diagnostic.c_str());
    auto scripts=host.create_script_host();
    auto loaded=scripts->load_module(SENTWIN_TEST_SCRIPT_ASSEMBLY,81);
    check(loaded.success(),loaded.diagnostic.c_str());
    RuntimeBehaviorContext context{scope.project_uuid,scope.scene_identity,scope.play_session_generation,scope.runtime_epoch,
        object_id,.02f,.02f,{},&world};
    auto input=std::make_shared<InputActionSnapshot>(); input->project_uuid=scope.project_uuid;
    input->play_session_generation=31; input->input_generation=1; input->frame_sequence=1; input->action_asset_generation=1;
    context.input=input;
    ScriptComponent component;
    const auto instance=scripts->create_instance("tests.local-light-native",component,context,81);
    check(instance.success(),instance.diagnostic.c_str());
    const auto invoke=[&] {
        const auto result=scripts->invoke(instance.handle,ScriptLifecycleCallback::Update,context);
        check(result.success(),result.diagnostic.c_str());
    };
    const auto* light_storage=scene.extract_render_data().local_lights.data();
    const auto before=scene.local_lighting_generation();
    const auto queued_before=world.statistics().queued_mutations;
    invoke();
    check(scene.local_lighting_generation()==before,"managed setters must remain deferred");
    check(world.statistics().queued_mutations==queued_before+19,"nine lighting + ten shadow writes; duplicate/invalid writes must not enqueue mutations");
    check(world.commit_pending_mutations(scene,registry).success(),"real managed mutation commit");
    check(scene.game_object(object_id)->component<PointLightComponent>()->data().intensity==4 &&
        scene.game_object(object_id)->component<SpotLightComponent>()->data().outer_spot_angle==70 &&
        scene.game_object(object_id)->component<SpotLightComponent>()->data().inner_spot_angle==25,"real bridge changed original native fields");
    const auto settled=scene.local_lighting_generation();
    point=bind(ComponentType::PointLight);
    check(sink.apply(edit(point,ComponentPropertyId::PointLightIntensity,4.f)).success() &&
        scene.local_lighting_generation()==settled,"committed no-op has no derived invalidation");
    const auto& render=scene.extract_render_data();
    check(render.local_lights.size()==2 && render.local_lighting_generation==settled && render.local_lights.data()==light_storage &&
        render.local_lights[0].light.color==glm::vec3(1,0,0) && render.local_lights[0].light.intensity==4 &&
        render.local_lights[0].light.range==12 && render.local_lights[1].light.color==glm::vec3(0,0,1) &&
        render.local_lights[1].light.intensity==3 && render.local_lights[1].spot_angles==glm::vec2(25,70) &&
        render.local_lights[0].light.shadow.cast_shadows && render.local_lights[0].light.shadow.resolution==256 &&
        render.local_lights[1].light.shadow.cast_shadows && render.local_lights[1].light.shadow.resolution==512,
        "managed writes patch shared renderer values without rebuilding the light vector");
    LocalLightViewBuilder scene_view,game_view;
    auto projection=glm::perspective(glm::radians(60.f),1.f,.1f,100.f);projection[1][1]*=-1;
    const auto scene_lights=scene_view.build(render.local_lights,render.extraction_scope,render.local_lighting_generation,
        {projection,{},64,64,true});
    const auto game_lights=game_view.build(render.local_lights,render.extraction_scope,render.local_lighting_generation,
        {projection*glm::translate(glm::mat4(1),glm::vec3(-1000,0,0)),{1000,0,0},64,64,true});
    check(scene_lights.header.x==2 && scene_lights.lights[0].color_intensity.w==4 &&
        scene_lights.lights[1].cone_type.y==1 && game_lights.header.x==0,"managed-derived values retain per-view culling/packing isolation");
    check(scene.remove_component(object_id,ComponentType::PointLight).success() &&
        scene.add_component(object_id,ComponentType::PointLight).success(),"native removal during managed session");
    invoke();
    Scene replacement; fixture(replacement); Sink replacement_sink(replacement); RuntimeBehaviorWorld replacement_world;
    check(replacement_world.initialize(replacement,registry,scope,replacement_sink).success(),"same scope labels in a new Scene");
    context.runtime_mutation=&replacement_world; invoke();
    replacement.begin_stop_runtime(8); invoke();
    scripts->release_instance(instance.handle);
    const auto unloaded=scripts->unload_module(81);
    check(unloaded.success && unloaded.load_context_collected,"light refs retain no native component/module ownership");
    replacement_world.stop(replacement); world.stop(scene); host.shutdown();
    // Authoring baseline survives runtime mutation and restore (not an Editor command).
    Scene authored;
    auto project=sentwin::core::ProjectContext::legacy_development(root/"Project","Light Runtime","light-runtime-project");
    check(project.ensure_writable_directories(),"authoring project fixture");
    authored.set_project_context(project); authored.initialize_asset_manager();
    auto saved=authored.make_game_object_snapshot(GameObjectSnapshotKind::SpotLight);
    check(authored.restore_game_object_snapshot(saved),"authoring fixture");
    check(authored.add_component(saved.id,ComponentType::PointLight).success(),"Point authoring fixture");
    SceneAuthoringSnapshot baseline;check(capture_authoring_snapshot(authored,baseline).success(),"capture original author state");
    authored.begin_play_runtime(1,1);
    const auto runtime=read_scene_runtime_light(authored,{saved.id,ComponentType::SpotLight});check(bool(runtime),"authoring runtime bind");
    check(apply_scene_runtime_mutation(authored,edit(*runtime,ComponentPropertyId::SpotLightAngles,glm::vec2(45,60)),true).success(),"runtime authoring copy mutation");
    const auto runtime_point=read_scene_runtime_light(authored,{saved.id,ComponentType::PointLight});
    check(runtime_point && apply_scene_runtime_mutation(authored,edit(*runtime_point,ComponentPropertyId::PointLightIntensity,7.f),true).success(),
        "Point runtime mutation before Stop");
    sentwin::editor::PlayIdentityModel identities;
    check(identities.begin_authoring_scope({"light-authoring"}).success() && identities.begin_play_session().success() &&
        identities.begin_exit_play().success(),"Stop restore identity fixture");
    SceneRestoreTransaction restore(authored,identities);
    check(restore.prepare(baseline).success() && restore.commit().success() && restore.finalize().success() &&
        authored.game_object(saved.id)->component<SpotLightComponent>()->data()==SpotLightData{} &&
        authored.game_object(saved.id)->component<PointLightComponent>()->data()==PointLightData{},"Stop restores both author light configurations");
    check(!read_scene_runtime_light(authored,runtime->identity),"restored components cannot reuse old runtime token");
    std::cout << "Local-light Native/Managed identity, queue, validation, scope, generation and renderer publication passed\n";
    return 0;
} catch(const std::exception& error) {std::cerr<<error.what()<<'\n';return 1;}
