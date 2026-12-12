#include "editor/ScriptComponentDrawer.h"
#include "editor/InspectorPanel.h"
#include "editor/ComponentPropertyCommand.h"
#include "editor/AddComponentCommand.h"
#include "editor/EditorTheme.h"
#include "editor/EditorI18n.h"
#include "HierarchyTestTarget.h"
#include "scene/ScriptComponent.h"
#include "core/ProjectContext.h"
#include <imgui_internal.h>
#include <nlohmann/json.hpp>
#include <fstream>

namespace {
using namespace sentwin::editor;
using namespace sentwin::scene;
void check(bool value,const char* why){if(!value)throw std::runtime_error(why);}
struct Target:sentwin::tests::HierarchyTestTarget,IComponentPropertyCommandTargetResolver,
    IAddComponentCommandTargetResolver,IInspectorComponentBatchResolver {
    Scene* scene_for_component_batch() override { return &scene; }
    EditorCommandResult validate_component_property(const GameObjectId&,ComponentType,ComponentPropertyId,const ComponentPropertyValue&)const override{return EditorCommandResult::failed("not used");}
    EditorCommandResult write_component_property(const GameObjectId&,ComponentType,ComponentPropertyId,const ComponentPropertyValue&)override{return EditorCommandResult::failed("not used");}
    EditorCommandResult validate_script_component_snapshot(const GameObjectId& id,const ScriptSnapshot& value)const override {
        const auto* object=scene.game_object(id);
        return object&&object->has_component(ComponentType::Script)&&validate_component_snapshot(value).success
            ?EditorCommandResult::ok():EditorCommandResult::failed("missing/invalid Script");
    }
    EditorCommandResult write_script_component_snapshot(const GameObjectId& id,const ScriptSnapshot& value)override {
        const auto valid=validate_script_component_snapshot(id,value);if(!valid.success)return valid;
        const auto result=restore_component_snapshot(*scene.game_object(id)->component<ScriptComponent>(),value);
        if(result.success)scene.notify_game_object_changed(id);
        return result.success?EditorCommandResult::ok():EditorCommandResult::failed(result.error);
    }
    EditorCommandResult add_component_for_command(const GameObjectId& id,ComponentType type,ComponentSnapshot& value)override {
        const auto added=scene.add_component(id,type);if(!added.success())return EditorCommandResult::failed("add failed");
        value=*capture_component_snapshot(*scene.game_object(id)->component(type));return EditorCommandResult::ok();
    }
    EditorCommandResult remove_component_for_command(const GameObjectId& id,ComponentType type)override {
        return scene.remove_component(id,type).success()?EditorCommandResult::ok():EditorCommandResult::failed("remove failed");
    }
    EditorCommandResult restore_component_for_command(const GameObjectId& id,const ComponentSnapshot& value)override {
        auto* object=scene.game_object(id);if(!object)return EditorCommandResult::failed("missing");
        if(!object->has_component(ComponentType::Script)&&!scene.add_component(id,ComponentType::Script).success())return EditorCommandResult::failed("add failed");
        return write_script_component_snapshot(id,std::get<ScriptSnapshot>(value));
    }
};
struct Fixture {
    Target target;EditorCommandStack stack;EditorEditSession session;ScriptInspectorController controller;
    EditorCommandContext context{"script-drawer-project","script-drawer-scene",1,&target};GameObjectId id;
    std::filesystem::path root=std::filesystem::temp_directory_path()/("sentwin-script-drawer-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ScriptCompilationSnapshot published;
    Fixture(){
        std::filesystem::create_directories(root/"Assets");
        const auto project=sentwin::core::ProjectContext::legacy_development(root,"Script Drawer fixture",context.project_id);
        target.scene.set_project_context(project);
        id=target.scene.create_game_object("Script target").id();
        target.scene.game_object(id)->add_component<TransformComponent>();
        target.selection.select(id);target.revision_enabled=true;target.revision.initialize_clean();stack.set_scope(context.command_scope());
        sentwin::assets::AssetRegistryEntry entry;entry.handle.uuid="script-uuid";entry.type=sentwin::assets::AssetType::CSharpScript;entry.relative_path=L"设备.cs";
        sentwin::assets::RuntimeAssetRegistrySnapshot registry;registry.project_uuid=context.project_id;
        check(registry.assets.register_asset(entry)==sentwin::assets::AssetRegistrationResult::Added,"register source fixture");
        check(target.scene.asset_manager().install_runtime_registry_snapshot(project,std::move(registry)),"controlled registry no disk scan");
        nlohmann::json properties=nlohmann::json::array();
        const char* types[]={"bool","int","float","string","Vector2","Vector3","Quaternion","Color","GameObjectId","AssetUuid"};
        for(int i=0;i<10;++i)properties.push_back({{"propertyId","field-"+std::to_string(i)},{"name","Field"+std::to_string(i)},{"type",types[i]}});
        std::ofstream(root/"ScriptManifest.json")<<nlohmann::json{{"types",nlohmann::json::array({{{"typeId","stable-type"},{"typeName","Equipment"},{"sourceAssetUuids",{"script-uuid"}},{"properties",properties}}})}};
        published.project_uuid=context.project_id;published.project_generation=1;published.compile_generation=1;published.available=true;published.manifest_path=root/"ScriptManifest.json";
        check(controller.refresh(published,context.project_id),"initial Manifest refresh");
        if(!controller.error().empty())throw std::runtime_error(controller.error());
        check(controller.manifest().types().size()==1,"fixture parsed one Manifest type");
    }
    ~Fixture(){std::error_code ec;std::filesystem::remove_all(root,ec);}
    ScriptInspectorTarget identity()const{return {context.command_scope(),id,controller.epoch()};}
    const auto& registry()const{return target.scene.asset_manager().asset_registry();}
    ScriptSnapshot value()const {const auto v=controller.read(target.scene,identity(),context.command_scope());check(v.has_value(),"read Script");return *v;}
    auto choose(std::string_view choice,bool replace=false){return controller.choose(target.scene,stack,session,context,identity(),&registry(),choice,replace,true).command;}
    auto edit(std::string property,ScriptSnapshot value,InspectorPropertyItemEvent e,bool editable=true){return controller.apply(target.scene,stack,session,context,{identity(),std::move(property),std::move(value),e},editable).command;}
};
void controller_tests(){
    Fixture f;const auto attached=f.choose("stable-type|script-uuid");
    if(!attached.success)throw std::runtime_error("attach through original Add command: "+attached.error);
    check(f.stack.undo_count()==1&&f.value().script_type_id=="stable-type","one stable binding history");
    check(!f.choose("stable-type|script-uuid").success,"single Script restriction");
    check(f.stack.undo(f.context).success&&!f.target.scene.game_object(f.id)->has_component(ComponentType::Script),"attach Undo");
    check(f.stack.redo(f.context).success,"attach Redo");
    const BehaviorPropertyValue next[]={true,int32_t{7},3.f,std::string("中文"),glm::vec2(2,3),glm::vec3(2,3,4),glm::vec4(0,0,0,1),glm::vec4(.1f,.2f,.3f,1),f.id,BehaviorAssetUuid{"asset-uuid"}};
    for(int i=0;i<10;++i){
        const auto before=f.value();auto after=before;after.serialized_properties[i].value=next[i];const auto count=f.stack.undo_count();
        check(f.edit("field-"+std::to_string(i),before,{true}).success,"typed begin");
        check(f.edit("field-"+std::to_string(i),after,{false,false,false,false,true}).success,"typed preview");
        check(f.stack.undo_count()==count,"preview no history");
        check(f.edit("field-"+std::to_string(i),after,{false,true}).success&&!f.session.active(),"typed commit");
        const bool changed=!script_snapshot_equal(before,after);
        check(f.stack.undo_count()==count+size_t(changed),"one gesture history or nochange");
        if(changed){check(f.stack.undo(f.context).success&&script_snapshot_equal(f.value(),before),"typed Undo");check(f.stack.redo(f.context).success&&script_snapshot_equal(f.value(),after),"typed Redo");}
    }
    auto before=f.value();auto after=before;after.serialized_properties[2].value=9.f;
    check(f.edit("field-2",after,{true,false,false,false,true}).success,"continuous edit");
    check(f.edit("field-2",after,{false,false,false,true}).success&&script_snapshot_equal(f.value(),before),"Escape restores");
    check(!f.edit("field-2",after,{true},false).success,"Play/readonly lock");
    auto stale=f.identity();++f.published.compile_generation;
    check(f.controller.refresh(f.published,f.context.project_id),"published Generation changes epoch");
    check(!f.controller.apply(f.target.scene,f.stack,f.session,f.context,{stale,"field-2",after,{true}},true).command.success,"old fields cannot submit");
    check(!f.controller.choose(f.target.scene,f.stack,f.session,f.context,stale,&f.registry(),"action:none",true,true).command.success,"old Picker cannot submit");
    check(!f.controller.refresh(f.published,f.context.project_id),"stable published identity reuses Manifest");
    auto invalid=before;invalid.serialized_properties[2].value=true;
    check(!f.edit("field-2",invalid,{true,false,false,false,true}).success,"type mismatch rejected");
    check(f.controller.drop(f.target.scene,f.stack,f.session,f.context,f.identity(),&f.registry(),f.root/"Assets",f.root/"Assets"/L"设备.cs",true,true).command.success,"registered source drop");
    check(!f.controller.drop(f.target.scene,f.stack,f.session,f.context,f.identity(),&f.registry(),f.root/"Assets",f.root/"outside.cs",true,true).command.success,"outside source rejected");
    check(f.choose("action:none",true).success&&f.value().script_type_id.empty()&&f.value().serialized_properties.size()==10,"clear preserves serialized fields");
    check(f.stack.undo(f.context).success,"binding Undo");
    auto migrated=f.value();migrated.serialized_properties[2].value=std::string("legacy float");migrated.serialized_properties.push_back({"unknown-property",int32_t{4}});
    const auto rebound=bind_script_type(migrated,*f.controller.manifest().find("script-uuid","stable-type"),"script-uuid");
    check(script_snapshot_equal(rebound,migrated),"stable PropertyId migration retains incompatible and unknown values");
    check(f.edit("field-2",after,{true,false,false,false,true}).success,"before focus loss");
    check(ScriptInspectorController::reconcile(&f.target.scene,f.stack,f.session,f.context,f.id,true,false,true,false).success&&!f.session.active(),"focus loss finalizes single shared session");
    check(f.edit("field-2",after,{true}).success,"before deletion");
    check(f.target.scene.remove_game_object_for_command(f.id),"delete target fixture");
    ScriptInspectorController::reconcile(&f.target.scene,f.stack,f.session,f.context,f.id,true,false,false,false);
    check(!f.session.active()&&!f.edit("field-2",after,{true}).success,"deleted target cannot submit");
    check(f.controller.refresh(f.published,"another-project")&&f.controller.manifest().types().empty(),"project switch clears old Manifest");
}
void batch_script_binding_test() {
    Fixture f;
    auto& scene = f.target.scene;
    auto& second = scene.create_game_object("Second Script target");
    second.add_component<TransformComponent>();
    f.target.selection.select(second.id(), true);
    InspectorComponentBatchRequest request{f.context.command_scope(), f.target.selection.selected_ids(),
        f.target.selection.change_serial(), InspectorComponentRequest::Kind::Add, "script:stable-type"};
    const auto apply = [&] {
        return InspectorObjectController::batch_component(scene, f.target.selection, f.stack, f.session,
            f.context, request, nullptr, &f.controller, true).command;
    };
    check(apply().changed() && f.stack.undo_count() == 1 && f.stack.undo(f.context).changed() &&
        !scene.game_object(f.id)->has_component(ComponentType::Script) && !second.has_component(ComponentType::Script),
        "configured Script Add and Undo apply to the batch");
    check(f.stack.redo(f.context).changed(), "configured Script Redo applies to the batch");
    for (const auto& id : request.objects) {
        const auto script = ScriptInspectorController::read(scene,
            {request.scope, id, f.controller.epoch()}, request.scope);
        check(script && script->script_asset_uuid == "script-uuid" && script->script_type_id == "stable-type" &&
            script->serialized_properties.size() == 10, "batch uses the current published binding and its declared defaults");
    }
    check(f.stack.undo(f.context).changed(), "remove Scripts before switching Project Scope");
    f.context.project_id = "different-project";
    request.scope = f.context.command_scope();
    f.stack.set_scope(request.scope);
    check(!apply().success && f.stack.undo_count() == 0 && !second.has_component(ComponentType::Script),
        "a Manifest from another Project cannot initialize a batch");
}
void panel_tests(){
    Fixture f;check(f.choose("stable-type|script-uuid").success,"panel attach");
    ImGui::CreateContext();auto& io=ImGui::GetIO();io.IniFilename=nullptr;io.DisplaySize={900,1800};io.DeltaTime=1.f/60;
    io.BackendFlags|=ImGuiBackendFlags_RendererHasTextures;ImGui::GetPlatformIO().Renderer_TextureMaxWidth=4096;ImGui::GetPlatformIO().Renderer_TextureMaxHeight=4096;io.Fonts->AddFontDefault();EditorTheme::apply(1);i18n::set_locale(i18n::Locale::English);
    HierarchyController names;InspectorPanel panel;InspectorPanelResult result;
    ScriptInspectorStatus status{f.published,ScriptCompileJobState::Completed,script_compilation_feedback(ScriptCompileJobState::Completed,true,false,false,true,false,0,0),{}};
    bool authoring=true,collapsed=false;std::string text;
    const auto draw=[&]{ImGui::NewFrame();ImGui::SetNextWindowPos({0,0});ImGui::SetNextWindowSize({700,1700});ImGui::SetNextWindowCollapsed(collapsed,ImGuiCond_Always);ImGui::LogToBuffer();
        InspectorPanelFrame frame{&f.target.scene,f.target.selection,names,f.stack,f.session,f.context,authoring,false,{},{},{},&f.controller,&status,f.root/"Assets"};
        panel.draw(frame,result);text=GImGui->LogBuffer.c_str();ImGui::LogFinish();ImGui::Render();};
    const auto mouse=[&](ImVec2 p,bool down){io.AddMousePosEvent(p.x,p.y);io.AddMouseButtonEvent(0,down);draw();};
    const auto locate=[&](const char* label){
        const auto* w=ImGui::FindWindowByName(i18n::window("Inspector"));const auto id=ImHashStr(label,0,w->ID);
        for(float y=40;y<1650;y+=4)for(float x:{20.f,150.f}){mouse({x,y},false);if(GImGui->HoveredId==id)return ImVec2{x,y};}
        throw std::runtime_error(std::string("Script widget not found: ")+label);
    };
    const auto click=[&](ImVec2 p){mouse(p,false);mouse(p,true);mouse(p,false);};
    draw();draw();check(text.find("Serialized Properties")!=std::string::npos&&text.find("Field9")!=std::string::npos,"native typed Script Drawer");
    check(text.find("ready after Stop")!=std::string::npos,"real waiting Stop feedback");
    const auto before_enabled=f.value().enabled;const auto count=f.stack.undo_count();
    click(locate("Enabled"));check(f.value().enabled!=before_enabled&&f.stack.undo_count()==count+1,"native Enabled original command");
    check(f.stack.undo(f.context).success,"Enabled Undo");
    auto p=locate("Field2");const auto old=f.value();mouse(p,true);mouse({p.x+35,p.y},true);mouse({p.x+35,p.y},false);draw();
    check(!script_snapshot_equal(old,f.value())&&!f.session.active()&&f.stack.undo_count()==count+1,"native float drag one history");
    check(f.stack.undo(f.context).success&&script_snapshot_equal(f.value(),old),"native float drag Undo");
    click(locate("Open Source"));check(result.script_sources.size()==1&&result.script_sources[0].asset_uuid=="script-uuid","source location is value intent");
    click(locate("###SelectScriptType"));check(!GImGui->OpenPopupStack.empty(),"native Script Picker opens");
    io.AddKeyEvent(ImGuiKey_Enter,true);draw();io.AddKeyEvent(ImGuiKey_Enter,false);draw();
    check(GImGui->OpenPopupStack.empty()&&f.value().script_type_id=="stable-type","native Picker confirms stable TypeId");
    const auto histories=f.stack.undo_count();authoring=false;draw();check(text.find("Serialized Properties")!=std::string::npos&&f.stack.undo_count()==histories,"Play readonly Script visible");
    authoring=true;draw();click(locate("###SelectScriptType"));check(!GImGui->OpenPopupStack.empty(),"reopen Script Picker");
    collapsed=true;++f.published.compile_generation;
    check(f.controller.refresh(f.published,f.context.project_id),"hidden published result processing");draw();check(GImGui->OpenPopupStack.empty(),"hidden Generation closes old Picker");
    collapsed=false;status.compilation.latest_failed=true;status.compilation.latest_diagnostic="compile fixture failure";draw();
    check(text.find("compile fixture failure")!=std::string::npos,"failure diagnostic visible");
    auto incompatible=f.value();incompatible.serialized_properties[2].value=std::string("legacy");
    check(f.target.write_script_component_snapshot(f.id,incompatible).success,"simulate persisted old field type");draw();
    check(text.find("type changed; old value retained")!=std::string::npos,"migration warning visible without destructive conversion");
    std::ofstream(f.published.manifest_path)<<"invalid manifest";++f.published.compile_generation;
    check(f.controller.refresh(f.published,f.context.project_id)&&!f.controller.error().empty(),"bad published Manifest safe clear");draw();
    check(text.find("Missing Script")!=std::string::npos&&f.value().serialized_properties.size()==10,"Missing preserves binding and serialized data");
    ImGui::DestroyContext();
}
}
int run_script_inspector_drawer_tests(){try{
    Log::init(std::filesystem::temp_directory_path()/"sentwin-script-drawer-logs","SenTwinScriptInspectorDrawerTests");
    controller_tests();batch_script_binding_test();panel_tests();std::cout<<"Script Drawer and coordination tests passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
