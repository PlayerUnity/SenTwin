#define IMGUI_DEFINE_MATH_OPERATORS
#include "EditorLayer.h"
#include "ViewportImageLayout.h"
#include "SceneViewPresentation.h"
#include "../runtime/SceneRuntimeMutation.h"
#include "../scene/ColliderComponent.h"
#include "../scene/RigidbodyComponent.h"
#include "../scene/UICanvasComponent.h"
#include "../scene/UIRectComponent.h"
#include "../scene/UIImageComponent.h"
#include "../scene/UITextComponent.h"
#include "../scene/UIButtonComponent.h"
#include "../runtime/ui/SceneUILayoutSnapshot.h"
#include "../runtime/ui/SceneUIImageVisuals.h"
#include "../runtime/ui/SceneUIButtonHitRouting.h"
#include "../physics/PhysicsScriptAccess.h"
#include "../assets/prefab/PrefabAssetSerializer.h"
#include "../scene/PrefabInstanceSyncService.h"
#include "../scene/PrefabOverrideService.h"
#include "../core/Utf8Path.h"
#include "EditorProjectLifecycle.h"
#include "EditorShortcutRouting.h"
#include "EditorSceneSession.h"
#include "EditorHierarchyFilter.h"
#include "HierarchyPresentation.h"
#include "HierarchyInteraction.h"
#include "BatchReparentGameObjectsCommand.h"
#include "HierarchyReparentDropPolicy.h"
#include "HierarchyCommandGroup.h"
#include "PrefabSourceLinkService.h"
#include "EditorInspectorModel.h"
#include "ScenePickingPolicy.h"
#include "EditorTheme.h"
#include "EditorIconAtlas.h"
#include "EditorI18n.h"
#include "BuildSettingsPanel.h"
#include "../player/PlayerRuntimeContext.h"
#include "../player/PlayerManifest.h"
#include "preview/ProjectAssetPreviewProviders.h"
#include "preview/TexturePreviewProvider.h"

#include "../core/Log.h"
#include "../scene/Scene.h"
#include "../scene/ComponentPropertyRegistry.h"
#include "../scene/ScriptComponent.h"
#include "../runtime/CSharpScriptRuntime.h"
#include "../assets/texture/DefaultTextureAssets.h"
#include "../assets/import/ModelSourceMeta.h"
#include "../runtime/RotatorBehavior.h"
#include "../runtime/ValidationBehaviors.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <array>
#include <cstring>
#include <atomic>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <limits>
#include <string_view>
#include <thread>
#include <glm/gtc/type_ptr.hpp>
#include <glm/gtc/quaternion.hpp>
#include <ImGuizmo.h>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <commdlg.h>
#endif

namespace {

std::atomic<uint64_t> next_scene_document_identity{1};

nexus::editor::EditorCommandResult component_mutation_command_result(
    const nexus::scene::SceneComponentMutationResult& result) {
    using MutationStatus = nexus::scene::SceneComponentMutationStatus;
    using CommandStatus = nexus::editor::EditorCommandStatus;
    switch (result.status) {
    case MutationStatus::Success:
        return nexus::editor::EditorCommandResult::ok(result.diagnostic);
    case MutationStatus::NoChange:
        return nexus::editor::EditorCommandResult::no_change(result.diagnostic);
    case MutationStatus::TargetMissing:
        return nexus::editor::EditorCommandResult::failed(
            result.diagnostic, CommandStatus::TargetMissing);
    case MutationStatus::ComponentMissing:
        return nexus::editor::EditorCommandResult::failed(
            result.diagnostic, CommandStatus::ComponentMissing);
    case MutationStatus::InvalidComponent:
        return nexus::editor::EditorCommandResult::failed(
            result.diagnostic, CommandStatus::InvalidProperty);
    case MutationStatus::InvalidSnapshot:
        return nexus::editor::EditorCommandResult::failed(
            result.diagnostic, CommandStatus::InvalidSnapshot);
    case MutationStatus::InternalError:
        return nexus::editor::EditorCommandResult::failed(
            result.diagnostic, CommandStatus::InternalError);
    }
    return nexus::editor::EditorCommandResult::failed(
        "Unknown Scene component mutation result", CommandStatus::InternalError);
}

float main_toolbar_height() { return EditorTheme::metrics().menu_toolbar_height; }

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

std::optional<std::filesystem::path> choose_scene_file(
    bool save,
    const std::filesystem::path& initial_directory) {
#ifdef _WIN32
    std::array<wchar_t, 32768> buffer{};
    if (save) {
        const std::wstring initial = L"New Scene.scene";
        std::copy(initial.begin(), initial.end(), buffer.begin());
    }
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.lpstrFile = buffer.data();
    dialog.nMaxFile = static_cast<DWORD>(buffer.size());
    dialog.lpstrFilter =
        L"Scene (*.scene)\0*.scene\0All Files (*.*)\0*.*\0";
    dialog.lpstrDefExt = L"scene";
    dialog.nFilterIndex = 1;
    const std::wstring initial_directory_wide = initial_directory.wstring();
    dialog.lpstrInitialDir = initial_directory_wide.c_str();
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

std::optional<std::filesystem::path> choose_prefab_file(
    const std::filesystem::path& initial_directory,
    std::string default_name) {
#ifdef _WIN32
    std::array<wchar_t, 32768> buffer{};
    default_name = sanitized_scene_name(std::move(default_name));
    if (default_name.empty()) default_name = "Prefab";
    const auto initial_file =
        std::filesystem::u8path(default_name + ".prefab").wstring();
    std::copy_n(initial_file.begin(),
        std::min(initial_file.size(), buffer.size() - 1), buffer.begin());
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.lpstrFile = buffer.data();
    dialog.nMaxFile = static_cast<DWORD>(buffer.size());
    dialog.lpstrFilter =
        L"Prefab (*.prefab)\0*.prefab\0";
    dialog.lpstrDefExt = L"prefab";
    dialog.nFilterIndex = 1;
    const std::wstring initial_directory_wide = initial_directory.wstring();
    dialog.lpstrInitialDir = initial_directory_wide.c_str();
    dialog.Flags = OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR |
        OFN_EXPLORER;
    if (GetSaveFileNameW(&dialog) == TRUE)
        return std::filesystem::path(buffer.data());
#else
    (void)initial_directory;
    (void)default_name;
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
    const ImVec2& requested_size = ImVec2(0.0f, 0.0f)) {
    const ImVec2 size = requested_size.x > 0.0f
        ? requested_size
        : EditorTheme::size(20.0f, 18.0f);
    const ImVec2 top_left = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(id, size);
    const bool hovered = ImGui::IsItemHovered();
    const bool pressed = ImGui::IsItemClicked();

    ImDrawList* draw_list = ImGui::GetWindowDrawList();
    const auto button_color = selected ? EditorTheme::ColorToken::Selection :
        ImGui::IsItemActive() ? EditorTheme::ColorToken::ControlActive :
        hovered ? EditorTheme::ColorToken::Hover : EditorTheme::ColorToken::Control;
    const ImU32 background = ImGui::GetColorU32(EditorTheme::color(button_color));
    const ImU32 foreground = ImGui::GetColorU32(ImGuiCol_Text);
    const float rounding = ImGui::GetStyle().FrameRounding;
    draw_list->AddRectFilled(top_left, top_left + size, background, rounding);
    draw_list->AddRect(top_left, top_left + size,
        ImGui::GetColorU32(ImGuiCol_Border), rounding);

    const ImVec2 center = top_left + ImVec2(size.x * 0.5f, size.y * 0.5f);
    const char* custom_icon=icon==EditorIcon::Move?"tool_move":icon==EditorIcon::Rotate?"tool_rotate":
        icon==EditorIcon::Scale?"tool_scale":"";
    const float glyph_size=std::min(size.x,size.y)*.8f;
    if (!nexus::editor::icons::draw(*draw_list,
        ImVec2(center.x-glyph_size*.5f,center.y-glyph_size*.5f),glyph_size,custom_icon)) switch (icon) {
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

nexus::input::InputActionAsset runtime_compatibility_input_asset() {
    using namespace nexus::input;
    const auto binding = [](std::string uuid, std::string path,
                            InputCompositeType composite = InputCompositeType::None,
                            InputCompositePart part = InputCompositePart::None) {
        InputBindingDefinition value;
        value.uuid = std::move(uuid);
        value.control_path = std::move(path);
        value.composite_type = composite;
        value.composite_part = part;
        return value;
    };
    const auto action = [](std::string uuid, std::string name,
                           InputValueType value_type,
                           InputExpectedControlType expected) {
        InputActionDefinition value;
        value.uuid = std::move(uuid);
        value.name = std::move(name);
        value.value_type = value_type;
        value.expected_control_type = expected;
        return value;
    };

    InputActionAsset asset;
    asset.uuid = "nexus:runtime-input-compatibility";
    asset.name = "Runtime Input Compatibility";
    InputActionMapDefinition gameplay;
    gameplay.uuid = "nexus:runtime-input-compatibility:gameplay";
    gameplay.name = "Gameplay";
    auto move = action("nexus:runtime-action:move", "Move",
        InputValueType::Axis2D, InputExpectedControlType::Vector2);
    move.bindings = {
        binding("nexus:runtime-binding:move-up", "<Keyboard>/w",
            InputCompositeType::Vector2D, InputCompositePart::Up),
        binding("nexus:runtime-binding:move-down", "<Keyboard>/s",
            InputCompositeType::Vector2D, InputCompositePart::Down),
        binding("nexus:runtime-binding:move-left", "<Keyboard>/a",
            InputCompositeType::Vector2D, InputCompositePart::Left),
        binding("nexus:runtime-binding:move-right", "<Keyboard>/d",
            InputCompositeType::Vector2D, InputCompositePart::Right)};
    auto look = action("nexus:runtime-action:look", "Look",
        InputValueType::Axis2D, InputExpectedControlType::Vector2);
    look.bindings = {binding("nexus:runtime-binding:look", "<Mouse>/delta")};
    auto jump = action("nexus:runtime-action:jump", "Jump",
        InputValueType::Button, InputExpectedControlType::Button);
    jump.bindings = {binding("nexus:runtime-binding:jump", "<Keyboard>/space")};
    auto interact = action("nexus:runtime-action:interact", "Interact",
        InputValueType::Button, InputExpectedControlType::Button);
    interact.bindings = {binding("nexus:runtime-binding:interact", "<Keyboard>/e")};
    gameplay.actions = {
        std::move(move), std::move(look), std::move(jump), std::move(interact)};
    asset.maps.push_back(std::move(gameplay));
    return asset;
}

} // namespace

EditorLayer::EditorLayer() {
    std::string input_error;
    if (!runtime_input_actions_.set_asset(
            runtime_compatibility_input_asset(), {}, &input_error))
        NEXUS_ERROR("Cannot initialize Runtime Input compatibility actions: {}",
            input_error);
    ui_keyboard_events_.configure(runtime_input_actions_,
        runtime_input_action_asset_generation_);
    const auto result = nexus::runtime::register_builtin_runtime_behaviors(
        runtime_behavior_registry_);
    if (!result.success())
        NEXUS_ERROR("Cannot register built-in Runtime Behaviors: {}",
            result.diagnostic);
    project_panel_.set_file_mutation_guard([this](const std::filesystem::path& path) {
        if (input_actions_editor_.dirty() && (input_actions_editor_.path() == path ||
            nexus::editor::project_asset_descendant(path, input_actions_editor_.path()))) {
            NEXUS_WARN("请先保存或放弃 Input Actions 的未保存修改，再移动或删除其文件/文件夹。");
            return false;
        }
        return true;
    });
    project_panel_.set_game_object_prefab_drop_handler(
        [this](const GameObjectId& object_id,
               const std::filesystem::path& directory) {
            std::string error;
            const bool success = create_prefab_from_game_object(
                nexus::editor::hierarchy_prefab_save_request(
                    current_command_scope(), object_id),
                directory, &error);
            return EditorProjectPanel::GameObjectPrefabDropResult{
                success, std::move(error)};
        });
}

void EditorLayer::set_contexts(
    const nexus::core::EditorRuntimeContext& editor_context,
    const nexus::core::ProjectContext& project_context,
    nexus::editor::EditorProjectLifecycle* project_lifecycle) {
    invalidate_runtime_input(nexus::input::RuntimeInputInvalidationReason::ProjectChanged);
    // Project close/switch confirmation is handled before this commit point.
    // Never carry an asset editor cache into a different Project identity.
    input_actions_editor_.project_closed();
    player_build_.project_closed();
    player_build_output_path_.fill('\0');
    build_settings_model_.project_closed();
    build_settings_open_ = false;
    input_actions_editor_open_ = input_actions_close_requested_ = false;
    input_actions_close_for_editor_ = false;
    pending_input_actions_asset_open_.reset();
    if (runtime_behavior_world_) {
        if (scene_) (void)runtime_behavior_world_->stop(*scene_);
        runtime_behavior_world_.reset();
    }
    physics_scene_bridge_.reset();
    if (physics_runtime_session_) {
        (void)physics_runtime_session_->shutdown();
        physics_runtime_session_.reset();
    }
    asset_preview_session_.close();
    asset_preview_gpu_consumer_ = {};
    asset_preview_texture_resolver_ = {};
    asset_preview_project_closing_ = false;
    if (play_identities_.play_session_active())
        play_identities_.abandon_runtime_session();
    play_mode_controller_.reset_for_lifecycle();
    play_session_snapshot_.reset();
    pending_scene_restore_notification_.reset();
    pending_prefab_source_links_.clear();
    play_mode_active_ = false;
    play_mode_paused_ = false;
    scene_load_requests_.invalidate();
    pending_scene_load_.reset();
    if (scene_ != nullptr) {
        auto context = command_context();
        if (inspector_transform_transaction_.active())
            inspector_transform_transaction_.cancel(context);
        if (gizmo_transform_transaction_.active())
            gizmo_transform_transaction_.cancel(context);
        if (inspector_name_transaction_.active())
            inspector_name_transaction_.cancel(context);
        if (inspector_component_property_transaction_.active())
            inspector_component_property_transaction_.cancel(context);
    }
    if (runtime_input_asset_loader_)
        runtime_input_asset_loader_->invalidate_project();
    editor_context_ = editor_context;
    project_context_ = project_context;
    ui_editor_panel_.set_open(false);
    ui_editor_workspace_ = {};
    ui_editor_canvas_previews_.clear(); ui_editor_preview_versions_.clear();
    ui_editor_canvas_drag_ = {}; ui_editor_source_generation_ = 0;
    ui_editor_viewport_.reset(); ui_editor_viewport_canvas_ = {}; ui_editor_pan_button_ = -1; ui_editor_navigation_visible_ = false;
    ui_editor_preview_.clear();
    ui_editor_fonts_.clear();
    runtime_input_asset_loader_ = project_context_.valid()
        ? std::make_shared<nexus::assets::InputActionAssetLoadService>(project_context_)
        : nullptr;
    runtime_input_asset_uuid_.clear();
    runtime_input_asset_path_.clear();
    runtime_input_missing_warning_emitted_ = false;
    std::string input_error;
    if (runtime_input_actions_.set_asset(
            runtime_compatibility_input_asset(), {}, &input_error)) {
        ++runtime_input_action_asset_generation_;
        if (runtime_input_action_asset_generation_ == 0)
            runtime_input_action_asset_generation_ = 1;
        ui_keyboard_events_.configure(runtime_input_actions_,
            runtime_input_action_asset_generation_);
    } else {
        NEXUS_ERROR("Cannot reset Runtime Input actions for Project switch: {}",
            input_error);
    }
    hierarchy_session_closing_=false;
    hierarchy_close_observation_={};
    project_lifecycle_ = project_lifecycle;
    command_scene_identity_.clear();
    command_scene_generation_ = 0;
    project_panel_.set_project_context(project_context_);
    script_play_block_reason_.clear();
    auto* lifecycle_compilation = project_lifecycle_
        ? project_lifecycle_->script_compilation_service() : nullptr;
    project_panel_.set_script_compilation_service(lifecycle_compilation);
    project_panel_.configure_script_refresh(editor_context_.managed_assemblies_root / "Nexus.ScriptCore.dll");
    if (!lifecycle_compilation)
        project_panel_.set_script_compilation_context(
            editor_context_, project_lifecycle_
                ? project_lifecycle_->operation_token() : 1);
    reset_command_scope();
}

void EditorLayer::set_scene(
    Scene* scene,
    const std::filesystem::path& current_scene_path) {
    invalidate_runtime_input(nexus::input::RuntimeInputInvalidationReason::SceneChanged);
    if (runtime_behavior_world_) {
        if (scene_) (void)runtime_behavior_world_->stop(*scene_);
        runtime_behavior_world_.reset();
    }
    physics_scene_bridge_.reset();
    if (physics_runtime_session_) {
        (void)physics_runtime_session_->shutdown();
        physics_runtime_session_.reset();
    }
    if (play_identities_.play_session_active())
        play_identities_.abandon_runtime_session();
    play_mode_controller_.reset_for_lifecycle();
    play_session_snapshot_.reset();
    pending_scene_restore_notification_.reset();
    pending_prefab_source_links_.clear();
    play_mode_active_ = false;
    play_mode_paused_ = false;
    scene_load_requests_.invalidate();
    pending_scene_load_.reset();
    if (scene_ != nullptr) {
        auto context = command_context();
        if (inspector_transform_transaction_.active())
            inspector_transform_transaction_.cancel(context);
        if (gizmo_transform_transaction_.active())
            gizmo_transform_transaction_.cancel(context);
        if (inspector_name_transaction_.active())
            inspector_name_transaction_.cancel(context);
        if (inspector_component_property_transaction_.active())
            inspector_component_property_transaction_.cancel(context);
    }
    const std::filesystem::path previous_scene_path = scene_document_.path();
    const bool preserve_document_identity = scene != nullptr &&
        !current_scene_path.empty() && !previous_scene_path.empty() &&
        current_scene_path.lexically_normal() ==
            previous_scene_path.lexically_normal();
    scene_ = scene;
    begin_new_scene_generation(
        current_scene_path, preserve_document_identity);
    scene_revision_.initialize_clean();
    scene_document_.set_path(current_scene_path);
    const bool requires_save_migration =
        scene_ != nullptr && scene_->requires_save_migration();
    project_panel_.set_asset_manager(scene_ ? &scene_->asset_manager() : nullptr);
    if (scene_) select_project_runtime_input_asset();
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
        mark_scene_saved();
    } else {
        scene_document_.clear();
        scene_revision_.initialize_clean();
    }
    reset_command_scope();
    if (requires_save_migration)
        record_external_scene_mutation("LegacySceneMigration");
    const auto bound_scope=current_command_scope();
    NEXUS_TRACE("Editor Scene bound PlayState={} ProjectUuid='{}' SceneIdentity='{}' SceneGeneration={} ScopeValid={}",
        nexus::editor::EditorPlayModeController::state_name(play_mode_controller_.state()),
        bound_scope.project_uuid,bound_scope.scene_identity,bound_scope.scene_generation,bound_scope.valid());
}

void EditorLayer::restore_editor_session(
    const nexus::editor::EditorSessionState& state) {
    if(state.project_uuid==project_context_.project_uuid &&
        state.current_scene.lexically_normal()==scene_document_.path().lexically_normal()) {
        hierarchy_observation_=state.hierarchy;
        hierarchy_restore_scroll_=state.hierarchy.scroll_y;
        for(const auto& value:state.hierarchy.expanded_objects) {
            const auto id=GameObjectId::from_string(value);
            if(scene_ && scene_->game_object(id)) hierarchy_expanded_ids_.insert(id);
        }
        for(const auto& value:state.hierarchy.expanded_nodes) {
            const auto id=GameObjectId::from_string(value.object_id);
            if(scene_ && scene_->game_object(id)) hierarchy_restore_nodes_[id].insert(value.source_path);
        }
    }
    ui_editor_panel_.set_open(state.ui_editor_open);
    ui_editor_pending_positions_ = state.ui_canvas_positions;
    ui_editor_pending_scene_ = state.current_scene;
    ui_editor_pending_project_ = state.project_uuid;
    if (!state.selected_game_object_uuid.empty() && scene_ != nullptr) {
        const GameObjectId id = GameObjectId::from_string(
            state.selected_game_object_uuid);
        if (id.valid() && scene_->game_object(id) != nullptr)
            selection_.select(id);
    }
    project_panel_.restore_session_directory(state.project_directory);
    if (!state.panel_layout.empty()) dock_layout_initialized_ = true;
}

void EditorLayer::capture_editor_session(
    nexus::editor::EditorSessionState& state) const {
    state.hierarchy=hierarchy_session_closing_?hierarchy_close_observation_:hierarchy_observation_;
    state.current_scene = scene_document_.path();
    state.selected_game_object_uuid = selection_.primary_id().value();
    state.project_directory = project_panel_.session_directory();
    state.ui_editor_open = ui_editor_panel_.open();
    state.ui_canvas_positions = ui_editor_workspace_.capture();
    // Shutdown clears live IDs before ImGuiLayer writes the Session. Keep only
    // the scoped observation values, also when the restored panel stayed closed.
    if (state.ui_canvas_positions.empty() && ui_editor_pending_project_ == project_context_.project_uuid &&
        ui_editor_pending_scene_.lexically_normal() == state.current_scene.lexically_normal())
        state.ui_canvas_positions = ui_editor_pending_positions_;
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
    project_panel_.show_game_object_inspector();
}

void EditorLayer::start_hierarchy_object_drag(const GameObject& object) {
    if(!scene_ || !authoring_edits_allowed() || hierarchy_drag_cancelled_)return;
    if(hierarchy_drag_payload_.empty()) {
        if(!selection_.contains(object.id()) || selection_.model_node()) select_game_object(object.id());
        hierarchy_pending_selection_id_={};
        std::vector<GameObjectId> order;
        std::unordered_set<GameObjectId> visited;
        std::function<void(GameObjectId)> append=[&](GameObjectId id) {
            const auto* item=scene_->game_object(id);
            if(!item || !visited.insert(id).second)return;
            order.push_back(id);
            for(const auto& child:item->children()) append(child);
        };
        for(const auto& item:scene_->game_objects()) if(item && !item->parent_id().valid()) append(item->id());
        const auto roots=nexus::editor::hierarchy_drag_roots(selection_.selected_ids(),order,[&](GameObjectId id) {
            const auto* item=scene_->game_object(id);return item?item->parent_id():GameObjectId{};
        });
        if(roots.empty() || roots.size()>4096)return;
        hierarchy_drag_payload_=nexus::editor::encode_hierarchy_drag({current_command_scope(),roots});
    }
    ImGui::SetDragDropPayload(nexus::editor::kHierarchyObjectDragPayload,hierarchy_drag_payload_.c_str(),
        hierarchy_drag_payload_.size()+1,ImGuiCond_Once);
    ImGui::Text("Move %zu selected object(s)",selection_.size());
}

void EditorLayer::accept_hierarchy_object_drop(const ImGuiPayload& payload,const GameObjectId& target,
    nexus::editor::HierarchyReparentDropZone zone,ImVec2 min,ImVec2 max) {
    if(!scene_ || hierarchy_drag_cancelled_)return;
    const auto drag=nexus::editor::decode_hierarchy_drag(payload.Data,payload.DataSize,current_command_scope());
    std::optional<nexus::editor::HierarchyBatchDrop> drop;
    const char* reason="Expired Project/Scene drag identity";
    if(drag) {
        const auto* object=scene_->game_object(target);
        std::size_t roots=0;
        for(const auto& item:scene_->game_objects())if(item&&!item->parent_id().valid())++roots;
        drop=nexus::editor::hierarchy_batch_drop(*drag,target,zone,object?object->children().size():0,roots,
            [&](GameObjectId id){return scene_->query_hierarchy_location(id);});
        reason="Self, missing target or invalid hierarchy";
        if(drop) {
            for(const auto& request:drop->requests) {
                if(!scene_->can_reparent(request)) {
                    drop.reset(); reason="Cannot preserve world Transform: cycle, singular Parent or non-TRS shear";break;
                }
            }
        }
    }
    const bool valid=drop.has_value();
    const auto color=ImGui::GetColorU32(valid?ImGuiCol_DragDropTarget:ImGuiCol_PlotHistogram);
    auto* draw=ImGui::GetWindowDrawList();
    using Zone=nexus::editor::HierarchyReparentDropZone;
    if(zone==Zone::Onto||zone==Zone::RootEnd)draw->AddRect(min,max,color,0,ImDrawFlags_None,EditorTheme::px(2));
    else {const float y=zone==Zone::Above?min.y:max.y;draw->AddLine({min.x,y},{max.x,y},color,EditorTheme::px(2));}
    hierarchy_drag_hovered_=true;
    if(!valid) {ImGui::SetMouseCursor(ImGuiMouseCursor_NotAllowed);ImGui::SetTooltip("%s",reason);}
    else {
        const auto& first=drop->requests.front();
        const auto* parent=scene_->game_object(first.target_parent_id);
        ImGui::SetTooltip("Move %zu root(s)\nParent: %s\nSibling index: %zu\n%s",drop->requests.size(),
            parent?parent->name().c_str():"Scene Root",first.target_sibling_index,
            drop->changed?"Keep World Transform":"No change (no Undo entry)");
    }
    if(hierarchy_drag_assist_.expand(target,!hierarchy_expanded_ids_.contains(target),valid&&zone==Zone::Onto,ImGui::GetTime()))
        hierarchy_expanded_ids_.insert(target);
    if(payload.IsDelivery() && valid && drop->changed)hierarchy_object_drop_=std::move(drop);
}

void EditorLayer::reveal_hierarchy_selection() {
    if(!scene_ || selection_.empty()) return;
    hierarchy_reveal_id_=selection_.primary_id();
    hierarchy_reveal_node_.reset();
    hierarchy_search_buffer_.fill('\0');
    hierarchy_component_filter_=HierarchyComponentFilter::All;
    const auto* object=scene_->game_object(hierarchy_reveal_id_);
    for(std::size_t depth=0;object && depth<scene_->game_objects().size();++depth) {
        const auto parent=object->parent_id();
        if(!parent.valid()) break;
        hierarchy_expanded_ids_.insert(parent);
        object=scene_->game_object(parent);
    }
    if(const auto& selected=selection_.model_node()) {
        const auto* owner=scene_->game_object(selected->game_object_id);
        const auto* model=owner?owner->component<ModelComponent>():nullptr;
        const auto* instance=model?model->runtime_instance():nullptr;
        if(instance && selected->node_index<instance->nodes().size()) {
            hierarchy_reveal_node_=selected->node_index;
            hierarchy_expanded_ids_.insert(selected->game_object_id);
            auto parent=instance->nodes()[selected->node_index].parent_index;
            for(std::size_t depth=0;parent<instance->nodes().size() && depth<instance->nodes().size();++depth) {
                hierarchy_expanded_model_nodes_[selected->game_object_id].insert(parent);
                parent=instance->nodes()[parent].parent_index;
            }
        }
    }
}

bool EditorLayer::hierarchy_selection_can_delete() const {
    if(!authoring_edits_allowed() || !scene_ || selection_.empty() || selection_.model_node()) return false;
    for(const auto& id:selection_.selected_ids()) {
        const auto* object=scene_->game_object(id);
        if(!object || object->component<CameraComponent>() || object->component<DirectionalLightComponent>()) return false;
    }
    return true;
}

void EditorLayer::request_hierarchy_delete_selection() {
    if(!hierarchy_selection_can_delete()) return;
    hierarchy_multi_delete_requests_.clear();
    for(const auto& id:selection_.selected_ids()) {
        const auto* object=scene_->game_object(id); bool nested=false;
        for(auto parent=object->parent_id();parent.valid();) {
            if(selection_.contains(parent)){nested=true;break;}
            const auto* owner=scene_->game_object(parent);
            parent=owner?owner->parent_id():GameObjectId{};
        }
        if(!nested) hierarchy_multi_delete_requests_.push_back(id);
    }
}

std::string EditorLayer::command_scene_id() const {
    return scene_ == nullptr ? std::string{} : command_scene_identity_;
}

nexus::editor::EditorCommandScope EditorLayer::current_command_scope() const {
    if (scene_ == nullptr || !authoring_edits_allowed()) return {};
    return {project_context_.project_uuid, command_scene_identity_,
        command_scene_generation_};
}

void EditorLayer::begin_new_scene_generation(
    const std::filesystem::path& scene_path,
    bool preserve_document_identity) {
    (void)scene_path;
    pending_model_asset_drop_.reset();
    hierarchy_cpu_samples_.clear();hierarchy_stats_time_=0;
    hierarchy_stats_rows_=hierarchy_stats_drawn_=hierarchy_stats_rebuilds_=hierarchy_stats_search_rebuilds_=0;
    hierarchy_object_drop_.reset(); hierarchy_drag_payload_.clear(); hierarchy_drag_assist_.reset(); hierarchy_drag_cancelled_=false;
    hierarchy_reveal_id_={}; hierarchy_reveal_node_.reset(); hierarchy_paste_parent_.reset();
    hierarchy_observation_={};
    hierarchy_restore_scroll_=0.0f;
    hierarchy_restore_nodes_.clear();
    hierarchy_context_source_node_=false;
    reset_inspector_pickers();
    ui_editor_panel_.clear_scene();
    ui_editor_workspace_ = {};
    ui_editor_canvas_previews_.clear(); ui_editor_preview_versions_.clear();
    ui_editor_canvas_drag_ = {}; ui_editor_source_generation_ = 0;
    ui_editor_viewport_.reset(); ui_editor_viewport_canvas_ = {}; ui_editor_pan_button_ = -1; ui_editor_navigation_visible_ = false;
    ui_editor_preview_.clear();
    ui_editor_fonts_.clear();
    hierarchy_last_focus_id_ = {};
    hierarchy_close_focus_ = false;
    hierarchy_selection_anchor_ = {};
    hierarchy_pending_selection_id_ = {};
    hierarchy_clipboard_snapshots_.clear();
    hierarchy_clipboard_scope_ = {};
    hierarchy_expanded_ids_.clear();
    hierarchy_expanded_model_nodes_.clear();
    if (scene_ == nullptr) {
        command_scene_identity_.clear();
        command_scene_generation_ = 0;
        return;
    }

    if (!preserve_document_identity || command_scene_identity_.empty()) {
        command_scene_identity_ = "scene-document:" + std::to_string(
            next_scene_document_identity.fetch_add(1));
    }
    ++command_scene_generation_;
    if (command_scene_generation_ == 0) ++command_scene_generation_;
    if (!command_scene_identity_.empty()) {
        (void)play_identities_.begin_authoring_scope(
            {command_scene_identity_});
    }
}

nexus::editor::EditorCommandContext EditorLayer::command_context() {
    nexus::editor::EditorCommandContext context;
    const auto scope = current_command_scope();
    context.project_id = scope.project_uuid;
    context.scene_id = scope.scene_identity;
    context.scene_generation = scope.scene_generation;
    context.target_resolver = this;
    return context;
}

bool EditorLayer::scene_commands_allowed() const {
    return authoring_edits_allowed() && scene_ != nullptr &&
        (project_lifecycle_ == nullptr ||
         project_lifecycle_->state() ==
             nexus::editor::EditorProjectState::Loaded);
}

bool EditorLayer::authoring_edits_allowed() const {
    return play_mode_controller_.state() ==
        nexus::editor::EditorPlayState::Edit;
}

void EditorLayer::synchronize_project_lifecycle() {
    if (play_mode_controller_.state() !=
        nexus::editor::EditorPlayState::Edit) {
        // Keep the authoring history resident and scoped, but immutable for
        // the entire Runtime session. Do not invalidate/clear it as if the
        // Scene or Project had changed.
        command_stack_.set_accepting_commands(false);
        return;
    }
    command_stack_.set_accepting_commands(scene_commands_allowed());
    if (!scene_commands_allowed()) {
        if (project_lifecycle_ != nullptr &&
            project_lifecycle_->state() !=
                nexus::editor::EditorProjectState::Closing)
            command_stack_.invalidate_command_scope();
        return;
    }
    const auto scope = current_command_scope();
    if (scope.valid() &&
        command_stack_.current_command_scope() != scope)
        command_stack_.set_scope(scope);
}

void EditorLayer::reset_command_scope() {
    const std::size_t released_commands =
        command_stack_.undo_count() + command_stack_.redo_count();
    const std::size_t released_bytes = command_stack_.history_memory_bytes();
    edit_session_ = {};
    edit_session_preview_active_ = false;
    ui_editor_drag_object_ = {};
    ui_editor_resize_handle_ = -1;
    edit_session_modified_before_ = false;
    inspector_transform_object_id_ = {};
    gizmo_transform_object_id_ = {};
    inspector_transform_changed_ = false;
    inspector_name_object_id_ = {};
    inspector_name_before_.clear();
    inspector_name_buffer_.fill('\0');
    inspector_name_buffer_object_id_ = {};
    inspector_name_changed_ = false;
    inspector_component_property_object_id_ = {};
    inspector_component_property_component_type_ = ComponentType::Unknown;
    inspector_component_property_changed_ = false;
    gizmo_transform_changed_ = false;
    gizmo_was_using_ = false;
    gizmo_cancelled_until_release_ = false;
    gizmo_world_before_ = glm::mat4(1.0f);
    hierarchy_reparent_request_.reset();
    hierarchy_object_drop_.reset();hierarchy_drag_payload_.clear();hierarchy_drag_assist_.reset();hierarchy_drag_cancelled_=false;
    hierarchy_pending_selection_id_ = {};
    hierarchy_selection_anchor_ = {};
    hierarchy_clipboard_snapshots_.clear();
    hierarchy_clipboard_scope_ = {};
    hierarchy_expanded_ids_.clear();
    hierarchy_expanded_model_nodes_.clear();
    hierarchy_force_open_ids_.clear();
    hierarchy_drag_scene_generation_ = 0;
    inspector_remove_component_request_.reset();
    inspector_add_component_popup_open_ = false;
    inspector_add_component_object_id_ = {};
    inspector_component_search_.fill('\0');
    renaming_game_object_id_ = {};
    hierarchy_rename_buffer_.fill('\0');
    hierarchy_rename_focus_requested_ = false;
    hierarchy_rename_activated_ = false;
    if (const auto scope = current_command_scope();
        scope.valid() && scene_commands_allowed())
        command_stack_.set_scope(scope);
    else
        command_stack_.invalidate_command_scope();
    if (released_commands != 0 || released_bytes != 0) {
        NEXUS_TRACE(
            "Editor history cleared ScopeTransition Commands={} Bytes={}",
            released_commands, released_bytes);
    }
}

void EditorLayer::cancel_active_component_property_transaction() {
    if (!inspector_component_property_transaction_.active()) return;
    auto context = command_context();
    const auto result =
        inspector_component_property_transaction_.cancel(context);
    if (!result.success) {
        NEXUS_TRACE(
            "Component property transaction cancellation failed during "
            "lifecycle transition: {}", result.error);
    }
    edit_session_ = {};
    inspector_component_property_object_id_ = {};
    inspector_component_property_component_type_ = ComponentType::Unknown;
    inspector_component_property_changed_ = false;
}

bool EditorLayer::finish_active_edit_session_before_begin(
    nexus::editor::EditorCommandContext& context) {
    if (!edit_session_.active()) return true;
    if (ui_editor_drag_object_.valid() &&
        edit_session_.descriptor().merge_key == "ui-rect-drag:" + ui_editor_drag_object_.value()) {
        const auto result = edit_session_.cancel_edit(context);
        ui_editor_drag_object_ = {};
        ui_editor_resize_handle_ = -1;
        return result.success;
    }
    auto result = edit_session_.changed()
        ? edit_session_.commit_edit(command_stack_, context)
        : edit_session_.cancel_edit(context);
    if (!result.success && edit_session_.active())
        edit_session_.cancel_edit(context);
    return result.success;
}

void EditorLayer::trace_editor_command_merge(
    const std::string& command_name,
    const std::string& merge_key) const {
    NEXUS_TRACE(
        "Editor command merged Name='{}' MergeKey='{}'",
        command_name, merge_key);
}

void EditorLayer::report_editor_command_result(
    const char* operation,
    const nexus::editor::EditorCommandResult& result) const {
    const char* status = nexus::editor::editor_command_status_name(
        result.status());
    NEXUS_TRACE(
        "EditorCommand Operation='{}' Status='{}' Command='{}' "
        "ProjectUuid='{}' SceneIdentity='{}' SceneGeneration={} "
        "TargetId='{}' Diagnostic='{}'",
        operation ? operation : "Unknown", status, result.command_name,
        result.scope.project_uuid, result.scope.scene_identity,
        result.scope.scene_generation, result.target_id, result.diagnostic);
    if (result.succeeded() || result.no_change_result() ||
        result.status() == nexus::editor::EditorCommandStatus::Cancelled)
        return;
    const std::string key = result.command_name + "|" + status + "|" +
        result.target_id;
    const auto now = nexus::editor::EditorCommandClock::now();
    constexpr auto interval = std::chrono::seconds(2);
    const auto found = command_console_report_times_.find(key);
    if (found != command_console_report_times_.end() &&
        now - found->second < interval)
        return;
    command_console_report_times_[key] = now;
    NEXUS_ERROR(
        "{} {} failed [{}]: {}",
        result.command_name.empty() ? "Editor command" : result.command_name,
        operation ? operation : "operation", status,
        result.error.empty() ? result.diagnostic : result.error);
}

void EditorLayer::trace_editor_command_result_policy(
    const char* operation,
    const nexus::editor::EditorCommandResult& result,
    std::size_t undo_count,
    std::size_t redo_count,
    std::size_t snapshot_bytes,
    bool dangerous_operations_blocked) const {
    NEXUS_TRACE(
        "EditorCommandPolicy Operation='{}' Status='{}' UndoCount={} "
        "RedoCount={} SnapshotBytes={} DangerousBlocked={}",
        operation ? operation : "Unknown",
        nexus::editor::editor_command_status_name(result.status()),
        undo_count, redo_count, snapshot_bytes,
        dangerous_operations_blocked);
}

void EditorLayer::trace_editor_edit_session(const char* event) const {
    NEXUS_TRACE("EditorEditSession Event='{}'", event ? event : "Unknown");
}

uint64_t EditorLayer::current_scene_revision_state_id() const {
    return scene_revision_.current_state_id();
}

uint64_t EditorLayer::record_scene_command_mutation() {
    if (!authoring_edits_allowed()) {
        NEXUS_TRACE("Runtime mutation rejected from Authoring Revision path");
        return scene_revision_.current_state_id();
    }
    const auto before = scene_revision_.current_state_id();
    const auto after = scene_revision_.record_command_mutation();
    NEXUS_TRACE(
        "Scene command revision ProjectUuid='{}' SceneIdentity='{}' "
        "SceneGeneration={} BeforeStateId={} AfterStateId={}",
        project_context_.project_uuid, command_scene_identity_,
        command_scene_generation_, before, after);
    return after;
}

bool EditorLayer::restore_scene_command_state(uint64_t state_id) {
    if (scene_ == nullptr || state_id == 0) return false;
    const auto before = scene_revision_.current_state_id();
    scene_revision_.restore_state(state_id);
    NEXUS_TRACE(
        "Scene revision restored SceneIdentity='{}' SceneGeneration={} "
        "BeforeStateId={} AfterStateId={}",
        command_scene_identity_, command_scene_generation_, before, state_id);
    return true;
}

void EditorLayer::reconcile_active_edit_session() {
    if (!edit_session_.active()) return;
    auto context = command_context();
    const auto& descriptor = edit_session_.descriptor();
    if (ui_editor_drag_object_.valid() && descriptor.merge_key == "ui-rect-drag:" + ui_editor_drag_object_.value() &&
        (descriptor.project_uuid != context.project_id || descriptor.scene_id != context.scene_id ||
         descriptor.scene_generation != context.scene_generation || selection_.primary_id() != ui_editor_drag_object_ ||
         ImGui::GetIO().AppFocusLost || ImGui::IsKeyPressed(ImGuiKey_Escape))) {
        cancel_ui_editor_drag();
        return;
    }
    GameObject* object = scene_ == nullptr
        ? nullptr : scene_->game_object(descriptor.game_object_id);
    const bool component_missing = object != nullptr &&
        descriptor.component_type != ComponentType::Unknown &&
        object->component(descriptor.component_type) == nullptr;
    if (object == nullptr || component_missing) {
        edit_session_.cancel_edit(context);
        return;
    }
    if (selection_.primary_id() != descriptor.game_object_id) {
        finish_active_edit_session_before_begin(context);
        return;
    }
    if (ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId))
        finish_active_edit_session_before_begin(context);
}

void EditorLayer::begin_editor_edit_preview() {
    edit_session_modified_before_ = scene_ != nullptr &&
        scene_revision_.is_modified();
    edit_session_preview_active_ = true;
}

void EditorLayer::commit_editor_edit_preview() {
    edit_session_preview_active_ = false;
}

void EditorLayer::cancel_editor_edit_preview() {
    edit_session_preview_active_ = false;
}

nexus::editor::EditorCommandResult EditorLayer::apply_transform(
    const GameObjectId& game_object_id,
    const Transform& transform) {
    if (scene_ == nullptr)
        return nexus::editor::EditorCommandResult::failed(
            "Scene is unavailable",
            nexus::editor::EditorCommandError::SceneMismatch);
    GameObject* object = scene_->game_object(game_object_id);
    if (object == nullptr)
        return nexus::editor::EditorCommandResult::failed(
            "Transform target GameObject no longer exists",
            nexus::editor::EditorCommandError::TargetMissing);
    TransformComponent* component =
        object->component<TransformComponent>();
    if (component == nullptr)
        return nexus::editor::EditorCommandResult::failed(
            "Transform target has no TransformComponent",
            nexus::editor::EditorCommandError::ComponentMissing);
    component->local_transform() = transform;
    scene_->notify_game_object_changed(game_object_id);
    return nexus::editor::EditorCommandResult::ok();
}

nexus::runtime::RuntimeBehaviorResult EditorLayer::apply(
    const nexus::runtime::RuntimeMutationRequest& request) {
    if (!scene_ || request.play_session_generation != play_identities_.play_session_generation() ||
        request.runtime_epoch != play_identities_.runtime_epoch())
        return nexus::runtime::RuntimeBehaviorResult::failed(
            "Runtime mutation belongs to an expired Play Session",
            nexus::runtime::RuntimeBehaviorStatus::AsyncResultExpired);
    return nexus::runtime::apply_scene_runtime_mutation(*scene_, request,
        play_mode_controller_.is_playing());
}

std::optional<Transform> EditorLayer::read_local_transform(
    const GameObjectId& object_id) const {
    if (!scene_ || !play_mode_controller_.is_playing()) return std::nullopt;
    const GameObject* object = scene_->game_object(object_id);
    const auto* transform = object
        ? object->component<TransformComponent>()
        : nullptr;
    return transform ? std::optional<Transform>(transform->local_transform())
                     : std::nullopt;
}

nexus::editor::EditorCommandResult EditorLayer::rename_game_object(
    const GameObjectId& game_object_id,
    const std::string& name) {
    if (scene_ == nullptr)
        return nexus::editor::EditorCommandResult::failed(
            "Scene is unavailable",
            nexus::editor::EditorCommandError::SceneMismatch);
    GameObject* object = scene_->game_object(game_object_id);
    if (object == nullptr)
        return nexus::editor::EditorCommandResult::failed(
            "Rename target GameObject no longer exists",
            nexus::editor::EditorCommandError::TargetMissing);
    if (name.empty())
        return nexus::editor::EditorCommandResult::failed(
            "GameObject name cannot be empty");
    object->set_name(name);
    scene_->notify_game_object_changed(game_object_id);
    return nexus::editor::EditorCommandResult::ok();
}

nexus::editor::EditorCommandResult EditorLayer::set_game_object_active(
    const GameObjectId& game_object_id,
    bool active) {
    if (scene_ == nullptr)
        return nexus::editor::EditorCommandResult::failed(
            "Scene is unavailable",
            nexus::editor::EditorCommandError::SceneMismatch);
    GameObject* object = scene_->game_object(game_object_id);
    if (object == nullptr)
        return nexus::editor::EditorCommandResult::failed(
            "Active target GameObject no longer exists",
            nexus::editor::EditorCommandError::TargetMissing);
    object->set_active(active);
    scene_->notify_game_object_changed(game_object_id);
    return nexus::editor::EditorCommandResult::ok();
}

nexus::editor::EditorCommandResult EditorLayer::set_game_object_layer(
    const GameObjectId& game_object_id, std::uint8_t layer) {
    if (!scene_)
        return nexus::editor::EditorCommandResult::failed("Scene is unavailable",
            nexus::editor::EditorCommandError::SceneMismatch);
    if (!scene_->game_object(game_object_id))
        return nexus::editor::EditorCommandResult::failed(
            "Layer target GameObject no longer exists",
            nexus::editor::EditorCommandError::TargetMissing);
    if (!scene_->set_game_object_layer(game_object_id, layer))
        return nexus::editor::EditorCommandResult::failed("Invalid GameObject layer",
            nexus::editor::EditorCommandError::InvalidProperty);
    return nexus::editor::EditorCommandResult::ok();
}

nexus::editor::EditorCommandResult EditorLayer::validate_component_property(
    const GameObjectId& object_id,
    ComponentType component_type,
    nexus::scene::ComponentPropertyId property_id,
    const nexus::scene::ComponentPropertyValue& value) const {
    if (scene_ == nullptr)
        return nexus::editor::EditorCommandResult::failed(
            "Scene is unavailable", nexus::editor::EditorCommandError::SceneMismatch);
    const auto result = nexus::scene::validate_property_value(
        *scene_, object_id, component_type, property_id, value);
    if (result.success) return nexus::editor::EditorCommandResult::ok();
    NEXUS_TRACE(
        "Component property validation rejected GameObjectId='{}' "
        "ComponentType={} PropertyId={} Reason='{}'",
        object_id.value(), static_cast<std::uint16_t>(component_type),
        static_cast<std::uint32_t>(property_id), result.error);
    using AccessError = nexus::scene::ComponentPropertyAccessError;
    using CommandError = nexus::editor::EditorCommandError;
    CommandError category = CommandError::InvalidProperty;
    if (result.error_code == AccessError::ObjectMissing)
        category = CommandError::TargetMissing;
    else if (result.error_code == AccessError::ComponentMissing)
        category = CommandError::ComponentMissing;
    return nexus::editor::EditorCommandResult::failed(result.error, category);
}

nexus::editor::EditorCommandResult EditorLayer::write_component_property(
    const GameObjectId& object_id,
    ComponentType component_type,
    nexus::scene::ComponentPropertyId property_id,
    const nexus::scene::ComponentPropertyValue& value) {
    if (scene_ == nullptr)
        return nexus::editor::EditorCommandResult::failed(
            "Scene is unavailable", nexus::editor::EditorCommandError::SceneMismatch);
    const auto result = nexus::scene::write_property(
        *scene_, object_id, component_type, property_id, value);
    if (result.success) return nexus::editor::EditorCommandResult::ok();
    using AccessError = nexus::scene::ComponentPropertyAccessError;
    using CommandError = nexus::editor::EditorCommandError;
    CommandError category = CommandError::InvalidProperty;
    if (result.error_code == AccessError::ObjectMissing)
        category = CommandError::TargetMissing;
    else if (result.error_code == AccessError::ComponentMissing)
        category = CommandError::ComponentMissing;
    return nexus::editor::EditorCommandResult::failed(result.error, category);
}

nexus::editor::EditorCommandResult
EditorLayer::validate_script_component_snapshot(
    const GameObjectId& object_id,
    const nexus::scene::ScriptSnapshot& snapshot) const {
    using namespace nexus::editor;
    if (!scene_)
        return EditorCommandResult::failed(
            "Scene is unavailable", EditorCommandError::SceneMismatch);
    const GameObject* object = scene_->game_object(object_id);
    if (!object)
        return EditorCommandResult::failed(
            "Script target GameObject no longer exists",
            EditorCommandError::TargetMissing);
    if (!object->component<nexus::scene::ScriptComponent>())
        return EditorCommandResult::failed(
            "ScriptComponent no longer exists",
            EditorCommandError::ComponentMissing);
    const auto validation = nexus::scene::validate_component_snapshot(snapshot);
    return validation.success ? EditorCommandResult::ok()
        : EditorCommandResult::failed(
              validation.error, EditorCommandError::InvalidProperty);
}

nexus::editor::EditorCommandResult
EditorLayer::write_script_component_snapshot(
    const GameObjectId& object_id,
    const nexus::scene::ScriptSnapshot& snapshot) {
    if (auto validation = validate_script_component_snapshot(
            object_id, snapshot); !validation.success)
        return validation;
    auto* object = scene_->game_object(object_id);
    auto* component = object->component<nexus::scene::ScriptComponent>();
    const auto restored = nexus::scene::restore_component_snapshot(
        *component, snapshot);
    if (!restored.success)
        return nexus::editor::EditorCommandResult::failed(
            restored.error, nexus::editor::EditorCommandError::InvalidProperty);
    scene_->notify_game_object_changed(object_id);
    return nexus::editor::EditorCommandResult::ok();
}

nexus::editor::EditorCommandResult EditorLayer::add_component_for_command(
    const GameObjectId& object_id,
    ComponentType component_type,
    nexus::scene::ComponentSnapshot& created_snapshot) {
    using namespace nexus::editor;
    if (!scene_)
        return EditorCommandResult::failed(
            "Scene is unavailable", EditorCommandStatus::SceneMismatch);
    auto added = scene_->add_component(object_id, component_type);
    if (!added.success()) return component_mutation_command_result(added);
    GameObject* object = scene_->game_object(object_id);
    Component* component = object ? object->component(component_type) : nullptr;
    std::string capture_error;
    auto captured = component
        ? nexus::scene::capture_component_snapshot(*component, &capture_error)
        : std::nullopt;
    if (!captured) {
        const auto rollback = scene_->remove_component(object_id, component_type);
        return EditorCommandResult::failed(
            rollback.success()
                ? (capture_error.empty()
                    ? "Added component could not be captured; addition was rolled back"
                    : capture_error + "; addition was rolled back")
                : "Added component capture and rollback both failed",
            EditorCommandStatus::InternalError);
    }
    created_snapshot = std::move(*captured);
    return EditorCommandResult::ok();
}

nexus::editor::EditorCommandResult EditorLayer::capture_component_for_command(
    const GameObjectId& object_id,
    ComponentType component_type,
    nexus::scene::ComponentSnapshot& snapshot) const {
    using namespace nexus::editor;
    if (!scene_)
        return EditorCommandResult::failed(
            "Scene is unavailable", EditorCommandStatus::SceneMismatch);
    const GameObject* object = scene_->game_object(object_id);
    if (!object)
        return EditorCommandResult::failed(
            "Target GameObject does not exist",
            EditorCommandStatus::TargetMissing);
    const Component* component = object->component(component_type);
    if (!component)
        return EditorCommandResult::failed(
            "Component does not exist on the target GameObject",
            EditorCommandStatus::ComponentMissing);
    std::string error;
    auto captured = nexus::scene::capture_component_snapshot(*component, &error);
    if (!captured)
        return EditorCommandResult::failed(
            error.empty() ? "Component snapshot capture failed" : error,
            EditorCommandStatus::InvalidSnapshot);
    snapshot = std::move(*captured);
    return EditorCommandResult::ok();
}

nexus::editor::EditorCommandResult EditorLayer::remove_component_for_command(
    const GameObjectId& object_id,
    ComponentType component_type) {
    if (!scene_)
        return nexus::editor::EditorCommandResult::failed(
            "Scene is unavailable",
            nexus::editor::EditorCommandStatus::SceneMismatch);
    return component_mutation_command_result(
        scene_->remove_component(object_id, component_type));
}

nexus::editor::EditorCommandResult EditorLayer::restore_component_for_command(
    const GameObjectId& object_id,
    const nexus::scene::ComponentSnapshot& snapshot) {
    if (!scene_)
        return nexus::editor::EditorCommandResult::failed(
            "Scene is unavailable",
            nexus::editor::EditorCommandStatus::SceneMismatch);
    return component_mutation_command_result(
        scene_->restore_component(object_id, snapshot));
}

nexus::editor::EditorCommandResult EditorLayer::validate_material_reference(
    const GameObjectId& object_id,
    const nexus::scene::AssetReferenceSlot& slot,
    const nexus::scene::AssetReferenceValue& value) const {
    using CommandError = nexus::editor::EditorCommandError;
    if (scene_ == nullptr)
        return nexus::editor::EditorCommandResult::failed(
            "Scene is unavailable", CommandError::SceneMismatch);
    if (slot.component_type != ComponentType::MeshRenderer ||
        slot.property_id != nexus::scene::ComponentPropertyId::
            MeshRendererMaterialReference ||
        slot.slot_index != 0 ||
        slot.asset_type != nexus::scene::AssetReferenceType::Material)
        return nexus::editor::EditorCommandResult::failed(
            "Material slot is not supported by the current component layout",
            CommandError::InvalidProperty);
    if (value.uuid == "material:default")
        return nexus::editor::EditorCommandResult::failed(
            "The runtime default Material cannot be stored as a user reference",
            CommandError::InvalidProperty);
    const auto result = nexus::scene::validate_asset_reference(
        *scene_, object_id, slot, value);
    if (result.success)
        return nexus::editor::EditorCommandResult::ok(result.missing
            ? "Material UUID is unresolved; default Material fallback will be used"
            : std::string{});
    using RefError = nexus::scene::AssetReferenceError;
    CommandError category = CommandError::InvalidProperty;
    if (result.error_code == RefError::ObjectMissing)
        category = CommandError::TargetMissing;
    else if (result.error_code == RefError::ComponentMissing)
        category = CommandError::ComponentMissing;
    return nexus::editor::EditorCommandResult::failed(result.error, category);
}

nexus::editor::EditorCommandResult EditorLayer::write_material_reference(
    const GameObjectId& object_id,
    const nexus::scene::AssetReferenceSlot& slot,
    const nexus::scene::AssetReferenceValue& value) {
    if (auto valid = validate_material_reference(object_id, slot, value);
        !valid.success) return valid;
    const auto before = nexus::scene::read_asset_reference(
        *scene_, object_id, slot);
    if (!before.success || !before.value)
        return nexus::editor::EditorCommandResult::failed(
            before.error, nexus::editor::EditorCommandError::TargetMissing);
    const auto write = nexus::scene::write_asset_reference(
        *scene_, object_id, slot, value);
    if (!write.success)
        return nexus::editor::EditorCommandResult::failed(
            write.error, nexus::editor::EditorCommandError::InvalidProperty);
    if (!write.changed) return nexus::editor::EditorCommandResult::ok();

    bool missing = false;
    if (!scene_->resolve_material_reference_binding(
            object_id, slot.slot_index, &missing)) {
        // Runtime application is synchronous here; preserve transactionality
        // if the target disappeared or the slot became incompatible.
        nexus::scene::write_asset_reference(
            *scene_, object_id, slot, *before.value);
        scene_->resolve_material_reference_binding(
            object_id, slot.slot_index, nullptr);
        return nexus::editor::EditorCommandResult::failed(
            "Material binding could not be refreshed",
            nexus::editor::EditorCommandError::ComponentMissing);
    }
    NEXUS_TRACE(
        "SetMaterialReference GameObjectId='{}' Slot={} UUID='{}' Missing={}",
        object_id.value(), slot.slot_index, value.uuid, missing);
    return nexus::editor::EditorCommandResult::ok(missing
        ? "Material UUID restored as Missing Material; default fallback is active"
        : std::string{});
}

nexus::editor::EditorCommandResult EditorLayer::validate_mesh_reference(
    const GameObjectId& object_id,
    const nexus::scene::AssetReferenceSlot& slot,
    const nexus::scene::AssetReferenceValue& value) const {
    using CommandError = nexus::editor::EditorCommandError;
    if (!scene_)
        return nexus::editor::EditorCommandResult::failed(
            "Scene is unavailable", CommandError::SceneMismatch);
    if (slot.component_type != ComponentType::MeshRenderer ||
        slot.property_id != nexus::scene::ComponentPropertyId::
            MeshRendererMeshReference ||
        slot.slot_index != 0 ||
        slot.asset_type != nexus::scene::AssetReferenceType::Mesh)
        return nexus::editor::EditorCommandResult::failed(
            "Mesh slot is not supported by the current component layout",
            CommandError::InvalidProperty);
    const auto result = nexus::scene::validate_asset_reference(
        *scene_, object_id, slot, value);
    if (result.success)
        return nexus::editor::EditorCommandResult::ok(result.missing
            ? "Mesh UUID is unresolved; Missing Mesh safe state will be used"
            : std::string{});
    CommandError category = CommandError::InvalidProperty;
    if (result.error_code == nexus::scene::AssetReferenceError::ObjectMissing)
        category = CommandError::TargetMissing;
    else if (result.error_code ==
             nexus::scene::AssetReferenceError::ComponentMissing)
        category = CommandError::ComponentMissing;
    return nexus::editor::EditorCommandResult::failed(result.error, category);
}

nexus::editor::EditorCommandResult EditorLayer::write_mesh_reference(
    const GameObjectId& object_id,
    const nexus::scene::AssetReferenceSlot& slot,
    const nexus::scene::AssetReferenceValue& value) {
    if (auto valid = validate_mesh_reference(object_id, slot, value);
        !valid.success) return valid;
    const auto before = nexus::scene::read_asset_reference(
        *scene_, object_id, slot);
    if (!before.success || !before.value)
        return nexus::editor::EditorCommandResult::failed(
            before.error, nexus::editor::EditorCommandError::TargetMissing);
    const auto write = nexus::scene::write_asset_reference(
        *scene_, object_id, slot, value);
    if (!write.success)
        return nexus::editor::EditorCommandResult::failed(
            write.error, nexus::editor::EditorCommandError::InvalidProperty);
    if (!write.changed) return nexus::editor::EditorCommandResult::ok();

    const std::uint64_t request_generation =
        scene_->mesh_reference_request_generation(object_id) + 1;
    bool missing = false;
    if (!scene_->resolve_mesh_reference_binding(
            object_id, slot.slot_index, request_generation, &missing)) {
        nexus::scene::write_asset_reference(
            *scene_, object_id, slot, *before.value);
        scene_->resolve_mesh_reference_binding(
            object_id, slot.slot_index, request_generation + 1, nullptr);
        return nexus::editor::EditorCommandResult::failed(
            "Mesh binding could not be refreshed",
            nexus::editor::EditorCommandError::ComponentMissing);
    }
    NEXUS_TRACE(
        "SetMeshReference GameObjectId='{}' Slot={} UUID='{}' "
        "RequestGeneration={} Missing={}",
        object_id.value(), slot.slot_index, value.uuid,
        request_generation, missing);
    return nexus::editor::EditorCommandResult::ok(missing
        ? "Mesh UUID restored as Missing Mesh; no stale Mesh is retained"
        : std::string{});
}

nexus::editor::EditorCommandResult EditorLayer::validate_model_reference(
    const GameObjectId& object_id,
    const nexus::scene::AssetReferenceSlot& slot,
    const nexus::scene::AssetReferenceValue& value) const {
    using CommandError = nexus::editor::EditorCommandError;
    if (!scene_)
        return nexus::editor::EditorCommandResult::failed(
            "Scene is unavailable", CommandError::SceneMismatch);
    if (slot.component_type != ComponentType::Model ||
        slot.property_id != nexus::scene::ComponentPropertyId::ModelReference ||
        slot.slot_index != 0 ||
        slot.asset_type != nexus::scene::AssetReferenceType::Model)
        return nexus::editor::EditorCommandResult::failed(
            "Model slot is not supported by ModelComponent",
            CommandError::InvalidProperty);
    const auto result = nexus::scene::validate_asset_reference(
        *scene_, object_id, slot, value);
    if (result.success)
        return nexus::editor::EditorCommandResult::ok(result.missing
            ? "Model UUID is unresolved; no runtime instance will be created"
            : std::string{});
    CommandError category = CommandError::InvalidProperty;
    if (result.error_code == nexus::scene::AssetReferenceError::ObjectMissing)
        category = CommandError::TargetMissing;
    else if (result.error_code ==
             nexus::scene::AssetReferenceError::ComponentMissing)
        category = CommandError::ComponentMissing;
    return nexus::editor::EditorCommandResult::failed(result.error, category);
}

nexus::editor::EditorCommandResult EditorLayer::switch_model_reference(
    const GameObjectId& object_id,
    const nexus::scene::AssetReferenceSlot& slot,
    const nexus::scene::AssetReferenceValue& value,
    std::uint64_t* request_generation) {
    if (auto valid = validate_model_reference(object_id, slot, value);
        !valid.success) return valid;
    const auto before = nexus::scene::read_asset_reference(
        *scene_, object_id, slot);
    if (!before.success || !before.value)
        return nexus::editor::EditorCommandResult::failed(
            before.error, nexus::editor::EditorCommandError::TargetMissing);
    if (*before.value == value) {
        if (request_generation)
            *request_generation = scene_->model_runtime_generation(object_id);
        return nexus::editor::EditorCommandResult::ok();
    }
    if (!scene_->detach_model_runtime_for_reference_change(object_id))
        return nexus::editor::EditorCommandResult::failed(
            "Model runtime could not be detached",
            nexus::editor::EditorCommandError::ComponentMissing);
    const auto write = nexus::scene::write_asset_reference(
        *scene_, object_id, slot, value);
    if (!write.success) {
        nexus::scene::write_asset_reference(
            *scene_, object_id, slot, *before.value);
        scene_->queue_model_reference_runtime(object_id);
        return nexus::editor::EditorCommandResult::failed(
            write.error, nexus::editor::EditorCommandError::InvalidProperty);
    }
    const std::uint64_t generation =
        scene_->queue_model_reference_runtime(object_id);
    if (generation == 0) {
        // A failed runtime transition must not leave an unrecorded persistent
        // UUID change behind. Restore by identity and start a fresh request;
        // no prior ModelInstance or cache pointer is retained by the command.
        nexus::scene::write_asset_reference(
            *scene_, object_id, slot, *before.value);
        scene_->queue_model_reference_runtime(object_id);
        return nexus::editor::EditorCommandResult::failed(
            "Model runtime request could not be queued",
            nexus::editor::EditorCommandError::ComponentMissing);
    }
    if (request_generation) *request_generation = generation;
    NEXUS_TRACE(
        "SetModelReference GameObjectId='{}' Before='{}' After='{}' "
        "RequestGeneration={} RegistryGeneration={}",
        object_id.value(), before.value->uuid, value.uuid, generation,
        scene_->asset_manager().artifact_registry_generation());
    const bool missing = !value.empty() &&
        !scene_->asset_manager().artifact_registry().contains_uuid(value.uuid) &&
        !scene_->asset_manager().asset_registry().contains_uuid(value.uuid);
    return nexus::editor::EditorCommandResult::ok(missing
        ? "Model UUID restored as Missing Model; no fake runtime instance was created"
        : std::string{});
}

nexus::editor::EditorCommandResult EditorLayer::restore_game_object(
    const GameObjectSnapshot& snapshot) {
    if (scene_ == nullptr)
        return nexus::editor::EditorCommandResult::failed("Scene is unavailable");
    std::string error;
    if (!scene_->restore_game_object_snapshot(snapshot, &error))
        return nexus::editor::EditorCommandResult::failed(std::move(error));
    return nexus::editor::EditorCommandResult::ok();
}

nexus::editor::EditorCommandResult EditorLayer::remove_created_game_object(
    const GameObjectId& game_object_id,
    GameObjectSnapshot& removed_snapshot) {
    if (scene_ == nullptr)
        return nexus::editor::EditorCommandResult::failed("Scene is unavailable");
    auto snapshot = scene_->capture_game_object_subtree(game_object_id);
    if (!snapshot)
        return nexus::editor::EditorCommandResult::failed(
            "Created GameObject no longer exists");
    if (!scene_->remove_game_object_for_command(game_object_id))
        return nexus::editor::EditorCommandResult::failed(
            "Cannot remove created GameObject subtree");
    removed_snapshot = std::move(*snapshot);
    return nexus::editor::EditorCommandResult::ok();
}

bool EditorLayer::game_object_exists(
    const GameObjectId& game_object_id) const {
    return scene_ != nullptr && scene_->game_object(game_object_id) != nullptr;
}

void EditorLayer::select_game_object_after_command(
    const GameObjectId& game_object_id) {
    if (game_object_id.valid() && game_object_exists(game_object_id)) {
        select_game_object(game_object_id);
        reveal_hierarchy_selection();
        const auto* object = scene_->game_object(game_object_id);
        for (std::size_t depth = 0; object && depth <= scene_->game_objects().size(); ++depth) {
            const auto parent = object->parent_id();
            if (!parent.valid()) break;
            hierarchy_force_open_ids_.insert(parent);
            object = scene_->game_object(parent);
        }
    }
    else {
        selection_.clear();
        project_panel_.show_game_object_inspector();
    }
}

std::optional<nexus::scene::GameObjectSubtreeSnapshot>
EditorLayer::capture_delete_subtree(
    const GameObjectId& root_id, std::string* error) const {
    if (scene_ == nullptr) {
        if (error) *error = "Scene is unavailable";
        return std::nullopt;
    }
    return nexus::scene::capture_subtree(*scene_, root_id, error);
}

nexus::editor::EditorCommandResult EditorLayer::delete_scene_subtree(
    const GameObjectId& root_id) {
    if (scene_ == nullptr)
        return nexus::editor::EditorCommandResult::failed(
            "Scene is unavailable");
    if (!scene_->remove_game_object_for_command(root_id))
        return nexus::editor::EditorCommandResult::failed(
            "Cannot delete Scene GameObject subtree");
    return nexus::editor::EditorCommandResult::ok();
}

nexus::editor::EditorCommandResult EditorLayer::restore_delete_subtree(
    const nexus::scene::GameObjectSubtreeSnapshot& snapshot,
    const GameObjectId& parent_id,
    std::size_t sibling_index) {
    if (scene_ == nullptr)
        return nexus::editor::EditorCommandResult::failed(
            "Scene is unavailable");
    auto result = nexus::scene::restore_subtree(
        *scene_, snapshot, parent_id, sibling_index);
    return result.success
        ? nexus::editor::EditorCommandResult::ok()
        : nexus::editor::EditorCommandResult::failed(std::move(result.error));
}

bool EditorLayer::scene_game_object_exists(const GameObjectId& id) const {
    return scene_ != nullptr && scene_->game_object(id) != nullptr;
}

nexus::editor::DeleteGameObjectSelectionSnapshot
EditorLayer::capture_delete_selection() const {
    nexus::editor::DeleteGameObjectSelectionSnapshot result;
    result.selected_ids = selection_.selected_ids();
    result.primary_id = selection_.primary_id();
    if (selection_.model_node()) {
        result.model_node_object_id =
            selection_.model_node()->game_object_id;
        result.model_node_index = selection_.model_node()->node_index;
    }
    return result;
}

void EditorLayer::apply_delete_selection(
    const nexus::editor::DeleteGameObjectSelectionSnapshot& snapshot,
    bool restore) {
    selection_.clear();
    if (restore) {
        for (const GameObjectId& id : snapshot.selected_ids) {
            if (scene_game_object_exists(id))
                selection_.select(id, !selection_.empty());
        }
        if (snapshot.primary_id.valid() &&
            scene_game_object_exists(snapshot.primary_id))
            selection_.select(snapshot.primary_id,
                selection_.size() > 1);
        if (snapshot.model_node_object_id &&
            scene_game_object_exists(*snapshot.model_node_object_id))
            selection_.select_model_node(
                *snapshot.model_node_object_id,
                snapshot.model_node_index);
    } else {
        for (const GameObjectId& id : snapshot.selected_ids) {
            if (scene_game_object_exists(id))
                selection_.select(id, !selection_.empty());
        }
    }
    validate_selection();
    if (selection_.empty()) project_panel_.show_game_object_inspector();
}

void EditorLayer::mark_delete_scene_modified() {
    // Compatibility hook: EditorCommandStack owns Revision mutation.
}

void EditorLayer::trace_delete_command(
    const char* phase,
    const GameObjectId& target_id,
    std::size_t snapshot_bytes,
    std::size_t subtree_objects,
    double elapsed_milliseconds) const {
    NEXUS_TRACE(
        "DeleteGameObjectCommand phase='{}' GameObjectId='{}' "
        "SnapshotBytes={} SubtreeObjects={} ElapsedMs={:.3f}",
        phase, target_id.value(), snapshot_bytes, subtree_objects,
        elapsed_milliseconds);
}

std::optional<nexus::scene::GameObjectSubtreeSnapshot>
EditorLayer::capture_duplicate_source(
    const GameObjectId& source_id, std::string* error) const {
    if (scene_ == nullptr) {
        if (error) *error = "Scene is unavailable";
        return std::nullopt;
    }
    return nexus::scene::capture_subtree(*scene_, source_id, error);
}

std::optional<nexus::scene::ClonedGameObjectSubtreeSnapshot>
EditorLayer::clone_duplicate_source(
    const nexus::scene::GameObjectSubtreeSnapshot& source,
    std::string* error) const {
    if (scene_ == nullptr) {
        if (error) *error = "Scene is unavailable";
        return std::nullopt;
    }
    return nexus::scene::clone_subtree_snapshot(*scene_, source, error);
}

nexus::editor::EditorCommandResult EditorLayer::restore_duplicate_subtree(
    const nexus::scene::GameObjectSubtreeSnapshot& snapshot,
    const GameObjectId& parent_id, std::size_t sibling_index) {
    if (scene_ == nullptr)
        return nexus::editor::EditorCommandResult::failed(
            "Scene is unavailable");
    auto result = nexus::scene::restore_subtree(
        *scene_, snapshot, parent_id, sibling_index);
    return result.success
        ? nexus::editor::EditorCommandResult::ok()
        : nexus::editor::EditorCommandResult::failed(
            std::move(result.error),
            nexus::editor::EditorCommandError::InvalidSnapshot);
}

nexus::editor::EditorCommandResult EditorLayer::delete_duplicate_subtree(
    const GameObjectId& duplicate_root_id) {
    if (scene_ == nullptr)
        return nexus::editor::EditorCommandResult::failed(
            "Scene is unavailable");
    if (!scene_->remove_game_object_for_command(duplicate_root_id))
        return nexus::editor::EditorCommandResult::failed(
            "Duplicated GameObject no longer exists",
            nexus::editor::EditorCommandError::TargetMissing);
    return nexus::editor::EditorCommandResult::ok();
}

nexus::editor::EditorCommandResult EditorLayer::restore_prefab_instance(
    const nexus::scene::PreparedPrefabInstance& instance) {
    if (!scene_) return nexus::editor::EditorCommandResult::failed("Scene is unavailable");
    auto restored = nexus::scene::restore_subtree(*scene_, instance.snapshot,
        instance.snapshot.original_parent_id, instance.snapshot.original_sibling_index);
    if (!restored.success)
        return nexus::editor::EditorCommandResult::failed(restored.error,
            nexus::editor::EditorCommandStatus::InvalidSnapshot);
    if (!scene_->attach_prefab_instance(instance.identity, false,
            std::make_shared<nexus::scene::PrefabData>(instance.source_prefab),
            instance.source_generation)) {
        scene_->remove_game_object_for_command(instance.identity.instance_root_id);
        return nexus::editor::EditorCommandResult::failed(
            "Cannot attach Prefab instance identity", nexus::editor::EditorCommandStatus::InvalidSnapshot);
    }
    return nexus::editor::EditorCommandResult::ok();
}

nexus::editor::EditorCommandResult EditorLayer::remove_prefab_instance(
    const GameObjectId& root_id) {
    if (!scene_) return nexus::editor::EditorCommandResult::failed("Scene is unavailable");
    scene_->detach_prefab_instance(root_id);
    if (!scene_->remove_game_object_for_command(root_id))
        return nexus::editor::EditorCommandResult::failed("Prefab instance is missing",
            nexus::editor::EditorCommandStatus::TargetMissing);
    return nexus::editor::EditorCommandResult::ok();
}

bool EditorLayer::prefab_game_object_exists(const GameObjectId& id) const {
    return scene_ && scene_->game_object(id);
}

void EditorLayer::select_prefab_instance(const GameObjectId& root_id) {
    select_game_object(root_id);
}

nexus::editor::EditorCommandResult EditorLayer::apply_prefab_instance_state(
    const nexus::scene::GameObjectSubtreeSnapshot& snapshot,
    const nexus::scene::PrefabInstanceIdentity& identity,
    std::shared_ptr<const nexus::scene::PrefabData> baseline,
    std::uint64_t generation, bool unpacked) {
    if (!scene_) return nexus::editor::EditorCommandResult::failed("Scene unavailable");
    if (unpacked) { scene_->detach_prefab_instance(identity.instance_root_id); return nexus::editor::EditorCommandResult::ok(); }
    if (scene_->game_object(identity.instance_root_id)) {
        scene_->detach_prefab_instance(identity.instance_root_id);
        if (!scene_->remove_game_object_for_command(identity.instance_root_id))
            return nexus::editor::EditorCommandResult::failed("Cannot replace Prefab instance");
        auto restored=nexus::scene::restore_subtree(*scene_,snapshot,snapshot.original_parent_id,snapshot.original_sibling_index);
        if(!restored.success)return nexus::editor::EditorCommandResult::failed(restored.error);
    }
    if(!scene_->attach_prefab_instance(identity,false,std::move(baseline),generation))
        return nexus::editor::EditorCommandResult::failed("Cannot restore Prefab association");
    select_game_object(identity.instance_root_id);return nexus::editor::EditorCommandResult::ok();
}

bool EditorLayer::duplicate_game_object_exists(
    const GameObjectId& id) const {
    return scene_ != nullptr && scene_->game_object(id) != nullptr;
}

nexus::editor::DuplicateGameObjectSelectionSnapshot
EditorLayer::capture_duplicate_selection() const {
    nexus::editor::DuplicateGameObjectSelectionSnapshot result;
    result.selected_ids = selection_.selected_ids();
    result.primary_id = selection_.primary_id();
    if (selection_.model_node()) {
        result.model_node_object_id =
            selection_.model_node()->game_object_id;
        result.model_node_index = selection_.model_node()->node_index;
    }
    return result;
}

void EditorLayer::apply_duplicate_selection(
    const nexus::editor::DuplicateGameObjectSelectionSnapshot& previous,
    const GameObjectId& duplicate_root_id, bool restore_previous) {
    selection_.clear();
    if (!restore_previous) {
        if (duplicate_game_object_exists(duplicate_root_id))
            select_game_object(duplicate_root_id);
        return;
    }
    for (const GameObjectId& id : previous.selected_ids)
        if (duplicate_game_object_exists(id))
            selection_.select(id, !selection_.empty());
    if (previous.primary_id.valid() &&
        duplicate_game_object_exists(previous.primary_id))
        selection_.select(previous.primary_id, selection_.size() > 1);
    if (previous.model_node_object_id &&
        duplicate_game_object_exists(*previous.model_node_object_id))
        selection_.select_model_node(
            *previous.model_node_object_id, previous.model_node_index);
    validate_selection();
    if (selection_.empty()) project_panel_.show_game_object_inspector();
}

void EditorLayer::mark_duplicate_scene_modified() {
    // Compatibility hook: EditorCommandStack owns Revision mutation.
}

void EditorLayer::trace_duplicate_command(
    const char* phase,
    const GameObjectId& duplicate_root_id,
    std::size_t snapshot_bytes,
    std::size_t subtree_objects,
    std::size_t resource_references,
    double elapsed_milliseconds) const {
    NEXUS_TRACE(
        "DuplicateGameObjectCommand phase='{}' GameObjectId='{}' "
        "SnapshotBytes={} SubtreeObjects={} ResourceRefs={} ElapsedMs={:.3f}",
        phase, duplicate_root_id.value(), snapshot_bytes, subtree_objects,
        resource_references, elapsed_milliseconds);
}

std::optional<nexus::scene::GameObjectHierarchyLocation>
EditorLayer::query_reparent_location(const GameObjectId& id) const {
    return scene_ ? scene_->query_hierarchy_location(id) : std::nullopt;
}

std::optional<nexus::editor::ReparentGameObjectTransformState>
EditorLayer::query_reparent_transform(const GameObjectId& id) const {
    const GameObject* object = scene_ ? scene_->game_object(id) : nullptr;
    if (object == nullptr) return std::nullopt;
    nexus::editor::ReparentGameObjectTransformState state;
    if (const auto* transform = object->component<TransformComponent>()) {
        state.local = transform->local_transform();
        state.world = transform->world_transform();
        state.local_generation = transform->local_generation();
        state.world_generation = transform->world_generation();
    }
    return state;
}

std::optional<nexus::scene::GameObjectReparentPlan>
EditorLayer::can_reparent_game_object(
    const nexus::scene::GameObjectReparentRequest& request) {
    return scene_ ? scene_->can_reparent(request) : std::nullopt;
}

nexus::editor::EditorCommandResult
EditorLayer::reparent_game_object_for_command(
    const nexus::scene::GameObjectReparentRequest& request) {
    if (scene_ == nullptr)
        return nexus::editor::EditorCommandResult::failed("Scene is unavailable");
    const auto result = scene_->reparent_game_object(request);
    if (!result)
        return nexus::editor::EditorCommandResult::failed(
            "Reparent request is no longer valid",
            nexus::editor::EditorCommandError::InvalidProperty);
    scene_->notify_game_object_reparented(*result);
    // Moving a selection must not collapse a multi-selection to its last root.
    if (result->target.parent_id.valid())
        hierarchy_force_open_ids_.insert(result->target.parent_id);
    return nexus::editor::EditorCommandResult::ok();
}

nexus::editor::EditorCommandResult
EditorLayer::restore_reparent_state_for_command(
    const GameObjectId& id,
    const nexus::scene::GameObjectHierarchyLocation& location,
    const std::optional<Transform>& local_transform) {
    if (scene_ == nullptr)
        return nexus::editor::EditorCommandResult::failed("Scene is unavailable");
    GameObject* object = scene_->game_object(id);
    if (object == nullptr ||
        (location.parent_id.valid() &&
         scene_->game_object(location.parent_id) == nullptr)) {
        return nexus::editor::EditorCommandResult::failed(
            "Reparent object or Parent no longer exists",
            nexus::editor::EditorCommandError::TargetMissing);
    }
    if (local_transform &&
        object->component<TransformComponent>() == nullptr) {
        return nexus::editor::EditorCommandResult::failed(
            "Reparent TransformComponent no longer exists",
            nexus::editor::EditorCommandError::ComponentMissing);
    }
    const auto result = scene_->reparent_game_object({
        id, location.parent_id, location.sibling_index, false});
    if (!result)
        return nexus::editor::EditorCommandResult::failed(
            "Cannot restore Reparent hierarchy location",
            nexus::editor::EditorCommandError::InvalidProperty);
    if (local_transform)
        object->component<TransformComponent>()->local_transform() =
            *local_transform;
    scene_->notify_game_object_reparented(*result);
    // Undo/Redo preserve the current stable-ID selection.
    if (location.parent_id.valid())
        hierarchy_force_open_ids_.insert(location.parent_id);
    return nexus::editor::EditorCommandResult::ok();
}

void EditorLayer::trace_reparent_command(
    const char* phase,
    const GameObjectId& object_id,
    const nexus::scene::GameObjectHierarchyLocation& before,
    const nexus::scene::GameObjectHierarchyLocation& after,
    bool keep_world_transform,
    double elapsed_milliseconds) const {
    NEXUS_TRACE(
        "ReparentGameObjectCommand phase='{}' ObjectId='{}' "
        "BeforeParent='{}' BeforeIndex={} AfterParent='{}' AfterIndex={} "
        "KeepWorld={} ElapsedMs={:.3f}",
        phase, object_id.value(), before.parent_id.value(),
        before.sibling_index, after.parent_id.value(), after.sibling_index,
        keep_world_transform, elapsed_milliseconds);
}

void EditorLayer::submit_hierarchy_reparent(
    const nexus::scene::GameObjectReparentRequest& request) {
    if (!authoring_edits_allowed() || scene_ == nullptr) return;
    auto context = command_context();
    const auto result = command_stack_.execute(
        std::make_unique<nexus::editor::ReparentGameObjectCommand>(
            context.project_id, context.scene_id, context.scene_generation,
            request), context);
    if (!result.success && !result.reported &&
        result.category != nexus::editor::EditorCommandError::Cancelled) {
        NEXUS_ERROR("Reparent GameObject failed: {}", result.error);
    }
}

void EditorLayer::undo_editor_command() {
    if (!authoring_edits_allowed() || !command_stack_.can_undo() ||
        inspector_transform_transaction_.active() ||
        gizmo_transform_transaction_.active() ||
        inspector_name_transaction_.active()) return;
    auto context = command_context();
    const auto result = command_stack_.undo(context);
    if (!result.success && !result.reported)
        NEXUS_ERROR("Undo failed: {}", result.error);
}

void EditorLayer::redo_editor_command() {
    if (!authoring_edits_allowed() || !command_stack_.can_redo() ||
        inspector_transform_transaction_.active() ||
        gizmo_transform_transaction_.active() ||
        inspector_name_transaction_.active()) return;
    auto context = command_context();
    const auto result = command_stack_.redo(context);
    if (!result.success && !result.reported)
        NEXUS_ERROR("Redo failed: {}", result.error);
}

void EditorLayer::validate_selection() {
    if(hierarchy_selection_anchor_.valid() && (!scene_ || !scene_->game_object(hierarchy_selection_anchor_)))
        hierarchy_selection_anchor_={};
    if(hierarchy_reveal_id_.valid() && (!scene_ || !scene_->game_object(hierarchy_reveal_id_))) {
        hierarchy_reveal_id_={};hierarchy_reveal_node_.reset();
    }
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
            selection_.clear(); // Expired source selection must not acquire owner edit rights.
        }
    }
}

void EditorLayer::set_scene_texture(ImTextureID texture_id) {
    scene_texture_id_ = texture_id;
}

void EditorLayer::set_game_texture(ImTextureID texture_id) {
    game_texture_id_ = texture_id;
}

void EditorLayer::set_input_backend(
    nexus::input::IPlatformInputBackend* backend) noexcept {
    input_backend_ = backend;
    input_router_.reset();
    routed_input_ = input_router_.last_frame();
}

void EditorLayer::invalidate_runtime_input(
    nexus::input::RuntimeInputInvalidationReason reason) {
    if (game_view_input_.input_generation != 0)
        ++dropped_expired_input_snapshots_;
    input_router_.invalidate_runtime(reason);
    routed_input_ = input_router_.last_frame();
    game_view_input_ = {};
    ui_pointer_events_.reset();
    ui_keyboard_events_.reset();
    pending_ui_pointer_events_.clear();
    ui_left_button_suppressed_until_release_ = false;
    ui_button_presentation_.clear();
    ui_button_click_counts_.clear();
    if (scene_) scene_->clear_runtime_ui_button_presentation();
    input_ui_layout_.invalidate();
    if (input_backend_) {
        (void)input_backend_->set_cursor_locked(false);
        (void)input_backend_->set_editor_mouse_capture(false);
    }
}

void EditorLayer::use_empty_runtime_input_asset(std::string_view reason) {
    nexus::input::InputActionAsset empty;
    empty.uuid = runtime_input_asset_uuid_.empty()
        ? "runtime-empty-input" : runtime_input_asset_uuid_;
    empty.name = "Missing Input Actions";
    std::string error;
    (void)runtime_input_actions_.set_asset(std::move(empty), {}, &error);
    ++runtime_input_action_asset_generation_;
    if (runtime_input_action_asset_generation_ == 0)
        runtime_input_action_asset_generation_ = 1;
    ui_keyboard_events_.configure(runtime_input_actions_,
        runtime_input_action_asset_generation_);
    invalidate_runtime_input(
        nexus::input::RuntimeInputInvalidationReason::ProjectChanged);
    if (!runtime_input_missing_warning_emitted_) {
        runtime_input_missing_warning_emitted_ = true;
        NEXUS_WARN("Active Input Action Asset is unavailable; Runtime uses empty input. {}",
            reason);
    }
}

void EditorLayer::request_runtime_input_asset_load(
    const std::string& asset_uuid) {
    if (!scene_ || !runtime_input_asset_loader_ || asset_uuid.empty()) return;
    nexus::assets::InputActionAssetResult error;
    auto request = runtime_input_asset_loader_->begin_load(
        asset_uuid, scene_->asset_manager().asset_registry(), &error);
    if (!request) {
        runtime_input_asset_uuid_ = asset_uuid;
        use_empty_runtime_input_asset(error.message);
        return;
    }
    runtime_input_asset_uuid_ = request->asset_uuid;
    runtime_input_asset_path_ = project_context_.assets_root / request->relative_path;
    auto loader = runtime_input_asset_loader_;
    pending_runtime_input_asset_loads_.push_back({loader,
        std::async(std::launch::async,
            [loader, request = std::move(*request)]() mutable {
                return loader->load(request);
            })});
}

void EditorLayer::select_project_runtime_input_asset() {
    if (!scene_ || !runtime_input_asset_loader_) return;
    std::vector<nexus::assets::AssetRegistryEntry> candidates;
    for (const auto& entry : scene_->asset_manager().asset_registry().entries())
        if (entry.type == nexus::assets::AssetType::InputAction && !entry.missing)
            candidates.push_back(entry);
    if (candidates.empty()) {
        // Projects without an Input Action asset retain the compatibility mapping until the
        // user explicitly creates/selects an Input Action Asset.
        return;
    }
    std::sort(candidates.begin(), candidates.end(),
        [](const auto& left, const auto& right) {
            return left.relative_path.generic_string() <
                right.relative_path.generic_string();
        });
    request_runtime_input_asset_load(candidates.front().handle.uuid);
}

void EditorLayer::pump_runtime_input_asset_loads() {
    for (auto iterator = pending_runtime_input_asset_loads_.begin();
         iterator != pending_runtime_input_asset_loads_.end();) {
        if (iterator->future.wait_for(std::chrono::seconds(0)) !=
            std::future_status::ready) { ++iterator; continue; }
        auto result = iterator->future.get();
        auto loader = iterator->loader;
        iterator = pending_runtime_input_asset_loads_.erase(iterator);
        if (!loader || result.request.project_uuid != project_context_.project_uuid ||
            result.request.asset_uuid != runtime_input_asset_uuid_) {
            ++dropped_expired_input_snapshots_;
            continue;
        }
        const auto published = loader->publish(
            std::move(result), runtime_input_actions_);
        if (!published.success()) {
            if (published.error == nexus::assets::InputActionAssetError::AsyncResultExpired) {
                ++dropped_expired_input_snapshots_;
                continue;
            }
            use_empty_runtime_input_asset(published.message);
            continue;
        }
        ++runtime_input_action_asset_generation_;
        if (runtime_input_action_asset_generation_ == 0)
            runtime_input_action_asset_generation_ = 1;
        ui_keyboard_events_.configure(runtime_input_actions_,
            runtime_input_action_asset_generation_);
        runtime_input_missing_warning_emitted_ = false;
        invalidate_runtime_input(
            nexus::input::RuntimeInputInvalidationReason::ProjectChanged);
        NEXUS_TRACE("Input Action Asset published Project={} Asset={} Generation={} Maps={} Actions={} Bindings={}",
            project_context_.project_uuid, runtime_input_asset_uuid_,
            runtime_input_action_asset_generation_,
            runtime_input_actions_.active_map_count(),
            runtime_input_actions_.action_count(),
            runtime_input_actions_.resolved_binding_count());
    }
}

void EditorLayer::refresh_input_routing() {
    if (!input_backend_) {
        routed_input_ = {};
        routed_input_.input_generation = input_router_.input_generation();
        return;
    }
    const auto route_begin = std::chrono::steady_clock::now();
    auto source = input_backend_->snapshot();
    if (game_view_visible_ && game_viewport_size_.x > 1.0f &&
        game_viewport_size_.y > 1.0f) {
        const auto mouse = source.mouse_window_position();
        const float pixel_scale_x = game_texture_size_.x > 0.0f
            ? game_texture_size_.x / game_viewport_size_.x : 1.0f;
        const float pixel_scale_y = game_texture_size_.y > 0.0f
            ? game_texture_size_.y / game_viewport_size_.y : 1.0f;
        source.set_mouse_game_view_position({
            (mouse.x - game_viewport_min_.x) * pixel_scale_x,
            (mouse.y - game_viewport_min_.y) * pixel_scale_y});
    }
    nexus::input::InputRoutingFrameContext context;
    context.editor_window_valid = ImGui::GetCurrentContext() != nullptr;
    // Runtime Tick precedes ImGui NewFrame. Use the CURRENT platform pointer
    // against the last visible panel bounds too, not only last frame's hover:
    // the first wheel event after moving from Game to UI Editor must not leak.
    const auto pointer = source.mouse_window_position();
    bool over_ui_editor = ui_editor_panel_.open() && ui_editor_navigation_visible_ &&
        !scene_camera_captured_ && !input_backend_->cursor_locked() &&
        pointer.x >= ui_editor_navigation_min_.x && pointer.y >= ui_editor_navigation_min_.y &&
        pointer.x < ui_editor_navigation_max_.x && pointer.y < ui_editor_navigation_max_.y;
    if (over_ui_editor && ImGui::GetCurrentContext()) {
        ImGuiWindow* hovered = nullptr;
        ImGuiWindow* under_moving = nullptr;
        ImGui::FindHoveredWindowEx({pointer.x, pointer.y}, true, &hovered, &under_moving);
        const auto* workspace = ImGui::FindWindowByName(nexus::editor::i18n::window("UI Editor"));
        over_ui_editor = hovered && workspace && hovered->RootWindow == workspace->RootWindow;
    }
    context.editor_workspace_input_captured = ui_editor_panel_.open() && !scene_camera_captured_ &&
        !input_backend_->cursor_locked() && ui_editor_navigation_visible_ &&
        (over_ui_editor || ui_editor_navigation_focused_ || ui_editor_pan_button_ >= 0);
    context.editor_workspace_input_captured = context.editor_workspace_input_captured ||
        ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
    context.imgui_text_input_active = context.editor_window_valid &&
        ImGui::GetIO().WantTextInput;
    context.scene_view_visible = scene_view_visible_ &&
        scene_viewport_size_.x > 1.0f && scene_viewport_size_.y > 1.0f;
    context.scene_view_hovered = scene_viewport_hovered_;
    context.scene_view_focused = scene_viewport_focused_;
    context.scene_camera_captured = scene_camera_captured_;
    context.game_view_visible = game_view_visible_;
    context.game_view_focused = game_view_focused_;
    context.game_view_size_valid =
        game_viewport_size_.x > 1.0f && game_viewport_size_.y > 1.0f;
    context.play_active = play_mode_controller_.is_playing();
    context.paused = play_mode_controller_.state() ==
        nexus::editor::EditorPlayState::Paused;
    context.stepping = play_mode_controller_.state() ==
        nexus::editor::EditorPlayState::Stepping && runtime_step_requested_;
    context.cursor_locked = input_backend_->cursor_locked();
    context.play_session_generation = play_identities_.play_session_active()
        ? play_identities_.play_session_generation().value() : 0;
    routed_input_ = input_router_.route_frame(source, context);
    input_route_milliseconds_ = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - route_begin).count();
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

void EditorLayer::set_runtime_background_tasks(
    std::vector<nexus::editor::EditorTaskViewModel> tasks) {
    runtime_background_tasks_ = std::move(tasks);
}

void EditorLayer::set_status_metrics(
    nexus::editor::EditorStatusMetrics metrics) {
    status_metrics_ = metrics;
}

void EditorLayer::set_asset_preview_bridge(
    EditorProjectPanel::AssetPreviewQuery query,
    EditorProjectPanel::AssetPreviewTextureResolver texture_resolver,
    std::uint64_t project_lifecycle_operation_token) {
    // The query route is now application-owned; external integration may only
    // provide renderer-owned Handle resolution, not bypass the service.
    (void)query;
    (void)project_lifecycle_operation_token;
    asset_preview_texture_resolver_ = std::move(texture_resolver);
    bind_asset_preview_session();
}

void EditorLayer::bind_asset_preview_session() {
    project_panel_.set_asset_preview_bridge(
        [this](nexus::editor::preview::AssetPreviewRequest request) {
            if (asset_preview_project_closing_ || (project_lifecycle_ &&
                project_lifecycle_->state() != nexus::editor::EditorProjectState::Loaded)) {
                nexus::editor::preview::AssetPreviewQueryResult result;
                result.state = nexus::editor::preview::AssetPreviewState::Cancelled;
                return result;
            }
            return asset_preview_session_.query(std::move(request));
        }, asset_preview_texture_resolver_, asset_preview_session_.token(),
        [this](nexus::editor::preview::AssetPreviewRequest request) {
            if (asset_preview_project_closing_ || !asset_preview_session_.service())
                return nexus::editor::preview::AssetPreviewQueryResult{};
            return asset_preview_session_.service()->peek_cached(request.key);
        });
}

void EditorLayer::synchronize_asset_preview_session() {
    const bool loaded = !asset_preview_project_closing_ && scene_ &&
        !project_context_.project_uuid.empty() && (!project_lifecycle_ ||
        project_lifecycle_->state() == nexus::editor::EditorProjectState::Loaded);
    if (!loaded) {
        if (asset_preview_session_.service()) {
            asset_preview_session_.close();
            bind_asset_preview_session();
            NEXUS_TRACE("AssetPreview application session closed before project systems release");
        }
        return;
    }
    const auto token = project_lifecycle_ ? project_lifecycle_->operation_token() : 1;
    if (!asset_preview_session_.service() ||
        asset_preview_session_.project_uuid() != project_context_.project_uuid ||
        asset_preview_session_.token() != token) {
        asset_preview_session_.open(project_context_.project_uuid, token,
            nexus::editor::preview::create_project_preview_registry(scene_->asset_manager()));
        bind_asset_preview_session();
        NEXUS_TRACE("AssetPreview application session opened Project='{}' Token={} Providers=Texture,Material,Model TextureGPU=Connected",
            project_context_.project_uuid, token);
    }
    // Consume CPU results now, but submit GPU work after this frame's UI camera input.
    asset_preview_session_.begin_frame();
    if (asset_preview_session_.frame_count() % 120 == 0) {
        const auto stats = asset_preview_session_.service()->stats();
        NEXUS_TRACE("AssetPreview CacheHit={} CacheMiss={} CpuBytes={} GpuBytes={} Queued={} InFlight={} Evicted={} ReadyForGpu={}",
            stats.preview_cache_hit, stats.preview_cache_miss, stats.preview_cpu_bytes,
            stats.preview_gpu_bytes, stats.queued, stats.preview_in_flight,
            stats.evicted_entries, stats.ready_for_gpu);
    }
}

void EditorLayer::draw() {
    project_panel_.set_model_drag_scene_generation(command_scene_generation_);
    project_panel_.set_hierarchy_drag_scope(current_command_scope());
    pump_player_build();
    pump_runtime_input_asset_loads();
    synchronize_asset_preview_session();
    ++input_trace_frame_;
    if (input_trace_frame_ % 120 == 0) {
        NEXUS_TRACE(
            "InputStats InputDevicePollMs={} InputRouteMs={} "
            "InputActionResolveMs={} ActiveActionMapCount={} "
            "ActiveActionCount={} ResolvedBindingCount={} SnapshotBytes={} "
            "DroppedExpiredSnapshotCount={}",
            input_backend_ ? input_backend_->last_poll_milliseconds() : 0.0,
            input_route_milliseconds_, input_action_resolve_milliseconds_,
            runtime_input_actions_.active_map_count(),
            runtime_input_actions_.action_count(),
            runtime_input_actions_.resolved_binding_count(),
            input_snapshot_bytes_, dropped_expired_input_snapshots_);
    }
    process_deferred_play_restore();
    ++command_history_trace_frame_;
    const auto history = command_stack_.statistics();
    if (history.state_generation != command_history_traced_generation_ ||
        command_history_trace_frame_ % 120 == 0) {
        NEXUS_TRACE(
            "EditorCommandHistory UndoCount={} RedoCount={} MergedCount={} "
            "DroppedCount={} SnapshotBytes={}",
            history.undo_count, history.redo_count, history.merged_count,
            history.dropped_count, history.snapshot_bytes);
        command_history_traced_generation_ = history.state_generation;
    }
    synchronize_project_lifecycle();
    pump_scene_load_request();
    project_panel_.set_model_drag_scene_generation(command_scene_generation_);
    project_panel_.set_hierarchy_drag_scope(current_command_scope());
    reconcile_active_edit_session();
    refresh_input_routing();
    process_scene_shortcuts();
    project_panel_.update_script_refresh(!ImGui::GetIO().AppFocusLost, play_mode_controller_.is_playing());
    draw_main_menu_bar();
    draw_new_scene_dialog();
    draw_unsaved_scene_dialog();
    draw_dockspace();
    draw_toolbar();
    draw_ui_editor();
    draw_viewport();
    draw_game_view();
    refresh_input_routing();
    draw_hierarchy();
    draw_inspector();
    draw_project();
    commit_model_instance_drop();
    draw_input_actions_editor();
    draw_build_settings();
    if(auto* service=asset_preview_session_.service();service && asset_preview_gpu_consumer_)
        for(auto& result:service->take_ready_for_gpu(64))asset_preview_gpu_consumer_(std::move(result));
    draw_console();
    draw_project_diagnostics();
    task_history_.update(background_tasks());
    const auto& tasks = task_history_.tasks();
    background_tasks_panel_.draw(
        &background_tasks_open_, tasks,
        [this](const std::string& task_id) {
            if (task_id.starts_with("player-build:")) player_build_.cancel();
            else project_panel_.cancel_background_task(task_id);
        },
        [this](const std::string& uuid) {
            project_panel_.locate_asset(uuid);
        },
        [this]() { open_trace_log_directory(); });
    auto script_feedback = project_panel_.script_feedback();
    if (!script_play_block_reason_.empty()) {
        if (script_feedback.busy && script_feedback.detail.empty()) {
            script_feedback.detail = script_play_block_reason_;
        } else if (!script_feedback.busy && !script_feedback.failed && script_feedback.current) {
            script_feedback.label = "C# checked - click Play again";
            script_feedback.retry_play = true;
        }
    }
    nexus::editor::EditorBackgroundTasksPanel::OpenLogCallback open_script;
    for (const auto& diagnostic : project_panel_.script_compile_diagnostics()) {
        if (diagnostic.path.empty() && diagnostic.asset_uuid.empty()) continue;
        open_script = [this, diagnostic]() {
            const auto result = project_panel_.open_script_source(diagnostic.asset_uuid, diagnostic.path);
            if (!result.success) NEXUS_WARN("Cannot open script source: {}", result.message);
        };
        if (diagnostic.severity != "Warning") break;
    }
    background_tasks_panel_.draw_status_bar(
        tasks, status_metrics_, task_history_.recent_error(),
        &background_tasks_open_, script_feedback,
        [this]() { console_.reveal_script_errors(); }, open_script);
}

bool EditorLayer::update_play_runtime(float delta_time) {
    using namespace nexus::editor;
    if (!scene_ || !runtime_behavior_world_ || !physics_runtime_session_ ||
        !runtime_behavior_world_->initialized()) return false;

    const EditorPlayState state = play_mode_controller_.state();
    if (state == EditorPlayState::Paused ||
        state == EditorPlayState::ExitingPlay ||
        state == EditorPlayState::RestoreFailed ||
        state == EditorPlayState::Edit) return false;
    if (state != EditorPlayState::Playing &&
        state != EditorPlayState::Stepping) return false;
    if (state == EditorPlayState::Stepping && !runtime_step_requested_)
        return false;

    nexus::physics::PhysicsScriptAccess physics_access(*scene_, *physics_runtime_session_);
    runtime_behavior_world_->set_physics_provider(&physics_access);
    struct PhysicsProviderReset {
        nexus::runtime::RuntimeBehaviorWorld& world;
        ~PhysicsProviderReset() { world.set_physics_provider(nullptr); }
    } physics_provider_reset{*runtime_behavior_world_};

    if (physics_scene_bridge_)
        physics_scene_bridge_->restore_authoritative_render_pose(*scene_);

    runtime_behavior_world_->set_error_pause_enabled(
        console_.error_pause_enabled());

    const float fixed_delta = runtime_fixed_clock_.fixed_delta();
    const auto play = play_identities_.play_session_generation();
    const auto epoch = play_identities_.runtime_epoch();
    auto check = [](const nexus::runtime::RuntimeBehaviorWorldResult& result,
                    const char* phase) {
        if (!result.success())
            NEXUS_ERROR("Runtime Behavior {} failed: {}", phase,
                result.diagnostic);
        return result.success();
    };
    if (!check(runtime_behavior_world_->begin_frame(
            *scene_, runtime_behavior_registry_, play, epoch), "BeginFrame"))
        return false;
    if (!pending_ui_pointer_events_.empty()) {
        check(runtime_behavior_world_->dispatch_ui_pointer_events(
            *scene_, pending_ui_pointer_events_), "UIPointerEvents");
        pending_ui_pointer_events_.clear();
    }

    const bool stepping = state == EditorPlayState::Stepping;
    const float frame_delta = stepping
        ? fixed_delta
        : std::clamp(delta_time, 0.0f, 0.25f);
    const std::uint32_t fixed_updates = stepping
        ? runtime_fixed_clock_.consume_step()
        : runtime_fixed_clock_.consume_frame(frame_delta);
    const double dropped_seconds = runtime_fixed_clock_.take_dropped_seconds();
    physics_dropped_trace_seconds_ += dropped_seconds;
    if (dropped_seconds > 0.0)
        physics_dropped_substeps_ += static_cast<std::uint64_t>(
            std::ceil(dropped_seconds / static_cast<double>(fixed_delta)));
    if (++physics_drop_trace_frames_ >= 120) {
        if (physics_dropped_trace_seconds_ > 0.0)
            NEXUS_TRACE("Physics fixed-step backlog dropped {:.6f}s over 120 frames",
                physics_dropped_trace_seconds_);
        if (physics_runtime_session_ && physics_runtime_session_->world().status() ==
                nexus::physics::PhysicsWorldStatus::Ready) {
            const auto counts = physics_runtime_session_->world().debug_counters();
            NEXUS_TRACE("PhysicsBodyCount={} StaticBody={} DynamicBody={} "
                "KinematicBody={} ActiveDynamicBody={} SleepingBody={} "
                "PhysicsStepCount={} PhysicsStepMs={:.3f} "
                "TransformWritebackCount={} ContactPairCount={} ContactEventCount={} "
                "CreatedBody={} RetiredBody={} DroppedExpiredEvent={} "
                "DroppedSubstep={}",
                counts.total, counts.static_count, counts.dynamic_count,
                counts.kinematic_count,
                physics_scene_bridge_ ? physics_scene_bridge_->last_active_dynamic_count() : 0,
                counts.sleeping_count, physics_runtime_session_->completed_steps(),
                physics_step_milliseconds_,
                physics_scene_bridge_ ? physics_scene_bridge_->last_transform_writeback_count() : 0,
                counts.contact_pair_count, physics_contact_event_count_,
                physics_scene_bridge_ ? physics_scene_bridge_->created_body_count() : 0,
                physics_scene_bridge_ ? physics_scene_bridge_->retired_body_count() : 0,
                runtime_behavior_world_ ?
                    runtime_behavior_world_->statistics().dropped_expired_physics_events : 0,
                physics_dropped_substeps_);
        }
        physics_drop_trace_frames_ = 0;
        physics_dropped_trace_seconds_ = 0.0;
    }
    for (std::uint32_t index = 0; index < fixed_updates; ++index) {
        // begin_frame() submitted last frame's safe Runtime Mutations.
        // FixedUpdate may enqueue physics commands; session flushes them before Jolt step.
        check(runtime_behavior_world_->fixed_update(
            play, epoch, fixed_delta), "FixedUpdate");
        if (physics_scene_bridge_) {
            const auto sync = physics_scene_bridge_->reconcile(
                *scene_, *physics_runtime_session_);
            if (!sync.success()) {
                NEXUS_ERROR("Runtime Physics Scene sync failed: {}", sync.diagnostic);
                return false;
            }
        }
        const auto physics_step_begin = std::chrono::steady_clock::now();
        const auto physics_result = physics_runtime_session_->fixed_step(
            physics_runtime_session_->scope(),
            physics_runtime_session_->generation(), fixed_delta);
        physics_step_milliseconds_ = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - physics_step_begin).count();
        if (!physics_result.success()) {
            NEXUS_ERROR("Runtime Physics fixed step failed: {}",
                physics_result.diagnostic);
            return false;
        }
        if (physics_scene_bridge_) {
            const auto sync = physics_scene_bridge_->write_back_dynamic(
                *scene_, *physics_runtime_session_);
            if (!sync.success()) {
                NEXUS_ERROR("Runtime Physics pose write-back failed: {}", sync.diagnostic);
                return false;
            }
        }
        const auto contact_events = physics_runtime_session_->take_contact_events(
            physics_runtime_session_->scope(), physics_runtime_session_->generation());
        physics_contact_event_count_ += contact_events.size();
        if (physics_debug_draw_enabled_ && physics_debug_contacts_enabled_) {
            physics_debug_contacts_.assign(contact_events.begin(),
                contact_events.begin() + std::min<std::size_t>(contact_events.size(), 64));
        }
        if (!contact_events.empty()) {
            check(runtime_behavior_world_->dispatch_physics_events(*scene_,
                contact_events, physics_runtime_session_->generation()),
                "PhysicsEvents");
        }
    }
    check(runtime_behavior_world_->update(
        play, epoch, frame_delta), "Update");

    if (stepping)
        scene_->step_runtime(fixed_delta);
    else
        scene_->update(frame_delta);

    check(runtime_behavior_world_->late_update(
        play, epoch, frame_delta), "LateUpdate");
    check(runtime_behavior_world_->end_frame(
        *scene_, runtime_behavior_registry_), "EndFrame");
    if (!stepping && physics_scene_bridge_)
        physics_scene_bridge_->apply_render_interpolation(*scene_,
            static_cast<float>(runtime_fixed_clock_.accumulator() / fixed_delta));
    if (runtime_behavior_world_->consume_error_pause_request() &&
        play_mode_controller_.state() == EditorPlayState::Playing &&
        scene_->pause_runtime() &&
        play_mode_controller_.request_pause().success()) {
        play_mode_paused_ = true;
        ui_pointer_events_.reset();
        pending_ui_pointer_events_.clear();
        ui_button_presentation_.clear();
        if (scene_) scene_->clear_runtime_ui_button_presentation();
        runtime_fixed_clock_.reset();
        if (physics_scene_bridge_)
            physics_scene_bridge_->restore_authoritative_render_pose(*scene_);
        NEXUS_TRACE("Runtime Error Pause entered after safe frame boundary");
    }
    if (stepping) {
        runtime_step_requested_ = false;
        (void)play_mode_controller_.complete_step();
    }
    return true;
}

uint64_t EditorLayer::scene_state_fingerprint() const {
    if (scene_ == nullptr) return 0;
    uint64_t result = 1469598103934665603ull;
    const auto combine = [&result](const auto& value) {
        const uint64_t hash = static_cast<uint64_t>(
            std::hash<std::decay_t<decltype(value)>>{}(value));
        result ^= hash + 0x9e3779b97f4a7c15ull +
            (result << 6) + (result >> 2);
    };
    const auto combine_vec3 = [&combine](const glm::vec3& value) {
        combine(value.x); combine(value.y); combine(value.z);
    };
    const auto combine_quat = [&combine](const glm::quat& value) {
        combine(value.x); combine(value.y);
        combine(value.z); combine(value.w);
    };
    combine(scene_->game_objects().size());
    for (const std::unique_ptr<GameObject>& object : scene_->game_objects()) {
        if (!object) continue;
        combine(object->layer());
        combine(object->id().value());
        combine(object->name());
        combine(object->active());
        combine(object->parent_id().value());
        combine(object->component_count());
        if (const auto* transform = object->component<TransformComponent>()) {
            const Transform& local = transform->local_transform();
            combine_vec3(local.position);
            combine_quat(local.rotation);
            combine_vec3(local.scale);
        }
        if (const auto* renderer = object->component<MeshRendererComponent>()) {
            combine(renderer->mesh().handle.uuid);
            combine(renderer->material_ref().handle.uuid);
            combine_vec3(renderer->material().base_color);
            combine(renderer->material().roughness);
            combine(renderer->material().metallic);
            combine(renderer->material().texture_slot);
        }
        if (const auto* model = object->component<ModelComponent>())
            combine(model->model_ref().uuid);
        if (const auto* camera = object->component<CameraComponent>()) {
            combine(camera->field_of_view_degrees());
            combine(camera->near_plane());
            combine(camera->far_plane());
        }
        if (const auto* light =
                object->component<DirectionalLightComponent>()) {
            combine_vec3(light->color());
            combine(light->intensity());
            combine(light->cast_shadows());
            combine(light->shadow_strength());
            combine(light->shadow_bias());
            combine(light->shadow_normal_bias());
            combine(light->shadow_distance());
            combine(light->shadow_resolution());
        }
    }
    return result;
}

void EditorLayer::mark_scene_saved() {
    scene_revision_.mark_saved();
    if (scene_ != nullptr) scene_->acknowledge_save_migration();
    scene_document_.mark_saved(scene_state_fingerprint());
    command_stack_.break_merge_chain();
}

void EditorLayer::record_external_scene_mutation(const char* reason) {
    if (!authoring_edits_allowed()) {
        NEXUS_TRACE(
            "Runtime-derived mutation ignored by SceneRevisionState Reason='{}'",
            reason ? reason : "Unknown");
        return;
    }
    if (scene_ == nullptr) return;
    const auto before = scene_revision_.current_state_id();
    const auto after = scene_revision_.record_external_mutation();
    command_stack_.break_merge_chain();
    const auto scope = current_command_scope();
    NEXUS_TRACE(
        "Scene external mutation Reason='{}' ProjectUuid='{}' "
        "SceneIdentity='{}' SceneGeneration={} BeforeStateId={} "
        "AfterStateId={}",
        reason ? reason : "Unspecified", scope.project_uuid,
        scope.scene_identity, scope.scene_generation, before, after);
}

void EditorLayer::remember_current_scene() {
    if (scene_document_.path().empty()) return;
    std::string error;
    if (!nexus::editor::EditorSceneSession::update_current_scene(
            project_context_, scene_document_.path(), error)) {
        NEXUS_WARN(
            "Cannot remember current Scene '{}': {}",
            scene_document_.path().string(), error);
    }
}

bool EditorLayer::scene_modified() const {
    return scene_ != nullptr && scene_revision_.is_modified();
}

void EditorLayer::detach_missing_current_scene_file() {
    if (scene_document_.path().empty()) return;
    const std::filesystem::path missing_path = scene_document_.path();
    if (!scene_document_.apply_delete(missing_path)) return;
    record_external_scene_mutation("CurrentSceneSourceDeleted");
    std::string session_error;
    if (!nexus::editor::EditorSceneSession::clear_from(
            project_context_.editor_session_path(), session_error)) {
        NEXUS_WARN("Cannot clear last Scene session: {}", session_error);
    }
    NEXUS_WARN(
        "Current Scene file was removed: '{}'; in-memory Scene was "
        "preserved as Unsaved",
        missing_path.string());
}

void EditorLayer::handle_project_scene_event(
    const ProjectAssetEvent& event) {
    if (event.type == ProjectAssetEventType::Moved) {
        if (!scene_document_.apply_move(
                event.path, event.destination)) return;
        remember_current_scene();
        NEXUS_INFO(
            "Current Scene path synchronized after Project move: '{}'",
            scene_document_.path().string());
    } else if (event.type == ProjectAssetEventType::Deleted &&
               scene_document_.apply_delete(event.path)) {
        record_external_scene_mutation("CurrentSceneSourceDeleted");
        std::string session_error;
        nexus::editor::EditorSceneSession::clear_from(
            project_context_.editor_session_path(), session_error);
        NEXUS_WARN(
            "Current Scene file was removed: '{}'; in-memory Scene was "
            "preserved as Unsaved",
            event.path.string());
    }
}

bool EditorLayer::request_close() {
    if (input_actions_editor_.dirty()) {
        input_actions_close_requested_ = true;
        input_actions_editor_open_ = true;
        input_actions_close_for_editor_ = true;
        return false;
    }
    if (project_lifecycle_ != nullptr) {
        std::string error;
        if (!project_lifecycle_->begin_close(&error)) {
            NEXUS_ERROR("Cannot begin Project close: {}", error);
            return false;
        }
    }
    if (!scene_modified()) return true;
    pending_scene_action_ = PendingSceneAction::Close;
    unsaved_scene_popup_requested_ = true;
    return false;
}

bool EditorLayer::take_close_confirmed() {
    return std::exchange(close_confirmed_, false);
}

void EditorLayer::begin_project_close() {
    if(!hierarchy_session_closing_) {
        hierarchy_close_observation_=hierarchy_observation_;
        hierarchy_session_closing_=true;
    }
    const auto placements = ui_editor_workspace_.capture();
    if (!placements.empty()) {
        ui_editor_pending_positions_ = placements;
        ui_editor_pending_scene_ = scene_document_.path();
        ui_editor_pending_project_ = project_context_.project_uuid;
    }
    ui_editor_panel_.clear_scene();
    ui_editor_workspace_ = {};
    ui_editor_canvas_previews_.clear(); ui_editor_preview_versions_.clear();
    ui_editor_canvas_drag_ = {}; ui_editor_source_generation_ = 0;
    ui_editor_viewport_.reset(); ui_editor_viewport_canvas_ = {}; ui_editor_pan_button_ = -1; ui_editor_navigation_visible_ = false;
    ui_editor_preview_.clear();
    ui_editor_fonts_.clear();
    player_build_.project_closed();
    build_settings_model_.project_closed();
    build_settings_open_ = false;
    invalidate_runtime_input(nexus::input::RuntimeInputInvalidationReason::ProjectChanged);
    if (runtime_input_asset_loader_)
        runtime_input_asset_loader_->invalidate_project();
    runtime_input_asset_uuid_.clear();
    runtime_input_asset_path_.clear();
    if (project_lifecycle_) project_lifecycle_->begin_script_close();
    project_panel_.begin_project_close();
    hide_inspector_asset_preview();
    asset_preview_project_closing_ = true;
    asset_preview_session_.close();
    bind_asset_preview_session();
    if (play_mode_controller_.is_playing())
        (void)begin_stop_play_mode();
    if (play_mode_controller_.state() ==
        nexus::editor::EditorPlayState::ExitingPlay)
        process_deferred_play_restore();
    if (runtime_behavior_world_) {
        if (scene_) (void)runtime_behavior_world_->stop(*scene_);
        runtime_behavior_world_.reset();
    }
    physics_scene_bridge_.reset();
    if (physics_runtime_session_) {
        (void)physics_runtime_session_->shutdown();
        physics_runtime_session_.reset();
    }
    if (edit_session_.active()) {
        auto context = command_context();
        const auto result = edit_session_.cancel_edit(context);
        if (!result.success)
            NEXUS_TRACE(
                "EditSession cancellation during Project close failed: {}",
                result.error);
    }
    cancel_active_component_property_transaction();
    scene_load_requests_.invalidate();
    pending_scene_load_.reset();
    command_stack_.clear();
    command_stack_.invalidate_command_scope();
    pending_scene_restore_notification_.reset();
    const std::size_t released_play_snapshot_bytes =
        play_session_snapshot_
            ? nexus::scene::estimate_snapshot_bytes(
                  play_session_snapshot_->authoring_scene)
            : 0;
    play_session_snapshot_.reset();
    NEXUS_TRACE(
        "Editor Project close Play cleanup State='{}' "
        "ReleasedSnapshotBytes={} SceneLoadGeneration={}",
        nexus::editor::EditorPlayModeController::state_name(
            play_mode_controller_.state()),
        released_play_snapshot_bytes, scene_load_requests_.generation());
    if (project_lifecycle_) {
        const auto released = project_lifecycle_->release_script_services();
        project_panel_.detach_script_compilation_service_after_close(
            released.success, released.diagnostic);
        if (!released.success)
            NEXUS_ERROR(
                "Project Script shutdown retained safe state: {}",
                released.diagnostic);
    }
}

void EditorLayer::process_scene_shortcuts() {
    if (!authoring_edits_allowed()) return;
    const auto& editor_input = routed_input_.editor;
    const bool control =
        editor_input.key_down(nexus::input::NexusKey::LeftControl) ||
        editor_input.key_down(nexus::input::NexusKey::RightControl);
    const bool shift =
        editor_input.key_down(nexus::input::NexusKey::LeftShift) ||
        editor_input.key_down(nexus::input::NexusKey::RightShift);
    const auto pressed = [&editor_input](nexus::input::NexusKey key) {
        return editor_input.key_phase(key) == nexus::input::InputButtonPhase::Pressed;
    };
    if (input_actions_editor_focused_) {
        if (control && pressed(nexus::input::NexusKey::S) &&
            input_actions_editor_.open()) {
            std::string error;
            if (!input_actions_editor_.save(&error))
                input_actions_editor_error_ = std::move(error);
        }
        // Input Asset edits are an independent disk transaction. Scene
        // Undo/Redo and Scene file shortcuts never consume its focused keys.
        return;
    }
    const bool text_session_active = edit_session_.active() &&
        edit_session_.descriptor().before_value.type() == typeid(std::string);
    if (!routed_input_.editor_shortcuts_allowed ||
        !nexus::editor::should_route_scene_shortcuts(
            control, false, text_session_active,
            inspector_add_component_popup_open_)) return;

    if (pressed(nexus::input::NexusKey::Z)) {
        if (shift)
            redo_editor_command();
        else
            undo_editor_command();
        return;
    }
    if (pressed(nexus::input::NexusKey::Y)) {
        redo_editor_command();
        return;
    }

    if (pressed(nexus::input::NexusKey::N)) {
        request_new_scene();
        return;
    }
    if (pressed(nexus::input::NexusKey::O)) {
        open_scene_dialog();
        return;
    }
    if (pressed(nexus::input::NexusKey::S)) {
        if (shift)
            save_scene_as();
        else
            save_current_scene();
    }
}

bool EditorLayer::start_player_build(bool run_after_build) {
    namespace fs = std::filesystem;
    if (!scene_ || !project_context_.valid() || !build_settings_model_.loaded() ||
        !authoring_edits_allowed() || player_build_.active()) return false;
    const auto output = nexus::core::path_from_utf8(player_build_output_path_.data());
    if (!output.is_absolute()) {
        NEXUS_ERROR("Player Build requires an absolute output directory.");
        return false;
    }
    // Only installed Player inputs are used. Never infer resources from the
    // current directory or copy the Project tree on the UI thread.
    const auto install = editor_context_.installation_root;
    const auto config = install.filename();
    const auto sibling = install.parent_path() / "Player" / config;
    const auto direct = install / "Player";
    const auto player_root = fs::is_regular_file(sibling / "NexusPlayer.exe") ? sibling : direct;
    if (!fs::is_regular_file(player_root / "NexusPlayer.exe")) {
        NEXUS_ERROR("Player Build cannot find an installed NexusPlayer beside this Editor. Build or install NexusPlayer first.");
        return false;
    }
    nexus::build::PlayerBuildRequest request;
    auto& data = request.data;
    auto& dependencies = data.dependency_request;
    dependencies.project = project_context_;
    dependencies.settings = build_settings_model_.settings();
    auto& manager = scene_->asset_manager();
    dependencies.asset_registry = manager.asset_registry();
    dependencies.artifact_registry = manager.artifact_registry();
    for (const auto& [uuid, entry] : manager.persistent_artifact_registry().entries())
        dependencies.artifact_dependencies.push_back(entry);
    if (!runtime_input_asset_uuid_.empty())
        dependencies.input_action_asset_uuids.push_back(runtime_input_asset_uuid_);
    data.scripts = project_panel_.script_compilation_snapshot();
    data.project_generation = data.scripts.available ? data.scripts.project_generation :
        (project_lifecycle_ ? project_lifecycle_->operation_token() : 1);
    const auto compile_state = project_panel_.script_compile_state();
    data.script_compile_pending = compile_state == nexus::editor::ScriptCompileJobState::Queued ||
        compile_state == nexus::editor::ScriptCompileJobState::CollectingSources ||
        compile_state == nexus::editor::ScriptCompileJobState::Compiling ||
        compile_state == nexus::editor::ScriptCompileJobState::Publishing;
    data.output_directory = output;
    data.editor_installation_root = install;
    data.hub_installation_root = install.parent_path() / "Hub";
    data.runtime_input_roots.push_back(player_root);
    const auto data_root = player_root / "Data";
    for (const auto* name : {"mesh.vert.spv", "mesh.frag.spv", "procedural_sky.vert.spv",
            "procedural_sky.frag.spv", "grid.vert.spv", "grid.frag.spv",
            "runtime_ui_rect.vert.spv", "runtime_ui_rect.frag.spv",
            "runtime_ui_text.vert.spv", "runtime_ui_text.frag.spv",
            "runtime_ui_texture.vert.spv", "runtime_ui_texture.frag.spv",
            "shadow_depth.vert.spv", "hiz_build.comp.spv", "occlusion_cull.comp.spv",
            "player_present.vert.spv", "player_present.frag.spv"})
        data.runtime_files.push_back({data_root / "Shaders" / name, fs::path("Shaders") / name});
    data.runtime_files.push_back({data_root / "Fonts" / "Inter-Regular.otf", "Fonts/Inter-Regular.otf"});
    for (const auto* name : {"Inter-OFL.txt", "dotnet-LICENSE.txt", "dotnet-ThirdPartyNotices.txt",
            "glfw3.txt", "spdlog.txt", "fmt.txt", "vulkan-loader.txt", "Jolt-MIT.txt"})
        data.runtime_files.push_back({data_root / "Licenses" / name, fs::path("Licenses") / name});
    request.player_file_roots.push_back(player_root);
    for (const auto* name : {"NexusPlayer.exe", "glfw3.dll", "vulkan-1.dll", "nethost.dll",
            "spdlogd.dll", "spdlog.dll", "fmtd.dll", "fmt.dll"}) {
        const auto source = player_root / name;
        if (fs::is_regular_file(source)) request.player_files.push_back({source, name});
    }
    // All Player packages carry their private managed host/runtime; expansion
    // and copying remain on the PlayerBuildService worker.
    {
        const auto managed = editor_context_.managed_assemblies_root;
        const auto dotnet = editor_context_.dotnet_root;
        data.runtime_input_roots.push_back(managed);
        data.runtime_input_roots.push_back(dotnet);
        for (const auto* name : {"Nexus.ScriptCore.dll", "Nexus.ScriptHost.dll",
                "Nexus.ScriptHost.runtimeconfig.json"})
            data.runtime_files.push_back({managed / name, fs::path("Managed") / name});
        if (fs::is_regular_file(managed / "Nexus.ScriptHost.deps.json"))
            data.runtime_files.push_back({managed / "Nexus.ScriptHost.deps.json",
                "Managed/Nexus.ScriptHost.deps.json"});
        const auto installed_runtime_version = editor_context_.hostfxr_path.parent_path().filename();
        data.dotnet_runtime_version = nexus::core::path_to_utf8(installed_runtime_version);
        request.runtime_directories.push_back({dotnet / "host" / "fxr" / installed_runtime_version,
            fs::path("DotNet/host/fxr") / installed_runtime_version});
        request.runtime_directories.push_back({dotnet / "shared" / "Microsoft.NETCore.App" / installed_runtime_version,
            fs::path("DotNet/shared/Microsoft.NETCore.App") / installed_runtime_version});
        for (const auto& entry : dependencies.asset_registry.entries())
            if (entry.type == nexus::assets::AssetType::CSharpScript && !entry.missing) {
                const auto assembly_uuid = "script-assembly:" + project_context_.project_uuid;
                dependencies.script_assembly_dependencies.emplace(entry.handle.uuid, assembly_uuid);
                dependencies.published_script_assemblies[assembly_uuid] =
                    data.scripts.assembly_path.filename();
            }
    }
    if (!player_build_.start(std::move(request), run_after_build)) {
        NEXUS_ERROR("Player Build is already running or its previous result is still settling.");
        return false;
    }
    NEXUS_INFO("Player Build started for Project '{}'.", project_context_.project_name);
    return true;
}

bool EditorLayer::launch_built_player(const std::filesystem::path& output_directory) {
    // The worker has verified every Manifest file and native input checksum
    // before atomic publication. Do not hash a multi-gigabyte package on UI.
    if (!std::filesystem::is_regular_file(output_directory / "NexusPlayer.exe")) {
        NEXUS_ERROR("Build & Run rejected: published NexusPlayer.exe is missing.");
        return false;
    }
#ifdef _WIN32
    const auto executable = output_directory / "NexusPlayer.exe";
    std::wstring command = L"\"" + executable.wstring() + L"\" --build-output \"" + output_directory.wstring() + L"\"";
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, FALSE,
            0, nullptr, output_directory.c_str(), &startup, &process)) {
        NEXUS_ERROR("Build succeeded, but NexusPlayer could not start (Windows error {}).", GetLastError());
        return false;
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
#else
    return false;
#endif
}

void EditorLayer::pump_player_build() {
    auto completed = player_build_.poll(project_context_.project_uuid);
    if (!completed || completed->result.status == nexus::build::PlayerBuildStatus::AsyncResultExpired) return;
    const auto& result = completed->result;
    if (result.success()) {
        NEXUS_INFO("Player Build completed: '{}'", nexus::core::path_to_utf8(result.output_directory));
        if (completed->run_requested) (void)launch_built_player(result.output_directory);
    } else if (result.status == nexus::build::PlayerBuildStatus::Cancelled) {
        NEXUS_INFO("Player Build cancelled.");
    } else {
        NEXUS_ERROR("Player Build failed at {}: {}", nexus::editor::player_build_stage_name(result.failure_stage), result.message);
        NEXUS_TRACE("Player Build failure: Project='{}' Generation={} Path='{}' Detail='{}'",
            result.project_uuid, result.build_generation, nexus::core::path_to_utf8(result.error_path), result.message);
    }
}

void EditorLayer::draw_build_settings() {
    if (!build_settings_open_ || !scene_) return;
    if (project_lifecycle_ && project_lifecycle_->state() !=
            nexus::editor::EditorProjectState::Loaded) {
        build_settings_open_ = false;
        build_settings_model_.project_closed();
        return;
    }
    auto& assets = scene_->asset_manager();
    if (build_settings_model_.refresh_required())
        build_settings_model_.refresh(assets.asset_registry());
    const auto request = nexus::editor::draw_build_settings_panel(
        build_settings_model_, player_build_, player_build_output_path_,
        build_settings_open_, authoring_edits_allowed());
    if (request == nexus::editor::BuildSettingsPanelRequest::Reload) {
        build_settings_model_.open(project_context_, assets.asset_registry());
    } else if (request == nexus::editor::BuildSettingsPanelRequest::AddOpenScene &&
            authoring_edits_allowed()) {
        // Never serialize an in-memory document into the build list. A cancelled
        // Save As leaves both the list and its project file untouched.
        if (scene_document_.path().empty() && !save_current_scene()) return;
        const auto relative = scene_document_.path().lexically_normal().lexically_relative(
            project_context_.assets_root.lexically_normal());
        auto uuid = assets.asset_registry().uuid_for_relative_path(relative);
        if (!uuid) {
            // Reuse incremental registration, not a full scan. Save As may have
            // queued its Created event for the next frame.
            std::string error;
            if (!assets.apply_project_asset_created_or_modified(scene_document_.path(), &error)) {
                build_settings_model_.set_error({nexus::core::BuildSettingsError::SceneMissing,
                    "Cannot register the saved open Scene: " + error});
                return;
            }
        }
        build_settings_model_.add_open_scene(scene_document_.path(), assets.asset_registry());
    } else if (request == nexus::editor::BuildSettingsPanelRequest::Build) {
        (void)start_player_build(false);
    } else if (request == nexus::editor::BuildSettingsPanelRequest::BuildAndRun) {
        (void)start_player_build(true);
    } else if (request == nexus::editor::BuildSettingsPanelRequest::CancelBuild) {
        player_build_.cancel();
    }
}

void EditorLayer::draw_main_menu_bar() {
    namespace ui = nexus::editor::i18n;
    if (ImGui::BeginMainMenuBar()) {
        if (ImGui::BeginMenu(ui::text("File"))) {
            const bool authoring = authoring_edits_allowed();
            if (ImGui::MenuItem(ui::text("New Scene"), "Ctrl+N", false, authoring)) {
                request_new_scene();
            }
            if (ImGui::MenuItem(ui::text("Open Scene"), "Ctrl+O", false, authoring)) {
                open_scene_dialog();
            }
            if (ImGui::MenuItem(ui::text("Save Scene"), "Ctrl+S", false, authoring)) {
                save_current_scene();
            }
            if (ImGui::MenuItem(
                    ui::text("Save Scene As..."), "Ctrl+Shift+S", false, authoring)) {
                save_scene_as();
            }
            ImGui::Separator();
            if (ImGui::MenuItem(ui::text("Build Settings..."), nullptr, false,
                    scene_ != nullptr && project_context_.valid() &&
                    (!project_lifecycle_ || project_lifecycle_->state() ==
                        nexus::editor::EditorProjectState::Loaded))) {
                build_settings_model_.open(project_context_, scene_->asset_manager().asset_registry());
                build_settings_open_ = true;
            }
            ImGui::Separator();
            if (ImGui::MenuItem(ui::text("Exit"))) {
                if (request_close()) close_confirmed_ = true;
            }
            ImGui::EndMenu();
        }

        if (ImGui::BeginMenu(ui::text("Edit"))) {
            std::string undo_label = ui::text("Undo");
            if (command_stack_.can_undo())
                undo_label += " " + command_stack_.next_undo_name();
            std::string redo_label = ui::text("Redo");
            if (command_stack_.can_redo())
                redo_label += " " + command_stack_.next_redo_name();
            if (ImGui::MenuItem(
                    undo_label.c_str(), "Ctrl+Z", false,
                    authoring_edits_allowed() && command_stack_.can_undo() &&
                    !inspector_transform_transaction_.active() &&
                    !gizmo_transform_transaction_.active() &&
                    !inspector_name_transaction_.active())) {
                undo_editor_command();
            }
            if (ImGui::MenuItem(
                    redo_label.c_str(), "Ctrl+Y", false,
                    authoring_edits_allowed() && command_stack_.can_redo() &&
                    !inspector_transform_transaction_.active() &&
                    !gizmo_transform_transaction_.active() &&
                    !inspector_name_transaction_.active())) {
                redo_editor_command();
            }
            ImGui::Separator();
            if (ImGui::MenuItem(
                    ui::text("Duplicate"), "Ctrl+D", false,
                    authoring_edits_allowed() && scene_ != nullptr &&
                    selection_.size()==1 && hierarchy_selection_can_delete())) {
                duplicate_selected_object();
            }
            ImGui::EndMenu();
        }

        if (ImGui::BeginMenu(ui::text("View"))) {
            ImGui::MenuItem(ui::text("Viewport"));
            ImGui::MenuItem(ui::text("Hierarchy"));
            ImGui::MenuItem(ui::text("Inspector"));
            ImGui::MenuItem(ui::text("Console"));
            ImGui::MenuItem(
                ui::text("Background Tasks"), nullptr, &background_tasks_open_);
            ImGui::MenuItem(
                ui::text("Project Diagnostics"), nullptr,
                &project_diagnostics_open_);
            ImGui::Separator();
            ImGui::MenuItem(
                ui::text("Hi-Z Occlusion"),
                nullptr,
                &hi_z_occlusion_enabled_);
            ImGui::EndMenu();
        }

        if (ImGui::BeginMenu(ui::text("Window"))) {
            if (ImGui::MenuItem(ui::text("Reset Layout")))
                dock_layout_initialized_ = false;
            ImGui::Separator();
            bool open = ui_editor_panel_.open();
            if (ImGui::MenuItem(ui::text("UI Editor"), nullptr, &open))
                ui_editor_panel_.set_open(open);
            ImGui::EndMenu();
        }

        if (ImGui::BeginMenu(ui::text("Language"))) {
            if (ImGui::MenuItem("简体中文", nullptr,
                    ui::locale() == ui::Locale::ChineseSimplified))
                ui::set_locale(ui::Locale::ChineseSimplified);
            if (ImGui::MenuItem("English", nullptr,
                    ui::locale() == ui::Locale::English))
                ui::set_locale(ui::Locale::English);
            ImGui::EndMenu();
        }

        ImGui::EndMainMenuBar();
    }
}

std::vector<nexus::editor::EditorTaskViewModel>
EditorLayer::background_tasks() const {
    std::vector<nexus::editor::EditorTaskViewModel> result =
        project_panel_.background_tasks();
    if (asset_preview_session_.service())
        if (auto task = asset_preview_session_.service()->task_view_model())
            result.push_back(std::move(*task));
    if (auto task = player_build_.task()) result.push_back(std::move(*task));
    result.insert(
        result.end(),
        runtime_background_tasks_.begin(),
        runtime_background_tasks_.end());
    return result;
}

void EditorLayer::open_trace_log_directory() const {
    const std::filesystem::path logs = project_context_.logs_root;
    std::filesystem::path target = logs;
    std::filesystem::file_time_type newest{};
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator(logs, error)) {
        if (!entry.is_regular_file(error) ||
            entry.path().extension() != ".log") continue;
        const auto write_time = entry.last_write_time(error);
        if (!error && (target == logs || write_time > newest)) {
            target = entry.path();
            newest = write_time;
        }
        error.clear();
    }
#ifdef _WIN32
    ShellExecuteW(
        nullptr, L"open", target.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#else
    NEXUS_INFO("Full trace log: '{}'", target.string());
#endif
}

void EditorLayer::open_project_directory(
    const std::filesystem::path& path) const {
    std::error_code error;
    if (!std::filesystem::is_directory(path, error)) {
        NEXUS_ERROR("Cannot open project directory '{}': directory is unavailable",
            path.string());
        return;
    }
#ifdef _WIN32
    const auto result = reinterpret_cast<intptr_t>(ShellExecuteW(
        nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
    if (result <= 32)
        NEXUS_ERROR("Cannot open project directory '{}': shell error {}",
            path.string(), result);
#else
    NEXUS_INFO("Project directory: '{}'", path.string());
#endif
}

void EditorLayer::setup_default_dock_layout(unsigned int dockspace_id) {
    ImGui::DockBuilderRemoveNode(dockspace_id);
    ImGui::DockBuilderAddNode(dockspace_id, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dockspace_id, ImGui::GetMainViewport()->WorkSize);

    ImGuiID center_id = dockspace_id;
    using namespace nexus::editor::scene_view;
    ImGuiID right_id = ImGui::DockBuilderSplitNode(center_id, ImGuiDir_Right, inspector_fraction, nullptr, &center_id);
    ImGuiID bottom_id = ImGui::DockBuilderSplitNode(center_id, ImGuiDir_Down, project_fraction, nullptr, &center_id);
    ImGuiID left_id = ImGui::DockBuilderSplitNode(center_id, ImGuiDir_Left, hierarchy_fraction, nullptr, &center_id);

    ImGui::DockBuilderDockWindow(nexus::editor::i18n::window("Hierarchy"), left_id);
    ImGui::DockBuilderDockWindow(nexus::editor::i18n::window("Inspector"), right_id);
    ImGui::DockBuilderDockWindow(nexus::editor::i18n::window("Scene"), center_id);
    ImGui::DockBuilderDockWindow(nexus::editor::i18n::window("Game"), center_id);
    ImGui::DockBuilderDockWindow(nexus::editor::i18n::window("UI Editor"), center_id);
    ImGui::DockBuilderDockWindow(nexus::editor::i18n::window("Project"), bottom_id);
    ImGui::DockBuilderDockWindow(nexus::editor::i18n::window("Console"), bottom_id);
    ImGui::DockBuilderFinish(dockspace_id);
}

void EditorLayer::draw_dockspace() {
    ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos + ImVec2(0.0f, main_toolbar_height()));
    ImGui::SetNextWindowSize(ImVec2(
        viewport->WorkSize.x,
        std::max(1.0f, viewport->WorkSize.y - main_toolbar_height() - EditorTheme::metrics().status_bar_height)));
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
    ImGui::PushStyleColor(ImGuiCol_WindowBg, EditorTheme::color(EditorTheme::ColorToken::Background));
    ImGui::Begin("EditorDockSpace", nullptr, window_flags);
    ImGui::PopStyleColor();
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
    ImGui::SetNextWindowSize(ImVec2(viewport->WorkSize.x, main_toolbar_height()));
    ImGui::SetNextWindowViewport(viewport->ID);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, EditorTheme::size(4.0f, 3.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(1.0f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, EditorTheme::color(EditorTheme::ColorToken::Toolbar));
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
    ImGui::PopStyleColor();

    std::string scene_label = scene_document_.path().empty()
        ? nexus::editor::i18n::text("Untitled")
        : scene_document_.path().stem().string();
    if (scene_modified()) scene_label += " *";
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(scene_label.c_str());
    if (ImGui::IsItemHovered() && !scene_document_.path().empty()) {
        ImGui::SetTooltip("%s", scene_document_.path().string().c_str());
    }

    const float playback_width = EditorTheme::px(20.0f) * 3.0f +
        ImGui::GetStyle().ItemSpacing.x * 2.0f;
    ImGui::SameLine();
    ImGui::SetCursorPosX((ImGui::GetWindowSize().x - playback_width) * 0.5f);
    if (draw_icon_button("##Play", EditorIcon::Play, play_mode_active_ && !play_mode_paused_, nexus::editor::i18n::text("Play"))) {
        if (!play_mode_active_)
            (void)enter_play_mode();
        else
            (void)begin_stop_play_mode();
    }
    ImGui::SameLine();
    if (draw_icon_button("##Pause", EditorIcon::Pause, play_mode_paused_, nexus::editor::i18n::text("Pause"))) {
        if (scene_ && play_mode_controller_.state() ==
                nexus::editor::EditorPlayState::Playing) {
            if (scene_->pause_runtime() &&
                play_mode_controller_.request_pause().success()) {
                play_mode_paused_ = true;
                ui_pointer_events_.reset();
                pending_ui_pointer_events_.clear();
                ui_button_presentation_.clear();
                if (scene_) scene_->clear_runtime_ui_button_presentation();
                runtime_fixed_clock_.reset();
                if (physics_scene_bridge_)
                    physics_scene_bridge_->restore_authoritative_render_pose(*scene_);
            }
        } else if (scene_ && play_mode_controller_.state() ==
                       nexus::editor::EditorPlayState::Paused) {
            if (scene_->resume_runtime() &&
                play_mode_controller_.request_resume().success()) {
                play_mode_paused_ = false;
                runtime_fixed_clock_.reset();
            }
        }
    }
    ImGui::SameLine();
    if (draw_icon_button("##Step", EditorIcon::Step, false, nexus::editor::i18n::text("Step")) &&
        scene_ && play_mode_controller_.state() ==
            nexus::editor::EditorPlayState::Paused) {
        constexpr float kFixedStepSeconds = 1.0f / 60.0f;
        if (play_mode_controller_.request_step().success()) {
            (void)kFixedStepSeconds;
            runtime_step_requested_ = true;
        }
    }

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

nexus::editor::PlayEnterPreflightInput
EditorLayer::play_enter_preflight_input() const {
    using namespace nexus::editor;
    PlayEnterPreflightInput input;
    input.play_state = play_mode_controller_.state();
    input.scene_valid = scene_ != nullptr && current_command_scope().valid();
    input.scene_switch_in_progress = pending_scene_load_ != nullptr;
    input.project_closing = project_lifecycle_ != nullptr &&
        project_lifecycle_->state() == EditorProjectState::Closing;
    input.inspector_transaction_active = edit_session_.active() &&
        edit_session_.descriptor().source != EditorEditSource::Gizmo;
    input.gizmo_transaction_active = edit_session_.active() &&
        edit_session_.descriptor().source == EditorEditSource::Gizmo;
    input.inspector_transaction_can_finish = true;
    input.gizmo_transaction_can_finish = true;
    input.snapshot_capture_available = scene_ != nullptr;
    // EditorLayer receives a Scene only after the owning renderer has been
    // established. Device-lost/shutdown wiring can refine this state later.
    input.renderer_state = scene_ != nullptr
        ? PlayEnterRendererState::Ready
        : PlayEnterRendererState::Unavailable;

    for (const EditorTaskViewModel& task : background_tasks()) {
        if (!editor_task_active(task.state)) continue;
        PlayBackgroundTaskSnapshot item;
        item.task_id = task.task_id;
        item.display_name = task.display_name;
        item.active = true;
        switch (task.task_type) {
        case EditorTaskType::RegistryRefresh:
            item.type = PlayBackgroundTaskType::RegistryRebuild;
            item.crossing_policy = PlayTaskCrossingPolicy::BlockEnter;
            break;
        case EditorTaskType::ModelImport:
        case EditorTaskType::ModelReimport:
            item.type = PlayBackgroundTaskType::AssetLoad;
            item.crossing_policy = PlayTaskCrossingPolicy::BlockEnter;
            break;
        case EditorTaskType::GpuUpload:
            item.type = PlayBackgroundTaskType::GpuUpload;
            item.crossing_policy = PlayTaskCrossingPolicy::ContinueCacheOnly;
            break;
        case EditorTaskType::TextureUpload:
            item.type = PlayBackgroundTaskType::TextureLoad;
            item.crossing_policy = PlayTaskCrossingPolicy::ContinueCacheOnly;
            break;
        case EditorTaskType::ArtifactLoad:
            item.type = PlayBackgroundTaskType::ModelLoad;
            item.crossing_policy = PlayTaskCrossingPolicy::ContinueCacheOnly;
            break;
        case EditorTaskType::ChunkLoad:
            item.type = PlayBackgroundTaskType::ChunkUpload;
            item.crossing_policy = PlayTaskCrossingPolicy::ContinueCacheOnly;
            break;
        case EditorTaskType::EditorShutdown:
        case EditorTaskType::PlayerBuild:
            item.type = PlayBackgroundTaskType::ProjectTransition;
            item.crossing_policy = PlayTaskCrossingPolicy::BlockEnter;
            break;
        case EditorTaskType::ModelDelete:
        case EditorTaskType::RuntimeResourceCleanup:
            item.type = PlayBackgroundTaskType::Other;
            item.crossing_policy = PlayTaskCrossingPolicy::Continue;
            break;
        }
        input.background_tasks.push_back(std::move(item));
    }
    return input;
}

bool EditorLayer::finish_edits_for_play_enter() {
    if (!edit_session_.active()) return true;
    auto context = command_context();
    return finish_active_edit_session_before_begin(context);
}

nexus::editor::EditorPlaySessionSnapshot
EditorLayer::capture_play_session_snapshot(
    nexus::scene::SceneAuthoringSnapshot authoring_scene) const {
    nexus::editor::EditorPlaySessionSnapshot snapshot;
    snapshot.authoring_scene = std::move(authoring_scene);
    snapshot.authoring_identity = play_identities_.authoring_identity();
    snapshot.command_scope = command_stack_.current_command_scope();
    snapshot.scene_path = scene_document_.path();
    snapshot.revision = {
        scene_revision_.current_state_id(),
        scene_revision_.saved_state_id(),
        scene_revision_.next_state_id(),
        scene_revision_.mutation_generation()};
    snapshot.selection.selected_ids = selection_.selected_ids();
    snapshot.selection.primary_id = selection_.primary_id();
    if (const auto& node = selection_.model_node()) {
        snapshot.selection.model_node =
            nexus::editor::EditorPlaySelectionSnapshot::ModelNodeSelection{
                node->game_object_id, node->node_index};
    }
    return snapshot;
}

bool EditorLayer::enter_play_mode() {
    using namespace nexus::editor;
    std::string script_diagnostic;
    if (!project_panel_.scripts_ready_for_play(script_diagnostic)) {
        script_play_block_reason_ = script_diagnostic;
        NEXUS_WARN("Cannot enter Play Mode: {}", script_diagnostic);
        return false;
    }
    script_play_block_reason_.clear();
    const PlayEnterPreflightResult preflight =
        evaluate_play_enter_preflight(play_enter_preflight_input());
    if (!preflight.ready()) {
        const std::string diagnostic = preflight.issues.empty()
            ? "Play Enter preflight failed"
            : preflight.issues.front().diagnostic;
        NEXUS_ERROR("Cannot enter Play Mode: {}", diagnostic);
        return false;
    }

    const bool command_acceptance_before = command_stack_.accepting_commands();
    if (!finish_edits_for_play_enter()) {
        NEXUS_ERROR(
            "Cannot enter Play Mode: Active Editor transaction could not be finished");
        return false;
    }
    renaming_game_object_id_ = {};
    hierarchy_rename_focus_requested_ = false;
    hierarchy_rename_activated_ = false;
    hierarchy_reparent_request_.reset();
    inspector_remove_component_request_.reset();
    reset_inspector_pickers();

    nexus::scene::SceneAuthoringSnapshot authoring_scene;
    const auto capture = nexus::scene::capture_authoring_snapshot(
        *scene_, authoring_scene);
    if (!capture.success()) {
        NEXUS_ERROR("Cannot enter Play Mode: {}", capture.diagnostic);
        return false;
    }

    EditorPlaySessionSnapshot session;
    try {
        session = capture_play_session_snapshot(std::move(authoring_scene));
    } catch (const std::exception& error) {
        NEXUS_ERROR("Cannot enter Play Mode: {}", error.what());
        return false;
    }

    if (!play_mode_controller_.request_enter().success()) return false;
    const auto fail_enter = [&](std::string diagnostic) {
        if (runtime_behavior_world_ && scene_)
            (void)runtime_behavior_world_->stop(*scene_);
        runtime_behavior_world_.reset();
        physics_scene_bridge_.reset();
        if (physics_runtime_session_) {
            (void)physics_runtime_session_->shutdown();
            physics_runtime_session_.reset();
        }
        runtime_fixed_clock_.reset();
        runtime_step_requested_ = false;
        if (scene_) scene_->cancel_play_runtime_enter();
        if (play_identities_.play_session_active())
            (void)play_identities_.cancel_enter_play();
        command_stack_.set_accepting_commands(command_acceptance_before);
        play_session_snapshot_.reset();
        play_mode_active_ = false;
        play_mode_paused_ = false;
        (void)play_mode_controller_.fail_enter(diagnostic);
        NEXUS_ERROR("Cannot enter Play Mode: {}", diagnostic);
        return false;
    };

    command_stack_.set_accepting_commands(false);
    const auto identity = play_identities_.begin_play_session();
    if (!identity.success())
        return fail_enter("Could not create PlaySessionGeneration");
    invalidate_runtime_input(
        nexus::input::RuntimeInputInvalidationReason::PlaySessionChanged);

    scene_->begin_play_runtime(
        play_identities_.runtime_epoch().value(),
        play_identities_.play_session_generation().value());
    physics_debug_contacts_.clear();
    physics_dropped_substeps_ = 0;
    physics_contact_event_count_ = 0;
    physics_step_milliseconds_ = 0.0;
    physics_runtime_session_ = std::make_unique<nexus::physics::PhysicsRuntimeSession>(
        nexus::physics::PhysicsWorldScope{
            project_context_.project_uuid, play_identities_.scene_identity(),
            play_identities_.play_session_generation(),
            play_identities_.runtime_epoch()});
    const auto physics_start = physics_runtime_session_->initialize();
    if (!physics_start.success())
        return fail_enter("PhysicsWorld initialization failed: " +
            physics_start.diagnostic);
    physics_scene_bridge_ = std::make_unique<nexus::physics::PhysicsSceneBridge>();
    const auto body_start = physics_scene_bridge_->reconcile(
        *scene_, *physics_runtime_session_);
    if (!body_start.success())
        return fail_enter("Physics Scene body creation failed: " +
            body_start.diagnostic);
    runtime_behavior_world_ =
        std::make_unique<nexus::runtime::RuntimeBehaviorWorld>();
    runtime_behavior_world_->set_error_sink(
        [](const nexus::runtime::RuntimeBehaviorError& error) {
            if (!error.diagnostic.runtime.script_asset_uuid.empty()) {
                NEXUS_ERROR(
                    "ScriptDiagnostic {}: disabled after {} failed; uuid='{}' GameObjectId='{}' TypeId='{}' ({})",
                    nexus::runtime::script_diagnostic_category_name(
                        error.diagnostic.category),
                    error.callback,
                    error.diagnostic.runtime.script_asset_uuid,
                    error.game_object_id.value(),
                    error.behavior_type_id.value, error.message);
            } else {
                NEXUS_ERROR(
                    "Runtime Behavior disabled after {} failed; GameObjectId='{}' TypeId='{}' ({})",
                    error.callback, error.game_object_id.value(),
                    error.behavior_type_id.value, error.message);
            }
        });
    nexus::runtime::RuntimeScriptBinding script_binding;
    if (project_lifecycle_) {
        const auto snapshot = project_panel_.script_compilation_snapshot();
        if (snapshot.available) {
            if (auto* runtime = project_lifecycle_->script_runtime()) {
                if (auto* csharp = dynamic_cast<
                        nexus::runtime::CSharpScriptRuntime*>(runtime)) {
                    const auto synchronized = csharp->synchronize_compilation();
                    if (!synchronized.success())
                        NEXUS_WARN("C# Script module is unavailable for Play: {}",
                            synchronized.diagnostic);
                }
                const auto generation =
                    project_lifecycle_->script_module_generation();
                if (generation != 0)
                    script_binding = {runtime, generation};
            }
        }
    }
    // Awake/OnEnable are dispatched by initialize(), so the provider must be
    // installed first to give managed callbacks a valid initial Action snapshot.
    runtime_behavior_world_->set_input_provider(this);
    nexus::physics::PhysicsScriptAccess physics_access(*scene_, *physics_runtime_session_);
    runtime_behavior_world_->set_physics_provider(&physics_access);
    struct EnterPhysicsProviderReset {
        std::unique_ptr<nexus::runtime::RuntimeBehaviorWorld>& world;
        ~EnterPhysicsProviderReset() {
            if (world) world->set_physics_provider(nullptr);
        }
    } enter_physics_provider_reset{runtime_behavior_world_};
    const auto behavior_result = runtime_behavior_world_->initialize(
        *scene_, runtime_behavior_registry_,
        {project_context_.project_uuid, play_identities_.scene_identity(),
         play_identities_.play_session_generation(),
         play_identities_.runtime_epoch()},
        *this, [](std::string_view message) { NEXUS_TRACE("{}", message); },
        script_binding);
    runtime_behavior_world_->set_physics_provider(nullptr);
    if (!behavior_result.success())
        return fail_enter("Runtime Behavior World initialization failed: " +
            behavior_result.diagnostic);
    runtime_fixed_clock_.reset();
    physics_drop_trace_frames_ = 0;
    physics_dropped_trace_seconds_ = 0.0;
    runtime_step_requested_ = false;
    play_session_snapshot_ = std::move(session);
    if (!play_mode_controller_.complete_enter().success())
        return fail_enter("Play state controller rejected Enter completion");

    play_mode_active_ = true;
    play_mode_paused_ = false;
    NEXUS_TRACE(
        "Play Enter committed Scene='{}' RuntimeEpoch={} PlaySession={} "
        "SnapshotObjects={} Undo={} Redo={}",
        play_identities_.scene_identity().value,
        play_identities_.runtime_epoch().value(),
        play_identities_.play_session_generation().value(),
        play_session_snapshot_->authoring_scene.game_objects.size(),
        command_stack_.undo_count(), command_stack_.redo_count());
    return true;
}

bool EditorLayer::begin_stop_play_mode() {
    using namespace nexus::editor;
    if (!scene_ || !play_mode_controller_.is_playing()) return false;

    invalidate_runtime_input(nexus::input::RuntimeInputInvalidationReason::Stop);

    const auto controller_result = play_mode_controller_.request_exit();
    if (!controller_result.success()) return false;
    const auto identity_result = play_identities_.begin_exit_play();
    if (!identity_result.success()) {
        NEXUS_ERROR("Stop failed to invalidate the current RuntimeEpoch");
        return false;
    }

    // This is the synchronous Stop barrier. Snapshot restoration is a later
    // phase; from this point no Runtime Tick or new Runtime request may enter.
    scene_->begin_stop_runtime(play_identities_.runtime_epoch().value());
    physics_debug_contacts_.clear();
    physics_dropped_substeps_ = 0;
    physics_contact_event_count_ = 0;
    physics_step_milliseconds_ = 0.0;
    physics_scene_bridge_.reset();
    if (physics_runtime_session_) {
        (void)physics_runtime_session_->shutdown();
        physics_runtime_session_.reset();
    }
    scene_load_requests_.invalidate();
    pending_scene_load_.reset();
    command_stack_.set_accepting_commands(false);
    play_mode_active_ = false;
    play_mode_paused_ = false;

    NEXUS_TRACE(
        "Play Stop immediate barrier Scene='{}' RuntimeEpoch={} "
        "SnapshotRestore=Pending",
        play_identities_.scene_identity().value,
        play_identities_.runtime_epoch().value());
    return true;
}

void EditorLayer::restore_play_selection(
    const nexus::editor::EditorPlaySelectionSnapshot& snapshot) {
    selection_.clear();
    if (scene_ == nullptr) return;
    for (const GameObjectId id : snapshot.selected_ids) {
        if (scene_->game_object(id) != nullptr)
            selection_.select(id, !selection_.empty());
    }
    if (snapshot.primary_id.valid() &&
        scene_->game_object(snapshot.primary_id) != nullptr) {
        selection_.select(snapshot.primary_id, selection_.size() > 1);
    }
    if (snapshot.model_node &&
        scene_->game_object(snapshot.model_node->game_object_id) != nullptr) {
        selection_.select_model_node(
            snapshot.model_node->game_object_id,
            snapshot.model_node->node_index);
    }
    validate_selection();
    if (selection_.empty()) project_panel_.show_game_object_inspector();
}

void EditorLayer::process_deferred_play_restore() {
    using namespace nexus::editor;
    using namespace nexus::scene;
    if (play_mode_controller_.state() != EditorPlayState::ExitingPlay)
        return;
    if (scene_ == nullptr || !play_session_snapshot_) {
        const std::string diagnostic =
            "Play Session Snapshot or active Scene is unavailable";
        (void)play_mode_controller_.fail_restore(diagnostic);
        NEXUS_ERROR("Cannot restore Authoring Scene: {}", diagnostic);
        return;
    }

    if (runtime_behavior_world_) {
        (void)runtime_behavior_world_->stop(*scene_);
        runtime_behavior_world_.reset();
    }
    runtime_fixed_clock_.reset();
    runtime_step_requested_ = false;

    const EditorPlaySessionSnapshot& session = *play_session_snapshot_;
    if (session.authoring_identity != play_identities_.authoring_identity() ||
        session.authoring_identity.scene_identity.value !=
            command_scene_identity_ || !session.command_scope.valid() ||
        session.command_scope.project_uuid != project_context_.project_uuid ||
        session.command_scope.scene_identity != command_scene_identity_ ||
        session.command_scope.scene_generation != command_scene_generation_) {
        const std::string diagnostic =
            "Authoring Scene identity changed during Play";
        (void)play_mode_controller_.fail_restore(diagnostic);
        NEXUS_ERROR("Cannot restore Authoring Scene: {}", diagnostic);
        return;
    }

    const SceneRevisionState::Snapshot revision{
        session.revision.current_state_id,
        session.revision.saved_state_id,
        session.revision.next_state_id,
        session.revision.mutation_generation};
    SceneRevisionState validated_revision = scene_revision_;
    if (!validated_revision.restore_snapshot(revision)) {
        const std::string diagnostic = "Editor Revision Snapshot is invalid";
        (void)play_mode_controller_.fail_restore(diagnostic);
        NEXUS_ERROR("Cannot restore Editor Play Session: {}", diagnostic);
        return;
    }

    SceneRestoreCallbacks callbacks;
    callbacks.scene_data_rebuilt = [this](const auto& notification) {
        pending_scene_restore_notification_ = notification;
    };
    SceneRestoreTransaction transaction(*scene_, play_identities_, callbacks);
    auto result = transaction.prepare(session.authoring_scene);
    if (result.success()) result = transaction.commit();
    if (result.success()) result = transaction.finalize();
    if (!result.success()) {
        if (transaction.phase() == SceneRestorePhase::Committed)
            (void)transaction.rollback();
        pending_scene_restore_notification_.reset();
        (void)play_mode_controller_.fail_restore(result.diagnostic);
        NEXUS_ERROR("Cannot restore Authoring Scene: {}", result.diagnostic);
        return;
    }

    scene_revision_ = validated_revision;

    restore_play_selection(session.selection);
    scene_document_.set_path(session.scene_path);
    if (!play_mode_controller_.complete_exit().success()) {
        NEXUS_ERROR("Cannot complete Play exit state transition");
        return;
    }
    command_stack_.set_scope(session.command_scope);
    command_stack_.set_accepting_commands(scene_commands_allowed());
    play_session_snapshot_.reset();
    play_mode_active_ = false;
    play_mode_paused_ = false;
    NEXUS_TRACE(
        "Play Stop deferred restore committed Scene='{}' RuntimeEpoch={} "
        "RenderGeneration={} Revision={} Selection='{}' Undo={} Redo={}",
        play_identities_.scene_identity().value,
        play_identities_.runtime_epoch().value(),
        play_identities_.render_generation().value(),
        scene_revision_.current_state_id(), selection_.primary_id().value(),
        command_stack_.undo_count(), command_stack_.redo_count());
}

std::optional<nexus::scene::SceneRestoreNotification>
EditorLayer::take_scene_restore_notification() {
    auto result = std::move(pending_scene_restore_notification_);
    pending_scene_restore_notification_.reset();
    return result;
}

void EditorLayer::draw_viewport() {
    scene_viewport_mouse_wheel_delta_ = 0.0f;
    scene_focus_requested_ = false;
    scene_frame_all_requested_ = false;
    scene_focus_radius_ = 1.0f;
    scene_camera_input_blocked_ = false;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    scene_view_visible_ = false;
    scene_viewport_focused_ = false;
    scene_viewport_size_ = ImVec2(0.0f, 0.0f);
    scene_viewport_requested_size_ = ImVec2(0.0f, 0.0f);
    const bool scene_contents_visible = ImGui::Begin(nexus::editor::i18n::window("Scene"));
    ImGui::PopStyleVar();
    if (!scene_contents_visible) {
        scene_camera_captured_ = false;
        if (input_backend_)
            (void)input_backend_->set_editor_mouse_capture(false);
        ImGui::End();
        return;
    }
    scene_view_visible_ = true;
    scene_viewport_focused_ =
        ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);

    ImVec2 available = ImGui::GetContentRegionAvail();
    scene_viewport_requested_size_ = available;
    scene_viewport_size_ = available;
    scene_viewport_hovered_ = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);

    if (available.x <= 1.0f || available.y <= 1.0f) {
        scene_camera_captured_ = false;
        if (input_backend_)
            (void)input_backend_->set_editor_mouse_capture(false);
        ImGui::End();
        return;
    }

    if (scene_texture_id_ == ImTextureID_Invalid) {
        ImGui::TextDisabled("Scene render target is not ready");
        ImGui::End();
        return;
    }

    const auto fit = nexus::editor::fit_viewport_image(available.x, available.y,
        scene_texture_size_.x, scene_texture_size_.y);
    const ImVec2 image_origin = ImGui::GetCursorPos();
    ImGui::SetCursorPos(ImVec2(image_origin.x + fit.offset_x, image_origin.y + fit.offset_y));
    scene_viewport_size_ = ImVec2(fit.width, fit.height);
    ImGui::Image(scene_texture_id_, scene_viewport_size_, ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f));
    scene_viewport_min_ = ImGui::GetItemRectMin();
    scene_viewport_hovered_ =
        ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    const bool scene_capture_button_down =
        ImGui::IsMouseDown(ImGuiMouseButton_Right) ||
        ImGui::IsMouseDown(ImGuiMouseButton_Middle);
    if (scene_viewport_hovered_ && scene_capture_button_down)
        scene_camera_captured_ = true;
    else if (!scene_capture_button_down)
        scene_camera_captured_ = false;
    if (input_backend_)
        (void)input_backend_->set_editor_mouse_capture(scene_camera_captured_);
    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(
                EditorProjectPanel::kMaterialDragPayload)) {
            const GameObject* selected = selected_game_object();
            const auto route = nexus::editor::route_asset_reference_drop({
                nexus::editor::ProjectAssetDragKind::Material,
                nexus::editor::AssetReferenceDropTarget::SceneObject,
                selected && selected->component<MeshRendererComponent>(),
                selected && selected->component<ModelComponent>(), false});
            const char* path = static_cast<const char*>(payload->Data);
            if (route == nexus::editor::AssetReferenceDropAction::
                    SetMaterialReference && path)
                assign_material_to_object(selected->id(), path);
        }
        if (const ImGuiPayload* payload =
                ImGui::AcceptDragDropPayload(
                    EditorProjectPanel::kModelDragPayload,
                    ImGuiDragDropFlags_AcceptBeforeDelivery)) {
            const auto position=model_drop_scene_position(ImGui::GetIO().MousePos);
            if(position) {
                const auto clip=scene_projection_matrix_*scene_view_matrix_*glm::vec4(*position,1);
                if(clip.w>0) {
                    const auto p=ImVec2(scene_viewport_min_.x+(clip.x/clip.w*0.5f+0.5f)*scene_viewport_size_.x,
                        scene_viewport_min_.y+(clip.y/clip.w*0.5f+0.5f)*scene_viewport_size_.y);
                    auto* draw=ImGui::GetWindowDrawList();
                    draw->PushClipRect(scene_viewport_min_,ImVec2(scene_viewport_min_.x+scene_viewport_size_.x,scene_viewport_min_.y+scene_viewport_size_.y),true);
                    draw->AddCircle(p,8,IM_COL32(255,165,40,255),20,2);
                    draw->AddLine(ImVec2(p.x-12,p.y),ImVec2(p.x+12,p.y),IM_COL32(255,165,40,255),2);
                    draw->AddLine(ImVec2(p.x,p.y-12),ImVec2(p.x,p.y+12),IM_COL32(255,165,40,255),2);
                    draw->PopClipRect();
                }
                accept_model_instance_drop(*payload,{{},scene_->game_objects().size()},position);
            } else ImGui::SetMouseCursor(ImGuiMouseCursor_NotAllowed);
        }
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(
                EditorProjectPanel::kProjectAssetDragPayload)) {
            const char* path_text = static_cast<const char*>(payload->Data);
            if (path_text && (std::filesystem::path(path_text).extension() == ".prefab" ||
                std::filesystem::path(path_text).extension() == ".nprefab"))
                instantiate_prefab_from_path(std::filesystem::path(path_text));
        }
        ImGui::EndDragDropTarget();
    }

    draw_scene_transform_toolbar();

    const ImVec2 mouse_position = ImGui::GetIO().MousePos;
    const bool transform_toolbar_hovered =
        mouse_position.x >= scene_toolbar_min_.x &&
        mouse_position.x <= scene_toolbar_max_.x &&
        mouse_position.y >= scene_toolbar_min_.y &&
        mouse_position.y <= scene_toolbar_max_.y;
    scene_camera_input_blocked_ = ImGuizmo::IsUsingAny() || transform_toolbar_hovered;
    refresh_input_routing();
    const bool scene_keyboard_active = routed_input_.scene_camera_allowed;
    if (scene_keyboard_active && !scene_camera_input_blocked_) {
        const auto& scene_input = routed_input_.scene_view;
        const auto pressed = [&scene_input](nexus::input::NexusKey key) {
            return scene_input.key_phase(key) ==
                nexus::input::InputButtonPhase::Pressed;
        };
        if (scene_viewport_hovered_)
            scene_viewport_mouse_wheel_delta_ = scene_input.scroll_delta().y;
        if (pressed(nexus::input::NexusKey::F))
            scene_focus_requested_ = true;
        if (pressed(nexus::input::NexusKey::Home)) {
            scene_focus_requested_ = true;
            scene_frame_all_requested_ = true;
        }

        if (!scene_input.mouse_button_down(nexus::input::NexusMouseButton::Right)) {
            if (pressed(nexus::input::NexusKey::Q)) {
                scene_hand_tool_active_ = true;
            }
            if (pressed(nexus::input::NexusKey::W)) {
                scene_hand_tool_active_ = false;
                gizmo_operation_ = ImGuizmo::TRANSLATE;
            }
            if (pressed(nexus::input::NexusKey::E)) {
                scene_hand_tool_active_ = false;
                gizmo_operation_ = ImGuizmo::ROTATE;
            }
            if (pressed(nexus::input::NexusKey::R)) {
                scene_hand_tool_active_ = false;
                gizmo_operation_ = ImGuizmo::SCALE;
            }
        }
        if (scene_hand_tool_active_ ||
            ImGui::IsMouseDown(ImGuiMouseButton_Middle)) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        }
    }

    // Display only: use the same routed Scene input as the camera controls.
    // No ImGui item is created, so this overlay cannot steal viewport input.
    const bool speed_adjusting = scene_keyboard_active && !scene_camera_input_blocked_ &&
        routed_input_.scene_view.mouse_button_down(nexus::input::NexusMouseButton::Right) &&
        routed_input_.scene_view.scroll_delta().y != 0.f;
    if (speed_adjusting) scene_speed_hud_until_ = ImGui::GetTime() + 1.0;
    if (scene_keyboard_active && !scene_camera_input_blocked_ && ImGui::GetTime() < scene_speed_hud_until_ &&
        scene_viewport_size_.x > 140 && scene_viewport_size_.y > 90) {
        char label[64];
        std::snprintf(label, sizeof(label), "%.2fx", nexus::editor::scene_view::speed_multiplier(scene_camera_speed_));
        const float scale = EditorTheme::metrics().dpi_scale;
        const float font_size = ImGui::GetFontSize() * 1.5f;
        const auto text_size = ImGui::GetFont()->CalcTextSizeA(font_size, FLT_MAX, 0, label);
        const ImVec2 center = scene_viewport_min_ + scene_viewport_size_ * .5f;
        const ImVec2 half(std::max(54.f * scale, text_size.x * .5f + 20.f * scale), 34.f * scale);
        auto* draw = ImGui::GetWindowDrawList();
        draw->PushClipRect(scene_viewport_min_, scene_viewport_min_ + scene_viewport_size_, true);
        draw->AddRectFilled(center - half, center + half, IM_COL32(10,10,10,180), 9.f * scale);
        draw->AddText(ImGui::GetFont(), font_size, center - text_size * .5f, IM_COL32_WHITE, label);
        draw->PopClipRect();
    }

    draw_physics_debug_overlay();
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
        ImVec2(EditorTheme::metrics().scene_tool_gap, 0.0f));
    ImGui::PushStyleVar(
        ImGuiStyleVar_FrameRounding,
        EditorTheme::metrics().scene_overlay_rounding);
    ImGui::BeginGroup();

    if (draw_icon_button(
            "##SceneHand",
            EditorIcon::Hand,
            scene_hand_tool_active_,
            "Hand / Pan View (Q)",
            ImVec2(EditorTheme::metrics().scene_tool_size, EditorTheme::metrics().scene_tool_size))) {
        scene_hand_tool_active_ = true;
    }
    ImGui::SameLine();
    if (draw_icon_button(
            "##SceneMove",
            EditorIcon::Move,
            gizmo_operation_ == ImGuizmo::TRANSLATE,
            "Move (W)",
            ImVec2(EditorTheme::metrics().scene_tool_size, EditorTheme::metrics().scene_tool_size))) {
        scene_hand_tool_active_ = false;
        gizmo_operation_ = ImGuizmo::TRANSLATE;
    }
    ImGui::SameLine();
    if (draw_icon_button(
            "##SceneRotate",
            EditorIcon::Rotate,
            gizmo_operation_ == ImGuizmo::ROTATE,
            "Rotate (E)",
            ImVec2(EditorTheme::metrics().scene_tool_size, EditorTheme::metrics().scene_tool_size))) {
        scene_hand_tool_active_ = false;
        gizmo_operation_ = ImGuizmo::ROTATE;
    }
    ImGui::SameLine();
    if (draw_icon_button(
            "##SceneScale",
            EditorIcon::Scale,
            gizmo_operation_ == ImGuizmo::SCALE,
            "Scale (R)",
            ImVec2(EditorTheme::metrics().scene_tool_size, EditorTheme::metrics().scene_tool_size))) {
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
            ImVec2(44.0f, EditorTheme::metrics().scene_tool_size))) {
        gizmo_mode_ = ImGuizmo::LOCAL;
    }
    ImGui::SameLine(0.0f, 1.0f);
    if (ImGui::Selectable(
            "World",
            gizmo_mode_ == ImGuizmo::WORLD,
            0,
            ImVec2(46.0f, EditorTheme::metrics().scene_tool_size))) {
        gizmo_mode_ = ImGuizmo::WORLD;
    }
    ImGui::SameLine();

    if (draw_icon_button(
            "##SceneGrid",
            EditorIcon::Grid,
            editor_grid_visible_,
            "Toggle Grid (right-click for Grid Size)",
            ImVec2(EditorTheme::metrics().scene_tool_size, EditorTheme::metrics().scene_tool_size))) {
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
    ImGui::SameLine();
    if (ImGui::Selectable(
            "Snap",
            editor_snap_enabled_,
            0,
            ImVec2(48.0f, EditorTheme::metrics().scene_tool_size))) {
        editor_snap_enabled_ = !editor_snap_enabled_;
    }
    if (ImGui::BeginPopupContextItem("SceneSnapSettings")) {
        ImGui::TextUnformatted("Snap Settings");
        ImGui::Separator();
        ImGui::SetNextItemWidth(110.0f);
        ImGui::DragFloat("Move", &editor_move_snap_, 0.05f, 0.01f, 100.0f);
        ImGui::SetNextItemWidth(110.0f);
        ImGui::DragFloat(
            "Rotate", &editor_rotate_snap_degrees_, 1.0f, 1.0f, 180.0f);
        ImGui::SetNextItemWidth(110.0f);
        ImGui::DragFloat("Scale", &editor_scale_snap_, 0.01f, 0.01f, 10.0f);
        ImGui::EndPopup();
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Toggle Snap (right-click for settings)");
    ImGui::SameLine();
    if (ImGui::Button(
            "Frame All",
            ImVec2(72.0f, EditorTheme::metrics().scene_tool_size))) {
        scene_focus_requested_ = true;
        scene_frame_all_requested_ = true;
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Frame All Active Objects (Home)");

    ImGui::EndGroup();
    scene_toolbar_min_ = ImGui::GetItemRectMin() - ImVec2(4.0f, 4.0f);
    scene_toolbar_max_ = ImGui::GetItemRectMax() + ImVec2(4.0f, 4.0f);
    ImGui::PopStyleVar(2);
}

std::optional<glm::vec3> EditorLayer::scene_focus_position() const {
    const std::optional<Aabb> bounds = scene_frame_all_requested_
        ? active_scene_bounds()
        : selected_scene_bounds();
    if (!bounds || !bounds->valid()) return std::nullopt;
    scene_focus_radius_ =
        std::max(glm::length(bounds->extent()), 0.5f);
    if (!scene_frame_all_requested_ && hierarchy_close_focus_ &&
        selection_.primary_id() == hierarchy_last_focus_id_)
        scene_focus_radius_ *= 0.4f;
    return bounds->center();
}

std::optional<Aabb> EditorLayer::selected_scene_bounds() const {
    if (scene_ == nullptr) return std::nullopt;
    const GameObject* selected = selected_game_object();
    if (selected == nullptr) return std::nullopt;
    const SceneRenderData& render_data = scene_->extract_render_data();
    const auto& node_selection = selection_.model_node();
    for (const SceneModelRenderData& model : render_data.models) {
        if (model.game_object_id != selected->id()) continue;
        if (node_selection &&
            node_selection->node_index < model.nodes.size()) {
            const Aabb& node_bounds =
                model.nodes[node_selection->node_index].hierarchy_world_bounds;
            if (node_bounds.valid()) return node_bounds;
        }
        Aabb model_bounds = Aabb::invalid();
        for (const RenderProxyNode& node : model.nodes)
            model_bounds.expand(node.world_bounds);
        if (model_bounds.valid()) return model_bounds;
        break;
    }
    for (const SceneMeshRenderData& mesh : render_data.mesh_renderers) {
        if (mesh.game_object_id == selected->id() && mesh.mesh_ready &&
            mesh.world_bounds.valid()) return mesh.world_bounds;
    }
    if (const TransformComponent* transform =
            selected->component<TransformComponent>()) {
        const glm::vec3 position(transform->world_transform()[3]);
        return Aabb(position - glm::vec3(0.5f),
                    position + glm::vec3(0.5f));
    }
    return std::nullopt;
}

std::optional<Aabb> EditorLayer::active_scene_bounds() const {
    if (scene_ == nullptr) return std::nullopt;
    Aabb result = Aabb::invalid();
    const SceneRenderData& render_data = scene_->extract_render_data();
    for (const SceneMeshRenderData& mesh : render_data.mesh_renderers) {
        if (mesh.active && mesh.mesh_ready)
            result.expand(mesh.world_bounds);
    }
    for (const SceneModelRenderData& model : render_data.models) {
        if (!model.active) continue;
        for (const RenderProxyNode& node : model.nodes)
            result.expand(node.world_bounds);
    }
    if (result.valid()) return result;

    for (const std::unique_ptr<GameObject>& object : scene_->game_objects()) {
        if (!object || !object->active()) continue;
        if (const TransformComponent* transform =
                object->component<TransformComponent>()) {
            const glm::vec3 position(transform->world_transform()[3]);
            result.expand(position);
        }
    }
    return result.valid() ? std::optional<Aabb>(result) : std::nullopt;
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
    game_view_focused_ = false;
    game_viewport_size_ = ImVec2(0.0f, 0.0f);
    game_viewport_requested_size_ = ImVec2(0.0f, 0.0f);
    game_viewport_min_ = ImVec2(0.0f, 0.0f);
    const bool game_contents_visible = ImGui::Begin(nexus::editor::i18n::window("Game"));
    if (!game_contents_visible) {
        if (input_backend_)
            (void)input_backend_->set_cursor_locked(false);
        ImGui::End();
        return;
    }
    game_view_visible_ = true;
    game_view_focused_ =
        ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    ImGui::TextUnformatted("Game");
    ImGui::SameLine();
    ImGui::Checkbox("UI Diagnostics", &ui_diagnostics_enabled_);
    if (ui_diagnostics_enabled_) {
        using namespace nexus::runtime::ui;
        const auto& d = ui_diagnostics_;
        ImGui::Text("UI: %s | Target %ux%u Ready=%d Pass=%d Font=%d",
            ui_render_stage_name(d.stage), d.width, d.height, d.target_ready, d.pass_ready, d.font_ready);
        ImGui::Text("Canvas %zu (%zu enabled) Rect %zu/%zu | Image %zu Text glyph %zu Draw %zu",
            d.canvases, d.enabled_canvases, d.valid_rects, d.rects, d.image_commands, d.text_glyphs, d.recorded_draws);
        ImGui::Text("Recorded Image Draws=%zu Text Draws=%zu (Scene View does not display Overlay UI)", d.image_draws, d.text_draws);
        for (std::size_t i = 0; i < d.rejected.size(); ++i)
            if (d.rejected[i]) ImGui::Text("%s: %zu", ui_visibility_reason_name(static_cast<UiVisibilityReason>(i)), d.rejected[i]);
    }
    ImGui::Separator();

    ImVec2 available = ImGui::GetContentRegionAvail();
    game_viewport_requested_size_ = available;
    game_viewport_size_ = available;

    if (available.x <= 1.0f || available.y <= 1.0f) {
        if (input_backend_)
            (void)input_backend_->set_cursor_locked(false);
        ImGui::End();
        return;
    }

    if (game_texture_id_ == ImTextureID_Invalid) {
        ImGui::TextDisabled("Game render target is not ready");
        ImGui::End();
        return;
    }

    const auto fit = nexus::editor::fit_viewport_image(available.x, available.y,
        game_texture_size_.x, game_texture_size_.y);
    const ImVec2 image_origin = ImGui::GetCursorPos();
    ImGui::SetCursorPos(ImVec2(image_origin.x + fit.offset_x, image_origin.y + fit.offset_y));
    game_viewport_size_ = ImVec2(fit.width, fit.height);
    ImGui::Image(game_texture_id_, game_viewport_size_, ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f));
    game_viewport_min_ = ImGui::GetItemRectMin();
    ImGui::End();
}

bool EditorLayer::capture_runtime_input(
    nexus::runtime::InputActionSnapshot& result) {
    refresh_input_routing();
    const std::uint64_t play_generation = play_identities_.play_session_active()
        ? play_identities_.play_session_generation().value() : 0;
    const auto frame = input_router_.consume_runtime_frame(play_generation);
    const auto resolve_begin = std::chrono::steady_clock::now();
    nexus::input::RoutedInputFrame neutral_frame;
    if (!frame) {
        neutral_frame.input_generation = input_router_.input_generation();
        neutral_frame.play_session_generation = play_generation;
        neutral_frame.source_frame_sequence = routed_input_.source_frame_sequence;
    }
    auto input_frame = frame ? *frame : neutral_frame;
    pending_ui_pointer_events_.clear();
    std::vector<nexus::runtime::ui::UIKeyboardCandidate> button_candidates;
    const nexus::runtime::ui::UIPointerScope ui_scope{
        project_context_.project_uuid, command_scene_identity_,
        scene_ ? scene_->lifetime_generation() : 0,
        play_generation, input_frame.input_generation};
    if (scene_ && frame && input_frame.ui_pointer_allowed) {
        using namespace nexus::runtime::ui;
        // Hit testing must use the same pixel extent as the rendered UI, not
        // the scaled/letterboxed presentation rectangle during Resize.
        const UiVec2 game_size{
            game_texture_size_.x > 0.0f ? game_texture_size_.x : game_viewport_size_.x,
            game_texture_size_.y > 0.0f ? game_texture_size_.y : game_viewport_size_.y};
        const auto snapshot = capture_scene_ui_layout_snapshot(*scene_,
            project_context_.project_uuid, command_scene_identity_,
            scene_->lifetime_generation());
        const auto layout = input_ui_layout_.update(snapshot, game_size);
        if (layout.status == UiLayoutUpdateStatus::Ready) {
            const auto visuals = capture_scene_ui_image_visuals(*scene_);
            auto commands = build_ui_draw_commands(input_ui_layout_.entries(), visuals);
            route_button_hit_targets(*scene_, commands);
            for (const auto& command : commands) {
                const auto* owner = scene_->game_object(command.game_object_id);
                const auto* button = owner ? owner->component<UIButtonComponent>() : nullptr;
                if (!button || !button->data().enabled ||
                    !button->data().interactable || !command.active ||
                    command.color.a <= 0.0f ||
                    !scene_->game_object_active_in_hierarchy(owner->id())) continue;
                if (std::ranges::any_of(button_candidates,
                    [&](const UIKeyboardCandidate& candidate) {
                        return candidate.button_id == owner->id();
                    })) continue;
                button_candidates.push_back({owner->id(),
                    {command.screen_rect.min.x + command.screen_rect.size.x * 0.5f,
                     command.screen_rect.min.y + command.screen_rect.size.y * 0.5f}});
            }
            auto pointer = ui_pointer_events_.evaluate(ui_scope, commands,
                game_size, input_frame);
            pending_ui_pointer_events_ = std::move(pointer.events);
            ui_left_button_suppressed_until_release_ |= pointer.consume_left_button;
        } else {
            ui_pointer_events_.reset();
        }
    } else {
        ui_pointer_events_.reset();
    }
    const auto left_phase = input_frame.runtime.mouse_button_phase(
        nexus::input::NexusMouseButton::Left);
    if (ui_left_button_suppressed_until_release_) {
        input_frame.runtime = input_frame.runtime.without_mouse_button(
            nexus::input::NexusMouseButton::Left);
        if (left_phase == nexus::input::InputButtonPhase::Released ||
            left_phase == nexus::input::InputButtonPhase::Up)
            ui_left_button_suppressed_until_release_ = false;
    }
    runtime_input_actions_.evaluate(input_frame.runtime);
    nexus::input::build_input_action_snapshot_into(
        result, project_context_.project_uuid, input_frame.play_session_generation,
        input_frame.input_generation, input_frame.source_frame_sequence,
        runtime_input_action_asset_generation_, runtime_input_actions_,
        input_frame.runtime_allowed);
    const auto keyboard = ui_keyboard_events_.evaluate(ui_scope,
        button_candidates, result, frame.has_value() && input_frame.ui_pointer_allowed);
    if (keyboard.clicked.valid() &&
        !std::ranges::any_of(pending_ui_pointer_events_, [&](const auto& event) {
            return event.type == nexus::runtime::ui::UIPointerEventType::Click &&
                event.target == keyboard.clicked;
        })) {
        pending_ui_pointer_events_.push_back({
            nexus::runtime::ui::UIPointerEventType::Click, keyboard.clicked,
            keyboard.click_pixel, result.frame_sequence});
    }
    if (keyboard.consume_submit || keyboard.consume_navigate)
        for (auto& action : result.actions)
            if ((keyboard.consume_submit &&
                    action.action_uuid_hash == ui_keyboard_events_.submit_action_hash()) ||
                (keyboard.consume_navigate &&
                    action.action_uuid_hash == ui_keyboard_events_.navigate_action_hash())) {
                action.flags = 0;
                action.value_x = action.value_y = 0.0f;
            }
    if (scene_)
        for (const auto& event : pending_ui_pointer_events_)
            if (event.type == nexus::runtime::ui::UIPointerEventType::Click) {
                const auto* owner = scene_->game_object(event.target);
                if (owner && owner->component<UIButtonComponent>())
                    ++ui_button_click_counts_[event.target];
            }
    ui_button_presentation_.clear();
    if (scene_) {
        const auto pointer_pressed = ui_pointer_events_.pressed_target();
        const auto pointer_hovered = ui_pointer_events_.hovered_target();
        for (const auto& object : scene_->game_objects()) {
            if (!object) continue;
            const auto* button = object->component<UIButtonComponent>();
            if (!button) continue;
            const auto state = nexus::runtime::ui::resolve_button_visual_state(
                object->id(), button->data().enabled && button->data().interactable &&
                    scene_->game_object_active_in_hierarchy(object->id()),
                pointer_pressed, pointer_hovered, keyboard.pressed, keyboard.selected);
            ui_button_presentation_.push_back({object->id(), state});
        }
        scene_->set_runtime_ui_button_presentation(ui_button_presentation_);
    }
    game_view_input_ = result;
    input_action_resolve_milliseconds_ =
        std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - resolve_begin).count();
    input_snapshot_bytes_ = sizeof(result) +
        result.project_uuid.capacity() +
        result.actions.capacity() * sizeof(nexus::input::InputActionStateSnapshot);
    return true;
}


void EditorLayer::begin_rename_game_object(const GameObject& object) {
    if (!authoring_edits_allowed() || selection_.model_node()) return;
    if (renaming_game_object_id_ == object.id()) {
        hierarchy_rename_focus_requested_ = true;
        return;
    }
    renaming_game_object_id_ = object.id();
    hierarchy_rename_focus_requested_ = true;
    hierarchy_rename_activated_ = false;
    hierarchy_rename_buffer_.fill('\0');
    std::snprintf(
        hierarchy_rename_buffer_.data(),
        hierarchy_rename_buffer_.size(),
        "%s",
        object.name().c_str());
}

void EditorLayer::append_hierarchy_model_rows(
    const GameObjectId& object_id, const ModelInstance& instance,
    uint32_t node_index, int depth,
    std::vector<HierarchyFlatRow>& rows) {
    if (node_index >= instance.nodes().size()) return;
    const auto filtered = hierarchy_visible_model_nodes_.find(object_id);
    if (hierarchy_filter_active_ &&
        filtered != hierarchy_visible_model_nodes_.end() &&
        !filtered->second.contains(node_index)) return;
    rows.push_back({object_id, node_index, depth, true});
    const auto& node = instance.nodes()[node_index];
    const auto expanded = hierarchy_expanded_model_nodes_.find(object_id);
    const bool open = hierarchy_filter_active_ ||
        (expanded != hierarchy_expanded_model_nodes_.end() &&
         expanded->second.contains(node_index));
    if (!open) return;
    for (uint32_t child : node.children)
        append_hierarchy_model_rows(
            object_id, instance, child, depth + 1, rows);
}

void EditorLayer::append_hierarchy_object_rows(
    const GameObjectId& id, int depth,
    std::vector<HierarchyFlatRow>& rows) {
    const GameObject* object = scene_ ? scene_->game_object(id) : nullptr;
    if (!object || !hierarchy_object_visible(id)) return;
    rows.push_back({id, 0, depth, false});
    hierarchy_drawn_ids_.push_back(id);
    const bool open = hierarchy_filter_active_ ||
        hierarchy_force_open_ids_.contains(id) ||
        hierarchy_expanded_ids_.contains(id);
    if (!open) return;
    if (const auto* model = object->component<ModelComponent>()) {
        const ModelInstance* instance = model->runtime_instance();
        if (instance && instance->root_node() < instance->nodes().size())
            append_hierarchy_model_rows(
                id, *instance, instance->root_node(), depth + 1, rows);
    }
    for (const GameObjectId& child : object->children())
        append_hierarchy_object_rows(child, depth + 1, rows);
}

void EditorLayer::draw_flat_model_node(const HierarchyFlatRow& row) {
    GameObject* object = scene_ ? scene_->game_object(row.object_id) : nullptr;
    auto* model = object ? object->component<ModelComponent>() : nullptr;
    ModelInstance* instance = model ? model->runtime_instance() : nullptr;
    if (!instance || row.model_node_index >= instance->nodes().size()) return;
    const auto& node = instance->nodes()[row.model_node_index];
    ImGui::PushID(row.object_id.value().c_str());
    ImGui::PushID(static_cast<int>(row.model_node_index));
    const auto& selected_node = selection_.model_node();
    const bool previous_open = hierarchy_expanded_model_nodes_[row.object_id]
        .contains(row.model_node_index);
    const bool root=row.model_node_index==instance->root_node();
    const auto result=nexus::editor::draw_hierarchy_row({
        root?nexus::editor::i18n::text("Source Hierarchy"):
            (node.name.empty()?nexus::editor::i18n::text("Unnamed Model Node"):node.name.c_str()),
        row.depth,nexus::editor::HierarchyRowKind::SourceNode,nexus::editor::HierarchyRowState::None,
        !node.children.empty(),hierarchy_filter_active_||previous_open,
        selected_node && selected_node->game_object_id==row.object_id && selected_node->node_index==row.model_node_index,
        scene_->game_object_active_in_hierarchy(row.object_id)});
    if (!hierarchy_filter_active_ && result.open) hierarchy_expanded_model_nodes_[row.object_id]
        .insert(row.model_node_index);
    else if(!hierarchy_filter_active_) hierarchy_expanded_model_nodes_[row.object_id]
        .erase(row.model_node_index);
    if (result.name_clicked) {
        hierarchy_pending_selection_id_={};
        hierarchy_selection_anchor_={};
        selection_.select_model_node(row.object_id, row.model_node_index);
        project_panel_.show_game_object_inspector();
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
        selection_.select_model_node(row.object_id,row.model_node_index);
        hierarchy_selection_anchor_={};
        project_panel_.show_game_object_inspector();
        hierarchy_context_source_node_=true;
        hierarchy_row_right_clicked_=true;
        hierarchy_context_target_=nexus::editor::hierarchy_create_target(current_command_scope(),
            nexus::editor::HierarchyCreateRegion::ObjectRow,row.object_id);
    }
    if(ImGui::IsItemHovered()) ImGui::SetTooltip("%s\n%s\n%s: %s\n%zu Mesh\n%s",
        nexus::editor::i18n::text("Imported source node; not a GameObject."),
        node.name.c_str(),nexus::editor::i18n::text("Owner"),object->name().c_str(),
        node.meshes.size(),node.source_node_path.c_str());
    ImGui::PopID();
    ImGui::PopID();
}

void EditorLayer::draw_game_object_node(GameObject& object) {
    if (!hierarchy_object_visible(object.id())) return;
    if (!hierarchy_flat_mode_) hierarchy_drawn_ids_.push_back(object.id());
    ImGui::PushID(object.id().value().c_str());

    ModelComponent* model = object.component<ModelComponent>();
    ModelInstance* model_instance =
        model ? model->runtime_instance() : nullptr;
    const bool has_children =
        !object.children().empty() || model_instance != nullptr;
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
        process_inspector_name_item(
            object, before_frame, hierarchy_rename_buffer_.data(), changed);
        // Focus is applied when ImGui submits the input item. On the first
        // frame the edit transaction may not have begun yet; do not discard
        // the field until it has actually activated and then finished.
        if (hierarchy_rename_activated_ &&
            (!inspector_name_transaction_.active() ||
             inspector_name_object_id_ != object.id())) {
            renaming_game_object_id_ = {};
            hierarchy_rename_focus_requested_ = false;
            hierarchy_rename_activated_ = false;
        }
    } else {
        using Kind=nexus::editor::HierarchyRowKind;
        using State=nexus::editor::HierarchyRowState;
        State state=State::None;
        if(model) {
            if(!model->model_ref().valid()) state=State::Unassigned;
            else if(model_instance && !model_instance->render_ready()) {
                state=model_instance->initial_load_state()==ModelInitialLoadState::Failed?State::Failed:
                    model_instance->initial_load_state()==ModelInitialLoadState::Cancelled?State::Cancelled:State::Loading;
            } else if(!model_instance) {
                const bool missing=std::any_of(scene_->missing_model_instances().begin(),scene_->missing_model_instances().end(),
                    [&](const auto& candidate){return candidate.game_object_id==object.id();});
                state=missing?State::Missing:State::Loading;
            }
        }
        const auto kind=model?Kind::ModelInstance:object.component<CameraComponent>()?Kind::Camera:
            object.component<DirectionalLightComponent>()?Kind::Light:
            object.component<UICanvasComponent>()||object.component<UIRectComponent>()?Kind::UI:Kind::Object;
        const auto ui_icon=object.component<UIButtonComponent>()?"ui_button":
            object.component<UITextComponent>()?"ui_text":object.component<UIImageComponent>()?"ui_image":"";
        const auto row=nexus::editor::draw_hierarchy_row({object.name().empty()?"GameObject":object.name().c_str(),
            hierarchy_flat_depth_,kind,state,has_children,
            hierarchy_expanded_ids_.contains(object.id())||hierarchy_force_open_ids_.contains(object.id())||hierarchy_filter_active_,
            selection_.contains(object.id())&&!selection_.model_node(),scene_->game_object_active_in_hierarchy(object.id()),ui_icon});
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
            nexus::editor::hierarchy_select_context(selection_,object.id());
            hierarchy_selection_anchor_=object.id();
            hierarchy_pending_selection_id_={};
            project_panel_.show_game_object_inspector();
            hierarchy_context_target_ =
                nexus::editor::hierarchy_create_target(
                    current_command_scope(),
                    nexus::editor::HierarchyCreateRegion::ObjectRow,
                    object.id());
        }
        hierarchy_force_open_ids_.erase(object.id());
        const ImVec2 hierarchy_item_min = ImGui::GetItemRectMin();
        const ImVec2 hierarchy_item_max = ImGui::GetItemRectMax();
        if(ImGui::IsItemHovered()) ImGui::SetTooltip("%s\n%s",object.name().c_str(),
            nexus::editor::i18n::text(model?"Model Instance (GameObject)":"Scene GameObject"));
        if(row.arrow_clicked) hierarchy_pending_selection_id_={};
        if (row_left_clicked && !row_double_clicked) {
            hierarchy_pending_selection_id_ = object.id();
            hierarchy_pending_ctrl_ = ImGui::GetIO().KeyCtrl;
            hierarchy_pending_shift_ = ImGui::GetIO().KeyShift;
        }
        if (row_double_clicked) {
            hierarchy_pending_selection_id_ = {};
            select_game_object(object.id());
            hierarchy_selection_anchor_ = object.id();
            if (hierarchy_last_focus_id_ == object.id())
                hierarchy_close_focus_ = !hierarchy_close_focus_;
            else
                hierarchy_close_focus_ = false;
            hierarchy_last_focus_id_ = object.id();
            scene_focus_requested_ = true;
        }

        if (!hierarchy_drag_cancelled_ && authoring_edits_allowed() &&
            ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID)) {
            start_hierarchy_object_drag(object);
            ImGui::EndDragDropSource();
        }
        if (ImGui::BeginDragDropTarget()) {
            if (const auto* payload=ImGui::AcceptDragDropPayload(nexus::editor::kHierarchyObjectDragPayload,
                ImGuiDragDropFlags_AcceptBeforeDelivery)) {
                const float height=hierarchy_item_max.y-hierarchy_item_min.y;
                const float y=ImGui::GetIO().MousePos.y-hierarchy_item_min.y;
                using Zone=nexus::editor::HierarchyReparentDropZone;
                const auto zone=y<height/3?Zone::Above:y>height*2/3?Zone::Below:Zone::Onto;
                accept_hierarchy_object_drop(*payload,object.id(),zone,hierarchy_item_min,hierarchy_item_max);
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
            if (const ImGuiPayload* payload =
                    ImGui::AcceptDragDropPayload(
                        EditorProjectPanel::kModelDragPayload,
                        ImGuiDragDropFlags_AcceptBeforeDelivery)) {
                const float height=hierarchy_item_max.y-hierarchy_item_min.y;
                const float y=ImGui::GetIO().MousePos.y-hierarchy_item_min.y;
                using Zone=nexus::editor::HierarchyReparentDropZone;
                const auto zone=y<height/3?Zone::Above:y>height*2/3?Zone::Below:Zone::Onto;
                const auto location=scene_->query_hierarchy_location(object.id());
                if(location) {
                    const auto target=nexus::editor::model_hierarchy_drop_location(object.id(),*location,
                        object.children().size(),0,zone);
                    auto* draw=ImGui::GetWindowDrawList();
                    const auto color=ImGui::GetColorU32(ImGuiCol_DragDropTarget);
                    if(zone==Zone::Onto) draw->AddRect(hierarchy_item_min,hierarchy_item_max,color,2.0f,ImDrawFlags_None,2.0f);
                    else {
                        float line=zone==Zone::Above?hierarchy_item_min.y:hierarchy_item_max.y;
                        draw->AddLine(ImVec2(hierarchy_item_min.x,line),ImVec2(hierarchy_item_max.x,line),color,2);
                    }
                    accept_model_instance_drop(*payload,target);
                    hierarchy_drag_hovered_=true;
                    if(hierarchy_drag_assist_.expand(object.id(),!hierarchy_expanded_ids_.contains(object.id()),
                        zone==Zone::Onto && authoring_edits_allowed(),ImGui::GetTime()))
                        hierarchy_expanded_ids_.insert(object.id());
                }
            }
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(
                    EditorProjectPanel::kProjectAssetDragPayload)) {
                const char* path = static_cast<const char*>(payload->Data);
                if (path && (std::filesystem::path(path).extension() == ".prefab" ||
                    std::filesystem::path(path).extension() == ".nprefab"))
                    instantiate_prefab_from_path(std::filesystem::path(path), object.id());
                else if (path && std::filesystem::path(path).extension() == ".cs" && payload->IsDelivery())
                    attach_script_from_path(object, std::filesystem::path(path));
            }
            ImGui::EndDragDropTarget();
        }

    }

    ImGui::PopID();
}

void EditorLayer::rebuild_hierarchy_filter() {
    hierarchy_visible_objects_.clear();
    hierarchy_direct_matches_.clear();
    hierarchy_visible_model_nodes_.clear();
    std::string query = hierarchy_search_buffer_.data();
    std::transform(query.begin(), query.end(), query.begin(),
        [](unsigned char value) {
            return static_cast<char>(std::tolower(value));
        });
    hierarchy_filter_active_ = !query.empty() ||
        hierarchy_component_filter_ != HierarchyComponentFilter::All;
    if (!hierarchy_filter_active_ || scene_ == nullptr) return;

    const auto name_matches = [&query](const std::string& name) {
        return nexus::editor::hierarchy_name_matches(name, query);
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

    for (const std::unique_ptr<GameObject>& object : scene_->game_objects()) {
        if (!object) continue;
        if (component_matches(*object) && name_matches(object->name())) {
            hierarchy_visible_objects_.insert(object->id());
            hierarchy_direct_matches_.insert(object->id());
        }
        const bool search_model_nodes = !query.empty() &&
            (hierarchy_component_filter_ == HierarchyComponentFilter::All ||
             hierarchy_component_filter_ == HierarchyComponentFilter::Model);
        const ModelComponent* model = object->component<ModelComponent>();
        const ModelInstance* instance =
            model != nullptr ? model->runtime_instance() : nullptr;
        if (!search_model_nodes || instance == nullptr) continue;
        auto& visible_nodes = hierarchy_visible_model_nodes_[object->id()];
        visible_nodes = nexus::editor::hierarchy_model_node_paths(
            instance->nodes(), query);
        if (!visible_nodes.empty())
            hierarchy_visible_objects_.insert(object->id());
        if (visible_nodes.empty() ||
            hierarchy_direct_matches_.contains(object->id())) {
            hierarchy_visible_model_nodes_.erase(object->id());
        }
    }

    const std::vector<GameObjectId> matches(
        hierarchy_visible_objects_.begin(),
        hierarchy_visible_objects_.end());
    for (const GameObjectId& id : matches) {
        const GameObject* object = scene_->game_object(id);
        std::unordered_set<GameObjectId> visited;
        while (object != nullptr && object->parent_id().valid() &&
               visited.insert(object->id()).second) {
            hierarchy_visible_objects_.insert(object->parent_id());
            object = scene_->game_object(object->parent_id());
        }
    }
}

bool EditorLayer::hierarchy_object_visible(
    const GameObjectId& id) const {
    return !hierarchy_filter_active_ ||
        hierarchy_visible_objects_.contains(id);
}

void EditorLayer::draw_hierarchy() {
    const auto hierarchy_started=std::chrono::steady_clock::now();
    if (renaming_game_object_id_.valid() &&
        (!scene_ || !scene_->game_object(renaming_game_object_id_))) {
        auto context = command_context();
        if (edit_session_.active()) edit_session_.cancel_edit(context);
        renaming_game_object_id_ = {};
        hierarchy_rename_focus_requested_ = false;
        hierarchy_rename_activated_ = false;
        inspector_name_object_id_ = {};
        inspector_name_before_.clear();
        inspector_name_changed_ = false;
    }
    ImGui::Begin(nexus::editor::i18n::window("Hierarchy"));
    ImGui::SetNextItemWidth(-150.0f);
    ImGui::InputTextWithHint(
        "##HierarchySearch", nexus::editor::i18n::text("Search by name..."),
        hierarchy_search_buffer_.data(),
        hierarchy_search_buffer_.size());
    ImGui::SameLine();
    const char* component_filters[] = {
        nexus::editor::i18n::text("All Components"),
        nexus::editor::i18n::text("Transform"),
        nexus::editor::i18n::text("Mesh Renderer"),
        nexus::editor::i18n::text("Model"),
        nexus::editor::i18n::text("Camera"),
        nexus::editor::i18n::text("Directional Light")};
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

    if (scene_ == nullptr) {
        ImGui::TextDisabled("%s", nexus::editor::i18n::text("No scene loaded"));
        ImGui::End();
        return;
    }

    validate_selection();
    const bool hierarchy_keyboard_active = nexus::editor::hierarchy_keyboard_allowed({
        ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows),
        routed_input_.editor_shortcuts_allowed,
        ImGui::GetIO().WantTextInput,
        ImGui::IsAnyItemActive(),
        ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId),
        renaming_game_object_id_.valid(),
        !ImGui::GetIO().AppFocusLost});
    hierarchy_object_drop_.reset();
    hierarchy_drag_hovered_=false;
    if(const auto* payload=ImGui::GetDragDropPayload();payload && payload->IsDataType(nexus::editor::kHierarchyObjectDragPayload)) {
        if(ImGui::IsKeyPressed(ImGuiKey_Escape,false)||ImGui::GetIO().AppFocusLost||!authoring_edits_allowed()) {
            hierarchy_drag_cancelled_=true;
            hierarchy_drag_payload_.clear();hierarchy_drag_assist_.reset();ImGui::ClearDragDrop();
        }
    } else if(!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        hierarchy_drag_cancelled_=false;hierarchy_drag_payload_.clear();hierarchy_drag_assist_.reset();
    }
    for(const auto key:{ImGuiKey_UpArrow,ImGuiKey_DownArrow,ImGuiKey_LeftArrow,ImGuiKey_RightArrow}) {
        const auto* data=ImGui::GetKeyData(key);
        if(data->Down && data->DownDuration==0.0f)
            NEXUS_TRACE("HierarchyNavigationInput Key={} Allowed={} Focused={} Routed={} Text={} ActiveId={} Popup={} Rename={} Owner={}",
                static_cast<int>(key),hierarchy_keyboard_active,
                ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows),routed_input_.editor_shortcuts_allowed,
                ImGui::GetIO().WantTextInput,GImGui->ActiveId,
                ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopupId),renaming_game_object_id_.valid(),ImGui::GetKeyOwner(key));
    }
    if (hierarchy_keyboard_active && !selection_.model_node() && authoring_edits_allowed()) {
        const auto& io=ImGui::GetIO();
        if(selection_.size()==1 && ImGui::IsKeyPressed(ImGuiKey_F2,false))
            if(auto* object=scene_->game_object(selection_.primary_id())) begin_rename_game_object(*object);
        if(ImGui::IsKeyPressed(ImGuiKey_Delete,false)) request_hierarchy_delete_selection();
        if(io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_D,false)) duplicate_selected_object();
        if(io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_C,false)) copy_selected_game_objects();
        if(io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_X,false) &&
            hierarchy_selection_can_delete() && copy_selected_game_objects())
            request_hierarchy_delete_selection();
        if(io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_V,false) &&
            hierarchy_clipboard_scope_==current_command_scope() && !hierarchy_clipboard_snapshots_.empty()) {
            hierarchy_paste_requested_=true;
            hierarchy_paste_parent_.reset();
        }
    }

    validate_selection();
    rebuild_hierarchy_filter();
    std::erase_if(hierarchy_expanded_ids_,[&](const auto& id){return !scene_->game_object(id);});
    std::erase_if(hierarchy_expanded_model_nodes_,[&](const auto& entry){return !scene_->game_object(entry.first);});
    std::erase_if(hierarchy_observation_.expanded_nodes,[&](const auto& value){return !scene_->game_object(GameObjectId::from_string(value.object_id));});
    for(auto it=hierarchy_restore_nodes_.begin();it!=hierarchy_restore_nodes_.end();) {
        const auto* object=scene_->game_object(it->first);
        const auto* model=object?object->component<ModelComponent>():nullptr;
        const auto* instance=model?model->runtime_instance():nullptr;
        if(!object || !model || !model->model_ref().valid()) {it=hierarchy_restore_nodes_.erase(it);continue;}
        if(!instance) {
            const bool missing=std::any_of(scene_->missing_model_instances().begin(),scene_->missing_model_instances().end(),
                [&](const auto& value){return value.game_object_id==it->first;});
            if(missing) it=hierarchy_restore_nodes_.erase(it); else ++it;
            continue;
        }
        for(uint32_t node=0;node<instance->nodes().size();++node)
            if(it->second.contains(instance->nodes()[node].source_node_path)) hierarchy_expanded_model_nodes_[it->first].insert(node);
        it=hierarchy_restore_nodes_.erase(it);
    }
    const auto title=scene_document_.path().empty()?std::string(nexus::editor::i18n::text("Untitled Scene")):
        nexus::core::path_to_utf8(scene_document_.path().stem());
    ImGui::PushID("HierarchySceneHeader");
    nexus::editor::draw_hierarchy_row({title.c_str(),0,nexus::editor::HierarchyRowKind::Scene});
    if(scene_modified()) {
        auto* draw=ImGui::GetWindowDrawList(); const auto p=ImGui::GetItemRectMax();
        draw->AddText(ImVec2(p.x-EditorTheme::px(15),ImGui::GetItemRectMin().y),ImGui::GetColorU32(EditorTheme::color(EditorTheme::ColorToken::Warning)),"*");
    }
    if(ImGui::IsItemHovered()) ImGui::SetTooltip("%s",scene_document_.path().empty()?title.c_str():nexus::core::path_to_utf8(scene_document_.path()).c_str());
    if(ImGui::BeginDragDropTarget()) {
        const auto min=ImGui::GetItemRectMin(),max=ImGui::GetItemRectMax();
        if(const auto* payload=ImGui::AcceptDragDropPayload(nexus::editor::kHierarchyObjectDragPayload,ImGuiDragDropFlags_AcceptBeforeDelivery))
            accept_hierarchy_object_drop(*payload,{},nexus::editor::HierarchyReparentDropZone::RootEnd,min,max);
        if(const auto* payload=ImGui::AcceptDragDropPayload(EditorProjectPanel::kModelDragPayload,ImGuiDragDropFlags_AcceptBeforeDelivery)) {
            std::size_t count=0;for(const auto& item:scene_->game_objects())if(item&&!item->parent_id().valid())++count;
            accept_model_instance_drop(*payload,{{},count});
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
        (payload->IsDataType(nexus::editor::kHierarchyObjectDragPayload)||payload->IsDataType(EditorProjectPanel::kModelDragPayload))) {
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
    rows.reserve(scene_->game_objects().size());
    size_t root_count = 0;
    for (const std::unique_ptr<GameObject>& object : scene_->game_objects()) {
        if (!object || (object->parent_id().valid() &&
            scene_->game_object(object->parent_id()))) continue;
        ++root_count;
        append_hierarchy_object_rows(object->id(), 0, rows);
    }
    if(hierarchy_keyboard_active && !ImGui::GetIO().KeyCtrl && !ImGui::GetIO().KeyAlt) {
        using Direction=nexus::editor::HierarchyDirection;
        std::optional<Direction> direction;
        if(ImGui::IsKeyPressed(ImGuiKey_UpArrow)) direction=Direction::Up;
        else if(ImGui::IsKeyPressed(ImGuiKey_DownArrow)) direction=Direction::Down;
        else if(ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) direction=Direction::Left;
        else if(ImGui::IsKeyPressed(ImGuiKey_RightArrow)) direction=Direction::Right;
        if(direction) {
            std::vector<nexus::editor::HierarchyNavigationRow> navigation;
            navigation.reserve(rows.size()); std::optional<std::size_t> current;
            for(std::size_t i=0;i<rows.size();++i) {
                const auto& row=rows[i]; bool children=false,open=false;
                const auto* object=scene_->game_object(row.object_id);
                const auto* model=object?object->component<ModelComponent>():nullptr;
                const auto* instance=model?model->runtime_instance():nullptr;
                if(row.model_node && instance && row.model_node_index<instance->nodes().size()) {
                    children=!instance->nodes()[row.model_node_index].children.empty();
                    open=hierarchy_filter_active_ || hierarchy_expanded_model_nodes_[row.object_id].contains(row.model_node_index);
                } else if(object) {
                    children=!object->children().empty() || (instance && instance->root_node()<instance->nodes().size());
                    open=hierarchy_filter_active_ || hierarchy_expanded_ids_.contains(row.object_id) || hierarchy_force_open_ids_.contains(row.object_id);
                }
                navigation.push_back({row.object_id,row.model_node_index,row.depth,row.model_node,children,open});
                const auto& selected=selection_.model_node();
                if(row.model_node ? selected && selected->game_object_id==row.object_id && selected->node_index==row.model_node_index :
                    !selected && selection_.primary_id()==row.object_id) current=i;
            }
            auto action=nexus::editor::hierarchy_navigate(navigation,current,*direction);
            NEXUS_TRACE("HierarchyNavigationResult Rows={} Current={} Selected={} Expanded={}",rows.size(),
                current?static_cast<int>(*current):-1,action.selected?static_cast<int>(*action.selected):-1,
                action.expanded?static_cast<int>(*action.expanded):-1);
            if(action.expanded && current && !hierarchy_filter_active_) {
                const auto& row=rows[*current];
                if(row.model_node) {
                    auto& expanded=hierarchy_expanded_model_nodes_[row.object_id];
                    if(*action.expanded) expanded.insert(row.model_node_index); else expanded.erase(row.model_node_index);
                    const auto* object=scene_->game_object(row.object_id);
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
                // Shift ranges are GameObjects only; never promote a source node into editable selection.
                if(range && rows[index].model_node) {
                    if(*direction==Direction::Down) while(index+1<rows.size() && rows[index].model_node) ++index;
                    else while(index>0 && rows[index].model_node) --index;
                }
                const auto& row=rows[index];
                if(row.model_node) {
                    selection_.select_model_node(row.object_id,row.model_node_index);
                    hierarchy_selection_anchor_={};
                } else nexus::editor::hierarchy_select_click(selection_,hierarchy_drawn_ids_,hierarchy_selection_anchor_,row.object_id,false,range);
                project_panel_.show_game_object_inspector();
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
            const float y=static_cast<float>(i)*nexus::editor::hierarchy_row_stride();
            const float height=std::max(nexus::editor::hierarchy_row_stride(),ImGui::GetContentRegionAvail().y);
            const float scroll=ImGui::GetScrollY();
            if(y<scroll || y+nexus::editor::hierarchy_row_stride()>scroll+height)
                ImGui::SetScrollY(std::max(0.0f,y-height*.5f));
            break;
        }
        hierarchy_reveal_id_={}; hierarchy_reveal_node_.reset();
        hierarchy_restore_scroll_.reset();
    }
    std::size_t hierarchy_visible_row_count=0;
    if (rows.empty()) {
        ImGui::TextDisabled(
            "%s", hierarchy_filter_active_
                ? nexus::editor::i18n::text("No matching GameObjects")
                : nexus::editor::i18n::text("Scene is empty"));
    } else {
        const float row_height = nexus::editor::hierarchy_row_stride();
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
                if (item.model_node) draw_flat_model_node(item);
                else if (GameObject* object = scene_->game_object(item.object_id))
                    draw_game_object_node(*object);
                ImGui::SetCursorPosY(
                    std::max(ImGui::GetCursorPosY(), before_y + row_height));
            }
        }
        hierarchy_flat_mode_ = false;
        if (command_history_trace_frame_ % 120 == 0)
            NEXUS_TRACE("Hierarchy FlatRows={} VisibleRows={}",
                rows.size(), visible_rows);
    }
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
        if (scene_->game_object(id)) {
            nexus::editor::hierarchy_select_click(selection_,hierarchy_drawn_ids_,
                hierarchy_selection_anchor_,id,hierarchy_pending_ctrl_,hierarchy_pending_shift_);
            project_panel_.show_game_object_inspector();
        }
        hierarchy_pending_selection_id_ = {};
    }
    const ImVec2 drop_size(
        ImGui::GetContentRegionAvail().x,
        std::max(24.0f, ImGui::GetContentRegionAvail().y));
    ImGui::InvisibleButton("##HierarchyRootDrop", drop_size);
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
        selection_.clear();
        hierarchy_selection_anchor_={};
    }
    const ImVec2 root_mouse = ImGui::GetMousePos();
    const ImVec2 root_min = ImGui::GetItemRectMin();
    const ImVec2 root_max = ImGui::GetItemRectMax();
    if (hierarchy_right_click_available_ && !hierarchy_row_right_clicked_ &&
        root_mouse.x >= root_min.x && root_mouse.x < root_max.x &&
        root_mouse.y >= root_min.y && root_mouse.y < root_max.y &&
        ImGui::GetCurrentWindow()->ClipRect.Contains(root_mouse)) {
        hierarchy_context_target_ =
            nexus::editor::hierarchy_create_target(
                current_command_scope(),
                nexus::editor::HierarchyCreateRegion::Background);
        hierarchy_context_source_node_=false;
        hierarchy_row_right_clicked_ = true;
    }
    if (ImGui::BeginDragDropTarget()) {
        if (const auto* payload=ImGui::AcceptDragDropPayload(nexus::editor::kHierarchyObjectDragPayload,
            ImGuiDragDropFlags_AcceptBeforeDelivery))
            accept_hierarchy_object_drop(*payload,{},nexus::editor::HierarchyReparentDropZone::RootEnd,root_min,root_max);
        if (const auto* payload=ImGui::AcceptDragDropPayload(EditorProjectPanel::kModelDragPayload,
                ImGuiDragDropFlags_AcceptBeforeDelivery))
            accept_model_instance_drop(*payload,{{},root_count});
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(
                EditorProjectPanel::kProjectAssetDragPayload)) {
            const char* path = static_cast<const char*>(payload->Data);
            if (path && (std::filesystem::path(path).extension() == ".prefab" ||
                std::filesystem::path(path).extension() == ".nprefab"))
                instantiate_prefab_from_path(std::filesystem::path(path));
        }
        ImGui::EndDragDropTarget();
    }

    if (hierarchy_row_right_clicked_)
        ImGui::OpenPopup("HierarchyContextMenu");
    if (ImGui::BeginPopup("HierarchyContextMenu")) {
        const auto target = hierarchy_context_target_;
        if(hierarchy_context_source_node_) {
            ImGui::TextDisabled("%s",nexus::editor::i18n::text("Imported source node; not a GameObject."));
            ImGui::TextDisabled("%s",nexus::editor::i18n::text("Select its owner to edit Transform or components."));
            const bool valid=target.scope==current_command_scope() && scene_->game_object(target.parent_id);
            if(ImGui::MenuItem(nexus::editor::i18n::text("Select Owner"),nullptr,false,valid)) select_game_object(target.parent_id);
        } else if (target.parent_id.valid()) {
            GameObject* object = scene_->game_object(target.parent_id);
            if (object && nexus::editor::validate_hierarchy_create_target(
                    target, current_command_scope(),
                    [&](GameObjectId id) {
                        return scene_->game_object(id) != nullptr;
                    }).success) {
                if (!selection_.contains(object->id()) || selection_.model_node())
                    select_game_object(object->id());
                const bool single=selection_.size()==1;
                const bool editable=authoring_edits_allowed();
                if(!single) ImGui::TextDisabled("%s",nexus::editor::i18n::text("Multiple selection: Rename, Duplicate, Create Child and Save as Prefab require one object."));
                ImGui::BeginDisabled(!single || !editable);
                draw_hierarchy_create_menu(target, true);
                ImGui::EndDisabled();
                ImGui::Separator();
                if (ImGui::MenuItem(nexus::editor::i18n::text("Rename"), "F2",false,single&&editable))
                    begin_rename_game_object(*object);
                if (ImGui::MenuItem(
                        nexus::editor::i18n::text("Save as Prefab"), nullptr,
                        false, editable&&single))
                    hierarchy_save_prefab_request_ =
                        nexus::editor::hierarchy_prefab_save_request(
                            current_command_scope(), object->id());
                const bool protected_runtime_object =
                    object->component<CameraComponent>() != nullptr ||
                    object->component<DirectionalLightComponent>() != nullptr;
                if (ImGui::MenuItem(nexus::editor::i18n::text("Duplicate"), "Ctrl+D", false,
                        editable&&single&&!protected_runtime_object))
                    hierarchy_duplicate_request_ = object->id();
                if(protected_runtime_object) ImGui::TextDisabled("%s",nexus::editor::i18n::text("Camera and Directional Light are protected from Delete and Duplicate."));
                ImGui::Separator();
                if(ImGui::MenuItem(nexus::editor::i18n::text("Copy"),"Ctrl+C",false,editable&&!selection_.empty()))
                    copy_selected_game_objects();
                if(ImGui::MenuItem(nexus::editor::i18n::text("Cut"),"Ctrl+X",false,hierarchy_selection_can_delete()) && copy_selected_game_objects())
                    request_hierarchy_delete_selection();
                const bool can_paste=editable && hierarchy_clipboard_scope_==current_command_scope() && !hierarchy_clipboard_snapshots_.empty();
                if(ImGui::MenuItem(nexus::editor::i18n::text("Paste"),"Ctrl+V",false,can_paste)) {
                    hierarchy_paste_requested_=true; hierarchy_paste_parent_.reset();
                }
                if (ImGui::MenuItem(nexus::editor::i18n::text("Delete"), "Delete", false,
                        hierarchy_selection_can_delete()))
                    request_hierarchy_delete_selection();
                if(editable && !hierarchy_selection_can_delete() && !protected_runtime_object)
                    ImGui::TextDisabled("%s",nexus::editor::i18n::text("Selection contains protected objects; Delete and Cut are unavailable."));
            } else {
                ImGui::CloseCurrentPopup();
            }
        } else {
            draw_hierarchy_create_menu(target, false);
            ImGui::Separator();
            const bool can_paste=authoring_edits_allowed() && hierarchy_clipboard_scope_==current_command_scope() && !hierarchy_clipboard_snapshots_.empty();
            if(ImGui::MenuItem(nexus::editor::i18n::text("Paste"),"Ctrl+V",false,can_paste)) {
                hierarchy_paste_requested_=true;hierarchy_paste_parent_=GameObjectId{};
            }
        }
        ImGui::EndPopup();
    }

    if (hierarchy_reparent_request_)
        submit_hierarchy_reparent(*hierarchy_reparent_request_);
    if(hierarchy_object_drop_ && !hierarchy_drag_cancelled_) {
        auto drop=std::move(*hierarchy_object_drop_);hierarchy_object_drop_.reset();
        if(drop.scope==current_command_scope() && drop.changed) {
            const auto count=scene_->game_objects().size();
            const auto undo_before=command_stack_.undo_count();
            std::vector<glm::mat4> worlds;
            for(const auto& request:drop.requests) {
                const auto state=query_reparent_transform(request.object_id);worlds.push_back(state?state->world:glm::mat4(1));
            }
            auto context=command_context();
            std::unique_ptr<nexus::editor::IEditorCommand> command;
            if(drop.requests.size()==1) command=std::make_unique<nexus::editor::ReparentGameObjectCommand>(
                context.project_id,context.scene_id,context.scene_generation,drop.requests[0]);
            else command=std::make_unique<nexus::editor::BatchReparentGameObjectsCommand>(drop.scope,drop.requests);
            const auto result=command_stack_.execute(std::move(command),context);
            if(!result.success && !result.reported)NEXUS_WARN("Hierarchy move rejected: {}",result.error);
            if(result.success)for(std::size_t i=0;i<drop.requests.size();++i) {
                const auto location=query_reparent_location(drop.requests[i].object_id);
                const auto state=query_reparent_transform(drop.requests[i].object_id);
                float error=0;
                if(state)for(int c=0;c<4;++c)for(int r=0;r<4;++r)error=std::max(error,std::abs(worlds[i][c][r]-state->world[c][r]));
                NEXUS_TRACE("HierarchyDropResult ObjectId='{}' Parent='{}' Sibling={} WorldError={} ObjectsBefore={} ObjectsAfter={} UndoBefore={} UndoAfter={} Roots={}",
                    drop.requests[i].object_id.value(),location?location->parent_id.value():"Missing",location?location->sibling_index:0,
                    error,count,scene_->game_objects().size(),undo_before,command_stack_.undo_count(),drop.requests.size());
            }
            validate_selection();
        }
    }
    if(!hierarchy_drag_hovered_)hierarchy_drag_assist_.hover={};
    if (hierarchy_duplicate_request_.valid()) {
        duplicate_object_with_command(hierarchy_duplicate_request_);
    }
    if (hierarchy_delete_request_.valid()) {
        const GameObjectId deleted = hierarchy_delete_request_;
        auto context = command_context();
        const auto result = command_stack_.execute(
            std::make_unique<nexus::editor::DeleteGameObjectCommand>(
                context.scene_id, deleted), context);
        if (!result.success && !result.reported)
            NEXUS_ERROR("Delete GameObject failed: {}", result.error);
    }
    if (hierarchy_save_prefab_request_) {
        auto request = std::move(*hierarchy_save_prefab_request_);
        hierarchy_save_prefab_request_.reset();
        save_hierarchy_object_as_prefab(request);
    }
    if (!hierarchy_multi_delete_requests_.empty()) {
        auto context = command_context();
        std::vector<std::unique_ptr<nexus::editor::IEditorCommand>> commands;
        commands.reserve(hierarchy_multi_delete_requests_.size());
        for (const GameObjectId& id : hierarchy_multi_delete_requests_) {
            if (scene_->game_object(id))
                commands.push_back(
                    std::make_unique<nexus::editor::DeleteGameObjectCommand>(
                        context.scene_id, id));
        }
        std::unique_ptr<nexus::editor::IEditorCommand> operation;
        if (commands.size() == 1)
            operation = std::move(commands.front());
        else if (!commands.empty())
            operation = std::make_unique<nexus::editor::HierarchyCommandGroup>(
                "Delete GameObjects", context.scene_id, std::move(commands));
        const auto result = operation
            ? command_stack_.execute(std::move(operation), context)
            : nexus::editor::EditorCommandResult::no_change();
        if (!result.success && !result.reported)
            NEXUS_ERROR("Delete GameObject failed: {}", result.error);
    }
    hierarchy_multi_delete_requests_.clear();
    if (hierarchy_paste_requested_) {
        hierarchy_paste_requested_ = false;
        paste_game_objects_from_clipboard(hierarchy_paste_parent_);
        hierarchy_paste_parent_.reset();
    }

    ImGui::PopStyleVar();
    ImGui::EndChild();
    ImGui::End();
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
        NEXUS_TRACE("HierarchyStats SceneGeneration={} ObjectCount={} Frames={} Samples={} FlatRowsAvg={} DrawnRowsAvg={} ListRebuild={} ListReuse=0 SearchRebuild={} CpuP50Ms={:.4f} CpuP95Ms={:.4f} CpuMaxMs={:.4f}",
            command_scene_generation_,scene_?scene_->game_objects().size():0,hierarchy_stats_rebuilds_,hierarchy_cpu_samples_.size(),
            static_cast<double>(hierarchy_stats_rows_)/hierarchy_stats_rebuilds_,
            static_cast<double>(hierarchy_stats_drawn_)/hierarchy_stats_rebuilds_,hierarchy_stats_rebuilds_,hierarchy_stats_search_rebuilds_,
            percentile(.5),percentile(.95),hierarchy_cpu_samples_.back());
        hierarchy_cpu_samples_.clear();hierarchy_stats_rows_=hierarchy_stats_drawn_=0;
        hierarchy_stats_rebuilds_=hierarchy_stats_search_rebuilds_=0;hierarchy_stats_time_=now;
    }
}

bool EditorLayer::copy_selected_game_objects() {
    if (!scene_ || !authoring_edits_allowed() || selection_.model_node()) return false;
    std::vector<nexus::scene::GameObjectSubtreeSnapshot> captured;
    for (const auto& id : selection_.selected_ids()) {
        const auto* object = scene_->game_object(id);
        if (!object) continue;
        bool nested = false;
        for (std::size_t depth = 0; object && depth <= scene_->game_objects().size(); ++depth) {
            const auto parent = object->parent_id();
            if (selection_.contains(parent)) { nested = true; break; }
            object = scene_->game_object(parent);
        }
        if (nested) continue;
        std::string error;
        auto snapshot = nexus::scene::capture_subtree(*scene_, id, &error);
        if (!snapshot) { NEXUS_WARN("Clipboard capture failed: {}", error); return false; }
        captured.push_back(std::move(*snapshot));
    }
    if (!captured.empty()) {
        hierarchy_clipboard_snapshots_ = std::move(captured);
        hierarchy_clipboard_scope_ = current_command_scope();
        return true;
    }
    return false;
}

void EditorLayer::paste_game_objects_from_clipboard(std::optional<GameObjectId> parent) {
    if (!scene_ || !authoring_edits_allowed()) return;
    // Hierarchy keeps sibling-paste semantics; UI Editor supplies an explicit UI parent.
        if (hierarchy_clipboard_scope_ == current_command_scope()) {
            GameObjectId parent_id;
            std::size_t sibling_index = scene_->game_objects().size();
            if (const auto location = scene_->query_hierarchy_location(
                    selection_.primary_id())) {
                parent_id = location->parent_id;
                sibling_index = location->sibling_index + 1;
            }
            if (parent) {
                if (parent->valid() && !scene_->game_object(*parent)) return;
                parent_id = *parent;
                sibling_index = scene_->game_objects().size();
            }
            auto context = command_context();
            std::vector<std::unique_ptr<nexus::editor::IEditorCommand>> commands;
            commands.reserve(hierarchy_clipboard_snapshots_.size());
            for (const auto& snapshot : hierarchy_clipboard_snapshots_)
                commands.push_back(
                    std::make_unique<nexus::editor::DuplicateGameObjectCommand>(
                        context.project_id, context.scene_id, snapshot,
                        parent_id, sibling_index++));
            std::unique_ptr<nexus::editor::IEditorCommand> operation;
            if (commands.size() == 1)
                operation = std::move(commands.front());
            else if (!commands.empty())
                operation = std::make_unique<nexus::editor::HierarchyCommandGroup>(
                    "Paste GameObjects", context.scene_id, std::move(commands));
            if (operation) {
                const auto result = command_stack_.execute(
                    std::move(operation), context);
                if (!result.success && !result.reported)
                    NEXUS_ERROR("Paste GameObject failed: {}", result.error);
            }
        }
}

void EditorLayer::draw_game_object_header(GameObject& object) {
    bool active = object.active();
    if (ImGui::Checkbox("##InspectorObjectActive", &active)) {
        set_game_object_active_with_command(object, active);
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip(active ? "Active" : "Inactive");
    ImGui::SameLine();
    const bool owns_name_edit = inspector_name_transaction_.active() &&
        inspector_name_object_id_ == object.id();
    if (!owns_name_edit && inspector_name_buffer_object_id_ != object.id()) {
        inspector_name_buffer_.fill('\0');
        std::snprintf(
            inspector_name_buffer_.data(), inspector_name_buffer_.size(),
            "%s", object.name().c_str());
        inspector_name_buffer_object_id_ = object.id();
    } else if (!owns_name_edit) {
        // Keep the persistent buffer synchronized with Undo/Redo and external
        // renames, but never overwrite text while ImGui owns the edit.
        const std::string buffered(inspector_name_buffer_.data());
        if (buffered != object.name()) {
            inspector_name_buffer_.fill('\0');
            std::snprintf(
                inspector_name_buffer_.data(), inspector_name_buffer_.size(),
                "%s", object.name().c_str());
        }
    }
    ImGui::SetNextItemWidth(-1.0f);
    const std::string before_frame = object.name();
    const bool name_changed = ImGui::InputText(
            "##GameObjectName",
            inspector_name_buffer_.data(),
            inspector_name_buffer_.size());
    process_inspector_name_item(
        object, before_frame, inspector_name_buffer_.data(), name_changed);
    if (authoring_edits_allowed()) {
        const std::string label = object.layer() == 0 ? "Default (0)" :
            "Layer " + std::to_string(object.layer());
        if (ImGui::BeginCombo("Physics Layer", label.c_str())) {
            for (int layer = 0; layer <= 31; ++layer) {
                const std::string item = layer == 0 ? "Default (0)" :
                    "Layer " + std::to_string(layer);
                if (ImGui::Selectable(item.c_str(), object.layer() == layer)) {
                    auto context = command_context();
                    const auto result = command_stack_.execute(
                        std::make_unique<nexus::editor::SetGameObjectLayerCommand>(
                            context.scene_id, object.id(), object.layer(),
                            static_cast<std::uint8_t>(layer)), context);
                    if (!result.success && !result.reported)
                        NEXUS_ERROR("Cannot change GameObject Layer: {}", result.error);
                }
            }
            ImGui::EndCombo();
        }
    } else {
        ImGui::Text("Physics Layer: %u", static_cast<unsigned>(object.layer()));
    }
}

bool EditorLayer::draw_component_header(
    GameObject& object,
    ComponentType component_type,
    const char* label,
    bool default_open) {
    std::vector<ComponentType> existing;
    for (const auto& descriptor : nexus::editor::component_descriptors())
        if (object.has_component(descriptor.component_type))
            existing.push_back(descriptor.component_type);
    const auto removable = nexus::editor::can_remove_component(
        existing, component_type);

    ImGui::PushID(static_cast<int>(component_type));
    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_AllowOverlap;
    if (default_open) flags |= ImGuiTreeNodeFlags_DefaultOpen;
    const std::string header_label =
        std::string(nexus::editor::icons::component(component_type).empty()?"":"      ") +
        nexus::editor::i18n::text(label) + "###" + label;
    const bool expanded = EditorTheme::section_header(header_label.c_str(), flags);
    const auto header_min=ImGui::GetItemRectMin();
    nexus::editor::icons::draw(*ImGui::GetWindowDrawList(),
        ImVec2(header_min.x+EditorTheme::px(20),header_min.y+2),
        ImGui::GetTextLineHeight(),nexus::editor::icons::component(component_type));
    const float button_width = ImGui::CalcTextSize("...").x +
        ImGui::GetStyle().FramePadding.x * 2.0f;
    ImGui::SameLine(std::max(
        ImGui::GetCursorPosX(),
        ImGui::GetWindowContentRegionMax().x - button_width));
    if (ImGui::SmallButton("...")) ImGui::OpenPopup("ComponentTitleMenu");
    if (ImGui::BeginPopup("ComponentTitleMenu")) {
        const bool can_remove = removable.allowed();
        if (ImGui::MenuItem(nexus::editor::i18n::text("Remove Component"), nullptr, false, can_remove)) {
            inspector_remove_component_request_ = component_type;
            ImGui::CloseCurrentPopup();
        }
        if (!can_remove && ImGui::IsItemHovered(
                ImGuiHoveredFlags_AllowWhenDisabled)) {
            const std::string reason =
                nexus::editor::component_constraint_reason(removable);
            ImGui::SetTooltip("%s", reason.c_str());
        }
        ImGui::EndPopup();
    }
    ImGui::PopID();
    return expanded &&
        inspector_remove_component_request_ != component_type;
}

std::string EditorLayer::inspector_picker_scope(const GameObject& object) const {
    return project_context_.project_uuid + "|" + command_scene_identity_ + "|" +
        std::to_string(command_scene_generation_) + "|" + object.id().value();
}

void EditorLayer::reset_inspector_pickers() {
    for (auto* picker : {&component_picker_, &model_picker_, &material_picker_,
                         &texture_picker_, &font_picker_, &script_picker_}) picker->cancel();
    inspector_add_component_popup_open_ = false;
    inspector_add_component_object_id_ = {};
}

void EditorLayer::open_asset_picker(
    nexus::editor::EditorPickerState& picker, const char* popup,
    const GameObject& object, nexus::assets::AssetType type,
    const std::string& current, bool allow_none) {
    using namespace nexus::editor;
    using nexus::assets::AssetType;
    std::vector<PickerItem> items;
    if (!scene_) return;
    if (allow_none) items.push_back({"action:none",
        type == AssetType::Font ? "Default (Inter)" : i18n::text("None"), {}, {}, true, {}});
    const auto& assets = scene_->asset_manager();
    // Registry snapshot only on opening; no recursive disk scan or per-frame I/O.
    const auto entries = type == AssetType::Model ? assets.artifact_registry().entries() :
        assets.asset_registry().entries();
    for (const auto& entry : entries) {
        if (entry.type != type) continue;
        auto path = entry.relative_path;
        if (type == AssetType::Model) {
            const auto source = assets.reference_source_path(entry.handle.uuid);
            if (!source) continue;
            path = source->lexically_relative(project_context_.assets_root);
            if (path.empty() || path.is_absolute() || *path.begin() == "..") continue;
        }
        items.push_back({entry.handle.uuid, nexus::core::path_to_utf8(path.filename()),
            nexus::core::path_to_utf8(path), nexus::core::path_to_utf8(path.parent_path()),
            !entry.missing, entry.missing ? i18n::text("Missing Asset") : ""});
    }
    picker.open(popup, inspector_picker_scope(object), std::move(items),
        current.empty() && allow_none ? "action:none" : current);
}

void EditorLayer::draw_add_component_popup(GameObject& object) {
    using namespace nexus::editor;
    refresh_script_inspector_manifest();
    ImGui::Spacing(); ImGui::Separator();
    if (ImGui::Button(i18n::text("Add Component"), ImVec2(-1.0f, 0.0f))) {
        auto context = command_context();
        finish_active_edit_session_before_begin(context);
        std::vector<ComponentType> existing;
        for (const auto& descriptor : component_descriptors())
            if (object.has_component(descriptor.component_type)) existing.push_back(descriptor.component_type);
        std::vector<PickerItem> items;
        for (const auto& entry : build_inspector_component_menu(existing, {})) {
            if (!entry.descriptor || entry.descriptor->component_type == ComponentType::Behavior) continue;
            items.push_back({"component:" + std::to_string(static_cast<unsigned>(entry.descriptor->stable_type_id)),
                i18n::text(std::string(entry.descriptor->display_name).c_str()),
                std::string(entry.descriptor->display_name), std::string(entry.descriptor->category),
                entry.enabled(), i18n::text(entry.unavailable_reason.c_str())});
        }
        const auto behavior_constraint = can_add_component(existing, ComponentType::Behavior);
        for (const auto* descriptor : runtime_behavior_registry_.descriptors()) {
            if (!descriptor) continue;
            items.push_back({"behavior:" + descriptor->stable_behavior_type_id.value, descriptor->display_name,
                descriptor->category, "Runtime Behaviors", behavior_constraint.allowed(),
                component_constraint_reason(behavior_constraint)});
        }
        if (const auto* registry = project_panel_.asset_registry()) {
            for (const auto* type : script_inspector_manifest_.available_types(*registry)) {
                const auto source = std::find_if(type->source_asset_uuids.begin(), type->source_asset_uuids.end(),
                    [&](const auto& uuid) {
                        const auto* entry = registry->find_by_uuid(uuid);
                        return entry && !entry->missing && entry->type == nexus::assets::AssetType::CSharpScript;
                    });
                if (source == type->source_asset_uuids.end()) continue;
                items.push_back({"script:" + type->type_id, type->type_name, *source, i18n::text("C# Scripts"),
                    !object.has_component(ComponentType::Script), object.has_component(ComponentType::Script)
                        ? "Only one Script component is currently supported" : ""});
            }
        }
        inspector_add_component_object_id_ = object.id();
        component_picker_.open("AddComponentPopup", inspector_picker_scope(object), std::move(items));
    }
    accept_script_drop(object);
    const auto chosen = draw_editor_picker("AddComponentPopup", i18n::text("Add Component"),
        component_picker_, inspector_picker_scope(object));
    inspector_add_component_popup_open_ = component_picker_.model.active();
    if (!chosen || !scene_ || !authoring_edits_allowed() || inspector_add_component_object_id_ != object.id()) return;
    // Recheck live constraints, never apply a captured pointer or an old object's result.
    std::vector<ComponentType> existing;
    for (const auto& descriptor : component_descriptors())
        if (object.has_component(descriptor.component_type)) existing.push_back(descriptor.component_type);
    if (chosen->starts_with("script:")) {
        if (object.has_component(ComponentType::Script)) return;
        if (const auto* registry = project_panel_.asset_registry())
            for (const auto* type : script_inspector_manifest_.available_types(*registry)) {
                if (*chosen != "script:" + type->type_id) continue;
                const auto source = std::find_if(type->source_asset_uuids.begin(), type->source_asset_uuids.end(),
                    [&](const auto& uuid) {
                        const auto* entry = registry->find_by_uuid(uuid);
                        return entry && !entry->missing && entry->type == nexus::assets::AssetType::CSharpScript;
                    });
                if (source != type->source_asset_uuids.end()) attach_script_type(object, *type, *source);
                return;
            }
    } else if (chosen->starts_with("behavior:")) {
        if (!can_add_component(existing, ComponentType::Behavior).allowed()) return;
        for (const auto* descriptor : runtime_behavior_registry_.descriptors()) {
            if (!descriptor || *chosen != "behavior:" + descriptor->stable_behavior_type_id.value) continue;
            nexus::scene::BehaviorSnapshot snapshot;
            snapshot.behavior_type_id = descriptor->stable_behavior_type_id;
            snapshot.execution_order = descriptor->execution_order;
            for (const auto& property : descriptor->property_descriptors)
                snapshot.serialized_properties.push_back({property.property_id, property.default_value});
            auto context = command_context();
            const auto result = command_stack_.execute(std::make_unique<AddComponentCommand>(
                context.project_id, context.scene_id, context.scene_generation, object.id(),
                ComponentType::Behavior, nexus::scene::ComponentSnapshot{std::move(snapshot)}), context);
            if (!result.success && !result.reported) NEXUS_ERROR("Add Behavior failed: {}", result.error);
            return;
        }
    } else {
        for (const auto& descriptor : component_descriptors()) {
            if (*chosen != "component:" + std::to_string(static_cast<unsigned>(descriptor.stable_type_id))) continue;
            if (!can_add_component(existing, descriptor.component_type).allowed()) return;
            auto context = command_context();
            const auto result = command_stack_.execute(std::make_unique<AddComponentCommand>(
                context.project_id, context.scene_id, context.scene_generation, object.id(),
                descriptor.component_type), context);
            if (!result.success && !result.reported) NEXUS_ERROR("Add Component failed: {}", result.error);
            return;
        }
    }
}

void EditorLayer::submit_inspector_component_commands(GameObject& object) {
    if (!inspector_remove_component_request_) return;
    const ComponentType type = *inspector_remove_component_request_;
    inspector_remove_component_request_.reset();
    auto context = command_context();
    finish_active_edit_session_before_begin(context);
    const auto result = command_stack_.execute(
        std::make_unique<nexus::editor::RemoveComponentCommand>(
            context.project_id, context.scene_id, context.scene_generation,
            object.id(), type),
        context);
    if (!result.success && !result.reported)
        NEXUS_ERROR("Remove Component failed: {}", result.error);
}

void EditorLayer::set_game_object_active_with_command(
    GameObject& object,
    bool active) {
    if (!authoring_edits_allowed()) return;
    if (object.active() == active) return;
    auto context = command_context();
    const auto result = command_stack_.execute(
        std::make_unique<nexus::editor::SetGameObjectActiveCommand>(
            context.scene_id, object.id(), object.active(), active),
        context);
    if (!result.success && !result.reported)
        NEXUS_ERROR("Cannot change GameObject Active: {}", result.error);
}

void EditorLayer::rename_game_object_with_command(
    GameObject& object,
    const std::string& name) {
    if (!authoring_edits_allowed()) return;
    if (name.empty() || object.name() == name) return;
    auto context = command_context();
    const auto result = command_stack_.execute(
        std::make_unique<nexus::editor::RenameGameObjectCommand>(
            context.scene_id, object.id(), object.name(), name),
        context);
    if (!result.success && !result.reported)
        NEXUS_ERROR("Cannot rename GameObject: {}", result.error);
}

void EditorLayer::process_inspector_name_item(
    GameObject& object,
    const std::string& before_frame,
    const std::string& candidate,
    bool value_changed) {
    const bool activated = ImGui::IsItemActivated();
    const bool deactivated = ImGui::IsItemDeactivated() ||
        ImGui::IsItemDeactivatedAfterEdit();
    const bool item_owns_keyboard = ImGui::IsItemActive() ||
        ImGui::IsItemFocused() || deactivated;
    const bool enter = item_owns_keyboard &&
        (ImGui::IsKeyPressed(ImGuiKey_Enter) ||
         ImGui::IsKeyPressed(ImGuiKey_KeypadEnter));
    const bool escape = item_owns_keyboard &&
        ImGui::IsKeyPressed(ImGuiKey_Escape);
    auto context = command_context();

    if (activated) {
        finish_active_edit_session_before_begin(context);
        inspector_name_object_id_ = object.id();
        inspector_name_before_ = before_frame;
        inspector_name_changed_ = false;
        const auto result = inspector_name_transaction_.begin_edit(
            nexus::editor::EditorEditDescriptor{
                .project_uuid = context.project_id,
                .scene_id = context.scene_id,
                .scene_generation = context.scene_generation,
                .game_object_id = object.id(),
                .component_type = ComponentType::Unknown,
                .merge_key = "game-object-name:" + object.id().value(),
                .source = nexus::editor::EditorEditSource::Inspector,
                .before_value = before_frame},
            std::make_unique<nexus::editor::RenameGameObjectCommand>(
                context.scene_id, object.id(), before_frame, before_frame),
            context);
        if (!result.success && !result.reported)
            NEXUS_ERROR("Cannot begin GameObject rename: {}", result.error);
    }

    const bool owns_transaction = inspector_name_transaction_.active() &&
        inspector_name_transaction_.descriptor().source == nexus::editor::EditorEditSource::Inspector &&
        inspector_name_object_id_ == object.id();
    if (escape && owns_transaction) {
        const auto result = inspector_name_transaction_.cancel_edit(context);
        if (!result.success)
            NEXUS_ERROR("Cannot cancel GameObject rename: {}", result.error);
        inspector_name_changed_ = false;
        inspector_name_object_id_ = {};
        inspector_name_before_.clear();
        return;
    }
    // Empty text is a valid temporary editor state. Do not apply it to Scene,
    // but keep the session alive so the user can type a replacement or press
    // Escape. Enter/blur below rejects it by cancelling back to Before.
    if (value_changed && owns_transaction && !candidate.empty()) {
        const auto result = inspector_name_transaction_.preview_update(
            std::string(candidate),
            std::make_unique<nexus::editor::RenameGameObjectCommand>(
                context.scene_id, object.id(), inspector_name_before_,
                candidate),
            context);
        if (result.success) {
            inspector_name_changed_ = true;
        } else {
            NEXUS_ERROR("Cannot update GameObject rename: {}", result.error);
            inspector_name_transaction_.cancel(context);
            inspector_name_changed_ = false;
            inspector_name_object_id_ = {};
            return;
        }
    }

    if (!owns_transaction || (!deactivated && !enter)) return;
    const bool has_change = !candidate.empty() &&
        inspector_name_changed_ && !object.name().empty() &&
        object.name() != inspector_name_before_;
    const auto result = has_change
        ? inspector_name_transaction_.commit(command_stack_, context)
        : inspector_name_transaction_.cancel(context);
    if (!result.success && !result.reported)
        NEXUS_ERROR("Cannot finish GameObject rename: {}", result.error);
    inspector_name_object_id_ = {};
    inspector_name_before_.clear();
    inspector_name_changed_ = false;
}

void EditorLayer::draw_transform_component(
    GameObject& object,
    TransformComponent& component) {
    if (!draw_component_header(
            object, ComponentType::Transform, "Transform"))
        return;

    const Transform before_frame =
        static_cast<const TransformComponent&>(component).local_transform();
    Transform displayed_transform = before_frame;
    ImGui::SetCursorPosX(
        std::max(ImGui::GetCursorPosX(),
            ImGui::GetWindowContentRegionMax().x -
                EditorTheme::px(48.0f)));
    if (ImGui::SmallButton("Reset")) reset_selected_transform(object);

    float position[3] = {
        displayed_transform.position.x,
        displayed_transform.position.y,
        displayed_transform.position.z};
    const glm::vec3 rotation_degrees =
        displayed_transform.euler_degrees();
    float rotation[3] = {
        rotation_degrees.x, rotation_degrees.y, rotation_degrees.z};
    float scale[3] = {
        displayed_transform.scale.x,
        displayed_transform.scale.y,
        displayed_transform.scale.z};
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding,
        EditorTheme::size(4.0f, 2.0f));
    if (ImGui::BeginTable("##TransformFields", 2,
            ImGuiTableFlags_SizingStretchProp |
            ImGuiTableFlags_NoSavedSettings)) {
        ImGui::TableSetupColumn(
            "Label", ImGuiTableColumnFlags_WidthFixed,
            EditorTheme::px(68.0f));
        ImGui::TableSetupColumn(
            "Value", ImGuiTableColumnFlags_WidthStretch);

        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(nexus::editor::i18n::text("Position"));
        ImGui::TableSetColumnIndex(1);
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::PushID("TransformPosition");
        ImGui::PushMultiItemsWidths(3, ImGui::CalcItemWidth());
        for (int axis = 0; axis < 3; ++axis) {
            if (axis != 0) ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
            const bool changed = ImGui::DragFloat(
                axis == 0 ? "##X" : axis == 1 ? "##Y" : "##Z",
                &position[axis], 0.01f);
            ImGui::PopItemWidth();
            if (changed) {
                displayed_transform.position =
                    glm::vec3(position[0], position[1], position[2]);
            }
            process_inspector_transform_item(
                object, before_frame, displayed_transform,
                nexus::editor::TransformCommandOperation::Position,
                changed);
        }
        ImGui::PopID();

        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(nexus::editor::i18n::text("Rotation"));
        ImGui::TableSetColumnIndex(1);
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::PushID("TransformRotation");
        ImGui::PushMultiItemsWidths(3, ImGui::CalcItemWidth());
        for (int axis = 0; axis < 3; ++axis) {
            if (axis != 0) ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
            const bool changed = ImGui::DragFloat(
                axis == 0 ? "##X" : axis == 1 ? "##Y" : "##Z",
                &rotation[axis], 0.1f);
            ImGui::PopItemWidth();
            if (changed) {
                displayed_transform.set_euler_degrees(
                    glm::vec3(rotation[0], rotation[1], rotation[2]));
            }
            process_inspector_transform_item(
                object, before_frame, displayed_transform,
                nexus::editor::TransformCommandOperation::Rotation,
                changed);
        }
        ImGui::PopID();

        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(nexus::editor::i18n::text("Scale"));
        ImGui::TableSetColumnIndex(1);
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::PushID("TransformScale");
        ImGui::PushMultiItemsWidths(3, ImGui::CalcItemWidth());
        for (int axis = 0; axis < 3; ++axis) {
            if (axis != 0) ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
            const bool changed = ImGui::DragFloat(
                axis == 0 ? "##X" : axis == 1 ? "##Y" : "##Z",
                &scale[axis], 0.01f);
            ImGui::PopItemWidth();
            if (changed) {
                displayed_transform.scale =
                    glm::vec3(scale[0], scale[1], scale[2]);
            }
            process_inspector_transform_item(
                object, before_frame, displayed_transform,
                nexus::editor::TransformCommandOperation::Scale,
                changed);
        }
        ImGui::PopID();
        ImGui::EndTable();
    }
    ImGui::PopStyleVar();
}

void EditorLayer::process_inspector_transform_item(
    GameObject& object,
    const Transform& before_frame,
    const Transform& candidate,
    nexus::editor::TransformCommandOperation operation,
    bool value_changed) {
    const bool activated = ImGui::IsItemActivated();
    const bool deactivated = ImGui::IsItemDeactivated() ||
        ImGui::IsItemDeactivatedAfterEdit();
    const bool item_owns_keyboard = ImGui::IsItemActive() ||
        ImGui::IsItemFocused() || deactivated;
    const bool enter = item_owns_keyboard &&
        (ImGui::IsKeyPressed(ImGuiKey_Enter) ||
         ImGui::IsKeyPressed(ImGuiKey_KeypadEnter));
    const bool escape = item_owns_keyboard &&
        ImGui::IsKeyPressed(ImGuiKey_Escape);

    auto context = command_context();
    if (activated) {
        finish_active_edit_session_before_begin(context);
        inspector_transform_object_id_ = object.id();
        inspector_transform_before_ = before_frame;
        inspector_transform_operation_ = operation;
        inspector_transform_changed_ = false;
        auto result = inspector_transform_transaction_.begin_edit(
            nexus::editor::EditorEditDescriptor{
                .project_uuid = context.project_id,
                .scene_id = context.scene_id,
                .scene_generation = context.scene_generation,
                .game_object_id = object.id(),
                .component_type = ComponentType::Transform,
                .transform_operation = operation,
                .merge_key = "transform:" + object.id().value(),
                .source = nexus::editor::EditorEditSource::Inspector,
                .before_value = before_frame},
            std::make_unique<nexus::editor::TransformCommand>(
                context.scene_id, object.id(), before_frame, before_frame,
                operation),
            context);
        if (!result.success && !result.reported)
            NEXUS_ERROR("Cannot begin Inspector Transform edit: {}", result.error);
    }

    const bool owns_transaction = inspector_transform_transaction_.active() &&
        inspector_transform_transaction_.descriptor().source == nexus::editor::EditorEditSource::Inspector &&
        inspector_transform_object_id_ == object.id() &&
        inspector_transform_operation_ == operation;
    if (escape && owns_transaction) {
        const auto result = inspector_transform_transaction_.cancel_edit(context);
        if (!result.success)
            NEXUS_ERROR("Cannot cancel Transform edit: {}", result.error);
        inspector_transform_changed_ = false;
        inspector_transform_object_id_ = {};
        return;
    }
    if (value_changed && owns_transaction) {
        if (!nexus::editor::valid_transform_snapshot(candidate)) {
            auto result = inspector_transform_transaction_.cancel(context);
            if (!result.success)
                NEXUS_ERROR("Cannot cancel invalid Transform edit: {}", result.error);
            inspector_transform_changed_ = false;
            return;
        }
        auto result = inspector_transform_transaction_.preview_update(
            candidate,
            std::make_unique<nexus::editor::TransformCommand>(
                context.scene_id, object.id(), inspector_transform_before_,
                candidate, operation),
            context);
        if (result.success) {
            inspector_transform_changed_ = true;
        } else {
            NEXUS_ERROR("Cannot update Inspector Transform edit: {}", result.error);
            inspector_transform_transaction_.cancel(context);
            inspector_transform_changed_ = false;
            return;
        }
    }

    if (!owns_transaction) return;
    if (deactivated || enter) {
        const TransformComponent* component =
            object.component<TransformComponent>();
        const bool has_change = inspector_transform_changed_ &&
            component != nullptr &&
            !nexus::editor::equal_transform_snapshot(
                inspector_transform_before_, component->local_transform());
        const auto result = has_change
            ? inspector_transform_transaction_.commit(command_stack_, context)
            : inspector_transform_transaction_.cancel(context);
        if (!result.success && !result.reported)
            NEXUS_ERROR("Cannot finish Inspector Transform edit: {}", result.error);
    } else {
        return;
    }
    inspector_transform_changed_ = false;
    inspector_transform_object_id_ = {};
}

void EditorLayer::reset_selected_transform(GameObject& object) {
    TransformComponent* component = object.component<TransformComponent>();
    if (component == nullptr) return;
    const Transform before = component->local_transform();
    const Transform reset{};
    if (nexus::editor::equal_transform_snapshot(before, reset)) return;
    auto context = command_context();
    if (inspector_transform_transaction_.active())
        inspector_transform_transaction_.cancel(context);
    const auto result = command_stack_.execute(
        std::make_unique<nexus::editor::TransformCommand>(
            context.scene_id, object.id(), before, reset,
            nexus::editor::TransformCommandOperation::Reset),
        context);
    if (!result.success && !result.reported)
        NEXUS_ERROR("Cannot reset Transform: {}", result.error);
}

void EditorLayer::draw_model_component(
    GameObject& object,
    ModelComponent& component) {
    if (!draw_component_header(
            object, ComponentType::Model, "ModelComponent"))
        return;
    ImGui::TextDisabled(
        "ModelRef: %s",
        component.model_ref().uuid.empty()
            ? "None" : component.model_ref().uuid.c_str());
    if (const auto path = scene_->asset_manager().reference_source_path(
            component.model_ref().uuid)) {
        ImGui::TextDisabled("Asset: %s", path->filename().string().c_str());
        ImGui::TextWrapped("Path: %s", path->string().c_str());
    }
    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(
                EditorProjectPanel::kModelDragPayload)) {
            if (const auto path=project_panel_.resolve_model_drag(payload->Data,payload->DataSize))
                assign_model_to_object(object.id(), *path);
        }
        ImGui::EndDragDropTarget();
    }
    if (ImGui::Button(nexus::editor::i18n::text("Select Model..."))) {
        auto context = command_context();
        finish_active_edit_session_before_begin(context);
        open_asset_picker(model_picker_, "ModelAssetPicker", object,
            nexus::assets::AssetType::Model, component.model_ref().uuid);
    }
    ImGui::SameLine();
    if (ImGui::Button(nexus::editor::i18n::text("Clear Model"))) {
        const auto* slot = nexus::scene::find_asset_reference_slot(
            ComponentType::Model,
            nexus::scene::ComponentPropertyId::ModelReference, 0);
        if (slot) {
            auto context = command_context();
            const auto result = command_stack_.execute(
                std::make_unique<nexus::editor::SetModelReferenceCommand>(
                    context.project_id, context.scene_id,
                    context.scene_generation, object.id(), *slot,
                    nexus::scene::AssetReferenceValue{
                        component.model_ref().uuid},
                    nexus::scene::AssetReferenceValue{}), context);
            if (!result.success && !result.reported)
                NEXUS_ERROR("Cannot clear Model reference: {}", result.error);
        }
    }
    if (const auto chosen = nexus::editor::draw_editor_picker("ModelAssetPicker",
            nexus::editor::i18n::text("Select Model..."), model_picker_, inspector_picker_scope(object))) {
        const auto& assets = scene_->asset_manager();
        const auto* entry = assets.artifact_registry().find_by_uuid(*chosen);
        const auto path = assets.reference_source_path(*chosen);
        if (entry && !entry->missing && entry->type == nexus::assets::AssetType::Model && path)
            assign_model_to_object(object.id(), *path);
        else NEXUS_WARN("Model picker: selected asset is no longer available; reopen the picker");
    }
    // A Model reference command may RuntimeDetach and destroy the previous
    // ModelInstance while drawing the controls above. Never carry a cached
    // runtime pointer across that Scene mutation.
    ModelInstance* model = component.runtime_instance();
    if (model == nullptr) {
        const bool missing = std::any_of(
            scene_->missing_model_instances().begin(),
            scene_->missing_model_instances().end(),
            [&](const Scene::MissingModelInstance& candidate) {
                return candidate.game_object_id == object.id();
            });
        if (missing) {
            draw_missing_asset_warning(
                "Model",
                component.model_ref().uuid,
                "GameObject placeholder (not rendered)");
        } else {
            ImGui::TextDisabled("Runtime Model Instance is loading");
        }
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

    struct TextureSlot {
        const char* name;
        const AssetHandle* reference;
        nexus::assets::DefaultTextureKind fallback;
    };
    for (const auto& [material_uuid, material] : model->materials()) {
        (void)material_uuid;
        const std::array<TextureSlot, 6> slots{{
            {"Base Color Texture", &material.base_color_texture_ref,
             nexus::assets::DefaultTextureKind::BaseColor},
            {"Normal Texture", &material.normal_texture_ref,
             nexus::assets::DefaultTextureKind::Normal},
            {"Metallic Texture", &material.metallic_texture_ref,
             nexus::assets::DefaultTextureKind::Metallic},
            {"Roughness Texture", &material.roughness_texture_ref,
             nexus::assets::DefaultTextureKind::Roughness},
            {"Occlusion Texture", &material.occlusion_texture_ref,
             nexus::assets::DefaultTextureKind::Occlusion},
            {"Emissive Texture", &material.emissive_texture_ref,
             nexus::assets::DefaultTextureKind::Emissive},
        }};
        for (const TextureSlot& slot : slots) {
            if (!slot.reference->valid() ||
                slot.reference->uuid ==
                    nexus::assets::default_texture_uuid(slot.fallback) ||
                scene_->asset_manager().artifact_registry().contains_uuid(
                    slot.reference->uuid))
                continue;
            ImGui::PushID(material_uuid.c_str());
            ImGui::PushID(slot.name);
            draw_missing_asset_warning(
                slot.name,
                slot.reference->uuid,
                nexus::assets::default_texture_uuid(slot.fallback));
            ImGui::PopID();
            ImGui::PopID();
        }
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
    if (!draw_component_header(
            object, ComponentType::MeshRenderer, "MeshRendererComponent"))
        return;
    ImGui::TextDisabled(
        "MeshRef: %s",
        component.mesh().handle.uuid.empty()
            ? "None" : component.mesh().handle.uuid.c_str());
    const bool missing_mesh =
        !component.mesh().handle.uuid.empty() &&
        (!component.mesh().asset ||
         component.mesh().asset->handle().uuid !=
             component.mesh().handle.uuid);
    if (missing_mesh) {
        draw_missing_asset_warning(
            "Mesh",
            component.mesh().handle.uuid,
            "mesh:primitive:cube");
    }
    const char* material_name = component.material_ref().asset
        ? component.material_ref().asset->name.c_str()
        : "None";
    ImGui::Text("Material: %s", material_name);
    if (const auto path = scene_->asset_manager().reference_source_path(
            component.material_ref().handle.uuid)) {
        ImGui::TextWrapped("Path: %s", path->string().c_str());
    }
    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(
                EditorProjectPanel::kMaterialDragPayload)) {
            const char* path = static_cast<const char*>(payload->Data);
            if (path) assign_material_to_object(object.id(), path);
        }
        ImGui::EndDragDropTarget();
    }
    ImGui::SameLine();
    if (ImGui::Button(nexus::editor::i18n::text("Select Material..."))) {
        auto context = command_context();
        finish_active_edit_session_before_begin(context);
        open_asset_picker(material_picker_, "MaterialAssetPicker", object,
            nexus::assets::AssetType::Material, component.material_ref().handle.uuid);
    }
    ImGui::SameLine();
    if (ImGui::Button(nexus::editor::i18n::text("Clear Material"))) {
        const auto* slot = nexus::scene::find_asset_reference_slot(
            ComponentType::MeshRenderer,
            nexus::scene::ComponentPropertyId::MeshRendererMaterialReference,
            0);
        if (slot) {
            auto context = command_context();
            const nexus::scene::AssetReferenceValue before{
                component.material_ref().handle.uuid};
            const auto result = command_stack_.execute(
                std::make_unique<nexus::editor::SetMaterialReferenceCommand>(
                    context.project_id, context.scene_id,
                    context.scene_generation, object.id(), *slot, before,
                    nexus::scene::AssetReferenceValue{}), context);
            if (!result.success && !result.reported)
                NEXUS_ERROR("Cannot clear Material reference: {}", result.error);
        }
    }
    if (const auto chosen = nexus::editor::draw_editor_picker("MaterialAssetPicker",
            nexus::editor::i18n::text("Select Material..."), material_picker_, inspector_picker_scope(object))) {
        const auto* entry = scene_->asset_manager().asset_registry().find_by_uuid(*chosen);
        if (entry && !entry->missing && entry->type == nexus::assets::AssetType::Material)
            assign_material_to_object(object.id(), project_context_.assets_root / entry->relative_path);
        else NEXUS_WARN("Material picker: selected asset is no longer available; reopen the picker");
    }

    const bool uses_default_material =
        component.material_ref().asset &&
        component.material_ref().asset->handle.uuid ==
            "material:default";
    const bool missing_material =
        !component.material_ref().handle.uuid.empty() &&
        (!component.material_ref().asset ||
         component.material_ref().asset->handle.uuid !=
             component.material_ref().handle.uuid);
    const bool read_only_fallback =
        uses_default_material || missing_material;
    if (read_only_fallback) {
        if (missing_material) {
            draw_missing_asset_warning(
                "Material",
                component.material_ref().handle.uuid,
                "material:default");
        } else {
            ImGui::TextDisabled(
                "Default Material is read-only. Assign a Material "
                "asset to edit it.");
        }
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
    if (read_only_fallback) ImGui::EndDisabled();
}

void EditorLayer::draw_missing_asset_warning(
    const char* asset_type,
    const std::string& uuid,
    const char* fallback) {
    ImGui::PushStyleColor(
        ImGuiCol_ChildBg,
        EditorTheme::color(EditorTheme::ColorToken::WarningBackground));
    ImGui::PushStyleColor(
        ImGuiCol_Border,
        EditorTheme::color(EditorTheme::ColorToken::Warning));
    

    ImGui::BeginChild(
        "MissingAssetWarning",
        ImVec2(0.0f, EditorTheme::metrics().warning_height),
        ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
    ImGui::TextColored(
        EditorTheme::color(EditorTheme::ColorToken::Warning),
        "Missing %s",
        asset_type);
    ImGui::TextWrapped("UUID: %s", uuid.empty() ? "<empty>" : uuid.c_str());
    ImGui::TextWrapped("Fallback: %s", fallback);
    ImGui::EndChild();
    ImGui::PopStyleColor(2);
}

void EditorLayer::draw_camera_component(
    GameObject& object,
    CameraComponent& component) {
    (void)object;
    if (!draw_component_header(
            object, ComponentType::Camera, "CameraComponent"))
        return;
    nexus::editor::CameraDrawerData data =
        nexus::editor::camera_drawer_data(component);
    const auto fov_before = nexus::scene::ComponentPropertyValue{
        data.field_of_view_degrees};
    const bool fov_edited = ImGui::DragFloat(
        nexus::editor::i18n::text("FOV"), &data.field_of_view_degrees, 0.1f, 1.0f, 179.0f);
    process_component_property_item(
        object, ComponentType::Camera,
        nexus::scene::ComponentPropertyId::CameraFieldOfViewDegrees,
        fov_before,
        nexus::scene::ComponentPropertyValue{data.field_of_view_degrees},
        fov_edited);
    const auto near_before = nexus::scene::ComponentPropertyValue{
        data.near_plane};
    const bool near_edited = ImGui::DragFloat(
        nexus::editor::i18n::text("Near"), &data.near_plane, 0.01f, 0.001f, 10.0f);
    process_component_property_item(
        object, ComponentType::Camera,
        nexus::scene::ComponentPropertyId::CameraNearPlane, near_before,
        nexus::scene::ComponentPropertyValue{data.near_plane}, near_edited);
    const auto far_before = nexus::scene::ComponentPropertyValue{
        data.far_plane};
    const bool far_edited = ImGui::DragFloat(
        nexus::editor::i18n::text("Far"), &data.far_plane, 10.0f, 10.0f, 1000000.0f);
    process_component_property_item(
        object, ComponentType::Camera,
        nexus::scene::ComponentPropertyId::CameraFarPlane, far_before,
        nexus::scene::ComponentPropertyValue{data.far_plane}, far_edited);
}

void EditorLayer::draw_directional_light_component(
    GameObject& object,
    DirectionalLightComponent& component) {
    (void)object;
    if (!draw_component_header(
            object, ComponentType::DirectionalLight,
            "DirectionalLightComponent"))
        return;
    nexus::editor::DirectionalLightDrawerData data =
        nexus::editor::directional_light_drawer_data(component);
    const auto color_before = nexus::scene::ComponentPropertyValue{data.color};
    float color[3] = {
        data.color.r, data.color.g, data.color.b};
    bool color_edited = false;
    if (ImGui::ColorEdit3(nexus::editor::i18n::text("Color"), color)) {
        data.color = glm::vec3(color[0], color[1], color[2]);
        color_edited = true;
    }
    process_component_property_item(
        object, ComponentType::DirectionalLight,
        nexus::scene::ComponentPropertyId::DirectionalLightColor,
        color_before, nexus::scene::ComponentPropertyValue{data.color},
        color_edited);
    const auto intensity_before = nexus::scene::ComponentPropertyValue{
        data.intensity};
    const bool intensity_edited = ImGui::DragFloat(
        nexus::editor::i18n::text("Intensity"), &data.intensity, 0.05f, 0.0f, 100.0f);
    process_component_property_item(
        object, ComponentType::DirectionalLight,
        nexus::scene::ComponentPropertyId::DirectionalLightIntensity,
        intensity_before,
        nexus::scene::ComponentPropertyValue{data.intensity},
        intensity_edited);

    ImGui::SeparatorText(nexus::editor::i18n::text("Shadows"));
    const auto cast_before = nexus::scene::ComponentPropertyValue{
        data.cast_shadows};
    const bool cast_edited = ImGui::Checkbox(
        nexus::editor::i18n::text("Cast Shadows"), &data.cast_shadows);
    process_component_property_item(
        object, ComponentType::DirectionalLight,
        nexus::scene::ComponentPropertyId::DirectionalLightCastShadows,
        cast_before, nexus::scene::ComponentPropertyValue{data.cast_shadows},
        cast_edited);

    const auto draw_shadow_float = [&](const char* label,
            nexus::scene::ComponentPropertyId property_id, float& value,
            float speed, float minimum, float maximum) {
        const auto before = nexus::scene::ComponentPropertyValue{value};
        const bool edited = ImGui::DragFloat(
            nexus::editor::i18n::text(label), &value, speed, minimum, maximum);
        process_component_property_item(
            object, ComponentType::DirectionalLight, property_id, before,
            nexus::scene::ComponentPropertyValue{value}, edited);
    };
    draw_shadow_float("Shadow Strength",
        nexus::scene::ComponentPropertyId::DirectionalLightShadowStrength,
        data.shadow_strength, 0.01f, 0.0f, 1.0f);
    draw_shadow_float("Shadow Bias",
        nexus::scene::ComponentPropertyId::DirectionalLightShadowBias,
        data.shadow_bias, 0.0001f, 0.0f, 0.1f);
    draw_shadow_float("Shadow Normal Bias",
        nexus::scene::ComponentPropertyId::DirectionalLightShadowNormalBias,
        data.shadow_normal_bias, 0.001f, 0.0f, 1.0f);
    draw_shadow_float("Shadow Distance",
        nexus::scene::ComponentPropertyId::DirectionalLightShadowDistance,
        data.shadow_distance, 1.0f, 0.1f, 100000.0f);

    constexpr std::array<std::uint32_t, 3> shadow_resolutions{
        1024, 2048, 4096};
    int resolution_index = data.shadow_resolution == 1024 ? 0
        : data.shadow_resolution == 4096 ? 2 : 1;
    const auto resolution_before = nexus::scene::ComponentPropertyValue{
        data.shadow_resolution};
    const bool resolution_edited = ImGui::Combo(
        nexus::editor::i18n::text("Shadow Resolution"), &resolution_index, "1024\0" "2048\0" "4096\0");
    if (resolution_edited)
        data.shadow_resolution = shadow_resolutions[resolution_index];
    process_component_property_item(
        object, ComponentType::DirectionalLight,
        nexus::scene::ComponentPropertyId::DirectionalLightShadowResolution,
        resolution_before,
        nexus::scene::ComponentPropertyValue{data.shadow_resolution},
        resolution_edited);
}

void EditorLayer::draw_collider_component(
    GameObject& object, ColliderComponent& component) {
    using nexus::scene::ComponentPropertyId;
    using nexus::scene::ComponentPropertyValue;
    const bool box = component.type() == ComponentType::BoxCollider;
    if (!draw_component_header(object, component.type(),
            box ? "Box Collider" : "Sphere Collider")) return;
    ImGui::PushID(box ? "BoxCollider" : "SphereCollider");
    const auto edit_bool = [&](const char* label, ComponentPropertyId id,
            bool current) {
        bool candidate = current;
        const bool edited = ImGui::Checkbox(label, &candidate);
        process_component_property_item(object, component.type(), id,
            ComponentPropertyValue{current}, ComponentPropertyValue{candidate}, edited);
    };
    const auto edit_vec3 = [&](const char* label, ComponentPropertyId id,
            const glm::vec3& current, float minimum) {
        float candidate[3]{current.x, current.y, current.z};
        const bool edited = ImGui::DragFloat3(label, candidate, 0.01f,
            minimum, 100000.0f);
        process_component_property_item(object, component.type(), id,
            ComponentPropertyValue{current},
            ComponentPropertyValue{glm::vec3(candidate[0], candidate[1], candidate[2])},
            edited);
    };
    edit_bool("Enabled", box ? ComponentPropertyId::BoxColliderEnabled
        : ComponentPropertyId::SphereColliderEnabled, component.enabled());
    edit_vec3("Center (m)", box ? ComponentPropertyId::BoxColliderCenter
        : ComponentPropertyId::SphereColliderCenter, component.center(), -100000.0f);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Center is expressed in Collider local space.");
    edit_bool("Is Trigger", box ? ComponentPropertyId::BoxColliderIsTrigger
        : ComponentPropertyId::SphereColliderIsTrigger, component.is_trigger());
    // The persisted Collider-local layer is retained for older scenes, but
    // queries use the GameObject Physics Layer shown in the object header.
    edit_bool("Contact Enabled", box ? ComponentPropertyId::BoxColliderContactEnabled
        : ComponentPropertyId::SphereColliderContactEnabled,
        component.contact_enabled());
    const auto edit_material_float = [&](const char* label, ComponentPropertyId id,
            float current) {
        float candidate = current;
        const bool edited = ImGui::DragFloat(label, &candidate, 0.01f, 0.0f, 1.0f);
        process_component_property_item(object, component.type(), id,
            ComponentPropertyValue{current}, ComponentPropertyValue{candidate}, edited);
    };
    edit_material_float("Friction", box ? ComponentPropertyId::BoxColliderFriction
        : ComponentPropertyId::SphereColliderFriction, component.friction());
    edit_material_float("Bounciness", box ? ComponentPropertyId::BoxColliderRestitution
        : ComponentPropertyId::SphereColliderRestitution, component.restitution());
    if (box) {
        edit_vec3("Size (m)", ComponentPropertyId::BoxColliderSize,
            static_cast<BoxColliderComponent&>(component).size(),
            ColliderComponent::kMinimumExtent);
    } else {
        const float current = static_cast<SphereColliderComponent&>(component).radius();
        float candidate = current;
        const bool edited = ImGui::DragFloat("Radius (m)", &candidate, 0.01f,
            ColliderComponent::kMinimumExtent, 100000.0f);
        process_component_property_item(object, component.type(),
            ComponentPropertyId::SphereColliderRadius,
            ComponentPropertyValue{current}, ComponentPropertyValue{candidate}, edited);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Non-uniform scale uses the largest absolute World Scale axis.");
    }
    ImGui::TextDisabled("1 Unit = 1 Meter. Collider data only; no body is created in Edit Mode.");
    ImGui::PopID();
}

void EditorLayer::draw_ui_canvas_component(
    GameObject& object, UICanvasComponent& canvas) {
    using nexus::scene::ComponentPropertyEnumType;
    using nexus::scene::ComponentPropertyEnumValue;
    using nexus::scene::ComponentPropertyId;
    using nexus::scene::ComponentPropertyValue;
    if (!draw_component_header(object, ComponentType::UICanvas, "UI Canvas")) return;
    ImGui::PushID("UICanvas");
    const auto& data = canvas.data();
    bool enabled = data.enabled;
    const bool enabled_edited = ImGui::Checkbox("Enabled", &enabled);
    process_component_property_item(object, ComponentType::UICanvas,
        ComponentPropertyId::UICanvasEnabled, ComponentPropertyValue{data.enabled},
        ComponentPropertyValue{enabled}, enabled_edited);
    float resolution[2]{data.reference_resolution.x, data.reference_resolution.y};
    const bool resolution_edited = ImGui::DragFloat2(
        "Reference Resolution", resolution, 1.0f, 1.0f, 16384.0f);
    process_component_property_item(object, ComponentType::UICanvas,
        ComponentPropertyId::UICanvasReferenceResolution,
        ComponentPropertyValue{glm::vec2(data.reference_resolution.x,
                                          data.reference_resolution.y)},
        ComponentPropertyValue{glm::vec2(resolution[0], resolution[1])},
        resolution_edited);
    const int before_mode = static_cast<int>(data.scale_mode);
    int mode = before_mode;
    const bool mode_edited = ImGui::Combo("Scale Mode", &mode,
        "Constant Pixel Size\0Scale With Screen Size\0");
    process_component_property_item(object, ComponentType::UICanvas,
        ComponentPropertyId::UICanvasScaleMode,
        ComponentPropertyValue{ComponentPropertyEnumValue{
            ComponentPropertyEnumType::UICanvasScaleMode, before_mode}},
        ComponentPropertyValue{ComponentPropertyEnumValue{
            ComponentPropertyEnumType::UICanvasScaleMode, mode}}, mode_edited);
    float match = data.match_width_or_height;
    const bool match_edited = ImGui::SliderFloat("Match Width Or Height", &match, 0.0f, 1.0f);
    process_component_property_item(object, ComponentType::UICanvas,
        ComponentPropertyId::UICanvasMatchWidthOrHeight,
        ComponentPropertyValue{data.match_width_or_height},
        ComponentPropertyValue{match}, match_edited);
    int sort_order = data.sort_order;
    const bool sort_edited = ImGui::DragInt("Sort Order", &sort_order, 1.0f);
    process_component_property_item(object, ComponentType::UICanvas,
        ComponentPropertyId::UICanvasSortOrder,
        ComponentPropertyValue{data.sort_order},
        ComponentPropertyValue{sort_order}, sort_edited);
    ImGui::TextDisabled("Screen Space Overlay; Image children render in Game View.");
    ImGui::PopID();
}

void EditorLayer::draw_ui_rect_component(
    GameObject& object, UIRectComponent& rect) {
    using nexus::scene::ComponentPropertyId;
    using nexus::scene::ComponentPropertyValue;
    if (!draw_component_header(object, ComponentType::UIRect, "UI Rect")) return;
    ImGui::PushID("UIRect");
    const auto& data = rect.data();
    bool enabled = data.enabled;
    const bool enabled_edited = ImGui::Checkbox("Enabled", &enabled);
    process_component_property_item(object, ComponentType::UIRect,
        ComponentPropertyId::UIRectEnabled, ComponentPropertyValue{data.enabled},
        ComponentPropertyValue{enabled}, enabled_edited);
    const auto edit_vec2 = [&](const char* label, ComponentPropertyId property,
            nexus::runtime::ui::UiVec2 current, float speed,
            float min, float max) {
        float candidate[2]{current.x, current.y};
        const bool edited = ImGui::DragFloat2(label, candidate, speed, min, max);
        process_component_property_item(object, ComponentType::UIRect, property,
            ComponentPropertyValue{glm::vec2(current.x, current.y)},
            ComponentPropertyValue{glm::vec2(candidate[0], candidate[1])}, edited);
    };
    edit_vec2("Anchor Min", ComponentPropertyId::UIRectAnchorMin,
        data.anchor_min, 0.005f, 0.0f, 1.0f);
    edit_vec2("Anchor Max", ComponentPropertyId::UIRectAnchorMax,
        data.anchor_max, 0.005f, 0.0f, 1.0f);
    edit_vec2("Pivot", ComponentPropertyId::UIRectPivot,
        data.pivot, 0.005f, 0.0f, 1.0f);
    edit_vec2("Anchored Position", ComponentPropertyId::UIRectAnchoredPosition,
        data.anchored_position, 1.0f, -100000.0f, 100000.0f);
    edit_vec2("Size Delta", ComponentPropertyId::UIRectSizeDelta,
        data.size_delta, 1.0f, -100000.0f, 100000.0f);
    edit_vec2("Minimum Size", ComponentPropertyId::UIRectMinimumSize,
        data.minimum_size, 1.0f, 0.0f, 100000.0f);
    float angle = data.rotation_degrees;
    const bool angle_edited = ImGui::DragFloat("Rotation (degrees)", &angle, 1.0f, -3600.0f, 3600.0f);
    process_component_property_item(object, ComponentType::UIRect, ComponentPropertyId::UIRectRotation,
        ComponentPropertyValue{data.rotation_degrees}, ComponentPropertyValue{angle}, angle_edited);
    ImGui::TextDisabled("Layout requires an active Canvas; add UI Image for a visible rectangle.");
    ImGui::PopID();
}

void EditorLayer::draw_ui_image_component(
    GameObject& object, UIImageComponent& image) {
    using nexus::scene::ComponentPropertyId;
    using nexus::scene::ComponentPropertyValue;
    if (!draw_component_header(object, ComponentType::UIImage, "UI Image")) return;
    ImGui::PushID("UIImage");
    const auto& data = image.data();
    const auto assign_texture = [&](const std::string& uuid) {
        const auto& registry = scene_->asset_manager().asset_registry();
        if (!uuid.empty()) {
            const auto* entry = registry.find_by_uuid(uuid);
            if (!entry || entry->type != nexus::assets::AssetType::Texture) {
                NEXUS_WARN("UI Image rejected non-Texture resource UUID '{}'", uuid);
                return;
            }
        }
        if (uuid == data.texture_ref.uuid) return;
        auto context = command_context();
        finish_active_edit_session_before_begin(context);
        const auto result = command_stack_.execute(
            std::make_unique<nexus::editor::ComponentPropertyCommand>(
                context.project_id, context.scene_id,
                context.scene_generation, object.id(), ComponentType::UIImage,
                ComponentPropertyId::UIImageTextureReference,
                ComponentPropertyValue{nexus::scene::ComponentAssetUuid{
                    nexus::scene::ComponentAssetReferenceKind::Texture,
                    data.texture_ref.uuid}},
                ComponentPropertyValue{nexus::scene::ComponentAssetUuid{
                    nexus::scene::ComponentAssetReferenceKind::Texture, uuid}},
                std::string{}), context);
        if (!result.success && !result.reported)
            NEXUS_ERROR("Cannot assign UI Image Texture: {}", result.error);
    };
    const auto& registry = scene_->asset_manager().asset_registry();
    const auto* texture_entry = data.texture_ref.valid()
        ? registry.find_by_uuid(data.texture_ref.uuid) : nullptr;
    const std::string texture_label = data.texture_ref.uuid.empty() ? "None"
        : texture_entry && texture_entry->type == nexus::assets::AssetType::Texture &&
            !texture_entry->missing
            ? nexus::core::path_to_utf8(texture_entry->relative_path.filename())
            : "Missing Texture";
    ImGui::Text("Texture: %s", texture_label.c_str());
    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(
                EditorProjectPanel::kProjectAssetDragPayload)) {
            const char* raw_path = static_cast<const char*>(payload->Data);
            if (raw_path) {
                const std::filesystem::path path(raw_path);
                const auto relative = path.lexically_relative(
                    project_context_.assets_root);
                const auto* dropped = relative.empty() ||
                    (!relative.empty() && *relative.begin() == "..")
                    ? nullptr : registry.find_by_path(relative);
                if (dropped && dropped->type == nexus::assets::AssetType::Texture)
                    assign_texture(dropped->handle.uuid);
                else
                    NEXUS_WARN("UI Image drop rejected: '{}' is not a registered Texture",
                        path.string());
            }
        }
        ImGui::EndDragDropTarget();
    }
    if (ImGui::Button("Select Texture...")) {
        auto context = command_context();
        finish_active_edit_session_before_begin(context);
        open_asset_picker(texture_picker_, "UIImageTexturePicker", object,
            nexus::assets::AssetType::Texture, data.texture_ref.uuid, true);
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(data.texture_ref.uuid.empty());
    if (ImGui::Button("Clear Texture")) assign_texture({});
    ImGui::EndDisabled();
    if (const auto chosen = nexus::editor::draw_editor_picker("UIImageTexturePicker",
            nexus::editor::i18n::text("Select Texture..."), texture_picker_, inspector_picker_scope(object))) {
        const auto* entry = registry.find_by_uuid(*chosen);
        if (*chosen == "action:none") assign_texture({});
        else if (entry && !entry->missing && entry->type == nexus::assets::AssetType::Texture)
            assign_texture(*chosen);
        else NEXUS_WARN("Texture picker: selected asset is no longer available; reopen the picker");
    }
    if (!data.texture_ref.uuid.empty() &&
        (!texture_entry || texture_entry->missing ||
         texture_entry->type != nexus::assets::AssetType::Texture)) {
        draw_missing_asset_warning("Texture", data.texture_ref.uuid,
            "UI missing-texture placeholder");
    }
    bool enabled = data.enabled;
    const bool enabled_edited = ImGui::Checkbox("Enabled", &enabled);
    process_component_property_item(object, ComponentType::UIImage,
        ComponentPropertyId::UIImageEnabled, ComponentPropertyValue{data.enabled},
        ComponentPropertyValue{enabled}, enabled_edited);
    float color[4]{data.color.r, data.color.g, data.color.b, data.color.a};
    const bool color_edited = ImGui::ColorEdit4("Tint Color", color);
    process_component_property_item(object, ComponentType::UIImage,
        ComponentPropertyId::UIImageColor,
        ComponentPropertyValue{glm::vec4(data.color.r, data.color.g,
            data.color.b, data.color.a)},
        ComponentPropertyValue{glm::vec4(color[0], color[1], color[2], color[3])},
        color_edited);
    float opacity = data.opacity;
    const bool opacity_edited = ImGui::SliderFloat("Opacity", &opacity, 0.0f, 1.0f);
    process_component_property_item(object, ComponentType::UIImage,
        ComponentPropertyId::UIImageOpacity, ComponentPropertyValue{data.opacity},
        ComponentPropertyValue{opacity}, opacity_edited);
    bool maintain_aspect = data.maintain_aspect;
    const bool aspect_edited = ImGui::Checkbox("Maintain Aspect", &maintain_aspect);
    process_component_property_item(object, ComponentType::UIImage,
        ComponentPropertyId::UIImageMaintainAspect,
        ComponentPropertyValue{data.maintain_aspect},
        ComponentPropertyValue{maintain_aspect}, aspect_edited);
    bool raycast_target = data.raycast_target;
    const bool raycast_edited = ImGui::Checkbox("Raycast Target", &raycast_target);
    process_component_property_item(object, ComponentType::UIImage,
        ComponentPropertyId::UIImageRaycastTarget,
        ComponentPropertyValue{data.raycast_target},
        ComponentPropertyValue{raycast_target}, raycast_edited);
    ImGui::TextDisabled("Tint multiplies the Texture; Raycast Target is reserved for UI input.");
    ImGui::PopID();
}

void EditorLayer::draw_ui_button_component(GameObject& object, UIButtonComponent& button) {
    using nexus::scene::ComponentPropertyId;
    using nexus::scene::ComponentPropertyValue;
    if (!draw_component_header(object, ComponentType::UIButton, "UI Button")) return;
    ImGui::PushID("UIButton");
    const auto& data = button.data();
    bool enabled = data.enabled;
    bool changed = ImGui::Checkbox("Enabled", &enabled);
    process_component_property_item(object, ComponentType::UIButton,
        ComponentPropertyId::UIButtonEnabled, ComponentPropertyValue{data.enabled},
        ComponentPropertyValue{enabled}, changed);
    bool interactable = data.interactable;
    changed = ImGui::Checkbox("Interactable", &interactable);
    process_component_property_item(object, ComponentType::UIButton,
        ComponentPropertyId::UIButtonInteractable,
        ComponentPropertyValue{data.interactable},
        ComponentPropertyValue{interactable}, changed);
    constexpr std::array property_ids{
        ComponentPropertyId::UIButtonNormalColor,
        ComponentPropertyId::UIButtonHoveredColor,
        ComponentPropertyId::UIButtonPressedColor,
        ComponentPropertyId::UIButtonDisabledColor};
    constexpr std::array labels{"Normal Color", "Hovered Color",
        "Pressed Color", "Disabled Color"};
    for (std::size_t i = 0; i < 4; ++i) {
        const auto& c = data.state_colors[i];
        float value[4]{c.r, c.g, c.b, c.a};
        changed = ImGui::ColorEdit4(labels[i], value);
        process_component_property_item(object, ComponentType::UIButton,
            property_ids[i], ComponentPropertyValue{glm::vec4(c.r, c.g, c.b, c.a)},
            ComponentPropertyValue{glm::vec4(value[0], value[1], value[2], value[3])},
            changed);
    }
    if (play_mode_active_)
        ImGui::Text("Runtime Clicks: %llu",
            static_cast<unsigned long long>(ui_button_click_counts_[object.id()]));
    else
        ImGui::TextDisabled("Click count is available during Play; C# callback is not connected.");
    ImGui::PopID();
}

void EditorLayer::draw_ui_text_component(GameObject& object, UITextComponent& text) {
    using nexus::scene::ComponentPropertyId;
    using nexus::scene::ComponentPropertyValue;
    using nexus::scene::ComponentPropertyEnumType;
    using nexus::scene::ComponentPropertyEnumValue;
    if (!draw_component_header(object, ComponentType::UIText, "UI Text")) return;
    ImGui::PushID("UIText");
    const auto& data = text.data();
    bool enabled = data.enabled;
    bool changed = ImGui::Checkbox("Enabled", &enabled);
    process_component_property_item(object, ComponentType::UIText,
        ComponentPropertyId::UITextEnabled, ComponentPropertyValue{data.enabled},
        ComponentPropertyValue{enabled}, changed);
    std::array<char, 65537> buffer{};
    std::memcpy(buffer.data(), data.utf8_text.data(),
        std::min(data.utf8_text.size(), buffer.size() - 1));
    changed = ImGui::InputTextMultiline("Text", buffer.data(), buffer.size(),
        ImVec2(-1.0f, ImGui::GetTextLineHeight() * 4));
    process_component_property_item(object, ComponentType::UIText,
        ComponentPropertyId::UITextContent, ComponentPropertyValue{data.utf8_text},
        ComponentPropertyValue{std::string(buffer.data())}, changed);
    const auto& registry = scene_->asset_manager().asset_registry();
    const auto* current_font = data.font_ref.valid()
        ? registry.find_by_uuid(data.font_ref.uuid) : nullptr;
    const std::string font_label = data.font_ref.uuid.empty() ? "Default (Inter)"
        : current_font && current_font->type == nexus::assets::AssetType::Font &&
            !current_font->missing
            ? nexus::core::path_to_utf8(current_font->relative_path.filename())
            : "Missing Font (default fallback)";
    const auto assign_font = [&](const std::string& uuid) {
        if (uuid == data.font_ref.uuid) return;
        auto context = command_context();
        finish_active_edit_session_before_begin(context);
        const auto result = command_stack_.execute(
            std::make_unique<nexus::editor::ComponentPropertyCommand>(
                context.project_id, context.scene_id, context.scene_generation,
                object.id(), ComponentType::UIText,
                ComponentPropertyId::UITextFontUuid,
                ComponentPropertyValue{data.font_ref.uuid},
                ComponentPropertyValue{uuid},
                "ui-text-font:" + object.id().value()), context);
        if (!result.success && !result.reported) NEXUS_ERROR("Cannot assign UI font: {}", result.error);
    };
    if (ImGui::Button(("Font: " + font_label + "###SelectUITextFont").c_str(), ImVec2(-1,0)))
        open_asset_picker(font_picker_, "UITextFontPicker", object,
            nexus::assets::AssetType::Font, data.font_ref.uuid, true);
    if (const auto chosen = nexus::editor::draw_editor_picker("UITextFontPicker", "Font",
            font_picker_, inspector_picker_scope(object))) {
        const auto* entry = registry.find_by_uuid(*chosen);
        if (*chosen == "action:none") assign_font({});
        else if (entry && !entry->missing && entry->type == nexus::assets::AssetType::Font)
            assign_font(*chosen);
        else NEXUS_WARN("Font picker: selected asset is no longer available; reopen the picker");
    }
    if (data.font_ref.valid() && !current_font)
        ImGui::TextDisabled("Font UUID: %s", data.font_ref.uuid.c_str());
    float size = data.font_size;
    changed = ImGui::DragFloat("Font Size", &size, 0.25f, 1.0f, 256.0f);
    process_component_property_item(object, ComponentType::UIText,
        ComponentPropertyId::UITextFontSize, ComponentPropertyValue{data.font_size},
        ComponentPropertyValue{size}, changed);
    float color[4]{data.color.r, data.color.g, data.color.b, data.color.a};
    changed = ImGui::ColorEdit4("Color", color);
    process_component_property_item(object, ComponentType::UIText,
        ComponentPropertyId::UITextColor,
        ComponentPropertyValue{glm::vec4(data.color.r, data.color.g, data.color.b, data.color.a)},
        ComponentPropertyValue{glm::vec4(color[0], color[1], color[2], color[3])}, changed);
    constexpr const char* horizontal[] = {"Left", "Center", "Right"};
    int h = static_cast<int>(data.horizontal_align);
    changed = ImGui::Combo("Horizontal", &h, horizontal, 3);
    process_component_property_item(object, ComponentType::UIText,
        ComponentPropertyId::UITextHorizontalAlign,
        ComponentPropertyValue{ComponentPropertyEnumValue{ComponentPropertyEnumType::UITextHorizontalAlign,
            static_cast<int>(data.horizontal_align)}},
        ComponentPropertyValue{ComponentPropertyEnumValue{ComponentPropertyEnumType::UITextHorizontalAlign, h}},
        changed);
    constexpr const char* vertical[] = {"Top", "Middle", "Bottom"};
    int v = static_cast<int>(data.vertical_align);
    changed = ImGui::Combo("Vertical", &v, vertical, 3);
    process_component_property_item(object, ComponentType::UIText,
        ComponentPropertyId::UITextVerticalAlign,
        ComponentPropertyValue{ComponentPropertyEnumValue{ComponentPropertyEnumType::UITextVerticalAlign,
            static_cast<int>(data.vertical_align)}},
        ComponentPropertyValue{ComponentPropertyEnumValue{ComponentPropertyEnumType::UITextVerticalAlign, v}},
        changed);
    bool wrap = data.wrap;
    changed = ImGui::Checkbox("Wrap", &wrap);
    process_component_property_item(object, ComponentType::UIText,
        ComponentPropertyId::UITextWrap, ComponentPropertyValue{data.wrap},
        ComponentPropertyValue{wrap}, changed);
    bool clip = data.clip;
    changed = ImGui::Checkbox("Clip", &clip);
    process_component_property_item(object, ComponentType::UIText,
        ComponentPropertyId::UITextClip, ComponentPropertyValue{data.clip},
        ComponentPropertyValue{clip}, changed);
    ImGui::TextDisabled("UTF-8 text; rich text and input editing are not supported.");
    ImGui::PopID();
}

void EditorLayer::draw_rigidbody_component(
    GameObject& object, RigidbodyComponent& body) {
    using nexus::scene::ComponentPropertyId;
    using nexus::scene::ComponentPropertyValue;
    if (!draw_component_header(object, ComponentType::Rigidbody, "Rigidbody")) return;
    ImGui::PushID("Rigidbody");
    const auto edit_bool = [&](const char* label, ComponentPropertyId id, bool current) {
        bool candidate = current;
        const bool edited = ImGui::Checkbox(label, &candidate);
        process_component_property_item(object, ComponentType::Rigidbody, id,
            ComponentPropertyValue{current}, ComponentPropertyValue{candidate}, edited);
    };
    const auto edit_float = [&](const char* label, ComponentPropertyId id,
            float current, float minimum, float maximum) {
        float candidate = current;
        const bool edited = ImGui::DragFloat(label, &candidate, 0.01f, minimum, maximum);
        process_component_property_item(object, ComponentType::Rigidbody, id,
            ComponentPropertyValue{current}, ComponentPropertyValue{candidate}, edited);
    };
    const auto edit_vec3 = [&](const char* label, ComponentPropertyId id,
            const glm::vec3& current) {
        float candidate[3]{current.x, current.y, current.z};
        const bool edited = ImGui::DragFloat3(label, candidate, 0.01f);
        process_component_property_item(object, ComponentType::Rigidbody, id,
            ComponentPropertyValue{current},
            ComponentPropertyValue{glm::vec3(candidate[0], candidate[1], candidate[2])},
            edited);
    };
    edit_bool("Enabled", ComponentPropertyId::RigidbodyEnabled, body.enabled());
    const int before_motion = body.motion_type() == RigidbodyMotionType::Kinematic ? 1 : 0;
    int motion = before_motion;
    const bool motion_edited = ImGui::Combo("Motion Type", &motion, "Dynamic\0Kinematic\0");
    process_component_property_item(object, ComponentType::Rigidbody,
        ComponentPropertyId::RigidbodyMotionType,
        ComponentPropertyValue{nexus::scene::ComponentPropertyEnumValue{
            nexus::scene::ComponentPropertyEnumType::RigidbodyMotion, before_motion}},
        ComponentPropertyValue{nexus::scene::ComponentPropertyEnumValue{
            nexus::scene::ComponentPropertyEnumType::RigidbodyMotion, motion}}, motion_edited);
    edit_float("Mass (kg)", ComponentPropertyId::RigidbodyMass,
        body.mass(), 0.001f, 1000000.0f);
    edit_bool("Use Gravity", ComponentPropertyId::RigidbodyUseGravity,
        body.use_gravity());
    edit_float("Linear Damping", ComponentPropertyId::RigidbodyLinearDamping,
        body.linear_damping(), 0.0f, 1000.0f);
    edit_float("Angular Damping", ComponentPropertyId::RigidbodyAngularDamping,
        body.angular_damping(), 0.0f, 1000.0f);
    edit_vec3("Initial Linear Velocity (m/s)",
        ComponentPropertyId::RigidbodyInitialLinearVelocity,
        body.initial_linear_velocity());
    edit_vec3("Initial Angular Velocity (rad/s)",
        ComponentPropertyId::RigidbodyInitialAngularVelocity,
        body.initial_angular_velocity());
    edit_bool("Freeze Rotation", ComponentPropertyId::RigidbodyFreezeRotation,
        body.freeze_rotation());
    edit_bool("Allow Sleep", ComponentPropertyId::RigidbodyAllowSleep,
        body.allow_sleep());
    ImGui::TextDisabled("Is Sleeping: %s", body.is_sleeping() ? "Yes" : "No");
    const auto edit_enum = [&](const char* label, ComponentPropertyId id,
            nexus::scene::ComponentPropertyEnumType type, int current,
            const char* options) {
        int candidate = current;
        const bool edited = ImGui::Combo(label, &candidate, options);
        process_component_property_item(object, ComponentType::Rigidbody, id,
            ComponentPropertyValue{nexus::scene::ComponentPropertyEnumValue{type, current}},
            ComponentPropertyValue{nexus::scene::ComponentPropertyEnumValue{type, candidate}},
            edited);
    };
    edit_enum("Interpolation", ComponentPropertyId::RigidbodyInterpolation,
        nexus::scene::ComponentPropertyEnumType::RigidbodyInterpolation,
        body.interpolation() == RigidbodyInterpolation::Interpolate ? 1 : 0,
        "None\0Interpolate\0");
    edit_enum("Collision Detection", ComponentPropertyId::RigidbodyCollisionDetection,
        nexus::scene::ComponentPropertyEnumType::RigidbodyCollisionDetection,
        body.collision_detection() == RigidbodyCollisionDetection::Continuous ? 1 : 0,
        "Discrete\0Continuous\0");
    edit_float("Max Linear Velocity (m/s)", ComponentPropertyId::RigidbodyMaxLinearVelocity,
        body.max_linear_velocity(), 0.001f, 100000.0f);
    edit_float("Max Angular Velocity (rad/s)", ComponentPropertyId::RigidbodyMaxAngularVelocity,
        body.max_angular_velocity(), 0.001f, 100000.0f);
    if (!object.component<BoxColliderComponent>() &&
        !object.component<SphereColliderComponent>())
        ImGui::TextDisabled("No Collider: this Rigidbody does not participate in physics yet.");
    ImGui::PopID();
}

void EditorLayer::process_component_property_item(
    GameObject& object,
    ComponentType component_type,
    nexus::scene::ComponentPropertyId property_id,
    const nexus::scene::ComponentPropertyValue& before_frame,
    const nexus::scene::ComponentPropertyValue& candidate,
    bool value_changed) {
    const bool activated = ImGui::IsItemActivated();
    const bool deactivated = ImGui::IsItemDeactivated();
    const bool enter = ImGui::IsItemActive() &&
        (ImGui::IsKeyPressed(ImGuiKey_Enter) ||
         ImGui::IsKeyPressed(ImGuiKey_KeypadEnter));
    const bool escape = ImGui::IsItemActive() &&
        ImGui::IsKeyPressed(ImGuiKey_Escape);
    auto context = command_context();

    if (activated) {
        finish_active_edit_session_before_begin(context);
        inspector_component_property_object_id_ = object.id();
        inspector_component_property_component_type_ = component_type;
        inspector_component_property_id_ = property_id;
        inspector_component_property_before_ = before_frame;
        inspector_component_property_changed_ = false;
        const std::string merge_key =
            "component-property:" + object.id().value() + ":" +
            std::to_string(static_cast<std::uint16_t>(component_type)) + ":" +
            std::to_string(static_cast<std::uint32_t>(property_id));
        const auto result =
            inspector_component_property_transaction_.begin_edit(
            nexus::editor::EditorEditDescriptor{
                .project_uuid = context.project_id,
                .scene_id = context.scene_id,
                .scene_generation = context.scene_generation,
                .game_object_id = object.id(),
                .component_type = component_type,
                .property_id = property_id,
                .merge_key = merge_key,
                .source = nexus::editor::EditorEditSource::Inspector,
                .before_value = before_frame},
            std::make_unique<nexus::editor::ComponentPropertyCommand>(
                context.project_id, context.scene_id,
                context.scene_generation, object.id(), component_type,
                property_id, before_frame, before_frame, merge_key),
            context);
        if (!result.success && !result.reported)
            NEXUS_ERROR("Cannot begin Component property edit: {}", result.error);
    }

    const bool owns_transaction =
        inspector_component_property_transaction_.active() &&
        inspector_component_property_transaction_.descriptor().source == nexus::editor::EditorEditSource::Inspector &&
        inspector_component_property_object_id_ == object.id() &&
        inspector_component_property_component_type_ == component_type &&
        inspector_component_property_id_ == property_id;
    if (escape && owns_transaction) {
        const auto result =
            inspector_component_property_transaction_.cancel(context);
        if (!result.success)
            NEXUS_ERROR("Cannot cancel Component property edit: {}", result.error);
        inspector_component_property_changed_ = false;
        inspector_component_property_object_id_ = {};
        return;
    }
    if (value_changed && owns_transaction) {
        const std::string merge_key =
            "component-property:" + object.id().value() + ":" +
            std::to_string(static_cast<std::uint16_t>(component_type)) + ":" +
            std::to_string(static_cast<std::uint32_t>(property_id));
        const auto result =
            inspector_component_property_transaction_.preview_update(
            candidate,
            std::make_unique<nexus::editor::ComponentPropertyCommand>(
                context.project_id, context.scene_id,
                context.scene_generation, object.id(), component_type,
                property_id, inspector_component_property_before_, candidate,
                merge_key),
            context);
        if (result.success) {
            inspector_component_property_changed_ = true;
        } else {
            NEXUS_ERROR("Cannot preview Component property edit: {}", result.error);
            inspector_component_property_transaction_.cancel(context);
            inspector_component_property_changed_ = false;
            inspector_component_property_object_id_ = {};
            return;
        }
    }

    if (!owns_transaction || (!deactivated && !enter)) return;
    const auto current = nexus::scene::read_property(
        *scene_, object.id(), component_type, property_id);
    const bool has_change = inspector_component_property_changed_ &&
        current.success &&
        !nexus::scene::component_property_values_equal(
            inspector_component_property_before_, *current.value);
    const auto result = has_change
        ? inspector_component_property_transaction_.commit(
              command_stack_, context)
        : inspector_component_property_transaction_.cancel(context);
    if (!result.success && !result.reported)
        NEXUS_ERROR("Cannot finish Component property edit: {}", result.error);
    inspector_component_property_changed_ = false;
    inspector_component_property_object_id_ = {};
}

void EditorLayer::execute_script_snapshot_command(
    GameObject& object,
    std::string property_id,
    const nexus::scene::ScriptSnapshot& before,
    const nexus::scene::ScriptSnapshot& after) {
    if (nexus::scene::script_snapshot_equal(before, after)) return;
    auto context = command_context();
    finish_active_edit_session_before_begin(context);
    const std::string merge_key = "script-property:" + object.id().value() +
        ":" + property_id;
    const auto result = command_stack_.execute(
        std::make_unique<nexus::editor::ComponentPropertyCommand>(
            context.project_id, context.scene_id, context.scene_generation,
            object.id(), std::move(property_id), before, after, merge_key),
        context);
    if (!result.success && !result.reported)
        NEXUS_ERROR("Cannot change Script property: {}", result.error);
}

void EditorLayer::process_script_property_item(
    GameObject& object,
    std::string_view property_id,
    const nexus::scene::ScriptSnapshot& before_frame,
    const nexus::scene::ScriptSnapshot& candidate,
    bool value_changed) {
    const bool activated = ImGui::IsItemActivated();
    const bool deactivated = ImGui::IsItemDeactivated();
    const bool enter = ImGui::IsItemActive() &&
        (ImGui::IsKeyPressed(ImGuiKey_Enter) ||
         ImGui::IsKeyPressed(ImGuiKey_KeypadEnter));
    const bool escape = ImGui::IsItemActive() &&
        ImGui::IsKeyPressed(ImGuiKey_Escape);
    auto context = command_context();
    const std::string id(property_id);
    const std::string merge_key = "script-property:" + object.id().value() +
        ":" + id;
    if (activated) {
        finish_active_edit_session_before_begin(context);
        inspector_component_property_object_id_ = object.id();
        inspector_component_property_component_type_ = ComponentType::Script;
        inspector_script_property_id_ = id;
        inspector_script_property_before_ = before_frame;
        inspector_component_property_changed_ = false;
        const auto result = inspector_component_property_transaction_.begin_edit(
            nexus::editor::EditorEditDescriptor{
                .project_uuid = context.project_id,
                .scene_id = context.scene_id,
                .scene_generation = context.scene_generation,
                .game_object_id = object.id(),
                .component_type = ComponentType::Script,
                .merge_key = merge_key,
                .source = nexus::editor::EditorEditSource::Inspector,
                .before_value = before_frame},
            std::make_unique<nexus::editor::ComponentPropertyCommand>(
                context.project_id, context.scene_id,
                context.scene_generation, object.id(), id,
                before_frame, before_frame, merge_key), context);
        if (!result.success && !result.reported)
            NEXUS_ERROR("Cannot begin Script property edit: {}", result.error);
    }
    const bool owns = inspector_component_property_transaction_.active() &&
        inspector_component_property_transaction_.descriptor().source == nexus::editor::EditorEditSource::Inspector &&
        inspector_component_property_object_id_ == object.id() &&
        inspector_component_property_component_type_ == ComponentType::Script &&
        inspector_script_property_id_ == id;
    if (escape && owns) {
        const auto result = inspector_component_property_transaction_.cancel(context);
        if (!result.success) NEXUS_ERROR("Cannot cancel Script edit: {}", result.error);
        inspector_component_property_changed_ = false;
        inspector_component_property_object_id_ = {};
        inspector_script_property_id_.clear();
        return;
    }
    if (value_changed && owns) {
        const auto result = inspector_component_property_transaction_.preview_update(
            candidate,
            std::make_unique<nexus::editor::ComponentPropertyCommand>(
                context.project_id, context.scene_id,
                context.scene_generation, object.id(), id,
                inspector_script_property_before_, candidate, merge_key), context);
        if (result.success) inspector_component_property_changed_ = true;
        else {
            NEXUS_ERROR("Cannot preview Script property edit: {}", result.error);
            inspector_component_property_transaction_.cancel(context);
            inspector_component_property_changed_ = false;
            inspector_component_property_object_id_ = {};
            inspector_script_property_id_.clear();
            return;
        }
    }
    if (!owns || (!deactivated && !enter)) return;
    const auto* component = object.component<nexus::scene::ScriptComponent>();
    std::string capture_error;
    const auto current = component
        ? nexus::scene::capture_component_snapshot(*component, &capture_error)
        : std::nullopt;
    const auto* script_current = current
        ? std::get_if<nexus::scene::ScriptSnapshot>(&*current) : nullptr;
    const bool changed = inspector_component_property_changed_ && script_current &&
        !nexus::scene::script_snapshot_equal(
            inspector_script_property_before_, *script_current);
    const auto result = changed
        ? inspector_component_property_transaction_.commit(command_stack_, context)
        : inspector_component_property_transaction_.cancel(context);
    if (!result.success && !result.reported)
        NEXUS_ERROR("Cannot finish Script property edit: {}", result.error);
    inspector_component_property_changed_ = false;
    inspector_component_property_object_id_ = {};
    inspector_script_property_id_.clear();
}

void EditorLayer::refresh_script_inspector_manifest() {
    const auto compilation = project_panel_.script_compilation_snapshot();
    if (compilation.project_uuid != project_context_.project_uuid) {
        script_inspector_manifest_.clear();
        script_inspector_manifest_generation_ = 0;
        script_inspector_manifest_path_.clear();
        return;
    }
    if (compilation.project_uuid != script_inspector_project_uuid_ ||
        compilation.project_generation != script_inspector_project_generation_ ||
        compilation.compile_generation != script_inspector_manifest_generation_ ||
        compilation.manifest_path != script_inspector_manifest_path_) {
        script_inspector_project_uuid_ = compilation.project_uuid;
        script_inspector_project_generation_ = compilation.project_generation;
        script_inspector_manifest_generation_ = compilation.compile_generation;
        script_inspector_manifest_path_ = compilation.manifest_path;
        script_inspector_manifest_error_.clear();
        if (compilation.available) {
            if (!script_inspector_manifest_.load(compilation.manifest_path, &script_inspector_manifest_error_))
                script_inspector_manifest_.clear();
        } else script_inspector_manifest_.clear();
    }
}

void EditorLayer::attach_script_type(GameObject& object,
    const nexus::editor::ScriptInspectorType& type, const std::string& asset_uuid, bool replace) {
    if (!authoring_edits_allowed() || !scene_) return;
    auto context = command_context();
    finish_active_edit_session_before_begin(context);
    if (object.has_component(ComponentType::Script)) {
        if (replace) {
            const auto captured = nexus::scene::capture_component_snapshot(*object.component<nexus::scene::ScriptComponent>());
            if (captured) {
                const auto before = std::get<nexus::scene::ScriptSnapshot>(*captured);
                execute_script_snapshot_command(object, "binding", before,
                    nexus::editor::bind_script_type(before, type, asset_uuid));
            }
            return;
        }
        NEXUS_WARN("Script drop rejected: object already has a Script component. Use its selector to replace it.");
        return;
    }
    auto snapshot = nexus::editor::bind_script_type({}, type, asset_uuid);
    const auto result = command_stack_.execute(
        std::make_unique<nexus::editor::AddComponentCommand>(context.project_id, context.scene_id,
            context.scene_generation, object.id(), ComponentType::Script,
            nexus::scene::ComponentSnapshot{std::move(snapshot)}), context);
    if (!result.success && !result.reported) NEXUS_ERROR("Cannot attach Script: {}", result.error);
}

void EditorLayer::attach_script_from_path(GameObject& object, const std::filesystem::path& path, bool replace) {
    if (!authoring_edits_allowed() || !scene_) return;
    const auto* registry = project_panel_.asset_registry();
    const auto relative = path.lexically_relative(project_context_.assets_root);
    if (!registry || relative.empty() || relative.is_absolute() || *relative.begin() == "..") return;
    const auto* entry = registry->find_by_path(relative);
    if (!entry || entry->missing || entry->type != nexus::assets::AssetType::CSharpScript) return;
    refresh_script_inspector_manifest();
    bool ambiguous = false;
    const auto* selected = script_inspector_manifest_.unique_source_type(entry->handle.uuid, *registry, &ambiguous);
    if (ambiguous) { NEXUS_WARN("Script contains multiple attachable types; choose one using Add Component."); return; }
    if (!selected) { NEXUS_WARN("Script is not ready. Wait for compilation or fix C# diagnostics before attaching."); return; }
    attach_script_type(object, *selected, entry->handle.uuid, replace);
}

void EditorLayer::accept_script_drop(GameObject& object, bool replace) {
    if (!authoring_edits_allowed() || !ImGui::BeginDragDropTarget()) return;
    if (const auto* payload = ImGui::AcceptDragDropPayload(EditorProjectPanel::kProjectAssetDragPayload)) {
        if (payload->IsDelivery() && payload->Data && payload->DataSize > 0) {
            const auto* text = static_cast<const char*>(payload->Data);
            if (text[payload->DataSize - 1] == '\0') attach_script_from_path(object, std::filesystem::path(text), replace);
        }
    }
    ImGui::EndDragDropTarget();
}

void EditorLayer::draw_script_component(
    GameObject& object,
    nexus::scene::ScriptComponent& component,
    bool read_only) {
    const bool expanded = read_only
        ? EditorTheme::section_header("Script", ImGuiTreeNodeFlags_DefaultOpen)
        : draw_component_header(object, ComponentType::Script, "Script", true);
    if (!expanded)
        return;
    const auto compilation = project_panel_.script_compilation_snapshot();
    refresh_script_inspector_manifest();
    std::string capture_error;
    const auto captured = nexus::scene::capture_component_snapshot(
        component, &capture_error);
    if (!captured) {
        ImGui::TextColored(EditorTheme::color(EditorTheme::ColorToken::Warning),
            "Failed to inspect ScriptComponent: %s", capture_error.c_str());
        return;
    }
    const auto before = std::get<nexus::scene::ScriptSnapshot>(*captured);
    const auto* registry = project_panel_.asset_registry();
    const auto* selected_type = script_inspector_manifest_.find(
        component.script_asset_uuid(), component.script_type_id());
    const auto compile_state = project_panel_.script_compile_state();
    const bool compiling =
        compile_state == nexus::editor::ScriptCompileJobState::Queued ||
        compile_state == nexus::editor::ScriptCompileJobState::CollectingSources ||
        compile_state == nexus::editor::ScriptCompileJobState::Compiling ||
        compile_state == nexus::editor::ScriptCompileJobState::Publishing;
    const char* selection_label = selected_type
        ? selected_type->type_name.c_str()
        : component.script_type_id().empty()
            ? compiling ? nexus::editor::i18n::text("Compiling...")
                : compilation.latest_failed ? nexus::editor::i18n::text("Compile Failed")
                : nexus::editor::i18n::text("Select a script...")
            : component.script_type_id().c_str();
    if (read_only) ImGui::BeginDisabled();
    if (ImGui::Button((std::string("Script: ") + selection_label + "###SelectScriptType").c_str(), ImVec2(-1,0))) {
        std::vector<nexus::editor::PickerItem> items{{"action:none", "None", {}, {}, true, {}}};
        if (registry) for (const auto* type : script_inspector_manifest_.available_types(*registry)) {
            for (const auto& uuid : type->source_asset_uuids) {
                const auto* entry = registry->find_by_uuid(uuid);
                if (!entry || entry->missing || entry->type != nexus::assets::AssetType::CSharpScript) continue;
                items.push_back({type->type_id + "|" + uuid, type->type_name,
                    nexus::core::path_to_utf8(entry->relative_path), "C# Scripts", true, {}});
            }
        }
        script_picker_.open("ScriptTypePicker", inspector_picker_scope(object), std::move(items),
            component.script_type_id().empty() ? "action:none" : component.script_type_id() + "|" + component.script_asset_uuid());
    }
    if (const auto chosen = nexus::editor::draw_editor_picker("ScriptTypePicker", "C# Script",
            script_picker_, inspector_picker_scope(object)); chosen && !read_only) {
        if (*chosen == "action:none")
            execute_script_snapshot_command(object, "binding", before,
                nexus::editor::clear_script_binding(before));
        else if (registry) {
            bool applied = false;
            for (const auto* type : script_inspector_manifest_.available_types(*registry)) {
                for (const auto& uuid : type->source_asset_uuids) {
                    if (*chosen != type->type_id + "|" + uuid) continue;
                    const auto* entry = registry->find_by_uuid(uuid);
                    if (!entry || entry->missing || entry->type != nexus::assets::AssetType::CSharpScript) continue;
                    execute_script_snapshot_command(object, "binding", before,
                        nexus::editor::bind_script_type(before, *type, uuid));
                    applied = true; break;
                }
                if (applied) break;
            }
            if (!applied) NEXUS_WARN("Script picker: selected type is no longer available; reopen the picker");
        }
    }
    if (!read_only) accept_script_drop(object, true);
    if (selected_type && registry) {
        const auto* source = registry->find_by_uuid(component.script_asset_uuid());
        if (source) {
            ImGui::TextDisabled("Source: %s", nexus::core::path_to_utf8(source->relative_path).c_str());
            if (ImGui::SmallButton("Open Source")) project_panel_.open_script_source(component.script_asset_uuid());
            ImGui::TextDisabled("File rename preserves class name and ScriptTypeId; rename code using your IDE.");
        }
    }
    if (compiling)
        ImGui::TextDisabled(
            "Compiling scripts. New types appear after a successful build.");
    else if (compilation.latest_failed && component.script_type_id().empty())
        ImGui::TextColored(EditorTheme::color(EditorTheme::ColorToken::Warning),
            "Script compilation failed. Fix the diagnostics below before selecting the new type.");
    ImGui::TextDisabled("Asset UUID: %s",
        component.script_asset_uuid().empty() ? "Unassigned" :
            component.script_asset_uuid().c_str());
    ImGui::TextDisabled("Script Type: %s",
        component.script_type_id().empty() ? "Unassigned" :
            component.script_type_id().c_str());
    bool enabled = component.enabled();
    const bool enabled_changed = ImGui::Checkbox("Enabled", &enabled);
    if (enabled_changed) {
        auto after = before; after.enabled = enabled;
        execute_script_snapshot_command(object, "enabled", before, after);
    }
    if (read_only) ImGui::EndDisabled();

    ImGui::Text("Compile State: %s", nexus::editor::script_compile_job_state_name(
        project_panel_.script_compile_state()));
    ImGui::Text("Runtime State: %s",
        nexus::scene::script_runtime_state_name(component.runtime_state()));

    const auto* asset_entry = registry && !component.script_asset_uuid().empty()
        ? registry->find_by_uuid(component.script_asset_uuid()) : nullptr;
    const bool missing = !component.script_asset_uuid().empty() &&
        (!asset_entry || asset_entry->missing || !selected_type);
    if (missing)
        ImGui::TextColored(EditorTheme::color(EditorTheme::ColorToken::Warning),
            "Missing Script. The UUID and serialized data are preserved.");
    if (compilation.latest_failed ||
        component.runtime_state() == nexus::scene::ScriptRuntimeState::Failed) {
        ImGui::TextColored(EditorTheme::color(EditorTheme::ColorToken::Warning),
            "Script compile or runtime failed.");
        const std::string diagnostic = !component.runtime_diagnostic().empty()
            ? component.runtime_diagnostic() : compilation.latest_diagnostic;
        if (!diagnostic.empty()) ImGui::TextWrapped("%s", diagnostic.c_str());
    }
    if (!script_inspector_manifest_error_.empty())
        ImGui::TextColored(EditorTheme::color(EditorTheme::ColorToken::Warning),
            "Manifest: %s", script_inspector_manifest_error_.c_str());

    for (const auto& diagnostic : project_panel_.script_compile_diagnostics()) {
        if (!component.script_asset_uuid().empty() &&
            diagnostic.asset_uuid != component.script_asset_uuid()) continue;
        ImGui::PushID((diagnostic.error_code + diagnostic.path.string()).c_str());
        ImGui::TextWrapped("%s(%d,%d) %s: %s",
            diagnostic.path.string().c_str(), diagnostic.line,
            diagnostic.column, diagnostic.error_code.c_str(),
            diagnostic.message.c_str());
        if (ImGui::Button("Open Source"))
            project_panel_.open_script_source(
                diagnostic.asset_uuid, diagnostic.path);
        ImGui::SameLine();
        if (ImGui::Button("Copy Error")) {
            const std::string text = diagnostic.error_code + ": " +
                diagnostic.message;
            ImGui::SetClipboardText(text.c_str());
        }
        ImGui::PopID();
    }

    if (!selected_type) return;
    ImGui::SeparatorText("Serialized Properties");
    for (const auto& declared : selected_type->properties) {
        const auto stored = std::find_if(before.serialized_properties.begin(),
            before.serialized_properties.end(), [&](const auto& property) {
                return property.property_id == declared.property_id;
            });
        const auto& value = stored == before.serialized_properties.end()
            ? declared.default_value : stored->value;
        if (value.index() != declared.default_value.index()) {
            ImGui::TextColored(EditorTheme::color(EditorTheme::ColorToken::Warning),
                "%s: type changed; old value retained",
                declared.display_name.c_str());
            continue;
        }
        auto after = before;
        auto target = std::find_if(after.serialized_properties.begin(),
            after.serialized_properties.end(), [&](const auto& property) {
                return property.property_id == declared.property_id;
            });
        if (target == after.serialized_properties.end()) {
            after.serialized_properties.push_back(
                {declared.property_id, declared.default_value});
            target = std::prev(after.serialized_properties.end());
        }
        bool changed = false;
        if (read_only) ImGui::BeginDisabled();
        if (auto* item = std::get_if<bool>(&target->value))
            changed = ImGui::Checkbox(declared.display_name.c_str(), item);
        else if (auto* item = std::get_if<std::int32_t>(&target->value))
            changed = ImGui::DragInt(declared.display_name.c_str(), item, 1.0f);
        else if (auto* item = std::get_if<float>(&target->value))
            changed = ImGui::DragFloat(declared.display_name.c_str(), item, 0.05f);
        else if (auto* item = std::get_if<glm::vec2>(&target->value))
            changed = ImGui::DragFloat2(declared.display_name.c_str(), &item->x, 0.05f);
        else if (auto* item = std::get_if<glm::vec3>(&target->value))
            changed = ImGui::DragFloat3(declared.display_name.c_str(), &item->x, 0.05f);
        else if (auto* item = std::get_if<glm::vec4>(&target->value)) {
            changed = declared.type == nexus::editor::ScriptInspectorPropertyType::Color
                ? ImGui::ColorEdit4(declared.display_name.c_str(), &item->x)
                : ImGui::DragFloat4(declared.display_name.c_str(), &item->x, 0.05f);
        } else {
            std::string text;
            if (const auto* item = std::get_if<std::string>(&target->value)) text = *item;
            else if (const auto* item = std::get_if<GameObjectId>(&target->value))
                text = item->value();
            else if (const auto* item =
                         std::get_if<nexus::scene::BehaviorAssetUuid>(&target->value))
                text = item->value;
            std::array<char, 512> buffer{};
            std::snprintf(buffer.data(), buffer.size(), "%s", text.c_str());
            changed = ImGui::InputText(declared.display_name.c_str(),
                buffer.data(), buffer.size());
            if (changed) {
                if (std::holds_alternative<std::string>(target->value))
                    target->value = std::string(buffer.data());
                else if (std::holds_alternative<GameObjectId>(target->value))
                    target->value = GameObjectId::from_string(buffer.data());
                else target->value = nexus::scene::BehaviorAssetUuid{buffer.data()};
            }
        }
        process_script_property_item(object, declared.property_id, before,
            after, changed && !read_only);
        if (read_only) ImGui::EndDisabled();
        if (!declared.tooltip.empty() && ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", declared.tooltip.c_str());
    }
    for (const auto& warning : selected_type->warnings)
        ImGui::TextColored(EditorTheme::color(EditorTheme::ColorToken::Warning),
            "%s", warning.c_str());
}

void EditorLayer::hide_inspector_asset_preview() {
    // Suspend pending draws as well as future UI requests at this visibility boundary.
    if(auto* service=asset_preview_session_.service();service && inspector_preview_binding_.key())
        service->set_model_preview_visible(*inspector_preview_binding_.key(),false);
    inspector_preview_binding_.clear();inspector_model_preview_dragging_=false;
}
bool EditorLayer::draw_asset_inspector_preview(
    const std::filesystem::path& asset_path) {
    if (asset_path != inspector_preview_asset_path_) {
        hide_inspector_asset_preview();
        inspector_preview_asset_path_ = asset_path;
        ++inspector_preview_selection_generation_;
        inspector_model_preview_yaw_ = 25.0f;
        inspector_model_preview_pitch_ = 15.0f;
        inspector_model_preview_zoom_ = 1.0f;
        inspector_normal_map_readable_ = false;
        inspector_model_preview_dragging_=false;
    }

    const bool material_path=asset_path.extension()==".mat" || asset_path.extension()==".nmat" ||
        asset_path.extension()==".nmaterial";
    if(!EditorTheme::section_header("Asset Preview",ImGuiTreeNodeFlags_DefaultOpen)) {
        inspector_model_preview_dragging_=false;
        hide_inspector_asset_preview();return !material_path;
    }
    const auto available = ImGui::GetContentRegionAvail();
    const std::uint32_t preview_size=nexus::editor::preview::inspector_preview_size(available.x,available.y);
    if(!preview_size || !ImGui::IsRectVisible(ImVec2(float(preview_size),float(preview_size)))) {
        inspector_model_preview_dragging_=false;
        hide_inspector_asset_preview();ImGui::TextDisabled("Preview hidden or size unavailable.");return !material_path;
    }
    auto request = project_panel_.selected_asset_preview_request(
        preview_size, preview_size, inspector_preview_settings_generation_);
    if (!request) {
        hide_inspector_asset_preview();ImGui::TextColored(EditorTheme::color(EditorTheme::ColorToken::Warning),"Missing or unavailable asset preview");
        ImGui::TextWrapped("%s",nexus::core::path_to_utf8(asset_path.filename()).c_str());
        ImGui::BeginChild("##AssetPreviewPlaceholder",ImVec2(float(preview_size),float(preview_size)),true);
        ImGui::TextDisabled("No preview available");ImGui::EndChild();return true;
    }

    const auto type = request->key.preview_type;
    const bool material =
        type == nexus::editor::preview::AssetPreviewType::Material;
    const bool model = type == nexus::editor::preview::AssetPreviewType::Model;
    const bool texture =
        type == nexus::editor::preview::AssetPreviewType::Texture;
    if (!material && !model && !texture) return false;
    if(material) ImGui::TextDisabled("CPU sphere approximation; may differ from Scene shading.");

    ImGui::Text("%s: %s",
        nexus::editor::preview::asset_preview_type_name(type),
        nexus::core::path_to_utf8(asset_path.filename()).c_str());
    ImGui::TextDisabled("UUID: %s", request->key.asset_uuid.c_str());
    ImGui::Separator();

    request->realtime=model;
    if(model)request->model_camera={true,inspector_model_preview_yaw_,inspector_model_preview_pitch_,inspector_model_preview_zoom_};
    const auto current_key=request->key;
    auto interactive_request=*request;
    if(inspector_preview_binding_.key() && *inspector_preview_binding_.key()!=current_key)hide_inspector_asset_preview();
    inspector_preview_binding_.select(current_key);
    const auto query = project_panel_.query_asset_preview(std::move(*request));
    std::uint64_t texture_id = 0;
    if (query && inspector_preview_binding_.accepts(current_key) && query->handle.valid() &&
        (query->state==nexus::editor::preview::AssetPreviewState::Ready || query->showing_stale_preview) && !query->error.failed())
        texture_id = project_panel_.resolve_asset_preview_texture(query->handle);

    const ImVec2 image_size{
        static_cast<float>(preview_size), static_cast<float>(preview_size)};
    if (preview_size == 0) {
        ImGui::TextDisabled("Preview hidden: Inspector is too narrow.");
    } else if (texture_id != 0) {
        const auto fit=nexus::editor::preview::fit_texture_preview_thumbnail(query->gpu_publication.width,query->gpu_publication.height,float(preview_size));
        ImGui::Image(static_cast<ImTextureID>(texture_id), ImVec2(fit.first,fit.second));
        if(model) {
            const bool hovered=ImGui::IsItemHovered();
            auto& io=ImGui::GetIO();
            if(hovered)ImGui::SetKeyOwner(ImGuiKey_MouseWheelY,ImGui::GetID("##ModelOrbitInput"));
            if(hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left))inspector_model_preview_dragging_=true;
            if(!ImGui::IsMouseDown(ImGuiMouseButton_Left))inspector_model_preview_dragging_=false;
            if(hovered && inspector_model_preview_dragging_ && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                inspector_model_preview_yaw_=std::fmod(inspector_model_preview_yaw_+io.MouseDelta.x*.5f,360.f);
                inspector_model_preview_pitch_=std::clamp(inspector_model_preview_pitch_-io.MouseDelta.y*.5f,-85.f,85.f);
            }
            if(hovered && io.MouseWheel!=0)inspector_model_preview_zoom_=std::clamp(
                inspector_model_preview_zoom_*std::exp(-io.MouseWheel*.15f),.35f,4.f);
            const nexus::editor::preview::ModelPreviewCameraSettings camera{
                true,inspector_model_preview_yaw_,inspector_model_preview_pitch_,inspector_model_preview_zoom_};
            if(camera!=interactive_request.model_camera) {
                interactive_request.model_camera=camera;
                project_panel_.query_asset_preview(std::move(interactive_request));
            }
        }
    } else {
        ImGui::BeginChild("##AssetPreviewPlaceholder", image_size, true);
        const char* status = query
            ? nexus::editor::preview::asset_preview_state_name(query->state)
            : "Unavailable";
        if (query && query->error.failed()) {
            ImGui::TextColored(
                EditorTheme::color(EditorTheme::ColorToken::Warning),
                "Preview failed");
            ImGui::TextWrapped("%s", query->error.user_message.c_str());
        } else {
            ImGui::TextDisabled("%s preview: %s",
                nexus::editor::preview::asset_preview_type_name(type), status);
        }
        ImGui::EndChild();
    }

    if (texture) {
        ImGui::TextDisabled(
            "Dimensions, mip count, format and color space are loaded "
            "asynchronously with the preview.");
    } else if (model) {
        ImGui::TextDisabled("Drag to orbit; wheel to zoom (lowest complete LOD)");
        if(ImGui::Button(nexus::editor::i18n::text("Reset View"))) {
            inspector_model_preview_yaw_=25.f;inspector_model_preview_pitch_=15.f;inspector_model_preview_zoom_=1.f;
            inspector_model_preview_dragging_=false;
        }
        const auto payload = query
            ? std::dynamic_pointer_cast<const
                  nexus::editor::preview::ModelPreviewPayload>(
                  query->metadata_payload)
            : nullptr;
        if (payload) {
            ImGui::SeparatorText("Model Statistics");
            ImGui::Text("Nodes: %u", payload->node_count);
            ImGui::Text("Meshes: %u", payload->mesh_count);
            ImGui::Text("Materials: %u", payload->material_count);
            ImGui::Text("Chunks: %u", payload->chunk_count);
            ImGui::Text("LODs: %u", payload->lod_count);
            ImGui::Text("Meshlets: %u", payload->meshlet_count);
        } else {
            ImGui::TextDisabled("Model statistics are preparing asynchronously.");
        }
    }

    // Material keeps its existing editable property drawer below the preview.
    // Texture and Model previews never touch Scene history or revision state.
    return !material;
}

void EditorLayer::draw_inspector() {
    const auto* picker_target = scene_ ? scene_->game_object(selection_.primary_id()) : nullptr;
    const auto picker_scope = picker_target &&
        project_panel_.inspector_source() != InspectorSelectionSource::ProjectAsset
        ? inspector_picker_scope(*picker_target) : std::string{};
    for (auto* picker : {&component_picker_, &model_picker_, &material_picker_,
                         &texture_picker_, &font_picker_, &script_picker_})
        picker->validate(picker_scope);
    if (picker_target) {
        if (!picker_target->has_component(ComponentType::Model)) model_picker_.cancel();
        if (!picker_target->has_component(ComponentType::MeshRenderer)) material_picker_.cancel();
        if (!picker_target->has_component(ComponentType::UIImage)) texture_picker_.cancel();
        if (!picker_target->has_component(ComponentType::UIText)) font_picker_.cancel();
        if (!picker_target->has_component(ComponentType::Script)) script_picker_.cancel();
    }
    inspector_add_component_popup_open_ = component_picker_.model.active();
    const bool inspector_visible = ImGui::Begin(nexus::editor::i18n::window("Inspector"));
    if (!inspector_visible) {
        inspector_model_preview_dragging_=false;
        hide_inspector_asset_preview();
        ImGui::End();
        return;
    }

    const bool asset_inspector = project_panel_.inspector_source() == InspectorSelectionSource::ProjectAsset;
    const std::filesystem::path selected_asset = asset_inspector
        ? (project_panel_.selected_asset_path().empty() ? project_panel_.missing_selected_asset_path() : project_panel_.selected_asset_path())
        : std::filesystem::path{};
    if(selected_asset.empty())hide_inspector_asset_preview();
    if (!selected_asset.empty() &&
        draw_asset_inspector_preview(selected_asset)) {
        ImGui::End();
        return;
    }
    if (asset_inspector && (!project_panel_.selected_material_asset() || !authoring_edits_allowed())) {
        ImGui::TextUnformatted(nexus::editor::i18n::text("Project Asset"));
        ImGui::TextDisabled("Path: %s", selected_asset.string().c_str());
        ImGui::TextDisabled("No editable asset drawer available.");
        ImGui::End();
        return;
    }

    if (!authoring_edits_allowed()) {
        ImGui::TextDisabled("Play Mode: persistent Inspector editing is locked");
        if (GameObject* object = selected_game_object()) {
            ImGui::Separator();
            ImGui::Text("Selected: %s", object->name().c_str());
            ImGui::TextDisabled(
                "GameObjectId: %s", object->id().value().c_str());
            if (auto* script =
                    object->component<nexus::scene::ScriptComponent>()) {
                ImGui::Separator();
                draw_script_component(*object, *script, true);
            }
        }
        ImGui::End();
        return;
    }

    if (MaterialAsset* material_asset = asset_inspector ? project_panel_.selected_material_asset() : nullptr) {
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
        ImGui::TextUnformatted(nexus::editor::i18n::text("No GameObject selected"));
        ImGui::End();
        return;
    }
    const auto& selected_node = selection_.model_node();
    if (selected_node &&
        selected_node->game_object_id == component_object->id()) {
        ModelComponent* model =
            component_object->component<ModelComponent>();
        ModelInstance* instance =
            model != nullptr ? model->runtime_instance() : nullptr;
        if (instance != nullptr &&
            selected_node->node_index < instance->nodes().size()) {
            const ModelInstanceNode& node =
                instance->nodes()[selected_node->node_index];
            ImGui::TextUnformatted(nexus::editor::i18n::text("Source Node (Read Only)"));
            ImGui::Separator();
            ImGui::Text("Name: %s",
                node.name.empty() ? "Unnamed Model Node" : node.name.c_str());
            ImGui::Text("Node Index: %u", selected_node->node_index);
            ImGui::TextDisabled(
                "Owner GameObject: %s", component_object->name().c_str());
            if (node.parent_index == nexus::assets::kInvalidModelNodeIndex)
                ImGui::TextDisabled("Parent Node: None");
            else
                ImGui::TextDisabled(
                    "Parent Node Index: %u", node.parent_index);
            ImGui::Text("Mesh Bindings: %zu", node.meshes.size());
            if (!node.source_node_path.empty())
                ImGui::TextWrapped(
                    "Source Path: %s", node.source_node_path.c_str());
            ImGui::Spacing();
            ImGui::TextWrapped("%s", nexus::editor::i18n::text(
                "Imported source node; not a GameObject."));
            ImGui::TextWrapped("%s", nexus::editor::i18n::text(
                "Select its owner to edit Transform or components."));
            if (ImGui::Button(nexus::editor::i18n::text("Select Owner")))
                select_game_object(component_object->id());
            ImGui::End();
            return;
        }
    }
    if (scene_) {
        if (const auto* link = scene_->prefab_instance_link(component_object->id())) {
            ImGui::TextDisabled("Prefab: %s", link->prefab_asset_uuid.uuid.c_str());
            if (link->missing_prefab)
                ImGui::TextColored(ImVec4(1.0f, 0.65f, 0.2f, 1.0f), "Missing Prefab");
            if (link->instance_root_id == component_object->id()) {
                if (auto state = nexus::scene::inspect_prefab_overrides(*scene_, component_object->id())) {
                    for (const auto& entry : state->entries)
                        ImGui::BulletText("Override: %s [%s]", entry.display_name.c_str(), entry.property_id.c_str());
                    if (!state->entries.empty() && ImGui::Button("Revert Prefab Overrides")) {
                        std::string error;
                        auto before = nexus::scene::capture_subtree(
                            *scene_, component_object->id(), &error);
                        auto after = nexus::scene::build_revert_all_prefab_snapshot(
                            *scene_, *state, &error);
                        if (before && after) {
                            auto context = command_context();
                            const auto result = command_stack_.execute(
                                std::make_unique<nexus::editor::PrefabInstanceCommand>(
                                    context.command_scope(), std::move(*before),
                                    std::move(after), state->identity,
                                    state->baseline, state->generation,
                                    nexus::editor::PrefabInstanceCommand::Action::RevertAll),
                                context);
                            if (!result.success) {
                                if (!result.reported)
                                    NEXUS_ERROR("Revert Prefab Overrides failed: {}",
                                        result.error);
                            }
                            // Revert may replace the subtree even when a later
                            // validation step fails. Do not let the remainder of
                            // this Inspector frame dereference old object/component
                            // addresses; reacquire everything next frame.
                            ImGui::End();
                            return;
                        } else {
                            NEXUS_ERROR("Revert Prefab Overrides failed: {}", error);
                        }
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("Unpack Prefab")) {
                        std::string error;auto before=nexus::scene::capture_subtree(*scene_,component_object->id(),&error);
                        if(before){auto context=command_context();command_stack_.execute(std::make_unique<nexus::editor::PrefabInstanceCommand>(context.command_scope(),std::move(*before),std::nullopt,state->identity,state->baseline,state->generation,nexus::editor::PrefabInstanceCommand::Action::Unpack),context);}
                    }
                    ImGui::TextDisabled("Apply To Prefab, nested Prefab, Variant and structural overrides are not supported.");
                }
            }
        }
    }


    draw_game_object_header(*component_object);
    ImGui::Separator();
    if (TransformComponent* transform =
            component_object->component<TransformComponent>())
        draw_transform_component(*component_object, *transform);
    if (ModelComponent* model =
            component_object->component<ModelComponent>()) {
        draw_model_component(*component_object, *model);
    }
    if (MeshRendererComponent* renderer =
            component_object->component<MeshRendererComponent>()) {
        draw_mesh_renderer_component(
            *component_object, *renderer);
    }
    if (CameraComponent* camera =
            component_object->component<CameraComponent>())
        draw_camera_component(*component_object, *camera);
    if (DirectionalLightComponent* light =
            component_object->component<DirectionalLightComponent>())
        draw_directional_light_component(*component_object, *light);
    if (auto* collider = component_object->component<BoxColliderComponent>())
        draw_collider_component(*component_object, *collider);
    if (auto* collider = component_object->component<SphereColliderComponent>())
        draw_collider_component(*component_object, *collider);
    if (auto* body = component_object->component<RigidbodyComponent>())
        draw_rigidbody_component(*component_object, *body);
    if (auto* canvas = component_object->component<UICanvasComponent>())
        draw_ui_canvas_component(*component_object, *canvas);
    if (auto* rect = component_object->component<UIRectComponent>())
        draw_ui_rect_component(*component_object, *rect);
    if (auto* image = component_object->component<UIImageComponent>())
        draw_ui_image_component(*component_object, *image);
    if (auto* text = component_object->component<UITextComponent>())
        draw_ui_text_component(*component_object, *text);
    if (auto* button = component_object->component<UIButtonComponent>())
        draw_ui_button_component(*component_object, *button);
    if (nexus::scene::BehaviorComponent* behavior =
            component_object->component<nexus::scene::BehaviorComponent>()) {
        if (draw_component_header(
                *component_object, ComponentType::Behavior,
                "Behavior", true)) {
            const auto* behavior_descriptor = runtime_behavior_registry_.find(
                behavior->behavior_type_id());
            if (!behavior_descriptor)
                ImGui::TextDisabled("Missing Behavior: %s",
                    behavior->behavior_type_id().value.empty()
                        ? "Unassigned"
                        : behavior->behavior_type_id().value.c_str());
            else
                ImGui::Text("Type: %s",
                    behavior_descriptor->display_name.c_str());
            const bool rotator = behavior->behavior_type_id().value ==
                nexus::runtime::kRotatorBehaviorTypeId;
            const bool mover = behavior->behavior_type_id().value ==
                nexus::runtime::kMoverBehaviorTypeId;
            const bool spawner = behavior->behavior_type_id().value ==
                nexus::runtime::kSpawnerBehaviorTypeId;
            const auto property_value = [&](std::string_view id, auto fallback) {
                using Value = decltype(fallback);
                for (const auto& property : behavior->serialized_properties())
                    if (property.property_id == id)
                        if (const auto* value = std::get_if<Value>(&property.value))
                            return *value;
                return fallback;
            };
            if (play_mode_controller_.is_playing()) ImGui::BeginDisabled();
            const auto enabled_before = nexus::scene::ComponentPropertyValue{
                behavior->enabled()};
            bool enabled = behavior->enabled();
            const bool enabled_edited = ImGui::Checkbox("Enabled", &enabled);
            process_component_property_item(
                *component_object, ComponentType::Behavior,
                nexus::scene::ComponentPropertyId::BehaviorEnabled,
                enabled_before, nexus::scene::ComponentPropertyValue{enabled},
                enabled_edited);
            if (rotator) {
                glm::vec3 angular_velocity(0.0f, 45.0f, 0.0f);
                bool use_local_space = true;
                for (const auto& property : behavior->serialized_properties()) {
                    if (property.property_id ==
                            nexus::runtime::kRotatorAngularVelocityProperty) {
                        if (const auto* value =
                                std::get_if<glm::vec3>(&property.value))
                            angular_velocity = *value;
                    } else if (property.property_id ==
                                   nexus::runtime::kRotatorUseLocalSpaceProperty) {
                        if (const auto* value = std::get_if<bool>(&property.value))
                            use_local_space = *value;
                    }
                }
                const auto velocity_before =
                    nexus::scene::ComponentPropertyValue{angular_velocity};
                const bool velocity_edited = ImGui::DragFloat3(
                    "Angular Velocity (deg/s)", &angular_velocity.x, 1.0f);
                process_component_property_item(
                    *component_object, ComponentType::Behavior,
                    nexus::scene::ComponentPropertyId::BehaviorAngularVelocity,
                    velocity_before,
                    nexus::scene::ComponentPropertyValue{angular_velocity},
                    velocity_edited);
                const auto local_before = nexus::scene::ComponentPropertyValue{
                    use_local_space};
                const bool local_edited = ImGui::Checkbox(
                    "Use Local Space", &use_local_space);
                process_component_property_item(
                    *component_object, ComponentType::Behavior,
                    nexus::scene::ComponentPropertyId::BehaviorUseLocalSpace,
                    local_before,
                    nexus::scene::ComponentPropertyValue{use_local_space},
                    local_edited);
            } else if (mover) {
                float speed = property_value(
                    nexus::runtime::kMoverMoveSpeedProperty, 1.0f);
                glm::vec3 direction = property_value(
                    nexus::runtime::kMoverDirectionProperty,
                    glm::vec3(0.0f, 0.0f, 1.0f));
                bool local = property_value(
                    nexus::runtime::kMoverLocalSpaceProperty, true);
                bool use_input = property_value(
                    nexus::runtime::kMoverUseInputAxisProperty, false);
                const auto speed_before = nexus::scene::ComponentPropertyValue{speed};
                const bool speed_edited = ImGui::DragFloat(
                    "Move Speed", &speed, 0.05f, 0.0f);
                process_component_property_item(*component_object,
                    ComponentType::Behavior,
                    nexus::scene::ComponentPropertyId::BehaviorMoveSpeed,
                    speed_before, nexus::scene::ComponentPropertyValue{speed},
                    speed_edited);
                const auto direction_before =
                    nexus::scene::ComponentPropertyValue{direction};
                const bool direction_edited = ImGui::DragFloat3(
                    "Direction", &direction.x, 0.05f);
                process_component_property_item(*component_object,
                    ComponentType::Behavior,
                    nexus::scene::ComponentPropertyId::BehaviorDirection,
                    direction_before,
                    nexus::scene::ComponentPropertyValue{direction},
                    direction_edited);
                const auto local_before = nexus::scene::ComponentPropertyValue{local};
                const bool local_edited = ImGui::Checkbox("Local Space", &local);
                process_component_property_item(*component_object,
                    ComponentType::Behavior,
                    nexus::scene::ComponentPropertyId::BehaviorMoverLocalSpace,
                    local_before, nexus::scene::ComponentPropertyValue{local},
                    local_edited);
                const auto input_before = nexus::scene::ComponentPropertyValue{use_input};
                const bool input_edited = ImGui::Checkbox(
                    "Use Input Axis (WASD)", &use_input);
                process_component_property_item(*component_object,
                    ComponentType::Behavior,
                    nexus::scene::ComponentPropertyId::BehaviorUseInputAxis,
                    input_before, nexus::scene::ComponentPropertyValue{use_input},
                    input_edited);
            } else if (spawner) {
                bool on_start = property_value(
                    nexus::runtime::kSpawnerSpawnOnStartProperty, true);
                float interval = property_value(
                    nexus::runtime::kSpawnerSpawnIntervalProperty, 1.0f);
                std::int32_t maximum = property_value(
                    nexus::runtime::kSpawnerMaxCountProperty, std::int32_t{10});
                const auto start_before = nexus::scene::ComponentPropertyValue{on_start};
                const bool start_edited = ImGui::Checkbox("Spawn On Start", &on_start);
                process_component_property_item(*component_object,
                    ComponentType::Behavior,
                    nexus::scene::ComponentPropertyId::BehaviorSpawnOnStart,
                    start_before, nexus::scene::ComponentPropertyValue{on_start},
                    start_edited);
                const auto interval_before = nexus::scene::ComponentPropertyValue{interval};
                const bool interval_edited = ImGui::DragFloat(
                    "Spawn Interval", &interval, 0.05f, 0.001f);
                process_component_property_item(*component_object,
                    ComponentType::Behavior,
                    nexus::scene::ComponentPropertyId::BehaviorSpawnInterval,
                    interval_before, nexus::scene::ComponentPropertyValue{interval},
                    interval_edited);
                const auto max_before = nexus::scene::ComponentPropertyValue{maximum};
                const bool max_edited = ImGui::DragInt(
                    "Max Count", &maximum, 1.0f, 0);
                process_component_property_item(*component_object,
                    ComponentType::Behavior,
                    nexus::scene::ComponentPropertyId::BehaviorMaxCount,
                    max_before, nexus::scene::ComponentPropertyValue{maximum},
                    max_edited);
            } else {
                ImGui::TextDisabled(
                    "Behavior properties are unavailable for this type.");
            }
            if (play_mode_controller_.is_playing()) ImGui::EndDisabled();
        }
    }
    if (nexus::scene::ScriptComponent* script =
            component_object->component<nexus::scene::ScriptComponent>()) {
        draw_script_component(*component_object, *script, false);
    }
    draw_add_component_popup(*component_object);
    submit_inspector_component_commands(*component_object);
    ImGui::End();
    return;

}

void EditorLayer::draw_transform_gizmo() {
    if (!authoring_edits_allowed()) return;
    if (scene_hand_tool_active_ || scene_ == nullptr || selection_.model_node()) {
        if (gizmo_transform_transaction_.active() &&
            gizmo_transform_transaction_.descriptor().source ==
                nexus::editor::EditorEditSource::Gizmo) {
            auto context = command_context();
            gizmo_transform_transaction_.cancel_edit(context);
            gizmo_transform_object_id_ = {};
            gizmo_transform_changed_ = false;
        }
        gizmo_was_using_ = false;
        return;
    }

    GameObject* selected = selected_game_object();
    TransformComponent* selected_component = selected != nullptr
        ? selected->component<TransformComponent>()
        : nullptr;
    if (gizmo_transform_transaction_.active() &&
        gizmo_transform_transaction_.descriptor().source ==
            nexus::editor::EditorEditSource::Gizmo &&
        (selected == nullptr || selected_component == nullptr ||
         selected->id() != gizmo_transform_object_id_)) {
        auto context = command_context();
        gizmo_transform_transaction_.cancel_edit(context);
        gizmo_transform_object_id_ = {};
        gizmo_transform_changed_ = false;
        gizmo_cancelled_until_release_ = true;
    }
    if (selected == nullptr || selected_component == nullptr) {
        gizmo_was_using_ = false;
        return;
    }

    ImGuizmo::SetOrthographic(false);
    ImGuizmo::SetGizmoSizeClipSpace(0.12f);
    ImGuizmo::SetDrawlist(ImGui::GetWindowDrawList());
    ImGuizmo::SetRect(
        scene_viewport_min_.x,
        scene_viewport_min_.y,
        scene_viewport_size_.x,
        scene_viewport_size_.y);

    glm::mat4 model_matrix = selected_component->world_transform();
    const Transform local_before_manipulate =
        selected_component->local_transform();
    glm::mat4 delta_matrix = glm::mat4(1.0f);
    glm::mat4 gizmo_projection_matrix = scene_projection_matrix_;
    gizmo_projection_matrix[1][1] *= -1.0f;

    float snap_values[3]{};
    const float snap = gizmo_operation_ == ImGuizmo::ROTATE
        ? editor_rotate_snap_degrees_
        : gizmo_operation_ == ImGuizmo::SCALE
            ? editor_scale_snap_
            : editor_move_snap_;
    snap_values[0] = snap_values[1] = snap_values[2] = snap;
    const bool changed = ImGuizmo::Manipulate(
        glm::value_ptr(scene_view_matrix_),
        glm::value_ptr(gizmo_projection_matrix),
        gizmo_operation_,
        gizmo_mode_,
        glm::value_ptr(model_matrix),
        glm::value_ptr(delta_matrix),
        editor_snap_enabled_ ? snap_values : nullptr);
    const bool using_gizmo = ImGuizmo::IsUsing();
    if (!using_gizmo) gizmo_cancelled_until_release_ = false;
    const bool began_using = using_gizmo && !gizmo_was_using_;
    if (began_using && !gizmo_cancelled_until_release_) {
        auto context = command_context();
        finish_active_edit_session_before_begin(context);
        const nexus::editor::TransformCommandOperation operation =
            gizmo_operation_ == ImGuizmo::ROTATE
                ? nexus::editor::TransformCommandOperation::Rotation
                : gizmo_operation_ == ImGuizmo::SCALE
                    ? nexus::editor::TransformCommandOperation::Scale
                    : nexus::editor::TransformCommandOperation::Position;
        gizmo_transform_object_id_ = selected->id();
        gizmo_transform_before_ = local_before_manipulate;
        gizmo_world_before_ = selected_component->world_transform();
        gizmo_transform_operation_ = operation;
        gizmo_transform_changed_ = false;
        const auto result = gizmo_transform_transaction_.begin_edit(
            nexus::editor::EditorEditDescriptor{
                .project_uuid = context.project_id,
                .scene_id = context.scene_id,
                .scene_generation = context.scene_generation,
                .game_object_id = selected->id(),
                .component_type = ComponentType::Transform,
                .transform_operation = operation,
                .merge_key = "transform:" + selected->id().value(),
                .source = nexus::editor::EditorEditSource::Gizmo,
                .before_value = local_before_manipulate},
            std::make_unique<nexus::editor::TransformCommand>(
                context.scene_id, selected->id(), local_before_manipulate,
                local_before_manipulate, operation),
            context);
        if (!result.success && !result.reported)
            NEXUS_ERROR("Cannot begin Gizmo Transform edit: {}", result.error);
    }
    const bool escape = gizmo_transform_transaction_.active() &&
        ImGui::IsKeyPressed(ImGuiKey_Escape, false);
    if (escape) {
        auto context = command_context();
        const auto result = gizmo_transform_transaction_.cancel_edit(context);
        if (!result.success)
            NEXUS_ERROR("Cannot cancel Gizmo Transform edit: {}", result.error);
        gizmo_transform_object_id_ = {};
        gizmo_transform_changed_ = false;
        gizmo_cancelled_until_release_ = true;
    } else if (changed && gizmo_transform_transaction_.active() &&
               gizmo_transform_transaction_.descriptor().source ==
                   nexus::editor::EditorEditSource::Gizmo) {
        glm::mat4 parent_world(1.0f);
        if (const GameObject* parent = scene_->game_object(selected->parent_id())) {
            if (const TransformComponent* parent_transform =
                    parent->component<TransformComponent>()) {
                parent_world = parent_transform->world_transform();
            }
        }
        Transform local_after = selected_component->local_transform();
        if (!local_after.set_from_matrix(glm::inverse(parent_world) * model_matrix)) {
            auto context = command_context();
            const auto result = gizmo_transform_transaction_.cancel_edit(context);
            if (!result.success)
                NEXUS_ERROR("Cannot cancel invalid Gizmo transform: {}", result.error);
            gizmo_transform_object_id_ = {};
            gizmo_transform_changed_ = false;
            gizmo_cancelled_until_release_ = true;
        } else {
            auto context = command_context();
            const auto result = gizmo_transform_transaction_.preview_update(
                local_after,
                std::make_unique<nexus::editor::TransformCommand>(
                    context.scene_id, selected->id(),
                    gizmo_transform_before_, local_after,
                    gizmo_transform_operation_),
                context);
            if (result.success) {
                gizmo_transform_changed_ = true;
            } else {
                NEXUS_ERROR("Cannot update Gizmo Transform edit: {}", result.error);
                gizmo_transform_transaction_.cancel(context);
                gizmo_transform_changed_ = false;
                gizmo_cancelled_until_release_ = true;
            }
        }
    }
    if (!using_gizmo && gizmo_transform_transaction_.active() &&
        gizmo_transform_transaction_.descriptor().source ==
            nexus::editor::EditorEditSource::Gizmo)
        commit_gizmo_edit_transaction();
    gizmo_was_using_ = using_gizmo;
}

void EditorLayer::commit_gizmo_edit_transaction() {
    if (!gizmo_transform_transaction_.active()) return;
    auto context = command_context();
    GameObject* object = scene_ == nullptr
        ? nullptr
        : scene_->game_object(gizmo_transform_object_id_);
    const TransformComponent* component = object == nullptr
        ? nullptr
        : object->component<TransformComponent>();
    const bool has_change = gizmo_transform_changed_ && component != nullptr &&
        !nexus::editor::equal_transform_snapshot(
            gizmo_transform_before_, component->local_transform());
    const auto result = has_change
        ? gizmo_transform_transaction_.commit(command_stack_, context)
        : gizmo_transform_transaction_.cancel(context);
    if (!result.success && !result.reported)
        NEXUS_ERROR("Cannot finish Gizmo Transform edit: {}", result.error);
    else if (has_change)
        NEXUS_TRACE(
            "Gizmo Transform command committed: object='{}' operation={}",
            gizmo_transform_object_id_.value(),
            static_cast<int>(gizmo_transform_operation_));
    gizmo_transform_object_id_ = {};
    gizmo_transform_changed_ = false;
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

    RenderProxySelectionId closest_selection;
    float closest_distance = std::numeric_limits<float>::max();
    const SceneRenderData& render_data = scene_->extract_render_data();
    for (const SceneMeshRenderData& object : render_data.mesh_renderers) {
        const GameObject* game_object =
            scene_->game_object(object.game_object_id);
        if (!object.mesh_ready || !object.world_bounds.valid() ||
            !nexus::editor::scene_picking_candidate_allowed({
                object.active,
                game_object == nullptr || game_object->editor_hidden(),
                false,
                true}))
            continue;
        float hit_distance = 0.0f;
        if (intersect_ray_aabb(
                ray_origin,
                ray_direction,
                object.world_bounds,
                hit_distance) &&
            hit_distance < closest_distance) {
            closest_distance = hit_distance;
            closest_selection = {object.game_object_id,
                kInvalidRenderProxyNodeIndex};
        }
    }
    for (const SceneModelRenderData& model : render_data.models) {
        const GameObject* game_object =
            scene_->game_object(model.game_object_id);
        const bool runtime_detached = model.runtime_instance == nullptr ||
            model.runtime_instance->runtime_detached();
        if (!nexus::editor::scene_picking_candidate_allowed({
                model.active,
                game_object == nullptr || game_object->editor_hidden(),
                runtime_detached,
                model.runtime_ready()}))
            continue;
        for (const RenderProxyNode& node : model.nodes) {
            for (uint32_t range_index = node.mesh_range_begin;
                 range_index < node.mesh_range_begin +
                     node.mesh_range_count;
                 ++range_index) {
                if (range_index >= model.mesh_ranges.size()) break;
                const RenderProxyMeshRange& range =
                    model.mesh_ranges[range_index];
                if (!range.gpu_mesh) continue;
                const auto test_world_bounds = [&](const Aabb& world_bounds) {
                    float hit_distance = 0.0f;
                    if (intersect_ray_aabb(
                            ray_origin,
                            ray_direction,
                            world_bounds,
                            hit_distance) &&
                            hit_distance < closest_distance) {
                        closest_distance = hit_distance;
                        closest_selection = node.selection_id;
                    }
                };
                if (!range.gpu_mesh->chunks().empty()) {
                    // Chunk bounds are cached in RenderProxy and already
                    // include the ModelNode world Transform.
                    if (range.submesh_index != 0) continue;
                    for (const Aabb& bounds : range.chunk_world_bounds)
                        test_world_bounds(bounds);
                } else {
                    const auto& submeshes = range.gpu_mesh->submeshes();
                    if (range.submesh_index < submeshes.size()) {
                        test_world_bounds(
                            submeshes[range.submesh_index].bounds.transformed(
                                node.transform));
                    }
                }
            }
        }
    }

    if (closest_selection.selects_model_node()) {
        selection_.select_model_node(
            closest_selection.game_object_id,
            closest_selection.model_node_index);
        project_panel_.show_game_object_inspector();
    } else if (closest_selection.valid()) {
        select_game_object(closest_selection.game_object_id);
    }
    if(closest_selection.valid()) reveal_hierarchy_selection();
}

void EditorLayer::draw_physics_debug_overlay() {
    if (!physics_debug_draw_enabled_ || !scene_ || !scene_view_visible_ ||
        scene_viewport_size_.x <= 1.0f || scene_viewport_size_.y <= 1.0f)
        return;

    constexpr std::size_t kMaximumSnapshotBodies = 4096;
    constexpr std::size_t kMaximumDrawnBodies = 256;
    constexpr int kSphereSegments = 24;
    const glm::mat4 view_projection = scene_projection_matrix_ * scene_view_matrix_;
    const ImVec2 viewport_max = scene_viewport_min_ + scene_viewport_size_;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->PushClipRect(scene_viewport_min_, viewport_max, true);

    const auto project = [&](const glm::vec3& world, ImVec2& screen) {
        const glm::vec4 clip = view_projection * glm::vec4(world, 1.0f);
        if (clip.w <= 0.001f || !std::isfinite(clip.w)) return false;
        const glm::vec3 ndc = glm::vec3(clip) / clip.w;
        if (!std::isfinite(ndc.x) || !std::isfinite(ndc.y) ||
            ndc.z < 0.0f || ndc.z > 1.0f) return false;
        screen = {scene_viewport_min_.x + (ndc.x * 0.5f + 0.5f) * scene_viewport_size_.x,
            scene_viewport_min_.y + (ndc.y * 0.5f + 0.5f) * scene_viewport_size_.y};
        return true;
    };
    const auto segment = [&](const glm::vec3& from, const glm::vec3& to,
                             ImU32 color, float width = 1.25f) {
        ImVec2 a, b;
        if (project(from, a) && project(to, b)) draw->AddLine(a, b, color, width);
    };
    const auto visible = [&](const glm::vec3& center, float radius) {
        ImVec2 middle, edge;
        if (!project(center, middle)) return false;
        float pixel_radius = 24.0f;
        if (project(center + glm::vec3(radius, 0.0f, 0.0f), edge))
            pixel_radius = std::max(pixel_radius, std::abs(edge.x - middle.x));
        return middle.x + pixel_radius >= scene_viewport_min_.x &&
            middle.y + pixel_radius >= scene_viewport_min_.y &&
            middle.x - pixel_radius <= viewport_max.x &&
            middle.y - pixel_radius <= viewport_max.y;
    };
    std::size_t drawn = 0;
    const auto draw_body = [&](const nexus::physics::PhysicsBodyDescriptor& descriptor,
                               const glm::vec3& center, const glm::quat& rotation,
                               bool sleeping) {
        if (drawn >= kMaximumDrawnBodies) return;
        const glm::vec3 extents(descriptor.box_half_extent[0],
            descriptor.box_half_extent[1], descriptor.box_half_extent[2]);
        const float radius = descriptor.shape == nexus::physics::PhysicsShapeType::Sphere
            ? descriptor.sphere_radius : glm::length(extents);
        if (!std::isfinite(radius) || !visible(center, radius)) return;
        ++drawn;
        ImU32 color = descriptor.is_trigger ? IM_COL32(245, 90, 210, 225) :
            descriptor.motion == nexus::physics::PhysicsMotionType::Dynamic
                ? IM_COL32(80, 220, 110, 225) :
            descriptor.motion == nexus::physics::PhysicsMotionType::Kinematic
                ? IM_COL32(80, 165, 245, 225) :
                IM_COL32(245, 195, 75, 225);
        if (sleeping) color = IM_COL32(130, 140, 145, 125);
        const auto point = [&](const glm::vec3& local) {
            return center + rotation * local;
        };
        if (descriptor.shape == nexus::physics::PhysicsShapeType::Box) {
            const glm::vec3 corners[8] = {
                point({-extents.x, -extents.y, -extents.z}),
                point({ extents.x, -extents.y, -extents.z}),
                point({-extents.x,  extents.y, -extents.z}),
                point({ extents.x,  extents.y, -extents.z}),
                point({-extents.x, -extents.y,  extents.z}),
                point({ extents.x, -extents.y,  extents.z}),
                point({-extents.x,  extents.y,  extents.z}),
                point({ extents.x,  extents.y,  extents.z})};
            constexpr int edges[12][2] = {
                {0,1},{2,3},{4,5},{6,7},{0,2},{1,3},
                {4,6},{5,7},{0,4},{1,5},{2,6},{3,7}};
            for (const auto& edge : edges)
                segment(corners[edge[0]], corners[edge[1]], color);
        } else {
            for (int ring = 0; ring < 3; ++ring) {
                for (int index = 0; index < kSphereSegments; ++index) {
                    const auto ring_point = [&](int step) {
                        const float angle = static_cast<float>(step) *
                            (2.0f * 3.14159265359f / kSphereSegments);
                        const float a = std::cos(angle) * radius;
                        const float b = std::sin(angle) * radius;
                        const glm::vec3 local = ring == 0 ? glm::vec3(a, b, 0.0f) :
                            ring == 1 ? glm::vec3(a, 0.0f, b) :
                                        glm::vec3(0.0f, a, b);
                        return point(local);
                    };
                    segment(ring_point(index), ring_point((index + 1) % kSphereSegments),
                        color);
                }
            }
        }
        ImVec2 center_screen;
        if (project(center, center_screen)) {
            draw->AddLine(center_screen + ImVec2(-4, 0),
                center_screen + ImVec2(4, 0), color, 1.5f);
            draw->AddLine(center_screen + ImVec2(0, -4),
                center_screen + ImVec2(0, 4), color, 1.5f);
        }
    };

    const bool runtime_world = physics_runtime_session_ &&
        physics_runtime_session_->world().status() ==
            nexus::physics::PhysicsWorldStatus::Ready &&
        physics_runtime_session_->scope().project_uuid == project_context_.project_uuid &&
        physics_runtime_session_->scope().scene_identity ==
            play_identities_.scene_identity() &&
        physics_runtime_session_->scope().play_session_generation ==
            play_identities_.play_session_generation() &&
        physics_runtime_session_->scope().runtime_epoch ==
            play_identities_.runtime_epoch();
    if (runtime_world) {
        const auto snapshot = physics_runtime_session_->world().debug_snapshot(
            kMaximumSnapshotBodies);
        for (const auto& body : snapshot.bodies) {
            if (drawn >= kMaximumDrawnBodies) break;
            const glm::quat rotation(body.pose.rotation[3], body.pose.rotation[0],
                body.pose.rotation[1], body.pose.rotation[2]);
            const glm::vec3 offset(body.descriptor.shape_offset[0],
                body.descriptor.shape_offset[1], body.descriptor.shape_offset[2]);
            const glm::vec3 center = glm::vec3(body.pose.position[0],
                body.pose.position[1], body.pose.position[2]) + rotation * offset;
            draw_body(body.descriptor, center, rotation, body.sleeping);
        }
        if (physics_debug_raycast_enabled_ && snapshot.last_raycast) {
            const auto& ray = *snapshot.last_raycast;
            segment({ray.origin[0], ray.origin[1], ray.origin[2]},
                {ray.end[0], ray.end[1], ray.end[2]},
                ray.hit.hit ? IM_COL32(255, 95, 75, 235) :
                    IM_COL32(255, 245, 100, 180), 2.0f);
        }
        if (physics_debug_contacts_enabled_) {
            for (const auto& event : physics_debug_contacts_) {
                if (event.scope != snapshot.scope ||
                    event.physics_generation != snapshot.generation) continue;
                const glm::vec3 point(event.contact_point[0],
                    event.contact_point[1], event.contact_point[2]);
                const glm::vec3 normal(event.normal[0],
                    event.normal[1], event.normal[2]);
                segment(point - glm::vec3(0.05f, 0, 0),
                    point + glm::vec3(0.05f, 0, 0), IM_COL32(255, 110, 75, 230), 2.0f);
                segment(point, point + normal * 0.3f,
                    IM_COL32(255, 110, 75, 230), 2.0f);
            }
        }
    } else if (play_mode_controller_.state() ==
        nexus::editor::EditorPlayState::Edit) {
        // Edit Mode has no PhysicsWorld: draw authoring Collider values only.
        for (const auto& holder : scene_->game_objects()) {
            if (drawn >= kMaximumDrawnBodies) break;
            const GameObject& object = *holder;
            if (!scene_->game_object_active_in_hierarchy(object.id())) continue;
            const auto* transform = object.component<TransformComponent>();
            const auto* box = object.component<BoxColliderComponent>();
            const auto* sphere = object.component<SphereColliderComponent>();
            const auto* collider = box ? static_cast<const ColliderComponent*>(box) :
                static_cast<const ColliderComponent*>(sphere);
            const auto* rigidbody = object.component<RigidbodyComponent>();
            if (!transform || !collider || !collider->enabled() ||
                (rigidbody && !rigidbody->enabled())) continue;
            const glm::mat4 world = transform->world_transform();
            const glm::vec3 scale(glm::length(glm::vec3(world[0])),
                glm::length(glm::vec3(world[1])), glm::length(glm::vec3(world[2])));
            nexus::physics::PhysicsBodyDescriptor descriptor;
            descriptor.motion = !rigidbody ? nexus::physics::PhysicsMotionType::Static :
                rigidbody->motion_type() == RigidbodyMotionType::Kinematic
                    ? nexus::physics::PhysicsMotionType::Kinematic :
                      nexus::physics::PhysicsMotionType::Dynamic;
            descriptor.is_trigger = collider->is_trigger();
            if (box) {
                const auto extents = box_world_half_extents(box->size(), scale);
                if (!extents) continue;
                descriptor.shape = nexus::physics::PhysicsShapeType::Box;
                for (int i = 0; i < 3; ++i) descriptor.box_half_extent[i] = (*extents)[i];
            } else {
                const auto radius = sphere_world_radius(sphere->radius(), scale);
                if (!radius) continue;
                descriptor.shape = nexus::physics::PhysicsShapeType::Sphere;
                descriptor.sphere_radius = *radius;
            }
            draw_body(descriptor, glm::vec3(world * glm::vec4(collider->center(), 1.0f)),
                rotation_quat_from_matrix(world), false);
        }
    }
    draw->PopClipRect();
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
    if (const auto request = project_panel_.take_input_actions_open_request()) {
        if (input_actions_editor_.dirty()) {
            pending_input_actions_asset_open_ = *request;
            input_actions_close_requested_ = true;
            input_actions_editor_error_ =
                "Save or discard the current Input Action Asset before opening another.";
        } else {
            std::string error;
            if (input_actions_editor_.open(project_context_, *request, &error)) {
                input_actions_editor_open_ = true;
                input_actions_selected_map_ = input_actions_selected_action_ =
                    input_actions_selected_binding_ = 0;
                input_actions_editor_error_.clear();
            } else {
                input_actions_editor_error_ = error;
                NEXUS_ERROR("Cannot open Input Action Asset '{}': {}",
                    request->string(), error);
            }
        }
    }
    for (auto& creation : project_panel_.take_prefab_creation_results()) {
        const auto key = creation.final_path.lexically_normal().generic_string();
        const auto pending = pending_prefab_source_links_.find(key);
        if (pending == pending_prefab_source_links_.end()) continue;
        const auto request = pending->second;
        pending_prefab_source_links_.erase(pending);
        if (!creation.success()) {
            NEXUS_ERROR(
                "Prefab 已保存，但源对象关联失败：资产注册未成功。{}",
                creation.user_error);
            continue;
        }
        const auto valid = nexus::editor::validate_hierarchy_prefab_save_request(
            request, current_command_scope(), authoring_edits_allowed(),
            [this](const GameObjectId& id) {
                return scene_ && scene_->game_object(id) != nullptr;
            });
        if (!valid.success ||
            valid.category == nexus::editor::EditorCommandStatus::Cancelled) {
            NEXUS_ERROR("Prefab 已保存，但源对象关联失败：{}", valid.error);
            continue;
        }
        const auto linked = nexus::editor::PrefabSourceLinkService::link_existing_subtree(
            *scene_, creation, 1);
        if (!linked.success()) {
            NEXUS_ERROR("Prefab 已保存，但源对象关联失败：{}", linked.diagnostic);
            continue;
        }
        record_external_scene_mutation("Link source GameObject to Prefab");
        NEXUS_INFO("源对象已关联为 Prefab 实例：'{}'", creation.final_path.string());
        NEXUS_TRACE(
            "PrefabSourceLinked AssetUuid={} Root={} Nodes={} Path='{}'",
            linked.identity.prefab_asset_uuid.uuid,
            linked.identity.instance_root_id.value(), linked.identity.nodes.size(),
            creation.final_path.string());
    }
    if (refreshed) build_settings_model_.invalidate_assets();
    if(refreshed && scene_ && asset_preview_session_.service())
        asset_preview_session_.replace_registry(nexus::editor::preview::create_project_preview_registry(scene_->asset_manager()));
    for (const ProjectAssetEvent& event :
         project_panel_.take_processed_asset_events()) {
        const auto input_event_path = event.type == ProjectAssetEventType::Moved
            ? event.destination : event.path;
        const bool input_action_event =
            input_event_path.extension() == ".input" || input_event_path.extension() == ".ninput" ||
            (!event.guid_hint.empty() &&
             event.guid_hint == runtime_input_asset_uuid_);
        if (input_action_event && runtime_input_asset_loader_) {
            const std::string affected_uuid = !event.guid_hint.empty()
                ? event.guid_hint : runtime_input_asset_uuid_;
            if (!affected_uuid.empty())
                runtime_input_asset_loader_->invalidate_asset(affected_uuid);
            if ((event.type == ProjectAssetEventType::Deleted ||
                 event.type == ProjectAssetEventType::DeleteCompleted ||
                 event.type == ProjectAssetEventType::MetaDeleted) &&
                affected_uuid == runtime_input_asset_uuid_) {
                use_empty_runtime_input_asset("The active Input Action asset was deleted.");
            } else if (affected_uuid.empty() && runtime_input_asset_uuid_.empty()) {
                select_project_runtime_input_asset();
            } else if (!affected_uuid.empty() &&
                (runtime_input_asset_uuid_.empty() ||
                 affected_uuid == runtime_input_asset_uuid_)) {
                request_runtime_input_asset_load(affected_uuid);
            }
        }
        if (event.type == ProjectAssetEventType::Moved)
            input_actions_editor_.asset_moved(event.path, event.destination);
        if (event.type == ProjectAssetEventType::Deleted ||
            event.type == ProjectAssetEventType::DeleteCompleted)
            input_actions_editor_.asset_deleted(event.path);
        if (scene_ && !event.guid_hint.empty() &&
            (event.type == ProjectAssetEventType::Deleted ||
             event.type == ProjectAssetEventType::MetaDeleted)) {
            const std::size_t affected = scene_->mark_script_asset_missing(
                event.guid_hint,
                event.type == ProjectAssetEventType::MetaDeleted
                    ? "C# Script metadata was deleted"
                    : "C# Script source was deleted");
            if (affected > 0) {
                NEXUS_WARN("Marked {} ScriptComponent(s) Missing Script for Asset uuid='{}'",
                    affected, event.guid_hint);
            }
        }
        const auto prefab_path = event.type == ProjectAssetEventType::Moved
            ? event.destination : event.path;
        if (scene_ && authoring_edits_allowed() &&
            (prefab_path.extension() == ".prefab" || prefab_path.extension() == ".nprefab") &&
            event.type != ProjectAssetEventType::Deleted &&
            event.type != ProjectAssetEventType::DeleteCompleted) {
            nexus::scene::PrefabData updated;
            std::string error;
            if (nexus::assets::PrefabAssetSerializer::load(prefab_path, updated, &error)) {
                const auto synced = nexus::scene::PrefabInstanceSyncService::synchronize(
                    *scene_, updated, event.sequence + 1);
                if (synced.status == nexus::scene::PrefabSyncStatus::StructuralConflict)
                    NEXUS_WARN("Prefab update kept instance data: {} conflict(s)", synced.conflicts.size());
            }
        }
        if (scene_ && asset_preview_session_.service()) {
            // Refresh UUID->path value snapshots, never worker-held Registry
            // pointers. Move/rename preserves cache identity and Ready handles.
            asset_preview_session_.replace_registry(
                nexus::editor::preview::create_project_preview_registry(
                    scene_->asset_manager()));
            // Model file events carry Source UUIDs, not the Model Artifact UUID
            // used by preview cache keys. Resolve ownership from value records,
            // including tombstones, so deletion also expires pending GPU work.
            using PreviewReason=nexus::editor::preview::AssetPreviewInvalidationReason;
            const auto path_reason=event.type==ProjectAssetEventType::Moved ? PreviewReason::Moved :
                (event.type==ProjectAssetEventType::Deleted || event.type==ProjectAssetEventType::DeleteCompleted) ? PreviewReason::Deleted : PreviewReason::Modified;
            asset_preview_session_.service()->invalidate_resolved_path(project_context_.project_uuid,event.path,path_reason);
            const auto model_reason=event.type==ProjectAssetEventType::Moved?PreviewReason::Moved:
                event.type==ProjectAssetEventType::Deleted || event.type==ProjectAssetEventType::DeleteCompleted?
                PreviewReason::Deleted:PreviewReason::Modified;
            for(const auto& [uuid,artifact]:scene_->asset_manager().persistent_artifact_registry().entries()) {
                const auto source=artifact.source_path.is_absolute()?artifact.source_path:
                    project_context_.assets_root/artifact.source_path;
                if(artifact.type==nexus::assets::AssetType::Model &&
                    ((!event.guid_hint.empty() && artifact.source_uuid==event.guid_hint) ||
                     source.lexically_normal()==event.path.lexically_normal() ||
                     (!event.destination.empty() && source.lexically_normal()==event.destination.lexically_normal())))
                    asset_preview_session_.service()->invalidate_asset(project_context_.project_uuid,uuid,model_reason);
            }
            if (!event.guid_hint.empty()) {
                using Reason = nexus::editor::preview::AssetPreviewInvalidationReason;
                const auto reason = event.type == ProjectAssetEventType::Moved
                    ? Reason::Moved
                    : event.type == ProjectAssetEventType::Deleted ||
                      event.type == ProjectAssetEventType::DeleteCompleted
                        ? Reason::Deleted : Reason::Modified;
                asset_preview_session_.service()->invalidate_asset(
                    project_context_.project_uuid, event.guid_hint, reason);
            }
        }
        build_settings_model_.invalidate_assets();
        handle_project_scene_event(event);
    }
    if (project_panel_.take_scene_create_request()) {
        request_new_scene();
    }
    if (const auto scene_path =
            project_panel_.take_scene_open_request()) {
        request_scene_action_open(*scene_path);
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
                scene_->remove_model_instances(model_uuid, true);
            validate_selection();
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
        if (!scene_document_.path().empty()) {
            std::error_code scene_error;
            if (!std::filesystem::is_regular_file(
                    scene_document_.path(), scene_error)) {
                detach_missing_current_scene_file();
            }
        }
        scene_->refresh_material_references();
        scene_->retry_missing_models();
    }
}

void EditorLayer::draw_project_diagnostics() {
    if (!project_diagnostics_open_) return;
    if (!ImGui::Begin(nexus::editor::i18n::window("Project Diagnostics"), &project_diagnostics_open_)) {
        ImGui::End();
        return;
    }

    const auto field = [](const char* label, const std::string& value) {
        ImGui::TextDisabled("%s", label);
        ImGui::SameLine(EditorTheme::px(128.0f));
        ImGui::TextWrapped("%s", value.empty() ? "-" : value.c_str());
    };
    const auto path_field = [&field](
        const char* label, const std::filesystem::path& value) {
        field(label, value.empty() ? std::string{} : value.string());
    };

    ImGui::SeparatorText("Project");
    field("Name", project_context_.project_name);
    field("UUID", project_context_.project_uuid);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Project UUID is read-only and cannot be changed here.");
    path_field("Project File", project_context_.project_file);
    path_field("Assets", project_context_.assets_root);
    path_field("Library", project_context_.library_root);
    path_field("Logs", project_context_.logs_root);
    path_field("Temp", project_context_.temp_root);
    path_field("Project Settings", project_context_.project_settings_root);
    path_field("Current Scene", scene_document_.path());

    ImGui::SeparatorText("Physics");
    ImGui::Checkbox("Scene View Physics Debug Draw", &physics_debug_draw_enabled_);
    if (physics_debug_draw_enabled_) {
        ImGui::Checkbox("Contact Points and Normals", &physics_debug_contacts_enabled_);
        ImGui::Checkbox("Last Raycast", &physics_debug_raycast_enabled_);
        ImGui::TextDisabled("Static: yellow  Dynamic: green  Kinematic: blue");
        ImGui::TextDisabled("Trigger: magenta  Sleeping: dimmed");
    }
    const auto* physics_world = physics_runtime_session_ ?
        &physics_runtime_session_->world() : nullptr;
    if (!physics_world || physics_world->status() !=
            nexus::physics::PhysicsWorldStatus::Ready) {
        ImGui::TextDisabled("PhysicsWorld: not running (Edit Mode shows authoring Colliders)");
    } else {
        const auto counts = physics_world->debug_counters();
        ImGui::Text("PhysicsWorld: Ready");
        ImGui::Text("Bodies: %zu  Static: %zu  Dynamic: %zu  Kinematic: %zu",
            counts.total, counts.static_count, counts.dynamic_count,
            counts.kinematic_count);
        ImGui::Text("Sleeping: %zu  Contact Pairs: %zu",
            counts.sleeping_count, counts.contact_pair_count);
        ImGui::Text("Fixed Steps: %llu  PhysicsStepMs: %.3f  Dropped Substeps: %llu",
            static_cast<unsigned long long>(physics_runtime_session_->completed_steps()),
            physics_step_milliseconds_,
            static_cast<unsigned long long>(physics_dropped_substeps_));
    }

    ImGui::SeparatorText("Registry");
    if (scene_ == nullptr) {
        ImGui::TextDisabled("Registry unavailable: no active Scene");
    } else {
        const AssetManager& assets = scene_->asset_manager();
        std::string asset_index_error;
        std::string artifact_index_error;
        const bool asset_valid =
            assets.asset_registry().validate_indices(&asset_index_error);
        const bool artifact_valid =
            assets.artifact_registry().validate_indices(&artifact_index_error);
        size_t lifecycle_issues = 0;
        for (const auto& [uuid, entry] :
             assets.persistent_artifact_registry().entries()) {
            (void)uuid;
            if (entry.state != nexus::assets::ArtifactLifecycleState::Valid)
                ++lifecycle_issues;
        }
        const bool healthy = asset_valid && artifact_valid &&
            lifecycle_issues == 0;
        ImGui::TextColored(
            healthy ? ImVec4(0.45f, 0.85f, 0.50f, 1.0f)
                    : ImVec4(1.0f, 0.70f, 0.25f, 1.0f),
            "%s", healthy ? "Healthy" : "Needs Attention");
        ImGui::Text("Asset entries: %zu", assets.asset_registry().size());
        ImGui::Text("Artifact entries: %zu", assets.artifact_registry().size());
        ImGui::Text("Persistent entries: %zu",
            assets.persistent_artifact_registry().entries().size());
        ImGui::Text("Lifecycle issues: %zu", lifecycle_issues);
        if (!asset_valid)
            ImGui::TextWrapped("Asset Registry: %s", asset_index_error.c_str());
        if (!artifact_valid)
            ImGui::TextWrapped("Artifact Registry: %s",
                artifact_index_error.c_str());
    }

    ImGui::SeparatorText("Actions");
    if (ImGui::Button("Open Project Folder"))
        open_project_directory(project_context_.project_root);
    ImGui::SameLine();
    if (ImGui::Button("Open Logs"))
        open_project_directory(project_context_.logs_root);
    if (ImGui::Button("Rebuild Registry")) {
        project_panel_.request_registry_rebuild();
        project_diagnostics_status_ = "Registry rebuild requested.";
    }
    ImGui::SameLine();
    if (ImGui::Button("Clean Cache"))
        ImGui::OpenPopup("Clean Project Cache?");

    if (ImGui::BeginPopupModal(
            "Clean Project Cache?", nullptr,
            ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextWrapped(
            "This removes project Temp contents and unused Artifacts.\n"
            "Assets and referenced Artifacts are preserved.");
        if (ImGui::Button("Clean")) {
            uint64_t bytes = 0;
            size_t entries = 0;
            std::string error;
            if (project_panel_.clean_project_cache(
                    &bytes, &entries, &error)) {
                project_diagnostics_status_ =
                    "Cache cleaned: " + std::to_string(entries) +
                    " entries removed.";
            } else {
                project_diagnostics_status_ =
                    "Cache cleanup failed: " + error;
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    if (!project_diagnostics_status_.empty())
        ImGui::TextWrapped("%s", project_diagnostics_status_.c_str());
    ImGui::End();
}

void EditorLayer::request_close_input_actions_editor() {
    if (!input_actions_editor_.open()) return;
    if (input_actions_editor_.dirty()) {
        input_actions_close_requested_ = true;
        ImGui::OpenPopup("Unsaved Input Actions");
    } else {
        input_actions_editor_.close(
            nexus::editor::InputActionsCloseDecision::Discard);
        input_actions_editor_open_ = false;
    }
}

void EditorLayer::draw_input_actions_editor() {
    using namespace nexus::input;
    using nexus::editor::InputActionsCloseDecision;
    if (!input_actions_editor_.open()) return;

    bool window_open = input_actions_editor_open_;
    std::string title = "Input Actions - " +
        nexus::core::path_to_utf8(input_actions_editor_.path().filename());
    if (input_actions_editor_.dirty()) title += " *";
    title += "###NexusInputActionsEditor";
    const bool began_window = window_open;
    const bool show_contents = began_window
        ? ImGui::Begin(title.c_str(), &window_open) : false;
    input_actions_editor_focused_ = began_window &&
        ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    if (show_contents) {
        if (ImGui::Button("Save")) {
            std::string error;
            if (!input_actions_editor_.save(&error)) input_actions_editor_error_ = error;
            else input_actions_editor_error_.clear();
        }
        ImGui::SameLine();
        if (ImGui::Button("Discard")) input_actions_editor_.discard();
        ImGui::SameLine();
        ImGui::SetNextItemWidth(EditorTheme::px(220.0f));
        ImGui::InputTextWithHint("##InputActionSearch", "Search Actions",
            input_actions_search_.data(), input_actions_search_.size());
        if (input_actions_editor_.missing())
            ImGui::TextColored(ImVec4(1.f,.55f,.2f,1.f),
                "Asset was deleted. Save is disabled; use Discard/Close.");
        if (!input_actions_editor_error_.empty())
            ImGui::TextColored(ImVec4(1.f,.35f,.35f,1.f), "%s",
                input_actions_editor_error_.c_str());

        auto& asset = input_actions_editor_.asset();
        if (input_actions_selected_map_ >= asset.maps.size())
            input_actions_selected_map_ = asset.maps.empty() ? 0 : asset.maps.size()-1;
        if (ImGui::BeginTable("InputActionsColumns", 3,
                ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV |
                ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("Action Maps", ImGuiTableColumnFlags_WidthStretch, .8f);
            ImGui::TableSetupColumn("Actions", ImGuiTableColumnFlags_WidthStretch, 1.f);
            ImGui::TableSetupColumn("Bindings & Properties", ImGuiTableColumnFlags_WidthStretch, 1.7f);
            ImGui::TableHeadersRow();
            ImGui::TableNextRow();

            ImGui::TableSetColumnIndex(0);
            if (ImGui::Button("+ Map"))
                input_actions_selected_map_ = input_actions_editor_.add_map();
            ImGui::SameLine();
            if (ImGui::Button("- Map") && !asset.maps.empty())
                input_actions_editor_.remove_map(input_actions_selected_map_);
            for (std::size_t i=0;i<asset.maps.size();++i) {
                ImGui::PushID(static_cast<int>(i));
                if (ImGui::Selectable(asset.maps[i].name.c_str(), i==input_actions_selected_map_)) {
                    input_actions_selected_map_=i; input_actions_selected_action_=0;
                    input_actions_selected_binding_=0;
                }
                if (i==input_actions_selected_map_) {
                    char name[128]{}; std::snprintf(name,sizeof(name),"%s",asset.maps[i].name.c_str());
                    if (ImGui::InputText("Name",name,sizeof(name)))
                        input_actions_editor_.rename_map(i,name);
                    if (ImGui::SmallButton("Up") && i>0) {
                        input_actions_editor_.move_map(i,i-1); --input_actions_selected_map_;
                    } ImGui::SameLine();
                    if (ImGui::SmallButton("Down") && i+1<asset.maps.size()) {
                        input_actions_editor_.move_map(i,i+1); ++input_actions_selected_map_;
                    }
                }
                ImGui::PopID();
            }

            ImGui::TableSetColumnIndex(1);
            if(input_actions_selected_map_>=asset.maps.size())
                input_actions_selected_map_=asset.maps.empty()?0:asset.maps.size()-1;
            InputActionMapDefinition* map = asset.maps.empty()?nullptr:&asset.maps[input_actions_selected_map_];
            if (ImGui::Button("+ Action") && map)
                input_actions_selected_action_=input_actions_editor_.add_action(input_actions_selected_map_);
            ImGui::SameLine();
            if (ImGui::Button("- Action") && map && !map->actions.empty())
                input_actions_editor_.remove_action(input_actions_selected_map_,input_actions_selected_action_);
            if (map) {
                if(input_actions_selected_action_>=map->actions.size()) input_actions_selected_action_=map->actions.empty()?0:map->actions.size()-1;
                std::string filter=input_actions_search_.data();
                std::transform(filter.begin(),filter.end(),filter.begin(),[](unsigned char c){return char(std::tolower(c));});
                for(std::size_t i=0;i<map->actions.size();++i){
                    std::string searchable=map->actions[i].name;
                    std::transform(searchable.begin(),searchable.end(),searchable.begin(),[](unsigned char c){return char(std::tolower(c));});
                    if(!filter.empty() && searchable.find(filter)==std::string::npos)continue;
                    ImGui::PushID(static_cast<int>(i));
                    if(ImGui::Selectable(map->actions[i].name.c_str(),i==input_actions_selected_action_)){input_actions_selected_action_=i;input_actions_selected_binding_=0;}
                    if(i==input_actions_selected_action_){
                        char name[128]{};std::snprintf(name,sizeof(name),"%s",map->actions[i].name.c_str());
                        if(ImGui::InputText("Name",name,sizeof(name)))input_actions_editor_.rename_action(input_actions_selected_map_,i,name);
                        if(ImGui::SmallButton("Up")&&i>0){input_actions_editor_.move_action(input_actions_selected_map_,i,i-1);--input_actions_selected_action_;}ImGui::SameLine();
                        if(ImGui::SmallButton("Down")&&i+1<map->actions.size()){input_actions_editor_.move_action(input_actions_selected_map_,i,i+1);++input_actions_selected_action_;}
                    }
                    ImGui::PopID();
                }
            }

            ImGui::TableSetColumnIndex(2);
            InputActionDefinition* action=map&& !map->actions.empty()?&map->actions[input_actions_selected_action_]:nullptr;
            if(action){
                const char* types[]={"Button","Axis1D","Axis2D"}; int type=int(action->value_type);
                if(ImGui::Combo("Action Type",&type,types,3))input_actions_editor_.set_action_type(input_actions_selected_map_,input_actions_selected_action_,InputValueType(type));
                if(ImGui::Button("+ Binding"))ImGui::OpenPopup("Control Picker");ImGui::SameLine();
                if(ImGui::Button("+ 1D Composite"))input_actions_editor_.add_composite(input_actions_selected_map_,input_actions_selected_action_,InputCompositeType::Axis1D);ImGui::SameLine();
                if(ImGui::Button("+ 2D Composite"))input_actions_editor_.add_composite(input_actions_selected_map_,input_actions_selected_action_,InputCompositeType::Vector2D);
                if(ImGui::BeginPopup("Control Picker")){
                    constexpr const char* paths[]={"<Keyboard>/w","<Keyboard>/a","<Keyboard>/s","<Keyboard>/d","<Keyboard>/upArrow","<Keyboard>/downArrow","<Keyboard>/leftArrow","<Keyboard>/rightArrow","<Keyboard>/space","<Keyboard>/enter","<Keyboard>/escape","<Keyboard>/leftShift","<Mouse>/leftButton","<Mouse>/rightButton","<Mouse>/position","<Mouse>/delta","<Mouse>/scroll"};
                    for(const char* path:paths)if(ImGui::MenuItem(path)){input_actions_selected_binding_=input_actions_editor_.add_binding(input_actions_selected_map_,input_actions_selected_action_,path);}
                    ImGui::EndPopup();
                }
                if(input_actions_selected_binding_>=action->bindings.size())input_actions_selected_binding_=action->bindings.empty()?0:action->bindings.size()-1;
                for(std::size_t i=0;i<action->bindings.size();++i){
                    auto& binding=action->bindings[i];ImGui::PushID(static_cast<int>(i));
                    std::string label=binding.control_path;
                    if(binding.composite_part!=InputCompositePart::None)label="  "+label;
                    if(ImGui::Selectable(label.c_str(),i==input_actions_selected_binding_))input_actions_selected_binding_=i;
                    ImGui::PopID();
                }
                if(!action->bindings.empty()){
                    const auto binding=action->bindings[input_actions_selected_binding_];
                    char path[160]{};std::snprintf(path,sizeof(path),"%s",binding.control_path.c_str());float scale=binding.scale;bool invert=binding.invert;
                    bool changed=ImGui::InputText("Control Path",path,sizeof(path));
                    changed=ImGui::DragFloat("Scale",&scale,.05f,-10.f,10.f)||changed;
                    changed=ImGui::Checkbox("Invert",&invert)||changed;
                    if(changed)input_actions_editor_.set_binding(input_actions_selected_map_,input_actions_selected_action_,input_actions_selected_binding_,path,scale,invert);
                    if(ImGui::Button("Remove Binding"))input_actions_editor_.remove_binding(input_actions_selected_map_,input_actions_selected_action_,input_actions_selected_binding_);
                    ImGui::SameLine();if(ImGui::Button("Up##Binding")&&input_actions_selected_binding_>0){input_actions_editor_.move_binding(input_actions_selected_map_,input_actions_selected_action_,input_actions_selected_binding_,input_actions_selected_binding_-1);--input_actions_selected_binding_;}
                    ImGui::SameLine();if(ImGui::Button("Down##Binding")&&input_actions_selected_binding_+1<action->bindings.size()){input_actions_editor_.move_binding(input_actions_selected_map_,input_actions_selected_action_,input_actions_selected_binding_,input_actions_selected_binding_+1);++input_actions_selected_binding_;}
                }
                if(EditorTheme::section_header("Advanced")){
                    ImGui::TextWrapped("Action UUID: %s",action->uuid.c_str());
                    ImGui::TextWrapped("Map UUID: %s",map->uuid.c_str());
                    ImGui::TextWrapped("Asset UUID: %s",asset.uuid.c_str());
                }
            }
            ImGui::EndTable();
        }
        for(const auto& warning:input_actions_editor_.validate())
            ImGui::TextColored(ImVec4(1.f,.7f,.2f,1.f),"Warning: %s",warning.message.c_str());
    }
    if (began_window) ImGui::End();
    if (!window_open && input_actions_editor_open_) request_close_input_actions_editor();
    input_actions_editor_open_ = window_open || input_actions_close_requested_;

    if (input_actions_close_requested_) ImGui::OpenPopup("Unsaved Input Actions");
    if (ImGui::BeginPopupModal("Unsaved Input Actions",nullptr,ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted("This Input Action Asset has unsaved changes.");
        const auto continue_after_close = [this] {
            if (pending_input_actions_asset_open_) {
                const auto path = std::exchange(
                    pending_input_actions_asset_open_, std::nullopt);
                std::string error;
                if (input_actions_editor_.open(project_context_, *path, &error)) {
                    input_actions_editor_open_ = true;
                    input_actions_selected_map_ = input_actions_selected_action_ =
                        input_actions_selected_binding_ = 0;
                } else input_actions_editor_error_ = std::move(error);
            } else if (input_actions_close_for_editor_) {
                input_actions_close_for_editor_ = false;
                if (request_close()) close_confirmed_ = true;
            }
        };
        if(ImGui::Button("Save")){
            std::string error;if(input_actions_editor_.close(InputActionsCloseDecision::Save,&error)){input_actions_close_requested_=false;input_actions_editor_open_=false;ImGui::CloseCurrentPopup();continue_after_close();}else input_actions_editor_error_=error;
        }ImGui::SameLine();
        if(ImGui::Button("Discard")){input_actions_editor_.close(InputActionsCloseDecision::Discard);input_actions_close_requested_=false;input_actions_editor_open_=false;ImGui::CloseCurrentPopup();continue_after_close();}ImGui::SameLine();
        if(ImGui::Button("Cancel")){input_actions_close_requested_=false;input_actions_close_for_editor_=false;pending_input_actions_asset_open_.reset();input_actions_editor_open_=true;ImGui::CloseCurrentPopup();}
        ImGui::EndPopup();
    }
}

void EditorLayer::draw_console() {
    console_.draw(
        [this](const std::string& uuid) { project_panel_.locate_asset(uuid); },
        [this](const std::string& id) {
            const GameObjectId object_id = GameObjectId::from_string(id);
            if (scene_ && scene_->game_object(object_id)) select_game_object(object_id);
        }, project_panel_.script_compile_diagnostics(),
        [this](const nexus::editor::ScriptCompileDiagnostic& diagnostic) {
            const auto result = project_panel_.open_script_source(diagnostic.asset_uuid, diagnostic.path);
            if (!result.success) NEXUS_WARN("Cannot open script source: {}", result.message);
        });
}

bool EditorLayer::assign_material_to_object(
    const GameObjectId& object_id,
    const std::filesystem::path& path) {
    if (!authoring_edits_allowed()) return false;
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

    if (!scene_->asset_manager().register_material_asset(material_asset)) {
        NEXUS_ERROR("AssetManager failed to register Material '{}' ({})",
            material_asset.name, material_asset.handle.uuid);
        return false;
    }

    const auto* slot = nexus::scene::find_asset_reference_slot(
        ComponentType::MeshRenderer,
        nexus::scene::ComponentPropertyId::MeshRendererMaterialReference, 0);
    if (slot == nullptr) return false;
    auto context = command_context();
    const nexus::scene::AssetReferenceValue before{
        object->component<MeshRendererComponent>()->material_ref().handle.uuid};
    const auto result = command_stack_.execute(
        std::make_unique<nexus::editor::SetMaterialReferenceCommand>(
            context.project_id, context.scene_id, context.scene_generation,
            object_id, *slot, before,
            nexus::scene::AssetReferenceValue{material_asset.handle.uuid}),
        context);
    if (!result.success && !result.reported) {
        NEXUS_ERROR("Failed to assign Material '{}': {}",
            material_asset.name, result.error);
        return false;
    }

    NEXUS_INFO("Material '{}' assigned to scene object '{}'",
        material_asset.name,
        object->name());
    return true;
}

bool EditorLayer::assign_model_to_object(
    const GameObjectId& object_id,
    const std::filesystem::path& path) {
    if (!authoring_edits_allowed()) return false;
    if (!scene_) return false;
    GameObject* object = scene_->game_object(object_id);
    ModelComponent* component = object
        ? object->component<ModelComponent>() : nullptr;
    if (!component) return false;
    nexus::assets::ModelSourceMeta meta;
    std::string error;
    if (!nexus::assets::load_model_source_meta(
            nexus::assets::model_meta_path(path), meta, &error) ||
        meta.model_artifact_uuid.empty()) {
        NEXUS_ERROR("Cannot bind Model '{}': {}", path.string(), error);
        return false;
    }
    const auto* slot = nexus::scene::find_asset_reference_slot(
        ComponentType::Model,
        nexus::scene::ComponentPropertyId::ModelReference, 0);
    if (!slot) return false;
    auto context = command_context();
    const auto result = command_stack_.execute(
        std::make_unique<nexus::editor::SetModelReferenceCommand>(
            context.project_id, context.scene_id, context.scene_generation,
            object_id, *slot,
            nexus::scene::AssetReferenceValue{component->model_ref().uuid},
            nexus::scene::AssetReferenceValue{meta.model_artifact_uuid}),
        context);
    if (!result.success && !result.reported)
        NEXUS_ERROR("Cannot bind Model '{}': {}", path.string(), result.error);
    return result.success;
}

void EditorLayer::accept_model_instance_drop(const ImGuiPayload& payload,
    const nexus::editor::ModelDropLocation& location,std::optional<glm::vec3> world_position) {
    project_panel_.set_model_drag_scene_generation(command_scene_generation_);
    bool valid=authoring_edits_allowed() && scene_ && !ImGui::GetIO().AppFocusLost &&
        !ImGui::IsKeyDown(ImGuiKey_Escape) &&
        project_panel_.resolve_model_drag(payload.Data,payload.DataSize).has_value();
    const GameObject* parent=valid && location.parent.valid()?scene_->game_object(location.parent):nullptr;
    if(location.parent.valid()) {
        const auto* transform=parent?parent->component<TransformComponent>():nullptr;
        valid=valid && transform && std::isfinite(glm::determinant(transform->world_transform())) &&
            std::abs(glm::determinant(transform->world_transform()))>1e-7f;
    }
    if(world_position && !nexus::editor::finite_position(*world_position)) valid=false;
    if(!valid) { ImGui::SetMouseCursor(ImGuiMouseCursor_NotAllowed); ImGui::SetTooltip("Model cannot be placed here"); return; }
    ImGui::SetTooltip("Create Model Instance\nParent: %s\nSibling Index: %zu%s",
        parent?parent->name().c_str():"Scene Root",location.index,
        world_position?"\nPosition: existing bounds / ground / camera fallback":"\nLocal position: (0, 0, 0)");
    if(!payload.IsDelivery()) return;
    PendingModelAssetDrop request;
    std::memcpy(&request.asset,payload.Data,sizeof(request.asset));
    request.scope=current_command_scope(); request.location=location; request.world_position=world_position;
    pending_model_asset_drop_=std::move(request);
}

std::optional<glm::vec3> EditorLayer::model_drop_scene_position(const ImVec2& mouse) const {
    if(!scene_ || scene_viewport_size_.x<=1 || scene_viewport_size_.y<=1) return {};
    const auto ray=nexus::editor::model_drop_ray(scene_projection_matrix_*scene_view_matrix_,
        {(mouse.x-scene_viewport_min_.x)/scene_viewport_size_.x,(mouse.y-scene_viewport_min_.y)/scene_viewport_size_.y});
    if(!ray) return {};
    float closest=std::numeric_limits<float>::max();
    const auto test=[&](const Aabb& bounds) {
        float distance=0;
        if(intersect_ray_aabb(ray->origin,ray->direction,bounds,distance) && distance<closest) closest=distance;
    };
    const auto& data=scene_->extract_render_data();
    for(const auto& mesh:data.mesh_renderers) {
        const auto* object=scene_->game_object(mesh.game_object_id);
        if(mesh.active && mesh.mesh_ready && object && !object->editor_hidden()) test(mesh.world_bounds);
    }
    for(const auto& model:data.models) {
        const auto* object=scene_->game_object(model.game_object_id);
        if(!model.active || !model.runtime_ready() || !object || object->editor_hidden()) continue;
        for(const auto& node:model.nodes) if(node.mesh_range_count) test(node.world_bounds);
    }
    return closest<std::numeric_limits<float>::max()
        ?ray->origin+ray->direction*closest:nexus::editor::model_drop_fallback(*ray);
}

void EditorLayer::commit_model_instance_drop() {
    if(!pending_model_asset_drop_) return;
    auto request=std::exchange(pending_model_asset_drop_,std::nullopt);
    project_panel_.set_model_drag_scene_generation(command_scene_generation_);
    if(!scene_ || !authoring_edits_allowed() || request->scope!=current_command_scope() ||
        ImGui::GetIO().AppFocusLost || ImGui::IsKeyDown(ImGuiKey_Escape)) return;
    const auto path=project_panel_.resolve_model_drag(&request->asset,sizeof(request->asset));
    if(!path) return;
    const auto model_uuid=scene_->asset_manager().model_artifact_uuid_for_source(*path);
    if(!model_uuid) { NEXUS_WARN("Cannot place Model '{}': no usable imported Artifact; finish import first",nexus::core::path_to_utf8(*path)); return; }
    const auto parent_id=request->location.parent;
    const auto* parent=parent_id.valid()?scene_->game_object(parent_id):nullptr;
    if(parent_id.valid() && !parent) return;
    if(parent) {
        const auto* transform=parent->component<TransformComponent>();
        if(!transform || !std::isfinite(glm::determinant(transform->world_transform())) ||
            std::abs(glm::determinant(transform->world_transform()))<1e-7f) return;
    }
    auto snapshot=scene_->make_game_object_snapshot(GameObjectSnapshotKind::Model,parent_id);
    snapshot.sibling_index=request->location.index;
    snapshot.name=scene_->make_unique_game_object_name(nexus::core::path_to_utf8(path->stem()));
    snapshot.model=ModelComponentSnapshot{AssetHandle{*model_uuid}};
    if(request->world_position) {
        glm::mat4 world(1); world[3]=glm::vec4(*request->world_position,1);
        if(parent) {
            const auto* transform=parent->component<TransformComponent>();
            if(!transform || !std::isfinite(glm::determinant(transform->world_transform())) ||
                std::abs(glm::determinant(transform->world_transform()))<1e-7f) return;
            world=glm::inverse(transform->world_transform())*world;
        }
        if(!snapshot.transform.set_from_matrix(world) || !nexus::editor::finite_position(snapshot.transform.position)) return;
    }
    create_game_object_from_snapshot(std::move(snapshot));
    // Selection is performed by the same CreateGameObjectCommand used elsewhere.
    for(auto ancestor=parent_id;ancestor.valid();) {
        hierarchy_expanded_ids_.insert(ancestor);
        const auto* object=scene_->game_object(ancestor);
        if(!object) break;
        ancestor=object->parent_id();
    }
}

bool EditorLayer::instantiate_prefab_from_path(
    const std::filesystem::path& path, const GameObjectId& parent_id) {
    if (!authoring_edits_allowed() || !scene_ ||
        (path.extension() != ".prefab" && path.extension() != ".nprefab")) return false;
    if (parent_id.valid() && !scene_->game_object(parent_id)) return false;
    nexus::scene::PrefabData prefab;
    std::string error;
    if (!nexus::assets::PrefabAssetSerializer::load(path, prefab, &error)) {
        NEXUS_ERROR("Cannot load Prefab '{}': {}", path.string(), error); return false;
    }
    const std::size_t index = parent_id.valid()
        ? scene_->game_object(parent_id)->children().size() : scene_->game_objects().size();
    auto prepared = nexus::scene::PrefabInstantiationService::prepare(
        prefab, parent_id, index, std::nullopt, &error);
    if (!prepared) { NEXUS_ERROR("Cannot prepare Prefab '{}': {}", path.string(), error); return false; }
    auto context = command_context();
    const auto result = command_stack_.execute(
        std::make_unique<nexus::editor::InstantiatePrefabCommand>(
            context.command_scope(), std::move(*prepared)), context);
    if (!result.success && !result.reported)
        NEXUS_ERROR("Cannot instantiate Prefab '{}': {}", path.string(), result.error);
    return result.success;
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

void EditorLayer::save_hierarchy_object_as_prefab(
    const nexus::editor::HierarchyPrefabSaveRequest& request) {
    const auto validate = [this, &request]() {
        return nexus::editor::validate_hierarchy_prefab_save_request(
            request, current_command_scope(), authoring_edits_allowed(),
            [this](const GameObjectId& id) {
                return scene_ && scene_->game_object(id) != nullptr;
            });
    };
    auto validation = validate();
    if (!validation.success ||
        validation.category == nexus::editor::EditorCommandStatus::Cancelled) {
        if (validation.category != nexus::editor::EditorCommandStatus::Cancelled)
            NEXUS_WARN("Save as Prefab rejected: {}", validation.error);
        return;
    }

    const GameObject* object = scene_->game_object(request.object_id);
    if (!object) return;
    std::filesystem::path initial_directory = project_panel_.session_directory();
    std::error_code directory_error;
    if (initial_directory.empty() ||
        !std::filesystem::is_directory(initial_directory, directory_error) ||
        directory_error)
        initial_directory = project_context_.assets_root;
    const auto chosen = choose_prefab_file(initial_directory, object->name());
    if (!chosen) return; // Native dialog cancellation is intentionally silent.

    std::string error;
    if (!create_prefab_from_game_object(request, *chosen, &error))
        NEXUS_ERROR("Save as Prefab failed: {}", error);
}

bool EditorLayer::create_prefab_from_game_object(
    const nexus::editor::HierarchyPrefabSaveRequest& request,
    const std::filesystem::path& target,
    std::string* error) {
    const auto validation = nexus::editor::validate_hierarchy_prefab_save_request(
        request, current_command_scope(), authoring_edits_allowed(),
        [this](const GameObjectId& id) {
            return scene_ && scene_->game_object(id) != nullptr;
        });
    if (!validation.success ||
        validation.category == nexus::editor::EditorCommandStatus::Cancelled) {
        if (error) *error = validation.error.empty()
            ? "当前状态不允许创建 Prefab" : validation.error;
        return false;
    }
    auto result = project_panel_.create_prefab_asset(
        *scene_, request.object_id, target);
    if (!result.file_saved()) {
        if (error) *error = result.user_error +
            (result.diagnostic.empty() ? std::string{} : " (" + result.diagnostic + ")");
        return false;
    }
    pending_prefab_source_links_[
        result.final_path.lexically_normal().generic_string()] = request;
    NEXUS_TRACE(
        "PrefabCreationSavedPendingRegistry HierarchyTarget={} AssetUuid={} Path='{}' Nodes={} Status={}",
        request.object_id.value(), result.prefab_asset_uuid.uuid,
        result.final_path.string(),
        result.prefab_data ? result.prefab_data->nodes.size() : 0,
        static_cast<unsigned>(result.status));
    return true;
}

void EditorLayer::draw_hierarchy_create_menu(
    const nexus::editor::HierarchyCreateTarget& target,
    bool child_menu) {
    const char* label = child_menu
        ? nexus::editor::i18n::text("Create Child")
        : nexus::editor::i18n::text("Create");
    if (!ImGui::BeginMenu(label)) return;
    if (ImGui::MenuItem(nexus::editor::i18n::text("Empty GameObject")))
        create_hierarchy_game_object(GameObjectSnapshotKind::Empty, target);
    if (ImGui::BeginMenu(nexus::editor::i18n::text("3D Object"))) {
        for (const auto& [name, type] : {
                 std::pair{"Cube", PrimitiveMeshType::Cube},
                 std::pair{"Sphere", PrimitiveMeshType::Sphere},
                 std::pair{"Capsule", PrimitiveMeshType::Capsule},
                 std::pair{"Cylinder", PrimitiveMeshType::Cylinder},
                 std::pair{"Plane", PrimitiveMeshType::Plane},
                 std::pair{"Quad", PrimitiveMeshType::Quad}}) {
            if (ImGui::MenuItem(nexus::editor::i18n::text(name)))
                create_hierarchy_game_object(
                    GameObjectSnapshotKind::Primitive, target, type);
        }
        ImGui::EndMenu();
    }
    if (ImGui::MenuItem(nexus::editor::i18n::text("Camera")))
        create_hierarchy_game_object(GameObjectSnapshotKind::Camera, target);
    if (ImGui::MenuItem(nexus::editor::i18n::text("Directional Light")))
        create_hierarchy_game_object(
            GameObjectSnapshotKind::DirectionalLight, target);
    if (ImGui::BeginMenu("UI")) {
        if (ImGui::MenuItem("Canvas"))
            create_hierarchy_game_object(GameObjectSnapshotKind::UICanvas, target);
        bool under_canvas = false;
        if (scene_ != nullptr) {
            GameObjectId ancestor = target.parent_id;
            while (ancestor.valid()) {
                const GameObject* object = scene_->game_object(ancestor);
                if (object == nullptr) break;
                if (object->component<UICanvasComponent>() != nullptr) {
                    under_canvas = true;
                    break;
                }
                ancestor = object->parent_id();
            }
        }
        if (ImGui::MenuItem("Empty UI Object", nullptr, false, under_canvas))
            create_hierarchy_game_object(GameObjectSnapshotKind::UIEmpty, target);
        if (ImGui::MenuItem("Image", nullptr, false, under_canvas))
            create_hierarchy_game_object(GameObjectSnapshotKind::UIImage, target);
        if (ImGui::MenuItem("Text", nullptr, false, under_canvas))
            create_hierarchy_game_object(GameObjectSnapshotKind::UIText, target);
        if (ImGui::MenuItem("Button", nullptr, false, under_canvas))
            create_hierarchy_game_object(GameObjectSnapshotKind::UIButton, target);
        ImGui::EndMenu();
    }
    ImGui::EndMenu();
}

void EditorLayer::create_hierarchy_game_object(
    GameObjectSnapshotKind kind,
    const nexus::editor::HierarchyCreateTarget& target,
    std::optional<PrimitiveMeshType> primitive_type) {
    if (!authoring_edits_allowed() || scene_ == nullptr) return;
    const auto validation = nexus::editor::validate_hierarchy_create_target(
        target, current_command_scope(),
        [this](const GameObjectId& id) {
            return scene_ != nullptr && scene_->game_object(id) != nullptr;
        });
    if (!validation.success) {
        NEXUS_WARN("Hierarchy create rejected: {}", validation.error);
        return;
    }
    if (kind == GameObjectSnapshotKind::Primitive && !primitive_type) return;
    if (kind == GameObjectSnapshotKind::UIEmpty ||
        kind == GameObjectSnapshotKind::UIImage ||
        kind == GameObjectSnapshotKind::UIText ||
        kind == GameObjectSnapshotKind::UIButton) {
        bool under_canvas = false;
        GameObjectId ancestor = target.parent_id;
        while (ancestor.valid()) {
            const GameObject* object = scene_->game_object(ancestor);
            if (object == nullptr) break;
            if (object->component<UICanvasComponent>() != nullptr) {
                under_canvas = true;
                break;
            }
            ancestor = object->parent_id();
        }
        if (!under_canvas) return;
    }
    GameObjectSnapshot snapshot = scene_->make_game_object_snapshot(
        kind, target.parent_id);
    if (primitive_type) {
        snapshot.primitive->type = *primitive_type;
        const char* base_name = "Cube";
        switch (*primitive_type) {
        case PrimitiveMeshType::Triangle: base_name = "Triangle"; break;
        case PrimitiveMeshType::Quad: base_name = "Quad"; break;
        case PrimitiveMeshType::Cube: break;
        case PrimitiveMeshType::Sphere: base_name = "Sphere"; break;
        case PrimitiveMeshType::Capsule: base_name = "Capsule"; break;
        case PrimitiveMeshType::Cylinder: base_name = "Cylinder"; break;
        case PrimitiveMeshType::Plane: base_name = "Plane"; break;
        }
        snapshot.name = scene_->make_unique_game_object_name(base_name);
    }
    create_game_object_from_snapshot(std::move(snapshot));
}

void EditorLayer::create_game_object_from_snapshot(
    GameObjectSnapshot snapshot) {
    if (!authoring_edits_allowed() || scene_ == nullptr) return;
    if (snapshot.parent_id.valid() &&
        scene_->game_object(snapshot.parent_id) == nullptr) {
        NEXUS_WARN("Create GameObject rejected: Parent no longer exists");
        return;
    }
    auto context = command_context();
    const auto result = command_stack_.execute(
        std::make_unique<nexus::editor::CreateGameObjectCommand>(
            context.scene_id, std::move(snapshot), selection_.primary_id()),
        context);
    if (!result.success && !result.reported)
        NEXUS_ERROR("Cannot create GameObject: {}", result.error);
}

void EditorLayer::duplicate_selected_object() {
    if (!authoring_edits_allowed() || selection_.size()!=1 || selection_.model_node()) return;
    const auto* object=scene_?scene_->game_object(selection_.primary_id()):nullptr;
    if(!object || object->component<CameraComponent>() || object->component<DirectionalLightComponent>()) return;
    duplicate_object_with_command(selection_.primary_id());
}

void EditorLayer::duplicate_object_with_command(
    const GameObjectId& source_id) {
    if (!authoring_edits_allowed() || scene_ == nullptr ||
        !source_id.valid()) return;
    auto context = command_context();
    const auto result = command_stack_.execute(
        std::make_unique<nexus::editor::DuplicateGameObjectCommand>(
            context.project_id, context.scene_id, source_id),
        context);
    if (!result.success && !result.reported)
        NEXUS_ERROR("Duplicate GameObject failed: {}", result.error);
}

void EditorLayer::delete_selected_object() {
    if (!authoring_edits_allowed() || scene_ == nullptr ||
        selection_.empty() || selection_.model_node()) return;
    const GameObjectId deleted_id = selection_.primary_id();
    auto context = command_context();
    const auto result = command_stack_.execute(
        std::make_unique<nexus::editor::DeleteGameObjectCommand>(
            context.scene_id, deleted_id), context);
    if (!result.success && !result.reported)
        NEXUS_ERROR("Delete GameObject failed: {}", result.error);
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
    if (!authoring_edits_allowed()) {
        NEXUS_ERROR("New Scene is unavailable while Play Mode is active");
        return;
    }
    if (edit_session_.active()) {
        auto context = command_context();
        edit_session_.cancel_edit(context);
    }
    if (scene_modified()) {
        pending_scene_action_ = PendingSceneAction::New;
        pending_scene_path_.clear();
        unsaved_scene_popup_requested_ = true;
        return;
    }
    create_named_scene();
}

void EditorLayer::request_scene_action_open(
    const std::filesystem::path& path) {
    if (!authoring_edits_allowed()) {
        NEXUS_ERROR("Open Scene is unavailable while Play Mode is active");
        return;
    }
    if (edit_session_.active()) {
        auto context = command_context();
        edit_session_.cancel_edit(context);
    }
    if (scene_modified()) {
        pending_scene_action_ = PendingSceneAction::Open;
        pending_scene_path_ = path;
        unsaved_scene_popup_requested_ = true;
        return;
    }
    open_scene(path);
}

void EditorLayer::continue_pending_scene_action() {
    const PendingSceneAction action = pending_scene_action_;
    const std::filesystem::path path = pending_scene_path_;
    pending_scene_action_ = PendingSceneAction::None;
    pending_scene_path_.clear();
    switch (action) {
    case PendingSceneAction::New:
        create_named_scene();
        break;
    case PendingSceneAction::Open:
        open_scene(path);
        break;
    case PendingSceneAction::Close:
        close_confirmed_ = true;
        break;
    case PendingSceneAction::None:
        break;
    }
}

void EditorLayer::draw_unsaved_scene_dialog() {
    if (unsaved_scene_popup_requested_) {
        ImGui::OpenPopup("Unsaved Scene");
        unsaved_scene_popup_requested_ = false;
    }
    if (!ImGui::BeginPopupModal(
            "Unsaved Scene", nullptr,
            ImGuiWindowFlags_AlwaysAutoResize))
        return;

    ImGui::Text("Scene '%s' has unsaved changes.",
        scene_document_.path().empty()
            ? "Untitled"
            : scene_document_.path().stem().string().c_str());
    ImGui::TextUnformatted(nexus::editor::i18n::text("Save changes before continuing?"));
    ImGui::Separator();
    if (ImGui::Button(nexus::editor::i18n::text("Save"))) {
        if (save_current_scene()) {
            ImGui::CloseCurrentPopup();
            continue_pending_scene_action();
        }
    }
    ImGui::SameLine();
    if (ImGui::Button(nexus::editor::i18n::text("Don't Save"))) {
        ImGui::CloseCurrentPopup();
        continue_pending_scene_action();
    }
    ImGui::SameLine();
    if (ImGui::Button(nexus::editor::i18n::text("Cancel"))) {
        const bool cancelling_project_close =
            pending_scene_action_ == PendingSceneAction::Close;
        pending_scene_action_ = PendingSceneAction::None;
        pending_scene_path_.clear();
        if (cancelling_project_close && project_lifecycle_ != nullptr) {
            std::string error;
            if (!project_lifecycle_->cancel_close(&error))
                NEXUS_TRACE("Project close cancellation ignored: {}", error);
            else
                synchronize_project_lifecycle();
        }
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void EditorLayer::create_named_scene() {
    if (!authoring_edits_allowed() || scene_ == nullptr) return;
    cancel_active_component_property_transaction();
    scene_load_requests_.invalidate();
    pending_scene_load_.reset();
    scene_->create_empty_scene();
    begin_new_scene_generation({}, false);
    scene_revision_.initialize_clean();
    scene_document_.clear();
    reset_command_scope();
    selection_.clear();
    project_panel_.clear_selection();
    NEXUS_INFO("Current Scene changed to a new Untitled Scene");
}

bool EditorLayer::save_current_scene() {
    if (!authoring_edits_allowed()) {
        NEXUS_ERROR("Save Scene is unavailable while Play Mode is active");
        return false;
    }
    if (scene_ == nullptr) return false;
    if (scene_document_.path().empty()) {
        return save_scene_as();
    }
    auto context = command_context();
    if (!finish_active_edit_session_before_begin(context)) return false;
    std::error_code error;
    std::filesystem::create_directories(
        scene_document_.path().parent_path(), error);
    if (error) {
        NEXUS_ERROR(
            "Cannot create Scene directory: {}", error.message());
        return false;
    }
    if (!scene_->save_to_file(scene_document_.path())) return false;
    mark_scene_saved();
    remember_current_scene();
    return true;
}

bool EditorLayer::save_scene_as() {
    if (!authoring_edits_allowed()) {
        NEXUS_ERROR("Save Scene As is unavailable while Play Mode is active");
        return false;
    }
    if (scene_ == nullptr) return false;
    const auto path = choose_scene_file(
        true, project_context_.assets_root / "scenes");
    if (!path) return false;
    std::filesystem::path destination = *path;
    if (destination.extension() != ".scene") {
        destination.replace_extension(".scene");
    }
    if (!nexus::editor::EditorSceneSession::is_scene_path_in_assets(
            destination, project_context_.assets_root)) {
        NEXUS_ERROR(
            "Scene must be saved inside the current project Assets "
            "directory: '{}'",
            project_context_.assets_root.string());
        return false;
    }
    auto context = command_context();
    if (!finish_active_edit_session_before_begin(context)) return false;
    if (scene_->save_to_file(destination)) {
        begin_new_scene_generation(destination, false);
        scene_revision_.initialize_clean();
        scene_document_.set_path(destination);
        reset_command_scope();
        project_panel_.notify_asset_created(destination);
        project_panel_.clear_selection();
        mark_scene_saved();
        remember_current_scene();
        return true;
    }
    return false;
}

void EditorLayer::open_scene_dialog() {
    if (!authoring_edits_allowed()) return;
    const auto path = choose_scene_file(
        false, project_context_.assets_root / "scenes");
    if (path) request_scene_action_open(*path);
}

bool EditorLayer::open_scene(const std::filesystem::path& path) {
    if (!authoring_edits_allowed()) {
        NEXUS_ERROR("Open Scene is unavailable while Play Mode is active");
        return false;
    }
    if (scene_ == nullptr) return false;
    if (!nexus::editor::EditorSceneSession::is_scene_path_in_assets(
            path, project_context_.assets_root)) {
        NEXUS_ERROR(
            "Scene must be opened from the current project Assets "
            "directory: '{}'",
            project_context_.assets_root.string());
        return false;
    }
    const uint64_t request_generation = scene_load_requests_.begin_request();
    auto pending = std::make_shared<PendingSceneLoadValidation>();
    pending->generation = request_generation;
    pending->path = path;
    pending->project_uuid = project_context_.project_uuid;
    pending->project_operation_token = project_lifecycle_ != nullptr
        ? project_lifecycle_->operation_token() : 0;
    pending_scene_load_ = pending;
    std::thread([pending]() {
        std::string error;
        const bool valid = Scene::validate_scene_file(pending->path, &error);
        {
            std::lock_guard lock(pending->mutex);
            pending->valid = valid;
            pending->error = std::move(error);
        }
        pending->ready.store(true, std::memory_order_release);
    }).detach();
    return true;
}

void EditorLayer::pump_scene_load_request() {
    const auto pending = pending_scene_load_;
    if (!pending || !pending->ready.load(std::memory_order_acquire)) return;
    pending_scene_load_.reset();
    if (!scene_load_requests_.is_current(pending->generation)) return;
    if (pending->project_uuid != project_context_.project_uuid ||
        (project_lifecycle_ != nullptr &&
         (project_lifecycle_->state() !=
              nexus::editor::EditorProjectState::Loaded ||
          project_lifecycle_->operation_token() !=
              pending->project_operation_token)))
        return;
    bool valid = false;
    std::string error;
    {
        std::lock_guard lock(pending->mutex);
        valid = pending->valid;
        error = pending->error;
    }
    if (!valid) {
        NEXUS_ERROR(
            "Cannot open Scene '{}': {}", pending->path.string(), error);
        return;
    }
    if (scene_ == nullptr) return;
    cancel_active_component_property_transaction();
    if (!scene_->load_from_file(pending->path) ||
        !scene_load_requests_.is_current(pending->generation)) {
        NEXUS_ERROR("Scene load failed: '{}'", pending->path.string());
        return;
    }
    begin_new_scene_generation(pending->path, false);
    const bool requires_save_migration =
        scene_->requires_save_migration();
    scene_revision_.initialize_clean();
    reset_command_scope();
    scene_document_.set_path(pending->path);
    mark_scene_saved();
    if (requires_save_migration)
        record_external_scene_mutation("LegacySceneMigration");
    remember_current_scene();
    selection_.clear();
    for (const std::unique_ptr<GameObject>& object : scene_->game_objects()) {
        if (object && object->component<MeshRendererComponent>() != nullptr) {
            selection_.select(object->id());
            break;
        }
    }
    project_panel_.clear_selection();
    NEXUS_INFO("Current Scene changed to '{}'", pending->path.string());
}
