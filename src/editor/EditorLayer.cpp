#define IMGUI_DEFINE_MATH_OPERATORS
#include "EditorLayer.h"

#include "../core/Log.h"
#include "../scene/RenderObject.h"
#include "../scene/Scene.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <array>
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <limits>
#include <glm/gtc/type_ptr.hpp>
#include <ImGuizmo.h>

namespace {

const std::filesystem::path kDefaultScenePath = "assets/scenes/default.nscene";
constexpr float kMainToolbarHeight = 24.0f;

enum class EditorIcon {
    Play,
    Pause,
    Step,
    Move,
    Rotate,
    Scale,
    Grid
};

bool draw_icon_button(
    const char* id,
    EditorIcon icon,
    bool selected,
    const char* tooltip,
    const ImVec2& size = ImVec2(20.0f, 18.0f)) {
    const ImVec2 top_left = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(id, size);
    const bool hovered = ImGui::IsItemHovered();
    const bool pressed = ImGui::IsItemClicked();

    ImDrawList* draw_list = ImGui::GetWindowDrawList();
    const ImU32 background = selected
        ? IM_COL32(58, 116, 176, 255)
        : hovered ? IM_COL32(74, 74, 78, 255) : IM_COL32(48, 48, 52, 220);
    const ImU32 foreground = IM_COL32(225, 225, 230, 255);
    draw_list->AddRectFilled(top_left, top_left + size, background, 4.0f);
    draw_list->AddRect(top_left, top_left + size, IM_COL32(90, 90, 96, 255), 4.0f);

    const ImVec2 center = top_left + ImVec2(size.x * 0.5f, size.y * 0.5f);
    switch (icon) {
    case EditorIcon::Play:
        draw_list->AddTriangleFilled(
            center + ImVec2(-4.0f, -7.0f),
            center + ImVec2(-4.0f, 7.0f),
            center + ImVec2(7.0f, 0.0f), foreground);
        break;
    case EditorIcon::Pause:
        draw_list->AddRectFilled(center + ImVec2(-6.0f, -7.0f), center + ImVec2(-2.0f, 7.0f), foreground, 1.0f);
        draw_list->AddRectFilled(center + ImVec2(2.0f, -7.0f), center + ImVec2(6.0f, 7.0f), foreground, 1.0f);
        break;
    case EditorIcon::Step:
        draw_list->AddTriangleFilled(
            center + ImVec2(-7.0f, -6.0f),
            center + ImVec2(-7.0f, 6.0f),
            center + ImVec2(3.0f, 0.0f), foreground);
        draw_list->AddRectFilled(center + ImVec2(5.0f, -7.0f), center + ImVec2(7.0f, 7.0f), foreground);
        break;
    case EditorIcon::Move:
        draw_list->AddLine(center + ImVec2(-8.0f, 0.0f), center + ImVec2(8.0f, 0.0f), foreground, 2.0f);
        draw_list->AddLine(center + ImVec2(0.0f, -8.0f), center + ImVec2(0.0f, 8.0f), foreground, 2.0f);
        draw_list->AddTriangleFilled(center + ImVec2(8.0f, 0.0f), center + ImVec2(3.0f, -3.0f), center + ImVec2(3.0f, 3.0f), foreground);
        draw_list->AddTriangleFilled(center + ImVec2(0.0f, -8.0f), center + ImVec2(-3.0f, -3.0f), center + ImVec2(3.0f, -3.0f), foreground);
        break;
    case EditorIcon::Rotate:
        draw_list->PathArcTo(center, 8.0f, 0.45f, 5.6f, 20);
        draw_list->PathStroke(foreground, 0, 2.0f);
        draw_list->AddTriangleFilled(center + ImVec2(7.0f, -4.0f), center + ImVec2(9.0f, 2.0f), center + ImVec2(3.0f, 0.0f), foreground);
        break;
    case EditorIcon::Scale:
        draw_list->AddLine(center + ImVec2(-6.0f, 6.0f), center + ImVec2(6.0f, -6.0f), foreground, 2.0f);
        draw_list->AddRectFilled(center + ImVec2(3.0f, -9.0f), center + ImVec2(9.0f, -3.0f), foreground, 1.0f);
        draw_list->AddRect(center + ImVec2(-9.0f, 3.0f), center + ImVec2(-3.0f, 9.0f), foreground, 1.0f);
        break;
    case EditorIcon::Grid:
        for (int offset = -6; offset <= 6; offset += 6) {
            draw_list->AddLine(
                center + ImVec2(static_cast<float>(offset), -7.0f),
                center + ImVec2(static_cast<float>(offset), 7.0f),
                foreground,
                offset == 0 ? 2.0f : 1.0f);
            draw_list->AddLine(
                center + ImVec2(-7.0f, static_cast<float>(offset)),
                center + ImVec2(7.0f, static_cast<float>(offset)),
                foreground,
                offset == 0 ? 2.0f : 1.0f);
        }
        break;
    }

    if (hovered && tooltip != nullptr) {
        ImGui::SetTooltip("%s", tooltip);
    }
    return pressed;
}

glm::quat rotation_quat_from_matrix(const glm::mat4& matrix) {
    glm::vec3 column_x = glm::vec3(matrix[0]);
    glm::vec3 column_y = glm::vec3(matrix[1]);
    glm::vec3 column_z = glm::vec3(matrix[2]);

    if (glm::length(column_x) > 0.0f) {
        column_x = glm::normalize(column_x);
    }
    if (glm::length(column_y) > 0.0f) {
        column_y = glm::normalize(column_y);
    }
    if (glm::length(column_z) > 0.0f) {
        column_z = glm::normalize(column_z);
    }

    glm::mat3 rotation_matrix{};
    rotation_matrix[0] = column_x;
    rotation_matrix[1] = column_y;
    rotation_matrix[2] = column_z;
    return glm::normalize(glm::quat_cast(rotation_matrix));
}

void draw_model_instance_node(const ModelInstance& instance, uint32_t node_index) {
    if (node_index >= instance.nodes().size()) return;
    const ModelInstanceNode& node = instance.nodes()[node_index];
    ImGuiTreeNodeFlags flags =
        ImGuiTreeNodeFlags_OpenOnArrow |
        ImGuiTreeNodeFlags_SpanAvailWidth;
    if (node.children.empty()) {
        flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
    }
    ImGui::PushID(static_cast<int>(node_index));
    const bool open = ImGui::TreeNodeEx(
        node.name.empty() ? "Unnamed Model Node" : node.name.c_str(), flags);
    if (ImGui::IsItemHovered() && !node.meshes.empty()) {
        ImGui::SetTooltip("%zu Mesh binding(s)\n%s",
            node.meshes.size(), node.source_node_path.c_str());
    }
    if (open && !node.children.empty()) {
        for (uint32_t child_index : node.children) {
            draw_model_instance_node(instance, child_index);
        }
        ImGui::TreePop();
    }
    ImGui::PopID();
}

} // namespace

