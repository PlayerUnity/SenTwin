#include "../../src/hub/EditorVersionResolver.h"

#include <cassert>
#include <filesystem>
#include <fstream>

namespace {
using namespace sentwin::hub;

EditorInstallation editor(const std::filesystem::path& root,
    std::string id, std::string version, bool valid = true) {
    std::filesystem::create_directories(root);
    const auto executable = root / "SenTwinEditor.exe";
    if (valid) std::ofstream(executable).put('\0');
    EditorInstallation result;
    result.editor_id.value = std::move(id);
    result.editor_version = std::move(version);
    result.installation_root = root;
    result.editor_executable = executable;
    result.platform = EditorPlatform::Windows;
    result.architecture = EditorArchitecture::X64;
    validate_editor_installation(result);
    return result;
}
}

int main() {
    using namespace sentwin;
    const auto root = std::filesystem::temp_directory_path() /
        "SenTwinEditorVersionResolverTests";
    std::filesystem::remove_all(root);
    hub::EditorInstallationRegistry registry(root / "InstalledEditors.json");
    std::string error;
    auto exact = editor(root / "0.1.2", "exact", "0.1.2");
    auto lower = editor(root / "0.1.1", "lower", "0.1.1");
    auto higher = editor(root / "0.1.4", "higher", "0.1.4");
    assert(registry.register_installation(exact, &error));
    assert(registry.register_installation(lower, &error));
    assert(registry.register_installation(higher, &error));
    core::ProjectDescriptor project;
    project.engine_version = "0.1.2";
    auto result = hub::EditorVersionResolver::resolve(project, registry);
    assert(result.resolution == hub::EditorVersionResolution::ExactMatch);
    assert(result.selected->editor_id.value == "exact");

    registry.remove_record("exact");
    result = hub::EditorVersionResolver::resolve(project, registry);
    assert(result.resolution == hub::EditorVersionResolution::CompatibleMatch);
    assert(result.requires_confirmation);
    assert(result.selected->editor_version == "0.1.4");
    assert(result.candidates.size() == 2);

    project.engine_version = "1.0.0";
    assert(hub::EditorVersionResolver::resolve(project, registry).resolution ==
        hub::EditorVersionResolution::Incompatible);
    project.engine_version.clear();
    assert(hub::EditorVersionResolver::resolve(project, registry).resolution ==
        hub::EditorVersionResolution::VersionMissing);

    hub::EditorInstallationRegistry damaged(root / "Damaged.json");
    auto broken = editor(root / "broken", "broken", "0.1.2", false);
    assert(damaged.register_installation(std::move(broken), &error) == false);
    auto stored = editor(root / "stored", "stored", "0.1.2");
    assert(damaged.register_installation(stored, &error));
    std::filesystem::remove(stored.editor_executable);
    damaged.validate_all();
    project.engine_version = "0.1.2";
    assert(hub::EditorVersionResolver::resolve(project, damaged).resolution ==
        hub::EditorVersionResolution::InstallationDamaged);
    std::filesystem::remove_all(root);
}
