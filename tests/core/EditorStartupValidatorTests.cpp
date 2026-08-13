#include "../../src/core/EditorStartupValidator.h"
#include "../../src/core/EngineVersionCompatibility.h"

#include <cassert>
#include <filesystem>
#include <fstream>

namespace {
void touch(const std::filesystem::path& path) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream(path).put('\0');
}
void resources(const std::filesystem::path& root) {
    touch(root / "assets/editor/fonts/Inter.otf");
    touch(root / "assets/editor/icons/Nexus.ico");
    touch(root / "Templates/Empty/Template.json");
    for (const auto* shader : {"mesh.vert.spv", "mesh.frag.spv",
            "hiz_build.comp.spv", "occlusion_cull.comp.spv"})
        touch(root / "shaders" / shader);
}
}

int main() {
    using namespace nexus::core;
    const auto root = std::filesystem::temp_directory_path() /
        "NexusEditorStartupValidatorTests";
    std::filesystem::remove_all(root);
    resources(root);
    const auto context = EditorRuntimeContext::discover(root / "NexusEditor.exe");
    auto missing = EditorStartupValidator::validate_installation(context);
    assert(missing.error == EditorStartupValidationError::ManifestMissing);
    const auto development = EditorStartupValidator::validate_installation(
        context, true, current_editor_version());
    assert(development.success() && development.development_compatibility);
    std::filesystem::remove(root / "shaders/mesh.vert.spv");
    assert(EditorStartupValidator::validate_installation(
        context, true, current_editor_version()).error ==
        EditorStartupValidationError::ResourceMissing);

    ProjectLoadResult project;
    project.success = true;
    project.descriptor.engine_version = "99.0.0";
    project.context.project_file = root / "Project.nproject";
    assert(EditorStartupValidator::validate_project(
        project, current_editor_version()).error ==
        EditorStartupValidationError::ProjectVersionIncompatible);
    std::filesystem::remove_all(root);
}
