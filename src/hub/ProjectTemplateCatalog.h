#pragma once

#include "../core/EngineVersionCompatibility.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace sentwin::hub {

struct ProjectTemplateInfo {
    std::string template_id;
    std::string display_name;
    std::string description;
    std::filesystem::path icon;
    uint32_t format_version = 0;
    std::filesystem::path template_root;
    bool available = false;
    std::string error_message;
    std::string minimum_editor_version;
    std::string maximum_editor_version;
};

class ProjectTemplateCatalog {
public:
    static constexpr uint32_t supported_format_version = 1;
    static std::vector<ProjectTemplateInfo> scan(
        const std::filesystem::path& template_root);
    static const ProjectTemplateInfo* find(
        const std::vector<ProjectTemplateInfo>& templates,
        std::string_view template_id);
    static core::EngineVersionCompatibilityResult check_compatibility(
        const ProjectTemplateInfo& project_template,
        std::string_view editor_version);
};

} // namespace sentwin::hub
