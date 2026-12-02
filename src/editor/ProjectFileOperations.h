#pragma once
#include "../core/ProjectContext.h"
#include "../assets/import/ModelSourceMeta.h"
#include "../assets/import/ModelAssetDeletionService.h"
#include <atomic>
#include <memory>
#include <vector>

namespace sentwin::editor {
enum class ProjectFileOperation { Move, Remove };
struct ProjectFileOperationRequest {
    core::ProjectContext project;
    std::filesystem::path source, destination;
    ProjectFileOperation operation = ProjectFileOperation::Move;
    std::shared_ptr<std::atomic_bool> cancelled;
};
struct ProjectFileOperationResult {
    bool success = false;
    bool cancelled = false;
    std::string error;
    std::filesystem::path source, destination, recovery_path;
    ProjectFileOperation operation = ProjectFileOperation::Move;
    bool directory = false;
    std::vector<std::filesystem::path> files;
    std::vector<std::pair<std::filesystem::path, assets::ModelSourceMeta>> models;
    std::vector<std::pair<std::filesystem::path, assets::ModelAssetDeletionResult>> model_deletions;
};
inline bool project_file_result_current(std::uint64_t expected, std::uint64_t current, bool closing) {
    return expected == current && !closing;
}
inline std::filesystem::path project_file_remapped_path(const std::filesystem::path& source,
    const std::filesystem::path& destination, const std::filesystem::path& path, bool directory) {
    if (!directory || path.lexically_normal() == source.lexically_normal()) return destination.lexically_normal();
    return (destination / path.lexically_relative(source)).lexically_normal();
}
// Strict descendant check, including canonical resolution. Never permits Assets itself.
bool project_asset_descendant(const std::filesystem::path& root, const std::filesystem::path& path);
ProjectFileOperationResult perform_project_file_operation(const ProjectFileOperationRequest& request);
} // namespace sentwin::editor
