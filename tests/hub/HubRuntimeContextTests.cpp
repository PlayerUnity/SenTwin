#include "../../src/hub/HubRuntimeContext.h"

#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace {

void touch(const std::filesystem::path& path) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary).put('\0');
}

void create_runtime_layout(const std::filesystem::path& root) {
    std::filesystem::create_directories(root / "assets/editor/fonts");
    std::filesystem::create_directories(root / "assets/editor/icons");
    std::filesystem::create_directories(root / "assets/editor/hub");
    std::filesystem::create_directories(root / "shaders");
    std::filesystem::create_directories(root / "Templates/Empty");
    std::filesystem::create_directories(
        root / L"Templates/\u4e2d\u6587\u6a21\u677f");
    touch(root / "assets/editor/fonts/Inter-Regular.otf");
    touch(root / "assets/editor/icons/nexus.ico");
    for (const auto* shader : {"mesh.vert.spv", "mesh.frag.spv",
             "hiz_build.comp.spv", "occlusion_cull.comp.spv"})
        touch(root / "shaders" / shader);
    std::ofstream(root / "Templates/Empty/Template.json") <<
        R"({"TemplateId":"Empty","DisplayName":"Empty","Description":"Empty Project","FormatVersion":1})";
}

} // namespace

int main() {
    using nexus::core::EditorUserDataContext;
    using nexus::hub::HubRuntimeContext;

    const auto original_working_directory = std::filesystem::current_path();
    const auto root = std::filesystem::temp_directory_path() /
        L"Nexus Hub \u4e2d\u6587 Runtime Context Tests";
    std::filesystem::remove_all(root);

    const auto installation = root / L"\u5b89\u88c5\u76ee\u5f55";
    const auto user_data_root = root / L"\u7528\u6237\u914d\u7f6e";
    const auto unrelated_working_directory =
        root / L"\u4efb\u610f\u5de5\u4f5c\u76ee\u5f55";
    create_runtime_layout(installation);
    std::filesystem::create_directories(unrelated_working_directory);
#ifdef _WIN32
    const auto hub_executable = installation / "NexusHub.exe";
    const auto editor_executable = installation / "NexusEditor.exe";
#else
    const auto hub_executable = installation / "NexusHub";
    const auto editor_executable = installation / "NexusEditor";
#endif
    touch(hub_executable);
    touch(editor_executable);

    const auto user_data =
        EditorUserDataContext::from_windows_local_app_data(user_data_root);
    std::filesystem::current_path(unrelated_working_directory);
    auto context = HubRuntimeContext::discover(hub_executable, user_data);

    std::string error;
    assert(context.valid(&error));
    assert(context.nexus_editor_executable ==
        std::filesystem::absolute(editor_executable).lexically_normal());
    assert(context.hub_settings_file.is_absolute());
    assert(context.recent_projects_file == user_data.recent_projects_file);
    assert(context.hub_logs_root.is_absolute());
    assert(context.project_templates.size() == 2);
    assert(!context.development_compatibility);
    assert(context.ensure_writable_directories(&error));

    std::filesystem::remove(editor_executable);
    auto missing = HubRuntimeContext::discover(hub_executable, user_data);
    assert(!missing.valid(&error));
    assert(error.find("does not exist") != std::string::npos);

    const auto development_root = root / L"\u5f00\u53d1\u6e90\u7801";
    const auto development_shaders = root / L"\u5f00\u53d1 Shader";
    const auto development_editor =
        root / L"\u6784\u5efa\u8f93\u51fa/NexusEditor.exe";
    create_runtime_layout(development_root);
    std::filesystem::create_directories(development_shaders);
    for (const auto* shader : {"mesh.vert.spv", "mesh.frag.spv",
             "hiz_build.comp.spv", "occlusion_cull.comp.spv"})
        touch(development_shaders / shader);
    touch(development_editor);
    auto development = HubRuntimeContext::discover(
        root / L"\u65e0\u8d44\u6e90\u8f93\u51fa/NexusHub.exe", user_data,
        development_root, development_shaders, development_editor);
    assert(development.valid(&error));
    assert(development.development_compatibility);
    assert(development.nexus_editor_executable ==
        std::filesystem::absolute(development_editor).lexically_normal());

    std::filesystem::current_path(original_working_directory);
    std::filesystem::remove_all(root);
    std::cout << "HubRuntimeContext tests passed\n";
    return 0;
}
