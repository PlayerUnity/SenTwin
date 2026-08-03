#define IMGUI_DEFINE_MATH_OPERATORS
#include "EditorLayer.h"
#include "EditorTheme.h"

#include "../core/Log.h"
#include "../scene/Scene.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <array>
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <limits>
#include <string_view>
#include <glm/gtc/type_ptr.hpp>
#include <ImGuizmo.h>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <commdlg.h>
#endif

namespace {

constexpr float kMainToolbarHeight = 24.0f;

std::filesystem::path path_from_utf8(std::string_view value) {
    std::u8string utf8;
    utf8.reserve(value.size());
    for (const unsigned char character : value) {
        utf8.push_back(static_cast<char8_t>(character));
    }
    return std::filesystem::path(utf8);
}

std::string sanitized_scene_name(std::string name) {
    constexpr std::string_view invalid = "<>:\"/\\|?*";
    for (char& character : name) {
        if (invalid.find(character) != std::string_view::npos ||
            static_cast<unsigned char>(character) < 32) {
            character = '_';
        }
    }
    while (!name.empty() && (name.back() == ' ' || name.back() == '.')) {
        name.pop_back();
    }
    return name;
}

std::optional<std::filesystem::path> choose_scene_file(bool save) {
#ifdef _WIN32
    std::array<wchar_t, 32768> buffer{};
    if (save) {
        const std::wstring initial = L"New Scene.nscene";
        std::copy(initial.begin(), initial.end(), buffer.begin());
    }
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.lpstrFile = buffer.data();
    dialog.nMaxFile = static_cast<DWORD>(buffer.size());
    dialog.lpstrFilter =
        L"Nexus Scene (*.nscene)\0*.nscene\0All Files (*.*)\0*.*\0";
    dialog.lpstrDefExt = L"nscene";
    dialog.nFilterIndex = 1;
    dialog.lpstrInitialDir = L"assets\\scenes";
    dialog.Flags = OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR |
        OFN_EXPLORER | (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    const BOOL accepted = save
        ? GetSaveFileNameW(&dialog)
        : GetOpenFileNameW(&dialog);
    if (accepted == TRUE) {
        return std::filesystem::path(buffer.data());
    }
#else
    (void)save;
    NEXUS_WARN("Native Scene file dialog is not implemented on this platform");
#endif
    return std::nullopt;
}

enum class EditorIcon {
    Play,
    Pause,
    Step,
    Hand,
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
    case EditorIcon::Hand:
        draw_list->AddCircle(
            center + ImVec2(0.0f, 3.0f), 5.0f,
            foreground, 12, 2.0f);
        for (int finger = -2; finger <= 2; ++finger) {
            const float x = static_cast<float>(finger) * 2.0f;
            const float top = finger == 0 ? -8.0f :
                (std::abs(finger) == 1 ? -7.0f : -5.0f);
            draw_list->AddLine(
                center + ImVec2(x, 2.0f),
                center + ImVec2(x, top),
                foreground, 2.0f);
        }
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

bool intersect_ray_aabb(
    const glm::vec3& origin,
    const glm::vec3& direction,
    const Aabb& bounds,
    float& distance) {
    if (!bounds.valid()) return false;
    float near_distance = 0.0f;
    float far_distance = std::numeric_limits<float>::max();
    for (int axis = 0; axis < 3; ++axis) {
        if (std::abs(direction[axis]) < 1.0e-7f) {
            if (origin[axis] < bounds.min[axis] ||
                origin[axis] > bounds.max[axis]) {
                return false;
            }
            continue;
        }
        const float inverse_direction = 1.0f / direction[axis];
        float first =
            (bounds.min[axis] - origin[axis]) * inverse_direction;
        float second =
            (bounds.max[axis] - origin[axis]) * inverse_direction;
        if (first > second) std::swap(first, second);
        near_distance = std::max(near_distance, first);
        far_distance = std::min(far_distance, second);
        if (near_distance > far_distance) return false;
    }
    distance = near_distance;
    return far_distance >= 0.0f;
}

} // namespace

void EditorLayer::set_scene(Scene* scene) {
    scene_ = scene;
    project_panel_.set_asset_manager(scene_ ? &scene_->asset_manager() : nullptr);
    selection_.clear();
    if (scene_ != nullptr) {
        for (const std::unique_ptr<GameObject>& object :
             scene_->game_objects()) {
            if (object &&
                object->component<MeshRendererComponent>() != nullptr) {
                selection_.select(object->id());
                break;
            }
        }
    }
}

GameObject* EditorLayer::selected_game_object() {
    if (scene_ == nullptr || !selection_.primary_id().valid())
        return nullptr;
    GameObject* object = scene_->game_object(selection_.primary_id());
    if (object == nullptr) selection_.clear();
    return object;
}

const GameObject* EditorLayer::selected_game_object() const {
    return scene_ == nullptr
        ? nullptr
        : scene_->game_object(selection_.primary_id());
}

MeshRendererComponent* EditorLayer::selected_mesh_renderer() {
    GameObject* object = selected_game_object();
    return object == nullptr
        ? nullptr
        : object->component<MeshRendererComponent>();
}

const MeshRendererComponent*
EditorLayer::selected_mesh_renderer() const {
    const GameObject* object = selected_game_object();
    return object == nullptr
        ? nullptr
        : object->component<MeshRendererComponent>();
}

ModelInstance* EditorLayer::selected_model_instance() {
    GameObject* object = selected_game_object();
    if (object == nullptr) return nullptr;
    ModelComponent* model = object->component<ModelComponent>();
    return model == nullptr ? nullptr : model->runtime_instance();
}

const ModelInstance* EditorLayer::selected_model_instance() const {
    const GameObject* object = selected_game_object();
    if (object == nullptr) return nullptr;
    const ModelComponent* model = object->component<ModelComponent>();
    return model == nullptr ? nullptr : model->runtime_instance();
}

void EditorLayer::select_game_object(const GameObjectId& id) {
    selection_.select(id);
    project_panel_.clear_selection();
}

void EditorLayer::validate_selection() {
    if (selection_.empty()) return;
    if (scene_ == nullptr) {
        selection_.clear();
        return;
    }
    const std::vector<GameObjectId> selected_ids =
        selection_.selected_ids();
    for (const GameObjectId& id : selected_ids) {
        if (scene_->game_object(id) == nullptr) selection_.remove(id);
    }
    const auto& node = selection_.model_node();
    if (node) {
        const GameObject* object = scene_->game_object(node->game_object_id);
        const ModelComponent* model =
            object ? object->component<ModelComponent>() : nullptr;
        if (model == nullptr || model->runtime_instance() == nullptr ||
            node->node_index >= model->runtime_instance()->nodes().size()) {
            selection_.clear_model_node();
        }
    }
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

void EditorLayer::set_asset_load_progress(
    bool active,
    float progress,
    std::string label) {
    asset_load_active_ = active;
    asset_load_progress_ = std::clamp(progress, 0.0f, 1.0f);
    asset_load_label_ = std::move(label);
}

void EditorLayer::draw() {
    draw_main_menu_bar();
    draw_new_scene_dialog();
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
            if (ImGui::MenuItem("New Scene", "Ctrl+N")) {
                request_new_scene();
            }
            if (ImGui::MenuItem("Open Scene", "Ctrl+O")) {
                open_scene_dialog();
            }
            if (ImGui::MenuItem("Save Scene", "Ctrl+S")) {
                save_current_scene();
            }
            if (ImGui::MenuItem("Save Scene As...", "Ctrl+Shift+S")) {
                save_scene_as();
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
            ImGui::Separator();
            ImGui::MenuItem(
                "Hi-Z Occlusion",
                nullptr,
                &hi_z_occlusion_enabled_);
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

    if (asset_load_active_) {
        const float width = 220.0f;
        ImGui::SameLine(
            std::max(
                ImGui::GetCursorPosX() + ImGui::GetStyle().ItemSpacing.x,
                ImGui::GetWindowSize().x - width - 8.0f));
        ImGui::SetNextItemWidth(width);
        ImGui::ProgressBar(
            asset_load_progress_,
            ImVec2(width, 0.0f),
            asset_load_label_.c_str());
    }

    ImGui::End();
}

void EditorLayer::draw_viewport() {
    scene_viewport_mouse_wheel_delta_ = 0.0f;
    scene_focus_requested_ = false;
    scene_camera_input_blocked_ = false;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    scene_view_visible_ = false;
    scene_viewport_size_ = ImVec2(0.0f, 0.0f);
    const bool scene_contents_visible = ImGui::Begin("Scene");
    ImGui::PopStyleVar();
    if (!scene_contents_visible) {
        ImGui::End();
        return;
    }
    scene_view_visible_ = true;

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
            if (ImGui::IsKeyPressed(ImGuiKey_Q, false)) {
                scene_hand_tool_active_ = true;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_W, false)) {
                scene_hand_tool_active_ = false;
                gizmo_operation_ = ImGuizmo::TRANSLATE;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_E, false)) {
                scene_hand_tool_active_ = false;
                gizmo_operation_ = ImGuizmo::ROTATE;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_R, false)) {
                scene_hand_tool_active_ = false;
                gizmo_operation_ = ImGuizmo::SCALE;
            }
        }
        if (scene_hand_tool_active_ ||
            ImGui::IsMouseDown(ImGuiMouseButton_Middle)) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        }
    }

    draw_selected_object_highlight();
    draw_transform_gizmo();
    draw_view_gizmo();
    scene_camera_input_blocked_ = ImGuizmo::IsUsingAny() || transform_toolbar_hovered;
    if (scene_viewport_hovered_ &&
        ImGui::IsMouseClicked(ImGuiMouseButton_Left, false) &&
        !scene_hand_tool_active_ &&
        !transform_toolbar_hovered &&
        !ImGuizmo::IsOver() &&
        !ImGuizmo::IsUsingAny()) {
        select_scene_object_at(mouse_position);
    }

    ImGui::End();
}