void EditorLayer::set_scene(Scene* scene) {
    scene_ = scene;
    project_panel_.set_asset_manager(scene_ ? &scene_->asset_manager() : nullptr);
    selected_object_index_ = 0;
}

void EditorLayer::set_scene_texture(ImTextureID texture_id) {
    scene_texture_id_ = texture_id;
}

void EditorLayer::set_game_texture(ImTextureID texture_id) {
    game_texture_id_ = texture_id;
}

void EditorLayer::set_scene_camera_matrices(
    const glm::mat4& view,
    const glm::mat4& projection) {
    scene_view_matrix_ = view;
    scene_projection_matrix_ = projection;
}

void EditorLayer::draw() {
    draw_main_menu_bar();
    draw_dockspace();
    draw_toolbar();
    draw_viewport();
    draw_game_view();
    draw_hierarchy();
    draw_inspector();
    draw_project();
    draw_console();
}

void EditorLayer::draw_main_menu_bar() {
    if (ImGui::BeginMainMenuBar()) {
        if (ImGui::BeginMenu("File")) {
            ImGui::MenuItem("New Scene", "Ctrl+N");
            if (ImGui::MenuItem("Open Scene", "Ctrl+O")) {
                load_default_scene();
            }
            if (ImGui::MenuItem("Save Scene", "Ctrl+S")) {
                save_default_scene();
            }
            ImGui::Separator();
            ImGui::MenuItem("Exit");
            ImGui::EndMenu();
        }

        if (ImGui::BeginMenu("Edit")) {
            ImGui::MenuItem("Undo", "Ctrl+Z");
            ImGui::MenuItem("Redo", "Ctrl+Y");
            ImGui::EndMenu();
        }

        if (ImGui::BeginMenu("View")) {
            ImGui::MenuItem("Viewport");
            ImGui::MenuItem("Hierarchy");
            ImGui::MenuItem("Inspector");
            ImGui::MenuItem("Console");
            ImGui::EndMenu();
        }

        ImGui::EndMainMenuBar();
    }
}

void EditorLayer::setup_default_dock_layout(unsigned int dockspace_id) {
    ImGui::DockBuilderRemoveNode(dockspace_id);
    ImGui::DockBuilderAddNode(dockspace_id, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dockspace_id, ImGui::GetMainViewport()->WorkSize);

    ImGuiID center_id = dockspace_id;
    ImGuiID left_id = ImGui::DockBuilderSplitNode(center_id, ImGuiDir_Left, 0.20f, nullptr, &center_id);
    ImGuiID right_id = ImGui::DockBuilderSplitNode(center_id, ImGuiDir_Right, 0.24f, nullptr, &center_id);
    ImGuiID bottom_id = ImGui::DockBuilderSplitNode(center_id, ImGuiDir_Down, 0.26f, nullptr, &center_id);
    ImGuiID project_id = bottom_id;
    ImGuiID console_id = ImGui::DockBuilderSplitNode(project_id, ImGuiDir_Right, 0.50f, nullptr, &project_id);

    ImGui::DockBuilderDockWindow("Hierarchy", left_id);
    ImGui::DockBuilderDockWindow("Inspector", right_id);
    ImGui::DockBuilderDockWindow("Scene", center_id);
    ImGui::DockBuilderDockWindow("Game", center_id);
    ImGui::DockBuilderDockWindow("Project", project_id);
    ImGui::DockBuilderDockWindow("Console", console_id);
    ImGui::DockBuilderFinish(dockspace_id);
}

void EditorLayer::draw_dockspace() {
    ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos + ImVec2(0.0f, kMainToolbarHeight));
    ImGui::SetNextWindowSize(ImVec2(
        viewport->WorkSize.x,
        std::max(1.0f, viewport->WorkSize.y - kMainToolbarHeight)));
    ImGui::SetNextWindowViewport(viewport->ID);

    ImGuiWindowFlags window_flags =
        ImGuiWindowFlags_NoDocking |
        ImGuiWindowFlags_NoTitleBar |
        ImGuiWindowFlags_NoCollapse |
        ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoBringToFrontOnFocus |
        ImGuiWindowFlags_NoNavFocus;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::Begin("EditorDockSpace", nullptr, window_flags);
    ImGui::PopStyleVar(3);

    ImGuiID dockspace_id = ImGui::GetID("NexusEditorDockSpace");
    ImGui::DockSpace(dockspace_id, ImVec2(0.0f, 0.0f));

    if (!dock_layout_initialized_) {
        setup_default_dock_layout(dockspace_id);
        dock_layout_initialized_ = true;
    }

    ImGui::End();
}

