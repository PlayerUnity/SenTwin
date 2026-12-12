#include "editor/UIComponentDrawers.h"
#include "editor/InspectorPanel.h"
#include "editor/InspectorPropertyEditCoordinator.h"
#include "editor/InspectorResourceController.h"
#include "core/Utf8Path.h"
#include "editor/ComponentPropertyCommand.h"
#include "editor/TransformCommand.h"
#include "editor/EditorTheme.h"
#include "editor/EditorI18n.h"
#include "editor/UIEditorInteraction.h"
#include "editor/UIEditorViewport.h"
#include "HierarchyTestTarget.h"
#include "scene/ComponentPropertyRegistry.h"
#include "scene/UICanvasComponent.h"
#include "scene/UIRectComponent.h"
#include "scene/UIImageComponent.h"
#include "scene/UITextComponent.h"
#include "scene/UIButtonComponent.h"
#include "scene/UIInputFieldComponent.h"
#include "scene/SceneAuthoringSnapshot.h"
#include "editor/AddComponentCommand.h"
#include "editor/RemoveComponentCommand.h"
#include "runtime/ui/SceneUILayoutSnapshot.h"
#include "runtime/ui/SceneUIImageVisuals.h"
#include "runtime/ui/UIHitTester.h"
#include "runtime/ui/SceneUIWorldCanvas.h"
#include "runtime/ui/SceneUIInteractionCache.h"
#include "physics/PhysicsSceneBridge.h"
#include "scene/ColliderComponent.h"
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include "scene/PrefabDataBuilder.h"
#include "assets/prefab/PrefabAssetSerializer.h"
#include "scene/GameObjectSubtreeSnapshot.h"
#include <nlohmann/json.hpp>
#include <imgui_internal.h>
#include <limits>
#include <fstream>

