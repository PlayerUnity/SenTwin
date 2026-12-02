#include "EditorManifest.h"

#include "../core/Utf8Path.h"

#include <algorithm>
#include <fstream>
#include <nlohmann/json.hpp>

namespace sentwin::hub {
namespace {

bool safe_relative(const std::filesystem::path& path) {
    if (path.empty() || path.is_absolute()) return false;
    const auto normalized = path.lexically_normal();
    return normalized != "." && std::none_of(normalized.begin(), normalized.end(),
        [](const auto& component) { return component == ".."; });
}

EditorPlatform parse_platform(std::string_view value) {
    if (value == "windows") return EditorPlatform::Windows;
    if (value == "linux") return EditorPlatform::Linux;
    return EditorPlatform::Unknown;
}

EditorArchitecture parse_architecture(std::string_view value) {
    if (value == "x64") return EditorArchitecture::X64;
    if (value == "arm64") return EditorArchitecture::Arm64;
    return EditorArchitecture::Unknown;
}

EditorManifestLoadResult fail(EditorManifestLoadResult result,
    EditorManifestLoadError error, std::string message) {
    result.error = error;
    result.message = std::move(message);
    return result;
}

} // namespace

EditorManifestLoadResult EditorManifestLoader::load(
    const std::filesystem::path& installation_root,
    EditorPlatform required_platform,
    EditorArchitecture required_architecture) {
    EditorManifestLoadResult result;
    std::error_code filesystem_error;
    const auto absolute = std::filesystem::absolute(
        installation_root, filesystem_error);
    if (filesystem_error)
        return fail(std::move(result), EditorManifestLoadError::FileMissing,
            "Editor InstallationRoot is invalid");
    const auto root = absolute.lexically_normal();
    result.manifest_file = root / "EditorManifest.json";
    std::ifstream stream(result.manifest_file, std::ios::binary);
    if (!stream)
        return fail(std::move(result), EditorManifestLoadError::FileMissing,
            "EditorManifest.json is missing");
    try {
        const auto json = nlohmann::json::parse(stream);
        auto& manifest = result.manifest;
        manifest.format_version = json.at("FormatVersion").get<uint32_t>();
        if (manifest.format_version != 1)
            return fail(std::move(result),
                EditorManifestLoadError::UnsupportedFormatVersion,
                "Editor Manifest format version is unsupported");
        manifest.editor_id = json.value("EditorId", std::string{});
        manifest.editor_version = json.at("EditorVersion").get<std::string>();
        manifest.platform = parse_platform(json.at("Platform").get<std::string>());
        manifest.architecture = parse_architecture(
            json.at("Architecture").get<std::string>());
        manifest.executable = core::path_from_utf8(
            json.at("Executable").get<std::string>());
        manifest.build_type = json.at("BuildType").get<std::string>();
        manifest.build_commit = json.at("BuildCommit").get<std::string>();
        manifest.minimum_hub_version =
            json.at("MinimumHubVersion").get<std::string>();
        manifest.dotnet_runtime_version =
            json.at("DotNetRuntimeVersion").get<std::string>();
        manifest.script_api_version =
            json.at("ScriptApiVersion").get<std::string>();
        if (!is_valid_semantic_version(manifest.editor_version) ||
            !is_valid_semantic_version(manifest.minimum_hub_version) ||
            !is_valid_semantic_version(manifest.dotnet_runtime_version) ||
            !is_valid_semantic_version(manifest.script_api_version))
            return fail(std::move(result), EditorManifestLoadError::InvalidVersion,
                "Editor, Hub, .NET Runtime, and Script API versions must use major.minor.patch");
        if (manifest.platform == EditorPlatform::Unknown)
            return fail(std::move(result), EditorManifestLoadError::InvalidPlatform,
                "Editor Manifest Platform is unsupported");
        if (manifest.architecture == EditorArchitecture::Unknown)
            return fail(std::move(result),
                EditorManifestLoadError::InvalidArchitecture,
                "Editor Manifest Architecture is unsupported");
        if (!safe_relative(manifest.executable))
            return fail(std::move(result),
                manifest.executable.is_absolute()
                    ? EditorManifestLoadError::InvalidExecutable
                    : EditorManifestLoadError::ExecutableOutsideInstallation,
                "Editor Executable must be a safe relative path");
        result.resolved_executable =
            (root / manifest.executable).lexically_normal();
        const auto relative = result.resolved_executable.lexically_relative(root);
        if (relative.empty() || *relative.begin() == "..")
            return fail(std::move(result),
                EditorManifestLoadError::ExecutableOutsideInstallation,
                "Editor Executable escapes InstallationRoot");
        if (required_platform != EditorPlatform::Unknown &&
            manifest.platform != required_platform)
            return fail(std::move(result), EditorManifestLoadError::PlatformMismatch,
                "Editor Manifest Platform does not match this Hub");
        if (required_architecture != EditorArchitecture::Unknown &&
            manifest.architecture != required_architecture)
            return fail(std::move(result),
                EditorManifestLoadError::ArchitectureMismatch,
                "Editor Manifest Architecture does not match this Hub");
        if (json.contains("RequiredDirectories")) {
            for (const auto& value : json.at("RequiredDirectories")) {
                auto path = core::path_from_utf8(value.get<std::string>());
                if (!safe_relative(path))
                    throw std::runtime_error("RequiredDirectories contains unsafe path");
                manifest.required_directories.push_back(std::move(path));
            }
        }
        if (json.contains("IntegrityMarker")) {
            manifest.integrity_marker = core::path_from_utf8(
                json.at("IntegrityMarker").get<std::string>());
            if (!safe_relative(manifest.integrity_marker))
                throw std::runtime_error("IntegrityMarker contains unsafe path");
        }
    } catch (const nlohmann::json::exception& exception) {
        return fail(std::move(result), EditorManifestLoadError::InvalidJson,
            exception.what());
    } catch (const std::exception& exception) {
        return fail(std::move(result), EditorManifestLoadError::InvalidJson,
            exception.what());
    }
    return result;
}

} // namespace sentwin::hub
