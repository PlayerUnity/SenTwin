#include "EditorProjectPanel.h"
#include "../core/ProjectSettingsService.h"
#include "EditorTheme.h"

#include "../assets/AssetUuid.h"
#include "../assets/AssetManager.h"
#include "../assets/MaterialAssetSerializer.h"
#include "../assets/import/ModelAssetDeletionService.h"
#include "../assets/import/ModelImportService.h"
#include "../assets/import/ModelSourceMeta.h"
#include "../assets/import/ModelTextureDependency.h"
#include "../assets/artifact/PersistentArtifactRegistry.h"
#include "../core/Log.h"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <system_error>
#include <utility>
#include <vector>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <commdlg.h>
#endif

namespace {

std::string sanitized_asset_filename(std::string name) {
    constexpr std::string_view invalid_characters = "<>:\"/\\|?*";
    for (char& character : name) {
        if (invalid_characters.find(character) != std::string_view::npos ||
            static_cast<unsigned char>(character) < 32) {
            character = '_';
        }
    }
    while (!name.empty() && (name.back() == ' ' || name.back() == '.')) {
        name.pop_back();
    }
    const auto first = std::find_if_not(name.begin(), name.end(), [](unsigned char character) {
        return std::isspace(character) != 0;
    });
    name.erase(name.begin(), first);
    return name;
}

bool path_is_inside_root(
    const std::filesystem::path& root,
    const std::filesystem::path& candidate) {
    std::error_code error;
    std::filesystem::path normalized_root = std::filesystem::weakly_canonical(root, error);
    if (error) return false;
    std::filesystem::path normalized_candidate =
        std::filesystem::weakly_canonical(candidate, error);
    if (error) return false;

    auto root_component = normalized_root.begin();
    auto candidate_component = normalized_candidate.begin();
    for (; root_component != normalized_root.end();
         ++root_component, ++candidate_component) {
        if (candidate_component == normalized_candidate.end()) return false;
#ifdef _WIN32
        std::string left = root_component->string();
        std::string right = candidate_component->string();
        std::transform(left.begin(), left.end(), left.begin(), [](unsigned char character) {
            return static_cast<char>(std::tolower(character));
        });
        std::transform(right.begin(), right.end(), right.begin(), [](unsigned char character) {
            return static_cast<char>(std::tolower(character));
        });
        if (left != right) return false;
#else
        if (*root_component != *candidate_component) return false;
#endif
    }
    return true;
}

bool is_model_source(const std::filesystem::path& path) {
    std::string extension = path.extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
        [](unsigned char character) {
            return static_cast<char>(std::tolower(character));
        });
    return extension == ".fbx" || extension == ".obj" ||
        extension == ".gltf" || extension == ".glb";
}

std::string event_result_key(const std::filesystem::path& path) {
    std::string result = path.lexically_normal().generic_string();
#ifdef _WIN32
    std::transform(
        result.begin(), result.end(), result.begin(),
        [](unsigned char character) {
            return static_cast<char>(std::tolower(character));
        });
#endif
    return result;
}

std::optional<std::filesystem::path> choose_model_source_file() {
#ifdef _WIN32
    std::array<wchar_t, 32768> path_buffer{};
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.lpstrFile = path_buffer.data();
    dialog.nMaxFile = static_cast<DWORD>(path_buffer.size());
    dialog.lpstrFilter =
        L"Model Files (*.fbx;*.obj;*.gltf;*.glb)\0"
        L"*.fbx;*.obj;*.gltf;*.glb\0"
        L"All Files (*.*)\0*.*\0";
    dialog.nFilterIndex = 1;
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST |
        OFN_NOCHANGEDIR | OFN_EXPLORER;
    if (GetOpenFileNameW(&dialog) == TRUE) {
        return std::filesystem::path(path_buffer.data());
    }
#endif
    return std::nullopt;
}

} // namespace

void EditorProjectPanel::set_asset_manager(AssetManager* asset_manager) {
    asset_manager_ = asset_manager;
}

void EditorProjectPanel::set_project_context(
    const nexus::core::ProjectContext& context) {
    project_context_ = context;
    project_closing_ = false;
    root_path_ = context.assets_root;
    const auto project_settings =
        nexus::core::ProjectSettingsService::load(context).settings;
    import_settings_.preserve_node_hierarchy =
        project_settings.import_defaults.preserve_node_hierarchy;
    import_settings_.generate_missing_normals =
        project_settings.import_defaults.generate_missing_normals;
    import_settings_.generate_missing_tangents =
        project_settings.import_defaults.generate_missing_tangents;
    import_settings_.import_materials =
        project_settings.import_defaults.import_materials;
    import_settings_.import_textures =
        project_settings.import_defaults.import_textures;
    import_settings_.generate_mesh_chunks =
        project_settings.import_defaults.generate_mesh_chunks;
    import_settings_.max_triangles_per_chunk =
        project_settings.import_defaults.max_triangles_per_chunk;
    import_settings_.generate_lods =
        project_settings.import_defaults.generate_lods;
    import_settings_.lod_count =
        project_settings.import_defaults.lod_count;
    directory_cache_.request_full_rebuild();
}

void EditorProjectPanel::begin_project_close() {
    if (project_closing_) return;
    project_closing_ = true;
    if (model_import_job_.busy()) model_import_job_.request_cancel();
}

void EditorProjectPanel::request_registry_rebuild() {
    if (project_closing_) return;
    rebuild_registries();
}

bool EditorProjectPanel::clean_project_cache(
    uint64_t* removed_bytes,
    size_t* removed_entries,
    std::string* result_error) {
    if (removed_bytes) *removed_bytes = 0;
    if (removed_entries) *removed_entries = 0;
    if (project_closing_) {
        if (result_error) *result_error = "Project is closing";
        return false;
    }

    uint64_t bytes = 0;
    size_t entries = 0;
    std::error_code error;
    const std::filesystem::path temp_root = project_context_.temp_root;
    if (!temp_root.empty() && std::filesystem::is_directory(temp_root, error)) {
        for (const auto& entry :
             std::filesystem::directory_iterator(temp_root, error)) {
            if (error) break;
            if (entry.is_regular_file(error))
                bytes += entry.file_size(error);
            entries += static_cast<size_t>(
                std::filesystem::remove_all(entry.path(), error));
            if (error) break;
        }
    }
    if (error) {
        if (result_error)
            *result_error = "Cannot clean project Temp: " + error.message();
        return false;
    }

    nexus::assets::PersistentArtifactRegistry registry;
    const std::filesystem::path registry_path =
        project_context_.artifact_registry_path();
    std::string registry_error;
    if (!std::filesystem::exists(registry_path)) {
        if (result_error)
            *result_error = "Artifact Registry is unavailable; rebuild it first";
        return false;
    }
    if (!registry.load(registry_path, &registry_error) ||
        !registry.repair_from_disk(
            root_path_, project_context_.artifact_root(), &registry_error)) {
        if (result_error) *result_error = registry_error;
        return false;
    }
    std::vector<std::filesystem::path> removed_paths;
    const size_t artifacts = registry.clean_unused(
        project_context_.artifact_root(), &removed_paths);
    for (const auto& path : removed_paths) {
        std::error_code size_error;
        if (std::filesystem::is_regular_file(path, size_error))
            bytes += std::filesystem::file_size(path, size_error);
    }
    if (!registry.save(registry_path, &registry_error)) {
        if (result_error) *result_error = registry_error;
        return false;
    }
    entries += artifacts;
    if (asset_manager_) asset_manager_->reload_material_assets();
    directory_cache_.request_full_rebuild();
    if (removed_bytes) *removed_bytes = bytes;
    if (removed_entries) *removed_entries = entries;
    NEXUS_INFO(
        "Project cache cleaned: entries={}, bytes={}, Temp='{}', "
        "unusedArtifacts={}",
        entries, bytes, temp_root.string(), artifacts);
    return true;
}