void EditorLayer::draw_toolbar() {
    ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(ImVec2(viewport->WorkSize.x, kMainToolbarHeight));
    ImGui::SetNextWindowViewport(viewport->ID);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(4.0f, 3.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(1.0f, 1.0f));
    ImGui::Begin("Toolbar", nullptr,
        ImGuiWindowFlags_NoTitleBar |
        ImGuiWindowFlags_NoScrollbar |
        ImGuiWindowFlags_NoScrollWithMouse |
        ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoDocking |
        ImGuiWindowFlags_NoCollapse |
        ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::PopStyleVar(4);

    const float playback_width = 20.0f * 3.0f + ImGui::GetStyle().ItemSpacing.x * 2.0f;
    ImGui::SetCursorPosX((ImGui::GetWindowSize().x - playback_width) * 0.5f);
    if (draw_icon_button("##Play", EditorIcon::Play, play_mode_active_ && !play_mode_paused_, "Play")) {
        play_mode_active_ = !play_mode_active_;
        play_mode_paused_ = false;
    }
    ImGui::SameLine();
    if (draw_icon_button("##Pause", EditorIcon::Pause, play_mode_paused_, "Pause")) {
        if (play_mode_active_) {
            play_mode_paused_ = !play_mode_paused_;
        }
    }
    ImGui::SameLine();
    draw_icon_button("##Step", EditorIcon::Step, false, "Step");

    ImGui::End();
}

void EditorLayer::draw_viewport() {
    scene_viewport_mouse_wheel_delta_ = 0.0f;
    scene_focus_requested_ = false;
    scene_camera_input_blocked_ = false;

    ImGui::Begin("Scene");
    ImGui::TextUnformatted("Scene");
    ImGui::Separator();

    ImVec2 available = ImGui::GetContentRegionAvail();
    scene_viewport_size_ = available;
    scene_viewport_hovered_ = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);

    if (available.x <= 1.0f || available.y <= 1.0f) {
        ImGui::End();
        return;
    }

    if (scene_texture_id_ == ImTextureID_Invalid) {
        ImGui::TextDisabled("Scene render target is not ready");
        ImGui::End();
        return;
    }

    ImGui::Image(scene_texture_id_, available, ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f));
    scene_viewport_min_ = ImGui::GetItemRectMin();
    scene_viewport_hovered_ =
        ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* payload =
                ImGui::AcceptDragDropPayload(
                    EditorProjectPanel::kModelDragPayload)) {
            const char* path_text =
                static_cast<const char*>(payload->Data);
            if (path_text && payload->DataSize > 1) {
                pending_model_drop_ =
                    std::filesystem::path(path_text);
            }
        }
        ImGui::EndDragDropTarget();
    }

    draw_scene_transform_toolbar();

    const ImVec2 mouse_position = ImGui::GetIO().MousePos;
    const bool transform_toolbar_hovered =
        mouse_position.x >= scene_viewport_min_.x + 8.0f &&
        mouse_position.x <= scene_viewport_min_.x + 280.0f &&
        mouse_position.y >= scene_viewport_min_.y + 8.0f &&
        mouse_position.y <= scene_viewport_min_.y + 48.0f;
    scene_camera_input_blocked_ = ImGuizmo::IsUsingAny() || transform_toolbar_hovered;
    if (scene_viewport_hovered_ && !scene_camera_input_blocked_) {
        ImGuiIO& io = ImGui::GetIO();
        scene_viewport_mouse_wheel_delta_ = io.MouseWheel;
        scene_focus_requested_ = ImGui::IsKeyPressed(ImGuiKey_F, false);

        if (!io.WantTextInput && !ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
            if (ImGui::IsKeyPressed(ImGuiKey_W, false)) {
                gizmo_operation_ = ImGuizmo::TRANSLATE;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_E, false)) {
                gizmo_operation_ = ImGuizmo::ROTATE;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_R, false)) {
                gizmo_operation_ = ImGuizmo::SCALE;
            }
        }
    }

    draw_selected_object_highlight();
    draw_transform_gizmo();
    draw_view_gizmo();
    scene_camera_input_blocked_ = ImGuizmo::IsUsingAny() || transform_toolbar_hovered;

    ImGui::End();
}

void EditorLayer::draw_scene_transform_toolbar() {
    ImGui::SetCursorScreenPos(scene_viewport_min_ + ImVec2(10.0f, 10.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4.0f, 0.0f));
    ImGui::BeginGroup();

    if (draw_icon_button(
            "##SceneMove",
            EditorIcon::Move,
            gizmo_operation_ == ImGuizmo::TRANSLATE,
            "Move (W)",
            ImVec2(32.0f, 28.0f))) {
        gizmo_operation_ = ImGuizmo::TRANSLATE;
    }
    ImGui::SameLine();
    if (draw_icon_button(
            "##SceneRotate",
            EditorIcon::Rotate,
            gizmo_operation_ == ImGuizmo::ROTATE,
            "Rotate (E)",
            ImVec2(32.0f, 28.0f))) {
        gizmo_operation_ = ImGuizmo::ROTATE;
    }
    ImGui::SameLine();
    if (draw_icon_button(
            "##SceneScale",
            EditorIcon::Scale,
            gizmo_operation_ == ImGuizmo::SCALE,
            "Scale (R)",
            ImVec2(32.0f, 28.0f))) {
        gizmo_operation_ = ImGuizmo::SCALE;
    }
    ImGui::SameLine();
    ImGui::Dummy(ImVec2(4.0f, 1.0f));
    ImGui::SameLine();

    if (ImGui::Selectable(
            "Local",
            gizmo_mode_ == ImGuizmo::LOCAL,
            0,
            ImVec2(48.0f, 28.0f))) {
        gizmo_mode_ = ImGuizmo::LOCAL;
    }
    ImGui::SameLine(0.0f, 1.0f);
    if (ImGui::Selectable(
            "World",
            gizmo_mode_ == ImGuizmo::WORLD,
            0,
            ImVec2(50.0f, 28.0f))) {
        gizmo_mode_ = ImGuizmo::WORLD;
    }
    ImGui::SameLine();

    if (draw_icon_button(
            "##SceneGrid",
            EditorIcon::Grid,
            editor_grid_visible_,
            "Toggle Grid (right-click for Grid Size)",
            ImVec2(32.0f, 28.0f))) {
        editor_grid_visible_ = !editor_grid_visible_;
    }
    if (ImGui::BeginPopupContextItem("SceneGridSettings")) {
        ImGui::TextUnformatted("Grid Settings");
        ImGui::Separator();
        ImGui::SetNextItemWidth(120.0f);
        ImGui::DragFloat(
            "Grid Size",
            &editor_grid_base_size_,
            0.05f,
            0.1f,
            100.0f,
            "%.2f");
        ImGui::EndPopup();
    }

    ImGui::EndGroup();
    ImGui::PopStyleVar();
}

