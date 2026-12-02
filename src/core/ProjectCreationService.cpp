#include "ProjectCreationService.h"
#include "../platform/LinuxFileOperations.h"

#include "ProjectLoader.h"
#include "EngineVersionCompatibility.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <iomanip>
#include <random>
#include <sstream>
#include <unordered_set>
#include <fstream>
#include <nlohmann/json.hpp>

namespace sentwin::core {
namespace {

ProjectCreationResult failure(
    ProjectCreationError error,
    ProjectCreationStage stage,
    std::string message,
    std::filesystem::path path = {},
    std::string detail = {}) {
    ProjectCreationResult result;
    result.error = error;
    result.stage = stage;
    result.message = std::move(message);
    result.related_path = std::move(path);
    result.underlying_error = std::move(detail);
    return result;
}

class TemporaryProjectGuard {
public:
    explicit TemporaryProjectGuard(std::filesystem::path path)
        : path_(std::move(path)) {}
    ~TemporaryProjectGuard() {
        if (!active_) return;
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }
    void release() { active_ = false; }
private:
    std::filesystem::path path_;
    bool active_ = true;
};

std::string uppercase_ascii(std::string value);

bool copy_template_contents(
    const std::filesystem::path& source,
    const std::filesystem::path& destination,
    std::string& error_message,
    std::filesystem::path& error_path) {
    std::error_code error;
    if (!std::filesystem::is_directory(source, error)) {
        error_path = source;
        error_message = error ? error.message() : "Template directory does not exist";
        return false;
    }
    for (std::filesystem::recursive_directory_iterator iterator(source, error), end;
         iterator != end && !error; iterator.increment(error)) {
        const auto relative = iterator->path().lexically_relative(source);
        if (relative == std::filesystem::path("Template.json")) continue;
        const auto target = destination / relative;
        if (iterator->is_directory(error))
            std::filesystem::create_directories(target, error);
        else if (iterator->is_regular_file(error)) {
            std::filesystem::create_directories(target.parent_path(), error);
            if (!error)
                std::filesystem::copy_file(iterator->path(), target,
                    std::filesystem::copy_options::overwrite_existing, error);
        }
        if (error) error_path = iterator->path();
    }
    if (error) {
        error_message = error.message();
        return false;
    }
    return true;
}

bool validate_template_contents(
    const std::filesystem::path& source,
    std::string& error_message,
    std::filesystem::path& error_path) {
    static const std::unordered_set<std::string> forbidden_roots{
        "library", "logs", "temp", "build", "out", ".vs",
        "cmakefiles", "debug", "release", "relwithdebinfo"};
    std::error_code error;
    if (!std::filesystem::is_directory(source, error)) {
        error_path = source;
        error_message = error ? error.message() : "Template directory does not exist";
        return false;
    }
    for (std::filesystem::recursive_directory_iterator iterator(source, error), end;
         iterator != end && !error; iterator.increment(error)) {
        const auto relative = iterator->path().lexically_relative(source);
        if (relative.empty()) continue;
        const std::string root_name =
            uppercase_ascii(relative.begin()->string());
        std::string lowered_root = root_name;
        std::transform(lowered_root.begin(), lowered_root.end(),
            lowered_root.begin(), [](char value) {
                return static_cast<char>(std::tolower(
                    static_cast<unsigned char>(value)));
            });
        if (forbidden_roots.contains(lowered_root)) {
            error_path = iterator->path();
            error_message = "Template contains a forbidden generated directory";
            return false;
        }
        if (iterator->is_symlink(error) ||
            (iterator->is_regular_file(error) &&
             (iterator->path().extension() == ".project" ||
              iterator->path().extension() == ".nproject"))) {
            error_path = iterator->path();
            error_message = "Template contains a forbidden file type";
            return false;
        }
        if (!iterator->is_regular_file(error)) continue;
        std::ifstream stream(iterator->path(), std::ios::binary);
        if (!stream) {
            error_path = iterator->path();
            error_message = "Template file cannot be read";
            return false;
        }
        const std::string content{
            std::istreambuf_iterator<char>(stream),
            std::istreambuf_iterator<char>()};
        std::string lowered_content = content;
        std::transform(lowered_content.begin(), lowered_content.end(),
            lowered_content.begin(), [](char value) {
                return static_cast<char>(std::tolower(
                    static_cast<unsigned char>(value)));
            });
        if (lowered_content.find("\"project_uuid\"") != std::string::npos ||
            lowered_content.find("\"projectuuid\"") != std::string::npos) {
            error_path = iterator->path();
            error_message = "Template must not contain a fixed Project UUID";
            return false;
        }
        if (iterator->path().extension() == ".json") {
            try {
                (void)nlohmann::json::parse(content);
            } catch (const nlohmann::json::exception& exception) {
                error_path = iterator->path();
                error_message = std::string("Template JSON is damaged: ") +
                    exception.what();
                return false;
            }
        }
    }
    if (error) {
        error_path = source;
        error_message = error.message();
        return false;
    }
    return true;
}

std::string uppercase_ascii(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](char value) {
        return static_cast<char>(std::toupper(static_cast<unsigned char>(value)));
    });
    return value;
}

