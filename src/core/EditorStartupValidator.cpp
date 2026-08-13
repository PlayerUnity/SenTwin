#include "EditorStartupValidator.h"

#include "EngineVersionCompatibility.h"
#include "../hub/EditorManifest.h"

namespace nexus::core {
namespace {
EditorStartupValidationResult fail(EditorStartupValidationError error,
    std::string message, std::filesystem::path path = {}) {
    return {error, std::move(message), std::move(path), false};
}
}

EditorStartupValidationResult EditorStartupValidator::validate_installation(
    const EditorRuntimeContext& editor, bool development_compatibility,
    std::string_view injected_editor_version) {
    std::string resource_error;
    if (!editor.required_resources_available(&resource_error))
        return fail(EditorStartupValidationError::ResourceMissing,
            resource_error, editor.installation_root);
    if (development_compatibility) {
        if (injected_editor_version.empty() ||
            injected_editor_version != current_editor_version())
            return fail(EditorStartupValidationError::EditorVersionMismatch,
                "Injected Development Editor version does not match this binary");
        EditorStartupValidationResult result;
        result.development_compatibility = true;
        result.message = "Development Compatibility manifest information accepted";
        return result;
    }
#ifdef _WIN32
    constexpr auto platform = hub::EditorPlatform::Windows;
    constexpr auto architecture = hub::EditorArchitecture::X64;
#else
    constexpr auto platform = hub::EditorPlatform::Linux;
    constexpr auto architecture = hub::EditorArchitecture::Unknown;
#endif
    const auto manifest = hub::EditorManifestLoader::load(
        editor.installation_root, platform, architecture);
    if (!manifest.success())
        return fail(manifest.error == hub::EditorManifestLoadError::FileMissing
                ? EditorStartupValidationError::ManifestMissing
                : EditorStartupValidationError::ManifestInvalid,
            manifest.message, manifest.manifest_file);
    if (manifest.manifest.editor_version != current_editor_version())
        return fail(EditorStartupValidationError::EditorVersionMismatch,
            "EditorManifest version does not match NexusEditor binary",
            manifest.manifest_file);
    return {};
}

EditorStartupValidationResult EditorStartupValidator::validate_project(
    const ProjectLoadResult& project, std::string_view editor_version) {
    if (!project.success)
        return fail(EditorStartupValidationError::ProjectInvalid,
            project.message, project.related_path);
    const auto compatibility = check_engine_version_compatibility(
        project.descriptor.engine_version, editor_version);
    if (compatibility.compatibility == EngineVersionCompatibility::Incompatible)
        return fail(EditorStartupValidationError::ProjectVersionIncompatible,
            compatibility.reason, project.context.project_file);
    return {};
}

} // namespace nexus::core
