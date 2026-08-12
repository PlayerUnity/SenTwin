#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace nexus::hub {

struct ProjectTemplateInfo {
    std::string template_id;
    std::string display_name;
    std::string description;
    std::filesystem::path icon;
    uint32_t format_version = 0;
    std::filesystem::path template_root;
    bool available = false;
    std::string error_message;
};

class ProjectTemplateCatalog {
public:
    static constexpr uint32_t supported_format_version = 1;
    static std::vector<ProjectTemplateInfo> scan(
        const std::filesystem::path& template_root);
    static const ProjectTemplateInfo* find(
        const std::vector<ProjectTemplateInfo>& templates,
        std::string_view template_id);
};

} // namespace nexus::hub
