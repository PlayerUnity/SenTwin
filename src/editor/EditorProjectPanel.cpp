#include "EditorProjectPanel.h"

#include "../assets/AssetUuid.h"
#include "../assets/AssetManager.h"
#include "../assets/MaterialAssetSerializer.h"
#include "../core/Log.h"

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <system_error>
#include <vector>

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

} // namespace

void EditorProjectPanel::set_asset_manager(AssetManager* asset_manager) {
    asset_manager_ = asset_manager;
}

bool EditorProjectPanel::draw() {
    ensure_assets_directory();
    bool refreshed = false;

    ImGui::Begin("Project");

    if (ImGui::Button("Refresh")) {
        if (asset_manager_) {
            asset_manager_->reload_material_assets();
        }
        refreshed = true;
        initialized_ = false;
        ensure_assets_directory();
        reload_selected_material();
    }

    ImGui::SameLine();
    ImGui::TextDisabled("%s", root_path_.string().c_str());
    accept_material_drop(root_path_);
    ImGui::Separator();

    draw_directory_tree(root_path_);
    draw_context_menu();
    draw_delete_confirmation();

    if (process_pending_file_operations()) {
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

    if (ImGui::BeginMenu("Create")) {
        if (ImGui::MenuItem("Material")) {
            create_material_asset();
        }
        ImGui::EndMenu();
    }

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
        ImGui::TextDisabled("This removes the file from disk and cannot be undone here.");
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
    ImGui::EndDragDropTarget();
}

bool EditorProjectPanel::process_pending_file_operations() {
    bool changed = false;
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
                std::filesystem::rename(source, destination, error);
                if (error) {
                    NEXUS_ERROR("Cannot move Project asset '{}' to '{}': {}",
                        source.string(), destination.string(), error.message());
                } else {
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
    if (!selected_material_ && selected_asset_path_.empty()) {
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

    if (entry.is_directory()) {
        ImGuiTreeNodeFlags flags =
            ImGuiTreeNodeFlags_OpenOnArrow |
            ImGuiTreeNodeFlags_SpanAvailWidth;

        bool open = ImGui::TreeNodeEx(name.c_str(), flags);
        accept_material_drop(path);
        if (open) {
            draw_directory_tree(path);
            ImGui::TreePop();
        }

        return;
    }

    const bool selected = path == selected_asset_path_;
    const bool is_material = path.extension() == MaterialAssetSerializer::kFileExtension;
    if (ImGui::Selectable(name.c_str(), selected)) {
        if (is_material) {
            select_material(path);
        } else {
            clear_selection();
            selected_asset_path_ = path;
        }
    }

    if (ImGui::BeginPopupContextItem()) {
        if (ImGui::MenuItem("Delete")) {
            delete_candidate_path_ = path;
        }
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
}
