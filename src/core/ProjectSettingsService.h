#pragma once

#include "ProjectContext.h"

#include <cstdint>
#include <filesystem>
#include <string>

namespace sentwin::core {

enum class ProjectColorSpace : uint8_t {
    Linear,
    Gamma,
};

enum class ProjectUnit : uint8_t {
    Meters,
    Centimeters,
    Millimeters,
};

struct ProjectRenderSettings {
    bool vsync = true;
    uint32_t msaa_samples = 1;
    bool automatic_lod = true;
    bool meshlet_culling = true;
    bool hi_z_occlusion = true;
};

struct ProjectImportDefaults {
    bool preserve_node_hierarchy = true;
    bool generate_missing_normals = true;
    bool generate_missing_tangents = true;
    bool import_materials = true;
    bool import_textures = true;
    bool import_embedded_textures = true;
    bool import_external_textures = true;
    bool use_vertex_colors = false;
    bool generate_mesh_chunks = true;
    uint32_t max_triangles_per_chunk = 16384;
    bool generate_lods = true;
    uint32_t lod_count = 4;
};

struct ProjectSettings {
    static constexpr uint32_t kFormatVersion = 2;

    uint32_t format_version = kFormatVersion;
    std::filesystem::path default_scene;
    ProjectRenderSettings rendering;
    ProjectColorSpace color_space = ProjectColorSpace::Linear;
    ProjectImportDefaults import_defaults;
    ProjectUnit project_unit = ProjectUnit::Meters;
};

enum class ProjectSettingsLoadStatus : uint8_t {
    Loaded,
    MissingUsingDefaults,
    DamagedUsingDefaults,
};

struct ProjectSettingsLoadResult {
    ProjectSettings settings;
    ProjectSettingsLoadStatus status =
        ProjectSettingsLoadStatus::MissingUsingDefaults;
    std::filesystem::path file;
    std::string warning;

    bool loaded() const {
        return status == ProjectSettingsLoadStatus::Loaded;
    }
    bool used_defaults() const { return !loaded(); }
};

class ProjectSettingsService {
public:
    static std::filesystem::path settings_path(
        const ProjectContext& context);
    static ProjectSettings defaults();
    static ProjectSettingsLoadResult load(
        const ProjectContext& context);
    static bool save(
        const ProjectContext& context,
        const ProjectSettings& settings,
        std::string* error = nullptr);
    static bool validate(
        const ProjectSettings& settings,
        std::string* error = nullptr);
};

const char* project_color_space_name(ProjectColorSpace value);
const char* project_unit_name(ProjectUnit value);

} // namespace sentwin::core
