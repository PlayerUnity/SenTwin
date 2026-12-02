#include "EditorDistributionPackage.h"

#include "EditorManifest.h"
#include "../core/Utf8Path.h"
#include "../platform/LinuxSha256.h"
#include "../platform/LinuxFileOperations.h"

#ifdef _WIN32
#include <Windows.h>
#include <bcrypt.h>
#else
#include <unistd.h>
#endif
#include <minizip/unzip.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <fstream>
#include <iomanip>
#include <regex>
#include <set>
#include <sstream>
#include <unordered_map>
#include <chrono>

namespace sentwin::hub {
namespace {

struct ArchiveEntry {
    std::string name;
    std::filesystem::path path;
    uint64_t size = 0;
    uint32_t external_attributes = 0;
    bool directory = false;
};

EditorPackageResult fail(EditorPackageError error, std::string message,
    const std::filesystem::path& package) {
    EditorPackageResult result;
    result.error = error;
    result.message = std::move(message);
    result.package_file = package;
    return result;
}

bool safe_relative(const std::filesystem::path& path) {
    if (path.empty() || path.is_absolute() || path.has_root_name() ||
        path.has_root_directory()) return false;
    const auto normalized = path.lexically_normal();
    return normalized != "." && std::none_of(normalized.begin(), normalized.end(),
        [](const auto& part) { return part == ".."; });
}

bool is_symlink(uint32_t attributes) {
    const uint32_t unix_mode = attributes >> 16;
    return (unix_mode & 0170000U) == 0120000U;
}

std::string hex(const unsigned char* bytes, size_t size) {
    std::ostringstream output;
    output << std::hex << std::setfill('0');
    for (size_t index = 0; index < size; ++index)
        output << std::setw(2) << static_cast<unsigned>(bytes[index]);
    return output.str();
}

std::string sha256(const std::vector<unsigned char>& bytes) {
#ifdef _WIN32
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    DWORD object_size = 0, written = 0, hash_size = 0;
    std::vector<unsigned char> object;
    std::vector<unsigned char> digest;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM,
            nullptr, 0) < 0) return {};
    const auto close_algorithm = [&] { BCryptCloseAlgorithmProvider(algorithm, 0); };
    if (BCryptGetProperty(algorithm, BCRYPT_OBJECT_LENGTH,
            reinterpret_cast<PUCHAR>(&object_size), sizeof(object_size), &written, 0) < 0 ||
        BCryptGetProperty(algorithm, BCRYPT_HASH_LENGTH,
            reinterpret_cast<PUCHAR>(&hash_size), sizeof(hash_size), &written, 0) < 0) {
        close_algorithm(); return {};
    }
    object.resize(object_size); digest.resize(hash_size);
    if (BCryptCreateHash(algorithm, &hash, object.data(), object_size,
            nullptr, 0, 0) < 0) { close_algorithm(); return {}; }
    const bool okay = BCryptHashData(hash, const_cast<PUCHAR>(bytes.data()),
        static_cast<ULONG>(bytes.size()), 0) >= 0 &&
        BCryptFinishHash(hash, digest.data(), hash_size, 0) >= 0;
    BCryptDestroyHash(hash); close_algorithm();
    return okay ? hex(digest.data(), digest.size()) : std::string{};
#else
    sentwin::platform::LinuxSha256 hash;
    hash.update(bytes.data(), bytes.size());
    return hash.finish();
#endif
}

bool read_current(unzFile archive, uint64_t size,
    std::vector<unsigned char>& output) {
    if (size > static_cast<uint64_t>(SIZE_MAX) || unzOpenCurrentFile(archive) != UNZ_OK)
        return false;
    output.resize(static_cast<size_t>(size));
    size_t offset = 0;
    while (offset < output.size()) {
        const auto request = static_cast<unsigned>(std::min<size_t>(
            output.size() - offset, 1024 * 1024));
        const int read = unzReadCurrentFile(archive, output.data() + offset, request);
        if (read <= 0) { unzCloseCurrentFile(archive); return false; }
        offset += static_cast<size_t>(read);
    }
    return unzCloseCurrentFile(archive) == UNZ_OK;
}

bool enumerate(unzFile archive, std::vector<ArchiveEntry>& entries,
    EditorPackageResult& error, const std::filesystem::path& package) {
    if (unzGoToFirstFile(archive) != UNZ_OK) return false;
    do {
        unz_file_info64 info{};
        std::array<char, 4096> name{};
        if (unzGetCurrentFileInfo64(archive, &info, name.data(),
                static_cast<uLong>(name.size()), nullptr, 0, nullptr, 0) != UNZ_OK) return false;
        ArchiveEntry entry;
        entry.name = name.data();
        std::replace(entry.name.begin(), entry.name.end(), '\\', '/');
        entry.path = core::path_from_utf8(entry.name);
        entry.size = info.uncompressed_size;
        entry.external_attributes = info.external_fa;
        entry.directory = !entry.name.empty() && entry.name.back() == '/';
        if (!safe_relative(entry.path)) {
            error = fail(EditorPackageError::UnsafeArchiveEntry,
                "Archive contains an absolute or parent-relative path: " + entry.name, package);
            return false;
        }
        if (is_symlink(entry.external_attributes)) {
            error = fail(EditorPackageError::SymbolicLinkEntry,
                "Archive contains a symbolic-link entry: " + entry.name, package);
            return false;
        }
        entries.push_back(std::move(entry));
    } while (unzGoToNextFile(archive) == UNZ_OK);
    return true;
}

