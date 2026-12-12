#define IMGUI_DEFINE_MATH_OPERATORS
#include "HierarchyPanel.h"
#include "HierarchyPresentation.h"
#include "EditorHierarchyFilter.h"
#include "EditorTheme.h"
#include "EditorI18n.h"
#include "ProjectDragPayloads.h"
#include "EditorTransaction.h"
#include "../core/FrameDiagnostics.h"
#include "../core/Utf8Path.h"
#include "../core/Log.h"
#include "../scene/Scene.h"
#include "../scene/ModelComponent.h"
#include "../scene/CameraComponent.h"
#include "../scene/DirectionalLightComponent.h"
#include "../scene/PointLightComponent.h"
#include "../scene/SpotLightComponent.h"
#include "../scene/TransformComponent.h"
#include "../scene/MeshRendererComponent.h"
#include "../scene/UICanvasComponent.h"
#include "../scene/UIRectComponent.h"
#include "../scene/UIImageComponent.h"
#include "../scene/UITextComponent.h"
#include "../scene/UIButtonComponent.h"
#include <imgui_internal.h>
#include <algorithm>
#include <chrono>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace sentwin::editor {
namespace {
const ModelInstanceNode* model_root(const ModelInstance* instance) {
    return instance && instance->root_node() < instance->nodes().size()
        ? &instance->nodes()[hierarchy_model_display_root(instance->nodes(), instance->root_node())] : nullptr;
}

const ModelInstance* model_source(const GameObject& object) {
    const auto* model = object.component<ModelComponent>();
    return model ? model->runtime_instance() : nullptr;
}
}

void HierarchyPanel::start_hierarchy_object_drag(HierarchyPanelFrame& frame, const GameObject& object) {
    if (!frame.scene || !frame.authoring || hierarchy_drag_cancelled_) return;
    if (hierarchy_drag_payload_.empty()) {
        const auto drag = frame.controller.begin_drag(*frame.scene, frame.selection, object.id(), frame.command_context.command_scope());
        if (!drag) return;
        hierarchy_pending_selection_id_ = {};
        frame.result.show_object_inspector = true;
        hierarchy_drag_payload_ = sentwin::editor::encode_hierarchy_drag(*drag);
    }
    ImGui::SetDragDropPayload(sentwin::editor::kHierarchyObjectDragPayload, hierarchy_drag_payload_.c_str(),
        hierarchy_drag_payload_.size()+1, ImGuiCond_Once);
    ImGui::Text("Move %zu selected object(s)", frame.selection.size());
}

void HierarchyPanel::accept_hierarchy_object_drop(HierarchyPanelFrame& frame, const ImGuiPayload& payload,const GameObjectId& target,
    sentwin::editor::HierarchyReparentDropZone zone,ImVec2 min,ImVec2 max) {
    if(!frame.scene || hierarchy_drag_cancelled_)return;
    const auto drag=sentwin::editor::decode_hierarchy_drag(payload.Data,payload.DataSize,frame.command_context.command_scope());
    auto preview = drag ? frame.controller.preview_drop(*frame.scene, *drag, frame.command_context.command_scope(), target, zone)
        : sentwin::editor::HierarchyDropPreview{{}, "Expired Project/Scene drag identity"};
    auto& drop = preview.drop;
    const char* reason = preview.reason.c_str();
    const bool valid=drop.has_value();
    const auto color=ImGui::GetColorU32(valid?ImGuiCol_DragDropTarget:ImGuiCol_PlotHistogram);
    auto* draw=ImGui::GetWindowDrawList();
    using Zone=sentwin::editor::HierarchyReparentDropZone;
    if(zone==Zone::Onto||zone==Zone::RootEnd)draw->AddRect(min,max,color,0,ImDrawFlags_None,EditorTheme::px(2));
    else {const float y=zone==Zone::Above?min.y:max.y;draw->AddLine({min.x,y},{max.x,y},color,EditorTheme::px(2));}
    hierarchy_drag_hovered_=true;
    if(!valid) {ImGui::SetMouseCursor(ImGuiMouseCursor_NotAllowed);ImGui::SetTooltip("%s",reason);}
    else {
        const auto& first=drop->requests.front();
        const auto* parent=frame.scene->game_object(first.target_parent_id);
        ImGui::SetTooltip("Move %zu root(s)\nParent: %s\nSibling index: %zu\n%s",drop->requests.size(),
            parent?parent->name().c_str():"Scene Root",first.target_sibling_index,
            drop->changed?"Keep World Transform":"No change (no Undo entry)");
    }
    if(hierarchy_drag_assist_.expand(target,!hierarchy_expanded_ids_.contains(target),valid&&zone==Zone::Onto,ImGui::GetTime()))
        hierarchy_expanded_ids_.insert(target);
    if(payload.IsDelivery() && valid && drop->changed)hierarchy_object_drop_=std::move(drop);
}

bool HierarchyPanel::hierarchy_selection_can_delete(const HierarchyPanelFrame& frame) const {
    return frame.authoring && frame.controller.can_delete(frame.scene, frame.selection);
}

void HierarchyPanel::request_hierarchy_delete_selection(HierarchyPanelFrame& frame) {
    if (hierarchy_selection_can_delete(frame)) hierarchy_multi_delete_requests_ = frame.controller.delete_roots(*frame.scene, frame.selection);
}

void HierarchyPanel::begin_rename_game_object(HierarchyPanelFrame& frame, const GameObject& object) {
    if (!frame.authoring || frame.selection.model_node()) return;
    begin_rename(object);
}

void HierarchyPanel::append_hierarchy_model_rows(
    const GameObjectId& object_id, const ModelInstance& instance,
    uint32_t node_index, int depth,
    std::vector<HierarchyFlatRow>& rows) {
    if (node_index >= instance.nodes().size()) return;
    const auto filtered = hierarchy_visible_model_nodes_.find(object_id);
    if (hierarchy_filter_active_ &&
        (filtered == hierarchy_visible_model_nodes_.end() ||
         !filtered->second.contains(node_index))) return;
    const auto& node = instance.nodes()[node_index];
    if (!hierarchy_model_node_is_helper(instance.nodes(), node_index)) {
        rows.push_back({object_id, node_index, depth, true});
        const auto expanded = hierarchy_expanded_model_nodes_.find(object_id);
        if (!hierarchy_filter_active_ && (expanded == hierarchy_expanded_model_nodes_.end() ||
            !expanded->second.contains(node_index))) return;
        ++depth;
    }
    for (uint32_t child : node.children)
        append_hierarchy_model_rows(object_id, instance, child, depth, rows);
}

void HierarchyPanel::append_hierarchy_object_rows(HierarchyPanelFrame& frame,
    const GameObjectId& id, int depth,
    std::vector<HierarchyFlatRow>& rows) {
    const GameObject* object = frame.scene ? frame.scene->game_object(id) : nullptr;
    if (!object || !hierarchy_object_visible(id)) return;
    rows.push_back({id, 0, depth, false});
    hierarchy_drawn_ids_.push_back(id);
    const bool open = hierarchy_filter_active_ ||
        hierarchy_force_open_ids_.contains(id) ||
        hierarchy_expanded_ids_.contains(id);
    if (!open) return;
    for (const GameObjectId& child : object->children())
        append_hierarchy_object_rows(frame, child, depth + 1, rows);
    const auto* instance = model_source(*object);
    if (const auto* root = model_root(instance)) {
        // The GameObject is the model's root row. Project its children at the next depth.
        for (const auto child : root->children)
            append_hierarchy_model_rows(id, *instance, child, depth + 1, rows);
    }
}

