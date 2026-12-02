#include "../../src/core/Log.h"
#include "../../src/core/ProjectDescriptor.h"
#include "../../src/core/ProjectLoader.h"
#include "../../src/editor/EditorSceneSession.h"
#include "../../src/assets/MaterialAssetSerializer.h"
#include "../../src/assets/registry/AssetRegistryScanner.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>

namespace {

void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

std::filesystem::path create_project(
    const std::filesystem::path& root,
    const std::string& name,
    const std::string& uuid) {
    std::filesystem::create_directories(root);
    sentwin::core::ProjectDescriptor descriptor;
    descriptor.engine_version = "0.1.0";
    descriptor.project_name = name;
    descriptor.project_uuid = uuid;
    const auto file = root / (name + ".project");
    std::string error;
    require(sentwin::core::ProjectDescriptorSerializer::save(
        file, descriptor, &error), error.c_str());
    return file;
}

void write_text(const std::filesystem::path& file, std::string_view text) {
    std::filesystem::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary | std::ios::trunc) << text;
}

void write_artifact_registry(
    const sentwin::core::ProjectContext& context,
    std::string_view artifact_uuid,
    std::string_view source_uuid) {
    const auto artifact_relative =
        std::filesystem::path("models") /
        (std::string(artifact_uuid) + ".model");
    write_text(context.artifact_root() / artifact_relative,
        std::string("artifact:") + std::string(artifact_uuid));
    nlohmann::json registry{
        {"version", 1},
        {"artifacts", nlohmann::json::array({{
            {"uuid", artifact_uuid},
            {"type", 2},
            {"path", artifact_relative.generic_string()},
            {"source_uuid", source_uuid},
            {"source_path", "models/source.fbx"},
            {"dependencies", nlohmann::json::array()},
            {"format_version", 1},
            {"state", 0},
        }})},
        {"sources", nlohmann::json::array({{
            {"source_uuid", source_uuid}, {"state", 0}
        }})},
    };
    write_text(context.artifact_registry_path(), registry.dump(2));
}

nlohmann::json read_json(const std::filesystem::path& file) {
    std::ifstream stream(file, std::ios::binary);
    nlohmann::json result;
    stream >> result;
    return result;
}

bool path_is_within(
    const std::filesystem::path& root,
    const std::filesystem::path& path) {
    const auto relative = path.lexically_relative(root);
    return !relative.empty() && *relative.begin() != "..";
}

} // namespace

int main() {
    using namespace sentwin::core;
    const auto test_root = std::filesystem::temp_directory_path() /
        std::filesystem::path(u8"SenTwin 双项目 隔离测试");
    std::filesystem::remove_all(test_root);

    const auto project_a_file = create_project(
        test_root / std::filesystem::path(u8"项目 A 工厂"),
        "ProjectA", "11111111-2222-4333-8444-555555555555");
    const auto project_b_file = create_project(
        test_root / std::filesystem::path(u8"项目 B 车间"),
        "ProjectB", "aaaaaaaa-bbbb-4ccc-8ddd-eeeeeeeeeeee");
    const auto loaded_a = ProjectLoader::load(project_a_file);
    const auto loaded_b = ProjectLoader::load(project_b_file);
    require(loaded_a.success && loaded_b.success,
        "Both isolated Projects must load");
    const auto& a = loaded_a.context;
    const auto& b = loaded_b.context;
    require(a.project_root != b.project_root &&
            a.assets_root != b.assets_root &&
            a.library_root != b.library_root &&
            a.logs_root != b.logs_root &&
            a.temp_root != b.temp_root &&
            a.project_settings_root != b.project_settings_root,
        "Project runtime roots are not isolated");

    MaterialAsset material_a;
    material_a.handle.uuid = "material-project-a";
    material_a.name = "Material A";
    MaterialAsset material_b;
    material_b.handle.uuid = "material-project-b";
    material_b.name = "Material B";
    std::string error;
    require(MaterialAssetSerializer::save(
        material_a, a.assets_root / "materials/A.mat", &error), error.c_str());
    require(MaterialAssetSerializer::save(
        material_b, b.assets_root / "materials/B.mat", &error), error.c_str());

    const auto registry_a = sentwin::assets::scan_asset_registry(a.assets_root);
    const auto registry_b = sentwin::assets::scan_asset_registry(b.assets_root);
    require(registry_a.registry.contains_uuid("material-project-a") &&
            !registry_a.registry.contains_uuid("material-project-b") &&
            registry_b.registry.contains_uuid("material-project-b") &&
            !registry_b.registry.contains_uuid("material-project-a"),
        "Asset Registry leaked resources between Projects");

    write_artifact_registry(a, "artifact-project-a", "source-project-a");
    write_artifact_registry(b, "artifact-project-b", "source-project-b");
    const auto artifact_a = read_json(a.artifact_registry_path());
    const auto artifact_b = read_json(b.artifact_registry_path());
    require(artifact_a["artifacts"][0]["uuid"] == "artifact-project-a" &&
            artifact_b["artifacts"][0]["uuid"] == "artifact-project-b" &&
            !std::filesystem::exists(
                a.artifact_root() / "models/artifact-project-b.model") &&
            !std::filesystem::exists(
                b.artifact_root() / "models/artifact-project-a.model"),
        "Artifact or Artifact Registry leaked between Projects");

    const auto scene_a = a.assets_root / "scenes/SceneA.scene";
    const auto scene_b = b.assets_root / "scenes/SceneB.scene";
    write_text(scene_a, R"({"project":"A"})");
    write_text(scene_b, R"({"project":"B"})");
    require(sentwin::editor::EditorSceneSession::save_to(
        a.editor_session_path(), scene_a, error), error.c_str());
    require(sentwin::editor::EditorSceneSession::save_to(
        b.editor_session_path(), scene_b, error), error.c_str());
    const auto session_a = sentwin::editor::EditorSceneSession::load_from(
        a.editor_session_path());
    const auto session_b = sentwin::editor::EditorSceneSession::load_from(
        b.editor_session_path());
    require(session_a.scene_path == scene_a && session_b.scene_path == scene_b &&
            !std::filesystem::exists(a.assets_root / "scenes/SceneB.scene") &&
            !std::filesystem::exists(b.assets_root / "scenes/SceneA.scene"),
        "Scene or Editor session leaked between Projects");

    write_text(a.temp_root / "A.tmp", "A");
    write_text(b.temp_root / "B.tmp", "B");
    write_text(a.project_settings_root / "A.json", "{}");
    write_text(b.project_settings_root / "B.json", "{}");
    require(!std::filesystem::exists(a.temp_root / "B.tmp") &&
            !std::filesystem::exists(b.temp_root / "A.tmp") &&
            !std::filesystem::exists(a.project_settings_root / "B.json") &&
            !std::filesystem::exists(b.project_settings_root / "A.json"),
        "Temp or ProjectSettings leaked between Projects");

    Log::init(a.logs_root);
    SENTWIN_INFO("ProjectA isolation marker");
    const auto log_a = Log::trace_log_path();
    Log::shutdown();
    Log::init(b.logs_root);
    SENTWIN_INFO("ProjectB isolation marker");
    const auto log_b = Log::trace_log_path();
    Log::shutdown();
    require(path_is_within(a.logs_root, log_a) &&
            path_is_within(b.logs_root, log_b) &&
            !path_is_within(a.logs_root, log_b) &&
            !path_is_within(b.logs_root, log_a),
        "Project logs were written outside their ProjectContext");

    std::filesystem::remove_all(test_root);
    std::cout << "Dual Project isolation tests passed\n";
    return 0;
}
