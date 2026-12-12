#define IMGUI_DEFINE_MATH_OPERATORS
#include "EditorLayer.h"
#include "ViewDisplaySettingsDrawer.h"
#include "../runtime/ui/InputFieldEventRouting.h"
#include "InspectorPropertyEditCoordinator.h"
#include "InspectorEditController.h"
#include "InspectorResourceController.h"
#include "PlayEnterPreflight.h"
#include "AssetReferenceDropRouting.h"
#include "../PrimitiveMeshFactory.h"
#include "../runtime/RuntimeBehaviorWorld.h"
#include "../runtime/SceneCameraQuery.h"
#include "../math/ViewportInteraction.h"
#include "CoordinateQueryDiagnostics.h"
#include "LocalLightGizmo.h"
#include "../physics/PhysicsRuntimeSession.h"
#include "../physics/PhysicsSceneBridge.h"
#include "../input/PlatformInputBackend.h"
#include "../scene/SceneRestoreTransaction.h"
#include "../assets/input/InputActionAssetLoadService.h"
#include <future>
#include <mutex>
#include "../core/FrameDiagnostics.h"
#include "ViewportImageLayout.h"
#include "SceneViewPresentation.h"
#include "../runtime/SceneRuntimeMutation.h"
#include "../scene/ColliderComponent.h"
#include "../scene/RigidbodyComponent.h"
#include "../scene/UIButtonComponent.h"
#include "../runtime/ui/SceneUIInputFields.h"
#include "../runtime/ui/SceneUILayoutSnapshot.h"
#include "../runtime/ui/SceneUIImageVisuals.h"
#include "../runtime/ui/SceneUIButtonHitRouting.h"
#include "../physics/PhysicsScriptAccess.h"
#include "../assets/prefab/PrefabAssetSerializer.h"
#include "../assets/prefab/ModelPrefabVariant.h"
#include "../assets/AssetUuid.h"
#include "../scene/PrefabInstanceSyncService.h"
#include "../core/Utf8Path.h"
#include "EditorProjectLifecycle.h"
#include "EditorShortcutRouting.h"
#include "EditorSceneSession.h"
#include "PrefabSourceLinkService.h"
#include "ScenePickingPolicy.h"
#include "EditorTheme.h"
#include "EditorIconAtlas.h"
#include "EditorPlaybackToolbar.h"
#include "EditorI18n.h"
#include "BuildSettingsPanel.h"
#include "../player/PlayerRuntimeContext.h"
#include "../player/PlayerManifest.h"
#include "../platform/LinuxDesktop.h"
#include "preview/ProjectAssetPreviewProviders.h"
#include "preview/InspectorAssetPreviewPolicy.h"
#include "InspectorSelectionEdit.h"

#include "../core/Log.h"
#include "../scene/Scene.h"
#include "../scene/ComponentPropertyRegistry.h"
#include "../scene/ScriptComponent.h"
#include "../runtime/CSharpScriptRuntime.h"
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
#include <unordered_set>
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

using sentwin::editor::icons::EditorIcon;
using sentwin::editor::icons::draw_icon_button;
using EditorTheme::draw_missing_asset_warning;

constexpr float scene_view_gizmo_radius = 42.0f;
constexpr float scene_view_gizmo_padding = 18.0f;

std::atomic<uint64_t> next_scene_document_identity{1};

sentwin::editor::EditorCommandResult component_mutation_command_result(
    const sentwin::scene::SceneComponentMutationResult& result) {
    using MutationStatus = sentwin::scene::SceneComponentMutationStatus;
    using CommandStatus = sentwin::editor::EditorCommandStatus;
    switch (result.status) {
    case MutationStatus::Success:
        return sentwin::editor::EditorCommandResult::ok(result.diagnostic);
    case MutationStatus::NoChange:
        return sentwin::editor::EditorCommandResult::no_change(result.diagnostic);
    case MutationStatus::TargetMissing:
        return sentwin::editor::EditorCommandResult::failed(
            result.diagnostic, CommandStatus::TargetMissing);
    case MutationStatus::ComponentMissing:
        return sentwin::editor::EditorCommandResult::failed(
            result.diagnostic, CommandStatus::ComponentMissing);
    case MutationStatus::InvalidComponent:
        return sentwin::editor::EditorCommandResult::failed(
            result.diagnostic, CommandStatus::InvalidProperty);
    case MutationStatus::InvalidSnapshot:
        return sentwin::editor::EditorCommandResult::failed(
            result.diagnostic, CommandStatus::InvalidSnapshot);
    case MutationStatus::InternalError:
        return sentwin::editor::EditorCommandResult::failed(
            result.diagnostic, CommandStatus::InternalError);
    }
    return sentwin::editor::EditorCommandResult::failed(
        "Unknown Scene component mutation result", CommandStatus::InternalError);
}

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
#elif defined(__linux__)
    std::string error;
    const auto selection = sentwin::platform::linux_desktop::choose_file(
        save ? "Save Scene" : "Open Scene", false, save,
        initial_directory / (save ? "New Scene.scene" : ""), "Scene | *.scene", &error);
    if (!error.empty()) SENTWIN_WARN("Scene dialog: {}", error);
    if (selection && save && selection->extension().empty()) return selection->string() + ".scene";
    return selection;
#else
    (void)save;
    SENTWIN_WARN("Native Scene file dialog is not implemented on this platform");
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
#elif defined(__linux__)
    default_name = sanitized_scene_name(std::move(default_name));
    if (default_name.empty()) default_name = "Prefab";
    const auto selection = sentwin::platform::linux_desktop::choose_file("Save Prefab", false, true,
        initial_directory / (default_name + ".prefab"), "Prefab | *.prefab");
    if (selection && selection->extension().empty()) return selection->string() + ".prefab";
    return selection;
#else
    (void)initial_directory;
    (void)default_name;
#endif
    return std::nullopt;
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

using sentwin::editor::scene_view::intersect_ray_aabb;

sentwin::input::InputActionAsset runtime_compatibility_input_asset() {
    using namespace sentwin::input;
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
    asset.uuid = "sentwin:runtime-input-compatibility";
    asset.name = "Runtime Input Compatibility";
    InputActionMapDefinition gameplay;
    gameplay.uuid = "sentwin:runtime-input-compatibility:gameplay";
    gameplay.name = "Gameplay";
    auto move = action("sentwin:runtime-action:move", "Move",
        InputValueType::Axis2D, InputExpectedControlType::Vector2);
    move.bindings = {
        binding("sentwin:runtime-binding:move-up", "<Keyboard>/w",
            InputCompositeType::Vector2D, InputCompositePart::Up),
        binding("sentwin:runtime-binding:move-down", "<Keyboard>/s",
            InputCompositeType::Vector2D, InputCompositePart::Down),
        binding("sentwin:runtime-binding:move-left", "<Keyboard>/a",
            InputCompositeType::Vector2D, InputCompositePart::Left),
        binding("sentwin:runtime-binding:move-right", "<Keyboard>/d",
            InputCompositeType::Vector2D, InputCompositePart::Right)};
    auto look = action("sentwin:runtime-action:look", "Look",
        InputValueType::Axis2D, InputExpectedControlType::Vector2);
    look.bindings = {binding("sentwin:runtime-binding:look", "<Mouse>/delta")};
    auto jump = action("sentwin:runtime-action:jump", "Jump",
        InputValueType::Button, InputExpectedControlType::Button);
    jump.bindings = {binding("sentwin:runtime-binding:jump", "<Keyboard>/space")};
    auto interact = action("sentwin:runtime-action:interact", "Interact",
        InputValueType::Button, InputExpectedControlType::Button);
    interact.bindings = {binding("sentwin:runtime-binding:interact", "<Keyboard>/e")};
    gameplay.actions = {
        std::move(move), std::move(look), std::move(jump), std::move(interact)};
    asset.maps.push_back(std::move(gameplay));
    return asset;
}

} // namespace

struct EditorLayer::PendingRuntimeInputAssetLoad {
    std::shared_ptr<sentwin::assets::InputActionAssetLoadService> loader;
    std::future<sentwin::assets::InputActionAssetLoadResult> future;
};
struct EditorLayer::PendingSceneLoadValidation {
    sentwin::core::diagnostics::TaskTrace diagnostics;
    uint64_t generation = 0;
    std::filesystem::path path;
    std::string project_uuid;
    uint64_t project_operation_token = 0;
    std::atomic<bool> ready{false};
    bool valid = false;
    std::mutex mutex;
    std::string error;
};

EditorLayer::~EditorLayer() = default;

void EditorLayer::queue_project_external_drop(std::vector<std::filesystem::path> paths, float x, float y) {
    project_panel_.queue_external_file_drop(std::move(paths), x, y);
}
void EditorLayer::set_asset_preview_gpu_consumer(
    sentwin::editor::preview::AssetPreviewApplicationSession::GpuConsumer consumer) {
    asset_preview_gpu_consumer_ = std::move(consumer);
}

EditorLayer::EditorLayer() {
    std::string input_error;
    if (!runtime_input_actions_.set_asset(
            runtime_compatibility_input_asset(), {}, &input_error))
        SENTWIN_ERROR("Cannot initialize Runtime Input compatibility actions: {}",
            input_error);
    ui_keyboard_events_.configure(runtime_input_actions_,
        runtime_input_action_asset_generation_);
    const auto result = sentwin::runtime::register_builtin_runtime_behaviors(
        runtime_behavior_registry_);
    if (!result.success())
        SENTWIN_ERROR("Cannot register built-in Runtime Behaviors: {}",
            result.diagnostic);
    project_panel_.set_file_mutation_guard([this](const std::filesystem::path& path) {
        if (input_actions_editor_.dirty() && (input_actions_editor_.path() == path ||
            sentwin::editor::project_asset_descendant(path, input_actions_editor_.path()))) {
            SENTWIN_WARN("请先保存或放弃 Input Actions 的未保存修改，再移动或删除其文件/文件夹。");
            return false;
        }
        return true;
    });
    project_panel_.set_game_object_prefab_drop_handler(
        [this](const GameObjectId& object_id,
               const std::filesystem::path& directory) {
            std::string error;
            const bool success = create_prefab_from_game_object(
                sentwin::editor::hierarchy_prefab_save_request(
                    current_command_scope(), object_id),
                directory, &error);
            return EditorProjectPanel::GameObjectPrefabDropResult{
                success, std::move(error)};
        });
}

void EditorLayer::set_contexts(
    const sentwin::core::EditorRuntimeContext& editor_context,
    const sentwin::core::ProjectContext& project_context,
    sentwin::editor::EditorProjectLifecycle* project_lifecycle) {
    project_diagnostics_panel_.reset_project();
    project_diagnostics_status_.clear();
    invalidate_runtime_input(sentwin::input::RuntimeInputInvalidationReason::ProjectChanged);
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
    inspector_panel_.hide_asset_preview(asset_preview_session_.service());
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
    if (pending_scene_load_) pending_scene_load_->diagnostics.cancel_requested();
    pending_scene_load_.reset();
    if (scene_ != nullptr) {
        auto context = command_context();
        if (edit_session_.active()) edit_session_.cancel_edit(context);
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
        ? std::make_shared<sentwin::assets::InputActionAssetLoadService>(project_context_)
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
        SENTWIN_ERROR("Cannot reset Runtime Input actions for Project switch: {}",
            input_error);
    }
    hierarchy_panel_.reset_project();
    project_lifecycle_ = project_lifecycle;
    command_scene_identity_.clear();
    command_scene_generation_ = 0;
    project_panel_.set_project_context(project_context_);
    script_play_block_reason_.clear();
    auto* lifecycle_compilation = project_lifecycle_
        ? project_lifecycle_->script_compilation_service() : nullptr;
    project_panel_.set_script_compilation_service(lifecycle_compilation);
    project_panel_.configure_script_refresh(editor_context_.managed_assemblies_root / "SenTwin.ScriptCore.dll");
    if (!lifecycle_compilation)
        project_panel_.set_script_compilation_context(
            editor_context_, project_lifecycle_
                ? project_lifecycle_->operation_token() : 1);
    reset_command_scope();
}