namespace {
using namespace sentwin::editor;using namespace sentwin::scene;using namespace sentwin::runtime::ui;
void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
struct Target:sentwin::tests::HierarchyTestTarget,IComponentPropertyCommandTargetResolver,
    IAddComponentCommandTargetResolver, IRemoveComponentCommandTargetResolver, ITransformCommandTargetResolver {
    EditorCommandResult apply_transform(const GameObjectId& id,const Transform& value)override {
        auto* object=scene.game_object(id);auto* transform=object?object->component<TransformComponent>():nullptr;
        if(!transform)return EditorCommandResult::failed("Missing Transform",EditorCommandError::ComponentMissing);
        transform->local_transform()=value;scene.notify_game_object_changed(id);return EditorCommandResult::ok();
    }
    EditorCommandResult capture_component_for_command(const GameObjectId& id,ComponentType type,ComponentSnapshot& output)const override {
        const auto* object=scene.game_object(id);const auto* component=object?object->component(type):nullptr;
        if(!component)return EditorCommandResult::failed("missing component");
        auto captured=capture_component_snapshot(*component);if(!captured)return EditorCommandResult::failed("capture failed");
        output=std::move(*captured);return EditorCommandResult::ok();
    }
    EditorCommandResult add_component_for_command(const GameObjectId& id,ComponentType type,ComponentSnapshot& output)override {
        const auto added=scene.add_component(id,type);if(!added.success())return EditorCommandResult::failed(added.diagnostic);
        return capture_component_for_command(id,type,output);
    }
    EditorCommandResult remove_component_for_command(const GameObjectId& id,ComponentType type)override {
        const auto result=scene.remove_component(id,type);return result.success()?EditorCommandResult::ok():EditorCommandResult::failed(result.diagnostic);
    }
    EditorCommandResult restore_component_for_command(const GameObjectId& id,const ComponentSnapshot& snapshot)override {
        const auto result=scene.restore_component(id,snapshot);return result.success()?EditorCommandResult::ok():EditorCommandResult::failed(result.diagnostic);
    }
    EditorCommandResult validate_component_property(const GameObjectId& id,ComponentType type,ComponentPropertyId property,const ComponentPropertyValue& value)const override {
        const auto r=validate_property_value(scene,id,type,property,value);return r.success?EditorCommandResult::ok():EditorCommandResult::failed(r.error);
    }
    EditorCommandResult write_component_property(const GameObjectId& id,ComponentType type,ComponentPropertyId property,const ComponentPropertyValue& value)override {
        const auto r=write_property(scene,id,type,property,value);return r.success?EditorCommandResult::ok():EditorCommandResult::failed(r.error);
    }
};
struct Fixture {
    Target target;EditorCommandStack stack;EditorEditSession session;EditorCommandContext context{"ui-drawer-project","ui-drawer-scene",1,&target};
    GameObjectId canvas,node,child;std::filesystem::path root;
    Fixture(bool with_field=false){
        root=std::filesystem::temp_directory_path()/"sentwin_ui_drawers"/std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());std::filesystem::create_directories(root/"assets");
        const auto project=sentwin::core::ProjectContext::legacy_development(root,"UI Drawer fixture",context.project_id);target.scene.set_project_context(project);
        sentwin::assets::RuntimeAssetRegistrySnapshot snapshot;snapshot.project_uuid=context.project_id;
        sentwin::assets::AssetRegistryEntry texture;texture.handle.uuid="texture-ui-test";texture.type=sentwin::assets::AssetType::Texture;texture.relative_path=L"中文 texture.png";
        auto font=texture;font.handle.uuid="font-ui-test";font.type=sentwin::assets::AssetType::Font;font.relative_path=L"中文 font.ttf";
        check(snapshot.assets.register_asset(texture)==sentwin::assets::AssetRegistrationResult::Added&&snapshot.assets.register_asset(font)==sentwin::assets::AssetRegistrationResult::Added,"controlled resource registries");
        check(target.scene.asset_manager().install_runtime_registry_snapshot(project,std::move(snapshot)),"install controlled UI registries, no image/font decode");
        canvas=target.scene.create_game_object("Canvas").id();node=target.scene.create_game_object("Panel").id();child=target.scene.create_game_object("Child").id();
        auto* c=target.scene.game_object(canvas);c->add_component<TransformComponent>();c->add_component<UICanvasComponent>();
        for(auto id:{node,child}){auto* o=target.scene.game_object(id);o->add_component<TransformComponent>();o->add_component<UIRectComponent>();}
        auto* o=target.scene.game_object(node);o->add_component<UIImageComponent>();o->add_component<UITextComponent>();o->add_component<UIButtonComponent>();
        if(with_field)target.scene.game_object(child)->add_component<UIInputFieldComponent>();
        check(target.scene.set_game_object_parent(node,canvas)&&target.scene.set_game_object_parent(child,node),"UI hierarchy");
        target.selection.select(node);target.revision_enabled=true;target.revision.initialize_clean();stack.set_scope(context.command_scope());
    }
    InspectorPropertyTarget identity(ComponentType type)const{return {context.command_scope(),type==ComponentType::UICanvas?canvas:type==ComponentType::UIInputField?child:node,type};}
    ComponentPropertyValue value(ComponentType type,ComponentPropertyId property)const{const auto r=read_property(target.scene,identity(type).object,type,property);check(r.success&&r.value.has_value(),"read UI authority");return *r.value;}
    EditorCommandResult apply(ComponentType type,ComponentPropertyId property,ComponentPropertyValue candidate,InspectorPropertyItemEvent event){return InspectorPropertyEditCoordinator::apply(target.scene,stack,session,context,{identity(type),property,std::move(candidate),event},true).command;}
};
void property_tests(){
    Fixture f(true);struct Case{ComponentType type;ComponentPropertyId id;ComponentPropertyValue next;};
    const Case cases[]{
        {ComponentType::UICanvas,ComponentPropertyId::UICanvasEnabled,false},
        {ComponentType::UICanvas,ComponentPropertyId::UICanvasReferenceResolution,glm::vec2(1280,720)},
        {ComponentType::UICanvas,ComponentPropertyId::UICanvasScaleMode,ComponentPropertyEnumValue{ComponentPropertyEnumType::UICanvasScaleMode,0}},
        {ComponentType::UICanvas,ComponentPropertyId::UICanvasMatchWidthOrHeight,.2f},
        {ComponentType::UICanvas,ComponentPropertyId::UICanvasSortOrder,int32_t(3)},
        {ComponentType::UICanvas,ComponentPropertyId::UICanvasRenderMode,ComponentPropertyEnumValue{ComponentPropertyEnumType::UICanvasRenderMode,1}},
        {ComponentType::UICanvas,ComponentPropertyId::UICanvasWorldSize,glm::vec2(800,600)},
        {ComponentType::UICanvas,ComponentPropertyId::UICanvasWorldPivot,glm::vec2(.2f,.3f)},
        {ComponentType::UICanvas,ComponentPropertyId::UICanvasWorldUnitsPerUiUnit,.02f},
        {ComponentType::UICanvas,ComponentPropertyId::UICanvasWorldPointerMode,ComponentPropertyEnumValue{ComponentPropertyEnumType::UICanvasWorldPointerMode,1}},
        {ComponentType::UIRect,ComponentPropertyId::UIRectEnabled,false},
        {ComponentType::UIRect,ComponentPropertyId::UIRectAnchorMin,glm::vec2(.1f,.2f)},
        {ComponentType::UIRect,ComponentPropertyId::UIRectAnchorMax,glm::vec2(.8f,.9f)},
        {ComponentType::UIRect,ComponentPropertyId::UIRectPivot,glm::vec2(.3f,.4f)},
        {ComponentType::UIRect,ComponentPropertyId::UIRectAnchoredPosition,glm::vec2(20,30)},
        {ComponentType::UIRect,ComponentPropertyId::UIRectSizeDelta,glm::vec2(400,200)},
        {ComponentType::UIRect,ComponentPropertyId::UIRectMinimumSize,glm::vec2(10,20)},
        {ComponentType::UIRect,ComponentPropertyId::UIRectRotation,35.f},
        {ComponentType::UIImage,ComponentPropertyId::UIImageEnabled,false},
        {ComponentType::UIImage,ComponentPropertyId::UIImageColor,glm::vec4(.2f,.3f,.4f,.5f)},
        {ComponentType::UIImage,ComponentPropertyId::UIImageOpacity,.5f},
        {ComponentType::UIImage,ComponentPropertyId::UIImageMaintainAspect,false},
        {ComponentType::UIImage,ComponentPropertyId::UIImageRaycastTarget,false},
        {ComponentType::UIText,ComponentPropertyId::UITextEnabled,false},
        {ComponentType::UIText,ComponentPropertyId::UITextContent,std::string("中文\nSenTwin")},
        {ComponentType::UIText,ComponentPropertyId::UITextFontSize,32.f},
        {ComponentType::UIText,ComponentPropertyId::UITextColor,glm::vec4(.2f,.3f,.4f,.5f)},
        {ComponentType::UIText,ComponentPropertyId::UITextHorizontalAlign,ComponentPropertyEnumValue{ComponentPropertyEnumType::UITextHorizontalAlign,1}},
        {ComponentType::UIText,ComponentPropertyId::UITextVerticalAlign,ComponentPropertyEnumValue{ComponentPropertyEnumType::UITextVerticalAlign,1}},
        {ComponentType::UIText,ComponentPropertyId::UITextWrap,false},
        {ComponentType::UIText,ComponentPropertyId::UITextClip,false},
        {ComponentType::UIButton,ComponentPropertyId::UIButtonEnabled,false},
        {ComponentType::UIButton,ComponentPropertyId::UIButtonInteractable,false},
        {ComponentType::UIButton,ComponentPropertyId::UIButtonNormalColor,glm::vec4(.2f,.3f,.4f,.5f)},
        {ComponentType::UIButton,ComponentPropertyId::UIButtonHoveredColor,glm::vec4(.2f,.3f,.4f,.5f)},
        {ComponentType::UIButton,ComponentPropertyId::UIButtonPressedColor,glm::vec4(.2f,.3f,.4f,.5f)},
        {ComponentType::UIButton,ComponentPropertyId::UIButtonDisabledColor,glm::vec4(.2f,.3f,.4f,.5f)},
        {ComponentType::UIInputField,ComponentPropertyId::UIInputFieldEnabled,false},
        {ComponentType::UIInputField,ComponentPropertyId::UIInputFieldInteractable,false},
        {ComponentType::UIInputField,ComponentPropertyId::UIInputFieldReadOnly,true},
        {ComponentType::UIInputField,ComponentPropertyId::UIInputFieldPassword,true},
        {ComponentType::UIInputField,ComponentPropertyId::UIInputFieldAllowPasswordPaste,false},
        {ComponentType::UIInputField,ComponentPropertyId::UIInputFieldInitialText,std::string("initial")},
        {ComponentType::UIInputField,ComponentPropertyId::UIInputFieldPlaceholder,std::string("placeholder")},
        {ComponentType::UIInputField,ComponentPropertyId::UIInputFieldMaxGraphemes,uint32_t(12)},
        {ComponentType::UIInputField,ComponentPropertyId::UIInputFieldFontSize,32.f},
        {ComponentType::UIInputField,ComponentPropertyId::UIInputFieldPadding,8.f},
        {ComponentType::UIInputField,ComponentPropertyId::UIInputFieldTextColor,glm::vec4(.2f,.3f,.4f,.5f)},
        {ComponentType::UIInputField,ComponentPropertyId::UIInputFieldBackgroundColor,glm::vec4(.2f,.3f,.4f,.5f)}};
    for(const auto& c:cases){const auto before=f.value(c.type,c.id);const auto count=f.stack.undo_count(),rev=f.target.revision.current_state_id(),generation=f.target.scene.content_generation();
        check(f.apply(c.type,c.id,before,{true}).success&&f.apply(c.type,c.id,c.next,{false,false,false,false,true}).success,"UI field preview");
        check(component_property_values_equal(f.value(c.type,c.id),c.next)&&f.stack.undo_count()==count&&f.target.revision.current_state_id()==rev&&f.target.scene.content_generation()>generation,"exact preview, original notification, no history/revision");
        check(f.apply(c.type,c.id,c.next,{false,true}).success&&f.stack.undo_count()==count+1,"one UI history");
        check(f.stack.undo(f.context).success&&component_property_values_equal(f.value(c.type,c.id),before),"UI Undo");
        check(f.stack.redo(f.context).success&&component_property_values_equal(f.value(c.type,c.id),c.next),"UI Redo");check(f.stack.undo(f.context).success,"restore property");}
    const auto type=ComponentType::UIRect;const auto property=ComponentPropertyId::UIRectRotation;const auto before=f.value(type,property);
    check(f.apply(type,property,before,{true}).success&&f.apply(type,property,before,{false,true}).success&&f.stack.undo_count()==0,"no-change UI edit");
    for(float angle:{10.f,20.f,30.f})check(f.apply(type,property,angle,{!f.session.active(),false,false,false,true}).success,"continuous rotation");
    check(f.apply(type,property,30.f,{false,false,false,true}).success&&component_property_values_equal(before,f.value(type,property))&&f.stack.undo_count()==0,"Escape restores whole UI gesture");
    check(f.apply(type,property,20.f,{true,false,false,false,true}).success,"valid before invalid");
    check(!f.apply(type,property,std::numeric_limits<float>::quiet_NaN(),{false,false,false,false,true}).success&&!f.session.active()&&component_property_values_equal(before,f.value(type,property)),"invalid UI input rollback");
    auto stale=f.identity(type);++stale.scope.scene_generation;check(!InspectorPropertyEditCoordinator::read_ui(f.target.scene,stale,f.context.command_scope()),"expired UI snapshot");
    check(!InspectorPropertyEditCoordinator::apply(f.target.scene,f.stack,f.session,f.context,{f.identity(type),property,20.f,{true}},false).command.success,"Play/source readonly");
}
void input_field_persistence_tests(){
    Fixture f(true);
    const auto type=ComponentType::UIInputField;
    check(f.apply(type,ComponentPropertyId::UIInputFieldInitialText,std::string("saved initial"),{true,false,false,false,true}).success&&
        f.apply(type,ComponentPropertyId::UIInputFieldInitialText,std::string("saved initial"),{false,true}).success,"field initial text command");
    auto* field=f.target.scene.game_object(f.child)->component<UIInputFieldComponent>();
    const auto config=field->data();
    const auto old_identity=field->instance_identity();
    check(f.stack.execute(std::make_unique<RemoveComponentCommand>(f.context.project_id,f.context.scene_id,
        f.context.scene_generation,f.child,type),f.context).success,"remove field through command");
    check(!f.target.scene.game_object(f.child)->component<UIInputFieldComponent>(),"removed field");
    check(f.stack.undo(f.context).success,"undo field removal");
    field=f.target.scene.game_object(f.child)->component<UIInputFieldComponent>();
    check(field&&field->data()==config&&field->instance_identity()!=old_identity,"restore config with fresh runtime identity");
    check(f.stack.redo(f.context).success&&f.stack.undo(f.context).success,"field remove redo/undo");
    const auto scene_path=f.root/"input-field.scene";
    f.target.scene.set_runtime_ui_input_fields({{f.child,"runtime-only-value",5,true,false}});
    check(f.target.scene.save_to_file(scene_path),"save field scene");
    Scene loaded;
    loaded.set_project_context(sentwin::core::ProjectContext::legacy_development(f.root,"UI Drawer fixture",f.context.project_id));
    check(loaded.load_from_file(scene_path),"load field scene");
    const auto* restored=loaded.game_object(f.child);
    check(restored&&restored->component<UIInputFieldComponent>()&&restored->component<UIInputFieldComponent>()->data()==config&&
        loaded.runtime_ui_input_fields().empty(),"persistent config only, no runtime focus/value");
    auto prefab=PrefabDataBuilder::build(f.target.scene,f.child,AssetHandle{"input-field-prefab"});
    check(prefab.success(),"build field prefab");
    std::string bytes,error;PrefabData roundtrip;
    check(sentwin::assets::PrefabAssetSerializer::serialize_to_utf8(*prefab.data,bytes,&error)&&
        sentwin::assets::PrefabAssetSerializer::deserialize_from_utf8(bytes,roundtrip,&error),"field prefab roundtrip");
    check(bytes.find("runtime-only-value")==std::string::npos,"runtime value cannot enter prefab");
    bool found=false;for(const auto& c:roundtrip.nodes.front().components)
        if(const auto* snapshot=std::get_if<UIInputFieldSnapshot>(&c))found=snapshot->data==config;
    check(found,"field config preserved in prefab");
    auto subtree=capture_subtree(f.target.scene,f.child);
    check(subtree.has_value(),"capture field subtree");
    auto cloned=clone_subtree_snapshot(f.target.scene,*subtree);
    check(cloned.has_value(),"clone field subtree");
    SceneAuthoringSnapshot snapshot;
    check(capture_authoring_snapshot(f.target.scene,snapshot).success(),"Play authoring snapshot contains field");
    check(f.target.scene.remove_component(f.child,type).success(),"prepare add command");
    check(f.stack.execute(std::make_unique<AddComponentCommand>(f.context.project_id,f.context.scene_id,
        f.context.scene_generation,f.child,type),f.context).success&&f.stack.undo(f.context).success&&f.stack.redo(f.context).success,
        "existing add command supports field undo/redo");
}
void password_save_isolation_tests(){
    Fixture f(true);
    auto* field=f.target.scene.game_object(f.child)->component<UIInputFieldComponent>();
    UiInputFieldData config;config.password=true;config.allow_password_paste=false;
    check(field->set_data(config),"password fixture config");
    const std::string sentinel="demo-sensitive-persistence-sentinel";
    UiInputFieldPresentation value;value.id=f.child;value.focused=true;value.password_revealed=true;
    value.display_text=std::string(sentinel.size(),'*');
    value.visible_password=std::make_shared<const SensitiveTextDisplay>(sentinel);
    std::weak_ptr<const SensitiveTextDisplay> released=value.visible_password;
    f.target.scene.set_runtime_ui_input_fields({std::move(value)});
    const auto path=f.root/"password-isolation.scene";
    check(f.target.scene.save_to_file(path),"save password scene");
    std::ifstream file(path,std::ios::binary);
    const std::string contents((std::istreambuf_iterator<char>(file)),{});
    check(contents.find(sentinel)==std::string::npos,"Scene excludes revealed runtime password");
    auto prefab=PrefabDataBuilder::build(f.target.scene,f.child,AssetHandle{"password-prefab"});
    std::string bytes,error;
    check(prefab.success()&&sentwin::assets::PrefabAssetSerializer::serialize_to_utf8(*prefab.data,bytes,&error)&&
        bytes.find(sentinel)==std::string::npos,"Prefab excludes sensitive runtime text");
    SceneAuthoringSnapshot snapshot;check(capture_authoring_snapshot(f.target.scene,snapshot).success(),"password authoring snapshot");
    for(const auto& object:snapshot.game_objects)for(const auto& component:object.components)
        if(const auto* stored=std::get_if<UIInputFieldSnapshot>(&component))
            check(stored->data.initial_text.empty()&&!stored->data.allow_password_paste,"Play/Session source is configuration only");
    f.target.scene.clear_runtime_ui_input_fields();
    check(released.expired(),"Scene runtime display capabilities released on clear");
}
void shared_session_tests(){
    Fixture f;const auto type=ComponentType::UIRect;const auto property=ComponentPropertyId::UIRectAnchoredPosition;
    const auto before=f.value(type,property);const std::string key="ui-rect-drag:"+f.node.value();
    const auto command=[&](const ComponentPropertyValue& next){return std::make_unique<ComponentPropertyCommand>(f.context.project_id,f.context.scene_id,f.context.scene_generation,f.node,type,property,before,next,key);};
    check(f.session.begin_edit({.project_uuid=f.context.project_id,.scene_id=f.context.scene_id,.scene_generation=f.context.scene_generation,.game_object_id=f.node,
        .component_type=type,.property_id=property,.merge_key=key,.source=EditorEditSource::Other,.before_value=before},command(before),f.context).success,"controlled original UI Editor drag");
    check(f.session.preview_update(glm::vec2(50,60),command(glm::vec2(50,60)),f.context).success,"UI Editor preview");
    const auto result=InspectorPropertyEditCoordinator::apply(f.target.scene,f.stack,f.session,f.context,{f.identity(type),ComponentPropertyId::UIRectRotation,25.f,{true,false,false,false,true}},true);
    check(result.command.success&&result.cancelled_ui_drag&&component_property_values_equal(f.value(type,property),before)&&f.stack.undo_count()==0,"Inspector cancels shared UI drag and reports input-latch cleanup");
    check(f.apply(type,ComponentPropertyId::UIRectRotation,25.f,{false,true}).success&&f.stack.undo_count()==1,"new Inspector session commits once");check(f.stack.undo(f.context).success,"competition Undo");
    check(f.apply(type,property,glm::vec2(3,4),{true,false,false,false,true}).success,"Inspector preview before UI Editor");
    check(InspectorEditController::finish_active(&f.target.scene,f.stack,f.session,f.context).command.success&&!f.session.active()&&f.stack.undo_count()==1,"UI Editor original begin hook finishes Inspector");
    check(f.stack.undo(f.context).success,"reciprocal Undo");
}
void resource_tests(){
    Fixture f;for(auto kind:{InspectorResourceKind::UITexture,InspectorResourceKind::UIFont}){
        const InspectorResourceTarget t{f.context.command_scope(),f.node,kind};const auto uuid=kind==InspectorResourceKind::UITexture?"texture-ui-test":"font-ui-test";
        const auto items=InspectorResourceController::picker_items(f.target.scene,kind);check(items.size()==2&&items.front().id=="action:none","Picker None/default and typed resource");
        check(InspectorResourceController::choose(f.target.scene,f.stack,f.session,f.context,t,uuid,true).command.success,"UI picker original reference command");
        auto d=InspectorResourceController::read_ui_resource(f.target.scene,t,t.scope);check(d&&!d->missing&&d->uuid==uuid,"resource identity display");
        check(f.stack.undo(f.context).success&&InspectorResourceController::read_ui_resource(f.target.scene,t,t.scope)->uuid.empty(),"UI reference Undo");check(f.stack.redo(f.context).success,"UI reference Redo");
        check(InspectorResourceController::choose(f.target.scene,f.stack,f.session,f.context,t,"action:none",true).command.success&&InspectorResourceController::read_ui_resource(f.target.scene,t,t.scope)->uuid.empty(),"clear/default through Picker");
        const auto path=f.root/"assets"/(kind==InspectorResourceKind::UITexture?std::filesystem::path(L"中文 texture.png"):std::filesystem::path(L"中文 font.ttf"));
        const auto text=sentwin::core::path_to_utf8(path);std::vector<char> payload(text.begin(),text.end());payload.push_back(0);
        check(InspectorResourceController::drop(f.target.scene,f.stack,f.session,f.context,t,payload,{},true).command.success,"registered Project UI resource drop");
        payload.pop_back();check(!InspectorResourceController::drop(f.target.scene,f.stack,f.session,f.context,t,payload,{},true).command.success,"unterminated payload rejected");
        check(!InspectorResourceController::choose(f.target.scene,f.stack,f.session,f.context,t,kind==InspectorResourceKind::UITexture?"font-ui-test":"texture-ui-test",true).command.success,"wrong resource type rejected");
        check(InspectorResourceController::bind(f.target.scene,f.stack,f.session,f.context,t,"missing-ui-resource",true).command.success,"retain missing UUID for restore compatibility");
        check(InspectorResourceController::read_ui_resource(f.target.scene,t,t.scope)->missing,"Missing display");
        auto stale=t;++stale.scope.scene_generation;check(!InspectorResourceController::bind(f.target.scene,f.stack,f.session,f.context,stale,{},true).command.success,"stale resource target rejected");
    }
    const auto path=f.root/"ui.scene";check(f.target.scene.save_to_file(path),"save independent UI Scene");Scene reopened;reopened.set_project_context(f.target.scene.asset_manager().project_context());reopened.initialize_asset_manager();check(reopened.load_from_file(path),"reopen UI Scene");
    const auto* object=reopened.game_object(f.node);check(object&&object->component<UIImageComponent>()->data().texture_ref.uuid=="missing-ui-resource"&&object->component<UITextComponent>()->data().font_ref.uuid=="missing-ui-resource"&&object->parent_id()==f.canvas,"saved UI UUIDs and hierarchy");
    f.target.scene.game_object(f.node)->remove_component(ComponentType::UIImage);check(!InspectorPropertyEditCoordinator::read_ui(f.target.scene,f.identity(ComponentType::UIImage),f.context.command_scope()),"missing component safe");
    check(f.target.scene.remove_game_object_for_command(f.node)&&!InspectorPropertyEditCoordinator::read_ui(f.target.scene,f.identity(ComponentType::UIText),f.context.command_scope()),"missing object safe");
}
void layout_tests(){
    Fixture f;UIRuntimeLayoutSystem layout;const auto update=[&]{return layout.update(capture_scene_ui_layout_snapshot(f.target.scene,f.context.project_id,f.context.scene_id,f.context.scene_generation),{1920,1080});};
    const auto entry=[&](GameObjectId id)->UiLayoutEntry{for(const auto& e:layout.entries())if(e.game_object_id==id)return e;throw std::runtime_error("layout target missing");};
    check(update().status==UiLayoutUpdateStatus::Ready,"original layout update");const auto before=entry(f.node);const auto child_before=entry(f.child);
    check(f.apply(ComponentType::UIRect,ComponentPropertyId::UIRectAnchoredPosition,glm::vec2(100,80),{true,false,true,false,true}).success,"layout position command");update();
    check(entry(f.node).screen_rect.min.x==before.screen_rect.min.x+100&&entry(f.child).screen_rect.min.x==child_before.screen_rect.min.x+100,"parent layout propagates");
    check(f.apply(ComponentType::UIRect,ComponentPropertyId::UIRectRotation,30.f,{true,false,true,false,true}).success,"rotation command");update();
    check(entry(f.child).transform==entry(f.node).transform&&entry(f.node).transform!=before.transform,"parent rotation propagates");
    auto draws=build_ui_draw_commands(layout.entries(),capture_scene_ui_image_visuals(f.target.scene));check(draws.size()==1&&draws[0].game_object_id==f.node,"original preview draw command identity");
    const auto center=draws[0].transform.apply({draws[0].screen_rect.min.x+draws[0].screen_rect.size.x*.5f,draws[0].screen_rect.min.y+draws[0].screen_rect.size.y*.5f});
    check(UIHitTester::hit_test(draws,center,{1920,1080})==f.node,"rotated hit uses edited layout");
    check(f.apply(ComponentType::UIImage,ComponentPropertyId::UIImageRaycastTarget,false,{true,false,true,false,true}).success,"Raycast target command");
    draws=build_ui_draw_commands(layout.entries(),capture_scene_ui_image_visuals(f.target.scene));check(!UIHitTester::hit_test(draws,center,{1920,1080}).valid(),"edited RaycastTarget reaches hit testing");
    const auto path=f.root/"layout.scene";check(f.target.scene.save_to_file(path),"layout persistence");Scene reopened;reopened.set_project_context(f.target.scene.asset_manager().project_context());reopened.initialize_asset_manager();check(reopened.load_from_file(path),"reopen layout");
    check(reopened.game_object(f.node)->component<UIRectComponent>()->data().rotation_degrees==30.f,"saved rotation");
}
void imgui_setup(){ImGui::CreateContext();auto& io=ImGui::GetIO();io.IniFilename=nullptr;io.DisplaySize={1200,2400};io.DeltaTime=1.f/60;io.BackendFlags|=ImGuiBackendFlags_RendererHasTextures;
    ImGui::GetPlatformIO().Renderer_TextureMaxWidth=4096;ImGui::GetPlatformIO().Renderer_TextureMaxHeight=4096;io.Fonts->AddFontDefault();EditorTheme::apply(1);i18n::set_locale(i18n::Locale::English);}