void HierarchyPanel::draw_flat_model_node(HierarchyPanelFrame& frame, const HierarchyFlatRow& row) {
    GameObject* object = frame.scene ? frame.scene->game_object(row.object_id) : nullptr;
    auto* model = object ? object->component<ModelComponent>() : nullptr;
    ModelInstance* instance = model ? model->runtime_instance() : nullptr;
    if (!instance || row.model_node_index >= instance->nodes().size()) return;
    const auto& node = instance->nodes()[row.model_node_index];
    ImGui::PushID(row.object_id.value().c_str());
    ImGui::PushID(static_cast<int>(row.model_node_index));
    const auto& selected_node = frame.selection.model_node();
    const bool previous_open = hierarchy_expanded_model_nodes_[row.object_id]
        .contains(row.model_node_index);
    const auto result=sentwin::editor::draw_hierarchy_row({
        node.name.empty()?sentwin::editor::i18n::text("Unnamed Model Node"):node.name.c_str(),
        row.depth,sentwin::editor::HierarchyRowKind::SourceNode,sentwin::editor::HierarchyRowState::None,
        hierarchy_model_node_has_visible_children(instance->nodes(), node),hierarchy_filter_active_||previous_open,
        selected_node && selected_node->game_object_id==row.object_id && selected_node->node_index==row.model_node_index,
        frame.scene->game_object_active_in_hierarchy(row.object_id)});
    if (!hierarchy_filter_active_ && result.open) hierarchy_expanded_model_nodes_[row.object_id]
        .insert(row.model_node_index);
    else if(!hierarchy_filter_active_) hierarchy_expanded_model_nodes_[row.object_id]
        .erase(row.model_node_index);
    if (result.name_clicked) {
        hierarchy_pending_selection_id_={};
        if (frame.controller.select_source(*frame.scene, frame.selection, row.object_id, row.model_node_index)) {
            frame.result.show_object_inspector = true;
            if (result.double_clicked) request_scene_framing(frame);
        }
    }
    if(result.arrow_clicked) {
        hierarchy_pending_selection_id_={};
        auto& paths=hierarchy_observation_.expanded_nodes;
        std::erase_if(paths,[&](const auto& value) {
            return value.object_id==row.object_id.value() && value.source_path==node.source_node_path;
        });
        if(result.open && !node.source_node_path.empty()) paths.push_back({row.object_id.value(),node.source_node_path});
    }
    if(ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
        frame.controller.select_source(*frame.scene, frame.selection, row.object_id, row.model_node_index);
        frame.controller.clear_anchor();
        frame.result.show_object_inspector = true;
        hierarchy_context_source_node_=true;
        hierarchy_row_right_clicked_=true;
        hierarchy_context_target_=sentwin::editor::hierarchy_create_target(frame.command_context.command_scope(),
            sentwin::editor::HierarchyCreateRegion::ObjectRow,row.object_id);
    }
    ImGui::PopID();
    ImGui::PopID();
}

void HierarchyPanel::draw_game_object_node(HierarchyPanelFrame& frame, GameObject& object) {
    if (!hierarchy_object_visible(object.id())) return;
    if (!hierarchy_flat_mode_) hierarchy_drawn_ids_.push_back(object.id());
    ImGui::PushID(object.id().value().c_str());

    ModelComponent* model = object.component<ModelComponent>();
    ModelInstance* model_instance =
        model ? model->runtime_instance() : nullptr;
    const auto* source_root = model_root(model_instance);
    const bool has_children = !object.children().empty() ||
        (source_root && hierarchy_model_node_has_visible_children(model_instance->nodes(), *source_root));
    bool open = false;
    if (renaming_game_object_id_ == object.id()) {
        ImGui::SetNextItemWidth(
            std::max(80.0f, ImGui::GetContentRegionAvail().x));
        if (hierarchy_rename_focus_requested_) {
            ImGui::SetKeyboardFocusHere();
        }
        const std::string before_frame = object.name();
        const bool changed = ImGui::InputText(
            "##Rename",
            hierarchy_rename_buffer_.data(),
            hierarchy_rename_buffer_.size(),
            ImGuiInputTextFlags_AutoSelectAll);
        if (ImGui::IsItemActivated() || ImGui::IsItemActive()) {
            hierarchy_rename_activated_ = true;
            hierarchy_rename_focus_requested_ = false;
        }
        process_name_item(frame,
            object, before_frame, hierarchy_rename_buffer_.data(), changed);
        // Focus is applied when ImGui submits the input item. On the first
        // frame the edit transaction may not have begun yet; do not discard
        // the field until it has actually activated and then finished.
        if (hierarchy_rename_activated_ &&
            (!frame.edit_session.active() ||
             frame.controller.name_target() != object.id())) {
            renaming_game_object_id_ = {};
            hierarchy_rename_focus_requested_ = false;
            hierarchy_rename_activated_ = false;
        }
    } else {
        using Kind=sentwin::editor::HierarchyRowKind;
        using State=sentwin::editor::HierarchyRowState;
        State state=State::None;
        if(model) {
            if(!model->model_ref().valid()) state=State::Unassigned;
            else if(model_instance && !model_instance->render_ready()) {
                state=model_instance->initial_load_state()==ModelInitialLoadState::Failed?State::Failed:
                    model_instance->initial_load_state()==ModelInitialLoadState::Cancelled?State::Cancelled:State::Loading;
            } else if(!model_instance) {
                const bool missing=std::any_of(frame.scene->missing_model_instances().begin(),frame.scene->missing_model_instances().end(),
                    [&](const auto& candidate){return candidate.game_object_id==object.id();});
                state=missing?State::Missing:State::Loading;
            }
        }
        const auto kind=model?Kind::ModelInstance:object.component<CameraComponent>()?Kind::Camera:
            (object.component<DirectionalLightComponent>() || object.component<sentwin::scene::PointLightComponent>() ||
                object.component<sentwin::scene::SpotLightComponent>())?Kind::Light:
            object.component<UICanvasComponent>()||object.component<UIRectComponent>()?Kind::UI:Kind::Object;
        const auto ui_icon=object.component<UIButtonComponent>()?"ui_button":
            object.component<UITextComponent>()?"ui_text":object.component<UIImageComponent>()?"ui_image":"";
        const auto row=sentwin::editor::draw_hierarchy_row({object.name().empty()?"GameObject":object.name().c_str(),
            hierarchy_flat_depth_,kind,state,has_children,
            hierarchy_expanded_ids_.contains(object.id())||hierarchy_force_open_ids_.contains(object.id())||hierarchy_filter_active_,
            frame.selection.contains(object.id())&&!frame.selection.model_node(),frame.scene->game_object_active_in_hierarchy(object.id()),ui_icon});
        open=row.open;
        if (has_children && !hierarchy_filter_active_) {
            if (open) hierarchy_expanded_ids_.insert(object.id());
            else hierarchy_expanded_ids_.erase(object.id());
        }
        const bool row_double_clicked = row.double_clicked;
        const bool row_left_clicked = row.name_clicked;
        const ImVec2 row_min = ImGui::GetItemRectMin();
        const ImVec2 row_max = ImGui::GetItemRectMax();
        const ImVec2 mouse = ImGui::GetMousePos();
        const auto in_rect = [&](const ImVec2& min, const ImVec2& max) {
            return mouse.x >= min.x && mouse.x < max.x &&
                mouse.y >= min.y && mouse.y < max.y &&
                ImGui::GetCurrentWindow()->ClipRect.Contains(mouse);
        };
        if (hierarchy_right_click_available_ &&
            in_rect(row_min, row_max)) {
            hierarchy_row_right_clicked_ = true;
            hierarchy_context_source_node_ = false;
            frame.controller.context_select(*frame.scene, frame.selection, object.id());
            frame.controller.set_anchor(object.id());
            hierarchy_pending_selection_id_={};
            frame.result.show_object_inspector = true;
            hierarchy_context_target_ =
                sentwin::editor::hierarchy_create_target(
                    frame.command_context.command_scope(),
                    sentwin::editor::HierarchyCreateRegion::ObjectRow,
                    object.id());
        }
        hierarchy_force_open_ids_.erase(object.id());
        const ImVec2 hierarchy_item_min = ImGui::GetItemRectMin();
        const ImVec2 hierarchy_item_max = ImGui::GetItemRectMax();
        if(row.arrow_clicked) hierarchy_pending_selection_id_={};
        if (row_left_clicked && !row_double_clicked) {
            hierarchy_pending_selection_id_ = object.id();
            hierarchy_pending_ctrl_ = ImGui::GetIO().KeyCtrl;
            hierarchy_pending_shift_ = ImGui::GetIO().KeyShift;
        }
        if (row_double_clicked) {
            hierarchy_pending_selection_id_ = {};
            frame.controller.click(*frame.scene, frame.selection, hierarchy_drawn_ids_, object.id(), false, false);
            frame.result.show_object_inspector = true;
            frame.controller.set_anchor(object.id());
            request_scene_framing(frame);
        }

        if (!hierarchy_drag_cancelled_ && frame.authoring &&
            ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID)) {
            start_hierarchy_object_drag(frame, object);
            ImGui::EndDragDropSource();
        }
        if (ImGui::BeginDragDropTarget()) {
            if (const auto* payload=ImGui::AcceptDragDropPayload(sentwin::editor::kHierarchyObjectDragPayload,
                ImGuiDragDropFlags_AcceptBeforeDelivery)) {
                const float height=hierarchy_item_max.y-hierarchy_item_min.y;
                const float y=ImGui::GetIO().MousePos.y-hierarchy_item_min.y;
                using Zone=sentwin::editor::HierarchyReparentDropZone;
                const auto zone=y<height/3?Zone::Above:y>height*2/3?Zone::Below:Zone::Onto;
                accept_hierarchy_object_drop(frame, *payload,object.id(),zone,hierarchy_item_min,hierarchy_item_max);
            }
            if (const ImGuiPayload* payload =
                    ImGui::AcceptDragDropPayload(
                        project_drag_payload::material)) {
                if (object.component<MeshRendererComponent>() !=
                    nullptr) {
                    const char* path =
                        static_cast<const char*>(payload->Data);
                    if (path != nullptr)
                        frame.result.assets.push_back({frame.command_context.command_scope(), HierarchyAssetIntent::Kind::Material, object.id(), std::filesystem::path(path)});
                }
            }
            if (const ImGuiPayload* payload =
                    ImGui::AcceptDragDropPayload(
                        project_drag_payload::model,
                        ImGuiDragDropFlags_AcceptBeforeDelivery)) {
                const float height=hierarchy_item_max.y-hierarchy_item_min.y;
                const float y=ImGui::GetIO().MousePos.y-hierarchy_item_min.y;
                using Zone=sentwin::editor::HierarchyReparentDropZone;
                const auto zone=y<height/3?Zone::Above:y>height*2/3?Zone::Below:Zone::Onto;
                const auto location=frame.scene->query_hierarchy_location(object.id());
                if(location) {
                    const auto target=sentwin::editor::model_hierarchy_drop_location(object.id(),*location,
                        object.children().size(),0,zone);
                    auto* draw=ImGui::GetWindowDrawList();
                    const auto color=ImGui::GetColorU32(ImGuiCol_DragDropTarget);
                    if(zone==Zone::Onto) draw->AddRect(hierarchy_item_min,hierarchy_item_max,color,2.0f,ImDrawFlags_None,2.0f);
                    else {
                        float line=zone==Zone::Above?hierarchy_item_min.y:hierarchy_item_max.y;
                        draw->AddLine(ImVec2(hierarchy_item_min.x,line),ImVec2(hierarchy_item_max.x,line),color,2);
                    }
                    accept_model_instance_drop(frame, *payload,target);
                    hierarchy_drag_hovered_=true;
                    if(hierarchy_drag_assist_.expand(object.id(),!hierarchy_expanded_ids_.contains(object.id()),
                        zone==Zone::Onto && frame.authoring,ImGui::GetTime()))
                        hierarchy_expanded_ids_.insert(object.id());
                }
            }
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(
                    project_drag_payload::asset)) {
                const char* path = static_cast<const char*>(payload->Data);
                if (path && (std::filesystem::path(path).extension() == ".prefab" ||
                    std::filesystem::path(path).extension() == ".nprefab"))
                    instantiate_prefab_from_path(frame, std::filesystem::path(path), object.id());
                else if (path && std::filesystem::path(path).extension() == ".cs" && payload->IsDelivery())
                    frame.result.assets.push_back({frame.command_context.command_scope(), HierarchyAssetIntent::Kind::Script, object.id(), std::filesystem::path(path)});
            }
            ImGui::EndDragDropTarget();
        }

    }

    ImGui::PopID();
}

