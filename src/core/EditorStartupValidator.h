#pragma once

#include "EditorRuntimeContext.h"
#include "ProjectLoader.h"

#include <string>

namespace sentwin::core {

enum class EditorStartupValidationError : uint8_t {
    None,
    ManifestMissing,
    ManifestInvalid,
    EditorVersionMismatch,
    ResourceMissing,
    ProjectInvalid,
    ProjectVersionIncompatible,
};

struct EditorStartupValidationResult {
    EditorStartupValidationError error = EditorStartupValidationError::None;
    std::string message;
    std::filesystem::path related_path;
    bool development_compatibility = false;
    bool success() const { return error == EditorStartupValidationError::None; }
};

class EditorStartupValidator {
public:
    static EditorStartupValidationResult validate_installation(
        const EditorRuntimeContext& editor,
        bool development_compatibility = false,
        std::string_view injected_editor_version = {});
    static EditorStartupValidationResult validate_project(
        const ProjectLoadResult& project,
        std::string_view editor_version);
};

} // namespace sentwin::core