std::filesystem::path EditorProjectPanel::session_directory() const {
    std::error_code error;
    if (!selected_asset_path_.empty() &&
        std::filesystem::is_directory(selected_asset_path_, error))
        return selected_asset_path_;
    if (!selected_asset_path_.empty()) return selected_asset_path_.parent_path();
    return root_path_;
}

void EditorProjectPanel::restore_session_directory(
    const std::filesystem::path& directory) {
    std::error_code error;
    if (!directory.empty() && path_is_inside_root(root_path_, directory) &&
        std::filesystem::is_directory(directory, error) && !error)
        selected_asset_path_ = directory;
}

bool EditorProjectPanel::draw() {
    ensure_assets_directory();
    bool refreshed = false;
    directory_cache_.update();

    ImGui::Begin("Project");

    poll_model_import_job();
    poll_model_delete_job();
    if (process_asset_events()) refreshed = true;
    const bool import_busy = model_import_job_.busy();
    const bool delete_busy = model_delete_job_.busy();
    const bool project_busy = import_busy || delete_busy || project_closing_;
    ImGui::BeginDisabled(project_busy);
    if (ImGui::Button("Refresh")) {
        if (asset_manager_) {
            asset_manager_->reload_material_assets();
        }
        directory_cache_.request_full_rebuild();
        registry_refresh_started_at_ = std::chrono::steady_clock::now();
        refreshed = true;
        reload_selected_material();
    }
    ImGui::EndDisabled();

    ImGui::SameLine();
    ImGui::TextDisabled(
        "%s%s",
        root_path_.string().c_str(),
        directory_cache_.rebuilding() ? " (Refreshing...)" : "");
    if (!project_busy) accept_material_drop(root_path_);
    draw_model_import_progress();
    draw_model_delete_progress();
    ImGui::Separator();

    draw_directory_tree(root_path_);
    draw_context_menu();
    draw_delete_confirmation();
    draw_rename_popup();

    if (!project_busy && process_pending_file_operations()) {
        refreshed = true;
    }

    ImGui::End();
    return refreshed;
}

MaterialAsset* EditorProjectPanel::selected_material_asset() {
    return selected_material_ ? &*selected_material_ : nullptr;
}

const std::filesystem::path& EditorProjectPanel::selected_asset_path() const {
    return selected_asset_path_;
}

bool EditorProjectPanel::save_selected_material(std::string* error) {
    if (!selected_material_ || selected_asset_path_.empty()) {
        if (error) {
            *error = "No Material asset is selected";
        }
        return false;
    }

    if (!MaterialAssetSerializer::save(
            *selected_material_, selected_asset_path_, error))
        return false;
    submit_asset_event({
        ProjectAssetEventType::Modified,
        selected_asset_path_,
        {},
        selected_material_->handle.uuid});
    return true;
}

bool EditorProjectPanel::rename_selected_material_file(std::string* error) {
    if (!selected_material_ || selected_asset_path_.empty()) {
        if (error) *error = "No Material asset is selected";
        return false;
    }
    const std::string filename = sanitized_asset_filename(selected_material_->name);
    if (filename.empty()) {
        if (error) *error = "Material name cannot produce an empty file name";
        return false;
    }
    const std::filesystem::path destination =
        selected_asset_path_.parent_path() /
        (filename + std::string(MaterialAssetSerializer::kFileExtension));
    if (destination == selected_asset_path_) {
        return true;
    }
    std::error_code filesystem_error;
    if (std::filesystem::exists(destination, filesystem_error)) {
        if (error) *error = "A file already exists at '" + destination.string() + "'";
        return false;
    }
    if (!MaterialAssetSerializer::save(*selected_material_, selected_asset_path_, error)) {
        return false;
    }
    std::filesystem::rename(selected_asset_path_, destination, filesystem_error);
    if (filesystem_error) {
        if (error) *error = "Cannot rename Material file: " + filesystem_error.message();
        return false;
    }
    NEXUS_INFO("Material file renamed: '{}' -> '{}' ({})",
        selected_asset_path_.string(), destination.string(), selected_material_->handle.uuid);
    directory_cache_.move(selected_asset_path_, destination);
    submit_asset_event({
        ProjectAssetEventType::Moved,
        selected_asset_path_,
        destination,
        selected_material_->handle.uuid});
    selected_asset_path_ = destination;
    return true;
}

bool EditorProjectPanel::load_material(
    const std::filesystem::path& path,
    MaterialAsset& asset,
    std::string* error) const {
    return MaterialAssetSerializer::load(path, asset, error);
}

std::vector<std::filesystem::path> EditorProjectPanel::material_asset_paths() const {
    std::vector<std::filesystem::path> paths;
    if (asset_manager_) {
        for (const nexus::assets::AssetRegistryEntry& entry :
             asset_manager_->asset_registry().entries()) {
            if (entry.type == nexus::assets::AssetType::Material) {
                paths.push_back(root_path_ / entry.relative_path);
            }
        }
        std::sort(paths.begin(), paths.end());
        return paths;
    }

    const std::filesystem::path materials_path = root_path_ / "materials";
    std::error_code error;
    if (!std::filesystem::exists(materials_path, error)) {
        return paths;
    }

    for (const std::filesystem::directory_entry& entry :
         std::filesystem::recursive_directory_iterator(materials_path, error)) {
        if (error) {
            break;
        }
        if (entry.is_regular_file() &&
            entry.path().extension() == MaterialAssetSerializer::kFileExtension) {
            paths.push_back(entry.path());
        }
    }

    std::sort(paths.begin(), paths.end());
    return paths;
}

std::vector<std::filesystem::path> EditorProjectPanel::model_asset_paths() const {
    std::vector<std::filesystem::path> paths;
    if (asset_manager_) {
        // Imported model identities live in the Artifact Registry.  The
        // source Asset Registry currently contains authored Project assets
        // such as materials, so querying it for AssetType::Model always
        // produced an empty picker even after a successful FBX/glTF import.
        // Resolve each model Artifact UUID back to its source path through
        // the persistent registry so the picker continues to bind the stable
        // model UUID while presenting the user-owned source file.
        std::set<std::filesystem::path> unique_paths;
        for (const auto& entry :
             asset_manager_->artifact_registry().entries()) {
            if (entry.type != nexus::assets::AssetType::Model ||
                entry.missing) {
                continue;
            }
            const auto source =
                asset_manager_->reference_source_path(entry.handle.uuid);
            if (!source || source->empty()) continue;
            unique_paths.insert(source->lexically_normal());
        }
        paths.assign(unique_paths.begin(), unique_paths.end());
    }
    std::sort(paths.begin(), paths.end());
    return paths;
}

std::vector<std::string> EditorProjectPanel::take_deleted_model_uuids() {
    std::vector<std::string> result = std::move(deleted_model_uuids_);
    deleted_model_uuids_.clear();
    return result;
}

void EditorProjectPanel::report_model_runtime_detached(
    const std::string& model_uuid,
    double milliseconds,
    size_t cleanup_queued,
    uint64_t cleanup_queued_bytes) {
    if (model_uuid != delete_ui_model_uuid_) return;
    delete_runtime_detach_milliseconds_ = milliseconds;
    delete_cleanup_queued_ = cleanup_queued;
    delete_cleanup_queued_bytes_ = cleanup_queued_bytes;
    if (delete_click_time_ !=
            std::chrono::steady_clock::time_point{}) {
        delete_click_to_runtime_detach_milliseconds_ =
            std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() -
                delete_click_time_).count();
    }
    if (model_delete_job_.busy())
        delete_ui_state_ = ModelDeleteUiState::DeletingFiles;
}

std::optional<std::filesystem::path>
EditorProjectPanel::take_scene_open_request() {
    auto request = std::move(pending_scene_open_);
    pending_scene_open_.reset();
    return request;
}

bool EditorProjectPanel::take_scene_create_request() {
    return std::exchange(pending_scene_create_, false);
}

