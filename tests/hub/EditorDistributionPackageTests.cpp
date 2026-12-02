#include "../../src/hub/EditorDistributionPackage.h"
#include "../../src/hub/EditorInstallationService.h"

#include <minizip/zip.h>
#include <Windows.h>
#include <bcrypt.h>

#include <cassert>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <string>
#include <vector>

namespace {
constexpr const char* kEmptySha256 =
    "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855";

std::string sha256(std::string_view bytes) {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    DWORD object_size = 0, digest_size = 0, written = 0;
    assert(BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM,
        nullptr, 0) >= 0);
    assert(BCryptGetProperty(algorithm, BCRYPT_OBJECT_LENGTH,
        reinterpret_cast<PUCHAR>(&object_size), sizeof(object_size), &written, 0) >= 0);
    assert(BCryptGetProperty(algorithm, BCRYPT_HASH_LENGTH,
        reinterpret_cast<PUCHAR>(&digest_size), sizeof(digest_size), &written, 0) >= 0);
    std::vector<unsigned char> object(object_size), digest(digest_size);
    assert(BCryptCreateHash(algorithm, &hash, object.data(), object_size,
        nullptr, 0, 0) >= 0);
    assert(BCryptHashData(hash, reinterpret_cast<PUCHAR>(
        const_cast<char*>(bytes.data())), static_cast<ULONG>(bytes.size()), 0) >= 0);
    assert(BCryptFinishHash(hash, digest.data(), digest_size, 0) >= 0);
    BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(algorithm, 0);
    std::ostringstream output;
    output << std::hex << std::setfill('0');
    for (auto value : digest) output << std::setw(2) << static_cast<unsigned>(value);
    return output.str();
}

void add(zipFile archive, const char* name, std::string_view bytes) {
    zip_fileinfo info{};
    assert(zipOpenNewFileInZip64(archive, name, &info, nullptr, 0, nullptr, 0,
        nullptr, Z_DEFLATED, Z_DEFAULT_COMPRESSION, 1) == ZIP_OK);
    if (!bytes.empty())
        assert(zipWriteInFileInZip(archive, bytes.data(),
            static_cast<unsigned>(bytes.size())) == ZIP_OK);
    assert(zipCloseFileInZip(archive) == ZIP_OK);
}

std::filesystem::path make_package(const std::filesystem::path& root,
    bool corrupt_hash = false, bool zip_slip = false) {
    const auto package = root / "SenTwinEditor-0.1.0-windows-x64.zip";
    const auto utf8 = package.u8string();
    zipFile archive = zipOpen64(reinterpret_cast<const char*>(utf8.c_str()), 0);
    assert(archive);
    const std::string editor_manifest = R"({
"FormatVersion":1,"EditorId":"editor-0.1.0","EditorVersion":"0.1.0",
"Platform":"windows","Architecture":"x64","Executable":"SenTwinEditor.exe",
"BuildType":"Release","BuildCommit":"test","MinimumHubVersion":"0.1.0",
"DotNetRuntimeVersion":"10.0.9","ScriptApiVersion":"1.0.0",
"RequiredDirectories":["assets/editor","shaders","Templates"],
"IntegrityMarker":".sentwin-editor-complete"})";
    // The package validator requires exact hashes. Keep most fixture files empty.
    const std::string package_manifest = std::string(R"({
"FormatVersion":1,"EditorVersion":"0.1.0","Platform":"windows","Architecture":"x64","Files":[
{"Path":"SenTwinEditor.exe","Size":0,"Sha256":")") +
        std::string(corrupt_hash ? std::string(64, '0') : kEmptySha256) + R"("},
{"Path":"assets/editor/.keep","Size":0,"Sha256":")" + std::string(kEmptySha256) + R"("},
{"Path":"shaders/.keep","Size":0,"Sha256":")" + std::string(kEmptySha256) + R"("},
{"Path":"Templates/.keep","Size":0,"Sha256":")" + std::string(kEmptySha256) + R"("},
{"Path":".sentwin-editor-complete","Size":0,"Sha256":")" + std::string(kEmptySha256) + R"("},
{"Path":"EditorManifest.json","Size":)" + std::to_string(editor_manifest.size()) +
        R"(,"Sha256":")" + sha256(editor_manifest) + R"("}]})";
    add(archive, "PackageManifest.json", package_manifest);
    add(archive, "SenTwinEditor.exe", "");
    add(archive, "assets/editor/.keep", "");
    add(archive, "shaders/.keep", "");
    add(archive, "Templates/.keep", "");
    add(archive, ".sentwin-editor-complete", "");
    add(archive, "EditorManifest.json", editor_manifest);
    if (zip_slip) add(archive, "../escaped.txt", "");
    assert(zipClose(archive, nullptr) == ZIP_OK);
    return package;
}
}

int main() {
    using namespace sentwin::hub;
    const auto root = std::filesystem::temp_directory_path() /
        "SenTwinEditorDistributionPackageTests";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root);

    auto valid = make_package(root);
    assert(EditorDistributionPackageService::validate(valid).success());
    assert(EditorDistributionPackageService::validate(valid,
        EditorPlatform::Windows, EditorArchitecture::X64,
        [] { return true; }).error == EditorPackageError::Cancelled);
    EditorInstallationRegistry registry(root / "InstalledEditors.json");
    std::vector<EditorInstallationStage> stages;
    const auto installed = EditorInstallationService::install_local_package(
        valid, root / "Editors", registry, EditorVersionConflictPolicy::Cancel,
        [&](auto stage, float) { stages.push_back(stage); });
    assert(installed.success);
    assert(std::filesystem::exists(
        installed.installation.installation_root / "EditorManifest.json"));
    assert(std::filesystem::exists(installed.installation.installation_root /
        installed.installation.integrity_marker));
    auto reloaded = EditorInstallationRegistry::load(root / "InstalledEditors.json");
    assert(reloaded.registry.find_by_version("0.1.0") != nullptr);
    assert(stages.front() == EditorInstallationStage::Verifying);
    assert(stages.back() == EditorInstallationStage::Completed);
    const auto duplicate = EditorInstallationService::install_local_package(
        valid, root / "Editors", reloaded.registry,
        EditorVersionConflictPolicy::Cancel);
    assert(duplicate.error == EditorPackageError::VersionAlreadyInstalled);

    std::filesystem::remove(valid);
    auto damaged = make_package(root, true);
    assert(EditorDistributionPackageService::validate(damaged).error ==
        EditorPackageError::FileHashMismatch);

    std::filesystem::remove(damaged);
    auto slipped = make_package(root, false, true);
    assert(EditorDistributionPackageService::validate(slipped).error ==
        EditorPackageError::UnsafeArchiveEntry);

    auto wrong_name = root / "editor.zip";
    std::filesystem::rename(slipped, wrong_name);
    assert(EditorDistributionPackageService::validate(wrong_name).error ==
        EditorPackageError::InvalidPackageName);

    const auto broken_dir = root / "broken";
    std::filesystem::create_directories(broken_dir);
    const auto broken = broken_dir / "SenTwinEditor-0.1.0-windows-x64.zip";
    std::ofstream(broken, std::ios::binary) << "not a zip";
    assert(EditorDistributionPackageService::validate(broken).error ==
        EditorPackageError::ZipOpenFailed);
    std::filesystem::remove_all(root);
}