void HierarchyPanel::rebuild_hierarchy_filter(HierarchyPanelFrame& frame) {
    hierarchy_visible_objects_.clear();
    hierarchy_visible_model_nodes_.clear();
    std::string query = hierarchy_search_buffer_.data();
    std::transform(query.begin(), query.end(), query.begin(),
        [](unsigned char value) {
            return static_cast<char>(std::tolower(value));
        });
    hierarchy_filter_active_ = !query.empty() ||
        hierarchy_component_filter_ != HierarchyComponentFilter::All;
    if (!hierarchy_filter_active_ || frame.scene == nullptr) return;

    const auto name_matches = [&query](const std::string& name) {
        return sentwin::editor::hierarchy_name_matches(name, query);
    };
    const auto component_matches = [&](const GameObject& object) {
        switch (hierarchy_component_filter_) {
        case HierarchyComponentFilter::All: return true;
        case HierarchyComponentFilter::Transform:
            return object.component<TransformComponent>() != nullptr;
        case HierarchyComponentFilter::MeshRenderer:
            return object.component<MeshRendererComponent>() != nullptr;
        case HierarchyComponentFilter::Model:
            return object.component<ModelComponent>() != nullptr;
        case HierarchyComponentFilter::Camera:
            return object.component<CameraComponent>() != nullptr;
        case HierarchyComponentFilter::DirectionalLight:
            return object.component<DirectionalLightComponent>() != nullptr;
        }
        return false;
    };

    for (const std::unique_ptr<GameObject>& object : frame.scene->game_objects()) {
        if (!object) continue;
        if (component_matches(*object) && name_matches(object->name()))
            hierarchy_visible_objects_.insert(object->id());
        const bool search_model_nodes = !query.empty() &&
            (hierarchy_component_filter_ == HierarchyComponentFilter::All ||
             hierarchy_component_filter_ == HierarchyComponentFilter::Model);
        const auto* instance = search_model_nodes ? model_source(*object) : nullptr;
        const auto* root = model_root(instance);
        if (!root) continue;
        auto visible_nodes = sentwin::editor::hierarchy_model_node_paths(instance->nodes(), query);
        visible_nodes.erase(instance->root_node());
        if (!visible_nodes.empty()) {
            hierarchy_visible_objects_.insert(object->id());
            hierarchy_visible_model_nodes_.emplace(object->id(), std::move(visible_nodes));
        }
    }

    const std::vector<GameObjectId> matches(
        hierarchy_visible_objects_.begin(),
        hierarchy_visible_objects_.end());
    for (const GameObjectId& id : matches) {
        const GameObject* object = frame.scene->game_object(id);
        std::unordered_set<GameObjectId> visited;
        while (object != nullptr && object->parent_id().valid() &&
               visited.insert(object->id()).second) {
            hierarchy_visible_objects_.insert(object->parent_id());
            object = frame.scene->game_object(object->parent_id());
        }
    }
}

bool HierarchyPanel::hierarchy_object_visible(
    const GameObjectId& id) const {
    return !hierarchy_filter_active_ ||
        hierarchy_visible_objects_.contains(id);
}

bool HierarchyPanel::matches_framed_selection(const EditorSelection& selection) const {
    const auto& node = selection.model_node();
    return framed_selection_ && selection.size() == 1 &&
        selection.primary_id() == framed_selection_->object &&
        (node ? std::optional{node->node_index} : std::nullopt) == framed_selection_->model_node;
}

void HierarchyPanel::request_scene_framing(HierarchyPanelFrame& frame) {
    using sentwin::editor::scene_view::FocusDistance;
    const auto distance = matches_framed_selection(frame.selection) &&
        framed_selection_->distance == FocusDistance::Close ? FocusDistance::Wide : FocusDistance::Close;
    const auto& node = frame.selection.model_node();
    framed_selection_ = FramedSelection{frame.selection.primary_id(),
        node ? std::optional{node->node_index} : std::nullopt, distance};
    frame.result.focus_scene = distance;
}

