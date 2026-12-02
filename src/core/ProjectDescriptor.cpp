#include "ProjectDescriptor.h"
#include "EngineVersionCompatibility.h"

#include <fstream>
#include <cctype>
#include <string_view>
#include <nlohmann/json.hpp>

namespace sentwin::core {
namespace {

bool valid_uuid_impl(std::string_view value) {
    if (value.size() != 36) return false;
    for (size_t index = 0; index < value.size(); ++index) {
        if (index == 8 || index == 13 || index == 18 || index == 23) {
            if (value[index] != '-') return false;
        } else if (!std::isxdigit(static_cast<unsigned char>(value[index]))) {
            return false;
        }
    }
    return true;
}

bool required_string(
    const nlohmann::json& document,
    const char* name,
    std::string& output,
    std::string* error) {
    const auto found = document.find(name);
    if (found == document.end() || !found->is_string()) {
        if (error) *error = std::string("Missing or invalid field: ") + name;
        return false;
    }
    output = found->get<std::string>();
    if (output.empty()) {
        if (error) *error = std::string("Project field is empty: ") + name;
        return false;
    }
    return true;
}

bool required_path(
    const nlohmann::json& document,
    const char* name,
    std::filesystem::path& output,
    std::string* error) {
    std::string utf8;
    if (!required_string(document, name, utf8, error)) return false;
    output = std::filesystem::u8path(utf8).lexically_normal();
    return true;
}

} // namespace

bool valid_project_uuid(std::string_view value) {
    return valid_uuid_impl(value);
}

bool ProjectDescriptorSerializer::save(
    const std::filesystem::path& project_file,
    const ProjectDescriptor& descriptor,
    std::string* error) {
    try {
        const nlohmann::json document{
            {"format_version", descriptor.format_version},
            {"engine_version", descriptor.engine_version},
            {"project_name", descriptor.project_name},
            {"project_uuid", descriptor.project_uuid},
            {"assets_directory", descriptor.assets_directory.generic_string()},
            {"library_directory", descriptor.library_directory.generic_string()},
            {"logs_directory", descriptor.logs_directory.generic_string()},
            {"temp_directory", descriptor.temp_directory.generic_string()},
            {"project_settings_directory",
             descriptor.project_settings_directory.generic_string()},
        };
        std::ofstream stream(project_file, std::ios::binary | std::ios::trunc);
        if (!stream) {
            if (error) *error = "Cannot create Project file: " + project_file.string();
            return false;
        }
        const std::string utf8 = document.dump(2) + "\n";
        stream.write(utf8.data(), static_cast<std::streamsize>(utf8.size()));
        if (!stream) {
            if (error) *error = "Cannot write Project file: " + project_file.string();
            return false;
        }
        return true;
    } catch (const std::exception& exception) {
        if (error) *error = exception.what();
        return false;
    }
}

ProjectDescriptorLoadResult ProjectDescriptorSerializer::load_detailed(
    const std::filesystem::path& project_file,
    ProjectDescriptor& descriptor) {
    ProjectDescriptorLoadResult result;
    std::string validation_error;
    try {
        std::ifstream stream(project_file, std::ios::binary);
        if (!stream) {
            result.error = ProjectDescriptorLoadError::FileOpenFailed;
            result.message = "Cannot open Project file";
            result.detail = project_file.string();
            return result;
        }
        const nlohmann::json document = nlohmann::json::parse(stream);
        if (!document.is_object()) {
            result.error = ProjectDescriptorLoadError::InvalidDocument;
            result.message = "Project file is invalid";
            result.detail = "Project document root must be an object";
            return result;
        }
        const auto version = document.find("format_version");
        if (version == document.end() || !version->is_number_unsigned()) {
            result.error = ProjectDescriptorLoadError::InvalidDocument;
            result.message = "Project file is invalid";
            result.detail = "Missing or invalid field: format_version";
            return result;
        }
        ProjectDescriptor loaded;
        loaded.format_version = version->get<uint32_t>();
        if (loaded.format_version != ProjectDescriptor::kCurrentFormatVersion) {
            result.error = ProjectDescriptorLoadError::UnsupportedFormatVersion;
            result.message = "Project format version is not supported";
            result.detail = std::to_string(loaded.format_version);
            return result;
        }
        if (!required_string(document, "project_name", loaded.project_name, &validation_error) ||
            !required_string(document, "project_uuid", loaded.project_uuid, &validation_error) ||
            !required_path(document, "assets_directory", loaded.assets_directory, &validation_error) ||
            !required_path(document, "library_directory", loaded.library_directory, &validation_error) ||
            !required_path(document, "logs_directory", loaded.logs_directory, &validation_error) ||
            !required_path(document, "temp_directory", loaded.temp_directory, &validation_error) ||
            !required_path(document, "project_settings_directory",
                           loaded.project_settings_directory, &validation_error)) {
            result.error = ProjectDescriptorLoadError::InvalidDocument;
            result.message = "Project file is invalid";
            result.detail = validation_error;
            return result;
        }
        if (!valid_project_uuid(loaded.project_uuid)) {
            result.error = ProjectDescriptorLoadError::InvalidProjectUuid;
            result.message = "Project UUID is invalid";
            result.detail = loaded.project_uuid;
            return result;
        }
        const auto engine = document.find("engine_version");
        if (engine != document.end()) {
            if (!engine->is_string()) {
                result.error = ProjectDescriptorLoadError::InvalidDocument;
                result.message = "Project file is invalid";
                result.detail = "Invalid field: engine_version";
                return result;
            }
            loaded.engine_version = engine->get<std::string>();
            const auto compatibility = check_engine_version_compatibility(
                loaded.engine_version);
            if (compatibility.compatibility ==
                EngineVersionCompatibility::Incompatible) {
                result.error = ProjectDescriptorLoadError::EngineVersionMismatch;
                result.message = compatibility.reason;
                result.detail = "Project=" + compatibility.project_version +
                    ", Editor=" + compatibility.editor_version;
                return result;
            }
        }
        descriptor = std::move(loaded);
        return result;
    } catch (const nlohmann::json::exception& exception) {
        result.error = ProjectDescriptorLoadError::InvalidDocument;
        result.message = "Project file is invalid";
        result.detail = exception.what();
        return result;
    } catch (const std::exception& exception) {
        result.error = ProjectDescriptorLoadError::InvalidDocument;
        result.message = "Project file cannot be read";
        result.detail = exception.what();
        return result;
    }
}

bool ProjectDescriptorSerializer::load(
    const std::filesystem::path& project_file,
    ProjectDescriptor& descriptor,
    std::string* error) {
    const ProjectDescriptorLoadResult result =
        load_detailed(project_file, descriptor);
    if (!result.success() && error)
        *error = result.detail.empty() ? result.message : result.detail;
    return result.success();
}

} // namespace sentwin::core
