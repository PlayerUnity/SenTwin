#pragma once

#include "ModelImportJob.h"
#include "ModelDeleteJob.h"
#include "ProjectDirectoryCache.h"
#include "ProjectAssetEventQueue.h"
#include "EditorTaskViewModel.h"
#include "../assets/MaterialAsset.h"
#include "../assets/import/ModelAssetDeletionService.h"
#include "../core/ProjectContext.h"

#include <filesystem>
#include <array>
#include <chrono>
#include <optional>
#include <map>
#include <string>
#include <vector>

class AssetManager;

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
    static constexpr const char* kMaterialDragPayload = "NEXUS_MATERIAL_PATH";
    static constexpr const char* kModelDragPayload = "NEXUS_MODEL_PATH";
    static constexpr const char* kProjectAssetDragPayload =
        "NEXUS_PROJECT_ASSET_PATH";

    void set_asset_manager(AssetManager* asset_manager);
    void set_project_context(const nexus::core::ProjectContext& context);
    bool draw();
    MaterialAsset* selected_material_asset();
    const std::filesystem::path& selected_asset_path() const;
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
    bool take_scene_create_request();
    void clear_selection();
    void notify_asset_created(const std::filesystem::path& path);
    bool submit_asset_event(ProjectAssetEvent event);
    std::vector<ProjectAssetEvent> take_processed_asset_events();
    std::vector<nexus::editor::EditorTaskViewModel> background_tasks() const;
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
    void draw_delete_confirmation();
    void draw_rename_popup();
    void accept_material_drop(const std::filesystem::path& destination_directory);
    bool process_pending_file_operations();
    bool move_model_asset(
        const std::filesystem::path& source,
        const std::filesystem::path& destination,
        std::string* error);
    void create_material_asset();
    void import_model_asset();
    void import_model_asset_from_path(const std::filesystem::path& source);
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
    void select_material(const std::filesystem::path& path);
    void reload_selected_material();
    void invalidate_directory_cache(const std::filesystem::path& directory);
    void draw_directory_tree(const std::filesystem::path& path);
    void draw_entry(const ProjectDirectoryCache::Entry& entry);

private:
    nexus::core::ProjectContext project_context_{};
    nexus::assets::MeshImportSettings import_settings_{};
    std::filesystem::path root_path_;
    std::filesystem::path selected_asset_path_;
    std::optional<MaterialAsset> selected_material_;
    AssetManager* asset_manager_ = nullptr;
    bool project_closing_ = false;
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
    std::filesystem::path pending_rename_destination_;
    std::array<char, 256> rename_buffer_{};
    std::vector<std::string> deleted_model_uuids_;
    std::optional<std::filesystem::path> pending_scene_open_;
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
    std::vector<ProjectAssetEvent> processed_asset_events_;
    std::map<std::string, nexus::assets::ModelSourceMeta>
        pending_import_commits_;
    std::map<std::string, ModelDeleteJobResult>
        pending_delete_commits_;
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
};