void HierarchyPanel::draw(HierarchyPanelFrame& frame) {
    sentwin::core::diagnostics::Scope hierarchy_prepare(sentwin::core::diagnostics::Stage::HierarchyPrepare);
    if (framed_selection_ && !matches_framed_selection(frame.selection)) framed_selection_.reset();
    const auto hierarchy_started=std::chrono::steady_clock::now();
    if (!frame.controller.owns_name_edit(frame.edit_session)) frame.controller.clear_name_edit();
    if (renaming_game_object_id_.valid() &&
        (!frame.authoring || frame.selection.model_node() ||
         !frame.scene || !frame.scene->game_object(renaming_game_object_id_))) {
        auto context = frame.command_context;
        frame.controller.cancel_name_edit(frame.edit_session, context);
        renaming_game_object_id_ = {};
        hierarchy_rename_focus_requested_ = false;
        hierarchy_rename_activated_ = false;
        frame.controller.clear_name_edit();
    }
    ImGui::Begin(sentwin::editor::i18n::window("Hierarchy"));
    if (reset_ui_pending_) {
        // Reset may run outside an ImGui frame. Release only this panel's old
        // input/popup at its next safe draw, before InputText restores its cache.
        auto* window = ImGui::GetCurrentWindow();
        const ImGuiID search_id = window->GetID("##HierarchySearch");
        const bool owned_input = GImGui->ActiveIdWindow && (GImGui->ActiveIdWindow == window ||
            ImGui::IsWindowChildOf(GImGui->ActiveIdWindow, window, true, false));
        const ImGuiID previous_input = owned_input ? GImGui->ActiveId : 0;
        if (owned_input)
            ImGui::ClearActiveID();
        // ClearActiveID still leaves InputText's deactivation copy to be
        // applied on its next submission. It belongs to the old Scene buffer.
        if (GImGui->InputTextDeactivatedState.ID == search_id ||
            (previous_input && GImGui->InputTextDeactivatedState.ID == previous_input))
            GImGui->InputTextDeactivatedState.ClearFreeMemory();
        if (auto* text = ImGui::GetInputTextState(search_id)) text->ClearText();
        if (ImGui::BeginPopup("HierarchyContextMenu")) {
            ImGui::CloseCurrentPopup(); ImGui::EndPopup();
        }
        reset_ui_pending_ = false;
    }
    ImGui::SetNextItemWidth(-150.0f);
    ImGui::InputTextWithHint(
        "##HierarchySearch", sentwin::editor::i18n::text("Search by name..."),
        hierarchy_search_buffer_.data(),
        hierarchy_search_buffer_.size());
    ImGui::SameLine();
    const char* component_filters[] = {
        sentwin::editor::i18n::text("All Components"),
        sentwin::editor::i18n::text("Transform"),
        sentwin::editor::i18n::text("Mesh Renderer"),
        sentwin::editor::i18n::text("Model"),
        sentwin::editor::i18n::text("Camera"),
        sentwin::editor::i18n::text("Directional Light")};
    int component_filter =
        static_cast<int>(hierarchy_component_filter_);
    ImGui::SetNextItemWidth(142.0f);
    if (ImGui::Combo(
            "##HierarchyComponentFilter", &component_filter,
            component_filters, IM_ARRAYSIZE(component_filters))) {
        hierarchy_component_filter_ =
            static_cast<HierarchyComponentFilter>(component_filter);
    }
    ImGui::Separator();

    if (frame.scene == nullptr) {
        ImGui::TextDisabled("%s", sentwin::editor::i18n::text("No scene loaded"));
        ImGui::End();
        return;
    }

    validate_selection(frame);
    const bool hierarchy_keyboard_active = sentwin::editor::hierarchy_keyboard_allowed({
        ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows),
        frame.shortcuts_allowed,
        ImGui::GetIO().WantTextInput,
        ImGui::IsAnyItemActive(),
        ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId),
        renaming_game_object_id_.valid(),
        !ImGui::GetIO().AppFocusLost});
    hierarchy_object_drop_.reset();
    hierarchy_drag_hovered_=false;
    if(const auto* payload=ImGui::GetDragDropPayload();payload && payload->IsDataType(sentwin::editor::kHierarchyObjectDragPayload)) {
        const auto drag=decode_hierarchy_drag(payload->Data,payload->DataSize,frame.command_context.command_scope());
        const bool source_missing=!drag || std::any_of(drag->roots.begin(),drag->roots.end(),
            [&](const auto& id){return !frame.scene->game_object(id);});
        if(ImGui::IsKeyPressed(ImGuiKey_Escape,false)||ImGui::GetIO().AppFocusLost||!frame.authoring||source_missing||hierarchy_drag_cancelled_) {
            hierarchy_drag_cancelled_=true;
            hierarchy_drag_payload_.clear();hierarchy_drag_assist_.reset();ImGui::ClearDragDrop();
        }
    } else if(!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        hierarchy_drag_cancelled_=false;hierarchy_drag_payload_.clear();hierarchy_drag_assist_.reset();
    }
    for(const auto key:{ImGuiKey_UpArrow,ImGuiKey_DownArrow,ImGuiKey_LeftArrow,ImGuiKey_RightArrow}) {
        const auto* data=ImGui::GetKeyData(key);
        if(data->Down && data->DownDuration==0.0f)
            SENTWIN_TRACE("HierarchyNavigationInput Key={} Allowed={} Focused={} Routed={} Text={} ActiveId={} Popup={} Rename={} Owner={}",
                static_cast<int>(key),hierarchy_keyboard_active,
                ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows),frame.shortcuts_allowed,
                ImGui::GetIO().WantTextInput,GImGui->ActiveId,
                ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopupId),renaming_game_object_id_.valid(),ImGui::GetKeyOwner(key));
    }
    if (hierarchy_keyboard_active && !frame.selection.model_node() && frame.authoring) {
        const auto& io=ImGui::GetIO();
        if(frame.selection.size()==1 && ImGui::IsKeyPressed(ImGuiKey_F2,false))
            if(auto* object=frame.scene->game_object(frame.selection.primary_id())) begin_rename_game_object(frame, *object);
        if(ImGui::IsKeyPressed(ImGuiKey_Delete,false)) request_hierarchy_delete_selection(frame);
        if(io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_D,false)) duplicate_selected_object(frame);
        if(io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_C,false)) copy_selected_game_objects(frame);
        if(io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_X,false) &&
            hierarchy_selection_can_delete(frame) && copy_selected_game_objects(frame))
            request_hierarchy_delete_selection(frame);
        if(io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_V,false) &&
            frame.controller.can_paste(frame.command_context.command_scope())) {
            hierarchy_paste_requested_=true;
            hierarchy_paste_parent_.reset();
        }
    }

    validate_selection(frame);
    rebuild_hierarchy_filter(frame);
    std::erase_if(hierarchy_expanded_ids_,[&](const auto& id){return !frame.scene->game_object(id);});
    std::erase_if(hierarchy_expanded_model_nodes_,[&](const auto& entry){return !frame.scene->game_object(entry.first);});
    std::erase_if(hierarchy_observation_.expanded_nodes,[&](const auto& value){return !frame.scene->game_object(GameObjectId::from_string(value.object_id));});
    for(auto it=hierarchy_restore_nodes_.begin();it!=hierarchy_restore_nodes_.end();) {
        const auto* object=frame.scene->game_object(it->first);
        const auto* model=object?object->component<ModelComponent>():nullptr;
        const auto* instance=model?model->runtime_instance():nullptr;
        if(!object || !model || !model->model_ref().valid()) {it=hierarchy_restore_nodes_.erase(it);continue;}
        if(!instance) {
            const bool missing=std::any_of(frame.scene->missing_model_instances().begin(),frame.scene->missing_model_instances().end(),
                [&](const auto& value){return value.game_object_id==it->first;});
            if(missing) it=hierarchy_restore_nodes_.erase(it); else ++it;
            continue;
        }
        const auto* root = model_root(instance);
        for (uint32_t node = 0; node < instance->nodes().size(); ++node)
            if (it->second.contains(instance->nodes()[node].source_node_path) &&
                &instance->nodes()[node] != root && node != instance->root_node() &&
                !hierarchy_model_node_is_helper(instance->nodes(), node))
                hierarchy_expanded_model_nodes_[it->first].insert(node);
        it=hierarchy_restore_nodes_.erase(it);
    }
    const auto title=frame.scene_path.empty()?std::string(sentwin::editor::i18n::text("Untitled Scene")):
        sentwin::core::path_to_utf8(frame.scene_path.stem());
    ImGui::PushID("HierarchySceneHeader");
    sentwin::editor::draw_hierarchy_row({title.c_str(),0,sentwin::editor::HierarchyRowKind::Scene});
    if(frame.modified) {
        auto* draw=ImGui::GetWindowDrawList(); const auto p=ImGui::GetItemRectMax();
        draw->AddText(ImVec2(p.x-EditorTheme::px(15),ImGui::GetItemRectMin().y),ImGui::GetColorU32(EditorTheme::color(EditorTheme::ColorToken::Warning)),"*");
    }
    if(ImGui::IsItemHovered()) ImGui::SetTooltip("%s",frame.scene_path.empty()?title.c_str():sentwin::core::path_to_utf8(frame.scene_path).c_str());
    if(ImGui::BeginDragDropTarget()) {
        const auto min=ImGui::GetItemRectMin(),max=ImGui::GetItemRectMax();
        if(const auto* payload=ImGui::AcceptDragDropPayload(sentwin::editor::kHierarchyObjectDragPayload,ImGuiDragDropFlags_AcceptBeforeDelivery))
            accept_hierarchy_object_drop(frame, *payload,{},sentwin::editor::HierarchyReparentDropZone::RootEnd,min,max);
        if(const auto* payload=ImGui::AcceptDragDropPayload(project_drag_payload::model,ImGuiDragDropFlags_AcceptBeforeDelivery)) {
            std::size_t count=0;for(const auto& item:frame.scene->game_objects())if(item&&!item->parent_id().valid())++count;
            accept_model_instance_drop(frame, *payload,{{},count});
        }
        ImGui::EndDragDropTarget();
    }
    ImGui::PopID();
    ImGui::Separator();
    // Hierarchy owns row navigation; ImGui child-window navigation otherwise
    // captures arrows for scrolling before the stable-ID selection handler.
    ImGui::BeginChild("##HierarchyRows",ImVec2(0,0),ImGuiChildFlags_None,
        ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_NoNavInputs);
    if(const auto* payload=ImGui::GetDragDropPayload();payload && !hierarchy_drag_cancelled_ &&
        (payload->IsDataType(sentwin::editor::kHierarchyObjectDragPayload)||payload->IsDataType(project_drag_payload::model))) {
        const auto& rect=ImGui::GetCurrentWindow()->InnerRect;
        const auto mouse=ImGui::GetIO().MousePos;
        if(mouse.x>=rect.Min.x&&mouse.x<rect.Max.x) {
            const auto delta=hierarchy_drag_assist_.scroll(mouse.y,rect.Min.y,rect.Max.y,EditorTheme::px(1),ImGui::GetTime());
            if(delta!=0)ImGui::SetScrollY(std::max(0.0f,ImGui::GetScrollY()+delta));
        }
    }
    // Flat rows use one fixed indent step per parent, matching the compact
    // Infernux hierarchy instead of inheriting the global ImGui tree width.
    ImGui::PushStyleVar(
        ImGuiStyleVar_IndentSpacing,
        EditorTheme::px(EditorTheme::metrics().hierarchy_indent));
    hierarchy_drawn_ids_.clear();
    hierarchy_duplicate_request_ = {};
    hierarchy_delete_request_ = {};
    hierarchy_row_right_clicked_ = false;
    hierarchy_right_click_available_ = ImGui::IsMouseClicked(ImGuiMouseButton_Right);
    if (hierarchy_right_click_available_) {
        const ImVec2 mouse = ImGui::GetMousePos();
        for (const ImGuiPopupData& popup : GImGui->OpenPopupStack) {
            if (popup.Window &&
                mouse.x >= popup.Window->Pos.x &&
                mouse.x < popup.Window->Pos.x + popup.Window->Size.x &&
                mouse.y >= popup.Window->Pos.y &&
                mouse.y < popup.Window->Pos.y + popup.Window->Size.y) {
                hierarchy_right_click_available_ = false;
                break;
            }
        }
    }
    hierarchy_reparent_request_.reset();

    std::vector<HierarchyFlatRow> rows;
    rows.reserve(frame.scene->game_objects().size());
    size_t root_count = 0;
    for (const std::unique_ptr<GameObject>& object : frame.scene->game_objects()) {
        if (!object || (object->parent_id().valid() &&
            frame.scene->game_object(object->parent_id()))) continue;
        ++root_count;
        append_hierarchy_object_rows(frame, object->id(), 0, rows);
    }
    if(hierarchy_keyboard_active && !ImGui::GetIO().KeyCtrl && !ImGui::GetIO().KeyAlt) {
        using Direction=sentwin::editor::HierarchyDirection;
        std::optional<Direction> direction;
        if(ImGui::IsKeyPressed(ImGuiKey_UpArrow)) direction=Direction::Up;
        else if(ImGui::IsKeyPressed(ImGuiKey_DownArrow)) direction=Direction::Down;
        else if(ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) direction=Direction::Left;
        else if(ImGui::IsKeyPressed(ImGuiKey_RightArrow)) direction=Direction::Right;
        if(direction) {
            std::vector<sentwin::editor::HierarchyNavigationRow> navigation;
            navigation.reserve(rows.size()); std::optional<std::size_t> current;
            for(std::size_t i=0;i<rows.size();++i) {
                const auto& row=rows[i]; bool children=false,open=false;
                const auto* object=frame.scene->game_object(row.object_id);
                const auto* instance=object?model_source(*object):nullptr;
                if(row.model_node && instance && row.model_node_index<instance->nodes().size()) {
                    children=hierarchy_model_node_has_visible_children(instance->nodes(),
                        instance->nodes()[row.model_node_index]);
                    open=hierarchy_filter_active_ || hierarchy_expanded_model_nodes_[row.object_id].contains(row.model_node_index);
                } else if(object) {
                    const auto* root = model_root(instance);
                    children=!object->children().empty() ||
                        (root && hierarchy_model_node_has_visible_children(instance->nodes(), *root));
                    open=hierarchy_filter_active_ || hierarchy_expanded_ids_.contains(row.object_id) || hierarchy_force_open_ids_.contains(row.object_id);
                }
                navigation.push_back({row.object_id,row.model_node_index,row.depth,row.model_node,children,open});
                const auto& selected=frame.selection.model_node();
                if(row.model_node ? selected && selected->game_object_id==row.object_id && selected->node_index==row.model_node_index :
                    !selected && frame.selection.primary_id()==row.object_id) current=i;
            }
            auto action=frame.controller.navigate(navigation,current,*direction,ImGui::GetIO().KeyShift);
            SENTWIN_TRACE("HierarchyNavigationResult Rows={} Current={} Selected={} Expanded={}",rows.size(),
                current?static_cast<int>(*current):-1,action.selected?static_cast<int>(*action.selected):-1,
                action.expanded?static_cast<int>(*action.expanded):-1);
            if(action.expanded && current && !hierarchy_filter_active_) {
                const auto& row=rows[*current];
                if(row.model_node) {
                    auto& expanded=hierarchy_expanded_model_nodes_[row.object_id];
                    if(*action.expanded) expanded.insert(row.model_node_index); else expanded.erase(row.model_node_index);
                    const auto* object=frame.scene->game_object(row.object_id);
                    const auto* model=object?object->component<ModelComponent>():nullptr;
                    const auto* instance=model?model->runtime_instance():nullptr;
                    if(instance && row.model_node_index<instance->nodes().size()) {
                        const auto& path=instance->nodes()[row.model_node_index].source_node_path;
                        auto& paths=hierarchy_observation_.expanded_nodes;
                        std::erase_if(paths,[&](const auto& value){return value.object_id==row.object_id.value() && value.source_path==path;});
                        if(*action.expanded && !path.empty()) paths.push_back({row.object_id.value(),path});
                    }
                } else {
                    if(*action.expanded) hierarchy_expanded_ids_.insert(row.object_id);
                    else hierarchy_expanded_ids_.erase(row.object_id);
                }
            }
            if(action.selected) {
                auto index=*action.selected;
                const bool range=ImGui::GetIO().KeyShift && (*direction==Direction::Up || *direction==Direction::Down);
                const auto& row=rows[index];
                if(row.model_node) {
                    frame.controller.select_source(*frame.scene, frame.selection, row.object_id, row.model_node_index);
                    frame.controller.clear_anchor();
                } else frame.controller.click(*frame.scene, frame.selection, hierarchy_drawn_ids_, row.object_id, false, range);
                frame.result.show_object_inspector = true;
                hierarchy_reveal_id_=row.object_id;
                hierarchy_reveal_node_=row.model_node?std::optional<uint32_t>(row.model_node_index):std::nullopt;
                hierarchy_restore_scroll_.reset();
            }
        }
    }
    if(hierarchy_reveal_id_.valid()) {
        for(std::size_t i=0;i<rows.size();++i) {
            const auto& row=rows[i];
            if(row.object_id!=hierarchy_reveal_id_ || row.model_node!=hierarchy_reveal_node_.has_value() ||
                (row.model_node && row.model_node_index!=*hierarchy_reveal_node_)) continue;
            const float y=static_cast<float>(i)*sentwin::editor::hierarchy_row_stride();
            const float height=std::max(sentwin::editor::hierarchy_row_stride(),ImGui::GetContentRegionAvail().y);
            const float scroll=ImGui::GetScrollY();
            if(y<scroll || y+sentwin::editor::hierarchy_row_stride()>scroll+height)
                ImGui::SetScrollY(std::max(0.0f,y-height*.5f));
            break;
        }
        hierarchy_reveal_id_={}; hierarchy_reveal_node_.reset();
        hierarchy_restore_scroll_.reset();
    }
    hierarchy_prepare.finish();
    sentwin::core::diagnostics::Scope hierarchy_draw(sentwin::core::diagnostics::Stage::HierarchyDraw);
    std::size_t hierarchy_visible_row_count=0;
    if (rows.empty()) {
        ImGui::TextDisabled(
            "%s", hierarchy_filter_active_
                ? sentwin::editor::i18n::text("No matching GameObjects")
                : sentwin::editor::i18n::text("Scene is empty"));
    } else {
        const float row_height = sentwin::editor::hierarchy_row_stride();
        if (hierarchy_rename_focus_requested_ &&
            renaming_game_object_id_.valid()) {
            for (std::size_t row = 0; row < rows.size(); ++row) {
                if (!rows[row].model_node &&
                    rows[row].object_id == renaming_game_object_id_) {
                    ImGui::SetScrollY(static_cast<float>(row) * row_height);
                    break;
                }
            }
        }
        hierarchy_flat_mode_ = true;
        std::size_t visible_rows = 0;
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(rows.size()), row_height);
        while (clipper.Step()) {
            for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
                ++visible_rows;
                ++hierarchy_visible_row_count;
                const float before_y = ImGui::GetCursorPosY();
                const HierarchyFlatRow& item = rows[static_cast<size_t>(row)];
                hierarchy_flat_depth_ = item.depth;
                if (item.model_node) draw_flat_model_node(frame, item);
                else if (GameObject* object = frame.scene->game_object(item.object_id))
                    draw_game_object_node(frame, *object);
                ImGui::SetCursorPosY(
                    std::max(ImGui::GetCursorPosY(), before_y + row_height));
            }
        }
        hierarchy_flat_mode_ = false;
        if (frame.trace_frame % 120 == 0)
            SENTWIN_TRACE("Hierarchy FlatRows={} VisibleRows={}",
                rows.size(), visible_rows);
    }
    hierarchy_draw.finish();
    if(hierarchy_restore_scroll_ && hierarchy_restore_nodes_.empty()) {
        ImGui::SetScrollY(*hierarchy_restore_scroll_);
        hierarchy_restore_scroll_.reset();
    }
    hierarchy_observation_.scroll_y=ImGui::GetScrollY();
    hierarchy_observation_.expanded_objects.clear();
    for(const auto& id:hierarchy_expanded_ids_) hierarchy_observation_.expanded_objects.push_back(id.value());
    std::sort(hierarchy_observation_.expanded_objects.begin(),hierarchy_observation_.expanded_objects.end());
    if (hierarchy_pending_selection_id_.valid() &&
        ImGui::IsMouseDragging(ImGuiMouseButton_Left))
        hierarchy_pending_selection_id_ = {};
    if (hierarchy_pending_selection_id_.valid() &&
        ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
        const GameObjectId id = hierarchy_pending_selection_id_;
        if (frame.scene->game_object(id)) {
            frame.controller.click(*frame.scene, frame.selection, hierarchy_drawn_ids_, id, hierarchy_pending_ctrl_, hierarchy_pending_shift_);
            frame.result.show_object_inspector = true;
        }
        hierarchy_pending_selection_id_ = {};
    }
    const ImVec2 drop_size(
        ImGui::GetContentRegionAvail().x,
        std::max(24.0f, ImGui::GetContentRegionAvail().y));
    ImGui::InvisibleButton("##HierarchyRootDrop", drop_size);
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
        frame.controller.clear_selection(frame.selection);
    }
    const ImVec2 root_mouse = ImGui::GetMousePos();
    const ImVec2 root_min = ImGui::GetItemRectMin();
    const ImVec2 root_max = ImGui::GetItemRectMax();
    if (hierarchy_right_click_available_ && !hierarchy_row_right_clicked_ &&
        root_mouse.x >= root_min.x && root_mouse.x < root_max.x &&
        root_mouse.y >= root_min.y && root_mouse.y < root_max.y &&
        ImGui::GetCurrentWindow()->ClipRect.Contains(root_mouse)) {
        hierarchy_context_target_ =
            sentwin::editor::hierarchy_create_target(
                frame.command_context.command_scope(),
                sentwin::editor::HierarchyCreateRegion::Background);
        hierarchy_context_source_node_=false;
        hierarchy_row_right_clicked_ = true;
    }
    if (ImGui::BeginDragDropTarget()) {
        if (const auto* payload=ImGui::AcceptDragDropPayload(sentwin::editor::kHierarchyObjectDragPayload,
            ImGuiDragDropFlags_AcceptBeforeDelivery))
            accept_hierarchy_object_drop(frame, *payload,{},sentwin::editor::HierarchyReparentDropZone::RootEnd,root_min,root_max);
        if (const auto* payload=ImGui::AcceptDragDropPayload(project_drag_payload::model,
                ImGuiDragDropFlags_AcceptBeforeDelivery))
            accept_model_instance_drop(frame, *payload,{{},root_count});
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(
                project_drag_payload::asset)) {
            const char* path = static_cast<const char*>(payload->Data);
            if (path && (std::filesystem::path(path).extension() == ".prefab" ||
                std::filesystem::path(path).extension() == ".nprefab"))
                instantiate_prefab_from_path(frame, std::filesystem::path(path));
        }
        ImGui::EndDragDropTarget();
    }

    if (hierarchy_row_right_clicked_)
        ImGui::OpenPopup("HierarchyContextMenu");
    if (ImGui::BeginPopup("HierarchyContextMenu")) {
        const auto target = hierarchy_context_target_;
        if(hierarchy_context_source_node_) {
            ImGui::TextDisabled("%s",sentwin::editor::i18n::text("Imported source node; not a GameObject."));
            ImGui::TextDisabled("%s",sentwin::editor::i18n::text("Select its owner to edit Transform or components."));
            const bool valid=target.scope==frame.command_context.command_scope() && frame.scene->game_object(target.parent_id);
            if(ImGui::MenuItem(sentwin::editor::i18n::text("Select Owner"),nullptr,false,valid)) select_game_object(frame, target.parent_id);
        } else if (target.parent_id.valid()) {
            GameObject* object = frame.scene->game_object(target.parent_id);
            if (object && sentwin::editor::validate_hierarchy_create_target(
                    target, frame.command_context.command_scope(),
                    [&](GameObjectId id) {
                        return frame.scene->game_object(id) != nullptr;
                    }).success) {
                if (!frame.selection.contains(object->id()) || frame.selection.model_node())
                    select_game_object(frame, object->id());
                const bool single=frame.selection.size()==1;
                const bool editable=frame.authoring;
                if(!single) ImGui::TextDisabled("%s",sentwin::editor::i18n::text("Multiple selection: Rename, Duplicate, Create Child and Save as Prefab require one object."));
                ImGui::BeginDisabled(!single || !editable);
                draw_hierarchy_create_menu(frame, target, true);
                ImGui::EndDisabled();
                ImGui::Separator();
                if (ImGui::MenuItem(sentwin::editor::i18n::text("Rename"), "F2",false,single&&editable))
                    begin_rename_game_object(frame, *object);
                if (ImGui::MenuItem(
                        sentwin::editor::i18n::text("Save as Prefab"), nullptr,
                        false, editable&&single))
                    hierarchy_save_prefab_request_ =
                        sentwin::editor::hierarchy_prefab_save_request(
                            frame.command_context.command_scope(), object->id());
                const bool protected_runtime_object =
                    object->component<CameraComponent>() != nullptr ||
                    object->component<DirectionalLightComponent>() != nullptr;
                if (ImGui::MenuItem(sentwin::editor::i18n::text("Duplicate"), "Ctrl+D", false,
                        editable&&single&&!protected_runtime_object))
                    hierarchy_duplicate_request_ = object->id();
                if(protected_runtime_object) ImGui::TextDisabled("%s",sentwin::editor::i18n::text("Camera and Directional Light are protected from Delete and Duplicate."));
                ImGui::Separator();
                if(ImGui::MenuItem(sentwin::editor::i18n::text("Copy"),"Ctrl+C",false,editable&&!frame.selection.empty()))
                    copy_selected_game_objects(frame);
                if(ImGui::MenuItem(sentwin::editor::i18n::text("Cut"),"Ctrl+X",false,hierarchy_selection_can_delete(frame)) && copy_selected_game_objects(frame))
                    request_hierarchy_delete_selection(frame);
                const bool can_paste=editable && frame.controller.can_paste(frame.command_context.command_scope());
                if(ImGui::MenuItem(sentwin::editor::i18n::text("Paste"),"Ctrl+V",false,can_paste)) {
                    hierarchy_paste_requested_=true; hierarchy_paste_parent_.reset();
                }
                if (ImGui::MenuItem(sentwin::editor::i18n::text("Delete"), "Delete", false,
                        hierarchy_selection_can_delete(frame)))
                    request_hierarchy_delete_selection(frame);
                if(editable && !hierarchy_selection_can_delete(frame) && !protected_runtime_object)
                    ImGui::TextDisabled("%s",sentwin::editor::i18n::text("Selection contains protected objects; Delete and Cut are unavailable."));
            } else {
                ImGui::CloseCurrentPopup();
            }
        } else {
            draw_hierarchy_create_menu(frame, target, false);
            ImGui::Separator();
            const bool can_paste=frame.authoring && frame.controller.can_paste(frame.command_context.command_scope());
            if(ImGui::MenuItem(sentwin::editor::i18n::text("Paste"),"Ctrl+V",false,can_paste)) {
                hierarchy_paste_requested_=true;hierarchy_paste_parent_=GameObjectId{};
            }
        }
        ImGui::EndPopup();
    }

    if (hierarchy_reparent_request_)
        submit_hierarchy_reparent(frame, *hierarchy_reparent_request_);
    if(hierarchy_object_drop_ && !hierarchy_drag_cancelled_) {
        auto drop=std::move(*hierarchy_object_drop_);hierarchy_object_drop_.reset();
        auto context = frame.command_context;
        const auto result = frame.controller.submit_drop(*frame.scene, frame.selection, frame.commands, context, drop);
        if (!result.success && !result.reported) SENTWIN_WARN("Hierarchy move rejected: {}", result.error);
        validate_selection(frame);
    }
    if(!hierarchy_drag_hovered_)hierarchy_drag_assist_.hover={};
    if (hierarchy_duplicate_request_.valid()) {
        duplicate_object_with_command(frame, hierarchy_duplicate_request_);
    }
    if (hierarchy_delete_request_.valid()) {
        auto context = frame.command_context;
        const auto result = frame.controller.erase(*frame.scene, frame.selection, frame.commands, context, {hierarchy_delete_request_});
        if (!result.success && !result.reported) SENTWIN_WARN("Delete failed: {}", result.error);
    }
    if (hierarchy_save_prefab_request_) {
        auto request = std::move(*hierarchy_save_prefab_request_);
        hierarchy_save_prefab_request_.reset();
        frame.result.save_prefabs.push_back(std::move(request));
    }
    if (!hierarchy_multi_delete_requests_.empty()) {
        auto context = frame.command_context;
        const auto result = frame.controller.erase(*frame.scene, frame.selection, frame.commands, context, hierarchy_multi_delete_requests_);
        if (!result.success && !result.reported) SENTWIN_WARN("Delete failed: {}", result.error);
    }
    hierarchy_multi_delete_requests_.clear();
    if (hierarchy_paste_requested_) {
        hierarchy_paste_requested_ = false;
        paste_game_objects_from_clipboard(frame, hierarchy_paste_parent_);
        hierarchy_paste_parent_.reset();
    }

    ImGui::PopStyleVar();
    ImGui::EndChild();
    ImGui::End();
    statistics_ = {rows.size(), hierarchy_visible_row_count};
    const double hierarchy_ms=std::chrono::duration<double,std::milli>(
        std::chrono::steady_clock::now()-hierarchy_started).count();
    // Bounded samples, formatted only once per four seconds; never Console spam.
    if(hierarchy_cpu_samples_.size()<1024)hierarchy_cpu_samples_.push_back(hierarchy_ms);
    hierarchy_stats_rows_+=rows.size();hierarchy_stats_drawn_+=hierarchy_visible_row_count;
    ++hierarchy_stats_rebuilds_;
    if(hierarchy_filter_active_)++hierarchy_stats_search_rebuilds_;
    const double now=ImGui::GetTime();
    if(now-hierarchy_stats_time_>=4.0 && !hierarchy_cpu_samples_.empty()) {
        std::sort(hierarchy_cpu_samples_.begin(),hierarchy_cpu_samples_.end());
        const auto percentile=[&](double fraction){return hierarchy_cpu_samples_[static_cast<std::size_t>(
            (hierarchy_cpu_samples_.size()-1)*fraction)];};
        SENTWIN_TRACE("HierarchyStats SceneGeneration={} ObjectCount={} Frames={} Samples={} FlatRowsAvg={} DrawnRowsAvg={} ListRebuild={} ListReuse=0 SearchRebuild={} CpuP50Ms={:.4f} CpuP95Ms={:.4f} CpuMaxMs={:.4f}",
            frame.command_context.scene_generation,frame.scene?frame.scene->game_objects().size():0,hierarchy_stats_rebuilds_,hierarchy_cpu_samples_.size(),
            static_cast<double>(hierarchy_stats_rows_)/hierarchy_stats_rebuilds_,
            static_cast<double>(hierarchy_stats_drawn_)/hierarchy_stats_rebuilds_,hierarchy_stats_rebuilds_,hierarchy_stats_search_rebuilds_,
            percentile(.5),percentile(.95),hierarchy_cpu_samples_.back());
        hierarchy_cpu_samples_.clear();hierarchy_stats_rows_=hierarchy_stats_drawn_=0;
        hierarchy_stats_rebuilds_=hierarchy_stats_search_rebuilds_=0;hierarchy_stats_time_=now;
    }
}

