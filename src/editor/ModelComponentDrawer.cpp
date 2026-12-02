#include "ModelComponentDrawer.h"
#include "EditorI18n.h"
#include "EditorTheme.h"
#include "ProjectDragPayloads.h"
#include <imgui.h>

namespace sentwin::editor {
InspectorResourceAction draw_model_reference_fields(const ModelComponentDisplay& d) {
    InspectorResourceAction result;
    ImGui::TextDisabled("ModelRef: %s",d.uuid.empty()?"None":d.uuid.c_str());
    if (!d.path.empty()) {
        ImGui::TextDisabled("Asset: %s",d.filename.c_str());
        ImGui::TextWrapped("Path: %s",d.path.c_str());
    }
    if (ImGui::BeginDragDropTarget()) {
        if (const auto* p=ImGui::AcceptDragDropPayload(project_drag_payload::model)) {
            if(p->Data && p->DataSize>0) result={InspectorResourceAction::Kind::Drop,
                std::vector<char>(static_cast<const char*>(p->Data),static_cast<const char*>(p->Data)+p->DataSize)};
        }
        ImGui::EndDragDropTarget();
    }
    if(ImGui::Button(i18n::text("Select Model..."))) result.kind=InspectorResourceAction::Kind::Select;
    ImGui::SameLine();
    if(ImGui::Button(i18n::text("Clear Model"))) result.kind=InspectorResourceAction::Kind::Clear;
    return result;
}
void draw_model_runtime_fields(const ModelComponentDisplay& d) {
    if(!d.has_runtime) {
        if(d.state==ModelComponentDisplay::State::Missing)
            EditorTheme::draw_missing_asset_warning("Model",d.uuid,"GameObject placeholder (not rendered)");
        else ImGui::TextDisabled(d.state==ModelComponentDisplay::State::Unassigned ?
            "Model is Unassigned" : "Runtime Model Instance is loading");
        return;
    }
    ImGui::Text("Nodes: %zu",d.nodes);
    if(d.state==ModelComponentDisplay::State::Ready) ImGui::TextDisabled("Initial State: Render Ready");
    else {
        const char* state=d.state==ModelComponentDisplay::State::Failed?"Failed":
            d.state==ModelComponentDisplay::State::Cancelled?"Cancelled":"Loading";
        ImGui::Text("Initial State: %s",state); ImGui::ProgressBar(d.progress,ImVec2(-1,0));
        ImGui::TextDisabled("Initial Coverage: %s",d.complete_lod0?"Complete LOD0":"Visible low LOD outline");
    }
    for(const auto& warning:d.missing_textures) {
        ImGui::PushID(warning.material_uuid.c_str());ImGui::PushID(warning.label.c_str());
        EditorTheme::draw_missing_asset_warning(warning.label.c_str(),warning.uuid,warning.fallback.c_str());
        ImGui::PopID();ImGui::PopID();
    }
}
std::optional<ModelMaterialAction> draw_model_material_slots(const ModelComponentDisplay& d,bool editable) {
    std::optional<ModelMaterialAction> result;
    ImGui::SeparatorText(i18n::text("Material Slots"));
    ImGui::TextWrapped("%s",i18n::text("Bindings affect this object only. Edit shared content in Project Material Inspector."));
    if(d.material_slots.empty())ImGui::TextDisabled("%s",i18n::text("Material slots are available after the Model loads."));
    for(size_t index=0;index<d.material_slots.size();++index) {
        const auto& slot=d.material_slots[index];
        if(slot.bindable||slot.orphan)ImGui::PushID(slot.id.c_str());
        else ImGui::PushID(static_cast<int>(index)); // disabled ambiguous source row
        ImGui::TextWrapped("%s / %s / %s %u",slot.node_path.c_str(),slot.source_name.c_str(),
            i18n::text("Submesh"),slot.submesh_index);
        if(slot.orphan)ImGui::TextWrapped("%s",i18n::text("Unmatched source slot: override retained, not applied."));
        else if(!slot.bindable)ImGui::TextWrapped("%s",i18n::text("Source identity is missing or ambiguous; binding is read-only."));
        ImGui::TextWrapped("%s: %s",i18n::text("Material"),slot.label.c_str());
        if(ImGui::IsItemHovered()) {
            ImGui::BeginTooltip();ImGui::TextWrapped("%s",slot.effective_uuid.empty()?slot.uuid.c_str():slot.effective_uuid.c_str());
            ImGui::TextWrapped("%s",slot.path.c_str());ImGui::TextWrapped("%s",slot.mesh_uuid.c_str());ImGui::EndTooltip();
        }
        if(editable&&slot.bindable&&ImGui::BeginDragDropTarget()) {
            if(const auto* p=ImGui::AcceptDragDropPayload(project_drag_payload::material))
                if(p->Data&&p->DataSize>1)result=ModelMaterialAction{slot.id,
                    {InspectorResourceAction::Kind::Drop,{static_cast<const char*>(p->Data),static_cast<const char*>(p->Data)+p->DataSize}}};
            ImGui::EndDragDropTarget();
        }
        ImGui::TextDisabled("%s",i18n::text(assets::material_resource_state_label(slot.status.state)));
        if(!slot.status.diagnostic.empty())ImGui::TextWrapped("%s",slot.status.diagnostic.c_str());
        if(slot.missing)EditorTheme::draw_missing_asset_warning("Material",slot.effective_uuid.empty()?slot.uuid:slot.effective_uuid,"material:missing (magenta)");
        ImGui::BeginDisabled(!editable||!slot.bindable);
        if(ImGui::Button(i18n::text("Select Material...")))result=ModelMaterialAction{slot.id,{InspectorResourceAction::Kind::Select}};
        ImGui::EndDisabled();ImGui::SameLine();
        ImGui::BeginDisabled(!editable||slot.uuid.empty());
        if(ImGui::Button(i18n::text("Clear Material")))result=ModelMaterialAction{slot.id,{InspectorResourceAction::Kind::Clear}};
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!editable||!slot.bindable);
        if(ImGui::Button(i18n::text("Create editable material copy")))result=ModelMaterialAction{slot.id,{},true};
        ImGui::EndDisabled();
        ImGui::PopID();
    }
    return result;
}
}
