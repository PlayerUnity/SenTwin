#include "EditorInstallationRegistry.h"

#include "../core/Utf8Path.h"

#include <algorithm>
#include <fstream>
#include <nlohmann/json.hpp>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif

namespace sentwin::hub {
namespace {

using Clock = std::chrono::system_clock;

std::filesystem::path normalized_absolute(const std::filesystem::path& path) {
    if (path.empty()) return {};
    std::error_code error;
    const auto absolute = std::filesystem::absolute(path, error);
    if (error) return {};
    const auto canonical = std::filesystem::weakly_canonical(absolute, error);
    return (error ? absolute : canonical).lexically_normal();
}

int64_t to_milliseconds(Clock::time_point value) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        value.time_since_epoch()).count();
}

Clock::time_point from_milliseconds(int64_t value) {
    return Clock::time_point(std::chrono::milliseconds(value));
}

const char* to_string(EditorPlatform value) {
    switch (value) {
    case EditorPlatform::Windows: return "Windows";
    case EditorPlatform::Linux: return "Linux";
    default: return "Unknown";
    }
}

const char* to_string(EditorArchitecture value) {
    switch (value) {
    case EditorArchitecture::X64: return "x64";
    case EditorArchitecture::Arm64: return "arm64";
    default: return "Unknown";
    }
}

EditorPlatform platform_from_string(std::string_view value) {
    if (value == "Windows") return EditorPlatform::Windows;
    if (value == "Linux") return EditorPlatform::Linux;
    return EditorPlatform::Unknown;
}

EditorArchitecture architecture_from_string(std::string_view value) {
    if (value == "x64") return EditorArchitecture::X64;
    if (value == "arm64") return EditorArchitecture::Arm64;
    return EditorArchitecture::Unknown;
}

bool replace_file_atomically(const std::filesystem::path& temporary,
    const std::filesystem::path& destination, std::string* error) {
#ifdef _WIN32
    if (MoveFileExW(temporary.c_str(), destination.c_str(),
            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE)
        return true;
    if (error) *error = std::system_category().message(GetLastError());
#else
    std::error_code filesystem_error;
    std::filesystem::rename(temporary, destination, filesystem_error);
    if (!filesystem_error) return true;
    if (error) *error = filesystem_error.message();
#endif
    return false;
}

} // namespace

EditorInstallationRegistry::EditorInstallationRegistry(
    std::filesystem::path storage_file)
    : storage_file_(normalized_absolute(storage_file)) {}

EditorInstallationRegistry::EditorInstallationRegistry(
    const core::HubUserDataContext& user_data)
    : EditorInstallationRegistry(user_data.installed_editors_file) {}

EditorInstallationRegistryLoadResult EditorInstallationRegistry::load(
    const core::HubUserDataContext& user_data) {
    return load(user_data.installed_editors_file);
}

EditorInstallationRegistryLoadResult EditorInstallationRegistry::load(
    const std::filesystem::path& file) {
    EditorInstallationRegistryLoadResult result{EditorInstallationRegistry(file)};
    std::ifstream stream(file, std::ios::binary);
    if (!stream) return result;
    try {
        const auto document = nlohmann::json::parse(stream);
        if (!document.is_object() || document.value("format_version", 0) != 1 ||
            !document.contains("editors") || !document["editors"].is_array())
            throw std::runtime_error("Installed Editors registry root is invalid");
        for (const auto& value : document["editors"]) {
            EditorInstallation entry;
            entry.editor_id.value = value.at("editor_id").get<std::string>();
            entry.editor_version = value.at("version").get<std::string>();
            entry.installation_root = normalized_absolute(core::path_from_utf8(
                value.at("installation_root").get<std::string>()));
            entry.editor_executable = normalized_absolute(core::path_from_utf8(
                value.at("executable").get<std::string>()));
            entry.platform = platform_from_string(
                value.at("platform").get<std::string>());
            entry.architecture = architecture_from_string(
                value.at("architecture").get<std::string>());
            entry.build_type = value.value("build_type", std::string{});
            entry.managed_installation = value.value("managed_installation", false);
            entry.integrity_marker = core::path_from_utf8(
                value.value("integrity_marker", std::string{}));
            entry.installed_time = from_milliseconds(
                value.value("installed_time", int64_t{}));
            entry.last_validated_time = from_milliseconds(
                value.value("last_validated_time", int64_t{}));
            if (entry.editor_id.empty() ||
                !is_valid_semantic_version(entry.editor_version) ||
                entry.installation_root.empty() || entry.editor_executable.empty())
                throw std::runtime_error("Installed Editor entry is invalid");
            std::string duplicate_error;
            if (result.registry.conflicts_with(entry, {}, &duplicate_error))
                throw std::runtime_error(duplicate_error);
            result.registry.entries_.push_back(std::move(entry));
        }
        result.registry.validate_all();
        result.registry.default_editor_id_ =
            document.value("default_editor_id", std::string{});
        if (const auto* selected = result.registry.default_installation();
            !result.registry.default_editor_id_.empty() &&
            (!selected || selected->validation_state !=
                EditorInstallationValidationState::Valid))
            result.registry.default_editor_id_.clear();
    } catch (const std::exception& exception) {
        result.registry.entries_.clear();
        result.damaged = true;
        result.diagnostic = exception.what();
        result.damaged_file = normalized_absolute(file);
    }
    return result;
}

bool EditorInstallationRegistry::save(std::string* error) const {
    return save(storage_file_, error);
}