void EditorProjectPanel::clear_selection() {
    selected_asset_path_.clear();
    selected_material_.reset();
}

void EditorProjectPanel::notify_asset_created(
    const std::filesystem::path& path) {
    submit_asset_event({ProjectAssetEventType::Created, path});
}

bool EditorProjectPanel::submit_asset_event(
    ProjectAssetEvent event) {
    if (project_closing_) return false;
    return asset_event_queue_.submit(std::move(event));
}

std::vector<ProjectAssetEvent>
EditorProjectPanel::take_processed_asset_events() {
    std::vector<ProjectAssetEvent> events =
        std::move(processed_asset_events_);
    processed_asset_events_.clear();
    return events;
}

void EditorProjectPanel::ensure_assets_directory() {
    if (initialized_) {
        return;
    }

    std::error_code error;
    std::filesystem::create_directories(root_path_ / "scenes", error);
    std::filesystem::create_directories(root_path_ / "materials", error);
    std::filesystem::create_directories(root_path_ / "meshes", error);
    std::filesystem::create_directories(root_path_ / "textures", error);
    std::filesystem::create_directories(root_path_ / "shaders", error);

    if (error) {
        NEXUS_ERROR("Failed to create assets directory '{}': {}",
            root_path_.string(),
            error.message());
    }

    initialized_ = true;
    directory_cache_.set_root(root_path_);
}

void EditorProjectPanel::draw_context_menu() {
    if (!ImGui::BeginPopupContextWindow(
            "ProjectContextMenu",
            ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems)) {
        return;
    }

    const bool project_busy = model_import_job_.busy() || model_delete_job_.busy();
    ImGui::BeginDisabled(project_busy);
    if (ImGui::BeginMenu("Create")) {
        if (ImGui::MenuItem("Scene")) {
            pending_scene_create_ = true;
        }
        if (ImGui::MenuItem("Material")) {
            create_material_asset();
        }
        ImGui::EndMenu();
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Import Model...")) {
        import_model_asset();
    }
    if (ImGui::MenuItem("Clean Unused Artifacts")) {
        clean_unused_artifacts();
    }
    ImGui::EndDisabled();

    ImGui::EndPopup();
}

