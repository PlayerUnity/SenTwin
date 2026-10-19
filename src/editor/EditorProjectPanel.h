#pragma once

#include "ModelImportJob.h"
#include "ModelDeleteJob.h"
#include "ProjectDirectoryCache.h"
#include "ProjectPanelState.h"
#include "ProjectDirectoryDisplayList.h"
#include "ProjectAssetInteractionController.h"
#include "AssetGridLayout.h"
#include "ProjectAssetEventQueue.h"
#include "ProjectPrefabDropPolicy.h"
#include "EditorTaskViewModel.h"
#include "ScriptCompilationService.h"
#include "ScriptSourceMonitor.h"
#include "ScriptCompilationFeedback.h"
#include "preview/AssetPreviewTypes.h"
#include "../assets/MaterialAsset.h"
#include "../assets/import/ModelAssetDeletionService.h"
#include "../assets/prefab/PrefabCreationService.h"
#include "../core/ProjectContext.h"
#include "../core/PlatformShell.h"
#include "ProjectFileOperations.h"
#include "ModelAssetDrop.h"
#include "IEditorCommand.h"
#include <future>

#include <filesystem>
#include <functional>
#include <array>
#include <chrono>
#include <optional>
#include <map>
#include <string>
#include <vector>
#include <utility>
#include <deque>

class AssetManager;
class Scene;

enum class ModelDeleteUiState : uint8_t {
    Idle,
    RuntimeDetached,
    DeletingFiles,
    CommittingRegistry,
    CleaningRuntimeResources,
    Completed,
    Failed,
};

class EditorProjectPanel {
public:
    void set_file_mutation_guard(std::function<bool(const std::filesystem::path&)> guard) { file_mutation_guard_ = std::move(guard); }
    struct AssetPreviewUiStats {
        std::uint64_t visible_asset_count = 0;
        std::uint64_t preview_requested = 0;
        std::uint64_t preview_cache_hit = 0;
        std::uint64_t preview_ready = 0;
        std::uint64_t preview_failed = 0;
    };
    using AssetPreviewQuery = std::function<
        nexus::editor::preview::AssetPreviewQueryResult(
            nexus::editor::preview::AssetPreviewRequest)>;
    using AssetPreviewTextureResolver = std::function<std::uint64_t(
        nexus::editor::preview::AssetPreviewHandle)>;
    struct GameObjectPrefabDropResult {
        bool success = false;
        std::string message;
    };
    using GameObjectPrefabDropHandler = std::function<
        GameObjectPrefabDropResult(
            const GameObjectId&, const std::filesystem::path&)>;

    static constexpr const char* kMaterialDragPayload = "NEXUS_MATERIAL_PATH";
    static constexpr const char* kModelDragPayload = "MODEL_ASSET_UUID";
    std::optional<std::filesystem::path> resolve_model_drag(const void* data, size_t size) const;
    void set_model_drag_scene_generation(uint64_t generation) { model_drag_scene_generation_=generation; }
    void set_hierarchy_drag_scope(nexus::editor::EditorCommandScope scope) { hierarchy_drag_scope_=std::move(scope); }
    static constexpr const char* kProjectAssetDragPayload =
        "NEXUS_PROJECT_ASSET_PATH";

