#pragma once

#include "EditorInstallation.h"
#include "../core/HubUserDataContext.h"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace sentwin::hub {

struct EditorInstallationRegistryLoadResult;

class EditorInstallationRegistry {
public:
    EditorInstallationRegistry() = default;
    explicit EditorInstallationRegistry(std::filesystem::path storage_file);
    explicit EditorInstallationRegistry(const core::HubUserDataContext& user_data);

    static EditorInstallationRegistryLoadResult load(const std::filesystem::path& file);
    static EditorInstallationRegistryLoadResult load(
        const core::HubUserDataContext& user_data);
    bool save(std::string* error = nullptr) const;
    bool save(const std::filesystem::path& file, std::string* error = nullptr) const;
    bool register_installation(EditorInstallation installation,
        std::string* error = nullptr);
    bool update_installation(EditorInstallation installation,
        std::string* error = nullptr);
    bool remove_record(std::string_view editor_id);
    const EditorInstallation* find_by_id(std::string_view editor_id) const;
    const EditorInstallation* find_by_version(std::string_view version) const;
    const EditorInstallation* find_by_path(
        const std::filesystem::path& installation_root) const;
    const std::vector<EditorInstallation>& list() const { return entries_; }
    bool set_default(std::string_view editor_id, std::string* error = nullptr);
    void clear_default() { default_editor_id_.clear(); }
    const std::string& default_editor_id() const { return default_editor_id_; }
    const EditorInstallation* default_installation() const;
    void validate_all(EditorPlatform platform = EditorPlatform::Unknown,
        EditorArchitecture architecture = EditorArchitecture::Unknown);
    const std::filesystem::path& storage_file() const { return storage_file_; }

private:
    bool conflicts_with(const EditorInstallation& installation,
        std::string_view ignored_id, std::string* error) const;
    std::filesystem::path storage_file_;
    std::vector<EditorInstallation> entries_;
    std::string default_editor_id_;
};

struct EditorInstallationRegistryLoadResult {
    EditorInstallationRegistry registry;
    bool damaged = false;
    std::string diagnostic;
    std::filesystem::path damaged_file;
};

} // namespace sentwin::hub