void EditorProjectPanel::draw_delete_confirmation() {
    if (delete_candidate_path_.empty()) {
        delete_preview_ready_ = false;
        delete_preview_success_ = false;
        delete_preview_ = {};
        delete_preview_error_.clear();
        return;
    }
    ImGui::OpenPopup("Delete Project Asset?");
    if (ImGui::BeginPopupModal(
            "Delete Project Asset?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Delete '%s'?", delete_candidate_path_.filename().string().c_str());
        if (is_model_source(delete_candidate_path_)) {
            ImGui::TextDisabled(
                "The source, .meta, and non-shared generated Artifacts "
                "will be removed.");
            ImGui::TextDisabled(
                "Scene references will become Missing Model references.");
            if (!delete_preview_ready_) {
                nexus::assets::ModelAssetDeletionService service;
                delete_preview_ = {};
                delete_preview_error_.clear();
                delete_preview_success_ = service.analyze(
                    delete_candidate_path_,
                    delete_preview_,
                    &delete_preview_error_,
                    project_context_.artifact_registry_path());
                delete_preview_ready_ = true;
            }
            if (delete_preview_success_) {
                ImGui::Separator();
                ImGui::Text(
                    "Artifacts: %zu Model, %zu Mesh, %zu Material, "
                    "%zu Texture",
                    delete_preview_.models, delete_preview_.meshes,
                    delete_preview_.materials, delete_preview_.textures);
                ImGui::Text(
                    "Shared Artifacts preserved: %zu",
                    delete_preview_.shared_preserved);
            } else {
                ImGui::TextColored(
                    EditorTheme::color(EditorTheme::ColorToken::Error),
                    "Cannot analyze deletion: %s",
                    delete_preview_error_.c_str());
            }
        } else {
            ImGui::TextDisabled(
                "This removes the file from disk and cannot be undone here.");
        }
        const bool can_delete =
            !is_model_source(delete_candidate_path_) || delete_preview_success_;
        ImGui::BeginDisabled(!can_delete);
        if (ImGui::Button("Delete")) {
            delete_click_time_ = std::chrono::steady_clock::now();
            pending_delete_path_ = delete_candidate_path_;
            pending_delete_model_uuid_ =
                is_model_source(delete_candidate_path_)
                    ? delete_preview_.model_artifact_uuid
                    : std::string{};
            pending_delete_source_uuid_ =
                is_model_source(delete_candidate_path_)
                    ? delete_preview_.source_uuid
                    : std::string{};
            if (is_model_source(delete_candidate_path_))
                directory_cache_.remove(delete_candidate_path_);
            delete_candidate_path_.clear();
            delete_preview_ready_ = false;
            delete_preview_success_ = false;
            delete_preview_ = {};
            delete_preview_error_.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) {
            delete_candidate_path_.clear();
            delete_preview_ready_ = false;
            delete_preview_success_ = false;
            delete_preview_ = {};
            delete_preview_error_.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void EditorProjectPanel::draw_rename_popup() {
    if (rename_candidate_path_.empty()) return;
    ImGui::OpenPopup("Rename Model Asset");
    if (ImGui::BeginPopupModal(
            "Rename Model Asset", nullptr,
            ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::InputText(
            "Name", rename_buffer_.data(), rename_buffer_.size());
        if (ImGui::Button("Rename")) {
            const std::string name =
                sanitized_asset_filename(rename_buffer_.data());
            if (!name.empty()) {
                pending_rename_destination_ =
                    rename_candidate_path_.parent_path() /
                    (name + rename_candidate_path_.extension().string());
                rename_candidate_path_.clear();
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) {
            rename_candidate_path_.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void EditorProjectPanel::accept_material_drop(
    const std::filesystem::path& destination_directory) {
    if (!ImGui::BeginDragDropTarget()) {
        return;
    }
    if (const ImGuiPayload* payload =
            ImGui::AcceptDragDropPayload(kMaterialDragPayload)) {
        const char* source_text = static_cast<const char*>(payload->Data);
        if (source_text && payload->DataSize > 1) {
            pending_move_source_ = std::filesystem::path(source_text);
            pending_move_directory_ = destination_directory;
        }
    }
    if (const ImGuiPayload* payload =
            ImGui::AcceptDragDropPayload(kModelDragPayload)) {
        const char* source_text = static_cast<const char*>(payload->Data);
        if (source_text && payload->DataSize > 1) {
            pending_move_source_ = std::filesystem::path(source_text);
            pending_move_directory_ = destination_directory;
        }
    }
    if (const ImGuiPayload* payload =
            ImGui::AcceptDragDropPayload(kProjectAssetDragPayload)) {
        const char* source_text = static_cast<const char*>(payload->Data);
        if (source_text && payload->DataSize > 1) {
            pending_move_source_ = std::filesystem::path(source_text);
            pending_move_directory_ = destination_directory;
        }
    }
    ImGui::EndDragDropTarget();
}

bool EditorProjectPanel::process_pending_file_operations() {
    bool changed = false;
    if (!pending_rename_destination_.empty() &&
        !rename_candidate_path_.empty()) {
        // Kept for defensive compatibility; the modal clears its candidate.
        pending_rename_destination_.clear();
    }
    if (!pending_rename_destination_.empty()) {
        const std::filesystem::path destination =
            pending_rename_destination_;
        pending_rename_destination_.clear();
        const std::filesystem::path source = selected_asset_path_;
        std::string move_error;
        bool renamed = false;
        if (!source.empty() && is_model_source(source)) {
            renamed = move_model_asset(source, destination, &move_error);
            if (renamed) {
                directory_cache_.move(
                    nexus::assets::model_meta_path(source),
                    nexus::assets::model_meta_path(destination));
            }
        } else if (!source.empty()) {
            std::error_code filesystem_error;
            if (std::filesystem::exists(destination, filesystem_error)) {
                move_error = "Destination already exists";
            } else {
                std::filesystem::rename(
                    source, destination, filesystem_error);
                renamed = !filesystem_error;
                if (filesystem_error)
                    move_error = filesystem_error.message();
            }
        }
        if (renamed) {
            directory_cache_.move(source, destination);
            submit_asset_event({
                ProjectAssetEventType::Moved,
                source,
                destination});
            selected_asset_path_ = destination;
            NEXUS_INFO(
                "Project asset renamed: '{}' -> '{}'",
                source.string(), destination.string());
            changed = true;
        } else if (!move_error.empty()) {
            NEXUS_ERROR("Cannot rename Project Asset: {}", move_error);
        }
    }
    if (!pending_move_source_.empty() && !pending_move_directory_.empty()) {
        const std::filesystem::path source = pending_move_source_;
        const std::filesystem::path destination =
            pending_move_directory_ / source.filename();
        pending_move_source_.clear();
        pending_move_directory_.clear();
        if (!path_is_inside_root(root_path_, source) ||
            !path_is_inside_root(root_path_, pending_move_directory_.empty()
                ? destination.parent_path()
                : pending_move_directory_)) {
            NEXUS_ERROR("Cannot move a Project asset outside the asset root");
        } else if (source != destination) {
            std::error_code error;
            if (std::filesystem::exists(destination, error)) {
                NEXUS_ERROR("Cannot move Project asset: destination already exists '{}'",
                    destination.string());
            } else {
                std::string model_move_error;
                bool move_succeeded = true;
                if (is_model_source(source)) {
                    move_succeeded = move_model_asset(
                        source, destination, &model_move_error);
                    if (!move_succeeded) {
                        NEXUS_ERROR(
                            "Cannot move Model Asset '{}' to '{}': {}",
                            source.string(), destination.string(),
                            model_move_error);
                    }
                } else {
                    std::filesystem::rename(source, destination, error);
                    move_succeeded = !error;
                }
                if (error) {
                    NEXUS_ERROR("Cannot move Project asset '{}' to '{}': {}",
                        source.string(), destination.string(), error.message());
                } else if (move_succeeded) {
                    directory_cache_.move(source, destination);
                    if (is_model_source(source)) {
                        directory_cache_.move(
                            nexus::assets::model_meta_path(source),
                            nexus::assets::model_meta_path(destination));
                    }
                    submit_asset_event({
                        ProjectAssetEventType::Moved,
                        source,
                        destination});
                    NEXUS_INFO("Project asset moved: '{}' -> '{}'",
                        source.string(), destination.string());
                    changed = true;
                }
            }
        }
    }

    if (!pending_delete_path_.empty()) {
        const std::filesystem::path path = pending_delete_path_;
        pending_delete_path_.clear();
        std::error_code error;
        if (!path_is_inside_root(root_path_, path)) {
            NEXUS_ERROR("Cannot delete a file outside the Project asset root: '{}'",
                path.string());
        } else if (is_model_source(path)) {
            bool runtime_detach_queued = false;
            const std::string delete_model_uuid =
                pending_delete_model_uuid_;
            if (!pending_delete_model_uuid_.empty()) {
                deleted_model_uuids_.push_back(pending_delete_model_uuid_);
                runtime_detach_queued = true;
                NEXUS_INFO(
                    "Model runtime detach queued before asset deletion: "
                    "'{}' uuid='{}'",
                    path.string(),
                    pending_delete_model_uuid_);
                pending_delete_model_uuid_.clear();
            }
            ModelDeleteJobRequest request;
            request.source_path = path;
            request.artifact_root = project_context_.artifact_root();
            request.registry_path =
                project_context_.artifact_registry_path();
            delete_ui_state_ = ModelDeleteUiState::RuntimeDetached;
            delete_ui_source_ = path;
            delete_ui_model_uuid_ = delete_model_uuid;
            delete_ui_source_uuid_ = pending_delete_source_uuid_;
            pending_delete_source_uuid_.clear();
            delete_ui_error_.clear();
            delete_runtime_detach_milliseconds_ = 0.0;
            delete_click_to_runtime_detach_milliseconds_ = 0.0;
            delete_cleanup_queued_ = 0;
            delete_cleanup_queued_bytes_ = 0;
            std::string deletion_error;
            if (!model_delete_job_.start(std::move(request), &deletion_error)) {
                NEXUS_ERROR(
                    "Cannot queue Model Asset delete '{}': {}",
                    path.string(),
                    deletion_error);
                if (runtime_detach_queued && !deleted_model_uuids_.empty())
                    deleted_model_uuids_.pop_back();
                directory_cache_.insert(path);
                delete_ui_state_ = ModelDeleteUiState::Failed;
                delete_ui_error_ = deletion_error;
            } else {
                active_delete_source_ = path;
                NEXUS_INFO("Model delete queued: '{}'", path.string());
                clear_selection();
            }
        } else if (std::filesystem::remove(path, error)) {
            directory_cache_.remove(path);
            submit_asset_event({
                path.extension() == ".meta"
                    ? ProjectAssetEventType::MetaDeleted
                    : ProjectAssetEventType::Deleted,
                path});
            NEXUS_WARN("Project asset deleted permanently: '{}'", path.string());
            changed = true;
        } else {
            NEXUS_ERROR("Cannot delete Project asset '{}': {}",
                path.string(), error ? error.message() : "file was not found");
        }
    }
    return changed;
}

void EditorProjectPanel::create_material_asset() {
    const std::filesystem::path materials_path = root_path_ / "materials";
    std::error_code directory_error;
    std::filesystem::create_directories(materials_path, directory_error);
    if (directory_error) {
        NEXUS_ERROR("Failed to create material directory '{}': {}",
            materials_path.string(),
            directory_error.message());
        return;
    }

    std::filesystem::path asset_path = materials_path / "Material.mat";
    for (int suffix = 1; std::filesystem::exists(asset_path); ++suffix) {
        asset_path = materials_path / ("Material " + std::to_string(suffix) + ".mat");
    }

    MaterialAsset asset{};
    asset.handle.uuid = generate_asset_uuid();
    asset.name = asset_path.stem().string();

    std::string save_error;
    if (!MaterialAssetSerializer::save(asset, asset_path, &save_error)) {
        NEXUS_ERROR("Failed to create Material asset '{}': {}", asset_path.string(), save_error);
        return;
    }

    NEXUS_INFO("Material asset created: '{}' ({})", asset_path.string(), asset.handle.uuid);
    directory_cache_.insert(asset_path);
    submit_asset_event({
        ProjectAssetEventType::Created,
        asset_path,
        {},
        asset.handle.uuid});
    select_material(asset_path);
}

void EditorProjectPanel::import_model_asset() {
    const std::optional<std::filesystem::path> source =
        choose_model_source_file();
    if (!source) {
        return;
    }
    import_model_asset_from_path(*source);
}

void EditorProjectPanel::import_model_asset_from_path(
    const std::filesystem::path& source) {
    if (project_closing_) return;
    if (!is_model_source(source)) {
        NEXUS_ERROR("Unsupported model format: '{}'", source.string());
        return;
    }
    if (model_import_job_.busy()) {
        NEXUS_WARN(
            "Model import already active: '{}'",
            active_import_source_.string());
        return;
    }
    nexus::assets::ModelImportRequest request;
    request.source_path = source;
    request.settings = import_settings_;
    request.asset_root = root_path_;
    request.artifact_root = project_context_.artifact_root();
    request.artifact_registry_path =
        project_context_.artifact_registry_path();
    std::string start_error;
    if (!model_import_job_.start(std::move(request), &start_error)) {
        NEXUS_ERROR(
            "Cannot queue Model import '{}': {}",
            source.string(), start_error);
        return;
    }
    active_import_source_ = source;
    const std::string normalized = source.lexically_normal().generic_string();
    const std::string asset_root = root_path_.lexically_normal().generic_string();
    active_import_reimport_ = normalized == asset_root ||
        normalized.starts_with(asset_root + "/");
    import_started_at_ = std::chrono::steady_clock::now();
    last_import_status_.clear();
    NEXUS_INFO("Model import queued: '{}'", source.string());
}

bool EditorProjectPanel::poll_model_import_job() {
    std::optional<ModelImportJobResult> completed =
        model_import_job_.take_result();
    if (!completed) return false;
    const bool succeeded = completed->success;
    finish_model_import(std::move(*completed));
    active_import_source_.clear();
    return succeeded;
}

bool EditorProjectPanel::poll_model_delete_job() {
    std::optional<ModelDeleteJobResult> completed =
        model_delete_job_.take_result();
    if (!completed) return false;
    const bool succeeded = completed->success;
    finish_model_delete(std::move(*completed));
    active_delete_source_.clear();
    return succeeded;
}

void EditorProjectPanel::draw_model_import_progress() {
    const ModelImportJobState state = model_import_job_.state();
    if (!model_import_job_.busy()) {
        if (!last_import_status_.empty())
            ImGui::TextDisabled("%s", last_import_status_.c_str());
        return;
    }

    float progress = 0.1f;
    if (state == ModelImportJobState::Importing) progress = 0.45f;
    if (state == ModelImportJobState::CancelRequested) progress = 0.45f;
    if (state == ModelImportJobState::Committing) progress = 0.85f;
    const std::string label =
        std::string(model_import_job_state_name(state)) + "##ModelImport";
    ImGui::ProgressBar(progress, ImVec2(-72.0f, 0.0f), label.c_str());
    if (state != ModelImportJobState::Committing &&
        state != ModelImportJobState::CancelRequested) {
        ImGui::SameLine();
        if (ImGui::SmallButton("Cancel"))
            model_import_job_.request_cancel();
    }
    ImGui::TextDisabled(
        "%s", active_import_source_.filename().string().c_str());
}

void EditorProjectPanel::draw_model_delete_progress() {
    const ModelDeleteJobState state = model_delete_job_.state();
    if (delete_ui_state_ == ModelDeleteUiState::Idle) return;
    const char* label = "Idle";
    float progress = 0.0f;
    switch (delete_ui_state_) {
    case ModelDeleteUiState::RuntimeDetached:
        label = "RuntimeDetached"; progress = 0.15f; break;
    case ModelDeleteUiState::DeletingFiles:
        label = "DeletingFiles"; progress = 0.45f; break;
    case ModelDeleteUiState::CommittingRegistry:
        label = "CommittingRegistry"; progress = 0.72f; break;
    case ModelDeleteUiState::CleaningRuntimeResources:
        label = "CleaningRuntimeResources"; progress = 0.9f; break;
    case ModelDeleteUiState::Completed:
        label = "Completed"; progress = 1.0f; break;
    case ModelDeleteUiState::Failed:
        label = "Failed"; progress = 1.0f; break;
    default: break;
    }
    const std::string progress_label =
        std::string(label) + "##ModelDelete";
    ImGui::ProgressBar(progress, ImVec2(-1.0f, 0.0f),
        progress_label.c_str());
    ImGui::TextDisabled("%s",
        delete_ui_source_.filename().string().c_str());
    if (delete_ui_state_ == ModelDeleteUiState::Failed) {
        ImGui::TextWrapped("Delete failed: %s", delete_ui_error_.c_str());
        if (ImGui::SmallButton("Retry Delete"))
            retry_failed_model_delete();
        ImGui::SameLine();
        if (ImGui::SmallButton("Rebuild Registry"))
            rebuild_registries();
    } else if (delete_ui_state_ == ModelDeleteUiState::Completed &&
               ++delete_ui_settle_frames_ > 180) {
        delete_ui_state_ = ModelDeleteUiState::Idle;
        delete_ui_settle_frames_ = 0;
    } else if (delete_ui_state_ ==
                   ModelDeleteUiState::CleaningRuntimeResources &&
               ++delete_ui_settle_frames_ > 30) {
        delete_ui_state_ = ModelDeleteUiState::Completed;
        delete_ui_settle_frames_ = 0;
    }
    (void)state;
}

void EditorProjectPanel::retry_failed_model_delete() {
    if (delete_ui_source_.empty() || model_delete_job_.busy()) return;
    ModelDeleteJobRequest request;
    request.source_path = delete_ui_source_;
    request.artifact_root = project_context_.artifact_root();
    request.registry_path = project_context_.artifact_registry_path();
    std::string error;
    if (!model_delete_job_.start(std::move(request), &error)) {
        delete_ui_error_ = error;
        return;
    }
    active_delete_source_ = delete_ui_source_;
    delete_ui_error_.clear();
    delete_ui_state_ = ModelDeleteUiState::DeletingFiles;
}

void EditorProjectPanel::rebuild_registries() {
    if (!asset_manager_) return;
    asset_manager_->reload_material_assets();
    directory_cache_.request_full_rebuild();
    registry_refresh_started_at_ = std::chrono::steady_clock::now();
    NEXUS_INFO("Registry rebuild requested after failed Model deletion");
}

std::vector<nexus::editor::EditorTaskViewModel>
EditorProjectPanel::background_tasks() const {
    using namespace nexus::editor;
    const auto now = std::chrono::steady_clock::now();
    std::vector<EditorTaskViewModel> tasks;
    if (model_import_job_.busy()) {
        const ModelImportJobState state = model_import_job_.state();
        float progress = state == ModelImportJobState::Committing ? 0.85f
            : state == ModelImportJobState::Queued ? 0.1f : 0.45f;
        EditorTaskState view_state = state == ModelImportJobState::Queued
            ? EditorTaskState::Queued
            : state == ModelImportJobState::CancelRequested
                ? EditorTaskState::CancelRequested
                : EditorTaskState::Running;
        tasks.push_back({
            "project:model-import",
            active_import_reimport_ ? EditorTaskType::ModelReimport
                                    : EditorTaskType::ModelImport,
            {},
            active_import_source_.filename().string(),
            view_state,
            progress,
            import_started_at_ == std::chrono::steady_clock::time_point{}
                ? 0.0
                : std::chrono::duration<double>(now - import_started_at_).count(),
            {},
            state != ModelImportJobState::Committing &&
                state != ModelImportJobState::CancelRequested});
    }
    if (delete_ui_state_ != ModelDeleteUiState::Idle &&
        delete_ui_state_ != ModelDeleteUiState::Completed) {
        float progress = 0.0f;
        EditorTaskState state = EditorTaskState::Running;
        switch (delete_ui_state_) {
        case ModelDeleteUiState::RuntimeDetached: progress = 0.15f; break;
        case ModelDeleteUiState::DeletingFiles: progress = 0.45f; break;
        case ModelDeleteUiState::CommittingRegistry: progress = 0.72f; break;
        case ModelDeleteUiState::CleaningRuntimeResources: progress = 0.9f; break;
        case ModelDeleteUiState::Failed:
            progress = 1.0f; state = EditorTaskState::Failed; break;
        default: break;
        }
        tasks.push_back({
            "project:model-delete", EditorTaskType::ModelDelete,
            delete_ui_model_uuid_, delete_ui_source_.filename().string(),
            state, progress,
            delete_click_time_ == std::chrono::steady_clock::time_point{}
                ? 0.0
                : std::chrono::duration<double>(now - delete_click_time_).count(),
            delete_ui_error_, false});
    }
    if (directory_cache_.rebuilding()) {
        tasks.push_back({
            "project:registry-refresh", EditorTaskType::RegistryRefresh,
            {}, "Project Registry", EditorTaskState::Running, 0.5f,
            registry_refresh_started_at_ ==
                    std::chrono::steady_clock::time_point{}
                ? 0.0
                : std::chrono::duration<double>(
                      now - registry_refresh_started_at_).count(),
            {}, false});
        tasks.back().progress_known = false;
    }
    return tasks;
}

void EditorProjectPanel::cancel_background_task(
    const std::string& task_id) {
    if (task_id == "project:model-import" && model_import_job_.busy())
        model_import_job_.request_cancel();
}

void EditorProjectPanel::locate_asset(const std::string& asset_uuid) {
    if (!asset_manager_ || asset_uuid.empty()) return;
    const nexus::assets::AssetRegistryEntry* entry =
        asset_manager_->asset_registry().find_by_uuid(asset_uuid);
    if (!entry || entry->missing) {
        NEXUS_WARN("Cannot locate Project Asset uuid='{}'", asset_uuid);
        return;
    }
    selected_asset_path_ = root_path_ / entry->relative_path;
    selected_material_.reset();
    if (entry->type == nexus::assets::AssetType::Material)
        select_material(selected_asset_path_);
}

void EditorProjectPanel::finish_model_import(
    ModelImportJobResult background_result) {
    nexus::assets::ModelImportServiceResult& result =
        background_result.import;
    if (background_result.skipped_unchanged) {
        last_import_status_ = "Up to date";
        selected_asset_path_ = result.project_source_path;
        selected_material_.reset();
        NEXUS_INFO(
            "Model Reimport skipped: '{}' is up to date ({})",
            result.project_source_path.string(),
            background_result.error);
        return;
    }
    for (const nexus::assets::ImportMessage& message :
         result.import_result.messages) {
        if (message.severity == nexus::assets::ImportSeverity::Error) {
            NEXUS_ERROR("{}: {}", message.code, message.message);
        } else if (message.severity == nexus::assets::ImportSeverity::Warning) {
            NEXUS_WARN("{}: {}", message.code, message.message);
        } else {
            NEXUS_INFO("{}: {}", message.code, message.message);
        }
    }
    if (background_result.canceled) {
        last_import_status_ = "Canceled";
        directory_cache_.request_full_rebuild();
        NEXUS_WARN(
            "Model import canceled: '{}'",
            active_import_source_.string());
        return;
    }
    if (!background_result.success) {
        last_import_status_ = "Failed";
        directory_cache_.request_full_rebuild();
        NEXUS_ERROR(
            "Model import failed: '{}': {}",
            active_import_source_.string(),
            background_result.error.empty()
                ? "Unknown import error"
                : background_result.error);
        return;
    }

    const auto& statistics = result.import_result.statistics;
    const double service_milliseconds =
        background_result.import_service_milliseconds;
    NEXUS_INFO(
        "Model Import Baseline [CPU]: source='{}' size={} bytes, "
        "nodes={}, meshes={}, submeshes={}, vertices={}, indices={}, "
        "materials={}, textures={}, chunks={}, lods={}, meshlets={}, "
        "AssimpParse={:.2f} ms, "
        "CpuConvert={:.2f} ms, ImportServiceTotal={:.2f} ms",
        result.project_source_path.string(),
        statistics.source_file_bytes,
        statistics.node_count,
        statistics.mesh_count,
        statistics.submesh_count,
        statistics.vertex_count,
        statistics.index_count,
        statistics.material_count,
        statistics.texture_count,
        statistics.chunk_count,
        statistics.lod_count,
        statistics.meshlet_count,
        statistics.parse_milliseconds,
        statistics.convert_milliseconds,
        service_milliseconds);
    const nexus::assets::ModelImportCommitResult& commit_result =
        background_result.commit;
    if (background_result.dependencies_only) {
        NEXUS_INFO(
            "Incremental Model Reimport: Mesh and Model Artifacts reused; "
            "Material/Texture outputs refreshed");
    }
    NEXUS_INFO(
        "Model .meta committed: '{}' source_uuid='{}'",
        nexus::assets::model_meta_path(
            result.project_source_path).string(),
        commit_result.source_meta.source_uuid);
    NEXUS_INFO(
        "Model import transaction committed: {} Artifacts; persistent "
        "Registry updated",
        commit_result.artifact_count);
    NEXUS_INFO(
        "Model Import Baseline [Artifact]: count={}, size={} bytes, "
        "Write={:.2f} ms, LightweightVerify={:.2f} ms, Publish={:.2f} ms, "
        "Registry={:.2f} ms, TransactionTotal={:.2f} ms, "
        "EndToEnd={:.2f} ms",
        commit_result.artifact_count,
        commit_result.artifact_bytes,
        commit_result.write_milliseconds,
        commit_result.verify_milliseconds,
        commit_result.publish_milliseconds,
        commit_result.registry_milliseconds,
        commit_result.total_milliseconds,
        service_milliseconds + commit_result.total_milliseconds);

    selected_asset_path_ = result.project_source_path;
    selected_material_.reset();
    pending_import_commits_[
        event_result_key(result.project_source_path)] =
        commit_result.source_meta;
    submit_asset_event({
        ProjectAssetEventType::ImportCompleted,
        result.project_source_path,
        {},
        commit_result.source_meta.source_uuid});
    last_import_status_ = "Completed";
    NEXUS_INFO(
        "Model imported: '{}' ({} meshes, {} materials, {} nodes)",
        result.project_source_path.string(),
        result.import_result.meshes.size(),
        result.import_result.materials.size(),
        result.import_result.model
            ? result.import_result.model->nodes.size()
            : 0);
}

void EditorProjectPanel::finish_model_delete(
    ModelDeleteJobResult result) {
    if (!result.success) {
        const std::filesystem::path path = result.source_path;
        pending_delete_commits_[event_result_key(path)] =
            std::move(result);
        submit_asset_event({
            ProjectAssetEventType::DeleteFailed,
            path});
        NEXUS_ERROR(
            "Cannot delete Model Asset '{}': {}",
            path.string(),
            pending_delete_commits_[event_result_key(path)].error.empty()
                ? "Unknown delete error"
                : pending_delete_commits_[event_result_key(path)].error);
        delete_ui_state_ = ModelDeleteUiState::Failed;
        delete_ui_source_ = path;
        delete_ui_error_ =
            pending_delete_commits_[event_result_key(path)].error.empty()
                ? "Unknown delete error"
                : pending_delete_commits_[event_result_key(path)].error;
        return;
    }

    delete_ui_state_ = ModelDeleteUiState::CommittingRegistry;
    delete_ui_source_uuid_ = result.deletion.source_uuid;
    delete_ui_model_uuid_ = result.deletion.model_artifact_uuid;
    const std::filesystem::path path = result.source_path;
    const std::string source_uuid = result.deletion.source_uuid;
    pending_delete_commits_[event_result_key(path)] =
        std::move(result);
    submit_asset_event({
        ProjectAssetEventType::DeleteCompleted,
        path,
        {},
        source_uuid});
}

bool EditorProjectPanel::process_asset_events() {
    bool changed = false;
    for (ProjectAssetEvent& event :
         asset_event_queue_.drain_ready(
             32, std::chrono::milliseconds(2))) {
        std::string error;
        switch (event.type) {
        case ProjectAssetEventType::Created:
        case ProjectAssetEventType::Modified:
            directory_cache_.insert(event.path);
            directory_cache_.mark_dirty(event.path.parent_path());
            if (asset_manager_ &&
                !asset_manager_->
                    apply_project_asset_created_or_modified(
                        event.path, &error)) {
                NEXUS_WARN(
                    "Project Asset event commit failed: path='{}' {}",
                    event.path.string(), error);
            }
            changed = true;
            processed_asset_events_.push_back(event);
            break;
        case ProjectAssetEventType::Deleted: {
            std::error_code filesystem_error;
            if (std::filesystem::exists(
                    event.path, filesystem_error)) {
                directory_cache_.insert(event.path);
                if (asset_manager_)
                    asset_manager_->
                        apply_project_asset_created_or_modified(
                            event.path, &error);
                break;
            }
            directory_cache_.remove(event.path);
            directory_cache_.mark_dirty(event.path.parent_path());
            if (asset_manager_)
                asset_manager_->apply_project_asset_deleted(event.path);
            changed = true;
            processed_asset_events_.push_back(event);
            break;
        }
        case ProjectAssetEventType::Moved:
            directory_cache_.move(event.path, event.destination);
            if (asset_manager_ &&
                !asset_manager_->apply_project_asset_moved(
                    event.path, event.destination, &error)) {
                NEXUS_WARN(
                    "Project Asset move event commit failed: '{}' -> "
                    "'{}': {}",
                    event.path.string(),
                    event.destination.string(),
                    error);
            }
            changed = true;
            processed_asset_events_.push_back(event);
            break;
        case ProjectAssetEventType::MetaDeleted: {
            std::error_code filesystem_error;
            if (!std::filesystem::exists(
                    event.path, filesystem_error)) {
                directory_cache_.remove(event.path);
                directory_cache_.mark_dirty(
                    event.path.parent_path());
                NEXUS_WARN(
                    "Project Asset metadata missing after grace: '{}'",
                    event.path.string());
                if (asset_manager_) {
                    std::filesystem::path owner = event.path;
                    owner.replace_extension();
                    asset_manager_->apply_project_asset_deleted(owner);
                }
                changed = true;
            }
            break;
        }
        case ProjectAssetEventType::ImportCompleted: {
            const auto found = pending_import_commits_.find(
                event_result_key(event.path));
            if (found == pending_import_commits_.end()) break;
            if (asset_manager_ &&
                !asset_manager_->apply_model_import_completed(
                    found->second, &error)) {
                NEXUS_ERROR(
                    "Model import Registry commit failed: '{}': {}",
                    event.path.string(), error);
            }
            directory_cache_.insert(event.path);
            directory_cache_.insert(
                nexus::assets::model_meta_path(event.path));
            directory_cache_.mark_dirty(event.path.parent_path());
            directory_cache_.mark_dirty(root_path_ / "textures");
            pending_import_commits_.erase(found);
            changed = true;
            break;
        }
        case ProjectAssetEventType::DeleteCompleted: {
            // Keep the registry-commit phase visible for at least one frame.
            if (delete_ui_state_ ==
                    ModelDeleteUiState::CommittingRegistry &&
                delete_ui_settle_frames_++ == 0) {
                submit_asset_event(event);
                break;
            }
            const auto found = pending_delete_commits_.find(
                event_result_key(event.path));
            if (found == pending_delete_commits_.end()) break;
            if (asset_manager_) {
                asset_manager_->apply_model_delete_result(
                    event.path, found->second.deletion);
            }
            const ModelDeleteJobResult& delete_result = found->second;
            NEXUS_WARN(
                "Model Delete Summary: source_uuid='{}' model_uuid='{}' "
                "artifacts={} runtimeDetach={:.2f} ms "
                "fileDelete={:.2f} ms registryCommit={:.2f} ms "
                "cleanupQueued={} cleanupQueuedBytes={}",
                delete_result.deletion.source_uuid,
                delete_result.deletion.model_artifact_uuid,
                delete_result.deletion.deleted_artifact_uuids.size(),
                delete_runtime_detach_milliseconds_,
                delete_result.deletion.file_delete_milliseconds,
                delete_result.deletion.registry_commit_milliseconds,
                delete_cleanup_queued_,
                delete_cleanup_queued_bytes_);
            NEXUS_INFO(
                "MODEL_DELETE_PERF DeleteClickToRuntimeDetach={:.3f} ms "
                "RuntimeDetachToSceneClean={:.3f} ms "
                "FileDeleteJobMs={:.3f} RegistryCommitMs={:.3f} "
                "CleanupQueuedBytes={} source_uuid='{}' model_uuid='{}'",
                delete_click_to_runtime_detach_milliseconds_,
                delete_runtime_detach_milliseconds_,
                delete_result.deletion.file_delete_milliseconds,
                delete_result.deletion.registry_commit_milliseconds,
                delete_cleanup_queued_bytes_,
                delete_result.deletion.source_uuid,
                delete_result.deletion.model_artifact_uuid);
            directory_cache_.remove(event.path);
            directory_cache_.remove(
                nexus::assets::model_meta_path(event.path));
            directory_cache_.mark_dirty(event.path.parent_path());
            pending_delete_commits_.erase(found);
            clear_selection();
            delete_ui_state_ =
                ModelDeleteUiState::CleaningRuntimeResources;
            delete_ui_settle_frames_ = 0;
            changed = true;
            break;
        }
        case ProjectAssetEventType::DeleteFailed: {
            const auto found = pending_delete_commits_.find(
                event_result_key(event.path));
            directory_cache_.insert(event.path);
            directory_cache_.mark_dirty(event.path.parent_path());
            if (found != pending_delete_commits_.end())
                pending_delete_commits_.erase(found);
            delete_ui_state_ = ModelDeleteUiState::Failed;
            changed = true;
            break;
        }
        }
    }
    if (changed) reload_selected_material();
    return changed;
}

void EditorProjectPanel::clean_unused_artifacts() {
    nexus::assets::PersistentArtifactRegistry registry;
    const std::filesystem::path registry_path =
        project_context_.artifact_registry_path();
    std::string error;
    if (!registry.load(registry_path, &error) ||
        !registry.repair_from_disk(
            root_path_, project_context_.artifact_root(), &error)) {
        NEXUS_ERROR("Cannot inspect unused Artifacts: {}", error);
        return;
    }
    std::vector<std::filesystem::path> removed_paths;
    const size_t removed = registry.clean_unused(
        project_context_.artifact_root(), &removed_paths);
    if (!registry.save(registry_path, &error)) {
        NEXUS_ERROR("Cannot save cleaned Artifact Registry: {}", error);
        return;
    }
    for (const auto& path : removed_paths)
        NEXUS_INFO("Unused Artifact removed: '{}'", path.string());
    NEXUS_INFO("Clean Unused Artifacts completed: {} entries removed",
        removed);
    if (asset_manager_) asset_manager_->reload_material_assets();
}

bool EditorProjectPanel::move_model_asset(
    const std::filesystem::path& source,
    const std::filesystem::path& destination,
    std::string* error) {
    if (!path_is_inside_root(root_path_, source) ||
        !path_is_inside_root(root_path_, destination.parent_path())) {
        if (error) *error = "Model move must remain inside the asset root";
        return false;
    }
    const std::filesystem::path old_meta =
        nexus::assets::model_meta_path(source);
    const std::filesystem::path new_meta =
        nexus::assets::model_meta_path(destination);
    const std::filesystem::path old_dependency_root =
        nexus::assets::project_model_texture_dependency_root(
            source);
    const std::filesystem::path new_dependency_root =
        nexus::assets::project_model_texture_dependency_root(
            destination);
    nexus::assets::ModelSourceMeta meta;
    if (!nexus::assets::load_model_source_meta(old_meta, meta, error))
        return false;
    std::error_code filesystem_error;
    if (std::filesystem::exists(destination, filesystem_error) ||
        std::filesystem::exists(new_meta, filesystem_error) ||
        (std::filesystem::exists(
             old_dependency_root, filesystem_error) &&
         std::filesystem::exists(
             new_dependency_root, filesystem_error))) {
        if (error) *error = "Destination Model or .meta already exists";
        return false;
    }
    std::filesystem::create_directories(
        destination.parent_path(), filesystem_error);
    std::filesystem::rename(source, destination, filesystem_error);
    if (filesystem_error) {
        if (error) *error = filesystem_error.message();
        return false;
    }
    std::filesystem::rename(old_meta, new_meta, filesystem_error);
    if (filesystem_error) {
        std::error_code rollback_error;
        std::filesystem::rename(destination, source, rollback_error);
        if (error) *error = "Cannot move Model .meta: " +
            filesystem_error.message();
        return false;
    }
    bool dependency_root_moved = false;
    if (std::filesystem::exists(
            old_dependency_root, filesystem_error)) {
        filesystem_error.clear();
        std::filesystem::rename(
            old_dependency_root,
            new_dependency_root,
            filesystem_error);
        if (filesystem_error) {
            std::error_code rollback_error;
            std::filesystem::rename(
                new_meta, old_meta, rollback_error);
            rollback_error.clear();
            std::filesystem::rename(
                destination, source, rollback_error);
            if (error) *error =
                "Cannot move Model texture dependencies: " +
                filesystem_error.message();
            return false;
        }
        dependency_root_moved = true;
    }

    const std::filesystem::path previous_source_path = meta.source_path;
    const std::vector<nexus::assets::ModelDependencyHash>
        previous_dependencies = meta.dependencies;
    meta.source_path = destination.lexically_normal();
    if (dependency_root_moved) {
        for (auto& dependency : meta.dependencies) {
            const std::filesystem::path old_absolute =
                (source.parent_path() /
                    dependency.path).lexically_normal();
            const std::filesystem::path relative =
                old_absolute.lexically_relative(
                    old_dependency_root);
            if (relative.empty() ||
                (!relative.empty() &&
                 *relative.begin() == ".."))
                continue;
            dependency.path =
                (new_dependency_root / relative).
                    lexically_relative(
                        destination.parent_path());
        }
    }
    std::string update_error;
    nexus::assets::PersistentArtifactRegistry registry;
    const std::filesystem::path registry_path =
        project_context_.artifact_registry_path();
    if (!nexus::assets::save_model_source_meta(
            meta, new_meta, &update_error) ||
        !registry.load(registry_path, &update_error)) {
        goto rollback;
    }
    registry.update_source_path(meta.source_uuid, destination);
    if (!registry.save(registry_path, &update_error))
        goto rollback;
    NEXUS_INFO(
        "Model Asset moved with .meta: '{}' -> '{}' source_uuid='{}'",
        source.string(), destination.string(), meta.source_uuid);
    return true;

rollback:
    meta.source_path = previous_source_path;
    meta.dependencies = previous_dependencies;
    nexus::assets::save_model_source_meta(meta, new_meta, nullptr);
    if (dependency_root_moved) {
        filesystem_error.clear();
        std::filesystem::rename(
            new_dependency_root,
            old_dependency_root,
            filesystem_error);
    }
    std::filesystem::rename(new_meta, old_meta, filesystem_error);
    filesystem_error.clear();
    std::filesystem::rename(destination, source, filesystem_error);
    if (error) *error = update_error;
    return false;
}

void EditorProjectPanel::select_material(const std::filesystem::path& path) {
    MaterialAsset asset{};
    std::string load_error;
    if (!MaterialAssetSerializer::load(path, asset, &load_error)) {
        NEXUS_ERROR("Failed to load Material asset '{}': {}", path.string(), load_error);
        clear_selection();
        return;
    }

    selected_asset_path_ = path;
    selected_material_ = std::move(asset);
    NEXUS_INFO("Material asset selected: '{}'", path.string());
}

void EditorProjectPanel::reload_selected_material() {
    if (!selected_material_) {
        if (!selected_asset_path_.empty()) {
            std::error_code error;
            if (!std::filesystem::exists(selected_asset_path_, error))
                selected_asset_path_.clear();
        }
        return;
    }

    if (asset_manager_ && selected_material_ &&
        selected_material_->handle.valid()) {
        const auto moved_path = asset_manager_->asset_registry().relative_path_for_uuid(
            selected_material_->handle.uuid);
        if (!moved_path) {
            clear_selection();
            return;
        }
        selected_asset_path_ = root_path_ / *moved_path;
    }

    std::error_code error;
    if (!std::filesystem::exists(selected_asset_path_, error) || error) {
        clear_selection();
        return;
    }

    const std::filesystem::path path = selected_asset_path_;
    select_material(path);
}

void EditorProjectPanel::invalidate_directory_cache(
    const std::filesystem::path& directory) {
    if (directory.empty()) return;
    directory_cache_.mark_dirty(directory);
}

void EditorProjectPanel::draw_directory_tree(const std::filesystem::path& path) {
    for (const ProjectDirectoryCache::Entry& entry :
         directory_cache_.entries(path)) {
        draw_entry(entry);
    }
}

void EditorProjectPanel::draw_entry(
    const ProjectDirectoryCache::Entry& entry) {
    const std::filesystem::path path = entry.path;
    const std::string name = path.filename().string();
    if (entry.regular_file && path.extension() == ".meta") {
        return;
    }

    if (entry.directory) {
        ImGuiTreeNodeFlags flags =
            ImGuiTreeNodeFlags_OpenOnArrow |
            ImGuiTreeNodeFlags_SpanAvailWidth;

        const std::string label =
            std::string(EditorTheme::asset_icon(nullptr, true)) + " " + name;
        bool open = ImGui::TreeNodeEx(
            path.string().c_str(), flags, "%s", label.c_str());
        if (!model_import_job_.busy() && !model_delete_job_.busy())
            accept_material_drop(path);
        if (open) {
            draw_directory_tree(path);
            ImGui::TreePop();
        }

        return;
    }

    const bool selected = path == selected_asset_path_;
    const bool is_material = path.extension() == MaterialAssetSerializer::kFileExtension;
    const bool is_model = is_model_source(path);
    const bool is_scene = path.extension() == ".scene" ||
        path.extension() == ".nscene";
    const std::string display_label =
        std::string(EditorTheme::asset_icon(
            path.extension().string().c_str(), false)) + "  " + name;
    const std::string selectable_label = display_label + "##" + path.string();
    if (ImGui::Selectable(selectable_label.c_str(), selected)) {
        if (is_material) {
            select_material(path);
        } else {
            clear_selection();
            selected_asset_path_ = path;
        }
    }
    if (is_scene && ImGui::IsItemHovered() &&
        ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        pending_scene_open_ = path;
    }

    if (ImGui::BeginPopupContextItem()) {
        const bool project_busy = model_import_job_.busy() || model_delete_job_.busy();
        ImGui::BeginDisabled(project_busy);
        if (is_model && ImGui::MenuItem("Reimport")) {
            import_model_asset_from_path(path);
        }
        if ((is_model || is_scene) && ImGui::MenuItem("Rename")) {
            rename_candidate_path_ = path;
            selected_asset_path_ = path;
            std::snprintf(
                rename_buffer_.data(), rename_buffer_.size(), "%s",
                path.stem().string().c_str());
        }
        if (ImGui::MenuItem("Delete")) {
            delete_candidate_path_ = path;
        }
        ImGui::EndDisabled();
        ImGui::EndPopup();
    }

    if (is_material && ImGui::BeginDragDropSource()) {
        const std::string path_text = path.string();
        ImGui::SetDragDropPayload(
            kMaterialDragPayload,
            path_text.c_str(),
            path_text.size() + 1);
        ImGui::Text("Material: %s", name.c_str());
        ImGui::EndDragDropSource();
    }
    if (is_model && !model_import_job_.busy() && !model_delete_job_.busy() &&
        ImGui::BeginDragDropSource()) {
        const std::string path_text = path.string();
        ImGui::SetDragDropPayload(
            kModelDragPayload,
            path_text.c_str(),
            path_text.size() + 1);
        ImGui::Text("Model: %s", name.c_str());
        ImGui::EndDragDropSource();
    }
    if (is_scene && !model_import_job_.busy() &&
        !model_delete_job_.busy() && ImGui::BeginDragDropSource()) {
        const std::string path_text = path.string();
        ImGui::SetDragDropPayload(
            kProjectAssetDragPayload,
            path_text.c_str(),
            path_text.size() + 1);
        ImGui::Text("Scene: %s", name.c_str());
        ImGui::EndDragDropSource();
    }
}