void EditorLayer::draw_scene_transform_toolbar() {
    ImGui::SetCursorScreenPos(scene_viewport_min_ + ImVec2(10.0f, 10.0f));
    ImGui::PushStyleVar(
        ImGuiStyleVar_ItemSpacing,
        ImVec2(EditorTheme::scene_tool_gap, 0.0f));
    ImGui::PushStyleVar(
        ImGuiStyleVar_FrameRounding,
        EditorTheme::scene_overlay_rounding);
    ImGui::BeginGroup();

    if (draw_icon_button(
            "##SceneHand",
            EditorIcon::Hand,
            scene_hand_tool_active_,
            "Hand / Pan View (Q)",
            ImVec2(EditorTheme::scene_tool_size, EditorTheme::scene_tool_size))) {
        scene_hand_tool_active_ = true;
    }
    ImGui::SameLine();
    if (draw_icon_button(
            "##SceneMove",
            EditorIcon::Move,
            gizmo_operation_ == ImGuizmo::TRANSLATE,
            "Move (W)",
            ImVec2(EditorTheme::scene_tool_size, EditorTheme::scene_tool_size))) {
        scene_hand_tool_active_ = false;
        gizmo_operation_ = ImGuizmo::TRANSLATE;
    }
    ImGui::SameLine();
    if (draw_icon_button(
            "##SceneRotate",
            EditorIcon::Rotate,
            gizmo_operation_ == ImGuizmo::ROTATE,
            "Rotate (E)",
            ImVec2(EditorTheme::scene_tool_size, EditorTheme::scene_tool_size))) {
        scene_hand_tool_active_ = false;
        gizmo_operation_ = ImGuizmo::ROTATE;
    }
    ImGui::SameLine();
    if (draw_icon_button(
            "##SceneScale",
            EditorIcon::Scale,
            gizmo_operation_ == ImGuizmo::SCALE,
            "Scale (R)",
            ImVec2(EditorTheme::scene_tool_size, EditorTheme::scene_tool_size))) {
        scene_hand_tool_active_ = false;
        gizmo_operation_ = ImGuizmo::SCALE;
    }
    ImGui::SameLine();
    ImGui::Dummy(ImVec2(4.0f, 1.0f));
    ImGui::SameLine();

    if (ImGui::Selectable(
            "Local",
            gizmo_mode_ == ImGuizmo::LOCAL,
            0,
            ImVec2(44.0f, EditorTheme::scene_tool_size))) {
        gizmo_mode_ = ImGuizmo::LOCAL;
    }
    ImGui::SameLine(0.0f, 1.0f);
    if (ImGui::Selectable(
            "World",
            gizmo_mode_ == ImGuizmo::WORLD,
            0,
            ImVec2(46.0f, EditorTheme::scene_tool_size))) {
        gizmo_mode_ = ImGuizmo::WORLD;
    }
    ImGui::SameLine();

    if (draw_icon_button(
            "##SceneGrid",
            EditorIcon::Grid,
            editor_grid_visible_,
            "Toggle Grid (right-click for Grid Size)",
            ImVec2(EditorTheme::scene_tool_size, EditorTheme::scene_tool_size))) {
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
    ImGui::PopStyleVar(2);
}

std::optional<glm::vec3> EditorLayer::scene_focus_position() const {
    const GameObject* selected = selected_game_object();
    if (scene_ == nullptr || selected == nullptr) return std::nullopt;
    if (selected->component<CameraComponent>() != nullptr) {
        return scene_->game_camera().transform.position;
    }
    if (selected->component<DirectionalLightComponent>() != nullptr) {
        return scene_->directional_light().transform.position;
    }
    if (selected_mesh_renderer() != nullptr) {
        if (const TransformComponent* transform =
                selected->component<TransformComponent>())
            return glm::vec3(transform->world_transform()[3]);
    }
    if (const ModelInstance* model = selected_model_instance())
        return model->transform().position;
    return std::nullopt;
}

std::optional<std::filesystem::path>
EditorLayer::take_pending_model_drop() {
    std::optional<std::filesystem::path> result =
        std::move(pending_model_drop_);
    pending_model_drop_.reset();
    return result;
}

void EditorLayer::draw_game_view() {
    game_view_visible_ = false;
    game_viewport_size_ = ImVec2(0.0f, 0.0f);
    const bool game_contents_visible = ImGui::Begin("Game");
    if (!game_contents_visible) {
        ImGui::End();
        return;
    }
    game_view_visible_ = true;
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

void EditorLayer::draw_model_instance_node(
    ModelInstance& instance,
    uint32_t node_index) {
    if (node_index >= instance.nodes().size()) return;
    const ModelInstanceNode& node = instance.nodes()[node_index];
    ImGuiTreeNodeFlags flags =
        ImGuiTreeNodeFlags_OpenOnArrow |
        ImGuiTreeNodeFlags_SpanAvailWidth;
    const GameObject* model_object =
        scene_ ? scene_->game_object_for_model(&instance) : nullptr;
    const auto& node_selection = selection_.model_node();
    if (model_object != nullptr && node_selection &&
        node_selection->game_object_id == model_object->id() &&
        node_selection->node_index == node_index) {
        flags |= ImGuiTreeNodeFlags_Selected;
    }
    if (node.children.empty()) {
        flags |= ImGuiTreeNodeFlags_Leaf |
            ImGuiTreeNodeFlags_NoTreePushOnOpen;
    }
    ImGui::PushID(static_cast<int>(node_index));
    const bool open = ImGui::TreeNodeEx(
        node.name.empty() ? "Unnamed Model Node" : node.name.c_str(),
        flags);
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
        if (model_object != nullptr)
            selection_.select_model_node(model_object->id(), node_index);
        project_panel_.clear_selection();
    }
    if (ImGui::IsItemHovered() && !node.meshes.empty()) {
        ImGui::SetTooltip(
            "%zu Mesh binding(s)\n%s",
            node.meshes.size(),
            node.source_node_path.c_str());
    }
    if (open && !node.children.empty()) {
        for (uint32_t child_index : node.children) {
            draw_model_instance_node(instance, child_index);
        }
        ImGui::TreePop();
    }
    ImGui::PopID();
}

void EditorLayer::begin_rename_game_object(const GameObject& object) {
    renaming_game_object_id_ = object.id();
    hierarchy_rename_buffer_.fill('\0');
    std::snprintf(
        hierarchy_rename_buffer_.data(),
        hierarchy_rename_buffer_.size(),
        "%s",
        object.name().c_str());
}

void EditorLayer::draw_game_object_node(GameObject& object) {
    ImGui::PushID(object.id().value().c_str());

    bool active = object.active();
    if (ImGui::Checkbox("##Active", &active)) object.set_active(active);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip(active ? "Active" : "Inactive");
    ImGui::SameLine();

    ModelComponent* model = object.component<ModelComponent>();
    ModelInstance* model_instance =
        model ? model->runtime_instance() : nullptr;
    const bool has_children =
        !object.children().empty() || model_instance != nullptr;
    ImGuiTreeNodeFlags flags =
        ImGuiTreeNodeFlags_OpenOnArrow |
        ImGuiTreeNodeFlags_SpanAvailWidth;
    if (!has_children)
        flags |= ImGuiTreeNodeFlags_Leaf |
            ImGuiTreeNodeFlags_NoTreePushOnOpen;
    if (selection_.contains(object.id()) && !selection_.model_node())
        flags |= ImGuiTreeNodeFlags_Selected;

    bool open = false;
    if (renaming_game_object_id_ == object.id()) {
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::SetKeyboardFocusHere();
        const bool submitted = ImGui::InputText(
            "##Rename",
            hierarchy_rename_buffer_.data(),
            hierarchy_rename_buffer_.size(),
            ImGuiInputTextFlags_EnterReturnsTrue |
                ImGuiInputTextFlags_AutoSelectAll);
        if (submitted || ImGui::IsItemDeactivated()) {
            const std::string name = hierarchy_rename_buffer_.data();
            if (!name.empty()) object.set_name(name);
            renaming_game_object_id_ = {};
        }
    } else {
        open = ImGui::TreeNodeEx(
            object.name().empty() ? "GameObject" : object.name().c_str(),
            flags);
        if (model_instance != nullptr &&
            !model_instance->render_ready()) {
            const char* state = "Loading";
            if (model_instance->initial_load_state() ==
                    ModelInitialLoadState::Failed)
                state = "Failed";
            else if (model_instance->initial_load_state() ==
                         ModelInitialLoadState::Cancelled)
                state = "Cancelled";
            ImGui::SameLine();
            ImGui::TextDisabled(
                "[%s %.0f%%]",
                state,
                model_instance->initial_load_progress() * 100.0f);
        }
        if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
            select_game_object(object.id());
        if (ImGui::IsItemHovered() &&
            ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            begin_rename_game_object(object);
        }

        if (ImGui::BeginDragDropSource(
                ImGuiDragDropFlags_SourceAllowNullID)) {
            const std::string& id = object.id().value();
            ImGui::SetDragDropPayload(
                "NEXUS_GAME_OBJECT",
                id.c_str(),
                id.size() + 1);
            ImGui::TextUnformatted(object.name().c_str());
            ImGui::EndDragDropSource();
        }
        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* payload =
                    ImGui::AcceptDragDropPayload(
                        "NEXUS_GAME_OBJECT")) {
                const char* id =
                    static_cast<const char*>(payload->Data);
                hierarchy_reparent_child_request_ =
                    GameObjectId::from_string(id ? id : "");
                hierarchy_reparent_parent_request_ = object.id();
            }
            if (const ImGuiPayload* payload =
                    ImGui::AcceptDragDropPayload(
                        EditorProjectPanel::kMaterialDragPayload)) {
                if (object.component<MeshRendererComponent>() !=
                    nullptr) {
                    const char* path =
                        static_cast<const char*>(payload->Data);
                    if (path != nullptr)
                        assign_material_to_object(
                            object.id(), std::filesystem::path(path));
                }
            }
            ImGui::EndDragDropTarget();
        }

        if (ImGui::BeginPopupContextItem("GameObjectContext")) {
            select_game_object(object.id());
            if (ImGui::MenuItem("Rename"))
                begin_rename_game_object(object);
            const bool protected_runtime_object =
                object.component<CameraComponent>() != nullptr ||
                object.component<DirectionalLightComponent>() != nullptr;
            if (ImGui::MenuItem(
                    "Duplicate", nullptr, false,
                    !protected_runtime_object))
                hierarchy_duplicate_request_ = object.id();
            if (ImGui::MenuItem(
                    "Delete", nullptr, false,
                    !protected_runtime_object))
                hierarchy_delete_request_ = object.id();
            ImGui::EndPopup();
        }
    }

    if (open && has_children) {
        if (model_instance != nullptr &&
            model_instance->root_node() <
                model_instance->nodes().size()) {
            draw_model_instance_node(
                *model_instance, model_instance->root_node());
        }
        const std::vector<GameObjectId> children = object.children();
        for (const GameObjectId& child_id : children) {
            if (GameObject* child = scene_->game_object(child_id))
                draw_game_object_node(*child);
        }
        ImGui::TreePop();
    }
    ImGui::PopID();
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

    validate_selection();
    hierarchy_duplicate_request_ = {};
    hierarchy_delete_request_ = {};
    hierarchy_reparent_child_request_ = {};
    hierarchy_reparent_parent_request_ = {};

    size_t root_count = 0;
    for (const std::unique_ptr<GameObject>& object :
         scene_->game_objects()) {
        if (object && !object->parent_id().valid()) {
            ++root_count;
            draw_game_object_node(*object);
        }
    }
    if (root_count == 0) ImGui::TextDisabled("Scene is empty");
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

        const GameObject* selected = selected_game_object();
        const bool has_selection = selected != nullptr &&
            selected->component<CameraComponent>() == nullptr &&
            selected->component<DirectionalLightComponent>() == nullptr;

        if (ImGui::MenuItem("Duplicate", nullptr, false, has_selection)) {
            duplicate_selected_object();
        }

        if (ImGui::MenuItem("Delete", nullptr, false, has_selection)) {
            delete_selected_object();
        }

        ImGui::EndPopup();
    }

    const ImVec2 drop_size(
        ImGui::GetContentRegionAvail().x,
        std::max(24.0f, ImGui::GetContentRegionAvail().y));
    ImGui::InvisibleButton("##HierarchyRootDrop", drop_size);
    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* payload =
                ImGui::AcceptDragDropPayload("NEXUS_GAME_OBJECT")) {
            const char* id = static_cast<const char*>(payload->Data);
            hierarchy_reparent_child_request_ =
                GameObjectId::from_string(id ? id : "");
            hierarchy_reparent_parent_request_ = {};
        }
        ImGui::EndDragDropTarget();
    }

    if (hierarchy_reparent_child_request_.valid()) {
        scene_->set_game_object_parent(
            hierarchy_reparent_child_request_,
            hierarchy_reparent_parent_request_,
            true);
    }
    if (hierarchy_duplicate_request_.valid()) {
        if (GameObject* duplicate = scene_->duplicate_game_object(
                hierarchy_duplicate_request_))
            select_game_object(duplicate->id());
    }
    if (hierarchy_delete_request_.valid()) {
        const GameObjectId deleted = hierarchy_delete_request_;
        if (scene_->remove_game_object(deleted))
            selection_.remove(deleted);
    }

    ImGui::End();
}

