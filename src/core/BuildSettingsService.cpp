#include "BuildSettingsService.h"

#include "Utf8Path.h"
#include "../assets/AssetUuid.h"
#include "../assets/registry/AssetRegistry.h"

#include <fstream>
#include <stdexcept>
#include <nlohmann/json.hpp>
#include <unordered_set>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif

namespace sentwin::core {
namespace {
using Json = nlohmann::json;
constexpr std::uintmax_t kMaxFileBytes = 4 * 1024 * 1024;
constexpr std::size_t kMaxScenes = 4096;

BuildSettingsResult fail(BuildSettingsError error, std::string message,
    const std::filesystem::path& file = {}, std::string uuid = {}) {
    return {error, std::move(message), file, std::move(uuid)};
}

std::filesystem::path normalized_absolute(const std::filesystem::path& path) {
    return std::filesystem::weakly_canonical(path);
}

bool within(const std::filesystem::path& child, const std::filesystem::path& root) {
    const auto relative = normalized_absolute(child).lexically_relative(normalized_absolute(root));
    if (relative.empty()) return normalized_absolute(child) == normalized_absolute(root);
    return !relative.is_absolute() && *relative.begin() != "..";
}

BuildSettingsResult validate_project(const ProjectContext& project) {
    std::string error;
    if (!project.valid(&error) || !project.project_root.is_absolute() ||
        !project.assets_root.is_absolute() || !project.project_settings_root.is_absolute())
        return fail(BuildSettingsError::InvalidProject,
            "BuildSettings requires a valid absolute ProjectContext: " + error);
    try {
        if (!within(project.assets_root, project.project_root) ||
            !within(project.project_settings_root, project.project_root) ||
            normalized_absolute(project.project_settings_root) == normalized_absolute(project.project_root) ||
            !within(BuildSettingsService::settings_path(project), project.project_settings_root))
            return fail(BuildSettingsError::InvalidProject,
                "BuildSettings directory must stay inside the current project.");
    } catch (const std::exception& e) {
        return fail(BuildSettingsError::InvalidProject, e.what());
    }
    return {};
}

bool diagnostic_path_valid(const ProjectContext& project,
    const std::filesystem::path& path) {
    if (path.empty() || path.has_root_path()) return false;
    for (const auto& part : path)
        if (part == "..") return false;
    return sentwin::assets::asset_type_from_extension(path.extension().string()) ==
            sentwin::assets::AssetType::Scene &&
        within(project.project_root / path, project.assets_root);
}

Json serialize(const BuildSettings& settings) {
    Json scenes = Json::array();
    for (const auto& scene : settings.scenes)
        scenes.push_back({{"asset_uuid", scene.asset_uuid},
            {"relative_path", path_to_utf8(scene.relative_path.lexically_normal())},
            {"enabled", scene.enabled}});
    return {{"format_version", settings.format_version},
        {"project_uuid", settings.project_uuid}, {"target", "WindowsX64"},
        {"scenes", std::move(scenes)},
        {"startup_scene_uuid", settings.startup_scene_uuid},
        {"product_name", settings.product_name},
        {"window", {{"width", settings.window_width}, {"height", settings.window_height}}}};
}

std::uint32_t read_uint(const Json& value) {
    if (!value.is_number_integer() || value.get<std::int64_t>() < 0 ||
        value.get<std::uint64_t>() > UINT32_MAX)
        throw std::runtime_error("Expected an unsigned 32-bit integer.");
    return value.get<std::uint32_t>();
}

BuildSettingsLoadResult read_file(const ProjectContext& project,
    const std::filesystem::path& file) {
    BuildSettingsLoadResult loaded;
    loaded.result.file = file;
    try {
        std::error_code ec;
        const auto status = std::filesystem::status(file, ec);
        if (!std::filesystem::exists(status) &&
            (!ec || ec == std::errc::no_such_file_or_directory)) {
            loaded.result = fail(BuildSettingsError::MissingFile,
                "BuildSettings.json does not exist; no file was created.", file);
            return loaded;
        }
        if (ec || !std::filesystem::is_regular_file(status)) {
            loaded.result = fail(BuildSettingsError::IoError,
                ec ? ec.message() : "BuildSettings path is not a regular file.", file);
            return loaded;
        }
        if (std::filesystem::file_size(file) > kMaxFileBytes)
            throw std::runtime_error("BuildSettings exceeds the 4 MiB limit.");
        std::ifstream input(file, std::ios::binary);
        if (!input) {
            loaded.result = fail(BuildSettingsError::IoError,
                "Cannot open BuildSettings file.", file);
            return loaded;
        }
        const auto document = Json::parse(input);
        BuildSettings settings;
        settings.format_version = read_uint(document.at("format_version"));
        if (settings.format_version != BuildSettings::kFormatVersion) {
            loaded.result = fail(BuildSettingsError::UnsupportedVersion,
                "Unsupported BuildSettings format_version; original file preserved.", file);
            return loaded;
        }
        if (document.at("target").get<std::string>() != "WindowsX64") {
            loaded.result = fail(BuildSettingsError::UnsupportedTarget,
                "Only WindowsX64 is supported.", file);
            return loaded;
        }
        settings.project_uuid = document.at("project_uuid").get<std::string>();
        settings.product_name = document.at("product_name").get<std::string>();
        settings.startup_scene_uuid = document.at("startup_scene_uuid").get<std::string>();
        settings.window_width = read_uint(document.at("window").at("width"));
        settings.window_height = read_uint(document.at("window").at("height"));
        const auto& scenes = document.at("scenes");
        if (!scenes.is_array() || scenes.size() > kMaxScenes)
            throw std::runtime_error("Scene table must be an array with at most 4096 entries.");
        for (const auto& scene : scenes)
            settings.scenes.push_back({scene.at("asset_uuid").get<std::string>(),
                path_from_utf8(scene.at("relative_path").get<std::string>()),
                scene.at("enabled").get<bool>()});
        loaded.result = BuildSettingsService::validate(project, settings);
        loaded.result.file = file;
        if (loaded.result.success()) loaded.settings = std::move(settings);
    } catch (const std::exception& e) {
        loaded.result = fail(BuildSettingsError::DamagedFile,
            "Invalid BuildSettings file; original preserved: " + std::string(e.what()), file);
    }
    return loaded;
}
} // namespace

std::filesystem::path BuildSettingsService::settings_path(const ProjectContext& project) {
    return project.project_settings_root / "BuildSettings.json";
}

BuildSettings BuildSettingsService::defaults(const ProjectContext& project) {
    BuildSettings settings;
    settings.project_uuid = project.project_uuid;
    if (!project.project_name.empty()) settings.product_name = project.project_name;
    return settings;
}

BuildSettingsResult BuildSettingsService::validate(const ProjectContext& project,
    const BuildSettings& settings) {
    if (auto result = validate_project(project); !result.success()) return result;
    if (settings.project_uuid != project.project_uuid)
        return fail(BuildSettingsError::ProjectMismatch, "BuildSettings belongs to a different project.");
    if (settings.format_version != BuildSettings::kFormatVersion)
        return fail(BuildSettingsError::UnsupportedVersion, "Unsupported BuildSettings format_version.");
    if (settings.target != BuildTarget::WindowsX64)
        return fail(BuildSettingsError::UnsupportedTarget, "Only WindowsX64 is supported.");
    if (settings.product_name.empty() || settings.product_name.size() > 512 ||
        settings.product_name.find('\0') != std::string::npos ||
        settings.window_width == 0 || settings.window_width > 16384 ||
        settings.window_height == 0 || settings.window_height > 16384 ||
        settings.scenes.size() > kMaxScenes)
        return fail(BuildSettingsError::InvalidData, "Invalid product name, window size (1..16384), or Scene count.");
    std::unordered_set<std::string> uuids;
    bool enabled_scene = false;
    bool startup_valid = false;
    try {
        // dump also checks UTF-8, including product names and UUID strings.
        (void)serialize(settings).dump();
        for (const auto& scene : settings.scenes) {
            if (scene.asset_uuid.empty() || scene.asset_uuid.size() > 256 ||
                scene.asset_uuid.find('\0') != std::string::npos ||
                sentwin::assets::is_reserved_asset_uuid(scene.asset_uuid) ||
                !diagnostic_path_valid(project, scene.relative_path))
                return fail(BuildSettingsError::InvalidData,
                    "Scene requires a resource UUID and an Assets-contained project-relative Scene path.",
                    {}, scene.asset_uuid);
            if (!uuids.insert(scene.asset_uuid).second)
                return fail(BuildSettingsError::DuplicateSceneUuid, "Duplicate Scene UUID.", {}, scene.asset_uuid);
            enabled_scene |= scene.enabled;
            startup_valid |= scene.enabled && scene.asset_uuid == settings.startup_scene_uuid;
        }
    } catch (const std::exception& e) {
        return fail(BuildSettingsError::InvalidData, e.what());
    }
    if ((!settings.startup_scene_uuid.empty() && !startup_valid) ||
        (enabled_scene && settings.startup_scene_uuid.empty()))
        return fail(BuildSettingsError::InvalidStartupScene,
            "Startup Scene UUID must identify an enabled Scene in the ordered list.", {}, settings.startup_scene_uuid);
    return {};
}

BuildSettingsLoadResult BuildSettingsService::load(const ProjectContext& project,
    const sentwin::assets::AssetRegistry* registry) {
    if (auto result = validate_project(project); !result.success())
        return {std::move(result), {}, {}};
    auto loaded = read_file(project, settings_path(project));
    if (loaded.settings && registry) {
        loaded.result = resolve_scene_paths(project, *loaded.settings, *registry, &loaded.scene_issues);
        loaded.result.file = settings_path(project);
    }
    return loaded;
}

BuildSettingsResult BuildSettingsService::resolve_scene_paths(const ProjectContext& project,
    BuildSettings& settings, const sentwin::assets::AssetRegistry& registry,
    std::vector<BuildSettingsResult>* issues) {
    if (issues) issues->clear();
    if (auto result = validate(project, settings); !result.success()) return result;
    BuildSettingsResult startup_error;
    for (auto& scene : settings.scenes) {
        BuildSettingsResult issue;
        const auto* entry = registry.find_by_uuid(scene.asset_uuid);
        if (!entry || entry->missing)
            issue = fail(BuildSettingsError::SceneMissing, "Scene UUID is unavailable in this project's registry.", {}, scene.asset_uuid);
        else if (entry->type != sentwin::assets::AssetType::Scene)
            issue = fail(BuildSettingsError::SceneTypeMismatch, "Scene UUID resolves to a different asset type.", {}, scene.asset_uuid);
        else {
            try {
                const auto absolute = project.assets_root / entry->relative_path;
                if (!within(absolute, project.assets_root) || !std::filesystem::is_regular_file(absolute))
                    issue = fail(BuildSettingsError::SceneMissing, "Scene file is missing or outside AssetsRoot.", {}, scene.asset_uuid);
                else scene.relative_path = absolute.lexically_normal().lexically_relative(project.project_root.lexically_normal());
            } catch (const std::exception& e) {
                issue = fail(BuildSettingsError::IoError, e.what(), {}, scene.asset_uuid);
            }
        }
        if (!issue.success()) {
            if (scene.asset_uuid == settings.startup_scene_uuid) startup_error = issue;
            if (issues) issues->push_back(std::move(issue));
        }
    }
    return startup_error;
}

BuildSettingsResult BuildSettingsService::save(const ProjectContext& project,
    const BuildSettings& settings) {
    if (auto result = validate(project, settings); !result.success()) return result;
    const auto destination = settings_path(project);
    // Never replace a damaged, incompatible, or foreign-project settings file.
    const auto previous = read_file(project, destination);
    if (!previous.result.success() && previous.result.error != BuildSettingsError::MissingFile)
        return fail(BuildSettingsError::ExistingFileInvalid,
            "Existing BuildSettings was not overwritten: " + previous.result.message, destination);
    auto temporary = destination;
    temporary += path_from_utf8("." + generate_asset_uuid() + ".tmp");
    const auto cleanup = [&] { std::error_code ec; std::filesystem::remove(temporary, ec); };
    try {
        std::filesystem::create_directories(project.project_settings_root);
        {
            std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
            if (!output) {
                cleanup();
                return fail(BuildSettingsError::IoError, "Cannot create BuildSettings temporary file.", destination);
            }
            output << serialize(settings).dump(2) << '\n';
            output.flush();
            output.close();
            if (!output) {
                cleanup();
                return fail(BuildSettingsError::IoError, "Cannot write BuildSettings temporary file.", destination);
            }
        }
        const auto verified = read_file(project, temporary);
        if (!verified.result.success()) {
            cleanup();
            return fail(BuildSettingsError::IoError, "Temporary BuildSettings validation failed: " + verified.result.message, destination);
        }
#ifdef _WIN32
        if (!MoveFileExW(temporary.c_str(), destination.c_str(),
                MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            const auto error = GetLastError();
            cleanup();
            return fail(BuildSettingsError::IoError, "Atomic BuildSettings publish failed (Windows error " + std::to_string(error) + ").", destination);
        }
#else
        std::filesystem::rename(temporary, destination);
#endif
        return {BuildSettingsError::None, {}, destination, {}};
    } catch (const std::exception& e) {
        cleanup();
        return fail(BuildSettingsError::IoError, e.what(), destination);
    }
}
} // namespace sentwin::core
