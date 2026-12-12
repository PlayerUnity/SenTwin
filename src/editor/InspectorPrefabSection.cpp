#include "InspectorPrefabSection.h"
#include "PrefabInstanceCommand.h"
#include "GameObjectPropertyCommands.h"
#include "HierarchyCommandGroup.h"
#include "SetMaterialReferenceCommand.h"
#include "TransformCommand.h"
#include "EditorI18n.h"
#include "../core/Utf8Path.h"
#include "../scene/ComponentPropertyRegistry.h"
#include "../scene/Scene.h"
#include "../scene/PrefabOverrideService.h"
#include "../scene/MeshRendererComponent.h"
#include "../scene/TransformComponent.h"
#include <imgui.h>
#include <algorithm>
namespace sentwin::editor {
namespace {
using namespace sentwin::scene;
constexpr auto camera_fov = ComponentPropertyId::CameraFieldOfViewDegrees;

std::optional<InspectorPrefabFovValues> fov_values(
    const Scene& scene, const PrefabData& baseline, const PrefabNodeId& id, const GameObjectId& object) {
    const auto node = std::ranges::find(baseline.nodes, id, &PrefabNodeData::id);
    if (node == baseline.nodes.end()) return std::nullopt;
    const auto snapshot = std::ranges::find_if(node->components, [](const auto& component) {
        return std::holds_alternative<CameraSnapshot>(component);
    });
    if (snapshot == node->components.end()) return std::nullopt;
    const auto value = read_property(scene, object, ComponentType::Camera, camera_fov);
    if (!value.success || !value.value) return std::nullopt;
    const auto* instance = std::get_if<float>(&*value.value);
    if (!instance) return std::nullopt;
    return InspectorPrefabFovValues{std::get<CameraSnapshot>(*snapshot).field_of_view_degrees, *instance};
}

std::unique_ptr<IEditorCommand> revert_model_field(const Scene& scene, const PrefabOverrideState& state,
    const PrefabOverrideEntry& target, const EditorCommandContext& context) {
    const auto same_field = [&](const auto& entry) {
        return entry.node_id == target.node_id && entry.property_id == target.property_id &&
            entry.stable_slot_id == target.stable_slot_id;
    };
    if (std::ranges::none_of(state.entries, same_field)) return {};
    const auto mapped = std::ranges::find(state.identity.nodes, target.node_id, &PrefabInstanceNodeLink::prefab_node_id);
    const auto baseline = std::ranges::find(state.baseline->nodes, target.node_id, &PrefabNodeData::id);
    if (mapped == state.identity.nodes.end() || baseline == state.baseline->nodes.end()) return {};
    const auto& id = mapped->game_object_id;
    const auto* object = scene.game_object(id);
    if (!object) return {};
    if (target.property_id == "game_object.name")
        return std::make_unique<RenameGameObjectCommand>(context.scene_id, id, object->name(), baseline->name);
    if (target.property_id == "game_object.active")
        return std::make_unique<SetGameObjectActiveCommand>(context.scene_id, id, object->active(), baseline->active);
    if (target.property_id == prefab_component_override_id(ComponentPropertyId::MeshRendererMaterialReference)) {
        const auto* renderer = scene.embedded_model_renderer(id);
        if (!renderer) return {};
        auto slot = *find_asset_reference_slot(ComponentType::MeshRenderer, ComponentPropertyId::MeshRendererMaterialReference);
        slot.stable_slot_id = target.stable_slot_id;
        slot.embedded_generation = renderer->embedded_model()->generation;
        const auto before = read_asset_reference(scene, id, slot);
        if (!before.value || before.value->empty()) return {};
        return std::make_unique<SetMaterialReferenceCommand>(context.project_id, context.scene_id,
            context.scene_generation, id, std::move(slot), *before.value, AssetReferenceValue{});
    }
    const auto transform = std::ranges::find_if(baseline->components, [](const auto& value) {
        return std::holds_alternative<TransformSnapshot>(value);
    });
    const auto* current = object->component<TransformComponent>();
    if (transform == baseline->components.end() || !current) return {};
    auto next = current->local_transform();
    const auto& original = std::get<TransformSnapshot>(*transform).local;
    TransformCommandOperation operation;
    if (target.property_id == kPrefabPositionProperty) {
        next.position = original.position;
        operation = TransformCommandOperation::Position;
    } else if (target.property_id == kPrefabRotationProperty) {
        next.rotation = original.rotation;
        operation = TransformCommandOperation::Rotation;
    } else if (target.property_id == kPrefabScaleProperty) {
        next.scale = original.scale;
        operation = TransformCommandOperation::Scale;
    } else return {};
    return std::make_unique<TransformCommand>(context.scene_id, id, current->local_transform(), next, operation);
}
}

std::optional<InspectorPrefabData> read_inspector_prefab(const Scene& scene,const GameObjectId& id) {
    const auto* link=scene.prefab_instance_link(id);if(!link)return {};
    InspectorPrefabData data;data.uuid=link->prefab_asset_uuid.uuid;data.missing=link->missing_prefab;data.root=link->instance_root_id==id;
    data.nested_outer = link->source_prefab && !link->source_prefab->nested_models.empty();
    if (const auto* root = scene.prefab_instance_link(link->instance_root_id))
        data.nested_inner = root->outer_instance_root_id.valid();
    if (scene.is_generated_model_prefab_member(id)) {
        data.generated = true;
        data.skinned = link->source_prefab && model_prefab_has_skin(*link->source_prefab);
        const auto* binding = link->source_prefab ? model_prefab_binding(*link->source_prefab) : nullptr;
        const auto* source = binding ?
            scene.asset_manager().persistent_artifact_registry().find_model_prefab(binding->prefab.uuid) : nullptr;
        data.variant = binding && binding->prefab != link->prefab_asset_uuid;
        data.missing |= !source || !binding || source->model_generation != binding->generation;
        if (data.variant) {
            data.base_name = source ? sentwin::core::path_to_utf8(source->source_path.filename()) : binding->prefab.uuid;
            const auto* row = scene.asset_manager().asset_registry().find_by_uuid(data.uuid);
            data.missing |= !row || row->missing || row->type != sentwin::assets::AssetType::Prefab;
            if (row) data.source_path = sentwin::core::path_to_utf8(row->relative_path);
        } else if (source) data.source_path = sentwin::core::path_to_utf8(source->source_path.filename());
        data.sync_error = scene.generated_prefab_sync_error();
    } else if (const auto* asset = scene.asset_manager().asset_registry().find_by_uuid(data.uuid);
        asset && asset->type == sentwin::assets::AssetType::Prefab)
        data.source_path = sentwin::core::path_to_utf8(asset->relative_path);
    if(data.root || data.generated)if(const auto state=sentwin::scene::inspect_prefab_overrides(scene,link->instance_root_id)) {
        data.inspectable = true;
        for (const auto& entry : state->entries) {
            if (!data.root && entry.node_id != link->prefab_node_id) continue;
            const auto mapped = std::ranges::find(state->identity.nodes, entry.node_id,
                &sentwin::scene::PrefabInstanceNodeLink::prefab_node_id);
            const auto* object = mapped == state->identity.nodes.end() ? nullptr : scene.game_object(mapped->game_object_id);
            auto values = object && entry.property_id == prefab_component_override_id(camera_fov)
                ? fov_values(scene, *state->baseline, entry.node_id, object->id()) : std::nullopt;
            std::string slot_label;
            if (object && !entry.orphan && !entry.stable_slot_id.empty())
                if (const auto* mesh = scene.embedded_model_renderer(object->id())) {
                    const auto& slots = mesh->embedded_model()->slots;
                    const auto slot = std::ranges::find(slots, entry.stable_slot_id, &EmbeddedModelSlot::slot_id);
                    if (slot != slots.end())
                        slot_label = std::string(i18n::text("Material")) + " " + std::to_string(slot - slots.begin() + 1);
                }
            data.overrides.push_back({entry, object ? object->name() : entry.node_id.value, values, std::move(slot_label)});
        }
    }return data;
}
void draw_disabled_prefab_apply(std::string_view reason) {
    ImGui::BeginDisabled();
    ImGui::SmallButton(i18n::text("Preview Apply"));
    ImGui::EndDisabled();
    ImGui::TextWrapped("%.*s", static_cast<int>(reason.size()), reason.data());
}

InspectorPrefabAction draw_inspector_prefab_section(const InspectorPrefabData& data, bool editable, std::string_view apply_blocked,
    std::optional<sentwin::scene::PrefabOverrideEntry>& preview_field,
    std::optional<sentwin::scene::PrefabOverrideEntry>& revert_field) {
    ImGui::TextWrapped("%s · %s", i18n::text(data.variant ? "Prefab Variant" : "Prefab source"),
        data.source_path.empty() ? data.uuid.c_str() : data.source_path.c_str());
    if (!data.source_path.empty()) ImGui::SetItemTooltip("%s", data.uuid.c_str());
    if (data.missing) ImGui::TextColored(ImVec4(1.f,.65f,.2f,1.f), "%s", i18n::text("Missing Prefab"));
    if (data.generated) {
        if (data.nested_inner) ImGui::TextDisabled("%s", i18n::text("Nested Model Prefab"));
        if (data.variant) ImGui::TextWrapped("%s · %s", i18n::text("Read-only model base"), data.base_name.c_str());
        if (!data.sync_error.empty()) {
            ImGui::TextWrapped("%s · %s", i18n::text("Model Prefab Sync Failed"), data.sync_error.c_str());
            ImGui::BeginDisabled(!editable);
            const bool retry = ImGui::SmallButton(i18n::text("Retry Sync"));
            ImGui::EndDisabled();
            if (retry) return InspectorPrefabAction::RetrySync;
        }
        if (!data.overrides.empty() && ImGui::TreeNodeEx("##ModelPrefabOverrides",
            ImGuiTreeNodeFlags_DefaultOpen, "%s", i18n::text("Prefab Overrides"))) {
            for (const auto& row : data.overrides) {
                ImGui::PushID(row.entry.node_id.value.c_str());
                ImGui::PushID(row.entry.property_id.c_str());
                ImGui::PushID(row.entry.stable_slot_id.c_str());
                if (!row.entry.structural) {
                    ImGui::BeginDisabled(!editable);
                    if (ImGui::SmallButton(i18n::text("Revert"))) revert_field = row.entry;
                    ImGui::EndDisabled();
                    ImGui::SameLine();
                }
                ImGui::TextWrapped("%s · %s", row.slot_label.empty() ? i18n::text(row.entry.display_name.c_str()) :
                    row.slot_label.c_str(), row.node_name.c_str());
                if (!row.entry.stable_slot_id.empty())
                    ImGui::SetItemTooltip("%s", row.entry.stable_slot_id.c_str());
                if (data.variant && data.root) {
                    if (!row.slot_label.empty() && apply_blocked.empty()) {
                        if (ImGui::SmallButton(i18n::text("Preview Apply"))) preview_field = row.entry;
                    } else {
                        draw_disabled_prefab_apply(apply_blocked.empty() ?
                            i18n::text("Only available material slot overrides support Variant Apply.") : apply_blocked);
                    }
                }
                ImGui::PopID();
                ImGui::PopID();
                ImGui::PopID();
            }
            ImGui::TreePop();
        }
        if (data.root && (!data.variant || (data.overrides.empty() && !apply_blocked.empty())))
            draw_disabled_prefab_apply(apply_blocked);
        if (data.root && data.inspectable) {
            ImGui::BeginDisabled(!editable || data.nested_inner || data.skinned);
            const bool unpack = ImGui::Button(i18n::text("Unpack Prefab"));
            ImGui::EndDisabled();
            ImGui::SetItemTooltip("%s", i18n::text(data.skinned ? "Rigged Model Prefab links are required by the skin." :
                data.nested_inner ? "Unpack the outer Prefab first." :
                "Remove the template link and keep the instance's current values."));
            if (unpack) return InspectorPrefabAction::Unpack;
        }
        return revert_field ? InspectorPrefabAction::RevertField : InspectorPrefabAction::None;
    }
    if (!data.root || !data.inspectable) {
        if (!apply_blocked.empty()) draw_disabled_prefab_apply(apply_blocked);
        return InspectorPrefabAction::None;
    }

    const auto fov_id = prefab_component_override_id(camera_fov);
    bool has_apply_row = false;
    for (const auto& [entry, name, values, slot_label] : data.overrides) {
        if (entry.property_id != fov_id) {
            ImGui::TextWrapped("%s · %s", i18n::text(entry.display_name.c_str()), name.c_str());
            ImGui::SetItemTooltip("%s", entry.property_id.c_str());
            continue;
        }
        has_apply_row = true;
        ImGui::PushID(entry.node_id.value.c_str());
        ImGui::TextWrapped("%s · %s", i18n::text("Camera Field of View"), name.c_str());
        ImGui::SetItemTooltip("%s", entry.node_id.value.c_str());
        if (values) {
            ImGui::TextWrapped("%s %.2f°  ·  %s %.2f°",
                i18n::text("Template baseline"), values->template_baseline,
                i18n::text("Instance value"), values->instance_value);
        }
        const bool enabled = values && apply_blocked.empty();
        ImGui::BeginDisabled(!enabled);
        if (ImGui::SmallButton(i18n::text("Preview Apply"))) preview_field = entry;
        ImGui::EndDisabled();
        ImGui::SetItemTooltip("%s", i18n::text("Review this field before writing it back to the source Prefab."));
        if (!values && apply_blocked.empty())
            ImGui::TextWrapped("%s", i18n::text("Camera values are unavailable. Reload the Prefab and preview again."));
        ImGui::PopID();
    }
    if (has_apply_row && !apply_blocked.empty())
        ImGui::TextWrapped("%.*s", static_cast<int>(apply_blocked.size()), apply_blocked.data());
    else if (!has_apply_row && !apply_blocked.empty())
        draw_disabled_prefab_apply(apply_blocked);

    const auto* unpack = i18n::text(data.nested_outer ? "Unpack Outer Prefab" : "Unpack Prefab");
    ImGui::BeginDisabled(!editable);
    auto action = InspectorPrefabAction::None;
    if (!data.overrides.empty() && !data.nested_outer) {
        if (ImGui::Button(i18n::text("Revert Prefab Overrides"))) action = InspectorPrefabAction::Revert;
        ImGui::SetItemTooltip("%s", i18n::text("Discard this instance's overrides and restore template values."));
        const float unpack_width = ImGui::CalcTextSize(unpack).x + ImGui::GetStyle().FramePadding.x * 2.0f;
        if (ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + unpack_width <=
            ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x)
            ImGui::SameLine();
    }
    if (ImGui::Button(unpack)) action = InspectorPrefabAction::Unpack;
    ImGui::SetItemTooltip("%s", i18n::text(data.nested_outer ?
        "Detach the outer template and retain every nested model source link." :
        "Remove the template link and keep the instance's current values."));
    ImGui::EndDisabled();
    return action;
}
InspectorPrefabResult apply_inspector_prefab(Scene& scene,EditorCommandStack& stack,EditorEditSession& session,
    EditorCommandContext& c,const EditorCommandScope& scope,const GameObjectId& id,InspectorPrefabAction action,bool editable,
    const std::optional<PrefabOverrideEntry>& revert_field) {
    if(action==InspectorPrefabAction::None)return {};
    if(!editable||scene.asset_manager().project_context().runtime_read_only||
        scope!=c.command_scope()||stack.current_command_scope()!=scope||!stack.accepting_commands())
        return {{EditorCommandResult::failed("Expired or read-only Prefab Inspector target")}};
    const auto* link = scene.prefab_instance_link(id);
    if (!link || (action != InspectorPrefabAction::RevertField && link->instance_root_id != id))
        return {{EditorCommandResult::failed("Prefab target missing")}};
    if (action == InspectorPrefabAction::RevertField && link->instance_root_id != id &&
        (!revert_field || revert_field->node_id != link->prefab_node_id))
        return {{EditorCommandResult::failed("Prefab override belongs to another object")}};
    const auto root = link->instance_root_id;
    const auto baseline = link->source_prefab;
    if (action == InspectorPrefabAction::Unpack && baseline && model_prefab_has_skin(*baseline))
        return {{EditorCommandResult::failed("Rigged Model Prefab links are required by the skin.")}};
    auto finished=InspectorEditController::finish_active(&scene,stack,session,c);if(!finished.command.success)return {finished};
    auto state=sentwin::scene::inspect_prefab_overrides(scene,root);
    if(!state || state->baseline != baseline) {
        finished.command=EditorCommandResult::failed("Prefab target missing after edit completion");
        return {finished};
    }
    if (action == InspectorPrefabAction::RevertField) {
        auto command = revert_field && model_prefab_binding(*state->baseline) ?
            revert_model_field(scene, *state, *revert_field, c) : nullptr;
        if (!command) return {finished};
        std::vector<std::unique_ptr<IEditorCommand>> commands;
        commands.push_back(std::move(command));
        finished.command = stack.execute(std::make_unique<HierarchyCommandGroup>(
            "Revert Prefab Override", c.scene_id, std::move(commands)), c);
        return {finished};
    }
    std::string error;auto before=sentwin::scene::capture_subtree(scene,id,&error);
    if (before && action == InspectorPrefabAction::Unpack)
        scene.capture_generated_prefab_links(*before);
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
