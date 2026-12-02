#include "core/ProjectSettingsService.h"

#include <filesystem>
#include <fstream>
#include <iostream>

namespace {

bool require(bool condition, const char* message) {
    if (!condition) std::cerr << "FAILED: " << message << '\n';
    return condition;
}

} // namespace

int main() {
    using namespace sentwin::core;
    bool passed = true;
    std::error_code filesystem_error;
    const auto root = std::filesystem::temp_directory_path() /
        std::filesystem::u8path("SenTwin 项目设置测试");
    std::filesystem::remove_all(root, filesystem_error);

    ProjectContext context;
    context.project_root = root;
    context.assets_root = root / "Assets";
    context.project_settings_root = root / "ProjectSettings";
    std::filesystem::create_directories(
        context.assets_root, filesystem_error);

    auto loaded = ProjectSettingsService::load(context);
    passed &= require(
        loaded.status ==
            ProjectSettingsLoadStatus::MissingUsingDefaults &&
        loaded.used_defaults() && loaded.settings.rendering.vsync,
        "missing settings must use defaults without failing");

    ProjectSettings settings = ProjectSettingsService::defaults();
    settings.default_scene =
        std::filesystem::u8path("场景/工厂.scene");
    settings.rendering.vsync = false;
    settings.rendering.msaa_samples = 4;
    settings.color_space = ProjectColorSpace::Gamma;
    settings.import_defaults.lod_count = 3;
    settings.import_defaults.use_vertex_colors = true;
    settings.import_defaults.import_external_textures = false;
    settings.project_unit = ProjectUnit::Millimeters;
    std::string error;
    passed &= require(
        ProjectSettingsService::save(context, settings, &error),
        "valid UTF-8 project settings must save atomically");
    loaded = ProjectSettingsService::load(context);
    passed &= require(
        loaded.loaded() &&
        loaded.settings.default_scene == settings.default_scene &&
        !loaded.settings.rendering.vsync &&
        loaded.settings.rendering.msaa_samples == 4 &&
        loaded.settings.color_space == ProjectColorSpace::Gamma &&
        loaded.settings.import_defaults.lod_count == 3 &&
        loaded.settings.import_defaults.use_vertex_colors &&
        !loaded.settings.import_defaults.import_external_textures &&
        loaded.settings.project_unit == ProjectUnit::Millimeters,
        "saved project settings must round-trip");
    passed &= require(
        !std::filesystem::exists(
            ProjectSettingsService::settings_path(context).string() +
            ".tmp"),
        "atomic settings save must not leave a temporary file");
    {
        std::ifstream input(ProjectSettingsService::settings_path(context));
        std::string text((std::istreambuf_iterator<char>(input)), {});
        input.close();
        const auto field = text.find("use_vertex_colors");
        passed &= require(field != std::string::npos, "Missing persisted vertex color option");
        if (field != std::string::npos) {
            text.replace(field, 17, "legacy_unused_key");
            { std::ofstream output(ProjectSettingsService::settings_path(context)); output << text; }
            loaded = ProjectSettingsService::load(context);
            passed &= require(loaded.loaded() && !loaded.settings.import_defaults.use_vertex_colors,
                "Old project settings must default to un-tinted model materials");
        }
    }

    {
        std::ifstream legacy_input(ProjectSettingsService::settings_path(context));
        std::string legacy((std::istreambuf_iterator<char>(legacy_input)), {});
        legacy_input.close();
        const auto version = legacy.find("\"format_version\": 2");
        if (version != std::string::npos) legacy.replace(version, 19, "\"format_version\": 1");
        { std::ofstream output(ProjectSettingsService::settings_path(context)); output << legacy; }
        loaded = ProjectSettingsService::load(context);
        passed &= require(loaded.loaded() && loaded.settings.format_version == ProjectSettings::kFormatVersion,
            "Legacy project defaults did not migrate in memory");
    }
    {
        std::ofstream damaged(
            ProjectSettingsService::settings_path(context),
            std::ios::binary | std::ios::trunc);
        damaged << "{ damaged json";
    }
    loaded = ProjectSettingsService::load(context);
    passed &= require(
        loaded.status ==
            ProjectSettingsLoadStatus::DamagedUsingDefaults &&
        loaded.used_defaults() && !loaded.warning.empty() &&
        loaded.settings.color_space == ProjectColorSpace::Linear,
        "damaged settings must return defaults and a warning");

    settings = ProjectSettingsService::defaults();
    settings.default_scene = "../Outside.scene";
    passed &= require(
        !ProjectSettingsService::save(context, settings, &error),
        "default Scene must not escape Project Assets");

    std::filesystem::remove_all(root, filesystem_error);
    return passed ? 0 : 1;
}