void EditorLayer::draw_game_object_header(GameObject& object) {
    bool active = object.active();
    if (ImGui::Checkbox("Active", &active)) {
        object.set_active(active);
        scene_->update(0.0f);
    }
    ImGui::SameLine();
    std::array<char, 128> name_buffer{};
    std::snprintf(
        name_buffer.data(), name_buffer.size(),
        "%s", object.name().c_str());
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::InputText(
            "##GameObjectName",
            name_buffer.data(),
            name_buffer.size())) {
        object.set_name(name_buffer.data());
        scene_->update(0.0f);
    }
    ImGui::TextDisabled("GameObject ID: %s", object.id().value().c_str());
}

void EditorLayer::draw_transform_component(
    GameObject& object,
    TransformComponent& component) {
    (void)object;
    if (!ImGui::CollapsingHeader(
            "Transform", ImGuiTreeNodeFlags_DefaultOpen))
        return;
    Transform& transform = component.local_transform();
    float position[3] = {
        transform.position.x, transform.position.y, transform.position.z};
    const glm::vec3 rotation_degrees = transform.euler_degrees();
    float rotation[3] = {
        rotation_degrees.x, rotation_degrees.y, rotation_degrees.z};
    float scale[3] = {
        transform.scale.x, transform.scale.y, transform.scale.z};
    bool changed = false;
    if (ImGui::DragFloat3("Position", position, 0.01f)) {
        transform.position =
            glm::vec3(position[0], position[1], position[2]);
        changed = true;
    }
    if (ImGui::DragFloat3("Rotation", rotation, 0.1f)) {
        transform.set_euler_degrees(
            glm::vec3(rotation[0], rotation[1], rotation[2]));
        changed = true;
    }
    if (ImGui::DragFloat3("Scale", scale, 0.01f)) {
        transform.scale = glm::vec3(scale[0], scale[1], scale[2]);
        changed = true;
    }
    if (changed) scene_->update(0.0f);
}

