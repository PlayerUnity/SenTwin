#include "ModelTextureDependency.h"

#include <algorithm>
#include <cctype>

namespace {

std::string lowercase(std::string value) {
    std::transform(
        value.begin(), value.end(), value.begin(),
        [](unsigned char character) {
            return static_cast<char>(std::tolower(character));
        });
    return value;
}

std::filesystem::path dependency_relative_path(
    const std::filesystem::path& model_path,
    const std::filesystem::path& referenced_path) {
    const std::filesystem::path filename =
        referenced_path.filename();
    if (filename.empty()) return {};

    std::filesystem::path parent =
        referenced_path.parent_path().filename();
    if (lowercase(parent.extension().string()) == ".fbm")
        parent.clear();

    // Keeping the immediate source directory distinguishes common packages
    // such as TEX/albedo.tga and decals/albedo.tga, while dropping absolute
    // drive prefixes and any '..' traversal.
    if (!parent.empty() && parent != "." && parent != "..")
        return parent / filename;
    return filename;
}

void append_unique(
    std::vector<std::filesystem::path>& paths,
    std::filesystem::path path) {
    path = path.lexically_normal();
    if (path.empty()) return;
    if (std::find(paths.begin(), paths.end(), path) == paths.end())
        paths.push_back(std::move(path));
}

} // namespace

namespace sentwin::assets {

bool supported_model_texture_dependency(
    const std::filesystem::path& path) {
    const std::string extension =
        lowercase(path.extension().string());
    return extension == ".tga" ||
        extension == ".png" ||
        extension == ".jpg" ||
        extension == ".jpeg" ||
        extension == ".bmp" ||
        extension == ".hdr";
}

std::filesystem::path project_model_texture_dependency_path(
    const std::filesystem::path& project_model_path,
    const std::filesystem::path& referenced_path) {
    const std::filesystem::path relative =
        dependency_relative_path(
            project_model_path, referenced_path);
    if (relative.empty()) return {};
    return (project_model_texture_dependency_root(
                project_model_path) /
            relative).lexically_normal();
}

std::filesystem::path project_model_texture_dependency_root(
    const std::filesystem::path& project_model_path) {
    auto directory_name = project_model_path.stem();
    directory_name += ".fbm";
    return (project_model_path.parent_path() / directory_name).lexically_normal();
}

std::vector<std::filesystem::path> model_texture_dependency_candidates(
    const std::filesystem::path& model_path,
    const std::filesystem::path& referenced_path) {
    std::vector<std::filesystem::path> result;
    if (referenced_path.is_absolute()) {
        append_unique(result, referenced_path);
    } else {
        append_unique(
            result,
            model_path.parent_path() / referenced_path);
    }
    append_unique(
        result,
        project_model_texture_dependency_path(
            model_path, referenced_path));
    append_unique(
        result,
        model_path.parent_path() / referenced_path.filename());
    return result;
}

} // namespace sentwin::assets
