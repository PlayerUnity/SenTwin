#include "InspectorPanel.h"
#include "CameraComponentDrawer.h"
#include "DirectionalLightComponentDrawer.h"
#include "LocalLightComponentDrawer.h"
#include "InspectorPropertyEditCoordinator.h"
#include "InspectorEditController.h"
#include "TransformComponentDrawer.h"
#include "InspectorResourceController.h"
#include "UIComponentDrawers.h"
#include "BehaviorComponentDrawer.h"
#include "InspectorPrefabSection.h"
#include "../runtime/RuntimeBehaviorRegistry.h"
#include "HierarchyController.h"
#include "EditorTransaction.h"
#include "InspectorComponentMenu.h"
#include "EditorTheme.h"
#include "EditorIconAtlas.h"
#include "EditorI18n.h"
#include "../scene/Scene.h"
#include "../scene/ModelComponent.h"
#include "../scene/ScriptComponent.h"
#include "../core/Utf8Path.h"
#include "../core/Log.h"
#include <imgui.h>
#include <imgui_internal.h>
#include <algorithm>
#include <cstdio>

namespace sentwin::editor {
bool InspectorPanel::finish_edit(InspectorPanelFrame& f, InspectorPanelResult& result) {
    if (f.scene && f.names.owns_name_edit(f.edit_session)) {
        bool cancelled_ui_drag = false;
        const auto finished = f.names.prepare_name_edit(*f.scene, f.commands, f.edit_session, f.context, cancelled_ui_drag);
        if (!finished.success && !finished.reported) SENTWIN_WARN("Inspector name finish: {}", finished.error);
        return finished.success;
    }
    const auto finished=InspectorEditController::finish_active(f.scene,f.commands,f.edit_session,f.context);
    if (!f.edit_session.active()) f.names.clear_name_edit();
    result.cancel_ui_drag|=finished.cancelled_ui_drag;
    if(!finished.command.success&&!finished.command.reported)SENTWIN_WARN("Inspector edit finish: {}",finished.command.error);
    return finished.command.success;
}
void InspectorPanel::header(InspectorPanelFrame& f, GameObject& object, InspectorPanelResult& result) {
    bool active = object.active();
    if (ImGui::Checkbox("##InspectorObjectActive", &active)) {
        const auto edited = InspectorObjectController::set_active(*f.scene, f.commands, f.edit_session,
            f.context, {f.context.command_scope(), object.id()}, active, f.authoring && !f.selection.model_node());
        result.cancel_ui_drag |= edited.cancelled_ui_drag;
        if (!edited.command.success && !edited.command.reported)
            SENTWIN_ERROR("Cannot change GameObject Active: {}", edited.command.error);
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip(active ? "Active" : "Inactive");
    ImGui::SameLine();
    const bool owns_name_edit = f.names.owns_name_edit(f.edit_session) &&
        f.names.name_target() == object.id() && observed_edit_begin_ != 0 &&
        observed_edit_begin_ == f.edit_session.stats().began;
    if (!owns_name_edit && name_object_ != object.id()) {
        name_buffer_.fill('\0');
        std::snprintf(
            name_buffer_.data(), name_buffer_.size(),
            "%s", object.name().c_str());
        name_object_ = object.id();
    } else if (!owns_name_edit) {
        // Keep the persistent buffer synchronized with Undo/Redo and external
        // renames, but never overwrite text while ImGui owns the edit.
        const std::string buffered(name_buffer_.data());
        if (buffered != object.name()) {
            name_buffer_.fill('\0');
            std::snprintf(
                name_buffer_.data(), name_buffer_.size(),
                "%s", object.name().c_str());
        }
    }
    ImGui::SetNextItemWidth(-1.0f);
    const std::string before_frame = object.name();
    const bool name_changed = ImGui::InputText(
            "##GameObjectName",
            name_buffer_.data(),
            name_buffer_.size());
    const bool deactivated = ImGui::IsItemDeactivated() || ImGui::IsItemDeactivatedAfterEdit();
    const bool owns_keyboard = ImGui::IsItemActive() || ImGui::IsItemFocused() || deactivated;
    const bool activated = ImGui::IsItemActivated();
    const HierarchyNameEditEvent event{activated, deactivated,
        owns_keyboard && (ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter)),
        owns_keyboard && ImGui::IsKeyPressed(ImGuiKey_Escape), name_changed};
    // Hierarchy is drawn first. Its newly activated name field may have
    // replaced our old session before InputText reports our deactivation.
    // That old widget event must never finish the new shared transaction.
    if ((activated || !f.edit_session.active() || owns_name_edit) &&
        (event.any() || owns_name_edit) && (!activated || finish_edit(f,result)) &&
        f.scene && !f.selection.model_node()) {
        const auto result = f.names.edit_name(*f.scene, f.commands, f.edit_session, f.context,
            object.id(), before_frame, name_buffer_.data(), event);
        if (!result.success && !result.reported) SENTWIN_WARN("Object rename failed: {}", result.error);
    }
    if (f.authoring) {
        const std::string label = object.layer() == 0 ? "Default (0)" :
            "Layer " + std::to_string(object.layer());
        if (ImGui::BeginCombo("Physics Layer", label.c_str())) {
            for (int layer = 0; layer <= 31; ++layer) {
                const std::string item = layer == 0 ? "Default (0)" :
                    "Layer " + std::to_string(layer);
                if (ImGui::Selectable(item.c_str(), object.layer() == layer)) {
                    const auto edited = InspectorObjectController::set_layer(*f.scene, f.commands,
                        f.edit_session, f.context, {f.context.command_scope(), object.id()},
                        static_cast<std::uint8_t>(layer), f.authoring && !f.selection.model_node());
                    result.cancel_ui_drag |= edited.cancelled_ui_drag;
                    if (!edited.command.success && !edited.command.reported)
                        SENTWIN_ERROR("Cannot change GameObject Layer: {}", edited.command.error);
                }
            }
            ImGui::EndCombo();
        }
    } else {
        ImGui::Text("Physics Layer: %u", static_cast<unsigned>(object.layer()));
    }
}

bool InspectorPanel::component_header(
    GameObject& object,
    ComponentType component_type,
    const char* label,
    bool default_open) {
    std::vector<ComponentType> existing;
    for (const auto& descriptor : sentwin::editor::component_descriptors())
        if (object.has_component(descriptor.component_type))
            existing.push_back(descriptor.component_type);
    const auto removable = sentwin::editor::can_remove_component(
        existing, component_type);

    ImGui::PushID(static_cast<int>(component_type));
    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_AllowOverlap;
    if (default_open) flags |= ImGuiTreeNodeFlags_DefaultOpen;
    const std::string header_label =
        std::string(sentwin::editor::icons::component(component_type).empty()?"":"      ") +
        sentwin::editor::i18n::text(label) + "###" + label;
    const bool expanded = EditorTheme::section_header(header_label.c_str(), flags);
    const auto header_min=ImGui::GetItemRectMin();
    sentwin::editor::icons::draw(*ImGui::GetWindowDrawList(),
        ImVec2(header_min.x+EditorTheme::px(20),header_min.y+2),
        ImGui::GetTextLineHeight(),sentwin::editor::icons::component(component_type));
    const float button_width = ImGui::CalcTextSize("...").x +
        ImGui::GetStyle().FramePadding.x * 2.0f;
    ImGui::SameLine(std::max(
        ImGui::GetCursorPosX(),
        ImGui::GetWindowContentRegionMax().x - button_width));
    if (ImGui::SmallButton("...")) ImGui::OpenPopup("ComponentTitleMenu");
    if (ImGui::BeginPopup("ComponentTitleMenu")) {
        const bool can_remove = removable.allowed();
        if (ImGui::MenuItem(sentwin::editor::i18n::text("Remove Component"), nullptr, false, can_remove)) {
            remove_ = RemoveRequest{object.id(), component_type};
            ImGui::CloseCurrentPopup();
        }
        if (!can_remove && ImGui::IsItemHovered(
                ImGuiHoveredFlags_AllowWhenDisabled)) {
            const std::string reason =
                sentwin::editor::component_constraint_reason(removable);
            ImGui::SetTooltip("%s", reason.c_str());
        }
        ImGui::EndPopup();
    }
    ImGui::PopID();
    return expanded &&
        (!remove_ || remove_->object != object.id() || remove_->type != component_type);
}

std::string InspectorPanel::picker_scope(const EditorCommandContext& context, const GameObjectId& id) {
    return context.project_id + "|" + context.scene_id + "|" +
        std::to_string(context.scene_generation) + "|" + id.value();
}

const std::array<ComponentType, 18>& InspectorPanel::component_order() {
    static const std::array<ComponentType, 18> order{
        ComponentType::Transform, ComponentType::Model, ComponentType::MeshRenderer,
        ComponentType::Camera, ComponentType::DirectionalLight, ComponentType::PointLight, ComponentType::SpotLight, ComponentType::BoxCollider,
        ComponentType::SphereCollider, ComponentType::Rigidbody, ComponentType::UICanvas,
        ComponentType::UIRect, ComponentType::UIImage, ComponentType::UIText,
        ComponentType::UIButton, ComponentType::UIInputField, ComponentType::Behavior, ComponentType::Script};
    return order;
}

void InspectorPanel::reset() {
    for (auto* picker : {&component_picker_, &model_picker_, &material_picker_,
                         &texture_picker_, &font_picker_, &script_picker_}) picker->cancel();
    name_buffer_.fill('\0'); name_object_ = {}; add_object_ = {}; remove_.reset();
    scene_scope_.clear(); reset_ui_pending_ = true; observed_edit_begin_ = 0;
    model_material_picker_slot_.clear();
}

void InspectorPanel::validate(const InspectorPanelFrame& f) {
    const auto epoch=f.scripts?f.scripts->epoch():0;
    if(script_epoch_!=epoch) {
        script_epoch_=epoch; script_picker_.cancel(); component_picker_.cancel();
        reset_ui_pending_=true;
    }
    const auto scene_scope = picker_scope(f.context, {});
    if (scene_scope_ != scene_scope) { reset(); scene_scope_ = scene_scope; }
    f.names.validate_selection(f.scene, f.selection);
    const auto* object = f.scene ? f.scene->game_object(f.selection.primary_id()) : nullptr;
    if (name_object_.valid() && (!object || name_object_ != object->id())) {
        name_buffer_.fill('\0'); name_object_ = {}; reset_ui_pending_ = true;
    }
    const auto scope = object && !f.project_asset && f.authoring && !f.selection.model_node()
        ? picker_scope(f.context, object->id()) : std::string{};
    for (auto* picker : {&component_picker_, &model_picker_, &material_picker_,
                         &texture_picker_, &font_picker_, &script_picker_}) picker->validate(scope);
    if (object) {
        if (!object->has_component(ComponentType::Model)) model_picker_.cancel();
        if (!object->has_component(ComponentType::MeshRenderer)&&!object->has_component(ComponentType::Model)) material_picker_.cancel();
        if (!object->has_component(ComponentType::UIImage)) texture_picker_.cancel();
        if (!object->has_component(ComponentType::UIText)) font_picker_.cancel();
        if (!object->has_component(ComponentType::Script)) script_picker_.cancel();
    }
    // Removal requests are synchronous and consumed at the tail of this draw.
    remove_.reset();
}

void InspectorPanel::add_menu(InspectorPanelFrame& f, GameObject& object, InspectorPanelResult& result) {
    ImGui::Spacing(); ImGui::Separator();
    if (ImGui::Button(i18n::text("Add Component"), ImVec2(-1.0f, 0.0f))) {
        if (finish_edit(f,result)) {
            add_object_ = object.id();
            component_picker_.open("AddComponentPopup", picker_scope(f.context, object.id()),
                InspectorObjectController::component_items(*f.scene,object.id(),f.behaviors,f.scripts));
        }
    }
    if(f.scripts && f.authoring && !f.selection.model_node())
        if(const auto path=accept_script_asset_drop()) {
            const auto applied=f.scripts->drop(*f.scene,f.commands,f.edit_session,f.context,
                {f.context.command_scope(),object.id(),f.scripts->epoch()},
                &f.scene->asset_manager().asset_registry(),
                f.assets_root,*path,false,true);
            result.cancel_ui_drag|=applied.cancelled_ui_drag;
            if(!applied.command.success&&!applied.command.reported)SENTWIN_WARN("Script drop: {}",applied.command.error);
        }
    const auto chosen = draw_editor_picker("AddComponentPopup", i18n::text("Add Component"),
        component_picker_, picker_scope(f.context, object.id()));
    if (chosen && f.authoring && !f.selection.model_node() && add_object_ == object.id())
        result.component = InspectorComponentRequest{f.context.command_scope(), object.id(),
            InspectorComponentRequest::Kind::Add, ComponentType::Unknown, *chosen};
}

void InspectorPanel::submit_remove(InspectorPanelFrame& f, const GameObjectId& id, InspectorPanelResult& result) {
    const auto request = remove_; remove_.reset();
    if (!request || request->object != id || !f.authoring || !f.scene ||
        f.selection.model_node() || !f.scene->game_object(id)) return;
    result.component = InspectorComponentRequest{f.context.command_scope(), id,
        InspectorComponentRequest::Kind::Remove, request->type, {}};
}

void InspectorPanel::script(InspectorPanelFrame& f,GameObject& object,bool read_only,InspectorPanelResult& result) {
    const bool expanded=read_only?EditorTheme::section_header("Script",ImGuiTreeNodeFlags_DefaultOpen)
        :component_header(object,ComponentType::Script,"Script",true);
    if(!expanded)return;
    if(!f.scripts||!f.script_status){ImGui::TextDisabled("Script Inspector is unavailable.");return;}
    const ScriptInspectorTarget target{f.context.command_scope(),object.id(),f.scripts->epoch()};
    const auto value=ScriptInspectorController::read(*f.scene,target,f.context.command_scope());
    const auto* component=object.component<sentwin::scene::ScriptComponent>();
    if(!value||!component){ImGui::TextDisabled("Script target is no longer available.");return;}
    ScriptDrawerData data;data.target=target;data.snapshot=*value;
    const auto& status=*f.script_status;
    data.compilation=status.compilation;data.compile_state=status.state;data.feedback=status.feedback;data.diagnostics=status.diagnostics;
    data.manifest_error=f.scripts->error();
    data.runtime_state=sentwin::scene::script_runtime_state_name(component->runtime_state());
    data.runtime_diagnostic=component->runtime_diagnostic();
    data.runtime_failed=component->runtime_state()==sentwin::scene::ScriptRuntimeState::Failed;
    const auto& registry=f.scene->asset_manager().asset_registry();
    if(const auto* type=f.scripts->manifest().find(value->script_asset_uuid,value->script_type_id))data.selected_type=*type;
    const auto* asset=registry.find_by_uuid(value->script_asset_uuid);
    if(asset)data.source_path=sentwin::core::path_to_utf8(asset->relative_path);
    data.missing=!value->script_asset_uuid.empty()&&(!asset||asset->missing||!data.selected_type);
    data.choices={{"action:none","None",{},{},true,{}}};
    for(const auto* type:f.scripts->manifest().available_types(registry))for(const auto& uuid:type->source_asset_uuids) {
        const auto* source=registry.find_by_uuid(uuid);
        if(source&&!source->missing&&source->type==sentwin::assets::AssetType::CSharpScript)
            data.choices.push_back({type->type_id+"|"+uuid,type->type_name,sentwin::core::path_to_utf8(source->relative_path),"C# Scripts",true,{}});
    }
    const auto operations=draw_script_component_fields(data,script_picker_,picker_scope(f.context,object.id()),read_only);
    const auto consume=[&](const InspectorEditResult& edit){
        result.cancel_ui_drag|=edit.cancelled_ui_drag;
        if(!edit.command.success&&!edit.command.reported)SENTWIN_WARN("Script Inspector: {}",edit.command.error);
    };
    const bool editable=!read_only&&f.authoring&&!f.selection.model_node();
    // Binding changes end this frame's field intents: they describe the old type.
    if(operations.choice)consume(f.scripts->choose(*f.scene,f.commands,f.edit_session,f.context,target,&registry,*operations.choice,true,editable));
    else if(operations.drop)consume(f.scripts->drop(*f.scene,f.commands,f.edit_session,f.context,target,&registry,f.assets_root,*operations.drop,true,editable));
    else for(const auto& edit:operations.edits)consume(f.scripts->apply(*f.scene,f.commands,f.edit_session,f.context,edit,editable));
    result.script_sources.insert(result.script_sources.end(),operations.sources.begin(),operations.sources.end());
}

void InspectorPanel::draw(InspectorPanelFrame& f, InspectorPanelResult& result) {
    result = {};
    if (!f.names.owns_name_edit(f.edit_session)) f.names.clear_name_edit();
    const bool source_selected = f.selection.model_node().has_value();
    // Capture ownership before validate/reset can clear the UI observation.
    // The host also reconciles, but standalone/hidden Panels must reject stale targets.
    const bool owns_edit = f.edit_session.active() && observed_edit_begin_ != 0 &&
        observed_edit_begin_ == f.edit_session.stats().began &&
        f.edit_session.descriptor().source == EditorEditSource::Inspector;
    if (owns_edit) {
        if (f.scene && f.names.owns_name_edit(f.edit_session)) {
            const auto target = f.names.name_target();
            // Active rename validation must precede the generic target check,
            // including when this window is hidden or the Context is stale.
            const auto checked = f.names.edit_name(*f.scene, f.commands, f.edit_session, f.context,
                target, {}, {}, {});
            if (!checked.success && !checked.reported) SENTWIN_WARN("Inspector name validation: {}", checked.error);
        }
        const auto checked = InspectorEditController::validate_target(f.scene, f.edit_session, f.context);
        if (!checked.success && !checked.reported) SENTWIN_TRACE("Inspector stale edit: {}", checked.error);
        if (!f.edit_session.active()) f.names.clear_name_edit();
        if (f.edit_session.active() && f.edit_session.descriptor().component_type == ComponentType::Script &&
            script_epoch_ != (f.scripts ? f.scripts->epoch() : 0))
            f.edit_session.cancel_edit(f.context);
    }
    // This stays ahead of Begin: collapsed windows cannot retain stale pickers.
    validate(f);
    const bool visible = ImGui::Begin(i18n::window("Inspector"));
    if (reset_ui_pending_) {
        // Reset may happen outside a frame. Do not steal another panel's input.
        auto* window = ImGui::GetCurrentWindow();
        const ImGuiID name = window->GetID("##GameObjectName");
        const bool owned = GImGui->ActiveIdWindow && (GImGui->ActiveIdWindow == window ||
            ImGui::IsWindowChildOf(GImGui->ActiveIdWindow, window, true, false));
        const auto previous = owned ? GImGui->ActiveId : 0;
        if (owned) ImGui::ClearActiveID();
        if (GImGui->InputTextDeactivatedState.ID == name ||
            (previous && GImGui->InputTextDeactivatedState.ID == previous))
            GImGui->InputTextDeactivatedState.ClearFreeMemory();
        if (auto* text = ImGui::GetInputTextState(name)) text->ClearText();
        reset_ui_pending_ = false;
    }
    // Host reconciliation also runs before all panels. Widgets not submitted
    // while collapsed/read-only must not leave an Inspector transaction open.
    if (owns_edit && f.edit_session.active() && (!visible || f.project_asset || source_selected || !f.authoring ||
        f.selection.primary_id() != f.edit_session.descriptor().game_object_id))
        finish_edit(f,result);
    if (!visible) { assets_.deactivate(f.asset?f.asset->previews:nullptr); result.asset_edit=assets_.take_deactivation_edit();ImGui::End(); return; }
    if(f.project_asset) {
        AssetInspectorFrame fallback;fallback.path=f.asset_path;
        if(f.asset)fallback=*f.asset;
        fallback.editable=fallback.editable&&f.authoring;
        result.asset_edit=assets_.draw(fallback);
        ImGui::End();return;
    }
    assets_.deactivate(f.asset?f.asset->previews:nullptr);
    result.asset_edit=assets_.take_deactivation_edit();
    if (!f.authoring && !source_selected) {
        ImGui::TextDisabled("Play Mode: persistent Inspector editing is locked");
        if (auto* object = f.scene ? f.scene->game_object(f.selection.primary_id()) : nullptr) {
            ImGui::Separator(); ImGui::Text("Selected: %s", object->name().c_str());
            ImGui::TextDisabled("GameObjectId: %s", object->id().value().c_str());
            if (object->has_component(ComponentType::Script)) {
                ImGui::Separator(); script(f,*object,true,result);
            }
        }
        ImGui::End(); return;
    }
    auto* object = f.scene ? f.scene->game_object(f.selection.primary_id()) : nullptr;
    if (!object) {
        if (source_selected) ImGui::TextDisabled("Source Node is no longer available.");
        else ImGui::TextUnformatted(i18n::text("No GameObject selected"));
        ImGui::End(); return;
    }
    if (source_selected) {
        const auto selected_node = f.selection.model_node();
        const auto* model = object->component<ModelComponent>();
        const auto* instance = model ? model->runtime_instance() : nullptr;
        if (selected_node && instance && selected_node->game_object_id == object->id() &&
            selected_node->node_index < instance->nodes().size()) {
            const auto& node = instance->nodes()[selected_node->node_index];
            ImGui::TextUnformatted(i18n::text("Source Node (Read Only)")); ImGui::Separator();
            ImGui::Text("Name: %s", node.name.empty() ? "Unnamed Model Node" : node.name.c_str());
            ImGui::Text("Node Index: %u", selected_node->node_index);
            ImGui::TextDisabled("Owner GameObject: %s", object->name().c_str());
            if (node.parent_index == sentwin::assets::kInvalidModelNodeIndex) ImGui::TextDisabled("Parent Node: None");
            else ImGui::TextDisabled("Parent Node Index: %u", node.parent_index);
            ImGui::Text("Mesh Bindings: %zu", node.meshes.size());
            if (!node.source_node_path.empty()) ImGui::TextWrapped("Source Path: %s", node.source_node_path.c_str());
            ImGui::Spacing();
            ImGui::TextWrapped("%s", i18n::text("Imported source node; not a GameObject."));
            ImGui::TextWrapped("%s", i18n::text("Select its owner to edit Transform or components."));
            if (ImGui::Button(i18n::text("Select Owner"))) {
                f.selection.select(object->id()); f.names.clear_anchor();
            }
        } else ImGui::TextDisabled("Source Node is no longer available.");
        ImGui::End(); return;
    }
    const auto id = object->id();
    if(const auto prefab=read_inspector_prefab(*f.scene,id)) {
        const auto action=draw_inspector_prefab_section(*prefab);
        const auto applied=apply_inspector_prefab(*f.scene,f.commands,f.edit_session,f.context,
            f.context.command_scope(),id,action,f.authoring&&!f.selection.model_node());
        result.cancel_ui_drag|=applied.edit.cancelled_ui_drag;
        if(!applied.edit.command.success&&!applied.edit.command.reported)SENTWIN_WARN("Prefab Inspector: {}",applied.edit.command.error);
        if(applied.stop_drawing){ImGui::End();return;}
    }
    // Reacquire after any structural command, including Prefab changes.
    object = f.scene->game_object(id);
    if (!object) { ImGui::End(); return; }
    header(f, *object, result); ImGui::Separator();
    for (auto type : component_order()) {
        object = f.scene->game_object(id);
        if (!object) break;
        if (!object->has_component(type)) continue;
        const InspectorPropertyTarget target{f.context.command_scope(), id, type};
        const auto apply = [&](const auto& operations) {
            for (const auto& operation : operations) {
                const auto applied = InspectorPropertyEditCoordinator::apply(*f.scene,
                    f.commands, f.edit_session, f.context, operation, f.authoring && !f.selection.model_node());
                result.cancel_ui_drag |= applied.cancelled_ui_drag;
                if (!applied.command.success && !applied.command.reported)
                    SENTWIN_ERROR("Inspector property edit failed: {}", applied.command.error);
            }
        };
        if (type == ComponentType::Model || type == ComponentType::MeshRenderer) {
            const bool model = type == ComponentType::Model;
            if (!component_header(*object,type,model?"ModelComponent":"MeshRendererComponent")) continue;
            const InspectorResourceTarget resource{f.context.command_scope(),id,
                model?InspectorResourceKind::Model:InspectorResourceKind::Material};
            auto model_data=model?InspectorResourceController::read_model(*f.scene,resource,resource.scope):std::nullopt;
            auto mesh_data=!model?InspectorResourceController::read_mesh(*f.scene,resource,resource.scope):std::nullopt;
            if (!model_data && !mesh_data) { ImGui::TextDisabled("Resource target is no longer available."); continue; }
            auto& picker=model?model_picker_:material_picker_;
            const char* popup=model?"ModelAssetPicker":"MaterialAssetPicker";
            const char* title=i18n::text(model?"Select Model...":"Select Material...");
            const bool editable=f.authoring && !f.selection.model_node();
            const auto consume=[&](const InspectorEditResult& edited) {
                result.cancel_ui_drag |= edited.cancelled_ui_drag;
                if(!edited.command.success && !edited.command.reported)
                    SENTWIN_ERROR("Inspector resource edit failed: {}",edited.command.error);
            };
            const auto action=model?draw_model_reference_fields(*model_data):draw_mesh_renderer_reference_fields(*mesh_data);
            bool reference_event=action.kind==InspectorResourceAction::Kind::Clear || action.kind==InspectorResourceAction::Kind::Drop;
            if(action.kind==InspectorResourceAction::Kind::Select) {
                const auto finished=InspectorEditController::finish_active(f.scene,f.commands,f.edit_session,f.context);
                consume(finished);
                if(finished.command.success) picker.open(popup,picker_scope(f.context,id),
                    InspectorResourceController::picker_items(*f.scene,resource.kind),model?model_data->uuid:mesh_data->material_uuid);
            } else if(action.kind==InspectorResourceAction::Kind::Clear)
                consume(InspectorResourceController::bind(*f.scene,f.commands,f.edit_session,f.context,resource,{},editable));
            else if(action.kind==InspectorResourceAction::Kind::Drop)
                consume(InspectorResourceController::drop(*f.scene,f.commands,f.edit_session,f.context,resource,action.payload,f.model_drag_generation,editable));
            if(const auto chosen=draw_editor_picker(popup,title,picker,picker_scope(f.context,id))) {
                reference_event=true;
                consume(InspectorResourceController::choose(*f.scene,f.commands,f.edit_session,f.context,resource,*chosen,editable));
            }
            // A reference command may destroy the old runtime. Re-read only after all mutations.
            if(model) {
                if(reference_event)model_data=InspectorResourceController::read_model(*f.scene,resource,resource.scope);
                if(model_data) {
                    draw_model_runtime_fields(*model_data);
                    if(const auto event=draw_model_material_slots(*model_data,editable)) {
                        const InspectorResourceTarget slot{resource.scope,id,InspectorResourceKind::ModelMaterial,event->slot_id};
                        if(event->copy_source)result.material_copy=slot;
                        else if(event->action.kind==InspectorResourceAction::Kind::Select) {
                            const auto finished=InspectorEditController::finish_active(f.scene,f.commands,f.edit_session,f.context);consume(finished);
                            if(finished.command.success) {
                                model_material_picker_slot_=event->slot_id;
                                const auto* component=f.scene->game_object(id)->component<ModelComponent>();
                                const auto found=component->material_overrides().find(event->slot_id);
                                material_picker_.open("ModelMaterialPicker",picker_scope(f.context,id),
                                    InspectorResourceController::picker_items(*f.scene,InspectorResourceKind::ModelMaterial),
                                    found==component->material_overrides().end()?std::string{}:found->second);
                            }
                        } else if(event->action.kind==InspectorResourceAction::Kind::Clear)
                            consume(InspectorResourceController::bind(*f.scene,f.commands,f.edit_session,f.context,slot,{},editable));
                        else if(event->action.kind==InspectorResourceAction::Kind::Drop)
                            consume(InspectorResourceController::drop(*f.scene,f.commands,f.edit_session,f.context,slot,event->action.payload,{},editable));
                    }
                    const auto* component=f.scene->game_object(id)->component<ModelComponent>();
                    if(!component->runtime_instance()||!component->runtime_instance()->material_slot(model_material_picker_slot_))material_picker_.cancel();
                    if(const auto chosen=draw_editor_picker("ModelMaterialPicker",i18n::text("Select Material..."),material_picker_,picker_scope(f.context,id))) {
                        const InspectorResourceTarget slot{resource.scope,id,InspectorResourceKind::ModelMaterial,model_material_picker_slot_};
                        consume(InspectorResourceController::choose(*f.scene,f.commands,f.edit_session,f.context,slot,*chosen,editable));
                    }
                }
            } else {
                if(reference_event)mesh_data=InspectorResourceController::read_mesh(*f.scene,resource,resource.scope);
                if(mesh_data)if(const auto values=draw_mesh_renderer_material_fields(*mesh_data)) {
                    const auto applied=InspectorResourceController::apply_material_values(*f.scene,resource,resource.scope,mesh_data->material_uuid,*values,editable);
                    if(!applied.success && !applied.reported)SENTWIN_ERROR("Inspector material values failed: {}",applied.error);
                }
            }
        } else if (type == ComponentType::Transform) {
            if (!component_header(*object, type, "Transform")) continue;
            const InspectorTransformTarget transform_target{f.context.command_scope(),id};
            if (const auto data = InspectorEditController::read_local(*f.scene,transform_target,f.context.command_scope())) {
                const auto drawer = draw_transform_component_fields(transform_target,*data);
                if (drawer.reset) {
                    const auto reset = InspectorEditController::reset(*f.scene,f.commands,f.edit_session,f.context,
                        transform_target,f.authoring && !f.selection.model_node());
                    if (!reset.success && !reset.reported) SENTWIN_ERROR("Cannot reset Transform: {}",reset.error);
                }
                for (size_t item=0;item<drawer.count;++item) {
                    const auto edited = InspectorEditController::apply(*f.scene,f.commands,f.edit_session,f.context,
                        drawer.edits[item],f.authoring && !f.selection.model_node());
                    result.cancel_ui_drag |= edited.cancelled_ui_drag;
                    if (!edited.command.success && !edited.command.reported)
                        SENTWIN_ERROR("Inspector Transform edit failed: {}",edited.command.error);
                }
            } else ImGui::TextDisabled("Transform is no longer available.");
        } else if (type==ComponentType::UICanvas || type==ComponentType::UIRect || type==ComponentType::UIImage || type==ComponentType::UIText || type==ComponentType::UIButton || type==ComponentType::UIInputField) {
            using namespace sentwin::runtime::ui;
            const char* label=type==ComponentType::UICanvas?"UI Canvas":type==ComponentType::UIRect?"UI Rect":type==ComponentType::UIImage?"UI Image":type==ComponentType::UIText?"UI Text":type==ComponentType::UIInputField?"UI Input Field":"UI Button";
            const char* scope=type==ComponentType::UICanvas?"UICanvas":type==ComponentType::UIRect?"UIRect":type==ComponentType::UIImage?"UIImage":type==ComponentType::UIText?"UIText":type==ComponentType::UIInputField?"UIInputField":"UIButton";
            if(!component_header(*object,type,label))continue;
            auto data=InspectorPropertyEditCoordinator::read_ui(*f.scene,target,f.context.command_scope());
            if(!data){ImGui::TextDisabled("UI component is no longer available.");continue;}
            ImGui::PushID(scope);
            if(type==ComponentType::UICanvas)apply(draw_ui_canvas_fields(target,std::get<UiCanvasData>(*data)));
            else if(type==ComponentType::UIRect)apply(draw_ui_rect_fields(target,std::get<UiRectData>(*data)));
            else if(type==ComponentType::UIButton)apply(draw_ui_button_fields(target,std::get<UiButtonData>(*data),f.button_clicks));
            else if(type==ComponentType::UIInputField)apply(draw_ui_input_field_fields(target,std::get<UiInputFieldData>(*data)));
            else {
                const bool font=type==ComponentType::UIText;
                if(font)apply(draw_ui_text_content(target,std::get<UiTextData>(*data)));
                const InspectorResourceTarget resource{f.context.command_scope(),id,font?InspectorResourceKind::UIFont:InspectorResourceKind::UITexture};
                auto display=InspectorResourceController::read_ui_resource(*f.scene,resource,resource.scope);
                if(display){
                    auto& picker=font?font_picker_:texture_picker_;const char* popup=font?"UITextFontPicker":"UIImageTexturePicker";
                    const char* title=font?"Font":i18n::text("Select Texture...");
                    const auto consume=[&](const InspectorEditResult& edited){result.cancel_ui_drag|=edited.cancelled_ui_drag;
                        if(!edited.command.success&&!edited.command.reported)SENTWIN_ERROR("Inspector UI reference failed: {}",edited.command.error);};
                    const auto action=font?draw_ui_font_reference(*display):draw_ui_image_reference(*display);
                    if(action.kind==InspectorResourceAction::Kind::Select){
                        const auto finished=InspectorEditController::finish_active(f.scene,f.commands,f.edit_session,f.context);consume(finished);
                        if(finished.command.success)picker.open(popup,picker_scope(f.context,id),InspectorResourceController::picker_items(*f.scene,resource.kind),display->uuid.empty()?"action:none":display->uuid);
                    }else if(action.kind==InspectorResourceAction::Kind::Clear)consume(InspectorResourceController::bind(*f.scene,f.commands,f.edit_session,f.context,resource,{},f.authoring&&!f.selection.model_node()));
                    else if(action.kind==InspectorResourceAction::Kind::Drop)consume(InspectorResourceController::drop(*f.scene,f.commands,f.edit_session,f.context,resource,action.payload,{},f.authoring&&!f.selection.model_node()));
                    const auto chosen=draw_editor_picker(popup,title,picker,picker_scope(f.context,id));
                    if(chosen)consume(InspectorResourceController::choose(*f.scene,f.commands,f.edit_session,f.context,resource,*chosen,f.authoring&&!f.selection.model_node()));
                    if(chosen||action.kind!=InspectorResourceAction::Kind::None)display=InspectorResourceController::read_ui_resource(*f.scene,resource,resource.scope);
                    if(display)draw_ui_resource_warning(*display,font);
                }
                // Resource operations can finish/cancel a shared UI Editor preview.
                data=InspectorPropertyEditCoordinator::read_ui(*f.scene,target,f.context.command_scope());
                if(data){if(font)apply(draw_ui_text_style(target,std::get<UiTextData>(*data)));else apply(draw_ui_image_fields(target,std::get<UiImageData>(*data)));}
            }
            ImGui::PopID();
        } else if (type == ComponentType::BoxCollider || type == ComponentType::SphereCollider) {
            if(!component_header(*object,type,type==ComponentType::BoxCollider?"Box Collider":"Sphere Collider"))continue;
            if(const auto data=InspectorPropertyEditCoordinator::read_collider(*f.scene,target,f.context.command_scope()))
                apply(draw_collider_component_fields(target,*data));
            else ImGui::TextDisabled("Collider properties are unavailable.");
        } else if (type == ComponentType::Rigidbody) {
            if(!component_header(*object,type,"Rigidbody"))continue;
            if(const auto data=InspectorPropertyEditCoordinator::read_rigidbody(*f.scene,target,f.context.command_scope()))
                apply(draw_rigidbody_component_fields(target,*data));
            else ImGui::TextDisabled("Rigidbody properties are unavailable.");
        } else if (type == ComponentType::Camera) {
            if (!component_header(*object, type, "CameraComponent")) continue;
            if (const auto data = InspectorPropertyEditCoordinator::read_camera(*f.scene, target, f.context.command_scope()))
                apply(draw_camera_component_fields(target, *data));
            else ImGui::TextDisabled("Camera properties are unavailable.");
        } else if (type == ComponentType::PointLight || type == ComponentType::SpotLight) {
            const bool point = type == ComponentType::PointLight;
            if (!component_header(*object, type, point ? "PointLightComponent" : "SpotLightComponent")) continue;
            if (point) {
                if (const auto data = InspectorPropertyEditCoordinator::read_point_light(*f.scene, target, target.scope))
                    apply(draw_point_light_component_fields(target, *data));
                const auto status=f.point_shadows?f.point_shadows(f.scene->runtime_scene_scope(),id):sentwin::scene::PointShadowStatus{};
                ImGui::TextWrapped("%s",i18n::text(sentwin::scene::point_shadow_state_text(status.state)));
                if(status.resolution_fallback)ImGui::TextWrapped("%s",i18n::text("Requested resolution unavailable; using previous allocation."));
                if(status.resolution)ImGui::Text("%s: %u | %s: %u",i18n::text("Actual resolution"),status.resolution,i18n::text("Casters"),status.casters);
                if(status.near_plane>0)ImGui::Text("Near / Far: %.4f / %.3f",status.near_plane,status.far_plane);
                ImGui::Text("%s: %u | %s: %u",i18n::text("Updated faces"),status.faces,i18n::text("Draw calls"),status.draw_calls);
                if(status.depth_reused)ImGui::TextDisabled("%s",i18n::text("Shadow depth reused; receiver parameters remain live."));
            } else if (const auto data = InspectorPropertyEditCoordinator::read_spot_light(*f.scene, target, target.scope)) {
                apply(draw_spot_light_component_fields(target, *data));
                ImGui::Checkbox(i18n::text("Show spot depth map"),&show_spot_depth_);
                const auto status=f.spot_shadows?f.spot_shadows(f.scene->runtime_scene_scope(),id,show_spot_depth_):sentwin::scene::SpotShadowStatus{};
                ImGui::TextWrapped("%s",i18n::text(sentwin::scene::spot_shadow_state_text(status.state)));
                if(status.resolution_fallback)ImGui::TextWrapped("%s",i18n::text("Requested resolution unavailable; using previous allocation."));
                if(status.resolution)ImGui::Text("%s: %u | %s: %u | %s: %u",i18n::text("Actual resolution"),status.resolution,
                    i18n::text("Casters"),status.casters,i18n::text("Draw calls"),status.draw_calls);
                if(status.near_plane>0)ImGui::Text("Near / Far: %.4f / %.3f",status.near_plane,status.far_plane);
                if(show_spot_depth_ && status.debug_texture) {
                    const float size=std::min(ImGui::GetContentRegionAvail().x,ImGui::GetFontSize()*12.f);
                    ImGui::Image(static_cast<ImTextureID>(status.debug_texture),ImVec2(size,size));
                    ImGui::TextWrapped("%s",i18n::text("Red channel: projected depth, not linear distance. No GPU readback."));
                }
            }
        } else if (type == ComponentType::DirectionalLight) {
            if (!component_header(*object, type, "DirectionalLightComponent")) continue;
            if (const auto data = InspectorPropertyEditCoordinator::read_light(*f.scene, target, f.context.command_scope()))
                apply(draw_directional_light_component_fields(target, *data));
            else ImGui::TextDisabled("Directional Light properties are unavailable.");
        } else if(type==ComponentType::Script) script(f,*object,false,result);
        else if(type==ComponentType::Behavior) {
            if(!component_header(*object,type,"Behavior",true))continue;
            const auto* component=object->component<sentwin::scene::BehaviorComponent>();
            const auto captured=component?sentwin::scene::capture_component_snapshot(*component):std::nullopt;
            if(captured) {
                const auto& value=std::get<sentwin::scene::BehaviorSnapshot>(*captured);
                const auto* descriptor=f.behaviors?f.behaviors->find(value.behavior_type_id):nullptr;
                apply(draw_behavior_component_fields(target,value,descriptor?descriptor->display_name:std::string{},!f.authoring));
            }
        }
    }
    object = f.scene->game_object(id);
    if (object) { add_menu(f, *object, result); submit_remove(f, id, result); }
    auto* input_window = GImGui->ActiveIdWindow;
    auto* window = ImGui::GetCurrentWindow();
    if (!f.edit_session.active()) observed_edit_begin_ = 0;
    else if (input_window && (input_window == window ||
        ImGui::IsWindowChildOf(input_window, window, true, false)))
        observed_edit_begin_ = f.edit_session.stats().began;
    ImGui::End();
}
} // namespace sentwin::editor