void EditorLayer::draw_model_component(
    GameObject& object,
    ModelComponent& component) {
    if (!ImGui::CollapsingHeader(
            "Model", ImGuiTreeNodeFlags_DefaultOpen))
        return;
    ModelInstance* model = component.runtime_instance();
    ImGui::TextDisabled(
        "ModelRef: %s",
        component.model_ref().uuid.empty()
            ? "None" : component.model_ref().uuid.c_str());
    if (model == nullptr) {
        ImGui::TextDisabled("Runtime Model Instance is unavailable");
        return;
    }
    ImGui::Text("Nodes: %zu", model->nodes().size());
    if (!model->render_ready()) {
        const char* state = "Loading";
        if (model->initial_load_state() ==
                ModelInitialLoadState::Failed)
            state = "Failed";
        else if (model->initial_load_state() ==
                     ModelInitialLoadState::Cancelled)
            state = "Cancelled";
        ImGui::Text("Initial State: %s", state);
        ImGui::ProgressBar(
            model->initial_load_progress(),
            ImVec2(-1.0f, 0.0f));
        ImGui::TextDisabled(
            "Initial Coverage: %s",
            model->initial_coverage_mode() ==
                    InitialCoverageMode::CompleteLod0
                ? "Complete LOD0"
                : "Visible low LOD outline");
    } else {
        ImGui::TextDisabled("Initial State: Render Ready");
    }
    const auto& node_selection = selection_.model_node();
    if (!node_selection ||
        node_selection->game_object_id != object.id() ||
        node_selection->node_index >= model->nodes().size())
        return;
    const uint32_t node_index = node_selection->node_index;
    const ModelInstanceNode& node = model->nodes()[node_index];
    ImGui::Separator();
    ImGui::Text(
        "Selected Node: %s",
        node.name.empty() ? "Unnamed Model Node" : node.name.c_str());
    ImGui::Text("Node Index: %u", node_index);
    if (node.parent_index == nexus::assets::kInvalidModelNodeIndex)
        ImGui::TextDisabled("Parent: None");
    else
        ImGui::TextDisabled("Parent Index: %u", node.parent_index);
    ImGui::Text("Mesh Bindings: %zu", node.meshes.size());
    if (!node.source_node_path.empty())
        ImGui::TextWrapped("Source Path: %s", node.source_node_path.c_str());
}

