#include "ModelImportService.h"

#include "AssimpMeshImporter.h"

#include <algorithm>
#include <array>
#include <cwctype>
#include <fstream>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>
#include <system_error>

namespace {

using namespace nexus::assets;

bool files_are_identical(
    const std::filesystem::path& left,
    const std::filesystem::path& right,
    std::error_code& error) {
    const uint64_t left_size = std::filesystem::file_size(left, error);
    if (error) return false;
    const uint64_t right_size = std::filesystem::file_size(right, error);
    if (error || left_size != right_size) return false;

    std::ifstream left_file(left, std::ios::binary);
    std::ifstream right_file(right, std::ios::binary);
    if (!left_file || !right_file) {
        error = std::make_error_code(std::errc::io_error);
        return false;
    }
    std::array<char, 64 * 1024> left_buffer{};
    std::array<char, 64 * 1024> right_buffer{};
    while (left_file && right_file) {
        left_file.read(left_buffer.data(), left_buffer.size());
        right_file.read(right_buffer.data(), right_buffer.size());
        const std::streamsize left_count = left_file.gcount();
        const std::streamsize right_count = right_file.gcount();
        if (left_count != right_count ||
            !std::equal(left_buffer.begin(), left_buffer.begin() + left_count,
                right_buffer.begin())) {
            return false;
        }
    }
    return true;
}

bool path_is_inside_root(
    const std::filesystem::path& root,
    const std::filesystem::path& candidate) {
    std::error_code error;
    const std::filesystem::path normalized_root =
        std::filesystem::weakly_canonical(root, error);
    if (error) return false;
    const std::filesystem::path normalized_candidate =
        std::filesystem::weakly_canonical(candidate, error);
    if (error) return false;

    auto root_part = normalized_root.begin();
    auto candidate_part = normalized_candidate.begin();
    for (; root_part != normalized_root.end(); ++root_part, ++candidate_part) {
        if (candidate_part == normalized_candidate.end()) return false;
#ifdef _WIN32
        std::wstring left = root_part->wstring();
        std::wstring right = candidate_part->wstring();
        std::transform(left.begin(), left.end(), left.begin(), ::towlower);
        std::transform(right.begin(), right.end(), right.begin(), ::towlower);
        if (left != right) return false;
#else
        if (*root_part != *candidate_part) return false;
#endif
    }
    return true;
}

std::optional<uint32_t> binary_fbx_version(
    const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    std::array<uint8_t, 27> header{};
    file.read(
        reinterpret_cast<char*>(header.data()),
        static_cast<std::streamsize>(header.size()));
    constexpr std::string_view signature = "Kaydara FBX Binary  ";
    if (file.gcount() != static_cast<std::streamsize>(header.size()) ||
        !std::equal(signature.begin(), signature.end(), header.begin())) {
        return std::nullopt;
    }
    return static_cast<uint32_t>(header[23]) |
        (static_cast<uint32_t>(header[24]) << 8) |
        (static_cast<uint32_t>(header[25]) << 16) |
        (static_cast<uint32_t>(header[26]) << 24);
}

ModelImportServiceResult failed_result(
    const ModelImportRequest& request,
    ModelSourceFormat format,
    std::string code,
    std::string message) {
    ModelImportServiceResult result;
    result.original_source_path = request.source_path;
    result.import_result.source_path = request.source_path;
    result.import_result.source_format = format;
    result.import_result.add_message(
        ImportSeverity::Error, std::move(code), std::move(message));
    return result;
}

bool copy_gltf_dependencies(
    const std::filesystem::path& source,
    const std::filesystem::path& destination,
    std::string& error_message) {
    if (source.extension() != ".gltf" && source.extension() != ".GLTF") {
        return true;
    }
    std::ifstream input(source);
    nlohmann::json document;
    try {
        input >> document;
    } catch (const std::exception& exception) {
        error_message = "Cannot read glTF dependency list: " +
            std::string(exception.what());
        return false;
    }

    std::set<std::filesystem::path> dependencies;
    const auto collect_uris = [&](const char* collection_name) {
        if (!document.contains(collection_name) ||
            !document[collection_name].is_array()) {
            return;
        }
        for (const auto& entry : document[collection_name]) {
            if (!entry.contains("uri") || !entry["uri"].is_string()) continue;
            const std::string uri = entry["uri"].get<std::string>();
            if (uri.starts_with("data:")) continue;
            const std::filesystem::path relative_uri =
                std::filesystem::path(uri).lexically_normal();
            if (relative_uri.is_absolute() ||
                (!relative_uri.empty() && *relative_uri.begin() == "..")) {
                continue;
            }
            dependencies.insert(relative_uri);
        }
    };
    collect_uris("buffers");
    collect_uris("images");

    for (const std::filesystem::path& relative : dependencies) {
        const std::filesystem::path dependency_source =
            source.parent_path() / relative;
        const std::filesystem::path dependency_destination =
            destination.parent_path() / relative;
        std::error_code filesystem_error;
        if (std::filesystem::equivalent(
                dependency_source,
                dependency_destination,
                filesystem_error)) {
            continue;
        }
        filesystem_error.clear();
        std::filesystem::create_directories(
            dependency_destination.parent_path(), filesystem_error);
        if (filesystem_error) {
            error_message = "Cannot create glTF dependency directory: " +
                filesystem_error.message();
            return false;
        }
        std::filesystem::copy_file(
            dependency_source,
            dependency_destination,
            std::filesystem::copy_options::overwrite_existing,
            filesystem_error);
        if (filesystem_error) {
            error_message = "Cannot copy glTF dependency '" +
                dependency_source.string() + "': " +
                filesystem_error.message();
            return false;
        }
    }
    return true;
}

} // namespace

