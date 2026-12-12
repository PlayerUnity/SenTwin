#include "scene/PointLightComponent.h"
#include "scene/SpotLightComponent.h"
#include "scene/TransformComponent.h"
#include <glm/gtc/matrix_transform.hpp>
#include "scene/LocalLightSerialization.h"
#include "scene/SceneAuthoringSnapshot.h"
#include "scene/SceneRestoreTransaction.h"
#include "scene/PrefabOverrideService.h"
#include "scene/PrefabInstanceSyncService.h"
#include "editor/PlayModeIdentity.h"
#include "editor/ComponentPropertyCommand.h"
#include "editor/AddComponentCommand.h"
#include "editor/RemoveComponentCommand.h"
#include "editor/InspectorPropertyEditCoordinator.h"
#include "editor/LocalLightComponentDrawer.h"
#include "editor/EditorI18n.h"
#include "editor/EditorTheme.h"
#include <imgui_internal.h>
#include "editor/ComponentDescriptorRegistry.h"
#include "editor/InspectorComponentMenu.h"
#include "../editor/HierarchyTestTarget.h"
#include "scene/ComponentPropertyRegistry.h"
#include "scene/PrefabInstantiationService.h"
#include "assets/AssetUuid.h"
#include <filesystem>
#include <fstream>
#include <limits>
#include <array>
#include <algorithm>
#include <chrono>
#include <iomanip>
#include "scene/LocalLightViewBuilder.h"