EditorPlatform platform(std::string_view value) {
    if (value == "windows") return EditorPlatform::Windows;
    if (value == "linux") return EditorPlatform::Linux;
    return EditorPlatform::Unknown;
}
EditorArchitecture architecture(std::string_view value) {
    if (value == "x64") return EditorArchitecture::X64;
    if (value == "arm64") return EditorArchitecture::Arm64;
    return EditorArchitecture::Unknown;
}

std::string package_name_version(const std::filesystem::path& package) {
    static const std::regex pattern(
        R"(^SenTwinEditor-([0-9]+\.[0-9]+\.[0-9]+)-(windows|linux)-(x64|arm64)\.zip$)",
        std::regex::icase);
    std::smatch match;
    const auto name = core::path_to_utf8(package.filename());
    return std::regex_match(name, match, pattern) ? match[1].str() : std::string{};
}

EditorPackageResult inspect(const std::filesystem::path& package,
    EditorPlatform required_platform, EditorArchitecture required_architecture,
    const EditorDistributionPackageService::CancelCheck& cancelled,
    const std::filesystem::path* extract_root) {
    if (!std::filesystem::is_regular_file(package))
        return fail(EditorPackageError::FileMissing, "Editor ZIP package does not exist", package);
    const auto filename_version = package_name_version(package);
    if (filename_version.empty())
        return fail(EditorPackageError::InvalidPackageName,
            "Expected SenTwinEditor-<version>-<windows|linux>-<architecture>.zip", package);
    const auto utf8 = core::path_to_utf8(package);
    unzFile archive = unzOpen64(utf8.c_str());
    if (!archive) return fail(EditorPackageError::ZipOpenFailed,
        "Cannot open Editor ZIP package", package);
    std::vector<ArchiveEntry> entries;
    EditorPackageResult result;
    if (!enumerate(archive, entries, result, package)) {
        unzClose(archive);
        return result.success() ? fail(EditorPackageError::ZipOpenFailed,
            "Cannot enumerate Editor ZIP package", package) : result;
    }
    const auto manifest_entry = std::find_if(entries.begin(), entries.end(),
        [](const auto& value) { return value.path == "PackageManifest.json"; });
    if (manifest_entry == entries.end()) { unzClose(archive); return fail(
        EditorPackageError::ManifestMissing, "PackageManifest.json is missing", package); }

    std::unordered_map<std::string, std::vector<unsigned char>> payloads;
    for (const auto& entry : entries) {
        if (cancelled && cancelled()) { unzClose(archive); return fail(
            EditorPackageError::Cancelled, "Editor installation was cancelled", package); }
        if (entry.directory) continue;
        if (unzLocateFile(archive, entry.name.c_str(), 1) != UNZ_OK) {
            unzClose(archive); return fail(EditorPackageError::ExtractionFailed,
                "Cannot locate archive entry: " + entry.name, package);
        }
        std::vector<unsigned char> bytes;
        if (!read_current(archive, entry.size, bytes)) {
            unzClose(archive); return fail(EditorPackageError::ExtractionFailed,
                "Cannot read archive entry: " + entry.name, package);
        }
        payloads.emplace(core::path_to_utf8(entry.path.lexically_normal()), std::move(bytes));
    }
    unzClose(archive);

    try {
        const auto& bytes = payloads.at("PackageManifest.json");
        const auto json = nlohmann::json::parse(bytes.begin(), bytes.end());
        result.manifest.format_version = json.at("FormatVersion").get<uint32_t>();
        result.manifest.editor_version = json.at("EditorVersion").get<std::string>();
        result.manifest.platform = platform(json.at("Platform").get<std::string>());
        result.manifest.architecture = architecture(json.at("Architecture").get<std::string>());
        if (result.manifest.format_version != 1 ||
            !is_valid_semantic_version(result.manifest.editor_version))
            throw std::runtime_error("Unsupported PackageManifest version");
        for (const auto& value : json.at("Files")) {
            PackageFileEntry file;
            file.path = core::path_from_utf8(value.at("Path").get<std::string>());
            file.size = value.at("Size").get<uint64_t>();
            file.sha256 = value.at("Sha256").get<std::string>();
            std::transform(file.sha256.begin(), file.sha256.end(), file.sha256.begin(), ::tolower);
            if (!safe_relative(file.path) || file.path == "PackageManifest.json" ||
                !std::regex_match(file.sha256, std::regex("[0-9a-f]{64}")))
                throw std::runtime_error("PackageManifest contains an invalid file entry");
            result.manifest.files.push_back(std::move(file));
        }
    } catch (const std::exception& exception) {
        return fail(EditorPackageError::ManifestInvalid, exception.what(), package);
    }
    result.package_file = package;
    if (result.manifest.platform != required_platform)
        return fail(EditorPackageError::PlatformMismatch, "Package platform is incompatible", package);
    if (result.manifest.architecture != required_architecture)
        return fail(EditorPackageError::ArchitectureMismatch, "Package architecture is incompatible", package);
    if (result.manifest.editor_version != filename_version)
        return fail(EditorPackageError::VersionMismatch,
            "Package filename and PackageManifest versions differ", package);

    std::set<std::string> expected;
    expected.insert("PackageManifest.json");
    for (const auto& file : result.manifest.files) expected.insert(core::path_to_utf8(file.path));
    std::set<std::string> actual;
    for (const auto& entry : entries) if (!entry.directory)
        actual.insert(core::path_to_utf8(entry.path.lexically_normal()));
    if (actual != expected)
        return fail(EditorPackageError::FileListMismatch,
            "Archive file list does not exactly match PackageManifest", package);
    for (const auto& file : result.manifest.files) {
        const auto key = core::path_to_utf8(file.path.lexically_normal());
        const auto found = payloads.find(key);
        if (found == payloads.end()) return fail(EditorPackageError::FileListMismatch,
            "Manifest file is absent from ZIP: " + key, package);
        if (found->second.size() != file.size) return fail(EditorPackageError::FileSizeMismatch,
            "File size mismatch: " + key, package);
        if (sha256(found->second) != file.sha256) return fail(EditorPackageError::FileHashMismatch,
            "SHA-256 mismatch: " + key, package);
    }
    if (extract_root) {
        for (const auto& [name, bytes] : payloads) {
            const auto destination = (*extract_root / core::path_from_utf8(name)).lexically_normal();
            std::filesystem::create_directories(destination.parent_path());
            std::ofstream output(destination, std::ios::binary | std::ios::trunc);
            output.write(reinterpret_cast<const char*>(bytes.data()),
                static_cast<std::streamsize>(bytes.size()));
            if (!output) return fail(EditorPackageError::ExtractionFailed,
                "Cannot extract archive entry: " + name, package);
#ifdef __linux__
            const auto entry = std::find_if(entries.begin(), entries.end(),
                [&](const auto& value) { return core::path_to_utf8(value.path.lexically_normal()) == name; });
            const auto executable = std::filesystem::perms::owner_exec |
                std::filesystem::perms::group_exec | std::filesystem::perms::others_exec;
            if (entry != entries.end() && ((entry->external_attributes >> 16) & 0111U))
                std::filesystem::permissions(destination, executable, std::filesystem::perm_options::add);
#endif
        }
        const auto editor = EditorManifestLoader::load(*extract_root,
            required_platform, required_architecture);
        if (!editor.success()) return fail(EditorPackageError::EditorManifestInvalid,
            editor.message, package);
        if (editor.manifest.editor_version != result.manifest.editor_version)
            return fail(EditorPackageError::VersionMismatch,
                "PackageManifest and EditorManifest versions differ", package);
    }
    return result;
}

} // namespace

