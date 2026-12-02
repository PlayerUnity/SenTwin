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
void hub_resources(const std::filesystem::path& root) {
    touch(root / "Resources/fonts/Inter-Regular.otf");
    touch(root / "Resources/icons/sentwin.ico");
}
}
int main() {
    using namespace sentwin;
    const auto original = std::filesystem::current_path();
    const auto root = std::filesystem::temp_directory_path() /
        L"SenTwin HubRuntimeContext \u4e2d\u6587 Tests";
    std::filesystem::remove_all(root);
    const auto product = root / L"\u5b89\u88c5\u76ee\u5f55";
    const auto hub_root = product / "Hub";
    const auto unrelated = root / L"\u4efb\u610f\u5de5\u4f5c\u76ee\u5f55";
    hub_resources(hub_root);
    std::filesystem::create_directories(product / "Editors");
    std::filesystem::create_directories(unrelated);
    const auto hub_executable = hub_root / "SenTwinHub.exe";
    touch(hub_executable);
    const auto user_data = core::HubUserDataContext::from_windows_local_app_data(
        root / L"\u7528\u6237\u6570\u636e");
    std::filesystem::current_path(unrelated);

    auto formal = hub::HubRuntimeContext::discover(hub_executable, user_data);
    std::string error;
    assert(formal.valid(&error));
    assert(formal.hub_installation_root ==
        std::filesystem::absolute(hub_root).lexically_normal());
    assert(formal.editors_root ==
        std::filesystem::absolute(product / "Editors").lexically_normal());
    assert(formal.editor_installation_registry_file ==
        user_data.installed_editors_file);
    assert(!formal.development_editor_candidate);
    assert(formal.project_template_catalog_root.empty());

    std::filesystem::remove_all(product / "Editors");
    auto no_editor = hub::HubRuntimeContext::discover(hub_executable, user_data);
    assert(no_editor.valid(&error));
    assert(!no_editor.development_editor_candidate);

    const auto development_root = root / L"\u5f00\u53d1\u6e90\u7801";
    const auto development_editor = root / L"build Debug/SenTwinEditor.exe";
    std::filesystem::remove_all(hub_root / "Resources");
    touch(development_editor);
    touch(development_root / "assets/editor/fonts/Inter-Regular.otf");
    touch(development_root / "assets/editor/icons/sentwin.ico");
    std::filesystem::create_directories(development_root / "Templates");
    auto development = hub::HubRuntimeContext::discover(
        hub_executable, user_data, development_root, {}, development_editor);
    assert(development.valid(&error));
    assert(development.development_compatibility);
    assert(development.development_editor_candidate);
    assert(development.development_editor_candidate->editor_executable ==
        std::filesystem::absolute(development_editor).lexically_normal());
    assert(development.project_template_catalog_root ==
        std::filesystem::absolute(development_root / "Templates").lexically_normal());
    assert(development.hub_resources_root == std::filesystem::absolute(
        development_root / "assets/editor").lexically_normal());

    std::filesystem::current_path(original);
    std::filesystem::remove_all(root);
    std::cout << "HubRuntimeContext tests passed\n";
    return 0;
}