bool EditorInstallationRegistry::save(const std::filesystem::path& file,
    std::string* error) const {
    const auto destination = normalized_absolute(file);
    if (destination.empty()) {
        if (error) *error = "Installed Editors registry path is invalid";
        return false;
    }
    std::error_code filesystem_error;
    std::filesystem::create_directories(destination.parent_path(), filesystem_error);
    if (filesystem_error) {
        if (error) *error = filesystem_error.message();
        return false;
    }
    nlohmann::json editors = nlohmann::json::array();
    for (const auto& entry : entries_) {
        if (entry.development_candidate) continue;
        editors.push_back({
            {"editor_id", entry.editor_id.value},
            {"version", entry.editor_version},
            {"installation_root", core::path_to_utf8(entry.installation_root)},
            {"executable", core::path_to_utf8(entry.editor_executable)},
            {"platform", to_string(entry.platform)},
            {"architecture", to_string(entry.architecture)},
            {"build_type", entry.build_type},
            {"managed_installation", entry.managed_installation},
            {"integrity_marker", core::path_to_utf8(entry.integrity_marker)},
            {"installed_time", to_milliseconds(entry.installed_time)},
            {"last_validated_time", to_milliseconds(entry.last_validated_time)}});
    }
    const nlohmann::json document{{"format_version", 1},
        {"default_editor_id", default_editor_id_}, {"editors", editors}};
    auto temporary = destination;
    temporary += ".tmp";
    {
        std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
        const auto text = document.dump(2) + "\n";
        stream.write(text.data(), static_cast<std::streamsize>(text.size()));
        if (!stream) {
            if (error) *error = "Cannot write Installed Editors temporary file";
            return false;
        }
    }
    if (replace_file_atomically(temporary, destination, error)) return true;
    std::filesystem::remove(temporary, filesystem_error);
    return false;
}

bool EditorInstallationRegistry::conflicts_with(
    const EditorInstallation& installation, std::string_view ignored_id,
    std::string* error) const {
    const auto path = normalized_absolute(installation.installation_root);
    for (const auto& existing : entries_) {
        if (existing.editor_id.value == ignored_id) continue;
        if (existing.editor_id == installation.editor_id) {
            if (error) *error = "EditorInstallationId is already registered";
            return true;
        }
        if (normalized_absolute(existing.installation_root) == path) {
            if (error) *error = "Editor installation path is already registered";
            return true;
        }
    }
    return false;
}

bool EditorInstallationRegistry::register_installation(
    EditorInstallation installation, std::string* error) {
    const auto validation = validate_editor_installation(installation);
    if (!validation.valid()) {
        if (error) *error = validation.error_message;
        return false;
    }
    if (conflicts_with(installation, {}, error)) return false;
    entries_.push_back(std::move(installation));
    return true;
}

bool EditorInstallationRegistry::update_installation(
    EditorInstallation installation, std::string* error) {
    const auto found = std::find_if(entries_.begin(), entries_.end(),
        [&](const auto& entry) { return entry.editor_id == installation.editor_id; });
    if (found == entries_.end()) {
        if (error) *error = "EditorInstallationId is not registered";
        return false;
    }
    const auto validation = validate_editor_installation(installation);
    if (!validation.valid()) {
        if (error) *error = validation.error_message;
        return false;
    }
    if (conflicts_with(installation, installation.editor_id.value, error))
        return false;
    *found = std::move(installation);
    return true;
}

bool EditorInstallationRegistry::remove_record(std::string_view editor_id) {
    const auto before = entries_.size();
    entries_.erase(std::remove_if(entries_.begin(), entries_.end(),
        [&](const auto& entry) { return entry.editor_id.value == editor_id; }),
        entries_.end());
    const bool removed = entries_.size() != before;
    if (removed && default_editor_id_ == editor_id) default_editor_id_.clear();
    return removed;
}

bool EditorInstallationRegistry::set_default(
    std::string_view editor_id, std::string* error) {
    const auto* installation = find_by_id(editor_id);
    if (!installation) {
        if (error) *error = "EditorInstallationId is not registered";
        return false;
    }
    if (installation->validation_state !=
        EditorInstallationValidationState::Valid) {
        if (error) *error = "Only a valid Editor installation can be default";
        return false;
    }
    default_editor_id_ = installation->editor_id.value;
    return true;
}

const EditorInstallation* EditorInstallationRegistry::default_installation() const {
    return default_editor_id_.empty() ? nullptr : find_by_id(default_editor_id_);
}

const EditorInstallation* EditorInstallationRegistry::find_by_id(
    std::string_view editor_id) const {
    const auto found = std::find_if(entries_.begin(), entries_.end(),
        [&](const auto& entry) { return entry.editor_id.value == editor_id; });
    return found == entries_.end() ? nullptr : &*found;
}

const EditorInstallation* EditorInstallationRegistry::find_by_version(
    std::string_view version) const {
    const auto found = std::find_if(entries_.begin(), entries_.end(),
        [&](const auto& entry) { return entry.editor_version == version; });
    return found == entries_.end() ? nullptr : &*found;
}

const EditorInstallation* EditorInstallationRegistry::find_by_path(
    const std::filesystem::path& installation_root) const {
    const auto path = normalized_absolute(installation_root);
    const auto found = std::find_if(entries_.begin(), entries_.end(),
        [&](const auto& entry) {
            return normalized_absolute(entry.installation_root) == path;
        });
    return found == entries_.end() ? nullptr : &*found;
}

void EditorInstallationRegistry::validate_all(EditorPlatform platform,
    EditorArchitecture architecture) {
    for (auto& entry : entries_)
        validate_editor_installation(entry, platform, architecture);
    if (const auto* selected = default_installation();
        !default_editor_id_.empty() &&
        (!selected || selected->validation_state !=
            EditorInstallationValidationState::Valid))
        default_editor_id_.clear();
}

} // namespace sentwin::hub