EditorPackageResult EditorDistributionPackageService::validate(
    const std::filesystem::path& package_file, EditorPlatform required_platform,
    EditorArchitecture required_architecture, CancelCheck cancelled) {
    return inspect(package_file, required_platform, required_architecture,
        cancelled, nullptr);
}

EditorPackageResult EditorDistributionPackageService::install(
    const std::filesystem::path& package_file, const std::filesystem::path& editors_root,
    EditorPlatform required_platform, EditorArchitecture required_architecture,
    CancelCheck cancelled, std::string installation_directory_name) {
    std::filesystem::create_directories(editors_root);
    const auto temporary = editors_root / (".installing-" +
#ifdef _WIN32
        std::to_string(GetCurrentProcessId()) + "-" +
#else
        std::to_string(getpid()) + "-" +
#endif
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    if (!std::filesystem::create_directory(temporary))
        return fail(EditorPackageError::ExtractionFailed, "Cannot exclusively create installation staging directory", package_file);
    auto result = inspect(package_file, required_platform, required_architecture,
        cancelled, &temporary);
    if (!result.success()) { std::error_code ignored; std::filesystem::remove_all(temporary, ignored); return result; }
    const auto directory_name = installation_directory_name.empty()
        ? result.manifest.editor_version : installation_directory_name;
    const auto target = (editors_root / directory_name).lexically_normal();
    if (std::filesystem::exists(target)) {
        std::error_code ignored; std::filesystem::remove_all(temporary, ignored);
        return fail(EditorPackageError::VersionAlreadyInstalled,
            "Editor version is already installed", package_file);
    }
    std::error_code error;
#ifdef __linux__
    sentwin::platform::linux_rename_no_replace(temporary, target, error);
#else
    std::filesystem::rename(temporary, target, error);
#endif
    if (error) {
        std::filesystem::remove_all(temporary, error);
        return fail(EditorPackageError::PublishFailed,
            "Cannot publish Editor installation", package_file);
    }
    result.installation_root = target;
    return result;
}

} // namespace sentwin::hub
