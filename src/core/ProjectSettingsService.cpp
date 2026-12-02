#include "ProjectSettingsService.h"

#include "Utf8Path.h"

#include <fstream>
#include <nlohmann/json.hpp>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif

namespace sentwin::core {
namespace {

using Json = nlohmann::json;

bool set_error(std::string* error, std::string message) {
    if (error) *error = std::move(message);
    return false;
}

bool safe_relative_scene(const std::filesystem::path& path) {
    if (path.empty()) return true;
    const auto extension = path.extension();
    if (path.is_absolute() || path.has_root_path() ||
        (extension != ".scene" && extension != ".nscene"))
        return false;
    for (const auto& part : path.lexically_normal())
        if (part == "..") return false;
    return true;
}

ProjectColorSpace parse_color_space(const std::string& value) {
    if (value == "Linear") return ProjectColorSpace::Linear;
    if (value == "Gamma") return ProjectColorSpace::Gamma;
    throw std::runtime_error("unknown color_space: " + value);
}

ProjectUnit parse_project_unit(const std::string& value) {
    if (value == "Meters") return ProjectUnit::Meters;
    if (value == "Centimeters") return ProjectUnit::Centimeters;
    if (value == "Millimeters") return ProjectUnit::Millimeters;
    throw std::runtime_error("unknown project_unit: " + value);
}

bool publish_atomic(
    const std::filesystem::path& temporary,
    const std::filesystem::path& destination,
    std::string* error) {
#ifdef _WIN32
    if (!MoveFileExW(
            temporary.c_str(), destination.c_str(),
            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        return set_error(error,
            "cannot atomically replace ProjectSettings.json (Windows error " +
            std::to_string(GetLastError()) + ")");
    }
    return true;
#else
    std::error_code filesystem_error;
    std::filesystem::rename(temporary, destination, filesystem_error);
    return filesystem_error
        ? set_error(error, filesystem_error.message())
        : true;
#endif
}

Json serialize(const ProjectSettings& value) {
    return Json{
        {"format_version", value.format_version},
        {"default_scene", path_to_utf8(value.default_scene)},
        {"rendering", {
            {"vsync", value.rendering.vsync},
            {"msaa_samples", value.rendering.msaa_samples},
            {"automatic_lod", value.rendering.automatic_lod},
            {"meshlet_culling", value.rendering.meshlet_culling},
            {"hi_z_occlusion", value.rendering.hi_z_occlusion},
        }},
        {"color_space", project_color_space_name(value.color_space)},
        {"import_defaults", {
            {"preserve_node_hierarchy",
                value.import_defaults.preserve_node_hierarchy},
            {"generate_missing_normals",
                value.import_defaults.generate_missing_normals},
            {"generate_missing_tangents",
                value.import_defaults.generate_missing_tangents},
            {"import_materials", value.import_defaults.import_materials},
            {"import_textures", value.import_defaults.import_textures},
            {"import_embedded_textures", value.import_defaults.import_embedded_textures},
            {"import_external_textures", value.import_defaults.import_external_textures},
            {"use_vertex_colors", value.import_defaults.use_vertex_colors},
            {"generate_mesh_chunks",
                value.import_defaults.generate_mesh_chunks},
            {"max_triangles_per_chunk",
                value.import_defaults.max_triangles_per_chunk},
            {"generate_lods", value.import_defaults.generate_lods},
            {"lod_count", value.import_defaults.lod_count},
        }},
        {"project_unit", project_unit_name(value.project_unit)},
    };
}

ProjectSettings deserialize(const Json& document) {
    ProjectSettings value;
    value.format_version = document.at("format_version").get<uint32_t>();
    if (value.format_version != 1 && value.format_version != ProjectSettings::kFormatVersion)
        throw std::runtime_error("unsupported ProjectSettings format_version");
    value.format_version = ProjectSettings::kFormatVersion;
    value.default_scene = path_from_utf8(
        document.value("default_scene", std::string{}));
    const auto& rendering = document.at("rendering");
    value.rendering.vsync = rendering.at("vsync").get<bool>();
    value.rendering.msaa_samples =
        rendering.at("msaa_samples").get<uint32_t>();
    value.rendering.automatic_lod =
        rendering.at("automatic_lod").get<bool>();
    value.rendering.meshlet_culling =
        rendering.at("meshlet_culling").get<bool>();
    value.rendering.hi_z_occlusion =
        rendering.at("hi_z_occlusion").get<bool>();
    value.color_space = parse_color_space(
        document.at("color_space").get<std::string>());
    const auto& importing = document.at("import_defaults");
    value.import_defaults.preserve_node_hierarchy =
        importing.at("preserve_node_hierarchy").get<bool>();
    value.import_defaults.generate_missing_normals =
        importing.at("generate_missing_normals").get<bool>();
    value.import_defaults.generate_missing_tangents =
        importing.at("generate_missing_tangents").get<bool>();
    value.import_defaults.import_materials =
        importing.at("import_materials").get<bool>();
    value.import_defaults.import_textures =
        importing.at("import_textures").get<bool>();
    value.import_defaults.import_embedded_textures = importing.value("import_embedded_textures", true);
    value.import_defaults.import_external_textures = importing.value("import_external_textures", true);
    value.import_defaults.use_vertex_colors = importing.value("use_vertex_colors", false);
    value.import_defaults.generate_mesh_chunks =
        importing.at("generate_mesh_chunks").get<bool>();
    value.import_defaults.max_triangles_per_chunk =
        importing.at("max_triangles_per_chunk").get<uint32_t>();
    value.import_defaults.generate_lods =
        importing.at("generate_lods").get<bool>();
    value.import_defaults.lod_count =
        importing.at("lod_count").get<uint32_t>();
    value.project_unit = parse_project_unit(
        document.at("project_unit").get<std::string>());
    return value;
}

} // namespace

const char* project_color_space_name(ProjectColorSpace value) {
    switch (value) {
    case ProjectColorSpace::Linear: return "Linear";
    case ProjectColorSpace::Gamma: return "Gamma";
    }
    return "Linear";
}

const char* project_unit_name(ProjectUnit value) {
    switch (value) {
    case ProjectUnit::Meters: return "Meters";
    case ProjectUnit::Centimeters: return "Centimeters";
    case ProjectUnit::Millimeters: return "Millimeters";
    }
    return "Meters";
}

std::filesystem::path ProjectSettingsService::settings_path(
    const ProjectContext& context) {
    return context.project_settings_root / "ProjectSettings.json";
}

ProjectSettings ProjectSettingsService::defaults() {
    return {};
}

bool ProjectSettingsService::validate(
    const ProjectSettings& settings,
    std::string* error) {
    if (settings.format_version != ProjectSettings::kFormatVersion)
        return set_error(error, "unsupported ProjectSettings format_version");
    if (!safe_relative_scene(settings.default_scene))
        return set_error(error,
            "default_scene must be an Assets-relative .scene path");
    const uint32_t samples = settings.rendering.msaa_samples;
    if (samples != 1 && samples != 2 && samples != 4 && samples != 8)
        return set_error(error, "msaa_samples must be 1, 2, 4, or 8");
    if (settings.import_defaults.max_triangles_per_chunk == 0)
        return set_error(error,
            "max_triangles_per_chunk must be greater than zero");
    if (settings.import_defaults.lod_count == 0 ||
        settings.import_defaults.lod_count > 8)
        return set_error(error, "lod_count must be between 1 and 8");
    return true;
}

ProjectSettingsLoadResult ProjectSettingsService::load(
    const ProjectContext& context) {
    ProjectSettingsLoadResult result;
    result.settings = defaults();
    result.file = settings_path(context);
    std::error_code filesystem_error;
    if (!std::filesystem::is_regular_file(result.file, filesystem_error)) {
        result.status = ProjectSettingsLoadStatus::MissingUsingDefaults;
        result.warning = filesystem_error
            ? "Cannot inspect ProjectSettings.json: " +
                filesystem_error.message()
            : "ProjectSettings.json is missing; using defaults";
        return result;
    }
    try {
        std::ifstream stream(result.file, std::ios::binary);
        if (!stream) throw std::runtime_error("cannot open settings file");
        ProjectSettings parsed = deserialize(Json::parse(stream));
        std::string validation_error;
        if (!validate(parsed, &validation_error))
            throw std::runtime_error(validation_error);
        result.settings = std::move(parsed);
        result.status = ProjectSettingsLoadStatus::Loaded;
    } catch (const std::exception& exception) {
        result.status = ProjectSettingsLoadStatus::DamagedUsingDefaults;
        result.warning = "ProjectSettings.json is damaged; using defaults: " +
            std::string(exception.what());
    }
    return result;
}

bool ProjectSettingsService::save(
    const ProjectContext& context,
    const ProjectSettings& settings,
    std::string* error) {
    std::string validation_error;
    if (!validate(settings, &validation_error))
        return set_error(error, validation_error);
    if (context.project_settings_root.empty() ||
        !context.project_settings_root.is_absolute())
        return set_error(error,
            "ProjectSettingsRoot must be an absolute ProjectContext path");
    const auto destination = settings_path(context);
    std::error_code filesystem_error;
    std::filesystem::create_directories(
        context.project_settings_root, filesystem_error);
    if (filesystem_error)
        return set_error(error, filesystem_error.message());
    const auto temporary = destination.string() + ".tmp";
    try {
        std::ofstream stream(
            temporary, std::ios::binary | std::ios::trunc);
        if (!stream)
            return set_error(error,
                "cannot create temporary ProjectSettings file");
        stream << serialize(settings).dump(2) << '\n';
        stream.flush();
        if (!stream)
            return set_error(error,
                "failed while writing temporary ProjectSettings file");
        stream.close();
        if (!publish_atomic(temporary, destination, error)) {
            std::filesystem::remove(temporary, filesystem_error);
            return false;
        }
        return true;
    } catch (const std::exception& exception) {
        std::filesystem::remove(temporary, filesystem_error);
        return set_error(error, exception.what());
    }
}

} // namespace sentwin::core