void EditorLayer::set_scene(
    Scene* scene,
    const std::filesystem::path& current_scene_path) {
    invalidate_runtime_input(sentwin::input::RuntimeInputInvalidationReason::SceneChanged);
    scene_exposure_override_enabled_ = false;
    scene_exposure_override_ev_ = 0.0f;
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
    if (pending_scene_load_) pending_scene_load_->diagnostics.cancel_requested();
    pending_scene_load_.reset();
    if (scene_ != nullptr) {
        auto context = command_context();
        if (edit_session_.active()) edit_session_.cancel_edit(context);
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
    SENTWIN_TRACE("Editor Scene bound PlayState={} ProjectUuid='{}' SceneIdentity='{}' SceneGeneration={} ScopeValid={}",
        sentwin::editor::EditorPlayModeController::state_name(play_mode_controller_.state()),
        bound_scope.project_uuid,bound_scope.scene_identity,bound_scope.scene_generation,bound_scope.valid());
}

void EditorLayer::restore_editor_session(
    const sentwin::editor::EditorSessionState& state) {
    if(state.project_uuid==project_context_.project_uuid &&
        state.current_scene.lexically_normal()==scene_document_.path().lexically_normal()) {
        hierarchy_panel_.restore_session(state.hierarchy, scene_);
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
    sentwin::editor::EditorSessionState& state) const {
    state.hierarchy=hierarchy_panel_.capture_session();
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


std::string EditorLayer::command_scene_id() const {
    return scene_ == nullptr ? std::string{} : command_scene_identity_;
}

sentwin::editor::EditorCommandScope EditorLayer::current_command_scope() const {
    if (scene_ == nullptr || !authoring_edits_allowed()) return {};
    return {project_context_.project_uuid, command_scene_identity_,
        command_scene_generation_};
}

void EditorLayer::begin_new_scene_generation(
    const std::filesystem::path& scene_path,
    bool preserve_document_identity) {
    hierarchy_panel_.reset_scene();
    (void)scene_path;
    pending_model_asset_drop_.reset();
    inspector_panel_.reset();
    ui_editor_panel_.clear_scene();
    ui_editor_workspace_ = {};
    ui_editor_canvas_previews_.clear(); ui_editor_preview_versions_.clear();
    ui_editor_canvas_drag_ = {}; ui_editor_source_generation_ = 0;
    ui_editor_viewport_.reset(); ui_editor_viewport_canvas_ = {}; ui_editor_pan_button_ = -1; ui_editor_navigation_visible_ = false;
    ui_editor_preview_.clear();
    ui_editor_fonts_.clear();
    hierarchy_controller_.reset();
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

sentwin::editor::EditorCommandContext EditorLayer::command_context() {
    sentwin::editor::EditorCommandContext context;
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
             sentwin::editor::EditorProjectState::Loaded);
}

bool EditorLayer::authoring_edits_allowed() const {
    return play_mode_controller_.state() ==
        sentwin::editor::EditorPlayState::Edit;
}

void EditorLayer::synchronize_project_lifecycle() {
    if (play_mode_controller_.state() !=
        sentwin::editor::EditorPlayState::Edit) {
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
                sentwin::editor::EditorProjectState::Closing)
            command_stack_.invalidate_command_scope();
        return;
    }
    const auto scope = current_command_scope();
    if (scope.valid() &&
        command_stack_.current_command_scope() != scope)
        command_stack_.set_scope(scope);
}

void EditorLayer::reset_command_scope() {
    hierarchy_panel_.reset_scene();
    const std::size_t released_commands =
        command_stack_.undo_count() + command_stack_.redo_count();
    const std::size_t released_bytes = command_stack_.history_memory_bytes();
    edit_session_ = {};
    edit_session_preview_active_ = false;
    ui_editor_drag_object_ = {};
    ui_editor_resize_handle_ = -1;
    edit_session_modified_before_ = false;
    inspector_panel_.reset();
    gizmo_was_using_ = false;
    gizmo_cancelled_until_release_ = false;
    hierarchy_controller_.reset();
    if (const auto scope = current_command_scope();
        scope.valid() && scene_commands_allowed())
        command_stack_.set_scope(scope);
    else
        command_stack_.invalidate_command_scope();
    if (released_commands != 0 || released_bytes != 0) {
        SENTWIN_TRACE(
            "Editor history cleared ScopeTransition Commands={} Bytes={}",
            released_commands, released_bytes);
    }

}

void EditorLayer::cancel_active_component_property_transaction() {
    if (!edit_session_.active()) return;
    auto context = command_context();
    const auto result =
        edit_session_.cancel(context);
    if (!result.success) {
        SENTWIN_TRACE(
            "Component property transaction cancellation failed during "
            "lifecycle transition: {}", result.error);
    }
    edit_session_ = {};
}

bool EditorLayer::finish_active_edit_session_before_begin(
    sentwin::editor::EditorCommandContext& context) {
    if(edit_session_.active() && edit_session_.descriptor().merge_key=="scene-display")
        return edit_session_.commit_edit(command_stack_,context).success;
    const auto result = sentwin::editor::InspectorEditController::finish_active(
        scene_, command_stack_, edit_session_, context);
    if (result.cancelled_ui_drag) { ui_editor_drag_object_ = {}; ui_editor_resize_handle_ = -1; }
    return result.command.success;
}

void EditorLayer::trace_editor_command_merge(
    const std::string& command_name,
    const std::string& merge_key) const {
    SENTWIN_TRACE(
        "Editor command merged Name='{}' MergeKey='{}'",
        command_name, merge_key);
}

void EditorLayer::report_editor_command_result(
    const char* operation,
    const sentwin::editor::EditorCommandResult& result) const {
    const char* status = sentwin::editor::editor_command_status_name(
        result.status());
    SENTWIN_TRACE(
        "EditorCommand Operation='{}' Status='{}' Command='{}' "
        "ProjectUuid='{}' SceneIdentity='{}' SceneGeneration={} "
        "TargetId='{}' Diagnostic='{}'",
        operation ? operation : "Unknown", status, result.command_name,
        result.scope.project_uuid, result.scope.scene_identity,
        result.scope.scene_generation, result.target_id, result.diagnostic);
    if (result.succeeded() || result.no_change_result() ||
        result.status() == sentwin::editor::EditorCommandStatus::Cancelled)
        return;
    const std::string key = result.command_name + "|" + status + "|" +
        result.target_id;
    const auto now = sentwin::editor::EditorCommandClock::now();
    constexpr auto interval = std::chrono::seconds(2);
    const auto found = command_console_report_times_.find(key);
    if (found != command_console_report_times_.end() &&
        now - found->second < interval)
        return;
    command_console_report_times_[key] = now;
    SENTWIN_ERROR(
        "{} {} failed [{}]: {}",
        result.command_name.empty() ? "Editor command" : result.command_name,
        operation ? operation : "operation", status,
        result.error.empty() ? result.diagnostic : result.error);
}

void EditorLayer::trace_editor_command_result_policy(
    const char* operation,
    const sentwin::editor::EditorCommandResult& result,
    std::size_t undo_count,
    std::size_t redo_count,
    std::size_t snapshot_bytes,
    bool dangerous_operations_blocked) const {
    SENTWIN_TRACE(
        "EditorCommandPolicy Operation='{}' Status='{}' UndoCount={} "
        "RedoCount={} SnapshotBytes={} DangerousBlocked={}",
        operation ? operation : "Unknown",
        sentwin::editor::editor_command_status_name(result.status()),
        undo_count, redo_count, snapshot_bytes,
        dangerous_operations_blocked);
}

void EditorLayer::trace_editor_edit_session(const char* event) const {
    SENTWIN_TRACE("EditorEditSession Event='{}'", event ? event : "Unknown");
}

uint64_t EditorLayer::current_scene_revision_state_id() const {
    return scene_revision_.current_state_id();
}

std::optional<sentwin::editor::SceneRevisionState::Snapshot> EditorLayer::capture_scene_revision_checkpoint() const {
    return scene_commands_allowed() ? std::optional{scene_revision_.snapshot()} : std::nullopt;
}

void EditorLayer::restore_scene_revision_checkpoint(
    const sentwin::editor::SceneRevisionState::Snapshot& checkpoint) noexcept {
    scene_revision_.restore_snapshot(checkpoint);
}

uint64_t EditorLayer::record_scene_command_mutation() {
    if (!authoring_edits_allowed()) {
        SENTWIN_TRACE("Runtime mutation rejected from Authoring Revision path");
        return scene_revision_.current_state_id();
    }
    const auto before = scene_revision_.current_state_id();
    const auto after = scene_revision_.record_command_mutation();
    SENTWIN_TRACE(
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
    SENTWIN_TRACE(
        "Scene revision restored SceneIdentity='{}' SceneGeneration={} "
        "BeforeStateId={} AfterStateId={}",
        command_scene_identity_, command_scene_generation_, before, state_id);
    return true;
}

void EditorLayer::reconcile_active_edit_session() {
    if (!edit_session_.active()) return;
    auto context = command_context();
    const auto& descriptor = edit_session_.descriptor();
    if (sentwin::editor::InspectorSelectionEdit::active(edit_session_)) {
        const auto result = sentwin::editor::InspectorSelectionEdit::reconcile(
            scene_, selection_, command_stack_, edit_session_, context, authoring_edits_allowed() &&
            project_panel_.inspector_source() != InspectorSelectionSource::ProjectAsset &&
            !ImGui::IsKeyPressed(ImGuiKey_Escape) && !ImGui::GetIO().AppFocusLost);
        if (!result.success) SENTWIN_WARN("Inspector selection cancellation: {}", result.error);
        return;
    }
    if (descriptor.merge_key == "scene-display") {
        if (!authoring_edits_allowed() || ImGui::IsKeyPressed(ImGuiKey_Escape) || ImGui::GetIO().AppFocusLost)
            edit_session_.cancel_edit(context);
        else if (!scene_view_visible_ || !ImGui::IsPopupOpen(scene_display_popup_id_, ImGuiPopupFlags_AnyPopupLevel))
            edit_session_.commit_edit(command_stack_,context);
        return;
    }
    if (ui_editor_drag_object_.valid() && descriptor.merge_key == "ui-rect-drag:" + ui_editor_drag_object_.value() &&
        (descriptor.project_uuid != context.project_id || descriptor.scene_id != context.scene_id ||
         descriptor.scene_generation != context.scene_generation || selection_.primary_id() != ui_editor_drag_object_ ||
         ImGui::GetIO().AppFocusLost || ImGui::IsKeyPressed(ImGuiKey_Escape))) {
        cancel_ui_editor_drag();
        return;
    }
    const bool was_gizmo = sentwin::editor::InspectorEditController::transform_session(edit_session_) &&
        edit_session_.descriptor().source == sentwin::editor::EditorEditSource::Gizmo;
    const auto transform_result = sentwin::editor::InspectorEditController::reconcile(
        scene_,command_stack_,edit_session_,context,selection_.primary_id(),authoring_edits_allowed(),
        selection_.model_node().has_value() || project_panel_.inspector_source() == InspectorSelectionSource::ProjectAsset,
        ImGui::IsKeyPressed(ImGuiKey_Escape),ImGui::GetIO().AppFocusLost,
        ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopupId));
    if (!transform_result.success && !transform_result.reported)
        SENTWIN_TRACE("Transform edit reconciliation: {}",transform_result.error);
    if (!edit_session_.active()) {
        if (was_gizmo) gizmo_cancelled_until_release_ = true;
        return;
    }
    const auto property_result = sentwin::editor::InspectorPropertyEditCoordinator::reconcile(
        scene_, command_stack_, edit_session_, context,
        selection_.model_node() || project_panel_.inspector_source() == InspectorSelectionSource::ProjectAsset
            ? GameObjectId{} : selection_.primary_id(), authoring_edits_allowed(),
        ImGui::IsKeyPressed(ImGuiKey_Escape), ImGui::GetIO().AppFocusLost);
    if (!property_result.success && !property_result.reported)
        SENTWIN_TRACE("Inspector property reconciliation: {}", property_result.error);
    if (!edit_session_.active()) return;
    const auto script_result=sentwin::editor::ScriptInspectorController::reconcile(scene_,command_stack_,edit_session_,context,
        selection_.model_node()||project_panel_.inspector_source()==InspectorSelectionSource::ProjectAsset?GameObjectId{}:selection_.primary_id(),
        authoring_edits_allowed(),ImGui::IsKeyPressed(ImGuiKey_Escape),ImGui::GetIO().AppFocusLost,
        ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopupId));
    if(!script_result.success&&!script_result.reported)SENTWIN_TRACE("Script edit reconciliation: {}",script_result.error);
    if(!edit_session_.active())return;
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

sentwin::editor::EditorCommandResult EditorLayer::apply_transform(
    const GameObjectId& game_object_id,
    const Transform& transform) {
    if (scene_ == nullptr)
        return sentwin::editor::EditorCommandResult::failed(
            "Scene is unavailable",
            sentwin::editor::EditorCommandError::SceneMismatch);
    GameObject* object = scene_->game_object(game_object_id);
    if (object == nullptr)
        return sentwin::editor::EditorCommandResult::failed(
            "Transform target GameObject no longer exists",
            sentwin::editor::EditorCommandError::TargetMissing);
    TransformComponent* component =
        object->component<TransformComponent>();
    if (component == nullptr)
        return sentwin::editor::EditorCommandResult::failed(
            "Transform target has no TransformComponent",
            sentwin::editor::EditorCommandError::ComponentMissing);
    component->local_transform() = transform;
    scene_->notify_game_object_changed(game_object_id);
    return sentwin::editor::EditorCommandResult::ok();
}

sentwin::runtime::RuntimeBehaviorResult EditorLayer::apply(
    const sentwin::runtime::RuntimeMutationRequest& request) {
    if (!scene_ || request.play_session_generation != play_identities_.play_session_generation() ||
        request.runtime_epoch != play_identities_.runtime_epoch())
        return sentwin::runtime::RuntimeBehaviorResult::failed(
            "Runtime mutation belongs to an expired Play Session",
            sentwin::runtime::RuntimeBehaviorStatus::AsyncResultExpired);
    return sentwin::runtime::apply_scene_runtime_mutation(*scene_, request,
        play_mode_controller_.is_playing(),&ui_input_fields_);
}
std::optional<sentwin::runtime::ui::RuntimeTextRead> EditorLayer::read_input_field(const GameObjectId& id,std::uint64_t instance) const {
    return scene_&&play_mode_controller_.is_playing() ? sentwin::runtime::read_runtime_input_field(*scene_,ui_input_fields_,id,instance) : std::nullopt;
}
std::optional<sentwin::runtime::RuntimeLocalLightState> EditorLayer::read_local_light(const sentwin::runtime::RuntimeLocalLightIdentity& identity) const {
    // Awake/OnEnable run inside the existing initialize() while EnteringPlay;
    // Scene runtime identities/permissions must already be active before bind.
    return scene_ && (play_mode_controller_.is_playing() ||
        play_mode_controller_.state()==sentwin::editor::EditorPlayState::EnteringPlay)
        ? sentwin::runtime::read_scene_runtime_light(*scene_,identity) : std::nullopt;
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

sentwin::editor::EditorCommandResult EditorLayer::rename_game_object(
    const GameObjectId& game_object_id,
    const std::string& name) {
    if (scene_ == nullptr)
        return sentwin::editor::EditorCommandResult::failed(
            "Scene is unavailable",
            sentwin::editor::EditorCommandError::SceneMismatch);
    GameObject* object = scene_->game_object(game_object_id);
    if (object == nullptr)
        return sentwin::editor::EditorCommandResult::failed(
            "Rename target GameObject no longer exists",
            sentwin::editor::EditorCommandError::TargetMissing);
    if (name.empty())
        return sentwin::editor::EditorCommandResult::failed(
            "GameObject name cannot be empty");
    object->set_name(name);
    scene_->notify_game_object_changed(game_object_id);
    return sentwin::editor::EditorCommandResult::ok();
}

sentwin::editor::EditorCommandResult EditorLayer::set_game_object_active(
    const GameObjectId& game_object_id,
    bool active) {
    if (scene_ == nullptr)
        return sentwin::editor::EditorCommandResult::failed(
            "Scene is unavailable",
            sentwin::editor::EditorCommandError::SceneMismatch);
    GameObject* object = scene_->game_object(game_object_id);
    if (object == nullptr)
        return sentwin::editor::EditorCommandResult::failed(
            "Active target GameObject no longer exists",
            sentwin::editor::EditorCommandError::TargetMissing);
    object->set_active(active);
    scene_->notify_game_object_changed(game_object_id);
    return sentwin::editor::EditorCommandResult::ok();
}

sentwin::editor::EditorCommandResult EditorLayer::set_game_object_layer(
    const GameObjectId& game_object_id, std::uint8_t layer) {
    if (!scene_)
        return sentwin::editor::EditorCommandResult::failed("Scene is unavailable",
            sentwin::editor::EditorCommandError::SceneMismatch);
    if (!scene_->game_object(game_object_id))
        return sentwin::editor::EditorCommandResult::failed(
            "Layer target GameObject no longer exists",
            sentwin::editor::EditorCommandError::TargetMissing);
    if (!scene_->set_game_object_layer(game_object_id, layer))
        return sentwin::editor::EditorCommandResult::failed("Invalid GameObject layer",
            sentwin::editor::EditorCommandError::InvalidProperty);
    return sentwin::editor::EditorCommandResult::ok();
}

sentwin::editor::EditorCommandResult EditorLayer::validate_component_property(
    const GameObjectId& object_id,
    ComponentType component_type,
    sentwin::scene::ComponentPropertyId property_id,
    const sentwin::scene::ComponentPropertyValue& value) const {
    if (scene_ == nullptr)
        return sentwin::editor::EditorCommandResult::failed(
            "Scene is unavailable", sentwin::editor::EditorCommandError::SceneMismatch);
    const auto result = sentwin::scene::validate_property_value(
        *scene_, object_id, component_type, property_id, value);
    if (result.success) return sentwin::editor::EditorCommandResult::ok();
    SENTWIN_TRACE(
        "Component property validation rejected GameObjectId='{}' "
        "ComponentType={} PropertyId={} Reason='{}'",
        object_id.value(), static_cast<std::uint16_t>(component_type),
        static_cast<std::uint32_t>(property_id), result.error);
    using AccessError = sentwin::scene::ComponentPropertyAccessError;
    using CommandError = sentwin::editor::EditorCommandError;
    CommandError category = CommandError::InvalidProperty;
    if (result.error_code == AccessError::ObjectMissing)
        category = CommandError::TargetMissing;
    else if (result.error_code == AccessError::ComponentMissing)
        category = CommandError::ComponentMissing;
    return sentwin::editor::EditorCommandResult::failed(result.error, category);
}

sentwin::editor::EditorCommandResult EditorLayer::write_component_property(
    const GameObjectId& object_id,
    ComponentType component_type,
    sentwin::scene::ComponentPropertyId property_id,
    const sentwin::scene::ComponentPropertyValue& value) {
    return write_component_property(object_id, component_type, property_id, value,
        sentwin::scene::component_property_default_tolerance);
}

sentwin::editor::EditorCommandResult EditorLayer::write_component_property_exact(
    const GameObjectId& object_id, ComponentType component_type,
    sentwin::scene::ComponentPropertyId property_id,
    const sentwin::scene::ComponentPropertyValue& value) {
    return write_component_property(object_id, component_type, property_id, value, 0.0f);
}

sentwin::editor::EditorCommandResult EditorLayer::write_component_property(
    const GameObjectId& object_id, ComponentType component_type,
    sentwin::scene::ComponentPropertyId property_id,
    const sentwin::scene::ComponentPropertyValue& value, float equality_tolerance) {
    if (scene_ == nullptr)
        return sentwin::editor::EditorCommandResult::failed(
            "Scene is unavailable", sentwin::editor::EditorCommandError::SceneMismatch);
    const auto result = sentwin::scene::write_property(
        *scene_, object_id, component_type, property_id, value, equality_tolerance);
    if (result.success) return sentwin::editor::EditorCommandResult::ok();
    using AccessError = sentwin::scene::ComponentPropertyAccessError;
    using CommandError = sentwin::editor::EditorCommandError;
    CommandError category = CommandError::InvalidProperty;
    if (result.error_code == AccessError::ObjectMissing)
        category = CommandError::TargetMissing;
    else if (result.error_code == AccessError::ComponentMissing)
        category = CommandError::ComponentMissing;
    return sentwin::editor::EditorCommandResult::failed(result.error, category);
}

sentwin::editor::EditorCommandResult
EditorLayer::validate_script_component_snapshot(
    const GameObjectId& object_id,
    const sentwin::scene::ScriptSnapshot& snapshot) const {
    using namespace sentwin::editor;
    if (!scene_)
        return EditorCommandResult::failed(
            "Scene is unavailable", EditorCommandError::SceneMismatch);
    const GameObject* object = scene_->game_object(object_id);
    if (!object)
        return EditorCommandResult::failed(
            "Script target GameObject no longer exists",
            EditorCommandError::TargetMissing);
    if (!object->component<sentwin::scene::ScriptComponent>())
        return EditorCommandResult::failed(
            "ScriptComponent no longer exists",
            EditorCommandError::ComponentMissing);
    const auto validation = sentwin::scene::validate_component_snapshot(snapshot);
    return validation.success ? EditorCommandResult::ok()
        : EditorCommandResult::failed(
              validation.error, EditorCommandError::InvalidProperty);
}

sentwin::editor::EditorCommandResult
EditorLayer::write_script_component_snapshot(
    const GameObjectId& object_id,
    const sentwin::scene::ScriptSnapshot& snapshot) {
    if (auto validation = validate_script_component_snapshot(
            object_id, snapshot); !validation.success)
        return validation;
    auto* object = scene_->game_object(object_id);
    auto* component = object->component<sentwin::scene::ScriptComponent>();
    const auto restored = sentwin::scene::restore_component_snapshot(
        *component, snapshot);
    if (!restored.success)
        return sentwin::editor::EditorCommandResult::failed(
            restored.error, sentwin::editor::EditorCommandError::InvalidProperty);
    scene_->notify_game_object_changed(object_id);
    return sentwin::editor::EditorCommandResult::ok();
}

sentwin::editor::EditorCommandResult EditorLayer::add_component_for_command(
    const GameObjectId& object_id,
    ComponentType component_type,
    sentwin::scene::ComponentSnapshot& created_snapshot) {
    using namespace sentwin::editor;
    if (!scene_)
        return EditorCommandResult::failed(
            "Scene is unavailable", EditorCommandStatus::SceneMismatch);
    if (scene_->is_generated_model_prefab_member(object_id) &&
        (component_type == ComponentType::Model ||
            (component_type == ComponentType::MeshRenderer && scene_->generated_prefab_owns_mesh_renderer(object_id))))
        return EditorCommandResult::failed("The Model Prefab owns the geometry on this node",
            EditorCommandStatus::InvalidProperty);
    auto added = scene_->add_component(object_id, component_type);
    if (!added.success()) return component_mutation_command_result(added);
    GameObject* object = scene_->game_object(object_id);
    Component* component = object ? object->component(component_type) : nullptr;
    std::string capture_error;
    auto captured = component
        ? sentwin::scene::capture_component_snapshot(*component, &capture_error)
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

sentwin::editor::EditorCommandResult EditorLayer::capture_component_for_command(
    const GameObjectId& object_id,
    ComponentType component_type,
    sentwin::scene::ComponentSnapshot& snapshot) const {
    using namespace sentwin::editor;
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
    auto captured = sentwin::scene::capture_component_snapshot(*component, &error);
    if (!captured)
        return EditorCommandResult::failed(
            error.empty() ? "Component snapshot capture failed" : error,
            EditorCommandStatus::InvalidSnapshot);
    snapshot = std::move(*captured);
    return EditorCommandResult::ok();
}

sentwin::editor::EditorCommandResult EditorLayer::remove_component_for_command(
    const GameObjectId& object_id,
    ComponentType component_type) {
    if (!scene_)
        return sentwin::editor::EditorCommandResult::failed(
            "Scene is unavailable",
            sentwin::editor::EditorCommandStatus::SceneMismatch);
    const auto removed = scene_->remove_component(object_id, component_type);
    if (removed.success() && component_type == ComponentType::MeshRenderer)
        scene_->set_generated_prefab_mesh_removed(object_id, true);
    return component_mutation_command_result(removed);
}

sentwin::editor::EditorCommandResult EditorLayer::restore_component_for_command(
    const GameObjectId& object_id,
    const sentwin::scene::ComponentSnapshot& snapshot) {
    if (!scene_)
        return sentwin::editor::EditorCommandResult::failed(
            "Scene is unavailable",
            sentwin::editor::EditorCommandStatus::SceneMismatch);
    const auto type = sentwin::scene::component_type(snapshot);
    if (scene_->is_generated_model_prefab_member(object_id) &&
        (type == ComponentType::Model || (type == ComponentType::MeshRenderer &&
            scene_->generated_prefab_owns_mesh_renderer(object_id) &&
            !std::get<sentwin::scene::MeshRendererSnapshot>(snapshot).embedded_model)))
        return sentwin::editor::EditorCommandResult::failed("The Model Prefab owns the geometry on this node",
            sentwin::editor::EditorCommandStatus::InvalidProperty);
    const auto restored = scene_->restore_component(object_id, snapshot);
    if (restored.success() && type == ComponentType::MeshRenderer) {
        scene_->set_generated_prefab_mesh_removed(object_id, false);
        if (scene_->embedded_model_renderer(object_id)) scene_->resolve_embedded_material_bindings(object_id);
    }
    return component_mutation_command_result(restored);
}

Scene* EditorLayer::scene_for_component_batch() {
    return scene_commands_allowed() ? scene_ : nullptr;
}

Scene* EditorLayer::prefab_apply_scene() {
    return scene_commands_allowed() ? scene_ : nullptr;
}

Scene* EditorLayer::model_animation_scene() {
    return scene_commands_allowed() ? scene_ : nullptr;
}

Scene* EditorLayer::legacy_model_conversion_scene() {
    return scene_commands_allowed() ? scene_ : nullptr;
}

bool EditorLayer::legacy_model_conversion_selected(const GameObjectId& id) const {
    return selection_.size() == 1 && !selection_.model_node() && selection_.primary_id() == id &&
        project_panel_.inspector_source() != InspectorSelectionSource::ProjectAsset;
}

EditorSelection EditorLayer::prepare_legacy_model_owner_selection(const GameObjectId& id) const {
    auto next = selection_;
    if (!legacy_model_conversion_selected(id)) next.select(id);
    return next;
}

void EditorLayer::publish_legacy_model_owner_selection(EditorSelection&& selection) noexcept {
    selection_ = std::move(selection);
    project_panel_.show_game_object_inspector();
}

sentwin::editor::EditorCommandResult EditorLayer::validate_material_reference(
    const GameObjectId& object_id,
    const sentwin::scene::AssetReferenceSlot& slot,
    const sentwin::scene::AssetReferenceValue& value) const {
    using CommandError = sentwin::editor::EditorCommandError;
    if (scene_ == nullptr)
        return sentwin::editor::EditorCommandResult::failed(
            "Scene is unavailable", CommandError::SceneMismatch);
    const bool mesh_slot=slot.component_type==ComponentType::MeshRenderer &&
        slot.property_id==sentwin::scene::ComponentPropertyId::MeshRendererMaterialReference;
    const bool model_slot=slot.component_type==ComponentType::Model &&
        slot.property_id==sentwin::scene::ComponentPropertyId::ModelMaterialReference;
    if ((!mesh_slot&&!model_slot) || slot.slot_index != 0 ||
        slot.asset_type != sentwin::scene::AssetReferenceType::Material)
        return sentwin::editor::EditorCommandResult::failed(
            "Material slot is not supported by the current component layout",
            CommandError::InvalidProperty);
    if (value.uuid == "material:default" || value.uuid == "material:missing")
        return sentwin::editor::EditorCommandResult::failed(
            "The runtime default Material cannot be stored as a user reference",
            CommandError::InvalidProperty);
    const auto result = sentwin::scene::validate_asset_reference(
        *scene_, object_id, slot, value);
    if (result.success)
        return sentwin::editor::EditorCommandResult::ok(result.missing
            ? "Material UUID is unresolved; default Material fallback will be used"
            : std::string{});
    using RefError = sentwin::scene::AssetReferenceError;
    CommandError category = CommandError::InvalidProperty;
    if (result.error_code == RefError::ObjectMissing)
        category = CommandError::TargetMissing;
    else if (result.error_code == RefError::ComponentMissing)
        category = CommandError::ComponentMissing;
    return sentwin::editor::EditorCommandResult::failed(result.error, category);
}

sentwin::editor::EditorCommandResult EditorLayer::write_material_reference(
    const GameObjectId& object_id,
    const sentwin::scene::AssetReferenceSlot& slot,
    const sentwin::scene::AssetReferenceValue& value) {
    if (auto valid = validate_material_reference(object_id, slot, value);
        !valid.success) return valid;
    const auto before = sentwin::scene::read_asset_reference(
        *scene_, object_id, slot);
    if (!before.success || !before.value)
        return sentwin::editor::EditorCommandResult::failed(
            before.error, sentwin::editor::EditorCommandError::TargetMissing);
    const auto write = sentwin::scene::write_asset_reference(
        *scene_, object_id, slot, value);
    if (!write.success)
        return sentwin::editor::EditorCommandResult::failed(
            write.error, sentwin::editor::EditorCommandError::InvalidProperty);
    if (!write.changed) return sentwin::editor::EditorCommandResult::ok();

    bool missing = false;
    const auto refresh=[&](bool* status) {
        if (!slot.embedded_generation.empty()) return scene_->resolve_embedded_material_bindings(object_id, status);
        return slot.component_type==ComponentType::Model ? scene_->resolve_model_material_bindings(object_id,status) :
            scene_->resolve_material_reference_binding(object_id,slot.slot_index,status);
    };
    if (!refresh(&missing)) {
        // Runtime application is synchronous here; preserve transactionality
        // if the target disappeared or the slot became incompatible.
        sentwin::scene::write_asset_reference(
            *scene_, object_id, slot, *before.value);
        refresh(nullptr);
        return sentwin::editor::EditorCommandResult::failed(
            "Material binding could not be refreshed",
            sentwin::editor::EditorCommandError::ComponentMissing);
    }
    SENTWIN_TRACE(
        "SetMaterialReference GameObjectId='{}' Slot={} UUID='{}' Missing={}",
        object_id.value(), slot.slot_index, value.uuid, missing);
    return sentwin::editor::EditorCommandResult::ok(missing
        ? "Material UUID restored as Missing Material; default fallback is active"
        : std::string{});
}

sentwin::editor::EditorCommandResult EditorLayer::validate_mesh_reference(
    const GameObjectId& object_id,
    const sentwin::scene::AssetReferenceSlot& slot,
    const sentwin::scene::AssetReferenceValue& value) const {
    using CommandError = sentwin::editor::EditorCommandError;
    if (!scene_)
        return sentwin::editor::EditorCommandResult::failed(
            "Scene is unavailable", CommandError::SceneMismatch);
    if (slot.component_type != ComponentType::MeshRenderer ||
        slot.property_id != sentwin::scene::ComponentPropertyId::
            MeshRendererMeshReference ||
        slot.slot_index != 0 ||
        slot.asset_type != sentwin::scene::AssetReferenceType::Mesh)
        return sentwin::editor::EditorCommandResult::failed(
            "Mesh slot is not supported by the current component layout",
            CommandError::InvalidProperty);
    const auto result = sentwin::scene::validate_asset_reference(
        *scene_, object_id, slot, value);
    if (result.success)
        return sentwin::editor::EditorCommandResult::ok(result.missing
            ? "Mesh UUID is unresolved; Missing Mesh safe state will be used"
            : std::string{});
    CommandError category = CommandError::InvalidProperty;
    if (result.error_code == sentwin::scene::AssetReferenceError::ObjectMissing)
        category = CommandError::TargetMissing;
    else if (result.error_code ==
             sentwin::scene::AssetReferenceError::ComponentMissing)
        category = CommandError::ComponentMissing;
    return sentwin::editor::EditorCommandResult::failed(result.error, category);
}

sentwin::editor::EditorCommandResult EditorLayer::write_mesh_reference(
    const GameObjectId& object_id,
    const sentwin::scene::AssetReferenceSlot& slot,
    const sentwin::scene::AssetReferenceValue& value) {
    if (auto valid = validate_mesh_reference(object_id, slot, value);
        !valid.success) return valid;
    const auto before = sentwin::scene::read_asset_reference(
        *scene_, object_id, slot);
    if (!before.success || !before.value)
        return sentwin::editor::EditorCommandResult::failed(
            before.error, sentwin::editor::EditorCommandError::TargetMissing);
    const auto write = sentwin::scene::write_asset_reference(
        *scene_, object_id, slot, value);
    if (!write.success)
        return sentwin::editor::EditorCommandResult::failed(
            write.error, sentwin::editor::EditorCommandError::InvalidProperty);
    if (!write.changed) return sentwin::editor::EditorCommandResult::ok();

    const std::uint64_t request_generation =
        scene_->mesh_reference_request_generation(object_id) + 1;
    bool missing = false;
    if (!scene_->resolve_mesh_reference_binding(
            object_id, slot.slot_index, request_generation, &missing)) {
        sentwin::scene::write_asset_reference(
            *scene_, object_id, slot, *before.value);
        scene_->resolve_mesh_reference_binding(
            object_id, slot.slot_index, request_generation + 1, nullptr);
        return sentwin::editor::EditorCommandResult::failed(
            "Mesh binding could not be refreshed",
            sentwin::editor::EditorCommandError::ComponentMissing);
    }
    SENTWIN_TRACE(
        "SetMeshReference GameObjectId='{}' Slot={} UUID='{}' "
        "RequestGeneration={} Missing={}",
        object_id.value(), slot.slot_index, value.uuid,
        request_generation, missing);
    return sentwin::editor::EditorCommandResult::ok(missing
        ? "Mesh UUID restored as Missing Mesh; no stale Mesh is retained"
        : std::string{});
}

sentwin::editor::EditorCommandResult EditorLayer::validate_model_reference(
    const GameObjectId& object_id,
    const sentwin::scene::AssetReferenceSlot& slot,
    const sentwin::scene::AssetReferenceValue& value) const {
    using CommandError = sentwin::editor::EditorCommandError;
    if (!scene_)
        return sentwin::editor::EditorCommandResult::failed(
            "Scene is unavailable", CommandError::SceneMismatch);
    if (slot.component_type != ComponentType::Model ||
        slot.property_id != sentwin::scene::ComponentPropertyId::ModelReference ||
        slot.slot_index != 0 ||
        slot.asset_type != sentwin::scene::AssetReferenceType::Model)
        return sentwin::editor::EditorCommandResult::failed(
            "Model slot is not supported by ModelComponent",
            CommandError::InvalidProperty);
    const auto result = sentwin::scene::validate_asset_reference(
        *scene_, object_id, slot, value);
    if (result.success)
        return sentwin::editor::EditorCommandResult::ok(result.missing
            ? "Model UUID is unresolved; no runtime instance will be created"
            : std::string{});
    CommandError category = CommandError::InvalidProperty;
    if (result.error_code == sentwin::scene::AssetReferenceError::ObjectMissing)
        category = CommandError::TargetMissing;
    else if (result.error_code ==
             sentwin::scene::AssetReferenceError::ComponentMissing)
        category = CommandError::ComponentMissing;
    return sentwin::editor::EditorCommandResult::failed(result.error, category);
}

sentwin::editor::EditorCommandResult EditorLayer::switch_model_reference(
    const GameObjectId& object_id,
    const sentwin::scene::AssetReferenceSlot& slot,
    const sentwin::scene::AssetReferenceValue& value,
    std::uint64_t* request_generation) {
    if (auto valid = validate_model_reference(object_id, slot, value);
        !valid.success) return valid;
    const auto before = sentwin::scene::read_asset_reference(
        *scene_, object_id, slot);
    if (!before.success || !before.value)
        return sentwin::editor::EditorCommandResult::failed(
            before.error, sentwin::editor::EditorCommandError::TargetMissing);
    if (*before.value == value) {
        if (request_generation)
            *request_generation = scene_->model_runtime_generation(object_id);
        return sentwin::editor::EditorCommandResult::ok();
    }
    if (!scene_->detach_model_runtime_for_reference_change(object_id))
        return sentwin::editor::EditorCommandResult::failed(
            "Model runtime could not be detached",
            sentwin::editor::EditorCommandError::ComponentMissing);
    const auto write = sentwin::scene::write_asset_reference(
        *scene_, object_id, slot, value);
    if (!write.success) {
        sentwin::scene::write_asset_reference(
            *scene_, object_id, slot, *before.value);
        scene_->queue_model_reference_runtime(object_id);
        return sentwin::editor::EditorCommandResult::failed(
            write.error, sentwin::editor::EditorCommandError::InvalidProperty);
    }
    const std::uint64_t generation =
        scene_->queue_model_reference_runtime(object_id);
    if (generation == 0) {
        // A failed runtime transition must not leave an unrecorded persistent
        // UUID change behind. Restore by identity and start a fresh request;
        // no prior ModelInstance or cache pointer is retained by the command.
        sentwin::scene::write_asset_reference(
            *scene_, object_id, slot, *before.value);
        scene_->queue_model_reference_runtime(object_id);
        return sentwin::editor::EditorCommandResult::failed(
            "Model runtime request could not be queued",
            sentwin::editor::EditorCommandError::ComponentMissing);
    }
    if (request_generation) *request_generation = generation;
    SENTWIN_TRACE(
        "SetModelReference GameObjectId='{}' Before='{}' After='{}' "
        "RequestGeneration={} RegistryGeneration={}",
        object_id.value(), before.value->uuid, value.uuid, generation,
        scene_->asset_manager().artifact_registry_generation());
    const bool missing = !value.empty() &&
        !scene_->asset_manager().artifact_registry().contains_uuid(value.uuid) &&
        !scene_->asset_manager().asset_registry().contains_uuid(value.uuid);
    return sentwin::editor::EditorCommandResult::ok(missing
        ? "Model UUID restored as Missing Model; no fake runtime instance was created"
        : std::string{});
}

sentwin::editor::EditorCommandResult EditorLayer::restore_game_object(
    const GameObjectSnapshot& snapshot) {
    if (scene_ == nullptr)
        return sentwin::editor::EditorCommandResult::failed("Scene is unavailable");
    std::string error;
    if (!scene_->restore_game_object_snapshot(snapshot, &error))
        return sentwin::editor::EditorCommandResult::failed(std::move(error));
    return sentwin::editor::EditorCommandResult::ok();
}

sentwin::editor::EditorCommandResult EditorLayer::remove_created_game_object(
    const GameObjectId& game_object_id,
    GameObjectSnapshot& removed_snapshot) {
    if (scene_ == nullptr)
        return sentwin::editor::EditorCommandResult::failed("Scene is unavailable");
    auto snapshot = scene_->capture_game_object_subtree(game_object_id);
    if (!snapshot)
        return sentwin::editor::EditorCommandResult::failed(
            "Created GameObject no longer exists");
    if (!scene_->remove_game_object_for_command(game_object_id))
        return sentwin::editor::EditorCommandResult::failed(
            "Cannot remove created GameObject subtree");
    removed_snapshot = std::move(*snapshot);
    return sentwin::editor::EditorCommandResult::ok();
}

bool EditorLayer::game_object_exists(
    const GameObjectId& game_object_id) const {
    return scene_ != nullptr && scene_->game_object(game_object_id) != nullptr;
}

void EditorLayer::select_game_object_after_command(
    const GameObjectId& game_object_id) {
    if (game_object_id.valid() && game_object_exists(game_object_id)) {
        select_game_object(game_object_id);
        hierarchy_panel_.reveal_selection(scene_, selection_);
        const auto* object = scene_->game_object(game_object_id);
        for (std::size_t depth = 0; object && depth <= scene_->game_objects().size(); ++depth) {
            const auto parent = object->parent_id();
            if (!parent.valid()) break;
            hierarchy_panel_.force_open(parent);
            object = scene_->game_object(parent);
        }
    }
    else {
        selection_.clear();
        project_panel_.show_game_object_inspector();
    }
}

std::optional<sentwin::scene::GameObjectSubtreeSnapshot>
EditorLayer::capture_delete_subtree(
    const GameObjectId& root_id, std::string* error) const {
    if (scene_ == nullptr) {
        if (error) *error = "Scene is unavailable";
        return std::nullopt;
    }
    auto snapshot = sentwin::scene::capture_subtree(*scene_, root_id, error);
    if (snapshot) scene_->capture_generated_prefab_links(*snapshot);
    return snapshot;
}

sentwin::editor::EditorCommandResult EditorLayer::delete_scene_subtree(
    const GameObjectId& root_id) {
    if (scene_ == nullptr)
        return sentwin::editor::EditorCommandResult::failed(
            "Scene is unavailable");
    if (!scene_->delete_generated_prefab_subtree(root_id))
        return sentwin::editor::EditorCommandResult::failed(
            "Cannot delete Scene GameObject subtree");
    return sentwin::editor::EditorCommandResult::ok();
}

sentwin::editor::EditorCommandResult EditorLayer::restore_delete_subtree(
    const sentwin::scene::GameObjectSubtreeSnapshot& snapshot,
    const GameObjectId& parent_id,
    std::size_t sibling_index) {
    if (scene_ == nullptr)
        return sentwin::editor::EditorCommandResult::failed(
            "Scene is unavailable");
    if (!scene_->generated_prefab_history_is_current(snapshot.generated_prefab_links))
        return sentwin::editor::EditorCommandResult::failed("Model Prefab has a newer published generation");
    auto result = sentwin::scene::restore_subtree(
        *scene_, snapshot, parent_id, sibling_index);
    if (result.success && !scene_->restore_generated_prefab_links(snapshot.generated_prefab_links)) {
        scene_->remove_game_object_for_command(snapshot.root_id);
        return sentwin::editor::EditorCommandResult::failed("Saved Model Prefab links are no longer valid");
    }
    return result.success
        ? sentwin::editor::EditorCommandResult::ok()
        : sentwin::editor::EditorCommandResult::failed(std::move(result.error));
}

bool EditorLayer::scene_game_object_exists(const GameObjectId& id) const {
    return scene_ != nullptr && scene_->game_object(id) != nullptr;
}

sentwin::editor::DeleteGameObjectSelectionSnapshot
EditorLayer::capture_delete_selection() const {
    sentwin::editor::DeleteGameObjectSelectionSnapshot result;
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
    const sentwin::editor::DeleteGameObjectSelectionSnapshot& snapshot,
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
    hierarchy_panel_.reveal_selection(scene_, selection_);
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
    SENTWIN_TRACE(
        "DeleteGameObjectCommand phase='{}' GameObjectId='{}' "
        "SnapshotBytes={} SubtreeObjects={} ElapsedMs={:.3f}",
        phase, target_id.value(), snapshot_bytes, subtree_objects,
        elapsed_milliseconds);
}

std::optional<sentwin::scene::GameObjectSubtreeSnapshot>
EditorLayer::capture_duplicate_source(
    const GameObjectId& source_id, std::string* error) const {
    if (scene_ == nullptr) {
        if (error) *error = "Scene is unavailable";
        return std::nullopt;
    }
    return sentwin::scene::capture_subtree(*scene_, source_id, error);
}

std::optional<sentwin::scene::ClonedGameObjectSubtreeSnapshot>
EditorLayer::clone_duplicate_source(
    const sentwin::scene::GameObjectSubtreeSnapshot& source,
    std::string* error) const {
    if (scene_ == nullptr) {
        if (error) *error = "Scene is unavailable";
        return std::nullopt;
    }
    return sentwin::scene::clone_subtree_snapshot(*scene_, source, error);
}

sentwin::editor::EditorCommandResult EditorLayer::restore_duplicate_subtree(
    const sentwin::scene::GameObjectSubtreeSnapshot& snapshot,
    const GameObjectId& parent_id, std::size_t sibling_index) {
    if (scene_ == nullptr)
        return sentwin::editor::EditorCommandResult::failed(
            "Scene is unavailable");
    auto result = sentwin::scene::restore_subtree(
        *scene_, snapshot, parent_id, sibling_index);
    return result.success
        ? sentwin::editor::EditorCommandResult::ok()
        : sentwin::editor::EditorCommandResult::failed(
            std::move(result.error),
            sentwin::editor::EditorCommandError::InvalidSnapshot);
}

sentwin::editor::EditorCommandResult EditorLayer::delete_duplicate_subtree(
    const GameObjectId& duplicate_root_id) {
    if (scene_ == nullptr)
        return sentwin::editor::EditorCommandResult::failed(
            "Scene is unavailable");
    if (!scene_->remove_game_object_for_command(duplicate_root_id))
        return sentwin::editor::EditorCommandResult::failed(
            "Duplicated GameObject no longer exists",
            sentwin::editor::EditorCommandError::TargetMissing);
    return sentwin::editor::EditorCommandResult::ok();
}

sentwin::editor::EditorCommandResult EditorLayer::restore_prefab_instance(
    const sentwin::scene::PreparedPrefabInstance& instance) {
    if (!scene_) return sentwin::editor::EditorCommandResult::failed("Scene is unavailable");
    if (!instance.source_prefab.nested_models.empty()) {
        const auto restored = scene_->restore_nested_prefab_instance(instance);
        return restored.success ? sentwin::editor::EditorCommandResult::ok() :
            sentwin::editor::EditorCommandResult::failed(restored.error);
    }
    if (scene_->is_generated_model_prefab_member(instance.snapshot.original_parent_id))
        return sentwin::editor::EditorCommandResult::failed("Unpack the Model Prefab before adding child objects");
    if (const auto* binding = sentwin::scene::model_prefab_binding(instance.source_prefab)) {
        auto& assets = scene_->asset_manager();
        const auto& registry = assets.persistent_artifact_registry();
        const auto* row = registry.find_model_prefab(binding->prefab.uuid);
        if (!row || row->uuid != binding->model.uuid || row->model_generation != binding->generation)
            return sentwin::editor::EditorCommandResult::failed(
                "The source Model Prefab generation is unavailable");
        if (instance.source_prefab.asset_uuid != binding->prefab) {
            using namespace sentwin::assets;
            for (const auto* parent = scene_->game_object(instance.snapshot.original_parent_id);
                parent; parent = scene_->game_object(parent->parent_id()))
                if (scene_->prefab_instance_link(parent->id()))
                    return sentwin::editor::EditorCommandResult::failed("Nested Prefab Variants are unsupported");
            ModelPrefabVariant variant;
            sentwin::scene::PrefabData current;
            std::string error, expected, actual;
            const auto path = model_variant_path(assets.asset_registry(), assets.project_context().assets_root,
                instance.source_prefab.asset_uuid);
            if (!PrefabAssetSerializer::load_variant(path, variant, &error) ||
                !resolve_model_prefab_variant(variant, registry, assets.project_context().artifact_root(), current, &error) ||
                !PrefabAssetSerializer::serialize_to_utf8(current, actual, &error) ||
                !PrefabAssetSerializer::serialize_to_utf8(instance.source_prefab, expected, &error) ||
                actual != expected)
                return sentwin::editor::EditorCommandResult::failed("The Prefab Variant changed since placement. " + error);
        }
    }
    try {
        auto baseline = std::make_shared<sentwin::scene::PrefabData>(instance.source_prefab);
        auto restored = sentwin::scene::restore_subtree(*scene_, instance.snapshot,
            instance.snapshot.original_parent_id, instance.snapshot.original_sibling_index);
        if (!restored.success)
            return sentwin::editor::EditorCommandResult::failed(restored.error,
                sentwin::editor::EditorCommandStatus::InvalidSnapshot);
        if (!scene_->attach_prefab_instance(instance.identity, false,
                std::move(baseline), instance.source_generation))
            throw std::runtime_error("Cannot attach Prefab instance identity");
    } catch (const std::exception& error) {
        if (scene_->game_object(instance.identity.instance_root_id))
            scene_->remove_game_object_for_command(instance.identity.instance_root_id);
        return sentwin::editor::EditorCommandResult::failed(
            error.what(), sentwin::editor::EditorCommandStatus::InvalidSnapshot);
    }
    return sentwin::editor::EditorCommandResult::ok();
}

sentwin::editor::EditorCommandResult EditorLayer::remove_prefab_instance(
    const GameObjectId& root_id) {
    if (!scene_) return sentwin::editor::EditorCommandResult::failed("Scene is unavailable");
    scene_->detach_prefab_instance(root_id);
    if (!scene_->remove_game_object_for_command(root_id))
        return sentwin::editor::EditorCommandResult::failed("Prefab instance is missing",
            sentwin::editor::EditorCommandStatus::TargetMissing);
    if (selection_.primary_id().valid() && !scene_->game_object(selection_.primary_id()))
        selection_.clear();
    return sentwin::editor::EditorCommandResult::ok();
}

bool EditorLayer::prefab_game_object_exists(const GameObjectId& id) const {
    return scene_ && scene_->game_object(id);
}

void EditorLayer::select_prefab_instance(const GameObjectId& root_id) {
    select_game_object(root_id);
}

sentwin::editor::EditorCommandResult EditorLayer::apply_prefab_instance_state(
    const sentwin::scene::GameObjectSubtreeSnapshot& snapshot,
    const sentwin::scene::PrefabInstanceIdentity& identity,
    std::shared_ptr<const sentwin::scene::PrefabData> baseline,
    std::uint64_t generation, bool unpacked) {
    if (!scene_) return sentwin::editor::EditorCommandResult::failed("Scene unavailable");
    if (baseline && !baseline->nested_models.empty())
        return scene_->set_nested_prefab_unpacked(identity, snapshot.generated_prefab_links, unpacked)
            ? sentwin::editor::EditorCommandResult::ok()
            : sentwin::editor::EditorCommandResult::failed("The outer Prefab or one of its occurrences changed");
    if (baseline && sentwin::scene::model_prefab_binding(*baseline))
        return scene_->set_generated_model_prefab_unpacked(identity, std::move(baseline), generation, unpacked,
            &snapshot.generated_prefab_links)
            ? sentwin::editor::EditorCommandResult::ok()
            : sentwin::editor::EditorCommandResult::failed("The Model Prefab association changed");
    if (unpacked) { scene_->detach_prefab_instance(identity.instance_root_id); return sentwin::editor::EditorCommandResult::ok(); }
    if (scene_->game_object(identity.instance_root_id)) {
        scene_->detach_prefab_instance(identity.instance_root_id);
        if (!scene_->remove_game_object_for_command(identity.instance_root_id))
            return sentwin::editor::EditorCommandResult::failed("Cannot replace Prefab instance");
        auto restored=sentwin::scene::restore_subtree(*scene_,snapshot,snapshot.original_parent_id,snapshot.original_sibling_index);
        if(!restored.success)return sentwin::editor::EditorCommandResult::failed(restored.error);
    }
    if(!scene_->attach_prefab_instance(identity,false,std::move(baseline),generation))
        return sentwin::editor::EditorCommandResult::failed("Cannot restore Prefab association");
    select_game_object(identity.instance_root_id);return sentwin::editor::EditorCommandResult::ok();
}

bool EditorLayer::duplicate_game_object_exists(
    const GameObjectId& id) const {
    return scene_ != nullptr && scene_->game_object(id) != nullptr;
}

sentwin::editor::DuplicateGameObjectSelectionSnapshot
EditorLayer::capture_duplicate_selection() const {
    sentwin::editor::DuplicateGameObjectSelectionSnapshot result;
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
    const sentwin::editor::DuplicateGameObjectSelectionSnapshot& previous,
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
    SENTWIN_TRACE(
        "DuplicateGameObjectCommand phase='{}' GameObjectId='{}' "
        "SnapshotBytes={} SubtreeObjects={} ResourceRefs={} ElapsedMs={:.3f}",
        phase, duplicate_root_id.value(), snapshot_bytes, subtree_objects,
        resource_references, elapsed_milliseconds);
}

std::optional<sentwin::scene::GameObjectHierarchyLocation>
EditorLayer::query_reparent_location(const GameObjectId& id) const {
    return scene_ ? scene_->query_hierarchy_location(id) : std::nullopt;
}

std::optional<sentwin::editor::ReparentGameObjectTransformState>
EditorLayer::query_reparent_transform(const GameObjectId& id) const {
    const GameObject* object = scene_ ? scene_->game_object(id) : nullptr;
    if (object == nullptr) return std::nullopt;
    sentwin::editor::ReparentGameObjectTransformState state;
    if (const auto* transform = object->component<TransformComponent>()) {
        state.local = transform->local_transform();
        state.world = transform->world_transform();
        state.local_generation = transform->local_generation();
        state.world_generation = transform->world_generation();
    }
    return state;
}

std::optional<sentwin::scene::GameObjectReparentPlan>
EditorLayer::can_reparent_game_object(
    const sentwin::scene::GameObjectReparentRequest& request) {
    return scene_ ? scene_->can_reparent(request) : std::nullopt;
}

sentwin::editor::EditorCommandResult
EditorLayer::reparent_game_object_for_command(
    const sentwin::scene::GameObjectReparentRequest& request) {
    if (scene_ == nullptr)
        return sentwin::editor::EditorCommandResult::failed("Scene is unavailable");
    const auto result = scene_->reparent_game_object(request);
    if (!result)
        return sentwin::editor::EditorCommandResult::failed(
            "Reparent request is no longer valid",
            sentwin::editor::EditorCommandError::InvalidProperty);
    scene_->notify_game_object_reparented(*result);
    // Moving a selection must not collapse a multi-selection to its last root.
    if (result->target.parent_id.valid())
        hierarchy_panel_.force_open(result->target.parent_id);
    return sentwin::editor::EditorCommandResult::ok();
}

sentwin::editor::EditorCommandResult
EditorLayer::restore_reparent_state_for_command(
    const GameObjectId& id,
    const sentwin::scene::GameObjectHierarchyLocation& location,
    const std::optional<Transform>& local_transform) {
    if (scene_ == nullptr)
        return sentwin::editor::EditorCommandResult::failed("Scene is unavailable");
    GameObject* object = scene_->game_object(id);
    if (object == nullptr ||
        (location.parent_id.valid() &&
         scene_->game_object(location.parent_id) == nullptr)) {
        return sentwin::editor::EditorCommandResult::failed(
            "Reparent object or Parent no longer exists",
            sentwin::editor::EditorCommandError::TargetMissing);
    }
    if (local_transform &&
        object->component<TransformComponent>() == nullptr) {
        return sentwin::editor::EditorCommandResult::failed(
            "Reparent TransformComponent no longer exists",
            sentwin::editor::EditorCommandError::ComponentMissing);
    }
    const auto result = scene_->reparent_game_object({
        id, location.parent_id, location.sibling_index, false});
    if (!result)
        return sentwin::editor::EditorCommandResult::failed(
            "Cannot restore Reparent hierarchy location",
            sentwin::editor::EditorCommandError::InvalidProperty);
    if (local_transform)
        object->component<TransformComponent>()->local_transform() =
            *local_transform;
    scene_->notify_game_object_reparented(*result);
    // Undo/Redo preserve the current stable-ID selection.
    if (location.parent_id.valid())
        hierarchy_panel_.force_open(location.parent_id);
    return sentwin::editor::EditorCommandResult::ok();
}

void EditorLayer::trace_reparent_command(
    const char* phase,
    const GameObjectId& object_id,
    const sentwin::scene::GameObjectHierarchyLocation& before,
    const sentwin::scene::GameObjectHierarchyLocation& after,
    bool keep_world_transform,
    double elapsed_milliseconds) const {
    SENTWIN_TRACE(
        "ReparentGameObjectCommand phase='{}' ObjectId='{}' "
        "BeforeParent='{}' BeforeIndex={} AfterParent='{}' AfterIndex={} "
        "KeepWorld={} ElapsedMs={:.3f}",
        phase, object_id.value(), before.parent_id.value(),
        before.sibling_index, after.parent_id.value(), after.sibling_index,
        keep_world_transform, elapsed_milliseconds);
}


void EditorLayer::undo_editor_command() {
    if (!authoring_edits_allowed() || !command_stack_.can_undo() ||
        edit_session_.active()) return;
    auto context = command_context();
    const auto result = command_stack_.undo(context);
    if (!result.success && !result.reported)
        SENTWIN_ERROR("Undo failed: {}", result.error);
}

void EditorLayer::redo_editor_command() {
    if (!authoring_edits_allowed() || !command_stack_.can_redo() ||
        edit_session_.active()) return;
    auto context = command_context();
    const auto result = command_stack_.redo(context);
    if (!result.success && !result.reported)
        SENTWIN_ERROR("Redo failed: {}", result.error);
}

void EditorLayer::validate_selection() {
    hierarchy_panel_.validate_observation(scene_);
    hierarchy_controller_.validate_selection(scene_, selection_);
}

void EditorLayer::set_scene_texture(ImTextureID texture_id, ImVec2 extent) {
    scene_texture_id_ = texture_id;
    scene_texture_size_ = extent;
}

void EditorLayer::set_game_texture(ImTextureID texture_id, ImVec2 extent) {
    game_texture_id_ = texture_id;
    game_texture_size_ = extent;
}

void EditorLayer::set_input_backend(
    sentwin::input::IPlatformInputBackend* backend) noexcept {
    input_backend_ = backend;
    input_router_.reset();
    routed_input_ = input_router_.last_frame();
}

void EditorLayer::invalidate_runtime_input(
    sentwin::input::RuntimeInputInvalidationReason reason) {
    if (game_view_input_.input_generation != 0)
        ++dropped_expired_input_snapshots_;
    input_router_.invalidate_runtime(reason);
    routed_input_ = input_router_.last_frame();
    game_view_input_ = {};
    ui_pointer_events_.reset();
    ui_keyboard_events_.reset();
    ui_input_fields_.reset();
    if (input_backend_ && input_backend_->text_editing_platform())
        input_backend_->text_editing_platform()->set_text_input_session(0);
    if (scene_) scene_->clear_runtime_ui_input_fields();
    pending_ui_pointer_events_.clear();
    ui_left_button_suppressed_until_release_ = false;
    ui_button_presentation_.clear();
    ui_button_click_counts_.clear();
    if (scene_) scene_->clear_runtime_ui_button_presentation();
    ui_interaction_cache_.invalidate();
    if (input_backend_) {
        (void)input_backend_->set_cursor_locked(false);
        (void)input_backend_->set_editor_mouse_capture(false);
    }
}

void EditorLayer::use_empty_runtime_input_asset(std::string_view reason) {
    sentwin::input::InputActionAsset empty;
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
        sentwin::input::RuntimeInputInvalidationReason::ProjectChanged);
    if (!runtime_input_missing_warning_emitted_) {
        runtime_input_missing_warning_emitted_ = true;
        SENTWIN_WARN("Active Input Action Asset is unavailable; Runtime uses empty input. {}",
            reason);
    }
}

void EditorLayer::request_runtime_input_asset_load(
    const std::string& asset_uuid) {
    if (!scene_ || !runtime_input_asset_loader_ || asset_uuid.empty()) return;
    sentwin::assets::InputActionAssetResult error;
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
    std::vector<sentwin::assets::AssetRegistryEntry> candidates;
    for (const auto& entry : scene_->asset_manager().asset_registry().entries())
        if (entry.type == sentwin::assets::AssetType::InputAction && !entry.missing)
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
            if (published.error == sentwin::assets::InputActionAssetError::AsyncResultExpired) {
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
            sentwin::input::RuntimeInputInvalidationReason::ProjectChanged);
        SENTWIN_TRACE("Input Action Asset published Project={} Asset={} Generation={} Maps={} Actions={} Bindings={}",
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
    sentwin::input::InputRoutingFrameContext context;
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
        const auto* workspace = ImGui::FindWindowByName(sentwin::editor::i18n::window("UI Editor"));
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
    context.runtime_text_uses_super = input_backend_ && input_backend_->text_editing_platform() &&
        input_backend_->text_editing_platform()->shortcut_modifier() == sentwin::input::TextShortcutModifier::Super;
    if (scene_ && ui_input_fields_.focused().valid()) {
        const auto* owner = scene_->game_object(ui_input_fields_.focused());
        const auto* field = owner ? owner->component<UIInputFieldComponent>() : nullptr;
        context.runtime_text_focus = field && field->data().enabled && field->data().interactable &&
            scene_->game_object_active_in_hierarchy(owner->id());
    }
    context.paused = play_mode_controller_.state() ==
        sentwin::editor::EditorPlayState::Paused;
    context.stepping = play_mode_controller_.state() ==
        sentwin::editor::EditorPlayState::Stepping && runtime_step_requested_;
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

void EditorLayer::set_runtime_background_tasks(
    std::vector<sentwin::editor::EditorTaskViewModel> tasks) {
    runtime_background_tasks_ = std::move(tasks);
}

void EditorLayer::set_status_metrics(
    sentwin::editor::EditorStatusMetrics metrics) {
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
        [this](sentwin::editor::preview::AssetPreviewRequest request) {
            if (asset_preview_project_closing_ || (project_lifecycle_ &&
                project_lifecycle_->state() != sentwin::editor::EditorProjectState::Loaded)) {
                sentwin::editor::preview::AssetPreviewQueryResult result;
                result.state = sentwin::editor::preview::AssetPreviewState::Cancelled;
                return result;
            }
            return asset_preview_session_.query(std::move(request));
        }, asset_preview_texture_resolver_, asset_preview_session_.token(),
        [this](sentwin::editor::preview::AssetPreviewRequest request) {
            if (asset_preview_project_closing_ || !asset_preview_session_.service())
                return sentwin::editor::preview::AssetPreviewQueryResult{};
            return asset_preview_session_.service()->peek_cached(request.key);
        },[this](sentwin::editor::preview::AssetPreviewRequest request,uint64_t generation) {
            return !asset_preview_project_closing_ && asset_preview_session_.service() &&
                asset_preview_session_.service()->retry(std::move(request),generation);
        });
}

void EditorLayer::synchronize_asset_preview_session() {
    const bool loaded = !asset_preview_project_closing_ && scene_ &&
        !project_context_.project_uuid.empty() && (!project_lifecycle_ ||
        project_lifecycle_->state() == sentwin::editor::EditorProjectState::Loaded);
    if (!loaded) {
        if (asset_preview_session_.service()) {
            inspector_panel_.hide_asset_preview(asset_preview_session_.service());
            asset_preview_session_.close();
            bind_asset_preview_session();
            SENTWIN_TRACE("AssetPreview application session closed before project systems release");
        }
        return;
    }
    const auto token = project_lifecycle_ ? project_lifecycle_->operation_token() : 1;
    if (!asset_preview_session_.service() ||
        asset_preview_session_.project_uuid() != project_context_.project_uuid ||
        asset_preview_session_.token() != token) {
        inspector_panel_.hide_asset_preview(asset_preview_session_.service());
        asset_preview_session_.open(project_context_.project_uuid, token,
            sentwin::editor::preview::create_project_preview_registry(scene_->asset_manager()));
        bind_asset_preview_session();
        SENTWIN_TRACE("AssetPreview application session opened Project='{}' Token={} Providers=Texture,Material,Model TextureGPU=Connected",
            project_context_.project_uuid, token);
    }
    // Consume CPU results now, but submit GPU work after this frame's UI camera input.
    asset_preview_session_.begin_frame();
    if (asset_preview_session_.frame_count() % 120 == 0) {
        const auto stats = asset_preview_session_.service()->stats();
        SENTWIN_TRACE("AssetPreview CacheHit={} CacheMiss={} CpuBytes={} GpuBytes={} Queued={} InFlight={} Evicted={} ReadyForGpu={} Preparing={} RetainedCpuBytes={} PreparationReservedBytes={} BudgetRejected={} Waiting={} FailedRecordEvictions={} SuppressedAdmissions={}",
            stats.preview_cache_hit, stats.preview_cache_miss, stats.preview_cpu_bytes,
            stats.preview_gpu_bytes, stats.queued, stats.preview_in_flight,
            stats.evicted_entries, stats.ready_for_gpu,stats.preparing,stats.retained_cpu_bytes,stats.preparation_reserved_bytes,stats.budget_rejections,
            stats.waiting,stats.failed_record_evictions,stats.suppressed_admissions);
        SENTWIN_TRACE("AssetPreview DemandConsumers={} DemandKeys={} Deadlines={} Expired={} DeadlineVisits={} QueueBytes={} CpuPreparingBytes={} CompletionBytes={} WaitingBytes={} GpuWork={} GpuBytes={} NoConsumerCpu={} NoConsumerGpu={} CancelQueue={} CancelCpu={} CancelGpu={} StaleResults={} Preparations={} RepeatPrepare={} FullValidations={} RepeatValidation={}",
            stats.effective_consumers,stats.demand_keys,stats.demand_deadlines,stats.demand_expirations,stats.demand_deadline_visits,
            stats.queued_bytes,stats.preparing_bytes,stats.cpu_completion_bytes,stats.waiting_bytes,stats.gpu_work_items,stats.gpu_in_flight_bytes,
            stats.no_consumer_workers,stats.no_consumer_gpu_work,stats.cancellation_stages[0],stats.cancellation_stages[1],stats.cancellation_stages[2],
            stats.stale_results,stats.preparation_starts,stats.repeated_preparations,stats.full_geometry_validations,stats.repeated_full_validations);
        SENTWIN_TRACE("AssetPreview CancelNoConsumers={} CancelSuperseded={} CancelInvalidated={} CancelProjectClose={} CancelShutdown={}",
            stats.cancellations[0],stats.cancellations[1],stats.cancellations[2],stats.cancellations[3],stats.cancellations[4]);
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
        SENTWIN_TRACE(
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
        SENTWIN_TRACE(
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
    // Published Manifest/lifecycle reconciliation is independent of panel visibility.
    if(script_inspector_.refresh(project_panel_.script_compilation_snapshot(),project_context_.project_uuid)&&
        edit_session_.active()&&edit_session_.descriptor().component_type==ComponentType::Script&&
        edit_session_.descriptor().source==sentwin::editor::EditorEditSource::Inspector) {
        auto context=command_context();const auto cancelled=edit_session_.cancel(context);
        if(!cancelled.success)SENTWIN_TRACE("Expired Script edit cancellation: {}",cancelled.error);
    }
    const auto playback_action = draw_main_menu_bar();
    draw_new_scene_dialog();
    draw_unsaved_scene_dialog();
    if(project_panel_.draw_material_close_prompt()&&request_close())close_confirmed_=true;
    draw_dockspace();
    handle_playback_toolbar_action(playback_action);
    { sentwin::core::diagnostics::DetailScope scope(sentwin::core::diagnostics::Stage::UiEditor); draw_ui_editor(); }
    { sentwin::core::diagnostics::DetailScope scope(sentwin::core::diagnostics::Stage::Viewports); draw_viewport(); draw_game_view(); }
    refresh_input_routing();
    { sentwin::core::diagnostics::DetailScope scope(sentwin::core::diagnostics::Stage::Hierarchy); draw_hierarchy(); }
    { sentwin::core::diagnostics::DetailScope scope(sentwin::core::diagnostics::Stage::Inspector); draw_inspector(); }
    { sentwin::core::diagnostics::DetailScope scope(sentwin::core::diagnostics::Stage::Project); draw_project(); }
    commit_model_instance_drop();
    { sentwin::core::diagnostics::DetailScope scope(sentwin::core::diagnostics::Stage::OtherPanels);
      draw_input_actions_editor(); draw_build_settings(); }
    if(auto* service=asset_preview_session_.service();service && asset_preview_gpu_consumer_)
        for(auto& result:service->take_ready_for_gpu(64))asset_preview_gpu_consumer_(std::move(result));
    { sentwin::core::diagnostics::DetailScope scope(sentwin::core::diagnostics::Stage::Console); draw_console(); }
    { sentwin::core::diagnostics::DetailScope scope(sentwin::core::diagnostics::Stage::OtherPanels); draw_project_diagnostics(); }
    { sentwin::core::diagnostics::DetailScope scope(sentwin::core::diagnostics::Stage::OtherPanels); profiler_panel_.draw(); }
    sentwin::core::diagnostics::DetailScope task_scope(sentwin::core::diagnostics::Stage::BackgroundTasks);
    const auto live_tasks = background_tasks();
    task_history_.update(live_tasks);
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
    sentwin::editor::EditorBackgroundTasksPanel::OpenLogCallback open_script;
    for (const auto& diagnostic : project_panel_.script_compile_diagnostics()) {
        if (diagnostic.path.empty() && diagnostic.asset_uuid.empty()) continue;
        open_script = [this, diagnostic]() {
            const auto result = project_panel_.open_script_source(diagnostic.asset_uuid, diagnostic.path);
            if (!result.success) SENTWIN_WARN("Cannot open script source: {}", result.message);
        };
        if (diagnostic.severity != "Warning") break;
    }
    background_tasks_panel_.draw_status_bar(
        live_tasks, tasks, status_metrics_, task_history_.recent_error(),
        &background_tasks_open_, script_feedback,
        [this]() { console_.reveal_script_errors(); }, open_script);
}

bool EditorLayer::update_play_runtime(float delta_time) {
    using namespace sentwin::editor;
    // false permits the renderer's ordinary Scene::update fallback. Runtime
    // ownership includes failed/suppressed frames, not just successful ticks.
    if (play_mode_controller_.is_editing()) return false;
    if (!scene_ || !runtime_behavior_world_ || !physics_runtime_session_ || !physics_scene_bridge_ ||
        !runtime_behavior_world_->initialized()) return true;

    const EditorPlayState state = play_mode_controller_.state();
    if (state == EditorPlayState::Paused ||
        state == EditorPlayState::ExitingPlay ||
        state == EditorPlayState::RestoreFailed) return true;
    if (state != EditorPlayState::Playing &&
        state != EditorPlayState::Stepping) return true;
    if (state == EditorPlayState::Stepping && !runtime_step_requested_)
        return true;

    sentwin::physics::PhysicsScriptAccess physics_access(*scene_, *physics_runtime_session_);
    runtime_behavior_world_->set_physics_provider(&physics_access);
    sentwin::runtime::SceneCameraQuery camera_query(*scene_,
        {project_context_.project_uuid, play_identities_.scene_identity(),
            play_identities_.play_session_generation(), play_identities_.runtime_epoch()},
        {game_query_extent_.x,game_query_extent_.y}, game_query_ready_ && game_texture_id_ != ImTextureID_Invalid &&
            game_view_visible_ && game_image_extent_.x == game_query_extent_.x && game_image_extent_.y == game_query_extent_.y);
    runtime_behavior_world_->set_camera_query(&camera_query);
    struct PhysicsProviderReset {
        sentwin::runtime::RuntimeBehaviorWorld& world;
        ~PhysicsProviderReset() { world.set_physics_provider(nullptr); world.set_camera_query(nullptr); }
    } physics_provider_reset{*runtime_behavior_world_};

    if (physics_scene_bridge_)
        physics_scene_bridge_->restore_authoritative_render_pose(*scene_);

    runtime_behavior_world_->set_error_pause_enabled(
        console_.error_pause_enabled());

    const float fixed_delta = runtime_fixed_clock_.fixed_delta();
    const auto play = play_identities_.play_session_generation();
    const auto epoch = play_identities_.runtime_epoch();
    auto check = [](const sentwin::runtime::RuntimeBehaviorWorldResult& result,
                    const char* phase) {
        if (!result.success())
            SENTWIN_ERROR("Runtime Behavior {} failed: {}", phase,
                result.diagnostic);
        return result.success();
    };
    if (!check(runtime_behavior_world_->begin_frame(
            *scene_, runtime_behavior_registry_, play, epoch), "BeginFrame"))
        return true;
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
            SENTWIN_TRACE("Physics fixed-step backlog dropped {:.6f}s over 120 frames",
                physics_dropped_trace_seconds_);
        if (physics_runtime_session_ && physics_runtime_session_->world().status() ==
                sentwin::physics::PhysicsWorldStatus::Ready) {
            const auto counts = physics_runtime_session_->world().debug_counters();
            SENTWIN_TRACE("PhysicsBodyCount={} StaticBody={} DynamicBody={} "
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
        const auto physics_step = physics_scene_bridge_->advance_fixed_step(
            *scene_, *physics_runtime_session_, fixed_delta, true);
        if (physics_step.phase != sentwin::physics::PhysicsSceneStepPhase::Reconcile)
            physics_step_milliseconds_ = physics_step.simulation_milliseconds;
        if (!physics_step.success()) {
            const char* phase = physics_step.phase == sentwin::physics::PhysicsSceneStepPhase::Reconcile
                ? "Scene sync" : physics_step.phase == sentwin::physics::PhysicsSceneStepPhase::Simulation
                    ? "fixed step" : "pose write-back";
            SENTWIN_ERROR("Runtime Physics {} failed: {}", phase, physics_step.result.diagnostic);
            return true;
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
        ui_input_fields_.blur();
        if (input_backend_ && input_backend_->text_editing_platform())
            input_backend_->text_editing_platform()->set_text_input_session(0);
        if (scene_) scene_->blur_runtime_ui_input_fields();
        ui_pointer_events_.reset();
        pending_ui_pointer_events_.clear();
        ui_button_presentation_.clear();
        if (scene_) scene_->clear_runtime_ui_button_presentation();
        runtime_fixed_clock_.reset();
        if (physics_scene_bridge_)
            physics_scene_bridge_->restore_authoritative_render_pose(*scene_);
        SENTWIN_TRACE("Runtime Error Pause entered after safe frame boundary");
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
    combine(scene_->display_settings().exposure_ev);
    combine(static_cast<std::uint32_t>(scene_->display_settings().tone_mapping));
    const auto& environment=scene_->display_settings().environment;
    combine(environment.environment_uuid);combine(environment.intensity);combine(environment.rotation_degrees);combine(static_cast<uint32_t>(environment.background));
    combine(environment.procedural_sky_lighting);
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
        SENTWIN_TRACE(
            "Runtime-derived mutation ignored by SceneRevisionState Reason='{}'",
            reason ? reason : "Unknown");
        return;
    }
    if (scene_ == nullptr) return;
    const auto before = scene_revision_.current_state_id();
    const auto after = scene_revision_.record_external_mutation();
    command_stack_.break_merge_chain();
    const auto scope = current_command_scope();
    SENTWIN_TRACE(
        "Scene external mutation Reason='{}' ProjectUuid='{}' "
        "SceneIdentity='{}' SceneGeneration={} BeforeStateId={} "
        "AfterStateId={}",
        reason ? reason : "Unspecified", scope.project_uuid,
        scope.scene_identity, scope.scene_generation, before, after);
}

void EditorLayer::remember_current_scene() {
    if (scene_document_.path().empty()) return;
    std::string error;
    if (!sentwin::editor::EditorSceneSession::update_current_scene(
            project_context_, scene_document_.path(), error)) {
        SENTWIN_WARN(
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
    if (!sentwin::editor::EditorSceneSession::clear_from(
            project_context_.editor_session_path(), session_error)) {
        SENTWIN_WARN("Cannot clear last Scene session: {}", session_error);
    }
    SENTWIN_WARN(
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
        SENTWIN_INFO(
            "Current Scene path synchronized after Project move: '{}'",
            scene_document_.path().string());
    } else if (event.type == ProjectAssetEventType::Deleted &&
               scene_document_.apply_delete(event.path)) {
        record_external_scene_mutation("CurrentSceneSourceDeleted");
        std::string session_error;
        sentwin::editor::EditorSceneSession::clear_from(
            project_context_.editor_session_path(), session_error);
        SENTWIN_WARN(
            "Current Scene file was removed: '{}'; in-memory Scene was "
            "preserved as Unsaved",
            event.path.string());
    }
}

bool EditorLayer::request_close() {
    if(!project_panel_.request_material_close())return false;
    if (input_actions_editor_.dirty()) {
        input_actions_close_requested_ = true;
        input_actions_editor_open_ = true;
        input_actions_close_for_editor_ = true;
        return false;
    }
    if (project_lifecycle_ != nullptr) {
        std::string error;
        if (!project_lifecycle_->begin_close(&error)) {
            SENTWIN_ERROR("Cannot begin Project close: {}", error);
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
    hierarchy_panel_.prepare_close();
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
    invalidate_runtime_input(sentwin::input::RuntimeInputInvalidationReason::ProjectChanged);
    if (runtime_input_asset_loader_)
        runtime_input_asset_loader_->invalidate_project();
    runtime_input_asset_uuid_.clear();
    runtime_input_asset_path_.clear();
    if (project_lifecycle_) project_lifecycle_->begin_script_close();
    project_diagnostics_panel_.reset_project();
    project_diagnostics_status_.clear();
    project_panel_.begin_project_close();
    inspector_panel_.hide_asset_preview(asset_preview_session_.service());
    asset_preview_project_closing_ = true;
    asset_preview_session_.close();
    bind_asset_preview_session();
    if (play_mode_controller_.is_playing())
        (void)begin_stop_play_mode();
    if (play_mode_controller_.state() ==
        sentwin::editor::EditorPlayState::ExitingPlay)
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
            SENTWIN_TRACE(
                "EditSession cancellation during Project close failed: {}",
                result.error);
    }
    cancel_active_component_property_transaction();
    scene_load_requests_.invalidate();
    if (pending_scene_load_) pending_scene_load_->diagnostics.cancel_requested();
    pending_scene_load_.reset();
    command_stack_.clear();
    command_stack_.invalidate_command_scope();
    pending_scene_restore_notification_.reset();
    const std::size_t released_play_snapshot_bytes =
        play_session_snapshot_
            ? sentwin::scene::estimate_snapshot_bytes(
                  play_session_snapshot_->authoring_scene)
            : 0;
    play_session_snapshot_.reset();
    SENTWIN_TRACE(
        "Editor Project close Play cleanup State='{}' "
        "ReleasedSnapshotBytes={} SceneLoadGeneration={}",
        sentwin::editor::EditorPlayModeController::state_name(
            play_mode_controller_.state()),
        released_play_snapshot_bytes, scene_load_requests_.generation());
    if (project_lifecycle_) {
        const auto released = project_lifecycle_->release_script_services();
        project_panel_.detach_script_compilation_service_after_close(
            released.success, released.diagnostic);
        if (!released.success)
            SENTWIN_ERROR(
                "Project Script shutdown retained safe state: {}",
                released.diagnostic);
    }
}

void EditorLayer::process_scene_shortcuts() {
    if (!authoring_edits_allowed()) return;
    const auto& editor_input = routed_input_.editor;
    const bool control =
        editor_input.key_down(sentwin::input::SenTwinKey::LeftControl) ||
        editor_input.key_down(sentwin::input::SenTwinKey::RightControl);
    const bool shift =
        editor_input.key_down(sentwin::input::SenTwinKey::LeftShift) ||
        editor_input.key_down(sentwin::input::SenTwinKey::RightShift);
    const auto pressed = [&editor_input](sentwin::input::SenTwinKey key) {
        return editor_input.key_phase(key) == sentwin::input::InputButtonPhase::Pressed;
    };
    if (input_actions_editor_focused_) {
        if (control && pressed(sentwin::input::SenTwinKey::S) &&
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
        !sentwin::editor::should_route_scene_shortcuts(
            control, false, text_session_active,
            inspector_panel_.add_popup_open())) return;

    if (pressed(sentwin::input::SenTwinKey::Z)) {
        if(project_panel_.inspector_source()==InspectorSelectionSource::ProjectAsset && inspector_panel_.material_shortcuts_blocked())return;
        if (shift)
            redo_editor_command();
        else
            undo_editor_command();
        return;
    }
    if (pressed(sentwin::input::SenTwinKey::Y)) {
        if(project_panel_.inspector_source()==InspectorSelectionSource::ProjectAsset && inspector_panel_.material_shortcuts_blocked())return;
        redo_editor_command();
        return;
    }

    if (pressed(sentwin::input::SenTwinKey::N)) {
        request_new_scene();
        return;
    }
    if (pressed(sentwin::input::SenTwinKey::O)) {
        open_scene_dialog();
        return;
    }
    if (pressed(sentwin::input::SenTwinKey::S)) {
        if (shift)
            save_scene_as();
        else
            save_current_scene();
    }
}

bool EditorLayer::start_player_build(bool run_after_build) {
#ifndef _WIN32
    SENTWIN_ERROR("Player export is not available in the Linux Editor yet. Use Play to run the project in the Editor.");
    return false;
#endif
    namespace fs = std::filesystem;
    if (!scene_ || !project_context_.valid() || !build_settings_model_.loaded() ||
        !authoring_edits_allowed() || player_build_.active()) return false;
    if(project_panel_.has_pending_material_changes()) {
        const auto* reason="Player Build is blocked by unsaved Material changes. Save them or reload/discard the drafts first.";
        build_settings_model_.set_error({sentwin::core::BuildSettingsError::InvalidData,sentwin::editor::i18n::text(reason)});
        SENTWIN_WARN("{}",reason);
        return false;
    }
    const auto output = sentwin::core::path_from_utf8(player_build_output_path_.data());
    if (!output.is_absolute()) {
        SENTWIN_ERROR("Player Build requires an absolute output directory.");
        return false;
    }
    // Only installed Player inputs are used. Never infer resources from the
    // current directory or copy the Project tree on the UI thread.
    const auto install = editor_context_.installation_root;
    const auto config = install.filename();
    const auto sibling = install.parent_path() / "Player" / config;
    const auto direct = install / "Player";
    const auto player_root = fs::is_regular_file(sibling / "SenTwinPlayer.exe") ? sibling : direct;
    if (!fs::is_regular_file(player_root / "SenTwinPlayer.exe")) {
        SENTWIN_ERROR("Player Build cannot find an installed SenTwinPlayer beside this Editor. Build or install SenTwinPlayer first.");
        return false;
    }
    sentwin::build::PlayerBuildRequest request;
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
    data.script_compile_pending = compile_state == sentwin::editor::ScriptCompileJobState::Queued ||
        compile_state == sentwin::editor::ScriptCompileJobState::CollectingSources ||
        compile_state == sentwin::editor::ScriptCompileJobState::Compiling ||
        compile_state == sentwin::editor::ScriptCompileJobState::Publishing;
    data.output_directory = output;
    data.editor_installation_root = install;
    data.hub_installation_root = install.parent_path() / "Hub";
    data.runtime_input_roots.push_back(player_root);
    const auto data_root = player_root / "Data";
    for (const auto* name : {"mesh.vert.spv", "mesh.frag.spv", "mesh_point_shadow.frag.spv", "procedural_sky.vert.spv",
            "procedural_sky.frag.spv", "grid.vert.spv", "grid.frag.spv", "view_display.frag.spv",
            "runtime_ui_rect.vert.spv", "runtime_ui_rect.frag.spv",
            "runtime_ui_world.vert.spv",
            "runtime_ui_text.vert.spv", "runtime_ui_text.frag.spv",
            "runtime_ui_texture.vert.spv", "runtime_ui_texture.frag.spv",
            "shadow_depth.vert.spv", "spot_shadow_depth.vert.spv", "spot_shadow_depth.frag.spv", "hiz_build.comp.spv", "occlusion_cull.comp.spv",
            "player_present.vert.spv", "player_present.frag.spv",
            "selection_mask.vert.spv", "selection_mask.frag.spv", "selection_outline.frag.spv"})
        data.runtime_files.push_back({data_root / "Shaders" / name, fs::path("Shaders") / name});
    data.runtime_files.push_back({data_root / "Fonts" / "Inter-Regular.otf", "Fonts/Inter-Regular.otf"});
    data.runtime_files.push_back({data_root / "Fonts" / "SourceHanSansSC-Medium.otf", "Fonts/SourceHanSansSC-Medium.otf"});
    data.runtime_files.push_back({data_root / "Licenses" / "SourceHanSans-OFL.txt", "Licenses/SourceHanSans-OFL.txt"});
    for (const auto* name : {"Inter-OFL.txt", "dotnet-LICENSE.txt", "dotnet-ThirdPartyNotices.txt",
            "glfw3.txt", "spdlog.txt", "fmt.txt", "vulkan-loader.txt", "Jolt-MIT.txt"})
        data.runtime_files.push_back({data_root / "Licenses" / name, fs::path("Licenses") / name});
    request.player_file_roots.push_back(player_root);
    for (const auto* name : {"SenTwinPlayer.exe", "glfw3.dll", "vulkan-1.dll", "nethost.dll",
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
        for (const auto* name : {"SenTwin.ScriptCore.dll", "SenTwin.ScriptHost.dll",
                "SenTwin.ScriptHost.runtimeconfig.json"})
            data.runtime_files.push_back({managed / name, fs::path("Managed") / name});
        if (fs::is_regular_file(managed / "SenTwin.ScriptHost.deps.json"))
            data.runtime_files.push_back({managed / "SenTwin.ScriptHost.deps.json",
                "Managed/SenTwin.ScriptHost.deps.json"});
        const auto installed_runtime_version = editor_context_.hostfxr_path.parent_path().filename();
        data.dotnet_runtime_version = sentwin::core::path_to_utf8(installed_runtime_version);
        request.runtime_directories.push_back({dotnet / "host" / "fxr" / installed_runtime_version,
            fs::path("DotNet/host/fxr") / installed_runtime_version});
        request.runtime_directories.push_back({dotnet / "shared" / "Microsoft.NETCore.App" / installed_runtime_version,
            fs::path("DotNet/shared/Microsoft.NETCore.App") / installed_runtime_version});
        for (const auto& entry : dependencies.asset_registry.entries())
            if (entry.type == sentwin::assets::AssetType::CSharpScript && !entry.missing) {
                const auto assembly_uuid = "script-assembly:" + project_context_.project_uuid;
                dependencies.script_assembly_dependencies.emplace(entry.handle.uuid, assembly_uuid);
                dependencies.published_script_assemblies[assembly_uuid] =
                    data.scripts.assembly_path.filename();
            }
    }
    if (!player_build_.start(std::move(request), run_after_build)) {
        SENTWIN_ERROR("Player Build is already running or its previous result is still settling.");
        return false;
    }
    build_settings_model_.set_error({});
    SENTWIN_INFO("Player Build started for Project '{}'.", project_context_.project_name);
    return true;
}

bool EditorLayer::launch_built_player(const std::filesystem::path& output_directory) {
    // The worker has verified every Manifest file and native input checksum
    // before atomic publication. Do not hash a multi-gigabyte package on UI.
    if (!std::filesystem::is_regular_file(output_directory / "SenTwinPlayer.exe")) {
        SENTWIN_ERROR("Build & Run rejected: published SenTwinPlayer.exe is missing.");
        return false;
    }
#ifdef _WIN32
    const auto executable = output_directory / "SenTwinPlayer.exe";
    std::wstring command = L"\"" + executable.wstring() + L"\" --build-output \"" + output_directory.wstring() + L"\"";
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, FALSE,
            0, nullptr, output_directory.c_str(), &startup, &process)) {
        SENTWIN_ERROR("Build succeeded, but SenTwinPlayer could not start (Windows error {}).", GetLastError());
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
    if (!completed || completed->result.status == sentwin::build::PlayerBuildStatus::AsyncResultExpired) return;
    const auto& result = completed->result;
    if (result.success()) {
        SENTWIN_INFO("Player Build completed: '{}'", sentwin::core::path_to_utf8(result.output_directory));
        if (completed->run_requested) (void)launch_built_player(result.output_directory);
    } else if (result.status == sentwin::build::PlayerBuildStatus::Cancelled) {
        SENTWIN_INFO("Player Build cancelled.");
    } else {
        SENTWIN_ERROR("Player Build failed at {}: {}", sentwin::editor::player_build_stage_name(result.failure_stage), result.message);
        SENTWIN_TRACE("Player Build failure: Project='{}' Generation={} Path='{}' Detail='{}'",
            result.project_uuid, result.build_generation, sentwin::core::path_to_utf8(result.error_path), result.message);
    }
}

void EditorLayer::draw_build_settings() {
    if (!build_settings_open_ || !scene_) return;
    if (project_lifecycle_ && project_lifecycle_->state() !=
            sentwin::editor::EditorProjectState::Loaded) {
        build_settings_open_ = false;
        build_settings_model_.project_closed();
        return;
    }
    auto& assets = scene_->asset_manager();
    if (build_settings_model_.refresh_required())
        build_settings_model_.refresh(assets.asset_registry());
    const auto request = sentwin::editor::draw_build_settings_panel(
        build_settings_model_, player_build_, player_build_output_path_,
        build_settings_open_, authoring_edits_allowed());
    if (request == sentwin::editor::BuildSettingsPanelRequest::Reload) {
        build_settings_model_.open(project_context_, assets.asset_registry());
    } else if (request == sentwin::editor::BuildSettingsPanelRequest::AddOpenScene &&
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
                build_settings_model_.set_error({sentwin::core::BuildSettingsError::SceneMissing,
                    "Cannot register the saved open Scene: " + error});
                return;
            }
        }
        build_settings_model_.add_open_scene(scene_document_.path(), assets.asset_registry());
    } else if (request == sentwin::editor::BuildSettingsPanelRequest::Build) {
        (void)start_player_build(false);
    } else if (request == sentwin::editor::BuildSettingsPanelRequest::BuildAndRun) {
        (void)start_player_build(true);
    } else if (request == sentwin::editor::BuildSettingsPanelRequest::CancelBuild) {
        player_build_.cancel();
    }
}

sentwin::editor::PlaybackToolbarAction EditorLayer::draw_main_menu_bar() {
    namespace ui = sentwin::editor::i18n;
    using sentwin::editor::PlaybackToolbarAction;
    if (!ImGui::BeginMainMenuBar()) return PlaybackToolbarAction::None;

    const auto draw_menus = [&] {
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
                        sentwin::editor::EditorProjectState::Loaded))) {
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
                    !edit_session_.active())) {
                undo_editor_command();
            }
            if (ImGui::MenuItem(
                    redo_label.c_str(), "Ctrl+Y", false,
                    authoring_edits_allowed() && command_stack_.can_redo() &&
                    !edit_session_.active())) {
                redo_editor_command();
            }
            ImGui::Separator();
            if (ImGui::MenuItem(
                    ui::text("Duplicate"), "Ctrl+D", false,
                    authoring_edits_allowed() && scene_ != nullptr &&
                    selection_.size()==1 && hierarchy_controller_.can_delete(scene_, selection_))) {
                auto context = command_context();
                const auto result = hierarchy_controller_.duplicate(
                    *scene_, selection_, command_stack_, context, selection_.primary_id());
                if (!result.success && !result.reported) SENTWIN_WARN("Duplicate failed: {}", result.error);
            }
            ImGui::EndMenu();
        }

        if (ImGui::BeginMenu(ui::text("View"))) {
            namespace fd = sentwin::core::diagnostics;
            bool capture = fd::capture_enabled.load(), details = fd::detailed_capture_enabled.load();
            ImGui::MenuItem(ui::text("Profiler"),nullptr,&profiler_panel_.session.open);
            if (ImGui::MenuItem(ui::text("CPU diagnostics"), nullptr, &capture)) profiler_panel_.session.sampling(capture, details);
            if (ImGui::MenuItem(ui::text("Detailed CPU and task events"), nullptr, &details, capture)) profiler_panel_.session.sampling(capture, details);
            if (ImGui::MenuItem(ui::text("Export sample"), nullptr, false, profiler_panel_.session.export_status!=sentwin::editor::ProfilerExportStatus::Writing))profiler_panel_.session.export_once();
            ImGui::Separator();
            ImGui::MenuItem(ui::text("Viewport"));
            ImGui::MenuItem(ui::text("Coordinate Query Diagnostics"), nullptr, &coordinate_diagnostics_enabled_);
            ImGui::MenuItem(ui::text("Hierarchy"));
            ImGui::MenuItem(ui::text("Inspector"));
            ImGui::MenuItem(ui::text("Console"));
            ImGui::MenuItem(
                ui::text("Background Tasks"), nullptr, &background_tasks_open_);
            if (ImGui::MenuItem(ui::text("Project Diagnostics"), nullptr,
                    project_diagnostics_panel_.is_open()))
                project_diagnostics_panel_.set_open(!project_diagnostics_panel_.is_open());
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

    };

    const float center_space = ImGui::GetWindowWidth() * 0.5f -
        (ImGui::GetCursorScreenPos().x - ImGui::GetWindowPos().x);
    float menu_width = 0.0f;
    for (const char* label : {"File", "Edit", "View", "Window", "Language"}) {
        menu_width += ImGui::CalcTextSize(ui::text(label)).x + ImGui::GetStyle().ItemSpacing.x * 2.0f;
    }
    if (menu_width + sentwin::editor::playback_menu_controls_width() * 0.5f <= center_space) {
        draw_menus();
    } else if (ImGui::BeginMenu(ui::text("Menu"))) {
        draw_menus();
        ImGui::EndMenu();
    }
    const auto action = sentwin::editor::draw_menu_bar_playback(play_mode_controller_.state(), scene_ != nullptr);
    ImGui::EndMainMenuBar();
    return action;
}

std::vector<sentwin::editor::EditorTaskViewModel>
EditorLayer::background_tasks() const {
    std::vector<sentwin::editor::EditorTaskViewModel> result =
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
#elif defined(__linux__)
    std::string shell_error;
    if (!sentwin::platform::linux_desktop::open(target, &shell_error))
        SENTWIN_ERROR("Cannot open trace log: {}", shell_error);
#else
    SENTWIN_INFO("Full trace log: '{}'", target.string());
#endif
}

void EditorLayer::open_project_directory(
    const std::filesystem::path& path) const {
    std::error_code error;
    if (!std::filesystem::is_directory(path, error)) {
        SENTWIN_ERROR("Cannot open project directory '{}': directory is unavailable",
            path.string());
        return;
    }
#ifdef _WIN32
    const auto result = reinterpret_cast<intptr_t>(ShellExecuteW(
        nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
    if (result <= 32)
        SENTWIN_ERROR("Cannot open project directory '{}': shell error {}",
            path.string(), result);
#elif defined(__linux__)
    std::string shell_error;
    if (!sentwin::platform::linux_desktop::open(path, &shell_error))
        SENTWIN_ERROR("Cannot open project directory '{}': {}", path.string(), shell_error);
#else
    SENTWIN_INFO("Project directory: '{}'", path.string());
#endif
}

void EditorLayer::setup_default_dock_layout(unsigned int dockspace_id) {
    ImGui::DockBuilderRemoveNode(dockspace_id);
    ImGui::DockBuilderAddNode(dockspace_id, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dockspace_id, ImGui::GetMainViewport()->WorkSize);

    ImGuiID center_id = dockspace_id;
    using namespace sentwin::editor::scene_view;
    ImGuiID right_id = ImGui::DockBuilderSplitNode(center_id, ImGuiDir_Right, inspector_fraction, nullptr, &center_id);
    ImGuiID bottom_id = ImGui::DockBuilderSplitNode(center_id, ImGuiDir_Down, project_fraction, nullptr, &center_id);
    ImGuiID left_id = ImGui::DockBuilderSplitNode(center_id, ImGuiDir_Left, hierarchy_fraction, nullptr, &center_id);

    ImGui::DockBuilderDockWindow(sentwin::editor::i18n::window("Hierarchy"), left_id);
    ImGui::DockBuilderDockWindow(sentwin::editor::i18n::window("Inspector"), right_id);
    ImGui::DockBuilderDockWindow(sentwin::editor::i18n::window("Scene"), center_id);
    ImGui::DockBuilderDockWindow(sentwin::editor::i18n::window("Game"), center_id);
    ImGui::DockBuilderDockWindow(sentwin::editor::i18n::window("UI Editor"), center_id);
    ImGui::DockBuilderDockWindow(sentwin::editor::i18n::window("Project"), bottom_id);
    ImGui::DockBuilderDockWindow(sentwin::editor::i18n::window("Console"), bottom_id);
    ImGui::DockBuilderFinish(dockspace_id);
}

void EditorLayer::draw_dockspace() {
    ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(ImVec2(
        viewport->WorkSize.x,
        std::max(1.0f, viewport->WorkSize.y - EditorTheme::metrics().status_bar_height)));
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

    ImGuiID dockspace_id = ImGui::GetID("SenTwinEditorDockSpace");
    ImGui::DockSpace(dockspace_id, ImVec2(0.0f, 0.0f));

    if (!dock_layout_initialized_) {
        setup_default_dock_layout(dockspace_id);
        dock_layout_initialized_ = true;
    }

    ImGui::End();
}

void EditorLayer::handle_playback_toolbar_action(sentwin::editor::PlaybackToolbarAction action) {
    using sentwin::editor::PlaybackToolbarAction;
    if (action == PlaybackToolbarAction::TogglePlay) {
        if (!play_mode_active_)
            (void)enter_play_mode();
        else
            (void)begin_stop_play_mode();
    }
    if (action == PlaybackToolbarAction::TogglePause) {
        if (scene_ && play_mode_controller_.state() ==
                sentwin::editor::EditorPlayState::Playing) {
            if (scene_->pause_runtime() &&
                play_mode_controller_.request_pause().success()) {
                play_mode_paused_ = true;
                ui_input_fields_.blur();
                if (input_backend_ && input_backend_->text_editing_platform())
                    input_backend_->text_editing_platform()->set_text_input_session(0);
                if (scene_) scene_->blur_runtime_ui_input_fields();
                ui_pointer_events_.reset();
                pending_ui_pointer_events_.clear();
                ui_button_presentation_.clear();
                if (scene_) scene_->clear_runtime_ui_button_presentation();
                runtime_fixed_clock_.reset();
                if (physics_scene_bridge_)
                    physics_scene_bridge_->restore_authoritative_render_pose(*scene_);
            }
        } else if (scene_ && play_mode_controller_.state() ==
                       sentwin::editor::EditorPlayState::Paused) {
            if (scene_->resume_runtime() &&
                play_mode_controller_.request_resume().success()) {
                play_mode_paused_ = false;
                runtime_fixed_clock_.reset();
            }
        }
    }
    if (action == PlaybackToolbarAction::Step &&
        scene_ && play_mode_controller_.state() ==
            sentwin::editor::EditorPlayState::Paused) {
        constexpr float kFixedStepSeconds = 1.0f / 60.0f;
        if (play_mode_controller_.request_step().success()) {
            (void)kFixedStepSeconds;
            runtime_step_requested_ = true;
        }
    }

}

sentwin::editor::PlayEnterPreflightInput
EditorLayer::play_enter_preflight_input() const {
    using namespace sentwin::editor;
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

sentwin::editor::EditorPlaySessionSnapshot
EditorLayer::capture_play_session_snapshot(
    sentwin::scene::SceneAuthoringSnapshot authoring_scene) const {
    sentwin::editor::EditorPlaySessionSnapshot snapshot;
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
            sentwin::editor::EditorPlaySelectionSnapshot::ModelNodeSelection{
                node->game_object_id, node->node_index};
    }
    return snapshot;
}

bool EditorLayer::enter_play_mode() {
    using namespace sentwin::editor;
    std::string script_diagnostic;
    if (!project_panel_.scripts_ready_for_play(script_diagnostic)) {
        script_play_block_reason_ = script_diagnostic;
        SENTWIN_WARN("Cannot enter Play Mode: {}", script_diagnostic);
        return false;
    }
    script_play_block_reason_.clear();
    const PlayEnterPreflightResult preflight =
        evaluate_play_enter_preflight(play_enter_preflight_input());
    if (!preflight.ready()) {
        const std::string diagnostic = preflight.issues.empty()
            ? "Play Enter preflight failed"
            : preflight.issues.front().diagnostic;
        SENTWIN_ERROR("Cannot enter Play Mode: {}", diagnostic);
        return false;
    }

    const bool command_acceptance_before = command_stack_.accepting_commands();
    if (!finish_edits_for_play_enter()) {
        SENTWIN_ERROR(
            "Cannot enter Play Mode: Active Editor transaction could not be finished");
        return false;
    }
    hierarchy_panel_.cancel_interaction();
    inspector_panel_.reset();

    sentwin::scene::SceneAuthoringSnapshot authoring_scene;
    const auto capture = sentwin::scene::capture_authoring_snapshot(
        *scene_, authoring_scene);
    if (!capture.success()) {
        SENTWIN_ERROR("Cannot enter Play Mode: {}", capture.diagnostic);
        return false;
    }

    EditorPlaySessionSnapshot session;
    try {
        session = capture_play_session_snapshot(std::move(authoring_scene));
    } catch (const std::exception& error) {
        SENTWIN_ERROR("Cannot enter Play Mode: {}", error.what());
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
        SENTWIN_ERROR("Cannot enter Play Mode: {}", diagnostic);
        return false;
    };

    command_stack_.set_accepting_commands(false);
    const auto identity = play_identities_.begin_play_session();
    if (!identity.success())
        return fail_enter("Could not create PlaySessionGeneration");
    invalidate_runtime_input(
        sentwin::input::RuntimeInputInvalidationReason::PlaySessionChanged);

    scene_->begin_play_runtime(
        play_identities_.runtime_epoch().value(),
        play_identities_.play_session_generation().value());
    physics_debug_contacts_.clear();
    physics_dropped_substeps_ = 0;
    physics_contact_event_count_ = 0;
    physics_step_milliseconds_ = 0.0;
    physics_runtime_session_ = std::make_unique<sentwin::physics::PhysicsRuntimeSession>(
        sentwin::physics::PhysicsWorldScope{
            project_context_.project_uuid, play_identities_.scene_identity(),
            play_identities_.play_session_generation(),
            play_identities_.runtime_epoch()});
    const auto physics_start = physics_runtime_session_->initialize();
    if (!physics_start.success())
        return fail_enter("PhysicsWorld initialization failed: " +
            physics_start.diagnostic);
    physics_scene_bridge_ = std::make_unique<sentwin::physics::PhysicsSceneBridge>();
    const auto body_start = physics_scene_bridge_->reconcile(
        *scene_, *physics_runtime_session_);
    if (!body_start.success())
        return fail_enter("Physics Scene body creation failed: " +
            body_start.diagnostic);
    runtime_behavior_world_ =
        std::make_unique<sentwin::runtime::RuntimeBehaviorWorld>();
    runtime_behavior_world_->set_error_sink(
        [](const sentwin::runtime::RuntimeBehaviorError& error) {
            if (!error.diagnostic.runtime.script_asset_uuid.empty()) {
                SENTWIN_ERROR(
                    "ScriptDiagnostic {}: disabled after {} failed; uuid='{}' GameObjectId='{}' TypeId='{}' ({})",
                    sentwin::runtime::script_diagnostic_category_name(
                        error.diagnostic.category),
                    error.callback,
                    error.diagnostic.runtime.script_asset_uuid,
                    error.game_object_id.value(),
                    error.behavior_type_id.value, error.message);
            } else {
                SENTWIN_ERROR(
                    "Runtime Behavior disabled after {} failed; GameObjectId='{}' TypeId='{}' ({})",
                    error.callback, error.game_object_id.value(),
                    error.behavior_type_id.value, error.message);
            }
        });
    sentwin::runtime::RuntimeScriptBinding script_binding;
    if (project_lifecycle_) {
        const auto snapshot = project_panel_.script_compilation_snapshot();
        if (snapshot.available) {
            if (auto* runtime = project_lifecycle_->script_runtime()) {
                if (auto* csharp = dynamic_cast<
                        sentwin::runtime::CSharpScriptRuntime*>(runtime)) {
                    const auto synchronized = csharp->synchronize_compilation();
                    if (!synchronized.success())
                        SENTWIN_WARN("C# Script module is unavailable for Play: {}",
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
    sentwin::physics::PhysicsScriptAccess physics_access(*scene_, *physics_runtime_session_);
    runtime_behavior_world_->set_physics_provider(&physics_access);
    struct EnterPhysicsProviderReset {
        std::unique_ptr<sentwin::runtime::RuntimeBehaviorWorld>& world;
        ~EnterPhysicsProviderReset() {
            if (world) { world->set_physics_provider(nullptr); world->set_camera_query(nullptr); }
        }
    } enter_physics_provider_reset{runtime_behavior_world_};
    sentwin::runtime::SceneCameraQuery enter_camera_query(*scene_,
        {project_context_.project_uuid,play_identities_.scene_identity(),play_identities_.play_session_generation(),
            play_identities_.runtime_epoch()}, {game_query_extent_.x,game_query_extent_.y},
        game_query_ready_ && game_texture_id_ != ImTextureID_Invalid && game_view_visible_ &&
            game_image_extent_.x==game_query_extent_.x && game_image_extent_.y==game_query_extent_.y);
    runtime_behavior_world_->set_camera_query(&enter_camera_query);
    const auto behavior_result = runtime_behavior_world_->initialize(
        *scene_, runtime_behavior_registry_,
        {project_context_.project_uuid, play_identities_.scene_identity(),
         play_identities_.play_session_generation(),
         play_identities_.runtime_epoch()},
        *this, [](std::string_view message) { SENTWIN_TRACE("{}", message); },
        script_binding);
    runtime_behavior_world_->set_physics_provider(nullptr);
    runtime_behavior_world_->set_camera_query(nullptr);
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
    SENTWIN_TRACE(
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
    using namespace sentwin::editor;
    if (!scene_ || !play_mode_controller_.is_playing()) return false;

    invalidate_runtime_input(sentwin::input::RuntimeInputInvalidationReason::Stop);

    const auto controller_result = play_mode_controller_.request_exit();
    if (!controller_result.success()) return false;
    const auto identity_result = play_identities_.begin_exit_play();
    if (!identity_result.success()) {
        SENTWIN_ERROR("Stop failed to invalidate the current RuntimeEpoch");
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
    if (pending_scene_load_) pending_scene_load_->diagnostics.cancel_requested();
    pending_scene_load_.reset();
    command_stack_.set_accepting_commands(false);
    play_mode_active_ = false;
    play_mode_paused_ = false;

    SENTWIN_TRACE(
        "Play Stop immediate barrier Scene='{}' RuntimeEpoch={} "
        "SnapshotRestore=Pending",
        play_identities_.scene_identity().value,
        play_identities_.runtime_epoch().value());
    return true;
}

void EditorLayer::restore_play_selection(
    const sentwin::editor::EditorPlaySelectionSnapshot& snapshot) {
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
    hierarchy_panel_.reveal_selection(scene_, selection_);
    if (selection_.empty()) project_panel_.show_game_object_inspector();
}

void EditorLayer::process_deferred_play_restore() {
    using namespace sentwin::editor;
    using namespace sentwin::scene;
    if (play_mode_controller_.state() != EditorPlayState::ExitingPlay)
        return;
    if (scene_ == nullptr || !play_session_snapshot_) {
        const std::string diagnostic =
            "Play Session Snapshot or active Scene is unavailable";
        (void)play_mode_controller_.fail_restore(diagnostic);
        SENTWIN_ERROR("Cannot restore Authoring Scene: {}", diagnostic);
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
        SENTWIN_ERROR("Cannot restore Authoring Scene: {}", diagnostic);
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
        SENTWIN_ERROR("Cannot restore Editor Play Session: {}", diagnostic);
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
        SENTWIN_ERROR("Cannot restore Authoring Scene: {}", result.diagnostic);
        return;
    }

    scene_revision_ = validated_revision;

    restore_play_selection(session.selection);
    scene_document_.set_path(session.scene_path);
    if (!play_mode_controller_.complete_exit().success()) {
        SENTWIN_ERROR("Cannot complete Play exit state transition");
        return;
    }
    command_stack_.set_scope(session.command_scope);
    command_stack_.set_accepting_commands(scene_commands_allowed());
    play_session_snapshot_.reset();
    play_mode_active_ = false;
    play_mode_paused_ = false;
    SENTWIN_TRACE(
        "Play Stop deferred restore committed Scene='{}' RuntimeEpoch={} "
        "RenderGeneration={} Revision={} Selection='{}' Undo={} Redo={}",
        play_identities_.scene_identity().value,
        play_identities_.runtime_epoch().value(),
        play_identities_.render_generation().value(),
        scene_revision_.current_state_id(), selection_.primary_id().value(),
        command_stack_.undo_count(), command_stack_.redo_count());
}

std::optional<sentwin::scene::SceneRestoreNotification>
EditorLayer::take_scene_restore_notification() {
    auto result = std::move(pending_scene_restore_notification_);
    pending_scene_restore_notification_.reset();
    return result;
}

void EditorLayer::draw_viewport() {
    scene_viewport_mouse_wheel_delta_ = 0.0f;
    scene_focus_distance_.reset();
    scene_frame_all_requested_ = false;
    scene_camera_input_blocked_ = false;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    scene_view_visible_ = false;
    scene_viewport_focused_ = false;
    scene_viewport_size_ = ImVec2(0.0f, 0.0f);
    scene_viewport_requested_size_ = ImVec2(0.0f, 0.0f);
    const bool scene_contents_visible = ImGui::Begin(sentwin::editor::i18n::window("Scene"), nullptr,
        scene_modified() ? ImGuiWindowFlags_UnsavedDocument : ImGuiWindowFlags_None);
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

    const auto fit = sentwin::editor::fit_viewport_image(available.x, available.y,
        scene_texture_size_.x, scene_texture_size_.y);
    scene_viewport_size_ = ImVec2(fit.width, fit.height);
    // Use the same fitted-size gate as the GPU producer. A very wide/narrow
    // old target can fit into a visible panel as a one-pixel strip.
    if (!scene_view_render_required()) {
        scene_camera_captured_ = false;
        if (input_backend_) (void)input_backend_->set_editor_mouse_capture(false);
        ImGui::End();
        return;
    }
    const ImVec2 image_origin = ImGui::GetCursorPos();
    ImGui::SetCursorPos(ImVec2(image_origin.x + fit.offset_x, image_origin.y + fit.offset_y));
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
            const auto hit=scene_object_at(ImGui::GetIO().MousePos);
            const auto* target=scene_?scene_->game_object(hit.game_object_id):nullptr;
            if(target&&authoring_edits_allowed()&&payload->Data&&payload->DataSize>1) {
                if(target->component<ModelComponent>()) {
                    // Existing picking identifies a node/bounds, not a reliable
                    // triangle/submesh. Never guess a persistent material slot.
                    select_game_object(target->id());project_panel_.show_game_object_inspector();
                    SENTWIN_WARN("{}",sentwin::editor::i18n::text("Choose the Model material slot in Inspector; Scene picking does not identify a reliable submesh."));
                } else if(target->component<MeshRendererComponent>()) {
                    auto context=command_context();
                    const sentwin::editor::InspectorResourceTarget resource{context.command_scope(),target->id(),sentwin::editor::InspectorResourceKind::Material};
                    const auto assigned=sentwin::editor::InspectorResourceController::drop(*scene_,command_stack_,edit_session_,context,resource,
                        {static_cast<const char*>(payload->Data),static_cast<const char*>(payload->Data)+payload->DataSize},{},true);
                    if(!assigned.command.success&&!assigned.command.reported)SENTWIN_WARN("Material drop: {}",assigned.command.error);
                }
            }
        }
        if (const ImGuiPayload* payload =
                ImGui::AcceptDragDropPayload(
                    EditorProjectPanel::kModelDragPayload,
                    ImGuiDragDropFlags_AcceptBeforeDelivery)) {
            const auto position=model_drop_scene_position(ImGui::GetIO().MousePos);
            if(position) {
                const auto projected=sentwin::math::world_to_screen({scene_view_matrix_,scene_projection_matrix_},
                    {{scene_viewport_min_.x,scene_viewport_min_.y},{scene_viewport_size_.x,scene_viewport_size_.y}},*position);
                // Keep the old marker policy: front-facing, without a depth/XY clip requirement.
                if(projected && projected.value->in_front) {
                    const auto xy=projected.value->point.pixels;
                    const auto p=ImVec2(xy.x,xy.y);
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
                std::filesystem::path(path_text).extension() == ".nprefab") &&
                scene_ && authoring_edits_allowed()) {
                auto context = command_context();
                const auto result = hierarchy_controller_.instantiate_prefab(
                    *scene_, selection_, command_stack_, context, std::filesystem::path(path_text), {});
                if (!result.success && !result.reported) SENTWIN_WARN("Prefab failed: {}", result.error);
            }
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
        const auto pressed = [&scene_input](sentwin::input::SenTwinKey key) {
            return scene_input.key_phase(key) ==
                sentwin::input::InputButtonPhase::Pressed;
        };
        if (scene_viewport_hovered_)
            scene_viewport_mouse_wheel_delta_ = scene_input.scroll_delta().y;
        if (pressed(sentwin::input::SenTwinKey::F))
            scene_focus_distance_ = sentwin::editor::scene_view::FocusDistance::Close;
        if (pressed(sentwin::input::SenTwinKey::Home)) {
            scene_focus_distance_ = sentwin::editor::scene_view::FocusDistance::Close;
            scene_frame_all_requested_ = true;
        }

        if (!scene_input.mouse_button_down(sentwin::input::SenTwinMouseButton::Right)) {
            if (pressed(sentwin::input::SenTwinKey::Q)) {
                scene_hand_tool_active_ = true;
            }
            if (pressed(sentwin::input::SenTwinKey::W)) {
                scene_hand_tool_active_ = false;
                gizmo_operation_ = ImGuizmo::TRANSLATE;
            }
            if (pressed(sentwin::input::SenTwinKey::E)) {
                scene_hand_tool_active_ = false;
                gizmo_operation_ = ImGuizmo::ROTATE;
            }
            if (pressed(sentwin::input::SenTwinKey::R)) {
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
        routed_input_.scene_view.mouse_button_down(sentwin::input::SenTwinMouseButton::Right) &&
        routed_input_.scene_view.scroll_delta().y != 0.f;
    if (speed_adjusting) scene_speed_hud_until_ = ImGui::GetTime() + 1.0;
    if (scene_keyboard_active && !scene_camera_input_blocked_ && ImGui::GetTime() < scene_speed_hud_until_ &&
        scene_viewport_size_.x > 140 && scene_viewport_size_.y > 90) {
        char label[64];
        std::snprintf(label, sizeof(label), "%.2fx", sentwin::editor::scene_view::speed_multiplier(scene_camera_speed_));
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

    if (coordinate_diagnostics_enabled_)
        sentwin::editor::draw_coordinate_query_diagnostics("Scene", {scene_view_matrix_,scene_projection_matrix_},
            {{{scene_viewport_min_.x,scene_viewport_min_.y},{scene_viewport_size_.x,scene_viewport_size_.y}},
                {scene_texture_size_.x,scene_texture_size_.y},scene_texture_id_ != ImTextureID_Invalid});
    draw_physics_debug_overlay();
    if (scene_ && !selection_.model_node())
        sentwin::editor::draw_local_light_gizmo(scene_->extract_render_data().local_lights,
            selection_.primary_id(), {scene_view_matrix_,scene_projection_matrix_},
            {{scene_viewport_min_.x,scene_viewport_min_.y},{scene_viewport_size_.x,scene_viewport_size_.y}});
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
    using Color = EditorTheme::ColorToken;
    const ImVec2 margin = EditorTheme::size(10.0f, 10.0f);
    const ImVec2 padding = EditorTheme::size(4.0f, 4.0f);
    const float gap = EditorTheme::metrics().scene_tool_gap;
    const float tool_size = std::max(EditorTheme::metrics().scene_tool_size,
        ImGui::GetFontSize() + EditorTheme::px(6.0f));
    const ImVec2 viewport_max = scene_viewport_min_ + scene_viewport_size_;
    const ImVec2 first = scene_viewport_min_ + margin + padding;
    const float gizmo_extent = scene_view_gizmo_radius * 2.0f + scene_view_gizmo_padding;
    const float row_limit = viewport_max.x - margin.x - padding.x;
    float row_end = first.x;
    float row_y = first.y;
    const auto next_tool = [&](float width) {
        if (row_end > first.x) {
            const float limit = row_y < scene_viewport_min_.y + gizmo_extent
                ? row_limit - gizmo_extent : row_limit;
            if (row_end + gap + width <= limit) {
                ImGui::SameLine(0.0f, gap);
                row_end += gap;
            } else {
                row_end = first.x;
                row_y += tool_size + gap;
            }
        }
        row_end += width;
    };

    ImGui::SetCursorScreenPos(first);
    ImGui::PushClipRect(scene_viewport_min_, viewport_max, true);
    auto* draw = ImGui::GetWindowDrawList();
    draw->ChannelsSplit(2);
    draw->ChannelsSetCurrent(1);
    ImGui::PushStyleVar(
        ImGuiStyleVar_ItemSpacing,
        ImVec2(gap, gap));
    ImGui::BeginGroup();

    next_tool(tool_size);
    if (draw_icon_button(
            "##SceneHand",
            EditorIcon::Hand,
            scene_hand_tool_active_,
            "Hand / Pan View (Q)",
            ImVec2(tool_size, tool_size))) {
        scene_hand_tool_active_ = true;
    }
    next_tool(tool_size);
    if (draw_icon_button(
            "##SceneMove",
            EditorIcon::Move,
            gizmo_operation_ == ImGuizmo::TRANSLATE,
            "Move (W)",
            ImVec2(tool_size, tool_size))) {
        scene_hand_tool_active_ = false;
        gizmo_operation_ = ImGuizmo::TRANSLATE;
    }
    next_tool(tool_size);
    if (draw_icon_button(
            "##SceneRotate",
            EditorIcon::Rotate,
            gizmo_operation_ == ImGuizmo::ROTATE,
            "Rotate (E)",
            ImVec2(tool_size, tool_size))) {
        scene_hand_tool_active_ = false;
        gizmo_operation_ = ImGuizmo::ROTATE;
    }
    next_tool(tool_size);
    if (draw_icon_button(
            "##SceneScale",
            EditorIcon::Scale,
            gizmo_operation_ == ImGuizmo::SCALE,
            "Scale (R)",
            ImVec2(tool_size, tool_size))) {
        scene_hand_tool_active_ = false;
        gizmo_operation_ = ImGuizmo::SCALE;
    }
    const auto text_button_width = [](const char* label) {
        return ImGui::CalcTextSize(label).x + 2.0f * ImGui::GetStyle().FramePadding.x;
    };
    const auto toggle = [tool_size](const char* label, bool selected, float width) {
        ImGui::PushStyleVar(ImGuiStyleVar_SelectableTextAlign, {0.5f, 0.5f});
        const bool pressed = ImGui::Selectable(label, selected, 0, {width, tool_size});
        ImGui::PopStyleVar();
        return pressed;
    };
    const float local_width = text_button_width("Local");
    next_tool(local_width);
    if (toggle("Local", gizmo_mode_ == ImGuizmo::LOCAL, local_width)) {
        gizmo_mode_ = ImGuizmo::LOCAL;
    }
    const float world_width = text_button_width("World");
    next_tool(world_width);
    if (toggle("World", gizmo_mode_ == ImGuizmo::WORLD, world_width)) {
        gizmo_mode_ = ImGuizmo::WORLD;
    }
    next_tool(tool_size);
    if (draw_icon_button(
            "##SceneGrid",
            EditorIcon::Grid,
            editor_grid_visible_,
            "Toggle Grid (right-click for Grid Size)",
            ImVec2(tool_size, tool_size))) {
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
    const float snap_width = text_button_width("Snap");
    next_tool(snap_width);
    if (toggle("Snap", editor_snap_enabled_, snap_width)) {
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
    const float frame_width = text_button_width("Frame All");
    next_tool(frame_width);
    if (ImGui::Button(
            "Frame All",
            ImVec2(frame_width, tool_size))) {
        scene_focus_distance_ = sentwin::editor::scene_view::FocusDistance::Close;
        scene_frame_all_requested_ = true;
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Frame All Active Objects (Home)");

    next_tool(tool_size);
    if (draw_icon_button("##SceneLighting", EditorIcon::SceneLighting, scene_lighting_enabled_,
            sentwin::editor::i18n::text(scene_lighting_enabled_
                ? "Scene Lighting: On (scene lights and shadows)"
                : "Scene Lighting: Off (neutral preview)"), ImVec2(tool_size, tool_size))) {
        scene_lighting_enabled_ = !scene_lighting_enabled_;
    }
    const char* display_label = sentwin::editor::i18n::text("Display");
    const float display_width = text_button_width(display_label);
    next_tool(display_width);
    scene_display_popup_id_ = ImGui::GetID("SceneDisplaySettings");
    if (ImGui::Button(display_label, {display_width, tool_size})) {
        auto context=command_context();
        if(finish_active_edit_session_before_begin(context)) ImGui::OpenPopup("SceneDisplaySettings");
    }
    if (ImGui::BeginPopup("SceneDisplaySettings")) {
        if(scene_) {
            auto context=command_context();
            bool retry_environment=false;
            const auto& settings=scene_->display_settings();
            const bool current_status=environment_status_scope_==scene_->runtime_scene_scope() &&
                environment_status_lifetime_==scene_->lifetime_generation() && environment_status_uuid_==settings.environment.environment_uuid;
            sentwin::editor::draw_view_display_settings(scene_->display_settings(),context,command_stack_,edit_session_,
                authoring_edits_allowed(),scene_exposure_override_enabled_,scene_exposure_override_ev_,&scene_->asset_manager(),&project_panel_.environment_imports(),
                current_status?environment_state_.c_str():(settings.environment.environment_uuid.empty()?"Not configured":"Loading"),
                current_status?environment_error_.c_str():"",&retry_environment,current_status&&environment_previous_);
            if(retry_environment)environment_retry_=std::pair{scene_->runtime_scene_scope(),scene_->display_settings().environment.environment_uuid};
        }
        ImGui::EndPopup();
    }
    ImGui::EndGroup();
    const ImVec2 capsule_min = ImGui::GetItemRectMin() - padding;
    const ImVec2 capsule_max = ImGui::GetItemRectMax() + padding;
    auto background = EditorTheme::color(Color::Surface);
    background.w = 0.86f;
    const float rounding = EditorTheme::metrics().scene_overlay_rounding;
    draw->ChannelsSetCurrent(0);
    draw->AddRectFilled(capsule_min, capsule_max, ImGui::GetColorU32(background), rounding);
    draw->AddRect(capsule_min, capsule_max, ImGui::GetColorU32(EditorTheme::color(Color::OverlayBorder)),
        rounding, EditorTheme::px(1.0f));
    draw->ChannelsMerge();
    ImGui::PopClipRect();
    ImGui::PopStyleVar();

    scene_toolbar_min_ = {std::max(capsule_min.x, scene_viewport_min_.x),
        std::max(capsule_min.y, scene_viewport_min_.y)};
    scene_toolbar_max_ = {std::min(capsule_max.x, viewport_max.x),
        std::min(capsule_max.y, viewport_max.y)};
}

std::optional<sentwin::editor::scene_view::FocusTarget> EditorLayer::scene_focus_target() const {
    if (!scene_focus_distance_) return std::nullopt;
    const std::optional<Aabb> bounds = scene_frame_all_requested_
        ? active_scene_bounds()
        : selected_scene_bounds();
    if (!bounds || !bounds->valid()) return std::nullopt;
    return sentwin::editor::scene_view::FocusTarget{*bounds, *scene_focus_distance_};
}

sentwin::editor::EditorCommandResult EditorLayer::write_view_display(const sentwin::scene::ViewDisplaySettings& value) {
    using namespace sentwin::editor;
    if(!scene_ || !authoring_edits_allowed())return EditorCommandResult::failed("Scene authoring unavailable",EditorCommandStatus::TargetMissing);
    if(!sentwin::scene::valid_display_settings(value))return EditorCommandResult::failed("Invalid display settings",EditorCommandStatus::InvalidProperty);
    if(scene_->display_settings()==value)return EditorCommandResult::no_change();
    scene_->set_display_settings(value);return EditorCommandResult::ok();
}

std::optional<Aabb> EditorLayer::selected_scene_bounds() const {
    if (scene_ == nullptr) return std::nullopt;
    const GameObject* selected = selected_game_object();
    if (selected == nullptr) return std::nullopt;
    const SceneRenderData& render_data = scene_->extract_render_data();
    const auto& node_selection = selection_.model_node();
    if (node_selection) {
        for (const SceneModelRenderData& model : render_data.models) {
            if (model.game_object_id != selected->id()) continue;
            if (node_selection->game_object_id != model.game_object_id ||
                node_selection->node_index >= model.nodes.size()) return std::nullopt;
            const auto& node = model.nodes[node_selection->node_index];
            if (node.hierarchy_world_bounds.valid()) return node.hierarchy_world_bounds;
            const glm::vec3 pivot(node.transform[3]);
            return sentwin::editor::finite_position(pivot)
                ? std::optional<Aabb>(Aabb(pivot, pivot)) : std::nullopt;
        }
        return std::nullopt;
    }

    // An authored child may be a transform-only group. Frame the renderable
    // descendants rather than substituting a small box around its pivot.
    std::unordered_set<GameObjectId> subtree;
    std::vector<GameObjectId> pending{selected->id()};
    while (!pending.empty()) {
        auto id = std::move(pending.back());
        pending.pop_back();
        if (!subtree.insert(id).second) continue;
        if (const auto* object = scene_->game_object(id))
            pending.insert(pending.end(), object->children().begin(), object->children().end());
    }
    Aabb bounds = Aabb::invalid();
    for (const SceneModelRenderData& model : render_data.models) {
        if (!subtree.contains(model.game_object_id)) continue;
        for (const RenderProxyNode& node : model.nodes) bounds.expand(node.world_bounds);
    }
    for (const SceneMeshRenderData& mesh : render_data.mesh_renderers) {
        if (mesh.mesh_ready && subtree.contains(mesh.game_object_id)) bounds.expand(mesh.world_bounds);
    }
    if (bounds.valid()) return bounds;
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
    const bool game_contents_visible = ImGui::Begin(sentwin::editor::i18n::window("Game"));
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
        using namespace sentwin::runtime::ui;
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

    const auto fit = sentwin::editor::fit_viewport_image(available.x, available.y,
        game_texture_size_.x, game_texture_size_.y);
    game_viewport_size_ = ImVec2(fit.width, fit.height);
    if (!game_view_render_required()) {
        if (input_backend_) (void)input_backend_->set_cursor_locked(false);
        ImGui::End();
        return;
    }
    const ImVec2 image_origin = ImGui::GetCursorPos();
    ImGui::SetCursorPos(ImVec2(image_origin.x + fit.offset_x, image_origin.y + fit.offset_y));
    ImGui::Image(game_texture_id_, game_viewport_size_, ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f));
    game_viewport_min_ = ImGui::GetItemRectMin();
    game_image_extent_ = game_texture_size_;
    if (coordinate_diagnostics_enabled_ && scene_) {
        const auto& camera = scene_->extract_render_data().camera;
        if (camera.game_object_id.valid() && game_texture_size_.x>0 && game_texture_size_.y>0) {
            const auto view=camera.view_matrix(), projection=camera.projection_matrix(game_texture_size_.x/game_texture_size_.y);
            sentwin::editor::draw_coordinate_query_diagnostics("Game", {view,projection},
                {{{game_viewport_min_.x,game_viewport_min_.y},{game_viewport_size_.x,game_viewport_size_.y}},
                    {game_texture_size_.x,game_texture_size_.y},game_texture_id_ != ImTextureID_Invalid});
        }
    }
    ImGui::End();
}

bool EditorLayer::capture_runtime_input(
    sentwin::runtime::InputActionSnapshot& result) {
    refresh_input_routing();
    const std::uint64_t play_generation = play_identities_.play_session_active()
        ? play_identities_.play_session_generation().value() : 0;
    const auto frame = input_router_.consume_runtime_frame(play_generation);
    const auto resolve_begin = std::chrono::steady_clock::now();
    sentwin::input::RoutedInputFrame neutral_frame;
    if (!frame) {
        neutral_frame.input_generation = input_router_.input_generation();
        neutral_frame.play_session_generation = play_generation;
        neutral_frame.source_frame_sequence = routed_input_.source_frame_sequence;
    }
    auto input_frame = frame ? *frame : neutral_frame;
    pending_ui_pointer_events_.clear();
    std::vector<sentwin::runtime::ui::UIKeyboardCandidate> button_candidates;
    std::vector<sentwin::runtime::ui::UIDrawCommand> input_field_commands;
    const sentwin::runtime::ui::UIPointerScope ui_scope{
        project_context_.project_uuid, command_scene_identity_,
        scene_ ? scene_->lifetime_generation() : 0,
        play_generation, input_frame.input_generation, scene_?scene_->runtime_epoch():0};
    if(scene_) ui_interaction_cache_.prepare(*scene_,ui_scope,{
        game_texture_size_.x>0?game_texture_size_.x:game_viewport_size_.x,
        game_texture_size_.y>0?game_texture_size_.y:game_viewport_size_.y});
    if (scene_ && frame && input_frame.ui_pointer_allowed) {
        using namespace sentwin::runtime::ui;
        // Hit testing must use the same pixel extent as the rendered UI, not
        // the scaled/letterboxed presentation rectangle during Resize.
        const UiVec2 game_size{
            game_texture_size_.x > 0.0f ? game_texture_size_.x : game_viewport_size_.x,
            game_texture_size_.y > 0.0f ? game_texture_size_.y : game_viewport_size_.y};
        const sentwin::runtime::CameraQueryScope camera_scope{project_context_.project_uuid,play_identities_.scene_identity(),
            play_identities_.play_session_generation(),play_identities_.runtime_epoch()};
        sentwin::runtime::SceneCameraQuery camera_query(*scene_,camera_scope,{game_size.x,game_size.y},
            game_query_ready_&&game_texture_id_!=ImTextureID_Invalid&&game_view_visible_&&
            game_image_extent_.x==game_size.x&&game_image_extent_.y==game_size.y);
        const auto camera=camera_query.read(camera_scope);
        const auto mouse=input_frame.runtime.mouse_game_view_position();
        ui_interaction_cache_.project(*scene_,camera?&*camera.value:nullptr,physics_runtime_session_.get(),physics_scene_bridge_.get(),{mouse.x,mouse.y});
        input_field_commands=ui_interaction_cache_.commands();button_candidates=ui_interaction_cache_.buttons();
        const auto& projected=ui_interaction_cache_.pointer();
        auto pointer=ui_pointer_events_.evaluate_resolved(ui_scope,projected.targets,projected.resolved,game_size,input_frame);
        pending_ui_pointer_events_=std::move(pointer.events);
        ui_left_button_suppressed_until_release_ |= pointer.consume_left_button;
    } else {
        ui_pointer_events_.reset();
    }
    const auto left_phase = input_frame.runtime.mouse_button_phase(
        sentwin::input::SenTwinMouseButton::Left);
    if (ui_left_button_suppressed_until_release_) {
        input_frame.runtime = input_frame.runtime.without_mouse_button(
            sentwin::input::SenTwinMouseButton::Left);
        if (left_phase == sentwin::input::InputButtonPhase::Released ||
            left_phase == sentwin::input::InputButtonPhase::Up)
            ui_left_button_suppressed_until_release_ = false;
    }
    bool text_consumed = false;
    if (scene_) {
        // Focus sees the original press, before gameplay pointer consumption.
        auto text_frame = frame ? *frame : neutral_frame;
        text_frame.ui_pointer_allowed &= play_mode_controller_.state() == sentwin::editor::EditorPlayState::Playing;
        if (input_backend_ && input_backend_->text_editing_platform())
            input_backend_->text_editing_platform()->set_text_input_viewport({
                {game_viewport_min_.x,game_viewport_min_.y,game_viewport_size_.x,game_viewport_size_.y},
                game_texture_size_.x,game_texture_size_.y});
        auto fields = ui_input_fields_.evaluate(ui_scope,
            ui_interaction_cache_.fields(), input_field_commands,
            {game_texture_size_.x, game_texture_size_.y}, text_frame,
            scene_->runtime_ui_text_geometry(), input_backend_ ? input_backend_->text_editing_platform() : nullptr,
            std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(),
            &ui_interaction_cache_.pointer());
        text_consumed = fields.consume_keyboard;
        if (text_consumed && !input_frame.runtime.key_down(sentwin::input::SenTwinKey::LeftAlt) &&
            !input_frame.runtime.key_down(sentwin::input::SenTwinKey::RightAlt) &&
            ((input_backend_ && input_backend_->text_editing_platform() &&
                input_backend_->text_editing_platform()->shortcut_modifier() == sentwin::input::TextShortcutModifier::Super) ||
                (!input_frame.runtime.key_down(sentwin::input::SenTwinKey::LeftSuper) &&
                 !input_frame.runtime.key_down(sentwin::input::SenTwinKey::RightSuper))))
            routed_input_.editor_shortcuts_allowed = false;
        if (text_consumed) input_frame.runtime = input_frame.runtime.neutralized_keyboard();
        if (fields.consume_left) input_frame.runtime = input_frame.runtime.without_mouse_button(sentwin::input::SenTwinMouseButton::Left);
        sentwin::runtime::ui::append_input_field_events(fields.events,pending_ui_pointer_events_);
        scene_->set_runtime_ui_input_fields(std::move(fields.presentation));
        scene_->set_runtime_ui_text_events(std::move(fields.events));
    } else {
        ui_input_fields_.reset();
        if (input_backend_ && input_backend_->text_editing_platform())
            input_backend_->text_editing_platform()->set_text_input_session(0);
    }
    runtime_input_actions_.evaluate(input_frame.runtime);
    sentwin::input::build_input_action_snapshot_into(
        result, project_context_.project_uuid, input_frame.play_session_generation,
        input_frame.input_generation, input_frame.source_frame_sequence,
        runtime_input_action_asset_generation_, runtime_input_actions_,
        input_frame.runtime_allowed);
    const auto keyboard = ui_keyboard_events_.evaluate(ui_scope,
        button_candidates, result, frame.has_value() && input_frame.ui_pointer_allowed && !text_consumed);
    if (keyboard.clicked.valid() &&
        !std::ranges::any_of(pending_ui_pointer_events_, [&](const auto& event) {
            return event.type == sentwin::runtime::ui::UIPointerEventType::Click &&
                event.target == keyboard.clicked;
        })) {
        pending_ui_pointer_events_.push_back({
            sentwin::runtime::ui::UIPointerEventType::Click, keyboard.clicked,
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
            if (event.type == sentwin::runtime::ui::UIPointerEventType::Click) {
                const auto* owner = scene_->game_object(event.target);
                if (owner && owner->component<UIButtonComponent>())
                    ++ui_button_click_counts_[event.target];
            }
    ui_button_presentation_.clear();
    if (scene_) {
        const auto pointer_pressed = ui_pointer_events_.pressed_target();
        const auto pointer_hovered = ui_pointer_events_.hovered_target();
        for (const auto& id : ui_interaction_cache_.button_ids()) {
            const auto* object=scene_->game_object(id);
            if (!object) continue;
            const auto* button = object->component<UIButtonComponent>();
            if (!button) continue;
            const auto state = sentwin::runtime::ui::resolve_button_visual_state(
                object->id(), button->data().enabled && button->data().interactable &&
                    scene_->game_object_active_in_hierarchy(object->id()),
                pointer_pressed, pointer_hovered, keyboard.pressed, keyboard.selected);
            ui_button_presentation_.push_back({object->id(), state});
        }
        scene_->set_runtime_ui_button_presentation(ui_button_presentation_);
    }
    const auto pointer = sentwin::math::host_to_screen(
        {{{game_viewport_min_.x,game_viewport_min_.y},{game_viewport_size_.x,game_viewport_size_.y}},
            {game_query_extent_.x,game_query_extent_.y},game_query_ready_ && game_view_visible_ && game_texture_id_ != ImTextureID_Invalid &&
                game_image_extent_.x==game_query_extent_.x && game_image_extent_.y==game_query_extent_.y},
        {input_frame.runtime.mouse_window_position().x,input_frame.runtime.mouse_window_position().y});
    result.pointer_screen_valid = pointer.success();
    result.pointer_screen_extent = {game_query_extent_.x,game_query_extent_.y};
    if (pointer) result.pointer_screen_position = {pointer.value->pixels.x,pointer.value->pixels.y};
    game_view_input_ = result;
    input_action_resolve_milliseconds_ =
        std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - resolve_begin).count();
    input_snapshot_bytes_ = sizeof(result) +
        result.project_uuid.capacity() +
        result.actions.capacity() * sizeof(sentwin::input::InputActionStateSnapshot);
    return true;
}


void EditorLayer::draw_hierarchy() {
    sentwin::editor::HierarchyPanelResult result;
    auto context = command_context();
    project_panel_.set_model_drag_scene_generation(command_scene_generation_);
    bool model_drag_valid = false;
    if (const auto* payload = ImGui::GetDragDropPayload();
        payload && payload->IsDataType(EditorProjectPanel::kModelDragPayload))
        model_drag_valid = project_panel_.resolve_model_drag(payload->Data, payload->DataSize).has_value();
    sentwin::editor::HierarchyPanelFrame frame{scene_, selection_, hierarchy_controller_,
        command_stack_, edit_session_, context, result, scene_document_.path(),
        authoring_edits_allowed(), scene_modified(), routed_input_.editor_shortcuts_allowed,
        model_drag_valid, command_history_trace_frame_};
    hierarchy_panel_.draw(frame);
    if (result.cancel_ui_drag) { ui_editor_drag_object_ = {}; ui_editor_resize_handle_ = -1; }
    if (result.show_object_inspector) project_panel_.show_game_object_inspector();
    if (result.focus_scene) {
        scene_focus_distance_ = result.focus_scene;
        scene_frame_all_requested_ = false;
    }
    // Value intents are consumed in this host frame, before Inspector/Project.
    for (const auto& request : result.assets) {
        if (!scene_ || !authoring_edits_allowed() || request.scope != current_command_scope()) continue;
        if (request.kind == sentwin::editor::HierarchyAssetIntent::Kind::Material)
            assign_material_to_object(request.target, request.path);
        else if(scene_->game_object(request.target)) {
            auto context=command_context();
            const auto edited=script_inspector_.drop(*scene_,command_stack_,edit_session_,context,
                {request.scope,request.target,script_inspector_.epoch()},project_panel_.asset_registry(),
                project_context_.assets_root,request.path,false,!selection_.model_node());
            if(edited.cancelled_ui_drag){ui_editor_drag_object_={};ui_editor_resize_handle_=-1;}
            if(!edited.command.success&&!edited.command.reported)SENTWIN_WARN("Script drop: {}",edited.command.error);
        }
    }
    for (const auto& request : result.save_prefabs) save_hierarchy_object_as_prefab(request);
    if (result.model && result.model->scope == current_command_scope()) {
        PendingModelAssetDrop request;
        request.asset = result.model->asset; request.scope = result.model->scope;
        request.location = result.model->location;
        pending_model_asset_drop_ = std::move(request);
    }
}



















void EditorLayer::draw_inspector() {
    using namespace sentwin::editor;
    ScriptInspectorStatus scripts{project_panel_.script_compilation_snapshot(),project_panel_.script_compile_state(),
        project_panel_.script_feedback(),project_panel_.script_compile_diagnostics()};
    AssetInspectorFrame asset;
    asset.project_uuid=project_context_.project_uuid;asset.project_token=asset_preview_session_.token();
    asset.path=project_panel_.selected_asset_path().empty()?project_panel_.missing_selected_asset_path():project_panel_.selected_asset_path();
    if(project_panel_.inspector_source()==InspectorSelectionSource::ProjectAsset) {
        if (const auto* material = project_panel_.selected_material_asset()) {
            asset.material = *material;
            asset.texture_choices = project_panel_.material_texture_choices();
        }
        asset.preview_request=project_panel_.selected_asset_preview_request(1,1,preview::InspectorPreviewSettingsGeneration);
        asset.model_prefab = project_panel_.selected_model_prefab_summary();
        asset.model_import_diagnostic = project_panel_.selected_model_import_diagnostic();
    }
    asset.previews=asset_preview_project_closing_?nullptr:asset_preview_session_.service();
    asset.texture_resolver=asset_preview_texture_resolver_;
    asset.editable=authoring_edits_allowed();
    asset.material_pending=project_panel_.selected_material_pending();
    const auto history=project_panel_.selected_material_history();
    asset.material_undo=history.undo;asset.material_redo=history.redo;asset.material_history_revision=history.revision;
    asset.material_selection_token=project_panel_.material_selection_token();
    asset.material_conflicted=project_panel_.selected_material_conflicted();
    asset.material_save_error=project_panel_.selected_material_save_error();
    asset.material_status=project_panel_.selected_material_status();
    asset.texture_drag=project_panel_.material_texture_drag();
    const auto clicks=ui_button_click_counts_.find(selection_.primary_id());
    InspectorPanelFrame frame{scene_, selection_, hierarchy_controller_, command_stack_,
        edit_session_, command_context(), authoring_edits_allowed(),
        project_panel_.inspector_source() == InspectorSelectionSource::ProjectAsset,
          project_panel_.selected_asset_path().empty() ? project_panel_.missing_selected_asset_path() : project_panel_.selected_asset_path(),
          project_panel_.model_drag_generation(),play_mode_active_?std::optional<uint64_t>{clicks==ui_button_click_counts_.end()?0:clicks->second}:std::nullopt,
          &script_inspector_,&scripts,project_context_.assets_root,&asset,&runtime_behavior_registry_,spot_shadow_query_,point_shadow_query_};
    if (asset.previews && asset.texture_resolver) {
        frame.material_slot_preview = [this](std::string_view uuid, std::uint32_t extent) {
            return project_panel_.query_material_slot_preview_texture(uuid, extent);
        };
    }
    InspectorPanelResult result;
    inspector_panel_.draw(frame, result);
    if (!result.create_model_variant_base.empty() && scene_ && authoring_edits_allowed()) {
        using namespace sentwin::assets;
        const auto base_id = result.create_model_variant_base;
        const auto scope = current_command_scope();
        const auto chosen = choose_prefab_file(asset.path.parent_path(),
            sentwin::core::path_to_utf8(asset.path.stem()) + " Variant");
        if (chosen && scene_ && current_command_scope() == scope && authoring_edits_allowed()) {
            auto& manager = scene_->asset_manager();
            const auto& registry = manager.persistent_artifact_registry();
            const auto* base = registry.find_model_prefab(base_id);
            if (!base || !variant_directory_in_assets(chosen->parent_path(), project_context_.assets_root)) {
                SENTWIN_WARN("Create Prefab Variant requires a published base and a destination under Project Assets");
            } else {
                ModelPrefabVariant variant{{generate_asset_uuid()}, {base_id},
                    sentwin::core::path_to_utf8(chosen->stem()), base->model_generation};
                sentwin::scene::PrefabData effective;
                std::string error;
                if (!resolve_model_prefab_variant(variant, registry, project_context_.artifact_root(), effective, &error) ||
                    !PrefabAssetSerializer::create_variant(variant, *chosen, &error)) {
                    SENTWIN_WARN("Create Prefab Variant failed: {}", error);
                } else {
                    project_panel_.submit_asset_event({ProjectAssetEventType::Created, *chosen, {}, variant.asset.uuid});
                }
            }
        }
    }
    if(result.material_copy&&scene_&&authoring_edits_allowed()&&!selection_.model_node()&&
        result.material_copy->scope==current_command_scope()&&result.material_copy->object==selection_.primary_id()) {
        const auto* object=scene_->game_object(result.material_copy->object);
        const auto* component=object?object->component<ModelComponent>():nullptr;
        const auto* source=component&&component->runtime_instance()?
            component->runtime_instance()->source_material(result.material_copy->stable_slot_id):nullptr;
        ::MaterialAsset copy;std::string error;
        if(source&&sentwin::editor::make_editable_material_copy(*source,copy,&error)) {
            const auto created=project_panel_.create_material_asset(project_context_.assets_root,&copy);
            if(!created.success())SENTWIN_WARN("Material copy failed: {}",created.diagnostic);
        } else SENTWIN_WARN("Material copy rejected: {}",error);
        // Asset creation is outside Scene history and never implicitly rebinds.
    }
    if(result.asset_edit) {
        std::string error;
        const auto& edit=*result.asset_edit;
        const auto& id=edit.value.handle.uuid;
        const bool replay=scene_&&edit.history_action!=MaterialHistoryAction::None;
        const auto before=replay?scene_->asset_manager().material_content_generation(id):0;
        if(!project_panel_.apply_inspector_material_edit(*result.asset_edit,scene_,authoring_edits_allowed(),&error))
            SENTWIN_ERROR("Asset Inspector edit failed: {}",error);
        if(replay && scene_->asset_manager().material_content_generation(id)!=before)
            if(auto* previews=asset_preview_session_.service())
                previews->invalidate_asset(project_context_.project_uuid,id,preview::AssetPreviewInvalidationReason::Modified);
    }
    for(const auto& source:result.script_sources)project_panel_.open_script_source(source.asset_uuid,source.path);
    if (result.cancel_ui_drag) { ui_editor_drag_object_ = {}; ui_editor_resize_handle_ = -1; }
    if (const auto& request = result.component;
        request && scene_ && authoring_edits_allowed() && !selection_.model_node() &&
        project_panel_.inspector_source() != InspectorSelectionSource::ProjectAsset &&
        request->scope == current_command_scope() && selection_.primary_id() == request->object &&
        scene_->game_object(request->object)) {
        auto context = command_context();
        const auto edited=InspectorObjectController::component(*scene_,command_stack_,edit_session_,context,*request,
            &runtime_behavior_registry_,&script_inspector_,true);
        if(edited.cancelled_ui_drag){ui_editor_drag_object_={};ui_editor_resize_handle_=-1;}
        if(!edited.command.success&&!edited.command.reported)SENTWIN_WARN("Inspector component action: {}",edited.command.error);
    }
    if (const auto& request = result.component_batch; request && scene_ &&
        project_panel_.inspector_source() != InspectorSelectionSource::ProjectAsset) {
        auto context = command_context();
        const auto edited = InspectorObjectController::batch_component(*scene_, selection_, command_stack_,
            edit_session_, context, *request, &runtime_behavior_registry_, &script_inspector_, scene_commands_allowed());
        if (edited.cancelled_ui_drag) { ui_editor_drag_object_ = {}; ui_editor_resize_handle_ = -1; }
        if (!edited.command.success && !edited.command.reported)
            SENTWIN_WARN("Inspector component batch: {}", edited.command.error);
    }
    if (const auto& plan = result.prefab_apply) {
        if (scene_commands_allowed() && selection_.size() == 1 &&
            selection_.primary_id() == plan->initiating_instance_root_id && !selection_.model_node() &&
            project_panel_.inspector_source() != InspectorSelectionSource::ProjectAsset) {
            auto context = command_context();
            const auto applied = submit_prefab_apply_plan(*plan, command_stack_, context);
            if (!applied.success) {
                inspector_panel_.report_prefab_apply_error(applied.error);
                if (!applied.reported) SENTWIN_WARN("Prefab Apply: {}", applied.error);
            }
        } else {
            inspector_panel_.report_prefab_apply_error(i18n::text(
                "Select one editable Prefab instance root and preview again."));
        }
    }
    if (auto& plan = result.legacy_model_conversion) {
        auto context = command_context();
        const auto converted = submit_legacy_model_conversion(command_stack_, context, frame.context.command_scope(),
            std::move(*plan));
        if (!converted.success) {
            inspector_panel_.report_legacy_model_conversion_error(converted.error);
            if (!converted.reported) SENTWIN_WARN("Legacy Model conversion: {}", converted.error);
        }
    }
    if (result.retry_model_prefab_sync && scene_commands_allowed()) model_prefab_sync_requested_ = true;
}






void EditorLayer::draw_transform_gizmo() {
    using namespace sentwin::editor;
    if (!authoring_edits_allowed()) return;
    auto context = command_context();
    const auto gizmo_session = [&] {
        return InspectorEditController::transform_session(edit_session_) &&
            edit_session_.descriptor().source == EditorEditSource::Gizmo;
    };
    if (scene_hand_tool_active_ || !scene_ || selection_.model_node()) {
        if (gizmo_session()) edit_session_.cancel_edit(context);
        gizmo_was_using_ = false;
        return;
    }
    GameObject* selected = selected_game_object();
    const TransformComponent* selected_component = selected ? selected->component<TransformComponent>() : nullptr;
    if (gizmo_session() && (!selected_component || selected->id() != edit_session_.descriptor().game_object_id)) {
        edit_session_.cancel_edit(context);
        gizmo_cancelled_until_release_ = true;
    }
    if (!selected_component) { gizmo_was_using_ = false; return; }
    const InspectorTransformTarget target{context.command_scope(), selected->id()};
    ImGuizmo::SetOrthographic(false);
    ImGuizmo::SetGizmoSizeClipSpace(0.12f);
    ImGuizmo::SetDrawlist(ImGui::GetWindowDrawList());
    ImGuizmo::SetRect(
        scene_viewport_min_.x,
        scene_viewport_min_.y,
        scene_viewport_size_.x,
        scene_viewport_size_.y);

    glm::mat4 model_matrix = selected_component->world_transform();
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
        const auto operation = gizmo_operation_ == ImGuizmo::ROTATE ? TransformCommandOperation::Rotation :
            gizmo_operation_ == ImGuizmo::SCALE ? TransformCommandOperation::Scale : TransformCommandOperation::Position;
        const auto result = InspectorEditController::begin(*scene_,command_stack_,edit_session_,context,
            target,EditorEditSource::Gizmo,operation);
        if (result.cancelled_ui_drag) { ui_editor_drag_object_ = {}; ui_editor_resize_handle_ = -1; }
        if (!result.command.success) {
            gizmo_cancelled_until_release_ = true;
            if (!result.command.reported) SENTWIN_ERROR("Cannot begin Gizmo Transform edit: {}",result.command.error);
        }
    }
    if (gizmo_session() && ImGui::IsKeyPressed(ImGuiKey_Escape,false)) {
        edit_session_.cancel_edit(context);
        gizmo_cancelled_until_release_ = true;
    } else if (changed && gizmo_session() && !gizmo_cancelled_until_release_) {
        const auto result = InspectorEditController::preview_world(*scene_,edit_session_,context,target,model_matrix);
        if (!result.success) {
            gizmo_cancelled_until_release_ = true;
            if (!result.reported) SENTWIN_ERROR("Cannot update Gizmo Transform edit: {}",result.error);
        }
    }
    if (!using_gizmo && gizmo_session()) {
        const auto result = InspectorEditController::finish_active(scene_,command_stack_,edit_session_,context);
        if (!result.command.success && !result.command.reported)
            SENTWIN_ERROR("Cannot finish Gizmo Transform edit: {}",result.command.error);
    }
    gizmo_was_using_ = using_gizmo;
}

RenderProxySelectionId EditorLayer::scene_object_at(const ImVec2& mouse_position) const {
    if (scene_ == nullptr ||
        scene_viewport_size_.x <= 1.0f ||
        scene_viewport_size_.y <= 1.0f) {
        return {};
    }

    const auto ray = sentwin::math::host_ray({scene_view_matrix_, scene_projection_matrix_},
        {{{scene_viewport_min_.x,scene_viewport_min_.y},{scene_viewport_size_.x,scene_viewport_size_.y}},
            {scene_texture_size_.x,scene_texture_size_.y},scene_texture_id_ != ImTextureID_Invalid},
        {mouse_position.x,mouse_position.y});
    if (!ray) return {};
    const auto& ray_origin = ray.value->origin;
    const auto& ray_direction = ray.value->direction;

    RenderProxySelectionId closest_selection;
    float closest_distance = std::numeric_limits<float>::max();
    const SceneRenderData& render_data = scene_->extract_render_data();
    for (const SceneMeshRenderData& object : render_data.mesh_renderers) {
        const GameObject* game_object =
            scene_->game_object(object.game_object_id);
        if (!object.mesh_ready || !object.world_bounds.valid() ||
            !sentwin::editor::scene_picking_candidate_allowed({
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
        if (!sentwin::editor::scene_picking_candidate_allowed({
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
                if (!range.metadata) continue;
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
                if (!range.metadata->chunks.empty()) {
                    // Chunk bounds are cached in RenderProxy and already
                    // include the ModelNode world Transform.
                    if (range.submesh_index != 0) continue;
                    for (const Aabb& bounds : range.chunk_world_bounds)
                        test_world_bounds(bounds);
                } else {
                    const auto& submeshes = range.metadata->submeshes;
                    if (range.submesh_index < submeshes.size()) {
                        test_world_bounds(
                            submeshes[range.submesh_index].bounds.transformed(
                                node.transform));
                    }
                }
            }
        }
    }

    return closest_selection;
}

void EditorLayer::select_scene_object_at(const ImVec2& mouse_position) {
    const auto hit = scene_object_at(mouse_position);
    if (!hit.valid()) return;
    select_game_object(hit.game_object_id);
    hierarchy_panel_.reveal_selection(scene_, selection_);
}

void EditorLayer::draw_physics_debug_overlay() {
    if (!physics_debug_draw_enabled_ || !scene_ || !scene_view_visible_ ||
        scene_viewport_size_.x <= 1.0f || scene_viewport_size_.y <= 1.0f)
        return;

    constexpr std::size_t kMaximumSnapshotBodies = 4096;
    constexpr std::size_t kMaximumDrawnBodies = 256;
    constexpr int kSphereSegments = 24;
    const glm::mat4 view_projection = scene_projection_matrix_ * scene_view_matrix_;
    const auto projection = sentwin::math::prepare_camera_projection({scene_view_matrix_,scene_projection_matrix_});
    if (!projection) return;
    const ImVec2 viewport_max = scene_viewport_min_ + scene_viewport_size_;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->PushClipRect(scene_viewport_min_, viewport_max, true);

    const auto project = [&](const glm::vec3& world, ImVec2& screen) {
        const glm::vec4 clip = view_projection * glm::vec4(world, 1.0f);
        if (clip.w <= 0.001f || !std::isfinite(clip.w)) return false;
        const auto projected=sentwin::math::world_to_screen(*projection.value,
            {{scene_viewport_min_.x,scene_viewport_min_.y},{scene_viewport_size_.x,scene_viewport_size_.y}},world);
        // Preserve debug overlay's device-depth check and its independent .001 w guard.
        if (!projected || !projected.value->inside_depth) return false;
        screen = {projected.value->point.pixels.x,projected.value->point.pixels.y};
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
    const auto draw_body = [&](const sentwin::physics::PhysicsBodyDescriptor& descriptor,
                               const glm::vec3& center, const glm::quat& rotation,
                               bool sleeping) {
        if (drawn >= kMaximumDrawnBodies) return;
        const glm::vec3 extents(descriptor.box_half_extent[0],
            descriptor.box_half_extent[1], descriptor.box_half_extent[2]);
        const float radius = descriptor.shape == sentwin::physics::PhysicsShapeType::Sphere
            ? descriptor.sphere_radius : glm::length(extents);
        if (!std::isfinite(radius) || !visible(center, radius)) return;
        ++drawn;
        ImU32 color = descriptor.is_trigger ? IM_COL32(245, 90, 210, 225) :
            descriptor.motion == sentwin::physics::PhysicsMotionType::Dynamic
                ? IM_COL32(80, 220, 110, 225) :
            descriptor.motion == sentwin::physics::PhysicsMotionType::Kinematic
                ? IM_COL32(80, 165, 245, 225) :
                IM_COL32(245, 195, 75, 225);
        if (sleeping) color = IM_COL32(130, 140, 145, 125);
        const auto point = [&](const glm::vec3& local) {
            return center + rotation * local;
        };
        if (descriptor.shape == sentwin::physics::PhysicsShapeType::Box) {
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
            sentwin::physics::PhysicsWorldStatus::Ready &&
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
        sentwin::editor::EditorPlayState::Edit) {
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
            sentwin::physics::PhysicsBodyDescriptor descriptor;
            descriptor.motion = !rigidbody ? sentwin::physics::PhysicsMotionType::Static :
                rigidbody->motion_type() == RigidbodyMotionType::Kinematic
                    ? sentwin::physics::PhysicsMotionType::Kinematic :
                      sentwin::physics::PhysicsMotionType::Dynamic;
            descriptor.is_trigger = collider->is_trigger();
            if (box) {
                const auto extents = box_world_half_extents(box->size(), scale);
                if (!extents) continue;
                descriptor.shape = sentwin::physics::PhysicsShapeType::Box;
                for (int i = 0; i < 3; ++i) descriptor.box_half_extent[i] = (*extents)[i];
            } else {
                const auto radius = sphere_world_radius(sphere->radius(), scale);
                if (!radius) continue;
                descriptor.shape = sentwin::physics::PhysicsShapeType::Sphere;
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
    const float radius = scene_view_gizmo_radius;
    const float padding = scene_view_gizmo_padding;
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
                SENTWIN_ERROR("Cannot open Input Action Asset '{}': {}",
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
            SENTWIN_ERROR(
                "Prefab 已保存，但源对象关联失败：资产注册未成功。{}",
                creation.user_error);
            continue;
        }
        const auto valid = sentwin::editor::validate_hierarchy_prefab_save_request(
            request, current_command_scope(), authoring_edits_allowed(),
            [this](const GameObjectId& id) {
                return scene_ && scene_->game_object(id) != nullptr;
            });
        if (!valid.success ||
            valid.category == sentwin::editor::EditorCommandStatus::Cancelled) {
            SENTWIN_ERROR("Prefab 已保存，但源对象关联失败：{}", valid.error);
            continue;
        }
        const auto linked = sentwin::editor::PrefabSourceLinkService::link_existing_subtree(
            *scene_, creation, 1);
        if (!linked.success()) {
            SENTWIN_ERROR("Prefab 已保存，但源对象关联失败：{}", linked.diagnostic);
            continue;
        }
        record_external_scene_mutation("Link source GameObject to Prefab");
        SENTWIN_INFO("源对象已关联为 Prefab 实例：'{}'", creation.final_path.string());
        SENTWIN_TRACE(
            "PrefabSourceLinked AssetUuid={} Root={} Nodes={} Path='{}'",
            linked.identity.prefab_asset_uuid.uuid,
            linked.identity.instance_root_id.value(), linked.identity.nodes.size(),
            creation.final_path.string());
    }
    if (refreshed) build_settings_model_.invalidate_assets();
    const auto processed_asset_events=project_panel_.take_processed_asset_events();
    sync_published_model_prefabs(std::ranges::any_of(processed_asset_events,
        [](const auto& event) { return event.type == ProjectAssetEventType::ImportCompleted; }));
    if((refreshed || !processed_asset_events.empty()) && scene_ && asset_preview_session_.service())
        asset_preview_session_.replace_registry(sentwin::editor::preview::create_project_preview_registry(scene_->asset_manager()));
    for (const ProjectAssetEvent& event :
         processed_asset_events) {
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
                SENTWIN_WARN("Marked {} ScriptComponent(s) Missing Script for Asset uuid='{}'",
                    affected, event.guid_hint);
            }
        }
        const auto prefab_path = event.type == ProjectAssetEventType::Moved
            ? event.destination : event.path;
        if (prefab_path.extension() == ".prefab" || prefab_path.extension() == ".nprefab")
            model_prefab_sync_requested_ = true;
        if (scene_ && authoring_edits_allowed() &&
            (prefab_path.extension() == ".prefab" || prefab_path.extension() == ".nprefab") &&
            event.type != ProjectAssetEventType::Deleted &&
            event.type != ProjectAssetEventType::DeleteCompleted) {
            sentwin::scene::PrefabData updated;
            std::string error;
            if (sentwin::assets::PrefabAssetSerializer::load(prefab_path, updated, &error)) {
                const auto generation = sentwin::scene::PrefabInstanceSyncService::next_source_generation(
                    *scene_, updated.asset_uuid);
                const auto synced = sentwin::scene::PrefabInstanceSyncService::synchronize(
                    *scene_, updated, generation);
                if (synced.status == sentwin::scene::PrefabSyncStatus::StructuralConflict)
                    SENTWIN_WARN("Prefab update kept instance data: {} conflict(s)", synced.conflicts.size());
            }
        }
        if (scene_ && asset_preview_session_.service()) {
            // The UUID->path value snapshot is refreshed once for the batch above.
            // Model file events carry Source UUIDs, not the Model Artifact UUID
            // used by preview cache keys. Resolve ownership from value records,
            // including tombstones, so deletion also expires pending GPU work.
            using PreviewReason=sentwin::editor::preview::AssetPreviewInvalidationReason;
            const auto path_reason=event.type==ProjectAssetEventType::Moved ? PreviewReason::Moved :
                (event.type==ProjectAssetEventType::Deleted || event.type==ProjectAssetEventType::DeleteCompleted) ? PreviewReason::Deleted : PreviewReason::Modified;
            asset_preview_session_.service()->invalidate_resolved_path(project_context_.project_uuid,event.path,path_reason);
            const auto model_reason=event.type==ProjectAssetEventType::Moved?PreviewReason::Moved:
                event.type==ProjectAssetEventType::Deleted || event.type==ProjectAssetEventType::DeleteCompleted?
                PreviewReason::Deleted:PreviewReason::Modified;
            // Indexed source/artifact events already carry their resource UUID.
            // Only raw model source events need source->artifact ownership lookup;
            // avoid an O(all artifacts) walk for every verified mesh/texture row.
            const bool source_ownership_event=event.type==ProjectAssetEventType::MetaDeleted ||
                event.path.extension().empty() || sentwin::assets::model_source_format_from_extension(event.path.extension().string())!=sentwin::assets::ModelSourceFormat::Unknown;
            if(source_ownership_event)for(const auto& [uuid,artifact]:scene_->asset_manager().persistent_artifact_registry().entries()) {
                const auto source=artifact.source_path.is_absolute()?artifact.source_path:
                    project_context_.assets_root/artifact.source_path;
                if(artifact.type==sentwin::assets::AssetType::Texture &&
                    ((!event.guid_hint.empty() && artifact.source_uuid==event.guid_hint) || source.lexically_normal()==event.path.lexically_normal()))
                    asset_preview_session_.service()->invalidate_dependency(project_context_.project_uuid,uuid);
                if(artifact.type==sentwin::assets::AssetType::Model &&
                    ((!event.guid_hint.empty() && artifact.source_uuid==event.guid_hint) ||
                     source.lexically_normal()==event.path.lexically_normal() ||
                     (!event.destination.empty() && source.lexically_normal()==event.destination.lexically_normal())))
                    asset_preview_session_.service()->invalidate_asset(project_context_.project_uuid,uuid,model_reason);
            }
            if (!event.guid_hint.empty()) {
                using Reason = sentwin::editor::preview::AssetPreviewInvalidationReason;
                const auto reason = event.type == ProjectAssetEventType::Moved
                    ? Reason::Moved
                    : event.type == ProjectAssetEventType::Deleted ||
                      event.type == ProjectAssetEventType::DeleteCompleted
                        ? Reason::Deleted : Reason::Modified;
                asset_preview_session_.service()->invalidate_asset(
                    project_context_.project_uuid, event.guid_hint, reason);
                asset_preview_session_.service()->invalidate_dependency(project_context_.project_uuid,event.guid_hint);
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
                SENTWIN_WARN(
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

void EditorLayer::sync_published_model_prefabs(bool force) {
    model_prefab_sync_requested_ |= force;
    if (!scene_commands_allowed() || edit_session_.active() || scene_->asset_manager().project_context().runtime_read_only)
        return;
    const auto scene_scope = scene_->runtime_scene_scope();
    const auto registry = scene_->asset_manager().artifact_registry_generation();
    if (!model_prefab_sync_requested_ && model_prefab_sync_scene_ == scene_scope &&
        model_prefab_sync_registry_ == registry) return;
    model_prefab_sync_requested_ = false;
    model_prefab_sync_scene_ = scene_scope;
    model_prefab_sync_registry_ = registry;
    const auto result = sentwin::scene::PrefabInstanceSyncService::synchronize_generated_models(*scene_);
    if (result.instances_updated) {
        // Commands contain pre-merge snapshots (including prefab and mesh
        // generations). Keep current authored values and start a new history.
        command_stack_.clear();
        record_external_scene_mutation("Synchronize reimported Model Prefabs");
        validate_selection();
        SENTWIN_INFO("Model Prefab reimport merged {} Scene instance(s); Scene Undo history reset",
            result.instances_updated);
    }
    for (const auto& conflict : result.conflicts)
        SENTWIN_WARN("Model Prefab asset was published; Scene instance {}: {}",
            conflict.instance_root_id.value(), conflict.diagnostic);
}

void EditorLayer::draw_project_diagnostics() {
    using namespace sentwin::editor;
    const auto current_scope = [this] {
        return DiagnosticsProjectScope{project_context_.project_uuid,
            project_lifecycle_ ? project_lifecycle_->operation_token() : 0};
    };
    const auto scope = current_scope();
    project_diagnostics_panel_.draw(scope, [this, scope] {
        ProjectDiagnosticsView view;
        view.scope = scope;
        view.project = {project_context_.project_name,
            project_context_.project_file, project_context_.assets_root,
            project_context_.library_root, project_context_.logs_root,
            project_context_.temp_root, project_context_.project_settings_root,
            scene_document_.path()};
        view.physics_debug = {physics_debug_draw_enabled_,
            physics_debug_contacts_enabled_, physics_debug_raycast_enabled_};
        view.status = project_diagnostics_status_;
        const auto* world = physics_runtime_session_ ? &physics_runtime_session_->world() : nullptr;
        if (world && world->status() == sentwin::physics::PhysicsWorldStatus::Ready) {
            const auto counts = world->debug_counters();
            view.physics = DiagnosticsPhysicsInfo{counts.total, counts.static_count,
                counts.dynamic_count, counts.kinematic_count, counts.sleeping_count,
                counts.contact_pair_count, physics_runtime_session_->completed_steps(),
                physics_dropped_substeps_, physics_step_milliseconds_};
        }
        if (scene_) {
            const auto& assets = scene_->asset_manager();
            DiagnosticsRegistryInfo registry;
            registry.asset_indices_valid = assets.asset_registry().validate_indices(&registry.asset_error);
            registry.artifact_indices_valid = assets.artifact_registry().validate_indices(&registry.artifact_error);
            registry.assets = assets.asset_registry().size();
            registry.artifacts = assets.artifact_registry().size();
            registry.persistent = assets.persistent_artifact_registry().entries().size();
            for (const auto& [uuid, entry] : assets.persistent_artifact_registry().entries())
                if (entry.state != sentwin::assets::ArtifactLifecycleState::Valid)
                    ++registry.lifecycle_issues;
            view.registry = std::move(registry);
        }
        return view;
    }, [this, &current_scope](const DiagnosticsOperation& request) -> std::optional<std::string> {
        if (request.scope != current_scope()) return std::nullopt;
        if (project_lifecycle_ &&
            (project_lifecycle_->state() == EditorProjectState::Closing ||
             project_lifecycle_->state() == EditorProjectState::Closed))
            return std::nullopt;
        switch (request.kind) {
        case DiagnosticsOperationKind::OpenProjectDirectory:
            open_project_directory(project_context_.project_root);
            return std::nullopt;
        case DiagnosticsOperationKind::OpenLogsDirectory:
            open_project_directory(project_context_.logs_root);
            return std::nullopt;
        case DiagnosticsOperationKind::RebuildRegistry:
            project_panel_.request_registry_rebuild();
            project_diagnostics_status_ = "Registry rebuild requested.";
            break;
        case DiagnosticsOperationKind::CleanCache: {
            uint64_t bytes = 0;
            size_t entries = 0;
            std::string error;
            if (project_panel_.clean_project_cache(&bytes, &entries, &error))
                project_diagnostics_status_ = "Cache cleaned: " + std::to_string(entries) + " entries removed.";
            else
                project_diagnostics_status_ = "Cache cleanup failed: " + error;
            break;
        }
        }
        return project_diagnostics_status_;
    }, [this, scope, &current_scope](const PhysicsDebugOptions& options) {
        if (scope != current_scope()) return;
        physics_debug_draw_enabled_ = options.draw;
        physics_debug_contacts_enabled_ = options.contacts;
        physics_debug_raycast_enabled_ = options.raycast;
    });
}

void EditorLayer::request_close_input_actions_editor() {
    if (!input_actions_editor_.open()) return;
    if (input_actions_editor_.dirty()) {
        input_actions_close_requested_ = true;
        ImGui::OpenPopup("Unsaved Input Actions");
    } else {
        input_actions_editor_.close(
            sentwin::editor::InputActionsCloseDecision::Discard);
        input_actions_editor_open_ = false;
    }
}

void EditorLayer::draw_input_actions_editor() {
    using namespace sentwin::input;
    using sentwin::editor::InputActionsCloseDecision;
    if (!input_actions_editor_.open()) return;

    bool window_open = input_actions_editor_open_;
    std::string title = "Input Actions - " +
        sentwin::core::path_to_utf8(input_actions_editor_.path().filename());
    if (input_actions_editor_.dirty()) title += " *";
    title += "###SenTwinInputActionsEditor";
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
        [this](const sentwin::editor::ScriptCompileDiagnostic& diagnostic) {
            const auto result = project_panel_.open_script_source(diagnostic.asset_uuid, diagnostic.path);
            if (!result.success) SENTWIN_WARN("Cannot open script source: {}", result.message);
        });
}

bool EditorLayer::assign_material_to_object(
    const GameObjectId& object_id, const std::filesystem::path& path) {
    if (!scene_ || !authoring_edits_allowed()) return false;
    auto context = command_context();
    const auto result = sentwin::editor::InspectorResourceController::assign_path(
        *scene_,command_stack_,edit_session_,context,
        {context.command_scope(),object_id,sentwin::editor::InspectorResourceKind::Material},path,true);
    if (result.cancelled_ui_drag) { ui_editor_drag_object_ = {}; ui_editor_resize_handle_ = -1; }
    if (!result.command.success && !result.command.reported)
        SENTWIN_ERROR("Cannot bind Material: {}",result.command.error);
    return result.command.success;
}

bool EditorLayer::assign_model_to_object(
    const GameObjectId& object_id, const std::filesystem::path& path) {
    if (!scene_ || !authoring_edits_allowed()) return false;
    auto context = command_context();
    const auto result = sentwin::editor::InspectorResourceController::assign_path(
        *scene_,command_stack_,edit_session_,context,
        {context.command_scope(),object_id,sentwin::editor::InspectorResourceKind::Model},path,true);
    if (result.cancelled_ui_drag) { ui_editor_drag_object_ = {}; ui_editor_resize_handle_ = -1; }
    if (!result.command.success && !result.command.reported)
        SENTWIN_ERROR("Cannot bind Model: {}",result.command.error);
    return result.command.success;
}

void EditorLayer::accept_model_instance_drop(const ImGuiPayload& payload,
    const sentwin::editor::ModelDropLocation& location,std::optional<glm::vec3> world_position) {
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
    if(world_position && !sentwin::editor::finite_position(*world_position)) valid=false;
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
    const auto ray=sentwin::editor::model_drop_ray(scene_projection_matrix_*scene_view_matrix_,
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
        ?ray->origin+ray->direction*closest:sentwin::editor::model_drop_fallback(*ray);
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
    if(!model_uuid) { SENTWIN_WARN("Cannot place Model '{}': no usable imported Artifact; finish import first",sentwin::core::path_to_utf8(*path)); return; }
    const auto parent_id = request->location.parent;
    auto context = command_context();
    const auto name = sentwin::core::path_to_utf8(path->stem());
    const auto result = request->asset.generated_prefab
        ? hierarchy_controller_.place_model_prefab(*scene_, command_stack_, context, *model_uuid, name,
            request->location, request->world_position, request->asset.artifact_generation)
        : hierarchy_controller_.place_model(*scene_, selection_, command_stack_, context, *model_uuid, name,
            request->location, request->world_position);
    if (!result.success) {
        if (!result.reported) SENTWIN_WARN("Cannot place Model: {}", result.error);
        return;
    }
    // Selection is performed by the same CreateGameObjectCommand used elsewhere.
    for(auto ancestor=parent_id;ancestor.valid();) {
        hierarchy_panel_.force_open(ancestor);
        const auto* object=scene_->game_object(ancestor);
        if(!object) break;
        ancestor=object->parent_id();
    }
}



void EditorLayer::save_hierarchy_object_as_prefab(
    const sentwin::editor::HierarchyPrefabSaveRequest& request) {
    const auto validate = [this, &request]() {
        return sentwin::editor::validate_hierarchy_prefab_save_request(
            request, current_command_scope(), authoring_edits_allowed(),
            [this](const GameObjectId& id) {
                return scene_ && scene_->game_object(id) != nullptr;
            });
    };
    auto validation = validate();
    if (!validation.success ||
        validation.category == sentwin::editor::EditorCommandStatus::Cancelled) {
        if (validation.category != sentwin::editor::EditorCommandStatus::Cancelled)
            SENTWIN_WARN("Save as Prefab rejected: {}", validation.error);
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
        SENTWIN_ERROR("Save as Prefab failed: {}", error);
}

bool EditorLayer::create_prefab_from_game_object(
    const sentwin::editor::HierarchyPrefabSaveRequest& request,
    const std::filesystem::path& target,
    std::string* error) {
    const auto validation = sentwin::editor::validate_hierarchy_prefab_save_request(
        request, current_command_scope(), authoring_edits_allowed(),
        [this](const GameObjectId& id) {
            return scene_ && scene_->game_object(id) != nullptr;
        });
    if (!validation.success ||
        validation.category == sentwin::editor::EditorCommandStatus::Cancelled) {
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
    SENTWIN_TRACE(
        "PrefabCreationSavedPendingRegistry HierarchyTarget={} AssetUuid={} Path='{}' Nodes={} Status={}",
        request.object_id.value(), result.prefab_asset_uuid.uuid,
        result.final_path.string(),
        result.prefab_data ? result.prefab_data->nodes.size() : 0,
        static_cast<unsigned>(result.status));
    return true;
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
        SENTWIN_ERROR("New Scene is unavailable while Play Mode is active");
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
        SENTWIN_ERROR("Open Scene is unavailable while Play Mode is active");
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
    ImGui::TextUnformatted(sentwin::editor::i18n::text("Save changes before continuing?"));
    ImGui::Separator();
    if (ImGui::Button(sentwin::editor::i18n::text("Save"))) {
        if (save_current_scene()) {
            ImGui::CloseCurrentPopup();
            continue_pending_scene_action();
        }
    }
    ImGui::SameLine();
    if (ImGui::Button(sentwin::editor::i18n::text("Don't Save"))) {
        ImGui::CloseCurrentPopup();
        continue_pending_scene_action();
    }
    ImGui::SameLine();
    if (ImGui::Button(sentwin::editor::i18n::text("Cancel"))) {
        const bool cancelling_project_close =
            pending_scene_action_ == PendingSceneAction::Close;
        pending_scene_action_ = PendingSceneAction::None;
        pending_scene_path_.clear();
        if (cancelling_project_close && project_lifecycle_ != nullptr) {
            std::string error;
            if (!project_lifecycle_->cancel_close(&error))
                SENTWIN_TRACE("Project close cancellation ignored: {}", error);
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
    if (pending_scene_load_) pending_scene_load_->diagnostics.cancel_requested();
    pending_scene_load_.reset();
    scene_->create_empty_scene();
    begin_new_scene_generation({}, false);
    scene_revision_.initialize_clean();
    scene_document_.clear();
    reset_command_scope();
    selection_.clear();
    project_panel_.clear_selection();
    SENTWIN_INFO("Current Scene changed to a new Untitled Scene");
}

bool EditorLayer::save_current_scene() {
    if (!authoring_edits_allowed()) {
        SENTWIN_ERROR("Save Scene is unavailable while Play Mode is active");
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
        SENTWIN_ERROR(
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
        SENTWIN_ERROR("Save Scene As is unavailable while Play Mode is active");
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
    if (!sentwin::editor::EditorSceneSession::is_scene_path_in_assets(
            destination, project_context_.assets_root)) {
        SENTWIN_ERROR(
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
        SENTWIN_ERROR("Open Scene is unavailable while Play Mode is active");
        return false;
    }
    if (scene_ == nullptr) return false;
    if (!sentwin::editor::EditorSceneSession::is_scene_path_in_assets(
            path, project_context_.assets_root)) {
        SENTWIN_ERROR(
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
    if (pending_scene_load_) pending_scene_load_->diagnostics.cancel_requested(sentwin::core::diagnostics::TaskReason::Superseded);
    pending->diagnostics.queue(sentwin::core::diagnostics::TaskType::SceneValidate,
        {sentwin::core::diagnostics::diagnostic_identity(pending->project_uuid.c_str()), scene_->runtime_scene_scope(), pending->project_operation_token, request_generation});
    pending_scene_load_ = pending;
    std::thread([pending]() {
        sentwin::core::diagnostics::TaskExecution diagnostic_execution(pending->diagnostics);
        std::string error;
        const bool valid = Scene::validate_scene_file(pending->path, &error);
        {
            std::lock_guard lock(pending->mutex);
            pending->valid = valid;
            pending->error = std::move(error);
        }
        if (pending->diagnostics.cancellation_requested()) pending->diagnostics.finish(sentwin::core::diagnostics::TaskState::Cancelled,
            pending->diagnostics.cancellation_reason());
        else if (valid) pending->diagnostics.awaiting_commit();
        else pending->diagnostics.finish(sentwin::core::diagnostics::TaskState::Failed, sentwin::core::diagnostics::TaskReason::DataOrIoError);
        pending->ready.store(true, std::memory_order_release);
    }).detach();
    return true;
}

void EditorLayer::pump_scene_load_request() {
    const auto pending = pending_scene_load_;
    if (!pending || !pending->ready.load(std::memory_order_acquire)) return;
    pending_scene_load_.reset();
    if (!scene_load_requests_.is_current(pending->generation)) {
        pending->diagnostics.finish(sentwin::core::diagnostics::TaskState::Cancelled, sentwin::core::diagnostics::TaskReason::Superseded); return;
    }
    if (pending->project_uuid != project_context_.project_uuid ||
        (project_lifecycle_ != nullptr &&
         (project_lifecycle_->state() !=
              sentwin::editor::EditorProjectState::Loaded ||
          project_lifecycle_->operation_token() !=
              pending->project_operation_token)))
        return;
    bool valid = false;
    sentwin::core::diagnostics::TaskCommit diagnostic_commit(pending->diagnostics);
    std::string error;
    {
        std::lock_guard lock(pending->mutex);
        valid = pending->valid;
        error = pending->error;
    }
    if (!valid) {
        SENTWIN_ERROR(
            "Cannot open Scene '{}': {}", pending->path.string(), error);
        return;
    }
    if (scene_ == nullptr) return;
    cancel_active_component_property_transaction();
    if (!scene_->load_from_file(pending->path) ||
        !scene_load_requests_.is_current(pending->generation)) {
        SENTWIN_ERROR("Scene load failed: '{}'", pending->path.string());
        pending->diagnostics.finish(sentwin::core::diagnostics::TaskState::Failed, sentwin::core::diagnostics::TaskReason::PublicationRejected);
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
    SENTWIN_INFO("Current Scene changed to '{}'", pending->path.string());
    pending->diagnostics.finish(sentwin::core::diagnostics::TaskState::Completed);
}
