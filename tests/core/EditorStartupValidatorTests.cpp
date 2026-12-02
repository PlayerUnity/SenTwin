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
    touch(root / "assets/editor/icons/SenTwin.ico");
    touch(root / "Templates/Empty/Template.json");
    for (const auto* shader : {"mesh.vert.spv", "mesh.frag.spv",
            "hiz_build.comp.spv", "occlusion_cull.comp.spv"})
        touch(root / "shaders" / shader);
#ifdef _WIN32
    touch(root / "Runtime/dotnet/host/fxr/10.0.9/hostfxr.dll");
    touch(root / "Tools/SenTwin.ScriptCompiler/SenTwin.ScriptCompiler.exe");
#elif defined(__APPLE__)
    touch(root / "Runtime/dotnet/host/fxr/10.0.9/libhostfxr.dylib");
    touch(root / "Tools/SenTwin.ScriptCompiler/SenTwin.ScriptCompiler");
#else
    touch(root / "Runtime/dotnet/host/fxr/10.0.9/libhostfxr.so");
    touch(root / "Tools/SenTwin.ScriptCompiler/SenTwin.ScriptCompiler");
#endif
    touch(root / "Managed/SenTwin.ScriptHost.dll");
    touch(root / "Managed/SenTwin.ScriptHost.runtimeconfig.json");
}
}

int main() {
    using namespace sentwin::core;
    const auto root = std::filesystem::temp_directory_path() /
        "SenTwinEditorStartupValidatorTests";
    std::filesystem::remove_all(root);
    resources(root);
    const auto context = EditorRuntimeContext::discover(root / "SenTwinEditor.exe");
    auto missing = EditorStartupValidator::validate_installation(context);
    assert(missing.error == EditorStartupValidationError::ManifestMissing);
    const auto development = EditorStartupValidator::validate_installation(
        context, true, current_editor_version());
    assert(development.success() && development.development_compatibility);
    std::filesystem::remove(root / "shaders/mesh.vert.spv");
    assert(EditorStartupValidator::validate_installation(
        context, true, current_editor_version()).error ==
        EditorStartupValidationError::ResourceMissing);
    touch(root / "shaders/mesh.vert.spv");
    std::filesystem::remove(
        root / "Managed/SenTwin.ScriptHost.runtimeconfig.json");
    const auto missing_runtime_config =
        EditorStartupValidator::validate_installation(
            context, true, current_editor_version());
    assert(missing_runtime_config.error ==
        EditorStartupValidationError::ResourceMissing);
    assert(missing_runtime_config.message.find(
        "SenTwin.ScriptHost.runtimeconfig.json") != std::string::npos);

    ProjectLoadResult project;
    project.success = true;
    project.descriptor.engine_version = "99.0.0";
    project.context.project_file = root / "Project.project";
    assert(EditorStartupValidator::validate_project(
        project, current_editor_version()).error ==
        EditorStartupValidationError::ProjectVersionIncompatible);
    std::filesystem::remove_all(root);
}
