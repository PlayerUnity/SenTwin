#include "ModelComponentDrawer.h"
#include "EditorI18n.h"
#include "EditorTheme.h"
#include "InspectorResourceSlot.h"
#include "ProjectDragPayloads.h"
#include <imgui.h>

namespace sentwin::editor {
InspectorResourceAction draw_model_reference_fields(const ModelComponentDisplay& d) {
    using State = ModelComponentDisplay::State;
    const char* status = "Unbound";
    auto tone = InspectorSlotTone::Neutral;
    switch (d.state) {
    case State::Unassigned: break;
    case State::Loading: status = "Loading"; break;
    case State::Missing: status = "Model Missing"; tone = InspectorSlotTone::Missing; break;
    case State::Failed: status = "Load Failed"; tone = InspectorSlotTone::Failed; break;
    case State::Cancelled: status = "Cancelled"; break;
    case State::Ready: status = "Bound"; break;
    }
    inspector_slot_summary("Model", d.filename, status, tone, d.state == State::Missing);
    InspectorResourceAction result;
    if (ImGui::BeginDragDropTarget()) {
        if (const auto* p=ImGui::AcceptDragDropPayload(project_drag_payload::model)) {
            if(p->Data && p->DataSize>0) result={InspectorResourceAction::Kind::Drop,
                std::vector<char>(static_cast<const char*>(p->Data),static_cast<const char*>(p->Data)+p->DataSize)};
        }
        ImGui::EndDragDropTarget();
    }
    const auto action = inspector_slot_actions(i18n::text("Select Model..."), i18n::text("Clear Model"));
    if (action != InspectorResourceAction::Kind::None) result.kind = action;
    if (!d.uuid.empty() && inspector_slot_details("InspectorModelDetails")) {
        inspector_slot_detail("UUID", d.uuid);
        inspector_slot_detail("Path", d.path);
        if (d.state == State::Missing)
            inspector_slot_detail("Fallback", i18n::text("GameObject placeholder (not rendered)"));
    }
    return result;
}
void draw_model_runtime_fields(const ModelComponentDisplay& d,
    std::span<const InspectorMissingReference> missing_textures) {
    if (!d.has_runtime) return;
    ImGui::Text("Nodes: %zu",d.nodes);
    if (d.state != ModelComponentDisplay::State::Ready) {
        ImGui::ProgressBar(d.progress,ImVec2(-1,0));
        ImGui::TextDisabled("Initial Coverage: %s",d.complete_lod0?"Complete LOD0":"Visible low LOD outline");
    }
    for(const auto& warning:missing_textures) {
        ImGui::PushID(warning.material_uuid.c_str());ImGui::PushID(warning.label.c_str());
        inspector_slot_summary(warning.label.c_str(), warning.name, "Texture Missing", InspectorSlotTone::Missing, false, true);
        if (inspector_slot_details("InspectorModelTextureDetails")) {
            inspector_slot_detail("UUID", warning.uuid);
            inspector_slot_detail("Material UUID", warning.material_uuid);
            inspector_slot_detail("Path", warning.path);
            inspector_slot_detail("Reason", i18n::text("Texture UUID is unavailable; reference retained."));
            inspector_slot_detail("Fallback", warning.fallback);
        }
        ImGui::PopID();ImGui::PopID();
    }
}
bool model_material_slots_header(size_t count) {
    const auto title = std::string(i18n::text("Materials")) + " (" +
        std::to_string(count) + ")###ModelMaterialSlots";
    if (!EditorTheme::section_header(title.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) return false;
    ImGui::SetItemTooltip("%s", i18n::text("Bindings affect this object only. Edit shared content in Project Material Inspector."));
    if (count) return true;
    ImGui::TextDisabled("%s", i18n::text("Material slots are available after the Model loads."));
    return false;
}

std::optional<ModelMaterialAction> draw_model_material_slots(std::span<const ModelMaterialSlotDisplay> slots,
    bool editable, const InspectorMaterialPreview& preview) {
    std::optional<ModelMaterialAction> result;
    const auto push_slot_id = [&](size_t index) {
        const auto& slot = slots[index];
        if (slot.bindable || slot.orphan) ImGui::PushID(slot.id.c_str());
        else ImGui::PushID(static_cast<int>(index)); // disabled ambiguous source row
    };
    const auto draw_slot = [&](size_t index) {
        const auto& slot = slots[index];
        push_slot_id(index);

        const auto ordinal = std::string(i18n::text("Slot")) + " " + std::to_string(index + 1);
        std::string label = slot.source_name.empty() ? ordinal : slot.source_name;
        if (!slot.orphan && slot.duplicate_source_name) {
            const auto slash = slot.node_path.find_last_of('/');
            const auto leaf = slash == std::string::npos ? slot.node_path : slot.node_path.substr(slash + 1);
            label = (leaf.empty() ? ordinal : leaf) + " / " + label;
        }
        if (slot.orphan) label = i18n::text("Unmatched Slot");

        const bool can_select = editable && slot.bindable;
        const bool can_clear = editable && !slot.uuid.empty();
        using State = assets::MaterialResourceState;
        const bool inherited = !slot.orphan && slot.uuid.empty() &&
            (slot.status.state == State::Resolved || !slot.effective_uuid.empty());
        const char* unavailable = nullptr;
        if (slot.orphan) unavailable = "Unmatched source slot: override retained, not applied.";
        else if (!slot.bindable) unavailable = "Source identity is missing or ambiguous; binding is read-only.";
        else if (!editable) unavailable = "Read Only";
        const char* state = slot.orphan ? "Not Applied" :
            slot.status.state != State::Resolved ? inspector_material_binding_label(slot.status.state) :
            !can_select ? "Read Only" : slot.label.empty() ?
                (inherited ? "Inherit source material" : "Bound") : nullptr;
        auto row = inspector_material_row({
            .slot = label.c_str(), .name = slot.label, .state = state,
            .tone = inspector_material_tone(slot.status.state), .inherited = inherited,
            .can_select = can_select, .can_clear = can_clear, .can_copy = can_select,
            .clear_action = slot.orphan ? "Clear Material" : "Restore Source Material",
            .unavailable_reason = unavailable ? i18n::text(unavailable) : nullptr,
            .preview_uuid = !slot.orphan && inspector_material_has_preview(slot.status.state)
                ? slot.effective_uuid : std::string_view{},
        }, preview, project_drag_payload::material, "InspectorModelMaterialDetails", [&] {
            inspector_slot_detail("Slot", std::to_string(index + 1));
            inspector_slot_detail("Source", slot.source_name);
            inspector_slot_detail("Node", slot.node_path);
            if (!slot.node_path.empty()) inspector_slot_detail("Submesh", std::to_string(slot.submesh_index));
            inspector_slot_detail("UUID", slot.effective_uuid.empty() ? slot.uuid : slot.effective_uuid);
            inspector_slot_detail("Path", slot.path);
            inspector_slot_detail("Mesh UUID", slot.mesh_uuid);
            if (unavailable) ImGui::TextWrapped("%s", i18n::text(unavailable));
            if (slot.orphan) inspector_slot_detail("Status", i18n::text(inspector_material_binding_label(slot.status.state)));
            inspector_slot_detail("Reason", slot.status.diagnostic);
            if (slot.missing) inspector_slot_detail("Fallback", "material:missing (magenta)");
            else if (slot.status.state == State::ParseFailed && slot.status.last_good_available)
                inspector_slot_detail("Fallback", i18n::text("Last valid Material"));
        });
        if (row.action.kind != InspectorResourceAction::Kind::None || row.copy_source)
            result = ModelMaterialAction{slot.id, std::move(row.action), row.copy_source};
        ImGui::PopID();
    };
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(slots.size()));
    // The details live in the row's popup, outside the fixed-height list.
    // Keep submitting its owner when the viewport scrolls away from that row.
    if (ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId)) {
        for (size_t index = 0; index < slots.size(); ++index) {
            push_slot_id(index);
            const bool open = ImGui::IsPopupOpen("MaterialSlotMenu");
            ImGui::PopID();
            if (!open) continue;
            clipper.IncludeItemByIndex(static_cast<int>(index));
            break;
        }
    }
    while (clipper.Step())
        for (int index = clipper.DisplayStart; index < clipper.DisplayEnd; ++index)
            draw_slot(static_cast<size_t>(index));
    return result;
}
}