std::optional<glm::vec3> EditorLayer::scene_focus_position() const {
    if (scene_ == nullptr) {
        return std::nullopt;
    }

    if (selected_object_index_ == -2) {
        return scene_->game_camera().transform.position;
    }

    if (selected_object_index_ == -3) {
        return scene_->directional_light().transform.position;
    }

    if (selected_object_index_ < 0) {
        return std::nullopt;
    }

    const RenderObject* selected_object =
        scene_->render_object_at(static_cast<size_t>(selected_object_index_));
    if (selected_object == nullptr) {
        return std::nullopt;
    }

    return selected_object->transform.position;
}

std::optional<std::filesystem::path>
EditorLayer::take_pending_model_drop() {
    std::optional<std::filesystem::path> result =
        std::move(pending_model_drop_);
    pending_model_drop_.reset();
    return result;
}

void EditorLayer::draw_game_view() {
    ImGui::Begin("Game");
    ImGui::TextUnformatted("Game");
    ImGui::Separator();

    ImVec2 available = ImGui::GetContentRegionAvail();
    game_viewport_size_ = available;

    if (available.x <= 1.0f || available.y <= 1.0f) {
        ImGui::End();
        return;
    }

    if (game_texture_id_ == ImTextureID_Invalid) {
        ImGui::TextDisabled("Game render target is not ready");
        ImGui::End();
        return;
    }

    ImGui::Image(game_texture_id_, available, ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f));
    ImGui::End();
}

void EditorLayer::draw_hierarchy() {
    ImGui::Begin("Hierarchy");
    ImGui::TextUnformatted("Scene");
    ImGui::Separator();

    if (scene_ == nullptr) {
        ImGui::TextDisabled("No scene loaded");
        ImGui::End();
        return;
    }

    const bool camera_selected = selected_object_index_ == -2;
    if (ImGui::Selectable(scene_->game_camera().name.c_str(), camera_selected)) {
        selected_object_index_ = -2;
        project_panel_.clear_selection();
    }

    const bool light_selected = selected_object_index_ == -3;
    if (ImGui::Selectable(scene_->directional_light().name.c_str(), light_selected)) {
        selected_object_index_ = -3;
        project_panel_.clear_selection();
    }

    ImGui::Separator();

    const size_t object_count = scene_->render_object_count();
    if (object_count > 0) {
        if (selected_object_index_ == -1 ||
            selected_object_index_ >= static_cast<int>(object_count)) {
            selected_object_index_ = 0;
        }
    } else {
        selected_object_index_ = -1;
        ImGui::TextDisabled("Scene is empty");
    }

    bool deleted_object = false;
    for (size_t index = 0; index < object_count; ++index) {
        const RenderObject* object = scene_->render_object_at(index);
        if (object == nullptr) {
            continue;
        }

        const bool is_selected = selected_object_index_ == static_cast<int>(index);
        const char* display_name = object->name.empty() ? "Unnamed Object" : object->name.c_str();

        ImGui::PushID(static_cast<int>(index));
        if (ImGui::Selectable(display_name, is_selected)) {
            selected_object_index_ = static_cast<int>(index);
            project_panel_.clear_selection();
        }

        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* payload =
                    ImGui::AcceptDragDropPayload(EditorProjectPanel::kMaterialDragPayload)) {
                const char* path_text = static_cast<const char*>(payload->Data);
                if (path_text != nullptr && payload->DataSize > 1) {
                    selected_object_index_ = static_cast<int>(index);
                    assign_material_to_object(index, std::filesystem::path(path_text));
                }
            }
            ImGui::EndDragDropTarget();
        }

        if (ImGui::BeginPopupContextItem("ObjectContextMenu")) {
            selected_object_index_ = static_cast<int>(index);
            project_panel_.clear_selection();

            if (ImGui::MenuItem("Duplicate")) {
                duplicate_selected_object();
            }

            if (ImGui::MenuItem("Delete")) {
                delete_selected_object();
                deleted_object = true;
            }

            ImGui::EndPopup();
        }

        ImGui::PopID();

        if (deleted_object) {
            break;
        }
    }

    if (!scene_->model_instances().empty()) {
        ImGui::Separator();
        ImGui::TextDisabled("Imported Models");
        for (const std::unique_ptr<ModelInstance>& instance : scene_->model_instances()) {
            if (!instance) continue;
            ImGui::PushID(instance.get());
            const bool open = ImGui::TreeNodeEx(
                instance->name().empty() ? "Unnamed Model" : instance->name().c_str(),
                ImGuiTreeNodeFlags_DefaultOpen |
                    ImGuiTreeNodeFlags_OpenOnArrow |
                    ImGuiTreeNodeFlags_SpanAvailWidth);
            if (open) {
                draw_model_instance_node(*instance, instance->root_node());
                ImGui::TreePop();
            }
            ImGui::PopID();
        }
    }
    if (!scene_->missing_model_instances().empty()) {
        ImGui::Separator();
        ImGui::TextDisabled("Missing Models");
        for (const Scene::MissingModelInstance& missing :
             scene_->missing_model_instances()) {
            ImGui::TextColored(
                ImVec4(1.0f, 0.35f, 0.3f, 1.0f),
                "Missing Model: %s",
                missing.name.c_str());
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip(
                    "UUID: %s", missing.model_ref.uuid.c_str());
            }
        }
    }

    if (ImGui::BeginPopupContextWindow(
        "HierarchyContextMenu",
        ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems)) {
        if (ImGui::BeginMenu("Create")) {
            if (ImGui::MenuItem("Cube")) {
                create_primitive_object(PrimitiveMeshType::Cube);
            }

            if (ImGui::MenuItem("Quad")) {
                create_primitive_object(PrimitiveMeshType::Quad);
            }

            ImGui::EndMenu();
        }

        ImGui::Separator();

        const bool has_selection = selected_object_index_ >= 0 &&
            selected_object_index_ < static_cast<int>(scene_->render_object_count());

        if (ImGui::MenuItem("Duplicate", nullptr, false, has_selection)) {
            duplicate_selected_object();
        }

        if (ImGui::MenuItem("Delete", nullptr, false, has_selection)) {
            delete_selected_object();
        }

        ImGui::EndPopup();
    }

    ImGui::End();
}

