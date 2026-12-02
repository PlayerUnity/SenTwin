#include "../../src/hub/EditorInstallationRegistry.h"

#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace {

using namespace sentwin::hub;

void touch(const std::filesystem::path& path) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary).put('\0');
}

EditorInstallation make_editor(const std::filesystem::path& root,
    std::string id, std::string version) {
    touch(root / "SenTwinEditor.exe");
    EditorInstallation result;
    result.editor_id.value = std::move(id);
    result.editor_version = std::move(version);
    result.installation_root = root / ".";
    result.editor_executable = root / "bin/../SenTwinEditor.exe";
    result.platform = EditorPlatform::Windows;
    result.architecture = EditorArchitecture::X64;
    result.installed_time = std::chrono::system_clock::now();
    return result;
}

} // namespace

int main() {
    using namespace sentwin::hub;

    const auto root = std::filesystem::temp_directory_path() /
        L"SenTwin InstalledEditors \u4e2d\u6587 Tests";
    std::filesystem::remove_all(root);
    const auto registry_file = root /
        L"\u7528\u6237\u914d\u7f6e/SenTwin/Hub/InstalledEditors.json";
    EditorInstallationRegistry registry(registry_file);
    std::string error;

    auto first = make_editor(root / L"Editors/0.1.0 \u4e2d\u6587",
        "editor-010", "0.1.0");
    assert(registry.register_installation(first, &error));
    assert(registry.find_by_id("editor-010"));
    assert(registry.find_by_version("0.1.0"));
    assert(registry.find_by_path(first.installation_root));

    auto duplicate_version = make_editor(root / "Editors/duplicate-version",
        "editor-other", "0.1.0");
    assert(registry.register_installation(duplicate_version, &error));
    auto duplicate_path = make_editor(first.installation_root,
        "editor-020", "0.2.0");
    assert(!registry.register_installation(duplicate_path, &error));

    auto second = make_editor(root / "Editors/0.2.0", "editor-020", "0.2.0");
    assert(registry.register_installation(second, &error));
    assert(registry.set_default("editor-020", &error));
    assert(registry.default_installation() != nullptr);
    assert(registry.save(&error));
    assert(std::filesystem::is_regular_file(registry_file));
    assert(!std::filesystem::exists(registry_file.string() + ".tmp"));

    auto loaded = EditorInstallationRegistry::load(registry_file);
    assert(!loaded.damaged);
    assert(loaded.registry.list().size() == 3);
    assert(loaded.registry.find_by_id("editor-010"));
    assert(loaded.registry.default_editor_id() == "editor-020");

    std::filesystem::remove(second.editor_executable);
    loaded.registry.validate_all(EditorPlatform::Windows, EditorArchitecture::X64);
    assert(loaded.registry.find_by_id("editor-020")->validation_state ==
        EditorInstallationValidationState::ExecutableMissing);
    assert(loaded.registry.default_editor_id().empty());

    assert(!loaded.registry.set_default("editor-020", &error));
    assert(loaded.registry.set_default("editor-010", &error));

    const auto first_root = loaded.registry.find_by_id("editor-010")
        ->installation_root;
    assert(loaded.registry.remove_record("editor-010"));
    assert(loaded.registry.default_editor_id().empty());
    assert(std::filesystem::is_directory(first_root));
    assert(std::filesystem::is_regular_file(first_root / "SenTwinEditor.exe"));

    {
        std::ofstream damaged(registry_file,
            std::ios::binary | std::ios::trunc);
        damaged << "{ not valid json";
    }
    auto damaged = EditorInstallationRegistry::load(registry_file);
    assert(damaged.damaged);
    assert(damaged.registry.list().empty());
    assert(damaged.damaged_file ==
        std::filesystem::absolute(registry_file).lexically_normal());
    assert(!damaged.diagnostic.empty());

    std::filesystem::remove_all(root);
    std::cout << "EditorInstallationRegistry tests passed\n";
    return 0;
}
