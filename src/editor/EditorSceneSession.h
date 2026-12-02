#pragma once

#include <filesystem>
#include <array>
#include <optional>
#include <string>
#include <vector>

namespace sentwin::core {
struct ProjectContext;
}

namespace sentwin::editor {

struct EditorSceneSessionLoadResult {
    std::optional<std::filesystem::path> scene_path;
    std::string error;
};

struct EditorSceneCameraSession {
    std::array<float, 3> position{0.0f, 0.0f, 3.0f};
    float yaw_radians = 0.0f;
    float pitch_radians = 0.0f;
    bool valid = false;
};

struct EditorSessionState {
    static constexpr uint32_t kSchemaVersion = 2;
    std::string project_uuid;
    std::filesystem::path current_scene;
    std::vector<std::filesystem::path> recent_scenes;
    std::string panel_layout;
    bool ui_editor_open = false;
    struct CanvasPlacement { std::string object_id; float x = 0, y = 0; };
    std::vector<CanvasPlacement> ui_canvas_positions;
    struct HierarchyObservation {
        struct SourceNode { std::string object_id, source_path; };
        std::vector<std::string> expanded_objects;
        std::vector<SourceNode> expanded_nodes;
        float scroll_y = 0;
    } hierarchy;
    EditorSceneCameraSession scene_camera;
    std::string selected_game_object_uuid;
    std::filesystem::path project_directory;
    std::string ui_locale = "zh";
};

struct EditorSessionLoadResult {
    EditorSessionState state;
    std::string warning;
    bool loaded = false;
    bool project_mismatch = false;
};

enum class EditorInitialSceneSource {
    Session,
    ProjectSettingsDefault,
    ExistingProjectScene,
    Untitled,
};

struct EditorInitialSceneResult {
    EditorInitialSceneSource source = EditorInitialSceneSource::Untitled;
    std::filesystem::path scene_path;
    std::string diagnostic;
};

class EditorSceneSession {
public:
    static EditorSceneSessionLoadResult load_from(
        const std::filesystem::path& state_file);
    static bool save_to(
        const std::filesystem::path& state_file,
        const std::filesystem::path& scene_path,
        std::string& error);
    static bool clear_from(
        const std::filesystem::path& state_file,
        std::string& error);
    static EditorSessionLoadResult load(
        const sentwin::core::ProjectContext& project_context);
    static bool save(
        const sentwin::core::ProjectContext& project_context,
        const EditorSessionState& state,
        std::string& error);
    static bool update_current_scene(
        const sentwin::core::ProjectContext& project_context,
        const std::filesystem::path& scene_path,
        std::string& error);
    static EditorInitialSceneResult resolve_initial_scene(
        const sentwin::core::ProjectContext& project_context);
    static bool is_scene_path_in_assets(
        const std::filesystem::path& scene_path,
        const std::filesystem::path& assets_root);
};

} // namespace sentwin::editor