void EditorLayer::draw_inspector() {
    ImGui::Begin("Inspector");

    if (MaterialAsset* material_asset = project_panel_.selected_material_asset()) {
        ImGui::Text("Material: %s", material_asset->name.c_str());
        ImGui::Separator();
        ImGui::TextDisabled("UUID: %s", material_asset->handle.uuid.c_str());
        ImGui::TextDisabled("Path: %s", project_panel_.selected_asset_path().string().c_str());

        bool changed = false;
        std::array<char, 128> name_buffer{};
        std::snprintf(name_buffer.data(), name_buffer.size(), "%s", material_asset->name.c_str());
        const bool name_changed =
            ImGui::InputText("Name", name_buffer.data(), name_buffer.size());
        if (name_changed) {
            material_asset->name = name_buffer.data();
            changed = true;
        }
        const bool finish_renaming = ImGui::IsItemDeactivatedAfterEdit();

        float base_color[3] = {
            material_asset->material.base_color.r,
            material_asset->material.base_color.g,
            material_asset->material.base_color.b
        };
        if (ImGui::ColorEdit3("Base Color", base_color)) {
            material_asset->material.base_color = glm::vec3(
                base_color[0], base_color[1], base_color[2]);
            changed = true;
        }

        changed |= ImGui::SliderFloat(
            "Roughness", &material_asset->material.roughness, 0.0f, 1.0f);
        changed |= ImGui::SliderFloat(
            "Metallic", &material_asset->material.metallic, 0.0f, 1.0f);

        std::array<char, 256> texture_slot_buffer{};
        std::snprintf(
            texture_slot_buffer.data(),
            texture_slot_buffer.size(),
            "%s",
            material_asset->material.texture_slot.c_str());
        if (ImGui::InputText(
                "Texture Slot",
                texture_slot_buffer.data(),
                texture_slot_buffer.size())) {
            material_asset->material.texture_slot = texture_slot_buffer.data();
            changed = true;
        }

        if (changed) {
            std::string save_error;
            if (!project_panel_.save_selected_material(&save_error)) {
                NEXUS_ERROR("Failed to save selected Material asset: {}", save_error);
            }
            sync_selected_material_to_scene();
        }
        if (finish_renaming) {
            std::string rename_error;
            if (!project_panel_.rename_selected_material_file(&rename_error)) {
                NEXUS_ERROR("Failed to rename selected Material file: {}", rename_error);
            } else if (scene_) {
                scene_->refresh_material_references();
            }
        }

        ImGui::End();
        return;
    }

    if (scene_ != nullptr && selected_object_index_ == -2) {
        CameraObject& camera = scene_->game_camera();
        ImGui::Text("Selected: %s", camera.name.c_str());
        ImGui::Separator();

        std::array<char, 128> name_buffer{};
        std::snprintf(name_buffer.data(), name_buffer.size(), "%s", camera.name.c_str());
        if (ImGui::InputText("Name", name_buffer.data(), name_buffer.size())) {
            camera.name = name_buffer.data();
        }

        float position[3] = {
            camera.transform.position.x,
            camera.transform.position.y,
            camera.transform.position.z
        };
        glm::vec3 camera_rotation_degrees = camera.transform.euler_degrees();
        float rotation[3] = {
            camera_rotation_degrees.x,
            camera_rotation_degrees.y,
            camera_rotation_degrees.z
        };

        ImGui::TextUnformatted("Camera Transform");
        if (ImGui::DragFloat3("Position", position, 0.01f)) {
            camera.transform.position = glm::vec3(position[0], position[1], position[2]);
        }
        if (ImGui::DragFloat3("Rotation", rotation, 0.1f)) {
            camera.transform.set_euler_degrees(glm::vec3(rotation[0], rotation[1], rotation[2]));
        }

        ImGui::TextUnformatted("Camera");
        ImGui::DragFloat("FOV", &camera.field_of_view_degrees, 0.1f, 1.0f, 179.0f);
        ImGui::DragFloat("Near", &camera.near_plane, 0.01f, 0.001f, 10.0f);
        ImGui::DragFloat("Far", &camera.far_plane, 1.0f, 10.0f, 10000.0f);
        ImGui::End();
        return;
    }

    if (scene_ != nullptr && selected_object_index_ == -3) {
        LightObject& light = scene_->directional_light();
        ImGui::Text("Selected: %s", light.name.c_str());
        ImGui::Separator();

        std::array<char, 128> name_buffer{};
        std::snprintf(name_buffer.data(), name_buffer.size(), "%s", light.name.c_str());
        if (ImGui::InputText("Name", name_buffer.data(), name_buffer.size())) {
            light.name = name_buffer.data();
        }

        glm::vec3 light_rotation_degrees = light.transform.euler_degrees();
        float rotation[3] = {
            light_rotation_degrees.x,
            light_rotation_degrees.y,
            light_rotation_degrees.z
        };
        float color[3] = {
            light.color.r,
            light.color.g,
            light.color.b
        };

        ImGui::TextUnformatted("Directional Light");
        if (ImGui::DragFloat3("Rotation", rotation, 0.1f)) {
            light.transform.set_euler_degrees(glm::vec3(rotation[0], rotation[1], rotation[2]));
        }
        if (ImGui::ColorEdit3("Color", color)) {
            light.color = glm::vec3(color[0], color[1], color[2]);
        }
        ImGui::DragFloat("Intensity", &light.intensity, 0.05f, 0.0f, 100.0f);

        ImGui::TextDisabled("Lighting data is stored in Scene. Shader lighting will use this in the material pass.");
        ImGui::End();
        return;
    }

    RenderObject* selected_object = nullptr;
    if (scene_ != nullptr && selected_object_index_ >= 0) {
        selected_object = scene_->render_object_at(static_cast<size_t>(selected_object_index_));
    }

    if (selected_object == nullptr) {
        ImGui::TextUnformatted("No object selected");
        ImGui::End();
        return;
    }

    ImGui::Text("Selected: %s",
        selected_object->name.empty() ? "Unnamed Object" : selected_object->name.c_str());
    ImGui::Separator();

    std::array<char, 128> name_buffer{};
    std::snprintf(name_buffer.data(), name_buffer.size(), "%s", selected_object->name.c_str());
    if (ImGui::InputText("Name", name_buffer.data(), name_buffer.size())) {
        selected_object->name = name_buffer.data();
    }

    float position[3] = {
        selected_object->transform.position.x,
        selected_object->transform.position.y,
        selected_object->transform.position.z
    };
    glm::vec3 object_rotation_degrees = selected_object->transform.euler_degrees();
    float rotation[3] = {
        object_rotation_degrees.x,
        object_rotation_degrees.y,
        object_rotation_degrees.z
    };
    float scale[3] = {
        selected_object->transform.scale.x,
        selected_object->transform.scale.y,
        selected_object->transform.scale.z
    };

    ImGui::TextUnformatted("Transform");
    if (ImGui::DragFloat3("Position", position, 0.01f)) {
        selected_object->transform.position = glm::vec3(
            position[0],
            position[1],
            position[2]);
    }

    if (ImGui::DragFloat3("Rotation", rotation, 0.1f)) {
        selected_object->transform.set_euler_degrees(glm::vec3(
            rotation[0],
            rotation[1],
            rotation[2]));
    }

    if (ImGui::DragFloat3("Scale", scale, 0.01f)) {
        selected_object->transform.scale = glm::vec3(
            scale[0],
            scale[1],
            scale[2]);
    }

    ImGui::Separator();
    ImGui::TextUnformatted("Material");

    const char* material_name = selected_object->material_ref.asset
        ? selected_object->material_ref.asset->name.c_str()
        : "None";
    ImGui::Text("Asset: %s", material_name);
    ImGui::SameLine();
    if (ImGui::Button("Select Material...")) {
        ImGui::OpenPopup("MaterialAssetPicker");
    }

    if (ImGui::BeginPopup("MaterialAssetPicker")) {
        const std::vector<std::filesystem::path> material_paths =
            project_panel_.material_asset_paths();
        if (material_paths.empty()) {
            ImGui::TextDisabled("No Material assets found");
        }
        for (const std::filesystem::path& material_path : material_paths) {
            const std::string label = material_path.stem().string();
            ImGui::PushID(material_path.string().c_str());
            if (ImGui::Selectable(label.c_str())) {
                assign_material_to_object(
                    static_cast<size_t>(selected_object_index_),
                    material_path);
                ImGui::CloseCurrentPopup();
            }
            ImGui::PopID();
        }
        ImGui::EndPopup();
    }

    const bool uses_default_material = selected_object->material_ref.asset &&
        selected_object->material_ref.asset->handle.uuid == "material:default";
    if (uses_default_material) {
        if (selected_object->material_ref.handle.uuid !=
            selected_object->material_ref.asset->handle.uuid) {
            ImGui::TextDisabled("Referenced Material is missing. Using read-only Default Material.");
        } else {
            ImGui::TextDisabled("Default Material is read-only. Assign a Material asset to edit it.");
        }
        ImGui::BeginDisabled();
    }

    float base_color[3] = {
        selected_object->material.base_color.r,
        selected_object->material.base_color.g,
        selected_object->material.base_color.b
    };
    if (ImGui::ColorEdit3("Base Color", base_color)) {
        selected_object->material.base_color = glm::vec3(
            base_color[0],
            base_color[1],
            base_color[2]);
        if (selected_object->material_ref.asset) {
            selected_object->material_ref.asset->material.base_color =
                selected_object->material.base_color;
        }
    }

    if (ImGui::SliderFloat("Roughness", &selected_object->material.roughness, 0.0f, 1.0f)) {
        if (selected_object->material_ref.asset) {
            selected_object->material_ref.asset->material.roughness =
                selected_object->material.roughness;
        }
    }
    if (ImGui::SliderFloat("Metallic", &selected_object->material.metallic, 0.0f, 1.0f)) {
        if (selected_object->material_ref.asset) {
            selected_object->material_ref.asset->material.metallic =
                selected_object->material.metallic;
        }
    }

    std::array<char, 256> texture_slot_buffer{};
    std::snprintf(
        texture_slot_buffer.data(),
        texture_slot_buffer.size(),
        "%s",
        selected_object->material.texture_slot.c_str());
    if (ImGui::InputText(
        "Texture Slot",
        texture_slot_buffer.data(),
        texture_slot_buffer.size())) {
        selected_object->material.texture_slot = texture_slot_buffer.data();
        if (selected_object->material_ref.asset) {
            selected_object->material_ref.asset->material.texture_slot =
                selected_object->material.texture_slot;
        }
    }
    ImGui::TextDisabled("Texture slot is reserved for the future texture asset system.");

    if (uses_default_material) {
        ImGui::EndDisabled();
    }

    ImGui::End();
}

