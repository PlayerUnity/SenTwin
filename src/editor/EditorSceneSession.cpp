#include "EditorSceneSession.h"

#include "../core/Utf8Path.h"

#include <fstream>
#include <nlohmann/json.hpp>

namespace nexus::editor {

std::filesystem::path EditorSceneSession::state_path() {
    return "Library/EditorSession.json";
}

EditorSceneSessionLoadResult EditorSceneSession::load() {
    return load_from(state_path());
}

EditorSceneSessionLoadResult EditorSceneSession::load_from(
    const std::filesystem::path& path) {
    EditorSceneSessionLoadResult result;
    std::error_code filesystem_error;
    if (!std::filesystem::exists(path, filesystem_error)) {
        if (filesystem_error) result.error = filesystem_error.message();
        return result;
    }

    try {
        std::ifstream stream(path, std::ios::binary);
        if (!stream) {
            result.error = "cannot open editor session file";
            return result;
        }
        const nlohmann::json document = nlohmann::json::parse(stream);
        const std::string scene = document.value("last_scene", "");
        if (scene.empty()) {
            result.error = "last_scene is empty";
            return result;
        }
        result.scene_path = nexus::core::path_from_utf8(scene);
    } catch (const std::exception& exception) {
        result.error = exception.what();
    }
    return result;
}

bool EditorSceneSession::save(
    const std::filesystem::path& scene_path,
    std::string& error) {
    return save_to(state_path(), scene_path, error);
}

bool EditorSceneSession::save_to(
    const std::filesystem::path& path,
    const std::filesystem::path& scene_path,
    std::string& error) {
    if (scene_path.empty()) {
        error = "Scene path is empty";
        return false;
    }
    std::error_code filesystem_error;
    std::filesystem::create_directories(path.parent_path(), filesystem_error);
    if (filesystem_error) {
        error = filesystem_error.message();
        return false;
    }
    try {
        std::ofstream stream(path, std::ios::binary | std::ios::trunc);
        if (!stream) {
            error = "cannot write editor session file";
            return false;
        }
        const nlohmann::json document{
            {"schema_version", 1},
            {"last_scene", nexus::core::path_to_utf8(scene_path)},
        };
        stream << document.dump(2);
        if (!stream) {
            error = "failed while writing editor session file";
            return false;
        }
        return true;
    } catch (const std::exception& exception) {
        error = exception.what();
        return false;
    }
}

bool EditorSceneSession::clear(std::string& error) {
    std::error_code filesystem_error;
    std::filesystem::remove(state_path(), filesystem_error);
    if (filesystem_error) {
        error = filesystem_error.message();
        return false;
    }
    return true;
}

} // namespace nexus::editor
