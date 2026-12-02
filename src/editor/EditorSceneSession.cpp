#include "EditorSceneSession.h"

#include "../core/ProjectContext.h"
#include "../core/ProjectSettingsService.h"
#include "../core/Utf8Path.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <nlohmann/json.hpp>
#include <vector>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif

namespace sentwin::editor {

namespace {

std::filesystem::path normalized_absolute(
    const std::filesystem::path& path) {
    std::error_code error;
    const auto absolute = std::filesystem::absolute(path, error);
    return (error ? path : absolute).lexically_normal();
}

bool path_within(
    const std::filesystem::path& root,
    const std::filesystem::path& candidate) {
    if (root.empty() || candidate.empty()) return false;
    const auto relative = normalized_absolute(candidate).lexically_relative(
        normalized_absolute(root));
    if (relative.empty() || relative.is_absolute()) return false;
    for (const auto& part : relative)
        if (part == "..") return false;
    return true;
}

std::filesystem::path from_assets_relative(
    const sentwin::core::ProjectContext& context,
    const std::string& value) {
    if (value.empty()) return {};
    const auto candidate = normalized_absolute(
        context.assets_root / sentwin::core::path_from_utf8(value));
    return path_within(context.assets_root, candidate) ? candidate
                                                       : std::filesystem::path{};
}

std::string to_assets_relative(
    const sentwin::core::ProjectContext& context,
    const std::filesystem::path& value) {
    if (!path_within(context.assets_root, value)) return {};
    return sentwin::core::path_to_utf8(
        normalized_absolute(value).lexically_relative(
            normalized_absolute(context.assets_root)));
}

bool replace_file(
    const std::filesystem::path& temporary,
    const std::filesystem::path& destination,
    std::string& error) {
#ifdef _WIN32
    if (!MoveFileExW(temporary.c_str(), destination.c_str(),
            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        error = "cannot atomically replace EditorSession.json (Windows error " +
            std::to_string(GetLastError()) + ")";
        return false;
    }
    return true;
#else
    std::error_code filesystem_error;
    std::filesystem::rename(temporary, destination, filesystem_error);
    if (filesystem_error) error = filesystem_error.message();
    return !filesystem_error;
#endif
}

} // namespace

EditorSceneSessionLoadResult EditorSceneSession::load_from(
    const std::filesystem::path& path) {
    EditorSceneSessionLoadResult result;
    if (path.empty() || !path.is_absolute()) {
        result.error = "editor session path must be absolute";
        return result;
    }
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
        result.scene_path = sentwin::core::path_from_utf8(scene);
    } catch (const std::exception& exception) {
        result.error = exception.what();
    }
    return result;
}

bool EditorSceneSession::save_to(
    const std::filesystem::path& path,
    const std::filesystem::path& scene_path,
    std::string& error) {
    if (path.empty() || !path.is_absolute()) {
        error = "editor session path must be absolute";
        return false;
    }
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
            {"last_scene", sentwin::core::path_to_utf8(scene_path)},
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

bool EditorSceneSession::clear_from(
    const std::filesystem::path& state_file,
    std::string& error) {
    if (state_file.empty() || !state_file.is_absolute()) {
        error = "editor session path must be absolute";
        return false;
    }
    std::error_code filesystem_error;
    std::filesystem::remove(state_file, filesystem_error);
    if (filesystem_error) {
        error = filesystem_error.message();
        return false;
    }
    return true;
}

EditorSessionLoadResult EditorSceneSession::load(
    const sentwin::core::ProjectContext& context) {
    EditorSessionLoadResult result;
    result.state.project_uuid = context.project_uuid;
    const auto path = context.editor_session_path();
    std::error_code filesystem_error;
    if (!std::filesystem::is_regular_file(path, filesystem_error)) return result;
    try {
        std::ifstream stream(path, std::ios::binary);
        if (!stream) throw std::runtime_error("cannot open Editor session");
        const nlohmann::json document = nlohmann::json::parse(stream);
        const uint32_t schema = document.value("schema_version", 1u);
        if (schema == 1) {
            const auto legacy = sentwin::core::path_from_utf8(
                document.value("last_scene", std::string{}));
            if (is_scene_path_in_assets(legacy, context.assets_root))
                result.state.current_scene = normalized_absolute(legacy);
            result.loaded = true;
            return result;
        }
        if (schema != EditorSessionState::kSchemaVersion)
            throw std::runtime_error("unsupported Editor session schema");
        const std::string project_uuid =
            document.value("project_uuid", std::string{});
        if (project_uuid.empty() || project_uuid != context.project_uuid) {
            result.project_mismatch = true;
            result.warning = "Editor session belongs to another ProjectUuid";
            return result;
        }
        result.state.current_scene = from_assets_relative(
            context, document.value("current_scene", std::string{}));
        if (document.contains("recent_scenes") &&
            document["recent_scenes"].is_array()) {
            for (const auto& item : document["recent_scenes"]) {
                const auto scene = from_assets_relative(
                    context, item.get<std::string>());
                std::error_code exists_error;
                if (!scene.empty() && std::filesystem::is_regular_file(
                        scene, exists_error) && !exists_error)
                    result.state.recent_scenes.push_back(scene);
            }
        }
        result.state.panel_layout =
            document.value("panel_layout", std::string{});
        result.state.ui_editor_open = document.value("ui_editor_open", false);
        if(const auto it=document.find("hierarchy");it!=document.end() && it->is_object()) {
            const auto& hierarchy=*it;
            auto& observation=result.state.hierarchy;
            if(hierarchy.contains("expanded_objects") && hierarchy["expanded_objects"].is_array())
                for(const auto& id:hierarchy["expanded_objects"]) {
                    if(observation.expanded_objects.size()>=4096) break;
                    if(id.is_string()) {
                        const auto value=id.get<std::string>();
                        if(!value.empty() && value.size()<=128 &&
                            std::find(observation.expanded_objects.begin(),observation.expanded_objects.end(),value)==observation.expanded_objects.end())
                            observation.expanded_objects.push_back(value);
                    }
                }
            if(hierarchy.contains("expanded_nodes") && hierarchy["expanded_nodes"].is_array())
                for(const auto& node:hierarchy["expanded_nodes"]) {
                    if(observation.expanded_nodes.size()>=4096) break;
                    if(!node.is_object() || !node.contains("object_id") || !node["object_id"].is_string() ||
                        !node.contains("source_path") || !node["source_path"].is_string()) continue;
                    EditorSessionState::HierarchyObservation::SourceNode value{
                        node["object_id"].get<std::string>(),node["source_path"].get<std::string>()};
                    if(!value.object_id.empty() && value.object_id.size()<=128 && !value.source_path.empty() && value.source_path.size()<=4096)
                        observation.expanded_nodes.push_back(std::move(value));
                }
            if(hierarchy.contains("scroll_y") && hierarchy["scroll_y"].is_number()) {
                const auto scroll=hierarchy["scroll_y"].get<float>();
                if(std::isfinite(scroll)) observation.scroll_y=std::clamp(scroll,0.0f,100000000.0f);
            }
        }
        if (document.contains("ui_canvas_positions") && document["ui_canvas_positions"].is_array()) {
            for (const auto& item : document["ui_canvas_positions"]) {
                if (result.state.ui_canvas_positions.size() >= 4096) break;
                EditorSessionState::CanvasPlacement p{item.value("object_id", std::string{}), item.value("x", 0.f), item.value("y", 0.f)};
                if (!p.object_id.empty() && std::isfinite(p.x) && std::isfinite(p.y) && std::abs(p.x) <= 10000000 && std::abs(p.y) <= 10000000)
                    result.state.ui_canvas_positions.push_back(std::move(p));
            }
        }
        result.state.ui_locale = document.value("ui_locale", std::string{"zh"});
        if (result.state.ui_locale != "en" && result.state.ui_locale != "zh")
            result.state.ui_locale = "zh";
        if (document.contains("scene_camera")) {
            const auto& camera = document["scene_camera"];
            const auto position = camera.value(
                "position", std::vector<float>{});
            if (position.size() == 3) {
                result.state.scene_camera.position =
                    {position[0], position[1], position[2]};
                result.state.scene_camera.yaw_radians =
                    camera.value("yaw_radians", 0.0f);
                result.state.scene_camera.pitch_radians =
                    camera.value("pitch_radians", 0.0f);
                result.state.scene_camera.valid = true;
            }
        }
        result.state.selected_game_object_uuid =
            document.value("selected_game_object_uuid", std::string{});
        result.state.project_directory = from_assets_relative(
            context, document.value("project_directory", std::string{}));
        result.loaded = true;
    } catch (const std::exception& exception) {
        result.warning = std::string(
            "Cannot restore Editor session; using safe defaults: ") +
            exception.what();
        result.state = {};
        result.state.project_uuid = context.project_uuid;
    }
    return result;
}

bool EditorSceneSession::save(
    const sentwin::core::ProjectContext& context,
    const EditorSessionState& input,
    std::string& error) {
    EditorSessionState state = input;
    state.project_uuid = context.project_uuid;
    std::vector<std::string> recent;
    for (const auto& scene : state.recent_scenes) {
        const std::string relative = to_assets_relative(context, scene);
        if (!relative.empty() &&
            std::find(recent.begin(), recent.end(), relative) == recent.end())
            recent.push_back(relative);
        if (recent.size() == 10) break;
    }
    nlohmann::json canvas_positions = nlohmann::json::array();
    for (const auto& p : state.ui_canvas_positions)
        if (!p.object_id.empty() && std::isfinite(p.x) && std::isfinite(p.y))
            canvas_positions.push_back({{"object_id", p.object_id}, {"x", p.x}, {"y", p.y}});
    const nlohmann::json document{
        {"schema_version", EditorSessionState::kSchemaVersion},
        {"project_uuid", context.project_uuid},
        {"current_scene", to_assets_relative(context, state.current_scene)},
        {"recent_scenes", recent},
        {"panel_layout", state.panel_layout},
        {"ui_editor_open", state.ui_editor_open},
        {"ui_canvas_positions", canvas_positions},
        {"hierarchy", [&] {
            auto nodes=nlohmann::json::array();
            for(const auto& node:state.hierarchy.expanded_nodes)
                if(nodes.size()<4096 && !node.object_id.empty() && node.object_id.size()<=128 &&
                    !node.source_path.empty() && node.source_path.size()<=4096)
                    nodes.push_back({{"object_id",node.object_id},{"source_path",node.source_path}});
            auto objects=nlohmann::json::array();
            for(const auto& id:state.hierarchy.expanded_objects)
                if(objects.size()<4096 && !id.empty() && id.size()<=128) objects.push_back(id);
            return nlohmann::json{{"expanded_objects",objects},{"expanded_nodes",nodes},
                {"scroll_y",std::isfinite(state.hierarchy.scroll_y)?std::clamp(state.hierarchy.scroll_y,0.0f,100000000.0f):0.0f}};
        }()},
        {"ui_locale", state.ui_locale == "en" ? "en" : "zh"},
        {"scene_camera", {
            {"position", state.scene_camera.position},
            {"yaw_radians", state.scene_camera.yaw_radians},
            {"pitch_radians", state.scene_camera.pitch_radians},
        }},
        {"selected_game_object_uuid", state.selected_game_object_uuid},
        {"project_directory",
            to_assets_relative(context, state.project_directory)},
    };
    const auto destination = context.editor_session_path();
    const auto temporary = std::filesystem::path(
        destination.string() + ".tmp");
    std::error_code filesystem_error;
    std::filesystem::create_directories(
        destination.parent_path(), filesystem_error);
    if (filesystem_error) {
        error = filesystem_error.message();
        return false;
    }
    try {
        std::ofstream stream(
            temporary, std::ios::binary | std::ios::trunc);
        if (!stream) throw std::runtime_error("cannot create session temp file");
        stream << document.dump(2) << '\n';
        stream.flush();
        if (!stream) throw std::runtime_error("cannot write session temp file");
        stream.close();
        if (!replace_file(temporary, destination, error)) {
            std::filesystem::remove(temporary, filesystem_error);
            return false;
        }
        return true;
    } catch (const std::exception& exception) {
        std::filesystem::remove(temporary, filesystem_error);
        error = exception.what();
        return false;
    }
}

bool EditorSceneSession::update_current_scene(
    const sentwin::core::ProjectContext& context,
    const std::filesystem::path& scene_path,
    std::string& error) {
    EditorSessionState state = load(context).state;
    state.project_uuid = context.project_uuid;
    state.current_scene = normalized_absolute(scene_path);
    state.recent_scenes.erase(std::remove(
        state.recent_scenes.begin(), state.recent_scenes.end(),
        state.current_scene), state.recent_scenes.end());
    state.recent_scenes.insert(state.recent_scenes.begin(), state.current_scene);
    return save(context, state, error);
}

bool EditorSceneSession::is_scene_path_in_assets(
    const std::filesystem::path& scene_path,
    const std::filesystem::path& assets_root) {
    if (scene_path.empty() || assets_root.empty()) return false;
    const auto path = normalized_absolute(scene_path);
    const auto root = normalized_absolute(assets_root);
    const auto relative = path.lexically_relative(root);
    if (relative.empty() || relative.is_absolute()) return false;
    for (const auto& part : relative) {
        if (part == "..") return false;
    }
    const auto extension = path.extension();
    return extension == ".scene" || extension == ".nscene";
}

EditorInitialSceneResult EditorSceneSession::resolve_initial_scene(
    const sentwin::core::ProjectContext& project_context) {
    EditorInitialSceneResult result;
    const auto full_session = load(project_context);
    const auto& session_scene = full_session.state.current_scene;
    if (!session_scene.empty()) {
        std::error_code error;
        if (is_scene_path_in_assets(
                session_scene, project_context.assets_root) &&
            std::filesystem::is_regular_file(session_scene, error) &&
            !error) {
            result.source = EditorInitialSceneSource::Session;
            result.scene_path = normalized_absolute(session_scene);
            return result;
        }
        result.diagnostic = "last Scene session path is unavailable or "
            "outside the project Assets directory";
    } else if (!full_session.warning.empty()) {
        result.diagnostic = full_session.warning;
    }

    const auto settings =
        sentwin::core::ProjectSettingsService::load(project_context);
    if (!settings.settings.default_scene.empty()) {
        const auto configured = normalized_absolute(
            project_context.assets_root /
            settings.settings.default_scene);
        std::error_code error;
        if (is_scene_path_in_assets(
                configured, project_context.assets_root) &&
            std::filesystem::is_regular_file(configured, error) && !error) {
            result.source = EditorInitialSceneSource::ProjectSettingsDefault;
            result.scene_path = configured;
            return result;
        }
        if (!result.diagnostic.empty()) result.diagnostic += "; ";
        result.diagnostic +=
            "configured default Scene is unavailable";
    }

    std::vector<std::filesystem::path> scenes;
    std::error_code error;
    if (std::filesystem::is_directory(project_context.assets_root, error) &&
        !error) {
        std::filesystem::recursive_directory_iterator iterator(
            project_context.assets_root,
            std::filesystem::directory_options::skip_permission_denied,
            error);
        const std::filesystem::recursive_directory_iterator end;
        while (!error && iterator != end) {
            const auto extension = iterator->path().extension();
            if (iterator->is_regular_file(error) && !error &&
                (extension == ".scene" || extension == ".nscene")) {
                scenes.push_back(normalized_absolute(iterator->path()));
            }
            iterator.increment(error);
        }
    }
    std::sort(scenes.begin(), scenes.end());
    if (!scenes.empty()) {
        result.source = EditorInitialSceneSource::ExistingProjectScene;
        result.scene_path = scenes.front();
        return result;
    }

    result.source = EditorInitialSceneSource::Untitled;
    result.scene_path.clear();
    return result;
}

} // namespace sentwin::editor