void EditorLayer::draw_transform_gizmo() {
    if (scene_ == nullptr || selected_object_index_ < 0) {
        return;
    }

    RenderObject* selected_object =
        scene_->render_object_at(static_cast<size_t>(selected_object_index_));
    if (selected_object == nullptr) {
        return;
    }

    ImGuizmo::SetOrthographic(false);
    ImGuizmo::SetDrawlist(ImGui::GetWindowDrawList());
    ImGuizmo::SetRect(
        scene_viewport_min_.x,
        scene_viewport_min_.y,
        scene_viewport_size_.x,
        scene_viewport_size_.y);

    glm::mat4 model_matrix = selected_object->transform.matrix();
    glm::mat4 delta_matrix = glm::mat4(1.0f);
    glm::mat4 gizmo_projection_matrix = scene_projection_matrix_;
    gizmo_projection_matrix[1][1] *= -1.0f;

    if (ImGuizmo::Manipulate(
        glm::value_ptr(scene_view_matrix_),
        glm::value_ptr(gizmo_projection_matrix),
        gizmo_operation_,
        gizmo_mode_,
        glm::value_ptr(model_matrix),
        glm::value_ptr(delta_matrix))) {
        float translation[3]{};
        float rotation_degrees[3]{};
        float scale[3]{};
        ImGuizmo::DecomposeMatrixToComponents(
            glm::value_ptr(model_matrix),
            translation,
            rotation_degrees,
            scale);

        if (gizmo_operation_ == ImGuizmo::TRANSLATE) {
            selected_object->transform.position = glm::vec3(
                translation[0],
                translation[1],
                translation[2]);
        } else if (gizmo_operation_ == ImGuizmo::ROTATE) {
            glm::quat delta_rotation = rotation_quat_from_matrix(delta_matrix);
            if (gizmo_mode_ == ImGuizmo::LOCAL) {
                selected_object->transform.set_rotation(
                    selected_object->transform.rotation * delta_rotation);
            } else {
                selected_object->transform.set_rotation(
                    delta_rotation * selected_object->transform.rotation);
            }
        } else if (gizmo_operation_ == ImGuizmo::SCALE) {
            selected_object->transform.scale = glm::vec3(
                scale[0],
                scale[1],
                scale[2]);
        }
    }
}