bool HierarchyPanel::copy_selected_game_objects(HierarchyPanelFrame& frame) {
    return frame.scene && frame.authoring && frame.controller.copy(*frame.scene, frame.selection, frame.command_context.command_scope());
}

void HierarchyPanel::paste_game_objects_from_clipboard(HierarchyPanelFrame& frame, std::optional<GameObjectId> parent) {
    if (!frame.scene || !frame.authoring) return;
    auto context = frame.command_context;
    const auto result = frame.controller.paste(*frame.scene, frame.selection, frame.commands, context, parent);
    if (!result.success && !result.reported) SENTWIN_WARN("Paste failed: {}", result.error);
}

void HierarchyPanel::draw_hierarchy_create_menu(HierarchyPanelFrame& frame,
    const sentwin::editor::HierarchyCreateTarget& target,
    bool child_menu) {
    const char* label = child_menu
        ? sentwin::editor::i18n::text("Create Child")
        : sentwin::editor::i18n::text("Create");
    if (!ImGui::BeginMenu(label)) return;
    if (ImGui::MenuItem(sentwin::editor::i18n::text("Empty GameObject")))
        create_hierarchy_game_object(frame, GameObjectSnapshotKind::Empty, target);
    if (ImGui::BeginMenu(sentwin::editor::i18n::text("3D Object"))) {
        for (const auto& [name, type] : {
                 std::pair{"Cube", PrimitiveMeshType::Cube},
                 std::pair{"Sphere", PrimitiveMeshType::Sphere},
                 std::pair{"Capsule", PrimitiveMeshType::Capsule},
                 std::pair{"Cylinder", PrimitiveMeshType::Cylinder},
                 std::pair{"Plane", PrimitiveMeshType::Plane},
                 std::pair{"Quad", PrimitiveMeshType::Quad}}) {
            if (ImGui::MenuItem(sentwin::editor::i18n::text(name)))
                create_hierarchy_game_object(frame,
                    GameObjectSnapshotKind::Primitive, target, type);
        }
        ImGui::EndMenu();
    }
    if (ImGui::MenuItem(sentwin::editor::i18n::text("Camera")))
        create_hierarchy_game_object(frame, GameObjectSnapshotKind::Camera, target);
    if (ImGui::MenuItem(sentwin::editor::i18n::text("Directional Light")))
        create_hierarchy_game_object(frame,
            GameObjectSnapshotKind::DirectionalLight, target);
    if (ImGui::MenuItem(sentwin::editor::i18n::text("Point Light")))
        create_hierarchy_game_object(frame, GameObjectSnapshotKind::PointLight, target);
    if (ImGui::MenuItem(sentwin::editor::i18n::text("Spot Light")))
        create_hierarchy_game_object(frame, GameObjectSnapshotKind::SpotLight, target);
    if (ImGui::BeginMenu("UI")) {
        if (ImGui::MenuItem("Canvas"))
            create_hierarchy_game_object(frame, GameObjectSnapshotKind::UICanvas, target);
        bool under_canvas = false;
        if (frame.scene != nullptr) {
            GameObjectId ancestor = target.parent_id;
            while (ancestor.valid()) {
                const GameObject* object = frame.scene->game_object(ancestor);
                if (object == nullptr) break;
                if (object->component<UICanvasComponent>() != nullptr) {
                    under_canvas = true;
                    break;
                }
                ancestor = object->parent_id();
            }
        }
        if (ImGui::MenuItem("Empty UI Object", nullptr, false, under_canvas))
            create_hierarchy_game_object(frame, GameObjectSnapshotKind::UIEmpty, target);
        if (ImGui::MenuItem("Image", nullptr, false, under_canvas))
            create_hierarchy_game_object(frame, GameObjectSnapshotKind::UIImage, target);
        if (ImGui::MenuItem("Text", nullptr, false, under_canvas))
            create_hierarchy_game_object(frame, GameObjectSnapshotKind::UIText, target);
        if (ImGui::MenuItem("Button", nullptr, false, under_canvas))
            create_hierarchy_game_object(frame, GameObjectSnapshotKind::UIButton, target);
        ImGui::EndMenu();
    }
    ImGui::EndMenu();
}

