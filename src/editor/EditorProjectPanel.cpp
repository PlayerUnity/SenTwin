#include "EditorProjectPanel.h"

#include "../assets/AssetUuid.h"
#include "../assets/AssetManager.h"
#include "../assets/MaterialAssetSerializer.h"
#include "../assets/import/ModelAssetDeletionService.h"
#include "../assets/import/ModelImportService.h"
#include "../assets/import/ModelSourceMeta.h"
#include "../assets/artifact/PersistentArtifactRegistry.h"
#include "../core/Log.h"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <system_error>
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

bool EditorProjectPanel::draw() {
    ensure_assets_directory();
    bool refreshed = false;

    ImGui::Begin("Project");

    if (poll_model_import_job()) {
        refreshed = true;
    }
    const bool import_busy = model_import_job_.busy();
    ImGui::BeginDisabled(import_busy);
    if (ImGui::Button("Refresh")) {
        if (asset_manager_) {
            asset_manager_->reload_material_assets();
        }
        refreshed = true;
        initialized_ = false;
        ensure_assets_directory();
        reload_selected_material();
    }
    ImGui::EndDisabled();

    ImGui::SameLine();
    ImGui::TextDisabled("%s", root_path_.string().c_str());
    if (!import_busy) accept_material_drop(root_path_);
    draw_model_import_progress();
    ImGui::Separator();

    draw_directory_tree(root_path_);
    draw_context_menu();
    draw_delete_confirmation();
    draw_rename_popup();

    if (!import_busy && process_pending_file_operations()) {
        refresh_registry_and_selection();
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

bool EditorProjectPanel::save_selected_material(std::string* error) const {
    if (!selected_material_ || selected_asset_path_.empty()) {
        if (error) {
            *error = "No Material asset is selected";
        }
        return false;
    }

    return MaterialAssetSerializer::save(*selected_material_, selected_asset_path_, error);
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
    selected_asset_path_ = destination;
    refresh_registry_and_selection();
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

std::vector<std::string> EditorProjectPanel::take_deleted_model_uuids() {
    std::vector<std::string> result = std::move(deleted_model_uuids_);
    deleted_model_uuids_.clear();
    return result;
}

void EditorProjectPanel::clear_selection() {
    selected_asset_path_.clear();
    selected_material_.reset();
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
}

void EditorProjectPanel::draw_context_menu() {
    if (!ImGui::BeginPopupContextWindow(
            "ProjectContextMenu",
            ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems)) {
        return;
    }

    const bool import_busy = model_import_job_.busy();
    ImGui::BeginDisabled(import_busy);
    if (ImGui::BeginMenu("Create")) {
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
            nexus::assets::ModelAssetDeletionPreview preview;
            std::string preview_error;
            nexus::assets::ModelAssetDeletionService service;
            if (service.analyze(
                    delete_candidate_path_, preview, &preview_error)) {
                ImGui::Separator();
                ImGui::Text(
                    "Artifacts: %zu Model, %zu Mesh, %zu Material, "
                    "%zu Texture",
                    preview.models, preview.meshes,
                    preview.materials, preview.textures);
                ImGui::Text(
                    "Shared Artifacts preserved: %zu",
                    preview.shared_preserved);
            } else {
                ImGui::TextColored(
                    ImVec4(1.0f, 0.4f, 0.3f, 1.0f),
                    "Cannot analyze deletion: %s",
                    preview_error.c_str());
            }
        } else {
            ImGui::TextDisabled(
                "This removes the file from disk and cannot be undone here.");
        }
        if (ImGui::Button("Delete")) {
            pending_delete_path_ = delete_candidate_path_;
            delete_candidate_path_.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) {
            delete_candidate_path_.clear();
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
        if (!source.empty() && is_model_source(source) &&
            move_model_asset(source, destination, &move_error)) {
            selected_asset_path_ = destination;
            changed = true;
        } else if (!move_error.empty()) {
            NEXUS_ERROR("Cannot rename Model Asset: {}", move_error);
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
            nexus::assets::ModelAssetDeletionService deletion_service;
            nexus::assets::ModelAssetDeletionResult deletion_result;
            std::string deletion_error;
            if (!deletion_service.remove(
                    path, deletion_result, &deletion_error)) {
                NEXUS_ERROR(
                    "Cannot delete Model Asset '{}': {}",
                    path.string(),
                    deletion_error);
            } else {
                deleted_model_uuids_.push_back(
                    deletion_result.model_artifact_uuid);
                NEXUS_WARN(
                    "Model Asset deleted: '{}' source_uuid='{}', "
                    "{} Artifacts removed, {} shared Artifacts preserved",
                    path.string(),
                    deletion_result.source_uuid,
                    deletion_result.deleted_artifact_uuids.size(),
                    deletion_result.preserved_shared_artifact_uuids.size());
                clear_selection();
                changed = true;
            }
        } else if (std::filesystem::remove(path, error)) {
            NEXUS_WARN("Project asset deleted permanently: '{}'", path.string());
            changed = true;
        } else {
            NEXUS_ERROR("Cannot delete Project asset '{}': {}",
                path.string(), error ? error.message() : "file was not found");
        }
    }
    return changed;
}

void EditorProjectPanel::refresh_registry_and_selection() {
    if (asset_manager_) {
        asset_manager_->reload_material_assets();
    }
    initialized_ = false;
    ensure_assets_directory();
    reload_selected_material();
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

    std::filesystem::path asset_path = materials_path / "Material.nmat";
    for (int suffix = 1; std::filesystem::exists(asset_path); ++suffix) {
        asset_path = materials_path / ("Material " + std::to_string(suffix) + ".nmat");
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
    if (asset_manager_) {
        asset_manager_->reload_material_assets();
    }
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
    request.asset_root = root_path_;
    std::string start_error;
    if (!model_import_job_.start(std::move(request), &start_error)) {
        NEXUS_ERROR(
            "Cannot queue Model import '{}': {}",
            source.string(), start_error);
        return;
    }
    active_import_source_ = source;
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
        NEXUS_WARN(
            "Model import canceled: '{}'",
            active_import_source_.string());
        return;
    }
    if (!background_result.success) {
        last_import_status_ = "Failed";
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
        "materials={}, textures={}, AssimpParse={:.2f} ms, "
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
    if (asset_manager_) {
        asset_manager_->reload_material_assets();
    }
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

void EditorProjectPanel::clean_unused_artifacts() {
    nexus::assets::PersistentArtifactRegistry registry;
    const std::filesystem::path registry_path =
        "Library/ArtifactRegistry.nregistry";
    std::string error;
    if (!registry.load(registry_path, &error) ||
        !registry.repair_from_disk(
            root_path_, "Library/Artifacts", &error)) {
        NEXUS_ERROR("Cannot inspect unused Artifacts: {}", error);
        return;
    }
    std::vector<std::filesystem::path> removed_paths;
    const size_t removed = registry.clean_unused(
        "Library/Artifacts", &removed_paths);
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
    nexus::assets::ModelSourceMeta meta;
    if (!nexus::assets::load_model_source_meta(old_meta, meta, error))
        return false;
    std::error_code filesystem_error;
    if (std::filesystem::exists(destination, filesystem_error) ||
        std::filesystem::exists(new_meta, filesystem_error)) {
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

    const std::filesystem::path previous_source_path = meta.source_path;
    meta.source_path = destination.lexically_normal();
    std::string update_error;
    nexus::assets::PersistentArtifactRegistry registry;
    const std::filesystem::path registry_path =
        "Library/ArtifactRegistry.nregistry";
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
    nexus::assets::save_model_source_meta(meta, new_meta, nullptr);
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

void EditorProjectPanel::draw_directory_tree(const std::filesystem::path& path) {
    std::error_code error;
    if (!std::filesystem::exists(path, error)) {
        ImGui::TextDisabled("Assets directory does not exist");
        return;
    }

    std::vector<std::filesystem::directory_entry> entries;
    for (const std::filesystem::directory_entry& entry :
        std::filesystem::directory_iterator(path, error)) {
        entries.push_back(entry);
    }

    if (error) {
        ImGui::TextDisabled("Failed to read directory");
        return;
    }

    std::sort(entries.begin(), entries.end(),
        [](const std::filesystem::directory_entry& left,
           const std::filesystem::directory_entry& right) {
            if (left.is_directory() != right.is_directory()) {
                return left.is_directory();
            }

            return left.path().filename().string() < right.path().filename().string();
        });

    for (const std::filesystem::directory_entry& entry : entries) {
        draw_entry(entry);
    }
}

void EditorProjectPanel::draw_entry(const std::filesystem::directory_entry& entry) {
    const std::filesystem::path path = entry.path();
    const std::string name = path.filename().string();
    if (entry.is_regular_file() && path.extension() == ".meta") {
        return;
    }

    if (entry.is_directory()) {
        ImGuiTreeNodeFlags flags =
            ImGuiTreeNodeFlags_OpenOnArrow |
            ImGuiTreeNodeFlags_SpanAvailWidth;

        bool open = ImGui::TreeNodeEx(name.c_str(), flags);
        if (!model_import_job_.busy()) accept_material_drop(path);
        if (open) {
            draw_directory_tree(path);
            ImGui::TreePop();
        }

        return;
    }

    const bool selected = path == selected_asset_path_;
    const bool is_material = path.extension() == MaterialAssetSerializer::kFileExtension;
    const bool is_model = is_model_source(path);
    if (ImGui::Selectable(name.c_str(), selected)) {
        if (is_material) {
            select_material(path);
        } else {
            clear_selection();
            selected_asset_path_ = path;
        }
    }

    if (ImGui::BeginPopupContextItem()) {
        const bool import_busy = model_import_job_.busy();
        ImGui::BeginDisabled(import_busy);
        if (is_model && ImGui::MenuItem("Reimport")) {
            import_model_asset_from_path(path);
        }
        if (is_model && ImGui::MenuItem("Rename")) {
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
    if (is_model && !model_import_job_.busy() &&
        ImGui::BeginDragDropSource()) {
        const std::string path_text = path.string();
        ImGui::SetDragDropPayload(
            kModelDragPayload,
            path_text.c_str(),
            path_text.size() + 1);
        ImGui::Text("Model: %s", name.c_str());
        ImGui::EndDragDropSource();
    }
}