void EditorLayer::draw_selected_object_highlight() {
    if (scene_ == nullptr || selected_object_index_ < 0) {
        return;
    }

    const RenderObject* selected_object =
        scene_->render_object_at(static_cast<size_t>(selected_object_index_));
    if (selected_object == nullptr) {
        return;
    }

    const glm::mat4 model = selected_object->transform.matrix();
    const glm::mat4 view_projection = scene_projection_matrix_ * scene_view_matrix_;
    const std::array<glm::vec3, 8> corners{{
        {-0.5f, -0.5f, -0.5f},
        {0.5f, -0.5f, -0.5f},
        {-0.5f, 0.5f, -0.5f},
        {0.5f, 0.5f, -0.5f},
        {-0.5f, -0.5f, 0.5f},
        {0.5f, -0.5f, 0.5f},
        {-0.5f, 0.5f, 0.5f},
        {0.5f, 0.5f, 0.5f}
    }};

    float min_x = std::numeric_limits<float>::max();
    float min_y = std::numeric_limits<float>::max();
    float max_x = std::numeric_limits<float>::lowest();
    float max_y = std::numeric_limits<float>::lowest();
    bool has_visible_corner = false;

    for (const glm::vec3& corner : corners) {
        glm::vec4 clip = view_projection * model * glm::vec4(corner, 1.0f);
        if (clip.w <= 0.001f) {
            continue;
        }

        glm::vec3 ndc = glm::vec3(clip) / clip.w;
        if (ndc.z < 0.0f || ndc.z > 1.0f) {
            continue;
        }

        const float screen_x =
            scene_viewport_min_.x + (ndc.x * 0.5f + 0.5f) * scene_viewport_size_.x;
        const float screen_y =
            scene_viewport_min_.y + (ndc.y * 0.5f + 0.5f) * scene_viewport_size_.y;

        min_x = std::min(min_x, screen_x);
        min_y = std::min(min_y, screen_y);
        max_x = std::max(max_x, screen_x);
        max_y = std::max(max_y, screen_y);
        has_visible_corner = true;
    }

    if (!has_visible_corner) {
        return;
    }

    const float padding = 4.0f;
    min_x = std::max(min_x - padding, scene_viewport_min_.x);
    min_y = std::max(min_y - padding, scene_viewport_min_.y);
    max_x = std::min(max_x + padding, scene_viewport_min_.x + scene_viewport_size_.x);
    max_y = std::min(max_y + padding, scene_viewport_min_.y + scene_viewport_size_.y);

    ImDrawList* draw_list = ImGui::GetWindowDrawList();
    draw_list->AddRect(
        ImVec2(min_x, min_y),
        ImVec2(max_x, max_y),
        IM_COL32(255, 210, 70, 230),
        0.0f,
        0,
        2.0f);
    draw_list->AddRect(
        ImVec2(min_x - 1.0f, min_y - 1.0f),
        ImVec2(max_x + 1.0f, max_y + 1.0f),
        IM_COL32(20, 20, 20, 150),
        0.0f,
        0,
        1.0f);
}

