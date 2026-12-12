#include "ModelImportService.h"

#include "AssimpMeshImporter.h"
#include "ModelFileFingerprint.h"
#include "ModelTextureDependency.h"
#include "../../core/Utf8Path.h"

#include <assimp/Importer.hpp>
#include <assimp/material.h>
#include <assimp/scene.h>

#include <algorithm>
#include <array>
#include <cwctype>
#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>
#include <system_error>
#include <unordered_map>
#include <chrono>

namespace {

using namespace sentwin::assets;

std::string normalized_path_identity(
    const std::filesystem::path& path) {
    std::error_code error;
    const std::filesystem::path absolute =
        std::filesystem::absolute(path, error).lexically_normal();
    std::string value = sentwin::core::path_to_utf8(
        error ? path.lexically_normal() : absolute);
#ifdef _WIN32
    std::transform(
        value.begin(), value.end(), value.begin(),
        [](unsigned char character) {
            return static_cast<char>(std::tolower(character));
        });
#endif
    return value;
}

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

    std::map<std::filesystem::path, bool> dependencies;
    const auto collect_uris = [&](const char* collection_name, bool required) {
        if (!document.contains(collection_name) ||
            !document[collection_name].is_array()) {
            return;
        }
        for (const auto& entry : document[collection_name]) {
            if (!entry.contains("uri") || !entry["uri"].is_string()) continue;
            const std::string uri = entry["uri"].get<std::string>();
            if (uri.starts_with("data:")) continue;
            const std::filesystem::path relative_uri =
                sentwin::core::path_from_utf8(uri).lexically_normal();
            if (relative_uri.is_absolute() ||
                (!relative_uri.empty() && *relative_uri.begin() == "..")) {
                continue;
            }
            dependencies[relative_uri] |= required;
        }
    };
    collect_uris("buffers", true);
    collect_uris("images", false);

    for (const auto& [relative, required] : dependencies) {
        const std::filesystem::path dependency_source =
            source.parent_path() / relative;
        const std::filesystem::path dependency_destination =
            destination.parent_path() / relative;
        std::error_code filesystem_error;
        if (!required && !std::filesystem::is_regular_file(dependency_source, filesystem_error))
            continue; // The importer reports optional image dependencies and keeps fallback materials.
        filesystem_error.clear();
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
                sentwin::core::path_to_utf8(dependency_source) + "': " +
                filesystem_error.message();
            return false;
        }
    }
    return true;
}

struct FbxDependencyCopyResult {
    std::vector<ImportMessage> messages;
    size_t copied = 0;
    size_t reused = 0;
    size_t missing = 0;
};

std::vector<std::filesystem::path> fbx_texture_references(
    const std::filesystem::path& source,
    std::string& error_message) {
    Assimp::Importer importer;
    const aiScene* scene = importer.ReadFile(
        sentwin::core::path_to_utf8(source), 0);
    if (!scene) {
        error_message = importer.GetErrorString()
            ? importer.GetErrorString()
            : "Assimp returned no scene";
        return {};
    }

    std::vector<std::filesystem::path> result;
    std::set<std::string> identities;
    for (unsigned int material_index = 0;
         material_index < scene->mNumMaterials; ++material_index) {
        const aiMaterial& material =
            *scene->mMaterials[material_index];
        for (int type_value = 0;
             type_value <= static_cast<int>(AI_TEXTURE_TYPE_MAX);
             ++type_value) {
            const auto type =
                static_cast<aiTextureType>(type_value);
            const unsigned int count =
                material.GetTextureCount(type);
            for (unsigned int texture_index = 0;
                 texture_index < count; ++texture_index) {
                aiString path;
                if (material.GetTexture(
                        type, texture_index, &path) !=
                    AI_SUCCESS)
                    continue;
                const std::string reference(path.C_Str(), path.length);
                if (reference.empty() || reference.front() == '*' ||
                    !identities.insert(reference).second)
                    continue;
                result.push_back(
                    sentwin::core::path_from_utf8(reference));
            }
        }
    }
    return result;
}