void EditorLayer::draw_mesh_renderer_component(
    GameObject& object,
    MeshRendererComponent& component) {
    (void)component;
    if (!ImGui::CollapsingHeader(
            "Mesh Renderer", ImGuiTreeNodeFlags_DefaultOpen))
        return;
    ImGui::TextDisabled(
        "MeshRef: %s",
        component.mesh().handle.uuid.empty()
            ? "None" : component.mesh().handle.uuid.c_str());
    const char* material_name = component.material_ref().asset
        ? component.material_ref().asset->name.c_str()
        : "None";
    ImGui::Text("Material: %s", material_name);
    ImGui::SameLine();
    if (ImGui::Button("Select Material..."))
        ImGui::OpenPopup("MaterialAssetPicker");
    if (ImGui::BeginPopup("MaterialAssetPicker")) {
        const std::vector<std::filesystem::path> material_paths =
            project_panel_.material_asset_paths();
        if (material_paths.empty())
            ImGui::TextDisabled("No Material assets found");
        for (const std::filesystem::path& material_path : material_paths) {
            const std::string label = material_path.stem().string();
            ImGui::PushID(material_path.string().c_str());
            if (ImGui::Selectable(label.c_str())) {
                assign_material_to_object(
                    object.id(), material_path);
                ImGui::CloseCurrentPopup();
            }
            ImGui::PopID();
        }
        ImGui::EndPopup();
    }

    const bool uses_default_material =
        component.material_ref().asset &&
        component.material_ref().asset->handle.uuid ==
            "material:default";
    if (uses_default_material) {
        if (component.material_ref().handle.uuid !=
            component.material_ref().asset->handle.uuid)
            ImGui::TextDisabled(
                "Referenced Material is missing. Using read-only "
                "Default Material.");
        else
            ImGui::TextDisabled(
                "Default Material is read-only. Assign a Material "
                "asset to edit it.");
        ImGui::BeginDisabled();
    }
    float base_color[3] = {
        component.material().base_color.r,
        component.material().base_color.g,
        component.material().base_color.b};
    if (ImGui::ColorEdit3("Base Color", base_color)) {
        component.material().base_color =
            glm::vec3(base_color[0], base_color[1], base_color[2]);
        if (component.material_ref().asset)
            component.material_ref().asset->material.base_color =
                component.material().base_color;
    }
    if (ImGui::SliderFloat(
            "Roughness",
            &component.material().roughness, 0.0f, 1.0f)) {
        if (component.material_ref().asset)
            component.material_ref().asset->material.roughness =
                component.material().roughness;
    }
    if (ImGui::SliderFloat(
            "Metallic",
            &component.material().metallic, 0.0f, 1.0f)) {
        if (component.material_ref().asset)
            component.material_ref().asset->material.metallic =
                component.material().metallic;
    }
    std::array<char, 256> texture_slot_buffer{};
    std::snprintf(
        texture_slot_buffer.data(), texture_slot_buffer.size(),
        "%s", component.material().texture_slot.c_str());
    if (ImGui::InputText(
            "Texture Slot",
            texture_slot_buffer.data(),
            texture_slot_buffer.size())) {
        component.material().texture_slot =
            texture_slot_buffer.data();
        if (component.material_ref().asset)
            component.material_ref().asset->material.texture_slot =
                component.material().texture_slot;
    }
    ImGui::TextDisabled(
        "Texture slot is reserved for the future texture asset system.");
    if (uses_default_material) ImGui::EndDisabled();
}

