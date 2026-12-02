#include "InspectorPrefabSection.h"
#include "PrefabInstanceCommand.h"
#include "../scene/Scene.h"
#include "../scene/PrefabOverrideService.h"
#include <imgui.h>
namespace sentwin::editor {
std::optional<InspectorPrefabData> read_inspector_prefab(const Scene& scene,const GameObjectId& id) {
    const auto* link=scene.prefab_instance_link(id);if(!link)return {};
    InspectorPrefabData data;data.uuid=link->prefab_asset_uuid.uuid;data.missing=link->missing_prefab;data.root=link->instance_root_id==id;
    if(data.root)if(const auto state=sentwin::scene::inspect_prefab_overrides(scene,id)) {
        data.inspectable=true;for(const auto& entry:state->entries)data.overrides.emplace_back(entry.display_name,entry.property_id);
    }return data;
}
InspectorPrefabAction draw_inspector_prefab_section(const InspectorPrefabData& data) {
    ImGui::TextDisabled("Prefab: %s",data.uuid.c_str());
    if(data.missing)ImGui::TextColored(ImVec4(1.f,.65f,.2f,1.f),"Missing Prefab");
    auto action=InspectorPrefabAction::None;
    if(data.root&&data.inspectable) {
        for(const auto& [name,id]:data.overrides)ImGui::BulletText("Override: %s [%s]",name.c_str(),id.c_str());
        if(!data.overrides.empty()&&ImGui::Button("Revert Prefab Overrides"))return InspectorPrefabAction::Revert;
        ImGui::SameLine();if(ImGui::Button("Unpack Prefab"))action=InspectorPrefabAction::Unpack;
        ImGui::TextDisabled("Apply To Prefab, nested Prefab, Variant and structural overrides are not supported.");
    }return action;
}
InspectorPrefabResult apply_inspector_prefab(Scene& scene,EditorCommandStack& stack,EditorEditSession& session,
    EditorCommandContext& c,const EditorCommandScope& scope,const GameObjectId& id,InspectorPrefabAction action,bool editable) {
    if(action==InspectorPrefabAction::None)return {};
    if(!editable||scope!=c.command_scope()||stack.current_command_scope()!=scope||!stack.accepting_commands())
        return {{EditorCommandResult::failed("Expired or read-only Prefab Inspector target")}};
    auto state=sentwin::scene::inspect_prefab_overrides(scene,id);if(!state)return {{EditorCommandResult::failed("Prefab target missing")}};
    auto finished=InspectorEditController::finish_active(&scene,stack,session,c);if(!finished.command.success)return {finished};
    state=sentwin::scene::inspect_prefab_overrides(scene,id);
    if(!state) {
        finished.command=EditorCommandResult::failed("Prefab target missing after edit completion");
        return {finished};
    }
    std::string error;auto before=sentwin::scene::capture_subtree(scene,id,&error);
    auto after=action==InspectorPrefabAction::Revert?sentwin::scene::build_revert_all_prefab_snapshot(scene,*state,&error):std::nullopt;
    if(!before||(action==InspectorPrefabAction::Revert&&!after)) {
        finished.command=EditorCommandResult::failed(error);
        return {finished};
    }
    finished.command=stack.execute(std::make_unique<PrefabInstanceCommand>(scope,std::move(*before),std::move(after),
        state->identity,state->baseline,state->generation,action==InspectorPrefabAction::Revert?PrefabInstanceCommand::Action::RevertAll:PrefabInstanceCommand::Action::Unpack),c);
    return {finished,action==InspectorPrefabAction::Revert}; // even failed revert may have replaced addresses
}
}