void native_controls_tests(){
    Fixture f;imgui_setup();auto& io=ImGui::GetIO();int kind=0;ImVec2 control{},other{};ImGuiID expected=0;
    const auto draw=[&]{ImGui::NewFrame();ImGui::SetNextWindowPos({0,0});ImGui::SetNextWindowSize({800,900});ImGui::Begin("UI Drawer fixture");
        const auto apply=[&](const auto& edits){for(const auto& op:edits)check(InspectorPropertyEditCoordinator::apply(f.target.scene,f.stack,f.session,f.context,op,true).command.success,"native UI field command");};
        const auto start=ImGui::GetCursorScreenPos();
        if(kind==0){ImGui::PushID("UIRect");expected=ImGui::GetID("Rotation (degrees)");control={start.x+30,start.y+ImGui::GetFrameHeightWithSpacing()*7+8};
            apply(draw_ui_rect_fields(f.identity(ComponentType::UIRect),std::get<UiRectData>(*InspectorPropertyEditCoordinator::read_ui(f.target.scene,f.identity(ComponentType::UIRect),f.context.command_scope()))));ImGui::PopID();}
        else{ImGui::PushID("UIText");apply(draw_ui_text_content(f.identity(ComponentType::UIText),std::get<UiTextData>(*InspectorPropertyEditCoordinator::read_ui(f.target.scene,f.identity(ComponentType::UIText),f.context.command_scope()))));
            const auto lo=ImGui::GetItemRectMin();control={lo.x+30,lo.y+15};ImGui::PopID();}
        ImGui::Button("Other");const auto lo=ImGui::GetItemRectMin(),hi=ImGui::GetItemRectMax();other={(lo.x+hi.x)/2,(lo.y+hi.y)/2};ImGui::End();ImGui::Render();};
    const auto mouse=[&](ImVec2 p,bool down){io.AddMousePosEvent(p.x,p.y);io.AddMouseButtonEvent(0,down);draw();};
    draw();draw();auto p=control;mouse(p,false);mouse(p,true);check(GImGui->ActiveId==expected,"Rect Rotation original ID/geometry");mouse({p.x+30,p.y},true);mouse({p.x+60,p.y},true);
    check(f.session.active()&&f.stack.undo_count()==0,"native continuous UI preview");mouse({p.x+60,p.y},false);check(f.stack.undo_count()==1&&!f.session.active(),"native UI drag one history");check(f.stack.undo(f.context).success,"native rotation Undo");
    kind=1;draw();draw();p=control;mouse(p,false);mouse(p,true);mouse(p,false);io.AddInputCharactersUTF8("中文 SenTwin");draw();
    check(std::get<std::string>(f.value(ComponentType::UIText,ComponentPropertyId::UITextContent))=="中文 SenTwin"&&f.session.active(),"multiline UTF-8 preview");
    p=other;mouse(p,false);mouse(p,true);mouse(p,false);check(!f.session.active()&&f.stack.undo_count()==1,"Text focus loss commits once");check(f.stack.undo(f.context).success,"native Text Undo");ImGui::DestroyContext();
}
void native_canvas_mode_tests() {
    Fixture f;imgui_setup();auto& io=ImGui::GetIO();ImVec2 origin{};float line=0;
    const auto data=[&]{return f.target.scene.game_object(f.canvas)->component<UICanvasComponent>()->data();};
    const auto draw=[&]{
        ImGui::NewFrame();ImGui::SetNextWindowPos({0,0});ImGui::SetNextWindowSize({800,950});
        ImGui::Begin("Canvas modes fixture");ImGui::PushID("UICanvas");
        origin=ImGui::GetCursorScreenPos();line=ImGui::GetFrameHeightWithSpacing();
        for(const auto& edit:draw_ui_canvas_fields(f.identity(ComponentType::UICanvas),data()))
            check(InspectorPropertyEditCoordinator::apply(f.target.scene,f.stack,f.session,f.context,edit,true).command.success,
                "Canvas native mode property path");
        ImGui::PopID();ImGui::End();ImGui::Render();
    };
    const auto mouse=[&](ImVec2 pos,bool down){io.AddMousePosEvent(pos.x,pos.y);io.AddMouseButtonEvent(0,down);draw();};
    const auto row=[&](int i){return ImVec2{origin.x+30,origin.y+line*i+8};};
    const auto drag=[&](int i){const auto p=row(i);mouse(p,false);mouse(p,true);mouse({p.x+30,p.y},true);
        mouse({p.x+65,p.y},true);mouse({p.x+65,p.y},false);};
    draw();draw();const auto original=data();const auto revision=f.target.revision.current_state_id();drag(6);
    check(data().world_size==original.world_size&&!f.session.active()&&f.stack.undo_count()==0&&f.target.revision.current_state_id()==revision,
        "Overlay world-only fields disabled; no preview/history");
    const auto p=row(5);mouse(p,false);mouse(p,true);mouse(p,false);
    check(!GImGui->OpenPopupStack.empty()&&GImGui->OpenPopupStack.back().Window,"Render Mode native combo opens");
    const auto* popup=GImGui->OpenPopupStack.back().Window;
    const ImVec2 world_choice{popup->Pos.x+25,popup->Pos.y+ImGui::GetStyle().WindowPadding.y+line+8};
    mouse(world_choice,false);mouse(world_choice,true);mouse(world_choice,false);
    check(data().render_mode==UiCanvasRenderMode::WorldSpace&&f.stack.undo_count()==1&&f.target.revision.current_state_id()!=revision,
        "Mouse mode switch uses existing command/Revision path");
    drag(1);
    check(data().reference_resolution==original.reference_resolution&&!f.session.active()&&f.stack.undo_count()==1,
        "World screen-only fields disabled without rewriting stored Overlay config");
    drag(6);
    check(data().world_size!=original.world_size&&!f.session.active()&&f.stack.undo_count()==2,
        "World logical size native continuous input commits one history");
    check(f.stack.undo(f.context).success&&data().world_size==original.world_size&&
        f.stack.undo(f.context).success&&data().render_mode==UiCanvasRenderMode::ScreenSpaceOverlay&&f.target.revision.current_state_id()==revision,
        "Canvas mode/size Undo restores inactive values");
    check(f.stack.redo(f.context).success&&f.stack.redo(f.context).success&&data().render_mode==UiCanvasRenderMode::WorldSpace,
        "Canvas mode/size Redo");
    ImGui::DestroyContext();
}
void canvas_root_gizmo_tests() {
    Fixture f;
    auto* canvas=f.target.scene.game_object(f.canvas)->component<UICanvasComponent>();
    auto config=canvas->data();config.render_mode=UiCanvasRenderMode::WorldSpace;
    check(canvas->set_data(config),"Gizmo World config");f.target.scene.notify_game_object_changed(f.canvas);
    const auto snapshot=[&]{return capture_scene_ui_layout_snapshot(f.target.scene,f.context.project_id,f.context.scene_id,1);};
    UIRuntimeLayoutSystem layout;layout.update(snapshot(),{800,600},1,UiLayoutCollection::WorldOnly);
    const auto before=*std::ranges::find(layout.entries(),f.node,&UiLayoutEntry::game_object_id);
    const auto child_local=f.target.scene.game_object(f.node)->component<TransformComponent>()->local_transform().position;
    const InspectorTransformTarget root{f.context.command_scope(),f.canvas};
    check(InspectorEditController::begin(f.target.scene,f.stack,f.session,f.context,root,EditorEditSource::Gizmo,
        TransformCommandOperation::Position).command.success,"Canvas root uses unique Gizmo EditSession");
    auto world=f.target.scene.game_object(f.canvas)->component<TransformComponent>()->world_transform();
    const auto original=world;world[3]+=glm::vec4(2,3,4,0);
    check(InspectorEditController::preview_world(f.target.scene,f.session,f.context,root,world).success&&
        InspectorEditController::finish_active(&f.target.scene,f.stack,f.session,f.context).command.success&&f.stack.undo_count()==1,
        "Canvas root World placement one original TransformCommand");
    layout.update(snapshot(),{800,600},1,UiLayoutCollection::WorldOnly);
    const auto after=std::ranges::find(layout.entries(),f.node,&UiLayoutEntry::game_object_id);
    check(after!=layout.entries().end()&&before.screen_rect.min==after->screen_rect.min&&before.transform==after->transform&&
        f.target.scene.game_object(f.node)->component<TransformComponent>()->local_transform().position==child_local,
        "Canvas root move does not apply another child Rect/Transform displacement");
    check(f.stack.undo(f.context).success&&
        f.target.scene.game_object(f.canvas)->component<TransformComponent>()->world_transform()==original&&
        f.stack.redo(f.context).success&&f.target.scene.game_object(f.canvas)->component<TransformComponent>()->world_transform()==world,
        "Canvas root Gizmo Undo/Redo keeps parent-world semantics");
}
void ui_pointer_transaction_tests() {
    Fixture f;
    f.target.scene.game_object(f.child)->add_component<UITextComponent>();
    UIEditorInteraction pointer;
    const UIEditorPickScope scope{f.context.project_id, f.context.scene_id, f.context.scene_generation};
    const UIEditorPickView view{f.canvas, {}, {800, 600}, {800, 600}};
    const std::array candidates{f.child, f.node}; // Text over Button
    const auto step = [&](UIEditorPointerInput input) {
        pointer.synchronize(scope, f.target.selection.change_serial());
        auto intent = pointer.update(view, input, candidates, f.target.selection.primary_id());
        if (intent.selection == UIEditorSelectionIntent::Replace) {
            f.target.selection.select(intent.target);
            pointer.acknowledge_selection(f.target.selection.change_serial());
        }
        return intent;
    };
    UIEditorPointerInput press; press.position = {100, 100}; press.pressed = press.down = true;
    UIEditorPointerInput release; release.position = press.position; release.released = true;
    const auto clean_revision = f.target.revision.current_state_id();
    check(!step(press).begin_drag && !f.session.active(), "UI press started an edit session");
    check(step(release).target == f.child && f.stack.undo_count() == 0 &&
        f.target.revision.current_state_id() == clean_revision, "UI click polluted command history or Revision");
    const auto positions = [&] {
        UIRuntimeLayoutSystem layout;
        layout.update(capture_scene_ui_layout_snapshot(f.target.scene, scope.project, scope.scene, scope.generation), {800, 600});
        std::array<UiVec2, 2> out;
        for (const auto& entry : layout.entries()) {
            if (entry.game_object_id == f.node) out[0] = entry.screen_rect.min;
            if (entry.game_object_id == f.child) out[1] = entry.screen_rect.min;
        }
        return out;
    };
    for (const auto target : {f.node, f.child}) {
        pointer.reset(); f.target.selection.select(target);
        const auto original_layout = positions();
        const auto child_local = f.target.scene.game_object(f.child)->component<UIRectComponent>()->data().anchored_position;
        check(!step(press).begin_drag, "Drag began before threshold");
        UIEditorPointerInput move; move.position = {120, 100}; move.down = true;
        const auto intent = step(move);
        check(intent.begin_drag && intent.target == target, "UI pointer selected wrong drag target");
        const auto before_ui = f.target.scene.game_object(target)->component<UIRectComponent>()->data().anchored_position;
        const ComponentPropertyValue before = glm::vec2(before_ui.x, before_ui.y);
        const auto key = "ui-rect-drag:" + target.value();
        const auto command = [&](ComponentPropertyValue after) {
            return std::make_unique<ComponentPropertyCommand>(scope.project, scope.scene, scope.generation,
                target, ComponentType::UIRect, ComponentPropertyId::UIRectAnchoredPosition, before, after, key);
        };
        f.stack.break_merge_chain();
        check(f.session.begin_edit({.project_uuid=scope.project, .scene_id=scope.scene, .scene_generation=scope.generation,
            .game_object_id=target, .component_type=ComponentType::UIRect,
            .property_id=ComponentPropertyId::UIRectAnchoredPosition, .merge_key=key, .before_value=before},
            command(before), f.context).success, "Existing Rect transaction begin failed");
        UIEditorRectDrag drag;
        const auto canvas_scale = canvas_layout(f.target.scene.game_object(f.canvas)->component<UICanvasComponent>()->data(),
            {800, 600}).canvas_scale;
        check(drag.begin(before_ui, intent.press_position, 1, canvas_scale), "Existing drag math begin failed");
        for (float x : {120.f, 135.f, 150.f}) {
            move.position.x = x;
            check(!step(move).begin_drag, "Active drag restarted a transaction");
            const auto p = drag.candidate(move.position);
            const ComponentPropertyValue after = glm::vec2(p.x, p.y);
            check(f.session.preview_update(after, command(after), f.context).success, "Rect preview failed");
        }
        release.position = move.position;
        check(step(release).selection == UIEditorSelectionIntent::None, "Drag release advanced click cycle");
        const auto history = f.stack.undo_count();
        check(f.session.commit_edit(f.stack, f.context).success && f.stack.undo_count() == history + 1 &&
            !f.session.active(), "Drag did not produce exactly one history item");
        const auto moved_layout = positions();
        check(std::abs(moved_layout[1].x-original_layout[1].x-50) < .001f, "Child visual displacement missing/doubled");
        check(std::abs(moved_layout[0].x-original_layout[0].x-(target==f.node?50:0)) < .001f,
            "Text drag moved Button, or Button drag failed to move parent");
        if (target == f.node) check(f.target.scene.game_object(f.child)->component<UIRectComponent>()->data().anchored_position == child_local,
            "Parent drag manually mutated child's local position");
        check(f.stack.undo(f.context).success && positions()[1] == original_layout[1] &&
            f.stack.redo(f.context).success && positions()[1] == moved_layout[1], "UI drag Undo/Redo layout mismatch");
        check(f.stack.undo(f.context).success, "Reset drag fixture failed");
    }
}
void panel_tests(){
    Fixture f;imgui_setup();auto& io=ImGui::GetIO();HierarchyController names;InspectorPanel panel;InspectorPanelResult result;bool authoring=true,collapsed=false;std::string text;
    const auto draw=[&]{ImGui::NewFrame();ImGui::SetNextWindowPos({0,0});ImGui::SetNextWindowSize({800,2200});ImGui::SetNextWindowCollapsed(collapsed,ImGuiCond_Always);ImGui::LogToBuffer();
        InspectorPanelFrame frame{&f.target.scene,f.target.selection,names,f.stack,f.session,f.context,authoring,false,{},{}};panel.draw(frame,result);text=GImGui->LogBuffer.c_str();ImGui::LogFinish();ImGui::Render();};
    const auto mouse=[&](ImVec2 p,bool down){io.AddMousePosEvent(p.x,p.y);io.AddMouseButtonEvent(0,down);draw();};
    const auto locate=[&](const char* scope,const char* label){auto* w=ImGui::FindWindowByName(i18n::window("Inspector"));const auto id=ImHashStr(label,0,ImHashStr(scope,0,w->ID));
        const float x=std::string_view(label).starts_with("Clear")?180.f:35.f;
        for(float y=40;y<2100;y+=5){mouse({x,y},false);if(GImGui->HoveredId==id)return ImVec2{x,y};}throw std::runtime_error(std::string("resource control not found: ")+label);};
    const auto click=[&](ImVec2 p){mouse(p,false);mouse(p,true);mouse(p,false);};
    draw();draw();check(text.find("Anchor Min")!=std::string::npos&&text.find("Tint Color")!=std::string::npos&&text.find("Font Size")!=std::string::npos&&text.find("Interactable")!=std::string::npos,"four native leaf UI Drawers");
    check(f.stack.undo_count()==0&&!f.target.revision.is_modified(),"passive UI no Dirty/history");
    click(locate("UIImage","Select Texture..."));check(!GImGui->OpenPopupStack.empty(),"actual Image Picker");
    io.AddKeyEvent(ImGuiKey_DownArrow,true);draw();io.AddKeyEvent(ImGuiKey_DownArrow,false);draw();io.AddKeyEvent(ImGuiKey_Enter,true);draw();io.AddKeyEvent(ImGuiKey_Enter,false);draw();
    check(f.target.scene.game_object(f.node)->component<UIImageComponent>()->data().texture_ref.uuid=="texture-ui-test"&&f.stack.undo_count()==1,"Panel Picker reference command");
    click(locate("UIImage","Clear Texture"));check(f.target.scene.game_object(f.node)->component<UIImageComponent>()->data().texture_ref.uuid.empty(),"actual Clear Texture");
    click(locate("UIText","###SelectUITextFont"));check(!GImGui->OpenPopupStack.empty(),"actual Font Picker");collapsed=true;++f.context.scene_generation;f.stack.set_scope(f.context.command_scope());draw();check(GImGui->OpenPopupStack.empty(),"hidden Scope invalidates UI Picker");
    collapsed=false;authoring=false;draw();check(text.find("persistent Inspector editing is locked")!=std::string::npos&&text.find("Font Size")==std::string::npos,"Play lock unchanged");
    authoring=true;f.target.selection.select(f.canvas);draw();check(text.find("Reference Resolution")!=std::string::npos,"Canvas native Drawer");ImGui::DestroyContext();
}
}
namespace {
void world_pointer_integration_tests() {
    Fixture f;
    auto* component=f.target.scene.game_object(f.canvas)->component<UICanvasComponent>();
    auto config=component->data();config.render_mode=UiCanvasRenderMode::WorldSpace;config.world_size={800,600};
    config.world_pointer_mode=UiWorldPointerMode::ColliderBlocking;check(component->set_data(config),"pointer policy config");
    f.target.scene.notify_game_object_changed(f.canvas);f.target.scene.update(0);
    const auto lifetime=f.target.scene.lifetime_generation();
    const UIPointerScope scope{f.context.project_id,f.context.scene_id,lifetime,1,1,1};
    const auto view=glm::lookAtRH(glm::vec3(0,0,8),glm::vec3(0),glm::vec3(0,1,0));
    auto p=glm::perspectiveRH_ZO(glm::radians(60.f),4.f/3,.1f,100.f);p[1][1]*=-1;
    const auto prepared=sentwin::math::prepare_camera_projection({view,p});check(bool(prepared),"pointer camera");
    sentwin::runtime::RuntimeCameraFrame camera{{GameObjectId("camera"),lifetime,1,1},*prepared.value,{800,600}};
    sentwin::physics::PhysicsRuntimeSession physics({scope.project_uuid,{scope.scene_identity},
        sentwin::runtime::PlaySessionGeneration{1},sentwin::runtime::RuntimeEpoch{1}});
    check(physics.initialize().success(),"pointer Physics initialize");sentwin::physics::PhysicsSceneBridge bridge;
    check(bridge.reconcile(f.target.scene,physics).success(),"pointer initial Collider publication");
    SceneUIInteractionCache cache;
    auto query=[&](UiVec2 pixel=UiVec2{400,300}) {
        cache.prepare(f.target.scene,scope,{800,600});cache.project(f.target.scene,&camera,&physics,&bridge,pixel);
    };
    const auto scene_generation=f.target.scene.content_generation();query();
    check(cache.pointer().resolved.hit.object==f.node,"actual Scene World button");
    check(f.target.scene.content_generation()==scene_generation&&f.stack.undo_count()==0,"pointer query is read only/no Scene history");
    const auto rebuilds=cache.rebuild_count();for(int i=0;i<25;++i)query({400+float(i),300});
    check(cache.rebuild_count()==rebuilds,"pointer motion must not rescan the Scene");
    check(!physics.world().debug_snapshot(1).last_raycast.has_value(),"UI occlusion must not replace script ray diagnostics");
    auto& blocker=f.target.scene.create_game_object("Opaque Cube with Collider");const auto blocker_id=blocker.id();
    blocker.add_component<TransformComponent>()->local_position()={0,0,1};blocker.add_component<BoxColliderComponent>();
    f.target.scene.notify_game_object_changed(blocker_id);f.target.scene.update(0);query();
    check(!cache.pointer().resolved.hit.object.valid(),"unpublished Collider fails closed");
    check(bridge.reconcile(f.target.scene,physics).success(),"publish blocker");
    check(physics.fixed_step(physics.scope(),physics.generation(),.01f).success(),"publish fixed step");query();
    check(!cache.pointer().resolved.hit.object.valid(),"real Jolt Box Collider blocks World button");
    // Scope replacement must revalidate publication in the new session; the
    // previous session's successful readiness check is not an authorization.
    auto replacement_scope=scope;++replacement_scope.runtime_epoch;
    auto replacement_camera=camera;++replacement_camera.identity.epoch;
    sentwin::physics::PhysicsRuntimeSession replacement_physics({scope.project_uuid,{scope.scene_identity},
        sentwin::runtime::PlaySessionGeneration{1},sentwin::runtime::RuntimeEpoch{replacement_scope.runtime_epoch}});
    check(replacement_physics.initialize().success(),"replacement Physics initialize");
    check(replacement_physics.fixed_step(replacement_physics.scope(),replacement_physics.generation(),.01f).success(),
        "replacement session reaches the same fixed-step count");
    sentwin::physics::PhysicsSceneBridge replacement_bridge;
    cache.prepare(f.target.scene,replacement_scope,{800,600});
    cache.project(f.target.scene,&replacement_camera,&replacement_physics,&replacement_bridge,{400,300});
    check(!cache.pointer().resolved.hit.object.valid(),"new Scope revalidates Collider readiness");
    check(replacement_physics.shutdown().success(),"replacement Physics shutdown");
    query();
    check(f.target.scene.remove_game_object_for_command(blocker_id),"remove blocker");
    check(bridge.reconcile(f.target.scene,physics).success(),"retire blocker");query();
    check(cache.pointer().resolved.hit.object==f.node,"Collider removal restores World hit");
    auto stale=camera;stale.identity.scene_lifetime++;
    cache.project(f.target.scene,&stale,&physics,&bridge,{400,300});
    check(!cache.pointer().resolved.hit.object.valid(),"old camera Scene lifetime rejected");
    query();
    component=f.target.scene.game_object(f.canvas)->component<UICanvasComponent>();config=component->data();config.world_pointer_mode=UiWorldPointerMode::Disabled;
    check(component->set_data(config),"disable World pointer");f.target.scene.notify_game_object_changed(f.canvas);query();
    check(!cache.pointer().resolved.hit.object.valid(),"legacy/default display-only policy");
    check(physics.shutdown().success(),"pointer Physics shutdown");
}
void world_canvas_integration_tests() {
    Fixture f;
    auto* canvas=f.target.scene.game_object(f.canvas)->component<UICanvasComponent>();
    auto data=canvas->data();data.render_mode=UiCanvasRenderMode::WorldSpace;
    data.world_size={800,600};data.world_pivot={.25f,.75f};data.world_units_per_ui_unit=.02f;
    check(canvas->set_data(data),"world config");
    auto& parent=f.target.scene.create_game_object("World Parent");
    const auto parent_id=parent.id();auto* transform=parent.add_component<TransformComponent>();
    transform->local_position()={3,4,5};transform->local_scale()={2,3,-1};
    check(f.target.scene.set_game_object_parent(f.canvas,parent_id),"world parent");
    f.target.scene.game_object(f.node)->component<TransformComponent>()->local_position()={10000,10000,10000};
    f.target.scene.update(0);
    const UiScope scope{f.context.project_id,sentwin::runtime::SceneIdentity{f.context.scene_id},
        sentwin::runtime::AuthoringScopeGeneration{1},{},{}};
    const auto geometry=capture_scene_world_canvas(f.target.scene,scope,f.canvas,1);
    check(bool(geometry)&&geometry.value->bounds.valid(),"published world geometry");
    UIRuntimeLayoutSystem layout;layout.update(capture_scene_ui_layout_snapshot(f.target.scene,
        f.context.project_id,f.context.scene_id,1),{800,600},1,UiLayoutCollection::WorldOnly);
    const auto node=std::ranges::find(layout.entries(),f.node,&UiLayoutEntry::game_object_id);
    check(node!=layout.entries().end()&&node->screen_rect.min.x<800,"child Transform not applied twice");
    const auto saved=f.root/"world.scene";check(f.target.scene.save_to_file(saved),"save world scene");
    Scene loaded;loaded.set_project_context(sentwin::core::ProjectContext::legacy_development(f.root,"world",f.context.project_id));
    check(loaded.load_from_file(saved)&&loaded.game_object(f.canvas)->component<UICanvasComponent>()->data()==data,"load world scene");
    nlohmann::json old_scene;{std::ifstream input(saved);input>>old_scene;}
    for(auto& object:old_scene["game_objects"])for(auto& c:object["components"])if(c.value("type","")=="UICanvas") {
        c.erase("data_version");c.erase("render_mode");c.erase("world_size");c.erase("world_pivot");c.erase("world_units_per_ui_unit");c.erase("world_pointer_mode");
    }
    const auto old_path=f.root/"legacy.scene";{std::ofstream output(old_path);output<<old_scene.dump();}
    check(loaded.load_from_file(old_path)&&loaded.game_object(f.canvas)->component<UICanvasComponent>()->data().render_mode==
        UiCanvasRenderMode::ScreenSpaceOverlay,"legacy Scene without new fields defaults Overlay");
    const auto built=PrefabDataBuilder::build(f.target.scene,f.canvas,AssetHandle{"world-prefab"});
    check(built.success(),"build world prefab");std::string bytes,error;
    check(sentwin::assets::PrefabAssetSerializer::serialize_to_utf8(*built.data,bytes,&error),"save world prefab");
    PrefabData prefab;check(sentwin::assets::PrefabAssetSerializer::deserialize_from_utf8(bytes,prefab,&error),"load world prefab");
    bool found=false;for(const auto& component:prefab.nodes.front().components)
        if(const auto* c=std::get_if<UICanvasSnapshot>(&component))found=c->data==data;
    check(found,"prefab world fields");
    auto json=nlohmann::json::parse(bytes);
    for(auto& n:json["nodes"])for(auto& c:n["components"])if(c.value("type","")=="UICanvas") {
        c["data_version"]=1;c.erase("render_mode");c.erase("world_size");c.erase("world_pivot");c.erase("world_units_per_ui_unit");c.erase("world_pointer_mode");
    }
    check(sentwin::assets::PrefabAssetSerializer::deserialize_from_utf8(json.dump(),prefab,&error),"legacy prefab read");
    for(const auto& component:prefab.nodes.front().components)if(const auto* c=std::get_if<UICanvasSnapshot>(&component))
        check(c->data.render_mode==UiCanvasRenderMode::ScreenSpaceOverlay,"legacy prefab Overlay default");
    auto captured=capture_subtree(f.target.scene,f.canvas);check(bool(captured),"capture world subtree");
    auto cloned=clone_subtree_snapshot(*captured,"World Copy");check(bool(cloned),"clone world subtree");
    check(restore_subtree(f.target.scene,cloned->snapshot,{},0).success,"restore cloned world subtree");
    check(f.target.scene.game_object(cloned->snapshot.root_id)->component<UICanvasComponent>()->data()==data,"copy world fields");
    check(f.target.scene.remove_game_object_for_command(f.canvas),"delete world subtree");
    check(restore_subtree(f.target.scene,*captured,parent_id,0).success&&
        f.target.scene.game_object(f.canvas)->component<UICanvasComponent>()->data()==data,"delete restore world fields");
    f.target.scene.game_object(f.canvas)->component<TransformComponent>()->local_scale()={0,1,1};
    check(capture_scene_world_canvas(f.target.scene,scope,f.canvas,1).status==UiCanvasGeometryStatus::TransformNotPublished,"reject unpublished matrix");
    f.target.scene.update(0);
    check(capture_scene_world_canvas(f.target.scene,scope,f.canvas,1).status==UiCanvasGeometryStatus::SingularMatrix,"reject zero scale");
}
}
int run_ui_component_drawer_tests(){try{Log::init(std::filesystem::temp_directory_path()/"sentwin_ui_drawer_logs","SenTwinUIComponentDrawerTests");property_tests();world_canvas_integration_tests();world_pointer_integration_tests();input_field_persistence_tests();password_save_isolation_tests();shared_session_tests();resource_tests();layout_tests();native_controls_tests();native_canvas_mode_tests();canvas_root_gizmo_tests();ui_pointer_transaction_tests();panel_tests();std::cout<<"UI Drawer/transaction/resource tests passed\n";return 0;}
    catch(const std::exception& e){if(ImGui::GetCurrentContext())ImGui::DestroyContext();std::cerr<<e.what()<<'\n';return 1;}}