    void set_asset_manager(AssetManager* asset_manager);
    void queue_external_file_drop(std::vector<std::filesystem::path> paths, float x, float y);
    void set_game_object_prefab_drop_handler(
        GameObjectPrefabDropHandler handler) {
        game_object_prefab_drop_handler_ = std::move(handler);
    }
    void set_asset_preview_bridge(
        AssetPreviewQuery query,
        AssetPreviewTextureResolver texture_resolver,
        std::uint64_t project_lifecycle_operation_token, AssetPreviewQuery cached_query = {});
    const AssetPreviewUiStats& asset_preview_ui_stats() const {
        return asset_preview_ui_stats_;
    }
    void set_project_context(const nexus::core::ProjectContext& context);
    void set_script_compilation_service(
        nexus::editor::ScriptCompilationService* service) noexcept {
        script_compilation_service_ = service
            ? service : &owned_script_compilation_service_;
    }
    void detach_script_compilation_service_after_close(
        bool success, std::string diagnostic = {});
    void set_script_compilation_context(
        const nexus::core::EditorRuntimeContext& editor_context,
        std::uint64_t project_generation);
    bool draw();
    MaterialAsset* selected_material_asset();
    const std::filesystem::path& selected_asset_path() const;
    const std::filesystem::path& missing_selected_asset_path() const { return missing_selected_asset_path_; }
    std::optional<nexus::editor::preview::AssetPreviewRequest>
        selected_asset_preview_request(
            std::uint32_t width,
            std::uint32_t height,
            std::uint64_t preview_settings_generation) const;
    std::optional<nexus::editor::preview::AssetPreviewQueryResult>
        query_asset_preview(
            nexus::editor::preview::AssetPreviewRequest request) const;
    std::uint64_t resolve_asset_preview_texture(
        nexus::editor::preview::AssetPreviewHandle handle) const;
    // Read-only UUID-based request construction for editor UI consumers. Uses
    // the same service keys/generations as Project and Inspector, without I/O.
    std::optional<nexus::editor::preview::AssetPreviewRequest>
        texture_preview_request(const std::string& uuid, std::uint32_t extent) const;
    bool save_selected_material(std::string* error = nullptr);
    bool rename_selected_material_file(std::string* error = nullptr);
    bool load_material(
        const std::filesystem::path& path,
        MaterialAsset& asset,
        std::string* error = nullptr) const;
    std::vector<std::filesystem::path> material_asset_paths() const;
    std::vector<std::filesystem::path> model_asset_paths() const;
    std::vector<std::string> take_deleted_model_uuids();
    void report_model_runtime_detached(
        const std::string& model_uuid,
        double milliseconds,
        size_t cleanup_queued,
        uint64_t cleanup_queued_bytes);
    std::optional<std::filesystem::path> take_scene_open_request();
    std::optional<std::filesystem::path> take_input_actions_open_request() {
        return std::exchange(pending_input_actions_open_, std::nullopt);
    }
    bool take_scene_create_request();
    void clear_selection();
    void show_game_object_inspector() { state_.inspector_source = InspectorSelectionSource::GameObject; }
    InspectorSelectionSource inspector_source() const { return state_.inspector_source; }
    const ProjectPanelState& panel_state() const { return state_; }
    const AssetGridLayout& asset_grid_layout() const { return asset_grid_layout_; }
    void notify_asset_created(const std::filesystem::path& path);
    nexus::assets::PrefabCreationResult create_prefab_asset(
        const Scene& scene,
        const GameObjectId& root_id,
        const std::filesystem::path& target_path,
        std::optional<AssetHandle> prefab_asset_uuid = std::nullopt);
    std::vector<nexus::assets::PrefabCreationResult>
        take_prefab_creation_results();
    void select_asset(const std::filesystem::path& path);
    bool submit_asset_event(ProjectAssetEvent event);
    std::vector<ProjectAssetEvent> take_processed_asset_events();
    std::vector<nexus::editor::EditorTaskViewModel> background_tasks() const;
    nexus::editor::ScriptCompilationSnapshot script_compilation_snapshot() const;
    nexus::editor::ScriptCompileJobState script_compile_state() const;
    void configure_script_refresh(const std::filesystem::path& script_core);
    void update_script_refresh(bool window_focused, bool playing);
    bool scripts_ready_for_play(std::string& diagnostic);
    nexus::editor::ScriptCompilationFeedback script_feedback() const;
    const std::vector<nexus::editor::ScriptCompileDiagnostic>&
        script_compile_diagnostics() const;
    const nexus::assets::AssetRegistry* asset_registry() const;
    nexus::core::PlatformShellResult open_script_source(
        const std::string& asset_uuid,
        const std::filesystem::path& diagnostic_path = {}) const;
    void cancel_background_task(const std::string& task_id);
    void locate_asset(const std::string& asset_uuid);
    void begin_project_close();
    void request_registry_rebuild();
    bool clean_project_cache(
        uint64_t* removed_bytes = nullptr,
        size_t* removed_entries = nullptr,
        std::string* error = nullptr);
    std::filesystem::path session_directory() const;
    void restore_session_directory(const std::filesystem::path& directory);

private:
    void ensure_assets_directory();
    void draw_context_menu();
    void draw_common_file_actions(const std::filesystem::path& path, bool directory, bool mutate,bool delete_action=true);
    void open_project_entry(const std::filesystem::path& path, bool directory);
    void request_folder_rename(const std::filesystem::path& path);
    bool start_file_operation(const std::filesystem::path& source, const std::filesystem::path& destination, bool remove);
    bool poll_file_operation();
    bool file_operation_busy() const { return file_operation_.valid(); }
    void request_create_folder(const std::filesystem::path& parent);
    void draw_create_folder_popup();
    void consume_external_file_drop(const std::filesystem::path& directory, bool window_background = false);
    void draw_delete_confirmation();
    void request_selection_delete();
    void draw_batch_delete_confirmation();
    void advance_batch_delete();
    void draw_rename_popup();
    void accept_material_drop(const std::filesystem::path& destination_directory);
    void reject_game_object_prefab_drop(const char* reason);
    bool process_pending_file_operations();
    bool move_model_asset(
        const std::filesystem::path& source,
        const std::filesystem::path& destination,
        std::string* error);
    void create_material_asset();
    void create_csharp_script_asset();
    void draw_create_script_popup();
    std::filesystem::path create_script_directory_;
    std::array<char, 128> create_script_name_{};
    bool create_script_requested_ = false;
    std::string create_script_error_;
    void create_input_action_asset();
    void notify_refreshed_csharp_changes();
    void import_model_asset(const std::filesystem::path& directory = {});
    void import_model_asset_from_path(const std::filesystem::path& source,
        const std::filesystem::path& directory = {});
    bool poll_model_import_job();
    bool poll_model_delete_job();
    void draw_model_import_progress();
    void draw_model_delete_progress();
    void retry_failed_model_delete();
    void rebuild_registries();
    void finish_model_import(ModelImportJobResult result);
    void finish_model_delete(ModelDeleteJobResult result);
    bool process_asset_events();
    void clean_unused_artifacts();
    void select_material(const std::filesystem::path& path, bool additive = false, bool update_selection = true);
    void reload_selected_material();
    void invalidate_directory_cache(const std::filesystem::path& directory);
    void draw_directory_tree(const std::filesystem::path& path);
    void draw_asset_grid();
    void record_asset_selection(const std::filesystem::path& path, bool additive = false);
    void draw_entry(const ProjectDirectoryDisplayEntry& entry,
        std::span<const ProjectDirectoryDisplayEntry> entries);
    void synchronize_asset_selection(std::span<const ProjectDirectoryDisplayEntry> entries);
    void remove_deleted_asset_selection(const std::filesystem::path& path);
    void refresh_asset_selection_identity(const std::filesystem::path& path);
    std::optional<nexus::editor::preview::AssetPreviewQueryResult>
        query_visible_texture_preview(
            const std::filesystem::path& path,
            bool visible);
    std::optional<nexus::editor::preview::AssetPreviewRequest>
        build_asset_preview_request(
            const std::filesystem::path& path,
            std::uint32_t width,
            std::uint32_t height,
            std::uint64_t preview_settings_generation) const;

private:
    nexus::core::ProjectContext project_context_{};
    std::future<nexus::editor::ProjectFileOperationResult> file_operation_;
    std::shared_ptr<std::atomic_bool> file_operation_cancel_;
    std::uint64_t file_operation_generation_ = 0, project_file_generation_ = 0;
    std::uint64_t model_drag_generation_ = 0;
    std::uint64_t model_drag_scene_generation_ = 0;
    nexus::editor::EditorCommandScope hierarchy_drag_scope_;
    std::function<bool(const std::filesystem::path&)> file_mutation_guard_;
    std::filesystem::path context_item_path_, folder_rename_path_, cut_asset_path_;
    bool context_popup_requested_ = false;
    std::array<char, 256> folder_rename_name_{};
    nexus::assets::MeshImportSettings import_settings_{};
    std::filesystem::path root_path_;
    ProjectPanelState state_;
    std::array<char,256> search_buffer_{};
    std::vector<std::filesystem::path> batch_delete_candidates_;
    std::deque<std::filesystem::path> batch_delete_queue_;
    std::uint64_t batch_delete_generation_=0;
    std::filesystem::path missing_selected_asset_path_;
    ProjectAssetInteractionController asset_interactions_;
    ProjectDirectoryDisplayList display_list_;
    AssetGridLayout asset_grid_layout_;
    std::size_t grid_total_asset_count_ = 0, grid_visible_cell_count_ = 0;
    double grid_build_ms_ = 0;
    std::map<std::string, ProjectAssetIdentity> selected_asset_identities_by_path_;
    float directory_tree_width_ = 200.f;
    // Resolved display path, not the selection identity. UUID selection survives moves.
    mutable std::filesystem::path selected_asset_path_;
    std::optional<MaterialAsset> selected_material_;
    AssetManager* asset_manager_ = nullptr;
    bool project_closing_ = false;
    struct ExternalFileDrop { std::vector<std::filesystem::path> paths; float x, y; };
    std::vector<ExternalFileDrop> external_file_drops_;
    std::deque<std::pair<std::filesystem::path,std::filesystem::path>> pending_external_imports_;
    std::filesystem::path create_folder_parent_;
    std::array<char,256> create_folder_name_{};
    std::string create_folder_error_;
    bool create_folder_focus_ = false, pending_folder_create_ = false;
    std::filesystem::path pending_move_source_;
    std::filesystem::path pending_move_directory_;
    std::filesystem::path delete_candidate_path_;
    bool delete_preview_ready_ = false;
    bool delete_preview_success_ = false;
    nexus::assets::ModelAssetDeletionPreview delete_preview_{};
    std::string delete_preview_error_;
    std::filesystem::path pending_delete_path_;
    std::string pending_delete_source_uuid_;
    std::string pending_delete_model_uuid_;
    std::filesystem::path rename_candidate_path_;
    std::optional<ProjectAssetIdentity> rename_identity_;
    bool rename_focus_requested_ = false;
    int rename_begin_frame_ = -1, rename_last_draw_frame_ = -1;
    std::filesystem::path pending_rename_destination_;
    std::filesystem::path pending_rename_source_;
    std::array<char, 256> rename_buffer_{};
    std::vector<std::string> deleted_model_uuids_;
    std::optional<std::filesystem::path> pending_scene_open_;
    std::optional<std::filesystem::path> pending_input_actions_open_;
    bool pending_scene_create_ = false;
    ModelImportJob model_import_job_;
    ModelDeleteJob model_delete_job_;
    std::filesystem::path active_import_source_;
    bool active_import_reimport_ = false;
    std::chrono::steady_clock::time_point import_started_at_{};
    std::filesystem::path active_delete_source_;
    std::string last_import_status_;
    ProjectDirectoryCache directory_cache_;
    ProjectAssetEventQueue asset_event_queue_;
    nexus::editor::ScriptCompilationService owned_script_compilation_service_;
    nexus::editor::ScriptSourceMonitor script_source_monitor_;
    bool script_refresh_focused_ = false, script_refresh_playing_ = false;
    bool script_play_check_started_ = false;
    std::chrono::steady_clock::time_point script_play_check_at_{};
    nexus::editor::ScriptCompilationService* script_compilation_service_ =
        &owned_script_compilation_service_;
    std::optional<nexus::editor::EditorTaskViewModel> closing_script_task_;
    std::vector<ProjectAssetEvent> processed_asset_events_;
    std::map<std::string, nexus::assets::ModelSourceMeta>
        pending_import_commits_;
    std::map<std::string, ModelDeleteJobResult>
        pending_delete_commits_;
    std::map<std::string, nexus::assets::PrefabCreationResult>
        pending_prefab_creation_commits_;
    std::vector<nexus::assets::PrefabCreationResult>
        completed_prefab_creations_;
    GameObjectPrefabDropHandler game_object_prefab_drop_handler_;
    int game_object_prefab_drop_frame_ = -1;
    ModelDeleteUiState delete_ui_state_ = ModelDeleteUiState::Idle;
    std::filesystem::path delete_ui_source_;
    std::string delete_ui_source_uuid_;
    std::string delete_ui_model_uuid_;
    std::string delete_ui_error_;
    double delete_runtime_detach_milliseconds_ = 0.0;
    double delete_click_to_runtime_detach_milliseconds_ = 0.0;
    size_t delete_cleanup_queued_ = 0;
    uint64_t delete_cleanup_queued_bytes_ = 0;
    std::chrono::steady_clock::time_point delete_click_time_{};
    std::chrono::steady_clock::time_point registry_refresh_started_at_{};
    unsigned delete_ui_settle_frames_ = 0;
    bool initialized_ = false;
    AssetPreviewQuery asset_preview_query_;
    AssetPreviewQuery asset_preview_cached_query_;
    AssetPreviewTextureResolver asset_preview_texture_resolver_;
    nexus::core::PlatformShell platform_shell_;
    std::uint64_t preview_project_lifecycle_token_ = 0;
    std::uint64_t preview_frame_ = 0;
    AssetPreviewUiStats asset_preview_ui_stats_{};
    std::map<std::string, std::string> texture_chain_trace_signatures_;
};
