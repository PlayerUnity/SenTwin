#pragma once

#include "ModelImportJob.h"
#include "../assets/MaterialAsset.h"

#include <filesystem>
#include <array>
#include <optional>
#include <string>
#include <vector>

class AssetManager;

class EditorProjectPanel {
public:
    static constexpr const char* kMaterialDragPayload = "NEXUS_MATERIAL_PATH";
    static constexpr const char* kModelDragPayload = "NEXUS_MODEL_PATH";

    void set_asset_manager(AssetManager* asset_manager);
    bool draw();
    MaterialAsset* selected_material_asset();
    const std::filesystem::path& selected_asset_path() const;
    bool save_selected_material(std::string* error = nullptr) const;
    bool rename_selected_material_file(std::string* error = nullptr);
    bool load_material(
        const std::filesystem::path& path,
        MaterialAsset& asset,
        std::string* error = nullptr) const;
    std::vector<std::filesystem::path> material_asset_paths() const;
    std::vector<std::string> take_deleted_model_uuids();
    void clear_selection();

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
    void refresh_registry_and_selection();
    void create_material_asset();
    void import_model_asset();
    void import_model_asset_from_path(const std::filesystem::path& source);
    bool poll_model_import_job();
    void draw_model_import_progress();
    void finish_model_import(ModelImportJobResult result);
    void clean_unused_artifacts();
    void select_material(const std::filesystem::path& path);
    void reload_selected_material();
    void draw_directory_tree(const std::filesystem::path& path);
    void draw_entry(const std::filesystem::directory_entry& entry);

private:
    std::filesystem::path root_path_ = "assets";
    std::filesystem::path selected_asset_path_;
    std::optional<MaterialAsset> selected_material_;
    AssetManager* asset_manager_ = nullptr;
    std::filesystem::path pending_move_source_;
    std::filesystem::path pending_move_directory_;
    std::filesystem::path delete_candidate_path_;
    std::filesystem::path pending_delete_path_;
    std::filesystem::path rename_candidate_path_;
    std::filesystem::path pending_rename_destination_;
    std::array<char, 256> rename_buffer_{};
    std::vector<std::string> deleted_model_uuids_;
    ModelImportJob model_import_job_;
    std::filesystem::path active_import_source_;
    std::string last_import_status_;
    bool initialized_ = false;
};
