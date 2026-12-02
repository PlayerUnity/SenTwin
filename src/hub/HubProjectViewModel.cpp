#include "HubProjectViewModel.h"

#include "../core/Utf8Path.h"

#include <algorithm>
#include <cctype>
#include <unordered_set>

namespace sentwin::hub {
namespace {

std::filesystem::path normalized_absolute(
    const std::filesystem::path& path) {
    if (path.empty()) return {};
    std::error_code error;
    const auto absolute = std::filesystem::absolute(path, error);
    return (error ? path : absolute).lexically_normal();
}

std::string normalized_path_key(const std::filesystem::path& path) {
    std::string key = core::path_to_utf8(normalized_absolute(path));
#ifdef _WIN32
    std::transform(key.begin(), key.end(), key.begin(),
        [](unsigned char value) {
            return static_cast<char>(std::tolower(value));
        });
#endif
    return key;
}

} // namespace

std::vector<HubProjectViewModel> HubProjectViewModelBuilder::build(
    const core::RecentProjectsStore& recent_projects) {
    return build(recent_projects.entries());
}

std::vector<HubProjectViewModel> HubProjectViewModelBuilder::build(
    const std::vector<core::RecentProjectEntry>& entries) {
    std::vector<HubProjectViewModel> result;
    result.reserve(entries.size());
    std::unordered_set<std::string> seen_uuids;
    std::unordered_set<std::string> seen_paths;

    for (const auto& entry : entries) {
        const auto project_file = normalized_absolute(entry.project_file);
        const auto path_key = normalized_path_key(project_file);
        const bool duplicate_uuid = !entry.project_uuid.empty() &&
            seen_uuids.contains(entry.project_uuid);
        const bool duplicate_path = !path_key.empty() &&
            seen_paths.contains(path_key);
        if (duplicate_uuid || duplicate_path)
            continue;
        if (!entry.project_uuid.empty()) seen_uuids.insert(entry.project_uuid);
        if (!path_key.empty()) seen_paths.insert(path_key);

        std::error_code filesystem_error;
        const bool available = std::filesystem::is_regular_file(
            project_file, filesystem_error);
        HubProjectViewModel view_model;
        view_model.project_name = entry.project_name;
        view_model.project_uuid = entry.project_uuid;
        view_model.project_file = project_file;
        view_model.last_opened_time = entry.last_opened_time;
        view_model.engine_version = entry.engine_version;
        view_model.path_available = available;
        view_model.validation_state = available
            ? HubProjectValidationState::PendingValidation
            : HubProjectValidationState::PathMissing;
        view_model.thumbnail_path = normalized_absolute(
            project_file.parent_path() / "ProjectSettings" /
            "ProjectThumbnail.png");
        if (!available)
            view_model.error_message = "Project file is not available";
        result.push_back(std::move(view_model));
    }
    return result;
}

} // namespace sentwin::hub