void HierarchyPanel::create_hierarchy_game_object(HierarchyPanelFrame& frame,
    GameObjectSnapshotKind kind,
    const sentwin::editor::HierarchyCreateTarget& target,
    std::optional<PrimitiveMeshType> primitive_type) {
    if (!frame.scene || !frame.authoring) return;
    auto context = frame.command_context;
    const auto result = frame.controller.create_object(*frame.scene, frame.selection, frame.commands, context, kind, target, primitive_type);
    if (!result.success && !result.reported) SENTWIN_WARN("Create rejected: {}", result.error);
}

void HierarchyPanel::duplicate_selected_object(HierarchyPanelFrame& frame) {
    if (!frame.authoring || frame.selection.size()!=1 || frame.selection.model_node()) return;
    const auto* object=frame.scene?frame.scene->game_object(frame.selection.primary_id()):nullptr;
    if(!object || object->component<CameraComponent>() || object->component<DirectionalLightComponent>()) return;
    duplicate_object_with_command(frame, frame.selection.primary_id());
}

void HierarchyPanel::duplicate_object_with_command(HierarchyPanelFrame& frame,
    const GameObjectId& source_id) {
    if (!frame.scene || !frame.authoring) return;
    auto context = frame.command_context;
    const auto result = frame.controller.duplicate(*frame.scene, frame.selection, frame.commands, context, source_id);
    if (!result.success && !result.reported) SENTWIN_WARN("Duplicate failed: {}", result.error);
}