void EditorLayer::draw_camera_component(
    GameObject& object,
    CameraComponent& component) {
    (void)object;
    if (!ImGui::CollapsingHeader(
            "Camera", ImGuiTreeNodeFlags_DefaultOpen))
        return;
    float field_of_view = component.field_of_view_degrees();
    float near_plane = component.near_plane();
    float far_plane = component.far_plane();
    bool changed = false;
    changed |= ImGui::DragFloat(
        "FOV", &field_of_view, 0.1f, 1.0f, 179.0f);
    changed |= ImGui::DragFloat(
        "Near", &near_plane, 0.01f, 0.001f, 10.0f);
    changed |= ImGui::DragFloat(
        "Far", &far_plane, 10.0f, 10.0f, 1000000.0f);
    if (changed) {
        component.set_field_of_view_degrees(field_of_view);
        component.set_near_plane(near_plane);
        component.set_far_plane(far_plane);
        scene_->update(0.0f);
    }
}

void EditorLayer::draw_directional_light_component(
    GameObject& object,
    DirectionalLightComponent& component) {
    (void)object;
    if (!ImGui::CollapsingHeader(
            "Directional Light", ImGuiTreeNodeFlags_DefaultOpen))
        return;
    glm::vec3 color_value = component.color();
    float color[3] = {
        color_value.r, color_value.g, color_value.b};
    float intensity = component.intensity();
    bool changed = false;
    if (ImGui::ColorEdit3("Color", color)) {
        component.set_color(glm::vec3(color[0], color[1], color[2]));
        changed = true;
    }
    if (ImGui::DragFloat(
            "Intensity", &intensity, 0.05f, 0.0f, 100.0f)) {
        component.set_intensity(intensity);
        changed = true;
    }
    if (changed) scene_->update(0.0f);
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

    validate_selection();
    GameObject* component_object = selected_game_object();
    if (component_object == nullptr) {
        ImGui::TextUnformatted("No GameObject selected");
        ImGui::End();
        return;
    }

    draw_game_object_header(*component_object);
    ImGui::Separator();
    if (TransformComponent* transform =
            component_object->component<TransformComponent>())
        draw_transform_component(*component_object, *transform);
    if (ModelComponent* model =
            component_object->component<ModelComponent>())
        draw_model_component(*component_object, *model);
    if (MeshRendererComponent* renderer =
            component_object->component<MeshRendererComponent>())
        draw_mesh_renderer_component(*component_object, *renderer);
    if (CameraComponent* camera =
            component_object->component<CameraComponent>())
        draw_camera_component(*component_object, *camera);
    if (DirectionalLightComponent* light =
            component_object->component<DirectionalLightComponent>())
        draw_directional_light_component(*component_object, *light);
    ImGui::End();
    return;

}

void EditorLayer::draw_transform_gizmo() {
    if (scene_hand_tool_active_ || scene_ == nullptr) {
        return;
    }

    Transform* selected_transform = nullptr;
    ModelInstance* selected_model = selected_model_instance();
    GameObject* selected = selected_game_object();
    TransformComponent* selected_mesh_transform = selected != nullptr &&
        selected->component<MeshRendererComponent>() != nullptr
        ? selected->component<TransformComponent>() : nullptr;
    Transform selected_mesh_world;
    const bool selected_camera = selected != nullptr &&
        selected->component<CameraComponent>() != nullptr;
    const bool selected_light = selected != nullptr &&
        selected->component<DirectionalLightComponent>() != nullptr;
    if (selected_model != nullptr) {
        selected_transform = &selected_model->transform();
    } else if (selected_camera) {
        selected_transform = &scene_->game_camera().transform;
    } else if (selected_light) {
        selected_transform = &scene_->directional_light().transform;
    } else if (selected_mesh_transform != nullptr) {
        selected_mesh_world.set_from_matrix(
            selected_mesh_transform->world_transform());
        selected_transform = &selected_mesh_world;
    }
    if (selected_transform == nullptr) {
        return;
    }

    ImGuizmo::SetOrthographic(false);
    ImGuizmo::SetDrawlist(ImGui::GetWindowDrawList());
    ImGuizmo::SetRect(
        scene_viewport_min_.x,
        scene_viewport_min_.y,
        scene_viewport_size_.x,
        scene_viewport_size_.y);

    glm::mat4 model_matrix = selected_transform->matrix();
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
            selected_transform->position = glm::vec3(
                translation[0],
                translation[1],
                translation[2]);
        } else if (gizmo_operation_ == ImGuizmo::ROTATE) {
            glm::quat delta_rotation = rotation_quat_from_matrix(delta_matrix);
            if (gizmo_mode_ == ImGuizmo::LOCAL) {
                selected_transform->set_rotation(
                    selected_transform->rotation * delta_rotation);
            } else {
                selected_transform->set_rotation(
                    delta_rotation * selected_transform->rotation);
            }
        } else if (gizmo_operation_ == ImGuizmo::SCALE) {
            selected_transform->scale = glm::vec3(
                scale[0],
                scale[1],
                scale[2]);
        }

        if (selected_model != nullptr) {
            selected_model->update_world_transforms();
            scene_->sync_game_object_from_model_instance(*selected_model);
        } else if (selected_camera) {
            scene_->sync_game_object_from_camera();
        } else if (selected_light) {
            scene_->sync_game_object_from_directional_light();
        } else if (selected_mesh_transform != nullptr) {
            glm::mat4 parent_world(1.0f);
            if (const GameObject* parent =
                    scene_->game_object(selected->parent_id())) {
                if (const TransformComponent* transform =
                        parent->component<TransformComponent>())
                    parent_world = transform->world_transform();
            }
            Transform local =
                selected_mesh_transform->local_transform();
            if (local.set_from_matrix(
                    glm::inverse(parent_world) *
                    selected_transform->matrix()))
                selected_mesh_transform->local_transform() = local;
            scene_->update(0.0f);
        }
    }
}

