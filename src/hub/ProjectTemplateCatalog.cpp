#include "ProjectTemplateCatalog.h"

#include "../core/Utf8Path.h"

#include <algorithm>
#include <fstream>
#include <nlohmann/json.hpp>
#include <unordered_set>

namespace sentwin::hub {
namespace {

std::string lowercase_ascii(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](char c) {
        return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    });
    return value;
}

bool path_within(const std::filesystem::path& root,
    const std::filesystem::path& candidate) {
    const auto relative = candidate.lexically_normal().lexically_relative(
        root.lexically_normal());
    return !relative.empty() && *relative.begin() != "..";
}

bool validate_contents(const std::filesystem::path& root,
    std::string& message) {
    static const std::unordered_set<std::string> forbidden_roots{
        "library", "logs", "temp", "build", "out", ".vs", "cmakefiles",
        "debug", "release", "relwithdebinfo", "minsizerel"};
    static const std::unordered_set<std::string> compiled_extensions{
        ".obj", ".o", ".exe", ".dll", ".lib", ".pdb", ".ilk", ".exp"};
    std::error_code error;
    for (std::filesystem::recursive_directory_iterator iterator(root, error), end;
         !error && iterator != end; iterator.increment(error)) {
        const auto relative = iterator->path().lexically_relative(root);
        if (relative.empty()) continue;
        if (forbidden_roots.contains(lowercase_ascii(
                core::path_to_utf8(*relative.begin())))) {
            message = "Template contains generated directory: " +
                core::path_to_utf8(iterator->path());
            return false;
        }
        if (iterator->is_symlink(error)) {
            message = "Template contains a symbolic link";
            return false;
        }
        if (!iterator->is_regular_file(error)) continue;
        const std::string extension = lowercase_ascii(
            core::path_to_utf8(iterator->path().extension()));
        if (extension == ".project" || compiled_extensions.contains(extension)) {
            message = "Template contains forbidden generated file: " +
                core::path_to_utf8(iterator->path().filename());
            return false;
        }
        if (iterator->path().filename() == "Template.json") continue;
        std::ifstream stream(iterator->path(), std::ios::binary);
        const std::string content{std::istreambuf_iterator<char>(stream), {}};
        const std::string lowered = lowercase_ascii(content);
        if (lowered.find("\"project_uuid\"") != std::string::npos ||
            lowered.find("\"projectuuid\"") != std::string::npos) {
            message = "Template contains a fixed ProjectUuid";
            return false;
        }
    }
    if (error) {
        message = "Template contents cannot be scanned: " + error.message();
        return false;
    }
    return true;
}

ProjectTemplateInfo load_template(const std::filesystem::path& directory) {
    ProjectTemplateInfo info;
    info.template_root = std::filesystem::absolute(directory).lexically_normal();
    info.template_id = core::path_to_utf8(directory.filename());
    info.display_name = info.template_id;
    const auto descriptor_path = directory / "Template.json";
    std::ifstream stream(descriptor_path, std::ios::binary);
    if (!stream) {
        info.error_message = "Template.json is missing";
        return info;
    }
    try {
        const auto document = nlohmann::json::parse(stream);
        info.template_id = document.at("TemplateId").get<std::string>();
        info.display_name = document.at("DisplayName").get<std::string>();
        info.description = document.value("Description", std::string{});
        info.format_version = document.at("FormatVersion").get<uint32_t>();
        info.minimum_editor_version = document.value(
            "MinimumEditorVersion", std::string{});
        info.maximum_editor_version = document.value(
            "MaximumEditorVersion", std::string{});
        const std::string icon = document.value("Icon", std::string{});
        if (!icon.empty()) {
            info.icon = (info.template_root /
                std::filesystem::u8path(icon)).lexically_normal();
            if (!path_within(info.template_root, info.icon)) {
                info.error_message = "Template Icon escapes its template directory";
                return info;
            }
            if (!std::filesystem::is_regular_file(info.icon)) {
                info.error_message = "Template Icon does not exist";
                return info;
            }
        }
        if (info.template_id.empty() || info.display_name.empty()) {
            info.error_message = "TemplateId and DisplayName are required";
            return info;
        }
        if (info.template_id != core::path_to_utf8(directory.filename())) {
            info.error_message = "TemplateId must match the template directory name";
            return info;
        }
        if (info.format_version != ProjectTemplateCatalog::supported_format_version) {
            info.error_message = "Unsupported template FormatVersion " +
                std::to_string(info.format_version);
            return info;
        }
        if (info.template_id != "Empty") {
            info.error_message = "This template is not supported by the current SenTwin Editor version";
            return info;
        }
        if (!validate_contents(info.template_root, info.error_message))
            return info;
        info.available = true;
        return info;
    } catch (const std::exception& exception) {
        info.error_message = "Template.json is invalid: " +
            std::string(exception.what());
        return info;
    }
}

} // namespace

std::vector<ProjectTemplateInfo> ProjectTemplateCatalog::scan(
    const std::filesystem::path& template_root) {
    std::vector<ProjectTemplateInfo> result;
    std::error_code error;
    if (!std::filesystem::is_directory(template_root, error)) return result;
    for (std::filesystem::directory_iterator iterator(template_root, error), end;
         !error && iterator != end; iterator.increment(error)) {
        if (iterator->is_directory(error))
            result.push_back(load_template(iterator->path()));
    }
    std::sort(result.begin(), result.end(), [](const auto& left, const auto& right) {
        return left.display_name < right.display_name;
    });
    return result;
}

core::EngineVersionCompatibilityResult ProjectTemplateCatalog::check_compatibility(
    const ProjectTemplateInfo& project_template,
    std::string_view editor_version) {
    return core::check_editor_version_range(editor_version,
        project_template.minimum_editor_version,
        project_template.maximum_editor_version);
}

const ProjectTemplateInfo* ProjectTemplateCatalog::find(
    const std::vector<ProjectTemplateInfo>& templates,
    std::string_view template_id) {
    const auto found = std::find_if(templates.begin(), templates.end(),
        [&](const ProjectTemplateInfo& value) {
            return value.template_id == template_id;
        });
    return found == templates.end() ? nullptr : &*found;
}

} // namespace sentwin::hub
