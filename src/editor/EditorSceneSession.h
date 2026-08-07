#pragma once

#include <filesystem>
#include <optional>
#include <string>

namespace nexus::editor {

struct EditorSceneSessionLoadResult {
    std::optional<std::filesystem::path> scene_path;
    std::string error;
};

class EditorSceneSession {
public:
    static std::filesystem::path state_path();
    static EditorSceneSessionLoadResult load();
    static EditorSceneSessionLoadResult load_from(
        const std::filesystem::path& state_file);
    static bool save(
        const std::filesystem::path& scene_path,
        std::string& error);
    static bool save_to(
        const std::filesystem::path& state_file,
        const std::filesystem::path& scene_path,
        std::string& error);
    static bool clear(std::string& error);
};

} // namespace nexus::editor
