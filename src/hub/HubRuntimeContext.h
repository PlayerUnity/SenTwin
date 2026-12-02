#pragma once

#include "../core/HubUserDataContext.h"
#include "EditorInstallation.h"

#include <filesystem>
#include <optional>
#include <string>

namespace sentwin::hub {

struct HubRuntimeContext {
    core::HubUserDataContext user_data;
    std::filesystem::path hub_installation_root;
    std::filesystem::path hub_resources_root;
    std::filesystem::path hub_settings_file;
    std::filesystem::path hub_logs_root;
    std::filesystem::path editors_root;
    std::filesystem::path editor_installation_registry_file;
    std::filesystem::path project_template_catalog_root;
    std::optional<EditorInstallation> development_editor_candidate;
    bool development_compatibility = false;

    static HubRuntimeContext discover(
        const std::filesystem::path& hub_executable,
        const core::HubUserDataContext& user_data_context,
        const std::filesystem::path& development_root = {},
        const std::filesystem::path& development_shader_root = {},
        const std::filesystem::path& development_editor_executable = {},
        std::string development_build_type = "Debug");

    bool valid(std::string* error = nullptr) const;
    bool ensure_writable_directories(std::string* error = nullptr) const;
};

} // namespace sentwin::hub
