#include "EditorLayer.h"
#include "EditorI18n.h"
#include "EditorTheme.h"
#include "EditorProjectLifecycle.h"
#include "ComponentPropertyCommand.h"
#include "../scene/UIRectComponent.h"
#include "../scene/ComponentPropertyRegistry.h"
#include "../scene/Scene.h"
#include "../scene/UICanvasComponent.h"
#include "../runtime/ui/SceneUILayoutSnapshot.h"
#include "../runtime/ui/SceneUIImageVisuals.h"
#include "../runtime/ui/SceneUITextVisuals.h"
#include <imgui_internal.h>
#include <algorithm>
#include <cmath>

void EditorLayer::cancel_ui_editor_drag() {
    if (!ui_editor_drag_object_.valid()) return;
    if (edit_session_.active() && edit_session_.descriptor().merge_key == "ui-rect-drag:" + ui_editor_drag_object_.value()) {
        auto context = command_context();
        (void)edit_session_.cancel_edit(context);
    }
    ui_editor_drag_object_ = {};
    ui_editor_resize_handle_ = -1;
}

void EditorLayer::draw_ui_editor() {
    namespace ui = nexus::editor::i18n;
    nexus::editor::UIEditorSnapResult snap_visual{};
    std::optional<GameObjectSnapshotKind> create_kind;
    std::optional<nexus::editor::UIEditorCreationTarget> create_target;
    nexus::runtime::ui::UiCalculatedRect visible_canvas{};
    enum class ObjectAction { None, Delete, Duplicate, Copy, Paste, Undo, Redo };
    ObjectAction action = ObjectAction::None;
    ui_editor_navigation_visible_ = false;
    ui_editor_navigation_focused_ = false;
    if (!ui_editor_panel_.open()) {
        if (ui_editor_nudge_object_.valid()) { command_stack_.break_merge_chain(); ui_editor_nudge_object_ = {}; }
        cancel_ui_editor_drag(); ui_editor_pan_button_ = -1; return;
    }
    // First opening in an existing layout joins Scene/Game without resetting
    // the user's Dock tree. Existing saved UI Editor placement takes priority.
    if (const auto* window = ImGui::FindWindowByName(ui::window("Scene")); window && window->DockId)
        ImGui::SetNextWindowDockID(window->DockId, ImGuiCond_FirstUseEver);
    bool open = true;
    const bool visible = ImGui::Begin(ui::window("UI Editor"), &open);
    ui_editor_panel_.set_open(open);
    if (!visible || !open) {
        if (ui_editor_nudge_object_.valid()) { command_stack_.break_merge_chain(); ui_editor_nudge_object_ = {}; }
        cancel_ui_editor_drag(); ui_editor_pan_button_ = -1; ImGui::End(); return;
    }
    const bool navigation_allowed = !ImGui::GetIO().AppFocusLost && !ImGui::GetIO().WantTextInput &&
        !scene_camera_captured_ && (!input_backend_ ||
            (input_backend_->snapshot().window_focused() && !input_backend_->cursor_locked()));
    if (!navigation_allowed) ui_editor_pan_button_ = -1;
    if (ui_editor_drag_object_.valid() && (!navigation_allowed || !authoring_edits_allowed() ||
        ImGui::IsKeyPressed(ImGuiKey_Escape) || !ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) ||
        !edit_session_.active() || edit_session_.descriptor().game_object_id != ui_editor_drag_object_ ||
        edit_session_.descriptor().merge_key != "ui-rect-drag:" + ui_editor_drag_object_.value() ||
        selection_.primary_id() != ui_editor_drag_object_)) cancel_ui_editor_drag();
    ui_editor_navigation_visible_ = navigation_allowed;
    ui_editor_navigation_focused_ = navigation_allowed && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    ui_editor_navigation_min_ = ImGui::GetWindowPos();
    const auto window_size = ImGui::GetWindowSize();
    ui_editor_navigation_max_ = {ui_editor_navigation_min_.x + window_size.x, ui_editor_navigation_min_.y + window_size.y};
    if (!scene_ || (project_lifecycle_ && project_lifecycle_->state() == nexus::editor::EditorProjectState::Closing)) {
        cancel_ui_editor_drag();
        ui_editor_panel_.clear_scene();
        ui_editor_workspace_.reconcile("", "", 0, {});
        ui_editor_canvas_previews_.clear(); ui_editor_preview_versions_.clear(); ui_editor_canvas_drag_ = {};
        ui_editor_preview_.clear();
        ui_editor_fonts_.clear();
        ImGui::TextDisabled("%s", ui::text("No Scene available."));
        ImGui::End(); return;
    }
    const auto canvas_scope = project_context_.project_uuid + ":" + command_scene_identity_ + ":" + std::to_string(command_scene_generation_);
    if (ui_editor_canvas_scope_ != canvas_scope || ui_editor_canvas_list_generation_ != scene_->content_generation()) {
    ui_editor_canvas_scope_ = canvas_scope;
    ui_editor_canvas_list_generation_ = scene_->content_generation();
    auto& canvases = ui_editor_canvas_ids_;
    canvases.clear();
    for (const auto& object : scene_->game_objects())
        if (object && !object->editor_hidden() && object->component<UICanvasComponent>() &&
            object->component<UICanvasComponent>()->data().enabled && scene_->game_object_active_in_hierarchy(object->id()) &&
            nexus::runtime::ui::valid_viewport(object->component<UICanvasComponent>()->data().reference_resolution)) canvases.push_back(object->id());
    std::sort(canvases.begin(), canvases.end(), [&](const auto& a, const auto& b) {
        const auto sort_a = scene_->game_object(a)->component<UICanvasComponent>()->data().sort_order;
        const auto sort_b = scene_->game_object(b)->component<UICanvasComponent>()->data().sort_order;
        return sort_a == sort_b ? a < b : sort_a < sort_b;
    });
    }
    const auto& canvases = ui_editor_canvas_ids_;
    GameObjectId preferred = selection_.primary_id();
    for (std::size_t n = 0; preferred.valid() && n <= scene_->game_objects().size(); ++n) {
        const auto* object = scene_->game_object(preferred);
        if (!object) { preferred = {}; break; }
        if (object->component<UICanvasComponent>()) break;
        preferred = object->parent_id();
    }
    ui_editor_panel_.reconcile(project_context_.project_uuid, command_scene_identity_,
        command_scene_generation_, canvases, preferred);
    ui_editor_panel_.follow_selection(selection_.primary_id(), preferred, canvases);
    if (canvases.empty()) {
        cancel_ui_editor_drag();
        ui_editor_workspace_.reconcile(project_context_.project_uuid,command_scene_identity_,command_scene_generation_,{});
        ui_editor_canvas_previews_.clear(); ui_editor_preview_versions_.clear(); ui_editor_canvas_drag_ = {};
        ImGui::TextWrapped("%s", ui::text("No Canvas in the current Scene."));
        ImGui::BeginDisabled(!authoring_edits_allowed());
        bool create_canvas = ImGui::Button(ui::text("Create Canvas"));
        if (ImGui::BeginPopupContextWindow("UIEditorEmptyContext", ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems)) {
            create_canvas |= ImGui::MenuItem(ui::text("Create Canvas"));
            ImGui::EndPopup();
        }
        if (create_canvas)
            create_hierarchy_game_object(GameObjectSnapshotKind::UICanvas,
                nexus::editor::hierarchy_create_target(current_command_scope(),
                    nexus::editor::HierarchyCreateRegion::Background));
        ImGui::EndDisabled();
        ImGui::End(); return;
    }
    std::vector<nexus::editor::UIEditorCanvasFrame> frames;
    for (const auto& id : canvases) {
        const auto& canvas = scene_->game_object(id)->component<UICanvasComponent>()->data();
        frames.push_back({id,canvas.reference_resolution,canvas.sort_order});
    }
    if (ui_editor_workspace_.reconcile(project_context_.project_uuid,command_scene_identity_,command_scene_generation_,frames)) {
        cancel_ui_editor_drag(); ui_editor_canvas_drag_ = {};
        ui_editor_canvas_previews_.clear(); ui_editor_preview_versions_.clear();
        ui_editor_source_generation_ = 0; ui_editor_font_poll_time_ = 0;
        ui_editor_fonts_.clear(); ui_editor_viewport_.reset(); ui_editor_viewport_canvas_ = {};
    }
    if (!ui_editor_pending_positions_.empty()) {
        if (ui_editor_pending_project_ == project_context_.project_uuid &&
            ui_editor_pending_scene_.lexically_normal() == scene_document_.path().lexically_normal())
            ui_editor_workspace_.restore(ui_editor_pending_positions_);
        ui_editor_pending_positions_.clear();
    }
    for (auto it = ui_editor_canvas_previews_.begin(); it != ui_editor_canvas_previews_.end();) {
        if (std::find(canvases.begin(),canvases.end(),it->first)==canvases.end()) {
            ui_editor_preview_versions_.erase(it->first); it=ui_editor_canvas_previews_.erase(it);
        } else ++it;
    }
    auto* object = scene_->game_object(ui_editor_panel_.canvas_id());
    if (!object) { ImGui::End(); return; }
    if (ImGui::BeginCombo("Canvas", object->name().c_str())) {
        for (const auto& id : canvases) {
            const auto* candidate = scene_->game_object(id);
            ImGui::PushID(id.value().c_str());
            if (ImGui::Selectable(candidate->name().c_str(), id == ui_editor_panel_.canvas_id()))
                ui_editor_panel_.select_canvas(id, canvases);
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    object = scene_->game_object(ui_editor_panel_.canvas_id());
    const auto& data = object->component<UICanvasComponent>()->data();
    auto& focused_preview = ui_editor_canvas_previews_[object->id()];
    const bool focus_requested = ui_editor_viewport_canvas_ != object->id();
    if (focus_requested) {
        cancel_ui_editor_drag();
        ui_editor_viewport_canvas_ = object->id(); ui_editor_pan_button_ = -1;
    }
    ImGui::Text("%.0f x %.0f", data.reference_resolution.x, data.reference_resolution.y);
    ImGui::SameLine();
    const bool fit_requested = ImGui::Button(ui::text("Fit Canvas"));
    ImGui::SameLine(); const bool fit_all_requested = ImGui::Button(ui::text("Fit All Canvases"));
    ImGui::SameLine(); const bool actual_requested = ImGui::Button("100%");
    ImGui::SameLine(); ImGui::Text("%.0f%%", ui_editor_viewport_.zoom() * 100);
    ImGui::BeginDisabled(!authoring_edits_allowed());
    const auto create_entries = [&]() {
        if (ImGui::MenuItem(ui::text("Canvas"))) create_kind = GameObjectSnapshotKind::UICanvas;
        if (ImGui::MenuItem(ui::text("Image"))) create_kind = GameObjectSnapshotKind::UIImage;
        if (ImGui::MenuItem(ui::text("Text"))) create_kind = GameObjectSnapshotKind::UIText;
        if (ImGui::MenuItem(ui::text("Button"))) create_kind = GameObjectSnapshotKind::UIButton;
        if (ImGui::MenuItem(ui::text("Empty UI Object"))) create_kind = GameObjectSnapshotKind::UIEmpty;
    };
    if (ImGui::Button(ui::text("Create"))) ImGui::OpenPopup("UIEditorCreateToolbar");
    if (ImGui::BeginPopup("UIEditorCreateToolbar")) { create_entries(); ImGui::EndPopup(); }
    ImGui::SameLine();
    if (ImGui::Button(ui::text("Edit"))) ImGui::OpenPopup("UIEditorEditObjects");
    const auto edit_entries = [&]() {
        const auto* selected = scene_->game_object(selection_.primary_id());
        const bool is_ui = selected && (selected->component<UIRectComponent>() || selected->component<UICanvasComponent>());
        ImGui::BeginDisabled(!is_ui);
        if (ImGui::MenuItem(ui::text("Delete"))) action = ObjectAction::Delete;
        if (ImGui::MenuItem(ui::text("Duplicate"))) action = ObjectAction::Duplicate;
        if (ImGui::MenuItem(ui::text("Copy"))) action = ObjectAction::Copy;
        ImGui::EndDisabled();
        ImGui::BeginDisabled(hierarchy_clipboard_scope_ != current_command_scope() || hierarchy_clipboard_snapshots_.empty());
        if (ImGui::MenuItem(ui::text("Paste"))) action = ObjectAction::Paste;
        ImGui::EndDisabled();
    };
    if (ImGui::BeginPopup("UIEditorEditObjects")) { edit_entries(); ImGui::EndPopup(); }
    ImGui::EndDisabled();
    ImGui::Checkbox(ui::text("Grid Snap"), &ui_editor_snap_settings_.grid);
    ImGui::SameLine();
    ImGui::Checkbox(ui::text("Alignment Snap"), &ui_editor_snap_settings_.alignment);
    ImGui::SameLine(); ImGui::SetNextItemWidth(EditorTheme::px(60));
    if (ImGui::InputFloat(ui::text("Grid Size"), &ui_editor_snap_settings_.grid_step, 0, 0, "%.0f"))
        ui_editor_snap_settings_.grid_step = std::isfinite(ui_editor_snap_settings_.grid_step) ?
            std::clamp(ui_editor_snap_settings_.grid_step, 1.f, 256.f) : 8.f;
    ImGui::TextDisabled("%s", ui::text(ImGui::GetIO().KeyAlt ? "Snap temporarily off (Alt)" : "Alt: bypass snap; arrows: 1; Shift+arrows: 10"));
    const auto* shortcut_object = scene_->game_object(selection_.primary_id());
    if (navigation_allowed && authoring_edits_allowed() && !ui_editor_drag_object_.valid() &&
        ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) &&
        !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId) &&
        shortcut_object && (shortcut_object->component<UIRectComponent>() || shortcut_object->component<UICanvasComponent>())) {
        const auto& keys = ImGui::GetIO();
        // The normal Editor shortcut route wins. Provide Undo/Redo only when
        // UI workspace ownership intentionally blocked that route.
        if (!routed_input_.editor_shortcuts_allowed && keys.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Z, false)) {
            action = keys.KeyShift ? ObjectAction::Redo : ObjectAction::Undo;
        } else if (!routed_input_.editor_shortcuts_allowed && keys.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Y, false))
            action = ObjectAction::Redo;
        else if (ImGui::IsKeyPressed(ImGuiKey_Delete, false)) action = ObjectAction::Delete;
        else if (keys.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_D, false)) action = ObjectAction::Duplicate;
        else if (keys.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_C, false)) action = ObjectAction::Copy;
        else if (keys.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_V, false)) action = ObjectAction::Paste;
    }
    const auto& keys = ImGui::GetIO();
    const bool nudge_allowed = navigation_allowed && nexus::editor::ui_editor_nudge_allowed(
        ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows), keys.WantTextInput,
        ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId), keys.KeyCtrl || keys.KeyAlt || keys.KeySuper,
        authoring_edits_allowed(), ui_editor_drag_object_.valid() || ui_editor_pan_button_ >= 0 || edit_session_.active());
    const bool arrow_held = ImGui::IsKeyDown(ImGuiKey_LeftArrow) || ImGui::IsKeyDown(ImGuiKey_RightArrow) ||
        ImGui::IsKeyDown(ImGuiKey_UpArrow) || ImGui::IsKeyDown(ImGuiKey_DownArrow);
    if (ui_editor_nudge_object_.valid() && (!nudge_allowed || !arrow_held || selection_.primary_id() != ui_editor_nudge_object_)) {
        command_stack_.break_merge_chain(); ui_editor_nudge_object_ = {};
    }
    if (nudge_allowed && shortcut_object && shortcut_object->component<UIRectComponent>() &&
        shortcut_object->component<UIRectComponent>()->data().enabled && data.enabled &&
        scene_->game_object_active_in_hierarchy(object->id()) &&
        !shortcut_object->editor_hidden() && scene_->game_object_active_in_hierarchy(shortcut_object->id())) {
        const auto found = std::find_if(focused_preview.layout.entries().begin(), focused_preview.layout.entries().end(),
            [&](const auto& e) { return e.game_object_id == shortcut_object->id() && e.canvas_id == object->id(); });
        const auto delta = nexus::editor::ui_editor_nudge_delta(ImGui::IsKeyPressed(ImGuiKey_LeftArrow, true),
            ImGui::IsKeyPressed(ImGuiKey_RightArrow, true), ImGui::IsKeyPressed(ImGuiKey_UpArrow, true),
            ImGui::IsKeyPressed(ImGuiKey_DownArrow, true), keys.KeyShift);
        if (found != focused_preview.layout.entries().end() && (delta.x != 0 || delta.y != 0)) {
            const auto before = shortcut_object->component<UIRectComponent>()->data().anchored_position;
            auto context = command_context();
            if (!ui_editor_nudge_object_.valid()) command_stack_.break_merge_chain();
            const auto result = command_stack_.execute(std::make_unique<nexus::editor::ComponentPropertyCommand>(context.project_id,
                context.scene_id, context.scene_generation, shortcut_object->id(), ComponentType::UIRect,
                nexus::scene::ComponentPropertyId::UIRectAnchoredPosition, glm::vec2(before.x,before.y),
                glm::vec2(before.x+delta.x,before.y+delta.y), "ui-nudge:" + shortcut_object->id().value()), context);
            if (result.success) ui_editor_nudge_object_ = shortcut_object->id();
        }
    }
    if (!data.enabled || !scene_->game_object_active_in_hierarchy(object->id()))
        ImGui::TextDisabled("%s", ui::text("Canvas is inactive or disabled."));
    ImGui::TextDisabled("%s", ui::text("Drag to move; drag handles to resize; Escape cancels."));
    ImGui::TextDisabled("%s", ui::text("Rotated elements: edit in Inspector; rotation handles are not implemented."));
    const ImVec2 available = ImGui::GetContentRegionAvail();
    if (available.x > 1 && available.y > 1 && std::isfinite(data.reference_resolution.x) &&
        std::isfinite(data.reference_resolution.y) && data.reference_resolution.x > 0 && data.reference_resolution.y > 0) {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, EditorTheme::color(EditorTheme::ColorToken::Background));
        if (ImGui::BeginChild("UIEditorCanvasArea", available, true,
                ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
            const auto area = ImGui::GetContentRegionAvail();
            if (area.x <= 1 || area.y <= 1) {
                cancel_ui_editor_drag();
                ui_editor_pan_button_ = -1;
                ImGui::EndChild(); ImGui::PopStyleColor(); ImGui::End(); return;
            }
            const auto origin = ImGui::GetCursorScreenPos();
            ui_editor_viewport_.resize_workspace({area.x, area.y}, ui_editor_workspace_.bounds(), EditorTheme::metrics().dpi_scale);
            if (ui_editor_drag_object_.valid() && (!nexus::editor::ui_rect_gesture_workspace_matches(
                {ui_editor_drag_workspace_origin_.x, ui_editor_drag_workspace_origin_.y},
                {ui_editor_drag_workspace_size_.x, ui_editor_drag_workspace_size_.y}, ui_editor_drag_resolution_,
                {origin.x, origin.y}, {area.x, area.y}, data.reference_resolution) ||
                fit_requested || fit_all_requested || focus_requested || actual_requested)) cancel_ui_editor_drag();
            if (fit_all_requested) ui_editor_viewport_.fit_bounds(ui_editor_workspace_.bounds());
            else if (fit_requested || focus_requested) ui_editor_viewport_.fit_bounds(ui_editor_workspace_.bounds(object->id()));
            if (actual_requested) ui_editor_viewport_.actual_size();
            ImGui::InvisibleButton("##UIWorkspace", area,
                ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle);
            const bool hovered = ImGui::IsItemHovered();
            auto& io = ImGui::GetIO();
            const bool select_clicked = navigation_allowed && hovered && ui_editor_pan_button_ < 0 &&
                ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::IsKeyDown(ImGuiKey_Space) &&
                !ImGui::IsMouseDown(ImGuiMouseButton_Middle);
            if (navigation_allowed && hovered && !ui_editor_drag_object_.valid() && !ui_editor_canvas_drag_.valid()) {
                ImGui::SetKeyOwner(ImGuiKey_MouseWheelY, ImGui::GetItemID());
                if (io.MouseWheel != 0) ui_editor_viewport_.zoom_at({io.MousePos.x - origin.x, io.MousePos.y - origin.y}, io.MouseWheel);
                if (ImGui::IsMouseClicked(ImGuiMouseButton_Middle)) ui_editor_pan_button_ = ImGuiMouseButton_Middle;
                else if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && ImGui::IsKeyDown(ImGuiKey_Space)) {
                    ImGui::SetKeyOwner(ImGuiKey_Space, ImGui::GetItemID());
                    ui_editor_pan_button_ = ImGuiMouseButton_Left;
                }
            }
            if (ui_editor_pan_button_ >= 0) {
                if (!navigation_allowed || !ImGui::IsMouseDown(ui_editor_pan_button_) ||
                    (ui_editor_pan_button_ == ImGuiMouseButton_Left && !ImGui::IsKeyDown(ImGuiKey_Space))) ui_editor_pan_button_ = -1;
                else {
                    ui_editor_viewport_.pan({io.MouseDelta.x, io.MouseDelta.y});
                    ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
                }
            }
            const float scale = ui_editor_viewport_.zoom();
            const float header_pixels = ImGui::GetTextLineHeightWithSpacing()+EditorTheme::px(6);
            const auto world_mouse = ui_editor_viewport_.to_canvas({io.MousePos.x-origin.x,io.MousePos.y-origin.y});
            const auto hovered_canvas = hovered ? ui_editor_workspace_.hit(world_mouse,header_pixels/scale) : GameObjectId{};
            const auto hovered_position = ui_editor_workspace_.position(hovered_canvas);
            const bool header_hit = hovered_canvas.valid() && world_mouse.y < hovered_position.y;
            if (select_clicked && !hovered_canvas.valid()) selection_.clear();
            if (navigation_allowed && hovered_canvas.valid() &&
                (select_clicked || ImGui::IsMouseClicked(ImGuiMouseButton_Right))) {
                ui_editor_panel_.select_canvas(hovered_canvas,canvases);
                ui_editor_viewport_canvas_ = hovered_canvas;
                if (header_hit && select_clicked) {
                    cancel_ui_editor_drag(); select_game_object(hovered_canvas);
                    ui_editor_canvas_drag_ = hovered_canvas;
                    ui_editor_canvas_drag_mouse_ = {io.MousePos.x,io.MousePos.y};
                    ui_editor_canvas_drag_before_ = hovered_position;
                }
            }
            if (ui_editor_canvas_drag_.valid()) {
                const bool cancelled = !navigation_allowed || !ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) ||
                    ImGui::IsKeyPressed(ImGuiKey_Escape) || fit_requested || fit_all_requested || actual_requested || focus_requested;
                if (cancelled || !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                    if (cancelled)
                        ui_editor_workspace_.move(ui_editor_canvas_drag_,ui_editor_canvas_drag_before_);
                    ui_editor_canvas_drag_ = {};
                } else ui_editor_workspace_.move(ui_editor_canvas_drag_,{
                    ui_editor_canvas_drag_before_.x+(io.MousePos.x-ui_editor_canvas_drag_mouse_.x)/scale,
                    ui_editor_canvas_drag_before_.y+(io.MousePos.y-ui_editor_canvas_drag_mouse_.y)/scale});
            }
            if (ui_editor_drag_object_.valid()) {
                const auto* target = scene_->game_object(ui_editor_drag_object_);
                const auto key = "ui-rect-drag:" + ui_editor_drag_object_.value();
                bool hierarchy_visible = true;
                const auto* ancestor = target;
                for (std::size_t depth = 0; ancestor && depth <= scene_->game_objects().size(); ++depth) {
                    if (ancestor->editor_hidden() || (ancestor->component<UIRectComponent>() &&
                        !ancestor->component<UIRectComponent>()->data().enabled)) { hierarchy_visible = false; break; }
                    ancestor = scene_->game_object(ancestor->parent_id());
                }
                const bool valid = hierarchy_visible && target && target->component<UIRectComponent>() && !target->editor_hidden() &&
                    target->component<UIRectComponent>()->data().enabled &&
                    scene_->game_object_active_in_hierarchy(target->id()) && data.enabled &&
                    ui_editor_viewport_.origin() == ui_editor_drag_view_origin_ && scale == ui_editor_drag_zoom_;
                if (!valid) cancel_ui_editor_drag();
                else {
                    auto context = command_context();
                    const auto to_glm = [](auto v) { return glm::vec2(v.x, v.y); };
                    auto settings = ui_editor_snap_settings_;
                    settings.tolerance_pixels = EditorTheme::metrics().ui_alignment_tolerance;
                    const auto snap = [&](auto value, int handle) {
                        if (io.MousePos.x == ui_editor_rect_drag_.mouse_start.x && io.MousePos.y == ui_editor_rect_drag_.mouse_start.y && handle < 0)
                            return nexus::editor::UIEditorSnapResult{value};
                        if (handle >= 0 && io.MousePos.x == ui_editor_rect_resize_.mouse_start.x && io.MousePos.y == ui_editor_rect_resize_.mouse_start.y)
                            return nexus::editor::UIEditorSnapResult{value};
                        return nexus::editor::ui_editor_snap_rect(value, ui_editor_drag_parent_, ui_editor_alignment_rects_, handle,
                            scale, settings, io.KeyAlt);
                    };
                    bool preview_ok = true;
                    if (ui_editor_resize_handle_ >= 0) {
                        snap_visual = snap(ui_editor_rect_resize_.candidate({io.MousePos.x, io.MousePos.y}), ui_editor_resize_handle_);
                        const auto& next = snap_visual.data;
                        const auto& before = ui_editor_rect_resize_.before;
                        const auto& current = target->component<UIRectComponent>()->data();
                        if (next.size_delta != current.size_delta || next.anchored_position != current.anchored_position)
                            preview_ok = edit_session_.preview_update(next,
                                std::make_unique<nexus::editor::UIRectResizeCommand>(context, target->id(),
                                    to_glm(before.anchored_position), to_glm(before.size_delta),
                                    to_glm(next.anchored_position), to_glm(next.size_delta), key), context).success;
                    } else {
                        auto raw = ui_editor_drag_before_rect_;
                        raw.anchored_position = ui_editor_rect_drag_.candidate({io.MousePos.x, io.MousePos.y});
                        snap_visual = snap(raw, -1);
                        const auto value = snap_visual.data.anchored_position;
                        const nexus::scene::ComponentPropertyValue before = to_glm(ui_editor_rect_drag_.before);
                        const nexus::scene::ComponentPropertyValue after = to_glm(value);
                        const auto current = nexus::scene::read_property(*scene_, target->id(), ComponentType::UIRect,
                            nexus::scene::ComponentPropertyId::UIRectAnchoredPosition);
                        preview_ok = current.success && (nexus::scene::component_property_values_equal(*current.value, after) ||
                            edit_session_.preview_update(after, std::make_unique<nexus::editor::ComponentPropertyCommand>(
                                context.project_id, context.scene_id, context.scene_generation, target->id(), ComponentType::UIRect,
                                nexus::scene::ComponentPropertyId::UIRectAnchoredPosition, before, after, key), context).success);
                    }
                    if (!preview_ok)
                        cancel_ui_editor_drag();
                    else if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                        const auto result = edit_session_.commit_edit(command_stack_, context);
                        if (!result.success) cancel_ui_editor_drag();
                        ui_editor_drag_object_ = {};
                        ui_editor_resize_handle_ = -1;
                    }
                }
            }
            const bool source_changed = ui_editor_source_generation_ != scene_->content_generation();
            if (source_changed) {
                namespace runtime_ui = nexus::runtime::ui;
                ui_editor_layout_snapshot_ = runtime_ui::capture_scene_ui_layout_snapshot(*scene_,project_context_.project_uuid,
                    command_scene_identity_,command_scene_generation_);
                for (auto& node : ui_editor_layout_snapshot_.nodes)
                    if (const auto* source=scene_->game_object(node.id); source && source->editor_hidden()) node.active=false;
                ui_editor_image_visuals_ = runtime_ui::capture_scene_ui_image_visuals(*scene_,scene_->runtime_ui_button_presentation());
                ui_editor_text_visuals_ = runtime_ui::capture_scene_ui_text_visuals(*scene_);
                ui_editor_source_generation_ = scene_->content_generation();
            }
            // Registry metadata is polled at most once/second; no synchronous file I/O.
            if (source_changed || ImGui::GetTime() >= ui_editor_font_poll_time_) {
                ui_editor_font_poll_time_=ImGui::GetTime()+1;
                ui_editor_font_paths_.clear();
                ui_editor_font_stamp_=project_context_.project_uuid+":"+command_scene_identity_+":"+std::to_string(command_scene_generation_);
                for (const auto& text : ui_editor_text_visuals_) {
                    if (text.data.font_ref.uuid.empty()) continue;
                    const auto* entry=scene_->asset_manager().asset_registry().find_by_uuid(text.data.font_ref.uuid);
                    if (entry && !entry->missing && entry->type==nexus::assets::AssetType::Font) {
                        ui_editor_font_paths_[text.data.font_ref.uuid]=project_context_.assets_root/entry->relative_path;
                        ui_editor_font_stamp_+=":"+text.data.font_ref.uuid+":"+std::to_string(entry->file_size)+":"+
                            std::to_string(entry->last_write_time.time_since_epoch().count());
                    }
                }
            }
            ui_editor_fonts_.request(ui_editor_font_stamp_,editor_context_.runtime_resources(),ui_editor_font_paths_);
            const auto world_first=ui_editor_viewport_.to_canvas({0,0});
            const auto world_last=ui_editor_viewport_.to_canvas({area.x,area.y});
            const nexus::runtime::ui::UiCalculatedRect world_visible{world_first,{world_last.x-world_first.x,world_last.y-world_first.y}};
            for (const auto& canvas_id : canvases) if (scale > 0) {
                auto* object=scene_->game_object(canvas_id);
                const auto& data=object->component<UICanvasComponent>()->data();
                const auto canvas_position=ui_editor_workspace_.position(canvas_id);
                const nexus::runtime::ui::UiCalculatedRect frame_rect{{canvas_position.x,canvas_position.y-header_pixels/scale},
                    {data.reference_resolution.x,data.reference_resolution.y+header_pixels/scale}};
                if (!nexus::editor::UIEditorCanvasWorkspace::visible(frame_rect,world_visible)) continue;
                auto& preview=ui_editor_canvas_previews_[canvas_id];
                ImGui::PushID(canvas_id.value().c_str());
                const ImVec2 size(data.reference_resolution.x * scale, data.reference_resolution.y * scale);
                const auto offset = ui_editor_viewport_.origin();
                const ImVec2 min(origin.x + offset.x+canvas_position.x*scale, origin.y + offset.y+canvas_position.y*scale);
                const ImVec2 max(min.x + size.x, min.y + size.y);
                auto* draw = ImGui::GetWindowDrawList();
                draw->AddRectFilled(min, max, ImGui::ColorConvertFloat4ToU32(EditorTheme::color(EditorTheme::ColorToken::Raised)));
                namespace runtime_ui = nexus::runtime::ui;
                const auto& snapshot=ui_editor_layout_snapshot_;
                auto& version=ui_editor_preview_versions_[canvas_id];
                const bool expired_glyph=ui_editor_fonts_.atlas && std::any_of(preview.texts.begin(),preview.texts.end(),
                    [&](const auto& glyph) { return !ui_editor_fonts_.atlas->valid(glyph.glyph); });
                if (version != std::pair{ui_editor_source_generation_,ui_editor_fonts_.generation} || expired_glyph) {
                    preview.update(snapshot,object->id(),data.reference_resolution,ui_editor_image_visuals_,ui_editor_text_visuals_,
                        ui_editor_fonts_.atlas.get(),[&](const auto& uuid){return ui_editor_fonts_.index(uuid);});
                    version={ui_editor_source_generation_,ui_editor_fonts_.generation};
                }
                draw->AddRectFilled({min.x,min.y-header_pixels},{max.x,min.y},
                    ImGui::ColorConvertFloat4ToU32(EditorTheme::color(canvas_id==ui_editor_panel_.canvas_id() ?
                        EditorTheme::ColorToken::Selection:EditorTheme::ColorToken::Surface)));
                draw->PushClipRect({min.x,min.y-header_pixels},{max.x,min.y},true);
                const auto title=object->name()+"  "+std::to_string(static_cast<int>(data.reference_resolution.x))+" x "+
                    std::to_string(static_cast<int>(data.reference_resolution.y));
                draw->AddText({min.x+EditorTheme::px(4),min.y-header_pixels+EditorTheme::px(3)},
                    ImGui::ColorConvertFloat4ToU32(EditorTheme::color(EditorTheme::ColorToken::Text)),title.c_str());
                draw->PopClipRect();
                const runtime_ui::UiVec2 first{world_first.x-canvas_position.x,world_first.y-canvas_position.y};
                const runtime_ui::UiVec2 last{world_last.x-canvas_position.x,world_last.y-canvas_position.y};
                const runtime_ui::UiCalculatedRect local_visible{first,{last.x-first.x,last.y-first.y}};
                if (canvas_id==ui_editor_panel_.canvas_id()) visible_canvas=local_visible;
                if (create_kind && canvas_id==ui_editor_panel_.canvas_id())
                    create_target = nexus::editor::ui_editor_creation_target(snapshot, object->id(), selection_.primary_id(),
                        {(first.x + last.x) * .5f, (first.y + last.y) * .5f}, preview.layout.entries());
                if (navigation_allowed && hovered && hovered_canvas==canvas_id && !ui_editor_drag_object_.valid() &&
                    ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                    ui_editor_creation_popup_target_ = nexus::editor::ui_editor_creation_target(snapshot, object->id(), selection_.primary_id(),
                        runtime_ui::UiVec2{world_mouse.x-canvas_position.x,world_mouse.y-canvas_position.y},
                        preview.layout.entries());
                    ImGui::OpenPopup("UIEditorCanvasContext");
                }
                if (ImGui::BeginPopup("UIEditorCanvasContext")) {
                    ImGui::BeginDisabled(!authoring_edits_allowed() || !ui_editor_creation_popup_target_);
                    create_entries();
                    if (create_kind) create_target = ui_editor_creation_popup_target_;
                    ImGui::Separator(); edit_entries();
                    ImGui::EndDisabled(); ImGui::EndPopup();
                }
                int resize_handle = -1;
                if (navigation_allowed && hovered && hovered_canvas==canvas_id && authoring_edits_allowed() && !ImGui::IsKeyDown(ImGuiKey_Space)) {
                    for (const auto& entry : preview.layout.entries()) {
                        const auto* selected = scene_->game_object(entry.game_object_id);
                        if (entry.canvas_id != object->id() || entry.game_object_id != selection_.primary_id() ||
                            !selected || !selected->component<UIRectComponent>()) continue;
                        if (entry.transform.x != runtime_ui::UiVec2{1,0} || entry.transform.y != runtime_ui::UiVec2{0,1}) break;
                        const runtime_ui::UiCalculatedRect screen{{min.x + entry.screen_rect.min.x * scale,
                            min.y + entry.screen_rect.min.y * scale}, {entry.screen_rect.size.x * scale, entry.screen_rect.size.y * scale}};
                        const auto radius = EditorTheme::metrics().ui_resize_handle_radius;
                        const auto pixel = runtime_ui::UiVec2{world_mouse.x-canvas_position.x,world_mouse.y-canvas_position.y};
                        if (pixel.x >= entry.clip_rect.min.x - radius / scale && pixel.y >= entry.clip_rect.min.y - radius / scale &&
                            pixel.x <= entry.clip_rect.min.x + entry.clip_rect.size.x + radius / scale &&
                            pixel.y <= entry.clip_rect.min.y + entry.clip_rect.size.y + radius / scale)
                            resize_handle = nexus::editor::ui_rect_resize_hit(screen, {io.MousePos.x, io.MousePos.y}, radius);
                        break;
                    }
                }
                const auto cursor_handle = ui_editor_resize_handle_ >= 0 ? ui_editor_resize_handle_ : resize_handle;
                if (cursor_handle >= 0) ImGui::SetMouseCursor(cursor_handle < 4 ?
                    (cursor_handle == 0 || cursor_handle == 2 ? ImGuiMouseCursor_ResizeNWSE : ImGuiMouseCursor_ResizeNESW) :
                    (cursor_handle < 6 ? ImGuiMouseCursor_ResizeNS : ImGuiMouseCursor_ResizeEW));
                if (select_clicked && hovered_canvas==canvas_id && !header_hit && !ui_editor_canvas_drag_.valid()) {
                    const auto hit = resize_handle >= 0 ? selection_.primary_id() : preview.hit_test(
                        runtime_ui::UiVec2{world_mouse.x-canvas_position.x,world_mouse.y-canvas_position.y},
                        project_context_.project_uuid, command_scene_identity_, command_scene_generation_);
                    if (hit.valid() && scene_->game_object(hit) && !scene_->game_object(hit)->editor_hidden() &&
                        scene_->game_object_active_in_hierarchy(hit)) {
                        select_game_object(hit);
                        auto* rect = scene_->game_object(hit)->component<UIRectComponent>();
                        const auto rotated_entry=std::find_if(preview.layout.entries().begin(),preview.layout.entries().end(),
                            [&](const auto& e){return e.game_object_id==hit;});
                        const bool unrotated=rotated_entry!=preview.layout.entries().end() &&
                            rotated_entry->transform.x==runtime_ui::UiVec2{1,0} && rotated_entry->transform.y==runtime_ui::UiVec2{0,1};
                        if (rect && authoring_edits_allowed() && rect->data().enabled && unrotated) {
                            auto context = command_context();
                            const auto canvas = runtime_ui::canvas_layout(data, data.reference_resolution);
                            const auto before_ui = rect->data().anchored_position;
                            const nexus::scene::ComponentPropertyValue before = glm::vec2(before_ui.x, before_ui.y);
                            const auto key = "ui-rect-drag:" + hit.value();
                            auto parent = canvas.logical_rect;
                            if (canvas.valid()) {
                                auto parent_id = scene_->game_object(hit)->parent_id();
                                for (std::size_t depth = 0; parent_id.valid() &&
                                    depth <= scene_->game_objects().size(); ++depth) {
                                    const auto found = std::find_if(preview.layout.entries().begin(), preview.layout.entries().end(),
                                        [&](const auto& e) { return e.game_object_id == parent_id && e.canvas_id == object->id(); });
                                    if (found != preview.layout.entries().end()) {
                                        parent = {{found->screen_rect.min.x / canvas.canvas_scale, found->screen_rect.min.y / canvas.canvas_scale},
                                            {found->screen_rect.size.x / canvas.canvas_scale, found->screen_rect.size.y / canvas.canvas_scale}};
                                        break;
                                    }
                                    const auto* ancestor = scene_->game_object(parent_id);
                                    parent_id = ancestor ? ancestor->parent_id() : GameObjectId{};
                                }
                            }
                            if (canvas.valid() && finish_active_edit_session_before_begin(context) &&
                                (resize_handle >= 0 ? ui_editor_rect_resize_.begin(rect->data(), parent, {io.MousePos.x, io.MousePos.y},
                                    scale, canvas.canvas_scale, resize_handle) :
                                 ui_editor_rect_drag_.begin(before_ui, {io.MousePos.x, io.MousePos.y}, scale, canvas.canvas_scale))) {
                                std::unique_ptr<nexus::editor::IEditorCommand> command;
                                if (resize_handle >= 0) {
                                    const auto& d = rect->data();
                                    command = std::make_unique<nexus::editor::UIRectResizeCommand>(context, hit,
                                        glm::vec2(d.anchored_position.x, d.anchored_position.y), glm::vec2(d.size_delta.x, d.size_delta.y),
                                        glm::vec2(d.anchored_position.x, d.anchored_position.y), glm::vec2(d.size_delta.x, d.size_delta.y), key);
                                } else command = std::make_unique<nexus::editor::ComponentPropertyCommand>(context.project_id, context.scene_id,
                                    context.scene_generation, hit, ComponentType::UIRect,
                                    nexus::scene::ComponentPropertyId::UIRectAnchoredPosition, before, before, key);
                                const auto result = edit_session_.begin_edit({
                                    .project_uuid = context.project_id, .scene_id = context.scene_id,
                                    .scene_generation = context.scene_generation, .game_object_id = hit,
                                    .component_type = ComponentType::UIRect,
                                    .property_id = nexus::scene::ComponentPropertyId::UIRectAnchoredPosition,
                                    .merge_key = key, .source = nexus::editor::EditorEditSource::Other, .before_value = before},
                                    std::move(command), context);
                                if (result.success) {
                                    command_stack_.break_merge_chain(); ui_editor_nudge_object_ = {};
                                    ui_editor_drag_parent_ = parent;
                                    ui_editor_drag_before_rect_ = rect->data();
                                    ui_editor_alignment_rects_.clear();
                                    ui_editor_alignment_rects_.push_back(parent);
                                    for (const auto& e : preview.layout.entries()) {
                                        const auto* sibling = scene_->game_object(e.game_object_id);
                                        if (sibling && sibling->id() != hit && sibling->parent_id() == scene_->game_object(hit)->parent_id() &&
                                            e.canvas_id == object->id() && !sibling->editor_hidden())
                                            ui_editor_alignment_rects_.push_back(e.screen_rect);
                                    }
                                    ui_editor_drag_object_ = hit;
                                    ui_editor_resize_handle_ = resize_handle;
                                    ui_editor_drag_workspace_origin_ = origin; ui_editor_drag_workspace_size_ = area;
                                    ui_editor_drag_view_origin_ = ui_editor_viewport_.origin();
                                    ui_editor_drag_resolution_ = data.reference_resolution; ui_editor_drag_zoom_ = scale;
                                }
                            }
                        }
                    } else selection_.clear(); // Hierarchy rule; preserve Project asset selection.
                }
                const auto point = [&](runtime_ui::UiVec2 p) { return ImVec2(min.x + p.x * scale, min.y + p.y * scale); };
                const auto color = [](runtime_ui::UiColor c) { return ImGui::ColorConvertFloat4ToU32({c.r, c.g, c.b, c.a}); };
                const auto draw_polygon=[&](const auto& vertices, ImU32 tint, std::uint64_t texture=0) {
                    const auto flags=draw->Flags;
                    draw->Flags &= ~ImDrawListFlags_AntiAliasedFill; // Avoid translucent seams on internal fan edges.
                    for (std::size_t i=1;i+1<vertices.size();++i) {
                        const auto a=point(vertices[0].pixel),b=point(vertices[i].pixel),c=point(vertices[i+1].pixel);
                        if (texture) draw->AddImageQuad(static_cast<ImTextureID>(texture),a,b,c,c,
                            {vertices[0].uv.x,vertices[0].uv.y},{vertices[i].uv.x,vertices[i].uv.y},
                            {vertices[i+1].uv.x,vertices[i+1].uv.y},{vertices[i+1].uv.x,vertices[i+1].uv.y},tint);
                        else draw->AddTriangleFilled(a,b,c,tint);
                    }
                    draw->Flags=flags;
                };
                for (const auto& item : preview.items) {
                    const auto rect = item.text ? preview.texts[item.index].clip_rect : preview.images[item.index].clip_rect;
                    if (!nexus::editor::UIEditorCanvasWorkspace::visible(rect,local_visible)) continue;
                    const auto clip = item.text ? preview.texts[item.index].clip_rect :
                        preview.images[item.index].clip_rect;
                    draw->PushClipRect(point(clip.min), point({clip.min.x + clip.size.x, clip.min.y + clip.size.y}), true);
                    if (item.text) {
                        const auto& glyph = preview.texts[item.index];
                        // Use Runtime glyph coverage and exact glyph quad placement, not
                        // ImGui's independent font metrics/line wrapping. Cached spans
                        // need no extra GPU atlas or cross-frame descriptor ownership.
                        for (const auto& span : preview.glyph_spans(glyph.glyph, *ui_editor_fonts_.atlas)) {
                            auto tint = glyph.color; tint.a *= span.coverage / 255.0f;
                            const runtime_ui::UiCalculatedRect span_rect{{glyph.screen_rect.min.x+span.x,glyph.screen_rect.min.y+span.y},
                                {static_cast<float>(span.width),1}};
                            draw_polygon(runtime_ui::ui_clipped_quad(span_rect,glyph.transform,glyph.clip_polygon,glyph.clip_rect),color(tint));
                        }
                    } else {
                        const auto& image = preview.images[item.index];
                        auto rect = image.screen_rect;
                        auto tint = image.color;
                        std::uint64_t texture = 0;
                        if (!image.texture_ref.uuid.empty()) {
                            const auto* entry = scene_->asset_manager().asset_registry().find_by_uuid(image.texture_ref.uuid);
                            bool failed = !entry || entry->missing || entry->type != nexus::assets::AssetType::Texture;
                            if (!failed) {
                                if (auto request = project_panel_.texture_preview_request(image.texture_ref.uuid, 512)) {
                                    request->priority = nexus::editor::preview::AssetPreviewPriority::Inspector;
                                    if (const auto result = project_panel_.query_asset_preview(*request)) {
                                        failed = result->error.failed();
                                        if (!failed && (result->state == nexus::editor::preview::AssetPreviewState::Ready || result->showing_stale_preview)) {
                                            texture = project_panel_.resolve_asset_preview_texture(result->handle);
                                            if (texture && image.maintain_aspect && result->gpu_publication.width && result->gpu_publication.height) {
                                                const float fit = std::min(rect.size.x / result->gpu_publication.width, rect.size.y / result->gpu_publication.height);
                                                const runtime_ui::UiVec2 size{result->gpu_publication.width * fit, result->gpu_publication.height * fit};
                                                rect.min.x += (rect.size.x - size.x) * .5f; rect.min.y += (rect.size.y - size.y) * .5f; rect.size = size;
                                            }
                                        }
                                    }
                                }
                            }
                            if (!texture) tint = nexus::editor::ui_editor_texture_placeholder(failed, tint.a);
                        }
                        draw_polygon(runtime_ui::ui_clipped_quad(rect,image.transform,image.clip_polygon,image.clip_rect),color(tint),texture);
                    }
                    draw->PopClipRect();
                }
                for (const auto& entry : preview.layout.entries()) {
                    if (entry.canvas_id != object->id() || !selection_.contains(entry.game_object_id) ||
                        !scene_->game_object(entry.game_object_id)) continue;
                    draw->PushClipRect(point(entry.clip_rect.min),
                        point({entry.clip_rect.min.x + entry.clip_rect.size.x, entry.clip_rect.min.y + entry.clip_rect.size.y}), true);
                    const auto corners=runtime_ui::ui_corners(entry.screen_rect,entry.transform);
                    for (std::size_t i=0;i<4;++i) draw->AddLine(point(corners[i]),point(corners[(i+1)%4]),
                        ImGui::ColorConvertFloat4ToU32(EditorTheme::color(EditorTheme::ColorToken::Accent)),2*EditorTheme::metrics().dpi_scale);
                    draw->PopClipRect();
                }
                // Editor overlay only; constant screen/DPI size regardless of Zoom.
                if (authoring_edits_allowed()) for (const auto& entry : preview.layout.entries()) {
                    const auto* selected = scene_->game_object(entry.game_object_id);
                    if (entry.canvas_id != object->id() || entry.game_object_id != selection_.primary_id() ||
                        !selected || !selected->component<UIRectComponent>()) continue;
                    if (entry.transform.x != runtime_ui::UiVec2{1,0} || entry.transform.y != runtime_ui::UiVec2{0,1}) continue;
                    const auto radius = EditorTheme::metrics().ui_resize_handle_radius;
                    for (const auto handle : nexus::editor::ui_rect_handle_points) {
                        const runtime_ui::UiVec2 center{entry.screen_rect.min.x + handle.x * entry.screen_rect.size.x,
                            entry.screen_rect.min.y + handle.y * entry.screen_rect.size.y};
                        if (center.x < entry.clip_rect.min.x || center.y < entry.clip_rect.min.y ||
                            center.x > entry.clip_rect.min.x + entry.clip_rect.size.x ||
                            center.y > entry.clip_rect.min.y + entry.clip_rect.size.y) continue;
                        const auto p = point(center);
                        draw->AddRectFilled({p.x-radius, p.y-radius}, {p.x+radius, p.y+radius},
                            ImGui::ColorConvertFloat4ToU32(EditorTheme::color(EditorTheme::ColorToken::Raised)));
                        draw->AddRect({p.x-radius, p.y-radius}, {p.x+radius, p.y+radius},
                            ImGui::ColorConvertFloat4ToU32(EditorTheme::color(EditorTheme::ColorToken::Accent)));
                    }
                }
                draw->AddRect(min, max, ImGui::ColorConvertFloat4ToU32(EditorTheme::color(EditorTheme::ColorToken::Border)));
                if (ui_editor_drag_object_.valid() && canvas_id==ui_editor_panel_.canvas_id()) for (std::size_t i = 0; i < snap_visual.guide_count; ++i) {
                    const auto& g = snap_visual.guides[i];
                    draw->AddLine(point(g.vertical ? runtime_ui::UiVec2{g.position,g.begin} : runtime_ui::UiVec2{g.begin,g.position}),
                        point(g.vertical ? runtime_ui::UiVec2{g.position,g.end} : runtime_ui::UiVec2{g.end,g.position}),
                        ImGui::ColorConvertFloat4ToU32(EditorTheme::color(EditorTheme::ColorToken::Info)), EditorTheme::metrics().dpi_scale);
                }
                if (!ui_editor_fonts_.atlas || ui_editor_fonts_.pending())
                    draw->AddText(min, ImGui::ColorConvertFloat4ToU32(EditorTheme::color(EditorTheme::ColorToken::Warning)),
                        ui_editor_fonts_.pending() ? ui::text("Loading preview fonts...") : ui::text("Preview font unavailable."));
                ImGui::PopID();
            }
        }
        else cancel_ui_editor_drag();
        ImGui::EndChild();
        ImGui::PopStyleColor();
    }
    if (available.x <= 1 || available.y <= 1 || !std::isfinite(data.reference_resolution.x) ||
        !std::isfinite(data.reference_resolution.y) || data.reference_resolution.x <= 0 ||
        data.reference_resolution.y <= 0) cancel_ui_editor_drag();
    ImGui::End();
    // Mutate only after all draw iteration and references into Scene are finished.
    if (create_kind || action != ObjectAction::None) {
        cancel_ui_editor_drag();
        auto context = command_context();
        if (!finish_active_edit_session_before_begin(context)) return;
    }
    if (create_kind && authoring_edits_allowed()) {
        cancel_ui_editor_drag();
        const bool valid_scope = !create_target || (create_target->project == project_context_.project_uuid &&
            create_target->scene == command_scene_identity_ && create_target->generation == command_scene_generation_);
        if (*create_kind == GameObjectSnapshotKind::UICanvas && valid_scope) {
            create_hierarchy_game_object(*create_kind, nexus::editor::hierarchy_create_target(
                current_command_scope(), nexus::editor::HierarchyCreateRegion::Background));
        } else if (create_target) {
            auto snapshot = nexus::runtime::ui::capture_scene_ui_layout_snapshot(*scene_, project_context_.project_uuid,
                command_scene_identity_, command_scene_generation_);
            for (auto& node : snapshot.nodes)
                if (const auto* source = scene_->game_object(node.id); source && source->editor_hidden()) node.active = false;
            nexus::runtime::ui::UIRuntimeLayoutSystem layout;
            const auto* canvas = scene_->game_object(create_target->canvas);
            if (canvas && canvas->component<UICanvasComponent>()) {
                layout.update(snapshot, canvas->component<UICanvasComponent>()->data().reference_resolution);
                auto created = scene_->make_game_object_snapshot(*create_kind, create_target->parent);
                if (created.ui_rect && nexus::editor::ui_editor_place_created_rect(*created.ui_rect, *create_target,
                    snapshot, layout.entries(), visible_canvas)) create_game_object_from_snapshot(std::move(created));
                else NEXUS_WARN("UI creation rejected: target is stale, inactive, or outside the visible Canvas");
            }
        }
    }
    if (action != ObjectAction::None) {
        cancel_ui_editor_drag();
        switch (action) {
        case ObjectAction::Undo: undo_editor_command(); break;
        case ObjectAction::Redo: redo_editor_command(); break;
        case ObjectAction::Delete: delete_selected_object(); break;
        case ObjectAction::Duplicate: duplicate_selected_object(); break;
        case ObjectAction::Copy: copy_selected_game_objects(); break;
        case ObjectAction::Paste: {
            const auto snapshot = nexus::runtime::ui::capture_scene_ui_layout_snapshot(*scene_, project_context_.project_uuid,
                command_scene_identity_, command_scene_generation_);
            auto target = nexus::editor::ui_editor_creation_target(snapshot, ui_editor_panel_.canvas_id(),
                selection_.primary_id(), {0, 0}, focused_preview.layout.entries());
            if (target) paste_game_objects_from_clipboard(target->parent);
            break;
        }
        default: break;
        }
    }
}