void EditorLayer::draw_view_gizmo() {
    if (scene_viewport_size_.x <= 1.0f || scene_viewport_size_.y <= 1.0f) {
        return;
    }

    ImDrawList* draw_list = ImGui::GetWindowDrawList();
    const float radius = 42.0f;
    const float padding = 18.0f;
    const ImVec2 center{
        scene_viewport_min_.x + scene_viewport_size_.x - radius - padding,
        scene_viewport_min_.y + radius + padding
    };

    draw_list->AddCircleFilled(
        center,
        radius,
        IM_COL32(18, 22, 30, 160),
        32);
    draw_list->AddCircle(
        center,
        radius,
        IM_COL32(90, 100, 115, 180),
        32,
        1.0f);

    struct AxisDrawData {
        const char* label;
        glm::vec3 direction;
        ImU32 color;
        float depth;
    };

    std::array<AxisDrawData, 3> axes{{
        {"X", glm::vec3(1.0f, 0.0f, 0.0f), IM_COL32(230, 70, 70, 255), 0.0f},
        {"Y", glm::vec3(0.0f, 1.0f, 0.0f), IM_COL32(80, 210, 100, 255), 0.0f},
        {"Z", glm::vec3(0.0f, 0.0f, 1.0f), IM_COL32(90, 140, 255, 255), 0.0f}
    }};

    const glm::mat3 view_rotation = glm::mat3(scene_view_matrix_);
    for (AxisDrawData& axis : axes) {
        axis.direction = view_rotation * axis.direction;
        axis.depth = axis.direction.z;
    }

    std::sort(
        axes.begin(),
        axes.end(),
        [](const AxisDrawData& left, const AxisDrawData& right) {
            return left.depth < right.depth;
        });

    for (const AxisDrawData& axis : axes) {
        const ImVec2 end{
            center.x + axis.direction.x * 28.0f,
            center.y - axis.direction.y * 28.0f
        };

        const int alpha = axis.depth > 0.0f ? 255 : 130;
        const ImU32 axis_color = (axis.color & IM_COL32(255, 255, 255, 0)) |
            IM_COL32(0, 0, 0, alpha);

        draw_list->AddLine(center, end, axis_color, axis.depth > 0.0f ? 2.5f : 1.5f);
        draw_list->AddCircleFilled(end, 8.0f, axis_color, 16);

        const ImVec2 text_size = ImGui::CalcTextSize(axis.label);
        draw_list->AddText(
            ImVec2(end.x - text_size.x * 0.5f, end.y - text_size.y * 0.5f),
            IM_COL32(255, 255, 255, alpha),
            axis.label);
    }
}

void EditorLayer::draw_project() {
    const bool refreshed = project_panel_.draw();
    if (scene_) {
        for (const std::string& model_uuid :
             project_panel_.take_deleted_model_uuids()) {
            const size_t removed =
                scene_->remove_model_instances(model_uuid);
            if (removed > 0) {
                NEXUS_WARN(
                    "Removed {} active Model Instance(s) after deleting "
                    "Model Asset uuid='{}'",
                    removed,
                    model_uuid);
            }
        }
    }
    if (refreshed && scene_) {
        scene_->refresh_material_references();
        scene_->retry_missing_models();
    }
}

void EditorLayer::draw_console() {
    console_.draw();
}

bool EditorLayer::assign_material_to_object(
    size_t object_index,
    const std::filesystem::path& path) {
    if (scene_ == nullptr) {
        return false;
    }

    RenderObject* object = scene_->render_object_at(object_index);
    MaterialAsset material_asset{};
    std::string load_error;
    if (object == nullptr ||
        !project_panel_.load_material(path, material_asset, &load_error)) {
        NEXUS_ERROR("Failed to assign Material '{}': {}", path.string(), load_error);
        return false;
    }

    if (!scene_->assign_material_asset(object_index, material_asset)) {
        NEXUS_ERROR("AssetManager failed to resolve Material '{}' ({})",
            material_asset.name, material_asset.handle.uuid);
        return false;
    }

    NEXUS_INFO("Material '{}' assigned to scene object '{}'",
        material_asset.name,
        object->name);
    scene_->save_to_file(kDefaultScenePath);
    return true;
}

void EditorLayer::sync_selected_material_to_scene() {
    if (scene_ == nullptr) {
        return;
    }

    MaterialAsset* selected_material = project_panel_.selected_material_asset();
    if (selected_material == nullptr) {
        return;
    }

    for (RenderObject& object : scene_->render_objects()) {
        if (object.material_ref.handle.uuid != selected_material->handle.uuid) {
            continue;
        }

        object.material = selected_material->material;
        if (!object.material_ref.asset) {
            object.material_ref.asset = std::make_shared<MaterialAsset>(*selected_material);
        } else {
            *object.material_ref.asset = *selected_material;
        }
        object.material_ref.handle = object.material_ref.asset->handle;
    }
}

void EditorLayer::create_primitive_object(PrimitiveMeshType type) {
    if (scene_ == nullptr) {
        return;
    }

    selected_object_index_ = static_cast<int>(scene_->create_primitive_object(type));
    project_panel_.clear_selection();
}

void EditorLayer::duplicate_selected_object() {
    if (scene_ == nullptr || selected_object_index_ < 0) {
        return;
    }

    selected_object_index_ = static_cast<int>(
        scene_->duplicate_render_object(static_cast<size_t>(selected_object_index_)));
    project_panel_.clear_selection();
}

void EditorLayer::delete_selected_object() {
    if (scene_ == nullptr || selected_object_index_ < 0) {
        return;
    }

    if (!scene_->remove_render_object(static_cast<size_t>(selected_object_index_))) {
        return;
    }

    const size_t object_count = scene_->render_object_count();
    if (object_count == 0) {
        selected_object_index_ = -1;
    } else if (selected_object_index_ >= static_cast<int>(object_count)) {
        selected_object_index_ = static_cast<int>(object_count - 1);
    }
    project_panel_.clear_selection();
}

void EditorLayer::save_default_scene() {
    if (scene_ == nullptr) {
        return;
    }

    scene_->save_to_file(kDefaultScenePath);
}

void EditorLayer::load_default_scene() {
    if (scene_ == nullptr) {
        return;
    }

    if (scene_->load_from_file(kDefaultScenePath)) {
        selected_object_index_ = scene_->render_object_count() > 0 ? 0 : -1;
        project_panel_.clear_selection();
    }
}
