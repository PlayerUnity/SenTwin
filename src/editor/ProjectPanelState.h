#pragma once

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

enum class InspectorSelectionSource { GameObject, ProjectAsset };

struct ProjectAssetIdentity {
    enum class Kind { AssetUuid, RelativePath };
    Kind kind = Kind::RelativePath;
    std::string value;
    bool operator==(const ProjectAssetIdentity&) const = default;
};

// UI-owned value state. Scene selection is deliberately not part of this type.
struct ProjectPanelState {
    std::string project_uuid;
    std::filesystem::path current_directory;
    std::vector<std::filesystem::path> navigation_history;
    std::size_t navigation_position = 0;
    std::vector<ProjectAssetIdentity> selected_assets;
    std::optional<ProjectAssetIdentity> selection_anchor;
    std::optional<ProjectAssetIdentity> primary_asset;
    std::string search_text;
    std::uint32_t thumbnail_size = 64;
    InspectorSelectionSource inspector_source = InspectorSelectionSource::GameObject;

    static std::optional<ProjectAssetIdentity> identity(
        const std::filesystem::path& root, const std::filesystem::path& path,
        const std::string& uuid = {}) {
        if (!uuid.empty()) return ProjectAssetIdentity{ProjectAssetIdentity::Kind::AssetUuid, uuid};
        const auto relative = path.lexically_normal().lexically_relative(root.lexically_normal());
        if (relative.empty() || relative.is_absolute()) return {};
        for (const auto& part : relative) if (part == "..") return {};
        return ProjectAssetIdentity{ProjectAssetIdentity::Kind::RelativePath, relative.generic_string()};
    }
    void reset(std::string project, const std::filesystem::path& root) {
        *this = {};
        project_uuid = std::move(project);
        navigate(root);
    }
    void navigate(const std::filesystem::path& directory) {
        const auto normalized = directory.lexically_normal();
        if (normalized == current_directory) return;
        if (!navigation_history.empty()) navigation_history.resize(navigation_position + 1);
        navigation_history.push_back(normalized);
        navigation_position = navigation_history.size() - 1;
        current_directory = normalized;
    }
    bool go_back() {
        if (navigation_position == 0 || navigation_history.empty()) return false;
        current_directory = navigation_history[--navigation_position]; return true;
    }
    bool go_forward() {
        if (navigation_position + 1 >= navigation_history.size()) return false;
        current_directory = navigation_history[++navigation_position]; return true;
    }
    void select(ProjectAssetIdentity id, bool additive = false) {
        if (!additive) { selected_assets.clear(); selection_anchor = id; }
        if (std::find(selected_assets.begin(), selected_assets.end(), id) == selected_assets.end())
            selected_assets.push_back(id);
        primary_asset = std::move(id);
        inspector_source = InspectorSelectionSource::ProjectAsset;
    }
    void clear_selection() {
        selected_assets.clear(); selection_anchor.reset(); primary_asset.reset();
        inspector_source = InspectorSelectionSource::GameObject;
    }
    void remove_selection(const ProjectAssetIdentity& id) {
        std::erase(selected_assets, id);
        if (selection_anchor == id) selection_anchor.reset();
        if (primary_asset == id) {
            primary_asset = selected_assets.empty() ? std::optional<ProjectAssetIdentity>{} : selected_assets.back();
        }
        if (selected_assets.empty()) inspector_source = InspectorSelectionSource::GameObject;
    }
};