FbxDependencyCopyResult copy_fbx_dependencies(
    const std::filesystem::path& source,
    const std::filesystem::path& destination) {
    FbxDependencyCopyResult result;
    std::string discovery_error;
    const std::vector<std::filesystem::path> references =
        fbx_texture_references(source, discovery_error);
    if (!discovery_error.empty()) {
        result.messages.push_back({
            ImportSeverity::Warning,
            "ModelImport.FbxDependencyDiscoveryFailed",
            "Cannot inspect FBX texture dependencies before import: " +
                discovery_error,
            {}});
        return result;
    }

    std::unordered_map<std::string, std::filesystem::path>
        destination_sources;
    for (const std::filesystem::path& reference : references) {
        if (!supported_model_texture_dependency(reference)) {
            result.messages.push_back({
                ImportSeverity::Warning,
                "ModelImport.UnsupportedTextureDependency",
                "FBX texture dependency uses an unsupported extension: " +
                    sentwin::core::path_to_utf8(reference),
                {}});
            continue;
        }

        std::filesystem::path resolved_source;
        for (const std::filesystem::path& candidate :
             model_texture_dependency_candidates(
                 source, reference)) {
            std::error_code exists_error;
            if (std::filesystem::is_regular_file(
                    candidate, exists_error)) {
                resolved_source = candidate;
                break;
            }
        }
        if (resolved_source.empty()) {
            ++result.missing;
            result.messages.push_back({
                ImportSeverity::Warning,
                "ModelImport.FbxTextureMissing",
                "FBX texture dependency is missing; the corresponding "
                "default texture will be used: " +
                    sentwin::core::path_to_utf8(reference),
                {}});
            continue;
        }

        const std::filesystem::path dependency_destination =
            project_model_texture_dependency_path(
                destination, reference);
        if (dependency_destination.empty()) continue;
        const std::string destination_identity =
            normalized_path_identity(dependency_destination);
        const auto previous =
            destination_sources.find(destination_identity);
        if (previous != destination_sources.end() &&
            previous->second != resolved_source) {
            std::error_code compare_error;
            if (!files_are_identical(
                    previous->second, resolved_source,
                    compare_error)) {
                result.messages.push_back({
                    ImportSeverity::Warning,
                    "ModelImport.FbxTextureNameConflict",
                    "Two FBX texture references resolve to the same Project "
                    "dependency path with different content; the first one "
                    "is preserved: " +
                        sentwin::core::path_to_utf8(
                            dependency_destination),
                    {}});
                continue;
            }
        } else {
            destination_sources.emplace(
                destination_identity, resolved_source);
        }

        std::error_code filesystem_error;
        bool same_file = std::filesystem::equivalent(
            resolved_source, dependency_destination,
            filesystem_error);
        if (filesystem_error) {
            filesystem_error.clear();
            same_file = false;
        }
        if (same_file) {
            ++result.reused;
            continue;
        }

        if (std::filesystem::exists(
                dependency_destination, filesystem_error)) {
            filesystem_error.clear();
            if (files_are_identical(
                    resolved_source, dependency_destination,
                    filesystem_error)) {
                ++result.reused;
                continue;
            }
            filesystem_error.clear();
        }
        std::filesystem::create_directories(
            dependency_destination.parent_path(),
            filesystem_error);
        if (!filesystem_error) {
            std::filesystem::copy_file(
                resolved_source, dependency_destination,
                std::filesystem::copy_options::overwrite_existing,
                filesystem_error);
        }
        if (filesystem_error) {
            result.messages.push_back({
                ImportSeverity::Warning,
                "ModelImport.FbxTextureCopyFailed",
                "Cannot copy FBX texture dependency '" +
                    sentwin::core::path_to_utf8(resolved_source) +
                    "' to Project: " + filesystem_error.message() +
                    ". The default texture will be used if the original "
                    "path is unavailable.",
                {}});
            continue;
        }
        ++result.copied;
        result.messages.push_back({
            ImportSeverity::Info,
            "ModelImport.FbxTextureCopied",
            "FBX texture dependency copied into Project: " +
                sentwin::core::path_to_utf8(
                    dependency_destination),
            {}});
    }
    return result;
}

} // namespace