namespace {
using namespace sentwin::scene;
using namespace sentwin::editor;
void check(bool ok, const char* why) { if (!ok) throw std::runtime_error(why); }
struct Target final : sentwin::tests::HierarchyTestTarget, IComponentPropertyCommandTargetResolver,
    IAddComponentCommandTargetResolver, IRemoveComponentCommandTargetResolver {
    EditorCommandResult capture_component_for_command(const GameObjectId& id, ComponentType type,
        ComponentSnapshot& snapshot) const override {
        const auto* object=scene.game_object(id);
        const auto* component=object?object->component(type):nullptr;
        auto captured=component?capture_component_snapshot(*component):std::nullopt;
        if(!captured)return EditorCommandResult::failed("component missing");
        snapshot=*captured;return EditorCommandResult::ok();
    }
    EditorCommandResult add_component_for_command(const GameObjectId& id, ComponentType type,
        ComponentSnapshot& snapshot) override {
        if(!scene.add_component(id,type).success())return EditorCommandResult::failed("component add failed");
        return capture_component_for_command(id,type,snapshot);
    }
    EditorCommandResult remove_component_for_command(const GameObjectId& id, ComponentType type) override {
        return scene.remove_component(id,type).success()?EditorCommandResult::ok():EditorCommandResult::failed("component remove failed");
    }
    EditorCommandResult restore_component_for_command(const GameObjectId& id, const ComponentSnapshot& snapshot) override {
        return scene.restore_component(id,snapshot).success()?EditorCommandResult::ok():EditorCommandResult::failed("component restore failed");
    }
    EditorCommandResult validate_component_property(const GameObjectId& id, ComponentType type,
        ComponentPropertyId property, const ComponentPropertyValue& value) const override {
        auto result = validate_property_value(scene, id, type, property, value);
        return result.success ? EditorCommandResult::ok() : EditorCommandResult::failed(result.error);
    }
    EditorCommandResult write_component_property(const GameObjectId& id, ComponentType type,
        ComponentPropertyId property, const ComponentPropertyValue& value) override {
        auto result = write_property(scene, id, type, property, value);
        return result.success ? EditorCommandResult::ok() : EditorCommandResult::failed(result.error);
    }
};
struct Directory {
    std::filesystem::path root = std::filesystem::temp_directory_path() / ("SenTwinLocalLights-" + generate_asset_uuid());
    Directory() { std::filesystem::create_directories(root); }
    ~Directory() { std::error_code error; std::filesystem::remove_all(root, error); }
};
void data_tests() {
    static_assert(static_cast<int>(ComponentType::DirectionalLight) == 5);
    static_assert(static_cast<int>(ComponentType::UIInputField) == 17);
    static_assert(static_cast<unsigned>(ComponentStableTypeId::DirectionalLight) == 0x00050001);
    static_assert(static_cast<unsigned>(ComponentStableTypeId::PointLight) == 0x00110001);
    PointLightComponent point; SpotLightComponent spot;
    check(point.data() == PointLightData{} && spot.data() == SpotLightData{}, "local light defaults");
    for (float bad : {-1.f, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()}) {
        auto p = point.data(); p.intensity = bad;
        check(!point.set_data(p) && point.data() == PointLightData{}, "reject invalid intensity atomically");
        p = point.data(); p.range = bad;
        check(!point.set_data(p), "reject invalid range");
        p = point.data(); p.color.x = bad;
        check(!point.set_data(p), "reject invalid color");
        auto s = spot.data(); s.inner_spot_angle = bad;
        check(!spot.set_data(s), "reject invalid cone angle");
        s = spot.data(); s.outer_spot_angle = bad; check(!spot.set_data(s), "reject invalid outer angle");
        s = spot.data(); s.intensity = bad; check(!spot.set_data(s), "reject invalid Spot intensity");
        s = spot.data(); s.range = bad; check(!spot.set_data(s), "reject invalid Spot range");
    }
    auto p = point.data(); p.range = 0; check(!point.set_data(p), "zero range");
    p.range = .0005f; check(!point.set_data(p), "range below minimum");
    p.range = 100001.f; check(!point.set_data(p), "range above maximum");
    p = point.data(); p.intensity = 10001.f; check(!point.set_data(p), "intensity above maximum");
    p = point.data(); p.color.y = 1.1f; check(!point.set_data(p), "color above maximum");
    auto s = spot.data(); s.inner_spot_angle = 31; check(!spot.set_data(s), "inner must not exceed outer");
    s.inner_spot_angle = s.outer_spot_angle = 30;
    check(spot.set_data(s) && hard_spot_edge(spot.data()), "equal cone angles have hard-edge semantics");
    s.inner_spot_angle = 0; s.outer_spot_angle = .1f; check(spot.set_data(s), "minimum cone boundary");
    s.inner_spot_angle = s.outer_spot_angle = 175; check(spot.set_data(s), "maximum cone boundary");
    s.outer_spot_angle = 180; check(!spot.set_data(s), "invalid outer angle");
    auto json = local_light_to_json(point.data()); json["range"] = 0;
    bool rejected = false;
    try { (void)local_light_from_json<PointLightData>(json); } catch (...) { rejected = true; }
    check(rejected, "serialized values share component validation");
    json = local_light_to_json(point.data()); json["data_version"] = 1.5;
    rejected = false;
    try { (void)local_light_from_json<PointLightData>(json); } catch (...) { rejected = true; }
    check(rejected, "non-integral data version must not be truncated");
    check(!PointLightData{}.shadow.cast_shadows && !SpotLightData{}.shadow.cast_shadows,"local shadows default off");
    auto legacy=local_light_to_json(SpotLightData{});legacy["data_version"]=1;legacy.erase("shadow");
    check(!local_light_from_json<SpotLightData>(legacy).shadow.cast_shadows,"old local light stays unshadowed");
    auto shadow=PointLightData{};shadow.shadow={true,.6f,.003f,.04f,256};
    check(local_light_from_json<PointLightData>(local_light_to_json(shadow))==shadow,"all shadow fields roundtrip");
    for(auto invalid:{-1.f,1.1f,std::numeric_limits<float>::infinity()}) {
        auto bad=shadow;bad.shadow.strength=invalid;check(!point.set_data(bad),"invalid shadow strength rejected");
    }
    for(auto field:{"strength","depth_bias","normal_bias","resolution","cast_shadows"}) {
        auto bad=local_light_to_json(shadow);bad["shadow"].erase(field);bool refused=false;
        try{(void)local_light_from_json<PointLightData>(bad);}catch(...){refused=true;}check(refused,"v2 missing required shadow field rejected");
    }
    auto clone = spot.clone();
    check(dynamic_cast<SpotLightComponent*>(clone.get())->data() == spot.data(), "component clone");
    check(can_add_component(std::array{ComponentType::Transform}, ComponentType::PointLight).allowed(), "registered Point Light");
    check(!can_add_component(std::span<const ComponentType>{}, ComponentType::SpotLight).allowed(), "Transform dependency");
    check(can_add_component(std::array{ComponentType::Transform}, ComponentType::SpotLight).allowed() &&
        !can_add_component(std::array{ComponentType::Transform,ComponentType::SpotLight},ComponentType::SpotLight).allowed() &&
        !can_add_component(std::array{ComponentType::Transform,ComponentType::PointLight},ComponentType::PointLight).allowed(),
        "local Add Component entries enforce unique component kind and Transform dependency");
    const auto menu=build_inspector_component_menu(std::array{ComponentType::Transform},"light");
    for(const auto kind:{ComponentType::PointLight,ComponentType::SpotLight}) {
        const auto found=std::find_if(menu.begin(),menu.end(),[&](const auto& entry) {return entry.descriptor->component_type==kind;});
        check(found!=menu.end() && found->constraint.allowed(),"both lights discoverable in actual Add Component menu");
    }
    const auto duplicate_menu=build_inspector_component_menu(std::array{ComponentType::Transform,ComponentType::SpotLight},"Spot Light");
    check(duplicate_menu.size()==1 && !duplicate_menu[0].constraint.allowed() && duplicate_menu[0].unavailable_reason=="Already added",
        "existing Spot shows actual disabled menu constraint");
}
void scene_tests(const Directory& dir) {
    auto project=sentwin::core::ProjectContext::legacy_development(dir.root / "Project", "Local Light Fixture", "local-project");
    check(project.ensure_writable_directories(), "isolated project fixture");
    Target target; target.scene.set_project_context(project); target.scene.initialize_asset_manager();
    EditorCommandStack stack; EditorEditSession session;
    EditorCommandContext context{"local-project", "local-scene", 1, &target};
    stack.set_scope(context.command_scope());
    target.revision_enabled = true; target.revision.initialize_clean();
    HierarchyController hierarchy;
    auto point_snapshot = target.scene.make_game_object_snapshot(GameObjectSnapshotKind::PointLight);
    const auto point_id = point_snapshot.id;
    check(hierarchy.create(target.scene,target.selection,stack,context,point_snapshot).success,
        "Point creation uses original command");
    auto spot_snapshot = target.scene.make_game_object_snapshot(GameObjectSnapshotKind::SpotLight);
    const auto spot_id = spot_snapshot.id;
    check(hierarchy.create(target.scene,target.selection,stack,context,spot_snapshot).success,
        "Spot creation uses original command");
    check(stack.undo(context).success && !target.scene.game_object(spot_id) && stack.undo(context).success &&
        !target.scene.game_object(point_id) && stack.redo(context).success && target.scene.game_object(point_id) &&
        stack.redo(context).success && target.scene.game_object(spot_id), "both hierarchy create commands Undo/Redo");
    auto& scene = target.scene;
    auto primitive = scene.make_game_object_snapshot(GameObjectSnapshotKind::Primitive);
    check(scene.restore_game_object_snapshot(primitive), "primitive extraction sentinel");
    const auto apply = [&](ComponentType type, GameObjectId id, ComponentPropertyId property,
        ComponentPropertyValue value, InspectorPropertyItemEvent event) {
        return InspectorPropertyEditCoordinator::apply(scene, stack, session, context,
            {{context.command_scope(), id, type}, property, std::move(value), event}, true).command;
    };
    const auto sun_id = scene.directional_light().game_object_id;
    const auto sun_generation = scene.lighting_generation(), shadow = scene.shadow_settings_generation();
    const auto& render = scene.extract_render_data();
    const auto* proxy_storage = render.mesh_renderers.data();
    check(!render.mesh_renderers.empty(), "non-empty extraction sentinel");
    const auto generation = scene.local_lighting_generation();
    const auto history = stack.undo_count(); const auto revision = target.revision.current_state_id();
    check(apply(ComponentType::PointLight, point_id, ComponentPropertyId::PointLightIntensity, 2.f, {true,false,false,false,true}).success,
        "begin original property transaction");
    check(apply(ComponentType::PointLight, point_id, ComponentPropertyId::PointLightIntensity, 3.f, {false,false,false,false,true}).success,
        "continuous property preview");
    check(target.revision.current_state_id() == revision && stack.undo_count() == history, "preview has no revision/history");
    check(apply(ComponentType::PointLight, point_id, ComponentPropertyId::PointLightIntensity, 3.f, {false,true}).success,
        "finish property gesture");
    check(stack.undo_count() == history+1 && target.revision.current_state_id() != revision, "one history/revision per gesture");
    check(scene.local_lighting_generation() > generation && scene.lighting_generation() == sun_generation &&
        scene.shadow_settings_generation() == shadow && scene.directional_light().game_object_id == sun_id,
        "local notification never reselects or invalidates directional light");
    check(scene.extract_render_data().mesh_renderers.data() == proxy_storage &&
        scene.extract_render_data().local_lighting_generation == scene.local_lighting_generation(),
        "property edits patch metadata without rebuilding RenderProxy vector");
    const auto& published_lights=scene.extract_render_data().local_lights;
    check(published_lights.size() == 2 &&
        std::any_of(published_lights.begin(),published_lights.end(),[&](const auto& light) {
            return light.game_object_id==point_id && light.kind==LocalLightKind::Point && light.light.intensity==3;
        }) && std::any_of(published_lights.begin(),published_lights.end(),[&](const auto& light) {
            return light.game_object_id==spot_id && light.kind==LocalLightKind::Spot;
        }), "Point and Spot publish through the same value snapshot");
    check(stack.undo(context).success && scene.game_object(point_id)->component<PointLightComponent>()->data().intensity == 1 &&
        stack.redo(context).success, "property Undo/Redo");
    struct PropertyCase { ComponentType type; GameObjectId id; ComponentPropertyId property; ComponentPropertyValue value; };
    const PropertyCase cases[]{
        {ComponentType::PointLight, point_id, ComponentPropertyId::PointLightColor, glm::vec3(.2f,.3f,.4f)},
        {ComponentType::PointLight, point_id, ComponentPropertyId::PointLightRange, 12.f},
        {ComponentType::SpotLight, spot_id, ComponentPropertyId::SpotLightColor, glm::vec3(.4f,.3f,.2f)},
        {ComponentType::SpotLight, spot_id, ComponentPropertyId::SpotLightIntensity, 4.f},
        {ComponentType::SpotLight, spot_id, ComponentPropertyId::SpotLightRange, 15.f},
        {ComponentType::PointLight,point_id,ComponentPropertyId::PointLightCastShadows,true},
        {ComponentType::PointLight,point_id,ComponentPropertyId::PointLightShadowStrength,.4f},
        {ComponentType::PointLight,point_id,ComponentPropertyId::PointLightShadowBias,.003f},
        {ComponentType::PointLight,point_id,ComponentPropertyId::PointLightShadowNormalBias,.03f},
        {ComponentType::PointLight,point_id,ComponentPropertyId::PointLightShadowResolution,std::uint32_t(256)},
        {ComponentType::SpotLight,spot_id,ComponentPropertyId::SpotLightCastShadows,true},
        {ComponentType::SpotLight,spot_id,ComponentPropertyId::SpotLightShadowStrength,.6f},
        {ComponentType::SpotLight,spot_id,ComponentPropertyId::SpotLightShadowBias,.004f},
        {ComponentType::SpotLight,spot_id,ComponentPropertyId::SpotLightShadowNormalBias,.04f},
        {ComponentType::SpotLight,spot_id,ComponentPropertyId::SpotLightShadowResolution,std::uint32_t(512)}};
    for (const auto& c : cases) {
        const auto history=stack.undo_count();
        const auto before = read_property(scene, c.id, c.type, c.property);
        check(before.success && before.value && apply(c.type,c.id,c.property,c.value,{true,false,false,false,true}).success &&
            apply(c.type,c.id,c.property,c.value,{false,true}).success && stack.undo_count()==history+1, "all local properties use one command");
        check(stack.undo(context).success && component_property_values_equal(*read_property(scene,c.id,c.type,c.property).value,*before.value) &&
            stack.redo(context).success && component_property_values_equal(*read_property(scene,c.id,c.type,c.property).value,c.value),
            "all local property Undo/Redo");
        check(stack.undo(context).success, "restore case fixture");
    }
    const auto unchanged_history = stack.undo_count(), unchanged_generation = scene.local_lighting_generation();
    check(apply(ComponentType::PointLight,point_id,ComponentPropertyId::PointLightIntensity,3.f,{true}).success &&
        apply(ComponentType::PointLight,point_id,ComponentPropertyId::PointLightIntensity,3.f,{false,true}).success &&
        stack.undo_count()==unchanged_history && scene.local_lighting_generation()==unchanged_generation,
        "no-change gesture has no history or light invalidation");
    check(apply(ComponentType::PointLight,point_id,ComponentPropertyId::PointLightIntensity,6.f,{true,false,false,false,true}).success &&
        apply(ComponentType::PointLight,point_id,ComponentPropertyId::PointLightIntensity,6.f,{false,false,false,true}).success &&
        scene.game_object(point_id)->component<PointLightComponent>()->data().intensity==3, "Escape restores local preview");
    const auto angles_history = stack.undo_count();
    check(apply(ComponentType::SpotLight, spot_id, ComponentPropertyId::SpotLightAngles, glm::vec2(45,45), {true,false,false,false,true}).success &&
        apply(ComponentType::SpotLight, spot_id, ComponentPropertyId::SpotLightAngles, glm::vec2(45,45), {false,true}).success,
        "atomic hard cone command");
    check(stack.undo_count() == angles_history+1 && stack.undo(context).success &&
        scene.game_object(spot_id)->component<SpotLightComponent>()->data() == SpotLightData{} && stack.redo(context).success,
        "both cone angles Undo/Redo together");
    const auto shadow_history=stack.undo_count();
    check(apply(ComponentType::SpotLight,spot_id,ComponentPropertyId::SpotLightShadowStrength,.7f,{true,false,false,false,true}).success &&
        apply(ComponentType::SpotLight,spot_id,ComponentPropertyId::SpotLightShadowStrength,.8f,{false,false,false,false,true}).success &&
        apply(ComponentType::SpotLight,spot_id,ComponentPropertyId::SpotLightShadowStrength,.9f,{false,true}).success &&
        stack.undo_count()==shadow_history+1 && stack.undo(context).success,"continuous shadow editing has one history");
    check(write_property(scene,spot_id,ComponentType::SpotLight,ComponentPropertyId::SpotLightCastShadows,true).success &&
        write_property(scene,spot_id,ComponentType::SpotLight,ComponentPropertyId::SpotLightShadowBias,.003f).success &&
        write_property(scene,spot_id,ComponentType::SpotLight,ComponentPropertyId::SpotLightShadowResolution,std::uint32_t(512)).success,"nondefault shadow save fixture");
    const auto valid = scene.game_object(spot_id)->component<SpotLightComponent>()->data();
    const auto inspector=InspectorPropertyEditCoordinator::read_spot_light(scene,{context.command_scope(),spot_id,ComponentType::SpotLight},context.command_scope());
    check(inspector && *inspector==valid,"Inspector coordinator reads actual shadow values rather than defaults");
    check(!apply(ComponentType::SpotLight, spot_id, ComponentPropertyId::SpotLightAngles, glm::vec2(60,30),
        {true,false,false,false,true}).success && !session.active() &&
        scene.game_object(spot_id)->component<SpotLightComponent>()->data() == valid, "invalid cone transaction rejects without partial state");
    auto stale = context; stale.scene_generation = 2;
    auto command = [&] { return std::make_unique<ComponentPropertyCommand>(context.project_id, context.scene_id, 1,
        point_id, ComponentType::PointLight, ComponentPropertyId::PointLightRange, 10.f, 20.f); };
    check(!stack.execute(command(), stale).success, "old Scene scope cannot modify object");
    stale = context; stale.project_id = "other-project";
    check(!stack.execute(command(), stale).success && scene.game_object(point_id)->component<PointLightComponent>()->data().range == 10,
        "Project scope isolation");
    Target replacement; replacement.scene.set_project_context(project); replacement.scene.initialize_asset_manager();
    check(replacement.scene.restore_game_object_snapshot(point_snapshot), "same ID in replacement Scene");
    EditorCommandContext replacement_context{context.project_id,context.scene_id,2,&replacement};
    EditorCommandStack replacement_stack; replacement_stack.set_scope(replacement_context.command_scope());
    check(!replacement_stack.execute(command(),replacement_context).success &&
        replacement.scene.game_object(point_id)->component<PointLightComponent>()->data().range==10,
        "old scope cannot write same ID in new Scene");
    stack.set_scope(context.command_scope());
    auto& parent = scene.create_game_object("Light Parent"); const auto parent_id = parent.id();
    parent.add_component<TransformComponent>();
    auto& component_object=scene.create_game_object("Component command target");
    component_object.add_component<TransformComponent>();
    const auto component_target=component_object.id();
    check(stack.execute(std::make_unique<AddComponentCommand>(context.project_id,context.scene_id,1,component_target,ComponentType::PointLight),context).success &&
        scene.game_object(component_target)->component<PointLightComponent>() && stack.undo(context).success &&
        !scene.game_object(component_target)->component<PointLightComponent>() && stack.redo(context).success,
        "original component Add/Undo/Redo path");
    check(stack.execute(std::make_unique<RemoveComponentCommand>(context.project_id,context.scene_id,1,component_target,ComponentType::PointLight),context).success &&
        !scene.game_object(component_target)->component<PointLightComponent>() && stack.undo(context).success &&
        scene.game_object(component_target)->component<PointLightComponent>(), "original component Remove/Undo path");
    check(scene.set_game_object_parent(point_id, parent_id), "light hierarchy");
    const auto active_generation = scene.local_lighting_generation();
    parent.set_active(false); scene.notify_game_object_changed(parent_id);
    check(!scene.game_object_active_in_hierarchy(point_id) && scene.local_lighting_generation() > active_generation,
        "parent Active is sole effective state and advances local generation");
    const auto& inactive_lights = scene.extract_render_data().local_lights;
    check(std::any_of(inactive_lights.begin(),inactive_lights.end(),[&](const auto& light) {
        return light.game_object_id==point_id && !light.active;
    }), "published ancestor Active matches component object");
    parent.set_active(true); scene.notify_game_object_changed(parent_id);
    check(scene.game_object_active_in_hierarchy(point_id), "parent reactivation");
    const auto file = dir.root / "lights.scene";
    check(scene.save_to_file(file), "save local components");
    Scene reopened; reopened.set_project_context(project); reopened.initialize_asset_manager();
    check(reopened.load_from_file(file) && reopened.game_object(point_id)->component<PointLightComponent>()->data() ==
        scene.game_object(point_id)->component<PointLightComponent>()->data() &&
        reopened.game_object(spot_id)->component<SpotLightComponent>()->data() == valid, "Scene load preserves values and IDs");
    nlohmann::json saved; { std::ifstream stream(file); stream >> saved; }
    auto invalid = saved;
    for (auto& o : invalid["game_objects"]) for (auto& c : o["components"])
        if (c.value("type", "") == "SpotLight") c["range"] = 0;
    const auto invalid_file = dir.root / "invalid.scene";
    { std::ofstream stream(invalid_file); stream << invalid.dump(); }
    check(!reopened.load_from_file(invalid_file) && reopened.game_object(point_id)->component<PointLightComponent>(),
        "invalid light file rejected before replacing existing Scene");
    for (auto& o : saved["game_objects"]) {
        auto& components = o["components"];
        for (auto it=components.begin();it!=components.end();) {
            const auto type=it->value("type","");
            if(type=="PointLight"||type=="SpotLight")it=components.erase(it);else ++it;
        }
    }
    saved["version"] = 4;
    const auto old_file = dir.root / "old.scene";
    { std::ofstream stream(old_file); stream << saved.dump(); }
    Scene old_scene; old_scene.set_project_context(project); old_scene.initialize_asset_manager();
    check(old_scene.load_from_file(old_file) && old_scene.game_object(point_id) &&
        !old_scene.game_object(point_id)->component<PointLightComponent>() &&
        !old_scene.game_object(spot_id)->component<SpotLightComponent>(), "old Scene does not acquire new lights");
    const auto duplicate_history = stack.undo_count();
    auto duplicate = std::make_unique<DuplicateGameObjectCommand>(context.project_id, context.scene_id, spot_id);
    check(stack.execute(std::move(duplicate), context).success,
        "Duplicate command");
    const auto duplicate_id = target.selection.primary_id();
    check(duplicate_id != spot_id && scene.game_object(duplicate_id)->component<SpotLightComponent>()->data() == valid &&
        stack.undo_count() == duplicate_history+1 && stack.undo(context).success && !scene.game_object(duplicate_id) && stack.redo(context).success,
        "Duplicate values/Undo/Redo");
    auto removed = scene.remove_component(duplicate_id, ComponentType::SpotLight);
    check(removed.success() && removed.removed_snapshot && scene.restore_component(duplicate_id, *removed.removed_snapshot).success(),
        "component deletion snapshot restoration");
    auto deleted = std::make_unique<DeleteGameObjectCommand>(context.scene_id, duplicate_id);
    check(stack.execute(std::move(deleted), context).success &&
        !scene.game_object(duplicate_id) && stack.undo(context).success &&
        scene.game_object(duplicate_id)->component<SpotLightComponent>()->data() == valid, "Delete/Undo restores full cone");
    auto prefab = PrefabDataBuilder::build(scene, spot_id, AssetHandle{generate_asset_uuid()});
    check(prefab.success(), "build local light Prefab");
    const auto prefab_path = dir.root / "light.prefab";
    check(sentwin::assets::PrefabAssetSerializer::save(*prefab.data, prefab_path), "save Prefab");
    PrefabData loaded; check(sentwin::assets::PrefabAssetSerializer::load(prefab_path, loaded), "load Prefab");
    std::string prefab_bytes;
    check(sentwin::assets::PrefabAssetSerializer::serialize_to_utf8(loaded,prefab_bytes), "Prefab bytes");
    auto old_prefab_json=nlohmann::json::parse(prefab_bytes);
    auto& old_components=old_prefab_json["nodes"][0]["components"];
    for(auto it=old_components.begin();it!=old_components.end();)
        if(it->value("type","")=="SpotLight")it=old_components.erase(it);else ++it;
    PrefabData old_prefab;
    check(sentwin::assets::PrefabAssetSerializer::deserialize_from_utf8(old_prefab_json.dump(),old_prefab) &&
        old_prefab.nodes[0].components.size()==1, "old Prefab remains valid without introducing local lights");
    auto prepared = PrefabInstantiationService::prepare(loaded, {}, 0, std::nullopt);
    check(prepared && restore_subtree(scene, prepared->snapshot, {}, 0).success &&
        scene.game_object(prepared->snapshot.root_id)->component<SpotLightComponent>()->data() == valid, "Prefab restore");
    const auto prefab_root=prepared->snapshot.root_id;
    check(scene.attach_prefab_instance(prepared->identity,false,std::make_shared<PrefabData>(loaded),1), "Prefab identity binding");
    check(write_property(scene,prefab_root,ComponentType::SpotLight,ComponentPropertyId::SpotLightAngles,glm::vec2(5,10)).success,
        "edit Prefab cone override");
    check(write_property(scene,prefab_root,ComponentType::SpotLight,ComponentPropertyId::SpotLightShadowStrength,.7f).success,"edit Prefab shadow override");
    auto updated_prefab=loaded;
    for(auto& component : updated_prefab.nodes[0].components)
        if(auto* light=std::get_if<SpotLightSnapshot>(&component)){light->data.range=22.f;light->data.shadow.resolution=256;}
    const auto synced=PrefabInstanceSyncService::synchronize(scene,updated_prefab,2);
    const auto synced_data=scene.game_object(prefab_root)->component<SpotLightComponent>()->data();
    check(synced.success() && synced.instances_updated==1 && synced_data.range==22 &&
        synced_data.inner_spot_angle==5 && synced_data.outer_spot_angle==10 && synced_data.shadow.strength==.7f && synced_data.shadow.resolution==256,
        "Prefab refresh updates unmodified fields and preserves atomic angle override");
    auto overrides=inspect_prefab_overrides(scene,prefab_root);
    check(overrides && !overrides->entries.empty(), "Prefab override tracking includes local light properties");
    check(std::any_of(overrides->entries.begin(),overrides->entries.end(),[](const auto& e){return e.display_name=="Shadow Strength";}),"Prefab reports shadow override identity");
    auto revert=build_revert_all_prefab_snapshot(scene,*overrides);
    auto refreshed_baseline=valid; refreshed_baseline.range=22.f;refreshed_baseline.shadow.resolution=256;
    check(revert && scene.remove_game_object_for_command(prefab_root) && restore_subtree(scene,*revert,{},0).success &&
        scene.game_object(prefab_root)->component<SpotLightComponent>()->data()==refreshed_baseline, "Prefab revert preserves cone pair");
    SceneAuthoringSnapshot authoring;
    check(capture_authoring_snapshot(scene, authoring).success(), "Play authoring capture includes all local components");
    check(write_property(scene,spot_id,ComponentType::SpotLight,ComponentPropertyId::SpotLightRange,25.f).success,
        "runtime stand-in property mutation");
    PlayIdentityModel identities;
    check(identities.begin_authoring_scope({"local-scene"}).success() && identities.begin_play_session().success() &&
        identities.begin_exit_play().success(), "restore identity fixture");
    SceneRestoreTransaction restore(scene,identities);
    check(restore.prepare(authoring).success() && restore.commit().success() && restore.finalize().success() &&
        scene.game_object(spot_id)->component<SpotLightComponent>()->data()==valid,
        "Play authoring restore includes local components");
    std::cout << "Local light defaults/validation/commands/Scene/Prefab/scope/Active checks passed\n";
}

void point_publication_tests() {
    Scene scene;
    const auto cube=scene.make_game_object_snapshot(GameObjectSnapshotKind::Primitive);
    check(scene.restore_game_object_snapshot(cube),"mesh beside local light");
    const auto parent_snapshot = scene.make_game_object_snapshot(GameObjectSnapshotKind::Empty);
    const auto parent = parent_snapshot.id;
    check(scene.restore_game_object_snapshot(parent_snapshot), "parent restore");
    const auto child_snapshot = scene.make_game_object_snapshot(GameObjectSnapshotKind::PointLight, parent);
    const auto child = child_snapshot.id;
    check(scene.restore_game_object_snapshot(child_snapshot), "child light restore");
    scene.begin_play_runtime(1,1);
    Transform local; local.position = {2,0,0};
    check(scene.set_runtime_game_object_transform(child,local), "runtime child pose");
    const auto& published = scene.extract_render_data();
    const auto* storage = published.local_lights.data();
    const auto* mesh_storage=published.mesh_renderers.data();
    const auto mesh_generation=scene.mesh_renderer_generation();
    const auto scope = published.extraction_scope;
    Transform root; root.position = {5,0,0};
    root.rotation = glm::angleAxis(glm::radians(90.f),glm::vec3(0,1,0));
    root.scale = {2,3,4};
    check(scene.set_runtime_game_object_transform(parent,root), "runtime parent pose");
    auto expected = root.matrix() * local.matrix();
    check(published.local_lights.data()==storage &&
        glm::length(glm::vec3(published.local_lights[0].world_transform[3]-expected[3])) < 1.e-4f &&
        published.local_lights[0].light.range == 10, "ancestor published world pose once, range independent");
    const auto display = glm::translate(glm::mat4(1),glm::vec3(0,2,0))*root.matrix();
    check(scene.set_runtime_render_pose(parent,display) &&
        glm::length(glm::vec3(published.local_lights[0].world_transform[3]-(display*local.matrix())[3])) < 1.e-4f,
        "parent interpolated display pose updates child light");
    check(scene.set_runtime_render_pose(parent,display) &&
        glm::length(glm::vec3(published.local_lights[0].world_transform[3]-(display*local.matrix())[3])) < 1.e-4f,
        "display poses do not compound across frames");
    const auto display_light_matrix=published.local_lights[0].world_transform;
    check(write_property(scene,child,ComponentType::PointLight,ComponentPropertyId::PointLightIntensity,2.f).success &&
        published.local_lights[0].light.intensity==2 &&
        published.local_lights[0].world_transform==display_light_matrix &&
        published.mesh_renderers.data()==mesh_storage && scene.mesh_renderer_generation()==mesh_generation,
        "light configuration edits preserve the already-published interpolated pose");
    scene.game_object(parent)->component<TransformComponent>()->local_position().x += 1;
    root.position.x += 1;
    scene.update(0);
    check(published.local_lights.data()==storage &&
        glm::length(glm::vec3(published.local_lights[0].world_transform[3]-(root.matrix()*local.matrix())[3])) < 1.e-4f,
        "normal Scene transform publication patches light without full extraction");
    const auto settled_generation=scene.local_lighting_generation();
    scene.update(0);
    check(scene.local_lighting_generation()==settled_generation,
        "idle publication does not invalidate light view cache");
    auto other=scene.make_game_object_snapshot(GameObjectSnapshotKind::Empty);
    other.transform.position={-8,3,2};
    check(scene.restore_game_object_snapshot(other),"reparent light target");
    check(scene.reparent_game_object({child,other.id,0,false}).has_value(),"local-light reparent");
    const auto& reparented=scene.extract_render_data();
    const auto parent_world=scene.game_object(other.id)->component<TransformComponent>()->world_transform();
    const auto child_local=scene.game_object(child)->component<TransformComponent>()->local_transform().matrix();
    check(reparented.local_lights.size()==1 &&
        glm::length(glm::vec3(reparented.local_lights[0].world_transform[3]-(parent_world*child_local)[3]))<1.e-4f,
        "reparent republishes actual world light pose, not old ancestor");
    check(scene.reparent_game_object({child,parent,0,false}).has_value(),"reparent back for deletion");
    check(scene.remove_game_object_for_command(parent) && scene.extract_render_data().local_lights.empty(),
        "deleting parent removes light");
    Scene replacement;
    check(replacement.extract_render_data().extraction_scope != scope && replacement.extract_render_data().local_lights.empty(),
        "Scene scope isolates empty replacement");
}

void spot_publication_tests() {
    Scene scene;
    const auto root=scene.make_game_object_snapshot(GameObjectSnapshotKind::Empty);
    check(scene.restore_game_object_snapshot(root),"spot parent fixture");
    const auto snapshot=scene.make_game_object_snapshot(GameObjectSnapshotKind::SpotLight,root.id);
    check(scene.restore_game_object_snapshot(snapshot) && scene.add_component(snapshot.id,ComponentType::PointLight).success(),
        "Point and Spot coexist without duplicate Transform or identity");
    scene.begin_play_runtime(1,1);
    const auto& render=scene.extract_render_data();
    const auto* storage=render.local_lights.data();
    check(render.local_lights.size()==2 && render.local_lights[0].kind==LocalLightKind::Point &&
        render.local_lights[1].kind==LocalLightKind::Spot,"shared owner sorted by component kind");
    Transform parent;
    parent.position={4,2,1}; parent.rotation=glm::angleAxis(glm::radians(35.f),glm::vec3(0,1,0));
    parent.scale={2,3,-4};
    check(scene.set_runtime_game_object_transform(root.id,parent) && render.local_lights.data()==storage &&
        render.local_lights[0].world_transform==render.local_lights[1].world_transform,"both kinds patch ancestor pose together");
    const auto display=glm::translate(glm::mat4(1),glm::vec3(1,2,3))*parent.matrix();
    check(scene.set_runtime_render_pose(root.id,display),"spot display pose");
    const auto pose=render.local_lights[1].world_transform;
    check(write_property(scene,snapshot.id,ComponentType::SpotLight,ComponentPropertyId::SpotLightAngles,glm::vec2(45,60)).success &&
        render.local_lights.data()==storage && render.local_lights[1].spot_angles==glm::vec2(45,60) &&
        render.local_lights[1].world_transform==pose && render.local_lights[0].world_transform==pose,
        "atomic Spot config updates do not snap either published interpolation pose");
    check(scene.set_runtime_render_pose(root.id,display) && render.local_lights[1].world_transform==pose,
        "Spot display override does not compound");
    check(scene.remove_component(snapshot.id,ComponentType::SpotLight).success() &&
        scene.extract_render_data().local_lights.size()==1 && scene.extract_render_data().local_lights[0].kind==LocalLightKind::Point,
        "remove Spot cannot remove or leave stale record for Point on the same owner");
}

void local_drawer_tests() {
    Target target;
    const auto point=target.scene.make_game_object_snapshot(GameObjectSnapshotKind::PointLight);
    const auto spot=target.scene.make_game_object_snapshot(GameObjectSnapshotKind::SpotLight);
    check(target.scene.restore_game_object_snapshot(point) && target.scene.restore_game_object_snapshot(spot),"drawer objects");
    EditorCommandStack stack; EditorEditSession session;
    EditorCommandContext context{"drawer-project","drawer-scene",1,&target};
    stack.set_scope(context.command_scope());
    target.revision_enabled=true; target.revision.initialize_clean();
    ImGui::CreateContext();
    struct Gui { ~Gui() {ImGui::DestroyContext();} } gui;
    auto& io=ImGui::GetIO(); io.IniFilename=nullptr; io.DisplaySize={900,800}; io.DeltaTime=1.f/60;
    io.BackendFlags|=ImGuiBackendFlags_RendererHasTextures;
    ImGui::GetPlatformIO().Renderer_TextureMaxWidth=4096; ImGui::GetPlatformIO().Renderer_TextureMaxHeight=4096;
    io.Fonts->AddFontDefault(); EditorTheme::apply(1);
    const auto locale=sentwin::editor::i18n::locale();
    struct Locale { sentwin::editor::i18n::Locale value; ~Locale(){sentwin::editor::i18n::set_locale(value);} } restore{locale};
    sentwin::editor::i18n::set_locale(sentwin::editor::i18n::Locale::English);
    bool is_spot=false, advanced=false; ImVec2 origin{}; float row_height=0, value_x=0;
    const auto draw=[&] {
        ImGui::NewFrame(); ImGui::SetNextWindowPos({0,0}); ImGui::SetNextWindowSize({650,750});
        ImGui::Begin("Local light drawer fixture");
        origin=ImGui::GetCursorScreenPos();
        value_x=origin.x+EditorTheme::InspectorRows::field_offset(ImGui::GetContentRegionAvail().x)+12.0f;
        {
            const EditorTheme::InspectorRows rows;
            row_height=ImGui::GetFrameHeightWithSpacing();
        }
        const InspectorPropertyTarget key{context.command_scope(),is_spot?spot.id:point.id,
            is_spot?ComponentType::SpotLight:ComponentType::PointLight};
        const auto edits=is_spot ? draw_spot_light_component_fields(key,target.scene.game_object(spot.id)->component<SpotLightComponent>()->data()) :
            draw_point_light_component_fields(key,target.scene.game_object(point.id)->component<PointLightComponent>()->data());
        const auto common_count=is_spot?7u:5u;
        advanced=edits.size()==common_count+3;
        check(edits.size()==common_count || advanced,"drawer emits edits for the visible properties");
        for(const auto& edit:edits) {
            check(edit.target.object==key.object && edit.target.component==key.component,"drawer stable target");
            check(InspectorPropertyEditCoordinator::apply(target.scene,stack,session,context,edit,true).command.success,
                "native ImGui event passes original coordinator");
        }
        ImGui::End(); ImGui::Render();
    };
    const auto mouse=[&](ImVec2 position,bool down) {io.AddMousePosEvent(position.x,position.y);io.AddMouseButtonEvent(0,down);draw();};
    for(bool kind:{false,true}) {
        is_spot=kind; draw(); draw();
        check(!advanced,"point and spot Advanced groups are collapsed by default");
        const ComponentType type=kind?ComponentType::SpotLight:ComponentType::PointLight;
        const auto id=kind?spot.id:point.id;
        const auto* window=ImGui::FindWindowByName("Local light drawer fixture");
        const auto scope=ImHashStr(kind?"SpotLightFields":"PointLightFields",0,window->ID);
        const std::array labels{"Linear RGB","Intensity","Range","Inner Spot Angle","Outer Spot Angle"};
        for(int row=1;row<=(kind?4:2);++row) {
            const auto property=row==1?(kind?ComponentPropertyId::SpotLightIntensity:ComponentPropertyId::PointLightIntensity):
                row==2?(kind?ComponentPropertyId::SpotLightRange:ComponentPropertyId::PointLightRange):ComponentPropertyId::SpotLightAngles;
            const auto before=*read_property(target.scene,id,type,property).value;
            const auto count=stack.undo_count();
            const ImVec2 start{value_x,origin.y+row*row_height+8.0f};
            mouse(start,false); mouse(start,true);
            check(GImGui->ActiveId==ImHashStr(labels[row],0,scope),"aligned local light fields retain their IDs");
            mouse({start.x+30,start.y},true); mouse({start.x+60,start.y},true);
            check(session.active() && stack.undo_count()==count,"continuous local drag stays one shared active transaction");
            mouse({start.x+60,start.y},false);
            check(!session.active() && stack.undo_count()==count+1 &&
                !component_property_values_equal(before,*read_property(target.scene,id,type,property).value),
                "Intensity/Range/both cone controls release exactly one history");
            check(stack.undo(context).success && component_property_values_equal(before,*read_property(target.scene,id,type,property).value) &&
                stack.redo(context).success && stack.undo(context).success,"local drawer Undo/Redo exact configuration");
            draw();
        }
        const auto advanced_id=ImHashStr("###InspectorAdvancedShadows",0,scope);
        for(float y=origin.y+row_height*3; y<origin.y+300; y+=4.0f) {
            const ImVec2 header{value_x,y};
            mouse(header,false);
            if(GImGui->HoveredId==advanced_id) { mouse(header,true); mouse(header,false); break; }
        }
        check(advanced,"native Advanced header reveals local shadow bias and resolution");
    }
    sentwin::editor::i18n::set_locale(sentwin::editor::i18n::Locale::ChineseSimplified);
    check(std::string(sentwin::editor::i18n::text("Point Light"))!="Point Light" &&
        std::string(sentwin::editor::i18n::text("Local lights do not cast shadows. Surfaces behind objects can still be lit."))!=
            "Local lights do not cast shadows. Surfaces behind objects can still be lit.","new units/shadow notes localized");
    draw();
}

void local_creation_tests() {
    Target target;
    const auto root=target.scene.make_game_object_snapshot(GameObjectSnapshotKind::Empty);
    check(target.scene.restore_game_object_snapshot(root),"create menu parent");
    EditorCommandStack stack; HierarchyController hierarchy;
    EditorCommandContext context{"create-project","create-scene",1,&target};
    stack.set_scope(context.command_scope());
    target.revision_enabled=true; target.revision.initialize_clean();
    for(const auto kind:{GameObjectSnapshotKind::PointLight,GameObjectSnapshotKind::SpotLight}) {
        const auto count=stack.undo_count(); const auto revision=target.revision.current_state_id();
        check(hierarchy.create_object(target.scene,target.selection,stack,context,kind,{context.command_scope(),root.id}).success,
            "actual Hierarchy menu creation path");
        const auto id=target.selection.primary_id();
        const auto* object=target.scene.game_object(id);
        check(object && object->parent_id()==root.id && object->component<TransformComponent>() &&
            (kind==GameObjectSnapshotKind::PointLight?object->component<PointLightComponent>()!=nullptr:
                object->component<SpotLightComponent>()!=nullptr) && stack.undo_count()==count+1 &&
            target.revision.current_state_id()!=revision,"single CreateGameObjectCommand owns creation, selection, Revision and correct component");
        check(stack.undo(context).success && !target.scene.game_object(id) && stack.redo(context).success &&
            target.scene.game_object(id)->parent_id()==root.id,"menu-created light Undo/Redo keeps stable ID and parent");
    }
    const auto count=stack.undo_count();
    auto stale=context.command_scope(); ++stale.scene_generation;
    check(!hierarchy.create_object(target.scene,target.selection,stack,context,GameObjectSnapshotKind::SpotLight,{stale,root.id}).success &&
        stack.undo_count()==count,"old menu Scope cannot create into current Scene");
    stack.set_accepting_commands(false);
    check(!hierarchy.create_object(target.scene,target.selection,stack,context,GameObjectSnapshotKind::PointLight,
        {context.command_scope(),root.id}).success && stack.undo_count()==count,"Play/loading edit gate remains authoritative");
}
}
int run_local_light_performance_tests() {
    try {
        Directory dir;
        Log::init(dir.root/"logs","SenTwinLocalLightPerformance",false);
        struct Logs { ~Logs(){Log::shutdown();} } logs;
        Scene scene;
        const auto marker=scene.make_game_object_snapshot(GameObjectSnapshotKind::Empty);
        check(scene.restore_game_object_snapshot(marker),"performance marker");
        // Keep the same authoring scene and geometry for all four cases.
        for (int i=0;i<16;++i) {
            auto cube=scene.make_game_object_snapshot(GameObjectSnapshotKind::Primitive);
            cube.transform.position={float(i%4)-2,0,-float(i/4)-3};
            check(scene.restore_game_object_snapshot(cube),"performance geometry");
        }
        std::vector<GameObjectId> ids;
        for(int i=0;i<32;++i) {
            auto light=scene.make_game_object_snapshot(i%2?GameObjectSnapshotKind::SpotLight:GameObjectSnapshotKind::PointLight);
            light.transform.position={0,0,-3};
            check(scene.restore_game_object_snapshot(light),"performance light"); ids.push_back(light.id);
        }
        LocalLightView camera{glm::perspective(glm::radians(60.f),1.f,.1f,100.f),{},512,512,true};
        camera.view_projection[1][1]*=-1;
        const auto report=[](const char* stage,int count,auto& values) {
            std::sort(values.begin(),values.end());
            std::cout<<"PERF_SCENE,"<<count<<','<<stage<<','<<std::fixed<<std::setprecision(6)
                <<values[values.size()/2]<<','<<values[values.size()*95/100]<<'\n';
        };
        std::cout<<"PERF_SCENE,lights,stage,p50_ms,p95_ms\n";
        for(int count:{0,1,8,32}) {
            for(int i=0;i<32;++i) check(write_property(scene,ids[i],i%2?ComponentType::SpotLight:ComponentType::PointLight,
                i%2?ComponentPropertyId::SpotLightIntensity:ComponentPropertyId::PointLightIntensity,i<count?1.f:0.f).success,"performance config");
            const auto& published=scene.extract_render_data();
            const auto mesh_generation=scene.mesh_renderer_generation();
            std::array<double,200> rebuild{}, cached{}, cull{}, cache_hit{};
            LocalLightViewBuilder builder;
            for(unsigned i=0;i<220;++i) {
                // Explicit test-only invalidation: measures the complete source
                // extraction, NOT the usual static/camera-only path.
                scene.notify_game_object_changed(marker.id);
                auto start=std::chrono::steady_clock::now();
                const auto& data=scene.extract_render_data();
                double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
                if(i>=20)rebuild[i-20]=ms;
                start=std::chrono::steady_clock::now();
                check(&scene.extract_render_data()==&data,"stable snapshot");
                ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
                if(i>=20)cached[i-20]=ms;
                start=std::chrono::steady_clock::now();
                check(builder.build(data.local_lights,data.extraction_scope,i+1,camera).header.x==unsigned(count),"expected lit count");
                ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
                if(i>=20)cull[i-20]=ms;
                start=std::chrono::steady_clock::now();
                builder.build(data.local_lights,data.extraction_scope,i+1,camera);
                ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
                if(i>=20)cache_hit[i-20]=ms;
            }
            check(scene.mesh_renderer_generation()==mesh_generation,"light/performance queries do not rebuild meshes");
            report("CPU_full_scene_extract_forced",count,rebuild);
            report("CPU_scene_extract_cached",count,cached);
            report("CPU_scene_light_cull_pack",count,cull);
            report("CPU_scene_light_cache_hit",count,cache_hit);
        }
        std::cout<<"Scope: 16 cubes + 32 mixed light components, intensity toggles 0/1/8/32, fixed camera; "
            <<"forced extraction includes entire Scene, not isolated light collection or full frame.\n";
        return 0;
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
int run_local_light_data_tests() {
    try {
        Directory dir;
        Log::init(dir.root / "logs", "SenTwinLocalLightDataTests", false);
        struct Logs { ~Logs() { Log::shutdown(); } } logs;
        data_tests(); scene_tests(dir); point_publication_tests(); spot_publication_tests(); local_drawer_tests(); local_creation_tests(); return 0;
    }
    catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
