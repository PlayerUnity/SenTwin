#include "MeshRendererComponentDrawer.h"
#include "InspectorResourceSlot.h"
#include "LinearColorEdit.h"
#include "ProjectDragPayloads.h"

namespace sentwin::editor {
InspectorResourceAction draw_mesh_renderer_reference_fields(const MeshRendererComponentDisplay& d,
    bool editable, const InspectorMaterialPreview& preview) {
    const char* mesh_state = d.mesh_uuid.empty() ? "Unbound" :
        d.mesh_load_failed ? "Load Failed" : d.missing_mesh ? "Mesh Missing" : "Bound";
    const auto mesh_tone = d.mesh_load_failed ? InspectorSlotTone::Failed :
        d.missing_mesh ? InspectorSlotTone::Missing : InspectorSlotTone::Neutral;
    inspector_slot_summary("Mesh", d.mesh_name, mesh_state, mesh_tone, false, true);
    if (!d.mesh_uuid.empty() && inspector_slot_details("InspectorMeshDetails")) {
        inspector_slot_detail("UUID", d.mesh_uuid);
        inspector_slot_detail("Path", d.mesh_path);
        if (d.mesh_load_failed) ImGui::TextWrapped("%s", i18n::text("Mesh Renderer could not resolve this Mesh."));
        else if (d.missing_mesh) ImGui::TextWrapped("%s", i18n::text("Mesh UUID is unavailable; reference retained."));
        inspector_slot_detail("Fallback", d.mesh_fallback);
    }
    const char* state = d.status.state != assets::MaterialResourceState::Resolved || d.material_name.empty()
        ? inspector_material_binding_label(d.status.state) : !editable ? "Read Only" : nullptr;
    auto result = inspector_material_row({
        .slot = i18n::text("Material"), .name = d.material_name, .state = state,
        .tone = inspector_material_tone(d.status.state), .can_select = editable,
        .can_clear = editable && !d.material_uuid.empty(),
        .unavailable_reason = editable ? nullptr : i18n::text("Read Only"),
        .preview_uuid = inspector_material_has_preview(d.status.state) ? d.material_uuid : std::string_view{},
    }, preview, project_drag_payload::material, "InspectorMaterialDetails", [&] {
        inspector_slot_detail("UUID", d.material_uuid);
        inspector_slot_detail("Path", d.material_path);
        inspector_slot_detail("Reason", d.status.diagnostic);
        inspector_slot_detail("Fallback", d.material_fallback);
        ImGui::TextWrapped("%s", i18n::text("Edit shared Material content in Project Inspector; this component only changes its binding."));
        ImGui::BeginDisabled();
        auto material = d.material;
        float color[3]{material.base_color.r, material.base_color.g, material.base_color.b};
        linear_color_edit3(i18n::text("Base Color"), color);
        ImGui::SliderFloat("Roughness", &material.roughness, 0, 1);
        ImGui::SliderFloat("Metallic", &material.metallic, 0, 1);
        ImGui::EndDisabled();
    });
    return std::move(result.action);
}

std::optional<ModelMaterialAction> draw_embedded_material_slots(
    const std::vector<ModelMaterialSlotDisplay>& slots, bool editable, const InspectorMaterialPreview& preview) {
    std::optional<ModelMaterialAction> action;
    for (std::size_t index = 0; index < slots.size(); ++index) {
        const auto& slot = slots[index];
        ImGui::PushID(slot.id.c_str());
        const auto label = slot.orphan ? std::string(i18n::text("Unmatched Slot")) :
            std::string(i18n::text("Material")) + " " + std::to_string(index + 1);
        const char* reason = slot.orphan ? "Unmatched source slot: override retained, not applied." :
            !slot.bindable ? "The source Model Prefab version is unavailable." : !editable ? "Read Only" : nullptr;
        using State = assets::MaterialResourceState;
        const char* state = slot.orphan ? "Not Applied" : !slot.bindable ? "Missing Prefab" :
            slot.status.state != State::Resolved ? inspector_material_binding_label(slot.status.state) :
            !editable ? "Read Only" : slot.uuid.empty() ? "Inherit source material" : "Instance Override";
        auto row = inspector_material_row({
            .slot = label.c_str(), .name = slot.label, .state = state,
            .tone = inspector_material_tone(slot.status.state),
            .inherited = !slot.orphan && slot.uuid.empty(),
            .can_select = editable && slot.bindable,
            .can_clear = editable && !slot.uuid.empty(),
            .clear_action = slot.orphan ? "Clear Material" : "Restore Source Material",
            .unavailable_reason = reason ? i18n::text(reason) : nullptr,
            .preview_uuid = !slot.orphan && inspector_material_has_preview(slot.status.state)
                ? slot.effective_uuid : std::string_view{},
        }, preview, project_drag_payload::material, "InspectorEmbeddedMaterialDetails", [&] {
            inspector_slot_detail("Slot", slot.id);
            inspector_slot_detail("Mesh UUID", slot.mesh_uuid);
            inspector_slot_detail("UUID", slot.effective_uuid);
            inspector_slot_detail("Path", slot.path);
            inspector_slot_detail("Reason", slot.status.diagnostic);
            if (slot.missing && !slot.orphan) inspector_slot_detail("Fallback", "material:missing (magenta)");
            if (reason) ImGui::TextWrapped("%s", i18n::text(reason));
        });
        if (row.action.kind != InspectorResourceAction::Kind::None)
            action = ModelMaterialAction{slot.id, std::move(row.action)};
        ImGui::PopID();
    }
    return action;
}
}