void EditorLayer::select_scene_object_at(const ImVec2& mouse_position) {
    if (scene_ == nullptr ||
        scene_viewport_size_.x <= 1.0f ||
        scene_viewport_size_.y <= 1.0f) {
        return;
    }

    const float viewport_x =
        (mouse_position.x - scene_viewport_min_.x) / scene_viewport_size_.x;
    const float viewport_y =
        (mouse_position.y - scene_viewport_min_.y) / scene_viewport_size_.y;
    if (viewport_x < 0.0f || viewport_x > 1.0f ||
        viewport_y < 0.0f || viewport_y > 1.0f) {
        return;
    }

    const glm::mat4 inverse_view_projection =
        glm::inverse(scene_projection_matrix_ * scene_view_matrix_);
    glm::vec4 near_point = inverse_view_projection * glm::vec4(
        viewport_x * 2.0f - 1.0f,
        viewport_y * 2.0f - 1.0f,
        0.0f,
        1.0f);
    glm::vec4 far_point = inverse_view_projection * glm::vec4(
        viewport_x * 2.0f - 1.0f,
        viewport_y * 2.0f - 1.0f,
        1.0f,
        1.0f);
    if (std::abs(near_point.w) < 1.0e-7f ||
        std::abs(far_point.w) < 1.0e-7f) {
        return;
    }
    near_point /= near_point.w;
    far_point /= far_point.w;
    const glm::vec3 ray_origin = glm::vec3(near_point);
    const glm::vec3 ray_direction =
        glm::normalize(glm::vec3(far_point - near_point));

    GameObjectId closest_game_object_id;
    float closest_distance = std::numeric_limits<float>::max();
    const Aabb primitive_bounds(
        glm::vec3(-0.5f), glm::vec3(0.5f));
    const SceneRenderData render_data = scene_->extract_render_data();
    for (const SceneMeshRenderData& object : render_data.mesh_renderers) {
        if (!object.active) continue;
        float hit_distance = 0.0f;
        if (intersect_ray_aabb(
                ray_origin,
                ray_direction,
                primitive_bounds.transformed(object.world_transform),
                hit_distance) &&
            hit_distance < closest_distance) {
            closest_distance = hit_distance;
            closest_game_object_id = object.game_object_id;
        }
    }
    for (const SceneModelRenderData& model : render_data.models) {
        const ModelInstance* instance = model.runtime_instance;
        if (!model.active || instance == nullptr) continue;
        for (const ModelInstanceNode& node : instance->nodes()) {
            for (const ModelInstanceMeshBinding& binding : node.meshes) {
                if (!binding.gpu_mesh) continue;
                const auto test_bounds = [&](const Aabb& local_bounds) {
                    float hit_distance = 0.0f;
                    const Aabb world_bounds =
                        local_bounds.transformed(node.world_transform);
                    if (intersect_ray_aabb(
                            ray_origin,
                            ray_direction,
                            world_bounds,
                            hit_distance) &&
                        hit_distance < closest_distance) {
                        closest_distance = hit_distance;
                        if (const GameObject* object =
                                scene_->game_object_for_model(instance)) {
                            closest_game_object_id = object->id();
                        }
                    }
                };
                if (!binding.gpu_mesh->chunks().empty()) {
                    for (const auto& chunk : binding.gpu_mesh->chunks()) {
                        test_bounds(chunk.bounds);
                    }
                } else {
                    for (const auto& submesh : binding.gpu_mesh->submeshes()) {
                        test_bounds(submesh.bounds);
                    }
                }
            }
        }
    }

    if (closest_game_object_id.valid())
        select_game_object(closest_game_object_id);
}

