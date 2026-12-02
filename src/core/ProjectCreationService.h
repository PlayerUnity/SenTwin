#pragma once

#include "ProjectContext.h"
#include "ProjectDescriptor.h"
#include "EditorRuntimeContext.h"

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace sentwin::core {

struct ProjectCreationRequest {
    std::filesystem::path parent_directory;
    std::string project_name;
    std::optional<std::string> project_uuid;
    std::string template_name = "Empty";
    std::string editor_version;
};

enum class ProjectCreationStage : uint8_t {
    ValidateRequest,
    CreateTemporaryDirectory,
    CreateDirectories,
    CopyTemplate,
    WriteDescriptor,
    ValidateTemporaryProject,
    Publish,
    ValidatePublishedProject,
    Completed,
};

enum class ProjectCreationError : uint8_t {
    None,
    InvalidParentDirectory,
    InvalidProjectName,
    InvalidProjectUuid,
    UnsupportedTemplate,
    TemplateCopyFailed,
    DestinationNotEmpty,
    DirectoryCreationFailed,
    ProjectFileWriteFailed,
    ProjectValidationFailed,
    PublishFailed,
};

struct ProjectCreationResult {
    ProjectCreationError error = ProjectCreationError::None;
    ProjectCreationStage stage = ProjectCreationStage::ValidateRequest;
    std::string message;
    std::filesystem::path related_path;
    std::string underlying_error;
    std::string sanitized_project_name;
    ProjectDescriptor descriptor;
    ProjectContext context;
    bool success = false;
};

class ProjectCreationService {
public:
    using ProgressCallback = std::function<void(ProjectCreationStage)>;
    static ProjectCreationResult validate_request(
        const ProjectCreationRequest& request,
        const EditorRuntimeContext& editor_context);
    static ProjectCreationResult create(
        const ProjectCreationRequest& request,
        const EditorRuntimeContext& editor_context,
        ProgressCallback progress = {});
    static std::string sanitize_project_name(std::string_view name);
    static std::string generate_project_uuid();
};

} // namespace sentwin::core