namespace sentwin::assets {

bool model_source_is_in_assets(const std::filesystem::path& assets_root,
    const std::filesystem::path& source_path) {
    return !assets_root.empty() && path_is_inside_root(assets_root,source_path);
}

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
    const ModelImportRequest& request,
    const std::function<ModelImportInput(const std::filesystem::path&)>& capture_input) {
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
            "Model source is not a readable file: " +
                sentwin::core::path_to_utf8(request.source_path));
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
        model_source_is_in_assets(request.asset_root, request.source_path);
    const auto target_directory = request.destination_directory.empty()
        ? request.asset_root / "models" : request.destination_directory;
    if (!source_is_project_asset && (!target_directory.is_absolute() ||
            !path_is_inside_root(request.asset_root, target_directory))) {
        return failed_result(request, format, "ModelImport.InvalidDestination",
            "Model import destination must be inside the current project's Assets directory");
    }
    const std::filesystem::path destination = source_is_project_asset
        ? request.source_path.lexically_normal()
        : target_directory / request.source_path.filename();
    if (!source_is_project_asset) {
        std::filesystem::create_directories(destination.parent_path(), error);
        if (error) {
            return failed_result(request, format,
                "ModelImport.CreateDirectoryFailed",
                "Cannot create model import directory: " + error.message());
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
                "A model source already exists at '" +
                    sentwin::core::path_to_utf8(destination) + "'");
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
                        sentwin::core::path_to_utf8(destination));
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

    const auto dependency_started = std::chrono::steady_clock::now();
    const auto source_before_dependencies = read_model_file_fingerprint(destination);
    FbxDependencyCopyResult fbx_dependencies;
    if (format == ModelSourceFormat::Fbx) {
        fbx_dependencies =
            copy_fbx_dependencies(request.source_path, destination);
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

    if (source_before_dependencies.empty() ||
        source_before_dependencies != read_model_file_fingerprint(destination))
        return failed_result(request, format, "ModelImport.SourceChanged",
            "Model source changed while its dependencies were being prepared");
    const double dependency_ms = std::chrono::duration<double,std::milli>(
        std::chrono::steady_clock::now()-dependency_started).count();
    auto input = capture_input ? capture_input(destination) : ModelImportInput{};
    result.import_result = importer->import(destination, request.settings);
    if (!result.import_result.input.source_hash.empty() &&
        result.import_result.input.source_hash != source_before_dependencies) {
        result.import_result.success = false;
        result.import_result.add_message(ImportSeverity::Error, "ModelImport.SourceChanged",
            "Model source changed before parsing");
    }
    if (capture_input) {
        auto& dependencies = input.dependencies;
        const auto& read_inputs = result.import_result.input.dependencies;
        dependencies.insert(dependencies.end(), read_inputs.begin(), read_inputs.end());
        result.import_result.input = std::move(input);
    }
    result.import_result.statistics.dependency_milliseconds = dependency_ms;
    result.import_result.messages.insert(
        result.import_result.messages.end(),
        std::make_move_iterator(
            fbx_dependencies.messages.begin()),
        std::make_move_iterator(
            fbx_dependencies.messages.end()));
    if (format == ModelSourceFormat::Fbx) {
        result.import_result.add_message(
            ImportSeverity::Info,
            "ModelImport.FbxDependencySummary",
            "FBX texture dependencies: " +
                std::to_string(fbx_dependencies.copied) +
                " copied, " +
                std::to_string(fbx_dependencies.reused) +
                " unchanged, " +
                std::to_string(fbx_dependencies.missing) +
                " missing");
    }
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
                    sentwin::core::path_to_utf8(destination));
        }
    }
    result.import_result.add_message(
        ImportSeverity::Info,
        result.source_copied ? "ModelImport.SourceCopied" : "ModelImport.SourceReused",
        result.source_copied
            ? "Model source copied into project: " +
                sentwin::core::path_to_utf8(destination)
            : "Using project model source: " +
                sentwin::core::path_to_utf8(destination));
    return result;
}

} // namespace sentwin::assets
