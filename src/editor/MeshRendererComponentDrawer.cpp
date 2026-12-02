#include "MeshRendererComponentDrawer.h"
#include "EditorI18n.h"
#include "LinearColorEdit.h"
#include "EditorTheme.h"
#include "ProjectDragPayloads.h"
#include <imgui.h>
#include <array>
#include <cstdio>

namespace sentwin::editor {
InspectorResourceAction draw_mesh_renderer_reference_fields(const MeshRendererComponentDisplay& d) {
    InspectorResourceAction result;
    ImGui::TextDisabled("MeshRef: %s",d.mesh_uuid.empty()?"None":d.mesh_uuid.c_str());
    if(d.missing_mesh) EditorTheme::draw_missing_asset_warning("Mesh",d.mesh_uuid,"mesh:primitive:cube");
    ImGui::Text("Material: %s",d.material_name.empty()?"None":d.material_name.c_str());
    ImGui::TextDisabled("%s",i18n::text(assets::material_resource_state_label(d.status.state)));
    if(!d.status.diagnostic.empty())ImGui::TextWrapped("%s",d.status.diagnostic.c_str());
    if(!d.material_uuid.empty())ImGui::TextDisabled("UUID: %s",d.material_uuid.c_str());
    if(!d.material_path.empty()) ImGui::TextWrapped("Path: %s",d.material_path.c_str());
    if(ImGui::BeginDragDropTarget()) {
        if(const auto* p=ImGui::AcceptDragDropPayload(project_drag_payload::material))
            if(p->Data && p->DataSize>1) result={InspectorResourceAction::Kind::Drop,
                std::vector<char>(static_cast<const char*>(p->Data),static_cast<const char*>(p->Data)+p->DataSize)};
        ImGui::EndDragDropTarget();
    }
    // Keep binding actions on their own row: an absolute path/long UUID must
    // not push Select/Clear outside the Inspector's clipped content area.
    if(ImGui::Button(i18n::text("Select Material..."))) result.kind=InspectorResourceAction::Kind::Select;
    ImGui::SameLine();
    if(ImGui::Button(i18n::text("Clear Material"))) result.kind=InspectorResourceAction::Kind::Clear;
    return result;
}
std::optional<Material> draw_mesh_renderer_material_fields(const MeshRendererComponentDisplay& d) {
    const bool readonly=true;
    ImGui::TextWrapped("%s",i18n::text("Edit shared Material content in Project Inspector; this component only changes its binding."));
    if(readonly) {
        if(d.missing_material) EditorTheme::draw_missing_asset_warning("Material",d.material_uuid,"material:missing (magenta)");
        else if(d.default_material&&(d.material_uuid.empty()||d.material_uuid=="material:default")) ImGui::TextDisabled("Default Material is read-only. Assign a Material asset to edit it.");
        ImGui::BeginDisabled();
    }
    auto material=d.material;float color[3]{material.base_color.r,material.base_color.g,material.base_color.b};
    bool changed=linear_color_edit3(i18n::text("Base Color"),color);
    if(changed) material.base_color={color[0],color[1],color[2]};
    changed=ImGui::SliderFloat("Roughness",&material.roughness,0,1)||changed;
    changed=ImGui::SliderFloat("Metallic",&material.metallic,0,1)||changed;
    if(readonly) ImGui::EndDisabled();
    return changed&&!readonly?std::optional<Material>{material}:std::nullopt;
}
}
