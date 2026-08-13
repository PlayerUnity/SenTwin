#include "../../src/hub/EditorInstallation.h"

#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace {

using namespace nexus::hub;

void touch(const std::filesystem::path& path) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary).put('\0');
}

EditorInstallation make_installation(const std::filesystem::path& root) {
    EditorInstallation installation;
    installation.editor_id.value = "nexus-editor-0.1.0-windows-x64";
    installation.editor_version = "0.1.0";
    installation.installation_root = root;
    installation.editor_executable = root / "NexusEditor.exe";
    installation.platform = EditorPlatform::Windows;
    installation.architecture = EditorArchitecture::X64;
    installation.installed_time = std::chrono::system_clock::now();
    return installation;
}

} // namespace

int main() {
    using namespace nexus::hub;

    const auto root = std::filesystem::temp_directory_path() /
        L"Nexus EditorInstallation \u4e2d\u6587 Tests";
    std::filesystem::remove_all(root);
    const auto editor_root = root / L"Editors/0.1.0 \u4e2d\u6587";
    touch(editor_root / "NexusEditor.exe");

    auto valid = make_installation(editor_root / "..");
    valid.installation_root = editor_root / ".";
    valid.editor_executable = editor_root / "bin/../NexusEditor.exe";
    auto result = validate_editor_installation(
        valid, EditorPlatform::Windows, EditorArchitecture::X64);
    assert(result.valid());
    assert(valid.installation_root.is_absolute());
    assert(valid.editor_executable.is_absolute());
    assert(valid.error_message.empty());

    auto invalid_version = make_installation(editor_root);
    invalid_version.editor_version = "0.1";
    assert(validate_editor_installation(invalid_version).state ==
        EditorInstallationValidationState::InvalidVersion);
    assert(!is_valid_semantic_version("01.2.3"));
    assert(is_valid_semantic_version("1.20.300"));

    auto escaped = make_installation(editor_root);
    escaped.editor_executable = root / "Other/NexusEditor.exe";
    touch(escaped.editor_executable);
    assert(validate_editor_installation(escaped).state ==
        EditorInstallationValidationState::ExecutableOutsideInstallation);

    auto missing = make_installation(editor_root);
    missing.editor_executable = editor_root / "MissingEditor.exe";
    assert(validate_editor_installation(missing).state ==
        EditorInstallationValidationState::ExecutableMissing);

    auto wrong_architecture = make_installation(editor_root);
    assert(validate_editor_installation(wrong_architecture,
        EditorPlatform::Windows, EditorArchitecture::Arm64).state ==
        EditorInstallationValidationState::ArchitectureMismatch);

    auto wrong_platform = make_installation(editor_root);
    assert(validate_editor_installation(wrong_platform,
        EditorPlatform::Linux, EditorArchitecture::X64).state ==
        EditorInstallationValidationState::PlatformMismatch);

    std::filesystem::remove_all(root);
    std::cout << "EditorInstallation tests passed\n";
    return 0;
}