bool reserved_windows_name(const std::string& value) {
    static const std::unordered_set<std::string> reserved{
        "CON", "PRN", "AUX", "NUL", "COM1", "COM2", "COM3", "COM4",
        "COM5", "COM6", "COM7", "COM8", "COM9", "LPT1", "LPT2",
        "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"};
    const size_t dot = value.find('.');
    return reserved.contains(uppercase_ascii(value.substr(0, dot)));
}

} // namespace

std::string ProjectCreationService::sanitize_project_name(
    std::string_view name) {
    constexpr std::string_view invalid = "<>:\"/\\|?*";
    std::string result(name);
    for (char& character : result) {
        if (invalid.find(character) != std::string_view::npos ||
            static_cast<unsigned char>(character) < 32)
            character = '_';
    }
    while (!result.empty() &&
           (result.back() == ' ' || result.back() == '.'))
        result.pop_back();
    if (result == "." || result == "..") result.clear();
    if (reserved_windows_name(result)) result += '_';
    return result;
}

std::string ProjectCreationService::generate_project_uuid() {
    std::array<uint8_t, 16> bytes{};
    std::random_device random;
    for (uint8_t& byte : bytes) byte = static_cast<uint8_t>(random());
    bytes[6] = static_cast<uint8_t>((bytes[6] & 0x0f) | 0x40);
    bytes[8] = static_cast<uint8_t>((bytes[8] & 0x3f) | 0x80);
    std::ostringstream stream;
    stream << std::hex << std::setfill('0');
    for (size_t index = 0; index < bytes.size(); ++index) {
        if (index == 4 || index == 6 || index == 8 || index == 10)
            stream << '-';
        stream << std::setw(2) << static_cast<unsigned>(bytes[index]);
    }
    return stream.str();
}

ProjectCreationResult ProjectCreationService::create(
    const ProjectCreationRequest& request,
    const EditorRuntimeContext& editor_context,
    ProgressCallback progress) {
    const auto report = [&](ProjectCreationStage stage) {
        if (progress) progress(stage);
    };
    report(ProjectCreationStage::ValidateRequest);
    ProjectCreationResult validation = validate_request(request, editor_context);
    if (!validation.success) return validation;

    const std::string name = validation.sanitized_project_name;
    const std::string uuid = validation.descriptor.project_uuid;
    const std::filesystem::path project_root = validation.context.project_root;
    std::error_code error;
    const std::filesystem::path temporary_root =
        request.parent_directory /
        std::filesystem::u8path("." + name + ".sentwin-create-" + uuid + ".tmp");
    report(ProjectCreationStage::CreateTemporaryDirectory);
    if (std::filesystem::exists(temporary_root, error))
        std::filesystem::remove_all(temporary_root, error);
    if (error)
        return failure(ProjectCreationError::DirectoryCreationFailed,
            ProjectCreationStage::CreateTemporaryDirectory,
            "Cannot clear stale temporary Project directory", temporary_root,
            error.message());
    std::filesystem::create_directory(temporary_root, error);
    if (error)
        return failure(ProjectCreationError::DirectoryCreationFailed,
            ProjectCreationStage::CreateTemporaryDirectory,
            "Cannot create temporary Project directory", temporary_root,
            error.message());
    TemporaryProjectGuard temporary_guard(temporary_root);

    report(ProjectCreationStage::CreateDirectories);
    for (const char* directory :
         {"Assets", "Library", "Logs", "Temp", "ProjectSettings"}) {
        std::filesystem::create_directories(temporary_root / directory, error);
        if (error)
            return failure(ProjectCreationError::DirectoryCreationFailed,
                ProjectCreationStage::CreateDirectories,
                "Cannot create Project runtime directory",
                temporary_root / directory, error.message());
    }

    report(ProjectCreationStage::CopyTemplate);
    const std::filesystem::path template_source =
        editor_context.template_root /
        std::filesystem::u8path(request.template_name);
    std::string template_error;
    std::filesystem::path template_error_path;
    if (!validate_template_contents(
            template_source, template_error, template_error_path) ||
        !copy_template_contents(
            template_source, temporary_root,
            template_error, template_error_path)) {
        return failure(ProjectCreationError::TemplateCopyFailed,
            ProjectCreationStage::CopyTemplate,
            "Cannot load Project template from EditorRuntimeContext",
            template_error_path, template_error);
    }

    report(ProjectCreationStage::WriteDescriptor);
    ProjectDescriptor descriptor = validation.descriptor;
    const auto temporary_project_file =
        temporary_root / std::filesystem::u8path(name + ".project");
    std::string write_error;
    if (!ProjectDescriptorSerializer::save(
            temporary_project_file, descriptor, &write_error))
        return failure(ProjectCreationError::ProjectFileWriteFailed,
            ProjectCreationStage::WriteDescriptor,
            "Cannot write Project descriptor", temporary_project_file,
            write_error);

    report(ProjectCreationStage::ValidateTemporaryProject);
    const ProjectLoadResult loaded = ProjectLoader::load(temporary_project_file);
    if (!loaded.success)
        return failure(ProjectCreationError::ProjectValidationFailed,
            ProjectCreationStage::ValidateTemporaryProject,
            "Created Project failed validation", loaded.related_path,
            loaded.message + ": " + loaded.underlying_error);

    report(ProjectCreationStage::Publish);
#ifdef __linux__
    sentwin::platform::linux_rename_no_replace(temporary_root, project_root, error);
#else
    std::filesystem::rename(temporary_root, project_root, error);
#endif
    if (error)
        return failure(ProjectCreationError::PublishFailed,
            ProjectCreationStage::Publish,
            "Cannot publish Project directory", project_root,
            error.message());
    temporary_guard.release();

    report(ProjectCreationStage::ValidatePublishedProject);
    const auto published_project_file = validation.context.project_file;
    const ProjectLoadResult published = ProjectLoader::load(published_project_file);
    if (!published.success) {
        std::error_code cleanup_error;
        std::filesystem::remove_all(project_root, cleanup_error);
        return failure(ProjectCreationError::ProjectValidationFailed,
            ProjectCreationStage::ValidatePublishedProject,
            "Published Project failed validation", published.related_path,
            published.message + ": " + published.underlying_error);
    }

    ProjectCreationResult result;
    result.success = true;
    result.stage = ProjectCreationStage::Completed;
    result.sanitized_project_name = name;
    result.descriptor = published.descriptor;
    result.context = published.context;
    report(ProjectCreationStage::Completed);
    return result;
}

