#pragma once

#include <filesystem>
#include <string>

namespace sentwin::core {

struct ProjectContext {
    std::filesystem::path project_file;
    std::filesystem::path project_root;
    std::filesystem::path assets_root;
    std::filesystem::path library_root;
    std::filesystem::path logs_root;
    std::filesystem::path temp_root;
    std::filesystem::path project_settings_root;
    std::filesystem::path editor_session_file;
    std::string project_name;
    std::string project_uuid;
    // Published Player data is immutable; no writable project bootstrap.
    bool runtime_read_only = false;
    std::filesystem::path packaged_artifact_root;

    static ProjectContext legacy_development(
        const std::filesystem::path& project_root,
        std::string project_name = "SenTwin",
        std::string project_uuid = "sentwin-development-project");

    bool valid(std::string* error = nullptr) const;
    bool ensure_writable_directories(std::string* error = nullptr) const;
    std::filesystem::path artifact_root() const;
    std::filesystem::path artifact_registry_path() const;
    std::filesystem::path editor_session_path() const;
};

} // namespace sentwin::core