void EditorLayer::draw_selected_object_highlight() {
    const GameObject* selected_object = selected_game_object();
    if (selected_object == nullptr ||
        selected_object->component<MeshRendererComponent>() == nullptr) {
        return;
    }
    const TransformComponent* transform =
        selected_object->component<TransformComponent>();
    if (transform == nullptr) return;
    const glm::mat4 model = transform->world_transform();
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
    if (project_panel_.take_scene_create_request()) {
        request_new_scene();
    }
    if (const auto scene_path =
            project_panel_.take_scene_open_request()) {
        open_scene(*scene_path);
    }
    if (scene_) {
        for (const std::string& model_uuid :
             project_panel_.take_deleted_model_uuids()) {
            ModelInstance* selected_model = selected_model_instance();
            const GameObjectId selected_id = selection_.primary_id();
            if (selected_model != nullptr &&
                selected_model->model_ref().uuid == model_uuid)
                selection_.remove(selected_id);
            const auto detach_begin =
                std::chrono::steady_clock::now();
            const size_t removed =
                scene_->remove_model_instances(model_uuid, false);
            const double detach_milliseconds =
                std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() -
                    detach_begin).count();
            project_panel_.report_model_runtime_detached(
                model_uuid,
                detach_milliseconds,
                scene_->take_last_model_cleanup_queued(),
                scene_->take_last_model_cleanup_queued_bytes());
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
    const GameObjectId& object_id,
    const std::filesystem::path& path) {
    if (scene_ == nullptr) {
        return false;
    }

    GameObject* object = scene_->game_object(object_id);
    MaterialAsset material_asset{};
    std::string load_error;
    if (object == nullptr ||
        !project_panel_.load_material(path, material_asset, &load_error)) {
        NEXUS_ERROR("Failed to assign Material '{}': {}", path.string(), load_error);
        return false;
    }

    if (!scene_->assign_material_asset(object_id, material_asset)) {
        NEXUS_ERROR("AssetManager failed to resolve Material '{}' ({})",
            material_asset.name, material_asset.handle.uuid);
        return false;
    }

    NEXUS_INFO("Material '{}' assigned to scene object '{}'",
        material_asset.name,
        object->name());
    save_current_scene();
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

    for (const std::unique_ptr<GameObject>& object :
         scene_->game_objects()) {
        if (!object) continue;
        MeshRendererComponent* renderer =
            object->component<MeshRendererComponent>();
        if (renderer == nullptr ||
            renderer->material_ref().handle.uuid !=
                selected_material->handle.uuid) {
            continue;
        }

        renderer->material() = selected_material->material;
        if (!renderer->material_ref().asset) {
            renderer->material_ref().asset =
                std::make_shared<MaterialAsset>(*selected_material);
        } else {
            *renderer->material_ref().asset = *selected_material;
        }
        renderer->material_ref().handle =
            renderer->material_ref().asset->handle;
    }
}

void EditorLayer::create_primitive_object(PrimitiveMeshType type) {
    if (scene_ == nullptr) {
        return;
    }

    GameObject& object = scene_->create_primitive_object(type);
    select_game_object(object.id());
}

void EditorLayer::duplicate_selected_object() {
    if (scene_ == nullptr) return;
    GameObject* duplicate =
        scene_->duplicate_game_object(selection_.primary_id());
    if (duplicate != nullptr) select_game_object(duplicate->id());
}

void EditorLayer::delete_selected_object() {
    if (scene_ == nullptr || selection_.empty()) return;
    const GameObjectId deleted_id = selection_.primary_id();
    if (!scene_->remove_game_object(deleted_id)) return;
    selection_.remove(deleted_id);
    project_panel_.clear_selection();
}

void EditorLayer::draw_new_scene_dialog() {
    if (new_scene_popup_requested_) {
        ImGui::OpenPopup("Create New Scene");
        new_scene_popup_requested_ = false;
    }
    if (!ImGui::BeginPopupModal(
            "Create New Scene", nullptr,
            ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }

    ImGui::InputText(
        "Name",
        new_scene_name_buffer_.data(),
        new_scene_name_buffer_.size());
    if (ImGui::Button("Create")) {
        create_named_scene();
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void EditorLayer::request_new_scene() {
    std::snprintf(
        new_scene_name_buffer_.data(),
        new_scene_name_buffer_.size(),
        "%s",
        "New Scene");
    new_scene_popup_requested_ = true;
}

void EditorLayer::create_named_scene() {
    if (scene_ == nullptr) return;
    std::string name =
        sanitized_scene_name(new_scene_name_buffer_.data());
    if (name.empty()) name = "New Scene";

    std::error_code error;
    const std::filesystem::path directory = "assets/scenes";
    std::filesystem::create_directories(directory, error);
    if (error) {
        NEXUS_ERROR(
            "Cannot create Scene directory '{}': {}",
            directory.string(),
            error.message());
        return;
    }

    std::filesystem::path candidate = directory / path_from_utf8(name);
    candidate += ".nscene";
    for (uint32_t suffix = 1;
         std::filesystem::exists(candidate, error) && !error;
         ++suffix) {
        candidate = directory / path_from_utf8(name);
        candidate += " " + std::to_string(suffix) + ".nscene";
    }
    if (error) {
        NEXUS_ERROR("Cannot create Scene '{}': {}", name, error.message());
        return;
    }

    if (!current_scene_path_.empty()) {
        scene_->save_to_file(current_scene_path_);
    }
    scene_->create_empty_scene();
    if (!scene_->save_to_file(candidate)) return;
    current_scene_path_ = candidate;
    selection_.clear();
    project_panel_.clear_selection();
    NEXUS_INFO("Current Scene changed to '{}'", candidate.string());
}

void EditorLayer::save_current_scene() {
    if (scene_ == nullptr) return;
    if (current_scene_path_.empty()) {
        save_scene_as();
        return;
    }
    std::error_code error;
    std::filesystem::create_directories(
        current_scene_path_.parent_path(), error);
    if (error) {
        NEXUS_ERROR(
            "Cannot create Scene directory: {}", error.message());
        return;
    }
    scene_->save_to_file(current_scene_path_);
}

void EditorLayer::save_scene_as() {
    if (scene_ == nullptr) return;
    const auto path = choose_scene_file(true);
    if (!path) return;
    std::filesystem::path destination = *path;
    if (destination.extension() != ".nscene") {
        destination.replace_extension(".nscene");
    }
    if (scene_->save_to_file(destination)) {
        current_scene_path_ = destination;
        project_panel_.notify_asset_created(destination);
        project_panel_.clear_selection();
    }
}

void EditorLayer::open_scene_dialog() {
    const auto path = choose_scene_file(false);
    if (path) open_scene(*path);
}

bool EditorLayer::open_scene(const std::filesystem::path& path) {
    if (scene_ == nullptr) return false;
    if (!scene_->load_from_file(path)) return false;

    current_scene_path_ = path;
    selection_.clear();
    for (const std::unique_ptr<GameObject>& object :
         scene_->game_objects()) {
        if (object &&
            object->component<MeshRendererComponent>() != nullptr) {
            selection_.select(object->id());
            break;
        }
    }
    project_panel_.clear_selection();
    NEXUS_INFO("Current Scene changed to '{}'", path.string());
    return true;
}
