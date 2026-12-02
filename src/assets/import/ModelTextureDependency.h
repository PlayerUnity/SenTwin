#pragma once

#include <filesystem>
#include <vector>

namespace sentwin::assets {

bool supported_model_texture_dependency(
    const std::filesystem::path& path);

std::filesystem::path project_model_texture_dependency_root(
    const std::filesystem::path& project_model_path);

std::filesystem::path project_model_texture_dependency_path(
    const std::filesystem::path& project_model_path,
    const std::filesystem::path& referenced_path);

std::vector<std::filesystem::path> model_texture_dependency_candidates(
    const std::filesystem::path& model_path,
    const std::filesystem::path& referenced_path);

} // namespace sentwin::assets
