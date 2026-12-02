#include "../../src/hub/EditorManifest.h"

#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace {

void write_manifest(const std::filesystem::path& root,
    std::string_view executable = "SenTwinEditor.exe",
    int format_version = 1,
    std::string_view platform = "windows") {
    std::filesystem::create_directories(root);
    std::ofstream(root / "EditorManifest.json", std::ios::binary) <<
        "{\"FormatVersion\":" << format_version <<
        ",\"EditorId\":\"editor-010\",\"EditorVersion\":\"0.1.0\"," 
        "\"Platform\":\"" << platform <<
        "\",\"Architecture\":\"x64\",\"Executable\":\"" << executable <<
        "\",\"BuildType\":\"Release\",\"BuildCommit\":\"abc123\"," 
        "\"MinimumHubVersion\":\"0.1.0\","
        "\"DotNetRuntimeVersion\":\"10.0.9\","
        "\"ScriptApiVersion\":\"1.0.0\"}";
}

} // namespace

int main() {
    using namespace sentwin::hub;
    const auto root = std::filesystem::temp_directory_path() /
        L"SenTwin EditorManifest \u4e2d\u6587 Tests";
    std::filesystem::remove_all(root);

    write_manifest(root);
    auto valid = EditorManifestLoader::load(root,
        EditorPlatform::Windows, EditorArchitecture::X64);
    assert(valid.success());
    assert(valid.manifest.editor_version == "0.1.0");
    assert(valid.manifest.build_type == "Release");
    assert(valid.manifest.build_commit == "abc123");
    assert(valid.manifest.dotnet_runtime_version == "10.0.9");
    assert(valid.manifest.script_api_version == "1.0.0");
    assert(valid.resolved_executable ==
        std::filesystem::absolute(root / "SenTwinEditor.exe").lexically_normal());

    std::ofstream(root / "EditorManifest.json", std::ios::trunc) << "bad json";
    assert(EditorManifestLoader::load(root).error ==
        EditorManifestLoadError::InvalidJson);

    write_manifest(root, "SenTwinEditor.exe", 2);
    assert(EditorManifestLoader::load(root).error ==
        EditorManifestLoadError::UnsupportedFormatVersion);

    write_manifest(root, "../SenTwinEditor.exe");
    assert(EditorManifestLoader::load(root).error ==
        EditorManifestLoadError::ExecutableOutsideInstallation);

    write_manifest(root, "C:/SenTwin/SenTwinEditor.exe");
    assert(EditorManifestLoader::load(root).error ==
        EditorManifestLoadError::InvalidExecutable);

    write_manifest(root, "SenTwinEditor.exe", 1, "linux");
    assert(EditorManifestLoader::load(root, EditorPlatform::Windows).error ==
        EditorManifestLoadError::PlatformMismatch);

    std::filesystem::remove_all(root);
    std::cout << "EditorManifest tests passed\n";
    return 0;
}