namespace nexus::assets {

ModelImportService::ModelImportService() {
    register_importer(std::make_unique<AssimpMeshImporter>());
}

void ModelImportService::register_importer(std::unique_ptr<IMeshImporter> importer) {
    if (importer) {
        importers_.push_back(std::move(importer));
    }
}

IMeshImporter* ModelImportService::importer_for_extension(
    std::string_view extension) const {
    for (const std::unique_ptr<IMeshImporter>& importer : importers_) {
        if (importer && importer->supports_extension(extension)) {
            return importer.get();
        }
    }
    return nullptr;
}

ModelImportServiceResult ModelImportService::import_model(
    const ModelImportRequest& request) {
    const std::string extension = request.source_path.extension().string();
    IMeshImporter* importer = importer_for_extension(extension);
    const ModelSourceFormat format = model_source_format_from_extension(extension);
    if (!importer) {
        return failed_result(request, format,
            "ModelImport.UnsupportedFormat",
            "No IMeshImporter supports source extension '" + extension + "'");
    }

    std::error_code error;
    if (!std::filesystem::is_regular_file(request.source_path, error)) {
        return failed_result(request, format,
            "ModelImport.SourceNotFound",
            "Model source is not a readable file: " + request.source_path.string());
    }
    if (format == ModelSourceFormat::Fbx) {
        const std::optional<uint32_t> version =
            binary_fbx_version(request.source_path);
        if (version && *version < 7100) {
            return failed_result(
                request,
                format,
                "ModelImport.UnsupportedFbxVersion",
                "FBX file version " + std::to_string(*version) +
                    " is the legacy FBX 6.x format. Assimp requires FBX "
                    "version 7100 or newer. Re-export the file as FBX "
                    "2011-2013 (binary or ASCII), or convert it to glTF/GLB.");
        }
    }
    if (request.asset_root.empty()) {
        return failed_result(request, format,
            "ModelImport.InvalidAssetRoot", "Project asset root cannot be empty");
    }

    const bool source_is_project_asset =
        path_is_inside_root(request.asset_root, request.source_path);
    const std::filesystem::path destination = source_is_project_asset
        ? request.source_path.lexically_normal()
        : request.asset_root / "models" / request.source_path.filename();
    if (!source_is_project_asset) {
        std::filesystem::create_directories(destination.parent_path(), error);
        if (error) {
            return failed_result(request, format,
                "ModelImport.CreateDirectoryFailed",
                "Cannot create project models directory: " + error.message());
        }
    }
    ModelImportServiceResult result;
    result.original_source_path = request.source_path;
    result.project_source_path = destination;

    bool source_is_destination = std::filesystem::equivalent(
        request.source_path, destination, error);
    if (error) {
        error.clear();
        source_is_destination = false;
    }
    if (!source_is_destination && std::filesystem::exists(destination, error)) {
        if (error) {
            return failed_result(request, format,
                "ModelImport.DestinationAccessFailed", error.message());
        }
        if (request.existing_model_policy == ExistingModelPolicy::Reject) {
            return failed_result(request, format,
                "ModelImport.DestinationExists",
                "A model source already exists at '" + destination.string() + "'");
        }
        if (request.existing_model_policy == ExistingModelPolicy::ReuseIfIdentical) {
            const bool identical = files_are_identical(request.source_path, destination, error);
            if (error) {
                return failed_result(request, format,
                    "ModelImport.CompareFailed", error.message());
            }
            if (!identical) {
                return failed_result(request, format,
                    "ModelImport.DestinationConflict",
                    "Project model has the same file name but different content: " +
                        destination.string());
            }
        } else {
            std::filesystem::copy_file(request.source_path, destination,
                std::filesystem::copy_options::overwrite_existing, error);
            if (error) {
                return failed_result(request, format,
                    "ModelImport.CopyFailed", error.message());
            }
            result.source_copied = true;
        }
    } else if (!source_is_destination) {
        std::filesystem::copy_file(request.source_path, destination,
            std::filesystem::copy_options::none, error);
        if (error) {
            return failed_result(request, format,
                "ModelImport.CopyFailed", error.message());
        }
        result.source_copied = true;
    }

    std::string dependency_error;
    if (!copy_gltf_dependencies(
            request.source_path, destination, dependency_error)) {
        return failed_result(
            request,
            format,
            "ModelImport.DependencyCopyFailed",
            dependency_error);
    }

    result.import_result = importer->import(destination, request.settings);
    if (!result.import_result.success && result.source_copied) {
        std::error_code cleanup_error;
        std::filesystem::remove(destination, cleanup_error);
        if (cleanup_error) {
            result.import_result.add_message(
                ImportSeverity::Warning,
                "ModelImport.FailedSourceCleanup",
                "Import failed and the copied Project source could not be "
                "removed: " + cleanup_error.message());
        } else {
            result.import_result.add_message(
                ImportSeverity::Info,
                "ModelImport.FailedSourceRemoved",
                "Import failed; removed the invalid copied Project source: " +
                    destination.string());
        }
    }
    result.import_result.add_message(
        ImportSeverity::Info,
        result.source_copied ? "ModelImport.SourceCopied" : "ModelImport.SourceReused",
        result.source_copied
            ? "Model source copied into project: " + destination.string()
            : "Using project model source: " + destination.string());
    return result;
}

} // namespace nexus::assets
