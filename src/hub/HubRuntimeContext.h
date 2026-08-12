#pragma once

#include "../core/EditorRuntimeContext.h"
#include "../core/EditorUserDataContext.h"
#include "ProjectTemplateCatalog.h"

#include <filesystem>
#include <string>
#include <vector>

namespace nexus::hub {

struct HubRuntimeContext {
    core::EditorRuntimeContext editor;
    core::EditorUserDataContext user_data;
    std::filesystem::path nexus_editor_executable;
    std::filesystem::path hub_resources_root;
    std::filesystem::path hub_settings_file;
    std::filesystem::path recent_projects_file;
    std::filesystem::path hub_logs_root;
    std::vector<ProjectTemplateInfo> project_templates;
    bool development_compatibility = false;

    static HubRuntimeContext discover(
        const std::filesystem::path& hub_executable,
        const core::EditorUserDataContext& user_data_context,
        const std::filesystem::path& development_root = {},
        const std::filesystem::path& development_shader_root = {},
        const std::filesystem::path& development_editor_executable = {});

    bool valid(std::string* error = nullptr) const;
    bool ensure_writable_directories(std::string* error = nullptr) const;
};

} // namespace nexus::hub