void HierarchyPanel::submit_hierarchy_reparent(HierarchyPanelFrame& frame,
    const sentwin::scene::GameObjectReparentRequest& request) {
    if (!frame.scene || !frame.authoring) return;
    auto context = frame.command_context;
    const auto result = frame.controller.reparent(*frame.scene, frame.selection, frame.commands, context, request);
    if (!result.success && !result.reported) SENTWIN_WARN("Reparent rejected: {}", result.error);
}

bool HierarchyPanel::instantiate_prefab_from_path(HierarchyPanelFrame& frame,
    const std::filesystem::path& path, const GameObjectId& parent_id) {
    if (!frame.scene || !frame.authoring) return false;
    auto context = frame.command_context;
    const auto result = frame.controller.instantiate_prefab(*frame.scene, frame.selection, frame.commands, context, path, parent_id);
    if (!result.success && !result.reported) SENTWIN_WARN("Prefab failed: {}", result.error);
    return result.success;
}

void HierarchyPanel::process_name_item(HierarchyPanelFrame& frame,
    GameObject& object,
    const std::string& before_frame,
    const std::string& candidate,
    bool value_changed) {
    const bool deactivated = ImGui::IsItemDeactivated() || ImGui::IsItemDeactivatedAfterEdit();
    const bool owns_keyboard = ImGui::IsItemActive() || ImGui::IsItemFocused() || deactivated;
    const bool activated = ImGui::IsItemActivated();
    const HierarchyNameEditEvent event{activated, deactivated,
        owns_keyboard && (ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter)),
        owns_keyboard && ImGui::IsKeyPressed(ImGuiKey_Escape), value_changed};
    if (!event.any() && !(frame.controller.owns_name_edit(frame.edit_session) &&
        frame.controller.name_target() == object.id())) return;
    if (!frame.scene || frame.selection.model_node()) return;
    auto context = frame.command_context;
    if (activated) {
        bool cancelled_ui_drag = false;
        const auto finished = frame.controller.prepare_name_edit(*frame.scene, frame.commands, frame.edit_session, context, cancelled_ui_drag);
        frame.result.cancel_ui_drag |= cancelled_ui_drag;
        if (!finished.success) return;
    }
    const auto result = frame.controller.edit_name(*frame.scene, frame.commands, frame.edit_session, context,
        object.id(), before_frame, candidate, event);
    if (!result.success && !result.reported) SENTWIN_WARN("Object rename failed: {}", result.error);
}
void HierarchyPanel::reset_project() { *this = HierarchyPanel{}; reset_ui_pending_ = true; }
void HierarchyPanel::reset_scene() {
    auto frozen = std::move(hierarchy_close_observation_);
    const bool closing = hierarchy_session_closing_;
    *this = HierarchyPanel{};
    reset_ui_pending_ = true;
    hierarchy_session_closing_ = closing;
    if (closing) hierarchy_close_observation_ = std::move(frozen);
}
void HierarchyPanel::prepare_close() {
    if (!hierarchy_session_closing_) {
        hierarchy_close_observation_ = hierarchy_observation_;
        hierarchy_session_closing_ = true;
    }
    cancel_interaction();
}
EditorSessionState::HierarchyObservation HierarchyPanel::capture_session() const {
    return hierarchy_session_closing_ ? hierarchy_close_observation_ : hierarchy_observation_;
}
void HierarchyPanel::restore_session(const EditorSessionState::HierarchyObservation& value, const Scene* scene) {
    hierarchy_observation_ = value;
    hierarchy_restore_scroll_ = value.scroll_y;
    for (const auto& item : value.expanded_objects) {
        const auto id = GameObjectId::from_string(item);
        if (scene && scene->game_object(id)) hierarchy_expanded_ids_.insert(id);
    }
    for (const auto& item : value.expanded_nodes) {
        const auto id = GameObjectId::from_string(item.object_id);
        if (scene && scene->game_object(id)) hierarchy_restore_nodes_[id].insert(item.source_path);
    }
}
void HierarchyPanel::force_open(const GameObjectId& id) { if (id.valid()) hierarchy_force_open_ids_.insert(id); }
void HierarchyPanel::begin_rename(const GameObject& object) {
    if (renaming_game_object_id_ == object.id()) { hierarchy_rename_focus_requested_ = true; return; }
    renaming_game_object_id_ = object.id();
    hierarchy_rename_focus_requested_ = true;
    hierarchy_rename_activated_ = false;
    hierarchy_rename_buffer_.fill('\0');
    std::snprintf(hierarchy_rename_buffer_.data(), hierarchy_rename_buffer_.size(), "%s", object.name().c_str());
}
void HierarchyPanel::cancel_interaction() {
    renaming_game_object_id_ = {};
    hierarchy_rename_focus_requested_ = hierarchy_rename_activated_ = false;
    hierarchy_rename_buffer_.fill('\0');
    hierarchy_pending_selection_id_ = {};
    hierarchy_pending_ctrl_ = hierarchy_pending_shift_ = false;
    hierarchy_duplicate_request_ = {}; hierarchy_delete_request_ = {};
    hierarchy_multi_delete_requests_.clear(); hierarchy_save_prefab_request_.reset();
    hierarchy_paste_requested_ = false; hierarchy_paste_parent_.reset();
    hierarchy_context_target_ = {}; hierarchy_context_source_node_ = false;
    hierarchy_reparent_request_.reset(); hierarchy_object_drop_.reset();
    hierarchy_drag_payload_.clear(); hierarchy_drag_assist_.reset(); hierarchy_drag_cancelled_ = true;
    reset_ui_pending_ = true;
}
void HierarchyPanel::validate_observation(const Scene* scene) {
    if (hierarchy_reveal_id_.valid() && (!scene || !scene->game_object(hierarchy_reveal_id_))) {
        hierarchy_reveal_id_ = {}; hierarchy_reveal_node_.reset();
    }
}
void HierarchyPanel::reveal_selection(const Scene* scene, const EditorSelection& selection) {
    if (!scene || selection.empty()) return;
    hierarchy_reveal_id_ = selection.primary_id(); hierarchy_reveal_node_.reset();
    hierarchy_search_buffer_.fill('\0'); hierarchy_component_filter_ = HierarchyComponentFilter::All;
    const auto* object = scene->game_object(hierarchy_reveal_id_);
    for (size_t depth=0; object && depth<scene->game_objects().size(); ++depth) {
        const auto parent=object->parent_id(); if (!parent.valid()) break;
        hierarchy_expanded_ids_.insert(parent); object=scene->game_object(parent);
    }
    if (const auto node=selection.model_node()) {
        const auto* owner=scene->game_object(node->game_object_id);
        const auto* instance=owner?model_source(*owner):nullptr;
        const auto* root = model_root(instance);
        if (root && node->node_index != instance->root_node() &&
            node->node_index < instance->nodes().size() &&
            &instance->nodes()[node->node_index] != root &&
            !hierarchy_model_node_is_helper(instance->nodes(), node->node_index)) {
            hierarchy_reveal_node_=node->node_index; hierarchy_expanded_ids_.insert(node->game_object_id);
            auto parent=instance->nodes()[node->node_index].parent_index;
            for(size_t depth=0;parent != instance->root_node() &&
                parent<instance->nodes().size() && depth<instance->nodes().size();++depth) {
                if (&instance->nodes()[parent] == root) break;
                if (!hierarchy_model_node_is_helper(instance->nodes(), parent))
                    hierarchy_expanded_model_nodes_[node->game_object_id].insert(parent);
                parent=instance->nodes()[parent].parent_index;
            }
        }
    }
}
void HierarchyPanel::select_game_object(HierarchyPanelFrame& frame, const GameObjectId& id) {
    if (frame.scene && frame.controller.click(*frame.scene,frame.selection,hierarchy_drawn_ids_,id,false,false))
        frame.result.show_object_inspector=true;
}
void HierarchyPanel::validate_selection(HierarchyPanelFrame& frame) {
    validate_observation(frame.scene); frame.controller.validate_selection(frame.scene,frame.selection);
}
void HierarchyPanel::accept_model_instance_drop(HierarchyPanelFrame& frame, const ImGuiPayload& payload, const ModelDropLocation& location) {
    bool valid=frame.authoring && frame.scene && frame.model_drag_valid && !ImGui::GetIO().AppFocusLost &&
        !ImGui::IsKeyDown(ImGuiKey_Escape) && payload.DataSize==sizeof(ModelAssetDrag);
    valid=valid && frame.controller.can_place_model(*frame.scene,location);
    const auto* parent=valid && location.parent.valid()?frame.scene->game_object(location.parent):nullptr;
    if(!valid) {ImGui::SetMouseCursor(ImGuiMouseCursor_NotAllowed);ImGui::SetTooltip("Model cannot be placed here");return;}
    ImGui::SetTooltip("Create Model Instance\nParent: %s\nSibling Index: %zu\nLocal position: (0, 0, 0)",
        parent?parent->name().c_str():"Scene Root",location.index);
    if(payload.IsDelivery()) {
        HierarchyModelPlacement value{frame.command_context.command_scope(),{},location};
        std::memcpy(&value.asset,payload.Data,sizeof(value.asset)); frame.result.model=std::move(value);
    }
}
} // namespace sentwin::editor