ProjectCreationResult ProjectCreationService::validate_request(
    const ProjectCreationRequest& request,
    const EditorRuntimeContext& editor_context) {
    std::error_code error;
    if (!std::filesystem::is_directory(request.parent_directory, error))
        return failure(ProjectCreationError::InvalidParentDirectory,
            ProjectCreationStage::ValidateRequest,
            "Project parent directory does not exist or is not a directory",
            request.parent_directory, error.message());
    if (request.template_name != "Empty")
        return failure(ProjectCreationError::UnsupportedTemplate,
            ProjectCreationStage::ValidateRequest,
            "Only the Empty Project template is currently supported");

    const std::string name = sanitize_project_name(request.project_name);
    if (name.empty())
        return failure(ProjectCreationError::InvalidProjectName,
            ProjectCreationStage::ValidateRequest,
            "Project name is empty after removing invalid characters");
    const std::string uuid = request.project_uuid.value_or(generate_project_uuid());
    if (!valid_project_uuid(uuid))
        return failure(ProjectCreationError::InvalidProjectUuid,
            ProjectCreationStage::ValidateRequest,
            "Project UUID is invalid", {}, uuid);

    const std::filesystem::path project_root =
        (request.parent_directory / std::filesystem::u8path(name)).lexically_normal();
    if (std::filesystem::exists(project_root, error))
        return failure(ProjectCreationError::DestinationNotEmpty,
            ProjectCreationStage::ValidateRequest,
            "Project destination already exists", project_root,
            error.message());

    const std::filesystem::path template_source =
        editor_context.template_root /
        std::filesystem::u8path(request.template_name);
    std::string template_error;
    std::filesystem::path template_error_path;
    if (!validate_template_contents(
            template_source, template_error, template_error_path)) {
        return failure(ProjectCreationError::TemplateCopyFailed,
            ProjectCreationStage::CopyTemplate,
            "Cannot load Project template from EditorRuntimeContext",
            template_error_path, template_error);
    }

    ProjectDescriptor descriptor;
    descriptor.engine_version = request.editor_version.empty()
        ? std::string(current_editor_version())
        : request.editor_version;
    if (!is_valid_semantic_version(descriptor.engine_version)) {
        return failure(ProjectCreationError::ProjectValidationFailed,
            ProjectCreationStage::WriteDescriptor,
            "Selected EditorVersion is not a valid semantic version",
            project_root);
    }
    descriptor.project_name = name;
    descriptor.project_uuid = uuid;
    ProjectCreationResult result;
    result.success = true;
    result.stage = ProjectCreationStage::ValidateRequest;
    result.sanitized_project_name = name;
    result.descriptor = descriptor;
    result.context.project_name = name;
    result.context.project_uuid = uuid;
    result.context.project_root = project_root;
    result.context.project_file =
        project_root / std::filesystem::u8path(name + ".project");
    return result;
}

} // namespace sentwin::core
