#include "../../src/hub/EditorInstallationScanner.h"

#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace {

void touch(const std::filesystem::path& path) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary).put('\0');
}

void make_editor(const std::filesystem::path& root, std::string id,
    std::string version, bool marker = true) {
    touch(root / "SenTwinEditor.exe");
    std::filesystem::create_directories(root / "assets/editor");
    std::filesystem::create_directories(root / "shaders");
    std::filesystem::create_directories(root / "Templates");
    if (marker) touch(root / ".sentwin-editor-complete");
    std::ofstream(root / "EditorManifest.json", std::ios::binary) <<
        "{\"FormatVersion\":1,\"EditorId\":\"" << id <<
        "\",\"EditorVersion\":\"" << version <<
        "\",\"Platform\":\"windows\",\"Architecture\":\"x64\"," 
        "\"Executable\":\"SenTwinEditor.exe\",\"BuildType\":\"Debug\","
        "\"BuildCommit\":\"test\",\"MinimumHubVersion\":\"0.1.0\","
        "\"DotNetRuntimeVersion\":\"10.0.9\",\"ScriptApiVersion\":\"1.0.0\","
        "\"RequiredDirectories\":["
        "\"assets/editor\",\"shaders\",\"Templates\"],"
        "\"IntegrityMarker\":\".sentwin-editor-complete\"}";
}

} // namespace

int main() {
    using namespace sentwin::hub;
    const auto root = std::filesystem::temp_directory_path() /
        L"SenTwin Editor Scanner \u4e2d\u6587 Tests";
    const auto editors = root / L"Editors \u4e2d\u6587";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(editors);

    make_editor(editors / L"\u7248\u672c 0.1.0", "editor-010", "0.1.0");
    make_editor(editors / "custom-directory", "editor-020", "0.2.0");
    std::filesystem::create_directories(editors / "NoManifest");
    make_editor(editors / "Incomplete", "editor-030", "0.3.0", false);
    make_editor(editors / "DuplicateA", "editor-040a", "0.4.0");
    make_editor(editors / "DuplicateB", "editor-040b", "0.4.0");
    std::filesystem::create_directories(editors / "BrokenManifest");
    std::ofstream(editors / "BrokenManifest/EditorManifest.json") << "bad json";

    const auto result = EditorInstallationScanner::scan(editors,
        EditorPlatform::Windows, EditorArchitecture::X64);
    assert(result.error_message.empty());
    assert(result.candidates.size() == 7);
    size_t valid = 0, missing = 0, invalid = 0, incomplete = 0, duplicates = 0;
    for (const auto& candidate : result.candidates) {
        valid += candidate.state == EditorInstallationCandidateState::Valid;
        missing += candidate.state ==
            EditorInstallationCandidateState::ManifestMissing;
        invalid += candidate.state ==
            EditorInstallationCandidateState::ManifestInvalid;
        incomplete += candidate.state ==
            EditorInstallationCandidateState::IntegrityMarkerMissing;
        duplicates += candidate.state ==
            EditorInstallationCandidateState::DuplicateVersion;
    }
    assert(valid == 2 && missing == 1 && invalid == 1 && incomplete == 1 &&
        duplicates == 2);
    assert(std::any_of(result.candidates.begin(), result.candidates.end(),
        [](const auto& candidate) {
            return candidate.valid() &&
                candidate.installation.editor_version == "0.2.0" &&
                candidate.discovered_root.filename() == "custom-directory";
        }));

    EditorInstallationRegistry registry(root / "InstalledEditors.json");
    const auto lost_root = editors / "RemovedLater";
    make_editor(lost_root, "editor-old", "0.9.0");
    EditorInstallation lost;
    lost.editor_id.value = "editor-old";
    lost.editor_version = "0.9.0";
    lost.installation_root = lost_root;
    lost.editor_executable = lost_root / "SenTwinEditor.exe";
    lost.platform = EditorPlatform::Windows;
    lost.architecture = EditorArchitecture::X64;
    assert(registry.register_installation(lost));
    std::filesystem::remove(lost.editor_executable);
    const auto reconciled = reconcile_editor_installations(registry, result);
    assert(reconciled.added == 2);
    assert(reconciled.marked_invalid == 1);
    assert(registry.find_by_id("editor-010"));
    assert(registry.find_by_id("editor-old")->validation_state ==
        EditorInstallationValidationState::ExecutableMissing);

    std::filesystem::remove_all(root);
    std::cout << "EditorInstallationScanner tests passed\n";
    return 0;
}
