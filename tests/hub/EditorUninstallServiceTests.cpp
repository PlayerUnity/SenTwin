#include "../../src/hub/EditorUninstallService.h"

#include <cassert>
#include <filesystem>
#include <fstream>

namespace {
void touch(const std::filesystem::path& path) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream(path).put('\0');
}
}

int main() {
    using namespace sentwin::hub;
    const auto root = std::filesystem::temp_directory_path() /
        "SenTwinEditorUninstallServiceTests";
    std::filesystem::remove_all(root);
    const auto editors = root / "Editors";
    EditorInstallation managed;
    managed.editor_id.value = "managed";
    managed.editor_version = "0.1.0";
    managed.installation_root = editors / "0.1.0";
    managed.editor_executable = managed.installation_root / "SenTwinEditor.exe";
    managed.managed_installation = true;
    managed.integrity_marker = ".sentwin-editor-complete";
    touch(managed.editor_executable);
    touch(managed.installation_root / managed.integrity_marker);
    assert(EditorUninstallService::validate(managed, editors, {}, false).success);

    auto external = managed;
    external.managed_installation = false;
    assert(EditorUninstallService::validate(external, editors, {}, false).error ==
        EditorUninstallError::ExternalInstallation);
    auto escaped = managed;
    escaped.installation_root = root / "External";
    touch(escaped.installation_root / escaped.integrity_marker);
    assert(EditorUninstallService::validate(escaped, editors, {}, false).error ==
        EditorUninstallError::PathOutsideEditorsRoot);
    EditorProcessRecord running;
    running.editor_installation_id = managed.editor_id.value;
    running.state = EditorProcessState::Running;
    assert(EditorUninstallService::validate(managed, editors, {running}, false).error ==
        EditorUninstallError::EditorRunning);
    assert(EditorUninstallService::validate(managed, editors, {}, true).error ==
        EditorUninstallError::UniqueProjectVersion);

    auto unsafe_marker = managed;
    unsafe_marker.integrity_marker = "../outside.marker";
    touch(root / "outside.marker");
    assert(EditorUninstallService::validate(unsafe_marker, editors, {}, false).error ==
        EditorUninstallError::MarkerMissing);

    const auto failed = EditorUninstallService::uninstall_validated(
        managed, editors, [](const auto&, std::string& error) {
            error = "simulated access denied";
            return false;
        });
    assert(failed.error == EditorUninstallError::DeleteFailed);
    assert(std::filesystem::exists(managed.installation_root));
    assert(EditorUninstallService::uninstall_validated(managed, editors).success);
    assert(!std::filesystem::exists(managed.installation_root));
    std::filesystem::remove_all(root);
}
